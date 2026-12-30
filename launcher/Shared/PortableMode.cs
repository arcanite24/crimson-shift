namespace CrimsonShift.Launcher.Setup;

/// <summary>Portable mode keeps all game files, Title Update v4, Disc 2 packs, DLC,
/// saves, settings, logs, and caches inside a "data" folder beside the launcher.</summary>
public static class PortableMode
{
    public const string MarkerFileName = "portable.txt";
    public const string CommandLineSwitch = "--portable";
    public const string DataFolderName = "data";

    private static readonly string[] LocationOverrides =
        ["CRIMSON_SHIFT_INSTALL_ROOT", "CRIMSON_SHIFT_STATE_ROOT", "CRIMSON_SHIFT_GAME_ROOT"];

    public static bool IsRequested(string launcherDirectory, IEnumerable<string> arguments) =>
        File.Exists(Path.Combine(launcherDirectory, MarkerFileName)) ||
        arguments.Any(argument => string.Equals(argument, CommandLineSwitch, StringComparison.OrdinalIgnoreCase));

    public static string DataRoot(string launcherDirectory) =>
        Path.Combine(Path.TrimEndingDirectorySeparator(Path.GetFullPath(launcherDirectory)), DataFolderName);

    public static void EnsureWritable(string dataRoot)
    {
        var probe = Path.Combine(dataRoot, $".write-test-{Guid.NewGuid():N}");
        try
        {
            Directory.CreateDirectory(dataRoot);
            File.WriteAllText(probe, "portable");
            File.Delete(probe);
        }
        catch (Exception ex) when (ex is UnauthorizedAccessException or IOException or NotSupportedException
                                       or System.Security.SecurityException)
        {
            throw new IOException(
                $"Crimson Shift cannot write to {dataRoot} ({ex.Message.TrimEnd('.')}). A portable install keeps " +
                "your game data, settings, and saves beside the launcher, so that folder must be writable. Move the " +
                $"launcher folder to a writable location, or delete {MarkerFileName} to use the default app data folder.",
                ex);
        }
    }

    public static IReadOnlyList<string> ApplyToEnvironment(string dataRoot)
    {
        var temporary = Path.Combine(dataRoot, "temp");
        Directory.CreateDirectory(temporary);
        foreach (var name in OperatingSystem.IsWindows() ? new[] { "TEMP", "TMP" } : new[] { "TMPDIR" })
            Environment.SetEnvironmentVariable(name, temporary);
        var ignored = new List<string>();
        foreach (var name in LocationOverrides)
        {
            if (string.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable(name))) continue;
            ignored.Add(name);
            Environment.SetEnvironmentVariable(name, null);
        }
        return ignored;
    }
}
