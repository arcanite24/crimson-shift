using System.Buffers.Binary;
using System.IO.Compression;
using System.Net;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;
using CrimsonShift.Launcher.Setup;
using CrimsonShift.Launcher.Sharing;
using CrimsonShift.Launcher.Updates;
using Xunit;

namespace CrimsonShift.Launcher.Tests;

public sealed class LauncherUnitTests : IDisposable
{
    private readonly string _tempDir;

    public LauncherUnitTests()
    {
        _tempDir = Path.Combine(Path.GetTempPath(), $"crimson-launcher-tests-{Guid.NewGuid():N}");
        Directory.CreateDirectory(_tempDir);
    }

    public void Dispose()
    {
        try { if (Directory.Exists(_tempDir)) Directory.Delete(_tempDir, recursive: true); }
        catch (IOException) { }
    }

    private static byte[] MakeSyntheticXex2(uint titleId, uint mediaId, byte discNum, byte discCount = 2)
    {
        var buf = new byte[128];
        Encoding.ASCII.GetBytes("XEX2").CopyTo(buf, 0);
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(20, 4), 1); // 1 optional header
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(24, 4), 0x00040006u); // XEX_HEADER_EXECUTION_INFO
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(28, 4), 64u); // offset 64
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(64, 4), mediaId);
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(68, 4), 0x00000408u);
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(72, 4), 0x00000000u);
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(76, 4), titleId);
        buf[80] = 0; // platform
        buf[81] = 0; // exec_type
        buf[82] = discNum;
        buf[83] = discCount;
        return buf;
    }

    private static byte[] MakeSyntheticStfs(uint titleId, uint contentType, uint mediaId, string displayName, byte[] payload, string entryName)
    {
        // Minimal valid LIVE STFS container with 1 hash table block + 1 dir block + 1 data block.
        const int headerSize = 0x971A;
        const int baseOff = 0xA000;
        var total = baseOff + 4 * StfsReader.BlockSize;
        var buf = new byte[total];
        Encoding.ASCII.GetBytes("LIVE").CopyTo(buf, 0);
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(0x340, 4), headerSize);
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(0x344, 4), contentType);
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(0x354, 4), mediaId);
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(0x360, 4), titleId);
        var nameBytes = Encoding.BigEndianUnicode.GetBytes(displayName);
        Buffer.BlockCopy(nameBytes, 0, buf, 0x411, Math.Min(nameBytes.Length, 0x80));

        // StfsVolumeDescriptor at 0x379 (read-only flag=1 => hash_shift=0, 1 hash block per 170 data blocks)
        buf[0x379] = 0x24;
        buf[0x379 + 2] = 0x01; // read-only
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(0x379 + 3, 2), 1); // table_blocks = 1
        buf[0x379 + 5] = 0; // table_start = 0 (data block 0 -> backing block 1)
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(0x379 + 0x1C, 4), 2); // allocated_blocks = 2

        // L0 hash table at backing block 0 (offset baseOff):
        // data block 0 -> EndOfChain (0xFFFFFF), data block 1 -> EndOfChain (0xFFFFFF)
        buf[baseOff + 21] = 0xFF; buf[baseOff + 22] = 0xFF; buf[baseOff + 23] = 0xFF;
        buf[baseOff + 24 + 21] = 0xFF; buf[baseOff + 24 + 22] = 0xFF; buf[baseOff + 24 + 23] = 0xFF;

        // Directory table at data block 0 -> backing block 1 (baseOff + 0x1000)
        var dirOff = baseOff + StfsReader.BlockSize;
        var entNameBytes = Encoding.Latin1.GetBytes(entryName);
        Buffer.BlockCopy(entNameBytes, 0, buf, dirOff, entNameBytes.Length);
        buf[dirOff + 0x28] = (byte)(entNameBytes.Length | 0x40); // contiguous file
        buf[dirOff + 0x29] = 1; // valid_blocks = 1
        buf[dirOff + 0x2F] = 1; // start_block = 1 (backing block 2)
        BinaryPrimitives.WriteInt16BigEndian(buf.AsSpan(dirOff + 0x32, 2), -1); // root parent
        BinaryPrimitives.WriteUInt32BigEndian(buf.AsSpan(dirOff + 0x34, 4), (uint)payload.Length);

        // File data at data block 1 -> backing block 2 (baseOff + 0x2000)
        Buffer.BlockCopy(payload, 0, buf, baseOff + 2 * StfsReader.BlockSize, payload.Length);
        return buf;
    }

    private string MakeSyntheticXdvdfsIso(string fileName, byte[] fileBytes)
    {
        var isoPath = Path.Combine(_tempDir, "test-fm4.iso");
        var iso = new byte[36 * XdvdfsImage.SectorSize];
        // Partition at offset 0, volume descriptor at sector 32
        var vd = 32 * XdvdfsImage.SectorSize;
        Encoding.ASCII.GetBytes("MICROSOFT*XBOX*MEDIA").CopyTo(iso, vd);
        BinaryPrimitives.WriteUInt32LittleEndian(iso.AsSpan(vd + 20, 4), 33); // root sector
        BinaryPrimitives.WriteUInt32LittleEndian(iso.AsSpan(vd + 24, 4), (uint)XdvdfsImage.SectorSize);

        // Root directory at sector 33
        var root = 33 * XdvdfsImage.SectorSize;
        BinaryPrimitives.WriteUInt16LittleEndian(iso.AsSpan(root, 2), 0); // left
        BinaryPrimitives.WriteUInt16LittleEndian(iso.AsSpan(root + 2, 2), 0); // right
        BinaryPrimitives.WriteUInt32LittleEndian(iso.AsSpan(root + 4, 4), 34); // file sector
        BinaryPrimitives.WriteUInt32LittleEndian(iso.AsSpan(root + 8, 4), (uint)fileBytes.Length);
        iso[root + 12] = 0x20; // file attribute
        iso[root + 13] = (byte)fileName.Length;
        Encoding.Latin1.GetBytes(fileName).CopyTo(iso, root + 14);

        // File data at sector 34
        Buffer.BlockCopy(fileBytes, 0, iso, 34 * XdvdfsImage.SectorSize, fileBytes.Length);
        File.WriteAllBytes(isoPath, iso);
        return isoPath;
    }

    [Fact]
    public void Xex2Header_ParsesDisc1AndDisc2ExecutionInfo()
    {
        var disc1 = Xex2Header.ParseBytes(MakeSyntheticXex2(Fm4Specs.TitleId, Fm4Specs.Disc1MediaId, 1));
        Assert.Equal(Fm4Specs.TitleId, disc1.TitleId);
        Assert.Equal(Fm4Specs.Disc1MediaId, disc1.MediaId);
        Assert.Equal(1, disc1.DiscNumber);

        var disc2 = Xex2Header.ParseBytes(MakeSyntheticXex2(Fm4Specs.TitleId, Fm4Specs.Disc2MediaId, 2));
        Assert.Equal(Fm4Specs.Disc2MediaId, disc2.MediaId);
        Assert.Equal(2, disc2.DiscNumber);
    }

    [Fact]
    public void XdvdfsImage_ReadsSyntheticIsoAndDetectsDiscNumber()
    {
        var xex = MakeSyntheticXex2(Fm4Specs.TitleId, Fm4Specs.Disc1MediaId, 1);
        var isoPath = MakeSyntheticXdvdfsIso("default.xex", xex);
        Assert.True(GameInstaller.IsIsoFile(isoPath));
        Assert.Equal(1, GameInstaller.DetectDiscNumberFromIso(isoPath));

        using var img = new XdvdfsImage(isoPath);
        var files = img.ListFiles();
        Assert.Single(files);
        Assert.Equal("default.xex", files[0].GuestPath);
        Assert.Equal(xex, img.ReadFileBytes(files[0]));
    }

    [Fact]
    public void StfsReader_L0L1L2MathAndDlcStagingDeduplicatesAndSkipsAvatarAwards()
    {
        // Verify STFS L0/L1/L2 backing block math across boundaries (>113 MiB safe)
        Assert.Equal(1, StfsReader.BackingBlockForData(0, hashShift: 0));
        Assert.Equal(170, StfsReader.BackingBlockForData(169, hashShift: 0));
        Assert.Equal(173, StfsReader.BackingBlockForData(170, hashShift: 0));
        Assert.Equal(2, StfsReader.BackingBlockForData(0, hashShift: 1));

        // Build synthetic DLC packages: 2 identical FM4 Marketplace packs + 1 Avatar Award + 1 wrong TitleID
        var srcDir = Path.Combine(_tempDir, "dlc-src");
        var dstDir = Path.Combine(_tempDir, "dlc-dst");
        Directory.CreateDirectory(srcDir);

        var payload = Encoding.UTF8.GetBytes("fm4-dlc-payload-bytes");
        var validDlc = MakeSyntheticStfs(Fm4Specs.TitleId, Fm4Specs.StfsContentMarketplace, 0, "Porsche Expansion Pack", payload, "pack.bin");
        // Pad >= 0x10000 bytes so StageDlcPacks size filter accepts it
        Array.Resize(ref validDlc, 0x12000);
        File.WriteAllBytes(Path.Combine(srcDir, "PACK_A"), validDlc);
        File.WriteAllBytes(Path.Combine(srcDir, "PACK_A_DUP"), validDlc);

        var avatar = MakeSyntheticStfs(Fm4Specs.TitleId, Fm4Specs.StfsContentAvatar, 0, "Avatar Helmet", payload, "avatar.bin");
        Array.Resize(ref avatar, 0x12000);
        File.WriteAllBytes(Path.Combine(srcDir, "AVATAR_PACK"), avatar);

        var otherTitle = MakeSyntheticStfs(0x11223344u, Fm4Specs.StfsContentMarketplace, 0, "Other Game DLC", payload, "other.bin");
        Array.Resize(ref otherTitle, 0x12000);
        File.WriteAllBytes(Path.Combine(srcDir, "OTHER_GAME"), otherTitle);

        var count = GameInstaller.StageDlcPacks(srcDir, dstDir, progress: null, 0, 100, CancellationToken.None);
        Assert.Equal(1, count);

        var staged = GameInstaller.ListStagedDlc(dstDir);
        Assert.Single(staged);
        Assert.Equal("Porsche Expansion Pack", staged[0].DisplayName);

        // Verify StfsReader actually reads back the entry from the staged pack
        using var reader = new StfsReader(Path.Combine(dstDir, staged[0].FileName));
        var entries = reader.ListEntries();
        Assert.Single(entries);
        Assert.Equal("pack.bin", entries[0].Path);
        Assert.Equal(payload, reader.ReadEntry(entries[0]));
    }

    [Fact]
    public void HardwareCheck_DetectsSteamLosslessScalingViaLibraryFoldersVdf()
    {
        var steamRoot = Path.Combine(_tempDir, "Steam");
        var extraLib = Path.Combine(_tempDir, "ExtraSteamLib");
        Directory.CreateDirectory(Path.Combine(steamRoot, "steamapps"));
        var lsDir = Path.Combine(extraLib, "steamapps", "common", "Lossless Scaling");
        Directory.CreateDirectory(lsDir);
        var dllPath = Path.Combine(lsDir, "Lossless.dll");
        File.WriteAllBytes(dllPath, [0x4D, 0x5A]);

        var vdf = $"\"libraryfolders\"\n{{\n  \"0\" {{ \"path\" \"{steamRoot.Replace("\\", "\\\\")}\" }}\n  \"1\" {{ \"path\" \"{extraLib.Replace("\\", "\\\\")}\" }}\n}}\n";
        File.WriteAllText(Path.Combine(steamRoot, "steamapps", "libraryfolders.vdf"), vdf);

        var found = HardwareCheck.FindSteamLosslessScalingDll(null, [steamRoot]);
        Assert.Equal(Path.GetFullPath(dllPath), found);

        // Negative control: empty Steam library must NOT falsely report Lossless Scaling
        var emptySteam = Path.Combine(_tempDir, "EmptySteam");
        Directory.CreateDirectory(Path.Combine(emptySteam, "steamapps"));
        Assert.Null(HardwareCheck.FindSteamLosslessScalingDll(null, [emptySteam]));
    }

    [Fact]
    public void TomlConfig_PreservesCommentsAndUnrelatedKeys()
    {
        var tomlPath = Path.Combine(_tempDir, "crimson_shift.toml");
        File.WriteAllText(tomlPath, "# Keep comment\ncrimson_native_renderer = \"xenos\"\ncustom_flag = 42\n");

        TomlConfig.WriteUpdates(tomlPath, new Dictionary<string, string>
        {
            ["crimson_native_renderer"] = "\"native\"",
            ["crimson_native_renderer_bypass_stage"] = "5",
            ["crimson_wheel_rotation_deg"] = "900",
        });

        var raw = File.ReadAllText(tomlPath);
        Assert.Contains("# Keep comment", raw);
        var map = TomlConfig.ReadFlat(tomlPath);
        Assert.Equal("native", map["crimson_native_renderer"]);
        Assert.Equal("5", map["crimson_native_renderer_bypass_stage"]);
        Assert.Equal("900", map["crimson_wheel_rotation_deg"]);
        Assert.Equal("42", map["custom_flag"]);

        // Verify Slice R5 Retail Pure defaults sync with C++ zero-CLI defaults.
        var defaults = HardwareCheck.DefaultRetailPureSettings();
        Assert.Equal("4", defaults["crimson_native_renderer_quality"]);
        Assert.Equal("5", defaults["crimson_native_renderer_bypass_stage"]);
        Assert.Equal("2", defaults["crimson_native_renderer_msaa"]);
        Assert.Equal("true", defaults["crimson_shift_skip_copyright_screen"]);
        Assert.Equal("true", defaults["crimson_shift_skip_intro_fmv"]);
        Assert.Equal("true", defaults["crimson_shift_allow_fmv_skip"]);

        var discreteHw = new HardwareInfo(
            new GpuInfo("NVIDIA GeForce RTX 4080", true, 16UL << 30, (1u << 22) | (3u << 12), 0x10DE),
            24, 12, false, null);
        var rec = HardwareCheck.Recommend(discreteHw);
        Assert.Equal("4", rec.QualityPreset);
        Assert.Equal("5", rec.BypassStage);
        Assert.Equal("2", rec.Msaa);
    }

    [Fact]
    public void LaunchArgs_ParsesAllHeadlessAndPortableSwitches()
    {
        var parsed = LaunchArgs.Parse([
            "--recomplauncher-prepare", @"D:\FM4",
            @"--disc2=D:\FM4\disc2.iso",
            "--title-update", @"D:\FM4\tu00000008_00000000",
            @"--dlc-dir=D:\FM4\dlc",
            "--portable",
            "--play",
        ]);
        Assert.True(parsed.IsHeadlessPrepare);
        Assert.Equal(@"D:\FM4", parsed.PreparePath);
        Assert.Equal(@"D:\FM4\disc2.iso", parsed.Disc2Path);
        Assert.Equal(@"D:\FM4\tu00000008_00000000", parsed.TitleUpdatePath);
        Assert.Equal(@"D:\FM4\dlc", parsed.DlcDirectory);
        Assert.True(parsed.Portable);
        Assert.True(parsed.Play);
    }

    [Fact]
    public void GameInstaller_CreateGameStartInfo_WiresExactFm4Tu4Flags()
    {
        var dataRoot = Path.Combine(_tempDir, "install");
        var disc1 = GameInstaller.Disc1Root(dataRoot);
        var tu1 = GameInstaller.TitleUpdateDisc1Root(dataRoot);
        Directory.CreateDirectory(disc1);
        Directory.CreateDirectory(tu1);
        File.WriteAllBytes(Path.Combine(disc1, "default.xex"), [1, 2, 3]);
        foreach (var f in Fm4Specs.RequiredTu4Disc1Files)
            File.WriteAllBytes(Path.Combine(tu1, f), [4, 5, 6]);

        var exePath = Path.Combine(_tempDir, "crimson_shift.exe");
        File.WriteAllBytes(exePath, [0]);

        var startInfo = GameInstaller.CreateGameStartInfo(exePath, dataRoot);
        Assert.Equal(exePath, startInfo.FileName);
        Assert.Contains($"--game_data_root={Path.GetFullPath(disc1)}", startInfo.ArgumentList);
        Assert.Contains($"--update_data_root={Path.GetFullPath(tu1)}", startInfo.ArgumentList);
        Assert.Contains($"--user_data_root={Path.GetFullPath(GameInstaller.UserRoot(dataRoot))}", startInfo.ArgumentList);
        Assert.Contains("--xex_apply_patches=true", startInfo.ArgumentList);
        Assert.Contains("--xam_xstudio_request_unsupported=true", startInfo.ArgumentList);
        Assert.Contains("--gpu_backend=vulkan", startInfo.ArgumentList);
    }

    [Fact]
    public async Task AndroidShare_ServesManifestAndRangeResumeWithPairingCode()
    {
        var file = Path.Combine(_tempDir, "sample.bin");
        var data = Encoding.ASCII.GetBytes("CRIMSON-SHIFT-FM4-TU4-PAYLOAD-0123456789");
        File.WriteAllBytes(file, data);

        // Also create a synthetic APK zip with assets/crimson_shift_build.json
        var apk = Path.Combine(_tempDir, "crimson-shift.apk");
        using (var zip = ZipFile.Open(apk, ZipArchiveMode.Create))
        {
            var entry = zip.CreateEntry("assets/crimson_shift_build.json");
            using var writer = new StreamWriter(entry.Open());
            writer.Write("""{"schema_version":1,"version":"0.2.0","commit":"abc1234","built_utc":"2026-12-29T16:00:00Z"}""");
        }

        var group = new ShareGroup("game", "Disc 1 play files", true,
            [new ShareFile(file, "game/disc/sample.bin", data.Length)]);
        using var share = new AndroidShare(apk, [group]);
        share.Start(IPAddress.Loopback);

        using var http = new HttpClient();
        // Wrong pairing code rejected with 403
        using var badReq = new HttpRequestMessage(HttpMethod.Get, $"http://127.0.0.1:{share.Port}/crimson/v1/manifest");
        badReq.Headers.Add(AndroidShare.CodeHeader, "000000");
        using var badRes = await http.SendAsync(badReq);
        Assert.Equal(HttpStatusCode.Forbidden, badRes.StatusCode);

        // Valid pairing code returns manifest with APK info
        using var okReq = new HttpRequestMessage(HttpMethod.Get, $"http://127.0.0.1:{share.Port}/crimson/v1/manifest");
        okReq.Headers.Add(AndroidShare.CodeHeader, share.Code);
        using var okRes = await http.SendAsync(okReq);
        Assert.Equal(HttpStatusCode.OK, okRes.StatusCode);
        var manifestJson = JsonDocument.Parse(await okRes.Content.ReadAsStringAsync()).RootElement;
        Assert.Equal("0.2.0", manifestJson.GetProperty("apk").GetProperty("version").GetString());

        // Range resume on file/0
        using var rangeReq = new HttpRequestMessage(HttpMethod.Get, $"http://127.0.0.1:{share.Port}/crimson/v1/file/0");
        rangeReq.Headers.Add(AndroidShare.CodeHeader, share.Code);
        rangeReq.Headers.Range = new RangeHeaderValue(8, null);
        using var rangeRes = await http.SendAsync(rangeReq);
        Assert.Equal(HttpStatusCode.PartialContent, rangeRes.StatusCode);
        var slice = await rangeRes.Content.ReadAsByteArrayAsync();
        Assert.Equal(data[8..], slice);

        // QR code encodes download page URL
        var qr = QrCode.Encode(share.PageUrl(IPAddress.Loopback));
        var bmp = qr.ToGray8();
        Assert.True(bmp.Side >= 29);
        Assert.Equal(bmp.Side * bmp.Side, bmp.Pixels.Length);
    }

    [Fact]
    public void ReleaseVersionAndSaveBackups_WorkAsExpected()
    {
        Assert.True(ReleaseVersion.TryParse("v0.2.0", out var v2));
        Assert.True(ReleaseVersion.TryParse("0.2.0-preview.1", out var v2Prev));
        Assert.True(v2.CompareTo(v2Prev) > 0);

        var userRoot = Path.Combine(_tempDir, "user");
        Directory.CreateDirectory(Path.Combine(userRoot, "ForzaProfile"));
        File.WriteAllText(Path.Combine(userRoot, "ForzaProfile", "save.dat"), "career");
        var backup = SaveSyncStatus.CreateManualBackup(userRoot, "test");
        Assert.NotNull(backup);
        Assert.Single(SaveSyncStatus.ListBackups(userRoot));
        Assert.Contains("turned off", SaveSyncStatus.Describe("", userRoot), StringComparison.OrdinalIgnoreCase);
    }
}
