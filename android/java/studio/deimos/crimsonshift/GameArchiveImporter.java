package studio.deimos.crimsonshift;

import java.io.EOFException;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.Deque;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Pure-Java on-device retail archive importer for Crimson Shift (Forza Motorsport 4 TU4).
 *
 * Supports:
 *  - FM4 USA 1.0 Disc 1 XDVDFS ISO (TitleID 0x4D530910, MediaID 0x26FF1101) -> game/disc/
 *  - FM4 USA Disc 2 XDVDFS ISO (TitleID 0x4D530910, MediaID 0x0F5C87F9) -> game/disc2-raw/
 *  - FM4 Title Update v4 STFS (tu00000008_00000000) or .zip -> game/update/disc001/ &amp; disc002/
 *  - FM4 Marketplace DLC STFS packages (TitleID 0x4D530910, ContentType 0x00000002,
 *    excluding Avatar Awards 0x00009000, SHA-256 deduplicated) -> game/dlc-raw/
 */
final class GameArchiveImporter {
    static final int FM4_TITLE_ID = 0x4D530910;
    static final int FM4_DISC1_MEDIA_ID = 0x26FF1101;
    static final int FM4_DISC2_MEDIA_ID = 0x0F5C87F9;

    static final int STFS_CONTENT_MARKETPLACE = 0x00000002;
    static final int STFS_CONTENT_TITLE_UPDATE = 0x000B0000;
    static final int STFS_CONTENT_AVATAR = 0x00009000;

    static final String TU4_PACKAGE_NAME = "tu00000008_00000000";
    static final long TU4_PACKAGE_SIZE = 8245248L;
    static final String TU4_PACKAGE_SHA256 =
            "BBC7C2317931B3CD74F2F321D9AD98CE6B63B894B5FC2D4A400957CE26654736";

    static final String[] TU4_DISC1_REQUIRED_FILES = {
            "default.xexp",
            "XMediaFacade_default.xexp",
            "SpeechFacade_default.xexp",
            "media.zip"
    };

    private static final byte[] XDVDFS_MAGIC =
            "MICROSOFT*XBOX*MEDIA".getBytes(StandardCharsets.US_ASCII);
    private static final long[] XDVDFS_PARTITION_OFFSETS = {
            0x0FD90000L, 0x02080000L, 0L, 0x18300000L
    };
    private static final int XDVDFS_SECTOR_SIZE = 2048;
    private static final long MAX_DIR_TABLE_BYTES = 64L << 20;

    private static final int STFS_BLOCK_SIZE = 0x1000;
    private static final int STFS_PER_TABLE = 170;
    private static final int STFS_PER_L1 = STFS_PER_TABLE * STFS_PER_TABLE;
    private static final int STFS_END_OF_CHAIN = 0xFFFFFF;
    private static final int STFS_MAGIC_CON = 0x434F4E20;
    private static final int STFS_MAGIC_PIRS = 0x50495253;
    private static final int STFS_MAGIC_LIVE = 0x4C495645;

    private static final Map<String, ExpectedFile> DISC1_EXECUTABLES;
    private static final ExpectedFile DISC2_EXECUTABLE = new ExpectedFile(
            "default.xex", 4530176L,
            "313D11190FC1505B251A303F368FCDA11C0FA7CC5DBEFDDBDBF7F2B5CE278AD0");
    private static final Map<String, ExpectedFile> TU4_EXPECTED_FILES;

    static {
        Map<String, ExpectedFile> disc1 = new LinkedHashMap<>();
        putExpected(disc1, "default.xex", 15155200L,
                "3618E85AF83E972DDCC1B0D0DD808E78E29AB4AB3890A15B31C210A6A3E93E09");
        putExpected(disc1, "XMediaFacade_default.xex", 2662400L,
                "560BB53FC9A335399E82BA92121410E6781841CBABE3E9DFBF0DE43DDE7258E9");
        putExpected(disc1, "SpeechFacade_default.xex", 2138112L,
                "B8A5E5137BB18EC42C7E0E2FE5B3E5E760E11E0B0D5DDF0098186995AA7C0F5E");
        DISC1_EXECUTABLES = Collections.unmodifiableMap(disc1);

        Map<String, ExpectedFile> tu4 = new LinkedHashMap<>();
        putExpected(tu4, "disc001/default.xexp", 1368064L,
                "05CF18162D6F3607E92317A313BAEAF6B88EC816DE28241C9A22F79E273E64ED");
        putExpected(tu4, "disc001/XMediaFacade_default.xexp", 452608L,
                "A60903988F8AF491201839B26720DE5FE6456E5F15E1BD6DEF2CD8AD245F2808");
        putExpected(tu4, "disc001/SpeechFacade_default.xexp", 452608L,
                "A7E54B22EF8AE26A04DB65BC20D50DF38E58B0F95F6F32C3B7DD970784A041B1");
        putExpected(tu4, "disc001/media.zip", 941852L,
                "ADB194E252695016B7E1EA8F71A263C6229C3DA8D493C0BF95DC676D587A32C1");
        putExpected(tu4, "disc001/Media/tracks/LeMans/patch_bin.zip", 4918248L,
                "C484DCC8770CE570E8B9CD1FCD6A30504421BF3599A8A4EADDED3B7CAE36A2F9");
        putExpected(tu4, "disc002/default.xexp", 4096L,
                "0662307F0F8256D78083E943374747CD59F6B06A6B02933B3C90C816383AB15D");
        TU4_EXPECTED_FILES = Collections.unmodifiableMap(tu4);
    }

    private static void putExpected(Map<String, ExpectedFile> map, String path, long size, String sha256) {
        map.put(path.toLowerCase(Locale.ROOT), new ExpectedFile(path, size, sha256));
    }

    interface ProgressListener {
        void onStatus(String message);
        void onProgress(long doneBytes, long totalBytes, int fileNumber, int fileCount);
    }

    static final class IsoImportResult {
        final int discNumber;
        final int fileCount;

        IsoImportResult(int discNumber, int fileCount) {
            this.discNumber = discNumber;
            this.fileCount = fileCount;
        }
    }

    static final class StfsImportResult {
        final boolean isTitleUpdate;
        final String displayName;

        StfsImportResult(boolean isTitleUpdate, String displayName) {
            this.isTitleUpdate = isTitleUpdate;
            this.displayName = displayName;
        }
    }

    private static final class ExpectedFile {
        final String canonicalPath;
        final long size;
        final String sha256;

        ExpectedFile(String canonicalPath, long size, String sha256) {
            this.canonicalPath = canonicalPath;
            this.size = size;
            this.sha256 = sha256;
        }
    }

    private static final class XexInfo {
        final int mediaId;
        final int titleId;
        final int discNumber;
        final String sha256;

        XexInfo(int mediaId, int titleId, int discNumber, String sha256) {
            this.mediaId = mediaId;
            this.titleId = titleId;
            this.discNumber = discNumber;
            this.sha256 = sha256;
        }
    }

    private static final class IsoEntry {
        final String guestPath;
        final long sector;
        final long size;

        IsoEntry(String guestPath, long sector, long size) {
            this.guestPath = guestPath;
            this.sector = sector;
            this.size = size;
        }
    }

    private static final class DirTask {
        final String prefix;
        final long sector;
        final long size;

        DirTask(String prefix, long sector, long size) {
            this.prefix = prefix;
            this.sector = sector;
            this.size = size;
        }
    }

    private GameArchiveImporter() {}

    // ---- Format detection -----------------------------------------------

    static boolean isXdvdfsIso(FileChannel channel) {
        try {
            return findXdvdfsHeader(channel) != null;
        } catch (IOException error) {
            return false;
        }
    }

    static boolean isStfsMagic(byte[] header4) {
        if (header4 == null || header4.length < 4) return false;
        int magic = u32BE(header4, 0);
        return magic == STFS_MAGIC_LIVE || magic == STFS_MAGIC_PIRS || magic == STFS_MAGIC_CON;
    }

    static boolean isZipMagic(byte[] header4) {
        if (header4 == null || header4.length < 4) return false;
        return header4[0] == 0x50 && header4[1] == 0x4B
                && (header4[2] == 0x03 || header4[2] == 0x05 || header4[2] == 0x07)
                && (header4[3] == 0x04 || header4[3] == 0x06 || header4[3] == 0x08);
    }

    static boolean zipLooksLikeTitleUpdate(InputStream in) {
        try (ZipInputStream zis = new ZipInputStream(in)) {
            boolean hasXexp = false;
            boolean hasMedia = false;
            ZipEntry entry;
            while ((entry = zis.getNextEntry()) != null) {
                if (entry.isDirectory()) continue;
                String base = baseName(entry.getName());
                if (base == null) continue;
                if (base.equalsIgnoreCase(TU4_PACKAGE_NAME)) return true;
                if (base.equalsIgnoreCase("default.xexp")) hasXexp = true;
                if (base.equalsIgnoreCase("media.zip")) hasMedia = true;
                if (hasXexp && hasMedia) return true;
            }
            return false;
        } catch (IOException error) {
            return false;
        }
    }

    // ---- XEX2 ExecutionInfo parser --------------------------------------

    private static XexInfo parseXex2(byte[] data) throws IOException {
        if (data.length < 24 || data[0] != 'X' || data[1] != 'E' || data[2] != 'X' || data[3] != '2') {
            throw new IOException("default.xex is not a valid Xbox 360 XEX2 binary");
        }
        int optCount = u32BE(data, 20);
        int pos = 24;
        for (int i = 0; i < optCount && pos + 8 <= data.length; i++, pos += 8) {
            int key = u32BE(data, pos);
            int val = u32BE(data, pos + 4);
            if (key == 0x00040006) {
                if (val < 0 || val + 24 > data.length) {
                    throw new IOException("truncated XEX_HEADER_EXECUTION_INFO");
                }
                int mediaId = u32BE(data, val);
                int titleId = u32BE(data, val + 12);
                int discNum = data[val + 18] & 0xFF;
                return new XexInfo(mediaId, titleId, discNum, sha256Bytes(data));
            }
        }
        throw new IOException("XEX_HEADER_EXECUTION_INFO (0x00040006) missing from default.xex");
    }

    // ---- XDVDFS ISO extraction (Disc 1 or Disc 2 auto-detected) ---------

    private static final class XdvdfsHeader {
        final long partitionOffset;
        final long rootSector;
        final long rootSize;

        XdvdfsHeader(long partitionOffset, long rootSector, long rootSize) {
            this.partitionOffset = partitionOffset;
            this.rootSector = rootSector;
            this.rootSize = rootSize;
        }
    }

    private static XdvdfsHeader findXdvdfsHeader(FileChannel channel) throws IOException {
        long fileSize = channel.size();
        byte[] header = new byte[28];
        for (long offset : XDVDFS_PARTITION_OFFSETS) {
            long pos = offset + 32L * XDVDFS_SECTOR_SIZE;
            if (pos + header.length > fileSize) continue;
            readFully(channel, pos, header, 0, header.length);
            if (startsWith(header, XDVDFS_MAGIC)) {
                long rootSector = u32LE(header, 20);
                long rootSize = u32LE(header, 24);
                return new XdvdfsHeader(offset, rootSector, rootSize);
            }
        }
        return null;
    }

    static IsoImportResult extractIsoAuto(FileChannel channel, File gameRootDir,
                                          File disc1Incomplete, ProgressListener listener) throws IOException {
        if (listener != null) listener.onStatus("Reading Forza Motorsport 4 Xbox 360 ISO…");
        XdvdfsHeader header = findXdvdfsHeader(channel);
        if (header == null) {
            throw new IOException("not an Xbox 360 disc image (XDVDFS header not found)");
        }

        List<IsoEntry> entries = listXdvdfsFiles(channel, header);
        IsoEntry defaultXex = null;
        for (IsoEntry entry : entries) {
            if (entry.guestPath.equalsIgnoreCase("default.xex")) {
                defaultXex = entry;
                break;
            }
        }
        if (defaultXex == null) {
            throw new IOException("ISO is missing default.xex");
        }
        if (defaultXex.size > (32L << 20)) {
            throw new IOException("default.xex size is unexpectedly large");
        }
        byte[] xexBytes = new byte[(int) defaultXex.size];
        readFully(channel, header.partitionOffset + defaultXex.sector * XDVDFS_SECTOR_SIZE,
                xexBytes, 0, xexBytes.length);
        XexInfo xexInfo = parseXex2(xexBytes);
        if (xexInfo.titleId != FM4_TITLE_ID) {
            throw new IOException(String.format(Locale.ROOT,
                    "wrong Xbox 360 title (TitleID 0x%08X, expected FM4 0x%08X)",
                    xexInfo.titleId, FM4_TITLE_ID));
        }

        int discNum = xexInfo.discNumber;
        File dstDir;
        File marker = null;
        if (discNum == 1) {
            if (xexInfo.mediaId != FM4_DISC1_MEDIA_ID) {
                throw new IOException(String.format(Locale.ROOT,
                        "Disc 1 MediaID 0x%08X does not match USA Retail 1.0 (0x%08X)",
                        xexInfo.mediaId, FM4_DISC1_MEDIA_ID));
            }
            ExpectedFile spec = DISC1_EXECUTABLES.get("default.xex");
            if (spec != null && !spec.sha256.equalsIgnoreCase(xexInfo.sha256)) {
                throw new IOException("Disc 1 default.xex SHA-256 mismatch (need FM4 USA 1.0)");
            }
            dstDir = new File(gameRootDir, "disc");
            marker = disc1Incomplete;
            if (listener != null) listener.onStatus("Verified FM4 Disc 1 (USA 1.0). Extracting…");
        } else if (discNum == 2) {
            if (xexInfo.mediaId != FM4_DISC2_MEDIA_ID) {
                throw new IOException(String.format(Locale.ROOT,
                        "Disc 2 MediaID 0x%08X does not match FM4 USA Disc 2 (0x%08X)",
                        xexInfo.mediaId, FM4_DISC2_MEDIA_ID));
            }
            if (!DISC2_EXECUTABLE.sha256.equalsIgnoreCase(xexInfo.sha256)) {
                throw new IOException("Disc 2 default.xex SHA-256 mismatch");
            }
            dstDir = new File(gameRootDir, "disc2-raw");
            if (listener != null) listener.onStatus("Verified FM4 Disc 2 (Content Disc). Extracting car packs…");
        } else {
            throw new IOException("unsupported FM4 disc number: " + discNum);
        }

        Collections.sort(entries, new Comparator<IsoEntry>() {
            @Override
            public int compare(IsoEntry a, IsoEntry b) {
                return Long.compare(a.sector, b.sector);
            }
        });

        long totalBytes = 0;
        long neededBytes = 0;
        for (IsoEntry entry : entries) {
            totalBytes += entry.size;
            File target = safeChild(dstDir, entry.guestPath);
            if (!target.isFile() || target.length() != entry.size) {
                neededBytes += entry.size;
            }
        }

        dstDir.mkdirs();
        long usable = dstDir.getUsableSpace();
        if (usable > 0 && neededBytes > usable - (256L << 20)) {
            throw new IOException("not enough free space to extract Disc " + discNum
                    + " (" + formatSize(neededBytes) + " needed)");
        }
        if (marker != null) {
            marker.getParentFile().mkdirs();
            new FileOutputStream(marker).close();
        }

        byte[] buffer = new byte[4 << 20];
        ByteBuffer bb = ByteBuffer.wrap(buffer);
        long done = 0;
        int count = entries.size();
        for (int i = 0; i < count; i++) {
            IsoEntry entry = entries.get(i);
            ExpectedFile exeSpec = discNum == 1
                    ? DISC1_EXECUTABLES.get(entry.guestPath.toLowerCase(Locale.ROOT))
                    : (entry.guestPath.equalsIgnoreCase("default.xex") ? DISC2_EXECUTABLE : null);
            File target = safeChild(dstDir, entry.guestPath);

            if (exeSpec == null && target.isFile() && target.length() == entry.size) {
                done += entry.size;
                if (listener != null) listener.onProgress(done, totalBytes, i + 1, count);
                continue;
            }
            if (exeSpec != null && target.isFile() && target.length() == entry.size
                    && exeSpec.sha256.equalsIgnoreCase(sha256File(target))) {
                done += entry.size;
                if (listener != null) listener.onProgress(done, totalBytes, i + 1, count);
                continue;
            }

            target.getParentFile().mkdirs();
            File part = new File(target.getPath() + ".part");
            MessageDigest md = exeSpec != null ? newSha256() : null;
            long position = header.partitionOffset + entry.sector * XDVDFS_SECTOR_SIZE;
            long remaining = entry.size;
            long fileBefore = done;

            try (OutputStream out = new FileOutputStream(part)) {
                while (remaining > 0) {
                    int toRead = (int) Math.min(remaining, buffer.length);
                    bb.clear();
                    bb.limit(toRead);
                    int read = channel.read(bb, position);
                    if (read <= 0) {
                        throw new EOFException("disc image ended unexpectedly reading " + entry.guestPath);
                    }
                    out.write(buffer, 0, read);
                    if (md != null) md.update(buffer, 0, read);
                    position += read;
                    remaining -= read;
                    done += read;
                    if (listener != null) listener.onProgress(done, totalBytes, i + 1, count);
                }
            } catch (IOException error) {
                part.delete();
                throw error;
            }

            if (exeSpec != null) {
                String actual = toHex(md.digest());
                if (!exeSpec.sha256.equalsIgnoreCase(actual)) {
                    part.delete();
                    throw new IOException("Disc " + discNum + " " + exeSpec.canonicalPath + " SHA-256 mismatch");
                }
            }
            if (target.exists() && !target.delete()) {
                part.delete();
                throw new IOException("cannot replace " + target.getName());
            }
            if (!part.renameTo(target)) {
                part.delete();
                throw new IOException("cannot finish " + target.getName());
            }
            done = fileBefore + entry.size;
        }

        if (marker != null) marker.delete();
        return new IsoImportResult(discNum, count);
    }

    private static List<IsoEntry> listXdvdfsFiles(FileChannel channel, XdvdfsHeader header)
            throws IOException {
        List<IsoEntry> results = new ArrayList<>();
        Deque<DirTask> pending = new ArrayDeque<>();
        pending.push(new DirTask("", header.rootSector, header.rootSize));

        while (!pending.isEmpty()) {
            DirTask dir = pending.pop();
            if (dir.size == 0) continue;
            if (dir.size > MAX_DIR_TABLE_BYTES) {
                throw new IOException("XDVDFS directory table exceeds safety limit");
            }
            byte[] table = new byte[(int) dir.size];
            readFully(channel, header.partitionOffset + dir.sector * XDVDFS_SECTOR_SIZE,
                    table, 0, table.length);

            Deque<Integer> stack = new ArrayDeque<>();
            Set<Integer> seen = new HashSet<>();
            stack.push(0);
            while (!stack.isEmpty()) {
                int pos = stack.pop();
                if (!seen.add(pos) || pos < 0 || pos + 14 > table.length) continue;
                int left = u16LE(table, pos);
                int right = u16LE(table, pos + 2);
                if (left == 0xFFFF && right == 0xFFFF) continue;

                long start = u32LE(table, pos + 4);
                long length = u32LE(table, pos + 8);
                int attrs = table[pos + 12] & 0xFF;
                int nameLen = table[pos + 13] & 0xFF;
                if (nameLen == 0 || pos + 14 + nameLen > table.length) continue;

                String name = new String(table, pos + 14, nameLen, StandardCharsets.ISO_8859_1);
                if (left != 0 && left != 0xFFFF) stack.push(left * 4);
                if (right != 0 && right != 0xFFFF) stack.push(right * 4);

                validateSegment(name);
                if (dir.prefix.isEmpty() && name.equalsIgnoreCase("$SystemUpdate")) continue;
                String fullPath = dir.prefix + name;
                if ((attrs & 0x10) != 0) {
                    pending.push(new DirTask(fullPath + "/", start, length));
                } else {
                    results.add(new IsoEntry(fullPath, start, length));
                }
            }
        }
        return results;
    }

    // ---- STFS Auto-Importer (TU v4 or Marketplace DLC) ------------------

    static StfsImportResult importStfsStream(InputStream in, String suggestedFileName,
                                             File updateRootDir, File dlcRawDir, File tempDir,
                                             File tuIncomplete, ProgressListener listener)
            throws IOException {
        tempDir.mkdirs();
        File stfsTemp = new File(tempDir, "stfs-" + System.nanoTime() + ".tmp");
        try {
            if (listener != null) listener.onStatus("Reading Xbox 360 STFS container…");
            String digest = copyAndHashStream(in, stfsTemp, 0, listener);
            try (FileInputStream fis = new FileInputStream(stfsTemp);
                 FileChannel channel = fis.getChannel()) {
                StfsReader reader = new StfsReader(channel);
                if (reader.titleId != FM4_TITLE_ID) {
                    throw new IOException(String.format(Locale.ROOT,
                            "STFS package is not Forza Motorsport 4 (TitleID 0x%08X)", reader.titleId));
                }
                if (reader.contentType == STFS_CONTENT_TITLE_UPDATE) {
                    extractVerifiedTu4(stfsTemp, digest, reader, updateRootDir, tuIncomplete, listener);
                    return new StfsImportResult(true, "Title Update v4");
                }
                if (reader.contentType == STFS_CONTENT_AVATAR) {
                    throw new IOException("Avatar Award package skipped (not FM4 game DLC)");
                }
                if (reader.contentType == STFS_CONTENT_MARKETPLACE) {
                    dlcRawDir.mkdirs();
                    String safeName = sanitizeFilename(suggestedFileName, digest.substring(0, 16));
                    File dst = new File(dlcRawDir, safeName);
                    if (dst.exists() && dst.length() == stfsTemp.length()
                            && digest.equalsIgnoreCase(sha256File(dst))) {
                        return new StfsImportResult(false, reader.displayName + " (already installed)");
                    }
                    copyFile(stfsTemp, dst);
                    return new StfsImportResult(false, reader.displayName.isEmpty() ? safeName : reader.displayName);
                }
                throw new IOException(String.format(Locale.ROOT,
                        "unsupported STFS content type 0x%08X", reader.contentType));
            }
        } finally {
            stfsTemp.delete();
        }
    }

    static void importTitleUpdateZip(InputStream zipStream, File updateRootDir, File tempDir,
                                     File tuIncomplete, ProgressListener listener) throws IOException {
        if (listener != null) listener.onStatus("Scanning FM4 Title Update v4 ZIP…");
        tempDir.mkdirs();
        File stfsTemp = new File(tempDir, "tu4-zip-stfs-" + System.nanoTime() + ".tmp");
        File staging = new File(tempDir, "tu4-zip-extracted-" + System.nanoTime());
        staging.mkdirs();
        boolean foundStfs = false;
        int extractedCount = 0;

        try (ZipInputStream zis = new ZipInputStream(zipStream)) {
            ZipEntry entry;
            while ((entry = zis.getNextEntry()) != null) {
                if (entry.isDirectory()) continue;
                String rel = entry.getName().replace('\\', '/');
                if (rel.contains("..")) continue;
                String base = baseName(rel);
                if (base == null) continue;
                if (base.equalsIgnoreCase(TU4_PACKAGE_NAME)) {
                    String digest = copyAndHashStream(zis, stfsTemp, TU4_PACKAGE_SIZE, listener);
                    try (FileInputStream fis = new FileInputStream(stfsTemp);
                         FileChannel ch = fis.getChannel()) {
                        StfsReader reader = new StfsReader(ch);
                        extractVerifiedTu4(stfsTemp, digest, reader, updateRootDir, tuIncomplete, listener);
                    }
                    foundStfs = true;
                    break;
                }
                // Check if this entry matches one of the verified disc001/disc002 payload paths
                String mappedRel = mapTu4RelPath(rel);
                if (mappedRel != null) {
                    File out = safeChild(staging, mappedRel);
                    out.getParentFile().mkdirs();
                    String digest = copyAndHashStream(zis, out, 0, null);
                    ExpectedFile spec = TU4_EXPECTED_FILES.get(mappedRel.toLowerCase(Locale.ROOT));
                    if (spec != null && (out.length() != spec.size || !spec.sha256.equalsIgnoreCase(digest))) {
                        throw new IOException("TU v4 payload SHA-256 mismatch: " + mappedRel);
                    }
                    extractedCount++;
                }
            }
            if (foundStfs) return;
            if (extractedCount >= TU4_DISC1_REQUIRED_FILES.length) {
                installStagedUpdateTree(staging, updateRootDir, tuIncomplete);
                return;
            }
            throw new IOException("ZIP does not contain " + TU4_PACKAGE_NAME + " or verified TU v4 payload files");
        } finally {
            stfsTemp.delete();
            deleteRecursive(staging);
        }
    }

    private static String mapTu4RelPath(String rawPath) {
        String lower = rawPath.toLowerCase(Locale.ROOT);
        for (ExpectedFile spec : TU4_EXPECTED_FILES.values()) {
            String targetLower = spec.canonicalPath.toLowerCase(Locale.ROOT);
            if (lower.equals(targetLower) || lower.endsWith("/" + targetLower)) {
                return spec.canonicalPath;
            }
        }
        String base = baseName(rawPath);
        if (base == null) return null;
        for (String req : TU4_DISC1_REQUIRED_FILES) {
            if (base.equalsIgnoreCase(req)) return "disc001/" + req;
        }
        return null;
    }

    private static void extractVerifiedTu4(File stfsFile, String digest, StfsReader reader,
                                           File updateRootDir, File tuIncomplete,
                                           ProgressListener listener) throws IOException {
        if (stfsFile.length() != TU4_PACKAGE_SIZE || !TU4_PACKAGE_SHA256.equalsIgnoreCase(digest)) {
            throw new IOException("Title Update v4 SHA-256 mismatch (expected FM4 USA TU v4 "
                    + TU4_PACKAGE_NAME + ", " + TU4_PACKAGE_SIZE + " bytes)");
        }
        if (reader.mediaId != FM4_DISC1_MEDIA_ID) {
            throw new IOException(String.format(Locale.ROOT,
                    "TU MediaID 0x%08X != FM4 Retail 1.0 0x%08X", reader.mediaId, FM4_DISC1_MEDIA_ID));
        }
        if (listener != null) listener.onStatus("Unpacking verified FM4 Title Update v4…");

        List<StfsEntry> entries = reader.listAllFiles();
        File staging = new File(updateRootDir.getParentFile(), "update.staging-" + System.nanoTime());
        staging.mkdirs();
        try {
            long total = 0;
            for (StfsEntry e : entries) total += e.length;
            long done = 0;
            for (int i = 0; i < entries.size(); i++) {
                StfsEntry e = entries.get(i);
                File out = safeChild(staging, e.path);
                out.getParentFile().mkdirs();
                String hash = reader.extractFile(e, out);
                ExpectedFile spec = TU4_EXPECTED_FILES.get(e.path.toLowerCase(Locale.ROOT));
                if (spec != null && (out.length() != spec.size || !spec.sha256.equalsIgnoreCase(hash))) {
                    throw new IOException("TU v4 payload SHA-256 mismatch for " + e.path);
                }
                done += e.length;
                if (listener != null) listener.onProgress(done, total, i + 1, entries.size());
            }
            installStagedUpdateTree(staging, updateRootDir, tuIncomplete);
        } finally {
            deleteRecursive(staging);
        }
    }

    private static void installStagedUpdateTree(File staging, File updateRootDir, File tuIncomplete)
            throws IOException {
        for (String req : TU4_DISC1_REQUIRED_FILES) {
            if (!new File(staging, "disc001/" + req).isFile()) {
                throw new IOException("TU v4 missing disc001/" + req);
            }
        }
        tuIncomplete.getParentFile().mkdirs();
        new FileOutputStream(tuIncomplete).close();
        copyDirectory(staging, updateRootDir);
        tuIncomplete.delete();
    }

    // ---- STFS Reader (full L0/L1/L2 recursive directory tree) -----------

    private static final class StfsEntry {
        final String path;
        final int startBlock;
        final int validBlocks;
        final long length;
        final boolean contiguous;

        StfsEntry(String path, int startBlock, int validBlocks, long length, boolean contiguous) {
            this.path = path;
            this.startBlock = startBlock;
            this.validBlocks = validBlocks;
            this.length = length;
            this.contiguous = contiguous;
        }
    }

    private static final class StfsReader {
        private final FileChannel channel;
        final int contentType;
        final int mediaId;
        final int titleId;
        final String displayName;
        private final long baseOffset;
        private final int hashShift;
        private final int tableBlocks;
        private final int tableStart;
        private final int allocatedBlocks;

        StfsReader(FileChannel channel) throws IOException {
            this.channel = channel;
            if (channel.size() < 0x1711) {
                throw new IOException("file too small to be an STFS container");
            }
            int readLen = (int) Math.min(channel.size(), 0x9800L);
            byte[] hdr = new byte[readLen];
            readFully(channel, 0, hdr, 0, readLen);
            if (!isStfsMagic(hdr)) {
                throw new IOException("not an Xbox 360 STFS container");
            }
            long headerSize = u32BE(hdr, 0x340) & 0xFFFFFFFFL;
            this.contentType = u32BE(hdr, 0x344);
            this.mediaId = u32BE(hdr, 0x354);
            this.titleId = u32BE(hdr, 0x360);
            String rawName = new String(hdr, 0x411, Math.min(0x80, hdr.length - 0x411), StandardCharsets.UTF_16BE);
            int nul = rawName.indexOf('\0');
            this.displayName = nul >= 0 ? rawName.substring(0, nul) : rawName;
            this.baseOffset = (headerSize + 0xFFFL) & ~0xFFFL;

            int vd = 0x379;
            int flags = hdr[vd + 2] & 0xFF;
            this.hashShift = (flags & 1) != 0 ? 0 : 1;
            this.tableBlocks = u16LE(hdr, vd + 3);
            this.tableStart = (hdr[vd + 5] & 0xFF) | ((hdr[vd + 6] & 0xFF) << 8) | ((hdr[vd + 7] & 0xFF) << 16);
            this.allocatedBlocks = u32BE(hdr, vd + 0x1C);
        }

        private long backingBlockForData(long dataBlock) {
            long adj = ((dataBlock + STFS_PER_TABLE) / STFS_PER_TABLE) << hashShift;
            if (dataBlock >= STFS_PER_TABLE) {
                adj += ((dataBlock + STFS_PER_L1) / STFS_PER_L1) << hashShift;
                if (dataBlock >= STFS_PER_L1) {
                    adj += 1L << hashShift;
                }
            }
            return dataBlock + adj;
        }

        private long l0HashBlock(long dataBlock) {
            long l0Idx = dataBlock / STFS_PER_TABLE;
            long step = STFS_PER_TABLE + (1L << hashShift);
            long blk = l0Idx * step;
            long alloc = allocatedBlocks & 0xFFFFFFFFL;
            if (alloc > STFS_PER_TABLE) {
                blk += ((l0Idx / STFS_PER_TABLE) + 1) << hashShift;
                if (alloc > STFS_PER_L1) {
                    blk += 1L << hashShift;
                }
            }
            return blk;
        }

        private int nextBlock(int dataBlock) throws IOException {
            long l0Blk = l0HashBlock(dataBlock);
            long entOff = (dataBlock % STFS_PER_TABLE) * 24L + 21L;
            byte[] raw = new byte[3];
            long pos = baseOffset + l0Blk * STFS_BLOCK_SIZE + entOff;
            if (pos + 3 > channel.size()) return STFS_END_OF_CHAIN;
            readFully(channel, pos, raw, 0, 3);
            return ((raw[0] & 0xFF) << 16) | ((raw[1] & 0xFF) << 8) | (raw[2] & 0xFF);
        }

        private byte[] readChainBytes(int start, int count, boolean contiguous, int size) throws IOException {
            byte[] out = new byte[size];
            byte[] blkBuf = new byte[STFS_BLOCK_SIZE];
            int blk = start;
            int written = 0;
            Set<Integer> seen = new HashSet<>();
            for (int i = 0; i < count && written < size; i++) {
                if (blk == STFS_END_OF_CHAIN || !seen.add(blk)) break;
                int want = Math.min(STFS_BLOCK_SIZE, size - written);
                readFully(channel, baseOffset + backingBlockForData(blk) * STFS_BLOCK_SIZE, blkBuf, 0, want);
                System.arraycopy(blkBuf, 0, out, written, want);
                written += want;
                blk = contiguous ? (blk + 1) : nextBlock(blk);
            }
            return out;
        }

        List<StfsEntry> listAllFiles() throws IOException {
            byte[] raw = readChainBytes(tableStart, tableBlocks, false, tableBlocks * STFS_BLOCK_SIZE);
            List<String> names = new ArrayList<>();
            List<Boolean> dirs = new ArrayList<>();
            List<Boolean> contigs = new ArrayList<>();
            List<Integer> valids = new ArrayList<>();
            List<Integer> starts = new ArrayList<>();
            List<Short> parents = new ArrayList<>();
            List<Long> sizes = new ArrayList<>();

            for (int pos = 0; pos + 0x40 <= raw.length; pos += 0x40) {
                if (raw[pos] == 0) break;
                int flags = raw[pos + 0x28] & 0xFF;
                int nameLen = flags & 0x3F;
                names.add(new String(raw, pos, nameLen, StandardCharsets.ISO_8859_1));
                dirs.add((flags & 0x80) != 0);
                contigs.add((flags & 0x40) != 0);
                valids.add((raw[pos + 0x29] & 0xFF) | ((raw[pos + 0x2A] & 0xFF) << 8)
                        | ((raw[pos + 0x2B] & 0xFF) << 16));
                starts.add((raw[pos + 0x2F] & 0xFF) | ((raw[pos + 0x30] & 0xFF) << 8)
                        | ((raw[pos + 0x31] & 0xFF) << 16));
                parents.add((short) (((raw[pos + 0x32] & 0xFF) << 8) | (raw[pos + 0x33] & 0xFF)));
                sizes.add(u32BE(raw, pos + 0x34) & 0xFFFFFFFFL);
            }

            List<StfsEntry> files = new ArrayList<>();
            for (int i = 0; i < names.size(); i++) {
                if (dirs.get(i)) continue;
                List<String> parts = new ArrayList<>();
                parts.add(names.get(i));
                int p = parents.get(i);
                int guard = 0;
                while (p >= 0 && p < names.size() && guard++ < 64) {
                    parts.add(names.get(p));
                    p = parents.get(p);
                }
                Collections.reverse(parts);
                StringBuilder path = new StringBuilder();
                for (int k = 0; k < parts.size(); k++) {
                    if (k > 0) path.append('/');
                    path.append(parts.get(k));
                }
                files.add(new StfsEntry(path.toString(), starts.get(i), valids.get(i), sizes.get(i), contigs.get(i)));
            }
            return files;
        }

        String extractFile(StfsEntry entry, File outputFile) throws IOException {
            MessageDigest md = newSha256();
            byte[] buf = new byte[STFS_BLOCK_SIZE];
            long remaining = entry.length;
            int blk = entry.startBlock;
            Set<Integer> seen = new HashSet<>();
            try (OutputStream out = new FileOutputStream(outputFile)) {
                for (int i = 0; i < entry.validBlocks && remaining > 0; i++) {
                    if (blk == STFS_END_OF_CHAIN || !seen.add(blk)) break;
                    int want = (int) Math.min(STFS_BLOCK_SIZE, remaining);
                    readFully(channel, baseOffset + backingBlockForData(blk) * STFS_BLOCK_SIZE, buf, 0, want);
                    out.write(buf, 0, want);
                    md.update(buf, 0, want);
                    remaining -= want;
                    blk = entry.contiguous ? (blk + 1) : nextBlock(blk);
                }
            }
            if (remaining != 0) {
                outputFile.delete();
                throw new IOException("truncated STFS block chain for " + entry.path);
            }
            return toHex(md.digest());
        }
    }

    // ---- Low-level utilities --------------------------------------------

    private static String copyAndHashStream(InputStream in, File dest, long expectedTotal,
                                            ProgressListener listener) throws IOException {
        MessageDigest md = newSha256();
        byte[] buf = new byte[1 << 17];
        long written = 0;
        try (OutputStream out = new FileOutputStream(dest)) {
            for (int read; (read = in.read(buf)) > 0; ) {
                out.write(buf, 0, read);
                md.update(buf, 0, read);
                written += read;
                if (listener != null && expectedTotal > 0) {
                    listener.onProgress(written, expectedTotal, 1, 1);
                }
            }
        }
        return toHex(md.digest());
    }

    private static void copyFile(File src, File dst) throws IOException {
        dst.getParentFile().mkdirs();
        File part = new File(dst.getPath() + ".part");
        try (InputStream in = new FileInputStream(src); OutputStream out = new FileOutputStream(part)) {
            byte[] buf = new byte[1 << 17];
            for (int r; (r = in.read(buf)) > 0; ) out.write(buf, 0, r);
        }
        if (dst.exists() && !dst.delete()) {
            part.delete();
            throw new IOException("cannot replace " + dst.getName());
        }
        if (!part.renameTo(dst)) {
            part.delete();
            throw new IOException("cannot write " + dst.getName());
        }
    }

    private static void copyDirectory(File src, File dst) throws IOException {
        dst.mkdirs();
        File[] children = src.listFiles();
        if (children == null) return;
        for (File child : children) {
            File target = new File(dst, child.getName());
            if (child.isDirectory()) copyDirectory(child, target);
            else copyFile(child, target);
        }
    }

    private static String sanitizeFilename(String name, String fallback) {
        if (name == null || name.trim().isEmpty()) return fallback;
        String clean = new File(name).getName().replaceAll("[^A-Za-z0-9._-]", "_");
        return clean.isEmpty() || clean.startsWith(".") ? fallback : clean;
    }

    private static File safeChild(File parent, String relPath) throws IOException {
        String normalized = relPath.replace('\\', '/');
        for (String seg : normalized.split("/")) {
            if (seg.isEmpty() || seg.equals(".") || seg.equals("..")) {
                throw new IOException("unsafe archive path: " + relPath);
            }
        }
        File target = new File(parent, normalized);
        String pCanon = parent.getCanonicalPath();
        String tCanon = target.getCanonicalPath();
        if (!tCanon.startsWith(pCanon + File.separator)) {
            throw new IOException("archive path escapes target directory: " + relPath);
        }
        return target;
    }

    private static void validateSegment(String name) throws IOException {
        if (name.isEmpty() || name.equals(".") || name.equals("..")
                || name.contains("/") || name.contains("\\")) {
            throw new IOException("invalid XDVDFS entry name: " + name);
        }
    }

    private static String baseName(String path) {
        if (path == null) return null;
        String n = path.replace('\\', '/');
        int slash = n.lastIndexOf('/');
        String b = slash >= 0 ? n.substring(slash + 1) : n;
        return b.isEmpty() ? null : b;
    }

    private static void deleteRecursive(File f) {
        if (f == null || !f.exists()) return;
        File[] children = f.listFiles();
        if (children != null) {
            for (File c : children) deleteRecursive(c);
        }
        f.delete();
    }

    private static void readFully(FileChannel channel, long pos, byte[] dst, int off, int len)
            throws IOException {
        ByteBuffer bb = ByteBuffer.wrap(dst, off, len);
        long cur = pos;
        while (bb.hasRemaining()) {
            int r = channel.read(bb, cur);
            if (r <= 0) throw new EOFException("unexpected end of file at offset " + cur);
            cur += r;
        }
    }

    private static boolean startsWith(byte[] data, byte[] prefix) {
        if (data.length < prefix.length) return false;
        for (int i = 0; i < prefix.length; i++) {
            if (data[i] != prefix[i]) return false;
        }
        return true;
    }

    private static int u16LE(byte[] b, int off) {
        return (b[off] & 0xFF) | ((b[off + 1] & 0xFF) << 8);
    }

    private static long u32LE(byte[] b, int off) {
        return (b[off] & 0xFFL)
                | ((b[off + 1] & 0xFFL) << 8)
                | ((b[off + 2] & 0xFFL) << 16)
                | ((b[off + 3] & 0xFFL) << 24);
    }

    private static int u32BE(byte[] b, int off) {
        return ((b[off] & 0xFF) << 24)
                | ((b[off + 1] & 0xFF) << 16)
                | ((b[off + 2] & 0xFF) << 8)
                | (b[off + 3] & 0xFF);
    }

    private static MessageDigest newSha256() throws IOException {
        try {
            return MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new IOException("SHA-256 unavailable", e);
        }
    }

    private static String sha256Bytes(byte[] data) throws IOException {
        return toHex(newSha256().digest(data));
    }

    private static String sha256File(File file) throws IOException {
        MessageDigest md = newSha256();
        byte[] buf = new byte[1 << 17];
        try (InputStream in = new FileInputStream(file)) {
            for (int r; (r = in.read(buf)) > 0; ) md.update(buf, 0, r);
        }
        return toHex(md.digest());
    }

    private static String toHex(byte[] bytes) {
        StringBuilder sb = new StringBuilder(bytes.length * 2);
        for (byte b : bytes) sb.append(String.format(Locale.ROOT, "%02X", b & 0xFF));
        return sb.toString();
    }

    private static String formatSize(long bytes) {
        if (bytes >= 1L << 30) return String.format(Locale.ROOT, "%.1f GB", bytes / (double) (1L << 30));
        if (bytes >= 1L << 20) return String.format(Locale.ROOT, "%.0f MB", bytes / (double) (1L << 20));
        return String.format(Locale.ROOT, "%.0f KB", Math.max(1, bytes / 1024.0));
    }
}
