package com.dantesinferno.game;

import android.content.Context;
import android.content.SharedPreferences;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import android.util.AtomicFile;
import java.io.IOException;

public class GameConfigManager {

    private static final String TAG = "GameConfigManager";

    public static final String PREF_NAME = "dantes_settings";

    // Driver preferences
    public static final String PREF_USE_TURNIP = "use_turnip";
    public static final String PREF_DRIVER_NAME = "driver_name";
    public static final String PREF_TURBO = "turbo_mode";
    public static final String PREF_DISABLE_DEBUG = "disable_debug";
    public static final String PREF_A6XX_COMPAT = "a6xx_compat_mode";
    public static final String PREF_CUSTOM_GAME_PATH = "custom_game_path";

    public static final String DEFAULT_DRIVER_NAME = "vulkan.adreno.so";
    public static final String EXTRA_ISO_PATH = "EXTRA_ISO_PATH";

    public static final String PREF_TURNIP_IN_FLIGHT = "turnip_in_flight";
    public static final String PREF_DRIVER_MIGRATED_V2 = "driver_preference_migrated_v2";
    public static final String PREF_THERMAL_MIGRATED_V1 = "thermal_migrated_v1";
    public static final String PREF_PERF_MIGRATED_V2 = "perf_migrated_v2";
    public static final String PREF_PERF_MIGRATED_V3 = "perf_migrated_v3";
    public static final String PREF_PERF_MIGRATED_V4 = "perf_migrated_v4";
    public static final String PREF_PERF_MIGRATED_V5 = "perf_migrated_v5";
    public static final String PREF_PERF_MIGRATED_V6 = "perf_migrated_v6";
    public static final String PREF_PERF_MIGRATED_V7 = "perf_migrated_v7";
    public static final String PREF_PERF_MIGRATED_V8 = "perf_migrated_v8";
    public static final String PREF_PERF_MIGRATED_V9 = "perf_migrated_v9";
    public static final String PREF_PERF_MIGRATED_V10 = "perf_migrated_v10";
    public static final String PREF_LAST_BOOT_ERROR = "last_boot_error";

    // Graphics & Engine preferences
    public static final String PREF_RES_SCALE_IDX = "resolution_scale_idx";
    public static final String PREF_PRESENT_EFFECT_IDX = "present_effect_idx";
    public static final String PREF_ANISOTROPIC_IDX = "anisotropic_idx";
    public static final String PREF_VULKAN_PRESENT_MODE_IDX = "vulkan_present_mode_idx";
    public static final String PREF_ASYNC_SHADERS = "async_shaders_enabled";
    public static final String PREF_PIPELINE_THREADS_IDX = "pipeline_threads_idx";
    public static final String PREF_NATIVE_RENDERER = "native_renderer_enabled";
    public static final String PREF_LOW_END_EFFECTS = "low_end_effects_enabled";

    // Virtual Controller preferences
    public static final String PREF_SHOW_VIRTUAL_CONTROLLER = "show_virtual_controller";
    public static final String PREF_AUTO_HIDE_HUD = "auto_hide_hud";
    public static final String PREF_CONTROLLER_OPACITY = "controller_opacity";
    public static final String PREF_SHOW_FPS = "show_fps_hud";
    public static final String PREF_FPS_OPACITY = "fps_hud_opacity";
    public static final String PREF_TOUCH_CAMERA_SWIPE = "touch_camera_swipe";
    public static final String PREF_CAMERA_SENSITIVITY = "camera_sensitivity_pct";

    // Performance Profile, FPS Target, Game Language & Aspect Ratio preferences
    public static final String PREF_PERF_PROFILE_IDX = "perf_profile_idx";
    public static final String PREF_FPS_LIMIT_IDX = "fps_limit_idx";
    public static final String PREF_GAME_LANGUAGE_IDX = "game_language_idx";
    public static final String PREF_ASPECT_RATIO_IDX = "aspect_ratio_idx";
    private static final String PREF_FILL_4_3 = "full_frame_4_3";

    public static final String HUD_PREF_PREFIX = "hud_layout_";

    public static File getStorageDir(Context context) {
        File ext = context.getExternalFilesDir(null);
        return (ext != null) ? ext : context.getFilesDir();
    }

    public static File findDefaultXexInDir(File dir) {
        if (dir == null || !dir.exists() || !dir.isDirectory()) return null;
        File exact = new File(dir, "default.xex");
        if (exact.isFile() && exact.length() > 0) return exact;
        File[] entries = dir.listFiles();
        if (entries != null) {
            for (File f : entries) {
                if (f.isFile() && "default.xex".equalsIgnoreCase(f.getName()) && f.length() > 0) {
                    return f;
                }
            }
        }
        return null;
    }

    public static String findMissingGameFile(File dir) {
        return BootPolicy.findMissingGameFile(dir);
    }

    public static File getGameDir(Context context) {
        SharedPreferences prefs = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE);
        String custom = prefs.getString(PREF_CUSTOM_GAME_PATH, null);
        File customDir = (custom != null && !custom.isEmpty()) ? new File(custom) : null;
        if (customDir != null && findMissingGameFile(customDir) == null) return customDir;

        File[] candidates = new File[] {
            new File("/sdcard/DantesInferno/game"),
            new File("/sdcard/DantesInferno"),
            new File("/sdcard/Dantes Inferno"),
            new File("/storage/emulated/0/DantesInferno/game"),
            new File("/storage/emulated/0/DantesInferno"),
            new File("/storage/emulated/0/Dantes Inferno"),
            new File(getStorageDir(context), "game")
        };

        for (File dir : candidates) {
            if (findMissingGameFile(dir) == null) {
                return dir;
            }
        }

        if (customDir != null && findDefaultXexInDir(customDir) != null) return customDir;

        for (File dir : candidates) {
            if (findDefaultXexInDir(dir) != null) {
                return dir;
            }
        }

        return new File(getStorageDir(context), "game");
    }

    public static File getCacheDir(Context context) {
        return new File(getStorageDir(context), "cache");
    }

    public static File getDlcDir(Context context) {
        return DlcManager.getDlcRoot(getStorageDir(context));
    }

    public static File getUserDataDir(Context context) {
        File gameDir = getGameDir(context);
        if (gameDir != null) {
            File base = "game".equals(gameDir.getName()) ? gameDir.getParentFile() : gameDir;
            if (base != null) {
                File primary = new File(base, "user_data");
                if (primary.isDirectory()) return primary;
            }
        }
        return new File(getStorageDir(context), "user_data");
    }

    public static long getCacheSizeBytes(Context context) {
        long size = calculateDirectorySize(getCacheDir(context));
        File internalMesaCache = new File(context.getCacheDir(), "mesa_shader_cache");
        if (internalMesaCache.exists()) {
            size += calculateDirectorySize(internalMesaCache);
        }
        File internalRexCache = new File(context.getCacheDir(), "rex_shader_cache");
        if (internalRexCache.exists()) {
            size += calculateDirectorySize(internalRexCache);
        }
        File persistentShaderCache = new File(context.getFilesDir(), "shader_cache");
        if (persistentShaderCache.exists()) {
            size += calculateDirectorySize(persistentShaderCache);
        }
        File persistentMesaCache = new File(context.getFilesDir(), "mesa_shader_cache");
        if (persistentMesaCache.exists()) {
            size += calculateDirectorySize(persistentMesaCache);
        }
        File nativeRendererCache = new File(context.getFilesDir(), "dante_native_cache");
        if (nativeRendererCache.exists()) {
            size += calculateDirectorySize(nativeRendererCache);
        }
        File persistentShaderCacheTu2 = new File(context.getFilesDir(), "shader_cache_tu2");
        if (persistentShaderCacheTu2.exists()) {
            size += calculateDirectorySize(persistentShaderCacheTu2);
        }
        File nativeRendererCacheTu2 = new File(context.getFilesDir(), "dante_native_cache_tu2");
        if (nativeRendererCacheTu2.exists()) {
            size += calculateDirectorySize(nativeRendererCacheTu2);
        }
        return size;
    }

    private static long calculateDirectorySize(File dir) {
        if (dir == null || !dir.exists()) return 0;
        long size = 0;
        File[] files = dir.listFiles();
        if (files != null) {
            for (File file : files) {
                if (file.isDirectory()) {
                    size += calculateDirectorySize(file);
                } else {
                    size += file.length();
                }
            }
        }
        return size;
    }

    public static boolean clearCache(Context context) {
        boolean ok = true;
        File cacheDir = getCacheDir(context);
        if (cacheDir.exists()) {
            ok &= deleteDirectoryContents(cacheDir);
        }
        File internalMesaCache = new File(context.getCacheDir(), "mesa_shader_cache");
        if (internalMesaCache.exists()) {
            ok &= deleteDirectoryContents(internalMesaCache);
        }
        File internalRexCache = new File(context.getCacheDir(), "rex_shader_cache");
        if (internalRexCache.exists()) {
            ok &= deleteDirectoryContents(internalRexCache);
        }
        File persistentShaderCache = new File(context.getFilesDir(), "shader_cache");
        if (persistentShaderCache.exists()) {
            ok &= deleteDirectoryContents(persistentShaderCache);
        }
        File persistentMesaCache = new File(context.getFilesDir(), "mesa_shader_cache");
        if (persistentMesaCache.exists()) {
            ok &= deleteDirectoryContents(persistentMesaCache);
        }
        File nativeRendererCache = new File(context.getFilesDir(), "dante_native_cache");
        if (nativeRendererCache.exists()) {
            ok &= deleteDirectoryContents(nativeRendererCache);
        }
        File persistentShaderCacheTu2 = new File(context.getFilesDir(), "shader_cache_tu2");
        if (persistentShaderCacheTu2.exists()) {
            ok &= deleteDirectoryContents(persistentShaderCacheTu2);
        }
        File nativeRendererCacheTu2 = new File(context.getFilesDir(), "dante_native_cache_tu2");
        if (nativeRendererCacheTu2.exists()) {
            ok &= deleteDirectoryContents(nativeRendererCacheTu2);
        }
        return ok;
    }

    private static boolean deleteDirectoryContents(File dir) {
        if (dir == null || !dir.exists()) return true;
        boolean success = true;
        File[] files = dir.listFiles();
        if (files != null) {
            for (File file : files) {
                if (file.isDirectory()) {
                    success &= deleteDirectoryContents(file);
                    file.delete();
                } else {
                    success &= file.delete();
                }
            }
        }
        return success;
    }

    public static File getDefaultXexFile(Context context) {
        File dir = getGameDir(context);
        File found = findDefaultXexInDir(dir);
        return (found != null) ? found : new File(dir, "default.xex");
    }

    public static boolean isGameInstalled(Context context) {
        return findMissingGameFile(getGameDir(context)) == null;
    }

    public static synchronized File getCustomDriverDir(Context context) {
        File dir = new File(context.getFilesDir(), "custom_driver");
        if (!dir.exists()) {
            // Recover if the process stopped between the two installation renames.
            File previous = new File(context.getFilesDir(), "custom_driver_previous");
            if (previous.isDirectory()) previous.renameTo(dir);
            else dir.mkdirs();
        }
        return dir;
    }

    // Driver accessors
    public static boolean isTurnipEnabled(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getBoolean(PREF_USE_TURNIP, false);
    }

    public static void setTurnipEnabled(Context context, boolean enabled) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit()
               .putBoolean(PREF_USE_TURNIP, enabled)
               .apply();
    }

    public static void ensureDriverPreferencesMigrated(Context context) {
        SharedPreferences prefs = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE);
        if (!prefs.contains(RendererSession.MODE)) {
            boolean existing = prefs.contains(PREF_NATIVE_RENDERER) || prefs.contains(PREF_DRIVER_MIGRATED_V2);
            int mode = RendererPolicy.migrate(existing, prefs.getBoolean(PREF_NATIVE_RENDERER, false));
            prefs.edit().putInt(RendererSession.MODE, mode).apply();
        }
        boolean refreshConfig = !prefs.getBoolean("content_config_v30", false);
        if (!prefs.getBoolean(PREF_DRIVER_MIGRATED_V2, false)) {
            if (!prefs.contains(PREF_USE_TURNIP)) {
                prefs.edit().putBoolean(PREF_USE_TURNIP, false).apply();
            }
            prefs.edit().putBoolean(PREF_DRIVER_MIGRATED_V2, true).apply();
        }
        if (!prefs.getBoolean(PREF_THERMAL_MIGRATED_V1, false)) {
            prefs.edit()
                 .putBoolean(PREF_TURBO, false)
                 .putBoolean(PREF_THERMAL_MIGRATED_V1, true)
                 .apply();
        }
        if (!prefs.getBoolean(PREF_PERF_MIGRATED_V2, false)) {
            boolean useTurnip = prefs.getBoolean(PREF_USE_TURNIP, false);
            int currentProfile = prefs.getInt(PREF_PERF_PROFILE_IDX, 0);
            // Migrate existing installs off heavy FXAA (4.6M-pixel compute pass on QHD+ screens)
            // and enable KGSL anti-downclock boost when Turnip is active (unless Cool mode is chosen).
            prefs.edit()
                 .putInt(PREF_PRESENT_EFFECT_IDX, 0)
                 .putBoolean(PREF_TURBO, BootPolicy.allowAdrenoTurbo(useTurnip && currentProfile != 3, getDriverName(context), isMediaTek()))
                 .putBoolean(PREF_PERF_MIGRATED_V2, true)
                 .apply();
            refreshConfig = true;
        }
        if (!prefs.getBoolean(PREF_PERF_MIGRATED_V3, false)) {
            // Pass 6 thermal & frame-pacing migration:
            // 0x anisotropic, 1 background shader compiler thread, and Turbo off to eliminate
            // thermal throttling and 60->5 FPS drops on mobile SoCs.
            prefs.edit()
                 .putInt(PREF_ANISOTROPIC_IDX, 0)       // 0 = 0x (Bilinear)
                 .putInt(PREF_PIPELINE_THREADS_IDX, 3)  // 3 = 1 background thread
                 .putInt(PREF_PRESENT_EFFECT_IDX, 0)    // 0 = None (hardware bilinear)
                 .putBoolean(PREF_TURBO, false)
                 .putBoolean(PREF_PERF_MIGRATED_V3, true)
                 .apply();
            refreshConfig = true;
        }
        if (!prefs.getBoolean(PREF_PERF_MIGRATED_V4, false)) {
            // Pass 7 Vulkan/pipeline migration: switch to 2 background pipeline creation threads
            // to eliminate vulkan_async_skip_incomplete_frames frame-drop bursts without starving
            // gameplay/audio, and regenerate TOML with updated GPU cvars.
            prefs.edit()
                 .putInt(PREF_PIPELINE_THREADS_IDX, 1)  // 1 = 2 background threads
                 .putBoolean(PREF_PERF_MIGRATED_V4, true)
                 .apply();
            refreshConfig = true;
        }
        if (!prefs.getBoolean(PREF_PERF_MIGRATED_V5, false)) {
            prefs.edit()
                 .putInt(PREF_ANISOTROPIC_IDX, 0)       // 0 = 0x (Bilinear)
                 .putInt(PREF_PIPELINE_THREADS_IDX, 1)  // 1 = 2 threads
                 .putBoolean(PREF_ASYNC_SHADERS, false)
                 .putInt(PREF_PRESENT_EFFECT_IDX, 0)    // 0 = None (hardware bilinear)
                 .putBoolean(PREF_TURBO, false)
                 .putBoolean(PREF_PERF_MIGRATED_V5, true)
                 .apply();
            refreshConfig = true;
        }
        if (!prefs.getBoolean(PREF_PERF_MIGRATED_V6, false)) {
            // Pass 10 curated 2-profile migration (Mid-High Balanced 720p & Flagship Quality 1080p):
            // - Collapse legacy 4-profile index (old 2 = Quality -> new 1; old 0/1/3 -> new 0).
            // - Enable async_shader_compilation (with vulkan_async_skip_incomplete_frames=false)
            //   so new unseen areas never freeze for 450-1042ms AND never skip frames.
            // - Keep 0x anisotropic (eliminates +4-5ms Adreno 730 stall), Auto 60 FPS (zero
            //   45 FPS vs 60 Hz VBlank cliff), and disable aggressive 38C battery_guard downgrade.
            int oldProfile = prefs.getInt(PREF_PERF_PROFILE_IDX, 0);
            int newProfile = (oldProfile == 2) ? 1 : 0;
            prefs.edit()
                 .putInt(PREF_PERF_PROFILE_IDX, newProfile)
                 .putInt(PREF_RES_SCALE_IDX, newProfile == 1 ? 1 : 0)
                 .putInt(PREF_FPS_LIMIT_IDX, GamePerformance.FPS_MODE_AUTO)
                 .putInt(PREF_ANISOTROPIC_IDX, 0)
                 .putInt(PREF_PRESENT_EFFECT_IDX, 0)
                 .putBoolean(PREF_ASYNC_SHADERS, true)
                 .putInt(PREF_PIPELINE_THREADS_IDX, 1)
                 .putBoolean(PREF_TURBO, false)
                 .putBoolean("battery_guard", false)
                 .putBoolean(PREF_PERF_MIGRATED_V6, true)
                 .apply();
            refreshConfig = true;
        }
        if (!prefs.getBoolean(PREF_PERF_MIGRATED_V7, false)) {
            // Pass 11 deep GPU/SharedMemory + etched-sigil HUD layout migration:
            // regenerate dantes_inferno.toml with clear_memory_page_state=false and
            // vulkan_submit_on_primary_buffer_end=false, and reset stale sticker-HUD offsets.
            resetAllHudTransforms(context);
            prefs.edit().putBoolean(PREF_PERF_MIGRATED_V7, true).apply();
            refreshConfig = true;
        }
        if (!prefs.getBoolean(PREF_PERF_MIGRATED_V8, false)) {
            // Pass 12 Turnip/Fullscreen/Frametime migration (v1.0.25):
            // - Enable true edge-to-edge Fullscreen (aspect_ratio_idx = 0) and 100% safe area
            //   to eliminate the 4-sided black border on 20:9 displays.
            // - Enable AdrenoTools KGSL GPU Turbo automatically when Turnip is active so Adreno
            //   is not downclocked to ~80-99.9% gpubusy in menus/cutscenes/gameplay.
            // - Default output edge to native 720p (matches Xbox 360 720p internal framebuffer,
            //   eliminating 2.25x wasteful 1080p swapchain bandwidth) and disable dynamic rendering.
            boolean useTurnip = prefs.getBoolean(PREF_USE_TURNIP, false);
            prefs.edit()
                 .putInt(PREF_ASPECT_RATIO_IDX, 0)
                 .putInt(PREF_RES_SCALE_IDX, 0)
                 .putBoolean(PREF_TURBO, BootPolicy.allowAdrenoTurbo(useTurnip, getDriverName(context), isMediaTek()))
                 .putBoolean(PREF_PERF_MIGRATED_V8, true)
                 .apply();
            refreshConfig = true;
        }
        if (!prefs.getBoolean(PREF_PERF_MIGRATED_V9, false)) {
            // Pass 13 (v1.0.29): regenerate dantes_inferno.toml with gpu_allow_invalid_fetch_constants=true
            // and ensure KGSL GPU Turbo stays active for Turnip users (e.g. POCO F5 / Adreno 725).
            boolean useTurnip = prefs.getBoolean(PREF_USE_TURNIP, false);
            prefs.edit()
                 .putBoolean(PREF_TURBO, BootPolicy.allowAdrenoTurbo(useTurnip, getDriverName(context), isMediaTek()))
                 .putBoolean(PREF_PERF_MIGRATED_V9, true)
                 .apply();
            refreshConfig = true;
        }
        if (!prefs.getBoolean(PREF_PERF_MIGRATED_V10, false)) {
            // Pass 14 (v1.0.29): regenerate dantes_inferno.toml with vulkan_require_geometry_shader=false
            // and vulkan_require_fill_mode_non_solid=false (fixes Mali-G57 / Helio G99 crash on Play).
            prefs.edit().putBoolean(PREF_PERF_MIGRATED_V10, true).apply();
            refreshConfig = true;
        }
        // Only the final snapshot is consumed. Keep the migration pending
        // if the destination is unavailable until storage access is granted.
        if (refreshConfig) saveTomlConfig(context);
    }

    public static boolean checkAndRecoverTurnipCrash(Context context) {
        SharedPreferences prefs = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE);
        boolean inFlight = prefs.getBoolean(PREF_TURNIP_IN_FLIGHT, false);
        if (inFlight) {
            prefs.edit()
                 .putBoolean(PREF_TURNIP_IN_FLIGHT, false)
                 .putBoolean(PREF_USE_TURNIP, false)
                 .apply();
            Log.w(TAG, "Turnip launch in flight flag was set. Reset to system driver.");
            return true;
        }
        return false;
    }

    public static void markTurnipLaunchInProgress(Context context, boolean inProgress) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit()
               .putBoolean(PREF_TURNIP_IN_FLIGHT, inProgress)
               .apply();
    }

    public static boolean isDisableDebug(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getBoolean(PREF_DISABLE_DEBUG, true);
    }

    public static void setDisableDebug(Context context, boolean disabled) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit()
               .putBoolean(PREF_DISABLE_DEBUG, disabled)
               .apply();
    }

    public static boolean isTurboEnabled(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getBoolean(PREF_TURBO, false);
    }

    public static void setTurboEnabled(Context context, boolean enabled) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit()
               .putBoolean(PREF_TURBO, enabled)
               .apply();
    }

    static boolean isMediaTek() {
        String hardware = String.valueOf(android.os.Build.HARDWARE).toLowerCase(java.util.Locale.ROOT);
        String board = String.valueOf(android.os.Build.BOARD).toLowerCase(java.util.Locale.ROOT);
        String soc = android.os.Build.VERSION.SDK_INT >= 31
                ? String.valueOf(android.os.Build.SOC_MODEL).toLowerCase(java.util.Locale.ROOT) : "";
        return hardware.startsWith("mt6") || board.startsWith("mt6") || soc.startsWith("mt6")
                || soc.contains("dimensity") || soc.contains("mediatek");
    }

    public static boolean isAdreno6xxHardware() {
        String hardware = android.os.Build.HARDWARE != null ? android.os.Build.HARDWARE.toLowerCase() : "";
        String board = android.os.Build.BOARD != null ? android.os.Build.BOARD.toLowerCase() : "";
        String device = android.os.Build.DEVICE != null ? android.os.Build.DEVICE.toLowerCase() : "";
        String model = android.os.Build.MODEL != null ? android.os.Build.MODEL.toLowerCase() : "";

        // POCO X3 Pro (SD 860 / SM8150-AC, Adreno 640)
        if (model.startsWith("m2102j20s") || device.equals("vayu") || device.equals("bhima")) return true;
        // Qualcomm Snapdragon 865/865+/870 (kona), SD855 (msmnile), SD888 (lahaina), SD778G (yupik), SD765G (lito)
        if (hardware.contains("kona") || board.contains("kona") || device.contains("nio") ||
            hardware.contains("lahaina") || board.contains("lahaina") ||
            hardware.contains("msmnile") || board.contains("msmnile") ||
            hardware.contains("yupik") || board.contains("yupik") ||
            hardware.contains("lito") || board.contains("lito") ||
            model.contains("g(100)") || model.contains("g100")) {
            return true;
        }

        if (android.os.Build.VERSION.SDK_INT >= 31) {
            String soc = android.os.Build.SOC_MODEL != null ? android.os.Build.SOC_MODEL.toUpperCase() : "";
            // Use explicit SM* prefixes so MediaTek Dimensity 8350 does not falsely match Qualcomm SM8350.
            if (soc.contains("SM8250") || soc.contains("SM8150") || soc.contains("SM8350") ||
                    soc.contains("SM7450") || model.startsWith("sm-m556")
                    || soc.contains("SM7325") || soc.contains("SM7250")) {
                return true;
            }
        }
        return false;
    }

    public static boolean isA6xxCompatEnabled(Context context) {
        SharedPreferences prefs = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE);
        // Default to false: modern Turnip drivers (T30+, Kimchi R18) have full GMEM tiling support on Adreno 650.
        // Forcing sysmem breaks FBO framebuffer resolves and causes a black screen.
        return prefs.getBoolean(PREF_A6XX_COMPAT, false);
    }

    public static void setA6xxCompatEnabled(Context context, boolean enabled) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit()
               .putBoolean(PREF_A6XX_COMPAT, enabled)
               .apply();
    }

    public static String getDriverName(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getString(PREF_DRIVER_NAME, DEFAULT_DRIVER_NAME);
    }

    public static void setDriverName(Context context, String name) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit()
               .putString(PREF_DRIVER_NAME, name)
               .apply();
    }

    public static boolean hasCustomDriverInstalled(Context context) {
        File customDir = getCustomDriverDir(context);
        return resolveBestDriverFileName(context, customDir, getDriverName(context)) != null;
    }

    public static String getActiveDriverDescription(Context context) {
        boolean useTurnip = isTurnipEnabled(context);
        boolean hasDriver = hasCustomDriverInstalled(context);
        if (useTurnip && hasDriver) {
            String drvName = resolveBestDriverFileName(context, getCustomDriverDir(context), getDriverName(context));
            if (drvName == null) return context.getString(R.string.driver_desc_turnip_missing);
            if (BootPolicy.panfrost(drvName) || BootPolicy.radv(drvName))
                return (BootPolicy.panfrost(drvName) ? "Mesa PanVK" : "Mesa RADV") + " · " + drvName;
            String extra = isA6xxCompatEnabled(context) ? " (noubwc, nolrz)" : "";
            if (BootPolicy.adreno7(drvName) && (isAdreno6xxHardware() || isA6xxCompatEnabled(context))) {
                extra += context.getString(R.string.driver_warn_a7xx_on_a6xx);
            }
            return context.getString(R.string.driver_desc_turnip_active, drvName, extra);
        } else if (useTurnip && !hasDriver) {
            return context.getString(R.string.driver_desc_turnip_missing);
        } else {
            return context.getString(R.string.driver_desc_system);
        }
    }

    // Graphics Settings Accessors
    public static boolean reduceNative540(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                .getBoolean("reduce_native_540", false);
    }

    public static void setReduceNative540(Context context, boolean enabled) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                .edit().putBoolean("reduce_native_540", enabled).apply();
    }

    public static int getResolutionScaleIdx(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getInt(PREF_RES_SCALE_IDX, 0); // 0 = 720p 1x
    }

    public static void setResolutionScaleIdx(Context context, int idx) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putInt(PREF_RES_SCALE_IDX, idx).apply();
    }

    public static int getPresentEffectIdx(Context context) {
        int saved = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE).getInt(PREF_PRESENT_EFFECT_IDX, 0);
        return saved == 1 ? 1 : 0;
    }

    public static void setPresentEffectIdx(Context context, int idx) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putInt(PREF_PRESENT_EFFECT_IDX, idx).apply();
    }

    public static String getPresentEffectString(Context context) {
        return getPresentEffectIdx(context) == 1 ? "fxaa" : "none";
    }

    public static int getAnisotropicIdx(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getInt(PREF_ANISOTROPIC_IDX, 0); // 0 = Desativado (0x) default for performance
    }

    public static void setAnisotropicIdx(Context context, int idx) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putInt(PREF_ANISOTROPIC_IDX, idx).apply();
    }

    public static int getAnisotropicValue(Context context) {
        int idx = getAnisotropicIdx(context);
        switch (idx) {
            case 0: return 0;  // Off / Bilinear (Maximum Performance)
            case 1: return 2;  // 2x (Balanced)
            case 2: return 3;  // 4x (Medium)
            case 3: return 5;  // 16x (High Quality)
            case 4:
            default:
                return -1; // Native / Game Default (-1)
        }
    }

    public static int getVulkanPresentModeIdx(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getInt(PREF_VULKAN_PRESENT_MODE_IDX, 0); // 0 = FIFO (VSync)
    }

    public static void setVulkanPresentModeIdx(Context context, int idx) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putInt(PREF_VULKAN_PRESENT_MODE_IDX, idx).apply();
    }

    public static boolean isAsyncShadersEnabled(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getBoolean(PREF_ASYNC_SHADERS, true);
    }

    public static void setAsyncShadersEnabled(Context context, boolean enabled) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putBoolean(PREF_ASYNC_SHADERS, enabled).apply();
    }

    public static int getPipelineThreadsIdx(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getInt(PREF_PIPELINE_THREADS_IDX, 1); // 1 = 2 background threads
    }

    public static void setPipelineThreadsIdx(Context context, int idx) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putInt(PREF_PIPELINE_THREADS_IDX, idx).apply();
    }

    public static int getPipelineThreadsValue(Context context) {
        int idx = getPipelineThreadsIdx(context);
        switch (idx) {
            case 1: return 2;
            case 2: return 4;
            case 3: return 1;
            case 0:
            default:
                return 2; // Auto -> 2 background threads (eliminates frame-drop bursts without starving gameplay/audio)
        }
    }

    public static boolean isShowVirtualController(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getBoolean(PREF_SHOW_VIRTUAL_CONTROLLER, true);
    }

    public static void setShowVirtualController(Context context, boolean show) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putBoolean(PREF_SHOW_VIRTUAL_CONTROLLER, show).apply();
    }

    public static boolean isAutoHideHudEnabled(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getBoolean(PREF_AUTO_HIDE_HUD, true);
    }

    public static void setAutoHideHudEnabled(Context context, boolean enabled) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putBoolean(PREF_AUTO_HIDE_HUD, enabled).apply();
    }

    public static int getControllerOpacity(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getInt(PREF_CONTROLLER_OPACITY, 70);
    }

    public static void setControllerOpacity(Context context, int opacity) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putInt(PREF_CONTROLLER_OPACITY, opacity).apply();
    }

    public static boolean isNativeRendererEnabled(Context context) {
        int mode = RendererSession.mode(context);
        return (mode == RendererPolicy.AUTO ? RendererSession.hardware(context).recommended : mode)
                == RendererPolicy.NATIVE;
    }

    public static void setRendererMode(Context context, int mode) {
        RendererSession.prefs(context).edit().putInt(RendererSession.MODE, mode)
                .putBoolean(PREF_NATIVE_RENDERER, mode == RendererPolicy.NATIVE).apply();
    }

    public static boolean isLowEndEffectsEnabled(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getBoolean(PREF_LOW_END_EFFECTS, false);
    }

    public static void setLowEndEffectsEnabled(Context context, boolean enabled) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putBoolean(PREF_LOW_END_EFFECTS, enabled).apply();
    }

    public static boolean isShowFpsEnabled(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getBoolean(PREF_SHOW_FPS, true);
    }

    public static void setShowFpsEnabled(Context context, boolean show) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putBoolean(PREF_SHOW_FPS, show).apply();
    }

    public static int getFpsOpacity(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getInt(PREF_FPS_OPACITY, 90);
    }

    public static void setFpsOpacity(Context context, int opacity) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putInt(PREF_FPS_OPACITY, opacity).apply();
    }

    public static boolean isTouchCameraSwipeEnabled(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getBoolean(PREF_TOUCH_CAMERA_SWIPE, true);
    }

    public static void setTouchCameraSwipeEnabled(Context context, boolean enabled) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putBoolean(PREF_TOUCH_CAMERA_SWIPE, enabled).apply();
    }

    public static int getCameraSensitivity(Context context) {
        int val = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                         .getInt(PREF_CAMERA_SENSITIVITY, 135);
        return Math.max(50, Math.min(300, val));
    }

    public static void setCameraSensitivity(Context context, int pct) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putInt(PREF_CAMERA_SENSITIVITY, Math.max(50, Math.min(300, pct))).apply();
    }

    public static int getPerfProfileIdx(Context context) {
        int raw = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                         .getInt(PREF_PERF_PROFILE_IDX, 0);
        return (raw >= 1) ? 1 : 0;
    }

    public static void setPerfProfileIdx(Context context, int idx) {
        int clamped = (idx >= 1) ? 1 : 0;
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putInt(PREF_PERF_PROFILE_IDX, clamped).apply();
    }

    public static int getFpsLimitIdx(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getInt(PREF_FPS_LIMIT_IDX, GamePerformance.FPS_MODE_AUTO);
    }

    public static void setFpsLimitIdx(Context context, int idx) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putInt(PREF_FPS_LIMIT_IDX, idx).apply();
    }

    public static void applyPerfProfileDefaults(Context context, int idx) {
        // Two curated profiles for mid-high & flagship Android hardware:
        // 0 = Equilibrado · 720p (Gama Media-Alta)
        // 1 = Calidad · 1080p (Gama Alta)
        int clamped = (idx >= 1) ? 1 : 0;
        boolean quality = (clamped == 1);
        boolean useTurnip = isTurnipEnabled(context);
        // A quick profile must not silently undo a low resolution and its
        // frame limit on the other tab. Keep the standard presets otherwise.
        SharedPreferences settings = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE);
        int selected = settings.getInt(PREF_RES_SCALE_IDX, 0);
        boolean lowOutput = selected == 3 || selected == 4;
        settings.edit()
                .putInt(PREF_PERF_PROFILE_IDX, clamped)
                .putInt(PREF_FPS_LIMIT_IDX, lowOutput
                        ? settings.getInt(PREF_FPS_LIMIT_IDX, GamePerformance.FPS_MODE_AUTO)
                        : GamePerformance.FPS_MODE_AUTO)
                .putInt(PREF_RES_SCALE_IDX, lowOutput ? selected : (quality ? 1 : 0))
                .putInt(PREF_ANISOTROPIC_IDX, 0)
                .putInt(PREF_PRESENT_EFFECT_IDX, 0)
                .putBoolean(PREF_ASYNC_SHADERS, true)
                .putInt(PREF_PIPELINE_THREADS_IDX, 1)
                .putBoolean(PREF_TURBO, BootPolicy.allowAdrenoTurbo(useTurnip, getDriverName(context), isMediaTek()))
                .apply();
        saveTomlConfig(context);
    }

    public static int getGameLanguageIdx(Context context) {
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                      .getInt(PREF_GAME_LANGUAGE_IDX, 0); // 0 = Auto
    }

    public static void setGameLanguageIdx(Context context, int idx) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putInt(PREF_GAME_LANGUAGE_IDX, idx).apply();
    }

    // Xbox 360 XLanguage values from rex/system/xcontent.h:
    // 1=English, 3=German, 4=French, 5=Spanish, 6=Italian, 12=Russian
    // Note: Retail Xbox 360 Dante's Inferno discs do not contain native XLanguage=9
    // (Portuguese). Community PT-BR translation patches (such as Tokyo Games / XEX Brasil)
    // replace the English (1) or Spanish (5) text bank, so PT-BR options map directly to
    // the active patch slot instead of dead ID 9.
    public static int resolveXboxLanguageId(Context context) {
        int idx = getGameLanguageIdx(context);
        switch (idx) {
            case 1: return 5; // Spanish
            case 2: return 1; // English
            case 3: return 4; // French
            case 4: return 3; // German
            case 5: return 6; // Italian
            case 6: return 1; // Português (PT-BR · Patch EN - Tokyo Games / XEX Brasil)
            case 7: return 5; // Português (PT-BR · Patch ES)
            case 0:
            default: {
                String lang = java.util.Locale.getDefault().getLanguage().toLowerCase(java.util.Locale.US);
                if (lang.startsWith("es")) return 5;
                if (lang.startsWith("pt")) return 1; // PT-BR RGH patches replace English slot
                if (lang.startsWith("fr")) return 4;
                if (lang.startsWith("de")) return 3;
                if (lang.startsWith("it")) return 6;
                if (lang.startsWith("ru")) return 12;
                return 1;
            }
        }
    }

    public static boolean supportsFull43(Context context) {
        android.view.WindowManager wm = context.getSystemService(android.view.WindowManager.class);
        if (wm == null) return false;
        android.util.DisplayMetrics dm = new android.util.DisplayMetrics();
        wm.getDefaultDisplay().getRealMetrics(dm);
        return BootPolicy.supportsFull43(dm.widthPixels, dm.heightPixels);
    }

    public static int getAspectRatioIdx(Context context) {
        android.content.SharedPreferences prefs =
                context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE);
        // A restored preference or a second display must not change a phone's preset.
        if (prefs.getBoolean(PREF_FILL_4_3, false) && supportsFull43(context))
            return BootPolicy.FULL_4_3;
        int saved = prefs.getInt(PREF_ASPECT_RATIO_IDX, 0);
        return saved >= 0 && saved < BootPolicy.FULL_4_3 ? saved : 0;
    }

    public static void setAspectRatioIdx(Context context, int idx) {
        android.content.SharedPreferences.Editor edit =
                context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE).edit();
        if (idx == BootPolicy.FULL_4_3) {
            if (supportsFull43(context)) edit.putBoolean(PREF_FILL_4_3, true).apply();
        } else if (idx >= 0 && idx < BootPolicy.FULL_4_3) {
            edit.remove(PREF_FILL_4_3).putInt(PREF_ASPECT_RATIO_IDX, idx).apply();
        }
    }

    public static void saveCustomGamePath(Context context, String path) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().putString(PREF_CUSTOM_GAME_PATH, path).apply();
    }

    public static void clearCustomGamePath(Context context) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
               .edit().remove(PREF_CUSTOM_GAME_PATH).apply();
    }

    /**
     * Resolves an Android SAF folder tree URI (e.g. content://.../tree/primary:DantesInferno)
     * to a real filesystem directory containing default.xex.
     */
    public static String resolveTreeUriToPath(android.net.Uri treeUri) {
        if (treeUri == null) return null;
        if ("file".equalsIgnoreCase(treeUri.getScheme())) {
            return checkDirHasXex(treeUri.getPath());
        }
        try {
            String docId = android.provider.DocumentsContract.getTreeDocumentId(treeUri);
            if (docId != null) {
                String[] split = docId.split(":", 2);
                String type = split[0];
                String rel = split.length > 1 ? split[1] : "";
                String basePath = null;
                if ("primary".equalsIgnoreCase(type)) {
                    basePath = android.os.Environment.getExternalStorageDirectory().getAbsolutePath();
                } else if (!type.isEmpty()) {
                    File extVol = new File("/storage/" + type);
                    if (extVol.exists()) basePath = extVol.getAbsolutePath();
                }
                if (basePath != null) {
                    String full = rel.isEmpty() ? basePath : (basePath + "/" + rel);
                    return checkDirHasXex(full);
                }
            }
        } catch (Throwable t) {
            Log.w(TAG, "resolveTreeUriToPath failed: " + t.getMessage());
        }
        return checkDirHasXex(treeUri.getPath());
    }

    private static String checkDirHasXex(String dirPath) {
        if (dirPath == null || dirPath.isEmpty()) return null;
        File dir = new File(dirPath);
        if (findMissingGameFile(dir) == null) {
            return dir.getAbsolutePath();
        }
        File nested = new File(dir, "game");
        if (findMissingGameFile(nested) == null) {
            return nested.getAbsolutePath();
        }
        File[] children = dir.listFiles();
        if (children != null) {
            for (File child : children) {
                if (child.isDirectory() && findMissingGameFile(child) == null) {
                    return child.getAbsolutePath();
                }
            }
        }
        if (findDefaultXexInDir(dir) != null) {
            return dir.getAbsolutePath();
        }
        if (findDefaultXexInDir(nested) != null) {
            return nested.getAbsolutePath();
        }
        if (children != null) {
            for (File child : children) {
                if (child.isDirectory() && findDefaultXexInDir(child) != null) {
                    return child.getAbsolutePath();
                }
            }
        }
        return null;
    }

    public static void resetAllHudTransforms(Context context) {
        SharedPreferences prefs = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE);
        SharedPreferences.Editor ed = prefs.edit();
        for (String key : prefs.getAll().keySet()) {
            if (key.startsWith(HUD_PREF_PREFIX)) {
                ed.remove(key);
            }
        }
        ed.apply();
    }

    /**
     * Writes dantes_inferno.toml to ensure settings are persistently loaded by rex::cvar::LoadConfig
     */
    public static synchronized void saveTomlConfig(Context context) {
        saveTomlConfig(context, isNativeRendererEnabled(context), false);
    }

    static synchronized void saveTomlConfig(Context context, boolean useNativeRenderer, boolean retry) {
        File storage = getStorageDir(context);
        if (storage == null) return;

        File tomlFile = new File(storage, "dantes_inferno.toml");
        StringBuilder sb = new StringBuilder();
        sb.append("# Dante's Inferno (ReXGlue) Configuration\n");
        sb.append("# Generated by Dante's Inferno Android Settings\n\n");

        boolean useTurnip = isTurnipEnabled(context) && hasCustomDriverInstalled(context);
        String effect = getPresentEffectString(context);
        int aniso = getAnisotropicValue(context);
        boolean asyncShaders = !retry && isAsyncShadersEnabled(context);
        int threads = retry ? 1 : getPipelineThreadsValue(context);
        int presentMode = getVulkanPresentModeIdx(context);

        sb.append("renderer = \"").append(useNativeRenderer ? "dante" : "xenos").append("\"\n");
        sb.append("dante_low_end_effects = ").append(isLowEndEffectsEnabled(context) ? "true" : "false").append("\n");
        sb.append("resolution = \"720p\"\n");
        sb.append("resolution_scale = 1\n");
        sb.append("draw_resolution_scale_x = 1\n");
        sb.append("draw_resolution_scale_y = 1\n");
        sb.append("host_present_from_non_ui_thread = false\n");
        sb.append("store_shaders = ").append(!useNativeRenderer).append("\n");
        sb.append("vsync = true\n");
        sb.append("swap_post_effect = \"").append(effect).append("\"\n");
        sb.append("anisotropic_override = ").append(aniso).append("\n");
        sb.append("async_shader_compilation = ").append(asyncShaders ? "true" : "false").append("\n");
        sb.append("vulkan_async_skip_incomplete_frames = false\n");
        sb.append("vulkan_pipeline_creation_threads = ").append(threads).append("\n");
        sb.append("vulkan_sparse_shared_memory = false\n");
        sb.append("vulkan_require_geometry_shader = false\n");
        sb.append("vulkan_require_fill_mode_non_solid = false\n");
        sb.append("vulkan_require_vertex_pipeline_stores_and_atomics = false\n");
        sb.append("gpu_allow_invalid_fetch_constants = true\n");
        sb.append("render_target_path_vulkan = \"fbo\"\n");
        sb.append("gamma_render_target_as_unorm16 = false\n");
        sb.append("vulkan_submit_on_primary_buffer_end = false\n");
        sb.append("clear_memory_page_state = false\n");
        sb.append("vulkan_force_expand_rectangle_lists_in_vs = true\n");
        sb.append("vulkan_force_expand_point_sprites_in_vs = true\n");
        sb.append("vulkan_force_convert_quad_lists_to_triangle_lists = true\n");
        sb.append("force_convert_quad_lists_to_triangle_lists = true\n");
        sb.append("primitive_processor_cache_min_indices = 1024\n");
        sb.append("vulkan_dynamic_rendering = false\n");
        sb.append("present_safe_area_x = 100\n");
        sb.append("present_safe_area_y = 100\n");
        sb.append("present_allow_overscan_cutoff = false\n");
        boolean fullscreen = BootPolicy.fillsScreen(getAspectRatioIdx(context));
        sb.append("present_letterbox = ").append(fullscreen ? "false" : "true").append("\n");
        sb.append("present_render_pass_clear = ").append(fullscreen ? "false" : "true").append("\n");
        sb.append("audio_maxqframes = 48\n");
        sb.append("ignore_thread_affinities = true\n");
        sb.append("ignore_thread_priorities = true\n");
        sb.append("vulkan_log_debug_messages = false\n");
        sb.append("vulkan_validation_enabled = false\n");
        sb.append("gpu_debug_markers = false\n");
        sb.append("readback_resolve = \"none\"\n");
        sb.append("vulkan_readback_resolve = false\n");
        sb.append("readback_memexport = false\n");
        sb.append("vulkan_readback_memexport = false\n");
        sb.append("native_2x_msaa = false\n");
        sb.append("occlusion_query_enable = false\n");
        sb.append("query_occlusion_fake_sample_count = 1000\n");
        sb.append("present_dither = false\n");
        if (isDisableDebug(context)) {
            sb.append("log_level = \"off\"\n");
            sb.append("log_file = \"\"\n");
        }
        sb.append("user_language = ").append(resolveXboxLanguageId(context)).append("\n");
        sb.append("license_mask = 1\n");

        int perfProfile = getPerfProfileIdx(context);
        if (perfProfile >= 1) {
            sb.append("texture_cache_memory_limit_soft = 768\n");
            sb.append("texture_cache_memory_limit_hard = 1024\n");
            sb.append("texture_cache_memory_limit_render_to_texture = 256\n");
            sb.append("texture_cache_memory_limit_soft_lifetime = 150\n");
        } else {
            sb.append("texture_cache_memory_limit_soft = 512\n");
            sb.append("texture_cache_memory_limit_hard = 768\n");
            sb.append("texture_cache_memory_limit_render_to_texture = 192\n");
            sb.append("texture_cache_memory_limit_soft_lifetime = 120\n");
        }

        if (presentMode == 1) {
            sb.append("vulkan_allow_present_mode_mailbox = true\n");
            sb.append("vulkan_allow_present_mode_immediate = false\n");
            sb.append("vulkan_allow_present_mode_fifo_relaxed = false\n");
        } else if (presentMode == 2) {
            sb.append("vulkan_allow_present_mode_immediate = true\n");
            sb.append("vulkan_allow_present_mode_mailbox = false\n");
            sb.append("vulkan_allow_present_mode_fifo_relaxed = false\n");
        } else {
            sb.append("vulkan_allow_present_mode_immediate = true\n");
            sb.append("vulkan_allow_present_mode_mailbox = true\n");
            sb.append("vulkan_allow_present_mode_fifo_relaxed = true\n");
        }

        byte[] tomlContent = sb.toString().getBytes(StandardCharsets.UTF_8);

        try {
            writeConfigIfChanged(tomlFile, tomlContent);
            SharedPreferences migrated = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE);
            if (!migrated.getBoolean("content_config_v30", false)) {
                migrated.edit().putBoolean("content_config_v30", true).apply();
            }
            Log.i(TAG, "Saved TOML config to: " + tomlFile.getAbsolutePath());
        } catch (IOException e) {
            Log.e(TAG, "Failed to write dantes_inferno.toml: " + e.getMessage(), e);
        }

        // Also mirror to storage/game subfolder if it exists
        File gameFolder = new File(storage, "game");
        if (gameFolder.exists() && gameFolder.isDirectory()) {
            File gameToml = new File(gameFolder, "dantes_inferno.toml");
            try {
                writeConfigIfChanged(gameToml, tomlContent);
            } catch (IOException ignored) {}
        }

        // Also mirror to active getGameDir(context) (e.g. /sdcard/DantesInferno or custom SAF folder)
        // if it exists and is writable, so native code always finds the latest TOML regardless of
        // where the user stored the game files.
        try {
            File activeGameDir = getGameDir(context);
            if (activeGameDir != null && activeGameDir.exists() && activeGameDir.isDirectory() && activeGameDir.canWrite()) {
                String activePath = activeGameDir.getCanonicalPath();
                String storagePath = storage.getCanonicalPath();
                String storageGamePath = gameFolder.getCanonicalPath();
                if (!activePath.equals(storagePath) && !activePath.equals(storageGamePath)) {
                    File activeToml = new File(activeGameDir, "dantes_inferno.toml");
                    try {
                        writeConfigIfChanged(activeToml, tomlContent);
                        Log.i(TAG, "Mirrored TOML config to game dir: " + activeToml.getAbsolutePath());
                    } catch (IOException e) {
                        Log.w(TAG, "Could not mirror TOML to game dir (" + activeToml.getAbsolutePath() + "): " + e.getMessage());
                    }
                    // If game lives in .../game and a stale parent dantes_inferno.toml already exists, update it too
                    if ("game".equals(activeGameDir.getName())) {
                        File parentDir = activeGameDir.getParentFile();
                        if (parentDir != null && parentDir.canWrite()) {
                            File parentToml = new File(parentDir, "dantes_inferno.toml");
                            if (parentToml.exists() && !parentDir.getCanonicalPath().equals(storagePath)) {
                                try {
                                    writeConfigIfChanged(parentToml, tomlContent);
                                } catch (IOException ignored) {}
                            }
                        }
                    }
                }
            }
        } catch (Throwable t) {
            Log.w(TAG, "Failed mirroring TOML to game dir: " + t.getMessage());
        }
    }

    private static void writeConfigIfChanged(File file, byte[] content) throws IOException {
        if (file.isFile() && file.length() == content.length
                && Arrays.equals(Files.readAllBytes(file.toPath()), content)) return;

        AtomicFile config = new AtomicFile(file);
        FileOutputStream stream = config.startWrite();
        try {
            stream.write(content);
            config.finishWrite(stream);
        } catch (IOException | RuntimeException failure) {
            config.failWrite(stream);
            throw failure;
        }
    }


    public static synchronized String extractDriverZip(Context context, android.net.Uri uri) throws Exception {
        File customDir = getCustomDriverDir(context);
        File stagingDir = new File(context.getFilesDir(), "custom_driver_staging");
        if (!customDir.isDirectory()) throw new IOException("Driver directory unavailable");
        if (stagingDir.exists() && !deleteDirectoryContents(stagingDir))
            throw new IOException("Driver staging directory unavailable");
        if (!stagingDir.exists()) {
            stagingDir.mkdirs();
        }

        String metaLibraryName = null;
        int minApi = 0;
        long total = 0;
        java.util.Set<String> names = new java.util.HashSet<>();
        try {
            try (java.io.InputStream rawIn = context.getContentResolver().openInputStream(uri)) {
                if (rawIn == null) {
                    throw new IOException("Cannot open selected driver ZIP");
                }
                try (java.io.BufferedInputStream bufIn = new java.io.BufferedInputStream(rawIn);
                     java.util.zip.ZipInputStream zipIn = new java.util.zip.ZipInputStream(bufIn)) {

                    java.util.zip.ZipEntry entry;
                    byte[] buffer = new byte[64 * 1024];

                    while ((entry = zipIn.getNextEntry()) != null) {
                        String name = entry.getName();
                        if (entry.isDirectory() || name == null || name.contains("..")) {
                            zipIn.closeEntry();
                            continue;
                        }

                        String simpleName = new File(name).getName();
                        if (simpleName.isEmpty() || simpleName.contains("/") || simpleName.contains("\\")) {
                            zipIn.closeEntry();
                            continue;
                        }
                        File outFile = new File(stagingDir, simpleName);
                        if (names.size() >= 256 || !names.add(simpleName.toLowerCase(java.util.Locale.ROOT)))
                            throw new IOException("Invalid or duplicate driver entry");

                        if ("meta.json".equalsIgnoreCase(simpleName)) {
                            java.io.ByteArrayOutputStream baos = new java.io.ByteArrayOutputStream();
                            int len;
                            while ((len = zipIn.read(buffer)) > 0) {
                                if (baos.size() + len > 262144) throw new IOException("Driver metadata too large");
                                baos.write(buffer, 0, len);
                            }
                            byte[] jsonBytes = baos.toByteArray();
                            try (java.io.FileOutputStream fos = new java.io.FileOutputStream(outFile)) {
                                fos.write(jsonBytes);
                            }
                            try {
                                org.json.JSONObject json = new org.json.JSONObject(new String(jsonBytes, java.nio.charset.StandardCharsets.UTF_8));
                                String lib = json.optString("libraryName", null);
                                minApi = json.optInt("minApi", 0);
                                if (lib != null && !lib.isEmpty()) {
                                    metaLibraryName = lib;
                                }
                            } catch (Exception e) {
                                Log.w(TAG, "Failed to parse meta.json: " + e.getMessage());
                            }
                        } else {
                            try (java.io.FileOutputStream fos = new java.io.FileOutputStream(outFile)) {
                                int len;
                                while ((len = zipIn.read(buffer)) > 0) {
                                    total += len;
                                    if (total > 384L * 1024 * 1024) throw new IOException("Driver ZIP too large");
                                    fos.write(buffer, 0, len);
                                }
                            }
                        }
                        zipIn.closeEntry();
                    }
                }
            }

            // Validate staged package BEFORE touching the currently installed driver.
            String resolvedLibraryName = resolveBestDriverFileName(context, stagingDir, metaLibraryName);
            if (resolvedLibraryName == null || minApi > android.os.Build.VERSION.SDK_INT
                    || !BootPolicy.isArm64Library(new File(stagingDir, resolvedLibraryName))
                    || ((BootPolicy.panfrost(resolvedLibraryName) || BootPolicy.radv(resolvedLibraryName))
                        && !resolvedLibraryName.equals(metaLibraryName))) {
                Log.w(TAG, "Rejected driver ZIP: no suitable Vulkan library found for this GPU");
                return null;
            }

            File backup = new File(context.getFilesDir(), "custom_driver_previous");
            if (backup.exists()) {
                deleteDirectoryContents(backup);
                if (!backup.delete()) throw new IOException("Cannot prepare driver backup");
            }
            if (!customDir.renameTo(backup)) throw new IOException("Cannot back up active driver");
            if (!stagingDir.renameTo(customDir)) {
                if (!backup.renameTo(customDir)) throw new IOException("Driver retained in custom_driver_previous");
                throw new IOException("Cannot switch driver");
            }
            deleteDirectoryContents(backup);
            backup.delete();

            setTurnipEnabled(context, true);
            setTurboEnabled(context, BootPolicy.allowAdrenoTurbo(true, resolvedLibraryName, isMediaTek()));
            setDriverName(context, resolvedLibraryName);
            markTurnipLaunchInProgress(context, false);
            return resolvedLibraryName;
        } finally {
            deleteDirectoryContents(stagingDir);
            //noinspection ResultOfMethodCallIgnored
            stagingDir.delete();
        }
    }

    public static String resolveBestDriverFileName(Context context, File customDir, String metaResolvedName) {
        if (customDir == null || !customDir.isDirectory()) return null;
        // Compatibility controls GPU flags. It does not change hardware family.
        String gpu = RendererSession.hardware(context).gpu.toLowerCase(java.util.Locale.ROOT)
                .replace("(tm)", "").replace(" ", "");
        return BootPolicy.select(customDir.listFiles(), metaResolvedName,
                isAdreno6xxHardware() || gpu.contains("adreno6"), driverFamily(gpu));
    }

    static BootPolicy.Gpu driverFamily(String gpu) {
        String soc = android.os.Build.VERSION.SDK_INT >= 31 ? String.valueOf(android.os.Build.SOC_MODEL) : "";
        return BootPolicy.gpuFamily(gpu, soc, isMediaTek());
    }
}
