#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include <shift/forzatech_render_api.h>

static_assert(SHIFT_FORZATECH_RENDER_ABI_VERSION >= 26u,
              "crimson-shift requires ForzaTech Render ABI v26+ (SHIFT_TITLE_FM4)");

namespace crimson::native_renderer::forzatech_bridge {

// Forwards verified borrowed Vulkan device feature bits from ShiftGlue's
// NativeVulkanDeviceInfo::enabled_feature_bits into ShiftBorrowedVulkanDesc::enabled_features.
// Ensures SHIFT_VK_FEAT_DRAW_INDIRECT_COUNT is only advertised when
// SHIFT_VK_FEAT_GPU_DRIVEN is also present, and falls back to the baseline
// desktop feature set (anisotropy + BC + depth clamp) when ShiftGlue reports 0.
inline constexpr uint32_t ResolveFm4BorrowedVkFeatures(uint32_t device_enabled_feature_bits) {
  constexpr uint32_t kBaseline =
      SHIFT_VK_FEAT_SAMPLER_ANISOTROPY | SHIFT_VK_FEAT_BC_COMPRESSION | SHIFT_VK_FEAT_DEPTH_CLAMP;
  if (device_enabled_feature_bits == 0u) {
    return kBaseline;
  }
  uint32_t out = device_enabled_feature_bits;
  if ((out & SHIFT_VK_FEAT_GPU_DRIVEN) == 0u) {
    out &= ~SHIFT_VK_FEAT_DRAW_INDIRECT_COUNT;
  }
  return out;
}

// Resolves FM4's canonical Disc 2 STFS/unpacked content directory
// (<content_root>/0000000000000000/4D530910/00000002) and TU v4 disc001
// directory (<tu_root>/disc001) when callers pass parent roots.
inline std::filesystem::path ResolveFm4Disc2Path(const std::filesystem::path& configured_disc2) {
  if (configured_disc2.empty()) return {};
  std::error_code ec;
  const auto stfs_sub = configured_disc2 / "0000000000000000" / "4D530910" / "00000002";
  if (std::filesystem::is_directory(stfs_sub, ec)) {
    return stfs_sub;
  }
  return configured_disc2;
}

inline std::filesystem::path ResolveFm4TuPath(const std::filesystem::path& configured_tu) {
  if (configured_tu.empty()) return {};
  std::error_code ec;
  const auto disc001 = configured_tu / "disc001";
  if (std::filesystem::is_directory(disc001, ec)) {
    return disc001;
  }
  return configured_tu;
}

}  // namespace crimson::native_renderer::forzatech_bridge
