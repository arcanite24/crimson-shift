#include "ui/host_style.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <rex/filesystem.h>
#include <rex/logging.h>

namespace crimson::ui {
namespace {

constexpr float kFontLogicalSize = 16.0f;
constexpr float kMonoFontLogicalSize = 13.5f;

ImFont* g_debug_mono_font = nullptr;

#if defined(_WIN32)
std::filesystem::path WindowsFontsDir() {
  wchar_t buf[MAX_PATH]{};
  const DWORD n = GetEnvironmentVariableW(L"WINDIR", buf, MAX_PATH);
  if (n > 0 && n < MAX_PATH) {
    return std::filesystem::path(buf) / "Fonts";
  }
  return "C:\\Windows\\Fonts";
}
#endif

std::vector<std::filesystem::path> MonoFontCandidates() {
  std::vector<std::filesystem::path> candidates;
#if defined(_WIN32)
  const std::filesystem::path fonts = WindowsFontsDir();
  candidates.push_back(fonts / "consola.ttf");
  candidates.push_back(fonts / "lucon.ttf");
  candidates.push_back(fonts / "cour.ttf");
#elif defined(__APPLE__)
  candidates.push_back("/System/Library/Fonts/Supplemental/Courier New.ttf");
#elif defined(__ANDROID__)
  candidates.push_back("/system/fonts/DroidSansMono.ttf");
#else
  candidates.push_back("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf");
  candidates.push_back("/usr/share/fonts/TTF/DejaVuSansMono.ttf");
#endif
  return candidates;
}

std::vector<std::filesystem::path> SystemFontCandidates() {
  std::vector<std::filesystem::path> candidates;
#if defined(_WIN32)
  const std::filesystem::path fonts = WindowsFontsDir();
  candidates.push_back(fonts / "segoeui.ttf");
  candidates.push_back(fonts / "arial.ttf");
#elif defined(__APPLE__)
  candidates.push_back("/System/Library/Fonts/Supplemental/Arial.ttf");
#elif defined(__ANDROID__)
  candidates.push_back("/system/fonts/Roboto-Regular.ttf");
#else
  candidates.push_back("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
  candidates.push_back("/usr/share/fonts/TTF/DejaVuSans.ttf");
#endif
  return candidates;
}

}  // namespace

void ConfigureHostFonts(ImFontAtlas* atlas, float dpi_scale) {
  if (!atlas) return;
  dpi_scale = std::clamp(dpi_scale, 1.0f, 4.0f);
  static const ImWchar kGlyphRanges[] = {
      0x0020, 0x024F, 0x0370, 0x03FF, 0x0400, 0x04FF, 0x2000, 0x206F, 0x20A0, 0x20CF, 0,
  };
  g_debug_mono_font = nullptr;
  for (const auto& path : SystemFontCandidates()) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) continue;
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    ImFont* font = atlas->AddFontFromFileTTF(rex::path_to_utf8(path).c_str(),
                                             kFontLogicalSize * dpi_scale, &cfg, kGlyphRanges);
    if (!font) continue;
    font->Scale = 1.0f / dpi_scale;
    ImGui::GetIO().FontDefault = font;
    break;
  }
  for (const auto& path : MonoFontCandidates()) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) continue;
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    ImFont* mono = atlas->AddFontFromFileTTF(rex::path_to_utf8(path).c_str(),
                                             kMonoFontLogicalSize * dpi_scale, &cfg, kGlyphRanges);
    if (!mono) continue;
    mono->Scale = 1.0f / dpi_scale;
    g_debug_mono_font = mono;
    break;
  }
}

ImFont* DebugMonospaceFont() { return g_debug_mono_font; }

}  // namespace crimson::ui
