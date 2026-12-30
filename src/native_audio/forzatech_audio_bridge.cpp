// Crimson Shift - Guest-Authoritative Native ForzaTech FMOD/XMA2 Audio Bridge (Wave 4 M7).
//
// Dynamically loads `shift_forzatech_audio.dll` (ABI v10, SHIFT_TITLE_FM4, game_id="fm4"),
// mounts Disc 1 + Disc 2 + TU4 + DLC banks asynchronously so boot never stalls, registers a
// lock-free 48 kHz stereo pull callback with `guest_native::SetNativeAudioEngineSource`, and
// drives `ShiftAudioVehicleFrame` (incl. wheels[4], active_aero_deploy, engine_damage, camera),
// `ShiftAudioOtherCar[12]`, world acoustics (rejecting UI thumbnail studios), snapshot modes,
// live guest VO ducking (`CAudioEngine + 1592`), and guest-state collision/landing triggers.

#include "native_audio/forzatech_audio_bridge.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <rex/cvar.h>
#include <rex/logging.h>

#include "diagnostics/pcm_ring_buffer.h"
#include "guest_native/guest_native.h"
#include "native_audio/fm4_audio_policy.h"

#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
#include <shift/forzatech_audio_api.h>
#endif

REXCVAR_DEFINE_BOOL(crimson_native_audio, true, "Crimson Native Audio",
                    "Enable Shift Engine native ForzaTech FMOD/XMA2 audio engine (default: true)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_STRING(crimson_native_audio_dll, "", "Crimson Native Audio",
                      "Override path to shift_forzatech_audio shared library")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_DOUBLE(crimson_audio_master_gain, 1.0, "Crimson Native Audio",
                      "Master audio volume gain (0.0 to 1.0)")
    .range(0.0, 1.0)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(crimson_audio_mute, false, "Crimson Native Audio",
                    "Mute all native audio output")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(crimson_audio_engine_gain, 1.0, "Crimson Native Audio",
                      "Player engine bus volume gain (0.0 to 1.5)")
    .range(0.0, 1.5)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(crimson_audio_opponents_gain, 1.0, "Crimson Native Audio",
                      "Opponent cars bus volume gain (0.0 to 1.5)")
    .range(0.0, 1.5)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(crimson_audio_tyres_gain, 1.0, "Crimson Native Audio",
                      "Tyre scrub/squeal bus volume gain (0.0 to 1.5)")
    .range(0.0, 1.5)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(crimson_audio_wind_gain, 1.0, "Crimson Native Audio",
                      "Wind & aero bus volume gain (0.0 to 1.5)")
    .range(0.0, 1.5)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(crimson_audio_ambience_gain, 1.0, "Crimson Native Audio",
                      "Track & crowd ambience bus volume gain (0.0 to 1.5)")
    .range(0.0, 1.5)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(crimson_audio_music_gain, 1.0, "Crimson Native Audio",
                      "Soundtrack / menu music bus volume gain (0.0 to 1.5)")
    .range(0.0, 1.5)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(crimson_audio_full_dynamic_range, true, "Crimson Native Audio",
                    "Enable full dynamic range mastering (off = compressed late-night mix)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace crimson::native_audio::forzatech_audio_bridge {
namespace {

#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO

constexpr uint32_t kShiftTitleFm4 = 4u;

struct AudioApi {
  using CreateFn = int32_t (*)(uint32_t, ShiftAudioContext**, char*, size_t);
  using DestroyFn = void (*)(ShiftAudioContext*);
  using MountFn = int32_t (*)(ShiftAudioContext*, const ShiftAudioMountDesc*, char*, size_t);
  using SetWorldFn = int32_t (*)(ShiftAudioContext*, const char*, const char*, const float[3]);
  using SwapCarFn = int32_t (*)(ShiftAudioContext*, const char*, double, double, uint8_t, uint8_t,
                                char*, size_t);
  using PushVehicleFn = void (*)(ShiftAudioContext*, const ShiftAudioVehicleFrame*);
  using PushOtherCarsFn = void (*)(ShiftAudioContext*, const ShiftAudioOtherCar*, uint32_t);
  using SetSnapshotFn = void (*)(ShiftAudioContext*, uint32_t);
  using SetHomespaceFn = void (*)(ShiftAudioContext*, int32_t);
  using SetRewindingFn = void (*)(ShiftAudioContext*, uint8_t);
  using SetDialogDuckFn = void (*)(ShiftAudioContext*, uint8_t);
  using SetAmbienceFn = void (*)(ShiftAudioContext*, float, float, float, float);
  using TriggerCollFn = void (*)(ShiftAudioContext*, float, const float[3], uint8_t, uint8_t,
                                 int16_t, const char*);
  using TriggerLandFn = void (*)(ShiftAudioContext*, float, float, const float[3], uint8_t);
  using PlayUiEventFn = void (*)(ShiftAudioContext*, const char*, const char*, float);
  using TriggerVoFn = void (*)(ShiftAudioContext*, const char*, uint8_t, int32_t);
  using RadioPressFn = void (*)(ShiftAudioContext*, int32_t);
  using RenderStereoFn = int32_t (*)(ShiftAudioContext*, float*, int32_t);
  using GetStatsFn = int32_t (*)(ShiftAudioContext*, ShiftAudioStats*);
  using SetSessionRecFn = void (*)(ShiftAudioContext*, uint8_t);
  using CopyRecentPcmFn = uint32_t (*)(ShiftAudioContext*, float*, uint32_t, uint32_t*);
  using DrainMissingFn = uint32_t (*)(ShiftAudioContext*, ShiftAudioMissingEvent*, uint32_t);
  using SyncAuthMixFn = void (*)(ShiftAudioContext*, const ShiftAudioAuthMixDesc*);
  using SyncDynSnapsFn = void (*)(ShiftAudioContext*, const int32_t[9]);
  using SetMasterGainFn = void (*)(ShiftAudioContext*, float);
  using SetBusGainsFn = void (*)(ShiftAudioContext*, float, float, float, float, float, float);
  using SetFullDynRangeFn = void (*)(ShiftAudioContext*, uint8_t);
  using SetRaceAudioStateFn = void (*)(ShiftAudioContext*, int32_t, int32_t, int32_t, double);
  using TriggerUiFn = void (*)(ShiftAudioContext*, uint32_t);

  CreateFn create = nullptr;
  DestroyFn destroy = nullptr;
  MountFn mount_and_open = nullptr;
  SetWorldFn set_world = nullptr;
  SwapCarFn swap_car = nullptr;
  PushVehicleFn push_vehicle_frame = nullptr;
  PushOtherCarsFn push_other_cars = nullptr;
  SetSnapshotFn set_snapshot_mode = nullptr;
  SetHomespaceFn set_homespace_mode = nullptr;
  SetRewindingFn set_rewinding = nullptr;
  SetDialogDuckFn set_dialog_ducking = nullptr;
  SetAmbienceFn set_ambience_state = nullptr;
  TriggerCollFn trigger_collision = nullptr;
  TriggerLandFn trigger_landing = nullptr;
  PlayUiEventFn play_ui_event = nullptr;
  TriggerVoFn trigger_vo = nullptr;
  RadioPressFn radio_press = nullptr;
  RenderStereoFn render_stereo = nullptr;
  GetStatsFn get_stats = nullptr;
  SetSessionRecFn set_session_recording = nullptr;
  CopyRecentPcmFn copy_recent_pcm = nullptr;
  DrainMissingFn drain_missing_events = nullptr;
  SyncAuthMixFn sync_auth_mix = nullptr;
  SyncDynSnapsFn sync_dynamics_snapshots = nullptr;
  SetMasterGainFn set_master_gain = nullptr;
  SetBusGainsFn set_bus_gains = nullptr;
  SetFullDynRangeFn set_full_dynamic_range = nullptr;
  SetRaceAudioStateFn set_race_audio_state = nullptr;
  TriggerUiFn trigger_ui = nullptr;
};

struct AudioBridgeState {
  std::mutex mutex;
  MountConfig mount;
  bool installed = false;
  std::atomic<bool> shutting_down{false};
  std::atomic<bool> ready{false};
  std::atomic<bool> driving_active{false};
  std::atomic<bool> session_recording_requested{false};
  diagnostics::LockFreePcmRing local_pcm_ring{480000u, 48000u};
#if defined(_WIN32)
  HMODULE dll = nullptr;
#endif
  AudioApi api{};
  ShiftAudioContext* ctx = nullptr;
  std::thread init_thread;
  std::thread bank_thread;
  std::mutex bank_mutex;
  std::condition_variable bank_cv;
  bool bank_stop = false;
  bool has_pending_world = false;
  std::string pending_world;
  std::string pending_ribbon;
  float pending_pos[3]{};
  bool has_pending_car = false;
  std::string pending_car;
  double pending_idle_rpm = 850.0;
  double pending_redline_rpm = 7500.0;
  uint8_t pending_has_turbo = 0u;
  uint8_t pending_has_sc = 0u;

  std::string current_world;
  std::string current_ribbon;
  std::string current_car;
  std::string requested_world;
  std::string requested_ribbon;
  std::string requested_car;
  uint32_t last_snapshot_mode = 99u;
  int32_t last_homespace_mode = -1;
  uint8_t last_rewinding = 2u;
  uint8_t last_dialog_duck = 2u;
};

AudioBridgeState g_audio;

std::filesystem::path ResolveAudioDllPath() {
  const std::string override_path = REXCVAR_GET(crimson_native_audio_dll);
  if (!override_path.empty()) return std::filesystem::path(override_path);
#if defined(_WIN32)
  wchar_t exe_buf[MAX_PATH]{};
  const DWORD n = GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
  if (n > 0u && n < MAX_PATH) {
    const auto beside = std::filesystem::path(exe_buf).parent_path() / "shift_forzatech_audio.dll";
    if (std::filesystem::exists(beside)) return beside;
  }
#endif
  return std::filesystem::path("shift_forzatech_audio.dll");
}

std::filesystem::path ResolveFm4TuPath(const std::filesystem::path& tu_root) {
  if (tu_root.empty()) return {};
  if (std::filesystem::is_regular_file(tu_root)) return tu_root;
  const auto mz = tu_root / "media.zip";
  if (std::filesystem::is_regular_file(mz)) return mz;
  return tu_root;
}

std::filesystem::path ResolveFm4Disc2Path(const std::filesystem::path& disc2) {
  if (disc2.empty()) return {};
  if (std::filesystem::exists(disc2)) return disc2;
  return {};
}

bool LoadAudioApi(const std::filesystem::path& path) {
#if defined(_WIN32)
  g_audio.dll = LoadLibraryW(path.wstring().c_str());
  if (!g_audio.dll) {
    REXLOG_WARN("FM4 M7 audio: failed to load '{}' (err={})", path.string(), GetLastError());
    return false;
  }
  auto sym = [&](const char* name) -> FARPROC { return GetProcAddress(g_audio.dll, name); };
  g_audio.api.create = reinterpret_cast<AudioApi::CreateFn>(sym("shift_audio_create"));
  g_audio.api.destroy = reinterpret_cast<AudioApi::DestroyFn>(sym("shift_audio_destroy"));
  g_audio.api.mount_and_open =
      reinterpret_cast<AudioApi::MountFn>(sym("shift_audio_mount_and_open"));
  g_audio.api.set_world = reinterpret_cast<AudioApi::SetWorldFn>(sym("shift_audio_set_world"));
  g_audio.api.swap_car = reinterpret_cast<AudioApi::SwapCarFn>(sym("shift_audio_swap_car"));
  g_audio.api.push_vehicle_frame =
      reinterpret_cast<AudioApi::PushVehicleFn>(sym("shift_audio_push_vehicle_frame"));
  g_audio.api.push_other_cars =
      reinterpret_cast<AudioApi::PushOtherCarsFn>(sym("shift_audio_push_other_cars"));
  g_audio.api.set_snapshot_mode =
      reinterpret_cast<AudioApi::SetSnapshotFn>(sym("shift_audio_set_snapshot_mode"));
  g_audio.api.set_homespace_mode =
      reinterpret_cast<AudioApi::SetHomespaceFn>(sym("shift_audio_set_homespace_mode"));
  g_audio.api.set_rewinding =
      reinterpret_cast<AudioApi::SetRewindingFn>(sym("shift_audio_set_rewinding"));
  g_audio.api.set_dialog_ducking =
      reinterpret_cast<AudioApi::SetDialogDuckFn>(sym("shift_audio_set_dialog_ducking"));
  g_audio.api.set_ambience_state =
      reinterpret_cast<AudioApi::SetAmbienceFn>(sym("shift_audio_set_ambience_state"));
  g_audio.api.trigger_collision =
      reinterpret_cast<AudioApi::TriggerCollFn>(sym("shift_audio_trigger_collision"));
  g_audio.api.trigger_landing =
      reinterpret_cast<AudioApi::TriggerLandFn>(sym("shift_audio_trigger_landing"));
  g_audio.api.play_ui_event =
      reinterpret_cast<AudioApi::PlayUiEventFn>(sym("shift_audio_play_ui_event"));
  g_audio.api.trigger_vo = reinterpret_cast<AudioApi::TriggerVoFn>(sym("shift_audio_trigger_vo"));
  g_audio.api.radio_press =
      reinterpret_cast<AudioApi::RadioPressFn>(sym("shift_audio_radio_press"));
  g_audio.api.render_stereo =
      reinterpret_cast<AudioApi::RenderStereoFn>(sym("shift_audio_render_stereo"));
  g_audio.api.get_stats = reinterpret_cast<AudioApi::GetStatsFn>(sym("shift_audio_get_stats"));
  g_audio.api.set_session_recording = reinterpret_cast<AudioApi::SetSessionRecFn>(
      sym("shift_audio_set_session_recording"));
  g_audio.api.copy_recent_pcm =
      reinterpret_cast<AudioApi::CopyRecentPcmFn>(sym("shift_audio_copy_recent_pcm"));
  g_audio.api.drain_missing_events =
      reinterpret_cast<AudioApi::DrainMissingFn>(sym("shift_audio_drain_missing_events"));
  g_audio.api.sync_auth_mix =
      reinterpret_cast<AudioApi::SyncAuthMixFn>(sym("shift_audio_sync_auth_mix"));
  g_audio.api.sync_dynamics_snapshots =
      reinterpret_cast<AudioApi::SyncDynSnapsFn>(sym("shift_audio_sync_dynamics_snapshots"));
  g_audio.api.set_master_gain =
      reinterpret_cast<AudioApi::SetMasterGainFn>(sym("shift_audio_set_master_gain"));
  g_audio.api.set_bus_gains =
      reinterpret_cast<AudioApi::SetBusGainsFn>(sym("shift_audio_set_bus_gains"));
  g_audio.api.set_full_dynamic_range =
      reinterpret_cast<AudioApi::SetFullDynRangeFn>(sym("shift_audio_set_full_dynamic_range"));
  g_audio.api.set_race_audio_state =
      reinterpret_cast<AudioApi::SetRaceAudioStateFn>(sym("shift_audio_set_race_audio_state"));
  g_audio.api.trigger_ui =
      reinterpret_cast<AudioApi::TriggerUiFn>(sym("shift_audio_trigger_ui"));
  return g_audio.api.create && g_audio.api.destroy && g_audio.api.mount_and_open &&
         g_audio.api.render_stereo;
#else
  (void)path;
  return false;
#endif
}

int PullNativeStereo(void* /*user*/, float* out_interleaved_lr, int frames) {
  if (!g_audio.ready.load(std::memory_order_acquire) || !g_audio.ctx || !g_audio.api.render_stereo ||
      !out_interleaved_lr || frames <= 0) {
    return 0;
  }
  const int got = int(g_audio.api.render_stereo(g_audio.ctx, out_interleaved_lr, int32_t(frames)));
  if (got > 0) {
    g_audio.local_pcm_ring.PushInterleaved(out_interleaved_lr, uint32_t(got));
  }
  return got;
}

void MountAudioWorker(MountConfig mount) {
  const auto dll_path = ResolveAudioDllPath();
  if (!LoadAudioApi(dll_path)) return;

  char err[256]{};
  ShiftAudioContext* ctx = nullptr;
  if (g_audio.api.create(SHIFT_FORZATECH_AUDIO_ABI_VERSION, &ctx, err, sizeof(err)) != 0 || !ctx) {
    REXLOG_WARN("FM4 M7 shift_audio_create(ABI v{}) failed: {}", SHIFT_FORZATECH_AUDIO_ABI_VERSION,
                err);
    return;
  }
  if (g_audio.shutting_down.load(std::memory_order_acquire)) {
    g_audio.api.destroy(ctx);
    return;
  }

  const std::string game_root_s = mount.game_root.string();
  const std::string tu_s = ResolveFm4TuPath(mount.tu_path).string();
  const std::string dlc_s = mount.dlc_dir.string();
  const std::string disc2_s = ResolveFm4Disc2Path(mount.disc2_path).string();
  const std::string cache_s = mount.cache_dir.string();
  std::vector<std::string> mod_strs;
  for (const auto& r : mount.mod_roots) mod_strs.push_back(r.string());

  ShiftAudioMountDesc desc{};
  desc.abi_version = SHIFT_FORZATECH_AUDIO_ABI_VERSION;
  desc.sample_rate = 48000u;
  desc.game_root = game_root_s.c_str();
  desc.tu_path = tu_s.empty() ? nullptr : tu_s.c_str();
  desc.dlc_dir = dlc_s.empty() ? nullptr : dlc_s.c_str();
  desc.cache_dir = cache_s.empty() ? nullptr : cache_s.c_str();
  desc.world_name = "Alps";
  desc.game_id = "fm4";
  desc.initial_car_media = "FOR_Ka_11";
  desc.idle_rpm = 850.0;
  desc.redline_rpm = 7000.0;
  desc.title_id = kShiftTitleFm4;
  desc.disc2_path = disc2_s.empty() ? nullptr : disc2_s.c_str();
  desc.mod_root_count =
      static_cast<uint32_t>(std::min<size_t>(mod_strs.size(), SHIFT_AUDIO_MAX_EXTRA_ROOTS));
  for (uint32_t i = 0u; i < desc.mod_root_count; ++i) {
    desc.mod_roots[i] = mod_strs[i].c_str();
  }

  if (g_audio.api.mount_and_open(ctx, &desc, err, sizeof(err)) != 0) {
    REXLOG_WARN("FM4 M7 shift_audio_mount_and_open failed: {}", err);
    g_audio.api.destroy(ctx);
    return;
  }
  if (g_audio.shutting_down.load(std::memory_order_acquire)) {
    g_audio.api.destroy(ctx);
    return;
  }

  {
    std::lock_guard lk(g_audio.mutex);
    g_audio.ctx = ctx;
    g_audio.current_world = "Alps";
    g_audio.current_car = "FOR_Ka_11";
    g_audio.requested_world = "Alps";
    g_audio.requested_car = "FOR_Ka_11";
    if (g_audio.api.set_session_recording) {
      // Enable rolling 10 s PCM ring + missing-event capture immediately so F12 always has audio.
      g_audio.api.set_session_recording(ctx, 1u);
    }
  }
  g_audio.ready.store(true, std::memory_order_release);
  guest_native::SetNativeAudioEngineSource(&PullNativeStereo, nullptr);
  REXLOG_INFO("FM4 M7 native audio ready (ABI v{}, SHIFT_TITLE_FM4, dll='{}', tu='{}', disc2='{}')",
              SHIFT_FORZATECH_AUDIO_ABI_VERSION, dll_path.string(), tu_s, disc2_s);
}

void AudioBankWorker() {
  for (;;) {
    bool do_world = false;
    std::string world, ribbon;
    float pos[3]{};
    bool do_car = false;
    std::string car;
    double idle = 850.0, red = 7500.0;
    uint8_t turbo = 0u, sc = 0u;
    {
      std::unique_lock lk(g_audio.bank_mutex);
      g_audio.bank_cv.wait(lk, [] {
        return g_audio.bank_stop || g_audio.has_pending_world || g_audio.has_pending_car;
      });
      if (g_audio.bank_stop) break;
      if (g_audio.has_pending_world) {
        do_world = true;
        world = g_audio.pending_world;
        ribbon = g_audio.pending_ribbon;
        std::memcpy(pos, g_audio.pending_pos, sizeof(pos));
        g_audio.has_pending_world = false;
      } else if (g_audio.has_pending_car) {
        do_car = true;
        car = g_audio.pending_car;
        idle = g_audio.pending_idle_rpm;
        red = g_audio.pending_redline_rpm;
        turbo = g_audio.pending_has_turbo;
        sc = g_audio.pending_has_sc;
        g_audio.has_pending_car = false;
      }
    }
    if (g_audio.shutting_down.load(std::memory_order_acquire)) break;
    if (do_world && g_audio.api.set_world) {
      std::lock_guard lk(g_audio.mutex);
      if (g_audio.ctx && !g_audio.shutting_down.load(std::memory_order_acquire)) {
        g_audio.api.set_world(g_audio.ctx, world.c_str(),
                              ribbon.empty() ? nullptr : ribbon.c_str(), pos);
        g_audio.current_world = world;
        g_audio.current_ribbon = ribbon;
        REXLOG_INFO("FM4 M7 audio world switched -> {}/{}", g_audio.current_world,
                    g_audio.current_ribbon);
      }
    } else if (do_car && g_audio.api.swap_car) {
      std::lock_guard lk(g_audio.mutex);
      if (g_audio.ctx && !g_audio.shutting_down.load(std::memory_order_acquire)) {
        char err[256]{};
        if (g_audio.api.swap_car(g_audio.ctx, car.c_str(), idle, red, turbo, sc, err,
                                 sizeof(err)) == 0) {
          g_audio.current_car = car;
          REXLOG_INFO("FM4 M7 audio car bank swapped -> '{}' (idle={:.0f}, redline={:.0f})",
                      g_audio.current_car, idle, red);
        } else {
          REXLOG_WARN("FM4 M7 shift_audio_swap_car('{}') failed: {}", car, err);
          g_audio.current_car = car;
        }
      }
    }
  }
}

#else

struct AudioBridgeState {
  std::mutex mutex;
  MountConfig mount;
  bool installed = false;
  std::atomic<bool> ready{false};
  std::atomic<bool> driving_active{false};
  std::atomic<bool> session_recording_requested{false};
  diagnostics::LockFreePcmRing local_pcm_ring{480000u, 48000u};
};
AudioBridgeState g_audio;

#endif

}  // namespace

void Install(const MountConfig& mount) {
  // Always install the audio HostFrameSource so post-mix WAV capture (`crimson_audio_dump_wav`)
  // works for BOTH Xenos baseline and Native Audio runs!
  guest_native::InstallAudioFrameSource();

  std::lock_guard lock(g_audio.mutex);
  g_audio.mount = mount;
  g_audio.installed = true;
  g_audio.ready.store(false, std::memory_order_release);
  g_audio.driving_active.store(false, std::memory_order_release);
  guest_native::SetNativeDrivingAudioActive(false);

  const bool enabled = REXCVAR_GET(crimson_native_audio);
  REXLOG_INFO("ForzaTech audio bridge installed (FM4 TU4, enabled={})", enabled);
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (enabled) {
    g_audio.shutting_down.store(false, std::memory_order_release);
    if (g_audio.init_thread.joinable()) g_audio.init_thread.join();
    {
      std::lock_guard blk(g_audio.bank_mutex);
      g_audio.bank_stop = false;
      g_audio.has_pending_world = false;
      g_audio.has_pending_car = false;
    }
    if (!g_audio.bank_thread.joinable()) {
      g_audio.bank_thread = std::thread(AudioBankWorker);
    }
    g_audio.init_thread = std::thread(MountAudioWorker, mount);
  }
#endif
}

void Uninstall() {
  guest_native::SetNativeDrivingAudioActive(false);
  guest_native::SetNativeAudioEngineSource(nullptr, nullptr);
  guest_native::FlushAudioDumpWav();
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  g_audio.shutting_down.store(true, std::memory_order_release);
  g_audio.ready.store(false, std::memory_order_release);
  g_audio.driving_active.store(false, std::memory_order_release);
  if (g_audio.init_thread.joinable()) g_audio.init_thread.join();
  {
    std::lock_guard blk(g_audio.bank_mutex);
    g_audio.bank_stop = true;
  }
  g_audio.bank_cv.notify_all();
  if (g_audio.bank_thread.joinable()) g_audio.bank_thread.join();
  ShiftAudioContext* ctx = nullptr;
  {
    std::lock_guard lock(g_audio.mutex);
    ctx = g_audio.ctx;
    g_audio.ctx = nullptr;
    g_audio.installed = false;
  }
  if (ctx && g_audio.api.destroy) {
    g_audio.api.destroy(ctx);
  }
#if defined(_WIN32)
  if (g_audio.dll) {
    FreeLibrary(g_audio.dll);
    g_audio.dll = nullptr;
  }
#endif
  g_audio.api = {};
#else
  std::lock_guard lock(g_audio.mutex);
  g_audio.installed = false;
  g_audio.ready.store(false, std::memory_order_release);
#endif
}

void UpdateFromGuestScene(const DrivingAudioInput& input) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!g_audio.ready.load(std::memory_order_acquire)) {
    guest_native::SetNativeDrivingAudioActive(false);
    return;
  }
  std::unique_lock lock(g_audio.mutex, std::try_to_lock);
  if (!lock.owns_lock() || !g_audio.ctx) {
    if (!g_audio.ctx) guest_native::SetNativeDrivingAudioActive(false);
    return;
  }

  const bool drive_now = input.valid_driving && !input.car_media.empty();
  g_audio.driving_active.store(drive_now, std::memory_order_release);
  guest_native::SetNativeDrivingAudioActive(drive_now);

  // Sync world asynchronously so disk/FMOD bank loads NEVER stall the GPU submission worker!
  if (!input.world_name.empty() && fm4_audio::ShouldAllowAudioWorldSwitch(input.world_name) &&
      (input.world_name != g_audio.requested_world ||
       input.ribbon_name != g_audio.requested_ribbon)) {
    if (g_audio.api.set_world) {
      g_audio.requested_world = input.world_name;
      g_audio.requested_ribbon = input.ribbon_name;
      {
        std::lock_guard blk(g_audio.bank_mutex);
        g_audio.pending_world = input.world_name;
        g_audio.pending_ribbon = input.ribbon_name;
        std::memcpy(g_audio.pending_pos, input.position, sizeof(g_audio.pending_pos));
        g_audio.has_pending_world = true;
      }
      g_audio.bank_cv.notify_one();
    }
  }

  // Sync Homespace / Autovista mode.
  const bool is_homespace = (input.world_name.find("Homespace") != std::string::npos ||
                             input.world_name.find("HomeSpace") != std::string::npos ||
                             input.world_name.find("AutoVista") != std::string::npos);
  const int32_t hs_mode =
      is_homespace ? (guest_native::IsAutoVistaAudioActive() ? 2 : 1) : 0;
  if (g_audio.api.set_homespace_mode && hs_mode != g_audio.last_homespace_mode) {
    g_audio.api.set_homespace_mode(g_audio.ctx, hs_mode);
    g_audio.last_homespace_mode = hs_mode;
  }

  // Sync Snapshot mode (Race / Paused / Rewind / UI).
  uint32_t snap_mode = SHIFT_AUDIO_SNAP_UI_EXTERIOR;
  if (input.is_rewinding) {
    snap_mode = SHIFT_AUDIO_SNAP_REWIND;
  } else if (input.is_paused) {
    snap_mode = SHIFT_AUDIO_SNAP_PAUSED;
  } else if (drive_now) {
    snap_mode = SHIFT_AUDIO_SNAP_RACE;
  } else if (is_homespace) {
    snap_mode = SHIFT_AUDIO_SNAP_UI_INTERIOR;
  }
  if (g_audio.api.set_snapshot_mode && snap_mode != g_audio.last_snapshot_mode) {
    g_audio.api.set_snapshot_mode(g_audio.ctx, snap_mode);
    g_audio.last_snapshot_mode = snap_mode;
  }

  const uint8_t rew = input.is_rewinding ? 1u : 0u;
  if (g_audio.api.set_rewinding && rew != g_audio.last_rewinding) {
    g_audio.api.set_rewinding(g_audio.ctx, rew);
    g_audio.last_rewinding = rew;
  }

  const uint8_t duck =
      (input.vo_ducking || guest_native::GetGuestVoDuckScalar() < 0.92f) ? 1u : 0u;
  if (g_audio.api.set_dialog_ducking && duck != g_audio.last_dialog_duck) {
    g_audio.api.set_dialog_ducking(g_audio.ctx, duck);
    g_audio.last_dialog_duck = duck;
  }

  if (!drive_now) return;

  // Swap player car bank asynchronously so FMOD bank loads NEVER hitch gameplay!
  if (input.car_media != g_audio.requested_car && g_audio.api.swap_car) {
    g_audio.requested_car = input.car_media;
    const double idle = (input.idle_rpm > 300.0) ? input.idle_rpm : 850.0;
    const double red = (input.redline_rpm > 2000.0) ? input.redline_rpm : 7500.0;
    {
      std::lock_guard blk(g_audio.bank_mutex);
      g_audio.pending_car = input.car_media;
      g_audio.pending_idle_rpm = idle;
      g_audio.pending_redline_rpm = red;
      g_audio.pending_has_turbo = input.has_turbo ? 1u : 0u;
      g_audio.pending_has_sc = input.has_supercharger ? 1u : 0u;
      g_audio.has_pending_car = true;
    }
    g_audio.bank_cv.notify_one();
  }

  if (g_audio.api.push_vehicle_frame) {
    ShiftAudioVehicleFrame vf{};
    for (int k = 0; k < 3; ++k) {
      vf.position[k] = input.position[k];
      vf.velocity[k] = input.velocity[k];
      vf.right[k] = input.right[k];
      vf.forward[k] = input.forward[k];
      vf.camera_position[k] = input.camera_position[k];
      vf.camera_right[k] = input.camera_right[k];
      vf.camera_forward[k] = input.camera_forward[k];
    }
    vf.has_camera_pose = input.has_camera_pose ? 1u : 0u;
    vf.rpm = input.rpm;
    vf.idle_rpm = (input.idle_rpm > 300.0) ? input.idle_rpm : 850.0;
    vf.redline_rpm = (input.redline_rpm > 2000.0) ? input.redline_rpm : 7500.0;
    vf.throttle = input.throttle;
    vf.speed_mps = input.speed_mps;
    vf.gear = input.gear;
    vf.shifting = input.shifting ? 1u : 0u;
    vf.has_turbo = input.has_turbo ? 1u : 0u;
    vf.has_supercharger = input.has_supercharger ? 1u : 0u;
    vf.in_race = input.in_race ? 1u : 0u;
    vf.is_paused = input.is_paused ? 1u : 0u;
    vf.is_cockpit = input.is_cockpit ? 1u : 0u;
    vf.camera_view = input.camera_view;
    vf.is_electric = input.is_electric ? 1u : 0u;
    vf.time_of_day_hours = input.time_of_day_sec / 3600.0f;
    vf.engine_damage = input.engine_damage;
    vf.drivetrain_damage = input.drivetrain_damage;
    vf.active_aero_deploy = input.active_aero_deploy;
    vf.turbo_psi = input.turbo_psi;
    vf.turbo_norm_rpm = input.turbo_norm_rpm;
    vf.supercharger_norm_rpm = input.supercharger_norm_rpm;
    vf.clutch_pos = input.clutch_pos;
    vf.gear_ratio = input.gear_ratio;
    vf.top_speed_mph = input.top_speed_mph;
    vf.bov_open = input.bov_open ? 1u : 0u;
    vf.sc_is_centrifugal = input.sc_is_centrifugal ? 1u : 0u;
    for (int w = 0; w < 4; ++w) {
      vf.wheels[w].slip_ratio = input.wheels[w].slip_ratio;
      vf.wheels[w].slip_angle = input.wheels[w].slip_angle;
      vf.wheels[w].wheel_rpm = input.wheels[w].wheel_rpm;
      vf.wheels[w].load = input.wheels[w].load;
      vf.wheels[w].surface_index = input.wheels[w].surface_index;
      vf.wheels[w].surface_group = input.wheels[w].surface_group;
      vf.wheels[w].contact = input.wheels[w].contact;
      vf.wheels[w].bottom_out_force = input.wheels[w].bottom_out_force;
      vf.wheels[w].susp_vel = input.wheels[w].susp_vel;
    }
    g_audio.api.push_vehicle_frame(g_audio.ctx, &vf);
  }

  if (g_audio.api.push_other_cars) {
    const uint32_t count = static_cast<uint32_t>(std::min<size_t>(input.other_cars.size(), 12u));
    ShiftAudioOtherCar others[12]{};
    for (uint32_t i = 0u; i < count; ++i) {
      const auto& src = input.other_cars[i];
      auto& dst = others[i];
      dst.car_id = src.car_id;
      for (int k = 0; k < 3; ++k) {
        dst.position[k] = src.position[k];
        dst.velocity[k] = src.velocity[k];
      }
      dst.rpm = src.rpm;
      dst.speed_mph = src.speed_mph;
      dst.throttle = src.throttle;
      dst.slip = src.slip;
      dst.is_traffic = src.is_traffic;
      dst.archetype = src.archetype;
      dst.surface_group = src.surface_group;
      std::memcpy(dst.media_name, src.media_name, sizeof(dst.media_name));
      dst.media_name[sizeof(dst.media_name) - 1u] = '\0';
      dst.idle_rpm = src.idle_rpm;
      dst.redline_rpm = src.redline_rpm;
    }
    g_audio.api.push_other_cars(g_audio.ctx, others, count);
  }

  if (g_audio.api.set_ambience_state) {
    g_audio.api.set_ambience_state(g_audio.ctx, input.in_race ? 1.0f : 0.0f,
                                   input.pre_event ? 1.0f : 0.0f, input.is_cockpit ? 1.0f : 0.0f,
                                   input.in_race ? 0.65f : 0.25f);
  }
  if (input.has_dyn_snapshots && g_audio.api.sync_dynamics_snapshots) {
    g_audio.api.sync_dynamics_snapshots(g_audio.ctx, input.dyn_snapshots);
  }
  if (g_audio.api.sync_auth_mix) {
    ShiftAudioAuthMixDesc mix{};
    mix.valid = 1u;
    mix.category_count = 0u;
    mix.group_count = input.has_dyn_snapshots ? 9u : 0u;
    mix.car_dsp_mode = input.is_rewinding ? 1u : (input.pre_event ? 2u : (input.is_cockpit ? 3u : 0u));
    if (input.has_dyn_snapshots) {
      for (int i = 0; i < 9; ++i) mix.group_snapshot_ids[i] = input.dyn_snapshots[i];
    }
    g_audio.api.sync_auth_mix(g_audio.ctx, &mix);
  }
  if (g_audio.api.set_master_gain) {
    const float mg = REXCVAR_GET(crimson_audio_mute)
                         ? 0.0f
                         : float(std::clamp(REXCVAR_GET(crimson_audio_master_gain), 0.0, 1.0));
    g_audio.api.set_master_gain(g_audio.ctx, mg);
  }
  if (g_audio.api.set_bus_gains) {
    g_audio.api.set_bus_gains(g_audio.ctx, float(REXCVAR_GET(crimson_audio_engine_gain)),
                              float(REXCVAR_GET(crimson_audio_opponents_gain)),
                              float(REXCVAR_GET(crimson_audio_tyres_gain)),
                              float(REXCVAR_GET(crimson_audio_wind_gain)),
                              float(REXCVAR_GET(crimson_audio_ambience_gain)),
                              float(REXCVAR_GET(crimson_audio_music_gain)));
  }
  if (g_audio.api.set_full_dynamic_range) {
    g_audio.api.set_full_dynamic_range(
        g_audio.ctx, REXCVAR_GET(crimson_audio_full_dynamic_range) ? 1u : 0u);
  }
  if (g_audio.api.set_race_audio_state) {
    const int32_t mode = input.in_race ? (input.pre_event ? 1 : 2) : 0;
    g_audio.api.set_race_audio_state(g_audio.ctx, mode, 0, input.in_race ? 1 : 0, 0.0);
  }
#else
  (void)input;
#endif
}

void SetWorld(const char* world_name, const char* ribbon_name, const float spawn_pos[3]) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!world_name || !fm4_audio::ShouldAllowAudioWorldSwitch(world_name)) return;
  if (!g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (!g_audio.ctx || !g_audio.api.set_world) return;
  g_audio.api.set_world(g_audio.ctx, world_name, ribbon_name, spawn_pos);
  g_audio.current_world = world_name;
  g_audio.current_ribbon = ribbon_name ? ribbon_name : "";
#else
  (void)world_name;
  (void)ribbon_name;
  (void)spawn_pos;
#endif
}

void NotifyNotDriving() {
  g_audio.driving_active.store(false, std::memory_order_release);
  guest_native::SetNativeDrivingAudioActive(false);
}

void PlayUiEvent(const char* play_name, const char* scene, float gain) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!play_name || !g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.play_ui_event) {
    g_audio.api.play_ui_event(g_audio.ctx, play_name, scene, gain);
  }
#else
  (void)play_name;
  (void)scene;
  (void)gain;
#endif
}

void TriggerVo(const char* trigger_id, bool interrupt, int32_t variant) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!trigger_id || !g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.trigger_vo) {
    g_audio.api.trigger_vo(g_audio.ctx, trigger_id, interrupt ? 1u : 0u, variant);
  }
#else
  (void)trigger_id;
  (void)interrupt;
  (void)variant;
#endif
}

void TriggerCollision(float rel_speed_mps, const float pos[3], bool is_car_on_car, bool is_break,
                      int16_t surface_type_index, const char* prop_stem) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.trigger_collision) {
    g_audio.api.trigger_collision(g_audio.ctx, rel_speed_mps, pos, is_car_on_car ? 1u : 0u,
                                  is_break ? 1u : 0u, surface_type_index, prop_stem);
  }
#else
  (void)rel_speed_mps;
  (void)pos;
  (void)is_car_on_car;
  (void)is_break;
  (void)surface_type_index;
  (void)prop_stem;
#endif
}

void TriggerLanding(float impact_speed_mps, float air_time_s, const float pos[3],
                    uint8_t surface_hint) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.trigger_landing) {
    g_audio.api.trigger_landing(g_audio.ctx, impact_speed_mps, air_time_s, pos, surface_hint);
  }
#else
  (void)impact_speed_mps;
  (void)air_time_s;
  (void)pos;
  (void)surface_hint;
#endif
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
  out.enabled = REXCVAR_GET(crimson_native_audio);
  out.ready = g_audio.ready.load(std::memory_order_acquire);
  out.active = out.ready && out.enabled && g_audio.driving_active.load(std::memory_order_acquire);
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (out.ready) {
    std::lock_guard lock(g_audio.mutex);
    if (g_audio.ctx && g_audio.api.get_stats) {
      ShiftAudioStats st{};
      if (g_audio.api.get_stats(g_audio.ctx, &st) == 0) {
        out.has_stats = true;
        out.blocks_rendered = st.blocks_rendered;
        out.peak = st.peak;
        out.avg_block_ms = float(st.avg_block_ms);
        std::memcpy(out.active_car, st.active_car, sizeof(out.active_car));
        std::memcpy(out.now_playing, st.now_playing,
                    std::min(sizeof(out.now_playing), sizeof(st.now_playing)));
      }
    }
  }
#endif
}

void PressRadioFromUi(int dir) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.radio_press) g_audio.api.radio_press(g_audio.ctx, int32_t(dir));
#else
  (void)dir;
#endif
}

bool IsReady() { return g_audio.ready.load(std::memory_order_acquire); }
bool IsActive() {
  return g_audio.ready.load(std::memory_order_acquire) && REXCVAR_GET(crimson_native_audio);
}

uint32_t GetAudioAbiVersion() {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  return SHIFT_FORZATECH_AUDIO_ABI_VERSION;
#else
  return 0u;
#endif
}

void SetAudioSessionRecordingEnabled(bool enabled) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  g_audio.session_recording_requested.store(enabled, std::memory_order_release);
  if (!g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.set_session_recording) {
    // Toggle DLL missing-event ledger cleanly; local_pcm_ring in PullNativeStereo stays warm for F12.
    g_audio.api.set_session_recording(g_audio.ctx, enabled ? 1u : 0u);
  }
#else
  (void)enabled;
#endif
}

size_t DrainAudioMissingEvents(std::vector<diagnostics::SessionMissingEvent>& out,
                               uint32_t max_events) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!g_audio.ready.load(std::memory_order_acquire) || max_events == 0u) return 0u;
  std::vector<ShiftAudioMissingEvent> raw(max_events);
  uint32_t count = 0u;
  {
    std::lock_guard lock(g_audio.mutex);
    if (g_audio.ctx && g_audio.api.drain_missing_events) {
      count = g_audio.api.drain_missing_events(g_audio.ctx, raw.data(), max_events);
    }
  }
  out.reserve(out.size() + count);
  for (uint32_t i = 0u; i < count; ++i) {
    diagnostics::SessionMissingEvent e{};
    e.category = raw[i].category;
    e.count = raw[i].count;
    e.first_frame = raw[i].first_frame;
    e.last_frame = raw[i].last_frame;
    e.car_id = raw[i].car_id;
    std::memcpy(e.world_pos, raw[i].world_pos, sizeof(e.world_pos));
    std::memcpy(e.key, raw[i].key, sizeof(e.key));
    std::memcpy(e.detail, raw[i].detail, sizeof(e.detail));
    out.push_back(e);
  }
  return count;
#else
  (void)out;
  (void)max_events;
  return 0u;
#endif
}

uint32_t CopyRecentNativePcm(float* out_interleaved_lr, uint32_t max_frames,
                             uint32_t* out_sample_rate) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (g_audio.ready.load(std::memory_order_acquire)) {
    std::lock_guard lock(g_audio.mutex);
    if (g_audio.ctx && g_audio.api.copy_recent_pcm) {
      const uint32_t got =
          g_audio.api.copy_recent_pcm(g_audio.ctx, out_interleaved_lr, max_frames, out_sample_rate);
      if (got > 0u) return got;
    }
  }
  return g_audio.local_pcm_ring.CopyRecent(out_interleaved_lr, max_frames, out_sample_rate);
#else
  if (out_sample_rate) *out_sample_rate = 48000u;
  (void)out_interleaved_lr;
  (void)max_frames;
  return 0u;
#endif
}

void SetMasterGain(float gain) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.set_master_gain) {
    g_audio.api.set_master_gain(g_audio.ctx, std::clamp(gain, 0.0f, 1.0f));
  }
#else
  (void)gain;
#endif
}

void SetBusGains(float engine, float opponents, float tyres, float wind, float ambience,
                 float music) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.set_bus_gains) {
    g_audio.api.set_bus_gains(g_audio.ctx, engine, opponents, tyres, wind, ambience, music);
  }
#else
  (void)engine; (void)opponents; (void)tyres; (void)wind; (void)ambience; (void)music;
#endif
}

void SetFullDynamicRange(bool on) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.set_full_dynamic_range) {
    g_audio.api.set_full_dynamic_range(g_audio.ctx, on ? 1u : 0u);
  }
#else
  (void)on;
#endif
}

void SetRaceAudioState(int32_t race_mode, int32_t countdown_stage, int32_t race_kind,
                       double sequence_s) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.set_race_audio_state) {
    g_audio.api.set_race_audio_state(g_audio.ctx, race_mode, countdown_stage, race_kind, sequence_s);
  }
#else
  (void)race_mode; (void)countdown_stage; (void)race_kind; (void)sequence_s;
#endif
}

void TriggerUiCue(uint32_t cue) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.trigger_ui) {
    g_audio.api.trigger_ui(g_audio.ctx, cue);
  }
#else
  (void)cue;
#endif
}

void SyncDynamicsSnapshots(const int32_t group_snapshot_ids[9]) {
#if defined(CRIMSON_SHIFT_HAS_FORZATECH_AUDIO) && CRIMSON_SHIFT_HAS_FORZATECH_AUDIO
  if (!group_snapshot_ids || !g_audio.ready.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_audio.mutex);
  if (g_audio.ctx && g_audio.api.sync_dynamics_snapshots) {
    g_audio.api.sync_dynamics_snapshots(g_audio.ctx, group_snapshot_ids);
  }
#else
  (void)group_snapshot_ids;
#endif
}

void ApplyHostAudioSettings() {
  const float master = REXCVAR_GET(crimson_audio_mute)
                           ? 0.0f
                           : float(std::clamp(REXCVAR_GET(crimson_audio_master_gain), 0.0, 1.0));
  SetMasterGain(master);
  SetBusGains(float(REXCVAR_GET(crimson_audio_engine_gain)),
              float(REXCVAR_GET(crimson_audio_opponents_gain)),
              float(REXCVAR_GET(crimson_audio_tyres_gain)),
              float(REXCVAR_GET(crimson_audio_wind_gain)),
              float(REXCVAR_GET(crimson_audio_ambience_gain)),
              float(REXCVAR_GET(crimson_audio_music_gain)));
  SetFullDynamicRange(REXCVAR_GET(crimson_audio_full_dynamic_range));
}

}  // namespace crimson::native_audio::forzatech_audio_bridge
