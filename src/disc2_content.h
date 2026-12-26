// Crimson Shift - Disc 2 (Content Install Disc) and Marketplace DLC STFS staging

#pragma once

#include <filesystem>

namespace rex {
class Runtime;
}

namespace crimson {

// Installs both Disc 2 STFS packages (.local/game/disc2-raw) and staged
// Marketplace DLC STFS packages (.local/game/dlc-raw) into the shared
// Marketplace root (4D530910/00000002) and unpacks media/db/patch/* (.slt/.sql)
// beside each Media/DLCZips/*.zip archive once.
void InstallDisc2Content(rex::Runtime* runtime, const std::filesystem::path& game_root);

}  // namespace crimson
