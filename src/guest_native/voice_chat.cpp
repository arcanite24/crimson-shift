// Crimson Shift - Voice chat guest-native scaffold (Wave 0A: gated OFF
// until verified FM4 TU4 addresses are confirmed in fm4.gpr).

#include "guest_native/guest_native.h"

#include <rex/cvar.h>

REXCVAR_DEFINE_BOOL(crimson_guest_native_voice_chat, false, "Crimson Shift",
                    "Enable verified voice chat stub for FM4 TU4")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
