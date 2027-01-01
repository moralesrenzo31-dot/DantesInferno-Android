package com.dantesinferno.game;

import java.io.File;
import java.util.Locale;

/**
 * Pure-Java boot, driver selection, and game-folder validation policy.
 * Select a Vulkan entry library, never an arbitrary dependency in the zip.
 */
final class BootPolicy {
    static final String[] REQUIRED_GAME_FILES = new String[] {
            "default.xex", "bigfile0.viv", "bigfile1.viv"
    };

    private BootPolicy() {}

    static boolean adreno6(String raw) {
        if (raw == null) return false;
        String name = raw.toLowerCase(Locale.ROOT);
        return name.contains("ad06") || name.contains("a6xx") || name.contains("adreno6");
    }

    static boolean adreno7(String raw) {
        if (raw == null) return false;
        String name = raw.toLowerCase(Locale.ROOT);
        return name.contains("ad07") || name.contains("a7xx") || name.contains("adreno7");
    }

    static boolean panfrost(String raw) {
        if (raw == null) return false;
        String name = raw.toLowerCase(Locale.ROOT);
        return name.contains("panfrost") || name.contains("panvk");
    }

    static boolean radv(String raw) {
        String n = raw == null ? "" : raw.toLowerCase(Locale.ROOT);
        return n.contains("radv") || n.contains("radeon") || n.contains("xclipse");
    }

    enum Gpu { ADRENO, MALI, XCLIPSE, UNKNOWN, OTHER }

    static Gpu gpuFamily(String gpu, String soc, boolean mediatek) {
        String id = gpu.toLowerCase(Locale.ROOT);
        if (id.contains("adreno") || id.contains("turnip") || id.contains("freedreno")) return Gpu.ADRENO;
        if (id.contains("xclipse") || id.contains("radv") || id.contains("radeon")) return Gpu.XCLIPSE;
        if (id.contains("mali") || id.contains("immortalis") || panfrost(id)) return Gpu.MALI;
        if (id.contains("powervr") || id.contains("maleoon")) return Gpu.OTHER;
        String chip = soc.toLowerCase(Locale.ROOT).replace(" ", "");
        if (chip.contains("exynos2200") || chip.contains("exynos2400")
                || chip.contains("exynos1480") || chip.contains("exynos1580")) return Gpu.XCLIPSE;
        return mediatek ? Gpu.MALI : Gpu.UNKNOWN;
    }

    private static boolean suitable(String name, boolean a6, Gpu family) {
        if (name == null || name.contains("/") || name.contains("\\") || !name.endsWith(".so")) return false;
        String lower = name.toLowerCase(Locale.ROOT);
        // Only Android Vulkan entry libraries. Linux/Wayland ICDs can't be used by the HAL loader.
        if (lower.contains("glibc") || lower.contains("wayland") || lower.contains("linux")) return false;
        if (family == Gpu.OTHER) return false;
        boolean mesaEntry = lower.startsWith("vulkan.") || lower.startsWith("libvulkan_");
        if (family == Gpu.MALI) return mesaEntry && panfrost(lower) && !radv(lower);
        if (family == Gpu.XCLIPSE) return mesaEntry && radv(lower) && !panfrost(lower);
        return !radv(lower) && !panfrost(lower) && !(a6 && adreno7(lower));
    }

    static String select(File[] files, String preferred, boolean a6, Gpu family) {
        String result = null;
        int best = -1;
        if (files == null) return null;
        for (File file : files) {
            String name = file.getName();
            if (!suitable(name, a6, family) || !file.isFile() || file.length() == 0) continue;
            String lower = name.toLowerCase(Locale.ROOT);
            int score;
            if (name.equals(preferred)) score = 5;
            else if (panfrost(lower) || radv(lower)) score = 4;
            else if (a6 ? adreno6(lower) : adreno7(lower)) score = 4;
            else if (lower.contains("freedreno") || lower.contains("turnip")
                    || lower.contains("purple") || panfrost(lower)) score = 3;
            else if (lower.startsWith("vulkan.") || lower.startsWith("libvulkan")) score = 2;
            else continue;
            if (score > best || (score == best && name.compareTo(result) < 0)) {
                result = name;
                best = score;
            }
        }
        return result;
    }

    // Never transfer a previous crash from one engine or renderer to another.
    static boolean retryXenos(String previous, String engine, boolean custom, boolean nativeMode) {
        return !custom && !nativeMode && engine != null && engine.equals(previous);
    }

    static boolean allowAdrenoTurbo(boolean useCustomDriver, String driverName, boolean mediatek) {
        return useCustomDriver && !mediatek && !panfrost(driverName) && !radv(driverName);
    }

    static boolean isArm64Library(File file) {
        try (java.io.DataInputStream in = new java.io.DataInputStream(new java.io.FileInputStream(file))) {
            byte[] h = new byte[64];
            in.readFully(h);
            return h[0] == 0x7f && h[1] == 'E' && h[2] == 'L' && h[3] == 'F'
                    && h[4] == 2 && h[5] == 1 && h[16] == 3 && h[17] == 0
                    && (h[18] & 255) == 183 && h[19] == 0;
        } catch (java.io.IOException e) {
            return false;
        }
    }

    // Preserve the indices of every existing preset, including Ver+ (2).
    static final int FULL_4_3 = 3;

    static boolean supportsFull43(int width, int height) {
        if (width <= 0 || height <= 0) return false;
        // Allow small differences from 4:3 caused by panel rounding and insets.
        double ratio = (double) Math.max(width, height) / Math.min(width, height);
        return ratio >= 1.30 && ratio <= 1.37;
    }

    static boolean fillsScreen(int mode) {
        return mode == 0 || mode == FULL_4_3;
    }

    static double displayAspect(int mode, int width, int height, boolean nativeRenderer) {
        if (width <= 0 || height <= 0) return 0;
        double ratio = (double) Math.max(width, height) / Math.min(width, height);
        if (mode == FULL_4_3) return supportsFull43(width, height) ? ratio : 0;
        if (mode == 2) return nativeRenderer && ratio < 1.77 ? ratio : 0;
        return mode == 0 ? (ratio > 1.79 ? ratio : 2.15) : 0;
    }

    static File findFileCaseInsensitive(File dir, String expectedName) {
        if (dir == null || expectedName == null || !dir.isDirectory()) return null;
        File exact = new File(dir, expectedName);
        if (exact.isFile() && exact.canRead() && exact.length() >= 16L) return exact;
        File[] entries = dir.listFiles();
        if (entries != null) {
            for (File f : entries) {
                if (f.isFile() && f.canRead()
                        && expectedName.equalsIgnoreCase(f.getName())
                        && f.length() >= 16L) {
                    return f;
                }
            }
        }
        return null;
    }

    /**
     * Returns the first missing or unreadable required game file
     * (default.xex, bigfile0.viv, bigfile1.viv), or null if all are present.
     */
    static String findMissingGameFile(File dir) {
        if (dir == null || !dir.isDirectory()) return REQUIRED_GAME_FILES[0];
        for (String required : REQUIRED_GAME_FILES) {
            if (findFileCaseInsensitive(dir, required) == null) {
                return required;
            }
        }
        return null;
    }
}
