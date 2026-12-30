using System.Globalization;
using Avalonia.Controls.Primitives;
using Avalonia.Interactivity;
using CrimsonShift.Launcher.Setup;

namespace CrimsonShift.Launcher.Desktop;

public partial class MainWindow
{
    private void LoadWheelSettings()
    {
        if (_installation is null) return;
        var map = TomlConfig.ReadFlat(_installation.ConfigPath);
        string Get(string key, string fallback) =>
            map.TryGetValue(key, out var v) && v.Length > 0 ? v : fallback;
        bool GetBool(string key, bool fallback) =>
            map.TryGetValue(key, out var v) ? string.Equals(v, "true", StringComparison.OrdinalIgnoreCase) : fallback;

        SelectTag(WheelRotationCombo, Get("crimson_wheel_rotation_deg", "900"));
        var gain = double.TryParse(Get("crimson_wheel_ffb_gain", "1.0"), CultureInfo.InvariantCulture, out var g) ? g : 1.0;
        var damper = double.TryParse(Get("crimson_wheel_ffb_damper", "0.15"), CultureInfo.InvariantCulture, out var d) ? d : 0.15;
        FfbGainSlider.Value = Math.Clamp(Math.Round(gain * 100.0), 0, 200);
        FfbDamperSlider.Value = Math.Clamp(Math.Round(damper * 100.0), 0, 100);
        UpdateWheelSliderLabels();

        WheelRawDdCheck.IsChecked = GetBool("crimson_wheel_raw_direct_drive", false);
        WheelInvertFfbCheck.IsChecked = GetBool("crimson_wheel_ffb_invert", false);
        HeadTrackingCheck.IsChecked = GetBool("head_tracking", false);
        SelectTag(HeadTrackInvertCombo, Get("head_tracking_invert", ""));
        TelemetryUdpCheck.IsChecked = GetBool("telemetry_udp", false);
        SelectTag(TelemetryFormatCombo, Get("telemetry_udp_format", "fm7"));
        TelemetryTargetBox.Text = Get("telemetry_udp_target", "127.0.0.1:5300");
        WheelStatusText.Text = "Saved directly to user/config/crimson_shift.toml and synced with the F6 Controls tab.";
    }

    private void WheelSlider_Changed(object? sender, RangeBaseValueChangedEventArgs e) => UpdateWheelSliderLabels();

    private void UpdateWheelSliderLabels()
    {
        if (FfbGainLabel is not null) FfbGainLabel.Text = $"FFB Gain ({FfbGainSlider.Value:0}%)";
        if (FfbDamperLabel is not null) FfbDamperLabel.Text = $"FFB Damper ({FfbDamperSlider.Value:0}%)";
    }

    private void SaveWheel_Click(object? sender, RoutedEventArgs e)
    {
        if (_installation is null) return;
        try
        {
            var gain = (FfbGainSlider.Value / 100.0).ToString("0.00", CultureInfo.InvariantCulture);
            var damper = (FfbDamperSlider.Value / 100.0).ToString("0.00", CultureInfo.InvariantCulture);
            var target = string.IsNullOrWhiteSpace(TelemetryTargetBox.Text) ? "127.0.0.1:5300" : TelemetryTargetBox.Text.Trim();
            var updates = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
            {
                ["crimson_wheel_raw_direct_drive"] = WheelRawDdCheck.IsChecked == true ? "true" : "false",
                ["crimson_wheel_rotation_deg"] = SelectedTag(WheelRotationCombo, "900"),
                ["crimson_wheel_ffb_gain"] = gain,
                ["crimson_wheel_ffb_damper"] = damper,
                ["crimson_wheel_ffb_invert"] = WheelInvertFfbCheck.IsChecked == true ? "true" : "false",
                ["head_tracking"] = HeadTrackingCheck.IsChecked == true ? "true" : "false",
                ["head_tracking_invert"] = TomlConfig.Quote(SelectedTag(HeadTrackInvertCombo, "")),
                ["telemetry_udp"] = TelemetryUdpCheck.IsChecked == true ? "true" : "false",
                ["telemetry_udp_format"] = TomlConfig.Quote(SelectedTag(TelemetryFormatCombo, "fm7")),
                ["telemetry_udp_target"] = TomlConfig.Quote(target),
            };
            TomlConfig.WriteUpdates(_installation.ConfigPath, updates);
            WheelStatusText.Text = "Wheel, FFB & Telemetry settings saved.";
            StatusText.Text = "Wheel & FFB settings saved to user/config/crimson_shift.toml.";
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            WheelStatusText.Text = $"Could not save Wheel & FFB settings: {error.Message}";
        }
    }
}
