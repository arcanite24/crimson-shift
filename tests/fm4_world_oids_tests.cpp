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
  constexpr uint32_t kModelRefs = 0x40100000u;
  constexpr uint32_t kBaseInsts = 0x40140000u;
  constexpr uint32_t kCsr = 0x40180000u;
  constexpr uint32_t kZones = 0x40200000u;
  constexpr uint32_t kZ0Models = 0x40300000u;
  constexpr uint32_t kZ1Models = 0x40310000u;
  constexpr uint32_t kModelCount = 8u;
  constexpr uint32_t kInstCount = 12u;

  mem.WriteSsoString(kTrack + kTrackNameStringOfs, "TopGear");
  mem.WriteU32(kTrack + kTrackRibbonIndexOfs, 2u);
  mem.WriteU32(kTrack + kTrackTodIndexOfs, 1u);

  // 8 render models in track+1904 (2B stride: +0 s8 curr_ref, +1 s8 prev_ref).
  // Models 0,1 active (curr_ref=1); models 2..7 ref=0.
  mem.WriteU32(kTrack + kTrackInstRefVecBegin, kModelRefs);
  mem.WriteU32(kTrack + kTrackInstRefVecEnd, kModelRefs + kModelCount * kTrackInstRefStride);
  for (uint32_t i = 0u; i < kModelCount; ++i) {
    mem.WriteU8(kModelRefs + i * kTrackInstRefStride + 0u, (i < 2u) ? 1u : 0u);
    mem.WriteU8(kModelRefs + i * kTrackInstRefStride + 1u, 0u);
  }

  // 12 FPVS 80B instances at track+2368/+2372 (distinct from model_count=8!).
  mem.WriteU32(kTrack + kTrackBaseInstVecBegin, kBaseInsts);
  mem.WriteU32(kTrack + kTrackBaseInstVecEnd, kBaseInsts + kInstCount * kTrackInstRecordStride);

  // CSR table at track+2284/+2288 mapping model_id -> inst_idx (deliberately non-identity!):
  //   model 0 -> [0]         (active)
  //   model 1 -> [1, 2]      (active)
  //   model 2 -> [9, 10]     (inactive PVS-managed -> MUST hide inst 9, 10 — NOT inst 2!)
  //   model 3 -> [11]        (inactive PVS-managed -> MUST hide inst 11)
  //   model 4 -> []          (inactive PVS-managed, 0 instances)
  //   model 5 -> [3, 4]      (unmanaged always-visible)
  //   model 6 -> [5, 6]      (unmanaged always-visible)
  //   model 7 -> [7, 8]      (unmanaged always-visible)
  const std::vector<uint32_t> csr = {
      9u, 10u, 12u, 14u, 15u, 15u, 17u, 19u, 21u,  // 9 header offsets (model 0..8)
      0u,                                           // model 0: inst 0
      1u, 2u,                                       // model 1: inst 1, 2
      0x00010009u, 0x0002000Au,                     // model 2: inst 9, 10 (upper bits masked!)
      11u,                                          // model 3: inst 11
      3u, 4u,                                       // model 5: inst 3, 4
      5u, 6u,                                       // model 6: inst 5, 6
      7u, 8u,                                       // model 7: inst 7, 8
  };
  mem.WriteU32(kTrack + kTrackModelToInstCsrBegin, kCsr);
  mem.WriteU32(kTrack + kTrackModelToInstCsrEnd, kCsr + uint32_t(csr.size()) * 4u);
  for (size_t i = 0; i < csr.size(); ++i) {
    mem.WriteU32(kCsr + uint32_t(i) * 4u, csr[i]);
  }

  // Persistent CPVSZoneTracker[0] at track + 2648: active zone 0 in +52..+60 (current window).
  // Deliberately populate transient delta array track + 2960 with [-1,-1,-1,-1,-1,-1]
  // (steady-state Le Mans condition) to prove ExtractFm4TrackPvsState reads track + 2648!
  const uint32_t tracker0 = kTrack + kTrackPvsTrackerArrayOfs;
  const uint32_t tracker1 = kTrack + kTrackPvsTrackerArrayOfs + kTrackPvsTrackerStride;
  mem.WriteU32(tracker0 + kPvsTrackerCurrZonesOfs + 0u, 0u);
  mem.WriteU32(tracker0 + kPvsTrackerCurrZonesOfs + 4u, 0xFFFFFFFFu);
  mem.WriteU32(tracker0 + kPvsTrackerCurrZonesOfs + 8u, 0xFFFFFFFFu);
  mem.WriteU32(tracker0 + kPvsTrackerCommittedZonesOfs + 0u, 0u);
  mem.WriteU32(tracker0 + kPvsTrackerCommittedZonesOfs + 4u, 0xFFFFFFFFu);
  mem.WriteU32(tracker0 + kPvsTrackerCommittedZonesOfs + 8u, 0xFFFFFFFFu);
  mem.WriteU32(tracker0 + kPvsTrackerCurrZoneCountOfs, 1u);
  for (uint32_t k = 0u; k < kPvsTrackerZonesPerTracker; ++k) {
    mem.WriteU32(tracker1 + kPvsTrackerCurrZonesOfs + k * 4u, 0xFFFFFFFFu);
    mem.WriteU32(tracker1 + kPvsTrackerCommittedZonesOfs + k * 4u, 0xFFFFFFFFu);
  }
  mem.WriteU32(tracker1 + kPvsTrackerCurrZoneCountOfs, 0u);
  for (uint32_t z = 0u; z < kTrackMaxActivePvsZones; ++z) {
    mem.WriteU32(kTrack + kTrackDeltaZonesNew + z * 4u, 0xFFFFFFFFu);
    mem.WriteU32(kTrack + kTrackDeltaZonesOld + z * 4u, 0xFFFFFFFFu);
  }

  // CPVSManager at track+2332: 2 zones (84B stride).
  // Zone 0 (active): model_id 0, 1 (u16[]).
  // Zone 1 (inactive): model_id 2, 3, 4 (u16[]).
  // Models 5, 6, 7 are NOT in any PVS zone (always-visible global world geometry!).
  const uint32_t pvs_mgr = kTrack + kTrackPvsManagerOfs;
  mem.WriteU32(pvs_mgr + kPvsMgrZonesBegin, kZones);
  mem.WriteU32(pvs_mgr + kPvsMgrZonesEnd, kZones + 2u * kPvsMgrZoneStride);

  mem.WriteU32(kZones + 0u * kPvsMgrZoneStride + kPvsZoneInstIdsBegin, kZ0Models);
  mem.WriteU32(kZones + 0u * kPvsMgrZoneStride + kPvsZoneInstIdsEnd, kZ0Models + 2u * 2u);
  mem.WriteU16(kZ0Models + 0u, 0u);
  mem.WriteU16(kZ0Models + 2u, 1u);

  mem.WriteU32(kZones + 1u * kPvsMgrZoneStride + kPvsZoneInstIdsBegin, kZ1Models);
  mem.WriteU32(kZones + 1u * kPvsMgrZoneStride + kPvsZoneInstIdsEnd, kZ1Models + 3u * 2u);
  mem.WriteU16(kZ1Models + 0u, 2u);
  mem.WriteU16(kZ1Models + 2u, 3u);
  mem.WriteU16(kZ1Models + 4u, 4u);

  Fm4TrackPvsSnapshot snap{};
  Check(ExtractFm4TrackPvsState(
            kTrack, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, uint16_t& v) { return mem.ReadU16(a, v); },
            [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); }, snap),
        "valid FM4 FPVS 0x1B state must extract");

  Check(snap.valid && snap.pvs_active, "PVS must be marked active");
  Check(snap.active_zones[0] == 0 && snap.active_zones[1] == -1,
        "persistent active_zones must come from CPVSZoneTracker at track+2648 even when track+2960 is -1");
  Check(snap.track_name == "TopGear", "track name from +1828");
  Check(snap.ribbon_index == 2u && snap.tod_index == 1u, "ribbon +3000 & ToD +5200");
  Check(snap.total_fpvs_oids == kInstCount, "total FPVS instances == 12");
  // Hidden must be EXACTLY inst_idx {9, 10, 11} via CSR — NOT raw model_ids {2, 3, 4}!
  Check(snap.pvs_hidden_oids.size() == 3u && snap.pvs_hidden_oids[0] == 9u &&
            snap.pvs_hidden_oids[1] == 10u && snap.pvs_hidden_oids[2] == 11u,
        "hidden OIDs must be CSR-translated inst_idx {9,10,11}, never raw model_id {2,3,4}");
  Check(snap.visible_oids == 9u, "visible instances == 9");

  // Negative control 1: missing CSR table MUST NOT silently emit raw model_ids as inst_idx!
  mem.WriteU32(kTrack + kTrackModelToInstCsrBegin, 0u);
  mem.WriteU32(kTrack + kTrackModelToInstCsrEnd, 0u);
  Fm4TrackPvsSnapshot no_csr{};
  Check(ExtractFm4TrackPvsState(
            kTrack, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, uint16_t& v) { return mem.ReadU16(a, v); },
            [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); }, no_csr),
        "missing CSR still returns valid struct");
  Check(!no_csr.pvs_active && no_csr.pvs_hidden_oids.empty(),
        "missing CSR must NEVER emit raw model_id into inst_idx hidden_world_oids");

  // Restore CSR and run Negative control 2 (Le Mans suite_03 regression):
  // Uninitialized CPVSZoneTracker ([-1,-1,-1] at track+2648 & +2788) MUST fail open
  // (pvs_active == false, 0 hidden OIDs) EVEN WHEN partial streaming refcounts at track+1904
  // are non-zero AND stale zone IDs sit in the transient delta array at track+2960!
  mem.WriteU32(kTrack + kTrackModelToInstCsrBegin, kCsr);
  mem.WriteU32(kTrack + kTrackModelToInstCsrEnd, kCsr + uint32_t(csr.size()) * 4u);
  mem.WriteU32(tracker0 + kPvsTrackerCurrZonesOfs + 0u, 0xFFFFFFFFu);
  mem.WriteU32(tracker0 + kPvsTrackerCommittedZonesOfs + 0u, 0xFFFFFFFFu);
  mem.WriteU32(tracker0 + kPvsTrackerCurrZoneCountOfs, 0u);
  mem.WriteU32(kTrack + kTrackDeltaZonesOld + 0u, 0u);  // stale delta value MUST be ignored!
  Fm4TrackPvsSnapshot uninit_tracker{};
  Check(ExtractFm4TrackPvsState(
            kTrack, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, uint16_t& v) { return mem.ReadU16(a, v); },
            [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); }, uninit_tracker),
        "uninitialized tracker still returns valid struct");
  Check(!uninit_tracker.pvs_active && uninit_tracker.pvs_hidden_oids.empty() &&
            uninit_tracker.visible_oids == kInstCount && uninit_tracker.active_zones[0] == -1,
        "uninitialized CPVSZoneTracker must NEVER hide OIDs from partial track+1904 refcounts or stale track+2960");

  // Negative control 3: second tracker (track+2788) active zone 1 keeps zone 1 models visible too!
  mem.WriteU32(tracker0 + kPvsTrackerCurrZonesOfs + 0u, 0u);
  mem.WriteU32(tracker1 + kPvsTrackerCurrZonesOfs + 0u, 1u);
  Fm4TrackPvsSnapshot both_active{};
  Check(ExtractFm4TrackPvsState(
            kTrack, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, uint16_t& v) { return mem.ReadU16(a, v); },
            [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); }, both_active),
        "both CPVSZoneTrackers active must extract");
  Check(both_active.pvs_active && both_active.pvs_hidden_oids.empty() &&
            both_active.visible_oids == kInstCount &&
            both_active.active_zones[0] == 0 && both_active.active_zones[1] == 1,
        "both active trackers (0 and 1) must union their active zones so zero OIDs are hidden");

  // Negative control 4: completely unpopulated PVS refcount + tracker MUST NOT hide world!
  mem.WriteU32(tracker0 + kPvsTrackerCurrZonesOfs + 0u, 0xFFFFFFFFu);
  mem.WriteU32(tracker1 + kPvsTrackerCurrZonesOfs + 0u, 0xFFFFFFFFu);
  for (uint32_t i = 0u; i < kModelCount; ++i) {
    mem.WriteU8(kModelRefs + i * kTrackInstRefStride + 0u, 0u);
    mem.WriteU8(kModelRefs + i * kTrackInstRefStride + 1u, 0u);
  }
  Fm4TrackPvsSnapshot unpop{};
  Check(ExtractFm4TrackPvsState(
            kTrack, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, uint16_t& v) { return mem.ReadU16(a, v); },
            [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); }, unpop),
        "unpopulated PVS still returns valid struct");
  Check(!unpop.pvs_active && unpop.pvs_hidden_oids.empty() && unpop.visible_oids == kInstCount,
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

  // GameMan (Top Gear Car Bowling pins):
  //   - Pin0 (disturbed=1, y=2.0, OID 77): emitted + OID 77 in disturbed_oids.
  //   - Pin1 (standing disturbed=0, y=-0.75, OID 252): MUST BE EMITTED even with disturbed=0!
  //   - Pin2 (underground pool disturbed=0, y=-2000.0, OID 252): MUST BE FILTERED OUT!
  constexpr uint32_t kPin0 = 0x50301000u;
  constexpr uint32_t kPin1 = 0x50301400u;
  constexpr uint32_t kPin2 = 0x50301800u;
  write_coll_obj(kPin0, kGameCollObjVtable, 77u, 1u, 0x51004000u, 50.0f, 2.0f, -15.0f);
  write_coll_obj(kPin1, kGameCollObjVtable, 252u, 0u, 0x51005000u, 18.0f, -0.75f, 30.0f);
  write_coll_obj(kPin2, kGameCollObjVtable, 252u, 0u, 0x51006000u, 0.0f, -2000.0f, 0.0f);
  mem.WriteU32(kGameMan + kGameCollManVecBegin, kGameVec);
  mem.WriteU32(kGameMan + kGameCollManVecEnd, kGameVec + 3u * 4u);
  mem.WriteU32(kGameVec + 0u, kPin0);
  mem.WriteU32(kGameVec + 4u, kPin1);
  mem.WriteU32(kGameVec + 8u, kPin2);

  Fm4CollObjSnapshot snap{};
  Check(ExtractFm4WorldCollObjs(
            kSession, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); },
            [&](uint32_t a, float& v) { return mem.ReadF32(a, v); }, false, snap),
        "valid CWorldCollObjMan + CGameCollObjMan must extract");

  Check(snap.valid && snap.total_coll_objs == 5u && snap.disturbed_coll_objs == 2u,
        "must count 5 valid collobjs (ignoring bogus vtable) and 2 disturbed");
  Check(snap.disturbed_oids.size() == 2u && snap.disturbed_oids[0] == 42u &&
            snap.disturbed_oids[1] == 77u,
        "only disturbed OIDs {42, 77} emitted; undisturbed CWorldCollObj 43, standing CGameCollObj 252, & bogus 44 excluded");
  Check(snap.bodies.size() == 3u,
        "3 live bodies emitted: disturbed WorldObj 42 + disturbed GameObj 77 + standing GameObj 252 (underground y=-2000 excluded)");
  for (const auto& b : snap.bodies) {
    Check(b.hide_radius == 0.0f, "ZERO spatial hide-spheres: hide_radius MUST be 0.0f");
    Check(b.pos[1] > kGameCollObjMinActiveY, "underground y=-2000 pool entry must never be emitted");
  }
  Check(Near(snap.bodies[0].pos[0], 12.5f) && Near(snap.bodies[1].pos[0], 50.0f) &&
            Near(snap.bodies[2].pos[0], 18.0f) && Near(snap.bodies[2].pos[1], -0.75f),
        "live Havok body world positions extracted including standing Top Gear Bowling pin at y=-0.75");

  // Regression test (#490): when world_man (+124) and game_man (+128) share the exact same
  // CGameCollObj pointers (Top Gear live behavior: world_cnt=1213, game_cnt=1213), world_man's
  // pass MUST still emit standing CGameCollObj (vt=0x8201809C, disturbed=0, y=-0.75) rather than
  // deduplicating them away before game_man runs!
  mem.WriteU32(kWorldMan + kWorldCollManVecEnd, kWorldVec + 4u * 4u);
  mem.WriteU32(kWorldVec + 12u, kPin1);  // shared CGameCollObj pointer in BOTH managers
  Fm4CollObjSnapshot shared_snap{};
  Check(ExtractFm4WorldCollObjs(
            kSession, [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); },
            [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); },
            [&](uint32_t a, float& v) { return mem.ReadF32(a, v); }, false, shared_snap),
        "shared world_man/game_man CGameCollObj pointer must extract cleanly");
  Check(shared_snap.total_coll_objs == 5u && shared_snap.bodies.size() == 3u,
        "shared CGameCollObj pointer must be emitted exactly once even when seen first in world_man");

  // Nearest-first distance sorting test + negative control over > 384 active CGameCollObj pins:
  MockGuestMem mem2;
  constexpr uint32_t kSess2 = 0x52000000u;
  constexpr uint32_t kGameMan2 = 0x52010000u;
  constexpr uint32_t kGameVec2 = 0x52020000u;
  constexpr uint32_t kNumPins = 400u;
  mem2.WriteU32(kSess2 + kRaceSessionWorldCollManOfs, 0u);
  mem2.WriteU32(kSess2 + kRaceSessionGameCollManOfs, kGameMan2);
  mem2.WriteU32(kGameMan2 + kGameCollManVecBegin, kGameVec2);
  mem2.WriteU32(kGameMan2 + kGameCollManVecEnd, kGameVec2 + kNumPins * 4u);
  for (uint32_t i = 0u; i < kNumPins; ++i) {
    const uint32_t obj = 0x52100000u + i * 0x100u;
    const uint32_t icoll = 0x53000000u + i * 0x1000u;
    mem2.WriteU32(kGameVec2 + i * 4u, obj);
    mem2.WriteU32(obj + 0u, kGameCollObjVtable);
    mem2.WriteU32(obj + kCollObjICollOfs, icoll);
    mem2.WriteU32(obj + kCollObjTrackObjIdOfs, 252u);
    mem2.WriteU8(obj + kCollObjDisturbedOfs, 0u);
    // Place pins in REVERSE distance order: i=0 is farthest (x=400m), i=399 is closest (x=1m)!
    const float x = float(kNumPins - i);
    mem2.WriteF32(obj + kCollObjOriginPosOfs + 0u, x);
    mem2.WriteF32(obj + kCollObjOriginPosOfs + 4u, -0.75f);
    mem2.WriteF32(obj + kCollObjOriginPosOfs + 8u, 0.0f);
    const uint32_t ccoll = icoll - kCollObjDeltaFromIColl;
    mem2.WriteF32(ccoll + kCollObjPosOfs + 0u, x);
    mem2.WriteF32(ccoll + kCollObjPosOfs + 4u, -0.75f);
    mem2.WriteF32(ccoll + kCollObjPosOfs + 8u, 0.0f);
    mem2.WriteF32(ccoll + kCollObjBasisRxOfs + 0u, 1.0f);
    mem2.WriteF32(ccoll + kCollObjBasisRxOfs + 4u, 0.0f);
    mem2.WriteF32(ccoll + kCollObjBasisRxOfs + 8u, 0.0f);
    mem2.WriteF32(ccoll + kCollObjBasisRyOfs + 0u, 0.0f);
    mem2.WriteF32(ccoll + kCollObjBasisRyOfs + 4u, 1.0f);
    mem2.WriteF32(ccoll + kCollObjBasisRyOfs + 8u, 0.0f);
    mem2.WriteF32(ccoll + kCollObjBasisRzOfs + 0u, 0.0f);
    mem2.WriteF32(ccoll + kCollObjBasisRzOfs + 4u, 0.0f);
    mem2.WriteF32(ccoll + kCollObjBasisRzOfs + 8u, 1.0f);
  }
  const float cam_ref[3] = {0.0f, 0.0f, 0.0f};
  Fm4CollObjSnapshot sorted_snap{};
  Check(ExtractFm4WorldCollObjs(
            kSess2, [&](uint32_t a, uint32_t& v) { return mem2.ReadU32(a, v); },
            [&](uint32_t a, uint8_t& v) { return mem2.ReadU8(a, v); },
            [&](uint32_t a, float& v) { return mem2.ReadF32(a, v); }, false, sorted_snap, cam_ref),
        "400 standing CGameCollObj pins must extract and distance-sort");
  Check(sorted_snap.bodies.size() == kMaxSmashableBodies,
        "bodies must cap at ABI v30 capacity (384)");
  Check(Near(sorted_snap.bodies[0].pos[0], 1.0f) && Near(sorted_snap.bodies[383].pos[0], 384.0f),
        "nearest-first sort must keep closest 384 pins (1m..384m) and drop farthest 16 (385m..400m)");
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
