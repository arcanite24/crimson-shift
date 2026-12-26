// Crimson Shift - Native ForzaTech Vulkan 1.3 bridge (Wave 0A Stage 0 spine).
//
// Starts in Stage 0 Xenos mode (`crimson_native_renderer = "xenos"`) until Wave 1
// enables FM4 in shift-engine and Waves 2-4 wire verified TU4 guest struct bridges.
// Zero hardcoded FM3 or unverified FM4 guest offsets live here.

#include "native_renderer/forzatech_bridge/forzatech_bridge.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/interfaces/graphics.h>

#include "diagnostics.h"
#include "native_renderer/forzatech_bridge/bridge_view_policy.h"
#include "native_renderer/forzatech_bridge/coherent_pose_snapshot.h"
#include "native_renderer/forzatech_bridge/parity_bundle_writer.h"

#if defined(CRIMSON_SHIFT_HAS_FORZATECH_RENDER) && CRIMSON_SHIFT_HAS_FORZATECH_RENDER
#include <shift/forzatech_render_api.h>
#endif

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

REXCVAR_DEFINE_STRING(crimson_native_renderer, "xenos", "Crimson Native Renderer",
                      "Active 3D renderer backend: 'xenos' (Stage 0 reference) or 'native' "
                      "(Shift Engine ForzaTech Vulkan 1.3)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_bypass_stage, 0, "Crimson Native Renderer",
                      "Native ForzaTech Xenos bypass stage (0=off, 1..4)")
    .range(0u, 4u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_quality, 4, "Crimson Native Renderer",
                      "Native ForzaTech quality preset (0=Low .. 4=Retail Pure)")
    .range(0u, 4u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_compare, 0, "Crimson Native Renderer",
                      "Lockstep Xenos vs Native compare mode (0=off, 1..5)")
    .range(0u, 5u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_STRING(crimson_native_renderer_dll, "", "Crimson Native Renderer",
                      "Override path to shift_forzatech_render shared library")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_msaa, 4, "Crimson Native Renderer",
                      "Native ForzaTech MSAA sample count (1, 2, or 4)")
    .range(1u, 4u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_shadow_size, 2048, "Crimson Native Renderer",
                      "Native ForzaTech shadow map resolution (0, 1024, 2048, 4096)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_renderer_shadow_cascades, 3, "Crimson Native Renderer",
                      "Native ForzaTech shadow cascade count (2 or 3)")
    .range(2u, 3u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(crimson_native_anisotropy, 16.0, "Crimson Native Renderer",
                      "Native ForzaTech texture anisotropy (1..16)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_target_width, 0, "Crimson Native Renderer",
                      "Native ForzaTech render target width override (0 = swapchain)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_target_height, 0, "Crimson Native Renderer",
                      "Native ForzaTech render target height override (0 = swapchain)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(crimson_native_render_scale_pct, 100, "Crimson Native Renderer",
                      "Native ForzaTech internal render scale percentage (50..200)")
    .range(50u, 200u)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace crimson::native_renderer::forzatech_bridge {
namespace {

struct BridgeState {
  std::mutex mutex;
  MountConfig mount;
  bool installed = false;
  bool dll_loaded = false;
  bool renderer_ready = false;
  bool debug_overlay_visible = false;
  bool dual_capture_active = false;
  std::atomic<bool> game_view_active{false};
  std::atomic<bool> map_view_active{false};
  std::atomic<bool> pause_menu_open{false};
  std::atomic<bool> narrow_view{false};
  std::atomic<uint32_t> game_mode{0};
  std::string current_world;
  std::string current_ribbon;
  CoherentPoseRing<> pose_ring;
#if defined(_WIN32)
  HMODULE dll_handle = nullptr;
#else
  void* dll_handle = nullptr;
#endif
};

BridgeState g_state;

void UnloadDllLocked() {
  if (!g_state.dll_handle) return;
#if defined(_WIN32)
  FreeLibrary(g_state.dll_handle);
#else
  dlclose(g_state.dll_handle);
#endif
  g_state.dll_handle = nullptr;
  g_state.dll_loaded = false;
  g_state.renderer_ready = false;
}

}  // namespace

void Install(rex::system::IGraphicsSystem* graphics_system, const MountConfig& mount) {
  (void)graphics_system;
  std::lock_guard lock(g_state.mutex);
  g_state.mount = mount;
  g_state.installed = true;
  const std::string mode = REXCVAR_GET(crimson_native_renderer);
  REXLOG_INFO("ForzaTech render bridge installed (FM4 TU4, mode={}, stage={}, game_root={})",
              mode, REXCVAR_GET(crimson_native_renderer_bypass_stage),
              mount.game_root.string());
  diagnostics::RecordEvent("forzatech_bridge.installed",
                           {{"mode", mode},
                            {"bypass_stage",
                             std::to_string(REXCVAR_GET(crimson_native_renderer_bypass_stage))},
                            {"game_root", mount.game_root.string()}});
}

void Uninstall(rex::system::IGraphicsSystem* graphics_system) {
  (void)graphics_system;
  std::lock_guard lock(g_state.mutex);
  UnloadDllLocked();
  g_state.installed = false;
}

void ObserveVdSwap(uint64_t source_frame_seq) {
  OnVdSwapParity(source_frame_seq, false, false);
}

void ObserveSimStepComplete(uint32_t pose_ring_addr, const uint8_t* base) {
  (void)pose_ring_addr;
  (void)base;
}

void ObserveCameraHandoff(uint32_t director_addr, const uint8_t* base) {
  (void)director_addr;
  (void)base;
}

void ObserveTrackLoad(std::string_view track_name, std::string_view ribbon_name) {
  std::lock_guard lock(g_state.mutex);
  g_state.current_world.assign(track_name);
  g_state.current_ribbon.assign(ribbon_name);
}

void ObserveCarDraw(uint32_t car_obj_addr, const uint8_t* base) {
  (void)car_obj_addr;
  (void)base;
}

void ObserveRaceSession(uint32_t session_addr) { (void)session_addr; }

void ObserveGameMode(uint32_t game_mode) {
  g_state.game_mode.store(game_mode, std::memory_order_relaxed);
}

void RequestParityBundle(std::string_view name) {
  RequestNamedParityBundle(std::string(name));
}

bool ShouldBypassGuest3dDisplayLists() { return false; }
bool ShouldBypassGuestDirect3dDraws() { return false; }
bool ShouldSkipDirect3dDraw(uint32_t device, const uint8_t* base) {
  (void)device;
  (void)base;
  return false;
}

void SetViewportAspectScale(float scale) { (void)scale; }
void SetNarrowView(bool narrow) { g_state.narrow_view.store(narrow, std::memory_order_relaxed); }
void SetGameViewActive(bool active) {
  g_state.game_view_active.store(active, std::memory_order_relaxed);
}
void SetMapViewActive(bool active) {
  g_state.map_view_active.store(active, std::memory_order_relaxed);
}
void SetPauseMenuOpen(bool open) {
  g_state.pause_menu_open.store(open, std::memory_order_relaxed);
}

void ObserveMovieOpened(std::string_view guest_path, bool skip_requested) {
  (void)guest_path;
  (void)skip_requested;
}
bool IsNativeFmvActive() { return false; }
bool ConsumeNativeFmvFinished() { return false; }
void CloseNativeFmv() {}

bool IsDllLoaded() {
  std::lock_guard lock(g_state.mutex);
  return g_state.dll_loaded;
}

bool IsNativeActive() {
  std::lock_guard lock(g_state.mutex);
  return g_state.renderer_ready && REXCVAR_GET(crimson_native_renderer) == "native";
}

bool IsNativeFullBypassActive() {
  return IsNativeActive() && REXCVAR_GET(crimson_native_renderer_bypass_stage) >= 4u;
}

void GetF3TelemetrySnapshot(NativeF3TelemetrySnapshot& out) {
  out = {};
  std::lock_guard lock(g_state.mutex);
  out.dll_loaded = g_state.dll_loaded;
  out.renderer_ready = g_state.renderer_ready;
  out.bypass_stage = REXCVAR_GET(crimson_native_renderer_bypass_stage);
  out.quality_preset = REXCVAR_GET(crimson_native_renderer_quality);
  std::snprintf(out.world_spec, sizeof(out.world_spec), "%s", g_state.current_world.c_str());
}

void NotifySaveDecrypted() {}
void PrewarmPlayerCar(int32_t car_id, const char* media_name, uint64_t stable_id) {
  (void)car_id;
  (void)media_name;
  (void)stable_id;
}
bool ShouldHoldLoadingScreenForPriming() { return false; }
void RegisterLoadingScreenDeadline(uint32_t renderer_guest_addr) { (void)renderer_guest_addr; }
void TriggerCollisionVfx(const double pos[3], const float normal[3], const float vel[3],
                         float rel_speed_mps, bool should_spark, bool glass_shatter) {
  (void)pos;
  (void)normal;
  (void)vel;
  (void)rel_speed_mps;
  (void)should_spark;
  (void)glass_shatter;
}
void TriggerCollisionVfxEx(const double pos[3], const float normal[3], const float vel[3],
                           float rel_speed_mps, int32_t surface_index, bool is_scrape,
                           bool glass_shatter) {
  (void)pos;
  (void)normal;
  (void)vel;
  (void)rel_speed_mps;
  (void)surface_index;
  (void)is_scrape;
  (void)glass_shatter;
}
bool SetCarLiveryBlocks(uint64_t stable_id, const uint8_t* data, size_t data_bytes, uint32_t width,
                        uint32_t height, uint32_t format) {
  (void)stable_id;
  (void)data;
  (void)data_bytes;
  (void)width;
  (void)height;
  (void)format;
  return false;
}
bool SetCarDigitalGaugeRgba(uint64_t stable_id, const uint8_t* rgba, uint32_t width,
                            uint32_t height) {
  (void)stable_id;
  (void)rgba;
  (void)width;
  (void)height;
  return false;
}
bool SetCarDigitalGaugeBlocks(uint64_t stable_id, const uint8_t* data, size_t data_bytes,
                              uint32_t width, uint32_t height, uint32_t format) {
  (void)stable_id;
  (void)data;
  (void)data_bytes;
  (void)width;
  (void)height;
  (void)format;
  return false;
}
void ClearCarDigitalGauge(uint64_t stable_id) { (void)stable_id; }
void SetCarDamageEx(uint64_t stable_id, float body_dirt, float tyre_dirt, float overall_damage,
                    uint32_t detached_mask, uint32_t glass_broken_mask,
                    const float glass_damage[5]) {
  (void)stable_id;
  (void)body_dirt;
  (void)tyre_dirt;
  (void)overall_damage;
  (void)detached_mask;
  (void)glass_broken_mask;
  (void)glass_damage;
}
void ResetAutoExposure() {}
void PublishGuestRaceStats(const GuestRaceStatsSnapshot& stats) { (void)stats; }
void PublishGuestProfileSettings(const GuestProfileHudSettings& settings) { (void)settings; }

bool BeginDualCapture(std::string* reason_out) {
  if (!IsNativeActive()) {
    if (reason_out) *reason_out = "Native ForzaTech renderer is inactive (Stage 0 Xenos mode)";
    return false;
  }
  std::lock_guard lock(g_state.mutex);
  g_state.dual_capture_active = true;
  return true;
}

bool WaitForDualCaptureReady(DualCaptureMeta& out_meta, uint32_t timeout_ms) {
  (void)out_meta;
  (void)timeout_ms;
  return false;
}

void EndDualCapture() {
  std::lock_guard lock(g_state.mutex);
  g_state.dual_capture_active = false;
}

bool IsDualCaptureActive() {
  std::lock_guard lock(g_state.mutex);
  return g_state.dual_capture_active;
}

void GetNativeRenderUiSnapshot(NativeRenderUiSnapshot& out) {
  out = {};
  std::lock_guard lock(g_state.mutex);
  out.dll_loaded = g_state.dll_loaded;
  out.renderer_ready = g_state.renderer_ready;
  out.native_active = IsNativeActive();
  out.full_bypass = IsNativeFullBypassActive();
}

void NotifyDebugOverlayVisible(bool visible) {
  std::lock_guard lock(g_state.mutex);
  g_state.debug_overlay_visible = visible;
}

}  // namespace crimson::native_renderer::forzatech_bridge
