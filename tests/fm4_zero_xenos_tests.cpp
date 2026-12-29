// Release-safe (-DNDEBUG) structural + negative-control tests for FM4 Stage 5
// Zero-Xenos lifecycle policy, dynamic readback exemption clearing, 2D-only UI4
// swap routing, HUD composite suppression, and Ui4PassiveBridge elision gating.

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

}  // namespace

int main() {
  TestStage5ZeroXenosPolicyAndNegativeControls();
  TestStage5ClearsAllReadbackExemptions();
  Test2dUi4RoutingAndHudDiffModes();
  if (g_failures > 0) {
    std::fprintf(stderr, "fm4_zero_xenos_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("fm4_zero_xenos_tests: ALL PASS\n");
  return 0;
}
