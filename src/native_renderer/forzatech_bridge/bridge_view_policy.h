#pragma once

#include <cstdint>

namespace crimson::native_renderer::forzatech_bridge {

// Pure FM4 view-ownership policy deciding when Native ForzaTech 3D owns the frame.
// Explicitly accounts for FM4 Homespace/Autovista, World Tour globe, Livery/Thumbnail
// readback views, and Replay Theatre.
inline bool ShouldAllowNativeValid3d(bool has_player, bool load_game_ready, bool camera_valid,
                                     bool is_homespace_or_autovista, bool pause_open,
                                     bool rewind_or_replay_active, bool game_view_active,
                                     bool narrow_view, bool host_ui_open, bool world_pass_ever,
                                     bool world_pass_recent, bool world_tour_globe_active,
                                     bool livery_or_thumb_readback_view) {
  if (world_tour_globe_active || livery_or_thumb_readback_view) return false;
  if (!has_player || !load_game_ready || !camera_valid) return false;
  if (is_homespace_or_autovista || pause_open || rewind_or_replay_active) return true;
  if (world_pass_ever && !world_pass_recent) return false;
  if (game_view_active) return true;
  return narrow_view && world_pass_recent && !host_ui_open;
}

// Pure 2D-only UI4 swap routing policy: routes to hud_only_diff_mode=1 (black
// 2D background behind UI4) ONLY when valid_3d is false under UI4 ownership
// or compare=4/5 with a recorded UI4 stream.
inline bool ShouldAllow2dUi4Only(bool valid_3d, bool ui4_owns_hud, uint32_t compare_mode,
                                 bool has_submit_ui4_stream, bool has_ui4_frame) {
  if (valid_3d) return false;
  return (ui4_owns_hud && compare_mode == 0u) ||
         (has_submit_ui4_stream &&
          (compare_mode == 4u || compare_mode == 5u || ui4_owns_hud) && has_ui4_frame);
}

// Pure Stage 5 Zero-Xenos full-lifecycle bypass policy: keeps full Xenos bypass
// (0 draws, 0 resolves, 0 GPU->CPU readbacks) active across 100% of frames
// (boot, menus, homespace, garage, race, pause, telemetry, post-race, autovista)
// when bypass_stage >= 5 and native UI4 executor is active, while strictly
// disabling it for lockstep compare=1..5, F12 dual-capture, and parity bundles.
inline bool ShouldEnableStage5ZeroXenos(bool renderer_is_native, uint32_t bypass_stage,
                                        bool ui4_elide_enabled, uint32_t compare_mode,
                                        bool dual_cap_active, bool parity_force) {
  return renderer_is_native && (bypass_stage >= 5u) && ui4_elide_enabled && compare_mode == 0u &&
         !dual_cap_active && !parity_force;
}

// Pure dynamic Stage 4/5 readback exemption policy: Stage 5 Zero-Xenos clears
// all Xenos GPU->CPU readback exemptions (0 readbacks, 100% native UI4/Gauge/
// Livery/Thumbnail/FMV); Stage 4 keeps them active during menus, Homespace,
// cockpit digital gauges, and the post-load warm-up window.
inline bool ShouldEnableReadbackExemptions(bool in_menu_or_livery, bool is_homespace_or_autovista,
                                           bool cockpit_camera_active,
                                           uint32_t frames_since_track_load,
                                           uint32_t warmup_frames = 60u,
                                           bool stage5_zero_xenos = false) {
  if (stage5_zero_xenos) return false;
  if (in_menu_or_livery || is_homespace_or_autovista || cockpit_camera_active) return true;
  return frames_since_track_load < warmup_frames;
}

inline bool ShouldDrawNativeHud(uint32_t compare_mode, bool dual_capture_active,
                                uint32_t bypass_stage, bool full_bypass_active,
                                bool holding_stage4_exit, bool pure_driving_stage4,
                                bool req_has_hud, bool hud_enabled) {
  if (!hud_enabled) return false;
  if (compare_mode == 4u || compare_mode == 5u) return true;
  if (dual_capture_active && compare_mode == 3u && bypass_stage >= 4u && pure_driving_stage4) {
    return true;
  }
  return compare_mode == 0u && (full_bypass_active || holding_stage4_exit) &&
         pure_driving_stage4 && !req_has_hud;
}

// Pure Stage 4/5 HUD composite suppression policy: skips Xenos Stage 3 HUD
// compositing whenever the host UI is open or Native Stage 4/5 UI4 owns the HUD
// in normal gameplay (compare_mode == 0), while keeping Xenos HUD intact for
// lockstep compare=1..5 and hybrid Stage 3 overlays.
inline bool ComputeSkipHudComposite(uint32_t compare_mode, bool host_ui_open, bool draw_native_hud,
                                    bool separate_hud_overlay, bool ui4_owns_hud = false) {
  if (host_ui_open) return true;
  if (compare_mode != 0u) return false;
  return draw_native_hud || separate_hud_overlay || ui4_owns_hud;
}

// Pure ShiftFrameDesc::hud_only_diff_mode policy:
//   1 = compare=4/5 UI4-only over black (matches Xenos LEFT under native_3d_bypass_frame_)
//       OR 2D-only UI4 pass when valid_3d is false (Boot/Menus/Loading)
//   2 = suppress legacy synthesized Stage 4 HUD inside record_frame (separate_hud_overlay
//       or guest-authoritative UI4 stream owns the HUD over live 3D)
//   0 = normal Stage 4 HUD inside record_frame
inline uint8_t ResolveHudOnlyDiffMode(uint32_t compare_mode, bool separate_hud_overlay,
                                      bool allow_2d_ui4_only = false, bool ui4_owns_hud = false) {
  if (allow_2d_ui4_only || compare_mode == 4u || compare_mode == 5u) return 1u;
  if (separate_hud_overlay || ui4_owns_hud) return 2u;
  return 0u;
}

inline bool ShouldCloseNativeFmv(bool native_finished, bool valid_3d_active,
                                 bool guest_poll_seen, uint64_t now_ns,
                                 uint64_t last_guest_poll_ns,
                                 uint64_t poll_timeout_ns = 400'000'000ull) {
  if (native_finished || valid_3d_active) return true;
  if (guest_poll_seen && last_guest_poll_ns > 0u && now_ns > last_guest_poll_ns &&
      (now_ns - last_guest_poll_ns) >= poll_timeout_ns) {
    return true;
  }
  return false;
}

// Pure temporal upscaler / MVFG motion-vector eligibility policy (Wave P5):
// Enables ShiftFrameDesc::want_motion_vectors and exports ShiftRenderFrameOutput
// depth_view + motion_view to ShiftGlue's presenter ONLY when:
//   - presenter requested motion vectors (DLSS, FSR 2/3/4, XeSS, SGSR2, TAA, MVFG),
//   - we are in normal full-screen native mode (compare_mode == 0),
//   - not rendering a 2D-only UI4 / FMV pass, and
//   - stored depth/motion dimensions exactly match render_w x render_h.
inline bool ShouldRequestNativeMotionVectors(bool req_want_motion_vectors, bool allow_2d_ui4_only,
                                             bool fmv_now, uint32_t compare_mode) {
  return req_want_motion_vectors && !allow_2d_ui4_only && !fmv_now && compare_mode == 0u;
}

inline bool ShouldExportNativeMotionViews(uint32_t compare_mode, bool req_want_motion_vectors,
                                          uint32_t render_w, uint32_t render_h,
                                          uint32_t depth_w, uint32_t depth_h,
                                          uint64_t depth_view, uint64_t motion_view) {
  return compare_mode == 0u && req_want_motion_vectors && render_w > 0u && render_h > 0u &&
         depth_w == render_w && depth_h == render_h && depth_view != 0u && motion_view != 0u;
}

// Pure Stage 5 scene_cull elision policy: permits early-returning verified TU4
// guest 3D cull/pack/submit passes ONLY when Stage 5 Zero-Xenos is active, the
// native Vulkan renderer is ready, scene_cull is enabled, and no lockstep
// compare or F12 dual-capture oracle is active.
inline bool ShouldElideStage5SceneCull(bool stage5_zero_xenos, bool renderer_ready,
                                       bool scene_cull_enabled, uint32_t compare_mode,
                                       bool dual_cap_active) {
  return stage5_zero_xenos && renderer_ready && scene_cull_enabled && compare_mode == 0u &&
         !dual_cap_active;
}

// Pure graphics preset override policy: never force apply_overrides=1 on Retail
// Pure (preset 4) or standard presets unless the user selected Custom (preset 5)
// or explicitly enabled a non-default granular NextGen/RT/post-FX override.
inline bool ShouldApplyGraphicsOverrides(uint8_t quality_preset,
                                         bool any_granular_override_nonzero) {
  constexpr uint8_t kQualityCustom = 5u;
  return (quality_preset == kQualityCustom) || any_granular_override_nonzero;
}

}  // namespace crimson::native_renderer::forzatech_bridge
