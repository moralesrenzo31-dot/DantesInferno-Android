package com.dantesinferno.game;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.os.Build;
import android.util.AtomicFile;
import android.util.Log;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.atomic.AtomicBoolean;

// One local report for this app. No tombstones, user paths or uploads.
// Distinguish a marked game process from a launcher or an older build.
final class GameExitReport {
    static final String VERSION_TAG = "DI31";
    private static final String VALID_SUMMARY_REGEX =
            "DI31 sid=[0-9a-f]{4,16} engine=(BASE|TU2) req=(auto|dante|xenos) eff=(dante|xenos) drv=(system|custom) edge=[0-9]+ profile=[0-9]+"
            + "|DI(?:29|30|30r3|31) renderer=(dante|xenos) edge=[0-9]+ profile=[0-9]+";
    private static final AtomicBoolean checked = new AtomicBoolean();

    static void recover(Context context) {
        if (Build.VERSION.SDK_INT < 30 || !checked.compareAndSet(false, true)) return;
        Context app = context.getApplicationContext();
        new Thread(() -> {
            try {
                readLastExit(app);
            } catch (Exception ignored) {
                Log.w("DantesExit", "Exit history unavailable");
            }
        }, "GameExitHistory").start();
    }

    static String formatSummary(String sessionId, String engineTag, String requestedMode,
                                boolean effectiveNative, boolean customDriver, int edge, int profile) {
        String sid = (sessionId != null && sessionId.matches("[0-9a-f]{4,16}")) ? sessionId : "00000000";
        String eng = "TU2".equals(engineTag) ? "TU2" : "BASE";
        String req = ("dante".equals(requestedMode) || "xenos".equals(requestedMode)) ? requestedMode : "auto";
        String eff = effectiveNative ? "dante" : "xenos";
        String drv = customDriver ? "custom" : "system";
        return VERSION_TAG + " sid=" + sid + " engine=" + eng + " req=" + req
                + " eff=" + eff + " drv=" + drv + " edge=" + Math.max(0, edge)
                + " profile=" + Math.max(0, profile);
    }

    static boolean isKnownSummary(String session) {
        return session != null && session.matches(VALID_SUMMARY_REGEX);
    }

    static void mark(Context context, String sessionId, String engineTag, String requestedMode,
                     boolean effectiveNative, boolean customDriver, int edge, int profile) {
        if (Build.VERSION.SDK_INT < 30) return;
        try {
            String summary = formatSummary(sessionId, engineTag, requestedMode,
                    effectiveNative, customDriver, edge, profile);
            context.getSystemService(ActivityManager.class).setProcessStateSummary(
                    summary.getBytes(StandardCharsets.US_ASCII));
        } catch (RuntimeException ignored) {
            Log.w("DantesExit", "Session marker unavailable");
        }
    }

    static void mark(Context context, boolean nativeRenderer, int edge, int profile) {
        mark(context, "00000000", "BASE", nativeRenderer ? "dante" : "xenos",
                nativeRenderer, false, edge, profile);
    }

    @android.annotation.TargetApi(30)
    private static void readLastExit(Context app) throws java.io.IOException {
        ActivityManager am = app.getSystemService(ActivityManager.class);
        if (am == null) return;
        for (ApplicationExitInfo e : am.getHistoricalProcessExitReasons(app.getPackageName(), 0, 12)) {
            if (!app.getPackageName().equals(e.getProcessName())) continue;
            int reason = e.getReason();
            if (reason != ApplicationExitInfo.REASON_CRASH_NATIVE &&
                    reason != ApplicationExitInfo.REASON_CRASH &&
                    reason != ApplicationExitInfo.REASON_ANR &&
                    reason != ApplicationExitInfo.REASON_SIGNALED &&
                    reason != ApplicationExitInfo.REASON_LOW_MEMORY &&
                    reason != ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE) continue;
            byte[] bytes = e.getProcessStateSummary();
            String session = bytes == null ? "" : new String(bytes, StandardCharsets.US_ASCII);
            if (!isKnownSummary(session)) {
                session = "unknown session (could predate update)";
            }
            String report = "Android process exit, UTC epoch ms=" + e.getTimestamp()
                    + "\n" + session + "\nreason=" + reason + " status=" + e.getStatus()
                    + " last_sample_pss_kb=" + e.getPss() + " last_sample_rss_kb=" + e.getRss()
                    + " api=" + Build.VERSION.SDK_INT + "\n";
            File dir = new File(GameConfigManager.getStorageDir(app), "logs");
            if (!dir.isDirectory() && !dir.mkdirs() && !dir.isDirectory()) return;
            AtomicFile file = new AtomicFile(new File(dir, "last_abnormal_exit.log"));
            FileOutputStream stream = file.startWrite();
            try {
                stream.write(report.getBytes(StandardCharsets.UTF_8));
                file.finishWrite(stream);
            } catch (java.io.IOException err) {
                file.failWrite(stream);
                throw err;
            }
            return;
        }
    }
}
