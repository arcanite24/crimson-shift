// Release-safe (-DNDEBUG) structural + negative-control tests for FM4 temporal
// upscaler (DLSS, FSR 2/3/4, XeSS, SGSR2, TAA) and MVFG motion-vector/depth handoff.

#include <cstdint>
#include <cstdio>

#include "native_renderer/forzatech_bridge/bridge_view_policy.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                              \
  do {                                                                                           \
    if (!(cond)) {                                                                               \
      std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);                     \
      ++g_failures;                                                                              \
    }                                                                                            \
  } while (false)

void TestTemporalMotionVectorRequestAndNegativeControls() {
  using namespace crimson::native_renderer::forzatech_bridge;

  // Positive control: presenter wants MVs, live 3D, not FMV, compare=0 -> request MVs.
  CHECK(ShouldRequestNativeMotionVectors(true, false, false, 0u));

  // Negative controls: every guard condition must suppress motion-vector generation.
  CHECK(!ShouldRequestNativeMotionVectors(false, false, false, 0u));  // spatial upscaler only
  CHECK(!ShouldRequestNativeMotionVectors(true, true, false, 0u));    // 2D-only UI4 pass
  CHECK(!ShouldRequestNativeMotionVectors(true, false, true, 0u));    // FMV playback
  CHECK(!ShouldRequestNativeMotionVectors(true, false, false, 3u));   // compare=3 SBS
  CHECK(!ShouldRequestNativeMotionVectors(true, false, false, 5u));   // compare=5 UI4 oracle
}

void TestMotionAndDepthViewExportAndNegativeControls() {
  using namespace crimson::native_renderer::forzatech_bridge;

  // Positive control: matching render resolution + nonzero Vulkan depth/motion views.
  CHECK(ShouldExportNativeMotionViews(0u, true, 1920u, 1080u, 1920u, 1080u, 0x1001ull, 0x2002ull));

  // Negative controls: dimension mismatch, null view, compare!=0, or !want_mv MUST block export!
  CHECK(!ShouldExportNativeMotionViews(0u, true, 1920u, 1080u, 1280u, 720u, 0x1001ull, 0x2002ull));
  CHECK(!ShouldExportNativeMotionViews(0u, true, 1920u, 1080u, 1920u, 1080u, 0ull, 0x2002ull));
  CHECK(!ShouldExportNativeMotionViews(0u, true, 1920u, 1080u, 1920u, 1080u, 0x1001ull, 0ull));
  CHECK(!ShouldExportNativeMotionViews(3u, true, 1920u, 1080u, 1920u, 1080u, 0x1001ull, 0x2002ull));
  CHECK(!ShouldExportNativeMotionViews(0u, false, 1920u, 1080u, 1920u, 1080u, 0x1001ull, 0x2002ull));
}

}  // namespace

int main() {
  TestTemporalMotionVectorRequestAndNegativeControls();
  TestMotionAndDepthViewExportAndNegativeControls();
  if (g_failures > 0) {
    std::fprintf(stderr, "upscaler_motion_vectors_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("upscaler_motion_vectors_tests: ALL PASS\n");
  return 0;
}
