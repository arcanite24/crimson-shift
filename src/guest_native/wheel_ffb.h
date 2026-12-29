#pragma once

#include <cstdint>

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
#include <rex/cvar.h>

REXCVAR_DECLARE(bool, crimson_wheel_raw_direct_drive);
REXCVAR_DECLARE(double, crimson_wheel_ffb_gain);
REXCVAR_DECLARE(double, crimson_wheel_ffb_damper);
REXCVAR_DECLARE(bool, crimson_wheel_ffb_invert);
REXCVAR_DECLARE(int32_t, crimson_wheel_rotation_deg);
#endif

namespace crimson::guest_native::wheel_ffb {

struct FfbConfig {
  bool raw_direct_drive = false;
  float gain = 1.0f;
  float damper = 0.15f;
  bool invert = false;
  int32_t rotation_deg = 900;
};

struct FfbSample {
  uint64_t seq = 0;
  float raw_torque = 0.0f;
  float scaled_torque = 0.0f;
  float damper_force = 0.0f;
  float wheel_vel_rad_s = 0.0f;
};

// Pure 360 Hz direct-drive FFB torque scaling, damping, inversion, and safety clamp [-1, +1].
float ComputeDirectDriveTorque(float raw_torque, float wheel_vel_rad_s, const FfbConfig& cfg);

// Pure linear raw steering mapping bypassing CSteeringWheelFilter's gamepad speed curve:
// maps normalized wheel angle [-1, +1] linearly across rotation_deg (clamped to [180, 1080]).
float MapLinearWheelSteer(float raw_axis, int32_t rotation_deg, float deadzone = 0.0f);

// Pure linear pedal mapping (throttle/brake/clutch in [0, 1]) with configurable inner/outer deadzone.
float MapLinearPedal(float raw_pedal, float inner_deadzone = 0.0f, float outer_deadzone = 0.0f);

FfbConfig CurrentConfig();
FfbSample LatestSample();
uint64_t UploadCount();

}  // namespace crimson::guest_native::wheel_ffb
