#include "ui/f3_telemetry_overlay.h"

#include <chrono>
#include <cstdio>
#include <string>

#include <imgui.h>
#include <rex/cvar.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/presenter.h>

#include "native_audio/forzatech_audio_bridge.h"
#include "native_renderer/forzatech_bridge/forzatech_bridge.h"

namespace crimson::ui {

class F3TelemetryOverlay::DialogImpl final : public rex::ui::ImGuiDialog {
 public:
  DialogImpl(rex::ui::ImGuiDrawer* drawer, rex::ui::Presenter* presenter)
      : rex::ui::ImGuiDialog(drawer), presenter_(presenter) {}

  void SetVisible(bool v) {
    visible_.store(v, std::memory_order_release);
    native_renderer::forzatech_bridge::NotifyDebugOverlayVisible(v);
  }
  bool IsVisible() const { return visible_.load(std::memory_order_acquire); }

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (!visible_.load(std::memory_order_acquire)) return;

    const float rendered_fps = (io.Framerate > 0.1f) ? io.Framerate : 0.0f;
    const bool fg_active = presenter_ && presenter_->IsFrameGenerating();
    const uint32_t fg_mult = fg_active ? presenter_->FrameGenerationMultiplier() : 1u;
    const float generated_fps = rendered_fps * float(fg_mult);

    native_renderer::forzatech_bridge::NativeRenderUiSnapshot rs{};
    native_renderer::forzatech_bridge::GetNativeRenderUiSnapshot(rs);
    native_audio::forzatech_audio_bridge::AudioDebugUiSnapshot as{};
    native_audio::forzatech_audio_bridge::GetAudioDebugUiSnapshot(as);

    const std::string upscaler = rex::cvar::GetFlagByName("present_effect");
    const uint32_t stage =
        static_cast<uint32_t>(std::atoi(rex::cvar::GetFlagByName("crimson_native_renderer_bypass_stage").c_str()));

    ImGui::SetNextWindowPos(ImVec2(12.0f, 12.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.72f);
    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
    if (ImGui::Begin("##CrimsonF3Telemetry", nullptr, kFlags)) {
      ImGui::Text("Crimson Shift FM4 TU4 | %s (Stage %u%s)",
                  rs.native_active ? "Native ForzaTech" : "Xenos", stage,
                  rs.full_bypass ? " Zero-Xenos" : "");
      if (fg_active) {
        ImGui::Text("FPS: %.1f rendered / %.1f generated (%ux FG) | GPU: %.2f ms",
                    rendered_fps, generated_fps, fg_mult, rs.gpu_frame_ms);
      } else {
        ImGui::Text("FPS: %.1f rendered | GPU: %.2f ms | Upscaler: %s",
                    rendered_fps, rs.gpu_frame_ms, upscaler.empty() ? "bilinear" : upscaler.c_str());
      }
      if (rs.has_stats) {
        const double vram_used_mb = double(rs.vram_used_bytes) / (1024.0 * 1024.0);
        const double vram_bud_mb = double(rs.vram_budget_bytes) / (1024.0 * 1024.0);
        ImGui::Text("Res: %ux%u %uxMSAA | Draws: %u/%u (HiZ: %u) | Cars: %u | VRAM: %.0f/%.0f MB",
                    rs.render_w, rs.render_h, rs.msaa, rs.draws_drawn, rs.resident_draws,
                    rs.hiz_culled, rs.loaded_cars, vram_used_mb, vram_bud_mb);
      }
      ImGui::Text("Audio: %s%s (peak=%.2f, %.2f ms)",
                  as.active ? "Native FMOD" : (as.enabled ? "Mounting" : "Guest"),
                  as.active_car[0] ? (std::string(" [") + as.active_car + "]").c_str() : "",
                  as.peak, as.avg_block_ms);
    }
    ImGui::End();
  }

 private:
  rex::ui::Presenter* presenter_ = nullptr;
  std::atomic<bool> visible_{false};
};

F3TelemetryOverlay::F3TelemetryOverlay(rex::ui::ImGuiDrawer* drawer, rex::ui::Presenter* presenter) {
  if (drawer) {
    dialog_ = std::make_unique<DialogImpl>(drawer, presenter);
  }
}

F3TelemetryOverlay::~F3TelemetryOverlay() {
  if (dialog_) dialog_->SetVisible(false);
}

void F3TelemetryOverlay::Toggle() {
  if (dialog_) dialog_->SetVisible(!dialog_->IsVisible());
}

void F3TelemetryOverlay::SetVisible(bool visible) {
  if (dialog_) dialog_->SetVisible(visible);
}

bool F3TelemetryOverlay::IsVisible() const { return dialog_ && dialog_->IsVisible(); }

}  // namespace crimson::ui
