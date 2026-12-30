using System.Diagnostics;
using Avalonia;
using CrimsonShift.Launcher.Setup;

namespace CrimsonShift.Launcher.Desktop;

internal static class Program
{
    [STAThread]
    public static int Main(string[] args)
    {
        var parsed = LaunchArgs.Parse(args);
        var portable = parsed.Portable || Installation.PortableRequested;

        if (parsed.IsHeadlessPrepare)
        {
            if (portable) Installation.PreparePortable();
            return GameInstaller.RunHeadlessPrepareAsync(
                parsed,
                Installation.LauncherDirectory,
                portable,
                Console.Out,
                Console.Error,
                CancellationToken.None).GetAwaiter().GetResult();
        }

        if (parsed.Play)
        {
            if (portable) Installation.PreparePortable();
            var dir = Installation.LauncherDirectory;
            var exe = GameInstaller.FindGameExecutable(dir);
            if (exe is null)
            {
                Console.Error.WriteLine("error: crimson_shift executable not found beside launcher.");
                return 1;
            }
            var dataRoot = Installation.ResolvePreferredDataRoot(dir, portable);
            try
            {
                var startInfo = GameInstaller.CreateGameStartInfo(exe, dataRoot);
                using var process = Process.Start(startInfo);
                if (process is null)
                {
                    Console.Error.WriteLine("error: failed to start crimson_shift.");
                    return 1;
                }
                process.WaitForExit();
                return process.ExitCode;
            }
            catch (Exception error)
            {
                Console.Error.WriteLine($"error: {error.Message}");
                return 1;
            }
        }

        return BuildAvaloniaApp().StartWithClassicDesktopLifetime(args);
    }

    public static AppBuilder BuildAvaloniaApp() =>
        AppBuilder.Configure<App>().UsePlatformDetect().WithInterFont().LogToTrace();
}
