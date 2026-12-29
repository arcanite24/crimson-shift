#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "native_renderer/forzatech_bridge/fm4_vfx_m5.h"

namespace {

using namespace crimson::native_renderer::forzatech_bridge;
using namespace crimson::native_renderer::forzatech_bridge::fm4_vfx;

struct FakeGuestMem {
  std::unordered_map<uint32_t, uint8_t> bytes;

  void WriteU8(uint32_t addr, uint8_t v) { bytes[addr] = v; }
  void WriteU16(uint32_t addr, uint16_t v) {
    bytes[addr + 0u] = uint8_t((v >> 8u) & 0xFFu);
    bytes[addr + 1u] = uint8_t(v & 0xFFu);
  }
  void WriteU32(uint32_t addr, uint32_t v) {
    bytes[addr + 0u] = uint8_t((v >> 24u) & 0xFFu);
    bytes[addr + 1u] = uint8_t((v >> 16u) & 0xFFu);
    bytes[addr + 2u] = uint8_t((v >> 8u) & 0xFFu);
    bytes[addr + 3u] = uint8_t(v & 0xFFu);
  }
  void WriteF32(uint32_t addr, float v) {
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    WriteU32(addr, bits);
  }
  void WriteMsvcString(uint32_t addr, const std::string& s) {
    for (size_t i = 0; i < s.size() && i < 15u; ++i) WriteU8(addr + uint32_t(i), uint8_t(s[i]));
    WriteU8(addr + uint32_t(std::min<size_t>(s.size(), 15u)), 0u);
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
    uint8_t b0 = 0u, b1 = 0u;
    if (!ReadU8(addr, b0) || !ReadU8(addr + 1u, b1)) return false;
    out = uint16_t((uint16_t(b0) << 8u) | uint16_t(b1));
    return true;
  }
  bool ReadU32(uint32_t addr, uint32_t& out) const {
    uint8_t b0 = 0u, b1 = 0u, b2 = 0u, b3 = 0u;
    if (!ReadU8(addr, b0) || !ReadU8(addr + 1u, b1) || !ReadU8(addr + 2u, b2) ||
        !ReadU8(addr + 3u, b3)) {
      return false;
    }
    out = (uint32_t(b0) << 24u) | (uint32_t(b1) << 16u) | (uint32_t(b2) << 8u) | uint32_t(b3);
    return true;
  }
  bool ReadF32(uint32_t addr, float& out) const {
    uint32_t bits = 0u;
    if (!ReadU32(addr, bits)) return false;
    std::memcpy(&out, &bits, sizeof(out));
    return true;
  }
};

#define CHECK(cond)                                                              \
  do {                                                                           \
    if (!(cond)) {                                                               \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
      return 1;                                                                  \
    }                                                                            \
  } while (0)

int TestSkidmarksRingExtractionAndWrap() {
  FakeGuestMem m;
  constexpr uint32_t kBase = 0x82DC6630u;
  constexpr uint32_t kVb = 0x40000000u;
  constexpr uint32_t kIb = 0x40100000u;
  m.WriteU32(kBase, kSkidMarksVtable);
  m.WriteU32(kBase + kSkidVbPtrOfs, kVb);
  m.WriteU32(kBase + kSkidIbPtrOfs, kIb);
  m.WriteU32(kBase + kSkidUsedQuadsOfs, 2u);
  // Ring wrap test: ib_read = 15996 (1 quad before end), ib_write = 4 (1 quad at start).
  m.WriteU32(kBase + kSkidIbReadOfs, 15996u);
  m.WriteU32(kBase + kSkidIbWriteOfs, 4u);

  for (uint32_t v = 0u; v < 8u; ++v) {
    const uint32_t vp = kVb + v * kSkidVbStride;
    m.WriteF32(vp + 0u, float(v) * 1.5f);
    m.WriteF32(vp + 4u, 0.05f);
    m.WriteF32(vp + 8u, 10.0f + float(v));
    m.WriteF32(vp + 12u, float(v & 1u));
    m.WriteF32(vp + 16u, float(v >> 1u));
    m.WriteU32(vp + 24u, 0xCC112233u);
  }
  for (uint32_t k = 0u; k < 4u; ++k) {
    m.WriteU16(kIb + (15996u + k) * 2u, uint16_t(k));
    m.WriteU16(kIb + k * 2u, uint16_t(4u + k));
  }

  auto rd32 = [&](uint32_t a, uint32_t& v) { return m.ReadU32(a, v); };
  auto rd16 = [&](uint32_t a, uint16_t& v) { return m.ReadU16(a, v); };
  auto rdf = [&](uint32_t a, float& v) { return m.ReadF32(a, v); };

  std::vector<ShiftSkidQuadState> quads;
  uint64_t hash = 0u;
  CHECK(ExtractFm4Skidmarks(kBase, rd32, rd16, rdf, false, quads, hash));
  CHECK(quads.size() == 2u);
  CHECK(hash != 0u);
  CHECK(std::fabs(quads[0].v[0].pos[0] - 0.0f) < 1e-4f);
  CHECK(std::fabs(quads[1].v[0].pos[0] - 6.0f) < 1e-4f);
  CHECK(quads[0].v[0].argb == 0xCC112233u);

  // Negative control: cleared ring (used_quads = 0) MUST return 0 quads cleanly.
  m.WriteU32(kBase + kSkidUsedQuadsOfs, 0u);
  CHECK(ExtractFm4Skidmarks(kBase, rd32, rd16, rdf, false, quads, hash));
  CHECK(quads.empty());
  CHECK(hash == 0u);
  return 0;
}

int TestParticleRbTreeAndFp16Ring() {
  FakeGuestMem m;
  constexpr uint32_t kPres = 0x41000000u;
  constexpr uint32_t kHead = 0x41001000u;
  constexpr uint32_t kNode = 0x41001100u;
  constexpr uint32_t kEm = 0x41002000u;
  constexpr uint32_t kRing = 0x41003000u;

  m.WriteU32(kPres, kParticlePresUnifiedVtable);
  m.WriteU32(kPres + kParticlePresSysOfs + kParticleSysTreeHeadOfs, kHead);
  m.WriteU32(kHead + kParticleNodeParentOfs, kNode);
  m.WriteU8(kHead + kParticleNodeIsNilU8Ofs, 1u);

  m.WriteU32(kNode + kParticleNodeLeftOfs, kHead);
  m.WriteU32(kNode + kParticleNodeRightOfs, kHead);
  m.WriteMsvcString(kNode + kParticleNodeNameStrOfs, "Backfire12");
  m.WriteU32(kNode + kParticleNodeEmitterPtrOfs, kEm);
  m.WriteU8(kNode + kParticleNodeIsNilU8Ofs, 0u);

  m.WriteU32(kEm + kEmitterRingDataPtrOfs, kRing);
  m.WriteU32(kEm + kEmitterRingHeadOfs, 0u);
  m.WriteU32(kEm + kEmitterRingCapOfs, 4u);
  m.WriteU32(kEm + kEmitterRingCountOfs, 2u);

  // Particle 0: alive, rem_life = 0.25s, total_life = 1.0s -> age = 0.75s
  m.WriteF32(kRing + 0u, 12.0f);
  m.WriteF32(kRing + 4u, 1.5f);
  m.WriteF32(kRing + 8u, -30.0f);
  m.WriteU16(kRing + kParticleSizeF16Ofs, FloatToHalf(0.5f));
  m.WriteU16(kRing + kParticleRotF16Ofs, FloatToHalf(1.25f));
  m.WriteU16(kRing + kParticleRemLifeF16Ofs, FloatToHalf(0.25f));
  m.WriteU16(kRing + kParticleTotalLifeF16Ofs, FloatToHalf(1.0f));
  m.WriteU16(kRing + kParticleVelF16Ofs + 0u, FloatToHalf(2.0f));
  m.WriteU16(kRing + kParticleVelF16Ofs + 2u, FloatToHalf(0.5f));
  m.WriteU16(kRing + kParticleVelF16Ofs + 4u, FloatToHalf(-4.0f));
  m.WriteU8(kRing + kParticleActiveU8Ofs, 1u);

  // Particle 1: expired (rem_life = 0.0) -> MUST be rejected!
  const uint32_t p1 = kRing + kParticleStride;
  m.WriteF32(p1 + 0u, 1.0f);
  m.WriteF32(p1 + 4u, 1.0f);
  m.WriteF32(p1 + 8u, 1.0f);
  m.WriteU16(p1 + kParticleSizeF16Ofs, FloatToHalf(0.5f));
  m.WriteU16(p1 + kParticleRotF16Ofs, FloatToHalf(0.0f));
  m.WriteU16(p1 + kParticleRemLifeF16Ofs, FloatToHalf(0.0f));
  m.WriteU16(p1 + kParticleTotalLifeF16Ofs, FloatToHalf(1.0f));
  m.WriteU16(p1 + kParticleVelF16Ofs + 0u, FloatToHalf(0.0f));
  m.WriteU16(p1 + kParticleVelF16Ofs + 2u, FloatToHalf(0.0f));
  m.WriteU16(p1 + kParticleVelF16Ofs + 4u, FloatToHalf(0.0f));
  m.WriteU8(p1 + kParticleActiveU8Ofs, 1u);

  auto rd32 = [&](uint32_t a, uint32_t& v) { return m.ReadU32(a, v); };
  auto rd16 = [&](uint32_t a, uint16_t& v) { return m.ReadU16(a, v); };
  auto rd8 = [&](uint32_t a, uint8_t& v) { return m.ReadU8(a, v); };
  auto rdf = [&](uint32_t a, float& v) { return m.ReadF32(a, v); };

  std::vector<ShiftParticleEmitterState> emitters;
  std::vector<ShiftParticleState> particles;
  uint64_t hash = 0u;
  CHECK(ExtractFm4Particles(kPres, rd32, rd16, rd8, rdf, false, emitters, particles, hash));
  CHECK(emitters.size() == 1u);
  CHECK(std::string(emitters[0].effect_name) == "Backfire");
  CHECK(particles.size() == 1u);
  CHECK(std::fabs(particles[0].pos[0] - 12.0f) < 1e-3f);
  CHECK(std::fabs(particles[0].age_sec - 0.75f) < 1e-2f);
  CHECK(std::fabs(particles[0].lifetime_sec - 1.0f) < 1e-2f);
  CHECK(std::fabs(particles[0].size_x - 0.5f) < 1e-2f);
  CHECK(hash != 0u);
  return 0;
}

int TestCrowdUnpackAndClassMapping() {
  FakeGuestMem m;
  constexpr uint32_t kPres = 0x42000000u;
  constexpr uint32_t kVis = 0x42001000u;
  constexpr uint32_t kCid = 0x42002000u;
  constexpr uint32_t kClusters = 0x42003000u;
  constexpr uint32_t kSpecs = 0x42004000u;
  constexpr uint32_t kGroups = 0x42005000u;

  m.WriteU32(kPres, kCrowdPresUnifiedVtable);
  m.WriteU32(kPres + kCrowdVisVecBeginOfs, kVis);
  m.WriteU32(kPres + kCrowdVisVecEndOfs, kVis + kCrowdVisRecordStride);
  m.WriteU32(kPres + kCrowdClusterIdTablePtrOfs, kCid);
  m.WriteU32(kPres + kCrowdClustersBeginOfs, kClusters);
  m.WriteU32(kPres + kCrowdClustersEndOfs, kClusters + 2u * kCrowdClusterStride);
  m.WriteU32(kPres + kCrowdSpecsPtrOfs, kSpecs);
  m.WriteU32(kPres + kCrowdGroupsPtrOfs, kGroups);

  // Visible record 0: spec_idx = 1, cid_slot = 0 -> cluster_idx = 1 (word = 1 << 2)
  m.WriteU32(kVis + 4u, 1u);
  m.WriteU16(kVis + 8u, 0u);
  m.WriteU32(kCid + 0u, 1u << 2u);

  // Cluster 1 origin = (100.0, 10.0, 200.0)
  const uint32_t cl1 = kClusters + kCrowdClusterStride;
  m.WriteF32(cl1 + kCrowdClusterOriginOfs + 0u, 100.0f);
  m.WriteF32(cl1 + kCrowdClusterOriginOfs + 4u, 10.0f);
  m.WriteF32(cl1 + kCrowdClusterOriginOfs + 8u, 200.0f);

  // Spectator 1: grp=2, model_var=3, lm=180, offset=(1.5, 0.5, -2.0), yaw=1.5
  const uint32_t sp1 = kSpecs + kCrowdSpecStride;
  m.WriteU32(sp1 + 0u, (2u << 24u) | (3u << 16u));
  m.WriteU8(sp1 + 2u, 180u);
  m.WriteU16(sp1 + 8u, FloatToHalf(1.5f));
  m.WriteU16(sp1 + 10u, FloatToHalf(0.5f));
  m.WriteU16(sp1 + 12u, FloatToHalf(-2.0f));
  m.WriteU16(sp1 + 14u, FloatToHalf(1.5f));

  // Group 2: crowd_class=5, base_model_slot=4
  m.WriteU8(kGroups + 2u * kCrowdGroupStride + 0u, 5u);
  m.WriteU8(kGroups + 2u * kCrowdGroupStride + 3u, 4u);

  auto rd32 = [&](uint32_t a, uint32_t& v) { return m.ReadU32(a, v); };
  auto rd16 = [&](uint32_t a, uint16_t& v) { return m.ReadU16(a, v); };
  auto rd8 = [&](uint32_t a, uint8_t& v) { return m.ReadU8(a, v); };
  auto rdf = [&](uint32_t a, float& v) { return m.ReadF32(a, v); };

  std::vector<ShiftCrowdSpectatorState> specs;
  uint64_t hash = 0u;
  CHECK(ExtractFm4Crowds(kPres, rd32, rd16, rd8, rdf, false, specs, hash));
  CHECK(specs.size() == 1u);
  CHECK(std::fabs(specs[0].pos[0] - 101.5f) < 1e-2f);
  CHECK(std::fabs(specs[0].pos[1] - 10.5f) < 1e-2f);
  CHECK(std::fabs(specs[0].pos[2] - (-198.0f)) < 1e-2f);
  CHECK(std::fabs(specs[0].yaw_rad - (1.57079632679f - 1.5f)) < 1e-2f);
  CHECK(specs[0].crowd_class == 5u);
  CHECK(specs[0].model_seed == 7u);
  CHECK(specs[0].lm_rgb[0] == 180u);
  CHECK(hash != 0u);
  return 0;
}

// Negative Control NC6: Lifecycle leak prevention across track/showroom transitions & dtors.
int TestNc6LifecycleClearNoStaleLeaks() {
  FakeGuestMem m;
  constexpr uint32_t kAnim = 0x43000000u;
  m.WriteU32(kAnim, kAnimPresUnifiedVtable);
  m.WriteU32(kAnim + kAnimPresCtrlResourcePtrOfs, 0x44000000u);
  m.WriteF32(kAnim + kAnimPresCtrlAnimTimeF32Ofs, 4.25f);
  m.WriteU8(kAnim + kAnimPresVisibleU8Ofs, 1u);
  const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 25.0f, 12.0f, -40.0f, 1};
  for (int i = 0; i < 16; ++i) m.WriteF32(kAnim + kAnimPresWorldMatOfs + uint32_t(i) * 4u, id[i]);

  Fm4VfxRegistry reg;
  reg.OnParticlePresActive(0x41000000u, 1u, 100u);
  reg.OnCrowdPresActive(0x42000000u, 1u, 100u);
  reg.OnAnimPresLoadOrTouch(kAnim, "tracks/alps/cable_car.pgeo", 1u, 100u);

  auto rd32 = [&](uint32_t a, uint32_t& v) { return m.ReadU32(a, v); };
  auto rd8 = [&](uint32_t a, uint8_t& v) { return m.ReadU8(a, v); };
  auto rdf = [&](uint32_t a, float& v) { return m.ReadF32(a, v); };

  std::vector<ShiftAnimatedObjectState> objs;
  CHECK(ExtractFm4AnimatedModels(reg, 1u, rd32, rd8, rdf, false, objs));
  CHECK(objs.size() == 1u);
  CHECK(std::string(objs[0].pgeo_name) == "cable_car");
  CHECK(std::fabs(objs[0].pos[0] - 25.0) < 1e-3);
  CHECK(std::fabs(objs[0].anim_time_s - 4.25f) < 1e-3f);

  // NC6-A: Track generation advances (race exit -> Homespace or next track) WITHOUT ResetForTrackChange:
  // Querying with gen=2 MUST return 0 stale entities!
  CHECK(reg.ActiveParticlePres(2u) == 0u);
  CHECK(reg.ActiveCrowdPres(2u) == 0u);
  CHECK(!ExtractFm4AnimatedModels(reg, 2u, rd32, rd8, rdf, false, objs));
  CHECK(objs.empty());

  // NC6-B: Explicit ResetForTrackChange clears all registries to 0 immediately.
  reg.ResetForTrackChange(2u);
  CHECK(reg.ActiveParticlePres(1u) == 0u);
  CHECK(reg.ActiveCrowdPres(1u) == 0u);
  CHECK(reg.LiveAnimCount() == 0u);

  // NC6-C: Virtual dtor unregisters individual animated model immediately.
  reg.OnAnimPresLoadOrTouch(kAnim, "flag_alps.pgeo", 2u, 200u);
  CHECK(reg.LiveAnimCount() == 1u);
  reg.OnAnimPresDestroy(kAnim);
  CHECK(reg.LiveAnimCount() == 0u);
  return 0;
}

}  // namespace

int main() {
  if (TestSkidmarksRingExtractionAndWrap() != 0) return 1;
  if (TestParticleRbTreeAndFp16Ring() != 0) return 1;
  if (TestCrowdUnpackAndClassMapping() != 0) return 1;
  if (TestNc6LifecycleClearNoStaleLeaks() != 0) return 1;
  std::printf("fm4_vfx_m5_tests: 4/4 PASS (including NC6 lifecycle leak negative control)\n");
  return 0;
}
