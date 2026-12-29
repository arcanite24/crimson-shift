#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
#include <rex/cvar.h>

REXCVAR_DECLARE(bool, head_tracking);
REXCVAR_DECLARE(int32_t, head_tracking_port);
REXCVAR_DECLARE(std::string, head_tracking_invert);
REXCVAR_DECLARE(std::string, head_tracking_test_pose);
#endif

namespace crimson::head_tracking {

// Yaw, pitch and roll in degrees (positive: look right, look up, tilt right)
// and x, y, z in metres (right, up, forward), in that order.
using Pose = std::array<float, 6>;
enum Axis { kYaw, kPitch, kRoll, kX, kY, kZ };

// One OpenTrack UDP packet: six little-endian doubles, x, y, z in centimetres
// and yaw, pitch, roll in degrees. Non-finite values clamp to 0.
std::optional<Pose> ParseOpenTrack(std::span<const uint8_t> packet);

// Comma-separated names (yaw, pitch, roll, x, y, z) to negate.
std::array<bool, 6> ParseInvert(std::string_view text);

// Applies pose yaw/pitch/roll + xyz translation onto a cockpit camera's 3x3
// basis (right, up, forward) and eye position (for CCamCockpit 0x8268E280).
void ApplyPoseToCockpitCamera(const Pose& pose, float right[3], float up[3], float forward[3],
                              float eye[3]);

Pose Current();
void Update();

}  // namespace crimson::head_tracking
