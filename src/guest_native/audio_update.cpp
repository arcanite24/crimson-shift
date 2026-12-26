// Crimson Shift - Audio update guest-native scaffold (Wave 0A: gated OFF
// until verified FM4 TU4 addresses are confirmed in fm4.gpr).

#include "guest_native/guest_native.h"

#include <rex/cvar.h>

REXCVAR_DEFINE_BOOL(crimson_guest_native_audio_update, false, "Crimson Shift",
                    "Enable verified selective CAudioEngine/CCarAudioDeferred isolation for FM4 TU4")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
