#pragma once

#include <functional>
#include <string>
#include <vector>

namespace rex::ui {
class Presenter;
}

namespace crimson::ui {

using BugReportToastFn =
    std::function<void(const std::string& label, const std::string& title,
                       const std::string& subtext)>;

void SaveBugReportPair(rex::ui::Presenter* presenter, BugReportToastFn post_toast = {});
void SaveSessionBookmark(rex::ui::Presenter* presenter, bool deep, bool audio_only,
                         BugReportToastFn post_toast = {});
void WaitForBugReportCapture();

struct PendingQuickTagInfo {
  bool open = false;
  std::string bookmark_id;
  std::string bookmark_dir;
  bool deep = false;
  bool audio_only = false;
};

PendingQuickTagInfo GetPendingQuickTagInfo();
void CommitPendingQuickTag(const std::vector<std::string>& tags, const std::string& note);
void DismissPendingQuickTag();

}  // namespace crimson::ui
