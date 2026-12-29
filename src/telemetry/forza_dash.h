#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace crimson::telemetry {

// Verified FM4 TU4 ICarDynamics + CScoringManager snapshot formatted for
// Forza Data Out (FM7 311B Dash & FH4/5 324B Horizon) UDP streams.
struct CarSample {
  bool driving = false;
  float rpm = 0.0f;
  float idle_rpm = 0.0f;
  float redline_rpm = 0.0f;
  int gear = 0;  // 0 neutral, -1 reverse, 1..8 forward
  float speed_mps = 0.0f;
  std::array<float, 4> wheel_slip{};
  std::array<float, 4> wheel_slip_angle{};
  std::array<float, 4> wheel_speed_rad_s{};
  std::array<float, 4> suspension_m{};
  std::array<float, 4> suspension_normalized{};
  std::array<float, 4> surface_rumble{};
  float velocity_forward_mps = 0.0f;
  float throttle = 0.0f;   // 0..1
  float brake = 0.0f;      // 0..1
  float clutch = 0.0f;     // 0..1
  float handbrake = 0.0f;  // 0..1
  float steer = 0.0f;      // -1 left to +1 right
  // CScoringManager race/lap telemetry (FM7 Dash tail bytes 284..302):
  float best_lap_s = 0.0f;
  float last_lap_s = 0.0f;
  float current_lap_s = 0.0f;
  float current_race_time_s = 0.0f;
  uint16_t lap_number = 0u;
  uint8_t race_position = 0u;
};

constexpr size_t kDashPacketSize = 311;
constexpr uint8_t kDashNeutralGear = 11;

std::array<uint8_t, kDashPacketSize> EncodeDash(const CarSample& sample, uint32_t timestamp_ms);

constexpr size_t kHorizonPacketSize = 324;
constexpr size_t kHorizonGapOffset = 232;
std::array<uint8_t, kHorizonPacketSize> EncodeHorizon(const CarSample& sample,
                                                      uint32_t timestamp_ms);

// Verified TU4 ICarDynamics (dyn + 3760 + w * 1056) extraction helper.
template <typename ReadF32Fn, typename ReadU8Fn>
inline void PopulateFm4DynamicsControls(uint32_t dyn_addr, ReadF32Fn&& rd_f32, ReadU8Fn&& rd_u8,
                                        CarSample& out) {
  if (dyn_addr == 0u) return;
  constexpr uint32_t kDynControlsGasOfs = 3728u;
  constexpr uint32_t kDynControlsBrakeOfs = 3732u;
  constexpr uint32_t kDynControlsSteerOfs = 3736u;
  constexpr uint32_t kDynControlsHandbrakeOfs = 3744u;
  constexpr uint32_t kDynWheelsBaseOfs = 3760u;
  constexpr uint32_t kDynWheelStride = 1056u;
  constexpr uint32_t kWheelSuspTravelOfs = 0u;
  constexpr uint32_t kWheelOmegaRadSOfs = 12u;
  constexpr uint32_t kWheelSlipRatioOfs = 528u;
  constexpr uint32_t kWheelSlipAngleOfs = 552u;
  constexpr uint32_t kWheelContactU8Ofs = 828u;

  float v = 0.0f;
  if (rd_f32(dyn_addr + kDynControlsGasOfs, v)) out.throttle = v;
  if (rd_f32(dyn_addr + kDynControlsBrakeOfs, v)) out.brake = v;
  if (rd_f32(dyn_addr + kDynControlsSteerOfs, v)) out.steer = v;
  if (rd_f32(dyn_addr + kDynControlsHandbrakeOfs, v)) out.handbrake = v;

  for (uint32_t w = 0u; w < 4u; ++w) {
    const uint32_t wbase = dyn_addr + kDynWheelsBaseOfs + w * kDynWheelStride;
    float susp = 0.0f, omega = 0.0f, slip_r = 0.0f, slip_a = 0.0f;
    uint8_t contact = 0u;
    if (rd_f32(wbase + kWheelSuspTravelOfs, susp)) {
      out.suspension_m[w] = susp;
      out.suspension_normalized[w] = (susp > 0.0f) ? (susp / 0.25f) : 0.0f;
    }
    if (rd_f32(wbase + kWheelOmegaRadSOfs, omega)) out.wheel_speed_rad_s[w] = omega;
    if (rd_f32(wbase + kWheelSlipRatioOfs, slip_r)) out.wheel_slip[w] = slip_r;
    if (rd_f32(wbase + kWheelSlipAngleOfs, slip_a)) out.wheel_slip_angle[w] = slip_a;
    if (rd_u8(wbase + kWheelContactU8Ofs, contact)) {
      out.surface_rumble[w] = contact ? 0.15f : 0.0f;
    }
  }
}

}  // namespace crimson::telemetry
