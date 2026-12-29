// Release-safe (-DNDEBUG) structural + negative-control tests for OpenTrack UDP
// cockpit head-tracking parser, axis inversion, and CCamCockpit basis transform.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

#include "head_tracking/head_tracking.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                              \
  do {                                                                                           \
    if (!(cond)) {                                                                               \
      std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);                     \
      ++g_failures;                                                                              \
    }                                                                                            \
  } while (false)

void TestOpenTrackPacketAndNegativeControls() {
  using namespace crimson::head_tracking;

  // OpenTrack wire format: x,y,z (cm), yaw,pitch,roll (deg) as 6 little-endian doubles.
  double vals[6] = {10.0, -5.0, 20.0, 30.0, -15.0, 8.0};
  uint8_t pkt[48]{};
  std::memcpy(pkt, vals, sizeof(pkt));

  const auto parsed = ParseOpenTrack(pkt);
  CHECK(parsed.has_value());
  CHECK(std::fabs((*parsed)[kYaw] - 30.0f) < 1e-4f);
  CHECK(std::fabs((*parsed)[kPitch] - (-15.0f)) < 1e-4f);
  CHECK(std::fabs((*parsed)[kRoll] - 8.0f) < 1e-4f);
  CHECK(std::fabs((*parsed)[kX] - 0.10f) < 1e-4f);
  CHECK(std::fabs((*parsed)[kY] - (-0.05f)) < 1e-4f);
  CHECK(std::fabs((*parsed)[kZ] - 0.20f) < 1e-4f);

  // Negative control 1: truncated packet (<48B) MUST return nullopt.
  CHECK(!ParseOpenTrack(std::span<const uint8_t>(pkt, 40u)).has_value());

  // Negative control 2: NaN/Inf values MUST sanitize to 0.0f (never poison camera matrix).
  double bad[6] = {std::numeric_limits<double>::quiet_NaN(),
                   std::numeric_limits<double>::infinity(), 0.0,
                   std::numeric_limits<double>::quiet_NaN(), 5.0, 0.0};
  std::memcpy(pkt, bad, sizeof(pkt));
  const auto san = ParseOpenTrack(pkt);
  CHECK(san.has_value());
  CHECK((*san)[kX] == 0.0f && (*san)[kY] == 0.0f && (*san)[kYaw] == 0.0f &&
        std::fabs((*san)[kPitch] - 5.0f) < 1e-4f);
}

void TestInvertAndCockpitCameraTransform() {
  using namespace crimson::head_tracking;

  const auto inv = ParseInvert("yaw, pitch, z");
  CHECK(inv[kYaw] && inv[kPitch] && !inv[kRoll] && !inv[kX] && !inv[kY] && inv[kZ]);

  // 90 deg yaw right on canonical basis -> forward becomes +X (right), eye shifts by +X,+Y,+Z
  float right[3] = {1.0f, 0.0f, 0.0f};
  float up[3] = {0.0f, 1.0f, 0.0f};
  float forward[3] = {0.0f, 0.0f, 1.0f};
  float eye[3] = {0.0f, 1.0f, 0.0f};
  Pose p{90.0f, 0.0f, 0.0f, 0.10f, 0.05f, -0.05f};
  ApplyPoseToCockpitCamera(p, right, up, forward, eye);
  CHECK(std::fabs(forward[0] - 1.0f) < 1e-4f && std::fabs(forward[2]) < 1e-4f);
  CHECK(std::fabs(eye[0] - 0.10f) < 1e-4f && std::fabs(eye[1] - 1.05f) < 1e-4f &&
        std::fabs(eye[2] - (-0.05f)) < 1e-4f);

  // Negative control: zero pose MUST leave camera basis & eye bit-identical.
  float r0[3] = {1.0f, 0.0f, 0.0f}, u0[3] = {0.0f, 1.0f, 0.0f}, f0[3] = {0.0f, 0.0f, 1.0f},
        e0[3] = {2.0f, 3.0f, 4.0f};
  ApplyPoseToCockpitCamera(Pose{}, r0, u0, f0, e0);
  CHECK(f0[2] == 1.0f && r0[0] == 1.0f && e0[0] == 2.0f && e0[1] == 3.0f && e0[2] == 4.0f);
}

}  // namespace

int main() {
  TestOpenTrackPacketAndNegativeControls();
  TestInvertAndCockpitCameraTransform();
  if (g_failures > 0) {
    std::fprintf(stderr, "head_tracking_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("head_tracking_tests: ALL PASS\n");
  return 0;
}
