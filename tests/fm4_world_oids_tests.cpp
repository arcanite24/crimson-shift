#include "native_renderer/forzatech_bridge/fm4_world_oids.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using namespace crimson::native_renderer::forzatech_bridge::fm4_world_oids;

void Check(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    std::exit(1);
  }
}

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

struct MockGuestMem {
  std::unordered_map<uint32_t, uint8_t> bytes;

  void WriteU8(uint32_t addr, uint8_t v) { bytes[addr] = v; }
  void WriteU16(uint32_t addr, uint16_t v) {
    bytes[addr + 0] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    bytes[addr + 1] = static_cast<uint8_t>(v & 0xFFu);
  }
  void WriteU32(uint32_t addr, uint32_t v) {
    bytes[addr + 0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    bytes[addr + 1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    bytes[addr + 2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    bytes[addr + 3] = static_cast<uint8_t>(v & 0xFFu);
  }
  void WriteF32(uint32_t addr, float f) {
    uint32_t bits = 0u;
    std::memcpy(&bits, &f, sizeof(bits));
    WriteU32(addr, bits);
  }
  void WriteSsoString(uint32_t addr, const std::string& s) {
    Check(s.size() < 16u, "mock SSO helper expects <16 chars");
    for (size_t i = 0; i < s.size(); ++i) WriteU8(addr + uint32_t(i), uint8_t(s[i]));
    WriteU8(addr + uint32_t(s.size()), 0u);
    WriteU32(addr + 16u, uint32_t(s.size()));
    WriteU32(addr + 20u, 15u);
  }

  bool ReadU8(uint32_t addr, uint8_t& out) const {
    auto it = bytes.find(addr);
    if (it == bytes.end()) return false;
    out = it->second;
    return true;
  }
  bool ReadU16(uint32_t addr, uint16_t& out) const {
    uint8_t b[2]{};
    if (!ReadU8(addr + 0u, b[0]) || !ReadU8(addr + 1u, b[1])) return false;
    out = (uint16_t(b[0]) << 8) | uint16_t(b[1]);
    return true;
  }
  bool ReadU32(uint32_t addr, uint32_t& out) const {
    uint8_t b[4]{};
    for (uint32_t i = 0; i < 4u; ++i) {
      if (!ReadU8(addr + i, b[i])) return false;
    }
    out = (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | uint32_t(b[3]);
    return true;
  }
  bool ReadF32(uint32_t addr, float& out) const {
    uint32_t bits = 0u;
    if (!ReadU32(addr, bits)) return false;
    std::memcpy(&out, &bits, sizeof(out));
    return true;
  }
};

void TestFpvsPvsExtractionAndSafetyInvariant() {
  MockGuestMem mem;
  constexpr uint32_t kTrack = 0x40000000u;
  constexpr uint32_t kOidRefs = 0x40100000u;
  constexpr uint32_t kZones = 0x40200000u;
  constexpr uint32_t kZ0Oids = 0x40300000u;
  constexpr uint32_t kZ1Oids = 0x40310000u;
  constexpr uint32_t kOidCount = 8u;

  mem.WriteSsoString(kTrack + kTrackNameStringOfs, "TopGear");
  mem.WriteU32(kTrack + kTrackRibbonIndexOfs, 2u);
  mem.WriteU32(kTrack + kTrackTodIndexOfs, 1u);

  // 8 render instances in track+1904 (2B stride: +0 s8 curr_ref, +1 s8 prev_ref).
  // Instances 0,1 active (curr_ref=1); instances 2..7 ref=0.
  mem.WriteU32(kTrack + kTrackInstRefVecBegin, kOidRefs);
  mem.WriteU32(kTrack + kTrackInstRefVecEnd, kOidRefs + kOidCount * kTrackInstRefStride);
  for (uint32_t i = 0u; i < kOidCount; ++i) {
    mem.WriteU8(kOidRefs + i * kTrackInstRefStride + 0u, (i < 2u) ? 1u : 0u);
    mem.WriteU8(kOidRefs + i * kTrackInstRefStride + 1u, 0u);
  }

  // Active zones at track+2960: [0, -1, ...]
  mem.WriteU32(kTrack + kTrackActiveZonesCurr + 0u, 0u);
  for (uint32_t z = 1u; z < kTrackMaxActivePvsZones; ++z) {
    mem.WriteU32(kTrack + kTrackActiveZonesCurr + z * 4u, 0xFFFFFFFFu);
  }

  // CPVSManager at track+2332: 2 zones (84B stride).
  // Zone 0 (active): inst_idx 0, 1 (u16[]).
  // Zone 1 (inactive): inst_idx 2, 3, 4 (u16[]).
  // Instances 5, 6, 7 are NOT in any PVS zone (always-visible global world geometry!).
  const uint32_t pvs_mgr = kTrack + kTrackPvsManagerOfs;
  mem.WriteU32(pvs_mgr + kPvsMgrZonesBegin, kZones);
  mem.WriteU32(pvs_mgr + kPvsMgrZonesEnd, kZones + 2u * kPvsMgrZoneStride);

  mem.WriteU32(kZones + 0u * kPvsMgrZoneStride + kPvsZoneInstIdsBegin, kZ0Oids);
  mem.WriteU32(kZones + 0u * kPvsMgrZoneStride + kPvsZoneInstIdsEnd, kZ0Oids + 2u * 2u);
  mem.WriteU16(kZ0Oids + 0u, 0u);
  mem.WriteU16(kZ0Oids + 2u, 1u);

  mem.WriteU32(kZones + 1u * kPvsMgrZoneStride + kPvsZoneInstIdsBegin, kZ1Oids);
  mem.WriteU32(kZones + 1u * kPvsMgrZoneStride + kPvsZoneInstIdsEnd, kZ1Oids + 3u * 2u);
  mem.WriteU16(kZ1Oids + 0u, 2u);
  mem.WriteU16(kZ1Oids + 2u, 3u);
  mem.WriteU16(kZ1Oids + 4u, 4u);

  Fm4TrackPvsSnapshot snap{};
  Check(ExtractFm4TrackPvsState(
            kTrack, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, uint16_t& v) { return mem.ReadU16(a, v); },
            [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); }, snap),
        "valid FM4 FPVS 0x1B state must extract");

  Check(snap.valid && snap.pvs_active, "PVS must be marked active");
  Check(snap.track_name == "TopGear", "track name from +1828");
  Check(snap.ribbon_index == 2u && snap.tod_index == 1u, "ribbon +3000 & ToD +5200");
  Check(snap.total_fpvs_oids == 8u, "total FPVS instances == 8");
  // Hidden must be EXACTLY {2, 3, 4} — OIDs 0,1 are active, OIDs 5,6,7 are always-visible!
  Check(snap.pvs_hidden_oids.size() == 3u && snap.pvs_hidden_oids[0] == 2u &&
            snap.pvs_hidden_oids[1] == 3u && snap.pvs_hidden_oids[2] == 4u,
        "only inactive PVS-managed OIDs {2,3,4} may be hidden; always-visible {5,6,7} preserved");
  Check(snap.visible_oids == 5u, "visible OIDs == 5");

  // Negative control: unpopulated PVS (no active refs, active_zones all -1) MUST NOT hide world!
  mem.WriteU32(kTrack + kTrackActiveZonesCurr + 0u, 0xFFFFFFFFu);
  for (uint32_t i = 0u; i < kOidCount; ++i) {
    mem.WriteU8(kOidRefs + i * kTrackInstRefStride + 0u, 0u);
    mem.WriteU8(kOidRefs + i * kTrackInstRefStride + 1u, 0u);
  }
  Fm4TrackPvsSnapshot unpop{};
  Check(ExtractFm4TrackPvsState(
            kTrack, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, uint16_t& v) { return mem.ReadU16(a, v); },
            [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); }, unpop),
        "unpopulated PVS still returns valid struct");
  Check(!unpop.pvs_active && unpop.pvs_hidden_oids.empty() && unpop.visible_oids == kOidCount,
        "unpopulated PVS refcount table must NEVER hide the world");
}

void TestSmashablesTopGearBowlingAndZeroHideSpheres() {
  MockGuestMem mem;
  constexpr uint32_t kSession = 0x50000000u;
  constexpr uint32_t kWorldMan = 0x50100000u;
  constexpr uint32_t kGameMan = 0x50110000u;
  constexpr uint32_t kWorldVec = 0x50200000u;
  constexpr uint32_t kGameVec = 0x50210000u;

  mem.WriteU32(kSession + kRaceSessionWorldCollManOfs, kWorldMan);
  mem.WriteU32(kSession + kRaceSessionGameCollManOfs, kGameMan);

  auto write_coll_obj = [&](uint32_t obj_addr, uint32_t vtbl, uint32_t oid, uint8_t disturbed,
                            uint32_t icoll_addr, float px, float py, float pz) {
    mem.WriteU32(obj_addr + 0u, vtbl);
    mem.WriteU32(obj_addr + kCollObjICollOfs, icoll_addr);
    mem.WriteU32(obj_addr + kCollObjTrackObjIdOfs, oid);
    mem.WriteU8(obj_addr + kCollObjDisturbedOfs, disturbed);
    mem.WriteF32(obj_addr + kCollObjOriginPosOfs + 0u, 10.0f);
    mem.WriteF32(obj_addr + kCollObjOriginPosOfs + 4u, 0.5f);
    mem.WriteF32(obj_addr + kCollObjOriginPosOfs + 8u, 20.0f);

    const uint32_t ccoll = icoll_addr - kCollObjDeltaFromIColl;
    mem.WriteF32(ccoll + kCollObjPosOfs + 0u, px);
    mem.WriteF32(ccoll + kCollObjPosOfs + 4u, py);
    mem.WriteF32(ccoll + kCollObjPosOfs + 8u, pz);
    // Identity rotation basis
    mem.WriteF32(ccoll + kCollObjBasisRxOfs + 0u, 1.0f);
    mem.WriteF32(ccoll + kCollObjBasisRxOfs + 4u, 0.0f);
    mem.WriteF32(ccoll + kCollObjBasisRxOfs + 8u, 0.0f);
    mem.WriteF32(ccoll + kCollObjBasisRyOfs + 0u, 0.0f);
    mem.WriteF32(ccoll + kCollObjBasisRyOfs + 4u, 1.0f);
    mem.WriteF32(ccoll + kCollObjBasisRyOfs + 8u, 0.0f);
    mem.WriteF32(ccoll + kCollObjBasisRzOfs + 0u, 0.0f);
    mem.WriteF32(ccoll + kCollObjBasisRzOfs + 4u, 0.0f);
    mem.WriteF32(ccoll + kCollObjBasisRzOfs + 8u, 1.0f);
  };

  // WorldMan: 1 disturbed tire wall (OID 42), 1 undisturbed cone (OID 43), 1 bogus vtable (OID 44).
  constexpr uint32_t kObj0 = 0x50300000u;
  constexpr uint32_t kObj1 = 0x50300400u;
  constexpr uint32_t kObj2 = 0x50300800u;
  write_coll_obj(kObj0, kWorldCollObjVtable, 42u, 1u, 0x51001000u, 12.5f, 1.2f, 22.0f);
  write_coll_obj(kObj1, kWorldCollObjVtable, 43u, 0u, 0x51002000u, 14.0f, 0.5f, 25.0f);
  write_coll_obj(kObj2, 0xDEADBEEFu, 44u, 1u, 0x51003000u, 15.0f, 0.5f, 26.0f);

  mem.WriteU32(kWorldMan + kWorldCollManVecBegin, kWorldVec);
  mem.WriteU32(kWorldMan + kWorldCollManVecEnd, kWorldVec + 3u * 4u);
  mem.WriteU32(kWorldVec + 0u, kObj0);
  mem.WriteU32(kWorldVec + 4u, kObj1);
  mem.WriteU32(kWorldVec + 8u, kObj2);

  // GameMan (Top Gear Car Bowling pins): 1 disturbed bowling pin (OID 77).
  constexpr uint32_t kPin0 = 0x50301000u;
  write_coll_obj(kPin0, kGameCollObjVtable, 77u, 1u, 0x51004000u, 50.0f, 2.0f, -15.0f);
  mem.WriteU32(kGameMan + kGameCollManVecBegin, kGameVec);
  mem.WriteU32(kGameMan + kGameCollManVecEnd, kGameVec + 1u * 4u);
  mem.WriteU32(kGameVec + 0u, kPin0);

  Fm4CollObjSnapshot snap{};
  Check(ExtractFm4WorldCollObjs(
            kSession, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); },
            [&](uint32_t a, float& v) { return mem.ReadF32(a, v); }, false, snap),
        "valid CWorldCollObjMan + CGameCollObjMan must extract");

  Check(snap.valid && snap.total_coll_objs == 3u && snap.disturbed_coll_objs == 2u,
        "must count 3 valid collobjs (ignoring bogus vtable) and 2 disturbed");
  Check(snap.disturbed_oids.size() == 2u && snap.disturbed_oids[0] == 42u &&
            snap.disturbed_oids[1] == 77u,
        "only disturbed OIDs {42, 77} emitted; undisturbed OID 43 & bogus vtable 44 excluded");
  Check(snap.bodies.size() == 2u, "2 live smashable bodies emitted");
  for (const auto& b : snap.bodies) {
    Check(b.hide_radius == 0.0f, "ZERO spatial hide-spheres: hide_radius MUST be 0.0f");
  }
  Check(Near(snap.bodies[0].pos[0], 12.5f) && Near(snap.bodies[1].pos[0], 50.0f),
        "live Havok body world positions extracted via ICollObj - 2400");
}

void TestDrivingLineExtractionAndNegativeControls() {
  MockGuestMem mem;
  constexpr uint32_t kRaceLine = 0x60000000u;
  constexpr uint32_t kSpline = 0x60010000u;
  constexpr uint32_t kPx = 0x60020000u, kPy = 0x60021000u, kPz = 0x60022000u;
  constexpr uint32_t kLx = 0x60023000u, kLy = 0x60024000u, kLz = 0x60025000u;
  constexpr uint32_t kLs = 0x60026000u;

  mem.WriteU32(kRaceLine + kRaceLineSplinePtrOfs, kSpline);
  mem.WriteU32(kSpline + kRaceLineSplineCountOfs, 3u);
  mem.WriteU32(kSpline + kRaceLineSplinePosXOfs, kPx);
  mem.WriteU32(kSpline + kRaceLineSplinePosYOfs, kPy);
  mem.WriteU32(kSpline + kRaceLineSplinePosZOfs, kPz);
  mem.WriteU32(kSpline + kRaceLineSplineLatXOfs, kLx);
  mem.WriteU32(kSpline + kRaceLineSplineLatYOfs, kLy);
  mem.WriteU32(kSpline + kRaceLineSplineLatZOfs, kLz);
  mem.WriteU32(kSpline + kRaceLineSplineLatScaleOfs, kLs);

  for (uint32_t i = 0u; i < 3u; ++i) {
    mem.WriteF32(kPx + i * 4u, float(i * 10u));
    mem.WriteF32(kPy + i * 4u, 1.0f);
    mem.WriteF32(kPz + i * 4u, float(i * 20u));
    mem.WriteF32(kLx + i * 4u, 1.0f);
    mem.WriteF32(kLy + i * 4u, 0.0f);
    mem.WriteF32(kLz + i * 4u, 0.0f);
    mem.WriteF32(kLs + i * 4u, 2.5f);
  }

  std::vector<ShiftDrivingLineVertex> verts;
  Check(ExtractFm4DrivingLine(
            kRaceLine, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, float& v) { return mem.ReadF32(a, v); }, false, verts),
        "valid CRaceLineRenderData spline must extract");
  Check(verts.size() == 3u, "3 vertices extracted");
  Check(Near(verts[0].position[0], 2.5f) && Near(verts[1].position[0], 12.5f) &&
            Near(verts[2].position[2], 40.0f),
        "pos + lat_scale * lat_vec computed accurately");

  // Negative control: NaN vertex coordinate must reject whole driving line cleanly.
  mem.WriteF32(kPy + 4u, std::numeric_limits<float>::quiet_NaN());
  Check(!ExtractFm4DrivingLine(
            kRaceLine, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, float& v) { return mem.ReadF32(a, v); }, false, verts),
        "NaN driving-line sample must fail loudly");
  Check(verts.empty(), "failed driving-line extraction must clear output");
}

void TestStoreMergeAndTrackRibbonIsolation() {
  Fm4WorldOidsStore store;

  Fm4TrackPvsSnapshot pvs{};
  pvs.valid = true;
  pvs.total_fpvs_oids = 100u;
  pvs.visible_oids = 97u;
  pvs.pvs_hidden_oids = {10u, 30u, 20u};

  Fm4CollObjSnapshot coll{};
  coll.valid = true;
  coll.disturbed_coll_objs = 2u;
  coll.disturbed_oids = {20u, 5u};  // 20u overlaps with PVS -> must deduplicate!
  ShiftSmashableBodyState sb{};
  sb.global_index = 5;
  sb.hide_radius = 0.0f;
  coll.bodies.push_back(sb);

  store.PublishPvs(pvs, /*track_gen=*/1u, "ribbon_00", /*frame_seq=*/50u);
  store.PublishCollObjs(coll, /*track_gen=*/1u, "ribbon_00", /*frame_seq=*/50u);

  Fm4MergedWorldOids merged{};
  Check(store.BuildMergedSnapshot(1u, "ribbon_00", 51u, 4u, merged),
        "fresh merged M3 snapshot must build");
  Check(merged.hidden_oids.size() == 4u && merged.hidden_oids[0] == 5u &&
            merged.hidden_oids[1] == 10u && merged.hidden_oids[2] == 20u &&
            merged.hidden_oids[3] == 30u,
        "PVS + disturbed smashable OIDs must merge sorted and deduplicated");
  Check(merged.hidden_oids_hash ==
            ComputeHiddenWorldOidsHash(merged.hidden_oids.data(), merged.hidden_oids.size()),
        "FNV-1a 64-bit OID hash must be deterministic");

  // Negative controls: ribbon switch & track reload must never leak stale OIDs.
  Check(!store.BuildMergedSnapshot(1u, "ribbon_01", 51u, 4u, merged),
        "mismatched ribbon must reject stale OIDs");
  Check(!store.BuildMergedSnapshot(2u, "ribbon_00", 51u, 4u, merged),
        "mismatched track_gen must reject stale OIDs");

  store.ResetForTrackChange(2u, "ribbon_01");
  Check(!store.BuildMergedSnapshot(2u, "ribbon_01", 52u, 4u, merged),
        "reset store must remain empty until fresh track PVS is published");
}

}  // namespace

int main() {
  TestFpvsPvsExtractionAndSafetyInvariant();
  TestSmashablesTopGearBowlingAndZeroHideSpheres();
  TestDrivingLineExtractionAndNegativeControls();
  TestStoreMergeAndTrackRibbonIsolation();
  std::printf("PASS: fm4_world_oids_tests\n");
  return 0;
}
