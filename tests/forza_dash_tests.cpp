// Crimson Shift Wave P1: Forza Data Out (311B FM7 Dash & 324B Horizon) + TU4 ICarDynamics tests.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

#include "telemetry/forza_dash.h"

#define CHECK(cond)                                                                      \
  do {                                                                                   \
    if (!(cond)) {                                                                       \
      std::fprintf(stderr, "CHECK FAILED (%s:%d): %s\n", __FILE__, __LINE__, #cond);     \
      std::exit(1);                                                                      \
    }                                                                                    \
  } while (0)

using namespace crimson::telemetry;

namespace {

uint32_t ReadU32Le(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint16_t ReadU16Le(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
float ReadF32Le(const uint8_t* p) {
  const uint32_t bits = ReadU32Le(p);
  float v = 0.0f;
  std::memcpy(&v, &bits, sizeof(v));
  return v;
}

}  // namespace

int main() {
  // 1. Not driving -> IsRaceOn == 0 and all telemetry fields zero except TimestampMs.
  {
    CarSample idle{};
    idle.driving = false;
    idle.rpm = 5500.0f;
    const auto pkt = EncodeDash(idle, 12345u);
    CHECK(ReadU32Le(&pkt[0]) == 0u);
    CHECK(ReadU32Le(&pkt[4]) == 12345u);
    CHECK(ReadF32Le(&pkt[16]) == 0.0f);
    CHECK(pkt[307] == 0u);
  }

  // 2. Active driving with verified TU4 ICarDynamics (dyn + 3760 + w * 1056) extraction.
  {
    constexpr uint32_t kDyn = 0x40000000u;
    std::unordered_map<uint32_t, float> fmem;
    std::unordered_map<uint32_t, uint8_t> bmem;
    fmem[kDyn + 3728u] = 0.85f;
    fmem[kDyn + 3732u] = 0.10f;
    fmem[kDyn + 3736u] = -0.50f;
    fmem[kDyn + 3744u] = 0.0f;
    for (uint32_t w = 0u; w < 4u; ++w) {
      const uint32_t wb = kDyn + 3760u + w * 1056u;
      fmem[wb + 0u] = 0.05f * float(w + 1u);
      fmem[wb + 12u] = 80.0f + float(w);
      fmem[wb + 528u] = 0.30f;
      fmem[wb + 552u] = 0.40f;
      bmem[wb + 828u] = 1u;
    }

    CarSample s{};
    s.driving = true;
    s.idle_rpm = 900.0f;
    s.redline_rpm = 9000.0f;
    s.rpm = 7200.0f;
    s.gear = 4;
    s.speed_mps = 55.5f;
    s.velocity_forward_mps = 55.0f;
    s.best_lap_s = 92.4f;
    s.last_lap_s = 93.1f;
    s.current_lap_s = 41.2f;
    s.current_race_time_s = 134.3f;
    s.lap_number = 2u;
    s.race_position = 1u;

    auto rd_f = [&](uint32_t a, float& out) {
      auto it = fmem.find(a);
      if (it == fmem.end()) return false;
      out = it->second;
      return true;
    };
    auto rd_u8 = [&](uint32_t a, uint8_t& out) {
      auto it = bmem.find(a);
      if (it == bmem.end()) return false;
      out = it->second;
      return true;
    };
    PopulateFm4DynamicsControls(kDyn, rd_f, rd_u8, s);

    const auto dash = EncodeDash(s, 98765u);
    CHECK(ReadU32Le(&dash[0]) == 1u);
    CHECK(ReadU32Le(&dash[4]) == 98765u);
    CHECK(std::fabs(ReadF32Le(&dash[8]) - 9000.0f) < 0.01f);
    CHECK(std::fabs(ReadF32Le(&dash[16]) - 7200.0f) < 0.01f);
    CHECK(std::fabs(ReadF32Le(&dash[180]) - 0.5f) < 1e-4f);
    CHECK(std::fabs(ReadF32Le(&dash[244]) - 55.5f) < 0.01f);
    CHECK(std::fabs(ReadF32Le(&dash[284]) - 92.4f) < 0.01f);
    CHECK(ReadU16Le(&dash[300]) == 2u);
    CHECK(dash[302] == 1u);
    CHECK(dash[303] == 217u);
    CHECK(dash[307] == 4u);
    CHECK(int8_t(dash[308]) == -64);

    const auto hor = EncodeHorizon(s, 98765u);
    CHECK(hor.size() == 324u);
    CHECK(std::fabs(ReadF32Le(&hor[244 + 12]) - 55.5f) < 0.01f);
    CHECK(hor[307 + 12] == 4u);

    s.gear = 0;
    CHECK(EncodeDash(s, 1u)[307] == kDashNeutralGear);
    s.gear = -1;
    CHECK(EncodeDash(s, 1u)[307] == 0u);
  }

  std::printf("forza_dash_tests: ALL PASSED\n");
  return 0;
}
