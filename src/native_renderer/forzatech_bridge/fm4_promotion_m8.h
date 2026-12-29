#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace crimson::native_renderer::forzatech_bridge::fm4_promotion {

// =============================================================================
// Wave 5A (M8) Desktop Promotion, 300 ms Preset Debounce, Stage 4 PM4 IB
// Fast-Skip, Save-Variant `profile.toml` Tagging, and Retail WMV9 Verification.
// =============================================================================

inline constexpr uint64_t kPresetDebounceNs = 300'000'000ull;  // 300 ms debounce

struct GraphicsPresetKey {
  uint8_t quality_preset = 4u;
  uint8_t msaa = 4u;
  uint32_t shadow_size = 2048u;
  uint8_t shadow_cascades = 3u;
  float anisotropy = 16.0f;
  bool strict_retail = false;
  uint64_t abi30_extra_hash = 0u;

  bool operator==(const GraphicsPresetKey& o) const {
    return quality_preset == o.quality_preset && msaa == o.msaa && shadow_size == o.shadow_size &&
           shadow_cascades == o.shadow_cascades && anisotropy == o.anisotropy &&
           strict_retail == o.strict_retail && abi30_extra_hash == o.abi30_extra_hash;
  }
  bool operator!=(const GraphicsPresetKey& o) const { return !(*this == o); }
};

// Pure 300 ms debounce state machine preventing rapid F6 preset cycling from stalling Vulkan.
struct PresetDebounceState {
  bool initialized = false;
  GraphicsPresetKey applied{};
  bool pending = false;
  GraphicsPresetKey pending_key{};
  uint64_t pending_since_ns = 0u;

  void Reset(const GraphicsPresetKey& initial) {
    initialized = true;
    applied = initial;
    pending = false;
    pending_key = initial;
    pending_since_ns = 0u;
  }

  // Returns true iff a changed preset has remained stable for >= debounce_ns and should now
  // be committed via shift_render_set_graphics().
  bool PollShouldApply(const GraphicsPresetKey& desired, uint64_t now_ns,
                       uint64_t debounce_ns = kPresetDebounceNs) {
    if (!initialized) {
      Reset(desired);
      return false;
    }
    if (desired == applied) {
      pending = false;
      return false;
    }
    if (!pending || desired != pending_key) {
      pending = true;
      pending_key = desired;
      pending_since_ns = now_ns;
      return false;
    }
    if (now_ns >= pending_since_ns && (now_ns - pending_since_ns) >= debounce_ns) {
      applied = pending_key;
      pending = false;
      return true;
    }
    return false;
  }
};

// Stage 4 PM4 IB fast-skip policy: skips guest 3D display lists and direct draws ONLY when
// Native ForzaTech Stage 2+/3+ is active in normal gameplay (never during compare=1..3!).
inline bool ShouldFastSkipStage4Pm4Ib(bool native_active, bool bypass_active,
                                      uint32_t bypass_stage, uint32_t min_stage,
                                      uint32_t compare_mode) {
  if (!native_active || !bypass_active) return false;
  if (compare_mode >= 1u && compare_mode <= 3u) return false;
  return bypass_stage >= min_stage;
}

// Verified list of all 9 retail Forza Motorsport 4 Disc 1 WMV9 videos.
inline constexpr std::array<std::string_view, 9> kRetailFm4WmvAssets = {
    "IE_Welcome_Video.wmv",
    "LoadingAnim.wmv",
    "LoadingAnim2.wmv",
    "loadinganim_BLK.wmv",
    "Photosensitive.wmv",
    "Saving.wmv",
    "dolby_corona_intro.wmv",
    "forza_intro.wmv",
    "t10_ms_combined.wmv",
};

struct WmvAuditResult {
  uint32_t expected = 9u;
  uint32_t found = 0u;
};

inline WmvAuditResult AuditRetailFm4WmvAssets(const std::filesystem::path& disc_root) {
  WmvAuditResult res{};
  res.expected = static_cast<uint32_t>(kRetailFm4WmvAssets.size());
  if (disc_root.empty()) return res;
  std::error_code ec;
  const std::filesystem::path video_dir = disc_root / "Media" / "Video";
  for (std::string_view name : kRetailFm4WmvAssets) {
    if (std::filesystem::is_regular_file(video_dir / name, ec) ||
        std::filesystem::is_regular_file(disc_root / "media" / "video" / name, ec)) {
      ++res.found;
    }
  }
  if (res.found == 0u && std::filesystem::is_directory(disc_root, ec)) {
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             disc_root, std::filesystem::directory_options::skip_permission_denied, ec)) {
      if (!entry.is_regular_file(ec)) continue;
      const std::string fn = entry.path().filename().string();
      for (std::string_view name : kRetailFm4WmvAssets) {
        if (fn == name) {
          ++res.found;
          break;
        }
      }
    }
  }
  return res;
}

// Writes `profile.toml` save-variant metadata under `user_data_root` so saves record the
// active FM4 TU4 runtime variant cleanly (matches Pinyon Shift save-variant tagging).
inline bool WriteProfileSaveVariantTag(const std::filesystem::path& user_data_root,
                                       std::string_view renderer, uint32_t bypass_stage,
                                       uint32_t quality_preset, bool native_audio,
                                       std::string_view hardware_tier, uint32_t wmv_found) {
  if (user_data_root.empty()) return false;
  std::error_code ec;
  std::filesystem::create_directories(user_data_root, ec);
  const std::filesystem::path p = user_data_root / "profile.toml";
  std::ofstream out(p, std::ios::trunc);
  if (!out) return false;
  out << "# Crimson Shift FM4 TU4 save-variant tag\n"
      << "title = \"fm4_tu4\"\n"
      << "title_id = \"0x4D530910\"\n"
      << "media_id = \"0x26FF1101\"\n"
      << "version = \"0.0.4.8\"\n"
      << "renderer = \"" << renderer << "\"\n"
      << "bypass_stage = " << bypass_stage << "\n"
      << "quality_preset = " << quality_preset << "\n"
      << "native_audio = " << (native_audio ? "true" : "false") << "\n"
      << "hardware_tier = \"" << hardware_tier << "\"\n"
      << "wmv9_assets_verified = " << wmv_found << "\n";
  return bool(out);
}

}  // namespace crimson::native_renderer::forzatech_bridge::fm4_promotion
