#pragma once

#include <rex/cvar.h>

REXCVAR_DECLARE(bool, hud_hidden);

namespace crimson::hud {

// Toggles hud_hidden (clean screenshots / HUD toggle key).
void Toggle();
bool IsHidden();

}  // namespace crimson::hud
