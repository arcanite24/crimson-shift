// Crimson Shift - FMOD output guest-native scaffold (Wave 0A: guest hooks gated OFF
// until verified FM4 TU4 addresses are confirmed in fm4.gpr; provides host audio
// mixer registration and WAV dump lifecycle interfaces).

#include "guest_native/guest_native.h"

#include <atomic>
#include <mutex>

#include <rex/cvar.h>

REXCVAR_DEFINE_BOOL(crimson_guest_native_fmod_output, false, "Crimson Shift",
                    "Enable verified native FMOD output mix replacement for FM4 TU4")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace crimson::guest_native {
namespace {

std::mutex g_audio_source_mutex;
NativeAudioPullFn g_fmv_audio_fn = nullptr;
void* g_fmv_audio_user = nullptr;
NativeAudioPullFn g_engine_audio_fn = nullptr;
void* g_engine_audio_user = nullptr;
std::atomic<bool> g_vo_passthrough{false};

}  // namespace

void SetNativeFmvAudioSource(NativeAudioPullFn fn, void* user) {
  std::lock_guard lock(g_audio_source_mutex);
  g_fmv_audio_fn = fn;
  g_fmv_audio_user = user;
}

bool IsNativeFmvAudioActive() {
  std::lock_guard lock(g_audio_source_mutex);
  return g_fmv_audio_fn != nullptr;
}

void SetNativeAudioEngineSource(NativeAudioPullFn fn, void* user) {
  std::lock_guard lock(g_audio_source_mutex);
  g_engine_audio_fn = fn;
  g_engine_audio_user = user;
}

bool IsNativeAudioEngineActive() {
  std::lock_guard lock(g_audio_source_mutex);
  return g_engine_audio_fn != nullptr;
}

int32_t GetGuestRadioStation(int32_t* out_off_index) {
  if (out_off_index) *out_off_index = -1;
  return -1;
}

void SetGuestVoPassthroughActive(bool active) {
  g_vo_passthrough.store(active, std::memory_order_relaxed);
}

bool IsGuestVoPassthroughActive() { return g_vo_passthrough.load(std::memory_order_relaxed); }

bool IsGuestVoSpeechEnergyActive() { return false; }

void FlushAudioDumpWav() {}

}  // namespace crimson::guest_native
