#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace crimson::config {
class HostConfig;
}

namespace crimson::platform {

struct HardwareGpuInfo {
  std::string device_name;
  uint32_t vendor_id = 0;
  uint32_t device_id = 0;
  bool is_discrete = false;
  bool is_android = false;
  bool is_mobile = false;
  uint64_t vram_bytes = 0;
  bool has_dlss = false;
  bool has_fsr3 = false;
  bool has_sgsr2 = true;
};

enum class HardwareTier {
  kAndroidFlagship8Elite,
  kAndroidHighEnd,
  kAndroidMidLow,
  kDesktopUltra,
  kDesktopHigh,
  kPcHandheld,
};

struct HardwarePreset {
  HardwareTier tier = HardwareTier::kDesktopHigh;
  const char* tier_id = "desktop_high";
  const char* tier_label = "DESKTOP HIGH";
  std::vector<std::pair<std::string, std::string>> settings;
};

HardwareGpuInfo ProbeActiveGpu(bool is_android_build, std::string_view device_name_hint = "",
                               uint64_t vram_bytes_hint = 0u);

HardwarePreset RecommendHardwarePreset(const HardwareGpuInfo& gpu);

size_t ApplyRecommendedDefaultsIfUnset(const HardwarePreset& preset, config::HostConfig& config,
                                       bool config_created);

void ApplyHardwarePresetNow(const HardwarePreset& preset, config::HostConfig& config);

}  // namespace crimson::platform
