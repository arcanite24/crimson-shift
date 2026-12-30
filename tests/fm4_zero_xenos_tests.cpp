// Release-safe (-DNDEBUG) structural + negative-control tests for FM4 Stage 5
// Zero-Xenos lifecycle policy, dynamic readback exemption clearing, 2D-only UI4
// swap routing, HUD composite suppression, and Ui4PassiveBridge elision gating.

#include <cstdint>
#include <cstdio>

#include "native_renderer/forzatech_bridge/bridge_view_policy.h"
#include "native_renderer/forzatech_bridge/fm4_auth_lighting.h"
#include "platform/graphics_probe.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                              \
  do {                                                                                           \
    if (!(cond)) {                                                                               \
      std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);                     \
      ++g_failures;                                                                              \
    }                                                                                            \
  } while (false)

void TestStage5ZeroXenosPolicyAndNegativeControls() {
  using namespace crimson::native_renderer::forzatech_bridge;

  // Positive control: Stage 5 + native + UI4 elide + compare=0 + no dual cap / parity
  CHECK(ShouldEnableStage5ZeroXenos(true, 5u, true, 0u, false, false));

  // Negative controls: every single safety condition must disable Stage 5 Zero-Xenos!
  CHECK(!ShouldEnableStage5ZeroXenos(false, 5u, true, 0u, false, false));  // xenos bisect
  CHECK(!ShouldEnableStage5ZeroXenos(true, 4u, true, 0u, false, false));   // stage 4 only
  CHECK(!ShouldEnableStage5ZeroXenos(true, 5u, false, 0u, false, false));  // ui4 elide disabled
  CHECK(!ShouldEnableStage5ZeroXenos(true, 5u, true, 3u, false, false));   // compare=3 lockstep
  CHECK(!ShouldEnableStage5ZeroXenos(true, 5u, true, 5u, false, false));   // compare=5 UI4 oracle
  CHECK(!ShouldEnableStage5ZeroXenos(true, 5u, true, 0u, true, false));    // F12 dual capture
  CHECK(!ShouldEnableStage5ZeroXenos(true, 5u, true, 0u, false, true));    // parity bundle force
}

void TestStage5ClearsAllReadbackExemptions() {
  using namespace crimson::native_renderer::forzatech_bridge;

  // Stage 4 keeps readback exemptions in menus, showroom, cockpit, and warmup frames.
  CHECK(ShouldEnableReadbackExemptions(true, false, false, 100u, 60u, false));
  CHECK(ShouldEnableReadbackExemptions(false, true, false, 100u, 60u, false));
  CHECK(ShouldEnableReadbackExemptions(false, false, true, 100u, 60u, false));
  CHECK(ShouldEnableReadbackExemptions(false, false, false, 10u, 60u, false));
  CHECK(!ShouldEnableReadbackExemptions(false, false, false, 100u, 60u, false));

  // Stage 5 Zero-Xenos MUST clear ALL readback exemptions (0 GPU->CPU readbacks everywhere!).
  CHECK(!ShouldEnableReadbackExemptions(true, true, true, 0u, 60u, true));
  CHECK(!ShouldEnableReadbackExemptions(true, false, false, 0u, 60u, true));
  CHECK(!ShouldEnableReadbackExemptions(false, true, false, 0u, 60u, true));
  CHECK(!ShouldEnableReadbackExemptions(false, false, true, 0u, 60u, true));
}

void Test2dUi4RoutingAndHudDiffModes() {
  using namespace crimson::native_renderer::forzatech_bridge;

  // 2D-only screens (Boot, Menus, Garage 2D, Loading) when valid_3d == false:
  CHECK(ShouldAllow2dUi4Only(false, true, 0u, true, false));   // Stage 5 zero-Xenos swap
  CHECK(ShouldAllow2dUi4Only(false, false, 5u, true, true));   // compare=5 on 2D screen w/ stream
  CHECK(!ShouldAllow2dUi4Only(true, true, 0u, true, true));    // Negative control: 3D valid -> false
  CHECK(!ShouldAllow2dUi4Only(false, false, 3u, true, true));  // Negative control: compare=3 3D-only

  // hud_only_diff_mode routing (CRITICAL for shift-engine record_frame):
  // - 2D-only UI4 pass -> 1 (record_hud_only_diff_frame over black background)
  CHECK(ResolveHudOnlyDiffMode(0u, false, true, true) == 1u);
  // - compare=4 HUD-only transmittance diff -> 1
  CHECK(ResolveHudOnlyDiffMode(4u, false, false, false) == 1u);
  // - compare=5 UI4-only SBS lockstep -> 1 (matches Xenos LEFT UI4-only over black)
  CHECK(ResolveHudOnlyDiffMode(5u, false, false, false) == 1u);
  // - Stage 5 UI4-over-3D -> 2 (suppress legacy synthesized HUD; flush UI4 stream on top)
  CHECK(ResolveHudOnlyDiffMode(0u, false, false, true) == 2u);

  // Skip Xenos HUD composite when Stage 5 UI4 owns HUD in compare=0, but NEVER in compare=5!
  CHECK(ComputeSkipHudComposite(0u, false, false, false, true));
  CHECK(!ComputeSkipHudComposite(5u, false, true, false, true));  // Negative control: lockstep
}

void TestStage5SceneCullAndRetailPureOverridePolicy() {
  using namespace crimson::native_renderer::forzatech_bridge;

  // Positive control: Stage 5 Zero-Xenos + ready + scene_cull=true + compare=0 + no dual cap
  CHECK(ShouldElideStage5SceneCull(true, true, true, 0u, false));

  // Negative controls: every safety condition MUST disable scene_cull elision!
  CHECK(!ShouldElideStage5SceneCull(false, true, true, 0u, false));  // Stage 4
  CHECK(!ShouldElideStage5SceneCull(true, false, true, 0u, false));  // renderer not ready
  CHECK(!ShouldElideStage5SceneCull(true, true, false, 0u, false));  // scene_cull=false
  CHECK(!ShouldElideStage5SceneCull(true, true, true, 3u, false));   // compare=3 lockstep
  CHECK(!ShouldElideStage5SceneCull(true, true, true, 5u, false));   // compare=5 UI4 oracle
  CHECK(!ShouldElideStage5SceneCull(true, true, true, 0u, true));    // F12 dual capture

  // Retail Pure (preset 4) MUST NOT force apply_overrides=1 when no granular overrides are set!
  CHECK(!ShouldApplyGraphicsOverrides(4u, false));
  CHECK(!ShouldApplyGraphicsOverrides(3u, false));
  // Negative controls: Custom (5) OR explicit granular override -> apply_overrides=1!
  CHECK(ShouldApplyGraphicsOverrides(5u, false));
  CHECK(ShouldApplyGraphicsOverrides(4u, true));
}

void TestAuthLightingRefreshForStage5SceneCull() {
  using namespace crimson::native_renderer::forzatech_bridge;

  Fm4AuthLightingStore store{};
  Fm4ObservedAuthLighting sample{};
  sample.state.valid = 1u;
  sample.state.sun_dir[1] = 1.0f;
  sample.tod_index = 2u;
  CHECK(store.Publish(sample, /*track_gen=*/7u, /*vdswap_seq=*/100u));

  // Same (track_gen, tod_index) refreshes vdswap_seq across 200 frames -> stays fresh!
  CHECK(store.RefreshIfSameGenAndTod(7u, 2u, 300u));
  Fm4ObservedAuthLighting out{};
  CHECK(store.QueryFresh(7u, 301u, 8u, out));

  // Negative controls: track_gen change OR tod_index change MUST return false so full pass runs!
  CHECK(!store.RefreshIfSameGenAndTod(8u, 2u, 302u));
  CHECK(!store.RefreshIfSameGenAndTod(7u, 3u, 302u));
}

void TestPrimaryGpuProbeSanity() {
  const auto gpu = crimson::platform::QueryPrimaryGpuInfo();
#if defined(_WIN32)
  // On Windows desktop hosts with a hardware GPU, DXGI probe must return a non-empty name
  // and dedicated VRAM in < 5 ms without creating a second VkInstance.
  CHECK(!gpu.name.empty());
  CHECK(gpu.vram_bytes > 0u);
#else
  (void)gpu;
#endif
}

}  // namespace

int main() {
  TestStage5ZeroXenosPolicyAndNegativeControls();
  TestStage5ClearsAllReadbackExemptions();
  Test2dUi4RoutingAndHudDiffModes();
  TestStage5SceneCullAndRetailPureOverridePolicy();
  TestAuthLightingRefreshForStage5SceneCull();
  TestPrimaryGpuProbeSanity();
  if (g_failures > 0) {
    std::fprintf(stderr, "fm4_zero_xenos_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("fm4_zero_xenos_tests: ALL PASS\n");
  return 0;
}
