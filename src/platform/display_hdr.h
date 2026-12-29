#pragma once

// Windows HDR for the game's display while the game runs (WINDOWS HDR in
// DISPLAY settings): turned on before the swapchain is made, and back off
// when the game closes. Only displays the game turned on are turned off
// again; one the player already had in HDR is left alone. Other hosts have
// no system HDR switch and report kUnsupported.

#include <filesystem>
#include <optional>

namespace crimson::platform {

enum class DisplayHdrResult {
  kTurnedOn,     // It was off; the game turned it on and owns it now.
  kAlreadyOn,    // HDR was on already (by the player, or by this game).
  kUnsupported,  // The display (or the host) has no HDR mode.
  kFailed,       // Windows refused the change.
};

const char* DisplayHdrResultName(DisplayHdrResult result);

// Where the displays the game turned on are listed while they are on, so a
// crash or a killed process is undone at the next launch.
void SetDisplayHdrRestoreFile(std::filesystem::path path);

DisplayHdrResult TurnOnDisplayHdr(void* native_window);
DisplayHdrResult TurnOnDisplayHdrAt(int x, int y);

// Turns off every display the game turned on and clears the restore file.
int RestoreDisplayHdr();

}  // namespace crimson::platform
