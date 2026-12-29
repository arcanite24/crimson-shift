#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "native_renderer/forzatech_bridge/bridge_view_policy.h"
#include "native_renderer/forzatech_bridge/fm4_hud_m6.h"

namespace {

using namespace crimson::native_renderer::forzatech_bridge;
using namespace crimson::native_renderer::forzatech_bridge::fm4_hud;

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
  void WriteF64(uint32_t addr, double v) {
    uint64_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    WriteU32(addr, uint32_t(bits >> 32u));
    WriteU32(addr + 4u, uint32_t(bits & 0xFFFFFFFFu));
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

int TestCircuitScoringDynamicLapsAndCountdown() {
  FakeGuestMem m;
  constexpr uint32_t kCar0 = 0x40001000u;
  constexpr uint32_t kDyn0 = 0x40010000u;
  constexpr uint32_t kProg0 = 0x40020000u;
  constexpr uint32_t kCfg = 0x40030000u;
  constexpr uint32_t kSmgr = 0x40040000u;
  constexpr uint32_t kMvec = 0x40041000u;
  constexpr uint32_t kM0 = 0x40042000u;
  constexpr uint32_t kM1 = 0x40042200u;
  constexpr uint32_t kC321 = 0x40050000u;

  m.WriteU32(kCar0 + fm4_cars::kCarDynamicsPtrOfs, kDyn0);
  m.WriteU32(kCar0 + kCarTrackProgressPtrOfs, kProg0);
  m.WriteF32(kDyn0 + fm4_cars::kDynEngineOmegaOfs, 628.3185f);  // ~6000 RPM
  m.WriteF32(kDyn0 + fm4_cars::kDynRedlineRadsOfs, 785.398f);   // ~7500 RPM
  m.WriteF32(kDyn0 + fm4_cars::kDynMaxRadsOfs, 942.478f);       // ~9000 RPM
  m.WriteF64(kProg0 + kTrackProgressContLapF64Ofs, 1.42);       // 42% into lap 2

  // Dynamic total_laps = 5 from CGameConfig (+444+580) — zero hardcoding!
  m.WriteU32(kGameConfigSingletonAddr, kCfg);
  m.WriteU32(kCfg + kGameConfigRulesOfs + kRulesTotalLapsU32Ofs, 5u);
  m.WriteU8(kCfg + kGameConfigRulesOfs + kRulesEventSubtypeU8Ofs, 0u);
  m.WriteU8(kCfg + kGameConfigRulesOfs + kRulesGameModeU8Ofs, 0u);

  m.WriteU32(kScoringManagerSingletonAddr, kSmgr);
  m.WriteU8(kSmgr + kScoringTypeU8Ofs, 1u);  // Rivals / best-lap compare
  m.WriteU32(kSmgr + kScoringMetricsBeginOfs, kMvec);
  m.WriteU32(kSmgr + kScoringMetricsEndOfs, kMvec + 8u);
  m.WriteU32(kMvec + 0u, kM0);
  m.WriteU32(kMvec + 4u, kM1);

  m.WriteU32(kM0 + kMetricCarPtrOfs, kCar0);
  m.WriteF64(kM0 + kMetricRaceTimeF64Ofs, 125.5);
  m.WriteF64(kM0 + kMetricLapStartTimeF64Ofs, 80.25);
  m.WriteF64(kM0 + kMetricLastLapTimeF64Ofs, 80.25);
  m.WriteF64(kM0 + kMetricBestLapTimeF64Ofs, 79.50);
  m.WriteU8(kM0 + kMetricCurrLapCleanU8Ofs, 0u);  // Dirty lap
  m.WriteU32(kM0 + kMetricCompletedLapsU32Ofs, 1u);
  m.WriteU16(kM0 + kMetricPlaceU16Ofs, 3u);

  // Rival metric with best lap 78.25s -> rival_gap_s = +1.25s
  m.WriteU32(kM1 + kMetricCarPtrOfs, 0x40009000u);
  m.WriteF64(kM1 + kMetricBestLapTimeF64Ofs, 78.25);

  // 3-2-1 countdown: 3.0s duration, 1.3s elapsed -> 1.7s remaining -> digit 2!
  m.WriteU32(kC321SingletonAddr, kC321);
  m.WriteU32(kC321, kC321Vtable);
  m.WriteF32(kC321 + kC321DurationF32Ofs, 3.0f);
  m.WriteF64(kC321 + kC321ElapsedF64Ofs, 1.3);
  m.WriteU8(kC321 + kC321FrozenU8Ofs, 0u);

  std::vector<fm4_cars::Fm4ExtractedCar> cars(2);
  cars[0].car_addr = kCar0;
  cars[0].state.is_player = 1u;
  cars[0].state.speed_mps = 40.0f;
  cars[0].state.gear = 4;
  cars[0].state.orientation_quat[3] = 1.0f;
  cars[1].car_addr = 0x40009000u;
  cars[1].state.position[0] = 50.0;
  cars[1].state.position[2] = 120.0;
  cars[1].state.orientation_quat[3] = 1.0f;

  Fm4HudExtractContext ctx{};
  ctx.race_session_addr = 0x40400000u;
  ctx.hud_enabled = true;
  ctx.extracted_cars = &cars;

  auto rd32 = [&](uint32_t a, uint32_t& v) { return m.ReadU32(a, v); };
  auto rd16 = [&](uint32_t a, uint16_t& v) { return m.ReadU16(a, v); };
  auto rd8 = [&](uint32_t a, uint8_t& v) { return m.ReadU8(a, v); };
  auto rdf = [&](uint32_t a, float& v) { return m.ReadF32(a, v); };

  ShiftDrivingHudState hud{};
  ShiftCircuitHudExt ext{};
  std::vector<ShiftMinimapBlip> blips;
  CHECK(ExtractFm4HudState(ctx, rd32, rd16, rd8, rdf, hud, ext, blips));
  CHECK(hud.enabled == 1u);
  CHECK(hud.lap == 2);
  CHECK(hud.total_laps == 5);
  CHECK(hud.place == 3);
  CHECK(std::fabs(hud.rpm - 6000.0f) < 5.0f);
  CHECK(std::fabs(hud.current_lap_s - 45.25) < 1e-3);
  CHECK(std::fabs(hud.progress_01 - 0.42f) < 1e-3f);
  CHECK(hud.countdown_digit == 2u);
  CHECK(hud.blip_count == 1u);
  CHECK(ext.clean_lap == 0u);
  CHECK(ext.challenge_mode == 1u);
  CHECK(std::fabs(ext.rival_gap_s - 1.25f) < 1e-3f);
  return 0;
}

int TestTopGearBowlingAndAutocrossModes() {
  FakeGuestMem m;
  constexpr uint32_t kCfg = 0x40030000u;
  constexpr uint32_t kSmgr = 0x40031000u;
  constexpr uint32_t kVec = 0x40031400u;
  constexpr uint32_t kMetric = 0x40031800u;
  constexpr uint32_t kSess = 0x40400000u;
  m.WriteU32(kGameConfigSingletonAddr, kCfg);
  m.WriteU32(kCfg + kGameConfigRulesOfs + kRulesTotalLapsU32Ofs, 1u);
  m.WriteU8(kCfg + kGameConfigRulesOfs + kRulesGameModeU8Ofs, 6u);  // Top Gear Bowling
  m.WriteU32(kScoringManagerSingletonAddr, kSmgr);
  m.WriteU32(kSmgr + kScoringMetricsBeginOfs, kVec);
  m.WriteU32(kSmgr + kScoringMetricsEndOfs, kVec + 4u);
  m.WriteU32(kVec, kMetric);
  m.WriteF64(kMetric + kMetricRaceTimeF64Ofs, 14400.0);  // Points score in Bowling, not 240 min!
  m.WriteF64(kSess + fm4_cars::kRaceSessionRaceTimeF64Ofs, 31.25);

  std::vector<fm4_cars::Fm4ExtractedCar> cars(1);
  cars[0].state.is_player = 1u;
  cars[0].state.orientation_quat[3] = 1.0f;

  Fm4HudExtractContext ctx{};
  ctx.race_session_addr = kSess;
  ctx.hud_enabled = true;
  ctx.total_coll_objs = 1811u;
  ctx.disturbed_coll_objs = 24u;
  ctx.extracted_cars = &cars;

  auto rd32 = [&](uint32_t a, uint32_t& v) { return m.ReadU32(a, v); };
  auto rd16 = [&](uint32_t a, uint16_t& v) { return m.ReadU16(a, v); };
  auto rd8 = [&](uint32_t a, uint8_t& v) { return m.ReadU8(a, v); };
  auto rdf = [&](uint32_t a, float& v) { return m.ReadF32(a, v); };

  ShiftDrivingHudState hud{};
  ShiftCircuitHudExt ext{};
  std::vector<ShiftMinimapBlip> blips;
  CHECK(ExtractFm4HudState(ctx, rd32, rd16, rd8, rdf, hud, ext, blips));
  CHECK(ext.challenge_mode == 2u);
  CHECK(ext.pins_knocked == 24u);
  CHECK(ext.pins_total == 0u);  // Never leak 1811 track props as pin count!
  CHECK(ext.challenge_score == 14400u);
  CHECK(std::fabs(hud.race_time_s - 31.25) < 1e-3);

  // Switch to Autocross (rules + 576 == 5, + 588 == 7).
  m.WriteU8(kCfg + kGameConfigRulesOfs + kRulesGameModeU8Ofs, 7u);
  m.WriteU8(kCfg + kGameConfigRulesOfs + kRulesEventSubtypeU8Ofs, 5u);
  CHECK(ExtractFm4HudState(ctx, rd32, rd16, rd8, rdf, hud, ext, blips));
  CHECK(ext.challenge_mode == 3u);
  return 0;
}

int TestStage4PolicyAndNegativeControls() {
  // UI4 screen classifier checks.
  const auto s_hud = ClassifyFm4Ui4Screen("L0:947_HUD");
  CHECK(s_hud.hud_947_active && !s_hud.pause_menu_active && !s_hud.menu_or_livery_active);
  const auto s_pause = ClassifyFm4Ui4Screen("L0:947_HUD | L1:925_PAUSE_MENU");
  CHECK(s_pause.pause_menu_active && s_pause.menu_or_livery_active);

  // ComputeSkipHudComposite + ResolveHudOnlyDiffMode checks.
  CHECK(ComputeSkipHudComposite(0u, false, true, false));
  CHECK(!ComputeSkipHudComposite(5u, false, true, false));
  CHECK(ComputeSkipHudComposite(0u, true, false, false));
  CHECK(ResolveHudOnlyDiffMode(4u, false) == 1u);
  CHECK(ResolveHudOnlyDiffMode(0u, true) == 2u);
  CHECK(ResolveHudOnlyDiffMode(5u, false) == 0u);

  // Dynamic Readback Exemption checks.
  CHECK(ShouldEnableReadbackExemptions(true, false, false, 100u));
  CHECK(ShouldEnableReadbackExemptions(false, true, false, 100u));
  CHECK(ShouldEnableReadbackExemptions(false, false, true, 100u));
  CHECK(ShouldEnableReadbackExemptions(false, false, false, 20u));
  CHECK(!ShouldEnableReadbackExemptions(false, false, false, 120u));

  // Negative control: showroom MUST suppress HUD completely.
  FakeGuestMem m;
  std::vector<fm4_cars::Fm4ExtractedCar> cars(1);
  cars[0].state.is_player = 1u;
  Fm4HudExtractContext ctx{};
  ctx.hud_enabled = true;
  ctx.is_showroom = true;
  ctx.extracted_cars = &cars;
  auto rd32 = [&](uint32_t a, uint32_t& v) { return m.ReadU32(a, v); };
  auto rd16 = [&](uint32_t a, uint16_t& v) { return m.ReadU16(a, v); };
  auto rd8 = [&](uint32_t a, uint8_t& v) { return m.ReadU8(a, v); };
  auto rdf = [&](uint32_t a, float& v) { return m.ReadF32(a, v); };
  ShiftDrivingHudState hud{};
  ShiftCircuitHudExt ext{};
  std::vector<ShiftMinimapBlip> blips;
  CHECK(!ExtractFm4HudState(ctx, rd32, rd16, rd8, rdf, hud, ext, blips));
  CHECK(hud.enabled == 0u);
  return 0;
}

}  // namespace

int main() {
  if (TestCircuitScoringDynamicLapsAndCountdown() != 0) return 1;
  if (TestTopGearBowlingAndAutocrossModes() != 0) return 1;
  if (TestStage4PolicyAndNegativeControls() != 0) return 1;
  std::printf("fm4_hud_m6_tests: 3/3 PASS (including Stage 4 readback + showroom negative control)\n");
  return 0;
}
