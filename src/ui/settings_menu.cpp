// Crimson Shift - In-game F6 settings menu (Wave 0A clean hostui spine).

#include "ui/settings_menu.h"

#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <rex/cvar.h>

namespace crimson::ui {
namespace {

using hostui::MenuRow;
using hostui::MenuScreen;

std::string Live(const char* name) { return rex::cvar::GetFlagByName(name); }

void ApplyCvar(config::HostConfig& cfg, const std::string& name, const std::string& raw_value,
               bool quote_in_toml = false) {
  rex::cvar::SetFlagByName(name, raw_value);
  cfg.Set(name, quote_in_toml ? config::Quote(raw_value) : raw_value);
  cfg.Save();
}

}  // namespace

std::unique_ptr<MenuScreen> CreateSettingsMenu(hostui::HostUi& host_ui, config::HostConfig& config,
                                               SettingsServices services) {
  (void)host_ui;
  config.Load();
  std::vector<MenuRow> rows;

  {
    MenuRow row;
    row.label = "FULLSCREEN";
    row.value = [] { return Live("fullscreen") == "true" ? "ON" : "OFF"; };
    row.adjust = [&config](int) {
      const bool next = Live("fullscreen") != "true";
      ApplyCvar(config, "fullscreen", next ? "true" : "false");
    };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "V-SYNC";
    row.value = [] { return Live("vsync") == "true" ? "ON" : "OFF"; };
    row.adjust = [&config](int) {
      const bool next = Live("vsync") != "true";
      ApplyCvar(config, "vsync", next ? "true" : "false");
    };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "RENDERER";
    row.value = [] {
      return Live("crimson_native_renderer") == "native" ? "NATIVE FORZATECH" : "XENOS (STAGE 0)";
    };
    row.adjust = [&config](int) {
      const bool next_native = Live("crimson_native_renderer") != "native";
      ApplyCvar(config, "crimson_native_renderer", next_native ? "native" : "xenos", true);
    };
    rows.push_back(std::move(row));
  }

  {
    static constexpr const char* kPresets[5] = {"LOW", "MEDIUM", "HIGH", "ULTRA", "RETAIL PURE"};
    MenuRow row;
    row.label = "QUALITY PRESET";
    row.value = [] {
      const std::string v = Live("crimson_native_renderer_quality");
      const int n = v.empty() ? 4 : std::atoi(v.c_str());
      const int idx = (n >= 0 && n <= 4) ? n : 4;
      return std::string(kPresets[idx]);
    };
    row.adjust = [&config](int dir) {
      const std::string v = Live("crimson_native_renderer_quality");
      const int cur = v.empty() ? 4 : std::atoi(v.c_str());
      const int next = (cur + (dir >= 0 ? 1 : 4)) % 5;
      ApplyCvar(config, "crimson_native_renderer_quality", std::to_string(next));
    };
    rows.push_back(std::move(row));
  }

  if (services.quit) {
    MenuRow row;
    row.label = "QUIT TO DESKTOP";
    row.activate = std::move(services.quit);
    rows.push_back(std::move(row));
  }

  return std::make_unique<MenuScreen>("PC SETTINGS", std::move(rows));
}

}  // namespace crimson::ui
