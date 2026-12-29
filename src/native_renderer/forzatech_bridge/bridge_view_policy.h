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

// Pure dynamic Stage 4 readback exemption policy: keeps Xenos GPU->CPU readbacks
// active during menus, Homespace/Autovista, livery/thumbnail generation, cockpit
// digital gauges, and the post-load warm-up window, then clears them in steady
// driving so ShiftGlue stage4_full_skip reaches 0 Xenos draws/fences.
inline bool ShouldEnableReadbackExemptions(bool in_menu_or_livery, bool is_homespace_or_autovista,
                                           bool cockpit_camera_active,
                                           uint32_t frames_since_track_load,
                                           uint32_t warmup_frames = 60u) {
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

// Pure Stage 4 HUD composite suppression policy: skips Xenos Stage 3 HUD
// compositing whenever the host UI is open or Native Stage 4 owns the HUD in
// normal gameplay (compare_mode == 0), while keeping Xenos HUD intact for
// lockstep compare=1..5 and hybrid Stage 3 overlays (Pause/Rewind/Pre-Event).
inline bool ComputeSkipHudComposite(uint32_t compare_mode, bool host_ui_open, bool draw_native_hud,
                                    bool separate_hud_overlay) {
  if (host_ui_open) return true;
  if (compare_mode != 0u) return false;
  return draw_native_hud || separate_hud_overlay;
}

// Pure ShiftFrameDesc::hud_only_diff_mode policy:
//   1 = compare=4 HUD-only transmittance diff pass
//   2 = suppress HUD inside scene record_frame (separate_hud_overlay draws crisp post-upscale HUD)
//   0 = normal Stage 4 HUD inside record_frame (including compare=5 lockstep SBS)
inline uint8_t ResolveHudOnlyDiffMode(uint32_t compare_mode, bool separate_hud_overlay) {
  if (compare_mode == 4u) return 1u;
  if (separate_hud_overlay) return 2u;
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

}  // namespace crimson::native_renderer::forzatech_bridge
