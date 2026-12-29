#include "hud_toggle.h"

#include "diagnostics.h"

REXCVAR_DEFINE_BOOL(hud_hidden, false, "Crimson Shift",
                    "Hide the race HUD (minimap, tachometer, lap timers) for clean screenshots")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace crimson::hud {

void Toggle() {
  const bool next = !REXCVAR_GET(hud_hidden);
  rex::cvar::SetFlagByName("hud_hidden", next ? "true" : "false");
  diagnostics::RecordEvent("hud.toggled", {{"hidden", next ? "1" : "0"}});
}

bool IsHidden() { return REXCVAR_GET(hud_hidden); }

}  // namespace crimson::hud
