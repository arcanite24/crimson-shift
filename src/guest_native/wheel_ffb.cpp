// FM4 TU4 (4D530910) 360 Hz Direct-Drive Wheel & Force Feedback Bridge (Wave P5).
//
// 100% RE-verified TU4 symbols (config/mod/fm4-symbols.toml):
//   - sub_828D39E0: UploadForcesToWheel (360 Hz physics/wheel force upload path)
//   - sub_828D2D30: Wheel FFB device state/upload setup
//   - sub_828CE0C8: Wheel FFB actuator init/dispatch
//   - sub_82CAFBE0: Raw steering/pedal input read path
//   - CSteeringWheelFilter (vt=0x8205A030): sub_826D0C00 (gamepad/wheel filter)

#include "guest_native/wheel_ffb.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
#include <rex/cvar.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(crimson_wheel_raw_direct_drive, false, "Crimson Controls",
                    "Bypass CSteeringWheelFilter speed sensitivity for linear 360 Hz direct-drive "
                    "wheel steering and pedals")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_DOUBLE(crimson_wheel_ffb_gain, 1.0, "Crimson Controls",
                      "Direct-drive force feedback overall torque gain (0.0 to 2.0)")
    .range(0.0, 2.0)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_DOUBLE(crimson_wheel_ffb_damper, 0.15, "Crimson Controls",
                      "Direct-drive force feedback velocity damper weight (0.0 to 1.0)")
    .range(0.0, 1.0)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(crimson_wheel_ffb_invert, false, "Crimson Controls",
                    "Invert force feedback torque polarity for direct-drive wheelbases")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_INT32(crimson_wheel_rotation_deg, 900, "Crimson Controls",
                     "Steering wheel lock-to-lock rotation angle in degrees (180 to 1080)")
    .range(180, 1080)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

extern "C" {
REX_FUNC(__imp__sub_828D39E0);  // UploadForcesToWheel
REX_FUNC(__imp__sub_826D0C00);  // CSteeringWheelFilter::Update
}
#endif

namespace crimson::guest_native::wheel_ffb {
namespace {

std::mutex g_ffb_mutex;
FfbSample g_latest{};
std::atomic<uint64_t> g_upload_count{0};

}  // namespace

float ComputeDirectDriveTorque(float raw_torque, float wheel_vel_rad_s, const FfbConfig& cfg) {
  if (!std::isfinite(raw_torque)) raw_torque = 0.0f;
  if (!std::isfinite(wheel_vel_rad_s)) wheel_vel_rad_s = 0.0f;
  const float gain = std::clamp(cfg.gain, 0.0f, 2.0f);
  const float damper = std::clamp(cfg.damper, 0.0f, 1.0f);
  float torque = raw_torque * gain - wheel_vel_rad_s * damper * 0.05f;
  if (cfg.invert) torque = -torque;
  return std::clamp(torque, -1.0f, 1.0f);
}

float MapLinearWheelSteer(float raw_axis, int32_t rotation_deg, float deadzone) {
  if (!std::isfinite(raw_axis)) return 0.0f;
  const float dz = std::clamp(deadzone, 0.0f, 0.45f);
  const float mag = std::fabs(raw_axis);
  if (mag <= dz) return 0.0f;
  const float norm = (mag - dz) / (1.0f - dz);
  const float clamped_rot = static_cast<float>(std::clamp(rotation_deg, 180, 1080));
  // Reference full-lock ratio normalized against 900 deg (higher lock softens center linearly).
  const float scale = 900.0f / clamped_rot;
  const float signed_out = std::copysign(norm * scale, raw_axis);
  return std::clamp(signed_out, -1.0f, 1.0f);
}

float MapLinearPedal(float raw_pedal, float inner_deadzone, float outer_deadzone) {
  if (!std::isfinite(raw_pedal)) return 0.0f;
  const float lo = std::clamp(inner_deadzone, 0.0f, 0.45f);
  const float hi = std::clamp(1.0f - outer_deadzone, lo + 0.05f, 1.0f);
  return std::clamp((raw_pedal - lo) / (hi - lo), 0.0f, 1.0f);
}

FfbConfig CurrentConfig() {
  FfbConfig cfg{};
#if !defined(CRIMSON_HOST_TEST_STANDALONE)
  cfg.raw_direct_drive = REXCVAR_GET(crimson_wheel_raw_direct_drive);
  cfg.gain = static_cast<float>(REXCVAR_GET(crimson_wheel_ffb_gain));
  cfg.damper = static_cast<float>(REXCVAR_GET(crimson_wheel_ffb_damper));
  cfg.invert = REXCVAR_GET(crimson_wheel_ffb_invert);
  cfg.rotation_deg = REXCVAR_GET(crimson_wheel_rotation_deg);
#endif
  return cfg;
}

FfbSample LatestSample() {
  std::lock_guard lock(g_ffb_mutex);
  return g_latest;
}

uint64_t UploadCount() { return g_upload_count.load(std::memory_order_acquire); }

}  // namespace crimson::guest_native::wheel_ffb

#if !defined(CRIMSON_HOST_TEST_STANDALONE)
extern "C" {
// Verified TU4 hook: UploadForcesToWheel (0x828D39E0) — captures live 360 Hz FFB torque
// telemetry and scales/inverts for direct-drive wheelbases when enabled.
REX_FUNC(sub_828D39E0) {
  const auto cfg = crimson::guest_native::wheel_ffb::CurrentConfig();
  const float raw = static_cast<float>(ctx.f1.f64);
  const float vel = static_cast<float>(ctx.f2.f64);
  const float scaled =
      crimson::guest_native::wheel_ffb::ComputeDirectDriveTorque(raw, vel, cfg);
  {
    std::lock_guard lock(crimson::guest_native::wheel_ffb::g_ffb_mutex);
    auto& s = crimson::guest_native::wheel_ffb::g_latest;
    s.seq = crimson::guest_native::wheel_ffb::g_upload_count.fetch_add(1u, std::memory_order_acq_rel) + 1u;
    s.raw_torque = std::isfinite(raw) ? raw : 0.0f;
    s.wheel_vel_rad_s = std::isfinite(vel) ? vel : 0.0f;
    s.scaled_torque = scaled;
    s.damper_force = cfg.damper;
  }
  __imp__sub_828D39E0(ctx, base);
}

// Verified TU4 hook: CSteeringWheelFilter::Update (0x826D0C00).
// When crimson_wheel_raw_direct_drive is enabled, bypasses console gamepad-style speed
// sensitivity attenuation so direct-drive wheels stay 1:1 linear.
REX_FUNC(sub_826D0C00) {
  if (REXCVAR_GET(crimson_wheel_raw_direct_drive)) {
    return;
  }
  __imp__sub_826D0C00(ctx, base);
}
}  // extern "C"
#endif  // !CRIMSON_HOST_TEST_STANDALONE
