// Crimson Shift - Scene cull guest-native scaffold.
// MANDATORY CONTRACT: Strictly OFF until Wave 2 M3 proves Layer-1/4 visibility
// equivalence across all 8 FM4 parity suites.

#include "guest_native/guest_native.h"

#include <rex/cvar.h>

REXCVAR_DEFINE_BOOL(crimson_guest_native_scene_cull, false, "Crimson Shift",
                    "Elide guest scene-cull passes ONLY after Wave 2 M3 proves 100% OID parity")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
