using System.Diagnostics;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;

namespace CrimsonShift.Launcher.Setup;

public sealed record InstallProgress(string Stage, int Percent, string Message);

public sealed record GameSourceScan(
    string? Disc1Source,
    string? Disc2Source,
    string? TitleUpdateSource,
    string? DlcDirectory,
    int DlcCount,
    IReadOnlyList<string> Notes);

public sealed record DlcPackageInfo(string FileName, string DisplayName, long SizeBytes, string Sha256);

public sealed record InstallStatus(
    bool Disc1Ready,
    bool TitleUpdateReady,
    bool Disc2Ready,
    int Disc2PackCount,
    int DlcPackCount,
    string Disc1Root,
    string TitleUpdateRoot,
    string Disc2Root,
    string DlcRoot,
    string UserRoot)
{
    public bool Ready => Disc1Ready && TitleUpdateReady;
}

/// <summary>1-Click binary-release importer &amp; verifier for Forza Motorsport 4
/// (USA Retail 1.0, TitleID 0x4D530910, MediaID 0x26FF1101) + Disc 2 (MediaID 0x0F5C87F9)
/// + Title Update v4 (tu00000008_00000000) + Marketplace DLC packs.
/// Pure C# — zero on-device compilers and zero Python dependencies required.</summary>
public static class GameInstaller
{
    public static string Disc1Root(string dataRoot) => Path.Combine(dataRoot, "game", "disc");
    public static string TitleUpdateParent(string dataRoot) => Path.Combine(dataRoot, "game", "update");
    public static string TitleUpdateDisc1Root(string dataRoot) => Path.Combine(dataRoot, "game", "update", "disc001");
    public static string Disc2Root(string dataRoot) => Path.Combine(dataRoot, "game", "disc2-raw");
    public static string DlcRawRoot(string dataRoot) => Path.Combine(dataRoot, "game", "dlc-raw");
    public static string ContentRoot(string dataRoot) => Path.Combine(dataRoot, "game", "content");
    public static string UserRoot(string dataRoot) => Path.Combine(dataRoot, "user");

    public static string? FindCheckoutRoot(string startDirectory)
    {
        var current = Path.GetFullPath(startDirectory);
        for (var i = 0; i < 8; i++)
        {
            if (File.Exists(Path.Combine(current, "CMakeLists.txt"))
                && File.Exists(Path.Combine(current, "src", "main.cpp"))
                && File.Exists(Path.Combine(current, "tools", "crimson_setup.py")))
                return current;
            var parent = Directory.GetParent(current);
            if (parent is null) break;
            current = parent.FullName;
        }
        return null;
    }

    public static string BuildPreset()
    {
        if (OperatingSystem.IsWindows()) return "win-amd64";
        if (OperatingSystem.IsMacOS())
            return RuntimeInformation.ProcessArchitecture == Architecture.X64 ? "macos-amd64" : "macos-arm64";
        return "linux-amd64";
    }

    public static string? FindGameExecutable(string launcherDir)
    {
        var exeName = OperatingSystem.IsWindows() ? "crimson_shift.exe" : "crimson_shift";
        var candidates = new List<string>
        {
            Path.Combine(launcherDir, exeName),
            Path.Combine(launcherDir, "bin", exeName),
            Path.GetFullPath(Path.Combine(launcherDir, "..", "Resources", "bin", exeName)),
            Path.GetFullPath(Path.Combine(launcherDir, "..", "Resources", exeName)),
        };
        if (FindCheckoutRoot(launcherDir) is { } repo)
            candidates.Add(Path.Combine(repo, "out", "build", $"{BuildPreset()}-release", exeName));
        return candidates.FirstOrDefault(File.Exists);
    }

    public static string DefaultUserDataRoot()
    {
        if (OperatingSystem.IsWindows())
        {
            var local = Environment.GetEnvironmentVariable("LOCALAPPDATA") is { Length: > 0 } l
                ? l : Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            return Path.Combine(local, "CrimsonShift");
        }
        var home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        if (OperatingSystem.IsMacOS())
            return Path.Combine(home, "Library", "Application Support", "CrimsonShift");
        var xdg = Environment.GetEnvironmentVariable("XDG_DATA_HOME");
        return Path.Combine(string.IsNullOrWhiteSpace(xdg) ? Path.Combine(home, ".local", "share") : xdg, "CrimsonShift");
    }

    public static string ResolveDataRoot(string launcherDir, bool portableRequested, string? preferredInstallRoot = null)
    {
        if (portableRequested)
            return PortableMode.DataRoot(launcherDir);
        var env = Environment.GetEnvironmentVariable("CRIMSON_SHIFT_STATE_ROOT")
                  ?? Environment.GetEnvironmentVariable("CRIMSON_SHIFT_INSTALL_ROOT");
        if (!string.IsNullOrWhiteSpace(env))
            return Path.GetFullPath(env);
        if (!string.IsNullOrWhiteSpace(preferredInstallRoot))
            return Path.GetFullPath(preferredInstallRoot);
        if (FindCheckoutRoot(launcherDir) is { } repo)
            return Path.Combine(repo, ".local");
        return DefaultUserDataRoot();
    }

    public static string ResolveDisc1Root(string dataRoot)
    {
        var env = Environment.GetEnvironmentVariable("CRIMSON_SHIFT_GAME_ROOT");
        return !string.IsNullOrWhiteSpace(env) ? Path.GetFullPath(env) : Disc1Root(dataRoot);
    }

    // ---- Status & verification ----

    public static InstallStatus GetStatus(string dataRoot, string? disc1Override = null)
    {
        var disc1 = disc1Override ?? ResolveDisc1Root(dataRoot);
        var gameParent = Directory.GetParent(Path.TrimEndingDirectorySeparator(disc1))?.FullName ?? Path.Combine(dataRoot, "game");
        var tuDisc1 = Path.Combine(gameParent, "update", "disc001");
        var disc2 = Path.Combine(gameParent, "disc2-raw");
        var dlcRaw = Path.Combine(gameParent, "dlc-raw");
        var user = UserRoot(dataRoot);

        var disc2Packs = CountDisc2Packs(disc2, Path.Combine(gameParent, "content"));
        var dlcPacks = ListStagedDlc(dlcRaw).Count;

        return new InstallStatus(
            Disc1Ready: IsDisc1Ready(disc1),
            TitleUpdateReady: IsTitleUpdateReady(tuDisc1),
            Disc2Ready: disc2Packs > 0,
            Disc2PackCount: disc2Packs,
            DlcPackCount: dlcPacks,
            Disc1Root: disc1,
            TitleUpdateRoot: tuDisc1,
            Disc2Root: disc2,
            DlcRoot: dlcRaw,
            UserRoot: user);
    }

    public static bool IsDisc1Ready(string disc1Root)
    {
        if (Directory.Exists(disc1Root + ".extracting") || !Directory.Exists(disc1Root)) return false;
        var hasMedia = Directory.Exists(Path.Combine(disc1Root, "Media")) ||
                       Directory.Exists(Path.Combine(disc1Root, "media"));
        if (!hasMedia) return false;

        foreach (var spec in Fm4Specs.Disc1Executables)
        {
            var info = new FileInfo(Path.Combine(disc1Root, spec.RelativePath));
            if (!info.Exists || info.Length != spec.SizeBytes) return false;
        }
        var xexInfo = Xex2Header.ParseFile(Path.Combine(disc1Root, "default.xex"));
        return xexInfo.TitleId == Fm4Specs.TitleId
               && xexInfo.MediaId == Fm4Specs.Disc1MediaId
               && xexInfo.DiscNumber == 1
               && string.Equals(xexInfo.Sha256, Fm4Specs.Disc1Executables[0].Sha256, StringComparison.OrdinalIgnoreCase);
    }

    public static bool IsTitleUpdateReady(string tuDisc1Root)
    {
        if (Directory.Exists(tuDisc1Root + ".extracting") || !Directory.Exists(tuDisc1Root)) return false;
        foreach (var file in Fm4Specs.RequiredTu4Disc1Files)
        {
            var spec = Fm4Specs.Tu4Files.First(f =>
                string.Equals(f.RelativePath, "disc001/" + file, StringComparison.OrdinalIgnoreCase));
            var path = Path.Combine(tuDisc1Root, file);
            var info = new FileInfo(path);
            if (!info.Exists || info.Length != spec.SizeBytes) return false;
            if (file.EndsWith(".xexp", StringComparison.OrdinalIgnoreCase) &&
                !string.Equals(Fm4Specs.Sha256File(path), spec.Sha256, StringComparison.OrdinalIgnoreCase))
                return false;
        }
        return true;
    }

    public static int CountDisc2Packs(string disc2Root, string? installedContentRoot = null)
    {
        var count = 0;
        var rawDir = Path.Combine(disc2Root, "Content", "0000000000000000", Fm4Specs.TitleIdHex, "00000002");
        if (!Directory.Exists(rawDir))
            rawDir = Path.Combine(disc2Root, "content", "0000000000000000", Fm4Specs.TitleIdHex, "00000002");
        if (Directory.Exists(rawDir))
        {
            count = Directory.EnumerateFiles(rawDir).Count(StfsReader.IsStfsFile);
        }
        if (count == 0 && !string.IsNullOrEmpty(installedContentRoot))
        {
            var installed = Path.Combine(installedContentRoot, "0000000000000000", Fm4Specs.TitleIdHex, "00000002");
            if (Directory.Exists(installed))
                count = Fm4Specs.Disc2PackNames.Count(name => Directory.Exists(Path.Combine(installed, name)));
        }
        return count;
    }

    public static IReadOnlyList<DlcPackageInfo> ListStagedDlc(string dlcRawRoot)
    {
        var list = new List<DlcPackageInfo>();
        if (!Directory.Exists(dlcRawRoot)) return list;
        var catalog = Path.Combine(dlcRawRoot, "catalog.json");
        if (File.Exists(catalog))
        {
            try
            {
                using var doc = JsonDocument.Parse(File.ReadAllText(catalog));
                if (doc.RootElement.TryGetProperty("packages", out var pkgs) && pkgs.ValueKind == JsonValueKind.Array)
                {
                    foreach (var p in pkgs.EnumerateArray())
                    {
                        var fn = p.TryGetProperty("filename", out var f) ? f.GetString() ?? "" : "";
                        if (string.IsNullOrEmpty(fn) || !File.Exists(Path.Combine(dlcRawRoot, fn))) continue;
                        var dn = p.TryGetProperty("display_name", out var d) ? d.GetString() ?? fn : fn;
                        var sz = p.TryGetProperty("size", out var s) && s.TryGetInt64(out var bytes) ? bytes : 0;
                        var sha = p.TryGetProperty("sha256", out var h) ? h.GetString() ?? "" : "";
                        list.Add(new DlcPackageInfo(fn, dn, sz, sha));
                    }
                    return list;
                }
            }
            catch (Exception ex) when (ex is IOException or JsonException) { }
        }
        foreach (var file in Directory.EnumerateFiles(dlcRawRoot).Order(StringComparer.Ordinal))
        {
            if (Path.GetExtension(file).Equals(".json", StringComparison.OrdinalIgnoreCase)) continue;
            if (!StfsReader.IsStfsFile(file)) continue;
            try
            {
                using var stfs = new StfsReader(file);
                if (stfs.TitleId == Fm4Specs.TitleId && stfs.ContentType == Fm4Specs.StfsContentMarketplace)
                {
                    list.Add(new DlcPackageInfo(Path.GetFileName(file),
                        string.IsNullOrWhiteSpace(stfs.DisplayName) ? Path.GetFileName(file) : stfs.DisplayName,
                        new FileInfo(file).Length, ""));
                }
            }
            catch (InvalidDataException) { }
        }
        return list;
    }

    // ---- Auto-detection & scanning ----

    public static bool IsIsoFile(string path) =>
        File.Exists(path) && path.EndsWith(".iso", StringComparison.OrdinalIgnoreCase) && XdvdfsImage.HasXdvdfsMagic(path);

    public static bool IsTitleUpdateFile(string path)
    {
        if (!File.Exists(path)) return false;
        var name = Path.GetFileName(path);
        if (string.Equals(name, Fm4Specs.Tu4PackageName, StringComparison.OrdinalIgnoreCase))
            return true;
        if (path.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
            return ZipContainsTitleUpdate(path);
        if (!StfsReader.IsStfsFile(path)) return false;
        try
        {
            using var stfs = new StfsReader(path);
            return stfs.TitleId == Fm4Specs.TitleId && stfs.ContentType == Fm4Specs.StfsContentTitleUpdate;
        }
        catch (InvalidDataException) { return false; }
    }

    public static int DetectDiscNumberFromIso(string isoPath)
    {
        try
        {
            using var iso = new XdvdfsImage(isoPath);
            var xex = iso.ListFiles().FirstOrDefault(e =>
                string.Equals(e.GuestPath, "default.xex", StringComparison.OrdinalIgnoreCase));
            if (xex is null) return 0;
            var info = Xex2Header.ParseBytes(iso.ReadFileBytes(xex));
            if (info.TitleId != Fm4Specs.TitleId) return 0;
            return info.DiscNumber;
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException)
        {
            return 0;
        }
    }

    public static int DetectDiscNumberFromFolder(string folder)
    {
        var xex = Path.Combine(folder, "default.xex");
        if (!File.Exists(xex)) return 0;
        try
        {
            var info = Xex2Header.ParseFile(xex);
            if (info.TitleId != Fm4Specs.TitleId) return 0;
            return info.DiscNumber;
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException)
        {
            return 0;
        }
    }

    public static GameSourceScan ScanFolder(string folder)
    {
        var notes = new List<string>();
        if (!Directory.Exists(folder))
            return new GameSourceScan(null, null, null, null, 0, [$"Folder does not exist: {folder}"]);

        string? disc1 = null;
        string? disc2 = null;
        string? tu4 = null;
        string? dlcDir = null;
        var dlcCount = 0;

        void InspectFolder(string dir)
        {
            var discNum = DetectDiscNumberFromFolder(dir);
            if (discNum == 1 && disc1 is null)
            {
                disc1 = dir;
                notes.Add($"Detected extracted FM4 Disc 1: {dir}");
            }
            else if (discNum == 2 && disc2 is null)
            {
                disc2 = dir;
                notes.Add($"Detected extracted FM4 Disc 2: {dir}");
            }
            if (tu4 is null && File.Exists(Path.Combine(dir, "default.xexp")) &&
                File.Exists(Path.Combine(dir, "media.zip")))
            {
                tu4 = dir;
                notes.Add($"Detected extracted TU v4 folder: {dir}");
            }
        }

        InspectFolder(folder);

        var queue = new Queue<(string Dir, int Depth)>();
        queue.Enqueue((folder, 0));
        while (queue.Count > 0)
        {
            var (dir, depth) = queue.Dequeue();
            IEnumerable<string> files;
            try { files = Directory.EnumerateFiles(dir); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { continue; }

            var dirDlcCount = 0;
            foreach (var file in files)
            {
                var name = Path.GetFileName(file);
                if (tu4 is null && string.Equals(name, Fm4Specs.Tu4PackageName, StringComparison.OrdinalIgnoreCase))
                {
                    tu4 = file;
                    notes.Add($"Detected TU v4 STFS package: {file}");
                }
                else if (file.EndsWith(".iso", StringComparison.OrdinalIgnoreCase) && XdvdfsImage.HasXdvdfsMagic(file))
                {
                    var d = DetectDiscNumberFromIso(file);
                    if (d == 1 && disc1 is null)
                    {
                        disc1 = file;
                        notes.Add($"Detected FM4 Disc 1 ISO: {file}");
                    }
                    else if (d == 2 && disc2 is null)
                    {
                        disc2 = file;
                        notes.Add($"Detected FM4 Disc 2 ISO: {file}");
                    }
                }
                else if (tu4 is null && file.EndsWith(".zip", StringComparison.OrdinalIgnoreCase) && ZipContainsTitleUpdate(file))
                {
                    tu4 = file;
                    notes.Add($"Detected TU v4 ZIP: {file}");
                }
                else if (Path.GetExtension(file).Length == 0 && StfsReader.IsStfsFile(file))
                {
                    try
                    {
                        using var stfs = new StfsReader(file);
                        if (stfs.TitleId == Fm4Specs.TitleId)
                        {
                            if (stfs.ContentType == Fm4Specs.StfsContentTitleUpdate && tu4 is null)
                            {
                                tu4 = file;
                                notes.Add($"Detected TU v4 STFS package: {file}");
                            }
                            else if (stfs.ContentType == Fm4Specs.StfsContentMarketplace)
                            {
                                dirDlcCount++;
                            }
                        }
                    }
                    catch (InvalidDataException) { }
                }
            }

            if (dirDlcCount > 0)
            {
                dlcCount += dirDlcCount;
                dlcDir ??= folder;
            }

            if (depth >= 3) continue;
            IEnumerable<string> subdirs;
            try { subdirs = Directory.EnumerateDirectories(dir); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { continue; }

            foreach (var sub in subdirs)
            {
                var subName = Path.GetFileName(sub);
                if (string.Equals(subName, Fm4Specs.SystemUpdateFolder, StringComparison.OrdinalIgnoreCase)) continue;
                InspectFolder(sub);
                queue.Enqueue((sub, depth + 1));
            }
        }

        if (dlcCount > 0) notes.Add($"Detected {dlcCount} FM4 Marketplace DLC STFS package(s) under {dlcDir}");
        return new GameSourceScan(disc1, disc2, tu4, dlcDir, dlcCount, notes);
    }

    // ---- Installation pipeline ----

    public static async Task<InstallStatus> InstallAsync(
        string? disc1Source,
        string? disc2Source,
        string? titleUpdateSource,
        string? dlcSourceDir,
        string dataRoot,
        IProgress<InstallProgress>? progress,
        CancellationToken ct)
    {
        Directory.CreateDirectory(dataRoot);
        var disc1Dst = Disc1Root(dataRoot);
        var tuParent = TitleUpdateParent(dataRoot);
        var tuDisc1Dst = TitleUpdateDisc1Root(dataRoot);
        var disc2Dst = Disc2Root(dataRoot);
        var dlcDst = DlcRawRoot(dataRoot);

        // Step 1: Disc 1 (Required)
        if (!IsDisc1Ready(disc1Dst))
        {
            if (string.IsNullOrWhiteSpace(disc1Source))
                throw new InvalidDataException("Select your Forza Motorsport 4 (USA 1.0) Disc 1 ISO or extracted folder.");
            await Task.Run(() => InstallDisc(disc1Source, disc1Dst, expectedDiscNum: 1, progress, 5, 55, ct), ct);
        }
        else
        {
            progress?.Report(new InstallProgress("disc1", 55, "Disc 1 (USA 1.0) already verified."));
        }

        // Step 2: Title Update v4 (Required)
        if (!IsTitleUpdateReady(tuDisc1Dst))
        {
            if (string.IsNullOrWhiteSpace(titleUpdateSource))
                throw new InvalidDataException(
                    $"Title Update v4 ({Fm4Specs.Tu4PackageName}) is required. Select the STFS package, ZIP, or extracted folder.");
            await Task.Run(() => InstallTitleUpdate(titleUpdateSource, tuParent, progress, 56, 75, ct), ct);
        }
        else
        {
            progress?.Report(new InstallProgress("tu4", 75, "Title Update v4 already verified."));
        }

        // Step 3: Disc 2 (Optional)
        if (!string.IsNullOrWhiteSpace(disc2Source))
        {
            await Task.Run(() => InstallDisc(disc2Source, disc2Dst, expectedDiscNum: 2, progress, 76, 90, ct), ct);
        }

        // Step 4: Marketplace DLC STFS packs (Optional)
        if (!string.IsNullOrWhiteSpace(dlcSourceDir))
        {
            await Task.Run(() => StageDlcPacks(dlcSourceDir, dlcDst, progress, 91, 99, ct), ct);
        }

        foreach (var sub in new[] { "cache", "config", "crashes", "logs", "reports", "save_backups" })
            Directory.CreateDirectory(Path.Combine(UserRoot(dataRoot), sub));
        Directory.CreateDirectory(ContentRoot(dataRoot));

        progress?.Report(new InstallProgress("ready", 100, "Forza Motorsport 4 TU4 verified and ready."));
        return GetStatus(dataRoot, disc1Dst);
    }

    public static void InstallDisc(
        string source,
        string destination,
        int expectedDiscNum,
        IProgress<InstallProgress>? progress,
        int pctStart,
        int pctEnd,
        CancellationToken ct)
    {
        var label = expectedDiscNum == 1 ? "Disc 1" : "Disc 2";
        var staging = destination + ".extracting";
        ResetDirectory(staging);
        try
        {
            if (Directory.Exists(source))
            {
                VerifyDiscFolder(source, expectedDiscNum);
                progress?.Report(new InstallProgress($"disc{expectedDiscNum}", pctStart, $"Copying & verifying {label} files…"));
                var root = Path.GetFullPath(source);
                var files = Directory.EnumerateFiles(root, "*", SearchOption.AllDirectories)
                    .Select(p => (Full: p, Rel: Path.GetRelativePath(root, p).Replace('\\', '/'), Size: new FileInfo(p).Length))
                    .Where(e => !e.Rel.StartsWith(Fm4Specs.SystemUpdateFolder + "/", StringComparison.OrdinalIgnoreCase))
                    .ToList();
                var total = Math.Max(1L, files.Sum(f => f.Size));
                long done = 0;
                for (var i = 0; i < files.Count; i++)
                {
                    ct.ThrowIfCancellationRequested();
                    var f = files[i];
                    var dst = Path.Combine(staging, f.Rel.Replace('/', Path.DirectorySeparatorChar));
                    Directory.CreateDirectory(Path.GetDirectoryName(dst)!);
                    File.Copy(f.Full, dst, overwrite: true);
                    done += f.Size;
                    if (i % 32 == 0 || done == total)
                    {
                        var pct = pctStart + (int)((pctEnd - pctStart) * done / total);
                        progress?.Report(new InstallProgress($"disc{expectedDiscNum}", pct,
                            $"Copying {label} ({done / 1e9:0.0} / {total / 1e9:0.0} GB)…"));
                    }
                }
            }
            else if (File.Exists(source))
            {
                progress?.Report(new InstallProgress($"disc{expectedDiscNum}", pctStart, $"Reading {label} Xbox 360 ISO…"));
                using var iso = new XdvdfsImage(source);
                var files = iso.ListFiles();
                var xexEntry = files.FirstOrDefault(e =>
                    string.Equals(e.GuestPath, "default.xex", StringComparison.OrdinalIgnoreCase))
                    ?? throw new InvalidDataException($"Missing default.xex in {label} ISO.");

                // Verify default.xex ExecutionInfo & SHA-256 up-front so wrong discs fail immediately.
                var xexBytes = iso.ReadFileBytes(xexEntry);
                VerifyDiscXexBytes(xexBytes, expectedDiscNum);

                files.Sort((a, b) => a.Sector.CompareTo(b.Sector));
                var total = Math.Max(1L, files.Sum(f => f.Size));
                long done = 0;
                for (var i = 0; i < files.Count; i++)
                {
                    ct.ThrowIfCancellationRequested();
                    var entry = files[i];
                    var dst = Path.Combine(staging, entry.GuestPath.Replace('/', Path.DirectorySeparatorChar));
                    var hash = iso.CopyFile(entry.Sector, entry.Size, dst, ct);
                    VerifyExtractedExecutableHash(entry.GuestPath, entry.Size, hash, expectedDiscNum);
                    done += entry.Size;
                    if (i == 0 || i % 24 == 0 || done == total)
                    {
                        var pct = pctStart + (int)((pctEnd - pctStart) * done / total);
                        progress?.Report(new InstallProgress($"disc{expectedDiscNum}", pct,
                            $"Extracting {label} ({done / 1e9:0.0} / {total / 1e9:0.0} GB)…"));
                    }
                }
            }
            else
            {
                throw new FileNotFoundException($"{label} source not found: {source}", source);
            }

            VerifyDiscFolder(staging, expectedDiscNum);
            AtomicReplaceDirectory(staging, destination);
        }
        catch
        {
            SafeDeleteDirectory(staging);
            throw;
        }
    }

    public static void InstallTitleUpdate(
        string source,
        string updateRoot,
        IProgress<InstallProgress>? progress,
        int pctStart,
        int pctEnd,
        CancellationToken ct)
    {
        progress?.Report(new InstallProgress("tu4", pctStart, "Verifying Title Update v4…"));
        var tempDir = Path.Combine(Path.GetTempPath(), $"crimson-tu4-{Guid.NewGuid():N}");
        Directory.CreateDirectory(tempDir);
        try
        {
            if (Directory.Exists(source))
            {
                var disc001Src = Directory.Exists(Path.Combine(source, "disc001"))
                    ? Path.Combine(source, "disc001")
                    : source;
                if (File.Exists(Path.Combine(source, Fm4Specs.Tu4PackageName)))
                {
                    ExtractAndVerifyTu4Stfs(Path.Combine(source, Fm4Specs.Tu4PackageName), updateRoot, progress, pctStart, pctEnd, ct);
                    return;
                }
                InstallExtractedTu4Folder(disc001Src, updateRoot, progress, pctEnd);
                return;
            }

            if (source.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
            {
                using var archive = ZipFile.OpenRead(source);
                var stfsEntry = archive.Entries.FirstOrDefault(e =>
                    string.Equals(Path.GetFileName(e.FullName), Fm4Specs.Tu4PackageName, StringComparison.OrdinalIgnoreCase));
                if (stfsEntry is not null)
                {
                    var stfsPath = Path.Combine(tempDir, Fm4Specs.Tu4PackageName);
                    stfsEntry.ExtractToFile(stfsPath, overwrite: true);
                    ExtractAndVerifyTu4Stfs(stfsPath, updateRoot, progress, pctStart, pctEnd, ct);
                    return;
                }
                var extractedDir = Path.Combine(tempDir, "extracted");
                Directory.CreateDirectory(extractedDir);
                foreach (var entry in archive.Entries.Where(e => !string.IsNullOrEmpty(e.Name)))
                {
                    var rel = entry.FullName.Replace('\\', '/').TrimStart('/');
                    if (rel.Contains("..")) continue;
                    var dst = Path.Combine(extractedDir, rel.Replace('/', Path.DirectorySeparatorChar));
                    Directory.CreateDirectory(Path.GetDirectoryName(dst)!);
                    entry.ExtractToFile(dst, overwrite: true);
                }
                var xexp = Directory.EnumerateFiles(extractedDir, "default.xexp", SearchOption.AllDirectories).FirstOrDefault()
                    ?? throw new InvalidDataException($"ZIP does not contain {Fm4Specs.Tu4PackageName} or TU v4 .xexp files.");
                InstallExtractedTu4Folder(Path.GetDirectoryName(xexp)!, updateRoot, progress, pctEnd);
                return;
            }

            ExtractAndVerifyTu4Stfs(source, updateRoot, progress, pctStart, pctEnd, ct);
        }
        finally
        {
            SafeDeleteDirectory(tempDir);
        }
    }

    public static int StageDlcPacks(
        string dlcSource,
        string dlcRawDestination,
        IProgress<InstallProgress>? progress,
        int pctStart,
        int pctEnd,
        CancellationToken ct)
    {
        Directory.CreateDirectory(dlcRawDestination);
        var seenHashes = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var staged = new List<object>();

        // Preserve already-staged DLC hashes to deduplicate cleanly.
        foreach (var existing in ListStagedDlc(dlcRawDestination))
        {
            var path = Path.Combine(dlcRawDestination, existing.FileName);
            var sha = string.IsNullOrEmpty(existing.Sha256) ? Fm4Specs.Sha256File(path).ToLowerInvariant() : existing.Sha256.ToLowerInvariant();
            if (seenHashes.Add(sha))
            {
                staged.Add(new
                {
                    filename = existing.FileName,
                    display_name = existing.DisplayName,
                    size = new FileInfo(path).Length,
                    sha256 = sha
                });
            }
        }

        var candidates = Directory.Exists(dlcSource)
            ? Directory.EnumerateFiles(dlcSource, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal).ToList()
            : File.Exists(dlcSource) ? [dlcSource] : new List<string>();

        var newlyAdded = 0;
        var skippedAvatar = 0;
        var skippedDup = 0;
        for (var i = 0; i < candidates.Count; i++)
        {
            ct.ThrowIfCancellationRequested();
            var cand = candidates[i];
            var ext = Path.GetExtension(cand).ToLowerInvariant();
            if (ext is ".iso" or ".zip" or ".7z" or ".rar" or ".txt" or ".json" or ".exe" or ".dll") continue;
            var info = new FileInfo(cand);
            if (info.Length < 0x10000 || !StfsReader.IsStfsFile(cand)) continue;

            string displayName;
            try
            {
                using var stfs = new StfsReader(cand);
                if (stfs.TitleId != Fm4Specs.TitleId) continue;
                if (stfs.ContentType == Fm4Specs.StfsContentAvatar) { skippedAvatar++; continue; }
                if (stfs.ContentType != Fm4Specs.StfsContentMarketplace) continue;
                displayName = string.IsNullOrWhiteSpace(stfs.DisplayName) ? Path.GetFileName(cand) : stfs.DisplayName;
            }
            catch (InvalidDataException) { continue; }

            var sha = Fm4Specs.Sha256File(cand).ToLowerInvariant();
            if (!seenHashes.Add(sha)) { skippedDup++; continue; }

            var dst = Path.Combine(dlcRawDestination, Path.GetFileName(cand));
            if (!File.Exists(dst) || new FileInfo(dst).Length != info.Length)
                File.Copy(cand, dst, overwrite: true);

            staged.Add(new { filename = Path.GetFileName(cand), display_name = displayName, size = info.Length, sha256 = sha });
            newlyAdded++;

            var pct = pctStart + (int)((pctEnd - pctStart) * (i + 1L) / Math.Max(1, candidates.Count));
            progress?.Report(new InstallProgress("dlc", pct, $"Staged DLC: {displayName} ({staged.Count} total)…"));
        }

        var catalogJson = JsonSerializer.Serialize(new { packages = staged }, new JsonSerializerOptions { WriteIndented = true });
        File.WriteAllText(Path.Combine(dlcRawDestination, "catalog.json"), catalogJson + Environment.NewLine);
        progress?.Report(new InstallProgress("dlc", pctEnd,
            $"DLC ready: {staged.Count} unique FM4 Marketplace pack(s) ({newlyAdded} new, {skippedDup} duplicate, {skippedAvatar} Avatar skipped)."));
        return staged.Count;
    }

    // ---- Process creation for launching prebuilt crimson_shift.exe directly ----

    public static ProcessStartInfo CreateGameStartInfo(
        string gameExecutable,
        string dataRoot,
        string? disc1Override = null,
        IEnumerable<string>? extraArgs = null)
    {
        var disc1 = disc1Override ?? ResolveDisc1Root(dataRoot);
        var gameParent = Directory.GetParent(Path.TrimEndingDirectorySeparator(disc1))?.FullName ?? Path.Combine(dataRoot, "game");
        var tuDisc1 = Path.Combine(gameParent, "update", "disc001");
        var userRoot = UserRoot(dataRoot);

        if (!File.Exists(Path.Combine(disc1, "default.xex")))
            throw new FileNotFoundException($"FM4 Disc 1 files missing at {disc1}. Import Disc 1 first.");
        foreach (var f in Fm4Specs.RequiredTu4Disc1Files)
        {
            var p = Path.Combine(tuDisc1, f);
            if (!File.Exists(p))
                throw new FileNotFoundException($"FM4 Title Update v4 missing {f} in {tuDisc1}. Import TU v4 first.", p);
        }

        foreach (var sub in new[] { "cache", "config", "crashes", "logs", "reports", "save_backups" })
            Directory.CreateDirectory(Path.Combine(userRoot, sub));

        var startInfo = new ProcessStartInfo
        {
            FileName = gameExecutable,
            WorkingDirectory = Path.GetDirectoryName(Path.GetFullPath(gameExecutable))!,
            UseShellExecute = false,
        };
        startInfo.ArgumentList.Add($"--game_data_root={Path.GetFullPath(disc1)}");
        startInfo.ArgumentList.Add($"--update_data_root={Path.GetFullPath(tuDisc1)}");
        startInfo.ArgumentList.Add($"--user_data_root={Path.GetFullPath(userRoot)}");
        startInfo.ArgumentList.Add("--xex_apply_patches=true");
        startInfo.ArgumentList.Add("--xam_xstudio_request_unsupported=true");
        startInfo.ArgumentList.Add("--gpu_backend=vulkan");
        startInfo.ArgumentList.Add($"--log_file={Path.Combine(Path.GetFullPath(userRoot), "logs", "runtime.log")}");

        if (extraArgs is not null)
        {
            foreach (var arg in extraArgs) startInfo.ArgumentList.Add(arg);
        }
        return startInfo;
    }

    // ---- Headless --recomplauncher-prepare runner ----

    public static async Task<int> RunHeadlessPrepareAsync(
        LaunchArgs parsed,
        string launcherDir,
        bool portableRequested,
        TextWriter output,
        TextWriter error,
        CancellationToken ct)
    {
        var dataRoot = ResolveDataRoot(launcherDir, portableRequested);
        string? disc1 = null;
        var disc2 = parsed.Disc2Path;
        var tu4 = parsed.TitleUpdatePath;
        var dlcDir = parsed.DlcDirectory;
        var inputPath = parsed.PreparePath!;

        if (Directory.Exists(inputPath))
        {
            var scan = ScanFolder(inputPath);
            disc1 = scan.Disc1Source;
            disc2 ??= scan.Disc2Source;
            tu4 ??= scan.TitleUpdateSource;
            dlcDir ??= scan.DlcDirectory;
            foreach (var note in scan.Notes) await output.WriteLineAsync(note);
        }
        else if (File.Exists(inputPath))
        {
            disc1 = inputPath;
            if (Path.GetDirectoryName(inputPath) is { } parent)
            {
                var scan = ScanFolder(parent);
                disc2 ??= scan.Disc2Source;
                tu4 ??= scan.TitleUpdateSource;
                dlcDir ??= scan.DlcDirectory;
            }
        }
        else
        {
            await error.WriteLineAsync($"error: input path does not exist: {inputPath}");
            return 1;
        }

        var lastPct = -1;
        var progress = new Progress<InstallProgress>(p =>
        {
            if (p.Percent == lastPct && p.Stage != "ready") return;
            lastPct = p.Percent;
            output.WriteLine($"::crimson::{{\"stage\":\"{p.Stage}\",\"percent\":{p.Percent},\"message\":{JsonSerializer.Serialize(p.Message)}}}");
        });

        try
        {
            await InstallAsync(disc1, disc2, tu4, dlcDir, dataRoot, progress, ct);
            return 0;
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            await error.WriteLineAsync($"error: {ex.Message}");
            return 1;
        }
    }

    // ---- Internal verification & extraction helpers ----

    private static void ExtractAndVerifyTu4Stfs(
        string stfsPath,
        string updateRoot,
        IProgress<InstallProgress>? progress,
        int pctStart,
        int pctEnd,
        CancellationToken ct)
    {
        var info = new FileInfo(stfsPath);
        var digest = Fm4Specs.Sha256File(stfsPath);
        if (info.Length != Fm4Specs.Tu4PackageSize ||
            !string.Equals(digest, Fm4Specs.Tu4PackageSha256, StringComparison.OrdinalIgnoreCase))
        {
            throw new InvalidDataException(
                $"Title Update v4 SHA-256 mismatch! Expected {Fm4Specs.Tu4PackageName} " +
                $"({Fm4Specs.Tu4PackageSize} bytes, {Fm4Specs.Tu4PackageSha256}), got {info.Length} bytes ({digest}).");
        }

        using var stfs = new StfsReader(stfsPath);
        if (stfs.TitleId != Fm4Specs.TitleId || stfs.ContentType != Fm4Specs.StfsContentTitleUpdate)
            throw new InvalidDataException($"Unexpected TU STFS metadata: TitleID=0x{stfs.TitleId:X8}, Type=0x{stfs.ContentType:X8}.");
        if (stfs.MediaId != Fm4Specs.Disc1MediaId)
            throw new InvalidDataException($"TU MediaID 0x{stfs.MediaId:X8} does not match FM4 USA Retail 1.0 (0x{Fm4Specs.Disc1MediaId:X8}).");

        var entries = stfs.ListEntries().Where(e => !e.IsDirectory).ToList();
        var staging = updateRoot + ".extracting";
        ResetDirectory(staging);
        try
        {
            var catalogFiles = new Dictionary<string, object>();
            for (var i = 0; i < entries.Count; i++)
            {
                ct.ThrowIfCancellationRequested();
                var entry = entries[i];
                var blob = stfs.ReadEntry(entry);
                var hash = Fm4Specs.Sha256Bytes(blob);
                var expected = Fm4Specs.Tu4Files.FirstOrDefault(f =>
                    string.Equals(f.RelativePath, entry.Path, StringComparison.OrdinalIgnoreCase));
                if (expected is not null &&
                    (blob.Length != expected.SizeBytes || !string.Equals(hash, expected.Sha256, StringComparison.OrdinalIgnoreCase)))
                {
                    throw new InvalidDataException(
                        $"TU v4 payload SHA-256 mismatch for {entry.Path}: got {hash}, expected {expected.Sha256}.");
                }
                var dst = Path.Combine(staging, entry.Path.Replace('/', Path.DirectorySeparatorChar));
                Directory.CreateDirectory(Path.GetDirectoryName(dst)!);
                File.WriteAllBytes(dst, blob);
                catalogFiles[entry.Path] = new { size = blob.Length, sha256 = hash.ToLowerInvariant() };

                var pct = pctStart + (int)((pctEnd - pctStart) * (i + 1L) / Math.Max(1, entries.Count));
                progress?.Report(new InstallProgress("tu4", pct, $"Extracting TU v4 ({entry.Path})…"));
            }

            if (!IsTitleUpdateReady(Path.Combine(staging, "disc001")))
                throw new InvalidDataException("Extracted Title Update v4 is missing required disc001 payload files.");

            var catalog = new { tu_sha256 = digest.ToLowerInvariant(), tu_size = info.Length, files = catalogFiles };
            File.WriteAllText(Path.Combine(staging, "catalog.json"),
                JsonSerializer.Serialize(catalog, new JsonSerializerOptions { WriteIndented = true }) + Environment.NewLine);
            AtomicReplaceDirectory(staging, updateRoot);
        }
        catch
        {
            SafeDeleteDirectory(staging);
            throw;
        }
    }

    private static void InstallExtractedTu4Folder(
        string disc001Source,
        string updateRoot,
        IProgress<InstallProgress>? progress,
        int pctEnd)
    {
        if (!IsTitleUpdateReady(disc001Source))
            throw new InvalidDataException("Selected TU v4 folder is missing verified default.xexp, facades, or media.zip.");

        var staging = updateRoot + ".extracting";
        ResetDirectory(staging);
        try
        {
            var dstDisc1 = Path.Combine(staging, "disc001");
            SaveSyncStatus.CopyDirectory(disc001Source, dstDisc1);
            var siblingDisc2 = Path.Combine(Directory.GetParent(Path.TrimEndingDirectorySeparator(disc001Source))?.FullName ?? "", "disc002");
            if (Directory.Exists(siblingDisc2))
                SaveSyncStatus.CopyDirectory(siblingDisc2, Path.Combine(staging, "disc002"));
            AtomicReplaceDirectory(staging, updateRoot);
            progress?.Report(new InstallProgress("tu4", pctEnd, "Title Update v4 verified and installed."));
        }
        catch
        {
            SafeDeleteDirectory(staging);
            throw;
        }
    }

    private static void VerifyDiscXexBytes(ReadOnlySpan<byte> xexBytes, int expectedDiscNum)
    {
        var info = Xex2Header.ParseBytes(xexBytes);
        if (info.TitleId != Fm4Specs.TitleId)
            throw new InvalidDataException($"Wrong Xbox 360 title: TitleID=0x{info.TitleId:X8} (expected FM4 0x{Fm4Specs.TitleId:X8}).");
        if (info.DiscNumber != expectedDiscNum)
            throw new InvalidDataException($"Swapped discs: default.xex reports Disc {info.DiscNumber}, expected Disc {expectedDiscNum}.");
        if (expectedDiscNum == 1)
        {
            if (info.MediaId != Fm4Specs.Disc1MediaId)
                throw new InvalidDataException(
                    $"Disc 1 MediaID 0x{info.MediaId:X8} does not match USA Retail 1.0 (0x{Fm4Specs.Disc1MediaId:X8}). " +
                    "TU v4 patches Retail 1.0 only.");
            if (!string.Equals(info.Sha256, Fm4Specs.Disc1Executables[0].Sha256, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException($"Disc 1 default.xex SHA-256 mismatch ({info.Sha256}).");
        }
        else if (expectedDiscNum == 2 && info.MediaId != Fm4Specs.Disc2MediaId)
        {
            throw new InvalidDataException(
                $"Disc 2 MediaID 0x{info.MediaId:X8} does not match FM4 USA Disc 2 (0x{Fm4Specs.Disc2MediaId:X8}).");
        }
    }

    private static void VerifyExtractedExecutableHash(string guestPath, long size, string sha256, int discNum)
    {
        if (discNum == 1)
        {
            var spec = Fm4Specs.Disc1Executables.FirstOrDefault(e =>
                string.Equals(e.RelativePath, guestPath, StringComparison.OrdinalIgnoreCase));
            if (spec is not null && (size != spec.SizeBytes || !string.Equals(sha256, spec.Sha256, StringComparison.OrdinalIgnoreCase)))
                throw new InvalidDataException($"Disc 1 {spec.RelativePath} SHA-256 mismatch (need FM4 USA Retail 1.0).");
        }
        else if (discNum == 2 && string.Equals(guestPath, Fm4Specs.Disc2Executable.RelativePath, StringComparison.OrdinalIgnoreCase))
        {
            if (size != Fm4Specs.Disc2Executable.SizeBytes ||
                !string.Equals(sha256, Fm4Specs.Disc2Executable.Sha256, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("Disc 2 default.xex SHA-256 mismatch.");
        }
    }

    private static void VerifyDiscFolder(string folder, int expectedDiscNum)
    {
        var xex = Path.Combine(folder, "default.xex");
        if (!File.Exists(xex))
            throw new InvalidDataException($"Missing default.xex in Disc {expectedDiscNum} folder.");
        VerifyDiscXexBytes(File.ReadAllBytes(xex), expectedDiscNum);
        if (expectedDiscNum == 1)
        {
            foreach (var spec in Fm4Specs.Disc1Executables)
            {
                var p = Path.Combine(folder, spec.RelativePath);
                if (!File.Exists(p))
                    throw new InvalidDataException($"Missing {spec.RelativePath} in Disc 1 folder.");
                var sha = Fm4Specs.Sha256File(p);
                VerifyExtractedExecutableHash(spec.RelativePath, new FileInfo(p).Length, sha, 1);
            }
            if (!Directory.Exists(Path.Combine(folder, "Media")) && !Directory.Exists(Path.Combine(folder, "media")))
                throw new InvalidDataException("Disc 1 folder is missing Media/ directory.");
        }
    }

    private static bool ZipContainsTitleUpdate(string zipPath)
    {
        try
        {
            using var archive = ZipFile.OpenRead(zipPath);
            var hasXexp = false;
            var hasMedia = false;
            foreach (var entry in archive.Entries)
            {
                var name = Path.GetFileName(entry.FullName);
                if (string.Equals(name, Fm4Specs.Tu4PackageName, StringComparison.OrdinalIgnoreCase)) return true;
                if (string.Equals(name, "default.xexp", StringComparison.OrdinalIgnoreCase)) hasXexp = true;
                if (string.Equals(name, "media.zip", StringComparison.OrdinalIgnoreCase)) hasMedia = true;
                if (hasXexp && hasMedia) return true;
            }
            return false;
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException) { return false; }
    }

    private static void ResetDirectory(string path)
    {
        SafeDeleteDirectory(path);
        Directory.CreateDirectory(path);
    }

    private static void SafeDeleteDirectory(string path)
    {
        try { if (Directory.Exists(path)) Directory.Delete(path, recursive: true); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
    }

    private static void AtomicReplaceDirectory(string staging, string destination)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(destination))!);
        if (Directory.Exists(destination))
        {
            var backup = destination + ".previous-" + Guid.NewGuid().ToString("N")[..6];
            Directory.Move(destination, backup);
            try
            {
                Directory.Move(staging, destination);
                SafeDeleteDirectory(backup);
            }
            catch
            {
                if (!Directory.Exists(destination) && Directory.Exists(backup))
                    Directory.Move(backup, destination);
                throw;
            }
        }
        else
        {
            Directory.Move(staging, destination);
        }
    }
}
