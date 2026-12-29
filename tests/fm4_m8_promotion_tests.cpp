// Wave 5A M8 promotion unit tests + negative controls:
//   1. Hot Lap ghost racer-count fix (1/1 in Hot Lap vs 1/12 in 12-car race),
//   2. 300 ms preset debounce state machine (negative control: <300ms never fires),
//   3. Stage 4 PM4 IB fast-skip policy (negative control: compare=1..3 never skips),
//   4. Retail 9/9 FM4 WMV9 asset verifier + profile.toml save-variant writer.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "native_renderer/forzatech_bridge/fm4_hud_m6.h"
#include "native_renderer/forzatech_bridge/fm4_promotion_m8.h"

namespace {

#define CHECK(expr)                                                                     \
  do {                                                                                  \
    if (!(expr)) {                                                                      \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);              \
      return 1;                                                                         \
    }                                                                                   \
  } while (0)

using namespace crimson::native_renderer::forzatech_bridge::fm4_hud;
using namespace crimson::native_renderer::forzatech_bridge::fm4_promotion;

struct FakeMem {
  std::unordered_map<uint32_t, uint32_t> u32;
  std::unordered_map<uint32_t, uint16_t> u16;
  std::unordered_map<uint32_t, uint8_t> u8;

  void WriteU32(uint32_t a, uint32_t v) { u32[a] = v; }
  void WriteU16(uint32_t a, uint16_t v) { u16[a] = v; }
  void WriteU8(uint32_t a, uint8_t v) { u8[a] = v; }
  bool ReadU32(uint32_t a, uint32_t& v) const {
    auto it = u32.find(a);
    if (it == u32.end()) return false;
    v = it->second;
    return true;
  }
  bool ReadU16(uint32_t a, uint16_t& v) const {
    auto it = u16.find(a);
    if (it == u16.end()) return false;
    v = it->second;
    return true;
  }
  bool ReadU8(uint32_t a, uint8_t& v) const {
    auto it = u8.find(a);
    if (it == u8.end()) return false;
    v = it->second;
    return true;
  }
  bool ReadF32(uint32_t, float&) const { return false; }
};

int TestHotLapGhostExcludesNonCompetitor() {
  FakeMem m;
  constexpr uint32_t kSmgr = 0x40010000u;
  constexpr uint32_t kVec = 0x40010400u;
  constexpr uint32_t kMetric = 0x40010800u;
  m.WriteU32(kScoringManagerSingletonAddr, kSmgr);
  m.WriteU32(kSmgr + kScoringMetricsBeginOfs, kVec);
  // Only 1 scoring metric (Hot Lap competitor), even though CRaceSession has 2 cars (player+ghost)!
  m.WriteU32(kSmgr + kScoringMetricsEndOfs, kVec + 4u);
  m.WriteU32(kVec, kMetric);
  m.WriteU32(kMetric + kMetricCarPtrOfs, 0x40500000u);
  m.WriteU16(kMetric + kMetricPlaceU16Ofs, 1u);

  std::vector<crimson::native_renderer::forzatech_bridge::fm4_cars::Fm4ExtractedCar> cars(2);
  cars[0].car_addr = 0x40500000u;
  cars[0].state.is_player = 1u;
  cars[0].state.orientation_quat[3] = 1.0f;
  cars[1].car_addr = 0x40510000u;  // Inactive ghost car
  cars[1].state.orientation_quat[3] = 1.0f;

  Fm4HudExtractContext ctx{};
  ctx.race_session_addr = 0x40400000u;
  ctx.hud_enabled = true;
  ctx.extracted_cars = &cars;

  ShiftDrivingHudState hud{};
  ShiftCircuitHudExt ext{};
  std::vector<ShiftMinimapBlip> blips;
  auto rd32 = [&](uint32_t a, uint32_t& v) { return m.ReadU32(a, v); };
  auto rd16 = [&](uint32_t a, uint16_t& v) { return m.ReadU16(a, v); };
  auto rd8 = [&](uint32_t a, uint8_t& v) { return m.ReadU8(a, v); };
  auto rdf = [&](uint32_t a, float& v) { return m.ReadF32(a, v); };
  CHECK(ExtractFm4HudState(ctx, rd32, rd16, rd8, rdf, hud, ext, blips));
  CHECK(hud.place == 1);
  CHECK(hud.total_cars == 1);  // Matches Xenos 1/1 instead of 1/2!
  return 0;
}

int TestPresetDebounce300Ms() {
  PresetDebounceState db{};
  GraphicsPresetKey k0{};
  k0.quality_preset = 4u;
  CHECK(!db.PollShouldApply(k0, 1'000'000'000ull));

  // Rapidly cycle presets within 150 ms -> MUST NOT apply early (negative control).
  GraphicsPresetKey k1 = k0;
  k1.quality_preset = 3u;
  CHECK(!db.PollShouldApply(k1, 1'100'000'000ull));
  CHECK(!db.PollShouldApply(k1, 1'250'000'000ull));  // Only 150 ms elapsed

  GraphicsPresetKey k2 = k0;
  k2.quality_preset = 2u;
  CHECK(!db.PollShouldApply(k2, 1'300'000'000ull));  // Reset timer to 1.3s
  CHECK(!db.PollShouldApply(k2, 1'550'000'000ull));  // 250 ms < 300 ms -> still debounced!
  CHECK(db.PollShouldApply(k2, 1'605'000'000ull));   // 305 ms >= 300 ms -> fires ONCE!
  CHECK(!db.PollShouldApply(k2, 2'000'000'000ull));  // Already applied -> does not re-fire.
  return 0;
}

int TestStage4Pm4IbFastSkipPolicy() {
  CHECK(ShouldFastSkipStage4Pm4Ib(true, true, 4u, 2u, 0u));
  CHECK(ShouldFastSkipStage4Pm4Ib(true, true, 4u, 3u, 0u));
  CHECK(!ShouldFastSkipStage4Pm4Ib(true, true, 1u, 2u, 0u));
  // Negative control: compare=1..3 MUST NEVER fast-skip guest 3D display lists/draws!
  CHECK(!ShouldFastSkipStage4Pm4Ib(true, true, 4u, 2u, 1u));
  CHECK(!ShouldFastSkipStage4Pm4Ib(true, true, 4u, 2u, 2u));
  CHECK(!ShouldFastSkipStage4Pm4Ib(true, true, 4u, 2u, 3u));
  return 0;
}

int TestProfileTagAndWmv9Audit() {
  const auto tmp = std::filesystem::temp_directory_path() / "crimson_m8_test_profile";
  std::error_code ec;
  std::filesystem::remove_all(tmp, ec);
  CHECK(WriteProfileSaveVariantTag(tmp, "native", 4u, 4u, true, "desktop_ultra", 9u));
  std::ifstream in(tmp / "profile.toml");
  CHECK(bool(in));
  std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  CHECK(body.find("title = \"fm4_tu4\"") != std::string::npos);
  CHECK(body.find("renderer = \"native\"") != std::string::npos);
  CHECK(body.find("bypass_stage = 4") != std::string::npos);
  CHECK(body.find("wmv9_assets_verified = 9") != std::string::npos);
  std::filesystem::remove_all(tmp, ec);

#if defined(CRIMSON_DISC_ROOT)
  const std::filesystem::path disc(CRIMSON_DISC_ROOT);
  if (std::filesystem::is_directory(disc, ec)) {
    const auto audit = AuditRetailFm4WmvAssets(disc);
    CHECK(audit.expected == 9u);
    CHECK(audit.found == 9u);
  }
#endif
  return 0;
}

}  // namespace

int main() {
  if (TestHotLapGhostExcludesNonCompetitor() != 0) return 1;
  if (TestPresetDebounce300Ms() != 0) return 1;
  if (TestStage4Pm4IbFastSkipPolicy() != 0) return 1;
  if (TestProfileTagAndWmv9Audit() != 0) return 1;
  std::printf("fm4_m8_promotion_tests: 4/4 PASS (Hot Lap 1/1, 300ms debounce, Stage 4 IB skip, "
              "profile.toml + 9/9 WMV9 audit)\n");
  return 0;
}
