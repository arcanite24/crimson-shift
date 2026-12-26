#include "native_renderer/guest_output_renderer.h"

#include <rex/system/interfaces/graphics.h>

#include "fm4_render_test.h"

namespace {

bool ObserveRenderTestOutput(const rex::system::NativeGuestOutputRenderContext& context) {
  if (context.phase == rex::system::NativeGuestOutputPhase::kPresented) {
    crimson::fm4_render_test::ObserveOutput(context);
  }
  return false;
}

}  // namespace

namespace crimson::native_renderer {

void InstallGuestOutputRenderer(rex::system::IGraphicsSystem* graphics_system) {
  if (graphics_system) {
    graphics_system->SetNativeGuestOutputRenderer(&ObserveRenderTestOutput);
  }
}

void UninstallGuestOutputRenderer(rex::system::IGraphicsSystem* graphics_system) {
  if (graphics_system) {
    graphics_system->SetNativeGuestOutputRenderer(nullptr);
  }
}

}  // namespace crimson::native_renderer
