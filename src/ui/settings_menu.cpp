// Crimson Shift - Full Multi-Tab F6 Settings Menu (Wave P5).
// DISPLAY, GRAPHICS (all 15 ABI v30 fields), AUDIO (ABI v10), CONTROLS (360 Hz Wheel/FFB +
// Head-Tracking), PROFILE (Gamertag/Language/Save Backups/Save Sync), GAMEPLAY (Hor+/Skips/HUD),
// and PHOTO EXPORT.

#include "ui/settings_menu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <rex/cvar.h>

#include "hud_toggle.h"
#include "native_audio/forzatech_audio_bridge.h"
#include "native_renderer/forzatech_bridge/forzatech_bridge.h"
#include "platform/hardware_profile.h"
#include "save_backups.h"
#include "save_sync.h"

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

bool HasAvailableLsfg(const std::vector<rex::ui::UpscalerInfo>& frame_generators) {
  for (const auto& fg : frame_generators) {
    if (fg.available && (fg.id == "lsfg" || fg.name == "lsfg" ||
                         fg.name.find("Lossless") != std::string::npos)) {
      return true;
    }
  }
  return false;
}

MenuRow BoolRow(config::HostConfig& cfg, std::string label, const char* cvar,
                std::function<void(bool)> on_change = {}) {
  MenuRow row;
  row.label = std::move(label);
  row.value = [cvar] { return Live(cvar) == "true" ? "ON" : "OFF"; };
  row.adjust = [&cfg, cvar, on_change = std::move(on_change)](int) {
    const bool next = Live(cvar) != "true";
    ApplyCvar(cfg, cvar, next ? "true" : "false");
    if (on_change) on_change(next);
  };
  return row;
}

MenuRow EnumU32Row(config::HostConfig& cfg, std::string label, const char* cvar,
                   std::vector<std::string> labels, uint32_t offset = 0u) {
  MenuRow row;
  row.label = std::move(label);
  row.value = [cvar, labels, offset] {
    const int raw = std::atoi(Live(cvar).c_str());
    const int idx = std::clamp(raw - int(offset), 0, int(labels.size()) - 1);
    return labels[size_t(idx)];
  };
  row.adjust = [&cfg, cvar, n = labels.size(), offset](int dir) {
    const int raw = std::atoi(Live(cvar).c_str());
    int idx = std::clamp(raw - int(offset), 0, int(n) - 1);
    idx = (idx + (dir >= 0 ? 1 : int(n) - 1)) % int(n);
    ApplyCvar(cfg, cvar, std::to_string(uint32_t(idx) + offset));
  };
  return row;
}

MenuRow GainPctRow(config::HostConfig& cfg, std::string label, const char* cvar, double max_gain,
                   std::function<void()> on_change = {}) {
  MenuRow row;
  row.label = std::move(label);
  row.value = [cvar] {
    const double v = std::atof(Live(cvar).c_str());
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%d%%", int(std::lround(v * 100.0)));
    return std::string(buf);
  };
  row.adjust = [&cfg, cvar, max_gain, on_change = std::move(on_change)](int dir) {
    double v = std::atof(Live(cvar).c_str());
    v = std::clamp(std::round((v + (dir >= 0 ? 0.05 : -0.05)) * 20.0) / 20.0, 0.0, max_gain);
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%.2f", v);
    ApplyCvar(cfg, cvar, buf);
    if (on_change) on_change();
  };
  return row;
}

class SettingsPages : public std::enable_shared_from_this<SettingsPages> {
 public:
  SettingsPages(hostui::HostUi& host_ui, config::HostConfig& config, SettingsServices services)
      : host_ui_(host_ui), config_(config), services_(std::move(services)) {}

  std::unique_ptr<MenuScreen> Root() {
    std::vector<MenuRow> rows;
    rows.push_back(PageRow("DISPLAY", &SettingsPages::Display));
    rows.push_back(PageRow("GRAPHICS", &SettingsPages::Graphics));
    rows.push_back(PageRow("AUDIO", &SettingsPages::Audio));
    rows.push_back(PageRow("CONTROLS", &SettingsPages::Controls));
    rows.push_back(PageRow("PROFILE", &SettingsPages::Profile));
    rows.push_back(PageRow("GAMEPLAY", &SettingsPages::Gameplay));
    rows.push_back(PageRow("PHOTO EXPORT", &SettingsPages::PhotoExport));
    if (services_.quit) {
      MenuRow quit;
      quit.label = "QUIT TO DESKTOP";
      quit.activate = services_.quit;
      rows.push_back(std::move(quit));
    }
    auto screen = std::make_unique<MenuScreen>("CRIMSON SHIFT SETTINGS", std::move(rows));
    screen->set_body("Forza Motorsport 4 (TU4) — Native ForzaTech Vulkan 1.3 (ABI v30 / Audio v10)");
    return screen;
  }

 private:
  MenuRow PageRow(std::string label, std::unique_ptr<MenuScreen> (SettingsPages::*fn)()) {
    MenuRow row;
    row.label = std::move(label);
    row.value = [] { return ">"; };
    auto self = shared_from_this();
    row.activate = [self, fn] { self->host_ui_.Push((self.get()->*fn)()); };
    return row;
  }

  std::unique_ptr<MenuScreen> Display() {
    std::vector<MenuRow> rows;
    rows.push_back(BoolRow(config_, "FULLSCREEN", "fullscreen"));
    rows.push_back(BoolRow(config_, "V-SYNC", "vsync"));
    {
      static constexpr int kFpsLimits[] = {0, 30, 60, 120, 144, 240};
      MenuRow row;
      row.label = "FPS LIMIT";
      row.value = [] {
        const int cur = std::atoi(Live("host_present_fps_limit").c_str());
        return cur <= 0 ? std::string("UNCAPPED") : (std::to_string(cur) + " FPS");
      };
      row.adjust = [this](int dir) {
        const int cur = std::atoi(Live("host_present_fps_limit").c_str());
        int idx = 0;
        for (int i = 0; i < 6; ++i)
          if (kFpsLimits[i] == cur) idx = i;
        idx = (idx + (dir >= 0 ? 1 : 5)) % 6;
        ApplyCvar(config_, "host_present_fps_limit", std::to_string(kFpsLimits[idx]));
      };
      rows.push_back(std::move(row));
    }
    rows.push_back(BoolRow(config_, "WINDOWS HDR", "crimson_display_hdr",
                           [this](bool on) {
                             if (services_.set_windows_hdr) services_.set_windows_hdr(on);
                           }));
    rows.push_back(BoolRow(config_, "NON-16:9 HOR+ FOV", "crimson_shift_hor_plus"));

    // Temporal / spatial upscalers (DLSS, FSR 2/3/4, XeSS, SGSR2, TAA, CAS, Bilinear)
    {
      std::vector<std::string> ids;
      if (services_.upscalers) {
        for (const auto& u : services_.upscalers()) {
          if (u.available && !u.id.empty()) ids.push_back(u.id);
          else if (u.available && !u.name.empty()) ids.push_back(u.name);
        }
      }
      if (ids.empty()) ids = {"bilinear", "cas", "fsr", "sgsr2", "fsr3", "dlss", "xess"};
      MenuRow row;
      row.label = "UPSCALER";
      row.value = [] {
        const std::string cur = Live("present_effect");
        return cur.empty() ? std::string("bilinear") : cur;
      };
      row.adjust = [this, ids](int dir) {
        const std::string cur = Live("present_effect");
        size_t idx = 0;
        for (size_t i = 0; i < ids.size(); ++i)
          if (ids[i] == cur) idx = i;
        idx = (idx + (dir >= 0 ? 1u : (ids.size() - 1u))) % ids.size();
        ApplyCvar(config_, "present_effect", ids[idx], true);
      };
      rows.push_back(std::move(row));
    }

    // Frame Generation (MVFG + Steam Lossless Scaling ONLY when installed on Steam)
    const auto fgs = services_.frame_generators ? services_.frame_generators()
                                                : std::vector<rex::ui::UpscalerInfo>{};
    if (!fgs.empty()) {
      std::vector<std::string> fg_ids = {"off"};
      for (const auto& fg : fgs) {
        if (!fg.available) continue;
        const std::string key = !fg.id.empty() ? fg.id : fg.name;
        if (!key.empty()) fg_ids.push_back(key);
      }
      MenuRow row;
      row.label = "FRAME GENERATION";
      row.value = [] {
        const std::string cur = Live("present_frame_generation");
        return cur.empty() ? std::string("off") : cur;
      };
      row.adjust = [this, fg_ids](int dir) {
        const std::string cur = Live("present_frame_generation");
        size_t idx = 0;
        for (size_t i = 0; i < fg_ids.size(); ++i)
          if (fg_ids[i] == cur) idx = i;
        idx = (idx + (dir >= 0 ? 1u : (fg_ids.size() - 1u))) % fg_ids.size();
        ApplyCvar(config_, "present_frame_generation", fg_ids[idx], true);
      };
      rows.push_back(std::move(row));
      if (HasAvailableLsfg(fgs)) {
        rows.push_back(BoolRow(config_, "LSFG PERFORMANCE MODE", "present_lsfg_performance"));
        rows.push_back(BoolRow(config_, "LSFG FP16 SHADERS", "present_lsfg_fp16"));
      }
    }

    {
      static constexpr int kScales[7] = {50, 67, 75, 85, 100, 125, 150};
      MenuRow row;
      row.label = "RENDER SCALE";
      row.value = [] {
        const int cur = std::atoi(Live("crimson_native_render_scale_pct").c_str());
        return std::to_string(cur > 0 ? cur : 100) + "%";
      };
      row.adjust = [this](int dir) {
        const int cur = std::atoi(Live("crimson_native_render_scale_pct").c_str());
        int idx = 4;
        for (int i = 0; i < 7; ++i)
          if (kScales[i] == cur) idx = i;
        idx = (idx + (dir >= 0 ? 1 : 6)) % 7;
        ApplyCvar(config_, "crimson_native_render_scale_pct", std::to_string(kScales[idx]));
      };
      rows.push_back(std::move(row));
    }

    return std::make_unique<MenuScreen>("DISPLAY", std::move(rows));
  }

  std::unique_ptr<MenuScreen> Graphics() {
    std::vector<MenuRow> rows;
    {
      MenuRow row;
      row.label = "RENDERER";
      row.value = [] {
        return Live("crimson_native_renderer") == "native" ? "NATIVE FORZATECH" : "XENOS (LEGACY)";
      };
      row.adjust = [this](int) {
        const bool next_native = Live("crimson_native_renderer") != "native";
        ApplyCvar(config_, "crimson_native_renderer", next_native ? "native" : "xenos", true);
      };
      rows.push_back(std::move(row));
    }
    rows.push_back(EnumU32Row(
        config_, "XENOS BYPASS STAGE", "crimson_native_renderer_bypass_stage",
        {"0 (OFF)", "1 (SCENE)", "2 (WORLD)", "3 (HYBRID)", "4 (RACE ZERO)", "5 (FULL ZERO)"}));
    rows.push_back(EnumU32Row(config_, "QUALITY PRESET", "crimson_native_renderer_quality",
                              {"LOW", "MEDIUM", "HIGH", "ULTRA", "RETAIL PURE", "CUSTOM",
                               "NEXT-GEN"}));
    {
      static constexpr int kMsaa[3] = {1, 2, 4};
      MenuRow row;
      row.label = "MSAA";
      row.value = [] {
        const int cur = std::atoi(Live("crimson_native_renderer_msaa").c_str());
        return std::to_string(cur > 0 ? cur : 4) + "x";
      };
      row.adjust = [this](int dir) {
        const int cur = std::atoi(Live("crimson_native_renderer_msaa").c_str());
        int idx = 2;
        for (int i = 0; i < 3; ++i)
          if (kMsaa[i] == cur) idx = i;
        idx = (idx + (dir >= 0 ? 1 : 2)) % 3;
        ApplyCvar(config_, "crimson_native_renderer_msaa", std::to_string(kMsaa[idx]));
      };
      rows.push_back(std::move(row));
    }
    {
      static constexpr int kShadows[4] = {0, 1024, 2048, 4096};
      MenuRow row;
      row.label = "SHADOW RESOLUTION";
      row.value = [] {
        const int cur = std::atoi(Live("crimson_native_renderer_shadow_size").c_str());
        return cur <= 0 ? std::string("OFF") : (std::to_string(cur) + "px");
      };
      row.adjust = [this](int dir) {
        const int cur = std::atoi(Live("crimson_native_renderer_shadow_size").c_str());
        int idx = 2;
        for (int i = 0; i < 4; ++i)
          if (kShadows[i] == cur) idx = i;
        idx = (idx + (dir >= 0 ? 1 : 3)) % 4;
        ApplyCvar(config_, "crimson_native_renderer_shadow_size", std::to_string(kShadows[idx]));
      };
      rows.push_back(std::move(row));
    }
    rows.push_back(
        EnumU32Row(config_, "SHADOW CASCADES", "crimson_native_renderer_shadow_cascades",
                   {"2 CASCADES", "3 CASCADES"}, 2u));

    // All 15 ABI v30 granular graphics fields:
    rows.push_back(EnumU32Row(config_, "VRS SHADING RATE", "crimson_native_vrs", {"OFF", "ON"}));
    rows.push_back(EnumU32Row(config_, "HDR AA RESOLVE", "crimson_native_hdr_aa",
                              {"LINEAR MSAA", "TONEMAP MSAA", "TAA", "UPSCALER NATIVE AA"}));
    rows.push_back(EnumU32Row(config_, "RAY TRACING MODE", "crimson_native_rt_mode",
                              {"OFF", "HYBRID", "PATHTRACE"}));
    rows.push_back(EnumU32Row(config_, "RT BOUNCES", "crimson_native_rt_bounces",
                              {"1", "2", "3", "4"}, 1u));
    rows.push_back(EnumU32Row(config_, "RT SAMPLES / PIXEL", "crimson_native_rt_spp",
                              {"1 SPP", "2 SPP", "3 SPP", "4 SPP"}, 1u));
    rows.push_back(BoolRow(config_, "RT DENOISER", "crimson_native_rt_denoise"));
    rows.push_back(EnumU32Row(config_, "WEATHER QUALITY", "crimson_native_weather_quality",
                              {"OFF", "WETNESS", "PUDDLES", "FULL RAIN"}));
    rows.push_back(EnumU32Row(config_, "WEATHER PRESET", "crimson_native_weather_preset",
                              {"DRY", "DYNAMIC", "OVERCAST", "RAIN", "STORM"}));
    rows.push_back(EnumU32Row(config_, "ATMOSPHERE", "crimson_native_atmosphere_quality",
                              {"RETAIL", "RAYLEIGH-MIE", "FULL"}));
    rows.push_back(EnumU32Row(config_, "CLOUD SHADOWS", "crimson_native_cloud_shadows",
                              {"OFF", "SINGLE LAYER", "DUAL LAYER"}));
    rows.push_back(EnumU32Row(config_, "PBR / IBL", "crimson_native_pbr_ibl_quality",
                              {"RETAIL", "SPEC AA + FRESNEL", "DUAL CLEARCOAT"}));
    rows.push_back(EnumU32Row(config_, "FOLIAGE", "crimson_native_foliage_quality",
                              {"RETAIL", "BACKLIT SSS", "SSS + WIND"}));
    rows.push_back(EnumU32Row(config_, "BLOOM & GRADING", "crimson_native_bloom_grading",
                              {"RETAIL", "DUAL-BAND HUE CAP", "FULL"}));
    rows.push_back(EnumU32Row(config_, "HEADLIGHT SHADOWS", "crimson_native_headlight_shadows",
                              {"OFF", "PLAYER ONLY", "PLAYER + NEAREST"}));
    rows.push_back(
        EnumU32Row(config_, "WATER QUALITY", "crimson_native_water_quality", {"RETAIL", "ENHANCED"}));
    rows.push_back(
        EnumU32Row(config_, "SSAO", "crimson_native_ssao", {"OFF", "LOW", "MEDIUM", "HIGH"}));
    rows.push_back(EnumU32Row(config_, "SSR REFLECTIONS", "crimson_native_ssr",
                              {"OFF", "LOW", "HIGH"}));
    rows.push_back(EnumU32Row(config_, "VOLUMETRIC FOG", "crimson_native_volumetric_fog",
                              {"OFF", "LOW", "HIGH"}));
    rows.push_back(EnumU32Row(config_, "TONEMAPPER", "crimson_native_tonemapper",
                              {"HABLE", "ACES", "AGX", "REINHARD"}));

    {
      MenuRow row;
      row.label = "RECOMMENDED DEFAULTS";
      row.value = [] { return "APPLY"; };
      row.activate = [this] {
#if defined(__ANDROID__)
        const auto gpu = platform::ProbeActiveGpu(true);
#else
        const auto gpu = platform::ProbeActiveGpu(false);
#endif
        platform::ApplyRecommendedDefaultsIfUnset(platform::RecommendHardwarePreset(gpu), config_,
                                                  true);
      };
      rows.push_back(std::move(row));
    }
    {
      MenuRow row;
      row.label = "TRIM GPU CACHES";
      row.value = [] { return "RUN"; };
      row.activate = [] { native_renderer::forzatech_bridge::TrimRenderCaches(); };
      rows.push_back(std::move(row));
    }
    return std::make_unique<MenuScreen>("GRAPHICS", std::move(rows));
  }

  std::unique_ptr<MenuScreen> Audio() {
    auto apply = [] { native_audio::forzatech_audio_bridge::ApplyHostAudioSettings(); };
    std::vector<MenuRow> rows;
    rows.push_back(BoolRow(config_, "NATIVE FORZATECH AUDIO", "crimson_native_audio"));
    rows.push_back(GainPctRow(config_, "MASTER VOLUME", "crimson_audio_master_gain", 1.0, apply));
    rows.push_back(BoolRow(config_, "MUTE", "crimson_audio_mute", [apply](bool) { apply(); }));
    rows.push_back(BoolRow(config_, "FULL DYNAMIC RANGE", "crimson_audio_full_dynamic_range",
                           [apply](bool) { apply(); }));
    rows.push_back(GainPctRow(config_, "PLAYER ENGINE", "crimson_audio_engine_gain", 1.5, apply));
    rows.push_back(GainPctRow(config_, "OPPONENT CARS", "crimson_audio_opponents_gain", 1.5, apply));
    rows.push_back(GainPctRow(config_, "TYRES & SURFACE", "crimson_audio_tyres_gain", 1.5, apply));
    rows.push_back(GainPctRow(config_, "WIND & AERO", "crimson_audio_wind_gain", 1.5, apply));
    rows.push_back(GainPctRow(config_, "AMBIENCE & CROWD", "crimson_audio_ambience_gain", 1.5, apply));
    rows.push_back(GainPctRow(config_, "MUSIC & SOUNDTRACK", "crimson_audio_music_gain", 1.5, apply));
    return std::make_unique<MenuScreen>("AUDIO", std::move(rows));
  }

  std::unique_ptr<MenuScreen> Controls() {
    std::vector<MenuRow> rows;
    rows.push_back(BoolRow(config_, "DIRECT-DRIVE RAW WHEEL", "crimson_wheel_raw_direct_drive"));
    {
      static constexpr int kRots[6] = {180, 270, 360, 540, 900, 1080};
      MenuRow row;
      row.label = "WHEEL ROTATION";
      row.value = [] {
        const int cur = std::atoi(Live("crimson_wheel_rotation_deg").c_str());
        return std::to_string(cur > 0 ? cur : 900) + " DEG";
      };
      row.adjust = [this](int dir) {
        const int cur = std::atoi(Live("crimson_wheel_rotation_deg").c_str());
        int idx = 4;
        for (int i = 0; i < 6; ++i)
          if (kRots[i] == cur) idx = i;
        idx = (idx + (dir >= 0 ? 1 : 5)) % 6;
        ApplyCvar(config_, "crimson_wheel_rotation_deg", std::to_string(kRots[idx]));
      };
      rows.push_back(std::move(row));
    }
    rows.push_back(GainPctRow(config_, "FFB GAIN", "crimson_wheel_ffb_gain", 2.0));
    rows.push_back(GainPctRow(config_, "FFB DAMPER", "crimson_wheel_ffb_damper", 1.0));
    rows.push_back(BoolRow(config_, "INVERT FFB POLARITY", "crimson_wheel_ffb_invert"));
    rows.push_back(BoolRow(config_, "COCKPIT HEAD TRACKING", "head_tracking"));
    {
      static constexpr const char* kInv[4] = {"", "yaw", "pitch", "yaw,pitch"};
      MenuRow row;
      row.label = "HEAD TRACKING INVERT";
      row.value = [] {
        const std::string cur = Live("head_tracking_invert");
        return cur.empty() ? std::string("NONE") : cur;
      };
      row.adjust = [this](int dir) {
        const std::string cur = Live("head_tracking_invert");
        int idx = 0;
        for (int i = 0; i < 4; ++i)
          if (cur == kInv[i]) idx = i;
        idx = (idx + (dir >= 0 ? 1 : 3)) % 4;
        ApplyCvar(config_, "head_tracking_invert", kInv[idx], true);
      };
      rows.push_back(std::move(row));
    }
    auto screen = std::make_unique<MenuScreen>("CONTROLS", std::move(rows));
    screen->set_body(
        "Hotkeys: F5 Renderer | F6 Settings | F7 Frame Inspector | F8 Save Photo | F10 HUD | F12 Dual Capture");
    return screen;
  }

  std::unique_ptr<MenuScreen> Profile() {
    std::vector<MenuRow> rows;
    {
      MenuRow row;
      row.label = "GAMERTAG";
      row.value = [] {
        const std::string name = Live("xam_user_name");
        return name.empty() ? std::string("Player") : name;
      };
      row.enabled = [] { return false; };
      rows.push_back(std::move(row));
    }
    {
      static constexpr std::pair<const char*, int> kLangs[] = {
          {"ENGLISH", 1},    {"JAPANESE", 2},   {"GERMAN", 3},   {"FRENCH", 4},
          {"SPANISH", 5},    {"ITALIAN", 6},    {"KOREAN", 7},   {"CHINESE", 8},
          {"PORTUGUESE", 9}, {"POLISH", 11},    {"RUSSIAN", 12},
      };
      MenuRow row;
      row.label = "LANGUAGE (RESTART)";
      row.value = [] {
        const int cur = std::atoi(Live("user_language").c_str());
        for (const auto& [name, id] : kLangs)
          if (id == cur) return std::string(name);
        return std::string("ENGLISH");
      };
      row.adjust = [this](int dir) {
        const int cur = std::atoi(Live("user_language").c_str());
        constexpr int kN = int(sizeof(kLangs) / sizeof(kLangs[0]));
        int idx = 0;
        for (int i = 0; i < kN; ++i)
          if (kLangs[i].second == cur) idx = i;
        idx = (idx + (dir >= 0 ? 1 : kN - 1)) % kN;
        ApplyCvar(config_, "user_language", std::to_string(kLangs[idx].second));
      };
      rows.push_back(std::move(row));
    }
    if (services_.save_backups) {
      rows.push_back(PageRow("SAVE BACKUPS", &SettingsPages::SaveBackupsPage));
    }
    if (services_.save_sync) {
      rows.push_back(PageRow("SAVE SYNC", &SettingsPages::SaveSyncPage));
    }
    return std::make_unique<MenuScreen>("PROFILE", std::move(rows));
  }

  std::unique_ptr<MenuScreen> SaveBackupsPage() {
    std::vector<MenuRow> rows;
    if (services_.save_backups) {
      if (services_.save_backups->RestorePending()) {
        MenuRow cancel;
        cancel.label = "CANCEL SCHEDULED RESTORE";
        cancel.activate = [this] { services_.save_backups->CancelRestore(); };
        rows.push_back(std::move(cancel));
      }
      for (const auto& slot : services_.save_backups->List()) {
        MenuRow row;
        row.label = slot.name;
        row.value = [bytes = slot.bytes] { return std::to_string(bytes >> 10) + " KB"; };
        row.activate = [this, name = slot.name] {
          services_.save_backups->ScheduleRestore(name);
        };
        rows.push_back(std::move(row));
      }
    }
    if (rows.empty()) {
      MenuRow empty;
      empty.label = "NO BACKUP SLOTS YET";
      empty.enabled = [] { return false; };
      rows.push_back(std::move(empty));
    }
    auto screen = std::make_unique<MenuScreen>("SAVE BACKUPS", std::move(rows));
    screen->set_body("Select a backup slot to restore at next launch (current save backed up first).");
    return screen;
  }

  std::unique_ptr<MenuScreen> SaveSyncPage() {
    std::vector<MenuRow> rows;
    if (services_.save_sync) {
      MenuRow status;
      status.label = "LAST EXPORT UTC";
      status.value = [this] {
        const std::string t = services_.save_sync->LastExportUtc();
        return t.empty() ? std::string("NEVER") : t;
      };
      status.enabled = [] { return false; };
      rows.push_back(std::move(status));
      for (const auto& r : services_.save_sync->Remotes()) {
        MenuRow row;
        row.label = r.device_name.empty() ? r.device_id : r.device_name;
        row.value = [t = r.written_utc] { return t; };
        row.activate = [this, id = r.device_id] { services_.save_sync->ScheduleImport(id); };
        rows.push_back(std::move(row));
      }
    }
    return std::make_unique<MenuScreen>("SAVE SYNC", std::move(rows));
  }

  std::unique_ptr<MenuScreen> Gameplay() {
    std::vector<MenuRow> rows;
    rows.push_back(BoolRow(config_, "SKIP COPYRIGHT SPLASH", "crimson_shift_skip_copyright_screen"));
    rows.push_back(BoolRow(config_, "SKIP OPENING FMVS", "crimson_shift_skip_intro_fmv"));
    rows.push_back(BoolRow(config_, "ALLOW SKIPPING ALL FMVS", "crimson_shift_allow_fmv_skip"));
    {
      MenuRow row;
      row.label = "SKIP LOADING MIN TIMER";
      row.value = [] {
        return Live("crimson_shift_loading_screen_minimum") != "true" ? "ON" : "OFF";
      };
      row.adjust = [this](int) {
        const bool cur_min = Live("crimson_shift_loading_screen_minimum") == "true";
        ApplyCvar(config_, "crimson_shift_loading_screen_minimum", cur_min ? "false" : "true");
      };
      rows.push_back(std::move(row));
    }
    rows.push_back(
        BoolRow(config_, "AUTO-START CAREER", "crimson_shift_auto_start_single_player"));
    {
      MenuRow row;
      row.label = "HIDE RACE HUD (F10)";
      row.value = [] { return hud::IsHidden() ? "HIDDEN" : "VISIBLE"; };
      row.adjust = [](int) { hud::Toggle(); };
      rows.push_back(std::move(row));
    }
    rows.push_back(BoolRow(config_, "DISABLE WINDOWS ECOQOS", "crimson_shift_disable_eco_qos"));
    rows.push_back(BoolRow(config_, "FORZA DASH UDP TELEMETRY", "crimson_forza_dash_enabled"));
    return std::make_unique<MenuScreen>("GAMEPLAY", std::move(rows));
  }

  std::unique_ptr<MenuScreen> PhotoExport() {
    std::vector<MenuRow> rows;
    if (services_.save_photo) {
      MenuRow row;
      row.label = "SAVE CLEAN PHOTO PNG (F8)";
      row.value = [] { return "CAPTURE"; };
      row.activate = [this] {
        host_ui_.Close();
        services_.save_photo();
      };
      rows.push_back(std::move(row));
    }
    if (services_.capture_dual_pair) {
      MenuRow row;
      row.label = "CAPTURE DUAL ORACLE PAIR (F12)";
      row.value = [] { return "CAPTURE"; };
      row.activate = [this] {
        host_ui_.Close();
        services_.capture_dual_pair();
      };
      rows.push_back(std::move(row));
    }
    auto screen = std::make_unique<MenuScreen>("PHOTO EXPORT", std::move(rows));
    screen->set_body("Saves clean guest output PNGs to <user_data_root>/photos/.");
    return screen;
  }

  hostui::HostUi& host_ui_;
  config::HostConfig& config_;
  SettingsServices services_;
};

}  // namespace

std::unique_ptr<MenuScreen> CreateSettingsMenu(hostui::HostUi& host_ui, config::HostConfig& config,
                                               SettingsServices services) {
  config.Load();
  auto pages = std::make_shared<SettingsPages>(host_ui, config, std::move(services));
  return pages->Root();
}

}  // namespace crimson::ui
