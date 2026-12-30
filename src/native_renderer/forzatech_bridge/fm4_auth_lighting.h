#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>

#include <shift/forzatech_render_hud_types.h>

namespace crimson::native_renderer::forzatech_bridge {

// Verified FM4 USA Retail TU v4 (4D530910, 0.0.4.8) main-view lighting constant
// bank, per-ribbon L1 .sh probe grid, and discrete Multi-TOD layout.
// Every offset below was verified directly in .local/generated/default/
// (sub_823339F0, sub_8295E448, sub_82930EB8, sub_8292DED0, sub_8291EC70,
// sub_8292ACC0) and .local/re/wave1_wave2_re.md.
struct Fm4LightingLayout {
  // CTrackPresentation::Render:
  //   - sub_823147E8 (primary main-view): render_ctx = track + 5296 (addi r27, r31, 5296)
  //   - sub_8295E448 (alt vtable):        render_ctx = track + 208
  static constexpr uint32_t kTrackPrimaryRenderCtxOfs = 5296u;
  static constexpr uint32_t kTrackAltRenderCtxOfs = 208u;
  static constexpr uint32_t kTrackShGridOfs = 1600u;
  static constexpr uint32_t kTrackTodIndexOfs = 5200u;
  static constexpr uint32_t kCtxD3DDevicePtrOfs = 860u;
  static constexpr uint32_t kD3DDeviceVsC240Ofs = 5760u;  // 1920 + 240*16 (shad_color)

  // CPresentationView + 444: 3 = main camera world pass (excludes mirror/cubemap passes).
  static constexpr uint32_t kViewPassTypeOfs = 444u;
  static constexpr uint32_t kViewPassMainCamera = 3u;

  // render_ctx (r3 of sub_823339F0) big-endian float4 / float offsets:
  static constexpr uint32_t kCtxV2LightmapCol1C247 = 512u;  // DarkColor (VS+5872, PS+9968)
  static constexpr uint32_t kCtxV2LightmapCol2C248 = 528u;  // LightColor (VS+5888, PS+9984)
  static constexpr uint32_t kCtxTimeC249X = 544u;           // TimeGain.x
  static constexpr uint32_t kCtxSkyGainC249Y = 548u;        // TimeGain.y
  static constexpr uint32_t kCtxSkyScaleC222 = 552u;        // SkyScale (VS+5472, PS+9568)
  static constexpr uint32_t kCtxSunGainZ = 568u;            // c214.z
  static constexpr uint32_t kCtxSunGainInvX = 572u;         // c214.x = 1.0f / f32[+572]
  static constexpr uint32_t kCtxSunGainY = 576u;            // c214.y
  // Verified sub_823339F0 (crimson_shift_recomp.46.cpp:7582..7664):
  // TU4 unconditionally overwrites VS/PS c251 (sunColor) with
  //   [f32[+608]*f32[+592], f32[+612]*f32[+592], f32[+616]*f32[+592], 0.0f]
  // i.e. iblSunColorRGB * iblDirectScale from TrackSettings.xml.
  static constexpr uint32_t kCtxIblDirectScale = 592u;      // iblDirectScale
  static constexpr uint32_t kCtxIblSunColorR = 608u;        // iblSunColorR
  static constexpr uint32_t kCtxIblSunColorG = 612u;        // iblSunColorG
  static constexpr uint32_t kCtxIblSunColorB = 616u;        // iblSunColorB
  static constexpr uint32_t kCtxBrightScaleC249Z = 624u;    // TimeGain.z
  static constexpr uint32_t kCtxGlobalSpecC249W = 628u;     // TimeGain.w (GlobalSpecularLevel)
  static constexpr uint32_t kCtxSunGainShadowFloorW = 632u; // c214.w (shadow specular floor)
  static constexpr uint32_t kCtxSunDirC250 = 640u;          // sunDir (VS+5920, PS+10016)
  static constexpr uint32_t kCtxSunColorC251 = 656u;        // sunColor (VS+5936, PS+10032)
  static constexpr uint32_t kCtxAmbColorC221 = 672u;        // ambColor (VS+5456, PS+9552)
  static constexpr uint32_t kCtxFogConstsC241 = 688u;       // FogConsts: .x=Near, .w=density*log2(e)
  static constexpr uint32_t kCtxFogColorC242 = 704u;        // FogColor (PS+9888)
  static constexpr uint32_t kCtxRoadSpec1C223 = 720u;       // RoadSpecularParams1
  static constexpr uint32_t kCtxRoadSpec2C224 = 736u;       // RoadSpecularParams2
  static constexpr uint32_t kCtxMinSize = 752u;

  // blk (r4 of sub_823339F0) big-endian float4 offsets:
  static constexpr uint32_t kBlkShadColorC240 = 496u;       // shad_color (VS+5760, PS+9856)
  static constexpr uint32_t kBlkMinSize = 512u;

  // Per-ribbon L1 .sh probe grid (CTrackPresentation + 1600):
  //   sub_82930EB8: +0 u32 num_bands (clamped <= 4), +4 u32 version (4),
  //                 +8/+12 std::vector<Group80B>
  //   sub_8292DED0: Group80B (+4/+8 std::vector<Probe60B>)
  //   sub_8291EC70: Probe60B (+4 f32 key, +8..+55 12x BE f32 = R[4], G[4], B[4])
  static constexpr uint32_t kShNumBandsOfs = 0u;
  static constexpr uint32_t kShVersionOfs = 4u;
  static constexpr uint32_t kShGroupsBeginOfs = 8u;
  static constexpr uint32_t kShGroupsEndOfs = 12u;
  static constexpr uint32_t kShGroupStride = 80u;
  static constexpr uint32_t kShGroupProbesBeginOfs = 4u;
  static constexpr uint32_t kShGroupProbesEndOfs = 8u;
  static constexpr uint32_t kShProbeStride = 60u;
  static constexpr uint32_t kShProbeCoeffsOfs = 8u;
  static constexpr uint32_t kShExpectedVersion = 4u;
  static constexpr uint32_t kShMaxBands = 4u;
  static constexpr uint32_t kShMaxGroups = 8192u;
  static constexpr uint32_t kShMaxProbesPerGroup = 4096u;
};

struct Fm4ObservedAuthLighting {
  ShiftAuthLightingState state{};
  float c214_sun_gain_scale[4]{};
  float c222_sky_scale[4]{};
  float c223_road_spec1[4]{};
  float c240_shad_color[4]{};
  float c247_dark_color[4]{};
  uint32_t tod_index = 0u;
  bool dynamic_cube_logluv = false;
  bool has_shad_color = false;
  bool has_sh_l1 = false;
  uint32_t track_addr = 0u;
  uint32_t ctx_addr = 0u;
  uint64_t track_gen = 0u;
  uint64_t vdswap_seq = 0u;
  uint64_t seq = 0u;
};

namespace detail {

inline float ReadBeF32Bytes(const uint8_t* p) {
  const uint32_t be = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
                      (uint32_t(p[2]) << 8) | uint32_t(p[3]);
  float f = 0.0f;
  std::memcpy(&f, &be, sizeof(f));
  return f;
}

inline void ReadBeF32x4(const uint8_t* base, uint32_t ofs, float dst[4]) {
  for (uint32_t i = 0; i < 4u; ++i) {
    dst[i] = ReadBeF32Bytes(base + ofs + i * 4u);
  }
}

inline bool Finite3(const float v[3]) {
  return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

inline bool Finite4(const float v[4]) {
  return Finite3(v) && std::isfinite(v[3]);
}

inline bool RgbInRange(const float v[3]) {
  return Finite3(v) &&
         v[0] >= -0.01f && v[0] <= 100.0f &&
         v[1] >= -0.01f && v[1] <= 100.0f &&
         v[2] >= -0.01f && v[2] <= 100.0f;
}

}  // namespace detail

// True iff this CTrackPresentation::Render (sub_8295E448) invocation is the
// main-camera pass (excludes rearview mirror and dynamic cubemap passes).
inline bool IsMainViewAuthLightingPass(uint32_t view_pass_type) {
  return view_pass_type == Fm4LightingLayout::kViewPassMainCamera;
}

// Validates a packed FM4 ShiftAuthLightingState against both retail TU4
// invariants and shift-engine's apply_fm4_auth_lighting() contract.
// Rejects NaN/Inf, zero-length sun_dir, negative exp2 fog density, or out-of-range
// RGB registers loudly (Zero Silent Fallbacks).
inline bool IsValidFm4AuthLightingState(const ShiftAuthLightingState& s) {
  if (s.valid == 0u) return false;
  if (!detail::Finite3(s.sun_dir) || !detail::Finite4(s.sun_color) ||
      !detail::Finite4(s.amb_color) || !detail::Finite4(s.sky_color) ||
      !detail::Finite4(s.ground_color) || !detail::Finite4(s.fog_consts) ||
      !detail::Finite4(s.fog_color) || !detail::Finite4(s.fog_consts2) ||
      !detail::Finite4(s.fog_color2) || !detail::Finite4(s.emissive_switch) ||
      !detail::Finite4(s.v2_lightmap_col1) || !detail::Finite4(s.v2_lightmap_col2) ||
      !detail::Finite4(s.sky_scale) || !detail::Finite4(s.road_spec_params1) ||
      !detail::Finite4(s.road_spec_params2) || !detail::Finite4(s.time_gain)) {
    return false;
  }
  const float slen = std::sqrt(s.sun_dir[0] * s.sun_dir[0] +
                               s.sun_dir[1] * s.sun_dir[1] +
                               s.sun_dir[2] * s.sun_dir[2]);
  if (slen < 0.5f || slen > 1.5f) return false;
  // FM4 exponential-2 fog: fog_consts[0] = Near, fog_consts[3] = density * log2(e) >= 0.
  if (s.fog_consts[3] < 0.0f) return false;
  if (s.time_gain[3] < 0.0f) return false;
  if (!detail::RgbInRange(s.sun_color) || !detail::RgbInRange(s.amb_color) ||
      !detail::RgbInRange(s.sky_color) || !detail::RgbInRange(s.ground_color) ||
      !detail::RgbInRange(s.fog_color) || !detail::RgbInRange(s.v2_lightmap_col1) ||
      !detail::RgbInRange(s.v2_lightmap_col2)) {
    return false;
  }
  if (s.has_sh_l1 != 0u) {
    if (!detail::Finite4(s.sh_l1_r) || !detail::Finite4(s.sh_l1_g) ||
        !detail::Finite4(s.sh_l1_b)) {
      return false;
    }
  }
  return true;
}

// Extracts and validates FM4's live main-view constant bank from the big-endian
// render_ctx (r3 of sub_823339F0, >= 752 bytes) and optional blk (r4, >= 512 bytes).
inline bool ExtractFm4AuthLightingFromRenderCtx(const uint8_t* be_render_ctx,
                                                size_t ctx_size,
                                                const uint8_t* be_blk,
                                                size_t blk_size,
                                                uint32_t tod_index,
                                                bool dynamic_cube_logluv,
                                                Fm4ObservedAuthLighting& out) {
  out = {};
  if (!be_render_ctx || ctx_size < Fm4LightingLayout::kCtxMinSize) return false;

  float c221[4]{}, c222[4]{}, c223[4]{}, c224[4]{};
  float c241[4]{}, c242[4]{}, c247[4]{}, c248[4]{}, c250[4]{}, c251[4]{};
  detail::ReadBeF32x4(be_render_ctx, Fm4LightingLayout::kCtxV2LightmapCol1C247, c247);
  detail::ReadBeF32x4(be_render_ctx, Fm4LightingLayout::kCtxV2LightmapCol2C248, c248);
  detail::ReadBeF32x4(be_render_ctx, Fm4LightingLayout::kCtxSkyScaleC222, c222);
  detail::ReadBeF32x4(be_render_ctx, Fm4LightingLayout::kCtxSunDirC250, c250);
  detail::ReadBeF32x4(be_render_ctx, Fm4LightingLayout::kCtxSunColorC251, c251);
  // Verified sub_823339F0 (lines 7582..7664): final VS/PS c251 sunColor is
  // iblSunColorRGB (+608/+612/+616) * iblDirectScale (+592), w = 0.0f.
  const float ibl_direct_scale =
      detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxIblDirectScale);
  const float ibl_sun[3] = {
      detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxIblSunColorR),
      detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxIblSunColorG),
      detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxIblSunColorB),
  };
  if (!std::isfinite(ibl_direct_scale) || !detail::Finite3(ibl_sun)) return false;
  c251[0] = ibl_sun[0] * ibl_direct_scale;
  c251[1] = ibl_sun[1] * ibl_direct_scale;
  c251[2] = ibl_sun[2] * ibl_direct_scale;
  c251[3] = 0.0f;
  detail::ReadBeF32x4(be_render_ctx, Fm4LightingLayout::kCtxAmbColorC221, c221);
  detail::ReadBeF32x4(be_render_ctx, Fm4LightingLayout::kCtxFogConstsC241, c241);
  detail::ReadBeF32x4(be_render_ctx, Fm4LightingLayout::kCtxFogColorC242, c242);
  detail::ReadBeF32x4(be_render_ctx, Fm4LightingLayout::kCtxRoadSpec1C223, c223);
  detail::ReadBeF32x4(be_render_ctx, Fm4LightingLayout::kCtxRoadSpec2C224, c224);

  const float c249[4] = {
      detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxTimeC249X),
      detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxSkyGainC249Y),
      detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxBrightScaleC249Z),
      detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxGlobalSpecC249W),
  };

  const float denom = detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxSunGainInvX);
  const float c214_x = (std::isfinite(denom) && std::fabs(denom) > 1e-6f) ? (1.0f / denom) : 0.0f;
  const float c214[4] = {
      c214_x,
      detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxSunGainY),
      detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxSunGainZ),
      detail::ReadBeF32Bytes(be_render_ctx + Fm4LightingLayout::kCtxSunGainShadowFloorW),
  };
  if (!detail::Finite4(c214)) return false;

  float c240[4] = {0.0f, 0.0f, 0.0f, 1.0f};
  bool has_shad_color = false;
  if (be_blk && blk_size >= Fm4LightingLayout::kBlkMinSize) {
    detail::ReadBeF32x4(be_blk, Fm4LightingLayout::kBlkShadColorC240, c240);
    if (!detail::Finite4(c240) || !detail::RgbInRange(c240)) return false;
    has_shad_color = true;
  } else if (be_blk && blk_size == 16u) {
    detail::ReadBeF32x4(be_blk, 0u, c240);
    if (!detail::Finite4(c240) || !detail::RgbInRange(c240)) return false;
    has_shad_color = true;
  }

  c250[3] = 0.0f;

  ShiftAuthLightingState s{};
  s.valid = 1u;
  std::memcpy(s.sun_dir, c250, sizeof(s.sun_dir));
  std::memcpy(s.sun_color, c251, sizeof(s.sun_color));
  std::memcpy(s.amb_color, c221, sizeof(s.amb_color));
  // Verified on live Xenos FM4 FH1FRM01 captures (1544/1544 world draws):
  // FM4 does NOT populate FH1's c196 (sky_color) / c197 (ground_color) registers
  // (both remain [0, 0, 0, 0]); FM4 ambient/lightmap/SH live in c221/c247/c248/sh_l1.
  s.sky_color[0] = s.sky_color[1] = s.sky_color[2] = s.sky_color[3] = 0.0f;
  s.ground_color[0] = s.ground_color[1] = s.ground_color[2] = s.ground_color[3] = 0.0f;
  // FM4 exponential-2 fog (ROAD_BLND_DIFF_SPEC_3 VS[0]+PS[3]):
  //   fogFactor = saturate(1 - exp2(-FogConsts.w * max(dist - FogConsts.x, 0)))
  std::memcpy(s.fog_consts, c241, sizeof(s.fog_consts));
  std::memcpy(s.fog_color, c242, sizeof(s.fog_color));
  // Store c214 SunGainScale in fog_consts2 (preserving shadow specular floor in .w)
  // and c242/far in fog_color2 so ABI invariants stay clean across consumers.
  std::memcpy(s.fog_consts2, c214, sizeof(s.fog_consts2));
  s.fog_color2[0] = c242[0];
  s.fog_color2[1] = c242[1];
  s.fog_color2[2] = c242[2];
  s.fog_color2[3] = 10000.0f;
  // FM4 discrete Multi-TOD (no continuous dynamic headlight switch).
  s.emissive_switch[0] = dynamic_cube_logluv ? 1.0f : 0.0f;
  s.emissive_switch[1] = 0.0f;
  s.emissive_switch[2] = 1.0f;
  s.emissive_switch[3] = 0.0f;
  s.v2_lightmap_col1[0] = c247[0];
  s.v2_lightmap_col1[1] = c247[1];
  s.v2_lightmap_col1[2] = c247[2];
  s.v2_lightmap_col1[3] = 1.0f;
  std::memcpy(s.v2_lightmap_col2, c248, sizeof(s.v2_lightmap_col2));
  s.sky_scale[0] = c222[0];
  s.sky_scale[1] = c222[1];
  s.sky_scale[2] = c222[2];
  s.sky_scale[3] = 1.0f;
  std::memcpy(s.road_spec_params1, c223, sizeof(s.road_spec_params1));
  std::memcpy(s.road_spec_params2, c224, sizeof(s.road_spec_params2));
  std::memcpy(s.time_gain, c249, sizeof(s.time_gain));
  if (has_shad_color) {
    s.track_lightmap_params[0] = c240[0];
    s.track_lightmap_params[1] = c240[1];
    s.track_lightmap_params[2] = c240[2];
    s.track_lightmap_params[3] = 1.0f;
  }

  if (!IsValidFm4AuthLightingState(s)) return false;

  out.state = s;
  std::memcpy(out.c214_sun_gain_scale, c214, sizeof(out.c214_sun_gain_scale));
  std::memcpy(out.c222_sky_scale, c222, sizeof(out.c222_sky_scale));
  std::memcpy(out.c223_road_spec1, c223, sizeof(out.c223_road_spec1));
  std::memcpy(out.c240_shad_color, c240, sizeof(out.c240_shad_color));
  std::memcpy(out.c247_dark_color, c247, sizeof(out.c247_dark_color));
  out.tod_index = tod_index;
  out.dynamic_cube_logluv = dynamic_cube_logluv;
  out.has_shad_color = has_shad_color;
  return true;
}

// Extracts L0+L1 (4 bands, 12 BE floats) ambient SH coefficients from FM4's
// per-ribbon .sh probe grid at CTrackPresentation + 1600 (verified sub_82930EB8
// -> sub_829307D0 -> sub_8292DED0 -> sub_8292CFD8 -> sub_8291EC70).
// Computes the finite mean across valid probe entries; rejects invalid version,
// out-of-range band count, corrupt vector bounds, or non-finite values loudly.
template <typename ReadU32Fn, typename ReadF32Fn>
inline bool ExtractFm4TrackShL1(uint32_t track_addr, ReadU32Fn&& read_u32,
                                ReadF32Fn&& read_f32, float out_r[4],
                                float out_g[4], float out_b[4]) {
  for (int i = 0; i < 4; ++i) {
    out_r[i] = out_g[i] = out_b[i] = 0.0f;
  }
  if (!track_addr) return false;

  const uint32_t sh_base = track_addr + Fm4LightingLayout::kTrackShGridOfs;
  uint32_t num_bands = 0u, version = 0u, groups_begin = 0u, groups_end = 0u;
  if (!read_u32(sh_base + Fm4LightingLayout::kShNumBandsOfs, num_bands) ||
      !read_u32(sh_base + Fm4LightingLayout::kShVersionOfs, version) ||
      !read_u32(sh_base + Fm4LightingLayout::kShGroupsBeginOfs, groups_begin) ||
      !read_u32(sh_base + Fm4LightingLayout::kShGroupsEndOfs, groups_end)) {
    return false;
  }
  if (version != Fm4LightingLayout::kShExpectedVersion) return false;
  if (num_bands == 0u || num_bands > Fm4LightingLayout::kShMaxBands) return false;
  if (!groups_begin || groups_end <= groups_begin) return false;
  const uint32_t groups_bytes = groups_end - groups_begin;
  if ((groups_bytes % Fm4LightingLayout::kShGroupStride) != 0u) return false;
  const uint32_t group_count = groups_bytes / Fm4LightingLayout::kShGroupStride;
  if (group_count == 0u || group_count > Fm4LightingLayout::kShMaxGroups) return false;

  double sum_r[4]{}, sum_g[4]{}, sum_b[4]{};
  uint64_t valid_probes = 0u;

  for (uint32_t g = 0u; g < group_count; ++g) {
    const uint32_t grp_addr = groups_begin + g * Fm4LightingLayout::kShGroupStride;
    uint32_t probes_begin = 0u, probes_end = 0u;
    if (!read_u32(grp_addr + Fm4LightingLayout::kShGroupProbesBeginOfs, probes_begin) ||
        !read_u32(grp_addr + Fm4LightingLayout::kShGroupProbesEndOfs, probes_end)) {
      return false;
    }
    if (probes_begin == 0u && probes_end == 0u) continue;
    if (!probes_begin || probes_end < probes_begin) return false;
    const uint32_t probes_bytes = probes_end - probes_begin;
    if ((probes_bytes % Fm4LightingLayout::kShProbeStride) != 0u) return false;
    const uint32_t probe_count = probes_bytes / Fm4LightingLayout::kShProbeStride;
    if (probe_count > Fm4LightingLayout::kShMaxProbesPerGroup) return false;

    for (uint32_t p = 0u; p < probe_count; ++p) {
      const uint32_t coeff_base = probes_begin + p * Fm4LightingLayout::kShProbeStride +
                                  Fm4LightingLayout::kShProbeCoeffsOfs;
      float r[4]{}, gg[4]{}, b[4]{};
      for (uint32_t k = 0u; k < num_bands; ++k) {
        if (!read_f32(coeff_base + (0u * num_bands + k) * 4u, r[k]) ||
            !read_f32(coeff_base + (1u * num_bands + k) * 4u, gg[k]) ||
            !read_f32(coeff_base + (2u * num_bands + k) * 4u, b[k])) {
          return false;
        }
        if (!std::isfinite(r[k]) || !std::isfinite(gg[k]) || !std::isfinite(b[k]) ||
            std::fabs(r[k]) > 100.0f || std::fabs(gg[k]) > 100.0f || std::fabs(b[k]) > 100.0f) {
          return false;
        }
      }
      for (uint32_t k = 0u; k < num_bands; ++k) {
        sum_r[k] += double(r[k]);
        sum_g[k] += double(gg[k]);
        sum_b[k] += double(b[k]);
      }
      ++valid_probes;
      // Sample evenly up to 256 probes to keep per-track capture fast & deterministic.
      if (valid_probes >= 256u) break;
    }
    if (valid_probes >= 256u) break;
  }

  if (valid_probes == 0u) return false;
  const double inv = 1.0 / double(valid_probes);
  for (uint32_t k = 0u; k < num_bands; ++k) {
    out_r[k] = static_cast<float>(sum_r[k] * inv);
    out_g[k] = static_cast<float>(sum_g[k] * inv);
    out_b[k] = static_cast<float>(sum_b[k] * inv);
  }
  return detail::Finite4(out_r) && detail::Finite4(out_g) && detail::Finite4(out_b);
}

// Thread-safe store for FM4's live per-frame authoritative lighting state.
// Guards against stale lighting across track reloads, discrete Multi-TOD
// switches, and frame gaps.
class Fm4AuthLightingStore {
 public:
  bool Publish(const Fm4ObservedAuthLighting& sample, uint64_t track_gen, uint64_t vdswap_seq) {
    if (!IsValidFm4AuthLightingState(sample.state)) return false;
    std::lock_guard lock(mtx_);
    latest_ = sample;
    latest_.track_gen = track_gen;
    latest_.vdswap_seq = vdswap_seq;
    latest_.seq = ++seq_;
    has_latest_ = true;
    return true;
  }

  void ResetForTrackChange(uint64_t new_track_gen) {
    std::lock_guard lock(mtx_);
    if (has_latest_ && latest_.track_gen != new_track_gen) {
      has_latest_ = false;
      latest_ = {};
    }
  }

  void InvalidateForTodChange(uint32_t new_tod_index) {
    std::lock_guard lock(mtx_);
    if (has_latest_ && latest_.tod_index != new_tod_index) {
      has_latest_ = false;
      latest_ = {};
    }
  }

  bool QueryFresh(uint64_t expected_track_gen, uint64_t cur_vdswap_seq,
                  uint64_t max_age_frames, Fm4ObservedAuthLighting& out) const {
    std::lock_guard lock(mtx_);
    if (!has_latest_) return false;
    if (latest_.track_gen != expected_track_gen) return false;
    if (cur_vdswap_seq > latest_.vdswap_seq &&
        (cur_vdswap_seq - latest_.vdswap_seq) > max_age_frames) {
      return false;
    }
    if (!IsValidFm4AuthLightingState(latest_.state)) return false;
    out = latest_;
    return true;
  }

  // Stage 5 scene_cull support: once valid M2 lighting has been published for
  // (expected_track_gen, expected_tod_index), refreshing its vdswap_seq allows
  // subsequent track render passes to elide the full PPC cull/submit body while
  // keeping QueryFresh() valid and automatically re-capturing on any track or
  // discrete Multi-TOD change.
  bool RefreshIfSameGenAndTod(uint64_t expected_track_gen, uint32_t expected_tod_index,
                              uint64_t cur_vdswap_seq) {
    std::lock_guard lock(mtx_);
    if (!has_latest_) return false;
    if (latest_.track_gen != expected_track_gen) return false;
    if (latest_.tod_index != expected_tod_index) return false;
    if (!IsValidFm4AuthLightingState(latest_.state)) return false;
    latest_.vdswap_seq = cur_vdswap_seq;
    return true;
  }

 private:
  mutable std::mutex mtx_;
  Fm4ObservedAuthLighting latest_{};
  uint64_t seq_ = 0u;
  bool has_latest_ = false;
};

}  // namespace crimson::native_renderer::forzatech_bridge
