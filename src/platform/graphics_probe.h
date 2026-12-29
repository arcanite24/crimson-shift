#pragma once

#include <cstdint>

namespace crimson::platform {

// Highest Vulkan API version of any physical device (VK_MAKE_VERSION), or 0.
uint32_t BestVulkanDeviceApiVersion();

// True if a Direct3D 11 hardware device can be created at feature level 11_0.
bool HasDirect3D11FeatureLevel11();

}  // namespace crimson::platform
