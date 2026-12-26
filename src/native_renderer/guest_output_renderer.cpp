#include "native_renderer/guest_output_renderer.h"

#include <atomic>

#include <rex/system/interfaces/graphics.h>

#include "fm4_render_test.h"
#include "native_renderer/forzatech_bridge/forzatech_bridge.h"
#include "ui4_screen_logger.h"

namespace {

std::atomic<uint64_t> g_presented_frame{0};

bool ObserveRenderTestOutput(const rex::system::NativeGuestOutputRenderContext& context) {
  if (context.phase == rex::system::NativeGuestOutputPhase::kPresented) {
    const uint64_t frame = g_presented_frame.fetch_add(1, std::memory_order_relaxed) + 1;
    crimson::ui4::PollAndLog(frame);
    crimson::native_renderer::forzatech_bridge::ObserveVdSwap(context.frame_sequence);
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
