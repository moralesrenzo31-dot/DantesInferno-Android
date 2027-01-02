package com.dantesinferno.game;

import android.os.PowerManager;

final class GamePerformance {
    static final int FPS_MODE_AUTO = 0;   // 60 FPS when cool, with sustained-load and thermal fallback.
    static final int FPS_MODE_45 = 1;     // Stable 45 FPS -> 40 severe -> 30 critical
    static final int FPS_MODE_40 = 2;     // Locked 40 FPS (3:1 @ 120 Hz) -> 30 critical
    static final int FPS_MODE_60_MAX = 3; // Unthrottled 60 FPS (no thermal step-down)
    static final int FPS_MODE_30 = 4;     // Native GPU 30 FPS (D3DPRESENT_INTERVAL_TWO)

    private GamePerformance() {}

    static int nominalFpsForMode(int fpsMode) {
        switch (fpsMode) {
            case FPS_MODE_45: return 45;
            case FPS_MODE_40: return 40;
            case FPS_MODE_30: return 30;
            case FPS_MODE_AUTO:
            case FPS_MODE_60_MAX:
            default:
                return 60;
        }
    }

    static int effectiveFpsLimit(int fpsMode, int thermalStatus, float refreshHz) {
        switch (fpsMode) {
            case FPS_MODE_30:
                return 30;
            case FPS_MODE_60_MAX:
                return 60;
            case FPS_MODE_40:
                return (thermalStatus >= PowerManager.THERMAL_STATUS_CRITICAL) ? 30 : 40;
            case FPS_MODE_45:
                if (thermalStatus >= PowerManager.THERMAL_STATUS_CRITICAL) return 30;
                if (thermalStatus >= PowerManager.THERMAL_STATUS_SEVERE) {
                    // Only step 45 -> 40 on >= 100 Hz panels (3:1 @ 120 Hz); on 90/60 Hz panels
                    // 40 FPS breaks integer VSync cadence into software sleep_until judder.
                    return (refreshHz >= 100f) ? 40 : 30;
                }
                return 45;
            case FPS_MODE_AUTO:
            default:
                // Stay at full 60 FPS (zero software sleep_until overhead) across NONE, LIGHT,
                // and MODERATE thermal states; step down to native GPU 30 FPS (D3DPRESENT_INTERVAL_TWO)
                // only under genuine SEVERE/CRITICAL thermal pressure.
                if (thermalStatus >= PowerManager.THERMAL_STATUS_SEVERE) return 30;
                return 60;
        }
    }

    // Auto cadence keeps full 60 FPS while cool/warm (< 42.5 C), steps gently to a panel-aligned
    // cadence (40 FPS 3:1 @ 120 Hz, 45 FPS 2:1 @ 90 Hz) at sustained >= 42.5 C BEFORE HyperOS
    // throttles Adreno/Big clocks down to ~18 FPS at 43.9 C, and engages native GPU 30 FPS
    // (D3DPRESENT_INTERVAL_TWO) at sustained >= 44.0 C or SEVERE thermal. On 60 Hz panels, skips
    // non-divisor 40 FPS software sleep_until judder and stays at 60 until tier 2 (30 FPS).
    static final class AutoCadence {
        private int heatTier = 0; // 0: cool (<42.5C -> 60), 1: warm (>=42.5C -> panel-aligned), 2: hot (>=44.0C -> 30)
        private int warmSamples = 0;
        private int hotSamples = 0;

        void batterySample(int tenths) {
            if (tenths <= 0) return;
            if (heatTier < 2) {
                if (tenths >= 450) {
                    heatTier = 2;
                    warmSamples = 0;
                    hotSamples = 0;
                } else if (tenths >= 440) {
                    hotSamples++;
                    if (hotSamples >= 2) {
                        heatTier = 2;
                        warmSamples = 0;
                        hotSamples = 0;
                    }
                } else {
                    hotSamples = 0;
                }
            } else if (tenths <= 425) {
                heatTier = 1;
                warmSamples = 0;
                hotSamples = 0;
            }
            if (heatTier == 0) {
                if (tenths >= 435) {
                    heatTier = 1;
                    warmSamples = 0;
                } else if (tenths >= 425) {
                    warmSamples++;
                    if (warmSamples >= 2) {
                        heatTier = 1;
                        warmSamples = 0;
                    }
                } else {
                    warmSamples = 0;
                }
            } else if (heatTier == 1 && tenths <= 408) {
                heatTier = 0;
                warmSamples = 0;
                hotSamples = 0;
            }
        }

        void resetWindow() {
            // Kept for call-site compatibility; no aggressive 4-second load-drop throttle.
        }

        boolean isHot() {
            return heatTier >= 2;
        }

        int target(int mode, int thermal, float hz) {
            int ceiling = effectiveFpsLimit(mode, thermal, hz);
            if (mode != FPS_MODE_AUTO) {
                return ceiling;
            }
            if (heatTier >= 2) return Math.min(ceiling, 30);
            if (heatTier == 1) {
                // Only use software-paced intermediate caps when evenly divisible by the panel rate.
                if (hz >= 100f) return Math.min(ceiling, 40);
                if (hz >= 82f) return Math.min(ceiling, 45);
            }
            return ceiling;
        }

        void sample(long now, long frames, long fastFrames) {
            // Deliberately no-op: never clamp 45-58 FPS exploration/combat while cool.
        }
    }

    static float preferredDisplayRefreshHz(int fpsMode) {
        if (fpsMode == FPS_MODE_30) return 60f;
        if (fpsMode == FPS_MODE_45) return 90f;
        // Request 120 Hz for Auto, 40 FPS, and 60 Max (falls back cleanly to 60 Hz on 60 Hz panels):
        // 8.33 ms SurfaceFlinger presentation slots halve VSync miss penalties.
        return 120f;
    }

    static int sessionOutputShortEdge(int setting, int batteryTenthsCelsius, boolean severeThermal) {
        int preferred = outputShortEdge(setting);
        // Trim 1080p -> 720p when battery is warm (>= 41.0 C) or severe thermal so Adreno
        // stays below HyperOS thermal throttling thresholds without blurring below 720p.
        int limit = (severeThermal || batteryTenthsCelsius >= 410) ? 720 : 0;
        if (limit == 0) return preferred;
        return preferred == 0 ? limit : Math.min(preferred, limit);
    }

    // Compare counts over a common monotonic time window, including stalls.
    // The slowest sample is a window average, not the slowest individual frame.
    static final class FrameStats {
        private final long[] frames = new long[30];
        private final long[] durations = new long[30];
        private long lastCount, lastMs, totalFrames, totalMs;
        private int next, size;
        private boolean started;

        void reset() {
            started = false;
            next = size = 0;
            totalFrames = totalMs = 0;
        }

        float sample(long count, long nowMs) {
            if (!started || count < lastCount || nowMs <= lastMs) {
                reset();
                started = true;
                lastCount = count;
                lastMs = nowMs;
                return -1;
            }
            long delta = count - lastCount;
            long elapsed = nowMs - lastMs;
            lastMs = nowMs;
            lastCount = count;
            // A first partial window includes engine startup before the first frame.
            if (count == delta) return -1;
            if (size == frames.length) {
                totalFrames -= frames[next];
                totalMs -= durations[next];
            } else {
                size++;
            }
            frames[next] = delta;
            durations[next] = elapsed;
            next = (next + 1) % frames.length;
            totalFrames += delta;
            totalMs += elapsed;
            return delta * 1000f / elapsed;
        }

        int seconds() { return Math.round(totalMs / 1000f); }
        float average() { return totalMs == 0 ? 0 : totalFrames * 1000f / totalMs; }
        float lowest() {
            float min = Float.MAX_VALUE;
            for (int i = 0; i < size; i++) min = Math.min(min, frames[i] * 1000f / durations[i]);
            return size == 0 ? 0 : min;
        }
    }

    static float clampOffset(float requested, float lower, float upper) {
        return lower > upper ? (lower + upper) / 2f : Math.max(lower, Math.min(upper, requested));
    }

    static int outputShortEdge(int resolutionSetting) {
        switch (resolutionSetting) {
            case 1: return 1080;
            case 2: return 0; // Match the window.
            case 3: return 540;
            case 4: return 360;
            default: return 720;
        }
    }
}
