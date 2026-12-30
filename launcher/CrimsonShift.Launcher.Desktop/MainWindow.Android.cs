using System.Diagnostics;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using CrimsonShift.Launcher.Sharing;

namespace CrimsonShift.Launcher.Desktop;

public partial class MainWindow
{
    private AndroidShare? _androidShare;
    private string? _selectedAndroidApk;
    private string? _adbDevice;

    private string? EffectiveApkPath()
    {
        if (!string.IsNullOrWhiteSpace(_selectedAndroidApk) && File.Exists(_selectedAndroidApk))
            return _selectedAndroidApk;
        if (_installation is not null && File.Exists(_installation.AndroidApk))
            return _installation.AndroidApk;
        return null;
    }

    private async Task LoadAndroidPanelAsync()
    {
        RefreshAndroidPanel();
        await DetectAdbDeviceAsync();
    }

    private void RefreshAndroidPanel()
    {
        if (_installation is null) return;
        var apk = EffectiveApkPath();
        if (apk is not null)
        {
            var info = new FileInfo(apk);
            var apkMeta = AndroidApkInfo.TryRead(apk);
            var ver = apkMeta is not null ? $"v{apkMeta.Version} ({apkMeta.Commit})" : "APK";
            AndroidApkText.Text = $"Staged APK: {apk} ({info.Length / (1024.0 * 1024.0):0.0} MB · {ver}). " +
                                  "Share on Wi-Fi to transfer the APK, Disc 1, Disc 2, TU v4, DLC, and saves.";
        }
        else
        {
            AndroidApkText.Text = "No crimson-shift.apk staged yet (you can still Share on Wi-Fi to transfer Disc 1, Disc 2, TU v4, and DLC to an already-installed Android app, or select an APK first).";
        }
        AndroidShareButton.Content = _androidShare is null ? "Share on Wi-Fi" : "Stop Sharing";
        AndroidShareButton.IsEnabled = !_busy;
        AndroidUsbButton.IsEnabled = !_busy && _adbDevice is not null;
    }

    private async void AndroidChooseApk_Click(object? sender, RoutedEventArgs e)
    {
        var files = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = "Select prebuilt crimson-shift.apk",
            AllowMultiple = false,
            FileTypeFilter = [new FilePickerFileType("Android APK") { Patterns = ["*.apk"] }],
        });
        if (files.Count > 0 && files[0].TryGetLocalPath() is { } path)
        {
            _selectedAndroidApk = path;
            AndroidStatusText.Text = $"Selected APK: {Path.GetFileName(path)}";
            RefreshAndroidPanel();
        }
    }

    private async void AndroidShare_Click(object? sender, RoutedEventArgs e)
    {
        if (_androidShare is not null)
        {
            StopAndroidShare();
            AndroidStatusText.Text = "Wi-Fi sharing stopped.";
            return;
        }
        if (_installation is null) return;
        var addresses = AndroidShare.LocalAddresses();
        if (addresses.Count == 0)
        {
            AndroidStatusText.Text = "No private LAN IPv4 address found. Connect this PC to the same Wi-Fi/router as your Android device.";
            return;
        }

        ShareContent content;
        try
        {
            content = await Task.Run(() => AndroidShareContent.Build(_installation.DataRoot, _installation.Disc1Root));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            AndroidStatusText.Text = $"Could not prepare game files for sharing: {ex.Message}";
            return;
        }

        var share = new AndroidShare(EffectiveApkPath(), content.Groups, new { title_id = "4D530910", tu4 = true });
        share.Activity += message => Dispatcher.UIThread.Post(() =>
        {
            AndroidStatusText.Text = message;
            AppendLog($"[AndroidShare] {message}");
        });
        try
        {
            share.Start();
        }
        catch (Exception ex) when (ex is System.Net.Sockets.SocketException or UnauthorizedAccessException)
        {
            share.Dispose();
            AndroidStatusText.Text = $"Could not start LAN share: {ex.Message}";
            return;
        }

        _androidShare = share;
        var url = share.PageUrl(addresses[0]);
        AndroidQrImage.Source = QrCode.Encode(url).ToBitmap();
        AndroidQrPanel.IsVisible = true;
        AndroidCodeText.Text = share.Code[..3] + " " + share.Code[3..];
        AndroidUrlText.Text = $"URL: {url}  ·  Enter {addresses[0]}:{share.Port} on your Android device if auto-discovery is blocked." +
                              (addresses.Count > 1 ? $" Additional IPs: {string.Join(", ", addresses.Skip(1))}." : "");
        AndroidCodePanel.IsVisible = true;

        var totalGb = content.Groups.Sum(g => g.Bytes) / (1024.0 * 1024.0 * 1024.0);
        AndroidStatusText.Text = $"Sharing {string.Join(", ", content.Groups.Select(g => g.Label))} ({totalGb:0.1} GB). " +
                                 "Allow TCP 47635 / UDP 47636 on your local network firewall if prompted.";
        AppendLog($"Started Android Wi-Fi share at {url} (code {share.Code}).");
        RefreshAndroidPanel();
    }

    private void StopAndroidShare()
    {
        _androidShare?.Dispose();
        _androidShare = null;
        AndroidQrPanel.IsVisible = false;
        AndroidQrImage.Source = null;
        AndroidCodePanel.IsVisible = false;
        RefreshAndroidPanel();
    }

    private string? FindAdb()
    {
        var name = Installation.IsWindows ? "adb.exe" : "adb";
        var home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        var roots = new List<string?>
        {
            Environment.GetEnvironmentVariable("ANDROID_HOME"),
            Environment.GetEnvironmentVariable("ANDROID_SDK_ROOT"),
            Installation.IsWindows
                ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Android", "Sdk")
                : Installation.IsMac
                    ? Path.Combine(home, "Library", "Android", "sdk")
                    : Path.Combine(home, "Android", "Sdk"),
        };
        var found = roots.Where(r => !string.IsNullOrWhiteSpace(r))
            .Select(r => Path.Combine(r!, "platform-tools", name)).FirstOrDefault(File.Exists);
        if (found is not null) return found;
        return (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator)
            .Where(d => d.Length > 0).Select(d => Path.Combine(d, name)).FirstOrDefault(File.Exists);
    }

    private async Task DetectAdbDeviceAsync()
    {
        _adbDevice = null;
        AndroidUsbButton.IsVisible = false;
        if (FindAdb() is not { } adb) return;
        try
        {
            var output = await Task.Run(() =>
            {
                using var process = Process.Start(new ProcessStartInfo(adb, "devices")
                    { UseShellExecute = false, RedirectStandardOutput = true, CreateNoWindow = true })!;
                var text = process.StandardOutput.ReadToEnd();
                if (!process.WaitForExit(8000)) process.Kill();
                return text;
            });
            _adbDevice = output.Split('\n').Skip(1)
                .Select(line => line.Trim().Split('\t'))
                .Where(parts => parts.Length == 2 && parts[1] == "device")
                .Select(parts => parts[0]).FirstOrDefault();
        }
        catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or InvalidOperationException) { }

        if (_adbDevice is not null && _panel == Panel.Android)
        {
            AndroidUsbButton.IsVisible = true;
            ToolTip.SetTip(AndroidUsbButton, $"Install crimson-shift.apk over USB to {_adbDevice}.");
            RefreshAndroidPanel();
        }
    }

    private async void AndroidUsb_Click(object? sender, RoutedEventArgs e)
    {
        if (_adbDevice is null || FindAdb() is not { } adb) return;
        var apk = EffectiveApkPath();
        if (apk is null)
        {
            AndroidStatusText.Text = "Select crimson-shift.apk first before pushing over USB.";
            return;
        }
        SetBusy(true);
        AndroidStatusText.Text = $"Installing {Path.GetFileName(apk)} on {_adbDevice} via adb…";
        try
        {
            var code = await Task.Run(() =>
            {
                using var p = Process.Start(new ProcessStartInfo(adb)
                {
                    UseShellExecute = false,
                    RedirectStandardError = true,
                    CreateNoWindow = true,
                    ArgumentList = { "-s", _adbDevice, "install", "-r", apk },
                })!;
                p.WaitForExit();
                return p.ExitCode;
            });
            AndroidStatusText.Text = code == 0
                ? $"Installed crimson-shift.apk on {_adbDevice}. Now use Share on Wi-Fi to transfer Disc 1, Disc 2, TU v4, and DLC."
                : $"adb install exited with code {code}.";
        }
        catch (Exception ex)
        {
            AndroidStatusText.Text = $"USB install failed: {ex.Message}";
        }
        finally { SetBusy(false); }
    }
}
