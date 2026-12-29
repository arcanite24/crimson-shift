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
  // Negative controls: career/autovista/attract videos MUST NOT be matched as boot intro skip!
  CHECK(!ShouldSkipIntroFmvPath("game:\\media\\videos\\FM4_Credits.wmv"));
  CHECK(!ShouldSkipIntroFmvPath("game:\\media\\videos\\autovista_ferrari.wmv"));
  CHECK(!ShouldSkipIntroFmvPath(""));
  CHECK(!ShouldSkipIntroFmvPath(nullptr));
}

}  // namespace

int main() {
  TestHorPlusFovAndLoadingLock();
  TestLoadingBackdropViewportAndNegativeControls();
  TestIntroFmvSkipClassifierAndNegativeControl();
  if (g_failures > 0) {
    std::fprintf(stderr, "loading_screen_aspect_test: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("loading_screen_aspect_test: ALL PASS\n");
  return 0;
}
