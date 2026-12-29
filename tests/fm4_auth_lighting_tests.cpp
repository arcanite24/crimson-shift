#include "native_renderer/forzatech_bridge/fm4_auth_lighting.h"
#include "native_renderer/forzatech_bridge/fm4_bridge_config.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <vector>

namespace {

using namespace crimson::native_renderer::forzatech_bridge;

void Check(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    std::exit(1);
  }
}

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

void WriteBeU32(uint8_t* dst, uint32_t v) {
  dst[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
  dst[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
  dst[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
  dst[3] = static_cast<uint8_t>(v & 0xFFu);
}

void WriteBeF32(uint8_t* dst, float f) {
  uint32_t bits = 0u;
  std::memcpy(&bits, &f, sizeof(bits));
  WriteBeU32(dst, bits);
}

void WriteBeF32x4(std::vector<uint8_t>& buf, uint32_t ofs, float a, float b, float c, float d) {
  WriteBeF32(buf.data() + ofs + 0u, a);
  WriteBeF32(buf.data() + ofs + 4u, b);
  WriteBeF32(buf.data() + ofs + 8u, c);
  WriteBeF32(buf.data() + ofs + 12u, d);
}

std::vector<uint8_t> MakeValidRenderCtx() {
  std::vector<uint8_t> ctx(Fm4LightingLayout::kCtxMinSize, 0u);
  // c247 DarkColor, c248 LightColor
  WriteBeF32x4(ctx, Fm4LightingLayout::kCtxV2LightmapCol1C247, 0.14f, 0.16f, 0.22f, 1.0f);
  WriteBeF32x4(ctx, Fm4LightingLayout::kCtxV2LightmapCol2C248, 1.25f, 1.20f, 1.12f, 1.0f);
  // c249 TimeGain (split fields at +544/+548/+624/+628)
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxTimeC249X, 12.5f);
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxSkyGainC249Y, 1.4f);
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxBrightScaleC249Z, 1.05f);
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxGlobalSpecC249W, 0.85f);
  // c222 SkyScale
  WriteBeF32x4(ctx, Fm4LightingLayout::kCtxSkyScaleC222, 1.15f, 1.0f, 0.95f, 1.0f);
  // c214 SunGainScale: (+572 inv -> 1/0.25=4.0, +576=2.5, +568=0.75, +632=0.18)
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxSunGainZ, 0.75f);
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxSunGainInvX, 0.25f);
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxSunGainY, 2.5f);
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxSunGainShadowFloorW, 0.18f);
  // sub_823339F0 final c251 sunColor = iblSunColorRGB (+608..+616) * iblDirectScale (+592)
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxIblDirectScale, 0.65f);
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxIblSunColorR, 1.0f);
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxIblSunColorG, 0.9f);
  WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxIblSunColorB, 0.8f);
  // c250 sunDir (unit length), c251 raw pre-IBL sunColor, c221 ambColor
  WriteBeF32x4(ctx, Fm4LightingLayout::kCtxSunDirC250, 0.0f, 0.8f, 0.6f, 0.0f);
  WriteBeF32x4(ctx, Fm4LightingLayout::kCtxSunColorC251, 2.4f, 2.1f, 1.7f, 1.0f);
  WriteBeF32x4(ctx, Fm4LightingLayout::kCtxAmbColorC221, 0.30f, 0.36f, 0.48f, 1.0f);
  // c241 FogConsts (exp2 fog: .x = Near = 45.0m, .w = density * log2(e) = 0.0018)
  WriteBeF32x4(ctx, Fm4LightingLayout::kCtxFogConstsC241, 45.0f, 0.0f, 0.0f, 0.0018f);
  // c242 FogColor
  WriteBeF32x4(ctx, Fm4LightingLayout::kCtxFogColorC242, 0.62f, 0.70f, 0.82f, 1.0f);
  // c223 RoadSpecularParams1, c224 RoadSpecularParams2
  WriteBeF32x4(ctx, Fm4LightingLayout::kCtxRoadSpec1C223, 0.35f, 0.55f, 0.20f, 0.10f);
  WriteBeF32x4(ctx, Fm4LightingLayout::kCtxRoadSpec2C224, 24.0f, 64.0f, 0.12f, 0.92f);
  return ctx;
}

std::vector<uint8_t> MakeValidBlk() {
  std::vector<uint8_t> blk(Fm4LightingLayout::kBlkMinSize, 0u);
  WriteBeF32x4(blk, Fm4LightingLayout::kBlkShadColorC240, 0.22f, 0.25f, 0.32f, 1.0f);
  return blk;
}

void TestBorrowedVkFeatureForwarding() {
  Check(ResolveFm4BorrowedVkFeatures(0u) ==
            (SHIFT_VK_FEAT_SAMPLER_ANISOTROPY | SHIFT_VK_FEAT_BC_COMPRESSION |
             SHIFT_VK_FEAT_DEPTH_CLAMP),
        "zero device bits must fall back to safe desktop baseline");

  const uint32_t gpu_driven_full =
      SHIFT_VK_FEAT_SAMPLER_ANISOTROPY | SHIFT_VK_FEAT_BC_COMPRESSION | SHIFT_VK_FEAT_DEPTH_CLAMP |
      SHIFT_VK_FEAT_GPU_DRIVEN | SHIFT_VK_FEAT_DRAW_INDIRECT_COUNT;
  Check(ResolveFm4BorrowedVkFeatures(gpu_driven_full) == gpu_driven_full,
        "GPU_DRIVEN + DRAW_INDIRECT_COUNT must forward intact");

  // Negative control: DRAW_INDIRECT_COUNT without GPU_DRIVEN must be stripped.
  const uint32_t broken_indirect =
      SHIFT_VK_FEAT_SAMPLER_ANISOTROPY | SHIFT_VK_FEAT_DRAW_INDIRECT_COUNT;
  Check((ResolveFm4BorrowedVkFeatures(broken_indirect) & SHIFT_VK_FEAT_DRAW_INDIRECT_COUNT) == 0u,
        "DRAW_INDIRECT_COUNT must be cleared if GPU_DRIVEN is absent");
}

void TestValidLightingExtraction() {
  const auto ctx = MakeValidRenderCtx();
  const auto blk = MakeValidBlk();
  Fm4ObservedAuthLighting obs{};
  Check(ExtractFm4AuthLightingFromRenderCtx(ctx.data(), ctx.size(), blk.data(), blk.size(),
                                            /*tod_index=*/2u, /*dynamic_cube_logluv=*/true, obs),
        "valid FM4 render_ctx + blk must extract cleanly");

  Check(obs.state.valid == 1u, "valid bit must be set");
  Check(obs.tod_index == 2u, "discrete Multi-TOD index must propagate");
  Check(obs.dynamic_cube_logluv, "b0 LogLuv flag must propagate");
  Check(Near(obs.state.sun_dir[1], 0.8f) && Near(obs.state.sun_dir[2], 0.6f), "sunDir c250");
  Check(Near(obs.state.sun_color[0], 0.65f) && Near(obs.state.sun_color[1], 0.585f) &&
            Near(obs.state.sun_color[2], 0.52f) && Near(obs.state.sun_color[3], 0.0f),
        "sunColor c251 = iblSunColorRGB * iblDirectScale (sub_823339F0)");
  Check(Near(obs.state.sky_color[0], 0.0f) && Near(obs.state.ground_color[0], 0.0f),
        "FM4 c196/c197 remain zeroed matching live Xenos GPU");
  Check(Near(obs.state.amb_color[2], 0.48f), "ambColor c221");
  Check(Near(obs.state.v2_lightmap_col1[0], 0.14f) && Near(obs.state.v2_lightmap_col1[3], 1.0f),
        "V2LightmapColor1 c247");
  Check(Near(obs.state.v2_lightmap_col2[0], 1.25f), "V2LightmapColor2 c248");
  Check(Near(obs.state.fog_consts[0], 45.0f) && Near(obs.state.fog_consts[3], 0.0018f),
        "exp2 FogConsts c241");
  Check(Near(obs.state.fog_color[2], 0.82f), "FogColor c242");
  Check(Near(obs.state.fog_consts2[0], 4.0f) && Near(obs.state.fog_consts2[3], 0.18f),
        "SunGainScale c214");
  Check(Near(obs.state.road_spec_params1[1], 0.55f), "RoadSpecularParams1 c223");
  Check(Near(obs.state.road_spec_params2[1], 64.0f), "RoadSpecularParams2 c224");
  Check(Near(obs.state.time_gain[1], 1.4f) && Near(obs.state.time_gain[3], 0.85f),
        "TimeGain c249");
  Check(obs.has_shad_color && Near(obs.state.track_lightmap_params[0], 0.22f),
        "shad_color c240 from blk");
}

void TestNegativeControlsLighting() {
  // NC1: Non-main camera pass (mirror=2, cubemap=0/1) must be rejected.
  Check(IsMainViewAuthLightingPass(3u), "pass 3 is main camera");
  Check(!IsMainViewAuthLightingPass(2u), "mirror pass 2 must be rejected");
  Check(!IsMainViewAuthLightingPass(0u), "cubemap pass 0 must be rejected");

  // NC2: NaN in iblSunColorR must fail extraction.
  {
    auto ctx = MakeValidRenderCtx();
    WriteBeF32(ctx.data() + Fm4LightingLayout::kCtxIblSunColorR,
               std::numeric_limits<float>::quiet_NaN());
    Fm4ObservedAuthLighting obs{};
    Check(!ExtractFm4AuthLightingFromRenderCtx(ctx.data(), ctx.size(), nullptr, 0u, 0u, false, obs),
          "NaN iblSunColorR must fail loudly");
  }

  // NC3: Zero-length sunDir must fail extraction.
  {
    auto ctx = MakeValidRenderCtx();
    WriteBeF32x4(ctx, Fm4LightingLayout::kCtxSunDirC250, 0.0f, 0.0f, 0.0f, 0.0f);
    Fm4ObservedAuthLighting obs{};
    Check(!ExtractFm4AuthLightingFromRenderCtx(ctx.data(), ctx.size(), nullptr, 0u, 0u, false, obs),
          "zero sunDir must fail loudly");
  }

  // NC4: Negative exp2 fog density must fail extraction.
  {
    auto ctx = MakeValidRenderCtx();
    WriteBeF32x4(ctx, Fm4LightingLayout::kCtxFogConstsC241, 10.0f, 0.0f, 0.0f, -0.005f);
    Fm4ObservedAuthLighting obs{};
    Check(!ExtractFm4AuthLightingFromRenderCtx(ctx.data(), ctx.size(), nullptr, 0u, 0u, false, obs),
          "negative exp2 fog density must fail loudly");
  }

  // NC5: Truncated render_ctx buffer must fail extraction.
  {
    auto ctx = MakeValidRenderCtx();
    Fm4ObservedAuthLighting obs{};
    Check(!ExtractFm4AuthLightingFromRenderCtx(ctx.data(), 256u, nullptr, 0u, 0u, false, obs),
          "truncated render_ctx must fail loudly");
  }
}

void TestTrackShL1ExtractionAndNegativeControls() {
  std::unordered_map<uint32_t, uint32_t> mem_u32;
  auto put_u32 = [&](uint32_t addr, uint32_t v) { mem_u32[addr] = v; };
  auto put_f32 = [&](uint32_t addr, float f) {
    uint32_t bits = 0u;
    std::memcpy(&bits, &f, sizeof(bits));
    mem_u32[addr] = bits;
  };
  auto read_u32 = [&](uint32_t addr, uint32_t& out) -> bool {
    auto it = mem_u32.find(addr);
    if (it == mem_u32.end()) return false;
    out = it->second;
    return true;
  };
  auto read_f32 = [&](uint32_t addr, float& out) -> bool {
    uint32_t bits = 0u;
    if (!read_u32(addr, bits)) return false;
    std::memcpy(&out, &bits, sizeof(out));
    return true;
  };

  constexpr uint32_t kTrack = 0x40000000u;
  constexpr uint32_t kSh = kTrack + Fm4LightingLayout::kTrackShGridOfs;
  constexpr uint32_t kGroups = 0x41000000u;
  constexpr uint32_t kProbes = 0x42000000u;

  put_u32(kSh + Fm4LightingLayout::kShNumBandsOfs, 4u);
  put_u32(kSh + Fm4LightingLayout::kShVersionOfs, 4u);
  put_u32(kSh + Fm4LightingLayout::kShGroupsBeginOfs, kGroups);
  put_u32(kSh + Fm4LightingLayout::kShGroupsEndOfs, kGroups + Fm4LightingLayout::kShGroupStride);

  put_u32(kGroups + Fm4LightingLayout::kShGroupProbesBeginOfs, kProbes);
  put_u32(kGroups + Fm4LightingLayout::kShGroupProbesEndOfs,
          kProbes + 2u * Fm4LightingLayout::kShProbeStride);

  // Probe 0: R={1.0, 0.2, -0.1, 0.05}, G={0.8, 0.1, 0.0, 0.02}, B={0.6, -0.2, 0.1, 0.01}
  // Probe 1: R={1.4, 0.4, -0.3, 0.15}, G={1.2, 0.3, 0.2, 0.06}, B={1.0,  0.0, 0.3, 0.03}
  const float p0[12] = {1.0f, 0.2f, -0.1f, 0.05f, 0.8f, 0.1f, 0.0f, 0.02f, 0.6f, -0.2f, 0.1f, 0.01f};
  const float p1[12] = {1.4f, 0.4f, -0.3f, 0.15f, 1.2f, 0.3f, 0.2f, 0.06f, 1.0f, 0.0f, 0.3f, 0.03f};
  for (uint32_t i = 0u; i < 12u; ++i) {
    put_f32(kProbes + Fm4LightingLayout::kShProbeCoeffsOfs + i * 4u, p0[i]);
    put_f32(kProbes + Fm4LightingLayout::kShProbeStride + Fm4LightingLayout::kShProbeCoeffsOfs +
                i * 4u,
            p1[i]);
  }

  float r[4]{}, g[4]{}, b[4]{};
  Check(ExtractFm4TrackShL1(kTrack, read_u32, read_f32, r, g, b),
        "valid L1 .sh probe grid must extract mean R/G/B coefficients");
  Check(Near(r[0], 1.2f) && Near(r[1], 0.3f) && Near(g[0], 1.0f) && Near(b[0], 0.8f),
        "SH L1 mean values must match retail probes");

  // Negative control: invalid band count (> 4) must fail loudly.
  put_u32(kSh + Fm4LightingLayout::kShNumBandsOfs, 9u);
  Check(!ExtractFm4TrackShL1(kTrack, read_u32, read_f32, r, g, b),
        "corrupt SH num_bands > 4 must fail loudly");
  put_u32(kSh + Fm4LightingLayout::kShNumBandsOfs, 4u);

  // Negative control: wrong version (!= 4) must fail loudly.
  put_u32(kSh + Fm4LightingLayout::kShVersionOfs, 3u);
  Check(!ExtractFm4TrackShL1(kTrack, read_u32, read_f32, r, g, b),
        "wrong SH version must fail loudly");
  put_u32(kSh + Fm4LightingLayout::kShVersionOfs, 4u);

  // Negative control: NaN coefficient in probe must fail loudly.
  put_f32(kProbes + Fm4LightingLayout::kShProbeCoeffsOfs + 4u,
          std::numeric_limits<float>::quiet_NaN());
  Check(!ExtractFm4TrackShL1(kTrack, read_u32, read_f32, r, g, b),
        "NaN SH probe coefficient must fail loudly");
}

void TestStoreFreshnessAndTodInvalidation() {
  const auto ctx = MakeValidRenderCtx();
  const auto blk = MakeValidBlk();
  Fm4ObservedAuthLighting obs{};
  Check(ExtractFm4AuthLightingFromRenderCtx(ctx.data(), ctx.size(), blk.data(), blk.size(), 1u,
                                            false, obs),
        "extract valid obs");

  Fm4AuthLightingStore store;
  Check(store.Publish(obs, /*track_gen=*/7u, /*vdswap_seq=*/100u), "publish valid lighting");

  Fm4ObservedAuthLighting out{};
  Check(store.QueryFresh(7u, 102u, 4u, out), "fresh sample within max_age must succeed");
  Check(out.tod_index == 1u, "tod_index preserved");

  // Negative controls: stale frame, wrong track_gen, discrete ToD switch.
  Check(!store.QueryFresh(7u, 110u, 4u, out), "stale frame beyond max_age must fail");
  Check(!store.QueryFresh(8u, 101u, 4u, out), "mismatched track_gen must fail");

  store.InvalidateForTodChange(2u);
  Check(!store.QueryFresh(7u, 101u, 4u, out),
        "discrete Multi-TOD switch must invalidate prior ToD lighting");

  Check(store.Publish(obs, 7u, 100u), "republish");
  store.ResetForTrackChange(8u);
  Check(!store.QueryFresh(7u, 101u, 4u, out), "track reload must clear stale lighting");
}

}  // namespace

int main() {
  TestBorrowedVkFeatureForwarding();
  TestValidLightingExtraction();
  TestNegativeControlsLighting();
  TestTrackShL1ExtractionAndNegativeControls();
  TestStoreFreshnessAndTodInvalidation();
  std::printf("PASS: fm4_auth_lighting_tests\n");
  return 0;
}
