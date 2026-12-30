package com.dantesinferno.game;

import android.content.Context;
import android.content.pm.PackageInfo;
import android.os.Build;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.Deque;
import java.util.Locale;
import java.util.regex.Pattern;

/**
 * Builds a clean, privacy-safe diagnostic report (.txt) for community bug reports.
 * Never reads saves, game files, or keys, and redacts personal filesystem paths.
 */
final class DiagnosticExporter {

    private static final int MAX_LOG_LINES = 160;
    private static final Pattern STORAGE_PATH_PATTERN = Pattern.compile(
            "(?:/storage/emulated/[0-9]+|/sdcard|/mnt/[^\\s,;]+|/data/user/[0-9]+|/data/data|/Android/data)/[^\\s,;\"'\\)]+"
    );
    private static final Pattern EMAIL_PATTERN = Pattern.compile(
            "[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\\.[A-Za-z]{2,}"
    );

    private DiagnosticExporter() {}

    static String sanitizeLine(String line) {
        if (line == null) return "";
        String clean = STORAGE_PATH_PATTERN.matcher(line).replaceAll("<redacted-path>");
        clean = EMAIL_PATTERN.matcher(clean).replaceAll("<redacted-email>");
        return clean;
    }

    static String buildSanitizedReport(Context context) {
        StringBuilder sb = new StringBuilder(4096);
        String versionName = "1.0.31";
        long versionCode = 33L;
        try {
            PackageInfo pi = context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
            if (pi != null) {
                if (pi.versionName != null) versionName = pi.versionName;
                versionCode = Build.VERSION.SDK_INT >= 28 ? pi.getLongVersionCode() : pi.versionCode;
            }
        } catch (Throwable ignored) {}

        DeviceAdvisor.Recommendation rec = DeviceAdvisor.inspect(context);
        String engineLib = RendererSession.preferredEngine(context);
        RendererSession.Plan plan = RendererSession.preview(context, engineLib, false);
        int edge = GamePerformance.outputShortEdge(GameConfigManager.getResolutionScaleIdx(context));
        int fps = GamePerformance.nominalFpsForMode(GameConfigManager.getFpsLimitIdx(context));

        sb.append("=== Dante's Inferno Android — Sanitized Diagnostic Report ===\n");
        sb.append("App: v").append(versionName).append(" (versionCode=").append(versionCode).append(")\n");
        sb.append("Device: ").append(rec.deviceTitle).append("\n");
        sb.append("SoC: ").append(rec.chipLabel).append(" | GPU: ").append(rec.gpuLabel).append("\n");
        sb.append("RAM: ").append(String.format(Locale.US, "%.1f GB", rec.ramMb / 1024.0))
                .append(" | Android ").append(Build.VERSION.RELEASE)
                .append(" (API ").append(Build.VERSION.SDK_INT).append(")")
                .append(" | Vulkan 1.1: ").append(rec.hasVulkan11).append("\n");
        sb.append("Edition: ").append(XexInspector.LIB_TU2.equals(engineLib) ? "TU2" : "BASE 1.0").append("\n");
        sb.append("Renderer requested: ").append(RendererSession.modeCode(plan.requestedMode))
                .append(" | planned: ").append(RendererSession.modeCode(plan.plannedRenderer))
                .append(" | last_presented: ").append(RendererSession.last(context))
                .append(" | safe_rescue: ").append(plan.safe)
                .append(" | learned_fallback: ").append(plan.learnedFallback).append("\n");
        sb.append("Driver: ").append(plan.usingCustomDriver ? ("custom (" + sanitizeLine(GameConfigManager.getDriverName(context)) + ")") : "system")
                .append(" | a6xx_compat=").append(GameConfigManager.isA6xxCompatEnabled(context))
                .append(" | turbo=").append(GameConfigManager.isTurboEnabled(context)).append("\n");
        sb.append("Display: edge=").append(edge).append("p | fps_cap=").append(fps)
                .append(" | low_end_fx=").append(GameConfigManager.isLowEndEffectsEnabled(context))
                .append(" | profile=").append(GameConfigManager.getPerfProfileIdx(context)).append("\n");

        File storageDir = GameConfigManager.getStorageDir(context);
        if (storageDir != null) {
            File logsDir = new File(storageDir, "logs");
            appendSanitizedTail(sb, "last_boot.log", new File(logsDir, "last_boot.log"));
            appendSanitizedTail(sb, "last_abnormal_exit.log", new File(logsDir, "last_abnormal_exit.log"));
        }
        return sb.toString();
    }

    static void writeReport(Context context, OutputStream out) throws IOException {
        if (out == null) throw new IOException("No output stream");
        String text = buildSanitizedReport(context);
        out.write(text.getBytes(StandardCharsets.UTF_8));
        out.flush();
    }

    private static void appendSanitizedTail(StringBuilder sb, String title, File file) {
        sb.append("\n--- ").append(title).append(" ---\n");
        if (file == null || !file.isFile() || file.length() == 0) {
            sb.append("(not present)\n");
            return;
        }
        Deque<String> tail = new ArrayDeque<>(MAX_LOG_LINES + 1);
        try (BufferedReader br = new BufferedReader(
                new InputStreamReader(new FileInputStream(file), StandardCharsets.UTF_8))) {
            String line;
            while ((line = br.readLine()) != null) {
                if (tail.size() >= MAX_LOG_LINES) tail.removeFirst();
                tail.addLast(sanitizeLine(line));
            }
        } catch (IOException e) {
            sb.append("(unreadable: ").append(e.getClass().getSimpleName()).append(")\n");
            return;
        }
        for (String l : tail) {
            sb.append(l).append('\n');
        }
    }
}
