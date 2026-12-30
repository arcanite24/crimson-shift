#include "platform/hardware_profile.h"

#include <algorithm>
#include <cctype>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "config/host_config.h"

namespace crimson::platform {
namespace {

std::string LowerAscii(std::string_view s) {
  std::string out(s);
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

std::string StripQuotes(const std::string& lit) {
  if (lit.size() >= 2u && lit.front() == '"' && lit.back() == '"') {
    return lit.substr(1u, lit.size() - 2u);
  }
  return lit;
}

}  // namespace

HardwareGpuInfo ProbeActiveGpu(bool is_android_build, std::string_view device_name_hint,
                               uint64_t vram_bytes_hint) {
  HardwareGpuInfo info{};
  info.is_android = is_android_build;
  info.is_mobile = is_android_build;
  info.device_name = std::string(device_name_hint);
  info.vram_bytes = vram_bytes_hint;
  const std::string low = LowerAscii(info.device_name);
  if (!is_android_build) {
    info.is_discrete = (low.find("rtx") != std::string::npos ||
                        low.find("rx ") != std::string::npos ||
                        low.find("radeon") != std::string::npos ||
                        low.find("geforce") != std::string::npos ||
                        low.find("arc ") != std::string::npos || vram_bytes_hint >= (6ull << 30));
    info.has_dlss = (low.find("rtx") != std::string::npos);
    info.has_fsr3 = true;
  } else {
    info.is_discrete = false;
    info.has_sgsr2 = true;
  }
  return info;
}

HardwarePreset RecommendHardwarePreset(const HardwareGpuInfo& gpu) {
  HardwarePreset p{};
  const std::string low = LowerAscii(gpu.device_name);
  if (gpu.is_android || gpu.is_mobile) {
    // Android Odin 2 Portal / Adreno 7xx/8xx locked-60 fps defaults:
    // 1080p SGSR2 75%, Stage 4, Medium (quality=1), 1x MSAA, 60 fps cap.
    const bool flagship =
        (low.find("830") != std::string::npos || low.find("8 elite") != std::string::npos ||
         low.find("adreno 8") != std::string::npos);
    p.tier = flagship ? HardwareTier::kAndroidFlagship8Elite : HardwareTier::kAndroidHighEnd;
    p.tier_id = flagship ? "android_flagship" : "android_handheld_60";
    p.tier_label = flagship ? "ANDROID FLAGSHIP (60 FPS)" : "ANDROID HANDHELD (60 FPS)";
    p.settings = {
        {"crimson_native_renderer", "\"native\""},
        {"crimson_native_renderer_bypass_stage", "4"},
        {"crimson_native_renderer_quality", "1"},
        {"crimson_native_renderer_msaa", "1"},
        {"crimson_native_renderer_shadow_size", "1024"},
        {"crimson_native_renderer_shadow_cascades", "2"},
        {"crimson_native_anisotropy", "8.0"},
        {"crimson_native_render_scale_pct", "75"},
        {"present_effect", "\"sgsr2\""},
        {"host_present_fps_limit", "60"},
        {"crimson_native_audio", "true"},
        {"crimson_guest_native_fmod_output", "true"},
        {"crimson_guest_native_audio_update", "true"},
    };
    return p;
  }

  const bool handheld =
      (low.find("vangogh") != std::string::npos || low.find("z1") != std::string::npos ||
       low.find("780m") != std::string::npos || low.find("890m") != std::string::npos);
  if (handheld) {
    p.tier = HardwareTier::kPcHandheld;
    p.tier_id = "pc_handheld";
    p.tier_label = "PC HANDHELD (60 FPS)";
    p.settings = {
        {"crimson_native_renderer", "\"native\""},
        {"crimson_native_renderer_bypass_stage", "4"},
        {"crimson_native_renderer_quality", "2"},
        {"crimson_native_renderer_msaa", "2"},
        {"crimson_native_renderer_shadow_size", "1024"},
        {"crimson_native_renderer_shadow_cascades", "2"},
        {"crimson_native_anisotropy", "8.0"},
        {"crimson_native_render_scale_pct", "80"},
        {"present_effect", "\"fsr3\""},
        {"host_present_fps_limit", "60"},
        {"crimson_native_audio", "true"},
        {"crimson_guest_native_fmod_output", "true"},
        {"crimson_guest_native_audio_update", "true"},
    };
    return p;
  }

  const bool ultra = gpu.is_discrete && (gpu.vram_bytes == 0u || gpu.vram_bytes >= (10ull << 30));
  p.tier = ultra ? HardwareTier::kDesktopUltra : HardwareTier::kDesktopHigh;
  p.tier_id = ultra ? "desktop_ultra" : "desktop_high";
  p.tier_label = ultra ? "DESKTOP ULTRA (4K RETAIL PURE)" : "DESKTOP HIGH (RETAIL PURE)";
  p.settings = {
      {"crimson_native_renderer", "\"native\""},
      {"crimson_native_renderer_bypass_stage", "5"},
      {"crimson_native_renderer_quality", "4"},
      {"crimson_native_renderer_msaa", "2"},
      {"crimson_native_renderer_shadow_size", "2048"},
      {"crimson_native_renderer_shadow_cascades", "3"},
      {"crimson_native_anisotropy", "8.0"},
      {"crimson_native_render_scale_pct", "100"},
      {"host_present_fps_limit", "0"},
      {"vsync", "false"},
      {"crimson_guest_native_scene_cull", "true"},
      {"crimson_native_audio", "true"},
      {"crimson_guest_native_fmod_output", "true"},
      {"crimson_guest_native_audio_update", "true"},
  };
  return p;
}

size_t ApplyRecommendedDefaultsIfUnset(const HardwarePreset& preset, config::HostConfig& config,
                                       bool config_created) {
  size_t applied = 0u;
  for (const auto& [name, toml_val] : preset.settings) {
    if (rex::cvar::GetFlagSource(name) != rex::cvar::Source::kDefault) continue;
    const auto existing = config.Get(name);
    if (!config_created && existing.has_value() && !existing->empty()) continue;
    rex::cvar::SetFlagByName(name, StripQuotes(toml_val));
    if (config_created) config.Set(name, toml_val);
    ++applied;
  }
  if (config_created && applied > 0u) {
    config.Save();
  }
  if (applied > 0u) {
    REXLOG_INFO("HardwareProfile: applied {} recommended default(s) for tier '{}'", applied,
                preset.tier_id);
  }
  return applied;
}

void ApplyHardwarePresetNow(const HardwarePreset& preset, config::HostConfig& config) {
  for (const auto& [name, toml_val] : preset.settings) {
    rex::cvar::SetFlagByName(name, StripQuotes(toml_val));
    config.Set(name, toml_val);
  }
  config.Save();
  REXLOG_INFO("HardwareProfile: reset graphics settings to recommended tier '{}'", preset.tier_id);
}

}  // namespace crimson::platform
