#pragma once

namespace rex::system {
class IGraphicsSystem;
}

namespace crimson::native_renderer {

void InstallShaderCapture(rex::system::IGraphicsSystem* graphics_system);
void UninstallShaderCapture(rex::system::IGraphicsSystem* graphics_system);

}  // namespace crimson::native_renderer
