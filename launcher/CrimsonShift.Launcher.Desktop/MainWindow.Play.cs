using System.Diagnostics;
using CrimsonShift.Launcher.Setup;

namespace CrimsonShift.Launcher.Desktop;

public partial class MainWindow
{
    private static bool IsGpuLoss(long exitCode) =>
        exitCode == 1309 || (!Installation.IsWindows && exitCode == (1309 & 0xFF));

    private async Task PlayAsync()
    {
        if (_installation is null) return;
        _log.Clear();
        LogBox.Text = "";
        StatusText.Text = "";
        ShowMode(Mode.Playing);
        _cancel = new CancellationTokenSource();
        SetProgress(-1, "Launching Crimson Shift (Forza Motorsport 4 TU4 · Native ForzaTech)…");
        AppendLog($"Launching prebuilt binary: {_installation.Executable}");

        try
        {
            var startInfo = GameInstaller.CreateGameStartInfo(_installation.Executable, _installation.DataRoot, _installation.Disc1Root);
            using var process = Process.Start(startInfo)
                ?? throw new InvalidOperationException("Failed to start crimson_shift.");
            using var registration = _cancel.Token.Register(() =>
            {
                try { process.Kill(entireProcessTree: true); } catch (InvalidOperationException) { }
            });
            await process.WaitForExitAsync(CancellationToken.None);
            var cancelled = _cancel.IsCancellationRequested;
            _cancel = null;

            if (cancelled)
            {
                ShowFailure("Game stopped", "Click Play whenever you are ready to race again.");
                return;
            }
            if (process.ExitCode == 0)
            {
                AppendLog("Crimson Shift exited cleanly.");
                ShowMode(Mode.Ready);
                return;
            }
            if (IsGpuLoss(process.ExitCode))
            {
                ShowFailure("The graphics driver stopped responding",
                    "Update your Vulkan 1.3 GPU driver or lower Quality Preset / Render Scale in Display & Graphics.");
                return;
            }
            ShowFailure("Crimson Shift stopped unexpectedly",
                $"Exited with code {process.ExitCode}. Open Logs to inspect user/logs/runtime.log.");
        }
        catch (FileNotFoundException error)
        {
            _cancel = null;
            ShowFailure("Game files missing", error.Message, Mode.Setup);
        }
        catch (Exception error)
        {
            _cancel = null;
            ShowFailure("Could not start Crimson Shift", error.Message);
        }
    }
}
