namespace CrimsonShift.Launcher.Setup;

/// <summary>Reads Save Sync manifests (&lt;folder&gt;/devices/*.toml) and this device's
/// state (&lt;userRoot&gt;/config/save_sync.toml) to report cross-device save sync status,
/// plus manages safe timestamped profile backups.</summary>
public static class SaveSyncStatus
{
    public static string Describe(string folder, string userRoot)
    {
        if (string.IsNullOrWhiteSpace(folder)) return "Save sync is turned off.";
        if (!Directory.Exists(folder)) return "The save sync folder is not reachable.";
        var state = TomlConfig.ReadFlat(Path.Combine(userRoot, "config", "save_sync.toml"));
        state.TryGetValue("device_id", out var ownId);
        state.TryGetValue("current", out var current);
        var history = Split(state.GetValueOrDefault("history"));
        var devices = Path.Combine(folder, "devices");
        string? newer = null, different = null;
        var others = 0;
        if (Directory.Exists(devices))
        {
            foreach (var path in Directory.EnumerateFiles(devices, "*.toml"))
            {
                var id = Path.GetFileNameWithoutExtension(path);
                if (id.Length != 32 || id == ownId) continue;
                var manifest = TomlConfig.ReadFlat(path);
                if (!manifest.TryGetValue("save_hash", out var hash) || hash.Length == 0) continue;
                others++;
                var name = manifest.GetValueOrDefault("device_name") ?? "another device";
                if (hash == current || history.Contains(hash)) continue;
                if (string.IsNullOrEmpty(current) || Split(manifest.GetValueOrDefault("history")).Contains(current))
                    newer ??= name;
                else
                    different ??= name;
            }
        }
        if (different is not null)
            return $"{different}'s save differs from this PC's; choose in game: F6 → Profile → Save Sync.";
        if (newer is not null)
            return $"A newer save from {newer} will load when you press Play.";
        var last = state.GetValueOrDefault("last_export");
        var shared = string.IsNullOrEmpty(last)
            ? "not shared yet"
            : "last shared " + last.Replace('T', ' ').TrimEnd('Z') + " UTC";
        return others == 0
            ? $"Saves sync through {folder} ({shared})."
            : $"Saves in sync with {others} other device{(others == 1 ? "" : "s")} ({shared}).";
    }

    public static string? CreateManualBackup(string userRoot, string label = "manual")
    {
        if (!Directory.Exists(userRoot)) return null;
        var stamp = DateTime.UtcNow.ToString("yyyyMMdd-HHmmss");
        var backupDir = Path.Combine(userRoot, "save_backups", $"{label}-{stamp}");
        var copied = 0;
        foreach (var entry in Directory.EnumerateFileSystemEntries(userRoot))
        {
            var name = Path.GetFileName(entry);
            if (name is "cache" or "crashes" or "logs" or "reports" or "save_backups" or "drivers" or "temp")
                continue;
            CopyEntry(entry, Path.Combine(backupDir, name));
            copied++;
        }
        return copied > 0 ? backupDir : null;
    }

    public static IReadOnlyList<(string Name, string FullPath, DateTime ModifiedUtc)> ListBackups(string userRoot)
    {
        var root = Path.Combine(userRoot, "save_backups");
        if (!Directory.Exists(root)) return [];
        return Directory.EnumerateDirectories(root)
            .Select(dir => (Path.GetFileName(dir), dir, Directory.GetLastWriteTimeUtc(dir)))
            .OrderByDescending(item => item.Item3)
            .ToList();
    }

    public static void CopyDirectory(string sourceDir, string destinationDir)
    {
        Directory.CreateDirectory(destinationDir);
        foreach (var file in Directory.EnumerateFiles(sourceDir, "*", SearchOption.AllDirectories))
        {
            var rel = Path.GetRelativePath(sourceDir, file);
            var dst = Path.Combine(destinationDir, rel);
            Directory.CreateDirectory(Path.GetDirectoryName(dst)!);
            File.Copy(file, dst, overwrite: true);
        }
    }

    private static void CopyEntry(string source, string target)
    {
        if (Directory.Exists(source))
        {
            CopyDirectory(source, target);
        }
        else if (File.Exists(source))
        {
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(source, target, overwrite: true);
        }
    }

    private static HashSet<string> Split(string? list) =>
        [.. (list ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)];
}
