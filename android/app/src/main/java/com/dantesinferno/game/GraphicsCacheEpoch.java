package com.dantesinferno.game;

import java.io.File;
import java.io.IOException;
import java.nio.file.FileVisitResult;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.SimpleFileVisitor;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.ArrayList;
import java.util.List;

/** Isolate only generated GPU caches before SDL or the Vulkan driver starts.
 * No game directory, save root, custom driver or user-provided path is accepted.
 */
final class GraphicsCacheEpoch {
    private GraphicsCacheEpoch() {}

    // Include both legacy sources: otherwise the native startup code can
    // migrate an incompatible cache back into a newly empty directory.
    private static final String[] FILES = {
        "shader_cache", "shader_cache_tu2", "dante_native_cache",
        "dante_native_cache_tu2", "mesa_shader_cache"
    };
    private static final String[] CACHE = {"rex_shader_cache", "mesa_shader_cache"};
    private static final String RETIRED = ".di-retired-gpu-";
    static final int ALL = (1 << (FILES.length + CACHE.length)) - 1;

    static final class Result {
        int ready, moved;
        final List<Path> retired = new ArrayList<>();
    }

    // The portable draw list is separate from driver binaries. Recover only a
    // known format after a clean start, in the same edition, without copying it.
    private static void keepDrawList(Path old, Path active) {
        try {
            Path dir = old.resolve("dante");
            Path list = dir.resolve("pipelines.bin");
            if (!Files.isDirectory(dir, LinkOption.NOFOLLOW_LINKS)
                    || !Files.notExists(dir.resolve("startup.lock"), LinkOption.NOFOLLOW_LINKS)
                    || !Files.isRegularFile(list, LinkOption.NOFOLLOW_LINKS)
                    || Files.size(list) <= 16 || Files.size(list) > 64L * 1024 * 1024) return;
            byte[] header = {'D','A','N','T','E','P','S','O',1,0,0,0,0,0,0,0};
            try (java.io.InputStream input = Files.newInputStream(list)) {
                for (byte b : header) if (input.read() != b) return;
            }
            Files.createDirectory(active);
            Path fresh = Files.createDirectory(active.resolve("dante"));
            Files.move(list, fresh.resolve("pipelines.bin"));
        } catch (IOException | SecurityException ignored) {
            // Cold start remains available even if the previous list is unusable.
        }
    }

    static Result prepare(File files, File cache, int ready) {
        Result result = new Result();
        result.ready = ready & ALL;
        if (result.ready == ALL) return result;
        for (int i = 0; i < FILES.length + CACHE.length; i++) {
            int bit = 1 << i;
            if ((result.ready & bit) != 0) continue;
            File root = i < FILES.length ? files : cache;
            String name = i < FILES.length ? FILES[i] : CACHE[i - FILES.length];
            try {
                if (root == null || !root.isDirectory() || Files.isSymbolicLink(root.toPath())) continue;
                Path active = root.toPath().resolve(name);
                if (!Files.notExists(active, LinkOption.NOFOLLOW_LINKS)) {
                    if (!Files.isDirectory(active, LinkOption.NOFOLLOW_LINKS)) continue;
                    // A same-parent rename never copies shader data on the UI thread.
                    Path old = active.resolveSibling(RETIRED + i + "-" + System.nanoTime());
                    if (Files.exists(old, LinkOption.NOFOLLOW_LINKS)
                            || !active.toFile().renameTo(old.toFile())) continue;
                    if ("dante_native_cache".equals(name) || "dante_native_cache_tu2".equals(name)) {
                        keepDrawList(old, active);
                    }
                    result.retired.add(old);
                    result.moved++;
                }
                result.ready |= bit;
            } catch (SecurityException ignored) {
                // Retry only the failed directory on the next process launch.
            }
        }
        return result;
    }

    // Only detached cache trees. Never follow links or delete the active path.
    static void dispose(Result result) {
        for (Path tree : result.retired) {
            if (!tree.getFileName().toString().startsWith(RETIRED)) continue;
            try {
                Files.walkFileTree(tree, new SimpleFileVisitor<Path>() {
                    @Override public FileVisitResult visitFile(Path file, BasicFileAttributes attrs)
                            throws IOException {
                        Files.deleteIfExists(file);
                        return FileVisitResult.CONTINUE;
                    }
                    @Override public FileVisitResult postVisitDirectory(Path dir, IOException failure)
                            throws IOException {
                        if (failure != null) throw failure;
                        Files.deleteIfExists(dir);
                        return FileVisitResult.CONTINUE;
                    }
                });
            } catch (IOException | SecurityException ignored) {
                // A cleanup failure must never block the renderer.
            }
        }
    }
}
