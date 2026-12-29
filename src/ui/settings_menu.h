// Crimson Shift - Forza Motorsport 4 Multi-Tab F6 Settings Menu (Wave P5).

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <rex/ui/upscaler.h>

#include "config/host_config.h"
#include "ui/hostui/host_ui.h"
#include "ui/hostui/menu.h"
#include "ui/settings_menu_schema.h"

namespace crimson {
class SaveBackups;
class SaveSync;
}  // namespace crimson

namespace crimson::ui {

struct SettingsServices {
  std::function<uint32_t()> draw_resolution_scale;
  std::function<std::optional<std::pair<uint32_t, uint32_t>>()> output_size;
  std::function<std::vector<rex::ui::UpscalerInfo>()> upscalers;
  std::function<std::vector<rex::ui::UpscalerInfo>()> frame_generators;
  std::function<void()> save_photo;
  std::function<void()> capture_dual_pair;
  std::function<void(bool)> set_windows_hdr;
  std::function<void()> quit;
  SaveBackups* save_backups = nullptr;
  SaveSync* save_sync = nullptr;
};

// Creates the full multi-tab F6 settings menu (DISPLAY, GRAPHICS, AUDIO, CONTROLS, PROFILE,
// GAMEPLAY, PHOTO EXPORT) backed by HostUi::Push page navigation.
std::unique_ptr<hostui::MenuScreen> CreateSettingsMenu(hostui::HostUi& host_ui,
                                                       config::HostConfig& config,
                                                       SettingsServices services = {});

}  // namespace crimson::ui
