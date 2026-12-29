// FM4 TU4 (4D530910) Loading-Min Skip, Copyright/Pre-Splash Skip, Intro FMV Skip,
// and Non-16:9 Hor+ / Backdrop Aspect Adaptation (Wave P5).
//
// 100% RE-verified FM4 TU4 addresses (config/mod/fm4-symbols.toml):
//   - CLoading::Update        (vt=0x820274D4 [2]): sub_8258EB10
//   - CLoadingDynamic::Update (vt=0x8202E9C4 [2]): sub_8258EEA0
//       +404 start_ms (be32), +408 min_duration_ms (be32), +416 active (u8)
//   - CSplash::Update         (vt=0x82046AD4 [2]): sub_82601050
//       +560 pre_splash_state (be32, -1 = done), +472 stopwatch,
//       sub_825E62C0 + sub_825F9480 advance phase
//   - Opening FMV sequence:
//       sub_826D51A0 (T10_MS_Combined.wmv / Dolby_Corona_Intro.wmv)
//       sub_826D6F58 (forza_intro.wmv)

#include "guest_native/loading_screen.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "diagnostics.h"

REXCVAR_DEFINE_BOOL(crimson_shift_loading_screen_minimum, false, "Crimson Shift",
                    "Keep the console minimum time on screen for FM4 loading screens even when "
                    "loading finished sooner")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(crimson_shift_skip_copyright_screen, true, "Crimson Shift",
                    "Skip the boot copyright and legal pre-splash screen (120_P_PRE_SPLASH)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(crimson_shift_skip_intro_fmv, false, "Crimson Shift",
                    "Skip opening FMVs (T10_MS_Combined.wmv, Dolby_Corona_Intro.wmv, "
                    "forza_intro.wmv) at boot")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(crimson_shift_hor_plus, true, "Crimson Shift",
                    "Use Hor+ field-of-view adaptation on non-16:9 displays while keeping "
                    "loading screens and 2D UI aspect-correct")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

extern "C" {
REX_FUNC(__imp__sub_8258EEA0);  // CLoadingDynamic::Update
REX_FUNC(__imp__sub_82601050);  // CSplash::Update
REX_FUNC(__imp__sub_825E62C0);  // CSplash phase finish helper
REX_FUNC(__imp__sub_825F9480);  // CSplash transition helper
REX_FUNC(__imp__sub_826D51A0);  // Opening intro FMVs (T10_MS_Combined / Dolby_Corona_Intro)
}
#endif

namespace crimson::guest_native {
namespace {

constexpr uint32_t kLoadingMinDurationOffset = 408u;
constexpr uint32_t kLoadingActiveOffset = 416u;
constexpr uint32_t kSplashPhaseStateOffset = 560u;

std::atomic<bool> g_loading_screen_active{false};
std::atomic<uint64_t> g_loading_screen_seq{0};
std::atomic<bool> g_priming_hold{false};
std::mutex g_loading_cb_mutex;
std::function<void()> g_loading_shown_callback;

void NotifyLoadingScreenShown() {
  g_loading_screen_seq.fetch_add(1u, std::memory_order_acq_rel);
  const bool was = g_loading_screen_active.exchange(true, std::memory_order_acq_rel);
  if (!was) {
    std::function<void()> cb;
    {
      std::lock_guard lock(g_loading_cb_mutex);
      cb = g_loading_shown_callback;
    }
    if (cb) cb();
  }
}

std::string LowerAscii(const char* s) {
  std::string out;
  if (!s) return out;
  while (*s) {
    out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*s++))));
  }
  return out;
}

}  // namespace

float ComputeHorPlusFovY(float authored_fov_y_rad, uint32_t viewport_w, uint32_t viewport_h,
                         bool hor_plus, bool loading_screen_active) {
  if (!std::isfinite(authored_fov_y_rad) || authored_fov_y_rad <= 0.05f ||
      authored_fov_y_rad >= 3.0f || viewport_w == 0u || viewport_h == 0u) {
    return authored_fov_y_rad;
  }
  if (!hor_plus || loading_screen_active) {
    return authored_fov_y_rad;
  }
  constexpr float kRefAspect = 16.0f / 9.0f;
  const float aspect = static_cast<float>(viewport_w) / static_cast<float>(viewport_h);
  if (std::fabs(aspect - kRefAspect) < 1e-3f) {
    return authored_fov_y_rad;
  }
  if (aspect > kRefAspect) {
    // Ultrawide Hor+: preserve vertical FOV identically so horizontal FOV expands cleanly.
    return authored_fov_y_rad;
  }
  // Narrower than 16:9 (e.g. 16:10, 4:3, 3:2): preserve 16:9 horizontal FOV (Vert+) so
  // mirrors and cockpit apexes are never clipped horizontally.
  const float half_tan_y = std::tan(0.5f * authored_fov_y_rad);
  const float half_tan_x = half_tan_y * kRefAspect;
  const float adj_fov_y = 2.0f * std::atan(half_tan_x / std::max(aspect, 0.5f));
  return std::clamp(adj_fov_y, authored_fov_y_rad, 2.4f);
}

AspectViewport ComputeLoadingBackdropViewport(uint32_t window_w, uint32_t window_h,
                                              bool lock_16_9) {
  AspectViewport vp{};
  if (window_w == 0u || window_h == 0u) return vp;
  if (!lock_16_9) {
    vp.x = 0;
    vp.y = 0;
    vp.width = static_cast<int32_t>(window_w);
    vp.height = static_cast<int32_t>(window_h);
    vp.letterboxed_or_pillarboxed = false;
    return vp;
  }
  constexpr double kTargetAspect = 16.0 / 9.0;
  const double win_aspect = static_cast<double>(window_w) / static_cast<double>(window_h);
  if (std::fabs(win_aspect - kTargetAspect) < 1e-3) {
    vp.x = 0;
    vp.y = 0;
    vp.width = static_cast<int32_t>(window_w);
    vp.height = static_cast<int32_t>(window_h);
    vp.letterboxed_or_pillarboxed = false;
    return vp;
  }
  if (win_aspect > kTargetAspect) {
    // Ultrawide -> pillarbox centered 16:9 region.
    const int32_t w = static_cast<int32_t>(std::lround(static_cast<double>(window_h) * kTargetAspect));
    vp.width = std::clamp(w, 1, static_cast<int32_t>(window_w));
    vp.height = static_cast<int32_t>(window_h);
    vp.x = (static_cast<int32_t>(window_w) - vp.width) / 2;
    vp.y = 0;
    vp.letterboxed_or_pillarboxed = true;
    return vp;
  }
  // Taller than 16:9 -> letterbox centered 16:9 region.
  const int32_t h = static_cast<int32_t>(std::lround(static_cast<double>(window_w) / kTargetAspect));
  vp.width = static_cast<int32_t>(window_w);
  vp.height = std::clamp(h, 1, static_cast<int32_t>(window_h));
  vp.x = 0;
  vp.y = (static_cast<int32_t>(window_h) - vp.height) / 2;
  vp.letterboxed_or_pillarboxed = true;
  return vp;
}

bool IsLoadingScreenActive() { return g_loading_screen_active.load(std::memory_order_acquire); }
uint64_t LoadingScreenShownSeq() { return g_loading_screen_seq.load(std::memory_order_acquire); }
void ClearLoadingScreenActive() { g_loading_screen_active.store(false, std::memory_order_release); }

void SetLoadingScreenShownCallback(std::function<void()> callback) {
  std::lock_guard lock(g_loading_cb_mutex);
  g_loading_shown_callback = std::move(callback);
}

bool ShouldSkipIntroFmvPath(const char* path) {
#if !defined(CRIMSON_HOST_TEST_STANDALONE)
  if (!REXCVAR_GET(crimson_shift_skip_intro_fmv)) return false;
#endif
  if (!path || !path[0]) return false;
  const std::string low = LowerAscii(path);
  return low.find("t10_ms_combined") != std::string::npos ||
         low.find("dolby_corona_intro") != std::string::npos ||
         low.find("forza_intro") != std::string::npos;
}

}  // namespace crimson::guest_native

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
// Verified TU4 hook: CLoadingDynamic::Update (0x8258EEA0).
// Clears minimum loading screen hold timer (+408) when crimson_shift_loading_screen_minimum
// is false (and not holding for cold Vulkan priming) and notifies presentation aspect lock.
REX_FUNC(sub_8258EEA0) {
  const uint32_t self = ctx.r3.u32;
  if (self != 0u && base != nullptr) {
    const uint8_t active = *rex::memory::GuestPtr<uint8_t*>(base, self + crimson::guest_native::kLoadingActiveOffset);
    if (active != 0u) {
      crimson::guest_native::NotifyLoadingScreenShown();
      if (!REXCVAR_GET(crimson_shift_loading_screen_minimum) &&
          !crimson::guest_native::g_priming_hold.load(std::memory_order_acquire)) {
        *rex::memory::GuestPtr<rex::be_u32*>(base, self + crimson::guest_native::kLoadingMinDurationOffset) = 0u;
      }
    } else {
      crimson::guest_native::ClearLoadingScreenActive();
    }
  }
  __imp__sub_8258EEA0(ctx, base);
}

// Verified TU4 hook: CSplash::Update (0x82601050).
// Skips the 0.5 s+ legal/copyright pre-splash delay (120_P_PRE_SPLASH) by advancing the
// pre-splash state at *(this+560) immediately through the title's own phase finish helpers.
REX_FUNC(sub_82601050) {
  const uint32_t self = ctx.r3.u32;
  if (REXCVAR_GET(crimson_shift_skip_copyright_screen) && self != 0u && base != nullptr) {
    auto* phase_ptr = rex::memory::GuestPtr<rex::be<int32_t>*>(
        base, self + crimson::guest_native::kSplashPhaseStateOffset);
    const int32_t phase = static_cast<int32_t>(*phase_ptr);
    if (phase != -1) {
      const uint64_t saved_lr = ctx.lr;
      ctx.r3.u64 = self;
      __imp__sub_825E62C0(ctx, base);
      ctx.r3.u64 = self;
      ctx.r4.u64 = static_cast<uint32_t>(phase);
      __imp__sub_825F9480(ctx, base);
      *phase_ptr = -1;
      ctx.lr = saved_lr;
      crimson::diagnostics::RecordEvent("boot.copyright_skipped", {{"phase", std::to_string(phase)}});
      return;
    }
  }
  __imp__sub_82601050(ctx, base);
}

// Verified TU4 hook: Opening FMV launcher (sub_826D51A0: T10_MS_Combined / Dolby_Corona_Intro).
REX_FUNC(sub_826D51A0) {
  if (REXCVAR_GET(crimson_shift_skip_intro_fmv)) {
    crimson::diagnostics::RecordEvent("boot.intro_fmv_skipped", {{"hook", "sub_826D51A0"}});
    return;
  }
  __imp__sub_826D51A0(ctx, base);
}
#endif  // !CRIMSON_HOST_TEST_STANDALONE
