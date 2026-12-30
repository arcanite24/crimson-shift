// Release-safe (-DNDEBUG) structural + negative-control tests for FM4 non-16:9
// Hor+ FOV adaptation, loading-screen 16:9 aspect locking, and intro FMV skip matching.

#include <cmath>
#include <cstdint>
#include <cstdio>

#include "guest_native/loading_screen.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                              \
  do {                                                                                           \
    if (!(cond)) {                                                                               \
      std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);                     \
      ++g_failures;                                                                              \
    }                                                                                            \
  } while (false)

void TestHorPlusFovAndLoadingLock() {
  using namespace crimson::guest_native;
  const float stock = 0.90f;  // ~51.6 deg vertical FOV

  // 16:9 -> unchanged
  CHECK(std::fabs(ComputeHorPlusFovY(stock, 1920u, 1080u, true, false) - stock) < 1e-5f);
  // Ultrawide 21:9 (3440x1440) -> Hor+ keeps vertical FOV identical (horizontal expands)
  CHECK(std::fabs(ComputeHorPlusFovY(stock, 3440u, 1440u, true, false) - stock) < 1e-5f);
  // Narrower 4:3 (1600x1200) -> expands vertical FOV to preserve 16:9 horizontal FOV
  const float fov_4_3 = ComputeHorPlusFovY(stock, 1600u, 1200u, true, false);
  CHECK(fov_4_3 > stock + 0.15f);

  // Negative control 1: loading_screen_active MUST suppress Hor+ adjustment.
  CHECK(std::fabs(ComputeHorPlusFovY(stock, 1600u, 1200u, true, true) - stock) < 1e-5f);
  // Negative control 2: hor_plus=false MUST suppress Hor+ adjustment.
  CHECK(std::fabs(ComputeHorPlusFovY(stock, 1600u, 1200u, false, false) - stock) < 1e-5f);
}

void TestLoadingBackdropViewportAndNegativeControls() {
  using namespace crimson::guest_native;

  // 16:9 exact -> no letterbox/pillarbox
  const auto vp16 = ComputeLoadingBackdropViewport(1920u, 1080u, true);
  CHECK(!vp16.letterboxed_or_pillarboxed && vp16.x == 0 && vp16.y == 0 && vp16.width == 1920 &&
        vp16.height == 1080);

  // 21:9 ultrawide (3440x1440) -> centered 2560x1440 pillarbox
  const auto vp21 = ComputeLoadingBackdropViewport(3440u, 1440u, true);
  CHECK(vp21.letterboxed_or_pillarboxed && vp21.height == 1440 && vp21.width == 2560 &&
        vp21.x == 440 && vp21.y == 0);

  // 16:10 (1920x1200) -> centered 1920x1080 letterbox
  const auto vp10 = ComputeLoadingBackdropViewport(1920u, 1200u, true);
  CHECK(vp10.letterboxed_or_pillarboxed && vp10.width == 1920 && vp10.height == 1080 &&
        vp10.x == 0 && vp10.y == 60);

  // Negative control: lock_16_9=false fills full ultrawide viewport.
  const auto full = ComputeLoadingBackdropViewport(3440u, 1440u, false);
  CHECK(!full.letterboxed_or_pillarboxed && full.width == 3440 && full.height == 1440);
}

void TestIntroFmvSkipClassifierAndNegativeControl() {
  using namespace crimson::guest_native;
  CHECK(ShouldSkipIntroFmvPath("game:\\media\\videos\\T10_MS_Combined.wmv"));
  CHECK(ShouldSkipIntroFmvPath("game:\\media\\videos\\Dolby_Corona_Intro.wmv"));
  CHECK(ShouldSkipIntroFmvPath("game:\\media\\videos\\forza_intro.wmv"));
  CHECK(ShouldSkipIntroFmvPath("game:\\media\\ui\\videos\\ie_welcome_video.wmv"));
  CHECK(ShouldSkipIntroFmvPath("game:\\media\\videos\\photosensitive_en.wmv"));
  // Negative controls: career/autovista/attract videos MUST NOT be matched as boot intro skip,
  // and skip_intro_enabled=false MUST disable matching!
  CHECK(!ShouldSkipIntroFmvPath("game:\\media\\videos\\T10_MS_Combined.wmv", false));
  CHECK(!ShouldSkipIntroFmvPath("game:\\media\\videos\\FM4_Credits.wmv"));
  CHECK(!ShouldSkipIntroFmvPath("game:\\media\\videos\\autovista_ferrari.wmv"));
  CHECK(!ShouldSkipIntroFmvPath(""));
  CHECK(!ShouldSkipIntroFmvPath(nullptr));

  CHECK(ShouldSkipBootDisclaimerPath(
      "game:\\media\\UI\\Textures\\P_Map\\P_STA\\EN\\P_STA_Disclaimer.tga", true));
  CHECK(!ShouldSkipBootDisclaimerPath(
      "game:\\media\\UI\\Textures\\P_Map\\P_STA\\EN\\P_STA_Disclaimer.tga", false));
  CHECK(!ShouldSkipBootDisclaimerPath("game:\\media\\UI\\Textures\\title_bg.tga", true));
}

void TestBootSplashFilterAndUniversalFmvSkipEdge() {
  using namespace crimson::guest_native;
  const std::vector<BootSplashItemDesc> retail_seq = {
      {1u, 0.0, 6.0, 0.0, "game:\\media\\UI\\Textures\\P_Map\\P_STA\\EN\\P_STA_Disclaimer.tga"},
      {2u, 0.0, 15.0, 12.0, "game:\\media\\UI\\videos\\Splash_Intros\\T10_MS_Combined.wmv"},
      {2u, 0.0, 9.0, 0.0, "game:\\media\\UI\\videos\\Splash_Intros\\Dolby_Corona_Intro.wmv"},
  };

  // Default (skip_copyright=true, skip_intro_fmv=true): clears entire boot splash sequence.
  auto seq_default = retail_seq;
  const auto res_default = FilterBootSplashItems(seq_default, true, true, true);
  CHECK(res_default.clear_entire_sequence);
  CHECK(res_default.kept_count == 0u);
  CHECK(res_default.skipped_copyright == 1u);
  CHECK(res_default.skipped_intro_fmv == 2u);

  // Negative control 1 (skip_intro_fmv=false, allow_fmv_skip=true): keeps both intro FMVs,
  // zeros disclaimer duration, and unlocks 12.0s min_watch on T10_MS_Combined.wmv.
  auto seq_play_fmv = retail_seq;
  const auto res_play = FilterBootSplashItems(seq_play_fmv, true, false, true);
  CHECK(!res_play.clear_entire_sequence);
  CHECK(res_play.kept_count == 2u);
  CHECK(seq_play_fmv[0].duration == 0.0);
  CHECK(seq_play_fmv[1].duration == 15.0 && seq_play_fmv[1].min_watch == 0.0);
  CHECK(seq_play_fmv[2].duration == 9.0);

  // Negative control 2 (all skip flags false): preserves retail 6s/15s/12s/9s timers untouched.
  auto seq_retail = retail_seq;
  const auto res_retail = FilterBootSplashItems(seq_retail, false, false, false);
  CHECK(!res_retail.clear_entire_sequence && res_retail.kept_count == 3u);
  CHECK(seq_retail[0].duration == 6.0 && seq_retail[1].min_watch == 12.0);

  // Edge-triggered universal FMV skip button detector (A/B/Start/Esc/Enter/Space).
  uint16_t prev_pad = 0x1000u;  // A already held when movie opened -> must NOT trigger!
  bool prev_key = false;
  CHECK(!DetectFmvSkipButtonEdge(0x1000u, false, prev_pad, prev_key));
  CHECK(!DetectFmvSkipButtonEdge(0x0000u, false, prev_pad, prev_key));  // released
  CHECK(DetectFmvSkipButtonEdge(0x1000u, false, prev_pad, prev_key));   // fresh A press -> triggers!
  CHECK(!DetectFmvSkipButtonEdge(0x1000u, false, prev_pad, prev_key));  // still held -> no re-trigger
  CHECK(!DetectFmvSkipButtonEdge(0x0000u, false, prev_pad, prev_key));
  CHECK(DetectFmvSkipButtonEdge(0x0010u, false, prev_pad, prev_key));   // Start -> triggers!
  CHECK(!DetectFmvSkipButtonEdge(0x0000u, false, prev_pad, prev_key));
  CHECK(DetectFmvSkipButtonEdge(0x0000u, true, prev_pad, prev_key));    // Esc/Enter/Space -> triggers!
  CHECK(!DetectFmvSkipButtonEdge(0x0000u, true, prev_pad, prev_key));   // held key -> no re-trigger

  // CLoading::Update (0x8258EB10) state-1 countdown policy + negative controls.
  CHECK(ShouldZeroLoadingCountdown(1u, 30u, false, false));
  CHECK(!ShouldZeroLoadingCountdown(1u, 30u, true, false));   // NC1: keep_minimum=true preserves hold
  CHECK(!ShouldZeroLoadingCountdown(1u, 30u, false, true));   // NC2: priming_hold preserves hold
  CHECK(!ShouldZeroLoadingCountdown(2u, 30u, false, false));  // NC3: non-state-1 untouched
  CHECK(!ShouldZeroLoadingCountdown(1u, 0u, false, false));   // NC4: already zero
}

}  // namespace

int main() {
  TestHorPlusFovAndLoadingLock();
  TestLoadingBackdropViewportAndNegativeControls();
  TestIntroFmvSkipClassifierAndNegativeControl();
  TestBootSplashFilterAndUniversalFmvSkipEdge();
  if (g_failures > 0) {
    std::fprintf(stderr, "loading_screen_aspect_test: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("loading_screen_aspect_test: ALL PASS\n");
  return 0;
}
