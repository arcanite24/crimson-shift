using Avalonia.Controls;
using Avalonia.Interactivity;
using CrimsonShift.Launcher.Setup;

namespace CrimsonShift.Launcher.Desktop;

public partial class MainWindow
{
    private HardwareInfo? _hardwareInfo;
    private HardwareRecommendation? _hardwareRec;
    private bool _loadingSettings;

    private async Task LoadSettingsAsync()
    {
        if (_installation is null) return;
        GraphicsStatusText.Text = "All granular ABI v30 graphics & audio sliders are also available in-game via F6.";
        var map = TomlConfig.ReadFlat(_installation.ConfigPath);
        map.TryGetValue("present_lsfg_dll", out var customLsfgDll);
        _hardwareInfo ??= await Task.Run(() => HardwareCheck.Probe(customLsfgDll));
        _hardwareRec = HardwareCheck.Recommend(_hardwareInfo);

        PopulateFrameGenerationChoices(_hardwareInfo);
        LoadSettingsFromToml(map);
        ShowHardwareProbe(_hardwareInfo, _hardwareRec);
    }

    private void PopulateFrameGenerationChoices(HardwareInfo hw)
    {
        FrameGenCombo.Items.Clear();
        FrameGenCombo.Items.Add(new ComboBoxItem { Tag = "off", Content = "Off" });
        FrameGenCombo.Items.Add(new ComboBoxItem { Tag = "mvfg", Content = "MVFG (Built-in 2x)" });
        if (hw.Gpu?.VendorId == 0x10DE)
            FrameGenCombo.Items.Add(new ComboBoxItem { Tag = "dlss", Content = "DLSS Frame Gen (RTX 40+)" });
        if (hw.HasLosslessScaling)
            FrameGenCombo.Items.Add(new ComboBoxItem { Tag = "lsfg", Content = "Lossless Scaling (Steam LSFG)" });

        LsfgPerfCheck.IsVisible = hw.HasLosslessScaling;
        LsfgFp16Check.IsVisible = hw.HasLosslessScaling;
    }

    private static string SelectedTag(ComboBox box, string fallback) =>
        (box.SelectedItem as ComboBoxItem)?.Tag?.ToString() ?? fallback;

    private static void SelectTag(ComboBox box, string value)
    {
        var match = box.Items.OfType<ComboBoxItem>()
            .FirstOrDefault(item => string.Equals(item.Tag?.ToString(), value, StringComparison.OrdinalIgnoreCase));
        if (match is not null) box.SelectedItem = match;
        else if (box.Items.Count > 0) box.SelectedIndex = 0;
    }

    private void LoadSettingsFromToml(Dictionary<string, string> map)
    {
        _loadingSettings = true;
        try
        {
            string Get(string key, string fallback) =>
                map.TryGetValue(key, out var v) && v.Length > 0 ? v : fallback;
            bool GetBool(string key, bool fallback) =>
                map.TryGetValue(key, out var v) ? !string.Equals(v, "false", StringComparison.OrdinalIgnoreCase) : fallback;

            SelectTag(RendererCombo, Get("crimson_native_renderer", "native"));
            SelectTag(BypassStageCombo, Get("crimson_native_renderer_bypass_stage", "5"));
            SelectTag(QualityCombo, Get("crimson_native_renderer_quality", "4"));

            var tw = Get("crimson_native_target_width", "0");
            var th = Get("crimson_native_target_height", "0");
            SelectTag(TargetResCombo, tw is "1920" or "2560" or "3840" && th is "1080" or "1440" or "2160"
                ? $"{tw}x{th}" : "desktop");

            SelectTag(RenderScaleCombo, Get("crimson_native_render_scale_pct", "100"));
            SelectTag(MsaaCombo, Get("crimson_native_renderer_msaa", "2"));

            var fs = GetBool("fullscreen", true);
            var borderless = GetBool("present_borderless", true);
            SelectTag(DisplayModeCombo, fs ? (borderless ? "borderless" : "fullscreen") : "windowed");
            SelectTag(VsyncModeCombo, Get("present_vsync_mode", GetBool("vsync", false) ? "on" : "off"));
            SelectTag(UpscalerCombo, Get("present_effect", "bilinear"));

            var fg = Get("present_frame_generation", "off");
            if (string.Equals(fg, "lsfg", StringComparison.OrdinalIgnoreCase) && _hardwareInfo is not { HasLosslessScaling: true })
                fg = "off";
            SelectTag(FrameGenCombo, fg);

            SelectTag(FpsLimitCombo, Get("host_present_fps_limit", "0"));
            NativeAudioCheck.IsChecked = GetBool("crimson_native_audio", true);
            WindowsHdrCheck.IsChecked = GetBool("crimson_display_hdr", false);
            HorPlusCheck.IsChecked = GetBool("crimson_shift_hor_plus", true);
            SkipCopyrightCheck.IsChecked = GetBool("crimson_shift_skip_copyright_screen", true);
            SkipIntroFmvCheck.IsChecked = GetBool("crimson_shift_skip_intro_fmv", true);
            AllowFmvSkipCheck.IsChecked = GetBool("crimson_shift_allow_fmv_skip", true);
            LsfgPerfCheck.IsChecked = GetBool("present_lsfg_performance", false);
            LsfgFp16Check.IsChecked = GetBool("present_lsfg_fp16", true);

            UpdateResolutionLine();
        }
        finally { _loadingSettings = false; }
    }

    private Dictionary<string, string> BuildGraphicsTomlUpdates()
    {
        var renderer = SelectedTag(RendererCombo, "native");
        var bypass = SelectedTag(BypassStageCombo, "5");
        var quality = SelectedTag(QualityCombo, "4");
        var resTag = SelectedTag(TargetResCombo, "desktop");
        var (tw, th) = resTag.Split('x') is [var ws, var hs] && int.TryParse(ws, out _) && int.TryParse(hs, out _)
            ? (ws, hs) : ("0", "0");
        var scale = SelectedTag(RenderScaleCombo, "100");
        var msaa = SelectedTag(MsaaCombo, "2");
        var mode = SelectedTag(DisplayModeCombo, "borderless");
        var fs = mode != "windowed";
        var borderless = mode == "borderless";
        var vsyncMode = SelectedTag(VsyncModeCombo, "off");
        var vsyncBool = vsyncMode is "on" or "adaptive";
        var upscaler = SelectedTag(UpscalerCombo, "bilinear");
        var fg = SelectedTag(FrameGenCombo, "off");
        var fpsLimit = SelectedTag(FpsLimitCombo, "0");

        var updates = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["crimson_native_renderer"] = TomlConfig.Quote(renderer),
            ["crimson_native_renderer_bypass_stage"] = bypass,
            ["crimson_native_renderer_quality"] = quality,
            ["crimson_native_target_width"] = tw,
            ["crimson_native_target_height"] = th,
            ["crimson_native_render_scale_pct"] = scale,
            ["crimson_native_renderer_msaa"] = msaa,
            ["fullscreen"] = fs ? "true" : "false",
            ["present_borderless"] = borderless ? "true" : "false",
            ["present_vsync_mode"] = TomlConfig.Quote(vsyncMode),
            ["vsync"] = vsyncBool ? "true" : "false",
            ["present_effect"] = TomlConfig.Quote(upscaler),
            ["present_frame_generation"] = TomlConfig.Quote(fg),
            ["host_present_fps_limit"] = fpsLimit,
            ["crimson_native_audio"] = NativeAudioCheck.IsChecked == true ? "true" : "false",
            ["crimson_display_hdr"] = WindowsHdrCheck.IsChecked == true ? "true" : "false",
            ["crimson_shift_hor_plus"] = HorPlusCheck.IsChecked == true ? "true" : "false",
            ["crimson_shift_skip_copyright_screen"] = SkipCopyrightCheck.IsChecked == true ? "true" : "false",
            ["crimson_shift_skip_intro_fmv"] = SkipIntroFmvCheck.IsChecked == true ? "true" : "false",
            ["crimson_shift_allow_fmv_skip"] = AllowFmvSkipCheck.IsChecked == true ? "true" : "false",
        };
        if (_hardwareInfo is { HasLosslessScaling: true })
        {
            updates["present_lsfg_performance"] = LsfgPerfCheck.IsChecked == true ? "true" : "false";
            updates["present_lsfg_fp16"] = LsfgFp16Check.IsChecked == true ? "true" : "false";
        }
        return updates;
    }

    private void GraphicsChoice_Changed(object? sender, SelectionChangedEventArgs e)
    {
        if (!_loadingSettings) UpdateResolutionLine();
    }

    private void UpdateResolutionLine()
    {
        if (ResolutionLineText is null) return;
        var renderer = SelectedTag(RendererCombo, "native") == "native" ? "Native ForzaTech" : "Xenos";
        var bypass = SelectedTag(BypassStageCombo, "5");
        var quality = SelectedTag(QualityCombo, "4") switch
        {
            "0" => "Low", "1" => "Medium", "2" => "High", "3" => "Ultra", "6" => "Next-Gen", _ => "Retail Pure",
        };
        var res = SelectedTag(TargetResCombo, "desktop") switch
        {
            "1920x1080" => "1080p", "2560x1440" => "1440p", "3840x2160" => "4K", _ => "Desktop native",
        };
        var scale = SelectedTag(RenderScaleCombo, "100");
        var msaa = SelectedTag(MsaaCombo, "2");
        var upscaler = SelectedTag(UpscalerCombo, "bilinear").ToUpperInvariant();
        var fg = SelectedTag(FrameGenCombo, "off");
        var fps = SelectedTag(FpsLimitCombo, "0");
        ResolutionLineText.Text = $"{renderer} · Stage {bypass} · {quality} · {res} ({scale}%) · {msaa}x MSAA · {upscaler}"
            + (fg != "off" ? $" · FG {fg.ToUpperInvariant()}" : "")
            + (fps == "0" ? " · Uncapped FPS" : $" · {fps} FPS");
    }

    private void ShowHardwareProbe(HardwareInfo hw, HardwareRecommendation rec)
    {
        HardwareText.Text = HardwareCheck.Describe(hw);
        RecommendationText.Text = $"Recommended: {rec.Label} — {rec.Reason}";
        if (!string.IsNullOrWhiteSpace(rec.Warning))
        {
            HardwareWarningText.Text = rec.Warning;
            HardwareWarningText.IsVisible = true;
            DriverPageButton.IsVisible = true;
        }
        else
        {
            HardwareWarningText.IsVisible = false;
            DriverPageButton.IsVisible = false;
        }
    }

    private void DriverPage_Click(object? sender, RoutedEventArgs e) =>
        Installation.Open(HardwareCheck.DriverPage(_hardwareInfo?.Gpu));

    private void UseRecommended_Click(object? sender, RoutedEventArgs e)
    {
        var rec = _hardwareRec ?? HardwareCheck.Recommend(HardwareCheck.Probe());
        _loadingSettings = true;
        try
        {
            SelectTag(RendererCombo, "native");
            SelectTag(BypassStageCombo, rec.BypassStage);
            SelectTag(QualityCombo, rec.QualityPreset);
            SelectTag(TargetResCombo, "desktop");
            SelectTag(RenderScaleCombo, "100");
            SelectTag(MsaaCombo, rec.Msaa);
            SelectTag(DisplayModeCombo, "borderless");
            SelectTag(VsyncModeCombo, "off");
            SelectTag(UpscalerCombo, rec.Upscaler);
            SelectTag(FrameGenCombo, "off");
            SelectTag(FpsLimitCombo, "0");
            NativeAudioCheck.IsChecked = true;
            HorPlusCheck.IsChecked = true;
            SkipCopyrightCheck.IsChecked = true;
            SkipIntroFmvCheck.IsChecked = true;
            AllowFmvSkipCheck.IsChecked = true;
        }
        finally { _loadingSettings = false; }
        UpdateResolutionLine();
        GraphicsStatusText.Text = $"Applied recommended preset ({rec.Label}). Click Save to write crimson_shift.toml.";
    }

    private void SaveGraphics_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null) return;
        try
        {
            TomlConfig.WriteUpdates(_installation.ConfigPath, BuildGraphicsTomlUpdates());
            ShowPanel(Panel.None);
            UpdateSummary();
            StatusText.Text = "Display & Graphics settings saved to user/config/crimson_shift.toml.";
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            GraphicsStatusText.Text = $"Could not save settings: {error.Message}";
        }
    }

    private async void ResetGraphics_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null) return;
        if (await Dialog.AskAsync(this, "Reset Crimson Shift settings",
                "Reset Display & Graphics settings to recommended Native ForzaTech defaults? Your current crimson_shift.toml will be backed up first.",
                "Reset", "Cancel") != "Reset")
            return;
        try
        {
            if (File.Exists(_installation.ConfigPath))
                File.Copy(_installation.ConfigPath, _installation.ConfigBackupPath, overwrite: true);
            UseRecommended_Click(null, new RoutedEventArgs());
            TomlConfig.WriteUpdates(_installation.ConfigPath, BuildGraphicsTomlUpdates());
            GraphicsStatusText.Text = "Reset to recommended defaults (backup saved).";
            UpdateSummary();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            GraphicsStatusText.Text = $"Reset failed: {error.Message}";
        }
    }

    private void RestoreGraphics_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null || !File.Exists(_installation.ConfigBackupPath))
        {
            GraphicsStatusText.Text = "No settings backup found.";
            return;
        }
        try
        {
            File.Copy(_installation.ConfigBackupPath, _installation.ConfigPath, overwrite: true);
            LoadSettingsFromToml(TomlConfig.ReadFlat(_installation.ConfigPath));
            GraphicsStatusText.Text = "Backup restored.";
            UpdateSummary();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            GraphicsStatusText.Text = $"Restore failed: {error.Message}";
        }
    }
}
