package com.dantesinferno.game;

import android.os.PowerManager;

final class GamePerformance {
    static final int TARGET_FPS = 60;

    static final int FPS_MODE_AUTO = 0;   // Full 60 FPS cool/moderate -> native GPU 30 FPS only on severe/critical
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
            case FPS_MODE_60_MAX:
            case FPS_MODE_AUTO:
            default:
                return 60;
        }
    }

    static int effectiveFpsLimit(int fpsMode, int thermalStatus) {
        switch (fpsMode) {
            case FPS_MODE_30:
                return 30;
            case FPS_MODE_60_MAX:
                return 60;
            case FPS_MODE_40:
                return (thermalStatus >= PowerManager.THERMAL_STATUS_CRITICAL) ? 30 : 40;
            case FPS_MODE_45:
                if (thermalStatus >= PowerManager.THERMAL_STATUS_CRITICAL) return 30;
                if (thermalStatus >= PowerManager.THERMAL_STATUS_SEVERE) return 40;
                return 45;
            case FPS_MODE_AUTO:
            default:
                // Stay at full 60 FPS (zero software sleep_until overhead, zero 45 FPS vs 60 Hz
                // VBlank beat cliff) through NONE and MODERATE thermal states; only engage native
                // GPU-side D3DPRESENT_INTERVAL_TWO (30 FPS, zero CPU sleep) under severe heat.
                if (thermalStatus >= PowerManager.THERMAL_STATUS_SEVERE) return 30;
                return 60;
        }
    }

    static float preferredDisplayRefreshHz(int fpsMode) {
        // Request 120 Hz on high-refresh Android displays (falls back to 60 Hz automatically):
        // 8.33 ms SurfaceFlinger cadence cuts present latency in half and divides cleanly for
        // 60 FPS (2:1), 40 FPS (3:1), and 30 FPS (4:1).
        return (fpsMode == FPS_MODE_30) ? 60.0f : 120.0f;
    }

    static int sessionOutputShortEdge(int setting, int batteryTenthsCelsius, boolean severeThermal) {
        int preferred = outputShortEdge(setting);
        // Only trim 1080p -> 720p when battery is genuinely hot (>= 42.5 C) or severe thermal;
        // never silently degrade mid-high / flagship presets down to blurry 540p/432p.
        int limit = (severeThermal || batteryTenthsCelsius >= 425) ? 720 : 0;
        if (limit == 0) return preferred;
        return preferred == 0 ? limit : Math.min(preferred, limit);
    }

    static int outputShortEdge(int resolutionSetting) {
        switch (resolutionSetting) {
            case 1: return 1080;
            case 2: return 0; // Match the window.
            case 3: return 540;
            default: return 720;
        }
    }
}
