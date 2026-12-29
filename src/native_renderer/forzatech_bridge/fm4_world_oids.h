#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <shift/forzatech_render_api.h>

namespace crimson::native_renderer::forzatech_bridge {

// Verified FM4 USA Retail TU v4 (4D530910, 0.0.4.8) FPVS 0x1B + .pvspatch PVS,
// CWorldCollObjMan / CGameCollObjMan smashables (Top Gear Bowling pins/cones/
// tire walls), and CRaceLineRenderData driving-line layout constants.
// Every offset below was verified directly in .local/generated/default/
// (sub_82930410, sub_8292C060, sub_8292C1D8, sub_8292C418, sub_82931408,
// sub_826E0E78, sub_8246B858, sub_8246EB28, sub_824671F0, sub_824258C8,
// sub_8241C788, sub_8244DD10, sub_822F19A0).
namespace fm4_world_oids {

inline constexpr uint64_t kFnv1a64OffsetBasis = 14695981039346656037ull;
inline constexpr uint64_t kFnv1a64Prime = 1099511628211ull;

// CTrackPresentation offsets (TU v4):
inline constexpr uint32_t kTrackNameStringOfs = 1828u;        // MSVC/XDK std::string (SSO 16B)
inline constexpr uint32_t kTrackInstRefVecBegin = 1904u;      // 2B/model (+0 s8 curr_ref, +1 s8 prev_ref)
inline constexpr uint32_t kTrackInstRefVecEnd = 1908u;
inline constexpr uint32_t kTrackInstRefStride = 2u;
inline constexpr uint32_t kTrackFpvsOidRefVecBegin = 1920u;   // 4B/tex (+0 u8 curr_ref, +2 u8 flag_ref)
inline constexpr uint32_t kTrackFpvsOidRefVecEnd = 1924u;
inline constexpr uint32_t kTrackFpvsOidRefStride = 4u;
inline constexpr uint32_t kTrackInstancesVecBegin = 2064u;    // std::vector<CTrackRenderModel*> (n_models)
inline constexpr uint32_t kTrackInstancesVecEnd = 2068u;
// Verified sub_829250XX & sub_82962C00 (crimson_shift_recomp.13.cpp:92730, .10.cpp:93700):
// track+2284/+2288 is std::vector<u32> CSR mapping model_id -> inst_idx (raw & 0xFFFF).
// track+2368/+2372 is std::vector<InstanceRecord80B> (base .pvs fm3_instances),
// track+2400/+2404 is std::vector<InstanceRecord80B> (.pvspatch added instances).
inline constexpr uint32_t kTrackModelToInstCsrBegin = 2284u;
inline constexpr uint32_t kTrackModelToInstCsrEnd = 2288u;
inline constexpr uint32_t kTrackPvsManagerOfs = 2332u;        // embedded CPVSManager (FPVS 0x1B + .pvspatch)
inline constexpr uint32_t kTrackBaseInstVecBegin = 2368u;     // 80B/instance base .pvs table
inline constexpr uint32_t kTrackBaseInstVecEnd = 2372u;
inline constexpr uint32_t kTrackPatchInstVecBegin = 2400u;    // 80B/instance .pvspatch added table
inline constexpr uint32_t kTrackPatchInstVecEnd = 2404u;
inline constexpr uint32_t kTrackInstRecordStride = 80u;
// Verified sub_822A83C0 / sub_82924268 / sub_829259E8 / sub_8291EAE0:
// track+2648 embeds 2 persistent CPVSZoneTracker structs (stride 140B):
//   +20 i32 current primary zone, +28 i32 committed primary zone,
//   +40 3x i32 committed active zone window, +52 3x i32 current active zone window,
//   +64 u32 current active zone count (0..3).
// track+2936 and track+2960 are transient per-frame delta arrays cleared to -1 on
// zone-change frames and never guaranteed populated on steady-state frames.
inline constexpr uint32_t kTrackPvsTrackerArrayOfs = 2648u;
inline constexpr uint32_t kTrackPvsTrackerCount = 2u;
inline constexpr uint32_t kTrackPvsTrackerStride = 140u;
inline constexpr uint32_t kPvsTrackerCurrPrimaryZoneOfs = 20u;
inline constexpr uint32_t kPvsTrackerCommittedPrimaryZoneOfs = 28u;
inline constexpr uint32_t kPvsTrackerCommittedZonesOfs = 40u;
inline constexpr uint32_t kPvsTrackerCurrZonesOfs = 52u;
inline constexpr uint32_t kPvsTrackerCurrZoneCountOfs = 64u;
inline constexpr uint32_t kPvsTrackerZonesPerTracker = 3u;
inline constexpr uint32_t kTrackDeltaZonesNew = 2936u;        // transient 6x i32 delta array (do NOT read as persistent!)
inline constexpr uint32_t kTrackDeltaZonesOld = 2960u;        // transient 6x i32 delta array (do NOT read as persistent!)
inline constexpr uint32_t kTrackActiveZonesPrev = kTrackDeltaZonesNew;
inline constexpr uint32_t kTrackActiveZonesCurr = kTrackDeltaZonesOld;
inline constexpr uint32_t kTrackRibbonIndexOfs = 3000u;       // u32 ribbon index
inline constexpr uint32_t kTrackTodIndexOfs = 5200u;          // u32 discrete Multi-TOD index

// Embedded CPVSManager offsets (relative to CTrackPresentation + 2332):
inline constexpr uint32_t kPvsMgrZonesBegin = 4u;             // std::vector<CPVSZone84B> begin
inline constexpr uint32_t kPvsMgrZonesEnd = 8u;               // std::vector<CPVSZone84B> end
inline constexpr uint32_t kPvsMgrZoneStride = 84u;            // verified sub_82894570 / sub_8292C060
inline constexpr uint32_t kPvsMgrObjectsBegin = 20u;          // 28B FPVS object records (sub_8292C060)
inline constexpr uint32_t kPvsMgrObjectsEnd = 24u;
inline constexpr uint32_t kPvsMgrObjectStride = 28u;
inline constexpr uint32_t kPvsZoneInstIdsBegin = 0u;          // u16[] render instance IDs
inline constexpr uint32_t kPvsZoneInstIdsEnd = 4u;
inline constexpr uint32_t kPvsZoneOidsBegin = 16u;            // u32[] FPVS OIDs (oid = raw & 0x00FFFFFF)
inline constexpr uint32_t kPvsZoneOidsEnd = 20u;
inline constexpr uint32_t kPvsZoneOidMask = 0x00FFFFFFu;

inline constexpr uint32_t kTrackMaxActivePvsZones = 6u;
inline constexpr uint32_t kTrackMaxPvsZones = 4096u;
inline constexpr uint32_t kTrackMaxFpvsOids = 65536u;
inline constexpr uint32_t kTrackMaxInstances = 32768u;

// CRaceSession -> CWorldCollObjMan (+124) & CGameCollObjMan (+128) (TU v4):
inline constexpr uint32_t kRaceSessionWorldCollManOfs = 124u;
inline constexpr uint32_t kRaceSessionGameCollManOfs = 128u;
inline constexpr uint32_t kWorldCollManVecBegin = 16u;        // sub_8246B858 (reserved 256)
inline constexpr uint32_t kWorldCollManVecEnd = 20u;
inline constexpr uint32_t kGameCollManVecBegin = 4u;          // sub_8241C788 (reserved 256)
inline constexpr uint32_t kGameCollManVecEnd = 8u;

// CWorldCollObj (128B, vtbl 0x820029DC, sub_824671F0) and
// CGameCollObj (144B, vtbl 0x8201809C, sub_824258C8 -> sub_824671F0):
inline constexpr uint32_t kWorldCollObjVtable = 0x820029DCu;
inline constexpr uint32_t kGameCollObjVtable = 0x8201809Cu;
inline constexpr uint32_t kCollObjICollOfs = 4u;              // ICollObj* (sub_82360478)
inline constexpr uint32_t kCollObjTrackObjIdOfs = 44u;        // u32 FPVS 0x1B OID (sub_824671F0)
inline constexpr uint32_t kCollObjDisturbedOfs = 48u;         // u8 disturbed flag (0 = at rest, !=0 = hit)
inline constexpr uint32_t kCollObjOriginPosOfs = 64u;         // float4 initial world pos (sub_8246EB28)
inline constexpr uint32_t kWorldCollMaxObjs = 4096u;

// ICollObj -> CCollObj delta (verified crimson_shift_recomp.8.cpp:75315):
inline constexpr uint32_t kCollObjDeltaFromIColl = 2400u;
inline constexpr uint32_t kCollObjPosOfs = 16u;               // icoll - 2384
inline constexpr uint32_t kCollObjBasisRxOfs = 32u;           // icoll - 2368
inline constexpr uint32_t kCollObjBasisRyOfs = 48u;           // icoll - 2352
inline constexpr uint32_t kCollObjBasisRzOfs = 64u;           // icoll - 2336

// CRaceLineRenderData singleton (*(u32*)0x82DC6610, verified sub_8244DD10 / sub_822F19A0):
inline constexpr uint32_t kRaceLineSingletonAddr = 0x82DC6610u;
inline constexpr uint32_t kRaceLineSplinePtrOfs = 0u;
inline constexpr uint32_t kRaceLineSplineCountOfs = 8u;       // u32 num_samples
inline constexpr uint32_t kRaceLineSplinePosXOfs = 52u;       // float* SoA X
inline constexpr uint32_t kRaceLineSplinePosZOfs = 76u;       // float* SoA Z
inline constexpr uint32_t kRaceLineSplinePosYOfs = 100u;      // float* SoA Y
inline constexpr uint32_t kRaceLineSplineLatXOfs = 124u;      // float* SoA lateral X
inline constexpr uint32_t kRaceLineSplineLatZOfs = 148u;      // float* SoA lateral Z
inline constexpr uint32_t kRaceLineSplineLatYOfs = 172u;      // float* SoA lateral Y
inline constexpr uint32_t kRaceLineSplineLatScaleOfs = 292u;  // float* SoA lateral offset
inline constexpr uint32_t kRaceLineMaxVertices = 4096u;

inline constexpr size_t kMaxHiddenWorldOids = 16384u;
// Matches shift-engine ABI v30 step_guest_smashables cap (forzatech_guest_smashables.cpp:161).
inline constexpr size_t kMaxSmashableBodies = 384u;
// Top Gear Bowling parks inactive pooled CGameCollObj instances underground at y = -2000.0;
// active runway pins sit near track elevation (y ~ -0.75).
inline constexpr float kGameCollObjMinActiveY = -100.0f;

inline void BasisRowsToQuatFm4(const float rx[3], const float ry[3], const float rz[3],
                               float out_q[4]) {
  const float r00 = rx[0], r01 = ry[0], r02 = rz[0];
  const float r10 = rx[1], r11 = ry[1], r12 = rz[1];
  const float r20 = rx[2], r21 = ry[2], r22 = rz[2];
  const float trace = r00 + r11 + r22;
  if (trace > 0.0f) {
    const float s = std::sqrt(trace + 1.0f) * 2.0f;
    out_q[3] = 0.25f * s;
    out_q[0] = (r21 - r12) / s;
    out_q[1] = (r02 - r20) / s;
    out_q[2] = (r10 - r01) / s;
  } else if (r00 > r11 && r00 > r22) {
    const float s = std::sqrt(std::max(1.0f + r00 - r11 - r22, 1e-8f)) * 2.0f;
    out_q[3] = (r21 - r12) / s;
    out_q[0] = 0.25f * s;
    out_q[1] = (r01 + r10) / s;
    out_q[2] = (r02 + r20) / s;
  } else if (r11 > r22) {
    const float s = std::sqrt(std::max(1.0f + r11 - r00 - r22, 1e-8f)) * 2.0f;
    out_q[3] = (r02 - r20) / s;
    out_q[0] = (r01 + r10) / s;
    out_q[1] = 0.25f * s;
    out_q[2] = (r12 + r21) / s;
  } else {
    const float s = std::sqrt(std::max(1.0f + r22 - r00 - r11, 1e-8f)) * 2.0f;
    out_q[3] = (r10 - r01) / s;
    out_q[0] = (r02 + r20) / s;
    out_q[1] = (r12 + r21) / s;
    out_q[2] = 0.25f * s;
  }
  const float len = std::sqrt(out_q[0] * out_q[0] + out_q[1] * out_q[1] +
                              out_q[2] * out_q[2] + out_q[3] * out_q[3]);
  if (len > 1e-6f) {
    for (int i = 0; i < 4; ++i) out_q[i] /= len;
  } else {
    out_q[0] = out_q[1] = out_q[2] = 0.0f;
    out_q[3] = 1.0f;
  }
}

inline uint64_t ComputeHiddenWorldOidsHash(const uint32_t* sorted_oids, size_t count) {
  uint64_t h = kFnv1a64OffsetBasis;
  if (sorted_oids) {
    for (size_t i = 0; i < count; ++i) {
      h ^= uint64_t(sorted_oids[i]);
      h *= kFnv1a64Prime;
    }
  }
  h ^= (uint64_t(count) << 32);
  return h;
}

inline uint64_t FinalizeHiddenWorldOids(std::vector<uint32_t>& oids) {
  std::sort(oids.begin(), oids.end());
  oids.erase(std::unique(oids.begin(), oids.end()), oids.end());
  if (oids.size() > kMaxHiddenWorldOids) {
    oids.resize(kMaxHiddenWorldOids);
  }
  return ComputeHiddenWorldOidsHash(oids.data(), oids.size());
}

// Reads an XDK/MSVC SSO std::string (+0 inline 16B or heap ptr, +16 len, +20 cap).
template <typename ReadU32Fn, typename ReadU8Fn>
inline bool ReadGuestStdString(uint32_t str_addr, ReadU32Fn&& read_u32, ReadU8Fn&& read_u8,
                               std::string& out, uint32_t max_len = 128u) {
  out.clear();
  if (!str_addr) return false;
  uint32_t len = 0u, cap = 0u;
  if (!read_u32(str_addr + 16u, len) || !read_u32(str_addr + 20u, cap)) return false;
  if (len == 0u || len > max_len || cap < len || cap > 4096u) return false;
  uint32_t data_addr = str_addr;
  if (cap >= 16u) {
    if (!read_u32(str_addr + 0u, data_addr) || !data_addr) return false;
  }
  out.resize(len);
  for (uint32_t i = 0u; i < len; ++i) {
    uint8_t ch = 0u;
    if (!read_u8(data_addr + i, ch) || ch < 0x20u || ch >= 0x7Fu) {
      out.clear();
      return false;
    }
    out[i] = static_cast<char>(ch);
  }
  return true;
}

struct Fm4TrackPvsSnapshot {
  bool valid = false;
  uint64_t track_gen = 0u;
  uint64_t frame_seq = 0u;
  std::string track_name;
  std::string ribbon_name;
  uint32_t ribbon_index = 0u;
  uint32_t tod_index = 0u;
  uint32_t total_fpvs_oids = 0u;
  uint32_t total_instances = 0u;
  uint32_t visible_oids = 0u;
  bool pvs_active = false;
  std::array<int32_t, kTrackMaxActivePvsZones> active_zones{-1, -1, -1, -1, -1, -1};
  std::vector<uint32_t> pvs_hidden_oids;
};

// Reads FM4 CTrackPresentation's live FPVS 0x1B (+ .pvspatch) instance visibility:
//   - track+1828: track name std::string
//   - track+1904/+1908: 2B-per-instance refcount array (+0 = s8 curr_ref, +1 = s8 prev_ref)
//     matching shift-engine's world_backend.cpp `visual_batches_[bi].world_oid = inst_idx`!
//   - track+2064/+2068: CTrackRenderModelInstance*[] (`total_instances`)
//   - track+2332: embedded CPVSManager (+4/+8 = 84B zones; zone+0/+4 = u16[] inst_idx list)
//   - track+2648: embedded CPVSZoneTracker[2] (stride 140B; persistent active zones at +52..+60,
//     committed fallback at +40..+48, maintained by sub_82924268/sub_829259E8)
//   - track+3000: u32 ribbon_index, track+5200: u32 tod_index
// Any render instance managed by at least one PVS zone is hidden iff its curr_ref <= 0
// AND it is not referenced by any currently active zone (strictly guarded by
// >= 1 valid persistent active zone from track+2648 AND any_active_ref AND CSR so an
// uninitialized tracker or partial streaming refcount table NEVER silently hides the world).
template <typename ReadU32Fn, typename ReadU16Fn, typename ReadU8Fn>
inline bool ExtractFm4TrackPvsState(uint32_t track_addr, ReadU32Fn&& read_u32,
                                    ReadU16Fn&& read_u16, ReadU8Fn&& read_u8,
                                    Fm4TrackPvsSnapshot& out) {
  out = {};
  if (!track_addr) return false;

  uint32_t ref_begin = 0u, ref_end = 0u;
  if (!read_u32(track_addr + kTrackInstRefVecBegin, ref_begin) ||
      !read_u32(track_addr + kTrackInstRefVecEnd, ref_end)) {
    return false;
  }
  if (!ref_begin || ref_end < ref_begin || ((ref_end - ref_begin) % kTrackInstRefStride) != 0u) {
    return false;
  }
  const uint32_t inst_ref_count = (ref_end - ref_begin) / kTrackInstRefStride;
  if (inst_ref_count == 0u || inst_ref_count > kTrackMaxInstances) {
    return false;
  }

  uint32_t model_count = inst_ref_count;
  uint32_t inst_begin = 0u, inst_end = 0u;
  if (read_u32(track_addr + kTrackInstancesVecBegin, inst_begin) &&
      read_u32(track_addr + kTrackInstancesVecEnd, inst_end) &&
      inst_begin != 0u && inst_end > inst_begin && ((inst_end - inst_begin) & 3u) == 0u) {
    const uint32_t mc = (inst_end - inst_begin) >> 2;
    if (mc > 0u && mc <= kTrackMaxInstances) {
      model_count = std::min(inst_ref_count, mc);
    }
  }

  // Compute true FPVS instance count from 80B InstanceRecord vectors (track+2368/+2400).
  uint32_t base_inst_count = 0u, patch_inst_count = 0u;
  uint32_t b_beg = 0u, b_end = 0u, p_beg = 0u, p_end = 0u;
  if (read_u32(track_addr + kTrackBaseInstVecBegin, b_beg) &&
      read_u32(track_addr + kTrackBaseInstVecEnd, b_end) &&
      b_beg != 0u && b_end > b_beg && ((b_end - b_beg) % kTrackInstRecordStride) == 0u) {
    const uint32_t cnt = (b_end - b_beg) / kTrackInstRecordStride;
    if (cnt <= kTrackMaxInstances) base_inst_count = cnt;
  }
  if (read_u32(track_addr + kTrackPatchInstVecBegin, p_beg) &&
      read_u32(track_addr + kTrackPatchInstVecEnd, p_end) &&
      p_beg != 0u && p_end > p_beg && ((p_end - p_beg) % kTrackInstRecordStride) == 0u) {
    const uint32_t cnt = (p_end - p_beg) / kTrackInstRecordStride;
    if (cnt <= kTrackMaxInstances) patch_inst_count = cnt;
  }
  const uint32_t total_inst_count = base_inst_count + patch_inst_count;
  out.total_instances = (total_inst_count > 0u) ? total_inst_count : model_count;

  // Read live model_id -> inst_idx CSR table at track+2284/+2288 (verified sub_829250XX).
  uint32_t csr_begin = 0u, csr_end = 0u, csr_words = 0u;
  if (read_u32(track_addr + kTrackModelToInstCsrBegin, csr_begin) &&
      read_u32(track_addr + kTrackModelToInstCsrEnd, csr_end) &&
      csr_begin != 0u && csr_end > csr_begin && ((csr_end - csr_begin) & 3u) == 0u) {
    const uint32_t w = (csr_end - csr_begin) >> 2;
    if (w > model_count && w <= 262144u) {
      csr_words = w;
    }
  }
  const bool have_model_to_inst_csr = (csr_words > model_count && total_inst_count > 0u);

  std::string tname;
  if (ReadGuestStdString(track_addr + kTrackNameStringOfs, read_u32, read_u8, tname)) {
    out.track_name = std::move(tname);
  }
  uint32_t ribbon_idx = 0u, tod_idx = 0u;
  if (read_u32(track_addr + kTrackRibbonIndexOfs, ribbon_idx) && ribbon_idx < 64u) {
    out.ribbon_index = ribbon_idx;
  }
  if (read_u32(track_addr + kTrackTodIndexOfs, tod_idx) && tod_idx < 32u) {
    out.tod_index = tod_idx;
  }

  // Read CPVSManager zone array (84B stride) to discover zone_count and PVS-managed models.
  const uint32_t pvs_mgr = track_addr + kTrackPvsManagerOfs;
  uint32_t zones_begin = 0u, zones_end = 0u;
  if (!read_u32(pvs_mgr + kPvsMgrZonesBegin, zones_begin) ||
      !read_u32(pvs_mgr + kPvsMgrZonesEnd, zones_end) ||
      !zones_begin || zones_end < zones_begin ||
      ((zones_end - zones_begin) % kPvsMgrZoneStride) != 0u) {
    return false;
  }
  const uint32_t zone_count = (zones_end - zones_begin) / kPvsMgrZoneStride;
  if (zone_count == 0u || zone_count > kTrackMaxPvsZones) {
    return false;
  }

  // Read persistent active zones from CPVSZoneTracker[2] at track + 2648 (stride 140B),
  // NEVER from the transient per-frame delta arrays at track + 2936 / + 2960.
  uint32_t valid_active_zone_count = 0u;
  auto push_active_zone = [&](int32_t zid) {
    if (zid < 0 || static_cast<uint32_t>(zid) >= zone_count) return;
    for (uint32_t i = 0u; i < valid_active_zone_count; ++i) {
      if (out.active_zones[i] == zid) return;
    }
    if (valid_active_zone_count < kTrackMaxActivePvsZones) {
      out.active_zones[valid_active_zone_count++] = zid;
    }
  };
  for (uint32_t t = 0u; t < kTrackPvsTrackerCount; ++t) {
    const uint32_t tracker_addr = track_addr + kTrackPvsTrackerArrayOfs + t * kTrackPvsTrackerStride;
    const uint32_t before = valid_active_zone_count;
    for (uint32_t k = 0u; k < kPvsTrackerZonesPerTracker; ++k) {
      uint32_t raw_z = 0xFFFFFFFFu;
      if (read_u32(tracker_addr + kPvsTrackerCurrZonesOfs + k * 4u, raw_z)) {
        push_active_zone(static_cast<int32_t>(raw_z));
      }
    }
    if (valid_active_zone_count == before) {
      for (uint32_t k = 0u; k < kPvsTrackerZonesPerTracker; ++k) {
        uint32_t raw_z = 0xFFFFFFFFu;
        if (read_u32(tracker_addr + kPvsTrackerCommittedZonesOfs + k * 4u, raw_z)) {
          push_active_zone(static_cast<int32_t>(raw_z));
        }
      }
    }
  }

  std::vector<uint8_t> pvs_managed(model_count, 0u);
  std::vector<uint8_t> vis_flags(model_count, 0u);
  bool any_active_ref = false;

  // 1. Live per-model refcount table at track+1904 (2B/model: +0 = s8 curr_ref, +1 = s8 prev_ref).
  for (uint32_t id = 0u; id < model_count; ++id) {
    uint8_t raw_curr = 0u, raw_prev = 0u;
    if (!read_u8(ref_begin + id * kTrackInstRefStride + 0u, raw_curr) ||
        !read_u8(ref_begin + id * kTrackInstRefStride + 1u, raw_prev)) {
      return false;
    }
    const int32_t curr = static_cast<int8_t>(raw_curr);
    const int32_t prev = static_cast<int8_t>(raw_prev);
    if (curr > 0 || (curr + prev) > 0) {
      vis_flags[id] = 1u;
      any_active_ref = true;
    }
  }

  // 2. Mark all model_ids referenced by any CPVSZone (zone+0/+4 u16[]) as PVS-managed,
  //    and union any currently active zone's model_id list as visible.
  auto is_zone_active = [&](uint32_t zid) -> bool {
    for (int32_t az : out.active_zones) {
      if (az < 0) break;
      if (static_cast<uint32_t>(az) == zid) return true;
    }
    return false;
  };

  for (uint32_t z = 0u; z < zone_count; ++z) {
    const uint32_t zaddr = zones_begin + z * kPvsMgrZoneStride;
    uint32_t z_ids_begin = 0u, z_ids_end = 0u;
    if (!read_u32(zaddr + kPvsZoneInstIdsBegin, z_ids_begin) ||
        !read_u32(zaddr + kPvsZoneInstIdsEnd, z_ids_end)) {
      continue;
    }
    if (!z_ids_begin || z_ids_end <= z_ids_begin || ((z_ids_end - z_ids_begin) & 1u) != 0u) {
      continue;
    }
    const uint32_t n = (z_ids_end - z_ids_begin) >> 1;
    if (n > kTrackMaxInstances) continue;
    const bool z_active = is_zone_active(z);
    for (uint32_t i = 0u; i < n; ++i) {
      uint16_t id = 0u;
      if (!read_u16(z_ids_begin + i * 2u, id)) break;
      if (id < model_count) {
        pvs_managed[id] = 1u;
        if (z_active) {
          vis_flags[id] = 1u;
          any_active_ref = true;
        }
      }
    }
  }

  out.valid = true;
  out.total_fpvs_oids = out.total_instances;
  // Require >= 1 valid persistent active zone from CPVSZoneTracker (track + 2648)
  // before enabling PVS hiding (fail-open / zero silent hiding on uninitialized tracker).
  out.pvs_active = (valid_active_zone_count > 0u && any_active_ref && have_model_to_inst_csr);
  out.visible_oids = 0u;
  out.pvs_hidden_oids.clear();

  if (out.pvs_active) {
    // 3. Translate hidden model_id (0..model_count-1) into shift-engine's exact
    //    fm3_instances[inst_idx] world_oid space using TU4's live track+2284 CSR table.
    //    Zero Silent Fallbacks: never emit raw model_id if CSR is missing/corrupt.
    std::vector<uint8_t> inst_hidden(total_inst_count, 0u);
    for (uint32_t mid = 0u; mid < model_count; ++mid) {
      if (pvs_managed[mid] == 0u || vis_flags[mid] != 0u) continue;
      uint32_t w_start = 0u, w_end = 0u;
      if (!read_u32(csr_begin + mid * 4u, w_start) ||
          !read_u32(csr_begin + (mid + 1u) * 4u, w_end)) {
        continue;
      }
      if (w_start > w_end || w_end > csr_words || (w_end - w_start) > kTrackMaxInstances) {
        continue;
      }
      for (uint32_t w = w_start; w < w_end; ++w) {
        uint32_t raw_entry = 0u;
        if (!read_u32(csr_begin + w * 4u, raw_entry)) break;
        const uint32_t inst_idx = raw_entry & 0xFFFFu;
        if (inst_idx < total_inst_count) {
          inst_hidden[inst_idx] = 1u;
        }
      }
    }
    for (uint32_t inst_idx = 0u; inst_idx < total_inst_count; ++inst_idx) {
      if (inst_hidden[inst_idx] != 0u) {
        out.pvs_hidden_oids.push_back(inst_idx);
      } else {
        ++out.visible_oids;
      }
    }
    FinalizeHiddenWorldOids(out.pvs_hidden_oids);
  } else {
    // Safety invariant: an unpopulated PVS refcount table or missing CSR table
    // NEVER hides the world with mismatched model_id/inst_idx coordinates.
    out.visible_oids = out.total_instances;
  }
  return true;
}

struct Fm4CollObjSnapshot {
  bool valid = false;
  uint64_t track_gen = 0u;
  uint64_t frame_seq = 0u;
  uint32_t world_man_count = 0u;
  uint32_t game_man_count = 0u;
  uint32_t total_coll_objs = 0u;
  uint32_t disturbed_coll_objs = 0u;
  std::vector<uint32_t> disturbed_oids;
  std::vector<ShiftSmashableBodyState> bodies;
};

// Reads FM4 CWorldCollObj (vtbl 0x820029DC, static track props at CRaceSession+124)
// and CGameCollObj (vtbl 0x8201809C, dynamically spawned Top Gear Bowling pins/cones
// at CRaceSession+128).
// - Static CWorldCollObj: emitted only when disturbed != 0 (undisturbed copies live in .pvs).
// - Dynamic CGameCollObj: emitted even when disturbed == 0 whenever pos.y > -100.0f
//   (filters out y = -2000.0 underground pool entries).
// - Bodies are distance-sorted nearest-first to ref_pos (when provided) up to
//   kMaxSmashableBodies (384). Sets hide_radius = 0.0f (ZERO spatial hide-spheres!).
template <typename ReadU32Fn, typename ReadU8Fn, typename ReadF32Fn>
inline bool ExtractFm4WorldCollObjs(uint32_t race_session_addr, ReadU32Fn&& read_u32,
                                    ReadU8Fn&& read_u8, ReadF32Fn&& read_f32,
                                    bool negate_world_z, Fm4CollObjSnapshot& out,
                                    const float* ref_pos = nullptr) {
  out = {};
  if (!race_session_addr) return false;

  uint32_t world_man = 0u, game_man = 0u;
  const bool has_world_man = read_u32(race_session_addr + kRaceSessionWorldCollManOfs, world_man) &&
                             world_man != 0u;
  const bool has_game_man = read_u32(race_session_addr + kRaceSessionGameCollManOfs, game_man) &&
                            game_man != 0u;
  if (!has_world_man && !has_game_man) return false;

  bool any_manager_valid = false;
  const float zsf = negate_world_z ? -1.0f : 1.0f;
  std::vector<uint32_t> seen_objs;
  seen_objs.reserve(256u);

  auto scan_manager = [&](uint32_t man_addr, uint32_t vec_begin_ofs, uint32_t vec_end_ofs,
                          uint32_t slot_base, bool is_game_coll_man) {
    if (!man_addr) return;
    uint32_t vec_begin = 0u, vec_end = 0u;
    if (!read_u32(man_addr + vec_begin_ofs, vec_begin) ||
        !read_u32(man_addr + vec_end_ofs, vec_end)) {
      return;
    }
    if (vec_begin == 0u && vec_end == 0u) {
      any_manager_valid = true;
      return;
    }
    if (!vec_begin || vec_end < vec_begin || ((vec_end - vec_begin) & 3u) != 0u) {
      return;
    }
    const uint32_t count = (vec_end - vec_begin) >> 2;
    if (count > kWorldCollMaxObjs) return;
    any_manager_valid = true;
    if (!is_game_coll_man) out.world_man_count = count;
    else out.game_man_count = count;

    for (uint32_t i = 0u; i < count; ++i) {
      uint32_t obj_addr = 0u;
      if (!read_u32(vec_begin + i * 4u, obj_addr) || !obj_addr) continue;
      if (std::find(seen_objs.begin(), seen_objs.end(), obj_addr) != seen_objs.end()) continue;

      uint32_t vtbl = 0u;
      if (!read_u32(obj_addr + 0u, vtbl)) continue;
      if (vtbl != kWorldCollObjVtable && vtbl != kGameCollObjVtable) continue;
      seen_objs.push_back(obj_addr);

      ++out.total_coll_objs;

      // CGameCollObj (vt=0x8201809C, Top Gear Bowling pins/cones) may appear in both
      // CWorldCollObjMan (+124) and CGameCollObjMan (+128); classify by vtable so
      // world_man deduplication never hides standing dynamic CGameCollObj props.
      const bool is_dynamic_game_obj = (vtbl == kGameCollObjVtable);
      uint8_t disturbed = 0u;
      if (!read_u8(obj_addr + kCollObjDisturbedOfs, disturbed)) continue;
      if (!is_dynamic_game_obj && disturbed == 0u) continue;

      uint32_t track_obj_id = 0xFFFFFFFFu;
      if (!read_u32(obj_addr + kCollObjTrackObjIdOfs, track_obj_id)) continue;

      if (disturbed != 0u) {
        ++out.disturbed_coll_objs;
        if (track_obj_id < kTrackMaxFpvsOids) {
          out.disturbed_oids.push_back(track_obj_id);
        }
      }

      float origin[3]{};
      bool has_origin = true;
      for (uint32_t k = 0u; k < 3u; ++k) {
        if (!read_f32(obj_addr + kCollObjOriginPosOfs + k * 4u, origin[k]) ||
            !std::isfinite(origin[k])) {
          has_origin = false;
          break;
        }
      }

      uint32_t icoll = 0u;
      if (!read_u32(obj_addr + kCollObjICollOfs, icoll) || icoll <= kCollObjDeltaFromIColl) {
        continue;
      }
      const uint32_t ccoll = icoll - kCollObjDeltaFromIColl;
      float pos[3]{}, rx[3]{}, ry[3]{}, rz[3]{};
      bool pose_ok = true;
      for (uint32_t k = 0u; k < 3u; ++k) {
        if (!read_f32(ccoll + kCollObjPosOfs + k * 4u, pos[k]) ||
            !read_f32(ccoll + kCollObjBasisRxOfs + k * 4u, rx[k]) ||
            !read_f32(ccoll + kCollObjBasisRyOfs + k * 4u, ry[k]) ||
            !read_f32(ccoll + kCollObjBasisRzOfs + k * 4u, rz[k]) ||
            !std::isfinite(pos[k]) || !std::isfinite(rx[k]) ||
            !std::isfinite(ry[k]) || !std::isfinite(rz[k])) {
          pose_ok = false;
          break;
        }
      }
      if (!pose_ok) continue;

      // Filter out underground pooled CGameCollObj instances (e.g. y = -2000.0 in Top Gear Bowling).
      if (is_dynamic_game_obj && pos[1] <= kGameCollObjMinActiveY) continue;

      const float rx_adj[3] = {rx[0], rx[1], rx[2] * zsf};
      const float ry_adj[3] = {ry[0], ry[1], ry[2] * zsf};
      float rz_adj[3] = {rz[0], rz[1], rz[2] * zsf};
      if (negate_world_z) {
        rz_adj[0] = -rz_adj[0];
        rz_adj[1] = -rz_adj[1];
        rz_adj[2] = -rz_adj[2];
      }

      ShiftSmashableBodyState body{};
      body.slot_id = slot_base + i;
      body.global_index = (track_obj_id < kTrackMaxFpvsOids)
                              ? static_cast<int32_t>(track_obj_id)
                              : -1;
      body.child_index = -1;
      body.render_model_member = -1;
      body.pos[0] = pos[0];
      body.pos[1] = pos[1];
      body.pos[2] = pos[2] * zsf;
      BasisRowsToQuatFm4(rx_adj, ry_adj, rz_adj, body.quat);
      if (has_origin) {
        body.origin_pos[0] = origin[0];
        body.origin_pos[1] = origin[1];
        body.origin_pos[2] = origin[2] * zsf;
      } else {
        body.origin_pos[0] = body.pos[0];
        body.origin_pos[1] = body.pos[1];
        body.origin_pos[2] = body.pos[2];
      }
      // Strictly ZERO spatial hide-spheres: hiding is authoritative via hidden_world_oids.
      body.hide_radius = 0.0f;
      body.surface_type_index = 0;
      body.newly_broken = 0u;
      body.is_persistent = 1u;
      out.bodies.push_back(body);
    }
  };

  if (has_world_man) {
    scan_manager(world_man, kWorldCollManVecBegin, kWorldCollManVecEnd, 0u, false);
  }
  if (has_game_man) {
    scan_manager(game_man, kGameCollManVecBegin, kGameCollManVecEnd, 1024u, true);
  }

  if (!any_manager_valid) return false;
  if (out.bodies.size() > kMaxSmashableBodies) {
    if (ref_pos && std::isfinite(ref_pos[0]) && std::isfinite(ref_pos[1]) &&
        std::isfinite(ref_pos[2])) {
      auto dist2 = [ref_pos](const ShiftSmashableBodyState& b) -> float {
        const float dx = b.pos[0] - ref_pos[0];
        const float dy = b.pos[1] - ref_pos[1];
        const float dz = b.pos[2] - ref_pos[2];
        return dx * dx + dy * dy + dz * dz;
      };
      std::partial_sort(out.bodies.begin(), out.bodies.begin() + kMaxSmashableBodies,
                        out.bodies.end(),
                        [&](const ShiftSmashableBodyState& a, const ShiftSmashableBodyState& b) {
                          return dist2(a) < dist2(b);
                        });
    }
    out.bodies.resize(kMaxSmashableBodies);
  }
  FinalizeHiddenWorldOids(out.disturbed_oids);
  out.valid = true;
  return true;
}

// Extracts FM4's driving-line centerline vertices directly from CRaceLineRenderData
// (*(u32*)0x82DC6610 -> spline = *(u32*)(raceline + 0); verified sub_822F19A0).
// Computes pos_i = base_pos_i + lat_scale_i * lat_vec_i when lateral offset arrays
// are valid; rejects NaN/Inf/corrupt pointers loudly.
template <typename ReadU32Fn, typename ReadF32Fn>
inline bool ExtractFm4DrivingLine(uint32_t raceline_data_addr, ReadU32Fn&& read_u32,
                                  ReadF32Fn&& read_f32, bool negate_world_z,
                                  std::vector<ShiftDrivingLineVertex>& out) {
  out.clear();
  if (!raceline_data_addr) return false;

  uint32_t spline_addr = 0u;
  if (!read_u32(raceline_data_addr + kRaceLineSplinePtrOfs, spline_addr) || !spline_addr) {
    return false;
  }

  uint32_t sample_count = 0u;
  uint32_t px_addr = 0u, py_addr = 0u, pz_addr = 0u;
  if (!read_u32(spline_addr + kRaceLineSplineCountOfs, sample_count) ||
      !read_u32(spline_addr + kRaceLineSplinePosXOfs, px_addr) ||
      !read_u32(spline_addr + kRaceLineSplinePosYOfs, py_addr) ||
      !read_u32(spline_addr + kRaceLineSplinePosZOfs, pz_addr)) {
    return false;
  }
  if (sample_count < 2u || sample_count > kRaceLineMaxVertices) return false;
  if (!px_addr || !py_addr || !pz_addr) return false;

  uint32_t lx_addr = 0u, ly_addr = 0u, lz_addr = 0u, ls_addr = 0u;
  const bool has_lateral =
      read_u32(spline_addr + kRaceLineSplineLatXOfs, lx_addr) && lx_addr != 0u &&
      read_u32(spline_addr + kRaceLineSplineLatYOfs, ly_addr) && ly_addr != 0u &&
      read_u32(spline_addr + kRaceLineSplineLatZOfs, lz_addr) && lz_addr != 0u &&
      read_u32(spline_addr + kRaceLineSplineLatScaleOfs, ls_addr) && ls_addr != 0u;

  out.reserve(sample_count);
  const float zsf = negate_world_z ? -1.0f : 1.0f;

  for (uint32_t i = 0u; i < sample_count; ++i) {
    const uint32_t off = i * 4u;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    if (!read_f32(px_addr + off, x) || !read_f32(py_addr + off, y) ||
        !read_f32(pz_addr + off, z) ||
        !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
      out.clear();
      return false;
    }
    if (has_lateral) {
      float lx = 0.0f, ly = 0.0f, lz = 0.0f, ls = 0.0f;
      if (!read_f32(lx_addr + off, lx) || !read_f32(ly_addr + off, ly) ||
          !read_f32(lz_addr + off, lz) || !read_f32(ls_addr + off, ls) ||
          !std::isfinite(lx) || !std::isfinite(ly) || !std::isfinite(lz) || !std::isfinite(ls)) {
        out.clear();
        return false;
      }
      x += lx * ls;
      y += ly * ls;
      z += lz * ls;
    }

    ShiftDrivingLineVertex v{};
    v.position[0] = x;
    v.position[1] = y;
    v.position[2] = z * zsf;
    // Default neutral green RGBA until live braking heat is fused in M4/M6.
    v.color_rgba[0] = 0.20f;
    v.color_rgba[1] = 0.85f;
    v.color_rgba[2] = 0.31f;
    v.color_rgba[3] = 1.0f;
    out.push_back(v);
  }
  return out.size() >= 2u;
}

struct Fm4MergedWorldOids {
  bool valid = false;
  bool has_pvs = false;
  bool has_coll_objs = false;
  bool has_driving_line = false;
  uint64_t track_gen = 0u;
  uint64_t frame_seq = 0u;
  uint32_t pvs_total_oids = 0u;
  uint32_t pvs_total_instances = 0u;
  uint32_t pvs_visible_oids = 0u;
  uint32_t disturbed_coll_objs = 0u;
  std::array<int32_t, kTrackMaxActivePvsZones> active_zones{-1, -1, -1, -1, -1, -1};
  std::vector<uint32_t> hidden_oids;
  uint64_t hidden_oids_hash = 0u;
  std::vector<ShiftSmashableBodyState> smashable_bodies;
  std::vector<ShiftDrivingLineVertex> driving_line_vertices;
};

// Thread-safe store isolating M3 PVS + smashables + driving line by
// (track_gen, ribbon_name) so track/ribbon transitions never leak stale OIDs.
class Fm4WorldOidsStore {
 public:
  void ResetForTrackChange(uint64_t new_track_gen, std::string new_ribbon_name) {
    std::lock_guard lock(mtx_);
    if (track_gen_ != new_track_gen || ribbon_name_ != new_ribbon_name) {
      track_gen_ = new_track_gen;
      ribbon_name_ = std::move(new_ribbon_name);
      pvs_ = {};
      coll_ = {};
      driving_line_.clear();
      has_driving_line_ = false;
    }
  }

  void PublishPvs(const Fm4TrackPvsSnapshot& snap, uint64_t track_gen,
                  const std::string& ribbon_name, uint64_t frame_seq) {
    if (!snap.valid) return;
    std::lock_guard lock(mtx_);
    if (track_gen != track_gen_ || ribbon_name != ribbon_name_) {
      track_gen_ = track_gen;
      ribbon_name_ = ribbon_name;
      coll_ = {};
      driving_line_.clear();
      has_driving_line_ = false;
    }
    pvs_ = snap;
    pvs_.track_gen = track_gen;
    pvs_.ribbon_name = ribbon_name;
    pvs_.frame_seq = frame_seq;
  }

  void PublishCollObjs(const Fm4CollObjSnapshot& snap, uint64_t track_gen,
                       const std::string& ribbon_name, uint64_t frame_seq) {
    if (!snap.valid) return;
    std::lock_guard lock(mtx_);
    if (track_gen != track_gen_ || ribbon_name != ribbon_name_) return;
    coll_ = snap;
    coll_.track_gen = track_gen;
    coll_.frame_seq = frame_seq;
  }

  void PublishDrivingLine(std::vector<ShiftDrivingLineVertex> verts, uint64_t track_gen,
                          const std::string& ribbon_name) {
    if (verts.size() < 2u) return;
    std::lock_guard lock(mtx_);
    if (track_gen != track_gen_ || ribbon_name != ribbon_name_) return;
    driving_line_ = std::move(verts);
    has_driving_line_ = true;
  }

  bool BuildMergedSnapshot(uint64_t expected_track_gen, const std::string& expected_ribbon,
                           uint64_t cur_frame_seq, uint64_t max_age_frames,
                           Fm4MergedWorldOids& out) const {
    out = {};
    std::lock_guard lock(mtx_);
    if (track_gen_ != expected_track_gen || ribbon_name_ != expected_ribbon) {
      return false;
    }
    const bool pvs_fresh = pvs_.valid && pvs_.track_gen == expected_track_gen &&
                           !(cur_frame_seq > pvs_.frame_seq &&
                             (cur_frame_seq - pvs_.frame_seq) > max_age_frames);
    const bool coll_fresh = coll_.valid && coll_.track_gen == expected_track_gen &&
                            !(cur_frame_seq > coll_.frame_seq &&
                              (cur_frame_seq - coll_.frame_seq) > max_age_frames);
    if (!pvs_fresh && !coll_fresh && !has_driving_line_) {
      return false;
    }

    out.valid = true;
    out.track_gen = expected_track_gen;
    out.frame_seq = cur_frame_seq;
    if (pvs_fresh) {
      out.has_pvs = true;
      out.pvs_total_oids = pvs_.total_fpvs_oids;
      out.pvs_total_instances = pvs_.total_instances;
      out.pvs_visible_oids = pvs_.visible_oids;
      out.active_zones = pvs_.active_zones;
      out.hidden_oids.insert(out.hidden_oids.end(), pvs_.pvs_hidden_oids.begin(),
                             pvs_.pvs_hidden_oids.end());
    }
    if (coll_fresh) {
      out.has_coll_objs = true;
      out.disturbed_coll_objs = coll_.disturbed_coll_objs;
      out.hidden_oids.insert(out.hidden_oids.end(), coll_.disturbed_oids.begin(),
                             coll_.disturbed_oids.end());
      out.smashable_bodies = coll_.bodies;
    }
    if (has_driving_line_) {
      out.has_driving_line = true;
      out.driving_line_vertices = driving_line_;
    }
    out.hidden_oids_hash = FinalizeHiddenWorldOids(out.hidden_oids);
    return true;
  }

 private:
  mutable std::mutex mtx_;
  uint64_t track_gen_ = 0u;
  std::string ribbon_name_;
  Fm4TrackPvsSnapshot pvs_{};
  Fm4CollObjSnapshot coll_{};
  std::vector<ShiftDrivingLineVertex> driving_line_;
  bool has_driving_line_ = false;
};

}  // namespace fm4_world_oids
}  // namespace crimson::native_renderer::forzatech_bridge
