#pragma once

#include <imgui.h>

namespace crimson::ui {

void ConfigureHostFonts(ImFontAtlas* atlas, float dpi_scale);
ImFont* DebugMonospaceFont();

}  // namespace crimson::ui
