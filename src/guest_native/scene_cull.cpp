// Crimson Shift - Stage 5 guest-native scene_cull control.
// Verified TU4 Stage 5 Zero-Xenos elision for 3D cull/pack/submit passes
// (track, cars, mirrors/windshield, crowds, anim models, particles, raceline)
// while keeping camera, car poses/bones, M2 auth lighting, M3 PVS OIDs, and
// UI4 strictly guest-authoritative.

#include "guest_native/guest_native.h"

#include <rex/cvar.h>

REXCVAR_DEFINE_BOOL(crimson_guest_native_scene_cull, true, "Crimson Shift",
                    "Elide verified TU4 guest 3D scene-cull/submit passes in Stage 5 Zero-Xenos")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace crimson::guest_native {

bool IsSceneCullEnabled() {
  return REXCVAR_GET(crimson_guest_native_scene_cull);
}

}  // namespace crimson::guest_native
