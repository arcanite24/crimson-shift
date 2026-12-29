#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace rex::ui {
class ImGuiDrawer;
class Presenter;
}

namespace crimson::ui {

// Lightweight F3 real-time telemetry overlay showing rendered FPS, generated FPS,
// GPU frame time, active upscaler / frame generator, Stage 3/4 bypass state, draw
// counts (drawn / resident / HiZ culled), VRAM usage, and native audio status.
class F3TelemetryOverlay {
 public:
  F3TelemetryOverlay(rex::ui::ImGuiDrawer* drawer, rex::ui::Presenter* presenter);
  ~F3TelemetryOverlay();

  void Toggle();
  void SetVisible(bool visible);
  bool IsVisible() const;

 private:
  class DialogImpl;
  std::unique_ptr<DialogImpl> dialog_;
};

}  // namespace crimson::ui
