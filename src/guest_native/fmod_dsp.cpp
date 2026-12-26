// Crimson Shift - FMOD DSP guest-native replacement scaffold (Wave 0A: gated OFF
// until verified FM4 TU4 addresses and FNV-1a hashes are confirmed in fm4.gpr).

#include "guest_native/guest_native.h"

#include <rex/cvar.h>

REXCVAR_DEFINE_BOOL(crimson_guest_native_fmod_dsp, false, "Crimson Shift",
                    "Enable verified native FMOD DSP replacements for FM4 TU4")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
