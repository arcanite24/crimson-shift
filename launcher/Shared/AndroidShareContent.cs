using System.IO.Compression;
using System.Text.Json;
using CrimsonShift.Launcher.Setup;

namespace CrimsonShift.Launcher.Sharing;

public sealed record ShareContent(IReadOnlyList<ShareGroup> Groups);

/// <summary>Builds the FM4 TU4 transfer groups served by AndroidShare:
/// Disc 1 (game/disc), Title Update v4 (game/update), Disc 2 packs (game/disc2-raw),
/// Marketplace DLC packs (game/dlc-raw), and optional PC saves (user/).</summary>
public static class AndroidShareContent
{
    public static ShareContent Build(string dataRoot, string? disc1Override = null)
    {
        var groups = new List<ShareGroup>();
        var disc1 = disc1Override ?? GameInstaller.ResolveDisc1Root(dataRoot);
        if (!File.Exists(Path.Combine(disc1, "default.xex")))
            throw new IOException($"FM4 Disc 1 is not extracted at {disc1}. Import Disc 1 on this PC first.");

        var gameParent = Directory.GetParent(Path.TrimEndingDirectorySeparator(disc1))?.FullName
                         ?? Path.Combine(dataRoot, "game");

        groups.Add(new ShareGroup("game", "Disc 1 play files (USA 1.0)", true, Tree(disc1, "game/disc")));

        var updateFiles = Tree(Path.Combine(gameParent, "update"), "game/update");
        if (updateFiles.Count > 0)
            groups.Add(new ShareGroup("tu4", "Title Update v4", true, updateFiles));

        var disc2Files = Tree(Path.Combine(gameParent, "disc2-raw"), "game/disc2-raw");
        if (disc2Files.Count > 0)
            groups.Add(new ShareGroup("disc2", "Disc 2 car packs", true, disc2Files));

        var dlcFiles = Tree(Path.Combine(gameParent, "dlc-raw"), "game/dlc-raw");
        if (dlcFiles.Count > 0)
            groups.Add(new ShareGroup("dlc", "Marketplace DLC packs", true, dlcFiles));

        var userRoot = GameInstaller.UserRoot(dataRoot);
        var saveFiles = Tree(userRoot, "user", rel =>
        {
            var top = rel.Split('/')[0];
            return top is not ("cache" or "crashes" or "logs" or "reports" or "save_backups" or "drivers" or "temp" or "config");
        });
        if (saveFiles.Count > 0)
            groups.Add(new ShareGroup("save", "This PC's career save", false, saveFiles));

        return new ShareContent(groups);
    }

    private static IReadOnlyList<ShareFile> Tree(string source, string destination, Func<string, bool>? include = null)
    {
        if (!Directory.Exists(source)) return [];
        return Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories)
            .Select(path => (path, relative: Path.GetRelativePath(source, path).Replace('\\', '/')))
            .Where(entry => include?.Invoke(entry.relative) ?? true)
            .Select(entry =>
            {
                var info = new FileInfo(entry.path);
                return new ShareFile(entry.path, destination + "/" + entry.relative, info.Length,
                    new DateTimeOffset(info.LastWriteTimeUtc).ToUnixTimeMilliseconds());
            })
            .ToList();
    }
}

/// <summary>Reads assets/crimson_shift_build.json packed into crimson-shift.apk so
/// the Android launcher can compare versions and self-update over Wi-Fi.</summary>
public sealed record AndroidApkInfo(string Version, long VersionCode, string Commit, string? BuiltUtc, long Bytes)
{
    public static AndroidApkInfo? TryRead(string apk)
    {
        try
        {
            using var zip = ZipFile.OpenRead(apk);
            var entry = zip.GetEntry("assets/crimson_shift_build.json");
            if (entry is null) return null;
            using var stream = entry.Open();
            using var document = JsonDocument.Parse(stream);
            var root = document.RootElement;
            var version = root.TryGetProperty("version", out var v) ? v.GetString() ?? "0.1.0" : "0.1.0";
            var commit = root.TryGetProperty("commit", out var c) ? c.GetString() ?? "" : "";
            var built = root.TryGetProperty("built_utc", out var t) ? t.GetString() : null;
            return new AndroidApkInfo(version, CodeOf(version), commit, built, new FileInfo(apk).Length);
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or JsonException or
                                       KeyNotFoundException or InvalidOperationException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    public static long CodeOf(string version)
    {
        var parts = version.Split('-')[0].Split('.');
        if (parts.Length < 3 || !int.TryParse(parts[0], out var major) || !int.TryParse(parts[1], out var minor) ||
            !int.TryParse(parts[2], out var patch))
            return 0;
        return major * 10000L + minor * 100 + patch;
    }
}
