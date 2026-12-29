#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "diagnostics/session_event.h"

namespace rex::input {
class InputSystem;
}

namespace crimson::native_audio::forzatech_audio_bridge {

struct MountConfig {
  std::filesystem::path game_root;
  std::filesystem::path tu_path;
  std::filesystem::path dlc_dir;
  std::filesystem::path disc2_path;
  std::filesystem::path cache_dir;
  std::vector<std::filesystem::path> mod_roots;
  rex::input::InputSystem* input_system = nullptr;
};

struct WheelInput {
  float slip_ratio = 0.0f;
  float slip_angle = 0.0f;
  float wheel_rpm = 0.0f;
  float load = 0.0f;
  float bottom_out_force = 0.0f;
  float susp_vel = 0.0f;
  int16_t surface_index = 0;
  uint8_t surface_group = 0;
  uint8_t contact = 0;
};

struct OtherCarInput {
  uint32_t car_id = 0;
  char media_name[64]{};
  float idle_rpm = 900.0f;
  float redline_rpm = 7500.0f;
  float position[3]{};
  float velocity[3]{};
  float rpm = 1000.0f;
  float speed_mph = 0.0f;
  float throttle = 0.2f;
  float slip = 0.0f;
  uint8_t is_traffic = 0;
  uint8_t archetype = 0;
  uint8_t surface_group = 0;
};

struct DrivingAudioInput {
  bool valid_driving = false;
  bool pure_driving = false;
  bool is_paused = false;
  bool is_rewinding = false;
  bool in_race = false;
  bool pre_event = false;
  bool vo_ducking = false;
  bool is_cockpit = false;
  uint8_t camera_view = 0;
  uint32_t track_id = 0;
  std::string world_name;
  std::string ribbon_name;
  float time_of_day_sec = 45000.0f;
  std::string car_media;
  float position[3]{};
  float velocity[3]{};
  float right[3]{1.0f, 0.0f, 0.0f};
  float forward[3]{0.0f, 0.0f, 1.0f};
  bool has_camera_pose = false;
  float camera_position[3]{};
  float camera_right[3]{1.0f, 0.0f, 0.0f};
  float camera_forward[3]{0.0f, 0.0f, 1.0f};
  double rpm = 850.0;
  double idle_rpm = 850.0;
  double redline_rpm = 7000.0;
  double throttle = 0.0;
  double speed_mps = 0.0;
  int32_t gear = 1;
  bool shifting = false;
  bool has_turbo = false;
  bool has_supercharger = false;
  float turbo_psi = 0.0f;
  float turbo_norm_rpm = 0.0f;
  bool bov_open = false;
  float supercharger_norm_rpm = 0.0f;
  bool sc_is_centrifugal = false;
  float clutch_pos = 0.0f;
  float gear_ratio = 0.0f;
  float top_speed_mph = 215.0f;
  bool is_electric = false;
  float engine_damage = 0.0f;
  float drivetrain_damage = 0.0f;
  float active_aero_deploy = 0.0f;
  bool has_dyn_snapshots = false;
  int32_t dyn_snapshots[9]{-1, -1, -1, -1, -1, -1, -1, -1, -1};
  float dt_sec = 1.0f / 60.0f;
  WheelInput wheels[4]{};
  std::vector<OtherCarInput> other_cars;
};

void Install(const MountConfig& mount);
void Uninstall();

void UpdateFromGuestScene(const DrivingAudioInput& input);
void SetWorld(const char* world_name, const char* ribbon_name, const float spawn_pos[3]);
void NotifyNotDriving();
void PlayUiEvent(const char* play_name, const char* scene = nullptr, float gain = 1.0f);
void TriggerVo(const char* trigger_id, bool interrupt = false, int32_t variant = -1);
void TriggerCollision(float rel_speed_mps, const float pos[3], bool is_car_on_car, bool is_break,
                      int16_t surface_type_index = -1, const char* prop_stem = nullptr);
void TriggerLanding(float impact_speed_mps, float air_time_s, const float pos[3],
                    uint8_t surface_hint = 0);

struct ShowcaseAudioInput {
  bool active = false;
  uint8_t kind = 0;
  float position[3]{};
  float velocity[3]{};
  float speed_mps = 0.0f;
  float bank_rad = 0.0f;
  float pitch_rad = 0.0f;
};

void TriggerFreeroamStinger(uint32_t kind);
void PushShowcase(const ShowcaseAudioInput& showcase);
void TriggerFirework(float dist_m, float pan_lr, float gain = 1.0f);

// Wave P5: Audio ABI v10 master/bus gains, dynamic range, race audio state, UI cues,
// guest-authoritative mix & dynamics snapshots.
void SetMasterGain(float gain);
void SetBusGains(float engine, float opponents, float tyres, float wind, float ambience,
                 float music);
void SetFullDynamicRange(bool on);
void SetRaceAudioState(int32_t race_mode, int32_t countdown_stage, int32_t race_kind,
                       double sequence_s);
void TriggerUiCue(uint32_t cue);
void SyncDynamicsSnapshots(const int32_t group_snapshot_ids[9]);
void ApplyHostAudioSettings();

struct RadioHudSnapshot {
  int32_t station_id = -1;
  bool off = true;
  bool popup_visible = false;
  float popup_alpha = 0.0f;
  char station_name[48]{};
  char track[96]{};
  char artist[96]{};
};
bool GetRadioHudSnapshot(RadioHudSnapshot& out);

struct AudioDebugUiSnapshot {
  bool enabled = false;
  bool ready = false;
  bool active = false;
  bool has_stats = false;
  uint64_t blocks_rendered = 0u;
  float peak = 0.0f;
  float avg_block_ms = 0.0f;
  char active_car[64]{};
  char now_playing[128]{};
};
void GetAudioDebugUiSnapshot(AudioDebugUiSnapshot& out);
void PressRadioFromUi(int dir);

bool IsReady();
bool IsActive();

uint32_t GetAudioAbiVersion();
void SetAudioSessionRecordingEnabled(bool enabled);
size_t DrainAudioMissingEvents(std::vector<diagnostics::SessionMissingEvent>& out,
                               uint32_t max_events = 256u);
uint32_t CopyRecentNativePcm(float* out_interleaved_lr, uint32_t max_frames,
                             uint32_t* out_sample_rate);

}  // namespace crimson::native_audio::forzatech_audio_bridge
