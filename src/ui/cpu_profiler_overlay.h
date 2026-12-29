#pragma once

#include <memory>

namespace rex::ui {
class ImGuiDialog;
class ImGuiDrawer;
}  // namespace rex::ui

namespace crimson::diagnostics {
struct CpuProfilerSummary;
}  // namespace crimson::diagnostics

namespace crimson::ui {

void DrawCpuProfilerPanelContents(const diagnostics::CpuProfilerSummary& summary,
                                  bool show_toggle_button);
std::unique_ptr<rex::ui::ImGuiDialog> CreateCpuProfilerOverlay(rex::ui::ImGuiDrawer* drawer);

}  // namespace crimson::ui
