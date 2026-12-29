#pragma once

#include <functional>
#include <memory>

namespace rex::input {
class InputSystem;
}
namespace rex::ui {
class ImGuiDialog;
class ImGuiDrawer;
}  // namespace rex::ui

namespace crimson::ui {

struct SessionOverlayCallbacks {
  std::function<void()> capture_quick;
  std::function<void()> capture_deep;
  std::function<void()> capture_audio_only;
};

std::unique_ptr<rex::ui::ImGuiDialog> CreateSessionOverlay(
    rex::ui::ImGuiDrawer* drawer, rex::input::InputSystem* input_system,
    SessionOverlayCallbacks callbacks);

}  // namespace crimson::ui
