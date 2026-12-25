#include "native_renderer/forzatech_bridge/bridge_view_policy.h"

#include <cstdio>
#include <cstdlib>

using namespace crimson::native_renderer::forzatech_bridge;

namespace {

void Check(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    std::exit(1);
  }
}

}  // namespace

int main() {
  // World Tour globe and livery/thumbnail readback views must yield to Xenos.
  Check(!ShouldAllowNativeValid3d(true, true, true, false, false, false, true, false, false,
                                  true, true, true, false),
        "World Tour globe must disable native 3D");
  Check(!ShouldAllowNativeValid3d(true, true, true, true, false, false, true, false, false,
                                  true, true, false, true),
        "Livery/thumbnail readback view must disable native 3D");
  Check(ShouldAllowNativeValid3d(true, true, true, true, false, false, false, false, false,
                                 false, false, false, false),
        "Homespace/Autovista with valid camera must allow native 3D");

  // Stage 4 readback exemptions: ON during menus/livery/cockpit/warmup, OFF in steady chase.
  Check(ShouldEnableReadbackExemptions(true, false, false, 120u),
        "Menus/livery must keep readbacks enabled");
  Check(ShouldEnableReadbackExemptions(false, false, true, 120u),
        "Cockpit digital gauges must keep readbacks enabled");
  Check(ShouldEnableReadbackExemptions(false, false, false, 15u),
        "Post-track-load warmup window must keep readbacks enabled");
  Check(!ShouldEnableReadbackExemptions(false, false, false, 120u),
        "Steady chase/hood/bumper driving clears readback exemptions for Stage 4 full skip");

  // Compare mode 5 forces Stage 4 HUD lockstep.
  Check(ShouldDrawNativeHud(5u, false, 4u, false, false, false, false, true),
        "compare=5 must enable native HUD");
  Check(!ShouldDrawNativeHud(5u, false, 4u, false, false, false, false, false),
        "disabled HUD must never draw");

  std::printf("PASS: bridge_view_policy_tests\n");
  return 0;
}
