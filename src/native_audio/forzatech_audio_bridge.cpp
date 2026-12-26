// Crimson Shift - Native ForzaTech FMOD/XMA2 audio bridge (Wave 0A Stage 0 spine).
//
// Starts disabled (`crimson_native_audio = false`) during Stage 0 Xenos bring-up;
// wired to shift_forzatech_audio.dll (ABI v7, SHIFT_TITLE_FM4) in Wave 1/4 (M7).

#include "native_audio/forzatech_audio_bridge.h"

#include <mutex>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>

#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
#include <shift/forzatech_audio_api.h>
#endif

REXCVAR_DEFINE_BOOL(crimson_native_audio, false, "Crimson Native Audio",
                    "Enable Shift Engine native ForzaTech FMOD/XMA2 audio engine (Wave 4 M7)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_STRING(crimson_native_audio_dll, "", "Crimson Native Audio",
                      "Override path to shift_forzatech_audio shared library")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

namespace crimson::native_audio::forzatech_audio_bridge {
namespace {

struct AudioBridgeState {
  std::mutex mutex;
  MountConfig mount;
  bool installed = false;
  bool ready = false;
};

AudioBridgeState g_audio;

}  // namespace

void Install(const MountConfig& mount) {
  std::lock_guard lock(g_audio.mutex);
  g_audio.mount = mount;
  g_audio.installed = true;
  g_audio.ready = false;
  REXLOG_INFO("ForzaTech audio bridge installed (FM4 TU4, enabled={})",
              REXCVAR_GET(crimson_native_audio));
}

void Uninstall() {
  std::lock_guard lock(g_audio.mutex);
  g_audio.installed = false;
  g_audio.ready = false;
}

void UpdateFromGuestScene(const DrivingAudioInput& input) { (void)input; }
void SetWorld(const char* world_name, const char* ribbon_name, const float spawn_pos[3]) {
  (void)world_name;
  (void)ribbon_name;
  (void)spawn_pos;
}
void NotifyNotDriving() {}
void PlayUiEvent(const char* play_name, const char* scene, float gain) {
  (void)play_name;
  (void)scene;
  (void)gain;
}
void TriggerVo(const char* trigger_id, bool interrupt, int32_t variant) {
  (void)trigger_id;
  (void)interrupt;
  (void)variant;
}
void TriggerCollision(float rel_speed_mps, const float pos[3], bool is_car_on_car, bool is_break,
                      int16_t surface_type_index, const char* prop_stem) {
  (void)rel_speed_mps;
  (void)pos;
  (void)is_car_on_car;
  (void)is_break;
  (void)surface_type_index;
  (void)prop_stem;
}
void TriggerLanding(float impact_speed_mps, float air_time_s, const float pos[3],
                    uint8_t surface_hint) {
  (void)impact_speed_mps;
  (void)air_time_s;
  (void)pos;
  (void)surface_hint;
}
void TriggerFreeroamStinger(uint32_t kind) { (void)kind; }
void PushShowcase(const ShowcaseAudioInput& showcase) { (void)showcase; }
void TriggerFirework(float dist_m, float pan_lr, float gain) {
  (void)dist_m;
  (void)pan_lr;
  (void)gain;
}
bool GetRadioHudSnapshot(RadioHudSnapshot& out) {
  out = {};
  return false;
}
void GetAudioDebugUiSnapshot(AudioDebugUiSnapshot& out) {
  out = {};
  std::lock_guard lock(g_audio.mutex);
  out.enabled = REXCVAR_GET(crimson_native_audio);
  out.ready = g_audio.ready;
  out.active = g_audio.ready && out.enabled;
}
void PressRadioFromUi(int dir) { (void)dir; }
bool IsReady() {
  std::lock_guard lock(g_audio.mutex);
  return g_audio.ready;
}
bool IsActive() {
  std::lock_guard lock(g_audio.mutex);
  return g_audio.ready && REXCVAR_GET(crimson_native_audio);
}

}  // namespace crimson::native_audio::forzatech_audio_bridge
