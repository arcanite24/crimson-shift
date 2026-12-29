#pragma once

#include <memory>
#include <string>
#include <vector>

#include <rex/system/interfaces/graphics.h>
#include <rex/ui/imgui_dialog.h>

namespace crimson::ui {

class FrameInspector final : public rex::ui::ImGuiDialog {
 public:
  FrameInspector(rex::ui::ImGuiDrawer& imgui, rex::ui::ImmediateDrawer& drawer,
                 rex::system::IGraphicsSystem& graphics, bool replay);
  ~FrameInspector() override;
  bool is_open() const { return open_; }

 private:
  void OnDraw(ImGuiIO& io) override;
  void Preview(const rex::graphics::Fh1InspectionImage& image, size_t index);
  rex::ui::ImmediateDrawer& drawer_;
  rex::system::IGraphicsSystem& graphics_;
  std::shared_ptr<rex::graphics::Fh1FrameInspector> mailbox_;
  std::shared_ptr<const rex::graphics::Fh1FrameInspection> snapshot_;
  std::vector<std::unique_ptr<rex::ui::ImmediateTexture>> textures_;
  bool open_ = true;
  bool replay_ = false;
  int selected_surface_ = 0;
  int selected_resolve_ = 0;
  int view_ = 0;
  char dump_path_[4096] = {};
  std::string message_;
};

}  // namespace crimson::ui
