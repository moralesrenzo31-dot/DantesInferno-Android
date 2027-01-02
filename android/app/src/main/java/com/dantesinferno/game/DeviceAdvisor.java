package com.dantesinferno.game;

import android.app.ActivityManager;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;

import java.util.Locale;

/**
 * Automatic hardware detector, GPU driver guide, and configuration advisor
 * for Dante's Inferno Android.
 *
 * Classifies SoC/GPU/RAM/Vulkan capabilities, gives clear plain-language driver
 * guidance (stating explicitly when no custom driver is needed or which Turnip
 * family fits), auto-configures ONCE on brand-new installations AFTER legacy
 * migrations finish (never overwriting existing user configs on upgrade), and
 * powers 1-tap Auto-Configure in the UI.
 */
public final class DeviceAdvisor {

    static final String PREF_DEVICE_AUTOCONFIG_V1 = "device_autoconfig_v1";
    static final String PREF_USER_CUSTOMIZED_V1 = "user_customized_config_v31";

    public enum Tier {
        OPTIMAL,
        RECOMMENDED,
        PLAYABLE,
        EXPERIMENTAL,
        UNSUPPORTED
    }

    public enum TurnipAdvice {
        OPTIONAL_BOOST,
        AVOID_BLACK_SCREEN,
        OPTIONAL_COMPAT,
        NOT_SUPPORTED_MALI
    }

    public static final class HardwareSnapshot {
        public final String manufacturer;
        public final String model;
        public final String soc;
        public final String board;
        public final String device;
        public final String vulkanGpu;
        public final long totalRamMb;
        public final int sdkInt;
        public final boolean hasVulkan11;

        public HardwareSnapshot(String manufacturer, String model, String soc, String board,
                                String device, String vulkanGpu, long totalRamMb, int sdkInt,
                                boolean hasVulkan11) {
            this.manufacturer = safe(manufacturer);
            this.model = safe(model);
            this.soc = safe(soc);
            this.board = safe(board);
            this.device = safe(device);
            this.vulkanGpu = safe(vulkanGpu);
            this.totalRamMb = Math.max(0L, totalRamMb);
            this.sdkInt = sdkInt;
            this.hasVulkan11 = hasVulkan11;
        }
    }

    public static final class Recommendation {
        public final Tier tier;
        public final String deviceTitle;
        public final String chipLabel;
        public final String gpuLabel;
        public final long ramMb;
        public final int sdkInt;
        public final boolean hasVulkan11;
        public final int rendererMode;        // RendererPolicy.NATIVE or RendererPolicy.XENOS
        public final int resolutionScaleIdx;  // 0=720p, 1=1080p, 2=window, 3=540p, 4=360p
        public final int perfProfileIdx;      // 0=Balanced, 1=Quality
        public final int fpsModeIdx;          // GamePerformance.FPS_MODE_*
        public final boolean lowEndEffects;
        public final boolean a6xxCompat;
        public final boolean useTurnip;       // Always false by default (System Vulkan safest)
        public final TurnipAdvice turnipAdvice;
        public final String optionalDriverHint; // Specific Mesa Turnip family if optional, else ""
        public final boolean verifiedHardware;

        Recommendation(Tier tier, String deviceTitle, String chipLabel, String gpuLabel,
                       long ramMb, int sdkInt, boolean hasVulkan11, int rendererMode,
                       int resolutionScaleIdx, int perfProfileIdx, int fpsModeIdx,
                       boolean lowEndEffects, boolean a6xxCompat, boolean useTurnip,
                       TurnipAdvice turnipAdvice, String optionalDriverHint,
                       boolean verifiedHardware) {
            this.tier = tier;
            this.deviceTitle = deviceTitle;
            this.chipLabel = chipLabel;
            this.gpuLabel = gpuLabel;
            this.ramMb = ramMb;
            this.sdkInt = sdkInt;
            this.hasVulkan11 = hasVulkan11;
            this.rendererMode = rendererMode;
            this.resolutionScaleIdx = resolutionScaleIdx;
            this.perfProfileIdx = perfProfileIdx;
            this.fpsModeIdx = fpsModeIdx;
            this.lowEndEffects = lowEndEffects;
            this.a6xxCompat = a6xxCompat;
            this.useTurnip = useTurnip;
            this.turnipAdvice = turnipAdvice;
            this.optionalDriverHint = safe(optionalDriverHint);
            this.verifiedHardware = verifiedHardware;
        }
    }

    private DeviceAdvisor() {}

    public static HardwareSnapshot captureSnapshot(Context context) {
        ActivityManager am = context.getSystemService(ActivityManager.class);
        ActivityManager.MemoryInfo info = new ActivityManager.MemoryInfo();
        if (am != null) am.getMemoryInfo(info);
        long ramMb = info.totalMem >> 20;
        boolean hasVulkan11 = context.getPackageManager()
                .hasSystemFeature("android.hardware.vulkan.version", 0x00401000);
        RendererPolicy policy = RendererSession.hardware(context);
        return new HardwareSnapshot(
                Build.MANUFACTURER,
                Build.MODEL,
                RendererSession.soc(),
                Build.BOARD,
                Build.DEVICE,
                policy.gpu,
                ramMb,
                Build.VERSION.SDK_INT,
                hasVulkan11
        );
    }

    public static Recommendation inspect(Context context) {
        return analyze(captureSnapshot(context));
    }

    public static Recommendation analyze(HardwareSnapshot hw) {
        String combined = (hw.soc + " " + hw.model + " " + hw.board + " " + hw.device + " " + hw.manufacturer)
                .toLowerCase(Locale.ROOT);
        RendererPolicy policy = new RendererPolicy(combined, hw.vulkanGpu, hw.totalRamMb, !hw.hasVulkan11);

        String gpu = !hw.vulkanGpu.isEmpty() ? hw.vulkanGpu : (!policy.gpu.isEmpty() ? policy.gpu : "Vulkan GPU");
        String gpuId = gpu.toLowerCase(Locale.ROOT).replace("(tm)", "").replace(" ", "").replace("-", "");

        String deviceTitle = buildDeviceTitle(hw.manufacturer, hw.model);
        String chipLabel = resolveChipLabel(hw.soc, combined, gpuId);

        boolean isAdreno8 = gpuId.contains("adreno8") || combined.contains("sm8750") || combined.contains("8 elite");
        boolean isAdreno750 = gpuId.contains("adreno750") || combined.contains("sm8650") || combined.contains("8 gen 3");
        boolean isAdreno740 = gpuId.contains("adreno740") || combined.contains("sm8550") || combined.contains("8 gen 2");
        boolean isAdreno730 = gpuId.contains("adreno730") || combined.contains("sm8475")
                || combined.contains("sm8450") || combined.contains("8+ gen 1") || combined.contains("mondrian");
        boolean isAdreno732 = gpuId.contains("adreno732") || gpuId.contains("adreno735")
                || combined.contains("sm7675") || combined.contains("sm8635");
        boolean isAdreno725 = gpuId.contains("adreno725") || combined.contains("sm7475")
                || combined.contains("7+ gen 2");
        boolean isAdreno7Other = gpuId.contains("adreno7") && !isAdreno750 && !isAdreno740
                && !isAdreno730 && !isAdreno732 && !isAdreno725;
        boolean isAdreno6High = gpuId.contains("adreno640") || gpuId.contains("adreno650")
                || gpuId.contains("adreno660") || gpuId.contains("adreno644") || gpuId.contains("adreno642")
                || combined.contains("sm8150") || combined.contains("sm8250")
                || combined.contains("sm8350") || combined.contains("sm7450");
        boolean isAdreno6Low = gpuId.contains("adreno6") && !isAdreno6High;
        boolean isAdrenoLow = gpuId.contains("adreno5") || gpuId.contains("adreno4") || gpuId.contains("adreno3");

        boolean isMaliHigh = gpuId.contains("malig720") || gpuId.contains("malig715")
                || gpuId.contains("immortalisg720") || gpuId.contains("immortalisg715")
                || gpuId.contains("immortalisg925") || combined.contains("mt6899")
                || combined.contains("mt6989") || combined.contains("mt6991")
                || combined.contains("mt6897") || combined.contains("dimensity 8350");
        boolean isMaliMid = !isMaliHigh && (gpuId.contains("malig615") || gpuId.contains("malig610")
                || gpuId.contains("malig710") || gpuId.contains("malig78") || gpuId.contains("malig77")
                || combined.contains("mt6878") || combined.contains("dimensity 7300"));
        boolean isMaliEntry = gpuId.contains("malig68") || gpuId.contains("malig57")
                || gpuId.contains("malig52") || combined.contains("mt6789") || combined.contains("exynos 1380");
        boolean isMaliOrOtherNonAdreno = isMaliHigh || isMaliMid || isMaliEntry
                || gpuId.contains("mali") || gpuId.contains("immortalis")
                || gpuId.contains("xclipse") || gpuId.contains("powervr") || gpuId.contains("maleoon")
                || combined.contains("mt6") || combined.contains("mt8") || combined.contains("exynos");

        boolean lowRam = hw.totalRamMb > 0 && hw.totalRamMb < 5200;

        // Moto G51 5G reports about 3.4 GiB usable and may report SM4350.
        // Limit this recommendation to the tested family. Manual settings
        // survive upgrades. Only initial setup or explicit auto-config uses it.
        if (hw.hasVulkan11 && hw.totalRamMb >= 3000 && lowRam &&
                gpuId.contains("adreno619") &&
                (combined.contains("sm4350") || deviceTitle.toLowerCase(Locale.ROOT).contains("g51"))) {
            return new Recommendation(
                    Tier.EXPERIMENTAL, deviceTitle, chipLabel, gpu, hw.totalRamMb, hw.sdkInt, true,
                    RendererPolicy.NATIVE, 4, 0, GamePerformance.FPS_MODE_30,
                    true, false, false, TurnipAdvice.OPTIONAL_COMPAT, "Mesa Turnip A6xx", false);
        }
        if (!hw.hasVulkan11 || (hw.totalRamMb > 0 && hw.totalRamMb < 3500) || isAdrenoLow) {
            return new Recommendation(
                    Tier.UNSUPPORTED, deviceTitle, chipLabel, gpu, hw.totalRamMb, hw.sdkInt, hw.hasVulkan11,
                    RendererPolicy.XENOS, 3, 0, GamePerformance.FPS_MODE_30,
                    true, !isMaliOrOtherNonAdreno, false,
                    isMaliOrOtherNonAdreno ? TurnipAdvice.NOT_SUPPORTED_MALI : TurnipAdvice.OPTIONAL_COMPAT,
                    isMaliOrOtherNonAdreno ? "" : "Mesa Turnip A6xx (v24.3–v25.1)",
                    false
            );
        }

        if (isAdreno8 || isAdreno750) {
            return new Recommendation(
                    Tier.OPTIMAL, deviceTitle, chipLabel, gpu, hw.totalRamMb, hw.sdkInt, true,
                    RendererPolicy.NATIVE, 0, 0, GamePerformance.FPS_MODE_AUTO,
                    false, false, false,
                    TurnipAdvice.AVOID_BLACK_SCREEN,
                    "",
                    false
            );
        }

        if (isAdreno732) {
            // Xiaomi Pad 7 / Snapdragon 7+ Gen 3 (#7): System Vulkan is safe default; if System
            // stutters in cutscenes/area entry, Mr. Purple T31 v1 or Turnip v25–v27 is optional.
            return new Recommendation(
                    Tier.OPTIMAL, deviceTitle, chipLabel, gpu, hw.totalRamMb, hw.sdkInt, true,
                    RendererPolicy.NATIVE, 0, 0, GamePerformance.FPS_MODE_AUTO,
                    false, false, false,
                    TurnipAdvice.OPTIONAL_BOOST,
                    "Mr. Purple T31 v1 / Mesa Turnip v25–v27 (Adreno 7xx)",
                    false
            );
        }

        if (isAdreno740 || isAdreno730) {
            return new Recommendation(
                    Tier.OPTIMAL, deviceTitle, chipLabel, gpu, hw.totalRamMb, hw.sdkInt, true,
                    RendererPolicy.NATIVE, 0, 0, GamePerformance.FPS_MODE_AUTO,
                    false, false, false,
                    TurnipAdvice.OPTIONAL_BOOST,
                    "Mesa Turnip v25.2–v27 (Adreno 7xx)",
                    isAdreno730
            );
        }

        if (isAdreno725 || isAdreno7Other) {
            return new Recommendation(
                    Tier.RECOMMENDED, deviceTitle, chipLabel, gpu, hw.totalRamMb, hw.sdkInt, true,
                    RendererPolicy.NATIVE, 0, 0, GamePerformance.FPS_MODE_AUTO,
                    false, false, false,
                    TurnipAdvice.OPTIONAL_BOOST,
                    "Mesa Turnip v25–v26 (Adreno 7xx · nolrz)",
                    false
            );
        }

        if (isMaliHigh) {
            // Dimensity 8350 (Mali-G615 MC6, #8 Pova 7 Ultra) & Dimensity 8400 (Mali-G720, #11):
            // Native 720p on System Vulkan with full effects (lowEndEffects=false).
            return new Recommendation(
                    Tier.RECOMMENDED, deviceTitle, chipLabel, gpu, hw.totalRamMb, hw.sdkInt, true,
                    RendererPolicy.NATIVE, 0, 0, GamePerformance.FPS_MODE_AUTO,
                    false, false, false,
                    TurnipAdvice.NOT_SUPPORTED_MALI,
                    "",
                    false
            );
        }

        if (isMaliMid && !lowRam) {
            // Dimensity 7300 / Mali-G615 MC2 (#15/#16 Motorola Edge 60 Fusion): community
            // confirmed 720p + 30 FPS + lowEndEffects=OFF performs better than lowEndEffects=ON.
            return new Recommendation(
                    Tier.PLAYABLE, deviceTitle, chipLabel, gpu, hw.totalRamMb, hw.sdkInt, true,
                    RendererPolicy.NATIVE, 0, 0, GamePerformance.FPS_MODE_30,
                    false, false, false,
                    TurnipAdvice.NOT_SUPPORTED_MALI,
                    "",
                    false
            );
        }

        if (isAdreno6High && !lowRam) {
            // POCO X3 Pro (Adreno 640 / SD860, #12) & Snapdragon 855/865/888/7 Gen 1:
            // Native Vulkan + 540p + Light Effects + 30 FPS on System Vulkan avoids Xenos
            // overhead while keeping Xenos available via manual selector or AUTO fallback.
            return new Recommendation(
                    Tier.PLAYABLE, deviceTitle, chipLabel, gpu, hw.totalRamMb, hw.sdkInt, true,
                    RendererPolicy.NATIVE, 3, 0, GamePerformance.FPS_MODE_30,
                    true, false, false,
                    TurnipAdvice.OPTIONAL_COMPAT,
                    "Mesa Turnip A6xx (v24.3–v25.1)",
                    false
            );
        }

        TurnipAdvice advice = isMaliOrOtherNonAdreno
                ? TurnipAdvice.NOT_SUPPORTED_MALI
                : (isAdreno6Low || gpuId.contains("adreno")) ? TurnipAdvice.OPTIONAL_COMPAT : TurnipAdvice.NOT_SUPPORTED_MALI;
        boolean compat = !isMaliOrOtherNonAdreno && (isAdreno6Low || gpuId.contains("adreno6"));
        String hint = advice == TurnipAdvice.OPTIONAL_COMPAT ? "Mesa Turnip A6xx (v24.3–v25.1)" : "";
        return new Recommendation(
                Tier.EXPERIMENTAL, deviceTitle, chipLabel, gpu, hw.totalRamMb, hw.sdkInt, true,
                RendererPolicy.XENOS, 3, 0, GamePerformance.FPS_MODE_30,
                true, compat, false,
                advice,
                hint,
                false
        );
    }

    /**
     * Checks whether the actual next-launch plan and saved configuration match this device's
     * recommended baseline. Uses RendererSession.preview() (side-effect-free) so AUTO with a
     * learned XENOS fallback or pending RESCUE is NEVER misreported as matching NATIVE.
     */
    public static boolean matchesCurrentConfig(Context context, Recommendation rec) {
        SharedPreferences prefs = context.getSharedPreferences(GameConfigManager.PREF_NAME, Context.MODE_PRIVATE);
        RendererSession.Plan plan = RendererSession.preview(
                context, RendererSession.preferredEngine(context), false);
        boolean rendererOk = (plan.plannedRenderer == rec.rendererMode) && !plan.safe;
        int resIdx = prefs.getInt(GameConfigManager.PREF_RES_SCALE_IDX, 0);
        int fpsIdx = prefs.getInt(GameConfigManager.PREF_FPS_LIMIT_IDX, GamePerformance.FPS_MODE_AUTO);
        boolean turnip = prefs.getBoolean(GameConfigManager.PREF_USE_TURNIP, false);
        boolean lowEnd = prefs.getBoolean(GameConfigManager.PREF_LOW_END_EFFECTS, false);
        return rendererOk
                && resIdx == rec.resolutionScaleIdx
                && fpsIdx == rec.fpsModeIdx
                && turnip == rec.useTurnip
                && lowEnd == rec.lowEndEffects;
    }

    public static void markUserCustomized(Context context) {
        context.getSharedPreferences(GameConfigManager.PREF_NAME, Context.MODE_PRIVATE)
                .edit()
                .putBoolean(PREF_USER_CUSTOMIZED_V1, true)
                .apply();
    }

    public static boolean isUserCustomized(Context context) {
        return context.getSharedPreferences(GameConfigManager.PREF_NAME, Context.MODE_PRIVATE)
                .getBoolean(PREF_USER_CUSTOMIZED_V1, false);
    }

    /**
     * Returns true ONLY before any legacy preference migration or user setting has been written.
     */
    public static boolean isFreshInstall(Context context) {
        SharedPreferences prefs = context.getSharedPreferences(GameConfigManager.PREF_NAME, Context.MODE_PRIVATE);
        if (prefs.getBoolean(PREF_DEVICE_AUTOCONFIG_V1, false)) {
            return false;
        }
        return !prefs.contains(GameConfigManager.PREF_PERF_MIGRATED_V2)
                && !prefs.contains(GameConfigManager.PREF_PERF_MIGRATED_V6)
                && !prefs.contains(GameConfigManager.PREF_PERF_MIGRATED_V8)
                && !prefs.contains(GameConfigManager.PREF_PERF_MIGRATED_V10)
                && !prefs.contains(RendererSession.MODE)
                && !prefs.contains(GameConfigManager.PREF_NATIVE_RENDERER)
                && !prefs.contains(GameConfigManager.PREF_USE_TURNIP);
    }

    /**
     * Runs legacy migrations FIRST and then applies device-recommended defaults ONLY on a
     * brand-new installation, guaranteeing V6/V8 migrations never overwrite 540p/30 FPS
     * fresh-install defaults and upgrades never overwrite existing user settings.
     */
    public static boolean initializeForInstall(Context context) {
        boolean fresh = isFreshInstall(context);
        GameConfigManager.ensureDriverPreferencesMigrated(context);
        SharedPreferences prefs = context.getSharedPreferences(GameConfigManager.PREF_NAME, Context.MODE_PRIVATE);
        if (!fresh) {
            if (!prefs.getBoolean(PREF_DEVICE_AUTOCONFIG_V1, false)) {
                prefs.edit().putBoolean(PREF_DEVICE_AUTOCONFIG_V1, true).apply();
            }
            return false;
        }
        Recommendation rec = inspect(context);
        writeRecommendation(context, prefs, rec);
        return true;
    }

    /**
     * Backwards-compatible entry point delegating to migration-safe initializeForInstall().
     */
    public static boolean applyRecommendedDefaultsIfFreshInstall(Context context) {
        return initializeForInstall(context);
    }

    /**
     * Explicitly applies the recommended settings for the current device (1-tap Auto-Configure).
     */
    public static Recommendation applyRecommendedSettings(Context context) {
        SharedPreferences prefs = context.getSharedPreferences(GameConfigManager.PREF_NAME, Context.MODE_PRIVATE);
        Recommendation rec = inspect(context);
        writeRecommendation(context, prefs, rec);
        return rec;
    }

    private static void writeRecommendation(Context context, SharedPreferences prefs, Recommendation rec) {
        boolean nativeMode = (rec.rendererMode == RendererPolicy.NATIVE);
        SharedPreferences.Editor ed = prefs.edit()
                .putBoolean(PREF_DEVICE_AUTOCONFIG_V1, true)
                .putBoolean(PREF_USER_CUSTOMIZED_V1, false)
                .putInt(RendererSession.MODE, rec.rendererMode)
                .putBoolean(GameConfigManager.PREF_NATIVE_RENDERER, nativeMode)
                .putInt(GameConfigManager.PREF_RES_SCALE_IDX, rec.resolutionScaleIdx)
                .putInt(GameConfigManager.PREF_PERF_PROFILE_IDX, rec.perfProfileIdx)
                .putInt(GameConfigManager.PREF_FPS_LIMIT_IDX, rec.fpsModeIdx)
                .putBoolean(GameConfigManager.PREF_LOW_END_EFFECTS, rec.lowEndEffects)
                .putBoolean(GameConfigManager.PREF_A6XX_COMPAT, rec.a6xxCompat)
                .putBoolean(GameConfigManager.PREF_USE_TURNIP, rec.useTurnip)
                .putBoolean(GameConfigManager.PREF_TURBO, false)
                .putInt(GameConfigManager.PREF_ANISOTROPIC_IDX, 0)
                .putInt(GameConfigManager.PREF_PRESENT_EFFECT_IDX, 0)
                .putBoolean(GameConfigManager.PREF_ASYNC_SHADERS, true)
                .putInt(GameConfigManager.PREF_PIPELINE_THREADS_IDX, 1);
        RendererSession.clearAttempts(ed);
        ed.remove(RendererSession.RESCUE);
        ed.remove("auto_working_dantes_inferno/system");
        ed.remove("auto_working_dantes_inferno_tu2/system");
        ed.apply();
        GameConfigManager.saveTomlConfig(context, nativeMode, false);
    }

    private static String buildDeviceTitle(String manufacturer, String model) {
        if (model.isEmpty()) return manufacturer.isEmpty() ? "Android Device" : manufacturer;
        if (manufacturer.isEmpty()) return model;
        if (model.toLowerCase(Locale.ROOT).startsWith(manufacturer.toLowerCase(Locale.ROOT))) {
            return model;
        }
        String mfr = manufacturer.substring(0, 1).toUpperCase(Locale.ROOT) + manufacturer.substring(1);
        return mfr + " " + model;
    }

    private static String resolveChipLabel(String rawSoc, String combined, String gpuId) {
        if (combined.contains("sm8750") || gpuId.contains("adreno830")) return "Snapdragon 8 Elite (" + rawSoc + ")";
        if (combined.contains("sm8650") || gpuId.contains("adreno750")) return "Snapdragon 8 Gen 3 (" + rawSoc + ")";
        if (combined.contains("sm8550") || gpuId.contains("adreno740")) return "Snapdragon 8 Gen 2 (" + rawSoc + ")";
        if (combined.contains("sm8475")) return "Snapdragon 8+ Gen 1 (SM8475)";
        if (combined.contains("sm8450")) return "Snapdragon 8 Gen 1 (SM8450)";
        if (combined.contains("sm7675")) return "Snapdragon 7+ Gen 3 (SM7675)";
        if (combined.contains("sm7475")) return "Snapdragon 7+ Gen 2 (SM7475)";
        if (combined.contains("sm7450")) return "Snapdragon 7 Gen 1 (SM7450)";
        if (combined.contains("sm8150")) return "Snapdragon 860 / 855 (SM8150)";
        if (combined.contains("mt6899")) return "MediaTek Dimensity 8400 (MT6899)";
        if (combined.contains("mt6897")) return "MediaTek Dimensity 8300/8350 (MT6897)";
        if (combined.contains("mt6878")) return "MediaTek Dimensity 7300 (MT6878)";
        if (combined.contains("mt6789")) return "MediaTek Helio G99 (MT6789)";
        return rawSoc.isEmpty() ? "ARM64 SoC" : rawSoc;
    }

    private static String safe(String s) {
        return s == null ? "" : s.trim();
    }
}
