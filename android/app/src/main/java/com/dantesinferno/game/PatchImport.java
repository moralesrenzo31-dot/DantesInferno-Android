package com.dantesinferno.game;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Imports Title Update 2 (default.xexp) from:
 *   1. A raw extracted default.xexp (XEX2 delta patch)
 *   2. A raw Xbox 360 STFS Title Update container (LIVE/PIRS/CON, contentType 0x000B0000, titleId 0x454108CF)
 *   3. A .zip archive containing either default.xexp or an STFS Title Update container
 *
 * Always validates exact SHA-1 compatibility with default.xex via XexInspector.matchesForImport
 * before atomically publishing default.xexp. Never touches default.xex, DLC, or saves.
 */
final class PatchImport {
    enum Result { INSTALLED, EXISTS, MISMATCH }

    private static final int LIMIT = 64 * 1024 * 1024;
    private static final int MAX_ZIP_ENTRIES = 256;
    private static final int STFS_BLOCK_SIZE = 0x1000;
    private static final int STFS_BLOCKS_L0 = 170;
    private static final int STFS_BLOCKS_L1 = STFS_BLOCKS_L0 * STFS_BLOCKS_L0; // 28900
    private static final int STFS_END_OF_CHAIN = 0xFFFFFF;
    private static final int STFS_MIN_HEADER = 0x971A;
    private static final int CONTENT_TYPE_TITLE_UPDATE = 0x000B0000;

    static synchronized Result install(File dir, InputStream input) throws IOException {
        if (input == null || dir == null || GameConfigManager.findMissingGameFile(dir) != null) {
            return Result.MISMATCH;
        }
        File dest = new File(dir, "default.xexp");
        if (dest.exists() || XexInspector.findDefaultXexpInDir(dir) != null) {
            return Result.EXISTS;
        }

        File rawTmp = File.createTempFile("tu2-raw-", ".part", dir);
        File extractedTmp = null;
        try {
            long rawSize = copyWithLimit(input, rawTmp, LIMIT);
            if (rawSize < 24) return Result.MISMATCH;

            byte[] magic = readMagic4(rawTmp);
            File candidate;

            if (isXex2Magic(magic)) {
                candidate = rawTmp;
            } else if (isStfsMagic(magic)) {
                extractedTmp = File.createTempFile("tu2-xexp-", ".part", dir);
                if (!extractXexpFromStfs(rawTmp, extractedTmp)) {
                    return Result.MISMATCH;
                }
                candidate = extractedTmp;
            } else if (isZipMagic(magic)) {
                extractedTmp = File.createTempFile("tu2-zip-", ".part", dir);
                if (!extractXexpFromZip(dir, rawTmp, extractedTmp)) {
                    return Result.MISMATCH;
                }
                candidate = extractedTmp;
            } else {
                return Result.MISMATCH;
            }

            try {
                if (!XexInspector.matchesForImport(dir, candidate)) {
                    return Result.MISMATCH;
                }
            } catch (IOException | IllegalArgumentException | IndexOutOfBoundsException malformed) {
                return Result.MISMATCH;
            }

            if (XexInspector.findDefaultXexpInDir(dir) != null) {
                return Result.EXISTS;
            }
            // Same-directory atomic move without REPLACE_EXISTING. Never publish a partial copy.
            Files.move(candidate.toPath(), dest.toPath());
            return Result.INSTALLED;
        } catch (java.nio.file.FileAlreadyExistsException existing) {
            return Result.EXISTS;
        } finally {
            Files.deleteIfExists(rawTmp.toPath());
            if (extractedTmp != null) {
                Files.deleteIfExists(extractedTmp.toPath());
            }
        }
    }

    /**
     * Non-destructively disables an installed default.xexp patch (renaming it to
     * default.xexp.disabled) so Base 1.0 boots immediately while keeping saves,
     * DLCs, and default.xex untouched.
     */
    static synchronized boolean disableInstalledPatch(File dir) {
        if (dir == null || !dir.isDirectory()) return false;
        File xexp = XexInspector.findDefaultXexpInDir(dir);
        if (xexp == null || !xexp.isFile()) return false;
        File disabled = new File(dir, "default.xexp.disabled");
        if (disabled.exists()) {
            disabled = new File(dir, "default.xexp.disabled." + System.currentTimeMillis());
        }
        return xexp.renameTo(disabled);
    }

    private static long copyWithLimit(InputStream input, File dest, int limit) throws IOException {
        try (FileOutputStream out = new FileOutputStream(dest)) {
            byte[] buf = new byte[65536];
            int size = 0;
            int n;
            while ((n = input.read(buf)) != -1) {
                if (n == 0 || n > limit - size) return -1;
                out.write(buf, 0, n);
                size += n;
            }
            out.getFD().sync();
            return size;
        }
    }

    private static byte[] readMagic4(File f) throws IOException {
        byte[] magic = new byte[4];
        try (FileInputStream fis = new FileInputStream(f)) {
            int got = 0;
            while (got < 4) {
                int r = fis.read(magic, got, 4 - got);
                if (r <= 0) break;
                got += r;
            }
        }
        return magic;
    }

    private static boolean isXex2Magic(byte[] m) {
        return m.length >= 4 && m[0] == 'X' && m[1] == 'E' && m[2] == 'X' && m[3] == '2';
    }

    private static boolean isStfsMagic(byte[] m) {
        if (m.length < 4) return false;
        return (m[0] == 'L' && m[1] == 'I' && m[2] == 'V' && m[3] == 'E')
                || (m[0] == 'P' && m[1] == 'I' && m[2] == 'R' && m[3] == 'S')
                || (m[0] == 'C' && m[1] == 'O' && m[2] == 'N' && m[3] == ' ');
    }

    private static boolean isZipMagic(byte[] m) {
        return m.length >= 4 && m[0] == 'P' && m[1] == 'K' && m[2] == 0x03 && m[3] == 0x04;
    }

    private static boolean extractXexpFromZip(File dir, File zipFile, File outXexp) throws IOException {
        long totalRead = 0;
        int entries = 0;
        File stfsTmp = null;
        try (ZipInputStream zis = new ZipInputStream(new FileInputStream(zipFile))) {
            ZipEntry entry;
            while ((entry = zis.getNextEntry()) != null) {
                if (++entries > MAX_ZIP_ENTRIES) return false;
                if (entry.isDirectory()) {
                    zis.closeEntry();
                    continue;
                }
                String name = entry.getName();
                if (name == null || name.contains("..")) {
                    zis.closeEntry();
                    continue;
                }
                String baseName = name;
                int slash = Math.max(name.lastIndexOf('/'), name.lastIndexOf('\\'));
                if (slash >= 0) baseName = name.substring(slash + 1);
                if (baseName.isEmpty()) {
                    zis.closeEntry();
                    continue;
                }

                // Bound individual entry read so zip bombs are rejected cleanly.
                long remainingBudget = LIMIT - totalRead;
                if (remainingBudget <= 0) return false;

                if ("default.xexp".equalsIgnoreCase(baseName)) {
                    long sz = copyWithLimit(zis, outXexp, (int) remainingBudget);
                    zis.closeEntry();
                    if (sz >= 24 && isXex2Magic(readMagic4(outXexp))) {
                        if (safeMatches(dir, outXexp)) return true;
                    }
                    totalRead += Math.max(0, sz);
                    continue;
                }

                // Check for an Xbox 360 STFS Title Update container inside the ZIP
                // (e.g. tu00000002_00000000 or 454108CF/000B0000/...).
                if (stfsTmp == null) {
                    stfsTmp = File.createTempFile("tu2-zip-stfs-", ".part", dir);
                }
                long sz = copyWithLimit(zis, stfsTmp, (int) remainingBudget);
                zis.closeEntry();
                if (sz < 0) return false;
                totalRead += sz;
                if (sz >= STFS_MIN_HEADER && isStfsMagic(readMagic4(stfsTmp))) {
                    if (extractXexpFromStfs(stfsTmp, outXexp) && safeMatches(dir, outXexp)) {
                        return true;
                    }
                } else if (sz >= 24 && isXex2Magic(readMagic4(stfsTmp))) {
                    // Fallback: renamed .xexp inside zip
                    if (safeMatches(dir, stfsTmp)) {
                        copyFile(stfsTmp, outXexp);
                        return true;
                    }
                }
            }
            return false;
        } finally {
            if (stfsTmp != null) {
                Files.deleteIfExists(stfsTmp.toPath());
            }
        }
    }

    private static boolean safeMatches(File dir, File candidate) {
        try {
            return XexInspector.matchesForImport(dir, candidate);
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static void copyFile(File src, File dst) throws IOException {
        try (FileInputStream in = new FileInputStream(src);
             FileOutputStream out = new FileOutputStream(dst)) {
            byte[] buf = new byte[65536];
            int n;
            while ((n = in.read(buf)) != -1) {
                out.write(buf, 0, n);
            }
            out.getFD().sync();
        }
    }

    /**
     * Parses a single-file Xbox 360 STFS Title Update container (LIVE/PIRS/CON,
     * contentType == 0x000B0000, titleId == 0x454108CF) and extracts default.xexp.
     * Block and hash-table math matches thirdparty/rexglue-sdk-src stfs_container_device.cpp.
     */
    static boolean extractXexpFromStfs(File stfsFile, File outXexp) throws IOException {
        long fileLen = stfsFile.length();
        if (fileLen < STFS_MIN_HEADER || fileLen > LIMIT) return false;

        try (RandomAccessFile raf = new RandomAccessFile(stfsFile, "r")) {
            byte[] hdr = new byte[0x3B0];
            raf.readFully(hdr);
            if (!isStfsMagic(hdr)) return false;

            int headerSize = readBe32(hdr, 0x340);
            int contentType = readBe32(hdr, 0x344);
            int titleId = readBe32(hdr, 0x360);
            int volumeType = readBe32(hdr, 0x3A9);

            if (contentType != CONTENT_TYPE_TITLE_UPDATE) return false;
            if (titleId != XexInspector.DANTE_TITLE_ID) return false;
            if (volumeType != 0) return false; // STFS only (not SVOD)
            if (headerSize < STFS_MIN_HEADER || headerSize > fileLen) return false;

            int descLen = hdr[0x379] & 0xFF;
            if (descLen != 0x24) return false;
            int volFlags = hdr[0x37B] & 0xFF;
            boolean readOnlyFormat = (volFlags & 0x01) != 0;
            boolean rootActiveIndex = (volFlags & 0x02) != 0;
            int fileTableBlockCount = readLe16(hdr, 0x37C);
            int fileTableStartBlock = readLe24(hdr, 0x37E);
            int totalBlockCount = readBe32(hdr, 0x395);

            if (fileTableBlockCount <= 0 || fileTableBlockCount > 64) return false;
            if (totalBlockCount <= 0 || totalBlockCount > 0x100000) return false;

            StfsReader reader = new StfsReader(
                    raf, fileLen, headerSize, readOnlyFormat, rootActiveIndex, totalBlockCount);

            int tableBlock = fileTableStartBlock;
            byte[] dirBlock = new byte[STFS_BLOCK_SIZE];
            for (int b = 0; b < fileTableBlockCount && tableBlock != STFS_END_OF_CHAIN; b++) {
                long dirOffset = reader.blockToOffset(tableBlock);
                if (dirOffset < 0 || dirOffset + STFS_BLOCK_SIZE > fileLen) return false;
                raf.seek(dirOffset);
                raf.readFully(dirBlock);

                for (int e = 0; e < 0x40; e++) {
                    int off = e * 0x40;
                    if (dirBlock[off] == 0) break;
                    int entryFlags = dirBlock[off + 0x28] & 0xFF;
                    int nameLen = entryFlags & 0x3F;
                    boolean contiguous = (entryFlags & 0x40) != 0;
                    boolean isDir = (entryFlags & 0x80) != 0;
                    if (isDir || nameLen <= 0 || nameLen > 40) continue;

                    String entryName = new String(dirBlock, off, nameLen, StandardCharsets.ISO_8859_1);
                    if (!"default.xexp".equalsIgnoreCase(entryName)) continue;

                    int startBlock = readLe24(dirBlock, off + 0x2F);
                    int length = readBe32(dirBlock, off + 0x34);
                    if (length < 24 || length > LIMIT) return false;

                    return reader.extractFile(startBlock, length, contiguous, outXexp);
                }

                int nextTableBlock = reader.getNextBlock(tableBlock);
                if (nextTableBlock < 0 || nextTableBlock == tableBlock) break;
                tableBlock = nextTableBlock;
            }
            return false;
        }
    }

    private static final class StfsReader {
        private final RandomAccessFile raf;
        private final long fileLen;
        private final long dataBaseOffset;
        private final boolean readOnlyFormat;
        private final boolean rootActiveIndex;
        private final int totalBlockCount;
        private final int blocksPerHashTable;
        private final int blockStep0;
        private final int blockStep1;
        private final Map<Long, byte[]> hashCache = new HashMap<>();

        StfsReader(RandomAccessFile raf, long fileLen, int headerSize,
                   boolean readOnlyFormat, boolean rootActiveIndex, int totalBlockCount) {
            this.raf = raf;
            this.fileLen = fileLen;
            this.dataBaseOffset = ((long) headerSize + (STFS_BLOCK_SIZE - 1L)) & ~(STFS_BLOCK_SIZE - 1L);
            this.readOnlyFormat = readOnlyFormat;
            this.rootActiveIndex = rootActiveIndex;
            this.totalBlockCount = totalBlockCount;
            this.blocksPerHashTable = readOnlyFormat ? 1 : 2;
            this.blockStep0 = STFS_BLOCKS_L0 + blocksPerHashTable;
            this.blockStep1 = STFS_BLOCKS_L1 + ((STFS_BLOCKS_L0 + 1) * blocksPerHashTable);
        }

        long blockToOffset(int blockIndex) {
            if (blockIndex < 0) return -1L;
            long base = STFS_BLOCKS_L0;
            long block = blockIndex;
            for (int i = 0; i < 3; i++) {
                block += ((blockIndex + base) / base) * blocksPerHashTable;
                if (blockIndex < base) break;
                base *= STFS_BLOCKS_L0;
            }
            return dataBaseOffset + (block << 12);
        }

        private long blockToHashBlockNumber(int blockIndex, int level) {
            if (level == 0) {
                if (blockIndex < STFS_BLOCKS_L0) return 0;
                long block = ((long) (blockIndex / STFS_BLOCKS_L0)) * blockStep0;
                block += ((long) (blockIndex / STFS_BLOCKS_L1) + 1L) * blocksPerHashTable;
                if (blockIndex < STFS_BLOCKS_L1) return block;
                return block + blocksPerHashTable;
            }
            if (level == 1) {
                if (blockIndex < STFS_BLOCKS_L1) return blockStep0;
                long block = ((long) (blockIndex / STFS_BLOCKS_L1)) * blockStep1;
                return block + blocksPerHashTable;
            }
            return blockStep1;
        }

        private long blockToHashBlockOffset(int blockIndex, int level) {
            return dataBaseOffset + (blockToHashBlockNumber(blockIndex, level) << 12);
        }

        private byte[] readHashTable(long offset) throws IOException {
            byte[] cached = hashCache.get(offset);
            if (cached != null) return cached;
            if (offset < 0 || offset + STFS_BLOCK_SIZE > fileLen) return null;
            byte[] table = new byte[STFS_BLOCK_SIZE];
            raf.seek(offset);
            raf.readFully(table);
            hashCache.put(offset, table);
            return table;
        }

        int getNextBlock(int blockIndex) throws IOException {
            if (blockIndex < 0 || blockIndex >= totalBlockCount) return -1;
            int secondaryOffset = rootActiveIndex ? STFS_BLOCK_SIZE : 0;
            long lv0Offset = blockToHashBlockOffset(blockIndex, 0);
            if (readOnlyFormat) {
                secondaryOffset = 0;
            } else if (totalBlockCount > STFS_BLOCKS_L0) {
                long lv1Offset = blockToHashBlockOffset(blockIndex, 1);
                if (totalBlockCount > STFS_BLOCKS_L1) {
                    long lv2Offset = blockToHashBlockOffset(blockIndex, 2);
                    byte[] lv2 = readHashTable(lv2Offset + secondaryOffset);
                    if (lv2 == null) return -1;
                    int rec2 = (blockIndex / STFS_BLOCKS_L1) % STFS_BLOCKS_L0;
                    int info2 = readBe32(lv2, rec2 * 0x18 + 0x14);
                    secondaryOffset = (info2 & 0x40000000) != 0 ? STFS_BLOCK_SIZE : 0;
                }
                byte[] lv1 = readHashTable(lv1Offset + secondaryOffset);
                if (lv1 == null) return -1;
                int rec1 = (blockIndex / STFS_BLOCKS_L0) % STFS_BLOCKS_L0;
                int info1 = readBe32(lv1, rec1 * 0x18 + 0x14);
                secondaryOffset = (info1 & 0x40000000) != 0 ? STFS_BLOCK_SIZE : 0;
            }
            byte[] lv0 = readHashTable(lv0Offset + secondaryOffset);
            if (lv0 == null) return -1;
            int rec0 = blockIndex % STFS_BLOCKS_L0;
            int info0 = readBe32(lv0, rec0 * 0x18 + 0x14);
            return info0 & 0xFFFFFF;
        }

        boolean extractFile(int startBlock, int length, boolean contiguous, File outFile)
                throws IOException {
            int remaining = length;
            int block = startBlock;
            int maxBlocks = (length + STFS_BLOCK_SIZE - 1) / STFS_BLOCK_SIZE;
            byte[] buf = new byte[STFS_BLOCK_SIZE];
            try (FileOutputStream out = new FileOutputStream(outFile)) {
                for (int i = 0; i < maxBlocks && remaining > 0; i++) {
                    if (block < 0 || block == STFS_END_OF_CHAIN || block >= totalBlockCount) {
                        return false;
                    }
                    long offset = blockToOffset(block);
                    if (offset < 0 || offset + STFS_BLOCK_SIZE > fileLen) {
                        return false;
                    }
                    int chunk = Math.min(STFS_BLOCK_SIZE, remaining);
                    raf.seek(offset);
                    raf.readFully(buf, 0, chunk);
                    out.write(buf, 0, chunk);
                    remaining -= chunk;
                    if (remaining > 0) {
                        if (contiguous) {
                            block = block + 1;
                        } else {
                            int next = getNextBlock(block);
                            if (next < 0 || next == block) return false;
                            block = next;
                        }
                    }
                }
                out.getFD().sync();
            }
            return remaining == 0;
        }
    }

    private static int readBe32(byte[] b, int off) {
        return ((b[off] & 0xFF) << 24)
                | ((b[off + 1] & 0xFF) << 16)
                | ((b[off + 2] & 0xFF) << 8)
                | (b[off + 3] & 0xFF);
    }

    private static int readLe16(byte[] b, int off) {
        return (b[off] & 0xFF) | ((b[off + 1] & 0xFF) << 8);
    }

    private static int readLe24(byte[] b, int off) {
        return (b[off] & 0xFF) | ((b[off + 1] & 0xFF) << 8) | ((b[off + 2] & 0xFF) << 16);
    }
}
