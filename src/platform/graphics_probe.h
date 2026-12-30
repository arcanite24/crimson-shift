#pragma once

#include <cstdint>
#include <string>

namespace crimson::platform {

struct PrimaryGpuProbe {
  std::string name;
  uint64_t vram_bytes = 0u;
  uint32_t vendor_id = 0u;
  uint32_t device_id = 0u;
  bool discrete = false;
};

// Fast (<2 ms) OS-native active GPU probe (DXGI on Windows) returning the
// highest-VRAM hardware adapter name and dedicated VRAM bytes.
PrimaryGpuProbe QueryPrimaryGpuInfo();

// Highest Vulkan API version of any physical device (VK_MAKE_VERSION), or 0.
uint32_t BestVulkanDeviceApiVersion();

// True if a Direct3D 11 hardware device can be created at feature level 11_0.
bool HasDirect3D11FeatureLevel11();

}  // namespace crimson::platform
