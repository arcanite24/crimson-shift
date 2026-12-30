// Release-safe (-DNDEBUG) structural + negative-control tests for the 7-tab F6
// settings menu schema, all 15 ABI v30 graphics rows, and Steam LSFG gating.

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "ui/settings_menu_schema.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                              \
  do {                                                                                           \
    if (!(cond)) {                                                                               \
      std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);                     \
      ++g_failures;                                                                              \
    }                                                                                            \
  } while (false)

const crimson::ui::SettingsTabSummary* FindTab(
    const std::vector<crimson::ui::SettingsTabSummary>& tabs, const std::string& id) {
  for (const auto& t : tabs) {
    if (t.tab_id == id) return &t;
  }
  return nullptr;
}

bool HasRow(const crimson::ui::SettingsTabSummary* tab, const std::string& label) {
  if (!tab) return false;
  return std::find(tab->row_labels.begin(), tab->row_labels.end(), label) != tab->row_labels.end();
}

void TestSevenTabsAndAll15Abi30GraphicsRows() {
  using namespace crimson::ui;
  const auto tabs = DescribeSettingsMenuTabs({}, {});
  CHECK(tabs.size() == 7u);
  CHECK(FindTab(tabs, "DISPLAY") != nullptr);
  CHECK(FindTab(tabs, "GRAPHICS") != nullptr);
  CHECK(FindTab(tabs, "AUDIO") != nullptr);
  CHECK(FindTab(tabs, "CONTROLS") != nullptr);
  CHECK(FindTab(tabs, "PROFILE") != nullptr);
  CHECK(FindTab(tabs, "GAMEPLAY") != nullptr);
  CHECK(FindTab(tabs, "PHOTO EXPORT") != nullptr);

  const auto* gfx = FindTab(tabs, "GRAPHICS");
  const char* kAbi30Rows[] = {
      "VRS SHADING RATE",  "HDR AA RESOLVE",    "RAY TRACING MODE", "RT BOUNCES",
      "RT SAMPLES / PIXEL","RT DENOISER",       "WEATHER QUALITY",  "WEATHER PRESET",
      "ATMOSPHERE",        "CLOUD SHADOWS",     "PBR / IBL",        "FOLIAGE",
      "BLOOM & GRADING",   "HEADLIGHT SHADOWS", "WATER QUALITY",
  };
  for (const char* label : kAbi30Rows) {
    CHECK(HasRow(gfx, label));
  }

  const auto* gameplay = FindTab(tabs, "GAMEPLAY");
  CHECK(HasRow(gameplay, "SKIP COPYRIGHT SPLASH"));
  CHECK(HasRow(gameplay, "SKIP OPENING FMVS"));
  CHECK(HasRow(gameplay, "ALLOW SKIPPING ALL FMVS"));
}

void TestLsfgGatingPositiveAndNegativeControls() {
  using namespace crimson::ui;

  // Negative control 1: no frame generators -> NO FRAME GENERATION or LSFG rows!
  const auto tabs_none = DescribeSettingsMenuTabs({}, {});
  const auto* disp_none = FindTab(tabs_none, "DISPLAY");
  CHECK(!HasRow(disp_none, "FRAME GENERATION"));
  CHECK(!HasRow(disp_none, "LSFG PERFORMANCE MODE"));

  // Negative control 2: LSFG reported with available=false (Steam app NOT installed) -> NO LSFG rows!
  rex::ui::UpscalerInfo lsfg_unavail{};
  lsfg_unavail.id = "lsfg";
  lsfg_unavail.name = "Lossless Scaling";
  lsfg_unavail.available = false;
  const auto tabs_unavail = DescribeSettingsMenuTabs({}, {lsfg_unavail});
  const auto* disp_unavail = FindTab(tabs_unavail, "DISPLAY");
  CHECK(!HasRow(disp_unavail, "LSFG PERFORMANCE MODE"));
  CHECK(!HasRow(disp_unavail, "LSFG FP16 SHADERS"));

  // Positive control: LSFG installed on Steam (available=true) -> LSFG rows appear!
  rex::ui::UpscalerInfo lsfg_avail = lsfg_unavail;
  lsfg_avail.available = true;
  const auto tabs_avail = DescribeSettingsMenuTabs({}, {lsfg_avail});
  const auto* disp_avail = FindTab(tabs_avail, "DISPLAY");
  CHECK(HasRow(disp_avail, "FRAME GENERATION"));
  CHECK(HasRow(disp_avail, "LSFG PERFORMANCE MODE"));
  CHECK(HasRow(disp_avail, "LSFG FP16 SHADERS"));
}

}  // namespace

int main() {
  TestSevenTabsAndAll15Abi30GraphicsRows();
  TestLsfgGatingPositiveAndNegativeControls();
  if (g_failures > 0) {
    std::fprintf(stderr, "settings_menu_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("settings_menu_tests: ALL PASS\n");
  return 0;
}
