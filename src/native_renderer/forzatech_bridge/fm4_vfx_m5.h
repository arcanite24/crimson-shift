#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <shift/forzatech_render_api.h>

#include "native_renderer/forzatech_bridge/fm4_world_oids.h"

namespace crimson::native_renderer::forzatech_bridge::fm4_vfx {

// =============================================================================
// Verified FM4 USA Retail TU v4 (4D530910, 0.0.4.8) M5 VFX, Crowd, Animated
// Model, and Skidmark offsets. Every constant below was verified directly from
// .local/generated/default/ and .local/re/wave3_wave4_re.md (zero guessing).
// =============================================================================

// 1. CSkidMarks (static singleton 0x82DC6630, vtbl 0x82001F0C):
//    Verified in sub_8243A0E0 (Clear), sub_8243A210 (AddQuad), sub_8243A510 (UpdateWheel).
inline constexpr uint32_t kSkidMarksSingletonAddr = 0x82DC6630u;
inline constexpr uint32_t kSkidMarksVtable = 0x82001F0Cu;
inline constexpr uint32_t kSkidVbPtrOfs = 5304u;       // 9000 * 28 B vertices
inline constexpr uint32_t kSkidIbPtrOfs = 5320u;       // 16000 * u16 ring buffer (4 per quad)
inline constexpr uint32_t kSkidUsedQuadsOfs = 69336u;  // 65536 + 3800
inline constexpr uint32_t kSkidIbReadOfs = 81612u;     // 65536 + 16076
inline constexpr uint32_t kSkidIbWriteOfs = 81616u;    // 65536 + 16080
inline constexpr uint32_t kSkidMaxVbVerts = 9000u;
inline constexpr uint32_t kSkidMaxIbIndices = 16000u;
inline constexpr uint32_t kSkidVbStride = 28u;
inline constexpr uint32_t kSkidMaxOutputQuads = 4000u;

// 2. CParticlePresentation_Unified (vtbl 0x82157E04, TRefCounted 0x820032CC)
//    -> +16 embedded CParticleSystemNew -> +4 RB-tree _Myhead -> 80 B SParticleNew ring.
//    Verified in sub_822A61F0, sub_82367378, sub_823AA5F0, sub_823562A0, sub_8236A7B0.
inline constexpr uint32_t kParticlePresUnifiedVtable = 0x82157E04u;
inline constexpr uint32_t kParticlePresRefCountedVtable = 0x820032CCu;
inline constexpr uint32_t kParticlePresSysOfs = 16u;
inline constexpr uint32_t kParticleSysTreeHeadOfs = 4u;
inline constexpr uint32_t kParticleNodeLeftOfs = 0u;
inline constexpr uint32_t kParticleNodeParentOfs = 4u;
inline constexpr uint32_t kParticleNodeRightOfs = 8u;
inline constexpr uint32_t kParticleNodeNameStrOfs = 12u;
inline constexpr uint32_t kParticleNodeEmitterPtrOfs = 40u;
inline constexpr uint32_t kParticleNodeIsNilU8Ofs = 45u;
inline constexpr uint32_t kEmitterRingDataPtrOfs = 40u;
inline constexpr uint32_t kEmitterRingHeadOfs = 44u;
inline constexpr uint32_t kEmitterRingCapOfs = 48u;
inline constexpr uint32_t kEmitterRingCountOfs = 52u;
inline constexpr uint32_t kParticleStride = 80u;
inline constexpr uint32_t kParticlePosOfs = 0u;        // float3
inline constexpr uint32_t kParticleSizeF16Ofs = 32u;   // fp16 half-extent
inline constexpr uint32_t kParticleRotF16Ofs = 34u;    // fp16 rotation_rad
inline constexpr uint32_t kParticleRemLifeF16Ofs = 36u;
inline constexpr uint32_t kParticleTotalLifeF16Ofs = 38u;
inline constexpr uint32_t kParticleVelF16Ofs = 44u;    // fp16[3]
inline constexpr uint32_t kParticleActiveU8Ofs = 68u;
inline constexpr uint32_t kMaxParticleEmitters = 128u;
inline constexpr uint32_t kMaxParticles = 4096u;

// 3. CCrowdPresentation_Unified (vtbl 0x82157AFC, TRefCounted 0x82157C74):
//    Verified in sub_8295C738, sub_8295AE78, sub_8295A008, sub_82875EB0, sub_82875F68.
inline constexpr uint32_t kCrowdPresUnifiedVtable = 0x82157AFCu;
inline constexpr uint32_t kCrowdPresRefCountedVtable = 0x82157C74u;
inline constexpr uint32_t kCrowdDensityRatioF32Ofs = 272u;
inline constexpr uint32_t kCrowdAnimTickI32Ofs = 288u;
inline constexpr uint32_t kCrowdVisVecBeginOfs = 400u;  // 12 B records (+4 spec_idx, +8 cid_slot)
inline constexpr uint32_t kCrowdVisVecEndOfs = 404u;
inline constexpr uint32_t kCrowdVisRecordStride = 12u;
inline constexpr uint32_t kCrowdClusterIdTablePtrOfs = 416u;  // 8 B entries: (u32 >> 2) & 0x3FFF
inline constexpr uint32_t kCrowdClustersBeginOfs = 492u;      // 52 B entries (+24..+32 origin)
inline constexpr uint32_t kCrowdClustersEndOfs = 496u;
inline constexpr uint32_t kCrowdClusterStride = 52u;
inline constexpr uint32_t kCrowdClusterOriginOfs = 24u;
inline constexpr uint32_t kCrowdSpecsPtrOfs = 524u;           // 16 B packed spectators
inline constexpr uint32_t kCrowdSpecStride = 16u;
inline constexpr uint32_t kCrowdGroupsPtrOfs = 540u;          // 140 B crowd groups (+0 class, +3 slot)
inline constexpr uint32_t kCrowdGroupStride = 140u;
inline constexpr uint32_t kCrowdLoadedU8Ofs = 808u;
inline constexpr uint32_t kMaxCrowdSpectators = 4096u;

// 4. CAnimatedModelPresentation_Unified (vtbl 0x820046E4, TRefCounted 0x82157C34):
//    Verified in sub_82956688, sub_82950918, sub_8294E890, sub_82951CA0, sub_828F6A68.
inline constexpr uint32_t kAnimPresUnifiedVtable = 0x820046E4u;
inline constexpr uint32_t kAnimPresRefCountedVtable = 0x82157C34u;
inline constexpr uint32_t kAnimPresCtrlResourcePtrOfs = 136u;  // +32 controller + 104 resource
inline constexpr uint32_t kAnimPresCtrlAnimTimeF32Ofs = 140u;  // +32 controller + 108 anim_time_s
inline constexpr uint32_t kAnimPresVisibleU8Ofs = 208u;
inline constexpr uint32_t kAnimPresWorldMatOfs = 240u;         // 4x4 float row-major world matrix
inline constexpr uint32_t kMaxAnimatedObjects = 256u;

inline bool IsFm4ParticlePresVtable(uint32_t vtbl) {
  return vtbl == kParticlePresUnifiedVtable || vtbl == kParticlePresRefCountedVtable;
}

inline bool IsFm4CrowdPresVtable(uint32_t vtbl) {
  return vtbl == kCrowdPresUnifiedVtable || vtbl == kCrowdPresRefCountedVtable;
}

inline bool IsFm4AnimPresVtable(uint32_t vtbl) {
  return vtbl == kAnimPresUnifiedVtable || vtbl == kAnimPresRefCountedVtable;
}

inline float HalfToFloat(uint16_t h) {
  const uint32_t sign = uint32_t(h & 0x8000u) << 16u;
  const uint32_t exp = (h >> 10u) & 0x1Fu;
  const uint32_t mant = h & 0x03FFu;
  uint32_t bits = 0u;
  if (exp == 0u) {
    if (mant != 0u) {
      // Subnormal IEEE-754 half -> normalized float32.
      uint32_t m = mant;
      int32_t e = -14;
      while ((m & 0x0400u) == 0u) {
        m <<= 1u;
        --e;
      }
      m &= 0x03FFu;
      bits = sign | (uint32_t(e + 127) << 23u) | (m << 13u);
    } else {
      bits = sign;
    }
  } else if (exp == 31u) {
    bits = sign | 0x7F800000u | (mant << 13u);
  } else {
    bits = sign | ((exp + 112u) << 23u) | (mant << 13u);
  }
  float f = 0.0f;
  std::memcpy(&f, &bits, sizeof(f));
  return f;
}

inline uint16_t FloatToHalf(float f) {
  uint32_t bits = 0u;
  std::memcpy(&bits, &f, sizeof(bits));
  const uint16_t sign = uint16_t((bits >> 16u) & 0x8000u);
  const int32_t exp = int32_t((bits >> 23u) & 0xFFu) - 127;
  const uint32_t mant = bits & 0x007FFFFFu;
  if (exp < -14) return sign;
  if (exp > 15) return uint16_t(sign | 0x7C00u);
  return uint16_t(sign | (uint32_t(exp + 15) << 10u) | (mant >> 13u));
}

inline uint64_t MixFnv64(uint64_t h, uint64_t v) {
  h ^= v;
  h *= 1099511628211ull;
  return h;
}

inline std::string NormalizePgeoStem(const std::string& raw) {
  if (raw.empty()) return {};
  size_t slash = raw.find_last_of("/\\");
  std::string s = (slash == std::string::npos) ? raw : raw.substr(slash + 1u);
  if (s.size() > 5u) {
    const std::string ext = s.substr(s.size() - 5u);
    if (ext == ".pgeo" || ext == ".PGEO" || ext == ".Pgeo") {
      s.resize(s.size() - 5u);
    }
  }
  return s;
}

inline void NormalizeBackfireName(char* name, size_t cap) {
  if (!name || cap < 9u) return;
  auto to_lo = [](char c) -> char {
    return (c >= 'A' && c <= 'Z') ? char(c + ('a' - 'A')) : c;
  };
  constexpr char kPrefix[] = "backfire";
  for (size_t i = 0u; i < 8u; ++i) {
    if (to_lo(name[i]) != kPrefix[i]) return;
  }
  if (name[8] < '0' || name[8] > '9') return;
  for (size_t i = 9u; i < cap && name[i] != '\0'; ++i) {
    if (name[i] < '0' || name[i] > '9') return;
  }
  name[8] = '\0';
}

// -----------------------------------------------------------------------------
// 1. CSkidMarks extractor (0x82DC6630)
// -----------------------------------------------------------------------------
template <typename ReadU32Fn, typename ReadU16Fn, typename ReadF32Fn>
bool ExtractFm4Skidmarks(uint32_t skid_base_addr, ReadU32Fn&& rd_u32, ReadU16Fn&& rd_u16,
                         ReadF32Fn&& rd_f32, bool negate_world_z,
                         std::vector<ShiftSkidQuadState>& out_quads, uint64_t& out_hash) {
  out_quads.clear();
  out_hash = 0u;
  if (!skid_base_addr) return false;

  uint32_t vtbl = 0u;
  if (!rd_u32(skid_base_addr, vtbl) || vtbl != kSkidMarksVtable) return false;

  uint32_t vb_ptr = 0u, ib_ptr = 0u, used_quads = 0u, ib_read = 0u, ib_write = 0u;
  if (!rd_u32(skid_base_addr + kSkidVbPtrOfs, vb_ptr) ||
      !rd_u32(skid_base_addr + kSkidIbPtrOfs, ib_ptr) ||
      !rd_u32(skid_base_addr + kSkidUsedQuadsOfs, used_quads) ||
      !rd_u32(skid_base_addr + kSkidIbReadOfs, ib_read) ||
      !rd_u32(skid_base_addr + kSkidIbWriteOfs, ib_write)) {
    return false;
  }
  if (!vb_ptr || !ib_ptr) return false;
  if (used_quads == 0u || ib_read > kSkidMaxIbIndices || ib_write > kSkidMaxIbIndices ||
      (ib_read & 3u) != 0u || (ib_write & 3u) != 0u) {
    return true;  // Valid empty skid ring; caller still sets AUTH_SKIDMARKS.
  }

  const float z_sign = negate_world_z ? -1.0f : 1.0f;
  uint64_t h = 14695981039346656037ull;
  auto emit_range = [&](uint32_t start_idx, uint32_t end_idx) {
    for (uint32_t idx = start_idx;
         idx + 4u <= end_idx && out_quads.size() < kSkidMaxOutputQuads; idx += 4u) {
      uint16_t vi[4]{};
      if (!rd_u16(ib_ptr + idx * 2u + 0u, vi[0]) || !rd_u16(ib_ptr + idx * 2u + 2u, vi[1]) ||
          !rd_u16(ib_ptr + idx * 2u + 4u, vi[2]) || !rd_u16(ib_ptr + idx * 2u + 6u, vi[3])) {
        break;
      }
      if (vi[0] >= kSkidMaxVbVerts || vi[1] >= kSkidMaxVbVerts || vi[2] >= kSkidMaxVbVerts ||
          vi[3] >= kSkidMaxVbVerts) {
        continue;
      }
      ShiftSkidQuadState q{};
      bool ok = true;
      for (int k = 0; k < 4; ++k) {
        const uint32_t vp = vb_ptr + uint32_t(vi[k]) * kSkidVbStride;
        if (!rd_f32(vp + 0u, q.v[k].pos[0]) || !rd_f32(vp + 4u, q.v[k].pos[1]) ||
            !rd_f32(vp + 8u, q.v[k].pos[2]) || !rd_f32(vp + 12u, q.v[k].u) ||
            !rd_f32(vp + 16u, q.v[k].v) || !rd_u32(vp + 24u, q.v[k].argb)) {
          ok = false;
          break;
        }
        q.v[k].pos[2] *= z_sign;
        if (!std::isfinite(q.v[k].pos[0]) || !std::isfinite(q.v[k].pos[1]) ||
            !std::isfinite(q.v[k].pos[2]) || !std::isfinite(q.v[k].u) ||
            !std::isfinite(q.v[k].v)) {
          ok = false;
          break;
        }
      }
      if (!ok) continue;
      h = MixFnv64(h, uint64_t(vi[0]) | (uint64_t(vi[2]) << 16u));
      h = MixFnv64(h, uint64_t(q.v[0].argb ^ q.v[2].argb));
      h = MixFnv64(h, uint64_t(std::llround(double(q.v[0].pos[0]) * 100.0)) ^
                          (uint64_t(std::llround(double(q.v[0].pos[2]) * 100.0)) << 24u));
      out_quads.push_back(q);
    }
  };

  if (ib_read < ib_write) {
    emit_range(ib_read, ib_write);
  } else {
    emit_range(ib_read, kSkidMaxIbIndices);
    if (ib_write > 0u) emit_range(0u, ib_write);
  }
  out_hash = h ^ (uint64_t(out_quads.size()) << 32u) ^ (uint64_t(ib_read) << 16u) ^
             uint64_t(ib_write);
  return true;
}

// -----------------------------------------------------------------------------
// 2. CParticlePresentation_Unified -> CParticleSystemNew (+16) extractor
// -----------------------------------------------------------------------------
template <typename ReadU32Fn, typename ReadU16Fn, typename ReadU8Fn, typename ReadF32Fn>
bool ExtractFm4Particles(uint32_t pres_addr, ReadU32Fn&& rd_u32, ReadU16Fn&& rd_u16,
                         ReadU8Fn&& rd_u8, ReadF32Fn&& rd_f32, bool negate_world_z,
                         std::vector<ShiftParticleEmitterState>& out_emitters,
                         std::vector<ShiftParticleState>& out_particles, uint64_t& out_hash) {
  out_emitters.clear();
  out_particles.clear();
  out_hash = 0u;
  if (!pres_addr) return false;

  uint32_t vtbl = 0u;
  if (!rd_u32(pres_addr, vtbl) || !IsFm4ParticlePresVtable(vtbl)) return false;

  const uint32_t sys_addr = pres_addr + kParticlePresSysOfs;
  uint32_t head = 0u;
  if (!rd_u32(sys_addr + kParticleSysTreeHeadOfs, head) || !head) return true;
  uint32_t root = 0u;
  if (!rd_u32(head + kParticleNodeParentOfs, root) || !root || root == head) return true;

  const float z_sign = negate_world_z ? -1.0f : 1.0f;
  uint64_t h = 14695981039346656037ull;
  uint32_t stack[128]{};
  uint32_t sp = 0u;
  stack[sp++] = root;

  for (uint32_t guard = 0u; sp > 0u && guard < 512u; ++guard) {
    const uint32_t node = stack[--sp];
    if (!node || node == head) continue;
    uint8_t is_nil = 1u;
    if (!rd_u8(node + kParticleNodeIsNilU8Ofs, is_nil) || is_nil != 0u) continue;

    uint32_t left = 0u, right = 0u;
    if (rd_u32(node + kParticleNodeRightOfs, right) && right && right != head && sp < 128u) {
      stack[sp++] = right;
    }
    if (rd_u32(node + kParticleNodeLeftOfs, left) && left && left != head && sp < 128u) {
      stack[sp++] = left;
    }

    if (out_emitters.size() >= kMaxParticleEmitters || out_particles.size() >= kMaxParticles) {
      continue;
    }

    uint32_t em = 0u;
    if (!rd_u32(node + kParticleNodeEmitterPtrOfs, em) || !em) continue;

    uint32_t data_ptr = 0u, rb_head = 0u, rb_cap = 0u, rb_count = 0u;
    if (!rd_u32(em + kEmitterRingDataPtrOfs, data_ptr) ||
        !rd_u32(em + kEmitterRingHeadOfs, rb_head) || !rd_u32(em + kEmitterRingCapOfs, rb_cap) ||
        !rd_u32(em + kEmitterRingCountOfs, rb_count)) {
      continue;
    }
    if (!data_ptr || rb_cap == 0u || rb_cap > 4096u || rb_count == 0u) continue;

    std::string eff_str;
    if (!fm4_world_oids::ReadGuestStdString(node + kParticleNodeNameStrOfs, rd_u32, rd_u8, eff_str,
                                            47u) ||
        eff_str.empty()) {
      continue;
    }

    const uint32_t first_p = static_cast<uint32_t>(out_particles.size());
    const uint32_t n_check = std::min(rb_count, rb_cap);
    for (uint32_t i = 0u; i < n_check && out_particles.size() < kMaxParticles; ++i) {
      const uint32_t slot = (rb_head + i) % rb_cap;
      const uint32_t pa = data_ptr + slot * kParticleStride;

      uint8_t active = 0u;
      if (!rd_u8(pa + kParticleActiveU8Ofs, active) || active == 0u) continue;

      uint16_t sz_h = 0u, rot_h = 0u, rem_h = 0u, tot_h = 0u;
      uint16_t vx_h = 0u, vy_h = 0u, vz_h = 0u;
      float px = 0.0f, py = 0.0f, pz = 0.0f;
      if (!rd_f32(pa + kParticlePosOfs + 0u, px) || !rd_f32(pa + kParticlePosOfs + 4u, py) ||
          !rd_f32(pa + kParticlePosOfs + 8u, pz) || !rd_u16(pa + kParticleSizeF16Ofs, sz_h) ||
          !rd_u16(pa + kParticleRotF16Ofs, rot_h) || !rd_u16(pa + kParticleRemLifeF16Ofs, rem_h) ||
          !rd_u16(pa + kParticleTotalLifeF16Ofs, tot_h) ||
          !rd_u16(pa + kParticleVelF16Ofs + 0u, vx_h) ||
          !rd_u16(pa + kParticleVelF16Ofs + 2u, vy_h) ||
          !rd_u16(pa + kParticleVelF16Ofs + 4u, vz_h)) {
        continue;
      }
      const float rem_life = HalfToFloat(rem_h);
      const float total_life = HalfToFloat(tot_h);
      const float sz = HalfToFloat(sz_h);
      if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz) ||
          !std::isfinite(rem_life) || !std::isfinite(total_life) || !std::isfinite(sz) ||
          rem_life <= 0.0f || total_life <= 1e-4f || sz <= 0.0f) {
        continue;
      }

      ShiftParticleState ps{};
      ps.pos[0] = px;
      ps.pos[1] = py;
      ps.pos[2] = pz * z_sign;
      ps.vel[0] = HalfToFloat(vx_h);
      ps.vel[1] = HalfToFloat(vy_h);
      ps.vel[2] = HalfToFloat(vz_h) * z_sign;
      ps.size_x = sz;
      ps.size_y = sz;
      ps.lifetime_sec = total_life;
      ps.age_sec = std::clamp(total_life - rem_life, 0.0f, total_life * 0.999f);
      ps.rotation_rad = HalfToFloat(rot_h);
      ps.rand_seed = float((slot * 37u) & 0xFFu);
      out_particles.push_back(ps);
      h = MixFnv64(h, uint64_t(std::llround(double(ps.pos[0]) * 16.0)));
      h = MixFnv64(h, uint64_t(std::llround(double(ps.age_sec) * 256.0)));
    }

    const uint32_t emitted = static_cast<uint32_t>(out_particles.size()) - first_p;
    if (emitted > 0u) {
      ShiftParticleEmitterState es{};
      std::snprintf(es.effect_name, sizeof(es.effect_name), "%s", eff_str.c_str());
      NormalizeBackfireName(es.effect_name, sizeof(es.effect_name));
      es.first_particle = first_p;
      es.particle_count = emitted;
      out_emitters.push_back(es);
      h = MixFnv64(h, uint64_t(emitted) | (uint64_t(first_p) << 16u));
    }
  }

  out_hash = h ^ (uint64_t(out_particles.size()) << 32u) ^ (uint64_t(out_emitters.size()) << 16u);
  return true;
}

// -----------------------------------------------------------------------------
// 3. CCrowdPresentation_Unified extractor (vtbl 0x82157AFC / 0x82157C74)
// -----------------------------------------------------------------------------
template <typename ReadU32Fn, typename ReadU16Fn, typename ReadU8Fn, typename ReadF32Fn>
bool ExtractFm4Crowds(uint32_t pres_addr, ReadU32Fn&& rd_u32, ReadU16Fn&& rd_u16, ReadU8Fn&& rd_u8,
                      ReadF32Fn&& rd_f32, bool negate_world_z,
                      std::vector<ShiftCrowdSpectatorState>& out_specs, uint64_t& out_hash) {
  out_specs.clear();
  out_hash = 0u;
  if (!pres_addr) return false;

  uint32_t vtbl = 0u;
  if (!rd_u32(pres_addr, vtbl) || !IsFm4CrowdPresVtable(vtbl)) return false;

  uint32_t vis_begin = 0u, vis_end = 0u;
  uint32_t cid_tbl = 0u, clusters_begin = 0u, clusters_end = 0u;
  uint32_t specs_ptr = 0u, groups_ptr = 0u;
  if (!rd_u32(pres_addr + kCrowdVisVecBeginOfs, vis_begin) ||
      !rd_u32(pres_addr + kCrowdVisVecEndOfs, vis_end) ||
      !rd_u32(pres_addr + kCrowdClusterIdTablePtrOfs, cid_tbl) ||
      !rd_u32(pres_addr + kCrowdClustersBeginOfs, clusters_begin) ||
      !rd_u32(pres_addr + kCrowdClustersEndOfs, clusters_end) ||
      !rd_u32(pres_addr + kCrowdSpecsPtrOfs, specs_ptr) ||
      !rd_u32(pres_addr + kCrowdGroupsPtrOfs, groups_ptr)) {
    return false;
  }
  if (!clusters_begin || clusters_end <= clusters_begin || !specs_ptr || !cid_tbl) {
    return true;
  }
  const uint32_t cluster_count = (clusters_end - clusters_begin) / kCrowdClusterStride;
  if (cluster_count == 0u || cluster_count > 16384u) return true;
  if (!vis_begin || vis_end <= vis_begin) return true;
  const uint32_t vis_count =
      std::min((vis_end - vis_begin) / kCrowdVisRecordStride, kMaxCrowdSpectators);

  const float z_sign = negate_world_z ? -1.0f : 1.0f;
  uint64_t h = 14695981039346656037ull;
  out_specs.reserve(vis_count);

  for (uint32_t i = 0u; i < vis_count; ++i) {
    const uint32_t rec = vis_begin + i * kCrowdVisRecordStride;
    uint32_t spec_idx = 0u;
    uint16_t cid_slot = 0u;
    if (!rd_u32(rec + 4u, spec_idx) || !rd_u16(rec + 8u, cid_slot)) continue;
    if (spec_idx > 262144u) continue;

    uint32_t cid_word = 0u;
    if (!rd_u32(cid_tbl + uint32_t(cid_slot) * 8u, cid_word)) continue;
    const uint32_t cluster_idx = (cid_word >> 2u) & 0x3FFFu;
    if (cluster_idx >= cluster_count) continue;

    const uint32_t cl_addr = clusters_begin + cluster_idx * kCrowdClusterStride;
    float ox = 0.0f, oy = 0.0f, oz = 0.0f;
    if (!rd_f32(cl_addr + kCrowdClusterOriginOfs + 0u, ox) ||
        !rd_f32(cl_addr + kCrowdClusterOriginOfs + 4u, oy) ||
        !rd_f32(cl_addr + kCrowdClusterOriginOfs + 8u, oz)) {
      continue;
    }

    const uint32_t sp_addr = specs_ptr + spec_idx * kCrowdSpecStride;
    uint32_t w0 = 0u;
    uint8_t lm_shade = 255u;
    uint16_t dx_h = 0u, dy_h = 0u, dz_h = 0u, yaw_h = 0u;
    if (!rd_u32(sp_addr + 0u, w0) || !rd_u8(sp_addr + 2u, lm_shade) ||
        !rd_u16(sp_addr + 8u, dx_h) || !rd_u16(sp_addr + 10u, dy_h) ||
        !rd_u16(sp_addr + 12u, dz_h) || !rd_u16(sp_addr + 14u, yaw_h)) {
      continue;
    }

    // Verified sub_8295A008 (crimson_shift_recomp.17.cpp:95620 `fneg f0, f0`):
    // CCrowdPresentation_Unified negates Z when transforming cluster+spec into world space,
    // and sub_82875F68/sub_8295A008 line 95530 sets forward = (cos(theta), 0, +sin(theta)).
    const float px = ox + HalfToFloat(dx_h);
    const float py = oy + HalfToFloat(dy_h);
    const float pz = -(oz + HalfToFloat(dz_h)) * z_sign;
    const float raw_yaw = HalfToFloat(yaw_h);
    const float yaw = 1.57079632679f - raw_yaw;
    if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz) || !std::isfinite(yaw)) {
      continue;
    }

    uint8_t crowd_class = 0u;
    uint8_t model_seed = uint8_t((w0 >> 16u) & 0xFu);
    if (groups_ptr) {
      const uint32_t grp = (w0 >> 24u) & 0xFu;
      uint8_t g_cls = 0u, g_base = 0u;
      if (rd_u8(groups_ptr + grp * kCrowdGroupStride + 0u, g_cls)) crowd_class = g_cls;
      if (rd_u8(groups_ptr + grp * kCrowdGroupStride + 3u, g_base)) {
        model_seed = uint8_t(model_seed + g_base);
      }
    }

    ShiftCrowdSpectatorState dst{};
    dst.pos[0] = px;
    dst.pos[1] = py;
    dst.pos[2] = pz;
    dst.yaw_rad = yaw;
    dst.scale = 1.0f;
    dst.crowd_class = crowd_class;
    dst.model_seed = model_seed;
    dst.lm_rgb[0] = lm_shade;
    dst.lm_rgb[1] = lm_shade;
    dst.lm_rgb[2] = lm_shade;
    out_specs.push_back(dst);

    h = MixFnv64(h, uint64_t(std::llround(double(px) * 16.0)) ^
                        (uint64_t(std::llround(double(pz) * 16.0)) << 24u) ^
                        (uint64_t(dst.crowd_class) << 48u) ^ (uint64_t(dst.model_seed) << 56u));
  }

  out_hash = h ^ (uint64_t(out_specs.size()) << 32u);
  return true;
}

// -----------------------------------------------------------------------------
// 4. Thread-safe M5 Presentation Lifecycle Registry (NC6 Leak-Free)
// -----------------------------------------------------------------------------
struct Fm4AnimModelEntry {
  uint32_t pres_addr = 0u;
  std::string pgeo_name;
  uint64_t track_gen = 0u;
  uint64_t last_seen_seq = 0u;
};

class Fm4VfxRegistry {
 public:
  void OnParticlePresActive(uint32_t pres_addr, uint64_t track_gen, uint64_t seq) {
    if (!pres_addr) return;
    std::lock_guard lk(mtx_);
    particle_pres_addr_ = pres_addr;
    particle_track_gen_ = track_gen;
    particle_last_seq_ = seq;
  }

  void OnParticlePresDestroy(uint32_t pres_addr) {
    std::lock_guard lk(mtx_);
    if (particle_pres_addr_ == pres_addr) {
      particle_pres_addr_ = 0u;
    }
  }

  void OnCrowdPresActive(uint32_t pres_addr, uint64_t track_gen, uint64_t seq) {
    if (!pres_addr) return;
    std::lock_guard lk(mtx_);
    crowd_pres_addr_ = pres_addr;
    crowd_track_gen_ = track_gen;
    crowd_last_seq_ = seq;
  }

  void PublishCrowdSnapshot(uint32_t pres_addr, uint64_t track_gen, uint64_t seq,
                            std::vector<ShiftCrowdSpectatorState>&& specs, uint64_t hash) {
    std::lock_guard lk(mtx_);
    crowd_pres_addr_ = pres_addr;
    crowd_track_gen_ = track_gen;
    crowd_last_seq_ = seq;
    cached_crowds_ = std::move(specs);
    cached_crowd_hash_ = hash;
    cached_crowd_valid_ = true;
  }

  void OnCrowdPresDestroy(uint32_t pres_addr) {
    std::lock_guard lk(mtx_);
    if (crowd_pres_addr_ == pres_addr) {
      crowd_pres_addr_ = 0u;
      cached_crowds_.clear();
      cached_crowd_hash_ = 0u;
      cached_crowd_valid_ = false;
    }
  }

  void OnAnimPresLoadOrTouch(uint32_t pres_addr, const std::string& pgeo_name, uint64_t track_gen,
                             uint64_t seq) {
    if (!pres_addr) return;
    std::lock_guard lk(mtx_);
    auto& e = anim_entries_[pres_addr];
    e.pres_addr = pres_addr;
    if (!pgeo_name.empty()) e.pgeo_name = NormalizePgeoStem(pgeo_name);
    e.track_gen = track_gen;
    e.last_seen_seq = seq;
  }

  void OnAnimPresDestroy(uint32_t pres_addr) {
    std::lock_guard lk(mtx_);
    anim_entries_.erase(pres_addr);
  }

  // Mandatory NC6 lifecycle boundary clear: called on track change, showroom switch,
  // and CRaceSession teardown so 0 stale particles/crowds/anim models ever leak.
  void ResetForTrackChange(uint64_t new_track_gen) {
    std::lock_guard lk(mtx_);
    active_track_gen_ = new_track_gen;
    particle_pres_addr_ = 0u;
    crowd_pres_addr_ = 0u;
    cached_crowds_.clear();
    cached_crowd_hash_ = 0u;
    cached_crowd_valid_ = false;
    anim_entries_.clear();
  }

  uint32_t ActiveParticlePres(uint64_t track_gen) const {
    std::lock_guard lk(mtx_);
    return (particle_pres_addr_ != 0u && particle_track_gen_ == track_gen) ? particle_pres_addr_
                                                                           : 0u;
  }

  uint32_t ActiveCrowdPres(uint64_t track_gen) const {
    std::lock_guard lk(mtx_);
    return (crowd_pres_addr_ != 0u && crowd_track_gen_ == track_gen) ? crowd_pres_addr_ : 0u;
  }

  bool CopyCachedCrowds(uint64_t track_gen, uint64_t seq, uint64_t max_age_frames,
                        std::vector<ShiftCrowdSpectatorState>& out_specs,
                        uint64_t& out_hash) const {
    std::lock_guard lk(mtx_);
    if (!cached_crowd_valid_ || crowd_track_gen_ != track_gen) return false;
    if (seq > crowd_last_seq_ + max_age_frames) return false;
    out_specs = cached_crowds_;
    out_hash = cached_crowd_hash_;
    return true;
  }

  std::vector<Fm4AnimModelEntry> SnapshotAnimEntries(uint64_t track_gen) const {
    std::lock_guard lk(mtx_);
    std::vector<Fm4AnimModelEntry> out;
    out.reserve(anim_entries_.size());
    for (const auto& [addr, e] : anim_entries_) {
      if (e.track_gen == track_gen) out.push_back(e);
    }
    return out;
  }

  size_t LiveAnimCount() const {
    std::lock_guard lk(mtx_);
    return anim_entries_.size();
  }

 private:
  mutable std::mutex mtx_;
  uint64_t active_track_gen_ = 0u;
  uint32_t particle_pres_addr_ = 0u;
  uint64_t particle_track_gen_ = 0u;
  uint64_t particle_last_seq_ = 0u;
  uint32_t crowd_pres_addr_ = 0u;
  uint64_t crowd_track_gen_ = 0u;
  uint64_t crowd_last_seq_ = 0u;
  std::vector<ShiftCrowdSpectatorState> cached_crowds_;
  uint64_t cached_crowd_hash_ = 0u;
  bool cached_crowd_valid_ = false;
  std::unordered_map<uint32_t, Fm4AnimModelEntry> anim_entries_;
};

// Extracts live CAnimatedModelPresentation_Unified instances for the active track_gen.
template <typename ReadU32Fn, typename ReadU8Fn, typename ReadF32Fn>
bool ExtractFm4AnimatedModels(const Fm4VfxRegistry& reg, uint64_t track_gen, ReadU32Fn&& rd_u32,
                              ReadU8Fn&& rd_u8, ReadF32Fn&& rd_f32, bool negate_world_z,
                              std::vector<ShiftAnimatedObjectState>& out_objs) {
  out_objs.clear();
  const auto entries = reg.SnapshotAnimEntries(track_gen);
  if (entries.empty()) return false;

  const float z_sign = negate_world_z ? -1.0f : 1.0f;
  for (const auto& e : entries) {
    if (out_objs.size() >= kMaxAnimatedObjects) break;
    uint32_t vtbl = 0u;
    if (!rd_u32(e.pres_addr, vtbl) || !IsFm4AnimPresVtable(vtbl)) continue;

    uint32_t res_ptr = 0u;
    if (!rd_u32(e.pres_addr + kAnimPresCtrlResourcePtrOfs, res_ptr) || !res_ptr) continue;

    uint8_t visible = 1u;
    (void)rd_u8(e.pres_addr + kAnimPresVisibleU8Ofs, visible);
    if (visible == 0u) continue;

    float m[16]{};
    bool ok = true;
    for (int k = 0; k < 16; ++k) {
      if (!rd_f32(e.pres_addr + kAnimPresWorldMatOfs + uint32_t(k) * 4u, m[k]) ||
          !std::isfinite(m[k])) {
        ok = false;
        break;
      }
    }
    if (!ok) continue;

    float rx[3] = {m[0], m[1], m[2] * z_sign};
    float ry[3] = {m[4], m[5], m[6] * z_sign};
    float rz[3] = {m[8], m[9], m[10] * z_sign};
    const float sx = std::sqrt(rx[0] * rx[0] + rx[1] * rx[1] + rx[2] * rx[2]);
    if (sx < 1e-4f || sx > 100.0f) continue;

    float anim_t = 0.0f;
    (void)rd_f32(e.pres_addr + kAnimPresCtrlAnimTimeF32Ofs, anim_t);
    if (!std::isfinite(anim_t) || anim_t < 0.0f) anim_t = 0.0f;

    ShiftAnimatedObjectState ao{};
    std::snprintf(ao.pgeo_name, sizeof(ao.pgeo_name), "%s", e.pgeo_name.c_str());
    ao.pos[0] = double(m[12]);
    ao.pos[1] = double(m[13]);
    ao.pos[2] = double(m[14] * z_sign);
    ao.scale = sx;
    ao.anim_time_s = anim_t;
    ao.flags = SHIFT_ANIM_OBJ_FLAG_EXACT_XFORM | SHIFT_ANIM_OBJ_FLAG_AFFINE_3X4;
    ao.instance_id = uint64_t(e.pres_addr) << 16u;
    ao.basis_3x3[0] = rx[0];
    ao.basis_3x3[1] = rx[1];
    ao.basis_3x3[2] = rx[2];
    ao.basis_3x3[3] = ry[0];
    ao.basis_3x3[4] = ry[1];
    ao.basis_3x3[5] = ry[2];
    ao.basis_3x3[6] = rz[0];
    ao.basis_3x3[7] = rz[1];
    ao.basis_3x3[8] = rz[2];

    auto norm3 = [](float v[3]) {
      const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
      if (l > 1e-6f) {
        v[0] /= l;
        v[1] /= l;
        v[2] /= l;
      }
    };
    float nrx[3] = {rx[0], rx[1], rx[2]};
    float nry[3] = {ry[0], ry[1], ry[2]};
    float nrz[3] = {rz[0], rz[1], rz[2]};
    norm3(nrx);
    norm3(nry);
    norm3(nrz);
    fm4_world_oids::BasisRowsToQuatFm4(nrx, nry, nrz, ao.quat);
    out_objs.push_back(ao);
  }
  return !out_objs.empty();
}

}  // namespace crimson::native_renderer::forzatech_bridge::fm4_vfx
