#pragma once

#include <cstdint>
#include <functional>

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
#include <rex/cvar.h>

REXCVAR_DECLARE(bool, crimson_shift_loading_screen_minimum);
REXCVAR_DECLARE(bool, crimson_shift_skip_copyright_screen);
REXCVAR_DECLARE(bool, crimson_shift_skip_intro_fmv);
REXCVAR_DECLARE(bool, crimson_shift_hor_plus);
#endif

namespace crimson::guest_native {

struct AspectViewport {
  int32_t x = 0;
  int32_t y = 0;
  int32_t width = 1280;
  int32_t height = 720;
  bool letterboxed_or_pillarboxed = false;
};

// Pure Hor+ vertical-FOV / horizontal-expansion policy for non-16:9 displays.
// Under Hor+ (hor_plus == true && !loading_screen_active), vertical FOV stays
// locked to the authored 16:9 value while horizontal FOV expands proportionally
// (or narrows gracefully on portrait displays). On 16:9 or while a loading/menu
// backdrop is active, returns the authored FOV unchanged.
float ComputeHorPlusFovY(float authored_fov_y_rad, uint32_t viewport_w, uint32_t viewport_h,
                         bool hor_plus, bool loading_screen_active);

// Computes the 16:9 aspect-locked viewport for loading screens & 2D backdrops
// on ultrawide (21:9 / 32:9 -> pillarboxed) or tall (16:10 / 4:3 -> letterboxed)
// displays so 2D loading screens never stretch.
AspectViewport ComputeLoadingBackdropViewport(uint32_t window_w, uint32_t window_h,
                                              bool lock_16_9 = true);

bool IsLoadingScreenActive();
uint64_t LoadingScreenShownSeq();
void ClearLoadingScreenActive();
void SetLoadingScreenShownCallback(std::function<void()> callback);

// Marks whether a guest opening FMV (T10_MS_Combined / Dolby_Corona_Intro /
// forza_intro) should be skipped immediately under crimson_shift_skip_intro_fmv.
bool ShouldSkipIntroFmvPath(const char* path);

}  // namespace crimson::guest_native
