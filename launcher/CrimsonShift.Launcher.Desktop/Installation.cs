using System.Diagnostics;
using System.Runtime.InteropServices;
using CrimsonShift.Launcher.Setup;
using CrimsonShift.Launcher.Updates;

namespace CrimsonShift.Launcher.Desktop;

/// <summary>Binary-release installation layout for the Crimson Shift Avalonia launcher.
/// Launches prebuilt crimson_shift + shift_forzatech_{render,audio} with zero compilers.</summary>
public sealed class Installation
{
    public const string PortableMarker = PortableMode.MarkerFileName;
    public const string PortableSwitch = PortableMode.CommandLineSwitch;

    public string Root { get; }
    public string Platform { get; }
    public bool IsCheckout { get; }
    public string DataRoot { get; }
    public string Disc1Root { get; }
    public string UserRoot => GameInstaller.UserRoot(DataRoot);
    public string Logs => Path.Combine(UserRoot, "logs");
    public string ConfigPath => Path.Combine(UserRoot, "config", "crimson_shift.toml");
    public string ConfigBackupPath => Path.Combine(UserRoot, "config", "crimson_shift.toml.bak");
    public string Executable { get; }
    public string AndroidApk { get; }

    public static bool IsLinux => RuntimeInformation.IsOSPlatform(OSPlatform.Linux);
    public static bool IsMac => RuntimeInformation.IsOSPlatform(OSPlatform.OSX);
    public static bool IsIntelMac => IsMac && RuntimeInformation.ProcessArchitecture == Architecture.X64;
    public static bool IsWindows => RuntimeInformation.IsOSPlatform(OSPlatform.Windows);
    public static string Version => typeof(Installation).Assembly.GetName().Version?.ToString(3) ?? "0.1.0";

    private Installation(string root, string dataRoot, string executable, string androidApk, bool checkout)
    {
        Root = root;
        IsCheckout = checkout;
        Platform = IsMac ? (IsIntelMac ? "macos-x86_64" : "macos-arm64")
            : IsWindows ? "windows-x86_64" : "linux-x86_64";
        DataRoot = dataRoot;
        Disc1Root = GameInstaller.ResolveDisc1Root(dataRoot);
        Executable = executable;
        AndroidApk = androidApk;
    }

    public static string LauncherDirectory
    {
        get
        {
            var installed = LauncherUpdate.InstalledLauncher();
            return installed.EndsWith(".app", StringComparison.OrdinalIgnoreCase)
                ? Path.GetDirectoryName(installed)! : installed;
        }
    }

    public static bool PortableRequested =>
        PortableMode.IsRequested(LauncherDirectory, Environment.GetCommandLineArgs().Skip(1));

    public static string PortableRoot => PortableMode.DataRoot(LauncherDirectory);

    public static string DefaultInstallRoot() => GameInstaller.DefaultUserDataRoot();

    public static string InstallRootPreference => Path.Combine(DefaultInstallRoot(), "install-root.txt");

    public static bool InstallRootOverridden =>
        !string.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("CRIMSON_SHIFT_INSTALL_ROOT"))
        || !string.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("CRIMSON_SHIFT_STATE_ROOT"));

    public static string? ReadPreferredInstallRoot()
    {
        try
        {
            if (File.Exists(InstallRootPreference) &&
                File.ReadAllText(InstallRootPreference).Trim() is { Length: > 0 } chosen)
                return Path.GetFullPath(chosen);
        }
        catch (IOException) { }
        return null;
    }

    public static string ResolvePreferredDataRoot(string launcherDir, bool portableRequested, string? overrideRoot = null)
    {
        if (!string.IsNullOrWhiteSpace(overrideRoot)) return Path.GetFullPath(overrideRoot);
        return GameInstaller.ResolveDataRoot(launcherDir, portableRequested, ReadPreferredInstallRoot());
    }

    public bool CanChooseInstallRoot => !IsCheckout && !PortableRequested && !InstallRootOverridden;

    public static IReadOnlyList<string> PreparePortable()
    {
        var root = PortableRoot;
        PortableMode.EnsureWritable(root);
        var ignored = PortableMode.ApplyToEnvironment(root);
        return ignored.Select(name => $"Portable mode ignores {name}.").ToList();
    }

    public static Task<Installation> OpenAsync(string? installRoot = null)
    {
        var launcherDir = LauncherDirectory;
        var checkoutRoot = GameInstaller.FindCheckoutRoot(launcherDir);
        var root = checkoutRoot ?? launcherDir;
        var exe = GameInstaller.FindGameExecutable(launcherDir)
            ?? Path.Combine(launcherDir, "bin", IsWindows ? "crimson_shift.exe" : "crimson_shift");
        var dataRoot = ResolvePreferredDataRoot(launcherDir, PortableRequested, installRoot);
        if (installRoot is not null && !PortableRequested)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(InstallRootPreference)!);
            File.WriteAllText(InstallRootPreference, Path.GetFullPath(installRoot) + Environment.NewLine);
        }

        var apkCandidates = new[]
        {
            Path.Combine(dataRoot, "android", "crimson-shift.apk"),
            Path.Combine(root, ".local", "android", "crimson-shift.apk"),
            Path.Combine(launcherDir, "crimson-shift.apk"),
        };
        var apk = apkCandidates.FirstOrDefault(File.Exists) ?? apkCandidates[0];

        return Task.FromResult(new Installation(root, dataRoot, exe, apk, checkout: checkoutRoot is not null));
    }

    public InstallStatus Status() => GameInstaller.GetStatus(DataRoot, Disc1Root);

    public bool IsReady() => File.Exists(Executable) && Status().Ready;

    public static void Open(string target)
    {
        try
        {
            if (IsWindows) Process.Start(new ProcessStartInfo(target) { UseShellExecute = true });
            else Process.Start(new ProcessStartInfo(IsMac ? "open" : "xdg-open") { UseShellExecute = false, ArgumentList = { target } });
        }
        catch (Exception) { }
    }

    public static void Reveal(string file)
    {
        try
        {
            if (IsMac) Process.Start(new ProcessStartInfo("open") { UseShellExecute = false, ArgumentList = { "-R", file } });
            else if (IsWindows) Process.Start(new ProcessStartInfo("explorer.exe", $"/select,\"{file}\"") { UseShellExecute = true });
            else Open(Path.GetDirectoryName(file) ?? file);
        }
        catch (Exception) { }
    }
}
