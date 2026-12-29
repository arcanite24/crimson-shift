#pragma once

#include <functional>

namespace crimson::ui {

struct DebugHudCallbacks {
  std::function<void()> toggle_renderer;
  std::function<void()> capture_dual_pair;
  std::function<void()> capture_deep_pair;
  std::function<void()> capture_audio_clip;
};

// Installs the 6-tab anti-flicker F3 Debug HUD + Compact strip into ShiftGlue's
// native F3 DebugOverlayDialog.
void InstallDebugHudPanel(DebugHudCallbacks callbacks);
void UninstallDebugHudPanel();

}  // namespace crimson::ui
