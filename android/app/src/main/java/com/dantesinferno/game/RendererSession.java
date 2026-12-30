package com.dantesinferno.game;

import android.app.ActivityManager;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;

/** Launch decisions are scoped to the game engine, requested mode and driver. */
final class RendererSession {
    static final String MODE = "renderer_mode_30r3";
    static final String RESCUE = "renderer_once_30r3";
    private static final String PENDING = "renderer_pending_30r3";
    private static final String ATTEMPTS = "renderer_attempts_30r3";
    private static final String LAST = "last_presented_30r3";
    private static final String GPU = "vulkan_gpu_30r3";

    /** Side-effect-free description of what the next launch will request and run. */
    static final class Plan {
        final String engine;
        final String driverKey;
        final String learnedKey;
        final String pendingKey;
        final int requestedMode;     // AUTO, NATIVE, or XENOS
        final int selectedRenderer;  // NATIVE or XENOS before attempt/rescue flip
        final int plannedRenderer;   // NATIVE or XENOS that will actually be launched
        final int previousFailures;
        final boolean manualRescue;
        final boolean safe;
        final boolean tracked;
        final boolean usingCustomDriver;
        final boolean learnedFallback;

        Plan(String engine, String driverKey, String learnedKey, String pendingKey,
             int requestedMode, int selectedRenderer, int plannedRenderer,
             int previousFailures, boolean manualRescue, boolean safe,
             boolean tracked, boolean usingCustomDriver, boolean learnedFallback) {
            this.engine = engine;
            this.driverKey = driverKey;
            this.learnedKey = learnedKey;
            this.pendingKey = pendingKey;
            this.requestedMode = requestedMode;
            this.selectedRenderer = selectedRenderer;
            this.plannedRenderer = plannedRenderer;
            this.previousFailures = previousFailures;
            this.manualRescue = manualRescue;
            this.safe = safe;
            this.tracked = tracked;
            this.usingCustomDriver = usingCustomDriver;
            this.learnedFallback = learnedFallback;
        }
    }

    private final SharedPreferences prefs;
    private final String key;
    private final int previous;
    final int requestedMode;
    final boolean safe, nativeMode;
    private boolean armed;
    private final boolean tracked;
    private final String learned;
    private final boolean auto;
    int actual = -1;

    static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences(GameConfigManager.PREF_NAME, Context.MODE_PRIVATE);
    }
    static String soc() {
        String name = Build.VERSION.SDK_INT >= 31 ? Build.SOC_MODEL : null;
        return name == null || name.isEmpty() || name.equalsIgnoreCase("unknown") ? Build.HARDWARE : name;
    }
    static RendererPolicy hardware(Context c) {
        ActivityManager am = c.getSystemService(ActivityManager.class);
        ActivityManager.MemoryInfo info = new ActivityManager.MemoryInfo();
        if (am != null) am.getMemoryInfo(info);
        boolean old = c.getPackageManager().hasSystemFeature("android.hardware.vulkan.version")
                && !c.getPackageManager().hasSystemFeature("android.hardware.vulkan.version", 0x00401000);
        String chip = soc() + " " + Build.MODEL + " " + Build.BOARD + " " + Build.DEVICE;
        return new RendererPolicy(chip, prefs(c).getString(GPU, ""), info.totalMem >> 20, old);
    }

    static int mode(Context c) {
        int mode = prefs(c).getInt(MODE, RendererPolicy.AUTO);
        return mode == RendererPolicy.NATIVE || mode == RendererPolicy.XENOS ? mode : RendererPolicy.AUTO;
    }
    static String modeCode(int mode) {
        if (mode == RendererPolicy.NATIVE) return "dante";
        if (mode == RendererPolicy.XENOS) return "xenos";
        return "auto";
    }
    static String label(Context c, int mode) {
        return c.getResources().getStringArray(R.array.renderer_modes)[mode];
    }
    static int last(Context c) {
        return prefs(c).getInt(LAST, -1);
    }
    static void clearAttempts(SharedPreferences.Editor edit) {
        edit.remove(PENDING).remove(ATTEMPTS);
    }

    /** Resolves which native engine library the currently linked game directory uses. */
    static String preferredEngine(Context c) {
        try {
            File gameDir = GameConfigManager.getGameDir(c);
            if (gameDir != null && GameConfigManager.findMissingGameFile(gameDir) == null) {
                XexInspector.Result res = XexInspector.inspectDirectory(gameDir);
                if (res != null && res.mode != XexInspector.EngineMode.INVALID) {
                    return res.nativeLibraryName();
                }
            }
        } catch (Throwable ignored) {}
        return XexInspector.LIB_BASE;
    }

    /**
     * Pure read-only preview of the exact renderer/driver plan for the next launch.
     * Never consumes RESCUE or edits any preference.
     */
    static Plan preview(Context c, String engine, boolean iso) {
        SharedPreferences p = prefs(c);
        final String resolvedEngine = (engine == null || engine.isEmpty()) ? XexInspector.LIB_BASE : engine;
        final int mode = mode(c);
        final boolean isAuto = (mode == RendererPolicy.AUTO);
        final boolean turnipEnabled = GameConfigManager.isTurnipEnabled(c);
        final String driver = turnipEnabled
                ? "custom-" + GameConfigManager.getDriverName(c) : "system";
        final String learnedKey = "auto_working_" + resolvedEngine + "/" + driver;
        final int learnedVal = isAuto ? p.getInt(learnedKey, RendererPolicy.AUTO) : RendererPolicy.AUTO;
        final int hardwareRec = hardware(c).recommended;
        int selected = isAuto ? learnedVal : mode;
        boolean learnedFallback = false;
        if (selected != RendererPolicy.NATIVE && selected != RendererPolicy.XENOS) {
            selected = hardwareRec;
        } else if (isAuto && selected != hardwareRec) {
            learnedFallback = true;
        }
        final String pendingKey = resolvedEngine + "/" + mode + "/" + selected + "/" + driver;
        final boolean tracked = !iso;
        final int previousFailures = tracked ? RendererPolicy.failures(p.getString(PENDING, null),
                pendingKey, p.getInt(ATTEMPTS, 0)) : 0;
        final boolean manualRescue = tracked && p.getBoolean(RESCUE, false);
        final boolean safe = manualRescue || previousFailures >= 2;
        final int planned = RendererPolicy.forAttempt(selected, safe ? 2 : previousFailures, isAuto);
        return new Plan(resolvedEngine, driver, learnedKey, pendingKey,
                mode, selected, planned, previousFailures, manualRescue, safe,
                tracked, turnipEnabled && !safe, learnedFallback);
    }

    RendererSession(Context c, String engine, boolean iso) {
        prefs = prefs(c);
        Plan plan = preview(c, engine, iso);
        requestedMode = plan.requestedMode;
        auto = plan.requestedMode == RendererPolicy.AUTO;
        learned = plan.learnedKey;
        key = plan.pendingKey;
        tracked = plan.tracked;
        previous = plan.previousFailures;
        safe = plan.safe;
        if (plan.manualRescue) prefs.edit().remove(RESCUE).apply();
        nativeMode = plan.plannedRenderer == RendererPolicy.NATIVE;
    }

    // A marker is only armed during foreground startup, never during ISO extraction.
    void arm() {
        if (!tracked || armed) return;
        prefs.edit().putString(PENDING, key).putInt(ATTEMPTS, safe ? 0 : previous + 1).apply();
        armed = true;
    }
    void disarm() {
        if (!armed) return;
        if (key.equals(prefs.getString(PENDING, null)))
            prefs.edit().remove(PENDING).remove(ATTEMPTS).apply();
        armed = false;
    }
    void confirmed() {
        disarm();
        if (auto && tracked && actual > 0 && (previous >= 2 || (!safe && (actual == RendererPolicy.NATIVE) != nativeMode)))
            prefs.edit().putInt(learned, actual).apply();
    }
    void presented(Context c, boolean nativeActive) {
        actual = nativeActive ? RendererPolicy.NATIVE : RendererPolicy.XENOS;
        prefs.edit().putInt(LAST, actual).apply();
        // Read the device chosen by Vulkan instead of opening a second graphics context.
        rememberGpu(c.getApplicationContext());
    }
    static void rememberGpu(Context app) {
        new Thread(() -> {
            android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_BACKGROUND);
            File root = GameConfigManager.getStorageDir(app);
            if (root == null) return;
            File log = new File(root, "logs/last_boot.log");
            if (!log.isFile() || log.length() > 1024 * 1024) return;
            try (BufferedReader r = new BufferedReader(new FileReader(log))) {
                for (int n = 0; n < 160; n++) {
                    String line = r.readLine();
                    if (line == null) break;
                    if (!line.startsWith("GPU: '")) continue;
                    int end = line.indexOf("' vendor=", 6);
                    if (end > 6 && end <= 96) {
                        String name = line.substring(6, end);
                        if (name.matches("[A-Za-z0-9 ._()+/-]+")) prefs(app).edit().putString(GPU, name).apply();
                    }
                    break;
                }
            } catch (java.io.IOException | SecurityException ignored) {}
        }, "ReadVulkanName").start();
    }
}
