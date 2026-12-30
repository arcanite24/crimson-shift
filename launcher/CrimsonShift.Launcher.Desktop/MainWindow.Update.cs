using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Interactivity;
using CrimsonShift.Launcher.Updates;

namespace CrimsonShift.Launcher.Desktop;

public partial class MainWindow
{
    private AvailableUpdate? _update;
    private bool _updateConfirming;

    private string? ReleaseJson => _installation is null ? null
        : Path.Combine(_installation.Root, "config", "release.json");

    private string CurrentReleaseVersion() =>
        ReleaseJson is { } json && LauncherUpdate.ReadRelease(json) is { } release
            ? release.Version : Installation.Version;

    private async Task StartUpdateCheckAsync()
    {
        if (ReleaseJson is not { } json) return;
        VersionText.Text = $"Crimson Shift {CurrentReleaseVersion()} · Forza Motorsport 4 TU4 · Independent clean-room project";
        var arguments = Environment.GetCommandLineArgs();
        var updated = Array.IndexOf(arguments, LauncherUpdate.UpdatedArgument);
        if (updated > 0 && updated + 1 < arguments.Length)
            StatusText.Text = $"Updated from Crimson Shift {arguments[updated + 1]}. Your game data, saves, and settings were kept.";
        try { await LauncherUpdate.CleanUpAsync(LauncherUpdate.InstalledLauncher()); }
        catch (Exception error) { AppendLog($"Update cleanup skipped: {error.Message}"); }

        if (_installation!.IsCheckout || !LauncherUpdate.CheckEnabled || !File.Exists(json))
            return;
        try
        {
            using var client = LauncherUpdate.CreateClient(CurrentReleaseVersion());
            _update = await LauncherUpdate.CheckAsync(client, json, CancellationToken.None);
        }
        catch (Exception error)
        {
            AppendLog($"Could not check for updates: {error.Message}");
            return;
        }
        if (_update is null) return;
        UpdateButton.Content = $"Update to {_update.Version}";
        UpdateButton.IsVisible = true;
    }

    private async void Update_Click(object? sender, RoutedEventArgs e)
    {
        if (_update is not { } update) return;
        if (_mode is Mode.Installing or Mode.Playing or Mode.Loading)
        {
            StatusText.Text = "Close the game and wait for setup to finish, then update.";
            return;
        }
        if (!_updateConfirming)
        {
            _updateConfirming = true;
            var size = update.Size > 0 ? $" ({update.Size / (1024.0 * 1024.0):0} MB)" : "";
            StatusText.Text = $"Crimson Shift {update.Version}{size} will download and restart the launcher. Your game data, saves, and settings stay intact.";
            UpdateButton.Content = "Download and Restart";
            return;
        }

        var installed = LauncherUpdate.InstalledLauncher();
        try { LauncherUpdate.EnsureWritable(installed); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            StatusText.Text = $"Launcher folder is not writable ({installed}). Download the update manually.";
            if (update.ReleaseUrl.StartsWith("https://", StringComparison.Ordinal)) Installation.Open(update.ReleaseUrl);
            return;
        }

        UpdateButton.IsEnabled = false;
        PrimaryButton.IsEnabled = false;
        var staging = LauncherUpdate.StagingRoot(installed);
        try
        {
            _cancel?.Dispose();
            _cancel = new CancellationTokenSource();
            using var client = LauncherUpdate.CreateClient(CurrentReleaseVersion());
            var progress = new Progress<double>(fraction =>
                StatusText.Text = $"Downloading Crimson Shift {update.Version}: {fraction:P0}");
            var download = await LauncherUpdate.DownloadAsync(client, update, staging, progress, _cancel.Token);
            StatusText.Text = "Installing new Crimson Shift launcher…";
            var unpacked = await LauncherUpdate.UnpackAsync(download, staging, _cancel.Token);
            LauncherUpdate.Swap(LauncherUpdate.Plan(unpacked, installed));
            LauncherUpdate.Restart(installed, Environment.GetCommandLineArgs()[1..], CurrentReleaseVersion());
            (Avalonia.Application.Current?.ApplicationLifetime as IClassicDesktopStyleApplicationLifetime)?.Shutdown();
        }
        catch (Exception error)
        {
            try { if (Directory.Exists(staging)) Directory.Delete(staging, recursive: true); }
            catch (Exception) { }
            StatusText.Text = $"Update failed (launcher unchanged): {error.Message}";
            UpdateButton.IsEnabled = true;
            UpdateButton.Content = $"Update to {update.Version}";
            _updateConfirming = false;
            ShowMode(_mode);
        }
    }
}
