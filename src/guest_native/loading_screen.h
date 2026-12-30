#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
#include <rex/cvar.h>

REXCVAR_DECLARE(bool, crimson_shift_loading_screen_minimum);
REXCVAR_DECLARE(bool, crimson_shift_skip_copyright_screen);
REXCVAR_DECLARE(bool, crimson_shift_skip_intro_fmv);
REXCVAR_DECLARE(bool, crimson_shift_allow_fmv_skip);
REXCVAR_DECLARE(bool, crimson_shift_hor_plus);

namespace rex::input {
class InputSystem;
}
#endif

namespace crimson::guest_native {

struct AspectViewport {
  int32_t x = 0;
  int32_t y = 0;
  int32_t width = 1280;
  int32_t height = 720;
  bool letterboxed_or_pillarboxed = false;
};

struct BootSplashItemDesc {
  uint32_t type = 0u;  // 1=image, 2=video, 3=localized image, 4=fade
  double fade_in = 0.0;
  double duration = 0.0;
  double min_watch = 0.0;
  std::string path;
};

struct BootSplashFilterResult {
  uint32_t kept_count = 0u;
  uint32_t skipped_copyright = 0u;
  uint32_t skipped_intro_fmv = 0u;
  bool clear_entire_sequence = false;
};

// Pure Hor+ vertical-FOV / horizontal-expansion policy for non-16:9 displays.
float ComputeHorPlusFovY(float authored_fov_y_rad, uint32_t viewport_w, uint32_t viewport_h,
                         bool hor_plus, bool loading_screen_active);

// Computes the 16:9 aspect-locked viewport for loading screens & 2D backdrops.
AspectViewport ComputeLoadingBackdropViewport(uint32_t window_w, uint32_t window_h,
                                              bool lock_16_9 = true);

bool IsLoadingScreenActive();
uint64_t LoadingScreenShownSeq();
void ClearLoadingScreenActive();
void SetLoadingScreenShownCallback(std::function<void()> callback);

// Marks whether a guest opening FMV (T10_MS_Combined / Dolby_Corona_Intro /
// forza_intro / photosensitive) should be skipped immediately.
bool ShouldSkipIntroFmvPath(const char* path);
bool ShouldSkipIntroFmvPath(const char* path, bool skip_intro_enabled);

// Marks whether a guest boot disclaimer/copyright splash asset should be skipped.
bool ShouldSkipBootDisclaimerPath(const char* path, bool skip_copyright_enabled);

// Pure unit-testable filter for FM4's 256B-per-item boot splash sequence (sub_8245E3E0).
BootSplashFilterResult FilterBootSplashItems(std::vector<BootSplashItemDesc>& items,
                                             bool skip_copyright, bool skip_intro_fmv,
                                             bool allow_fmv_skip);

// Pure edge-triggered skip detector for A (0x1000), B (0x2000), Start (0x0010),
// Esc, Enter, or Space. Held buttons never re-trigger until released and pressed again.
bool DetectFmvSkipButtonEdge(uint16_t pad_buttons, bool key_skip_down, uint16_t& prev_pad_buttons,
                             bool& prev_key_skip_down);

// Pure policy for CLoading::Update (0x8258EB10) state-1 per-frame countdown at *(this + 360).
bool ShouldZeroLoadingCountdown(uint32_t state, uint32_t countdown, bool keep_minimum,
                                bool priming_hold);

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
void SetBootInputSystem(rex::input::InputSystem* input_system);
void OnFmvOpened(uint32_t cwm_va, const std::string& path);
void OnWaitMovieStarted(uint32_t wait_va, uint32_t cwm_va);
void OnFmvStopped(uint32_t cwm_va);
uint32_t FindActiveWaitMovieForCwm(uint32_t cwm_va);
bool PollUniversalFmvSkipEdge(uint32_t cwm_va);
#endif

}  // namespace crimson::guest_native
