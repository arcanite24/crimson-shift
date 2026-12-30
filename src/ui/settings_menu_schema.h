#pragma once

#include <string>
#include <vector>

#include <rex/ui/upscaler.h>

namespace crimson::ui {

struct SettingsTabSummary {
  std::string tab_id;
  std::vector<std::string> row_labels;
};

inline bool HasAvailableLsfgProvider(const std::vector<rex::ui::UpscalerInfo>& frame_generators) {
  for (const auto& fg : frame_generators) {
    if (fg.available && (fg.id == "lsfg" || fg.name == "lsfg" ||
                         fg.name.find("Lossless") != std::string::npos)) {
      return true;
    }
  }
  return false;
}

inline std::vector<SettingsTabSummary> DescribeSettingsMenuTabs(
    const std::vector<rex::ui::UpscalerInfo>& upscalers,
    const std::vector<rex::ui::UpscalerInfo>& frame_generators) {
  (void)upscalers;
  std::vector<SettingsTabSummary> tabs;

  SettingsTabSummary disp{"DISPLAY",
                          {"FULLSCREEN", "V-SYNC", "FPS LIMIT", "WINDOWS HDR", "NON-16:9 HOR+ FOV",
                           "UPSCALER", "RENDER SCALE"}};
  if (!frame_generators.empty()) {
    disp.row_labels.push_back("FRAME GENERATION");
    if (HasAvailableLsfgProvider(frame_generators)) {
      disp.row_labels.push_back("LSFG PERFORMANCE MODE");
      disp.row_labels.push_back("LSFG FP16 SHADERS");
    }
  }
  tabs.push_back(std::move(disp));

  tabs.push_back({"GRAPHICS",
                  {"RENDERER",          "XENOS BYPASS STAGE", "QUALITY PRESET",
                   "MSAA",              "SHADOW RESOLUTION",  "SHADOW CASCADES",
                   "VRS SHADING RATE",  "HDR AA RESOLVE",     "RAY TRACING MODE",
                   "RT BOUNCES",        "RT SAMPLES / PIXEL", "RT DENOISER",
                   "WEATHER QUALITY",   "WEATHER PRESET",     "ATMOSPHERE",
                   "CLOUD SHADOWS",     "PBR / IBL",          "FOLIAGE",
                   "BLOOM & GRADING",   "HEADLIGHT SHADOWS",  "WATER QUALITY",
                   "SSAO",              "SSR REFLECTIONS",    "VOLUMETRIC FOG",
                   "TONEMAPPER",        "RECOMMENDED DEFAULTS", "TRIM GPU CACHES"}});

  tabs.push_back({"AUDIO",
                  {"NATIVE FORZATECH AUDIO", "MASTER VOLUME", "MUTE", "FULL DYNAMIC RANGE",
                   "PLAYER ENGINE", "OPPONENT CARS", "TYRES & SURFACE", "WIND & AERO",
                   "AMBIENCE & CROWD", "MUSIC & SOUNDTRACK"}});

  tabs.push_back({"CONTROLS",
                  {"DIRECT-DRIVE RAW WHEEL", "WHEEL ROTATION", "FFB GAIN", "FFB DAMPER",
                   "INVERT FFB POLARITY", "COCKPIT HEAD TRACKING", "HEAD TRACKING INVERT"}});

  tabs.push_back({"PROFILE", {"GAMERTAG", "LANGUAGE (RESTART)", "SAVE BACKUPS", "SAVE SYNC"}});

  tabs.push_back({"GAMEPLAY",
                  {"SKIP COPYRIGHT SPLASH", "SKIP OPENING FMVS", "ALLOW SKIPPING ALL FMVS",
                   "SKIP LOADING MIN TIMER", "AUTO-START CAREER", "HIDE RACE HUD (F10)",
                   "DISABLE WINDOWS ECOQOS", "FORZA DASH UDP TELEMETRY"}});

  tabs.push_back({"PHOTO EXPORT", {"SAVE CLEAN PHOTO PNG (F8)", "CAPTURE DUAL ORACLE PAIR (F12)"}});
  return tabs;
}

}  // namespace crimson::ui
