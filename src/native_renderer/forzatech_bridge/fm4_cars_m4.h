#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <shift/forzatech_render_api.h>

#include "native_renderer/forzatech_bridge/coherent_pose_snapshot.h"
#include "native_renderer/forzatech_bridge/fm4_world_oids.h"

namespace crimson::native_renderer::forzatech_bridge::fm4_cars {

// Verified FM4 USA Retail TU v4 (4D530910, 0.0.4.8) vehicle, 360 Hz physics,
// 12/16-car grid, livery, damage_ex, digital gauge, and Autovista *_SLOD
// offsets. Every offset below was verified in .local/re/wave3_wave4_re.md and
// .local/generated/default/.
inline constexpr uint32_t kRaceManagerSingletonAddr = 0x82DC3830u;
inline constexpr uint32_t kRaceSessionVtable = 0x82001F88u;
inline constexpr uint32_t kRaceSessionCarsVecBegin = 104u;
inline constexpr uint32_t kRaceSessionCarsVecEnd = 108u;
inline constexpr uint32_t kRaceSessionRaceTimeF64Ofs = 616u;
inline constexpr uint32_t kRaceSessionPausedU8Ofs = 644u;
inline constexpr uint32_t kMaxRaceCars = 16u;

// CCar (vtbl 0x8200DCF4):
inline constexpr uint32_t kCarVtable = 0x8200DCF4u;
inline constexpr uint32_t kCarDynamicsPtrOfs = 11600u;
inline constexpr uint32_t kCarPresentationPtrOfs = 11604u;
inline constexpr uint32_t kCarHasDigitalDashU8Ofs = 12400u;
inline constexpr uint32_t kCarRaceSlotI32Ofs = 12404u;
inline constexpr uint32_t kCarMediaNameStrOfs = 12436u;
inline constexpr uint32_t kCarDigitalGaugeHandleOfs = 14540u;
inline constexpr uint32_t kCarBodyDirtF32Ofs = 14620u;
inline constexpr uint32_t kCarReverseLightU8Ofs = 14962u;

// ICarDynamics (subobject +2400 from CPhysicsBody; vtbl 0x820D0B5C):
inline constexpr uint32_t kPhysBodyDeltaFromDyn = 2400u;
inline constexpr uint32_t kPhysBodyPosCgOfs = 16u;            // dyn - 2384
inline constexpr uint32_t kPhysBodyBasisRxOfs = 32u;          // dyn - 2368
inline constexpr uint32_t kPhysBodyBasisRyOfs = 48u;          // dyn - 2352
inline constexpr uint32_t kPhysBodyBasisRzOfs = 64u;          // dyn - 2336
inline constexpr uint32_t kPhysBodyLinVelOfs = 80u;           // dyn - 2320
inline constexpr uint32_t kPhysBodyLocalOriginOfs = 336u;     // dyn - 2064 (ICarDynamics[190])
inline constexpr uint32_t kDynEngineOmegaOfs = 324u;
inline constexpr uint32_t kDynMaxRadsOfs = 452u;
inline constexpr uint32_t kDynRedlineRadsOfs = 456u;
inline constexpr uint32_t kDynGearU8Ofs = 2236u;
inline constexpr uint32_t kDynSpeedMpsOfs = 3096u;
inline constexpr uint32_t kDynControlsGasOfs = 3728u;
inline constexpr uint32_t kDynControlsBrakeOfs = 3732u;
inline constexpr uint32_t kDynControlsSteerOfs = 3736u;
inline constexpr uint32_t kDynControlsHandbrakeOfs = 3744u;
inline constexpr uint32_t kDynControlsShiftStateOfs = 3756u;

// FM4 4-wheel array (stride 1056 B, +16 B vs FM3's 1040 B):
inline constexpr uint32_t kDynWheelsBaseOfs = 3760u;
inline constexpr uint32_t kDynWheelStride = 1056u;
inline constexpr uint32_t kWheelSuspTravelOfs = 0u;
inline constexpr uint32_t kWheelSpinRadOfs = 8u;
inline constexpr uint32_t kWheelOmegaRadSOfs = 12u;
inline constexpr uint32_t kWheelSteerRadOfs = 44u;
inline constexpr uint32_t kWheelBrakeTempOfs = 68u;
inline constexpr uint32_t kWheelHubWorldPosOfs = 208u;        // dyn + 3968 (+16 B vs FM3)
inline constexpr uint32_t kWheelSurfaceTypeIdOfs = 321u;
inline constexpr uint32_t kWheelSlipRatioOfs = 528u;
inline constexpr uint32_t kWheelSlipAngleOfs = 552u;
inline constexpr uint32_t kWheelContactU8Ofs = 828u;
inline constexpr uint32_t kWheelRadiusF32Ofs = 848u;

// CCarPresentation@Presentation_Unified (vtbl 0x821578BC, TRefCounted 0x82007B6C,
// Showroom/Autovista subclass 0x82280204) & Deferred (0x8214CA14):
inline constexpr uint32_t kCarPresUnifiedVtable = 0x821578BCu;
inline constexpr uint32_t kCarPresRefCountedVtable = 0x82007B6Cu;
inline constexpr uint32_t kCarPresShowroomVtable = 0x82280204u;
inline constexpr uint32_t kCarPresDeferredVtable = 0x8214CA14u;
inline constexpr uint32_t kCarPresDeferredVtable2 = 0x820074C4u;
inline constexpr uint32_t kCarPresDeferredVtable3 = 0x82256D80u;

inline bool IsFm4CarPresDeferredVtable(uint32_t vtbl) noexcept {
  return vtbl == kCarPresDeferredVtable || vtbl == kCarPresDeferredVtable2 ||
         vtbl == kCarPresDeferredVtable3;
}

// Verified FM4 TU4 driving camera vtables (vt[3] Update & vt[2] OnDeactivate,
// RTTI verified in default_tu4.bin):
inline constexpr uint32_t kCamCockpitVtable = 0x820581ACu;
inline constexpr uint32_t kCamDriverVtable = 0x82004D0Cu;
inline constexpr uint32_t kCamFollowVtable = 0x82057F4Cu;
inline constexpr uint32_t kCamFollowLowVtable = 0x820049F4u;
inline constexpr uint32_t kCamFollowHighVtable = 0x82004C8Cu;
inline constexpr uint32_t kCamBumperHighVtable = 0x82004B7Cu;
inline constexpr uint32_t kCamHoodVtable = 0x82004E44u;
inline constexpr uint32_t kCamAnimPlayerVtable = 0x8205813Cu;

inline bool IsFm4CockpitCameraVtable(uint32_t vtbl) noexcept {
  return vtbl == kCamCockpitVtable || vtbl == kCamDriverVtable;
}

// Decodes a 60 Hz presentation-latched 4x4 row-major chassis world matrix from
// CCarPresentation_Unified + 912 (kCarPresWorldMatOfs, written by sub_822E4DC8).
// Undoes pres+4496 = diag(+1, +1, -1, +1) Z-reflection before orthonormalizing.
inline bool DecodeCarPresWorldMat(const float m[16], double out_guest_pos[3],
                                  float out_guest_rx[3], float out_guest_ry[3],
                                  float out_guest_rz[3]) noexcept {
  for (int i = 0; i < 16; ++i) {
    if (!std::isfinite(m[i])) return false;
  }
  const float rlen2 = m[0] * m[0] + m[1] * m[1] + m[2] * m[2];
  if (rlen2 < 0.25f || rlen2 > 2.25f) return false;
  const float cx = m[1] * m[6] - m[2] * m[5];
  const float cy = m[2] * m[4] - m[0] * m[6];
  const float cz = m[0] * m[5] - m[1] * m[4];
  const float det = cx * m[8] + cy * m[9] + cz * m[10];
  if (std::fabs(det) < 0.5f || std::fabs(det) > 1.5f) return false;
  const float z_undo = (det < 0.0f) ? -1.0f : 1.0f;

  out_guest_pos[0] = double(m[12]);
  out_guest_pos[1] = double(m[13]);
  out_guest_pos[2] = double(m[14]);
  out_guest_rx[0] = m[0];
  out_guest_rx[1] = m[1];
  out_guest_rx[2] = m[2];
  out_guest_ry[0] = m[4];
  out_guest_ry[1] = m[5];
  out_guest_ry[2] = m[6];
  out_guest_rz[0] = m[8] * z_undo;
  out_guest_rz[1] = m[9] * z_undo;
  out_guest_rz[2] = m[10] * z_undo;
  return true;
}

inline bool IsFm4CarPresVtable(uint32_t vtbl) {
  return vtbl == kCarPresUnifiedVtable || vtbl == kCarPresRefCountedVtable ||
         vtbl == kCarPresShowroomVtable;
}
inline constexpr uint32_t kCarPresWorldMatOfs = 912u;         // 4x4 float world transform
inline constexpr uint32_t kCarPresCarbinPathStrOfs = 2400u;   // std::string carbin/media path
inline constexpr uint32_t kCarPresLiveryHandleOfs = 2512u;    // TResourceHandle<CCarLiveryResource>
inline constexpr uint32_t kCarPresMaterialsOfs = 2576u;       // SCarMaterial[N], stride 144 B
inline constexpr uint32_t kCarPresMaterialStride = 144u;
inline constexpr uint32_t kCarMaterialHasColor1Ofs = 32u;
inline constexpr uint32_t kCarMaterialColor1Ofs = 48u;        // float4 primary paint RGBA
inline constexpr uint32_t kCarMaterialHasColor2Ofs = 64u;
inline constexpr uint32_t kCarMaterialColor2Ofs = 80u;        // float4 secondary RGBA
inline constexpr uint32_t kCarPresGaugeHandleOfs = 4804u;     // 32 B CTextureHandle
inline constexpr uint32_t kCarPresModelPtrOfs = 5512u;        // CCarModel* (non-null once loaded)
inline constexpr uint32_t kCarPresLoadPendingU8Ofs = 5516u;   // 1 while async loading, 0 once loaded
inline constexpr uint32_t kCarPresIsSlodU8Ofs = 5517u;        // Autovista *_SLOD flag

// CCarModel (vtbl 0x820021F4) & CCarSubModel (vtbl 0x82151700):
inline constexpr uint32_t kCarModelLiverySetOfs = 1088u;      // sub_828FF108
inline constexpr uint32_t kCarModelBrakeLightF32Ofs = 15508u;
inline constexpr uint32_t kCarModelRevLightF32Ofs = 15512u;
inline constexpr uint32_t kCarModelSubModelsBegin = 36364u;   // 8 B stride {CCarSubModel*, ...}
inline constexpr uint32_t kCarModelSubModelsEnd = 36368u;
inline constexpr uint32_t kCarSubModelDetachedU8Ofs = 28u;
inline constexpr uint32_t kCarSubModelBrokenU8Ofs = 29u;
inline constexpr uint32_t kCarSubModelGlassBrokenU8Ofs = 30u;
inline constexpr uint32_t kCarSubModelDamageF32Ofs = 256u;

// CRITICAL FM4 CTextureResource shift (sub_822C70C8):
//   TResourceHandle + 28 -> CTextureResource*
//   CTextureResource + 192 (0xC0) -> CTexture* (+8 B vs FM3, +24 B vs FH1!)
//   CTexture + 4 -> IDirect3DTexture9* (+28/+32/+36 = Xenos fetch constants f0/f1/f2)
inline constexpr uint32_t kTexHandleResourcePtrOfs = 28u;
inline constexpr uint32_t kTexResourceCTexPtrOfs = 192u;
inline constexpr uint32_t kCTexD3D9PtrOfs = 4u;
inline constexpr uint32_t kD3D9TexFetch0Ofs = 28u;
inline constexpr uint32_t kD3D9TexFetch1Ofs = 32u;
inline constexpr uint32_t kD3D9TexFetch2Ofs = 36u;

// Step 0 CXMemHeapCollection pool 32 fallback:
inline constexpr uint32_t kPoolStreamingGpu = 32u;
inline constexpr uint32_t kPoolFallbackNone = 6u;
inline constexpr uint32_t kPoolFallbackFixedGpu = 34u;

struct XenosTextureDesc {
  bool valid = false;
  uint32_t phys_addr = 0u;
  uint32_t data_format = 0u;
  uint32_t width = 0u;
  uint32_t height = 0u;
  uint32_t pitch_px = 0u;
  uint32_t endian = 0u;
  bool tiled = false;
};

struct Fm4ExtractedCar {
  ShiftCarState state{};
  ShiftCarDamageDesc damage{};
  bool has_damage = false;
  uint32_t car_addr = 0u;
  uint32_t pres_addr = 0u;
  uint32_t car_model_addr = 0u;
  XenosTextureDesc gauge_tex{};
  XenosTextureDesc livery_tex{};
};

inline uint16_t FloatToHalf(float f) {
  uint32_t x = 0u;
  std::memcpy(&x, &f, sizeof(x));
  const uint32_t sign = (x >> 16) & 0x8000u;
  const int32_t exp = int32_t((x >> 23) & 0xFFu) - 127 + 15;
  uint32_t mant = x & 0x7FFFFFu;
  if (exp <= 0) {
    if (exp < -10) return static_cast<uint16_t>(sign);
    mant |= 0x800000u;
    const uint32_t shift = uint32_t(14 - exp);
    return static_cast<uint16_t>(sign | ((mant + (1u << (shift - 1u))) >> shift));
  }
  if (exp >= 31) return static_cast<uint16_t>(sign | 0x7C00u);
  return static_cast<uint16_t>(sign | (uint32_t(exp) << 10) | ((mant + 0x1000u) >> 13));
}

inline ShiftAnimBone32 PackMat44ToAnimBone32(const float row_major_m[16]) {
  ShiftAnimBone32 b{};
  // Row-major guest 4x4: rows 0..2 = basis, row 3 = translation [12, 13, 14].
  b.trans[0] = std::isfinite(row_major_m[12]) ? row_major_m[12] : 0.0f;
  b.trans[1] = std::isfinite(row_major_m[13]) ? row_major_m[13] : 0.0f;
  b.trans[2] = std::isfinite(row_major_m[14]) ? row_major_m[14] : 0.0f;
  // Store 3x3 rotation row-major for carview::decode_autovista_bone_matrix:
  // col c of Vulkan model matrix = [r[c], r[3+c], r[6+c]] = guest row c.
  const float r[9] = {
      row_major_m[0], row_major_m[4], row_major_m[8],
      row_major_m[1], row_major_m[5], row_major_m[9],
      row_major_m[2], row_major_m[6], row_major_m[10],
  };
  for (int i = 0; i < 9; ++i) {
    b.rot_f16[i] = FloatToHalf(std::isfinite(r[i]) ? r[i] : ((i % 4 == 0) ? 1.0f : 0.0f));
  }
  b.pad = 0u;
  return b;
}

inline bool PathContainsSlod(const std::string& raw_path) {
  std::string up = raw_path;
  for (char& c : up) {
    if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
  }
  return up.find("_SLOD") != std::string::npos;
}

inline std::string ExtractCarMediaStem(const std::string& raw_path) {
  if (raw_path.empty()) return {};
  size_t slash = raw_path.find_last_of("\\/");
  std::string base = (slash != std::string::npos) ? raw_path.substr(slash + 1u) : raw_path;
  size_t dot = base.find('.');
  if (dot != std::string::npos) base.resize(dot);
  // Strip optional _SLOD suffix so Shift Engine resolves base carbin & prefers SLOD via prefer_slod.
  if (base.size() > 5u) {
    std::string tail = base.substr(base.size() - 5u);
    for (char& c : tail) {
      if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    }
    if (tail == "_SLOD") base.resize(base.size() - 5u);
  }
  return base;
}

inline uint32_t XenosTile2D(uint32_t x, uint32_t y, uint32_t pitch_blocks, uint32_t log2_bpb) {
  const uint32_t macro = ((x >> 5) + (y >> 5) * ((pitch_blocks + 31u) >> 5)) << (log2_bpb + 7u);
  const uint32_t micro = (((x & 7u) + ((y & 6u) << 2)) << log2_bpb);
  const uint32_t offset =
      macro + ((micro & ~15u) << 1) + (micro & 15u) + ((y & 8u) << (3u + log2_bpb));
  return (((offset & ~511u) << 3) + ((offset & 448u) << 2) + (offset & 63u) + ((y & 16u) << 7) +
          (((((y & 8u) >> 2) + (x >> 3)) & 3u) << 6) + ((y & 1u) << 4u)) >>
         log2_bpb;
}

// Resolves live CRaceSession* directly from TU4's CRaceManager singleton:
//   *(u32*)0x82DC3830 -> CRaceManager* -> *(+4) CGameMode* -> *(+4) CRaceSession*
// Validates vtable == 0x82001F88 (fails loudly / returns 0 on non-race screens).
template <typename ReadU32Fn>
inline uint32_t ResolveFm4RaceSession(ReadU32Fn&& read_u32) {
  uint32_t race_mgr = 0u, game_mode = 0u, session = 0u, vtbl = 0u;
  if (!read_u32(kRaceManagerSingletonAddr, race_mgr) || race_mgr < 0x10000u) return 0u;
  if (!read_u32(race_mgr + 4u, game_mode) || game_mode < 0x10000u) return 0u;
  if (!read_u32(game_mode + 4u, session) || session < 0x10000u) return 0u;
  if (!read_u32(session + 0u, vtbl) || vtbl != kRaceSessionVtable) return 0u;
  return session;
}

// Parses a Xenos IDirect3DTexture9 descriptor from an FM4 32 B CTextureHandle:
//   handle + 28 -> CTextureResource* -> +192 (0xC0) -> CTexture* -> +4 -> D3DTexture9*
template <typename ReadU32Fn>
inline bool ParseFm4TextureHandle(uint32_t handle_addr, ReadU32Fn&& read_u32,
                                  XenosTextureDesc& out) {
  out = {};
  if (handle_addr < 0x10000u) return false;
  uint32_t tex_res = 0u, ctex = 0u, d3dtex = 0u;
  if (!read_u32(handle_addr + kTexHandleResourcePtrOfs, tex_res) || tex_res < 0x10000u)
    return false;
  if (!read_u32(tex_res + kTexResourceCTexPtrOfs, ctex) || ctex < 0x10000u) return false;
  if (!read_u32(ctex + kCTexD3D9PtrOfs, d3dtex) || d3dtex < 0x10000u) return false;

  uint32_t f0 = 0u, f1 = 0u, f2 = 0u;
  if (!read_u32(d3dtex + kD3D9TexFetch0Ofs, f0) || !read_u32(d3dtex + kD3D9TexFetch1Ofs, f1) ||
      !read_u32(d3dtex + kD3D9TexFetch2Ofs, f2)) {
    return false;
  }
  const uint32_t phys = f1 & 0x1FFFF000u;
  const uint32_t fmt = f1 & 0x3Fu;
  const uint32_t w = (f2 & 0x1FFFu) + 1u;
  const uint32_t h = ((f2 >> 13u) & 0x1FFFu) + 1u;
  const bool fmt_ok =
      (fmt == 0x12u || fmt == 0x33u || fmt == 0x14u || fmt == 0x35u || fmt == 0x06u || fmt == 0x32u);
  if (!phys || !fmt_ok || w < 32u || h < 32u || w > 2048u || h > 2048u) return false;
  out.valid = true;
  out.phys_addr = phys;
  out.data_format = fmt;
  out.width = w;
  out.height = h;
  out.pitch_px = ((f0 >> 22u) & 0x1FFu) * 32u;
  out.endian = (f1 >> 6u) & 3u;
  out.tiled = (f0 >> 31u) != 0u;
  return true;
}

// Zero-decode Xenos untile + endian swap into Vulkan BC1/BC3/RGBA8 payload.
inline bool UntileXenosTextureBlocks(const uint8_t* phys_bytes, size_t phys_size,
                                     const XenosTextureDesc& desc, std::vector<uint8_t>& out,
                                     uint32_t& out_format) {
  if (!phys_bytes || !desc.valid || desc.width == 0u || desc.height == 0u) return false;
  const bool is_dxt1 = (desc.data_format == 0x12u || desc.data_format == 0x33u);
  const bool is_dxt5 = (desc.data_format == 0x14u || desc.data_format == 0x35u);
  const bool is_rgba8 = (desc.data_format == 0x06u || desc.data_format == 0x32u);
  if (is_dxt1 || is_dxt5) {
    const uint32_t bw = (desc.width + 3u) / 4u;
    const uint32_t bh = (desc.height + 3u) / 4u;
    const uint32_t pitch_hint_b = (desc.pitch_px >= desc.width) ? ((desc.pitch_px + 3u) / 4u) : bw;
    const uint32_t pitch_b = desc.tiled ? ((pitch_hint_b + 31u) & ~31u) : pitch_hint_b;
    const uint32_t h_b = desc.tiled ? ((bh + 31u) & ~31u) : bh;
    const uint32_t bpb = is_dxt5 ? 16u : 8u;
    const uint32_t log2_bpb = is_dxt5 ? 4u : 3u;
    const size_t req_bytes = size_t(pitch_b) * size_t(h_b) * bpb;
    if (req_bytes == 0u || req_bytes > phys_size) return false;
    out.resize(size_t(bw) * size_t(bh) * bpb);
    const bool swap16 = (desc.endian == 1u || desc.endian == 0u);
    const bool swap32 = (desc.endian == 2u);
    for (uint32_t by = 0u; by < bh; ++by) {
      for (uint32_t bx = 0u; bx < bw; ++bx) {
        const uint32_t bi =
            desc.tiled ? XenosTile2D(bx, by, pitch_b, log2_bpb) : (by * pitch_b + bx);
        const uint8_t* s = phys_bytes + size_t(bi) * bpb;
        uint8_t* d = out.data() + (size_t(by) * bw + bx) * bpb;
        if (swap32) {
          for (uint32_t k = 0u; k < bpb; k += 4u) {
            d[k + 0] = s[k + 3];
            d[k + 1] = s[k + 2];
            d[k + 2] = s[k + 1];
            d[k + 3] = s[k + 0];
          }
        } else if (swap16) {
          for (uint32_t k = 0u; k < bpb; k += 2u) {
            d[k + 0] = s[k + 1];
            d[k + 1] = s[k + 0];
          }
        } else {
          std::memcpy(d, s, bpb);
        }
      }
    }
    out_format = is_dxt5 ? SHIFT_LIVERY_FMT_BC3 : SHIFT_LIVERY_FMT_BC1;
    return true;
  }
  if (is_rgba8) {
    const uint32_t pitch_hint = (desc.pitch_px >= desc.width) ? desc.pitch_px : desc.width;
    const uint32_t pitch = desc.tiled ? ((pitch_hint + 31u) & ~31u) : pitch_hint;
    const uint32_t h_al = desc.tiled ? ((desc.height + 31u) & ~31u) : desc.height;
    const size_t req_bytes = size_t(pitch) * size_t(h_al) * 4u;
    if (req_bytes == 0u || req_bytes > phys_size) return false;
    out.resize(size_t(desc.width) * size_t(desc.height) * 4u);
    for (uint32_t y = 0u; y < desc.height; ++y) {
      for (uint32_t x = 0u; x < desc.width; ++x) {
        const uint32_t idx = desc.tiled ? XenosTile2D(x, y, pitch, 2u) : (y * pitch + x);
        const uint8_t* s = phys_bytes + size_t(idx) * 4u;
        // Xenos BE A8R8G8B8 -> Vulkan RGBA8
        uint8_t* d = &out[(size_t(y) * desc.width + x) * 4u];
        d[0] = s[1];  // R
        d[1] = s[2];  // G
        d[2] = s[3];  // B
        d[3] = s[0];  // A
      }
    }
    out_format = SHIFT_LIVERY_FMT_RGBA8;
    return true;
  }
  return false;
}

template <typename ReadU32Fn>
inline uint32_t UnwrapCarPresentation(uint32_t iface_addr, ReadU32Fn&& read_u32) {
  if (iface_addr < 0x10000u) return 0u;
  uint32_t vtbl = 0u;
  if (!read_u32(iface_addr, vtbl)) return 0u;
  if (IsFm4CarPresDeferredVtable(vtbl)) {
    uint32_t inner = 0u;
    if (!read_u32(iface_addr + 4u, inner) || inner < 0x10000u) return 0u;
    if (!read_u32(inner, vtbl)) return 0u;
    iface_addr = inner;
  }
  if (vtbl < 0x82000000u || vtbl >= 0x84000000u || (vtbl & 3u) != 0u) return 0u;
  return iface_addr;
}

template <typename ReadU32Fn, typename ReadU8Fn, typename ReadF32Fn>
inline void ReadFm4CarPaintFromPres(uint32_t pres_addr, ReadU32Fn&& /*read_u32*/,
                                    ReadU8Fn&& read_u8, ReadF32Fn&& read_f32, ShiftCarState& cs) {
  if (pres_addr < 0x10000u) return;
  const uint32_t mat0 = pres_addr + kCarPresMaterialsOfs;
  uint8_t has_c1 = 0u;
  if (read_u8(mat0 + kCarMaterialHasColor1Ofs, has_c1) && has_c1 != 0u) {
    float r = 0.0f, g = 0.0f, b = 0.0f;
    if (read_f32(mat0 + kCarMaterialColor1Ofs + 0u, r) &&
        read_f32(mat0 + kCarMaterialColor1Ofs + 4u, g) &&
        read_f32(mat0 + kCarMaterialColor1Ofs + 8u, b) &&
        std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && r >= -0.01f && r <= 2.0f &&
        g >= -0.01f && g <= 2.0f && b >= -0.01f && b <= 2.0f) {
      cs.paint_rgb[0] = std::clamp(r, 0.0f, 1.0f);
      cs.paint_rgb[1] = std::clamp(g, 0.0f, 1.0f);
      cs.paint_rgb[2] = std::clamp(b, 0.0f, 1.0f);
      cs.has_paint_override = 1u;
    }
  }
  uint8_t has_c2 = 0u;
  if (read_u8(mat0 + kCarMaterialHasColor2Ofs, has_c2) && has_c2 != 0u) {
    float r = 0.0f, g = 0.0f, b = 0.0f;
    if (read_f32(mat0 + kCarMaterialColor2Ofs + 0u, r) &&
        read_f32(mat0 + kCarMaterialColor2Ofs + 4u, g) &&
        read_f32(mat0 + kCarMaterialColor2Ofs + 8u, b) &&
        std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && r >= -0.01f && r <= 2.0f &&
        g >= -0.01f && g <= 2.0f && b >= -0.01f && b <= 2.0f) {
      cs.stripe_rgb[0] = std::clamp(r, 0.0f, 1.0f);
      cs.stripe_rgb[1] = std::clamp(g, 0.0f, 1.0f);
      cs.stripe_rgb[2] = std::clamp(b, 0.0f, 1.0f);
      cs.has_stripe_override = 2u;
    }
  }
}

template <typename ReadU32Fn, typename ReadU8Fn, typename ReadF32Fn>
inline bool ExtractFm4CarDamage(uint32_t car_model_addr, float body_dirt, ReadU32Fn&& read_u32,
                                ReadU8Fn&& read_u8, ReadF32Fn&& read_f32, ShiftCarDamageDesc& out) {
  out = {};
  out.body_dirt = std::clamp(std::isfinite(body_dirt) ? body_dirt : 0.0f, 0.0f, 1.0f);
  if (car_model_addr < 0x10000u) return false;
  uint32_t begin = 0u, end = 0u;
  if (!read_u32(car_model_addr + kCarModelSubModelsBegin, begin) ||
      !read_u32(car_model_addr + kCarModelSubModelsEnd, end) ||
      begin < 0x10000u || end < begin || ((end - begin) & 7u) != 0u) {
    return false;
  }
  const uint32_t count = std::min<uint32_t>((end - begin) / 8u, 256u);
  float max_dmg = 0.0f;
  uint32_t detached_mask = 0u;
  uint32_t glass_broken_mask = 0u;
  for (uint32_t i = 0u; i < count; ++i) {
    uint32_t part = 0u;
    if (!read_u32(begin + i * 8u, part) || part < 0x10000u) continue;
    std::string pname;
    (void)fm4_world_oids::ReadGuestStdString(part, read_u32, read_u8, pname, 64u);
    for (char& ch : pname) {
      if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
    }
    uint8_t det = 0u;
    if (read_u8(part + kCarSubModelDetachedU8Ofs, det) && det != 0u) {
      if (pname.rfind("bumperf", 0) == 0) detached_mask |= (1u << 0);
      else if (pname.rfind("bumperr", 0) == 0) detached_mask |= (1u << 1);
      else if (pname.rfind("mirrorl", 0) == 0) detached_mask |= (1u << 2);
      else if (pname.rfind("mirrorr", 0) == 0) detached_mask |= (1u << 3);
      else if (pname.rfind("wing", 0) == 0 || pname.rfind("spoiler", 0) == 0)
        detached_mask |= (1u << 4);
      else if (pname.rfind("exhaustl", 0) == 0) detached_mask |= (1u << 6);
      else if (pname.rfind("exhaustr", 0) == 0) detached_mask |= (1u << 7);
      else if (pname.rfind("exhaust", 0) == 0) detached_mask |= (1u << 5);
    }
    float raw_dmg = 0.0f;
    if (read_f32(part + kCarSubModelDamageF32Ofs, raw_dmg) && std::isfinite(raw_dmg) &&
        raw_dmg > 0.0f && raw_dmg <= 100.0f) {
      max_dmg = std::max(max_dmg, std::min(raw_dmg, 1.0f));
    } else {
      raw_dmg = 0.0f;
    }
    const bool is_glass = pname.rfind("glass", 0) == 0 || pname.rfind("lexan", 0) == 0 ||
                          pname.find("windsh") != std::string::npos;
    if (is_glass) {
      const float gd = std::clamp(1.0f - std::exp(-raw_dmg), 0.0f, 1.0f);
      uint8_t gb = 0u;
      (void)read_u8(part + kCarSubModelGlassBrokenU8Ofs, gb);
      int pane = -1;
      if (pname == "glassf" || pname == "lexanf" || pname.find("windsh") != std::string::npos)
        pane = 0;
      else if (pname == "glassr" || pname == "lexanr")
        pane = 1;
      else if (pname.rfind("glassl", 0) == 0 || pname.rfind("lexanl", 0) == 0 ||
               pname == "glassfl" || pname == "glassrl")
        pane = 2;
      else if (pname.rfind("glassr", 0) == 0 || pname.rfind("lexanr", 0) == 0 ||
               pname == "glassfr" || pname == "glassrr")
        pane = 3;
      else if (pname.rfind("glasst", 0) == 0 || pname.rfind("lexant", 0) == 0)
        pane = 4;
      if (pane >= 0 && pane < 5) {
        out.glass_damage[pane] = std::max(out.glass_damage[pane], gd);
        if (gb != 0u && pane > 0) glass_broken_mask |= (1u << uint32_t(pane));
      }
    }
  }
  out.overall_damage = max_dmg;
  out.detached_mask = detached_mask;
  out.glass_broken_mask = glass_broken_mask;
  return true;
}

// Extracts up to 16 live race cars from CRaceSession + 104/+108 (TU v4).
// Uses 60 Hz presentation-latched CCarPresentation_Unified + 912 (kCarPresWorldMatOfs,
// matching the guest presentation camera v_guest to eliminate 360 Hz physics/camera
// desync jitter!), falling back to CPhysicsBody (dyn - 2400) CG + R * local_origin_offset
// only before presentation matrices initialize. Wheel stride is FM4's verified 1056 B.
template <typename ReadU32Fn, typename ReadU8Fn, typename ReadF32Fn>
inline bool ExtractFm4RaceCars(
    uint32_t race_session_addr, ReadU32Fn&& read_u32, ReadU8Fn&& read_u8, ReadF32Fn&& read_f32,
    bool negate_world_z, std::vector<Fm4ExtractedCar>& out_cars,
    CoherentSimPoseSnapshot* out_pose_snap = nullptr,
    const std::unordered_map<uint32_t, std::array<float, 16>>* latched_pres_mats = nullptr) {
  out_cars.clear();
  if (out_pose_snap) {
    out_pose_snap->car_count = 0u;
    out_pose_snap->valid = 0u;
  }
  if (race_session_addr < 0x10000u) return false;
  uint32_t vec_beg = 0u, vec_end = 0u;
  if (!read_u32(race_session_addr + kRaceSessionCarsVecBegin, vec_beg) ||
      !read_u32(race_session_addr + kRaceSessionCarsVecEnd, vec_end)) {
    return false;
  }
  if (vec_beg == 0u && vec_end == 0u) return true;
  if (vec_beg < 0x10000u || vec_end < vec_beg || ((vec_end - vec_beg) & 3u) != 0u) return false;
  const uint32_t raw_count = (vec_end - vec_beg) >> 2;
  if (raw_count > 64u) return false;

  const float zsf = negate_world_z ? -1.0f : 1.0f;
  const uint32_t count = std::min(raw_count, kMaxRaceCars);
  out_cars.reserve(count);

  for (uint32_t i = 0u; i < count; ++i) {
    uint32_t car_addr = 0u;
    if (!read_u32(vec_beg + i * 4u, car_addr) || car_addr < 0x10000u) continue;
    uint32_t dyn_addr = 0u;
    if (!read_u32(car_addr + kCarDynamicsPtrOfs, dyn_addr) ||
        dyn_addr < kPhysBodyDeltaFromDyn + 0x10000u) {
      continue;
    }
    const uint32_t body_addr = dyn_addr - kPhysBodyDeltaFromDyn;

    float cg[3]{}, rx[3]{}, ry[3]{}, rz[3]{}, vel[3]{}, loff[3]{};
    bool ok = true;
    for (int k = 0; k < 3; ++k) {
      ok = ok && read_f32(body_addr + kPhysBodyPosCgOfs + uint32_t(k) * 4u, cg[k]) &&
           read_f32(body_addr + kPhysBodyBasisRxOfs + uint32_t(k) * 4u, rx[k]) &&
           read_f32(body_addr + kPhysBodyBasisRyOfs + uint32_t(k) * 4u, ry[k]) &&
           read_f32(body_addr + kPhysBodyBasisRzOfs + uint32_t(k) * 4u, rz[k]);
      (void)read_f32(body_addr + kPhysBodyLinVelOfs + uint32_t(k) * 4u, vel[k]);
      if (!read_f32(body_addr + kPhysBodyLocalOriginOfs + uint32_t(k) * 4u, loff[k]) ||
          !std::isfinite(loff[k]) || std::fabs(loff[k]) > 10.0f) {
        loff[k] = 0.0f;
      }
    }
    if (!ok) continue;
    bool all_finite = true;
    for (int k = 0; k < 3; ++k) {
      if (!std::isfinite(cg[k]) || !std::isfinite(rx[k]) || !std::isfinite(ry[k]) ||
          !std::isfinite(rz[k])) {
        all_finite = false;
      }
      if (!std::isfinite(vel[k])) vel[k] = 0.0f;
    }
    if (!all_finite) continue;
    const float rlen2 = rx[0] * rx[0] + rx[1] * rx[1] + rx[2] * rx[2];
    if (rlen2 < 0.25f || rlen2 > 2.25f) continue;

    // Verified ICarDynamics[190] (sub_82821E38 -> sub_8235E838):
    //   origin_world = CG + R * local_origin_offset
    double wx = double(cg[0]) + double(rx[0]) * loff[0] + double(ry[0]) * loff[1] +
                double(rz[0]) * loff[2];
    double wy = double(cg[1]) + double(rx[1]) * loff[0] + double(ry[1]) * loff[1] +
                double(rz[1]) * loff[2];
    double wz = double(cg[2]) + double(rx[2]) * loff[0] + double(ry[2]) * loff[1] +
                double(rz[2]) * loff[2];

    // Prefer 60 Hz render-thread latched CCarPresentation_Unified::SetWorldTransform
    // (sub_823779A8, keyed by pres_addr/car_addr and snapshotted atomically with v_guest)
    // so chassis transforms stay temporally locked to the driving camera with 0 physics lead!
    uint32_t pres_raw = 0u;
    uint32_t pres_addr = 0u;
    if (read_u32(car_addr + kCarPresentationPtrOfs, pres_raw)) {
      pres_addr = UnwrapCarPresentation(pres_raw, read_u32);
    }
    bool used_pres_mat = false;
    float pres_m[16]{};
    bool have_latched_m = false;
    bool have_pres_m = false;
    if (latched_pres_mats != nullptr) {
      auto pit = (pres_addr != 0u) ? latched_pres_mats->find(pres_addr) : latched_pres_mats->end();
      if (pit == latched_pres_mats->end() && pres_raw != 0u) {
        pit = latched_pres_mats->find(pres_raw);
      }
      if (pit == latched_pres_mats->end()) {
        pit = latched_pres_mats->find(car_addr);
      }
      if (pit != latched_pres_mats->end()) {
        std::memcpy(pres_m, pit->second.data(), sizeof(pres_m));
        have_latched_m = true;
        have_pres_m = true;
      }
    }
    if (!have_pres_m && pres_addr != 0u) {
      uint32_t pvtbl = 0u;
      if (read_u32(pres_addr, pvtbl) && IsFm4CarPresVtable(pvtbl)) {
        bool read_ok = true;
        for (int mi = 0; mi < 16; ++mi) {
          if (!read_f32(pres_addr + kCarPresWorldMatOfs + uint32_t(mi) * 4u, pres_m[mi])) {
            read_ok = false;
            break;
          }
        }
        have_pres_m = read_ok;
      }
    }
    if (have_pres_m) {
      double ppos[3]{};
      float prx[3]{}, pry[3]{}, prz[3]{};
      if (DecodeCarPresWorldMat(pres_m, ppos, prx, pry, prz)) {
        const double non_origin =
            std::fabs(ppos[0]) + std::fabs(ppos[1]) + std::fabs(ppos[2]);
        const double ddx = ppos[0] - wx;
        const double ddy = ppos[1] - wy;
        const double ddz = ppos[2] - wz;
        const double dist2 = ddx * ddx + ddy * ddy + ddz * ddz;
        // When atomically latched alongside v_guest on the render thread, trust the
        // latched matrix even if 360 Hz physics ran ahead during a frame stall; only
        // guard against uninitialized (0,0,0) matrices.
        const bool sane = have_latched_m ? (non_origin > 1e-3 || dist2 < 25.0)
                                         : (dist2 < 25.0);
        if (sane) {
          wx = ppos[0];
          wy = ppos[1];
          wz = ppos[2];
          for (int k = 0; k < 3; ++k) {
            rx[k] = prx[k];
            ry[k] = pry[k];
            rz[k] = prz[k];
          }
          used_pres_mat = true;
        }
      }
    }
    (void)used_pres_mat;

    std::string media_name;
    (void)fm4_world_oids::ReadGuestStdString(car_addr + kCarMediaNameStrOfs, read_u32, read_u8,
                                             media_name, 63u);
    uint32_t raw_slot = i;
    (void)read_u32(car_addr + kCarRaceSlotI32Ofs, raw_slot);
    if (raw_slot >= kMaxRaceCars) raw_slot = i;

    Fm4ExtractedCar ec{};
    ec.car_addr = car_addr;
    ec.pres_addr = pres_addr;
    ShiftCarState& cs = ec.state;
    cs.stable_id = uint64_t(car_addr);
    cs.car_id = int32_t(raw_slot);
    if (!media_name.empty()) {
      const size_t n = std::min<size_t>(media_name.size(), sizeof(cs.media_name) - 1u);
      std::memcpy(cs.media_name, media_name.data(), n);
      cs.media_name[n] = '\0';
    }
    cs.position[0] = wx;
    cs.position[1] = wy;
    cs.position[2] = wz * double(zsf);

    float crx[3] = {rx[0], rx[1], rx[2] * zsf};
    float cry[3] = {ry[0], ry[1], ry[2] * zsf};
    float crz[3] = {rz[0] * zsf, rz[1] * zsf, rz[2]};
    OrthonormalizeBasis(crx, cry, crz);
    fm4_world_oids::BasisRowsToQuatFm4(crx, cry, crz, cs.orientation_quat);
    cs.velocity[0] = vel[0];
    cs.velocity[1] = vel[1];
    cs.velocity[2] = vel[2] * zsf;
    cs.is_player = (i == 0u || raw_slot == 0u) ? 1u : 0u;
    cs.exact_chassis_transform = 1u;
    cs.fade_alpha = 1.0f;

    float omega = 0.0f, max_rads = 0.0f, red_rads = 0.0f, speed_mps = 0.0f;
    (void)read_f32(dyn_addr + kDynEngineOmegaOfs, omega);
    (void)read_f32(dyn_addr + kDynMaxRadsOfs, max_rads);
    (void)read_f32(dyn_addr + kDynRedlineRadsOfs, red_rads);
    (void)read_f32(dyn_addr + kDynSpeedMpsOfs, speed_mps);
    const float denom_rads = (std::isfinite(red_rads) && red_rads > 100.0f)
                                 ? red_rads
                                 : ((std::isfinite(max_rads) && max_rads > 100.0f) ? max_rads
                                                                                   : 800.0f);
    cs.rpm_norm = (std::isfinite(omega) && omega > 0.0f) ? std::clamp(omega / denom_rads, 0.0f, 1.0f)
                                                         : 0.0f;
    cs.speed_mps = (std::isfinite(speed_mps) && speed_mps >= 0.0f && speed_mps < 200.0f) ? speed_mps
                                                                                         : 0.0f;

    uint8_t raw_gear = 1u;
    if (read_u8(dyn_addr + kDynGearU8Ofs, raw_gear)) {
      cs.gear = (raw_gear == 0u) ? int8_t(-1) : int8_t(std::min<uint8_t>(raw_gear, 8u));
    }
    float gas = 0.0f, brake = 0.0f, steer = 0.0f, hb = 0.0f;
    (void)read_f32(dyn_addr + kDynControlsGasOfs, gas);
    (void)read_f32(dyn_addr + kDynControlsBrakeOfs, brake);
    (void)read_f32(dyn_addr + kDynControlsSteerOfs, steer);
    (void)read_f32(dyn_addr + kDynControlsHandbrakeOfs, hb);
    uint32_t shift_st = 0u;
    (void)read_u32(dyn_addr + kDynControlsShiftStateOfs, shift_st);
    cs.throttle = std::isfinite(gas) ? std::clamp(gas, 0.0f, 1.0f) : 0.0f;
    cs.handbrake = (std::isfinite(hb) && hb > 0.25f) ? 1u : 0u;
    cs.shifting = (shift_st != 0u) ? 1u : 0u;
    cs.steer_wheel_rad = std::isfinite(steer) ? std::clamp(steer * 2.2f, -3.5f, 3.5f) : 0.0f;

    // 4 wheels at dyn + 3760 + w * 1056 (FL, FR, RL, RR):
    bool any_valid_hub = false;
    float max_front_bt = 0.0f, max_rear_bt = 0.0f;
    for (uint32_t w = 0u; w < 4u; ++w) {
      const uint32_t wa = dyn_addr + kDynWheelsBaseOfs + w * kDynWheelStride;
      auto& ws = cs.wheels[w];
      float spin = 0.0f, wom = 0.0f, wst = 0.0f, wrad = 0.33f, btemp = 0.0f;
      float slip_r = 0.0f, slip_a = 0.0f;
      uint8_t contact = 0u, surf = 0u;
      (void)read_f32(wa + kWheelSpinRadOfs, spin);
      (void)read_f32(wa + kWheelOmegaRadSOfs, wom);
      (void)read_f32(wa + kWheelSteerRadOfs, wst);
      (void)read_f32(wa + kWheelRadiusF32Ofs, wrad);
      (void)read_f32(wa + kWheelBrakeTempOfs, btemp);
      (void)read_f32(wa + kWheelSlipRatioOfs, slip_r);
      (void)read_f32(wa + kWheelSlipAngleOfs, slip_a);
      (void)read_u8(wa + kWheelContactU8Ofs, contact);
      (void)read_u8(wa + kWheelSurfaceTypeIdOfs, surf);

      ws.spin_rad = std::isfinite(spin) ? spin : 0.0f;
      ws.omega_rad_s = std::isfinite(wom) ? wom : 0.0f;
      ws.steer_rad = (std::isfinite(wst) && std::fabs(wst) < 1.5f) ? wst : 0.0f;
      ws.radius = (std::isfinite(wrad) && wrad > 0.15f && wrad < 0.85f) ? wrad : 0.33f;
      ws.slip_ratio = std::isfinite(slip_r) ? slip_r : 0.0f;
      ws.slip_angle = std::isfinite(slip_a) ? slip_a : 0.0f;
      ws.contact = (contact != 0u) ? 1u : 0u;
      ws.surface_index = ws.contact ? surf : 0u;
      ws.right_side = (w == 1u || w == 3u) ? 1u : 0u;
      if (std::isfinite(btemp) && btemp > 300.0f) {
        const float glow = std::clamp((btemp - 300.0f) / 600.0f, 0.0f, 1.0f);
        if (w < 2u) max_front_bt = std::max(max_front_bt, glow);
        else max_rear_bt = std::max(max_rear_bt, glow);
      }

      float hpos[3]{};
      if (read_f32(wa + kWheelHubWorldPosOfs + 0u, hpos[0]) &&
          read_f32(wa + kWheelHubWorldPosOfs + 4u, hpos[1]) &&
          read_f32(wa + kWheelHubWorldPosOfs + 8u, hpos[2]) &&
          std::isfinite(hpos[0]) && std::isfinite(hpos[1]) && std::isfinite(hpos[2])) {
        const float dx = float(double(hpos[0]) - wx);
        const float dy = float(double(hpos[1]) - wy);
        const float dz = float(double(hpos[2]) - wz);
        const float lx = dx * rx[0] + dy * rx[1] + dz * rx[2];
        const float ly = dx * ry[0] + dy * ry[1] + dz * ry[2];
        const float lz = dx * rz[0] + dy * rz[1] + dz * rz[2];
        if (std::fabs(lx) < 3.0f && std::fabs(ly) < 2.5f && std::fabs(lz) < 4.5f &&
            (lx * lx + lz * lz) > 0.1f) {
          ws.local_centre[0] = lx;
          ws.local_centre[1] = ly;
          ws.local_centre[2] = lz * zsf;
          any_valid_hub = true;
        }
        if (ws.contact) {
          ws.has_contact_pos = 1u;
          ws.contact_pos[0] = hpos[0] - ry[0] * ws.radius;
          ws.contact_pos[1] = hpos[1] - ry[1] * ws.radius;
          ws.contact_pos[2] = (hpos[2] - ry[2] * ws.radius) * zsf;
        }
      }
    }
    cs.has_wheel_suspension = any_valid_hub ? 1u : 0u;
    cs.brake_glow_front = max_front_bt;
    cs.brake_glow_rear = max_rear_bt;

    // Presentation, paint, lights, damage, digital gauge, livery:
    if (ec.pres_addr) {
      ReadFm4CarPaintFromPres(ec.pres_addr, read_u32, read_u8, read_f32, cs);
      uint32_t model_ptr = 0u;
      if (read_u32(ec.pres_addr + kCarPresModelPtrOfs, model_ptr) && model_ptr >= 0x10000u) {
        ec.car_model_addr = model_ptr;
        float bl = 0.0f, rl = 0.0f;
        if (read_f32(model_ptr + kCarModelBrakeLightF32Ofs, bl) &&
            read_f32(model_ptr + kCarModelRevLightF32Ofs, rl)) {
          cs.has_lamp_vectors = 1u;
          cs.dynamic_lights_amount[0] = std::isfinite(bl) ? std::clamp(bl, 0.0f, 1.0f) : 0.0f;
          cs.dynamic_lights_amount[1] = std::isfinite(rl) ? std::clamp(rl, 0.0f, 1.0f) : 0.0f;
        }
        float dirt = 0.0f;
        (void)read_f32(car_addr + kCarBodyDirtF32Ofs, dirt);
        ec.has_damage = ExtractFm4CarDamage(model_ptr, dirt, read_u32, read_u8, read_f32, ec.damage);
        if (ec.has_damage) {
          float wheel_offroad = 0.0f;
          for (int w = 0; w < 4; ++w) {
            if (cs.wheels[w].contact && cs.wheels[w].surface_index > 1u) {
              wheel_offroad = std::max(wheel_offroad, std::clamp(std::fabs(cs.wheels[w].slip_ratio), 0.0f, 1.0f));
            }
          }
          ec.damage.tyre_dirt = std::clamp(std::max(ec.damage.tyre_dirt, dirt * 0.65f + wheel_offroad * 0.35f), 0.0f, 1.0f);
        }
        (void)ParseFm4TextureHandle(model_ptr + kCarModelLiverySetOfs, read_u32, ec.livery_tex);
      }
      if (!ec.livery_tex.valid) {
        (void)ParseFm4TextureHandle(ec.pres_addr + kCarPresLiveryHandleOfs, read_u32, ec.livery_tex);
      }
      (void)ParseFm4TextureHandle(ec.pres_addr + kCarPresGaugeHandleOfs, read_u32, ec.gauge_tex);
    }
    if (!ec.gauge_tex.valid) {
      (void)ParseFm4TextureHandle(car_addr + kCarDigitalGaugeHandleOfs, read_u32, ec.gauge_tex);
    }
    if (!cs.has_lamp_vectors) {
      cs.has_lamp_vectors = 1u;
      cs.dynamic_lights_amount[0] = (std::isfinite(brake) && brake > 0.1f) ? 1.0f : 0.0f;
      cs.dynamic_lights_amount[1] = (cs.gear < 0) ? 1.0f : 0.0f;
    }
    // Populate ABI v30 extended lamp vectors, exhaust backfire pulse, paint finish, and FM4 race gloves.
    cs.dynamic_lights_2[0] = cs.dynamic_lights_amount[0];
    cs.dynamic_lights_2[1] = cs.dynamic_lights_amount[1];
    cs.dynamic_lights_2[2] = cs.dynamic_lights_amount[2];
    cs.dynamic_lights_2[3] = cs.dynamic_lights_amount[3];
    cs.dynamic_lights_3[0] = cs.dynamic_lights_amount[0];
    cs.dynamic_lights_3[1] = cs.dynamic_lights_amount[1];
    cs.backfire_pulse = (cs.shifting && cs.rpm_norm > 0.72f) ? 1u : 0u;
    cs.driver_hands_mode = 0u;  // FM4 circuit racing gloves (Driver02)
    if (cs.has_paint_override == 0u) {
      cs.paint_finish = 0u;
    }

    // Also fill CoherentSimPoseSnapshot slot when requested (at 360 Hz sim-step commit!).
    if (out_pose_snap && out_pose_snap->car_count < CoherentSimPoseSnapshot::kMaxCars) {
      auto& cp = out_pose_snap->cars[out_pose_snap->car_count++];
      cp = {};
      cp.stable_id = car_addr;
      cp.race_slot = raw_slot;
      cp.exact_chassis_transform = 1u;
      cp.valid_vis_hubs = cs.has_wheel_suspension;
      cp.has_front_steer = 1u;
      cp.position[0] = cs.position[0];
      cp.position[1] = cs.position[1];
      cp.position[2] = cs.position[2];
      for (int k = 0; k < 3; ++k) {
        cp.rx[k] = crx[k];
        cp.ry[k] = cry[k];
        cp.rz[k] = crz[k];
        cp.velocity[k] = cs.velocity[k];
      }
      cp.front_steer_rad = 0.5f * (cs.wheels[0].steer_rad + cs.wheels[1].steer_rad);
      for (int w = 0; w < 4; ++w) {
        cp.wheels[w].omega_rad_s = cs.wheels[w].omega_rad_s;
        cp.wheels[w].spin_rad = cs.wheels[w].spin_rad;
        cp.wheels[w].steer_rad = cs.wheels[w].steer_rad;
        cp.wheels[w].radius = cs.wheels[w].radius;
        for (int k = 0; k < 3; ++k) {
          cp.wheels[w].local_centre[k] = cs.wheels[w].local_centre[k];
          cp.wheels[w].contact_pos[k] = cs.wheels[w].contact_pos[k];
        }
        cp.wheels[w].contact = cs.wheels[w].contact;
        cp.wheels[w].has_contact_pos = cs.wheels[w].has_contact_pos;
        cp.wheels[w].valid_vis_hub = cs.has_wheel_suspension;
      }
      if (cs.is_player) out_pose_snap->player_stable_id = car_addr;
      out_pose_snap->valid = 1u;
    }

    out_cars.push_back(std::move(ec));
  }
  return true;
}

// Tracks live CCarPresentation_Unified* instances for Homespace & Autovista *_SLOD
// (where CRaceSession is NULL) and captures exact Granny runtime part/bone transforms
// from CCarPresentation_Unified::SetPartTransform (sub_8294EE10).
class Fm4PresentationCarRegistry {
 public:
  static constexpr uint32_t kMaxBonesPerCar = 64u;

  struct Entry {
    uint32_t pres_addr = 0u;
    uint64_t last_seen_seq = 0u;
    std::string media_name;
    bool is_slod = false;
    bool has_part_bones = false;
    std::array<ShiftAnimBone32, kMaxBonesPerCar> bones{};
    uint16_t max_bone_count = 0u;
  };

  void OnLoadOrTouch(uint32_t pres_addr, const std::string& media_name, bool is_slod,
                     uint64_t seq) {
    if (!pres_addr) return;
    std::lock_guard<std::mutex> lock(mu_);
    auto& e = entries_[pres_addr];
    e.pres_addr = pres_addr;
    e.last_seen_seq = seq;
    if (!media_name.empty()) e.media_name = media_name;
    if (is_slod) e.is_slod = true;
  }

  void OnSetPartTransform(uint32_t pres_addr, uint32_t part_idx, const float row_major_m[16],
                          uint64_t seq) {
    if (!pres_addr || part_idx >= kMaxBonesPerCar || !row_major_m) return;
    std::lock_guard<std::mutex> lock(mu_);
    auto& e = entries_[pres_addr];
    e.pres_addr = pres_addr;
    e.last_seen_seq = seq;
    if (!e.has_part_bones) {
      // Initialize unarticulated slots to identity bone transform.
      const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
      const ShiftAnimBone32 id_bone = PackMat44ToAnimBone32(id);
      e.bones.fill(id_bone);
      e.has_part_bones = true;
    }
    e.bones[part_idx] = PackMat44ToAnimBone32(row_major_m);
    if (part_idx + 1u > e.max_bone_count) e.max_bone_count = uint16_t(part_idx + 1u);
  }

  void OnDestroy(uint32_t pres_addr) {
    if (!pres_addr) return;
    std::lock_guard<std::mutex> lock(mu_);
    entries_.erase(pres_addr);
  }

  void Clear() {
    std::lock_guard<std::mutex> lock(mu_);
    entries_.clear();
  }

  // Copies any articulated Autovista bones for `pres_addr` into `out_bones` and
  // sets `cs.bone_offset` / `cs.bone_count`.
  void AttachBones(uint32_t pres_addr, ShiftCarState& cs,
                   std::vector<ShiftAnimBone32>& out_bones) const {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = entries_.find(pres_addr);
    if (it == entries_.end() || !it->second.has_part_bones || it->second.max_bone_count == 0u) {
      return;
    }
    cs.bone_offset = uint32_t(out_bones.size());
    cs.bone_count = it->second.max_bone_count;
    out_bones.insert(out_bones.end(), it->second.bones.begin(),
                     it->second.bones.begin() + it->second.max_bone_count);
  }

  std::vector<Entry> SnapshotActive() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::vector<Entry> out;
    out.reserve(entries_.size());
    for (const auto& kv : entries_) out.push_back(kv.second);
    std::sort(out.begin(), out.end(),
              [](const Entry& a, const Entry& b) { return a.last_seen_seq > b.last_seen_seq; });
    return out;
  }

 private:
  mutable std::mutex mu_;
  std::unordered_map<uint32_t, Entry> entries_;
};

// Extracts showroom / Homespace / Autovista *_SLOD cars directly from live
// CCarPresentation_Unified entries when CRaceSession is NULL.
template <typename ReadU32Fn, typename ReadU8Fn, typename ReadF32Fn>
inline void ExtractFm4ShowroomCars(const Fm4PresentationCarRegistry& reg, ReadU32Fn&& read_u32,
                                   ReadU8Fn&& read_u8, ReadF32Fn&& read_f32, bool negate_world_z,
                                   bool force_slod, std::vector<Fm4ExtractedCar>& out_cars,
                                   std::vector<ShiftAnimBone32>& out_bones) {
  out_cars.clear();
  const auto entries = reg.SnapshotActive();
  const float zsf = negate_world_z ? -1.0f : 1.0f;

  for (const auto& e : entries) {
    uint32_t vtbl = 0u;
    if (!read_u32(e.pres_addr, vtbl) || !IsFm4CarPresVtable(vtbl)) continue;
    uint32_t model_ptr = 0u;
    if (!read_u32(e.pres_addr + kCarPresModelPtrOfs, model_ptr) || model_ptr < 0x10000u) continue;

    std::string raw_path;
    (void)fm4_world_oids::ReadGuestStdString(e.pres_addr + kCarPresCarbinPathStrOfs, read_u32,
                                             read_u8, raw_path, 128u);
    const bool path_slod = PathContainsSlod(raw_path);
    std::string stem = ExtractCarMediaStem(raw_path);
    if (stem.empty()) stem = e.media_name;
    if (stem.empty()) continue;

    float m[16]{};
    bool mat_ok = true;
    for (int i = 0; i < 16; ++i) {
      if (!read_f32(e.pres_addr + kCarPresWorldMatOfs + uint32_t(i) * 4u, m[i]) ||
          !std::isfinite(m[i])) {
        mat_ok = false;
        break;
      }
    }
    if (!mat_ok) continue;

    // sub_822E4DC8 (CCarPresentation_Unified::SetMatrix) premultiplies the car world
    // matrix by pres+4496 = diag(+1, +1, -1, +1) (verified sub_829572B0 + 0x82000F30),
    // giving det(m) == -1 with row 2 negated. Undo that Z-reflection before orthonormalizing.
    const float cx = m[1] * m[6] - m[2] * m[5];
    const float cy = m[2] * m[4] - m[0] * m[6];
    const float cz = m[0] * m[5] - m[1] * m[4];
    const float det = cx * m[8] + cy * m[9] + cz * m[10];
    const float z_undo = (det < 0.0f) ? -1.0f : 1.0f;

    float crx[3] = {m[0], m[1], m[2] * zsf};
    float cry[3] = {m[4], m[5], m[6] * zsf};
    float crz[3] = {m[8] * z_undo * zsf, m[9] * z_undo * zsf, m[10] * z_undo};
    const float rlen2 = crx[0] * crx[0] + crx[1] * crx[1] + crx[2] * crx[2];
    if (rlen2 < 0.25f || rlen2 > 2.25f) {
      crx[0] = 1.0f; crx[1] = 0.0f; crx[2] = 0.0f;
      cry[0] = 0.0f; cry[1] = 1.0f; cry[2] = 0.0f;
      crz[0] = 0.0f; crz[1] = 0.0f; crz[2] = 1.0f;
    } else {
      OrthonormalizeBasis(crx, cry, crz);
    }

    uint8_t slod_u8 = 0u;
    (void)read_u8(e.pres_addr + kCarPresIsSlodU8Ofs, slod_u8);

    Fm4ExtractedCar ec{};
    ec.pres_addr = e.pres_addr;
    ec.car_model_addr = model_ptr;
    ShiftCarState& cs = ec.state;
    cs.stable_id = uint64_t(e.pres_addr);
    cs.car_id = 0;
    const size_t n = std::min<size_t>(stem.size(), sizeof(cs.media_name) - 1u);
    std::memcpy(cs.media_name, stem.data(), n);
    cs.media_name[n] = '\0';
    cs.position[0] = double(m[12]);
    cs.position[1] = double(m[13]);
    cs.position[2] = double(m[14]) * double(zsf);
    fm4_world_oids::BasisRowsToQuatFm4(crx, cry, crz, cs.orientation_quat);
    cs.is_player = 1u;
    cs.prefer_slod = (slod_u8 != 0u || e.is_slod || path_slod || force_slod) ? 1u : 0u;
    cs.exact_chassis_transform = 1u;
    cs.fade_alpha = 1.0f;
    ReadFm4CarPaintFromPres(e.pres_addr, read_u32, read_u8, read_f32, cs);
    reg.AttachBones(e.pres_addr, cs, out_bones);
    (void)ParseFm4TextureHandle(model_ptr + kCarModelLiverySetOfs, read_u32, ec.livery_tex);
    if (!ec.livery_tex.valid) {
      (void)ParseFm4TextureHandle(e.pres_addr + kCarPresLiveryHandleOfs, read_u32, ec.livery_tex);
    }
    (void)ParseFm4TextureHandle(e.pres_addr + kCarPresGaugeHandleOfs, read_u32, ec.gauge_tex);

    out_cars.push_back(std::move(ec));
    if (out_cars.size() >= 4u) break;
  }
}

}  // namespace crimson::native_renderer::forzatech_bridge::fm4_cars
