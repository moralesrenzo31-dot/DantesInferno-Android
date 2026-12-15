package com.dantesinferno.game;

import android.Manifest;
import android.app.AlertDialog;
import android.app.GameManager;
import android.app.GameState;
import android.content.Context;
import android.content.BroadcastReceiver;
import android.content.IntentFilter;
import android.os.BatteryManager;
import android.hardware.display.DisplayManager;
import android.media.AudioManager;
import android.os.Handler;
import android.os.Looper;
import org.libsdl.app.SDLSurface;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.PowerManager;
import android.provider.Settings;
import android.util.Log;
import android.view.Display;
import android.view.KeyEvent;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.Surface;
import android.view.WindowManager;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;

import java.io.File;

/**
 * Main Game Activity for Dante's Inferno on Android.
 * Extends SDLActivity to manage Vulkan presentation, audio, lifecycle,
 * and overlay the Virtual Controller layout directly on top of the game view.
 */
public class MainActivity extends SDLActivity {

    private static final String TAG = "DantesInferno";
    private static final int REQUEST_STORAGE_PERMISSION = 1001;
    private static final int REQUEST_FOLDER_PICKER = 1002;

    public static final String PREF_NAME = "dantes_settings";

    private static volatile MainActivity sActiveSession = null;

    // Dedicated single-threaded FIFO executor for nativeSetPaused() so AudioSystem::Pause() /
    // XmaDecoder::Pause() stay strictly ordered without ever blocking the Android UI thread (ANR).
    private static final java.util.concurrent.ExecutorService sPauseExecutor =
        java.util.concurrent.Executors.newSingleThreadExecutor(r -> {
            Thread t = new Thread(r, "DantesPauseWorker");
            t.setDaemon(true);
            return t;
        });

    // Read and written only by the serial audio worker.
    private Boolean lastAudioPause;

    private void setNativePausedAsync(final boolean paused) {
        mGamePaused = paused;
        mDisplayHandler.removeCallbacks(mLoadCheck);
        mCadence.resetWindow();
        if (!paused && mGameResumed && mConfiguredFpsMode == GamePerformance.FPS_MODE_AUTO) {
            mDisplayHandler.post(mLoadCheck);
        }
        applyAndroidGameState(!paused);
        updateDynamicGpuTurbo(mThermalStatus);
        try {
            sPauseExecutor.execute(() -> {
                try {
                    if (lastAudioPause != null && lastAudioPause == paused) return;
                    nativeSetPaused(paused);
                    lastAudioPause = paused;
                } catch (Throwable ignored) {}
            });
        } catch (Throwable ignored) {}
    }

    private void applyAndroidGameState(boolean activeGameplay) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            try {
                GameManager gm = getSystemService(GameManager.class);
                if (gm != null) {
                    int mode = activeGameplay
                            ? GameState.MODE_GAMEPLAY_UNINTERRUPTIBLE
                            : GameState.MODE_NONE;
                    gm.setGameState(new GameState(false, mode));
                }
            } catch (Throwable t) {
                Log.w(TAG, "GameManager.setGameState skipped: " + t.getMessage());
            }
        }
    }

    private VirtualControllerLayout mVirtualController;
    private float mRequestedHz;
    private float mReportedHz;
    private int mSessionEdge;
    private final Handler mDisplayHandler = new Handler(Looper.getMainLooper());
    private DisplayManager mDisplayManager;
    private final GamePerformance.AutoCadence mCadence = new GamePerformance.AutoCadence();
    private final Runnable mReadRefresh = () -> {
        if (mDisplayManager == null || !hasWindowFocus()) return;
        Display display = getWindow().getDecorView().getDisplay();
        if (display == null) return;
        float hz = display.getRefreshRate();
        if (hz != mReportedHz) {
            mCadence.resetWindow();
            mReportedHz = hz;
            Log.i(TAG, "Display requested=" + mRequestedHz + " Hz, reported=" + hz + " Hz");
        }
        applyFpsLimit(currentThermalStatus());
    };
    private final DisplayManager.DisplayListener mDisplayListener = new DisplayManager.DisplayListener() {
        @Override public void onDisplayAdded(int id) {}
        @Override public void onDisplayRemoved(int id) {}
        @Override public void onDisplayChanged(int id) {
            Display display = getWindow().getDecorView().getDisplay();
            if (display != null && display.getDisplayId() == id) scheduleRefreshCheck();
        }
    };

    private void scheduleRefreshCheck() {
        // Ignore transient mode switches during focus or surface changes.
        mDisplayHandler.removeCallbacks(mReadRefresh);
        mDisplayHandler.postDelayed(mReadRefresh, 700L);
    }

    private float mLastSurfaceRate = Float.NaN;
    private int mLastSelectedModeFpsConfig = -1;
    private int mLastSelectedDisplayId = -1;
    private PowerManager mThermalPowerManager;
    private Object mThermalListener;
    private int mConfiguredFpsMode = GamePerformance.FPS_MODE_AUTO;
    private int mLastAppliedFpsCap = -1;
    private int mThermalStatus;
    private boolean mGameResumed, mGamePaused;
    private boolean mPendingLiveSettingsRefresh = false;
    private boolean mTurnipActive = false;
    private boolean mTurboConfigured = false;
    private Boolean mLastAppliedTurbo = null;
    private boolean mBatteryListening;
    private final BroadcastReceiver mBatteryMonitor = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            if (!mGameResumed || mConfiguredFpsMode != GamePerformance.FPS_MODE_AUTO ||
                    !Intent.ACTION_BATTERY_CHANGED.equals(intent.getAction())) return;
            mCadence.batterySample(intent.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, -1));
            if (!mGamePaused) applyFpsLimit(mThermalStatus);
        }
    };

    private void watchBatteryForAuto() {
        if (mBatteryListening || mConfiguredFpsMode != GamePerformance.FPS_MODE_AUTO) return;
        try {
            IntentFilter updates = new IntentFilter(Intent.ACTION_BATTERY_CHANGED);
            if (Build.VERSION.SDK_INT >= 33) {
                registerReceiver(mBatteryMonitor, updates, Context.RECEIVER_NOT_EXPORTED);
            } else {
                registerReceiver(mBatteryMonitor, updates);
            }
            mBatteryListening = true;
        } catch (SecurityException ex) {
            Log.w(TAG, "Battery reports unavailable, using thermal status", ex);
        }
    }
    private final Runnable mLoadCheck = new Runnable() {
        @Override public void run() {
            if (!mGameResumed || mGamePaused || mConfiguredFpsMode != GamePerformance.FPS_MODE_AUTO) return;
            if (GamePerformance.effectiveFpsLimit(mConfiguredFpsMode, mThermalStatus, mReportedHz) == 60) {
                mCadence.sample(android.os.SystemClock.elapsedRealtime(),
                        nativeGetGuestFrameCount(), nativeGetFastFrames());
                applyFpsLimit(mThermalStatus);
            } else {
                mCadence.resetWindow();
            }
            mDisplayHandler.postDelayed(this, 2000L);
        }
    };

    static int activeSessionEdge() {
        return isSessionActive() ? sActiveSession.mSessionEdge : -1;
    }

    public static boolean isSessionActive() {
        return sActiveSession != null && !sActiveSession.isFinishing() && !sActiveSession.isDestroyed();
    }

    // Native JNI bridge
    public static native void setGameRootEnv(String path);
    public static native void setConfigDirEnv(String path);
    public static native void nativeOnIsoPicked(String path);
    public static native void nativeSetDriverConfig(String driverDir, String driverName, String hookLibDir, boolean useTurnip, boolean enableTurbo, boolean disableDebug, boolean a6xxCompat);
    public static native void nativeSetGpuTurbo(boolean enable);
    public static native void nativeSetGraphicsConfig(int resScale, boolean vsync, String presentEffect, boolean asyncShaders, int pipelineThreads, int presentMode, int anisotropic);
    public static native void nativeSetExtendedConfig(int perfProfile, int userLanguage, double ultrawideAspect, boolean fifoRelaxed, int fpsLimit);
    public static native void nativeSetFpsLimit(int fpsLimit);
    public static native void nativeSetPaused(boolean paused);
    public static native void nativeOnSurfaceDestroyedSync();
    public static native void nativeOnSurfaceReady();
    public static native void nativeApplyLiveSettings(String presentEffect, int anisotropic, double ultrawideAspect);
    public static native long nativeGetGuestFrameCount();
    public static native long nativeGetFastFrames();
    public static native float nativeGetEngineFps();
    public static native float nativeGetEngineFrametime();

    @Override
    protected String[] getLibraries() {
        // Load order matters. The SDK runtime (rexruntimerd) must be loaded before
        // the game library (dantes_inferno) which depends on it.
        // librexgpu-xenosrd.so is dlopen'd internally by rex::runtime at startup —
        // it must be present in the APK (ensured via CMake rex::gpu-xenos link) but
        // must NOT be listed here; System.loadLibrary() uses a different class-loader
        // namespace and will fail to find it, breaking the JNI resolver.
        return new String[] {
            "c++_shared",
            "rexruntimerd",
            "dantes_inferno"
        };
    }

    @Override
    protected String getMainFunction() {
        return "SDL_main";
    }

    @Override
    protected String getMainSharedObject() {
        return getApplicationInfo().nativeLibraryDir + "/libdantes_inferno.so";
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // Configure edge-to-edge display cutout before window creation
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
            getWindow().setAttributes(lp);
        } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }
        // Apply saved options before creating the SDL surface.
        GameConfigManager.ensureDriverPreferencesMigrated(this);
        mConfiguredFpsMode = GameConfigManager.getFpsLimitIdx(this);
        selectDisplayMode();

        super.onCreate(savedInstanceState);
        sActiveSession = this;
        setVolumeControlStream(AudioManager.STREAM_MUSIC);

        // Force landscape sensor orientation
        setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);

        // Keep screen on during gameplay
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        // Immersive sticky fullscreen
        applyImmersiveStickyMode();

        // Do NOT enable Android Sustained Performance Mode: on Snapdragon/HyperOS it instructs
        // the thermal HAL to cap CPU/GPU clocks to ~50% ceiling immediately (causing ~16 FPS cap).
        // Thermal headroom is preserved instead via event-driven WaitMultiple, 60 FPS pacing,
        // and disabling full-res FXAA compute passes.

        // Request minimal post-processing (ALLM / Game Mode) on supported displays
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            getWindow().setPreferMinimalPostProcessing(true);
        }

        // Configure AdrenoTools Turnip / System GPU Driver
        initDriverConfiguration();

        // Register adaptive thermal guard (Android 10+): smoothly lowers FPS cap BEFORE
        // HyperOS/Android throttles Big/Prime cores down to ~768 MHz (eliminates 60->20 FPS cliffs).
        registerThermalGuard();

        // Consume ISO if passed from TitleActivity
        String extraIso = getIntent().getStringExtra(GameConfigManager.EXTRA_ISO_PATH);
        if (extraIso != null && !extraIso.isEmpty()) {
            Log.i(TAG, "Consuming pending ISO from Intent extra: " + extraIso);
            nativeOnIsoPicked(extraIso);
        }

        // Check storage permissions and locate game files
        checkStoragePermissions();

        // Attach Windroid-style Virtual Controller on-screen overlay
        setupVirtualController();
    }

    private void initDriverConfiguration() {
        File customDriverDir = GameConfigManager.getCustomDriverDir(this);
        String hookLibDir = getApplicationInfo().nativeLibraryDir;
        SharedPreferences prefs = getSharedPreferences(PREF_NAME, MODE_PRIVATE);

        boolean useTurnip = prefs.getBoolean(GameConfigManager.PREF_USE_TURNIP, false);
        boolean turbo = GameConfigManager.isTurboEnabled(this);
        String driverName = GameConfigManager.getDriverName(this);

        File driverFile = new File(customDriverDir, driverName);
        if ((!driverFile.exists() || (GameConfigManager.isA6xxCompatEnabled(this) && driverName.contains("07"))) && customDriverDir.exists()) {
            String bestDriver = GameConfigManager.resolveBestDriverFileName(this, customDriverDir, null);
            if (bestDriver != null) {
                driverName = bestDriver;
                driverFile = new File(customDriverDir, driverName);
                prefs.edit().putString(GameConfigManager.PREF_DRIVER_NAME, driverName).apply();
            }
        }

        boolean disableDebug = GameConfigManager.isDisableDebug(this);
        boolean a6xxCompat = GameConfigManager.isA6xxCompatEnabled(this);
        boolean hasCustomDriver = driverFile.exists();

        if (useTurnip && hasCustomDriver && a6xxCompat) {
            try {
                // Keep GMEM tiling active for FBO attachment resolves; do not force sysmem.
                android.system.Os.setenv("TU_DEBUG", "noubwc,nolrz", true);
                Log.i(TAG, "Early Os.setenv applied: TU_DEBUG=noubwc,nolrz");
            } catch (Throwable t) {
                Log.w(TAG, "Failed to apply Os.setenv: " + t.getMessage());
            }
        }

        if (useTurnip && hasCustomDriver) {
            Log.i(TAG, "Configuring AdrenoTools Turnip driver: dir=" + customDriverDir.getAbsolutePath() + ", name=" + driverName + ", turbo=" + turbo + ", a6xxCompat=" + a6xxCompat);
            mTurnipActive = true;
            mTurboConfigured = turbo;
            mLastAppliedTurbo = turbo;
            GameConfigManager.markTurnipLaunchInProgress(this, true);
            nativeSetDriverConfig(customDriverDir.getAbsolutePath(), driverName, hookLibDir, true, turbo, disableDebug, a6xxCompat);

            // Reset the crash recovery flag once the activity is running and past Vulkan initialization,
            // so subsequent normal launches don't falsely believe Turnip crashed.
            if (getWindow() != null) {
                View decor = getWindow().getDecorView();
                if (decor != null) {
                    decor.postDelayed(() -> {
                        GameConfigManager.markTurnipLaunchInProgress(MainActivity.this, false);
                        Log.i(TAG, "Turnip initialization completed safely; in-flight flag cleared.");
                    }, 5000);
                }
            }
        } else {
            Log.i(TAG, "Configuring System Vulkan driver");
            mTurnipActive = false;
            mTurboConfigured = false;
            mLastAppliedTurbo = false;
            GameConfigManager.markTurnipLaunchInProgress(this, false);
            nativeSetDriverConfig("", "", hookLibDir, false, false, disableDebug, false);
        }

        // Apply graphics, upscaler, and Vulkan settings
        File storageDir = GameConfigManager.getStorageDir(this);
        if (storageDir != null) {
            setConfigDirEnv(storageDir.getAbsolutePath());
        }
        GameConfigManager.saveTomlConfig(this);
        int resScale = 1;
        boolean vsync = true;
        String presentEffect = GameConfigManager.getPresentEffectString(this);
        boolean asyncShaders = GameConfigManager.isAsyncShadersEnabled(this);
        int pipelineThreads = GameConfigManager.getPipelineThreadsValue(this);
        int presentMode = GameConfigManager.getVulkanPresentModeIdx(this);
        int anisotropic = GameConfigManager.getAnisotropicValue(this);

        Log.i(TAG, String.format("Applying graphics config: resScale=%d, vsync=%b, effect=%s, asyncShaders=%b, threads=%d, presentMode=%d, aniso=%d",
            resScale, vsync, presentEffect, asyncShaders, pipelineThreads, presentMode, anisotropic));

        nativeSetGraphicsConfig(resScale, vsync, presentEffect, asyncShaders, pipelineThreads, presentMode, anisotropic);

        int perfProfile = GameConfigManager.getPerfProfileIdx(this);
        int userLanguage = GameConfigManager.resolveXboxLanguageId(this);
        double ultrawideAspect = 0.0;
        if (GameConfigManager.getAspectRatioIdx(this) == 0) {
            android.util.DisplayMetrics dm = new android.util.DisplayMetrics();
            getWindowManager().getDefaultDisplay().getRealMetrics(dm);
            double w = Math.max(dm.widthPixels, dm.heightPixels);
            double h = Math.max(1.0, Math.min(dm.widthPixels, dm.heightPixels));
            double physicalAspect = w / h;
            ultrawideAspect = (physicalAspect > 1.79) ? physicalAspect : 2.15;
        }
        boolean fifoRelaxed = (presentMode == 0);
        int initialThermalStatus = currentThermalStatus();
        mThermalStatus = initialThermalStatus;
        int initialFpsCap = mCadence.target(mConfiguredFpsMode, initialThermalStatus, mReportedHz);
        mLastAppliedFpsCap = initialFpsCap;
        Log.i(TAG, "ThermalGuard initial: mode=" + mConfiguredFpsMode + ", thermal=" + initialThermalStatus
                + ", requested=" + mRequestedHz + " Hz, reported=" + mReportedHz + " Hz -> cap=" + initialFpsCap + " FPS");
        nativeSetExtendedConfig(perfProfile, userLanguage, ultrawideAspect, fifoRelaxed, initialFpsCap);
    }

    private int currentThermalStatus() {
        PowerManager power = getSystemService(PowerManager.class);
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && power != null
                ? power.getCurrentThermalStatus() : PowerManager.THERMAL_STATUS_NONE;
    }

    private void updateDynamicGpuTurbo(int thermalStatus) {
        if (!mTurnipActive || !mTurboConfigured) return;
        boolean wantTurbo = !mGamePaused
                && (thermalStatus < PowerManager.THERMAL_STATUS_SEVERE)
                && !mCadence.isHot();
        if (mLastAppliedTurbo != null && mLastAppliedTurbo == wantTurbo) return;
        try {
            nativeSetGpuTurbo(wantTurbo);
            mLastAppliedTurbo = wantTurbo;
        } catch (Throwable ignored) {}
    }

    private void applyFpsLimit(int thermalStatus) {
        if (mThermalStatus != thermalStatus) mCadence.resetWindow();
        mThermalStatus = thermalStatus;
        updateDynamicGpuTurbo(thermalStatus);
        int cap = mCadence.target(mConfiguredFpsMode, thermalStatus, mReportedHz);
        if (mLastAppliedFpsCap < 0 || cap == mLastAppliedFpsCap) return;
        nativeSetFpsLimit(cap);
        mLastAppliedFpsCap = cap;
        Log.i(TAG, "FPS limit: " + cap + ", thermal status: " + thermalStatus);
    }

    private void registerThermalGuard() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return;
        try {
            mThermalPowerManager = getSystemService(PowerManager.class);
            if (mThermalPowerManager == null) return;
            PowerManager.OnThermalStatusChangedListener listener = this::applyFpsLimit;
            mThermalListener = listener;
            mThermalPowerManager.addThermalStatusListener(listener);
        } catch (Throwable t) {
            Log.w(TAG, "registerThermalGuard failed gracefully: " + t.getMessage());
        }
    }

    private void unregisterThermalGuard() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && mThermalPowerManager != null && mThermalListener != null) {
            try {
                mThermalPowerManager.removeThermalStatusListener(
                    (PowerManager.OnThermalStatusChangedListener) mThermalListener);
            } catch (Throwable ignored) {}
            mThermalListener = null;
        }
    }


    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event != null) {
            int keyCode = event.getKeyCode();
            if (keyCode == KeyEvent.KEYCODE_VOLUME_UP ||
                    keyCode == KeyEvent.KEYCODE_VOLUME_DOWN ||
                    keyCode == KeyEvent.KEYCODE_VOLUME_MUTE) {
                if (event.getAction() == KeyEvent.ACTION_DOWN) {
                    try {
                        AudioManager am = getSystemService(AudioManager.class);
                        if (am != null) {
                            if (keyCode == KeyEvent.KEYCODE_VOLUME_UP) {
                                am.adjustStreamVolume(AudioManager.STREAM_MUSIC,
                                        AudioManager.ADJUST_RAISE, AudioManager.FLAG_SHOW_UI);
                            } else if (keyCode == KeyEvent.KEYCODE_VOLUME_DOWN) {
                                am.adjustStreamVolume(AudioManager.STREAM_MUSIC,
                                        AudioManager.ADJUST_LOWER, AudioManager.FLAG_SHOW_UI);
                            } else if (event.getRepeatCount() == 0) {
                                am.adjustStreamVolume(AudioManager.STREAM_MUSIC,
                                        AudioManager.ADJUST_TOGGLE_MUTE, AudioManager.FLAG_SHOW_UI);
                            }
                        }
                    } catch (Throwable ignored) {}
                }
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (!hasFocus) {
            if (mVirtualController != null) {
                mVirtualController.releaseAllInputs();
            }
            return;
        }
        applyImmersiveStickyMode();
        // Avoid thrashing display mode & Surface.setFrameRate on transient overlays
        // (such as HyperOS volume slider or notification shade) when already configured.
        if (mRequestedHz <= 0f || Float.isNaN(mLastSurfaceRate)) {
            selectDisplayMode();
            applySurfaceFrameRate();
            scheduleRefreshCheck();
        }
    }

    private void applySurfaceFrameRate() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && mSurface != null) {
            try {
                Surface s = mSurface.getHolder().getSurface();
                if (s != null && s.isValid()) {
                    // Match the panel refresh rate (never pass 30.0f or FIXED_SOURCE, which
                    // causes SurfaceFlinger 30 Hz dequeue stalls and HyperOS PowerHAL/ADPF
                    // 30 FPS downclocking).
                    float surfaceRate = mRequestedHz;
                    if (surfaceRate == mLastSurfaceRate) return;
                    s.setFrameRate(surfaceRate, Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
                    mLastSurfaceRate = surfaceRate;
                    Log.i(TAG, "applySurfaceFrameRate: surface.setFrameRate(" + surfaceRate + " Hz, DEFAULT)");
                }
            } catch (Throwable t) {
                Log.w(TAG, "surface.setFrameRate failed: " + t.getMessage());
            }
        }
    }

    @Override
    protected SDLSurface createSDLSurface(Context context) {
        final int outputEdge = selectOutputEdge(context);
        mSessionEdge = outputEdge;
        Log.i(TAG, "Fixed output short edge for session: " + outputEdge);
        SDLSurface surface = new SDLSurface(context) {
            private int mLastFixedW = -1;
            private int mLastFixedH = -1;

            @Override
            public void surfaceCreated(android.view.SurfaceHolder holder) {
                // Reapply fixed session edge BEFORE super.surfaceCreated() notifies SDL/Vulkan
                // so HyperOS Android 15 BLAST never triggers a double swapchain recreation race.
                android.graphics.Rect frame = holder.getSurfaceFrame();
                if (mLastFixedW > 0 && mLastFixedH > 0 &&
                        (frame.width() != mLastFixedW || frame.height() != mLastFixedH)) {
                    holder.setFixedSize(mLastFixedW, mLastFixedH);
                }
                super.surfaceCreated(holder);
                mLastSurfaceRate = Float.NaN;
                if (hasWindowFocus()) applySurfaceFrameRate();
            }

            @Override
            public void surfaceChanged(android.view.SurfaceHolder holder, int format, int width, int height) {
                super.surfaceChanged(holder, format, width, height);
                if (mIsSurfaceReady) {
                    try {
                        nativeOnSurfaceReady();
                    } catch (Throwable ignored) {}
                }
            }

            @Override
            public void surfaceDestroyed(android.view.SurfaceHolder holder) {
                // Synchronously detach VulkanPresenter's VkSwapchainKHR/VkSurfaceKHR BEFORE
                // SDL/Android releases the ANativeWindow, preventing permanent SURFACE_LOST freeze
                // when returning from TitleActivity / SettingsActivity.
                try {
                    nativeOnSurfaceDestroyedSync();
                } catch (Throwable ignored) {}
                super.surfaceDestroyed(holder);
            }

            @Override
            protected void onSizeChanged(int w, int h, int oldW, int oldH) {
                super.onSizeChanged(w, h, oldW, oldH);
                int shortEdge = Math.min(w, h);
                if (outputEdge == 0 || shortEdge <= 0 || shortEdge <= outputEdge) {
                    if (mLastFixedW != 0 || mLastFixedH != 0) {
                        mLastFixedW = 0;
                        mLastFixedH = 0;
                        getHolder().setSizeFromLayout();
                    }
                    return;
                }
                float scale = (float) outputEdge / shortEdge;
                int bufferWidth = 2 * Math.max(1, Math.round(w * scale / 2));
                int bufferHeight = 2 * Math.max(1, Math.round(h * scale / 2));
                if (bufferWidth != mLastFixedW || bufferHeight != mLastFixedH) {
                    mLastFixedW = bufferWidth;
                    mLastFixedH = bufferHeight;
                    getHolder().setFixedSize(bufferWidth, bufferHeight);
                }
            }
        };
        // The compositor scales the game buffer. Keep the touch area at the full window size.
        surface.setLayoutParams(new android.widget.RelativeLayout.LayoutParams(
                android.view.ViewGroup.LayoutParams.MATCH_PARENT,
                android.view.ViewGroup.LayoutParams.MATCH_PARENT));
        return surface;
    }

    private int selectOutputEdge(Context context) {
        int setting = GameConfigManager.getResolutionScaleIdx(context);
        PowerManager power = context.getSystemService(PowerManager.class);
        boolean severe = Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && power != null
                && power.getCurrentThermalStatus() >= PowerManager.THERMAL_STATUS_SEVERE;
        Intent battery = null;
        if (getSharedPreferences(PREF_NAME, MODE_PRIVATE).getBoolean("battery_guard", false)) {
            battery = context.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        }
        int temperature = battery == null ? -1 : battery.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, -1);
        return GamePerformance.sessionOutputShortEdge(setting, temperature, severe);
    }

    private void applyImmersiveStickyMode() {
        Window window = getWindow();
        if (window == null) return;
        try {
            View decorView = window.getDecorView();
            if (decorView != null) {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    window.setDecorFitsSystemWindows(false);
                    WindowInsetsController controller = decorView.getWindowInsetsController();
                    if (controller != null) {
                        controller.hide(
                            WindowInsets.Type.statusBars() |
                            WindowInsets.Type.navigationBars()
                        );
                        controller.setSystemBarsBehavior(
                            WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                        );
                    }
                } else {
                    @SuppressWarnings("deprecation")
                    int flags = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                              | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                              | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                              | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                              | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                              | View.SYSTEM_UI_FLAG_FULLSCREEN;
                    decorView.setSystemUiVisibility(flags);
                }
            }
        } catch (Throwable t) {
            Log.w(TAG, "applyImmersiveStickyMode failed gracefully: " + t.getMessage());
        }
    }

    private void selectDisplayMode() {
        try {
            Display display;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                display = getDisplay();
            } else {
                @SuppressWarnings("deprecation")
                Display d = getWindowManager().getDefaultDisplay();
                display = d;
            }
            if (display == null) return;

            int displayId = display.getDisplayId();
            if (mLastSelectedDisplayId == displayId && mLastSelectedModeFpsConfig == mConfiguredFpsMode
                    && mRequestedHz > 0f) {
                return;
            }

            Display.Mode current = display.getMode();
            if (current == null) return;

            Display.Mode[] modes = display.getSupportedModes();
            if (modes == null) return;

            float desiredRate = GamePerformance.preferredDisplayRefreshHz(mConfiguredFpsMode);
            Display.Mode bestMode = findClosestDisplayMode(modes, current, desiredRate);
            if (bestMode == null && mConfiguredFpsMode == GamePerformance.FPS_MODE_45) {
                bestMode = findClosestDisplayMode(modes, current, 120f);
            }
            if (bestMode == null && desiredRate > 65.0f) {
                bestMode = findClosestDisplayMode(modes, current, 60.0f);
            }

            mReportedHz = display.getRefreshRate();
            mRequestedHz = bestMode == null ? current.getRefreshRate() : bestMode.getRefreshRate();
            mLastSelectedDisplayId = displayId;
            mLastSelectedModeFpsConfig = mConfiguredFpsMode;
            if (bestMode != null) {
                WindowManager.LayoutParams params = getWindow().getAttributes();
                if (params.preferredDisplayModeId == bestMode.getModeId()) {
                    return;
                }
                params.preferredDisplayModeId = bestMode.getModeId();
                params.preferredRefreshRate = bestMode.getRefreshRate();
                getWindow().setAttributes(params);
                Log.i(TAG, "Display request: " + bestMode.getRefreshRate() + " Hz mode (id=" + bestMode.getModeId() + ")");
            }
        } catch (Throwable t) {
            Log.w(TAG, "selectDisplayMode failed: " + t.getMessage());
        }
    }

    private static Display.Mode findClosestDisplayMode(Display.Mode[] modes, Display.Mode current, float targetHz) {
        Display.Mode best = null;
        float closest = 2.0f;
        for (Display.Mode mode : modes) {
            float distance = Math.abs(mode.getRefreshRate() - targetHz);
            if (mode.getPhysicalWidth() == current.getPhysicalWidth()
                    && mode.getPhysicalHeight() == current.getPhysicalHeight() && distance <= closest) {
                best = mode;
                closest = distance;
            }
        }
        return best;
    }

    private void setupVirtualController() {
        if (mLayout == null) return;
        Runnable attach = () -> {
            if (mVirtualController == null) {
                mVirtualController = new VirtualControllerLayout(this);
                mVirtualController.setHostCallback(new VirtualControllerLayout.HostCallback() {
                    @Override
                    public int sessionEdge() { return mSessionEdge; }
                    @Override public int sessionCap() { return mLastAppliedFpsCap; }

                    @Override
                    public void onPauseStateChanged(boolean paused) {
                        if (mVirtualController != null) {
                            mVirtualController.setFpsPollingActive(!paused);
                        }
                        setNativePausedAsync(paused);
                    }

                    @Override
                    public void onReturnToLauncherRequested() {
                        mPendingLiveSettingsRefresh = true;
                        Intent intent = new Intent(MainActivity.this, TitleActivity.class);
                        intent.addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT);
                        startActivity(intent);
                    }

                    @Override
                    public void onExitGameRequested() {
                        sActiveSession = null;
                        finish();
                    }
                });
                android.widget.RelativeLayout.LayoutParams lp = new android.widget.RelativeLayout.LayoutParams(
                    android.widget.RelativeLayout.LayoutParams.MATCH_PARENT,
                    android.widget.RelativeLayout.LayoutParams.MATCH_PARENT
                );
                mLayout.addView(mVirtualController, lp);
                Log.i(TAG, "Custom Dante's Inferno HUD attached successfully");
            } else {
                mVirtualController.refreshPreferences();
            }
        };
        if (Looper.myLooper() == Looper.getMainLooper()) {
            attach.run();
        } else {
            runOnUiThread(attach);
        }
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        // Coming back via FLAG_ACTIVITY_REORDER_TO_FRONT from TitleActivity: ensure surface reattaches.
        if (mSurface != null && mSurface.getHolder() != null && mSurface.getHolder().getSurface() != null
                && mSurface.getHolder().getSurface().isValid()) {
            try {
                nativeOnSurfaceReady();
            } catch (Throwable ignored) {}
        }
    }

    private void applyLiveSettingsFromPrefs() {
        try {
            GameConfigManager.saveTomlConfig(this);
            String effect = GameConfigManager.getPresentEffectString(this);
            int aniso = GameConfigManager.getAnisotropicValue(this);
            double ultrawideAspect = 0.0;
            if (GameConfigManager.getAspectRatioIdx(this) == 0) {
                android.util.DisplayMetrics dm = new android.util.DisplayMetrics();
                getWindowManager().getDefaultDisplay().getRealMetrics(dm);
                double w = Math.max(dm.widthPixels, dm.heightPixels);
                double h = Math.max(1.0, Math.min(dm.widthPixels, dm.heightPixels));
                double physicalAspect = w / h;
                ultrawideAspect = (physicalAspect > 1.79) ? physicalAspect : 2.15;
            }
            nativeApplyLiveSettings(effect, aniso, ultrawideAspect);
        } catch (Throwable t) {
            Log.w(TAG, "applyLiveSettingsFromPrefs skipped: " + t.getMessage());
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        mGameResumed = true;
        mConfiguredFpsMode = GameConfigManager.getFpsLimitIdx(this);
        mLastSelectedDisplayId = -1;
        mLastSurfaceRate = Float.NaN;
        watchBatteryForAuto();
        selectDisplayMode();
        applySurfaceFrameRate();
        if (mPendingLiveSettingsRefresh) {
            mPendingLiveSettingsRefresh = false;
            applyLiveSettingsFromPrefs();
        }
        applyFpsLimit(currentThermalStatus());
        if (mDisplayManager == null) {
            mDisplayManager = getSystemService(DisplayManager.class);
            if (mDisplayManager != null) mDisplayManager.registerDisplayListener(mDisplayListener, mDisplayHandler);
        }
        scheduleRefreshCheck();
        boolean paused = mVirtualController != null && mVirtualController.isPauseOverlayOpen();
        if (mVirtualController != null) {
            mVirtualController.refreshPreferences();
            mVirtualController.setFpsPollingActive(!paused);
        }
        setNativePausedAsync(paused);
    }

    @Override
    protected void onPause() {
        mGameResumed = false;
        if (mBatteryListening) {
            unregisterReceiver(mBatteryMonitor);
            mBatteryListening = false;
        }
        if (mDisplayManager != null) {
            mDisplayManager.unregisterDisplayListener(mDisplayListener);
            mDisplayManager = null;
        }
        mDisplayHandler.removeCallbacks(mReadRefresh);
        if (mVirtualController != null) {
            mVirtualController.releaseAllInputs();
            mVirtualController.setFpsPollingActive(false);
        }
        setNativePausedAsync(true);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        unregisterThermalGuard();
        if (sActiveSession == this) {
            sActiveSession = null;
        }
        super.onDestroy();
    }

    @Override
    public void onBackPressed() {
        if (mVirtualController != null) {
            mVirtualController.togglePauseOverlay();
            return;
        }
        super.onBackPressed();
    }

    private void checkStoragePermissions() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            if (!Environment.isExternalStorageManager()) {
                new AlertDialog.Builder(this)
                    .setTitle(R.string.storage_access_title)
                    .setMessage(R.string.storage_access_message_extracted)
                    .setPositiveButton(R.string.grant_btn, (dialog, which) -> {
                        try {
                            Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION);
                            intent.setData(Uri.parse("package:" + getPackageName()));
                            startActivityForResult(intent, REQUEST_STORAGE_PERMISSION);
                        } catch (Exception e) {
                            Intent intent = new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION);
                            startActivityForResult(intent, REQUEST_STORAGE_PERMISSION);
                        }
                    })
                    .setNegativeButton(R.string.cancel_btn, (dialog, which) -> {
                        Toast.makeText(this, R.string.permission_denied_msg, Toast.LENGTH_LONG).show() ;
                    })
                    .setCancelable(false)
                    .show();
                return;
            }
        } else {
            if (checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) != PackageManager.PERMISSION_GRANTED) {
                requestPermissions(
                    new String[]{Manifest.permission.READ_EXTERNAL_STORAGE, Manifest.permission.WRITE_EXTERNAL_STORAGE},
                    REQUEST_STORAGE_PERMISSION
                );
                return;
            }
        }

        locateGameData();
    }

    private void locateGameData() {
        File dir = GameConfigManager.getGameDir(this);
        File foundDir = (dir != null && new File(dir, "default.xex").exists()) ? dir : null;

        String extraIso = getIntent().getStringExtra(GameConfigManager.EXTRA_ISO_PATH);
        if (foundDir != null) {
            Log.i(TAG, "Found game data directory: " + foundDir.getAbsolutePath());
            setGameRootEnv(foundDir.getAbsolutePath());
        } else if (extraIso != null && !extraIso.isEmpty()) {
            File targetDir = new File(getExternalFilesDir(null), "game");
            Log.i(TAG, "No extracted game data yet; setting target game root for ISO installer: " + targetDir.getAbsolutePath());
            setGameRootEnv(targetDir.getAbsolutePath());
        } else {
            promptSelectGameDirectory();
        }
    }

    private void promptSelectGameDirectory() {
        new AlertDialog.Builder(this)
            .setTitle(R.string.game_files_title)
            .setMessage(R.string.game_files_message)
            .setPositiveButton(R.string.select_folder_btn, (dialog, which) -> {
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
                startActivityForResult(intent, REQUEST_FOLDER_PICKER);
            })
            .setNegativeButton(R.string.continue_btn, null)
            .setCancelable(false)
            .show();
    }

    @Override
    public void setRequestedOrientation(int requestedOrientation) {
        // Enforce sensor landscape and prevent SDL from triggering orientation changes or activity recreation
        super.setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQUEST_STORAGE_PERMISSION) {
            locateGameData();
        } else if (requestCode == REQUEST_FOLDER_PICKER && resultCode == RESULT_OK && data != null) {
            Uri uri = data.getData();
            if (uri != null) {
                String path = GameConfigManager.resolveTreeUriToPath(uri);
                if (path != null) {
                    GameConfigManager.saveCustomGamePath(this, path);
                    setGameRootEnv(path);
                    Toast.makeText(this, getString(R.string.folder_linked_success, path), Toast.LENGTH_SHORT).show();
                } else {
                    Toast.makeText(this, R.string.game_not_found, Toast.LENGTH_LONG).show();
                }
            }
        }
    }
}
