// Release-safe (-DNDEBUG) structural + negative-control tests for FM4 360 Hz
// direct-drive Wheel/FFB torque scaling, inversion, clamping, and linear pedals.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>

#include "guest_native/wheel_ffb.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                              \
  do {                                                                                           \
    if (!(cond)) {                                                                               \
      std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);                     \
      ++g_failures;                                                                              \
    }                                                                                            \
  } while (false)

void TestDirectDriveTorqueAndNegativeControls() {
  using namespace crimson::guest_native::wheel_ffb;

  FfbConfig cfg{};
  cfg.gain = 1.0f;
  cfg.damper = 0.0f;
  cfg.invert = false;

  CHECK(std::fabs(ComputeDirectDriveTorque(0.5f, 0.0f, cfg) - 0.5f) < 1e-5f);

  // Polarity inversion
  cfg.invert = true;
  CHECK(std::fabs(ComputeDirectDriveTorque(0.5f, 0.0f, cfg) - (-0.5f)) < 1e-5f);

  // Velocity damper opposes wheel velocity
  cfg.invert = false;
  cfg.damper = 0.5f;
  const float damped = ComputeDirectDriveTorque(0.5f, 4.0f, cfg);
  CHECK(damped < 0.5f && damped > 0.35f);

  // Negative controls: excessive torque clamps to [-1, +1]; NaN sanitizes to 0.0f!
  cfg.gain = 2.0f;
  cfg.damper = 0.0f;
  CHECK(ComputeDirectDriveTorque(5.0f, 0.0f, cfg) == 1.0f);
  CHECK(ComputeDirectDriveTorque(-5.0f, 0.0f, cfg) == -1.0f);
  CHECK(ComputeDirectDriveTorque(std::numeric_limits<float>::quiet_NaN(), 0.0f, cfg) == 0.0f);
}

void TestLinearSteerAndPedals() {
  using namespace crimson::guest_native::wheel_ffb;

  // 900 deg reference lock -> 1:1 linear
  CHECK(std::fabs(MapLinearWheelSteer(0.5f, 900, 0.0f) - 0.5f) < 1e-5f);
  CHECK(std::fabs(MapLinearWheelSteer(-0.5f, 900, 0.0f) - (-0.5f)) < 1e-5f);
  // Deadzone suppresses center jitter
  CHECK(MapLinearWheelSteer(0.03f, 900, 0.05f) == 0.0f);
  // 540 deg lock is sharper than 900 deg lock
  CHECK(MapLinearWheelSteer(0.4f, 540, 0.0f) > MapLinearWheelSteer(0.4f, 900, 0.0f));
  // Negative control: NaN steer returns 0.0f
  CHECK(MapLinearWheelSteer(std::numeric_limits<float>::quiet_NaN(), 900, 0.0f) == 0.0f);

  // Linear pedal mapping
  CHECK(MapLinearPedal(0.02f, 0.05f, 0.05f) == 0.0f);
  CHECK(MapLinearPedal(0.98f, 0.05f, 0.05f) == 1.0f);
  CHECK(std::fabs(MapLinearPedal(0.5f, 0.0f, 0.0f) - 0.5f) < 1e-5f);
}

}  // namespace

int main() {
  TestDirectDriveTorqueAndNegativeControls();
  TestLinearSteerAndPedals();
  if (g_failures > 0) {
    std::fprintf(stderr, "wheel_ffb_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("wheel_ffb_tests: ALL PASS\n");
  return 0;
}
