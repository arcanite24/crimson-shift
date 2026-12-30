#include "native_renderer/forzatech_bridge/fm4_cars_m4.h"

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

using namespace crimson::native_renderer::forzatech_bridge;
using namespace crimson::native_renderer::forzatech_bridge::fm4_cars;

void Check(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    std::exit(1);
  }
}

bool Near(double a, double b, double eps = 1e-3) { return std::fabs(a - b) <= eps; }

struct MockGuestMem {
  std::unordered_map<uint32_t, uint8_t> bytes;

  void WriteU8(uint32_t addr, uint8_t v) { bytes[addr] = v; }
  void WriteU32(uint32_t addr, uint32_t v) {
    bytes[addr + 0] = uint8_t((v >> 24) & 0xFFu);
    bytes[addr + 1] = uint8_t((v >> 16) & 0xFFu);
    bytes[addr + 2] = uint8_t((v >> 8) & 0xFFu);
    bytes[addr + 3] = uint8_t(v & 0xFFu);
  }
  void WriteF32(uint32_t addr, float f) {
    uint32_t bits = 0u;
    std::memcpy(&bits, &f, sizeof(bits));
    WriteU32(addr, bits);
  }
  void WriteString(uint32_t addr, const std::string& s, uint32_t heap_addr = 0u) {
    if (s.size() < 16u && heap_addr == 0u) {
      for (size_t i = 0; i < s.size(); ++i) WriteU8(addr + uint32_t(i), uint8_t(s[i]));
      WriteU8(addr + uint32_t(s.size()), 0u);
      WriteU32(addr + 16u, uint32_t(s.size()));
      WriteU32(addr + 20u, 15u);
    } else {
      WriteU32(addr + 0u, heap_addr);
      for (size_t i = 0; i < s.size(); ++i) WriteU8(heap_addr + uint32_t(i), uint8_t(s[i]));
      WriteU8(heap_addr + uint32_t(s.size()), 0u);
      WriteU32(addr + 16u, uint32_t(s.size()));
      WriteU32(addr + 20u, uint32_t(s.size() + 16u));
    }
  }

  bool ReadU8(uint32_t addr, uint8_t& out) const {
    auto it = bytes.find(addr);
    if (it == bytes.end()) return false;
    out = it->second;
    return true;
  }
  bool ReadU32(uint32_t addr, uint32_t& out) const {
    uint8_t b[4]{};
    for (uint32_t i = 0; i < 4u; ++i) {
      if (!ReadU8(addr + i, b[i])) return false;
    }
    out = (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | b[3];
    return true;
  }
  bool ReadF32(uint32_t addr, float& out) const {
    uint32_t bits = 0u;
    if (!ReadU32(addr, bits)) return false;
    std::memcpy(&out, &bits, sizeof(out));
    return true;
  }
};

void TestRaceSessionSingletonAndNegativeControl() {
  MockGuestMem mem;
  constexpr uint32_t kRaceMgr = 0x40010000u;
  constexpr uint32_t kGameMode = 0x40020000u;
  constexpr uint32_t kSession = 0x40030000u;

  mem.WriteU32(kRaceManagerSingletonAddr, kRaceMgr);
  mem.WriteU32(kRaceMgr + 4u, kGameMode);
  mem.WriteU32(kGameMode + 4u, kSession);
  mem.WriteU32(kSession + 0u, kRaceSessionVtable);

  auto rd32 = [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); };
  Check(ResolveFm4RaceSession(rd32) == kSession, "valid CRaceSession chain must resolve");

  // Negative control: wrong vtable must fail loudly (return 0).
  mem.WriteU32(kSession + 0u, 0xDEADBEEFu);
  Check(ResolveFm4RaceSession(rd32) == 0u, "corrupt CRaceSession vtable must be rejected");
}

void Test12CarGridExtractionAndWheelStride1056() {
  MockGuestMem mem;
  constexpr uint32_t kSession = 0x41000000u;
  constexpr uint32_t kCarsVec = 0x41010000u;
  constexpr uint32_t kCarCount = 12u;

  mem.WriteU32(kSession + 0u, kRaceSessionVtable);
  mem.WriteU32(kSession + kRaceSessionCarsVecBegin, kCarsVec);
  mem.WriteU32(kSession + kRaceSessionCarsVecEnd, kCarsVec + kCarCount * 4u);

  for (uint32_t i = 0u; i < kCarCount; ++i) {
    const uint32_t car = 0x42000000u + i * 0x10000u;
    const uint32_t body = 0x43000000u + i * 0x10000u;
    const uint32_t dyn = body + kPhysBodyDeltaFromDyn;
    const uint32_t pres = 0x44000000u + i * 0x10000u;
    const uint32_t model = 0x45000000u + i * 0x10000u;

    mem.WriteU32(kCarsVec + i * 4u, car);
    mem.WriteU32(car + kCarDynamicsPtrOfs, dyn);
    mem.WriteU32(car + kCarPresentationPtrOfs, pres);
    mem.WriteU32(car + kCarRaceSlotI32Ofs, i);
    mem.WriteString(car + kCarMediaNameStrOfs, (i == 0u) ? "FER_458_09" : "POR_911GT3_10");

    // CG + local_origin_offset (-0.5m Y) -> chassis origin at y = 1.0 - 0.5 = 0.5
    const float px = 10.0f + float(i) * 8.0f;
    mem.WriteF32(body + kPhysBodyPosCgOfs + 0u, px);
    mem.WriteF32(body + kPhysBodyPosCgOfs + 4u, 1.0f);
    mem.WriteF32(body + kPhysBodyPosCgOfs + 8u, 20.0f);
    mem.WriteF32(body + kPhysBodyLocalOriginOfs + 0u, 0.0f);
    mem.WriteF32(body + kPhysBodyLocalOriginOfs + 4u, -0.5f);
    mem.WriteF32(body + kPhysBodyLocalOriginOfs + 8u, 0.0f);
    // Identity basis
    mem.WriteF32(body + kPhysBodyBasisRxOfs + 0u, 1.0f);
    mem.WriteF32(body + kPhysBodyBasisRxOfs + 4u, 0.0f);
    mem.WriteF32(body + kPhysBodyBasisRxOfs + 8u, 0.0f);
    mem.WriteF32(body + kPhysBodyBasisRyOfs + 0u, 0.0f);
    mem.WriteF32(body + kPhysBodyBasisRyOfs + 4u, 1.0f);
    mem.WriteF32(body + kPhysBodyBasisRyOfs + 8u, 0.0f);
    mem.WriteF32(body + kPhysBodyBasisRzOfs + 0u, 0.0f);
    mem.WriteF32(body + kPhysBodyBasisRzOfs + 4u, 0.0f);
    mem.WriteF32(body + kPhysBodyBasisRzOfs + 8u, 1.0f);

    mem.WriteF32(dyn + kDynEngineOmegaOfs, 400.0f);
    mem.WriteF32(dyn + kDynRedlineRadsOfs, 800.0f);
    mem.WriteU8(dyn + kDynGearU8Ofs, 3u);
    mem.WriteF32(dyn + kDynSpeedMpsOfs, 42.5f);

    // 4 wheels at FM4 1056 B stride (FL, FR, RL, RR)
    const float wx_off[4] = {-0.85f, 0.85f, -0.88f, 0.88f};
    const float wz_off[4] = {1.35f, 1.35f, -1.35f, -1.35f};
    for (uint32_t w = 0u; w < 4u; ++w) {
      const uint32_t wa = dyn + kDynWheelsBaseOfs + w * kDynWheelStride;
      mem.WriteF32(wa + kWheelSpinRadOfs, 1.25f + float(w));
      mem.WriteF32(wa + kWheelSteerRadOfs, (w < 2u) ? 0.18f : 0.0f);
      mem.WriteF32(wa + kWheelRadiusF32Ofs, 0.34f);
      mem.WriteU8(wa + kWheelContactU8Ofs, 1u);
      mem.WriteF32(wa + kWheelHubWorldPosOfs + 0u, px + wx_off[w]);
      mem.WriteF32(wa + kWheelHubWorldPosOfs + 4u, 0.5f + 0.34f);
      mem.WriteF32(wa + kWheelHubWorldPosOfs + 8u, 20.0f + wz_off[w]);
    }

    // Presentation paint & lights
    mem.WriteU32(pres + 0u, kCarPresUnifiedVtable);
    mem.WriteU8(pres + kCarPresMaterialsOfs + kCarMaterialHasColor1Ofs, 1u);
    mem.WriteF32(pres + kCarPresMaterialsOfs + kCarMaterialColor1Ofs + 0u, 0.85f);
    mem.WriteF32(pres + kCarPresMaterialsOfs + kCarMaterialColor1Ofs + 4u, 0.05f);
    mem.WriteF32(pres + kCarPresMaterialsOfs + kCarMaterialColor1Ofs + 8u, 0.08f);
    mem.WriteU32(pres + kCarPresModelPtrOfs, model);
    mem.WriteF32(model + kCarModelBrakeLightF32Ofs, 1.0f);
    mem.WriteF32(model + kCarModelRevLightF32Ofs, 0.0f);
  }

  auto rd32 = [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); };
  auto rd8 = [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); };
  auto rdf = [&](uint32_t a, float& v) { return mem.ReadF32(a, v); };

  std::vector<Fm4ExtractedCar> cars;
  CoherentSimPoseSnapshot snap{};
  Check(ExtractFm4RaceCars(kSession, rd32, rd8, rdf, false, cars, &snap),
        "12-car race grid extraction must succeed");
  Check(cars.size() == 12u && snap.car_count == 12u, "must extract all 12 cars");
  Check(std::string(cars[0].state.media_name) == "FER_458_09", "player car media_name");
  Check(std::string(cars[11].state.media_name) == "POR_911GT3_10", "AI slot 11 media_name");
  Check(Near(cars[0].state.position[0], 10.0) && Near(cars[0].state.position[1], 0.5),
        "chassis origin must apply local_origin_offset (-0.5m)");
  Check(cars[0].state.has_wheel_suspension == 1u &&
            Near(cars[0].state.wheels[3].local_centre[0], 0.88) &&
            Near(cars[0].state.wheels[3].local_centre[2], -1.35),
        "RR wheel at 1056 B stride (+208 hub_world_pos) must project accurately");
  Check(cars[0].state.has_paint_override == 1u && Near(cars[0].state.paint_rgb[0], 0.85),
        "primary paint RGB from pres+2576");
  Check(cars[0].state.dynamic_lights_amount[0] > 0.9f, "brake light from car_model+15508");

  // Negative control: NaN chassis position must skip corrupt car loudly without crashing.
  mem.WriteF32(0x43000000u + kPhysBodyPosCgOfs, std::numeric_limits<float>::quiet_NaN());
  std::vector<Fm4ExtractedCar> cars_nc;
  Check(ExtractFm4RaceCars(kSession, rd32, rd8, rdf, false, cars_nc, nullptr),
        "remaining valid cars must still extract");
  Check(cars_nc.size() == 11u, "car with NaN chassis CG must be rejected");
}

void TestFm4TextureHandleOffsetC0AndUntile() {
  MockGuestMem mem;
  constexpr uint32_t kHandle = 0x50000000u;
  constexpr uint32_t kTexRes = 0x50010000u;
  constexpr uint32_t kCTex = 0x50020000u;
  constexpr uint32_t kD3D = 0x50030000u;

  mem.WriteU32(kHandle + kTexHandleResourcePtrOfs, kTexRes);
  // CRITICAL FM4 shift: CTexture* at CTextureResource + 192 (0xC0)
  mem.WriteU32(kTexRes + kTexResourceCTexPtrOfs, kCTex);
  mem.WriteU32(kCTex + kCTexD3D9PtrOfs, kD3D);

  // Untiled 512x288 A8R8G8B8 (fmt=0x06), phys=0x0C000000
  const uint32_t f0 = (512u / 32u) << 22u;
  const uint32_t f1 = 0x0C000000u | 0x06u;
  const uint32_t f2 = (512u - 1u) | ((288u - 1u) << 13u);
  mem.WriteU32(kD3D + kD3D9TexFetch0Ofs, f0);
  mem.WriteU32(kD3D + kD3D9TexFetch1Ofs, f1);
  mem.WriteU32(kD3D + kD3D9TexFetch2Ofs, f2);

  auto rd32 = [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); };
  XenosTextureDesc desc{};
  Check(ParseFm4TextureHandle(kHandle, rd32, desc), "FM4 CTextureResource+0xC0 handle must parse");
  Check(desc.width == 512u && desc.height == 288u && desc.data_format == 0x06u && !desc.tiled,
        "512x288 digital gauge A8R8G8B8 metadata");

  // Untile linear BE A8R8G8B8 -> RGBA8
  std::vector<uint8_t> raw(512u * 288u * 4u, 0u);
  raw[0] = 0xFFu; raw[1] = 0xAAu; raw[2] = 0x55u; raw[3] = 0x11u;
  std::vector<uint8_t> out;
  uint32_t out_fmt = 99u;
  Check(UntileXenosTextureBlocks(raw.data(), raw.size(), desc, out, out_fmt),
        "A8R8G8B8 untile must succeed");
  Check(out_fmt == SHIFT_LIVERY_FMT_RGBA8 && out[0] == 0xAAu && out[1] == 0x55u &&
            out[2] == 0x11u && out[3] == 0xFFu,
        "BE ARGB8 must swizzle cleanly to Vulkan RGBA8");

  // Negative control: invalid format 0x3F must be rejected.
  mem.WriteU32(kD3D + kD3D9TexFetch1Ofs, 0x0C000000u | 0x3Fu);
  XenosTextureDesc bad{};
  Check(!ParseFm4TextureHandle(kHandle, rd32, bad), "unsupported Xenos format must fail loudly");
}

void TestAutovistaSlodBonesAndShowroomExtraction() {
  MockGuestMem mem;
  constexpr uint32_t kPres = 0x60000000u;
  constexpr uint32_t kPathHeap = 0x60010000u;

  mem.WriteU32(kPres + 0u, kCarPresShowroomVtable);
  mem.WriteU32(kPres + kCarPresModelPtrOfs, 0x60050000u);
  mem.WriteU8(kPres + kCarPresLoadPendingU8Ofs, 0u);
  mem.WriteU8(kPres + kCarPresIsSlodU8Ofs, 1u);
  mem.WriteString(kPres + kCarPresCarbinPathStrOfs,
                  "game:\\media\\cars\\fer_458_09\\fer_458_09_SLOD.carbin", kPathHeap);
  // sub_822E4DC8 premultiplies by pres+4496 = diag(1, 1, -1, 1), so row 2 is -Z (det = -1).
  const float world_m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 0, 0.25f, 0, 1};
  for (int i = 0; i < 16; ++i) mem.WriteF32(kPres + kCarPresWorldMatOfs + uint32_t(i) * 4u, world_m[i]);

  Fm4PresentationCarRegistry reg;
  reg.OnLoadOrTouch(kPres, "fer_458_09", true, 100u);
  // Articulate door bone #3 with +0.45m translation
  const float door_m[16] = {0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0.45f, 0.1f, -0.2f, 1};
  reg.OnSetPartTransform(kPres, 3u, door_m, 101u);

  auto rd32 = [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); };
  auto rd8 = [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); };
  auto rdf = [&](uint32_t a, float& v) { return mem.ReadF32(a, v); };

  std::vector<Fm4ExtractedCar> cars;
  std::vector<ShiftAnimBone32> bones;
  ExtractFm4ShowroomCars(reg, rd32, rd8, rdf, false, false, cars, bones);
  Check(cars.size() == 1u, "must extract active Autovista SLOD car");
  Check(std::string(cars[0].state.media_name) == "fer_458_09", "SLOD suffix stripped cleanly");
  Check(cars[0].state.prefer_slod == 1u, "prefer_slod must be set");
  Check(std::fabs(cars[0].state.orientation_quat[3]) > 0.999f,
        "pres+4496 diag(1,1,-1,1) Z-reflection must undo to identity quat (not 180 deg Y flip)");
  Check(cars[0].state.bone_offset == 0u && cars[0].state.bone_count == 4u && bones.size() == 4u,
        "Autovista articulated bones must attach");
  Check(Near(bones[3].trans[0], 0.45) && Near(bones[3].trans[2], -0.2),
        "door bone #3 translation must match guest SetPartTransform");
}

void TestSliceR2PresLatchedChassisAndCockpitVtable() {
  // 1. Guest-authoritative cockpit camera vtables (CCamCockpit 0x820581AC + CCamDriver 0x82004D0C)
  //    and exterior camera negative controls
  Check(IsFm4CockpitCameraVtable(kCamCockpitVtable), "CCamCockpit 0x820581AC must report cockpit");
  Check(IsFm4CockpitCameraVtable(kCamDriverVtable), "CCamDriver 0x82004D0C must report cockpit");
  Check(!IsFm4CockpitCameraVtable(kCamFollowVtable), "NC: CCamFollow 0x82057F4C must NOT be cockpit");
  Check(!IsFm4CockpitCameraVtable(kCamFollowLowVtable), "NC: CCamFollowLow must NOT be cockpit");
  Check(!IsFm4CockpitCameraVtable(kCamBumperHighVtable), "NC: CCamBumperHigh must NOT be cockpit");
  Check(!IsFm4CockpitCameraVtable(kCamHoodVtable), "NC: CCamHood must NOT be cockpit");
  Check(!IsFm4CockpitCameraVtable(kCamAnimPlayerVtable), "NC: CCamAnimPlayer must NOT be cockpit");

  // 2. Presentation-latched CCarPresentation_Unified + 912 overrides live 360 Hz CPhysicsBody
  MockGuestMem mem;
  constexpr uint32_t kSession = 0x71000000u;
  constexpr uint32_t kVec = 0x71010000u;
  constexpr uint32_t kCar = 0x72000000u;
  constexpr uint32_t kBody = 0x73000000u;
  constexpr uint32_t kDyn = kBody + kPhysBodyDeltaFromDyn;
  constexpr uint32_t kPres = 0x74000000u;

  mem.WriteU32(kSession + kRaceSessionCarsVecBegin, kVec);
  mem.WriteU32(kSession + kRaceSessionCarsVecEnd, kVec + 4u);
  mem.WriteU32(kVec, kCar);
  mem.WriteU32(kCar + kCarDynamicsPtrOfs, kDyn);
  mem.WriteU32(kCar + kCarPresentationPtrOfs, kPres);
  mem.WriteU32(kCar + kCarRaceSlotI32Ofs, 0u);
  mem.WriteString(kCar + kCarMediaNameStrOfs, "FER_F142_10");
  mem.WriteU32(kPres, kCarPresUnifiedVtable);

  // Live 360 Hz physics CG is at (10.0, 0.5, 20.0)
  mem.WriteF32(kBody + kPhysBodyPosCgOfs + 0u, 10.0f);
  mem.WriteF32(kBody + kPhysBodyPosCgOfs + 4u, 0.5f);
  mem.WriteF32(kBody + kPhysBodyPosCgOfs + 8u, 20.0f);
  for (int k = 0; k < 3; ++k) {
    mem.WriteF32(kBody + kPhysBodyBasisRxOfs + uint32_t(k) * 4u, k == 0 ? 1.0f : 0.0f);
    mem.WriteF32(kBody + kPhysBodyBasisRyOfs + uint32_t(k) * 4u, k == 1 ? 1.0f : 0.0f);
    mem.WriteF32(kBody + kPhysBodyBasisRzOfs + uint32_t(k) * 4u, k == 2 ? 1.0f : 0.0f);
  }

  // 60 Hz presentation-latched chassis at pres + 912 is at (10.35, 0.52, 20.40) with det=-1 Z-flip
  const float pres_m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 10.35f, 0.52f, 20.40f, 1};
  for (int i = 0; i < 16; ++i) mem.WriteF32(kPres + kCarPresWorldMatOfs + uint32_t(i) * 4u, pres_m[i]);

  auto rd32 = [&](uint32_t a, uint32_t& v) { return mem.ReadU32(a, v); };
  auto rd8 = [&](uint32_t a, uint8_t& v) { return mem.ReadU8(a, v); };
  auto rdf = [&](uint32_t a, float& v) { return mem.ReadF32(a, v); };

  std::vector<Fm4ExtractedCar> cars;
  Check(ExtractFm4RaceCars(kSession, rd32, rd8, rdf, false, cars, nullptr),
        "race car with pres+912 must extract");
  Check(cars.size() == 1u, "expected 1 race car");
  Check(Near(cars[0].state.position[0], 10.35) && Near(cars[0].state.position[1], 0.52) &&
            Near(cars[0].state.position[2], 20.40),
        "must prefer 60 Hz presentation-latched pres+912 position over live 360 Hz CPhysicsBody");
  Check(std::fabs(cars[0].state.orientation_quat[3]) > 0.999f,
        "pres+912 Z-reflection must undo cleanly to identity quaternion");

  // Atomically latched render-thread sub_823779A8 matrix keyed by unwrapped CCarPresentation_Unified*
  // through CCarPresentation_Deferred vtable 0x820074C4 (verified TU4 race wrapper!)
  constexpr uint32_t kDeferred = 0x74100000u;
  mem.WriteU32(kDeferred + 0u, kCarPresDeferredVtable2);
  mem.WriteU32(kDeferred + 4u, kPres);
  mem.WriteU32(kCar + kCarPresentationPtrOfs, kDeferred);
  Check(UnwrapCarPresentation(kDeferred, rd32) == kPres,
        "CCarPresentation_Deferred vtable 0x820074C4 must unwrap to CCarPresentation_Unified*");
  std::unordered_map<uint32_t, std::array<float, 16>> latched;
  latched[kPres] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 10.12f, 0.51f, 20.15f, 1};
  std::vector<Fm4ExtractedCar> cars_latched;
  Check(ExtractFm4RaceCars(kSession, rd32, rd8, rdf, false, cars_latched, nullptr, &latched),
        "race car with atomically latched camera-tick matrix must extract");
  Check(Near(cars_latched[0].state.position[0], 10.12) &&
            Near(cars_latched[0].state.position[2], 20.15),
        "atomically latched camera-tick matrix must take top priority");
  mem.WriteU32(kCar + kCarPresentationPtrOfs, kPres);

  // Negative control: uninitialized zero matrix at pres+912 must fall back cleanly to CPhysicsBody
  for (int i = 0; i < 16; ++i) mem.WriteF32(kPres + kCarPresWorldMatOfs + uint32_t(i) * 4u, 0.0f);
  std::vector<Fm4ExtractedCar> cars_fb;
  Check(ExtractFm4RaceCars(kSession, rd32, rd8, rdf, false, cars_fb, nullptr),
        "uninitialized pres+912 must fall back cleanly");
  Check(Near(cars_fb[0].state.position[0], 10.0) && Near(cars_fb[0].state.position[2], 20.0),
        "NC: zero pres+912 must fall back to CPhysicsBody (never teleport car to 0,0,0)");
}

}  // namespace

int main() {
  TestRaceSessionSingletonAndNegativeControl();
  Test12CarGridExtractionAndWheelStride1056();
  TestFm4TextureHandleOffsetC0AndUntile();
  TestAutovistaSlodBonesAndShowroomExtraction();
  TestSliceR2PresLatchedChassisAndCockpitVtable();
  std::printf("fm4_car_m4_tests: PASS (5/5)\n");
  return 0;
}
