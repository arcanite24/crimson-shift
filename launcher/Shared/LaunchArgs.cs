namespace CrimsonShift.Launcher.Setup;

/// <summary>Command-line options for the Crimson Shift Avalonia desktop launcher,
/// including headless Easy-Setup verbs (--recomplauncher-prepare, --play, --portable).</summary>
public sealed record LaunchArgs(
    string? PreparePath,
    string? Disc2Path,
    string? TitleUpdatePath,
    string? DlcDirectory,
    bool Play,
    bool Portable,
    string? UpdatedFrom,
    IReadOnlyList<string> RawArgs)
{
    public const string PrepareSwitch = "--recomplauncher-prepare";
    public const string Disc2Switch = "--disc2";
    public const string TitleUpdateSwitch = "--title-update";
    public const string DlcDirSwitch = "--dlc-dir";
    public const string PlaySwitch = "--play";
    public const string PortableSwitch = "--portable";
    public const string UpdatedFromSwitch = "--updated-from";

    public bool IsHeadlessPrepare => !string.IsNullOrWhiteSpace(PreparePath);

    public static LaunchArgs Parse(IReadOnlyList<string> args)
    {
        string? prepare = null;
        string? disc2 = null;
        string? titleUpdate = null;
        string? dlcDir = null;
        string? updatedFrom = null;
        var play = false;
        var portable = false;

        for (var i = 0; i < args.Count; i++)
        {
            var arg = args[i];
            if (TryMatchValue(args, ref i, PrepareSwitch, out var prepareValue))
                prepare = prepareValue;
            else if (TryMatchValue(args, ref i, Disc2Switch, out var disc2Value))
                disc2 = disc2Value;
            else if (TryMatchValue(args, ref i, TitleUpdateSwitch, out var tuValue))
                titleUpdate = tuValue;
            else if (TryMatchValue(args, ref i, DlcDirSwitch, out var dlcValue))
                dlcDir = dlcValue;
            else if (TryMatchValue(args, ref i, UpdatedFromSwitch, out var fromValue))
                updatedFrom = fromValue;
            else if (string.Equals(arg, PlaySwitch, StringComparison.OrdinalIgnoreCase))
                play = true;
            else if (string.Equals(arg, PortableSwitch, StringComparison.OrdinalIgnoreCase))
                portable = true;
        }

        return new LaunchArgs(prepare, disc2, titleUpdate, dlcDir, play, portable, updatedFrom, args);
    }

    private static bool TryMatchValue(IReadOnlyList<string> args, ref int index, string option, out string? value)
    {
        var arg = args[index];
        if (string.Equals(arg, option, StringComparison.OrdinalIgnoreCase))
        {
            value = index + 1 < args.Count ? args[++index] : null;
            return true;
        }
        var prefix = option + "=";
        if (arg.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
        {
            value = arg[prefix.Length..];
            return true;
        }
        value = null;
        return false;
    }
}
