#pragma once

namespace rex::system {
class IGraphicsSystem;
}

namespace crimson::native_renderer {

void InstallGuestOutputRenderer(rex::system::IGraphicsSystem* graphics_system);
void UninstallGuestOutputRenderer(rex::system::IGraphicsSystem* graphics_system);

}  // namespace crimson::native_renderer
