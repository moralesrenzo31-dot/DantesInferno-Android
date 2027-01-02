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
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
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
    private static volatile String sLoadedEngineLib = null;
    private String mSelectedEngineLib = null;

    public static boolean isDifferentEngineLoaded(String targetLib) {
        return sLoadedEngineLib != null && targetLib != null && !sLoadedEngineLib.equals(targetLib);
    }

    public static boolean hasLaunchedEngineInProcess() {
        return sLoadedEngineLib != null;
    }

    private String resolveSelectedEngineLib() {
        if (mSelectedEngineLib != null) {
            return mSelectedEngineLib;
        }
        String extraIso = (getIntent() != null)
                ? getIntent().getStringExtra(GameConfigManager.EXTRA_ISO_PATH) : null;
        XexInspector.Result res;
        if (extraIso != null && !extraIso.isEmpty()) {
            res = XexInspector.inspectIsoPath(extraIso);
            Log.i(TAG, "Dual-engine ISO probe: lib=" + res.nativeLibraryName()
                    + " mode=" + res.mode + " (" + res.summary + ")");
        } else {
            File gameDir = GameConfigManager.getGameDir(this);
            res = XexInspector.prepareDirectoryForLaunch(gameDir);
            Log.i(TAG, "Dual-engine dir probe (" + gameDir.getAbsolutePath() + "): lib="
                    + res.nativeLibraryName() + " mode=" + res.mode + " (" + res.summary + ")");
        }
        String chosen = res.nativeLibraryName();
        File soFile = new File(getApplicationInfo().nativeLibraryDir, "lib" + chosen + ".so");
        if (!soFile.isFile()) {
            Log.w(TAG, "Requested engine library " + soFile.getName() + " missing; falling back to " + XexInspector.LIB_BASE);
            chosen = XexInspector.LIB_BASE;
        }
        try {
            android.system.Os.setenv("DANTES_XEX_PROBE",
                    "lib=" + chosen + " mode=" + res.mode + " (" + res.summary + ")", true);
        } catch (Throwable ignored) {}
        mSelectedEngineLib = chosen;
        sLoadedEngineLib = chosen;
        return mSelectedEngineLib;
    }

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
        mCadence.resetWindow();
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
    private String mSessionId;
    private int padSignals;
    private RendererSession rendererSession;

    static int activeRenderer() {
        MainActivity a = sActiveSession;
        return a != null && !a.isFinishing() && a.rendererSession != null ? a.rendererSession.actual : -1;
    }

    private int configuredFpsMode() {
        return rendererSession.safe ? GamePerformance.FPS_MODE_30 : GameConfigManager.getFpsLimitIdx(this);
    }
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
    private boolean mInitialResume = true;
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

    static int activeSessionEdge() {
        return isSessionActive() ? sActiveSession.mSessionEdge : -1;
    }

    public static boolean isSessionActive() {
        return sActiveSession != null && !sActiveSession.isFinishing() && !sActiveSession.isDestroyed();
    }

    // Native JNI bridge
    public static native void setGameRootEnv(String path);
    public static native void setConfigDirEnv(String path);
    public static native void setInternalFilesDirEnv(String path);
    public static native void nativeOnIsoPicked(String path);
    public static native void nativeSetDriverConfig(String driverDir, String driverName, String hookLibDir, boolean useTurnip, boolean enableTurbo, boolean disableDebug, boolean a6xxCompat, boolean nonAdreno);
    public static native void nativeSetGpuTurbo(boolean enable);
    public static native void nativeSetNativeRenderer(boolean enabled);
    public static native void nativeSetLowEndEffects(boolean enabled);
    public static native void nativeSetOutputEdge(int edge, boolean reduce540, boolean rescue);
    public static native void nativeSetGraphicsConfig(int resScale, boolean vsync, String presentEffect, boolean asyncShaders, int pipelineThreads, int presentMode, int anisotropic);
    public static native void nativeSetExtendedConfig(int perfProfile, int userLanguage, double ultrawideAspect, boolean fifoRelaxed, int fpsLimit, boolean fill43);
    public static native void nativeSetFpsLimit(int fpsLimit);
    public static native void nativeSetPaused(boolean paused);
    public static native void nativeOnSurfaceDestroyedSync();
    public static native void nativeOnSurfaceReady();
    public static native void nativeApplyLiveSettings(String presentEffect, int anisotropic, double ultrawideAspect, boolean fill43);
    public static native void nativeGetIsoProgress(long[] out);
    public static native String nativeGetLastBootError();
    public static native long nativeGetGuestFrameCount();
    private static native long nativePresentedState();
    public static native long nativeGetFastFrames();
    public static native int nativeGetHudSceneMode();
    static native long nativeMenuSnapshot();
    static native boolean nativeMenuRequest(long stamp, int row);
    public static native float nativeGetEngineFps();
    public static native float nativeGetEngineFrametime();

    private android.widget.FrameLayout mIsoOverlay;
    private android.widget.TextView mIsoProgressText;
    private android.widget.ProgressBar mIsoProgressBar;
    private final long[] mIsoProgressBuf = new long[3];
    private final Runnable mIsoProgressPoller = new Runnable() {
        @Override
        public void run() {
            if (isFinishing() || isDestroyed()) return;
            try {
                nativeGetIsoProgress(mIsoProgressBuf);
                boolean active = mIsoProgressBuf[0] != 0;
                long copied = mIsoProgressBuf[1];
                long total = mIsoProgressBuf[2];
                if (active) {
                    showIsoProgressOverlay(copied, total);
                    mDisplayHandler.postDelayed(this, 400L);
                    return;
                }
                hideIsoProgressOverlay();
                if (nativeGetGuestFrameCount() == 0) {
                    // Continue polling briefly until first game frame renders (covers ISO start latency).
                    mDisplayHandler.postDelayed(this, 600L);
                }
            } catch (Throwable ignored) {}
        }
    };

    private void showIsoProgressOverlay(long copiedBytes, long totalBytes) {
        if (mLayout == null) return;
        if (mIsoOverlay == null) {
            mIsoOverlay = new android.widget.FrameLayout(this);
            mIsoOverlay.setBackgroundColor(0xEE0D0B0A);
            android.widget.LinearLayout box = new android.widget.LinearLayout(this);
            box.setOrientation(android.widget.LinearLayout.VERTICAL);
            box.setGravity(android.view.Gravity.CENTER);
            int pad = (int) (24 * getResources().getDisplayMetrics().density);
            box.setPadding(pad, pad, pad, pad);

            mIsoProgressText = new android.widget.TextView(this);
            mIsoProgressText.setTextColor(0xFFF6E9D3);
            mIsoProgressText.setTextSize(16f);
            mIsoProgressText.setGravity(android.view.Gravity.CENTER);
            box.addView(mIsoProgressText);

            mIsoProgressBar = new android.widget.ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
            mIsoProgressBar.setMax(100);
            android.widget.LinearLayout.LayoutParams barLp = new android.widget.LinearLayout.LayoutParams(
                    (int) (320 * getResources().getDisplayMetrics().density),
                    android.widget.LinearLayout.LayoutParams.WRAP_CONTENT);
            barLp.topMargin = (int) (14 * getResources().getDisplayMetrics().density);
            box.addView(mIsoProgressBar, barLp);

            android.widget.FrameLayout.LayoutParams boxLp = new android.widget.FrameLayout.LayoutParams(
                    android.widget.FrameLayout.LayoutParams.WRAP_CONTENT,
                    android.widget.FrameLayout.LayoutParams.WRAP_CONTENT,
                    android.view.Gravity.CENTER);
            mIsoOverlay.addView(box, boxLp);
            mLayout.addView(mIsoOverlay, new android.widget.RelativeLayout.LayoutParams(
                    android.view.ViewGroup.LayoutParams.MATCH_PARENT,
                    android.view.ViewGroup.LayoutParams.MATCH_PARENT));
        }
        mIsoOverlay.setVisibility(View.VISIBLE);
        mIsoOverlay.bringToFront();
        if (totalBytes > 0) {
            int pct = (int) Math.min(100L, (copiedBytes * 100L) / totalBytes);
            mIsoProgressBar.setIndeterminate(false);
            mIsoProgressBar.setProgress(pct);
            mIsoProgressText.setText(String.format(java.util.Locale.US,
                    "Extracting Dante's Inferno ISO... %d%% (%.2f / %.2f GB)",
                    pct, copiedBytes / (1024.0 * 1024.0 * 1024.0), totalBytes / (1024.0 * 1024.0 * 1024.0)));
        } else {
            mIsoProgressBar.setIndeterminate(true);
            mIsoProgressText.setText("Preparing Dante's Inferno ISO extraction...");
        }
    }

    private void hideIsoProgressOverlay() {
        if (mIsoOverlay != null && mIsoOverlay.getVisibility() == View.VISIBLE) {
            mIsoOverlay.setVisibility(View.GONE);
        }
    }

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
            resolveSelectedEngineLib()
        };
    }

    @Override
    protected String getMainFunction() {
        return "SDL_main";
    }

    @Override
    protected String getMainSharedObject() {
        return getApplicationInfo().nativeLibraryDir + "/lib" + resolveSelectedEngineLib() + ".so";
    }

    @Override
    protected void attachBaseContext(Context newBase) {
        super.attachBaseContext(LocaleHelper.wrap(newBase));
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
        // Run before SDL loads the selected engine and before legacy cache migration.
        if (sActiveSession == null) prepareGraphicsCaches();
        mSessionId = String.format(java.util.Locale.US, "%08x", new java.security.SecureRandom().nextInt());
        try {
            android.system.Os.setenv("DANTES_SESSION_ID", mSessionId, true);
        } catch (Throwable ignored) {}
        // Apply saved options before creating the SDL surface.
        GameConfigManager.ensureDriverPreferencesMigrated(this);
        String iso = getIntent().getStringExtra(GameConfigManager.EXTRA_ISO_PATH);
        rendererSession = new RendererSession(this, resolveSelectedEngineLib(), iso != null && !iso.isEmpty());
        try {
            android.system.Os.setenv("DANTES_REQUESTED_RENDERER",
                    RendererSession.modeCode(rendererSession.requestedMode), true);
        } catch (Throwable ignored) {}
        rendererSession.arm();
        mConfiguredFpsMode = configuredFpsMode();
        selectDisplayMode();

        super.onCreate(savedInstanceState);
        sActiveSession = this;
        getSharedPreferences(PREF_NAME, MODE_PRIVATE)
                .edit()
                .putLong("last_played_epoch_ms", System.currentTimeMillis())
                .putInt("pad_signals", 0)
                .putString("pad_session", mSessionId)
                .apply();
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
            showIsoProgressOverlay(0, 0);
            mDisplayHandler.postDelayed(mIsoProgressPoller, 350L);
        }

        // Check storage permissions and locate game files
        checkStoragePermissions();

        // Attach Windroid-style Virtual Controller on-screen overlay
        setupVirtualController();
    }

    private static final String XENOS_PENDING = "pending_system_xenos_30";
    private int installedBuildCode;
    private String cacheStatus = "session";
    private void prepareGraphicsCaches() {
        try {
            android.content.pm.PackageInfo packageInfo = getPackageManager().getPackageInfo(getPackageName(), 0);
            installedBuildCode = packageInfo.versionCode;
            final long updated = packageInfo.lastUpdateTime;
            if (updated <= 0) return;
            // Handles replacement APKs with the same versionCode as well as OS updates.
            final String epoch = updated + "/" + Build.FINGERPRINT;
            SharedPreferences prefs = getSharedPreferences(PREF_NAME, MODE_PRIVATE);
            boolean changed = !epoch.equals(prefs.getString("gpu_epoch_v1", null));
            int ready = changed ? 0 : prefs.getInt("gpu_ready_v1", 0);
            if (ready == GraphicsCacheEpoch.ALL) {
                cacheStatus = "epoch-current";
                return;
            }
            GraphicsCacheEpoch.Result result = GraphicsCacheEpoch.prepare(
                    getFilesDir(), getCacheDir(), ready);
            SharedPreferences.Editor progress = prefs.edit()
                    .putString("gpu_epoch_v1", epoch).putInt("gpu_ready_v1", result.ready);
            if (changed) {
                progress.remove(XENOS_PENDING);
                RendererSession.clearAttempts(progress);
            }
            progress.apply();
            cacheStatus = (result.ready == GraphicsCacheEpoch.ALL ? "fresh" : "retry")
                    + "-" + result.moved;
            Log.i(TAG, "GPU cache migration " + cacheStatus);
            if (result.moved != 0) {
                Thread cleanup = new Thread(() -> {
                    android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_BACKGROUND);
                    GraphicsCacheEpoch.dispose(result);
                }, "RetiredGpuCaches");
                cleanup.start();
            }
        } catch (PackageManager.NameNotFoundException | RuntimeException e) {
            cacheStatus = "deferred";
            Log.w(TAG, "GPU cache check deferred", e);
        }
    }

    private boolean trackingXenos;
    private boolean mBootConfirmed;
    private final Runnable bootProgress = new Runnable() {
        @Override public void run() {
            if (isFinishing() || isDestroyed() || sActiveSession != MainActivity.this || mBootConfirmed) return;
            // While ISO extraction overlay is active, guest swaps have not started yet.
            if (mIsoOverlay != null && mIsoOverlay.getVisibility() == View.VISIBLE) {
                mDisplayHandler.postDelayed(this, 750L);
                return;
            }
            // An elapsed timer cannot tell an ISO install or a black screen from
            // a successful launch. Wait for actual guest swaps, then stop polling.
            long frames = nativeGetGuestFrameCount();
            long shown = nativePresentedState();
            if (frames >= 2 && Math.abs(shown) >= 2 && rendererSession.actual < 0) {
                rendererSession.presented(MainActivity.this, shown > 0);
                String engTag = XexInspector.LIB_TU2.equals(resolveSelectedEngineLib()) ? "TU2" : "BASE";
                GameExitReport.mark(MainActivity.this, mSessionId, engTag,
                        RendererSession.modeCode(rendererSession.requestedMode),
                        shown > 0, mTurnipActive, mSessionEdge,
                        GameConfigManager.getPerfProfileIdx(MainActivity.this));
                int msg = rendererSession.safe ? R.string.renderer_safe :
                        rendererSession.nativeMode != (shown > 0) ? R.string.renderer_fallback : R.string.renderer_active;
                Toast.makeText(MainActivity.this, getString(msg,
                        RendererSession.label(MainActivity.this, rendererSession.actual)), Toast.LENGTH_LONG).show();
                if (mTurnipActive) GameConfigManager.markTurnipLaunchInProgress(MainActivity.this, false);
            }
            if (frames >= 300 && Math.abs(shown) >= 60 && rendererSession.actual > 0) {
                rendererSession.confirmed();
                finishBootTracking();
            } else {
                mDisplayHandler.postDelayed(this, 750L);
            }
        }
    };

    private void finishBootTracking() {
        rendererSession.disarm();
        mDisplayHandler.removeCallbacks(bootProgress);
        mBootConfirmed = true;
        if (trackingXenos) {
            getSharedPreferences(PREF_NAME, MODE_PRIVATE).edit().remove(XENOS_PENDING).apply();
            trackingXenos = false;
        }
        if (mTurnipActive) {
            GameConfigManager.markTurnipLaunchInProgress(this, false);
        }
    }

    private void initDriverConfiguration() {
        File customDriverDir = GameConfigManager.getCustomDriverDir(this);
        String hookLibDir = getApplicationInfo().nativeLibraryDir;
        SharedPreferences prefs = getSharedPreferences(PREF_NAME, MODE_PRIVATE);

        boolean useTurnip = !rendererSession.safe && prefs.getBoolean(GameConfigManager.PREF_USE_TURNIP, false);
        boolean turbo = GameConfigManager.isTurboEnabled(this);
        String driverName = GameConfigManager.getDriverName(this);

        String extraIso = (getIntent() != null)
                ? getIntent().getStringExtra(GameConfigManager.EXTRA_ISO_PATH) : null;
        boolean hasPendingIso = (extraIso != null && !extraIso.isEmpty());

        String selected = useTurnip
                ? GameConfigManager.resolveBestDriverFileName(this, customDriverDir, driverName) : null;
        boolean hasCustomDriver = selected != null;
        if (hasCustomDriver && !selected.equals(driverName)) {
            driverName = selected;
            GameConfigManager.setDriverName(this, driverName);
        }
        boolean disableDebug = GameConfigManager.isDisableDebug(this);
        boolean a6xxCompat = GameConfigManager.isA6xxCompatEnabled(this);
        boolean custom = useTurnip && hasCustomDriver;
        boolean nonAdreno = custom && (BootPolicy.panfrost(driverName) || BootPolicy.radv(driverName));
        if (nonAdreno) a6xxCompat = false;
        if (!BootPolicy.allowAdrenoTurbo(custom, driverName, GameConfigManager.isMediaTek())) {
            turbo = false;
        }
        boolean nativeMode = rendererSession.nativeMode;
        String engine = resolveSelectedEngineLib();
        boolean retry = rendererSession.safe ||
                (!hasPendingIso && BootPolicy.retryXenos(prefs.getString(XENOS_PENDING, null), engine, custom, nativeMode));
        trackingXenos = !hasPendingIso && !custom && !nativeMode && !retry;
        mBootConfirmed = false;
        prefs.edit().putString(XENOS_PENDING, trackingXenos ? engine : null).apply();
        if (retry) {
            Log.w(TAG, "Interrupted startup, one system retry without command batching");
        }
        try {
            String probe = System.getenv("DANTES_XEX_PROBE");
            android.system.Os.setenv("DANTES_XEX_PROBE", (probe == null ? engine : probe)
                    + " sid=" + (mSessionId != null ? mSessionId : "00000000")
                    + " build=v1.0.31 code=" + installedBuildCode
                    + " gpuCache=" + cacheStatus
                    + " reqMode=" + RendererSession.modeCode(rendererSession.requestedMode)
                    + " planned=" + (nativeMode ? "dante" : "xenos")
                    + " requested=" + (custom ? "custom" : "system")
                    + " safeRetry=" + retry, true);
        } catch (Exception e) {
            Log.w(TAG, "Could not extend boot diagnostics");
        }

        if (custom && !nonAdreno) {
            try {
                // Keep GMEM tiling active for FBO attachment resolves; never force sysmem.
                // Default Turnip uses TU_DEBUG=nolrz to avoid Adreno 725/7xx Turnip v27 LRZ
                // false depth-culling black screens (e.g. entering Hell) while keeping UBWC fast.
                // Compatibility Mode also disables UBWC and VkCmdBatcher as a safe fallback.
                if (a6xxCompat) {
                    android.system.Os.setenv("TU_DEBUG", "noubwc,nolrz", true);
                    android.system.Os.setenv("DANTES_DISABLE_VK_BATCHER", "1", true);
                    Log.i(TAG, "Early Os.setenv applied: TU_DEBUG=noubwc,nolrz, DANTES_DISABLE_VK_BATCHER=1");
                } else {
                    android.system.Os.setenv("TU_DEBUG", "nolrz", true);
                    android.system.Os.setenv("DANTES_DISABLE_VK_BATCHER", "0", true);
                    Log.i(TAG, "Early Os.setenv applied: TU_DEBUG=nolrz (GMEM+UBWC enabled)");
                }
            } catch (Throwable t) {
                Log.w(TAG, "Failed to apply Os.setenv: " + t.getMessage());
            }
        } else {
            try {
                android.system.Os.setenv("DANTES_DISABLE_VK_BATCHER", (a6xxCompat || retry) ? "1" : "0", true);
            } catch (Throwable ignored) {}
        }

        if (custom) {
            Log.i(TAG, "Configuring custom Vulkan driver: " + driverName + ", turbo=" + turbo + ", a6xxCompat=" + a6xxCompat);
            mTurnipActive = true;
            mTurboConfigured = turbo;
            mLastAppliedTurbo = turbo;
            GameConfigManager.markTurnipLaunchInProgress(this, !hasPendingIso);
            nativeSetDriverConfig(customDriverDir.getAbsolutePath(), driverName, hookLibDir, true, turbo, disableDebug, a6xxCompat, nonAdreno);
        } else {
            Log.i(TAG, "Configuring System Vulkan driver (a6xxCompat=" + a6xxCompat + ", safeRetry=" + retry + ")");
            mTurnipActive = false;
            mTurboConfigured = false;
            mLastAppliedTurbo = false;
            GameConfigManager.markTurnipLaunchInProgress(this, false);
            nativeSetDriverConfig("", "", hookLibDir, false, false, disableDebug, a6xxCompat || retry, false);
        }

        // Apply graphics, upscaler, and Vulkan settings
        File storageDir = GameConfigManager.getStorageDir(this);
        if (storageDir != null) {
            setConfigDirEnv(storageDir.getAbsolutePath());
        }
        File internalDir = getFilesDir();
        if (internalDir != null) {
            setInternalFilesDirEnv(internalDir.getAbsolutePath());
        }
        GameConfigManager.saveTomlConfig(this, nativeMode, retry);
        int resScale = 1;
        boolean vsync = true;
        String presentEffect = GameConfigManager.getPresentEffectString(this);
        boolean asyncShaders = retry ? false : GameConfigManager.isAsyncShadersEnabled(this);
        int pipelineThreads = retry ? 1 : GameConfigManager.getPipelineThreadsValue(this);
        int presentMode = GameConfigManager.getVulkanPresentModeIdx(this);
        int anisotropic = GameConfigManager.getAnisotropicValue(this);

        Log.i(TAG, String.format("Applying graphics config: resScale=%d, vsync=%b, effect=%s, asyncShaders=%b, threads=%d, presentMode=%d, aniso=%d",
            resScale, vsync, presentEffect, asyncShaders, pipelineThreads, presentMode, anisotropic));

        boolean useNativeRenderer = nativeMode;
        boolean lowEndEffects = GameConfigManager.isLowEndEffectsEnabled(this);
        Log.i(TAG, "Applying native renderer mode: " + (useNativeRenderer ? "dante (DiligentCore Vulkan)" : "xenos")
                + ", lowEndEffects=" + lowEndEffects);
        nativeSetNativeRenderer(useNativeRenderer);
        nativeSetLowEndEffects(lowEndEffects);
        nativeSetOutputEdge(mSessionEdge, GameConfigManager.reduceNative540(this),
                retry || rendererSession.safe);

        nativeSetGraphicsConfig(resScale, vsync, presentEffect, asyncShaders, pipelineThreads, presentMode, anisotropic);

        int perfProfile = GameConfigManager.getPerfProfileIdx(this);
        String engTag = XexInspector.LIB_TU2.equals(engine) ? "TU2" : "BASE";
        GameExitReport.mark(this, mSessionId, engTag,
                RendererSession.modeCode(rendererSession.requestedMode),
                useNativeRenderer, custom, mSessionEdge, perfProfile);
        int userLanguage = GameConfigManager.resolveXboxLanguageId(this);
        int aspectMode = GameConfigManager.getAspectRatioIdx(this);
        double ultrawideAspect = selectedDisplayAspect(aspectMode, useNativeRenderer);
        boolean fifoRelaxed = (presentMode == 0);
        int initialThermalStatus = currentThermalStatus();
        mThermalStatus = initialThermalStatus;
        int initialFpsCap = mCadence.target(mConfiguredFpsMode, initialThermalStatus, mReportedHz);
        mLastAppliedFpsCap = initialFpsCap;
        Log.i(TAG, "ThermalGuard initial: mode=" + mConfiguredFpsMode + ", thermal=" + initialThermalStatus
                + ", requested=" + mRequestedHz + " Hz, reported=" + mReportedHz + " Hz -> cap=" + initialFpsCap + " FPS");
        nativeSetExtendedConfig(perfProfile, userLanguage, ultrawideAspect, fifoRelaxed,
                initialFpsCap, aspectMode == BootPolicy.FULL_4_3);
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


    // Only recover focus for physical pads in gameplay. Let the HUD editor,
    // pause controls, IME, system shortcuts and touch input keep their focus.
    private boolean gamepadActive() {
        return !mBrokenLibraries && mSDLThread != null && mSDLThread.isAlive()
                && mSurface != null && hasWindowFocus()
                && (mTextEdit == null || !mTextEdit.hasFocus())
                && (mVirtualController == null || mVirtualController.allowsGameplayInput());
    }

    private void notePadSignal(int bits) {
        // Only record whether button / axis / focus events reached Android.
        // No controller name, identifiers, key codes or motion values.
        if ((padSignals & bits) == bits) return;
        padSignals |= bits;
        getSharedPreferences(PREF_NAME, MODE_PRIVATE).edit().putInt("pad_signals", padSignals).apply();
    }

    private void routePadToGame(int signal) {
        boolean restored = !mSurface.hasFocus() && mSurface.requestFocus();
        notePadSignal(signal | (restored ? 4 : 0));
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (event.getActionMasked() == MotionEvent.ACTION_MOVE
                && event.isFromSource(InputDevice.SOURCE_JOYSTICK) && event.getDeviceId() >= 0
                && gamepadActive()) {
            routePadToGame(2);
            if (!mSurface.hasFocus()) {
                return org.libsdl.app.SDLControllerManager.handleJoystickMotionEvent(event);
            }
        }
        return super.dispatchGenericMotionEvent(event);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event != null) {
            int keyCode = event.getKeyCode();
            if ((KeyEvent.isGamepadButton(keyCode) ||
                    (keyCode >= KeyEvent.KEYCODE_DPAD_UP && keyCode <= KeyEvent.KEYCODE_DPAD_CENTER))
                    && event.getDeviceId() >= 0 && gamepadActive()) {
                InputDevice pad = event.getDevice();
                if (pad != null && (pad.supportsSource(InputDevice.SOURCE_GAMEPAD)
                        || pad.supportsSource(InputDevice.SOURCE_JOYSTICK))) {
                    routePadToGame(1);
                    if (!mSurface.hasFocus()) {
                        return SDLActivity.handleKeyEvent(mSurface, keyCode, event, null);
                    }
                }
            }
            if (keyCode == KeyEvent.KEYCODE_VOLUME_UP ||
                    keyCode == KeyEvent.KEYCODE_VOLUME_DOWN ||
                    keyCode == KeyEvent.KEYCODE_VOLUME_MUTE) {
                if (event.getAction() == KeyEvent.ACTION_DOWN) {
                    try {
                        AudioManager am = getSystemService(AudioManager.class);
                        if (am == null) return super.dispatchKeyEvent(event);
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
                    } catch (RuntimeException unavailable) {
                        return super.dispatchKeyEvent(event);
                    }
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
        // Precompute initial fixed buffer dimensions from real landscape display metrics so
        // the holder has a size request before Android creates SDL's first surface.
        int preFixedW = -1;
        int preFixedH = -1;
        try {
            android.util.DisplayMetrics dm = new android.util.DisplayMetrics();
            getWindowManager().getDefaultDisplay().getRealMetrics(dm);
            int lw = Math.max(dm.widthPixels, dm.heightPixels);
            int lh = Math.min(dm.widthPixels, dm.heightPixels);
            if (outputEdge > 0 && lh > outputEdge && lw > 0) {
                float scale = (float) outputEdge / lh;
                preFixedW = 2 * Math.max(1, Math.round(lw * scale / 2f));
                preFixedH = 2 * Math.max(1, Math.round(lh * scale / 2f));
            }
        } catch (Throwable ignored) {}
        final int initFixedW = preFixedW;
        final int initFixedH = preFixedH;
        Log.i(TAG, "Fixed output short edge for session: " + outputEdge + " (preFixed=" + initFixedW + "x" + initFixedH + ")");
        SDLSurface surface = new SDLSurface(context) {
            private int mLastFixedW = initFixedW;
            private int mLastFixedH = initFixedH;

            @Override
            public void surfaceCreated(android.view.SurfaceHolder holder) {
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
                if (shortEdge <= 0) return;
                if (outputEdge == 0 || shortEdge <= outputEdge) {
                    if (mLastFixedW > 0 && mLastFixedH > 0) {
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
        // Request the size before the first layout creates the underlying surface.
        // Changing it from surfaceCreated can deliver two different sizes during SDL startup.
        if (initFixedW > 0 && initFixedH > 0) {
            surface.getHolder().setFixedSize(initFixedW, initFixedH);
        }
        // The compositor scales the game buffer. Keep the touch area at the full window size.
        surface.setLayoutParams(new android.widget.RelativeLayout.LayoutParams(
                android.view.ViewGroup.LayoutParams.MATCH_PARENT,
                android.view.ViewGroup.LayoutParams.MATCH_PARENT));
        return surface;
    }

    private int selectOutputEdge(Context context) {
        if (rendererSession.safe) return 540;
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
                            mVirtualController.setActivityActive(!paused);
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
                        finishBootTracking();
                        sActiveSession = null;
                        if (isTaskRoot()) {
                            RestartActivity.restart(MainActivity.this);
                        } else {
                            finish();
                        }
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

    private double selectedDisplayAspect(int mode, boolean nativeMode) {
        if (mode == 1) return 0;
        android.util.DisplayMetrics dm = new android.util.DisplayMetrics();
        getWindowManager().getDefaultDisplay().getRealMetrics(dm);
        return BootPolicy.displayAspect(mode, dm.widthPixels, dm.heightPixels, nativeMode);
    }

    private void applyLiveSettingsFromPrefs() {
        try {
            GameConfigManager.saveTomlConfig(this);
            String effect = GameConfigManager.getPresentEffectString(this);
            int aniso = GameConfigManager.getAnisotropicValue(this);
            int aspectMode = GameConfigManager.getAspectRatioIdx(this);
            boolean nativeActive = rendererSession != null && (rendererSession.actual > 0
                    ? rendererSession.actual == RendererPolicy.NATIVE
                    : rendererSession.nativeMode);
            double ultrawideAspect = selectedDisplayAspect(aspectMode, nativeActive);
            nativeApplyLiveSettings(effect, aniso, ultrawideAspect, aspectMode == BootPolicy.FULL_4_3);
            nativeSetLowEndEffects(GameConfigManager.isLowEndEffectsEnabled(this));
        } catch (Throwable t) {
            Log.w(TAG, "applyLiveSettingsFromPrefs skipped: " + t.getMessage());
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        mGameResumed = true;
        mConfiguredFpsMode = configuredFpsMode();
        if (mInitialResume) {
            mInitialResume = false;
            if (mRequestedHz <= 0f) {
                selectDisplayMode();
            }
        } else {
            if (mLastSelectedModeFpsConfig != mConfiguredFpsMode || mRequestedHz <= 0f) {
                mLastSelectedDisplayId = -1;
            }
            mLastSurfaceRate = Float.NaN;
            selectDisplayMode();
        }
        watchBatteryForAuto();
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
        if (!mBootConfirmed) {
            rendererSession.arm();
            mDisplayHandler.removeCallbacks(bootProgress);
            mDisplayHandler.postDelayed(bootProgress, 750L);
        }
        boolean paused = mVirtualController != null && mVirtualController.isPauseOverlayOpen();
        if (mVirtualController != null) {
            mVirtualController.refreshPreferences();
            mVirtualController.setFpsPollingActive(!paused);
            mVirtualController.setActivityActive(!paused);
        }
        setNativePausedAsync(paused);
    }

    @Override
    protected void onPause() {
        if (rendererSession != null) rendererSession.disarm();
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
        mDisplayHandler.removeCallbacks(bootProgress);
        if (mVirtualController != null) {
            mVirtualController.releaseAllInputs();
            mVirtualController.setFpsPollingActive(false);
            mVirtualController.setActivityActive(false);
        }
        setNativePausedAsync(true);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        mDisplayHandler.removeCallbacks(mIsoProgressPoller);
        mDisplayHandler.removeCallbacks(bootProgress);
        if (sActiveSession == this && isFinishing()) {
            finishBootTracking();
        }
        try {
            String bootErr = nativeGetLastBootError();
            if (bootErr != null && !bootErr.isEmpty()) {
                getSharedPreferences(PREF_NAME, MODE_PRIVATE)
                    .edit()
                    .putString(GameConfigManager.PREF_LAST_BOOT_ERROR, bootErr)
                    .apply();
            }
        } catch (Throwable ignored) {}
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
        String extraIso = getIntent().getStringExtra(GameConfigManager.EXTRA_ISO_PATH);
        if (extraIso != null && !extraIso.isEmpty()) {
            File targetDir = new File(getExternalFilesDir(null), "game");
            Log.i(TAG, "ISO installation/reinstall requested; targeting writable game root: " + targetDir.getAbsolutePath());
            GameConfigManager.saveCustomGamePath(this, targetDir.getAbsolutePath());
            setGameRootEnv(targetDir.getAbsolutePath());
            return;
        }

        File dir = GameConfigManager.getGameDir(this);
        File foundDir = (GameConfigManager.findMissingGameFile(dir) == null) ? dir : null;
        if (foundDir != null) {
            Log.i(TAG, "Found game data directory: " + foundDir.getAbsolutePath());
            setGameRootEnv(foundDir.getAbsolutePath());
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
                    File pickedDir = new File(path);
                    String missingFile = GameConfigManager.findMissingGameFile(pickedDir);
                    if (missingFile != null) {
                        Toast.makeText(this, getString(R.string.folder_missing_file, missingFile), Toast.LENGTH_LONG).show();
                        return;
                    }
                    GameConfigManager.saveCustomGamePath(this, path);
                    XexInspector.Result inspect = XexInspector.prepareDirectoryForLaunch(pickedDir);
                    if (isDifferentEngineLoaded(inspect.nativeLibraryName())) {
                        Toast.makeText(this, R.string.restarting_clean_process, Toast.LENGTH_SHORT).show();
                        RestartActivity.restart(this);
                        return;
                    }
                    setGameRootEnv(path);
                    Toast.makeText(this, getString(R.string.folder_linked_success, path), Toast.LENGTH_SHORT).show();
                } else {
                    Toast.makeText(this, R.string.game_not_found, Toast.LENGTH_LONG).show();
                }
            }
        }
    }
}
