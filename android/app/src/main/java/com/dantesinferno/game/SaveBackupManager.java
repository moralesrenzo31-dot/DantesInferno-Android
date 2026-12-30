package com.dantesinferno.game;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

/**
 * Lists, exports (.zip), inspects, and atomically imports (.zip) Xbox 360 saved games
 * for Dante's Inferno (Title ID 454108CF, content type 00000001).
 *
 * Strictly isolated to save-game subtrees (00000001 & Headers/00000001): never touches
 * DLC (00000002), default.xex, default.xexp, or shader caches.
 *
 * Restoration is strictly two-phase: the entire ZIP is staged and validated in a private
 * temporary directory before any existing file is touched, and any apply error rolls back
 * every modified target to its original byte-identical copy.
 */
public final class SaveBackupManager {

    private static final int MAX_ZIP_ENTRIES = 256;
    private static final long MAX_IMPORT_BYTES = 64L * 1024L * 1024L;
    private static final Pattern VALID_SAVE_PATH = Pattern.compile(
            "^[0-9A-Fa-f]{16}/454108[Cc][Ff]/(00000001|Headers/00000001)/[A-Za-z0-9._/ -]+$"
    );

    public static final class SaveSlot {
        public final String displayName;
        public final String relativePath;
        public final long sizeBytes;
        public final long lastModifiedMs;
        public final File file;

        public SaveSlot(String displayName, String relativePath, long sizeBytes,
                        long lastModifiedMs, File file) {
            this.displayName = displayName;
            this.relativePath = relativePath;
            this.sizeBytes = sizeBytes;
            this.lastModifiedMs = lastModifiedMs;
            this.file = file;
        }
    }

    public static final class ImportPreview {
        public final int validSaveFiles;
        public final int conflictCount;
        public final List<String> conflictingRelativePaths;

        public ImportPreview(int validSaveFiles, List<String> conflictingRelativePaths) {
            this.validSaveFiles = validSaveFiles;
            this.conflictingRelativePaths = Collections.unmodifiableList(conflictingRelativePaths);
            this.conflictCount = conflictingRelativePaths.size();
        }
    }

    private static final class StagedEntry {
        final String relativePath;
        final File stagedFile;
        final long modifiedTime;

        StagedEntry(String relativePath, File stagedFile, long modifiedTime) {
            this.relativePath = relativePath;
            this.stagedFile = stagedFile;
            this.modifiedTime = modifiedTime;
        }
    }

    private SaveBackupManager() {}

    /**
     * Lists user-visible save files under user_data/<xuid>/454108CF/00000001/**, newest first.
     */
    public static List<SaveSlot> listSaves(File userDataDir) {
        List<SaveSlot> slots = new ArrayList<>();
        if (userDataDir == null || !userDataDir.isDirectory()) return slots;
        collectFiles(userDataDir, "", slots, false);
        Collections.sort(slots, (a, b) -> Long.compare(b.lastModifiedMs, a.lastModifiedMs));
        return slots;
    }

    /**
     * Exports all Dante's Inferno save files (and matching Headers/00000001 metadata) to a ZIP stream.
     * Returns the number of files written.
     */
    public static int exportAllSavesToZip(File userDataDir, OutputStream out) throws IOException {
        if (userDataDir == null || !userDataDir.isDirectory() || out == null) return 0;
        List<SaveSlot> allFiles = new ArrayList<>();
        collectFiles(userDataDir, "", allFiles, true);
        if (allFiles.isEmpty()) return 0;

        int written = 0;
        byte[] buf = new byte[32768];
        try (ZipOutputStream zos = new ZipOutputStream(out)) {
            for (SaveSlot slot : allFiles) {
                ZipEntry ze = new ZipEntry(slot.relativePath);
                ze.setTime(slot.lastModifiedMs);
                zos.putNextEntry(ze);
                try (FileInputStream fis = new FileInputStream(slot.file)) {
                    int n;
                    while ((n = fis.read(buf)) != -1) {
                        zos.write(buf, 0, n);
                    }
                }
                zos.closeEntry();
                written++;
            }
            zos.finish();
        }
        return written;
    }

    /**
     * Validates a save backup ZIP without modifying any files on disk and reports how many
     * valid save files it contains and which existing files would be overwritten.
     */
    public static ImportPreview inspectBackup(File userDataDir, InputStream in) throws IOException {
        if (in == null) return new ImportPreview(0, Collections.emptyList());
        String canonicalRoot = (userDataDir != null)
                ? (userDataDir.getCanonicalPath() + File.separator)
                : null;
        int entriesSeen = 0;
        long totalBytes = 0L;
        byte[] buf = new byte[32768];
        Map<String, Boolean> validPaths = new LinkedHashMap<>();

        try (ZipInputStream zis = new ZipInputStream(in)) {
            ZipEntry entry;
            while ((entry = zis.getNextEntry()) != null) {
                if (++entriesSeen > MAX_ZIP_ENTRIES) {
                    throw new IOException("Too many entries in save backup ZIP");
                }
                if (entry.isDirectory()) {
                    zis.closeEntry();
                    continue;
                }
                String normalized = normalizeEntryPath(entry.getName());
                if (normalized == null) {
                    zis.closeEntry();
                    continue;
                }
                if (canonicalRoot != null) {
                    File target = new File(userDataDir, normalized);
                    if (!target.getCanonicalPath().startsWith(canonicalRoot)) {
                        throw new IOException("Blocked unsafe path in save ZIP: " + entry.getName());
                    }
                }
                int n;
                while ((n = zis.read(buf)) != -1) {
                    totalBytes += n;
                    if (totalBytes > MAX_IMPORT_BYTES) {
                        throw new IOException("Save backup exceeds 64 MB safety limit");
                    }
                }
                validPaths.put(normalized, Boolean.TRUE);
                zis.closeEntry();
            }
        }

        List<String> conflicts = new ArrayList<>();
        if (userDataDir != null) {
            for (String rel : validPaths.keySet()) {
                File existing = new File(userDataDir, rel);
                if (existing.isFile()) {
                    conflicts.add(rel);
                }
            }
        }
        return new ImportPreview(validPaths.size(), conflicts);
    }

    /**
     * Atomically imports Dante's Inferno save files from a ZIP archive into userDataDir.
     *
     * Phase 1 stages and validates EVERY entry (entry count, 64 MB cap, safe canonical path,
     * ZIP integrity/EOF) inside a private temp folder before touching any existing file.
     * Phase 2 backs up every overwritten target before moving staged files into place, and
     * rolls back completely if any filesystem error occurs.
     *
     * Returns the number of save files restored.
     */
    public static int importSavesFromZip(File userDataDir, InputStream in) throws IOException {
        if (userDataDir == null || in == null) return 0;
        if (!userDataDir.exists() && !userDataDir.mkdirs()) {
            throw new IOException("Cannot create user_data directory");
        }
        String canonicalRoot = userDataDir.getCanonicalPath() + File.separator;
        File stageRoot = Files.createTempDirectory(userDataDir.toPath(), ".save-stage-").toFile();
        File backupRoot = Files.createTempDirectory(userDataDir.toPath(), ".save-bak-").toFile();

        Map<String, StagedEntry> stagedEntries = new LinkedHashMap<>();
        int entriesSeen = 0;
        long totalBytes = 0L;
        byte[] buf = new byte[32768];

        try {
            // PHASE 1: Validate and extract entire archive into private staging directory.
            String canonicalStage = stageRoot.getCanonicalPath() + File.separator;
            try (ZipInputStream zis = new ZipInputStream(in)) {
                ZipEntry entry;
                while ((entry = zis.getNextEntry()) != null) {
                    if (++entriesSeen > MAX_ZIP_ENTRIES) {
                        throw new IOException("Too many entries in save backup ZIP");
                    }
                    if (entry.isDirectory()) {
                        zis.closeEntry();
                        continue;
                    }
                    String normalized = normalizeEntryPath(entry.getName());
                    if (normalized == null) {
                        zis.closeEntry();
                        continue;
                    }

                    File finalTarget = new File(userDataDir, normalized);
                    if (!finalTarget.getCanonicalPath().startsWith(canonicalRoot)) {
                        throw new IOException("Blocked unsafe path in save ZIP: " + entry.getName());
                    }

                    File stagedTarget = new File(stageRoot, normalized);
                    if (!stagedTarget.getCanonicalPath().startsWith(canonicalStage)) {
                        throw new IOException("Blocked unsafe staged path in save ZIP: " + entry.getName());
                    }
                    File stageParent = stagedTarget.getParentFile();
                    if (stageParent != null && !stageParent.exists() && !stageParent.mkdirs()) {
                        throw new IOException("Cannot create staging directory");
                    }

                    try (FileOutputStream fos = new FileOutputStream(stagedTarget)) {
                        int n;
                        while ((n = zis.read(buf)) != -1) {
                            totalBytes += n;
                            if (totalBytes > MAX_IMPORT_BYTES) {
                                throw new IOException("Save backup exceeds 64 MB safety limit");
                            }
                            fos.write(buf, 0, n);
                        }
                        fos.getFD().sync();
                    }
                    stagedEntries.put(normalized, new StagedEntry(normalized, stagedTarget, entry.getTime()));
                    zis.closeEntry();
                }
            }

            if (stagedEntries.isEmpty()) {
                return 0;
            }

            // PHASE 2: Apply validated entries with full backup + rollback guarantee.
            Map<File, File> movedOriginals = new LinkedHashMap<>();
            List<File> newlyCreatedTargets = new ArrayList<>();
            int imported = 0;
            try {
                for (StagedEntry item : stagedEntries.values()) {
                    File target = new File(userDataDir, item.relativePath);
                    File parent = target.getParentFile();
                    if (parent != null && !parent.exists() && !parent.mkdirs()) {
                        throw new IOException("Cannot create save directory: " + parent.getAbsolutePath());
                    }

                    if (target.exists()) {
                        File backupCopy = new File(backupRoot, item.relativePath);
                        File bakParent = backupCopy.getParentFile();
                        if (bakParent != null && !bakParent.exists() && !bakParent.mkdirs()) {
                            throw new IOException("Cannot create rollback backup directory");
                        }
                        Files.move(target.toPath(), backupCopy.toPath(), StandardCopyOption.REPLACE_EXISTING);
                        movedOriginals.put(target, backupCopy);
                    } else {
                        newlyCreatedTargets.add(target);
                    }

                    Files.move(item.stagedFile.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING);
                    if (item.modifiedTime > 0) {
                        //noinspection ResultOfMethodCallIgnored
                        target.setLastModified(item.modifiedTime);
                    }
                    imported++;
                }
                return imported;
            } catch (IOException | RuntimeException applyErr) {
                // Rollback newly created targets and restore every backed-up original file.
                for (File created : newlyCreatedTargets) {
                    try { Files.deleteIfExists(created.toPath()); } catch (IOException ignored) {}
                }
                for (Map.Entry<File, File> bak : movedOriginals.entrySet()) {
                    try {
                        Files.move(bak.getValue().toPath(), bak.getKey().toPath(), StandardCopyOption.REPLACE_EXISTING);
                    } catch (IOException ignored) {}
                }
                throw applyErr;
            }
        } finally {
            deleteRecursively(stageRoot);
            deleteRecursively(backupRoot);
        }
    }

    static String normalizeEntryPath(String rawName) {
        if (rawName == null || rawName.isEmpty()) return null;
        String norm = rawName.replace('\\', '/');
        while (norm.startsWith("/")) norm = norm.substring(1);
        if (norm.toLowerCase(Locale.ROOT).startsWith("user_data/")) {
            norm = norm.substring("user_data/".length());
        }
        if (norm.contains("..") || norm.contains("//") || norm.endsWith("/")) return null;
        if (!VALID_SAVE_PATH.matcher(norm).matches()) return null;
        return norm;
    }

    private static void collectFiles(File dir, String relPrefix, List<SaveSlot> out, boolean includeHeaders) {
        File[] children = dir.listFiles();
        if (children == null) return;
        for (File child : children) {
            String name = child.getName();
            if (name.startsWith(".save-stage-") || name.startsWith(".save-bak-")) continue;
            String rel = relPrefix.isEmpty() ? name : (relPrefix + "/" + name);
            if (child.isDirectory()) {
                collectFiles(child, rel, out, includeHeaders);
            } else if (child.isFile()) {
                if (name.endsWith(".part") || name.endsWith(".tmp")) continue;
                if (!VALID_SAVE_PATH.matcher(rel).matches()) continue;
                boolean isHeader = rel.contains("/Headers/00000001/");
                if (isHeader && !includeHeaders) continue;
                String display = formatSlotDisplayName(rel);
                out.add(new SaveSlot(display, rel, child.length(), child.lastModified(), child));
            }
        }
    }

    private static void deleteRecursively(File root) {
        if (root == null || !root.exists()) return;
        File[] children = root.listFiles();
        if (children != null) {
            for (File c : children) {
                deleteRecursively(c);
            }
        }
        try {
            Path p = root.toPath();
            Files.deleteIfExists(p);
        } catch (IOException ignored) {}
    }

    private static String formatSlotDisplayName(String rel) {
        int idx = rel.indexOf("/00000001/");
        if (idx >= 0) {
            String tail = rel.substring(idx + "/00000001/".length());
            if (!tail.isEmpty()) return tail;
        }
        int slash = rel.lastIndexOf('/');
        return slash >= 0 ? rel.substring(slash + 1) : rel;
    }
}
