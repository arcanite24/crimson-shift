// Crimson Shift - Unified In-Game F6 Display / Graphics / Upscaler / FG / Audio /
// HardwareProfile Menu (Wave 5A).

#include "ui/settings_menu.h"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <rex/cvar.h>

#include "native_renderer/forzatech_bridge/forzatech_bridge.h"
#include "platform/hardware_profile.h"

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

  // --- DISPLAY ---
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
    static constexpr int kFpsLimits[] = {0, 30, 60, 120, 144, 240};
    MenuRow row;
    row.label = "FPS LIMIT";
    row.value = [] {
      const int cur = std::atoi(Live("host_present_fps_limit").c_str());
      return cur <= 0 ? std::string("UNCAPPED") : (std::to_string(cur) + " FPS");
    };
    row.adjust = [&config](int dir) {
      const int cur = std::atoi(Live("host_present_fps_limit").c_str());
      int idx = 0;
      for (int i = 0; i < 6; ++i) {
        if (kFpsLimits[i] == cur) idx = i;
      }
      idx = (idx + (dir >= 0 ? 1 : 5)) % 6;
      ApplyCvar(config, "host_present_fps_limit", std::to_string(kFpsLimits[idx]));
    };
    rows.push_back(std::move(row));
  }

  // --- UPSCALER (SGSR2 / FSR3 / DLSS / XeSS / CAS / Bilinear) ---
  {
    std::vector<std::string> ids;
    if (services.upscalers) {
      for (const auto& u : services.upscalers()) {
        if (u.available && !u.name.empty()) ids.push_back(u.name);
      }
    }
    if (ids.empty()) {
      ids = {"bilinear", "cas", "fsr", "sgsr2", "fsr3", "dlss", "xess"};
    }
    MenuRow row;
    row.label = "UPSCALER";
    row.value = [] {
      const std::string cur = Live("present_effect");
      return cur.empty() ? std::string("bilinear") : cur;
    };
    row.adjust = [&config, ids](int dir) {
      const std::string cur = Live("present_effect");
      size_t idx = 0;
      for (size_t i = 0; i < ids.size(); ++i) {
        if (ids[i] == cur) idx = i;
      }
      idx = (idx + (dir >= 0 ? 1u : (ids.size() - 1u))) % ids.size();
      ApplyCvar(config, "present_effect", ids[idx], true);
    };
    rows.push_back(std::move(row));
  }

  // --- FRAME GENERATION (when supported by active presenter) ---
  if (services.frame_generators) {
    const auto fgs = services.frame_generators();
    if (!fgs.empty()) {
      std::vector<std::string> fg_ids = {"off"};
      for (const auto& fg : fgs) {
        if (fg.available && !fg.name.empty()) fg_ids.push_back(fg.name);
      }
      MenuRow row;
      row.label = "FRAME GENERATION";
      row.value = [] {
        const std::string cur = Live("present_frame_generation");
        return cur.empty() ? std::string("off") : cur;
      };
      row.adjust = [&config, fg_ids](int dir) {
        const std::string cur = Live("present_frame_generation");
        size_t idx = 0;
        for (size_t i = 0; i < fg_ids.size(); ++i) {
          if (fg_ids[i] == cur) idx = i;
        }
        idx = (idx + (dir >= 0 ? 1u : (fg_ids.size() - 1u))) % fg_ids.size();
        ApplyCvar(config, "present_frame_generation", fg_ids[idx], true);
      };
      rows.push_back(std::move(row));
    }
  }

  // --- GRAPHICS (Native ForzaTech + 300 ms Debounced Quality Presets) ---
  {
    MenuRow row;
    row.label = "RENDERER";
    row.value = [] {
      return Live("crimson_native_renderer") == "native" ? "NATIVE FORZATECH" : "XENOS (LEGACY)";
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
  {
    static constexpr int kMsaa[3] = {1, 2, 4};
    MenuRow row;
    row.label = "MSAA";
    row.value = [] {
      const int cur = std::atoi(Live("crimson_native_renderer_msaa").c_str());
      return std::to_string(cur > 0 ? cur : 4) + "x";
    };
    row.adjust = [&config](int dir) {
      const int cur = std::atoi(Live("crimson_native_renderer_msaa").c_str());
      int idx = 2;
      for (int i = 0; i < 3; ++i) {
        if (kMsaa[i] == cur) idx = i;
      }
      idx = (idx + (dir >= 0 ? 1 : 2)) % 3;
      ApplyCvar(config, "crimson_native_renderer_msaa", std::to_string(kMsaa[idx]));
    };
    rows.push_back(std::move(row));
  }
  {
    static constexpr int kScales[] = {50, 67, 75, 85, 100, 125, 150};
    MenuRow row;
    row.label = "RENDER SCALE";
    row.value = [] {
      const int cur = std::atoi(Live("crimson_native_render_scale_pct").c_str());
      return std::to_string(cur > 0 ? cur : 100) + "%";
    };
    row.adjust = [&config](int dir) {
      const int cur = std::atoi(Live("crimson_native_render_scale_pct").c_str());
      int idx = 4;
      for (int i = 0; i < 7; ++i) {
        if (kScales[i] == cur) idx = i;
      }
      idx = (idx + (dir >= 0 ? 1 : 6)) % 7;
      ApplyCvar(config, "crimson_native_render_scale_pct", std::to_string(kScales[idx]));
    };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "BYPASS STAGE";
    row.value = [] {
      const int cur = std::atoi(Live("crimson_native_renderer_bypass_stage").c_str());
      return "STAGE " + std::to_string(std::clamp(cur, 0, 4));
    };
    row.adjust = [&config](int dir) {
      const int cur = std::atoi(Live("crimson_native_renderer_bypass_stage").c_str());
      const int next = (std::clamp(cur, 0, 4) + (dir >= 0 ? 1 : 4)) % 5;
      ApplyCvar(config, "crimson_native_renderer_bypass_stage", std::to_string(next));
    };
    rows.push_back(std::move(row));
  }

  // --- AUDIO ---
  {
    MenuRow row;
    row.label = "NATIVE AUDIO (RESTART)";
    row.value = [] { return Live("crimson_native_audio") == "true" ? "ON" : "OFF"; };
    row.adjust = [&config](int) {
      const bool next = Live("crimson_native_audio") != "true";
      const std::string v = next ? "true" : "false";
      ApplyCvar(config, "crimson_native_audio", v);
      ApplyCvar(config, "crimson_guest_native_fmod_output", v);
      ApplyCvar(config, "crimson_guest_native_audio_update", v);
    };
    rows.push_back(std::move(row));
  }

  // --- HARDWARE PROFILE RESET ---
  {
    MenuRow row;
    row.label = "RESET RECOMMENDED PROFILE";
    row.value = [] {
      native_renderer::forzatech_bridge::NativeRenderUiSnapshot rs{};
      native_renderer::forzatech_bridge::GetNativeRenderUiSnapshot(rs);
#if defined(__ANDROID__)
      const auto hw = platform::ProbeActiveGpu(true, rs.device_name, rs.vram_budget_bytes);
#else
      const auto hw = platform::ProbeActiveGpu(false, rs.device_name, rs.vram_budget_bytes);
#endif
      return std::string(platform::RecommendHardwarePreset(hw).tier_label);
    };
    row.activate = [&config] {
      native_renderer::forzatech_bridge::NativeRenderUiSnapshot rs{};
      native_renderer::forzatech_bridge::GetNativeRenderUiSnapshot(rs);
#if defined(__ANDROID__)
      const auto hw = platform::ProbeActiveGpu(true, rs.device_name, rs.vram_budget_bytes);
#else
      const auto hw = platform::ProbeActiveGpu(false, rs.device_name, rs.vram_budget_bytes);
#endif
      platform::ApplyHardwarePresetNow(platform::RecommendHardwarePreset(hw), config);
    };
    rows.push_back(std::move(row));
  }

  if (services.quit) {
    MenuRow row;
#if defined(__ANDROID__)
    row.label = "RETURN TO LAUNCHER / EXIT";
#else
    row.label = "QUIT TO DESKTOP";
#endif
    row.activate = std::move(services.quit);
    rows.push_back(std::move(row));
  }

  return std::make_unique<MenuScreen>("CRIMSON SHIFT SETTINGS", std::move(rows));
}

}  // namespace crimson::ui
