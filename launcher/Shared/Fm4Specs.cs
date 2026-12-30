using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;

namespace CrimsonShift.Launcher.Setup;

/// <summary>Verified Forza Motorsport 4 (USA Retail 1.0 + TU v4, TitleID 0x4D530910)
/// binary &amp; container specifications, plus pure-C# XEX2, XDVDFS, and full L0/L1/L2
/// STFS readers matching tools/crimson_setup.py and tools/verify-extracted-game.ps1.</summary>
public static class Fm4Specs
{
    public const uint TitleId = 0x4D530910;
    public const string TitleIdHex = "4D530910";
    public const uint Disc1MediaId = 0x26FF1101;
    public const uint Disc2MediaId = 0x0F5C87F9;

    public const uint StfsContentMarketplace = 0x00000002;
    public const uint StfsContentTitleUpdate = 0x000B0000;
    public const uint StfsContentAvatar = 0x00009000;

    public const string Tu4PackageName = "tu00000008_00000000";
    public const long Tu4PackageSize = 8_245_248L;
    public const string Tu4PackageSha256 = "BBC7C2317931B3CD74F2F321D9AD98CE6B63B894B5FC2D4A400957CE26654736";

    public const string SystemUpdateFolder = "$SystemUpdate";

    public sealed record ExpectedFile(string RelativePath, long SizeBytes, string Sha256);

    public static readonly IReadOnlyList<ExpectedFile> Disc1Executables =
    [
        new("default.xex", 15_155_200L, "3618E85AF83E972DDCC1B0D0DD808E78E29AB4AB3890A15B31C210A6A3E93E09"),
        new("XMediaFacade_default.xex", 2_662_400L, "560BB53FC9A335399E82BA92121410E6781841CBABE3E9DFBF0DE43DDE7258E9"),
        new("SpeechFacade_default.xex", 2_138_112L, "B8A5E5137BB18EC42C7E0E2FE5B3E5E760E11E0B0D5DDF0098186995AA7C0F5E"),
    ];

    public static readonly ExpectedFile Disc2Executable =
        new("default.xex", 4_530_176L, "313D11190FC1505B251A303F368FCDA11C0FA7CC5DBEFDDBDBF7F2B5CE278AD0");

    public static readonly IReadOnlyList<ExpectedFile> Tu4Files =
    [
        new("disc001/default.xexp", 1_368_064L, "05CF18162D6F3607E92317A313BAEAF6B88EC816DE28241C9A22F79E273E64ED"),
        new("disc001/XMediaFacade_default.xexp", 452_608L, "A60903988F8AF491201839B26720DE5FE6456E5F15E1BD6DEF2CD8AD245F2808"),
        new("disc001/SpeechFacade_default.xexp", 452_608L, "A7E54B22EF8AE26A04DB65BC20D50DF38E58B0F95F6F32C3B7DD970784A041B1"),
        new("disc001/media.zip", 941_852L, "ADB194E252695016B7E1EA8F71A263C6229C3DA8D493C0BF95DC676D587A32C1"),
        new("disc001/Media/tracks/LeMans/patch_bin.zip", 4_918_248L, "C484DCC8770CE570E8B9CD1FCD6A30504421BF3599A8A4EADDED3B7CAE36A2F9"),
        new("disc002/default.xexp", 4_096L, "0662307F0F8256D78083E943374747CD59F6B06A6B02933B3C90C816383AB15D"),
    ];

    public static readonly IReadOnlyList<string> RequiredTu4Disc1Files =
        ["default.xexp", "XMediaFacade_default.xexp", "SpeechFacade_default.xexp", "media.zip"];

    public static readonly IReadOnlyList<string> Disc2PackNames =
        ["4d53091000000001", "4d53091000000002", "4d53091000000003", "4d53091000000004"];

    public static string Sha256File(string path)
    {
        using var stream = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(stream));
    }

    public static string Sha256Bytes(ReadOnlySpan<byte> data) =>
        Convert.ToHexString(SHA256.HashData(data));
}

public sealed record XexExecutionInfo(
    uint MediaId,
    uint Version,
    uint BaseVersion,
    uint TitleId,
    byte Platform,
    byte ExecType,
    byte DiscNumber,
    byte DiscCount,
    long SizeBytes,
    string Sha256);

/// <summary>Parses Xbox 360 XEX2 optional header 0x00040006 (XEX_HEADER_EXECUTION_INFO).</summary>
public static class Xex2Header
{
    public static XexExecutionInfo ParseFile(string xexPath)
    {
        var data = File.ReadAllBytes(xexPath);
        return ParseBytes(data);
    }

    public static XexExecutionInfo ParseBytes(ReadOnlySpan<byte> data)
    {
        if (data.Length < 24 || data[0] != (byte)'X' || data[1] != (byte)'E' ||
            data[2] != (byte)'X' || data[3] != (byte)'2')
        {
            throw new InvalidDataException("Not a valid Xbox 360 XEX2 executable.");
        }

        var optCount = BinaryPrimitives.ReadUInt32BigEndian(data.Slice(20, 4));
        var pos = 24;
        for (uint i = 0; i < optCount && pos + 8 <= data.Length; i++, pos += 8)
        {
            var key = BinaryPrimitives.ReadUInt32BigEndian(data.Slice(pos, 4));
            var val = BinaryPrimitives.ReadUInt32BigEndian(data.Slice(pos + 4, 4));
            if (key != 0x00040006u) continue;
            if ((long)val + 24 > data.Length)
                throw new InvalidDataException("Truncated XEX_HEADER_EXECUTION_INFO header.");

            var off = (int)val;
            return new XexExecutionInfo(
                MediaId: BinaryPrimitives.ReadUInt32BigEndian(data.Slice(off, 4)),
                Version: BinaryPrimitives.ReadUInt32BigEndian(data.Slice(off + 4, 4)),
                BaseVersion: BinaryPrimitives.ReadUInt32BigEndian(data.Slice(off + 8, 4)),
                TitleId: BinaryPrimitives.ReadUInt32BigEndian(data.Slice(off + 12, 4)),
                Platform: data[off + 16],
                ExecType: data[off + 17],
                DiscNumber: data[off + 18],
                DiscCount: data[off + 19],
                SizeBytes: data.Length,
                Sha256: Fm4Specs.Sha256Bytes(data));
        }

        throw new InvalidDataException("XEX_HEADER_EXECUTION_INFO (0x00040006) not found in XEX2.");
    }
}

public sealed record XdvdfsEntry(string GuestPath, long Sector, long Size);

/// <summary>Read-only Xbox 360 XDVDFS ISO reader with 0xFFFF padding &amp; cycle guards.</summary>
public sealed class XdvdfsImage : IDisposable
{
    public const int SectorSize = 2048;
    private static readonly byte[] Magic = Encoding.ASCII.GetBytes("MICROSOFT*XBOX*MEDIA");
    private static readonly long[] PartitionOffsets = [0x0FD90000L, 0x02080000L, 0x00000000L, 0x18300000L];
    private const long MaxDirTableBytes = 64L << 20;

    private readonly FileStream _stream;
    private readonly long _partitionOffset;
    private readonly long _rootSector;
    private readonly long _rootSize;

    public XdvdfsImage(string isoPath)
    {
        _stream = new FileStream(isoPath, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20);
        var found = FindPartition(_stream)
            ?? throw new InvalidDataException($"No XDVDFS volume header found in {Path.GetFileName(isoPath)}.");
        _partitionOffset = found.PartitionOffset;
        _rootSector = found.RootSector;
        _rootSize = found.RootSize;
    }

    public static bool HasXdvdfsMagic(string isoPath)
    {
        try
        {
            using var stream = new FileStream(isoPath, FileMode.Open, FileAccess.Read, FileShare.Read);
            return FindPartition(stream) is not null;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    private sealed record PartitionHeader(long PartitionOffset, long RootSector, long RootSize);

    private static PartitionHeader? FindPartition(Stream stream)
    {
        Span<byte> header = stackalloc byte[28];
        foreach (var cand in PartitionOffsets)
        {
            var pos = cand + 32L * SectorSize;
            if (pos + header.Length > stream.Length) continue;
            stream.Seek(pos, SeekOrigin.Begin);
            if (ReadExact(stream, header) && header[..20].SequenceEqual(Magic))
            {
                var rootSector = BinaryPrimitives.ReadUInt32LittleEndian(header.Slice(20, 4));
                var rootSize = BinaryPrimitives.ReadUInt32LittleEndian(header.Slice(24, 4));
                return new PartitionHeader(cand, rootSector, rootSize);
            }
        }
        return null;
    }

    public List<XdvdfsEntry> ListFiles()
    {
        var results = new List<XdvdfsEntry>();
        var pending = new Stack<(string Prefix, long Sector, long Size)>();
        pending.Push(("", _rootSector, _rootSize));

        while (pending.Count > 0)
        {
            var (prefix, sector, size) = pending.Pop();
            if (size == 0) continue;
            if (size > MaxDirTableBytes)
                throw new InvalidDataException("XDVDFS directory table exceeds safety limit.");

            var table = new byte[size];
            _stream.Seek(_partitionOffset + sector * SectorSize, SeekOrigin.Begin);
            if (!ReadExact(_stream, table))
                throw new EndOfStreamException("Truncated XDVDFS directory table.");

            var stack = new Stack<int>();
            var seen = new HashSet<int>();
            stack.Push(0);
            while (stack.Count > 0)
            {
                var off = stack.Pop();
                var pos = off * 4;
                if (!seen.Add(off) || pos < 0 || pos + 14 > table.Length) continue;

                var left = BinaryPrimitives.ReadUInt16LittleEndian(table.AsSpan(pos, 2));
                var right = BinaryPrimitives.ReadUInt16LittleEndian(table.AsSpan(pos + 2, 2));
                if (left == 0xFFFF && right == 0xFFFF) continue;

                if (right != 0 && right != 0xFFFF) stack.Push(right);
                if (left != 0 && left != 0xFFFF) stack.Push(left);

                var fileSector = BinaryPrimitives.ReadUInt32LittleEndian(table.AsSpan(pos + 4, 4));
                var fileSize = BinaryPrimitives.ReadUInt32LittleEndian(table.AsSpan(pos + 8, 4));
                var attrs = table[pos + 12];
                var nameLen = table[pos + 13];
                if (nameLen == 0 || pos + 14 + nameLen > table.Length) continue;

                var name = Encoding.Latin1.GetString(table, pos + 14, nameLen);
                if (name is "." or ".." || name.Contains('/') || name.Contains('\\')) continue;
                if (prefix.Length == 0 && string.Equals(name, Fm4Specs.SystemUpdateFolder, StringComparison.OrdinalIgnoreCase))
                    continue;

                var fullPath = prefix + name;
                if ((attrs & 0x10) != 0)
                    pending.Push((fullPath + "/", fileSector, fileSize));
                else
                    results.Add(new XdvdfsEntry(fullPath, fileSector, fileSize));
            }
        }
        return results;
    }

    public byte[] ReadFileBytes(XdvdfsEntry entry)
    {
        var data = new byte[entry.Size];
        _stream.Seek(_partitionOffset + entry.Sector * SectorSize, SeekOrigin.Begin);
        if (!ReadExact(_stream, data))
            throw new EndOfStreamException($"Truncated ISO read for {entry.GuestPath}.");
        return data;
    }

    public string CopyFile(long sector, long size, string destinationPath, CancellationToken ct)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(destinationPath)!);
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        using var output = new FileStream(destinationPath, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 20);
        _stream.Seek(_partitionOffset + sector * SectorSize, SeekOrigin.Begin);
        var buffer = new byte[4 << 20];
        var remaining = size;
        while (remaining > 0)
        {
            ct.ThrowIfCancellationRequested();
            var toRead = (int)Math.Min(remaining, buffer.Length);
            var read = _stream.Read(buffer, 0, toRead);
            if (read <= 0)
                throw new EndOfStreamException("Disc image ended unexpectedly during extraction.");
            output.Write(buffer, 0, read);
            hash.AppendData(buffer, 0, read);
            remaining -= read;
        }
        return Convert.ToHexString(hash.GetHashAndReset());
    }

    private static bool ReadExact(Stream stream, Span<byte> buffer)
    {
        var total = 0;
        while (total < buffer.Length)
        {
            var read = stream.Read(buffer[total..]);
            if (read <= 0) return false;
            total += read;
        }
        return true;
    }

    public void Dispose() => _stream.Dispose();
}

public sealed record StfsEntry(
    string Name,
    string Path,
    bool IsDirectory,
    bool IsContiguous,
    int ValidBlocks,
    int StartBlock,
    short ParentIndex,
    uint SizeBytes);

/// <summary>Read-only Xbox 360 STFS (LIVE/PIRS/CON) container reader with full L0/L1/L2
/// block chain &amp; hash-table math (>113 MiB DLC/Disc 2 safe).</summary>
public sealed class StfsReader : IDisposable
{
    public const int BlockSize = 0x1000;
    public const int BlocksPerTable = 170;
    public const int BlocksPerL1 = BlocksPerTable * BlocksPerTable; // 28,900
    public const int EndOfChain = 0xFFFFFF;

    private readonly FileStream _stream;
    private readonly long _baseOffset;
    private readonly int _hashShift;
    private readonly int _tableBlocks;
    private readonly int _tableStart;
    private readonly uint _allocatedBlocks;

    public string Magic { get; }
    public uint HeaderSize { get; }
    public uint ContentType { get; }
    public uint MediaId { get; }
    public uint Version { get; }
    public uint BaseVersion { get; }
    public uint TitleId { get; }
    public string DisplayName { get; }

    public StfsReader(string path)
    {
        _stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 16);
        try
        {
            var hdr = new byte[Math.Min(_stream.Length, 0x9800)];
            var read = _stream.Read(hdr, 0, hdr.Length);
            if (read < 0x1711)
                throw new InvalidDataException($"File too small to be an STFS container: {Path.GetFileName(path)}");

            Magic = Encoding.ASCII.GetString(hdr, 0, 4);
            if (Magic is not ("LIVE" or "PIRS" or "CON "))
                throw new InvalidDataException($"Not an STFS container: {Path.GetFileName(path)}");

            HeaderSize = BinaryPrimitives.ReadUInt32BigEndian(hdr.AsSpan(0x340, 4));
            ContentType = BinaryPrimitives.ReadUInt32BigEndian(hdr.AsSpan(0x344, 4));
            MediaId = BinaryPrimitives.ReadUInt32BigEndian(hdr.AsSpan(0x354, 4));
            Version = BinaryPrimitives.ReadUInt32BigEndian(hdr.AsSpan(0x358, 4));
            BaseVersion = BinaryPrimitives.ReadUInt32BigEndian(hdr.AsSpan(0x35C, 4));
            TitleId = BinaryPrimitives.ReadUInt32BigEndian(hdr.AsSpan(0x360, 4));
            var rawName = Encoding.BigEndianUnicode.GetString(hdr, 0x411, 0x80);
            var nul = rawName.IndexOf('\0');
            DisplayName = nul >= 0 ? rawName[..nul] : rawName;

            _baseOffset = (HeaderSize + 0xFFFL) & ~0xFFFL;

            var desc = hdr.AsSpan(0x379, 0x24);
            var flags = desc[2];
            _hashShift = (flags & 1) != 0 ? 0 : 1;
            _tableBlocks = BinaryPrimitives.ReadUInt16LittleEndian(desc.Slice(3, 2));
            _tableStart = desc[5] | (desc[6] << 8) | (desc[7] << 16);
            _allocatedBlocks = BinaryPrimitives.ReadUInt32BigEndian(desc.Slice(0x1C, 4));
        }
        catch
        {
            _stream.Dispose();
            throw;
        }
    }

    public static bool IsStfsFile(string path)
    {
        try
        {
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
            if (stream.Length < 0x1711) return false;
            Span<byte> magic = stackalloc byte[4];
            if (stream.Read(magic) != 4) return false;
            var tag = Encoding.ASCII.GetString(magic);
            return tag is "LIVE" or "PIRS" or "CON ";
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    public static long BackingBlockForData(long dataBlock, int hashShift)
    {
        var adj = ((dataBlock + BlocksPerTable) / BlocksPerTable) << hashShift;
        if (dataBlock >= BlocksPerTable)
        {
            adj += ((dataBlock + BlocksPerL1) / BlocksPerL1) << hashShift;
            if (dataBlock >= BlocksPerL1)
                adj += 1L << hashShift;
        }
        return dataBlock + adj;
    }

    public static long L0HashBlock(long dataBlock, int hashShift, uint allocatedBlocks)
    {
        var l0Idx = dataBlock / BlocksPerTable;
        var step = BlocksPerTable + (1L << hashShift);
        var blk = l0Idx * step;
        if (allocatedBlocks > BlocksPerTable)
        {
            blk += ((l0Idx / BlocksPerTable) + 1) << hashShift;
            if (allocatedBlocks > BlocksPerL1)
                blk += 1L << hashShift;
        }
        return blk;
    }

    private int NextBlock(int dataBlock)
    {
        var l0Blk = L0HashBlock(dataBlock, _hashShift, _allocatedBlocks);
        var entOff = (dataBlock % BlocksPerTable) * 24 + 21;
        _stream.Seek(_baseOffset + l0Blk * BlockSize + entOff, SeekOrigin.Begin);
        Span<byte> raw = stackalloc byte[3];
        if (_stream.Read(raw) < 3) return EndOfChain;
        return (raw[0] << 16) | (raw[1] << 8) | raw[2];
    }

    private byte[] ReadChain(int start, int count, bool contiguous, long size)
    {
        var outLen = (int)Math.Min(size, (long)count * BlockSize);
        var result = new byte[outLen];
        var blk = start;
        var seen = new HashSet<int>();
        var written = 0;
        var blockBuf = new byte[BlockSize];

        for (var i = 0; i < count && written < outLen; i++)
        {
            if (blk == EndOfChain || !seen.Add(blk)) break;
            var backing = BackingBlockForData(blk, _hashShift);
            _stream.Seek(_baseOffset + backing * BlockSize, SeekOrigin.Begin);
            var want = Math.Min(BlockSize, outLen - written);
            var got = _stream.Read(blockBuf, 0, want);
            if (got <= 0) break;
            Buffer.BlockCopy(blockBuf, 0, result, written, got);
            written += got;
            blk = contiguous ? blk + 1 : NextBlock(blk);
        }

        if (written < outLen) Array.Resize(ref result, written);
        return result;
    }

    public List<StfsEntry> ListEntries()
    {
        var raw = ReadChain(_tableStart, _tableBlocks, contiguous: false, (long)_tableBlocks * BlockSize);
        var rawItems = new List<(string Name, bool IsDir, bool Contig, int Valid, int Start, short Parent, uint Size)>();

        for (var pos = 0; pos + 0x40 <= raw.Length; pos += 0x40)
        {
            if (raw[pos] == 0) break;
            var flags = raw[pos + 0x28];
            var nameLen = flags & 0x3F;
            var name = Encoding.Latin1.GetString(raw, pos, nameLen);
            var valid = raw[pos + 0x29] | (raw[pos + 0x2A] << 8) | (raw[pos + 0x2B] << 16);
            var start = raw[pos + 0x2F] | (raw[pos + 0x30] << 8) | (raw[pos + 0x31] << 16);
            var parent = BinaryPrimitives.ReadInt16BigEndian(raw.AsSpan(pos + 0x32, 2));
            var size = BinaryPrimitives.ReadUInt32BigEndian(raw.AsSpan(pos + 0x34, 4));
            rawItems.Add((name, (flags & 0x80) != 0, (flags & 0x40) != 0, valid, start, parent, size));
        }

        var entries = new List<StfsEntry>(rawItems.Count);
        for (var i = 0; i < rawItems.Count; i++)
        {
            var item = rawItems[i];
            var parts = new List<string> { item.Name };
            var p = item.Parent;
            var guard = 0;
            while (p >= 0 && p < rawItems.Count && guard++ < 64)
            {
                parts.Add(rawItems[p].Name);
                p = rawItems[p].Parent;
            }
            parts.Reverse();
            entries.Add(new StfsEntry(
                item.Name, string.Join('/', parts), item.IsDir, item.Contig,
                item.Valid, item.Start, item.Parent, item.Size));
        }
        return entries;
    }

    public byte[] ReadEntry(StfsEntry entry) =>
        ReadChain(entry.StartBlock, entry.ValidBlocks, entry.IsContiguous, entry.SizeBytes);

    public void Dispose() => _stream.Dispose();
}
