// Crimson Shift - Forza Motorsport 4 (USA + TU v4, 4D530910) on ShiftGlue

#pragma once

#include <rex/cvar.h>
#include <rex/perf/counter.h>
#include <rex/rex_app.h>

#include <rex/filesystem.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/gpu_plugin.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/system/kernel_state.h>
#include <rex/system/user_module.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/presenter.h>
#include <rex/ui/window.h>
#include <rex/ui/windowed_app_context.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#include "config/host_config.h"
#include "crash_dump.h"
#include "diagnostics.h"
#include "disc2_content.h"
#include "fm4_render_test.h"
#include "guest_native/guest_native.h"
#include "native_audio/forzatech_audio_bridge.h"
#include "native_renderer/forzatech_bridge/forzatech_bridge.h"
#include "native_renderer/guest_output_renderer.h"
#include "native_renderer/shader_capture.h"
#include "pad_script.h"
#include "ui/f3_telemetry_overlay.h"
#include "ui/hostui/host_ui.h"
#include "ui/settings_menu.h"
#include "ui4_screen_logger.h"
#include "utility_drive.h"
#include "native_renderer/forzatech_bridge/fm4_promotion_m8.h"
#include "platform/hardware_profile.h"

REXCVAR_DECLARE(std::string, gpu_backend);

class CrimsonShiftApp : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<CrimsonShiftApp>(
        new CrimsonShiftApp(ctx, "crimson_shift", PPCImageConfig));
  }

  static bool IsDefaultCvar(const char* name) {
    return rex::cvar::GetFlagSource(name) == rex::cvar::Source::kDefault;
  }

  void OnConfigurePaths(rex::PathConfig& paths) override {
    std::error_code ec;
    const std::filesystem::path exe_dir = rex::filesystem::GetExecutableFolder();
    const std::filesystem::path source = exe_dir.parent_path().parent_path().parent_path();
    const std::filesystem::path game = source / ".local" / "game";

    if (paths.game_data_root.empty() && IsDefaultCvar("game_data_root") &&
        std::filesystem::is_regular_file(game / "disc" / "default.xex", ec)) {
      paths.game_data_root = game / "disc";
    }

    // Critical FM4 multi-disc TU v4 mount: UserModule::LoadFromFile looks for
    // update:\default.xexp, update:\XMediaFacade_default.xexp, and
    // update:\SpeechFacade_default.xexp directly under update_data_root.
    const std::filesystem::path game_parent =
        !paths.game_data_root.empty() ? paths.game_data_root.parent_path() : game;
    const std::filesystem::path tu_disc001 = game_parent / "update" / "disc001";
    if (paths.update_data_root.empty() && IsDefaultCvar("update_data_root") &&
        std::filesystem::is_directory(tu_disc001, ec)) {
      paths.update_data_root = tu_disc001;
    }

    if (IsDefaultCvar("user_data_root") && paths.user_data_root.empty()) {
      paths.user_data_root = source / ".local" / "user";
      std::filesystem::create_directories(paths.user_data_root, ec);
    }
    if (IsDefaultCvar("cache_root") && paths.cache_root.empty() && !paths.user_data_root.empty()) {
      paths.cache_root = paths.user_data_root / "cache";
    }

    // Mandatory FM4 TU4 runtime defaults (prevents unpatched Base 1.0 launch and
    // Kinect/SpeechFacade xstudio init hangs).
    for (const auto& [name, value] : {
             std::pair{"xex_apply_patches", "true"},
             std::pair{"xam_xstudio_request_unsupported", "true"},
             std::pair{"gpu_read_pointer_publish_dwords", "1024"},
             std::pair{"gpu_backend", "vulkan"},
         }) {
      if (IsDefaultCvar(name)) {
        rex::cvar::SetFlagByName(name, value);
      }
    }

    crimson::diagnostics::Initialize(paths.user_data_root);
    paths.config_path = paths.user_data_root / "config" / "crimson_shift.toml";
    std::filesystem::create_directories(paths.config_path.parent_path(), ec);
    if (!std::filesystem::exists(paths.config_path, ec)) {
      std::ofstream(paths.config_path)
          << "# Crimson Shift settings, written by the in-game menu (F6).\n";
    }
    host_config_ = std::make_unique<crimson::config::HostConfig>(paths.config_path);
  }

  void OnPreSetup(rex::RuntimeConfig& config) override {
    crimson::InstallCrashDump({});
    crimson::fm4_render_test::Configure(config);
    if (config.gpu_plugin.empty()) {
      config.gpu_plugin = "fh1";
    }
    if (!config.graphics) {
      config.graphics = rex::system::LoadGpuPlugin(config.gpu_plugin, REXCVAR_GET(gpu_backend));
    }
#ifdef _WIN32
    if (IsDefaultCvar("present_render_pass_clear")) {
      rex::cvar::SetFlagByName("present_render_pass_clear", "false");
    }
#endif
    for (const auto& [name, value] : {
             std::pair{"xex_apply_patches", "true"},
             std::pair{"xam_xstudio_request_unsupported", "true"},
             std::pair{"gpu_read_pointer_publish_dwords", "1024"},
             std::pair{"clear_memory_page_state", "false"},
             std::pair{"gpu_record_thread", "false"},
             std::pair{"spirv_implicit_lod_2d", "true"},
             std::pair{"spirv_fast_pixel_math", "true"},
             std::pair{"fh1_untile_predicated_tiling", "true"},
             std::pair{"fh1_readback_resolve_sizes", "32x512,608x288,288x160"},
             std::pair{"fh1_readback_resolve_quiet_frames", "600"},
             std::pair{"fh1_readback_enclosing_sizes", "2048x2048,1024x1024"},
             std::pair{"fh1_hud_pass", "fh1"},
             std::pair{"swap_post_effect_scene_only", "false"},
             std::pair{"pinyon_shift_fh1_source_presentation", "true"},
             std::pair{"host_present_fps_limit", "0"},
         }) {
      if (IsDefaultCvar(name)) {
        rex::cvar::SetFlagByName(name, value);
      }
    }
  }

  void OnPreLaunchModule() override {
    crimson::InstallCrashDump(user_data_root());
    crimson::MountUtilityDrive(runtime(), user_data_root());
    crimson::InstallDisc2Content(runtime(), game_data_root());
    crimson::InstallPadScript(
        static_cast<rex::input::InputSystem*>(runtime()->input_system()));

    // Verify TU v4 patch payloads exist beside update_data_root.
    std::error_code ec;
    const auto upd = game_data_root().parent_path() / "update" / "disc001";
    for (const char* xexp :
         {"default.xexp", "XMediaFacade_default.xexp", "SpeechFacade_default.xexp"}) {
      if (!std::filesystem::is_regular_file(upd / xexp, ec)) {
        REXLOG_ERROR("FM4 TU v4 patch missing: {}", (upd / xexp).string());
      }
    }
  }

  void OnPostLoadXexImage() override {
    if (auto* ks = runtime() ? runtime()->kernel_state() : nullptr) {
      if (auto exe = ks->GetExecutableModule()) {
        if (const auto* info = exe->xex_module() ? exe->xex_module()->opt_execution_info()
                                                 : nullptr) {
          const uint32_t title_id = static_cast<uint32_t>(info->title_id);
          const uint32_t media_id = static_cast<uint32_t>(info->media_id);
          const uint32_t ver = static_cast<uint32_t>(info->version().value);
          REXLOG_INFO("Loaded FM4 executable: title_id=0x{:08X} media_id=0x{:08X} ver={}.{}.{}.{} (0x{:08X})",
                      title_id, media_id, info->version().major, info->version().minor,
                      info->version().build, info->version().qfe, ver);
          crimson::diagnostics::RecordEvent(
              "xex.loaded",
              {{"title_id", std::to_string(title_id)},
               {"media_id", std::to_string(media_id)},
               {"version", std::to_string(ver)}});
          if (title_id != 0x4D530910u) {
            REXLOG_ERROR("Unexpected title_id 0x{:08X} (expected FM4 0x4D530910)!", title_id);
          }
          if (ver != 0x00000408u) {
            REXLOG_ERROR(
                "FM4 TU v4 patch NOT applied on default.xex (ver=0x{:08X}, expected 0x00000408 / "
                "0.0.4.8)! Check update_data_root and --xex_apply_patches=true.",
                ver);
          }
        }
      }
    }
    if (runtime() && runtime()->memory()) {
      crimson::ui4::SetGuestMemoryBase(runtime()->memory()->virtual_membase());
      crimson::guest_native::CheckAllGuestCode(runtime()->memory()->virtual_membase());
    }
  }

  void OnPostSetup() override {
    auto* graphics = runtime() ? runtime()->graphics_system() : nullptr;
    crimson::native_renderer::InstallGuestOutputRenderer(graphics);
    crimson::native_renderer::InstallShaderCapture(graphics);

    const std::filesystem::path game_parent = game_data_root().parent_path();
    const std::filesystem::path content_root = game_parent / "content";
    const std::filesystem::path tu_root = game_parent / "update";
    const std::filesystem::path dlc_root = game_parent / "dlc-raw";
    {
      crimson::native_renderer::forzatech_bridge::MountConfig mount;
      mount.game_root = game_data_root();
      mount.tu_path = tu_root;
      mount.disc2_path = content_root;
      mount.dlc_dir = dlc_root;
      mount.cache_dir = user_data_root() / "cache" / "native_render";
      crimson::native_renderer::forzatech_bridge::Install(graphics, mount);
    }
    {
      crimson::native_audio::forzatech_audio_bridge::MountConfig audio_mount;
      audio_mount.game_root = game_data_root();
      audio_mount.tu_path = tu_root;
      audio_mount.disc2_path = content_root;
      audio_mount.dlc_dir = dlc_root;
      audio_mount.cache_dir = user_data_root() / "cache" / "native_audio";
      audio_mount.input_system =
          runtime() ? static_cast<rex::input::InputSystem*>(runtime()->input_system()) : nullptr;
      crimson::native_audio::forzatech_audio_bridge::Install(audio_mount);
    }
    crimson::fm4_render_test::Start(graphics, &app_context(), window(), [this] {
      crimson::guest_native::FlushAudioDumpWav();
      crimson::guest_native::RecordSummary();
    });

    // Apply hardware-tier defaults (desktop vs Android mobile 1080p SGSR2 75% Stage 4 60 fps)
    // for any unset cvar, verify 9/9 retail WMV9 FMV assets, and tag profile.toml.
    const auto wmv_audit =
        crimson::native_renderer::forzatech_bridge::fm4_promotion::AuditRetailFm4WmvAssets(
            game_data_root());
    REXLOG_INFO("FM4 WMV9 retail FMV audit: {}/{} verified under '{}'", wmv_audit.found,
                wmv_audit.expected, game_data_root().string());
#if defined(__ANDROID__)
    const auto hw_info = crimson::platform::ProbeActiveGpu(true);
#else
    const auto hw_info = crimson::platform::ProbeActiveGpu(false);
#endif
    const auto hw_preset = crimson::platform::RecommendHardwarePreset(hw_info);
    if (host_config_) {
      host_config_->Load();
      crimson::platform::ApplyRecommendedDefaultsIfUnset(hw_preset, *host_config_, false);
    }
    crimson::native_renderer::forzatech_bridge::fm4_promotion::WriteProfileSaveVariantTag(
        user_data_root(), rex::cvar::GetFlagByName("crimson_native_renderer"),
        static_cast<uint32_t>(
            std::atoi(rex::cvar::GetFlagByName("crimson_native_renderer_bypass_stage").c_str())),
        static_cast<uint32_t>(
            std::atoi(rex::cvar::GetFlagByName("crimson_native_renderer_quality").c_str())),
        rex::cvar::GetFlagByName("crimson_native_audio") == "true", hw_preset.tier_id,
        wmv_audit.found);

    f3_overlay_ = std::make_unique<crimson::ui::F3TelemetryOverlay>(imgui_drawer(), presenter());
    rex::ui::RegisterBind("bind_f3_telemetry", "F3", "Toggle real-time F3 telemetry overlay",
                          [this] {
                            if (f3_overlay_) f3_overlay_->Toggle();
                          });
    rex::ui::RegisterBind("bind_game_menu", "F6", "Open the in-game settings menu",
                          [this] { ToggleSettingsMenu(); });
    rex::ui::RegisterBind("bind_dual_capture", "F12",
                          "Capture synchronized Xenos vs Native dual-frame comparison",
                          [this] { TriggerDualCapture(); });
  }

  void OnShutdown() override {
    crimson::ui4::SetGuestMemoryBase(nullptr);
    crimson::fm4_render_test::Stop();
    crimson::guest_native::RecordSummary();
    crimson::native_audio::forzatech_audio_bridge::Uninstall();
    auto* graphics = runtime() ? runtime()->graphics_system() : nullptr;
    crimson::native_renderer::forzatech_bridge::Uninstall(graphics);
    crimson::native_renderer::UninstallShaderCapture(graphics);
    crimson::native_renderer::UninstallGuestOutputRenderer(graphics);
    rex::ui::UnregisterBind("bind_dual_capture");
    rex::ui::UnregisterBind("bind_game_menu");
    rex::ui::UnregisterBind("bind_f3_telemetry");
    f3_overlay_.reset();
    host_ui_.reset();
  }

  void OnPostInitLogging() override {
    const std::string perf_csv = rex::cvar::GetFlagByName("perf_log_csv");
    if (!perf_csv.empty()) {
      rex::perf::SetCsvLogPath(perf_csv);
    }
  }

 private:
  rex::ui::Presenter* presenter() const {
    auto* graphics = runtime() ? runtime()->graphics_system() : nullptr;
    return graphics ? graphics->presenter() : nullptr;
  }

  void TriggerDualCapture() {
    std::string reason;
    if (!crimson::native_renderer::forzatech_bridge::BeginDualCapture(&reason)) {
      REXLOG_WARN("F12 DualCapture skipped: {}", reason);
      return;
    }
    std::thread([this]() {
      crimson::native_renderer::forzatech_bridge::DualCaptureMeta meta{};
      if (crimson::native_renderer::forzatech_bridge::WaitForDualCaptureReady(meta, 5000u)) {
        REXLOG_INFO("F12 DualCapture ready: frame={} world={} car={} {}x{}", meta.frame_seq,
                    meta.world_name, meta.car_media_name, meta.width, meta.height);
      } else {
        REXLOG_WARN("F12 DualCapture timed out waiting for synchronized frame");
      }
      crimson::native_renderer::forzatech_bridge::EndDualCapture();
    }).detach();
  }

  void ToggleSettingsMenu() {
    if (host_ui_ && host_ui_->is_open()) {
      host_ui_->Close();
      return;
    }
    if (!host_config_) return;
    if (!host_ui_) {
      if (!presenter() || !immediate_drawer() || !window()) {
        REXLOG_WARN("Host UI: presentation is not ready");
        return;
      }
      host_ui_ = std::make_unique<crimson::hostui::HostUi>(
          *this, *presenter(), *immediate_drawer(), *window(),
          static_cast<rex::input::InputSystem*>(runtime()->input_system()), game_data_root());
    }
    crimson::ui::SettingsServices services;
    services.draw_resolution_scale = [this]() -> uint32_t {
      auto* graphics = runtime() ? runtime()->graphics_system() : nullptr;
      return graphics ? graphics->draw_resolution_scale() : 0;
    };
    services.output_size = [this]() -> std::optional<std::pair<uint32_t, uint32_t>> {
      const uint32_t width = window() ? window()->GetActualPhysicalWidth() : 0;
      const uint32_t height = window() ? window()->GetActualPhysicalHeight() : 0;
      if (!width || !height) return std::nullopt;
      return std::pair{width, height};
    };
    services.upscalers = [this]() -> std::vector<rex::ui::UpscalerInfo> {
      auto* p = presenter();
      return p ? p->GetUpscalers() : rex::ui::GetSpatialUpscalerInfos();
    };
    services.frame_generators = [this]() -> std::vector<rex::ui::UpscalerInfo> {
      auto* p = presenter();
      return p ? p->GetFrameGenerators() : std::vector<rex::ui::UpscalerInfo>{};
    };
    services.quit = [this] {
      app_context().CallInUIThread([this] {
        if (window() && OnWindowCloseRequested()) window()->RequestClose();
      });
    };
    host_ui_->Open(crimson::ui::CreateSettingsMenu(*host_ui_, *host_config_, std::move(services)));
  }

  std::unique_ptr<crimson::config::HostConfig> host_config_;
  std::unique_ptr<crimson::hostui::HostUi> host_ui_;
  std::unique_ptr<crimson::ui::F3TelemetryOverlay> f3_overlay_;
};
