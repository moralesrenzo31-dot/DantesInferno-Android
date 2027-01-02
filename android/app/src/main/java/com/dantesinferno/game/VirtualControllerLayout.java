package com.dantesinferno.game;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.util.AttributeSet;
import android.util.Log;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.widget.Button;
import android.widget.RelativeLayout;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import androidx.core.graphics.Insets;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsCompat;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLControllerManager;

import java.util.ArrayList;
import java.util.List;

/**
 * Stylized Dante's Inferno virtual controller & HUD overlay:
 * - Distinct gothic vector combat buttons + triggers
 * - Smooth free-touch right-side camera swipe with adjustable sensitivity
 * - Full per-control drag & scale HUD editor (including top utility strip & FPS)
 * - Non-destructive in-game Pause & Quick Settings overlay
 */
public class VirtualControllerLayout extends RelativeLayout {

    public interface HostCallback {
        int sessionEdge();
        int sessionCap();
        void onPauseStateChanged(boolean paused);
        void onReturnToLauncherRequested();
        void onExitGameRequested();
    }

    private static final String TAG = "VirtualControllerLayout";
    public static final int VIRTUAL_DEVICE_ID = 9999;
    public static final String PREF_NAME = GameConfigManager.PREF_NAME;

    private static boolean joystickRegistered = false;

    private static final class HudControlEntry {
        final String key;
        final String label;
        final View view;
        float tx = 0f;
        float ty = 0f;
        float scale = 1.0f;

        HudControlEntry(String key, String label, View view) {
            this.key = key;
            this.label = label;
            this.view = view;
        }
    }

    private HostCallback hostCallback;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final FrontMenuTouch frontMenu = new FrontMenuTouch(this, handler);

    private View controlsContainer;
    private View hudWakeOverlay;
    private View cameraSwipeView;
    private VirtualJoystickView stickLeft;
    private VirtualJoystickView stickRight;
    private SlidingAbilityButtonView btnAbilitySlider;
    private AbilityWheelOverlayView abilityWheelOverlay;

    private View btnA, btnB, btnX, btnY;
    private View btnLb, btnLt, btnRb, btnRt;
    private View btnStart, btnSelect, btnL3, btnR3;
    private int mPendingComboFaceKey = 0;
    private boolean mPendingComboFacePressed = false;
    private final Runnable mSlideComboPressFaceRunnable = () -> {
        if (mPendingComboFaceKey != 0) {
            mPendingComboFacePressed = true;
            dispatchButton(mPendingComboFaceKey, true);
        }
    };
    private final Runnable mSlideComboReleaseFaceRunnable = () -> {
        if (mPendingComboFacePressed && mPendingComboFaceKey != 0) {
            dispatchButton(mPendingComboFaceKey, false);
        }
        mPendingComboFacePressed = false;
        mPendingComboFaceKey = 0;
    };
    private final Runnable mSlideComboReleaseLbRunnable = () -> dispatchButton(KeyEvent.KEYCODE_BUTTON_L1, false);

    // Top Minimalist Utility Sigils
    private View btnHudPause, btnHudEdit, btnHudToggle;

    // One engine count per second. No extra rendering callback or background sampling.
    private final GamePerformance.FrameStats stats = new GamePerformance.FrameStats();
    private View hudFpsContainer;
    private TextView tvHudFps;
    private TextView tvHudFrametime;
    private Runnable mFpsPollRunnable;
    private boolean mFpsPollingActive = false;
    private String mLastFpsText = "";
    private int mLastFpsColor = 0;
    private String mLastFtText = "";

    // Stick motion can arrive several times per display frame.
    private final float[] pendingStickValues = new float[4];
    private int pendingStickAxes;
    private final Runnable flushStickMotion = this::flushStickMotion;
    private final float[] mLastAxisValues = {
        Float.NaN, Float.NaN, Float.NaN, Float.NaN, Float.NaN, Float.NaN
    };
    // Camera Swipe State
    private boolean mCameraSwipeEnabled = true;
    private float mCameraSensitivity = 1.35f;
    private int mCameraPointerId = -1;
    private float mLastCamX = 0f;
    private float mLastCamY = 0f;
    private float mSmoothCamX = 0f;
    private float mSmoothCamY = 0f;
    private long mLastCamMoveMs = 0L;
    private boolean mCamResetPending = false;
    private final Runnable mResetCamSwipeRunnable = new Runnable() {
        @Override
        public void run() {
            long idle = android.os.SystemClock.uptimeMillis() - mLastCamMoveMs;
            if (mCameraPointerId != -1 && idle < 75L) {
                handler.postDelayed(this, 80L - idle);
                return;
            }
            mCamResetPending = false;
            mSmoothCamX = 0f;
            mSmoothCamY = 0f;
            dispatchAnalog(2, 0f);
            dispatchAnalog(3, 0f);
        }
    };

    // HUD Visibility & Editor State
    private boolean mControlsVisible = true;
    private boolean mAutoHideEnabled = true;
    private boolean mAutoHidden = false;
    private boolean mActivityActive = true;
    private boolean mAnyTouchActive = false;
    private long mLastTouchActivityMs = 0L;
    private int mLastHudSceneMode = 0;
    private boolean mAutoHidePollingActive = false;
    private static final long AUTO_HIDE_VIDEO_DELAY_MS = 1500L;
    private static final long AUTO_HIDE_IDLE_DELAY_MS = 6000L;
    private static final long AUTO_HIDE_POLL_MS = 500L;
    private final Runnable mAutoHidePollRunnable = new Runnable() {
        @Override
        public void run() {
            if (!mAutoHidePollingActive || !isAttachedToWindow()) {
                return;
            }
            if (!mAutoHideEnabled || !mControlsVisible || mEditMode || mPauseOverlayOpen || !mActivityActive) {
                if (mAutoHidden) {
                    setAutoHidden(false);
                }
                mAutoHidePollingActive = false;
                return;
            }

            int sceneMode = 0;
            try {
                sceneMode = MainActivity.nativeGetHudSceneMode();
            } catch (Throwable ignored) {}

            final long now = android.os.SystemClock.uptimeMillis();

            // Automatically bring controls back as soon as 3D gameplay starts after a video/intro.
            if (sceneMode == 2 && mLastHudSceneMode != 2) {
                mLastTouchActivityMs = now;
                if (mAutoHidden) {
                    setAutoHidden(false);
                }
            }
            mLastHudSceneMode = sceneMode;

            // A video may be longer than the normal inactivity timeout. Start
            // a fresh window on return, even if this same poll just woke the HUD.
            final long idleMs = now - mLastTouchActivityMs;
            if (!mAnyTouchActive && !mAutoHidden) {
                final long thresholdMs = (sceneMode == 1) ? AUTO_HIDE_VIDEO_DELAY_MS : AUTO_HIDE_IDLE_DELAY_MS;
                if (idleMs >= thresholdMs) {
                    setAutoHidden(true);
                }
            }

            handler.postDelayed(this, AUTO_HIDE_POLL_MS);
        }
    };
    private boolean mEditMode = false;
    // Touch layout has different anchors. Leave the previous controller offsets untouched.
    private static final String TOUCH_PREFIX = GameConfigManager.HUD_PREF_PREFIX + "touch_";
    private static final int[] OPACITIES = {25, 50, 70, 100};
    private int stagedOpacity = 70;
    private SeekBar opacityBar;
    private TextView opacityValue;
    private final List<HudControlEntry> mEditableEntries = new ArrayList<>();
    private final List<Runnable> mInputReleaseHooks = new ArrayList<>();
    private HudControlEntry mSelectedEntry = null;
    private View layoutHudEditorBar;
    private TextView tvEditorSelected;
    private SeekBar seekbarEditorScale;
    private boolean mUpdatingSeekBar = false;

    // Cached layout geometry to skip redundant 19-control reposition loops on unchanged passes
    private int mLastLayoutW = -1;
    private int mLastLayoutH = -1;
    private Insets mLastSafeInsets = null;
    private boolean mHudPositionsDirty = true;

    // Pause Overlay State
    private View layoutPauseOverlay;
    private boolean mPauseOverlayOpen = false;
    private Switch switchPauseCamSwipe;
    private TextView tvPauseCamSens;
    private SeekBar seekbarPauseCamSens;

    public VirtualControllerLayout(Context context) {
        super(context);
        init();
    }

    public VirtualControllerLayout(Context context, AttributeSet attrs) {
        super(context, attrs);
        init();
    }

    public VirtualControllerLayout(Context context, AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);
        init();
    }

    public void setHostCallback(HostCallback callback) {
        this.hostCallback = callback;
    }

    boolean allowsGameplayInput() {
        return !mEditMode && !mPauseOverlayOpen;
    }

    public boolean isPauseOverlayOpen() {
        return mPauseOverlayOpen;
    }

    public void togglePauseOverlay() {
        if (mEditMode) {
            exitEditMode(false);
            return;
        }
        setPauseOverlayVisible(!mPauseOverlayOpen);
    }

    public void setActivityActive(boolean active) {
        mActivityActive = active;
        if (!active) frontMenu.cancel();
        if (active) {
            mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
        }
        updateAutoHideMonitor();
    }

    public void refreshPreferences() {
        Context ctx = getContext();
        mCameraSwipeEnabled = GameConfigManager.isTouchCameraSwipeEnabled(ctx);
        mCameraSensitivity = GameConfigManager.getCameraSensitivity(ctx) / 100f;
        mAutoHideEnabled = GameConfigManager.isAutoHideHudEnabled(ctx);
        if (!mAutoHideEnabled && mAutoHidden) {
            mAutoHidden = false;
        }
        mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
        if (!mEditMode) stagedOpacity = GameConfigManager.getControllerOpacity(ctx);
        applyOpacity();
        mControlsVisible = mEditMode || GameConfigManager.isShowVirtualController(ctx);
        applyControlsVisibility();
        if (!mEditMode) loadAllHudTransforms();
        syncPauseOverlayControls();
        setupFpsCounter();
        updateAutoHideMonitor();
    }

    private void init() {
        setFocusable(false);
        setFocusableInTouchMode(false);
        setClipChildren(false);
        setClipToPadding(false);

        LayoutInflater.from(getContext()).inflate(R.layout.layout_virtual_controller, this, true);

        View hudRoot = findViewById(R.id.virtual_controller_root);
        ViewCompat.setOnApplyWindowInsetsListener(hudRoot, (view, insets) -> {
            Insets cutout = insets.getInsets(WindowInsetsCompat.Type.displayCutout());
            view.setPadding(cutout.left, cutout.top, cutout.right, cutout.bottom);
            return insets;
        });
        registerVirtualJoystick();
        bindViews();
        registerEditableControls();
        refreshPreferences();
        setupListeners();
        setupTopUtilityListeners();
        setupEditorToolbar();
        setupPauseOverlay();
    }

    private void applyOpacity() {
        float alpha = Math.max(.25f, Math.min(1f, stagedOpacity / 100f));
        opacityValue.setText(getContext().getString(R.string.touch_opacity, stagedOpacity));
        // Never set alpha < 1.0 on full-screen MATCH_PARENT controlsContainer: Android HWUI
        // allocates a full-screen 3200x1440 (18.4 MB) offscreen saveLayerAlpha FBO on every
        // joystick/button redraw. Apply alpha per control leaf instead.
        if (controlsContainer != null) {
            controlsContainer.setAlpha(1.0f);
        }
        View[] controlViews = {
            stickLeft, stickRight,
            btnA, btnB, btnX, btnY,
            btnLt, btnLb, btnRt, btnRb,
            btnStart, btnSelect, btnL3, btnR3
        };
        for (View v : controlViews) {
            if (v != null && Math.abs(v.getAlpha() - alpha) > 0.005f) {
                v.setAlpha(alpha);
            }
        }
    }

    public void registerVirtualJoystick() {
        if (joystickRegistered) return;
        try {
            SDLControllerManager.nativeAddJoystick(
                VIRTUAL_DEVICE_ID,
                "Virtual Xbox Controller",
                "Virtual Gamepad",
                0x045E, // Microsoft
                0x028E, // Xbox 360 Controller
                0xFFFF, // Button mask
                6,      // 6 axes (LX, LY, RX, RY, LT, RT)
                0x3F,   // Axis mask
                1,      // 1 Hat (D-Pad)
                false,
                false
            );
            joystickRegistered = true;
            Log.i(TAG, "Virtual joystick registered in SDL3 with deviceId " + VIRTUAL_DEVICE_ID);
        } catch (Throwable t) {
            Log.w(TAG, "Could not call nativeAddJoystick: " + t.getMessage());
        }
    }

    private void bindViews() {
        controlsContainer = findViewById(R.id.layout_controls_container);
        hudWakeOverlay = findViewById(R.id.view_hud_wake_overlay);
        cameraSwipeView = findViewById(R.id.view_camera_swipe);

        stickLeft = findViewById(R.id.stick_left);
        stickRight = findViewById(R.id.stick_right);
        if (stickLeft != null) {
            // Minimalist Dante's Inferno weathered relic gold
            stickLeft.setAccentColor(0xFFD4A762);
            stickLeft.setHintLabel("");
        }
        if (stickRight != null) {
            // Minimalist Dante's Inferno hellfire crimson
            stickRight.setAccentColor(0xFFC83B30);
            stickRight.setHintLabel("");
        }
        abilityWheelOverlay = findViewById(R.id.ability_wheel_overlay);

        btnA = findViewById(R.id.btn_a);
        btnB = findViewById(R.id.btn_b);
        btnX = findViewById(R.id.btn_x);
        btnY = findViewById(R.id.btn_y);

        btnLt = findViewById(R.id.btn_lt);
        btnLb = findViewById(R.id.btn_lb);
        if (btnLb instanceof SlidingAbilityButtonView) {
            btnAbilitySlider = (SlidingAbilityButtonView) btnLb;
            btnAbilitySlider.setWheelOverlay(abilityWheelOverlay);
        }
        btnRt = findViewById(R.id.btn_rt);
        btnRb = findViewById(R.id.btn_rb);

        btnSelect = findViewById(R.id.btn_select);
        btnStart = findViewById(R.id.btn_start);
        btnL3 = findViewById(R.id.btn_l3);
        btnR3 = findViewById(R.id.btn_r3);

        btnHudPause = findViewById(R.id.btn_hud_pause);
        btnHudEdit = findViewById(R.id.btn_hud_edit);
        btnHudToggle = findViewById(R.id.btn_hud_toggle);

        hudFpsContainer = findViewById(R.id.hud_fps_container);
        tvHudFps = findViewById(R.id.tv_hud_fps);
        tvHudFrametime = findViewById(R.id.tv_hud_frametime);

        opacityBar = findViewById(R.id.seekbar_touch_opacity);
        opacityValue = findViewById(R.id.tv_touch_opacity);
        layoutHudEditorBar = findViewById(R.id.layout_hud_editor_bar);
        ViewCompat.setAccessibilityPaneTitle(layoutHudEditorBar, getContext().getString(R.string.editor_banner_title));
        tvEditorSelected = findViewById(R.id.tv_editor_selected);
        seekbarEditorScale = findViewById(R.id.seekbar_editor_scale);

        layoutPauseOverlay = findViewById(R.id.layout_pause_overlay);
        switchPauseCamSwipe = findViewById(R.id.switch_pause_cam_swipe);
        tvPauseCamSens = findViewById(R.id.tv_pause_cam_sens);
        seekbarPauseCamSens = findViewById(R.id.seekbar_pause_cam_sens);
    }

    private void registerEditableControls() {
        mEditableEntries.clear();
        addEditable("fps_hud", R.string.touch_fps_hud, hudFpsContainer);
        addEditable("hud_pause", R.string.touch_hud_pause, btnHudPause);
        addEditable("hud_edit", R.string.touch_hud_edit, btnHudEdit);
        addEditable("hud_toggle", R.string.touch_hud_toggle, btnHudToggle);
        addEditable("btn_lt", R.string.touch_btn_lt, btnLt);
        addEditable("btn_lb", R.string.touch_btn_lb, btnLb);
        addEditable("btn_rt", R.string.touch_btn_rt, btnRt);
        addEditable("btn_rb", R.string.touch_btn_rb, btnRb);
        addEditable("stick_left", R.string.touch_stick_left, stickLeft);
        addEditable("btn_l3", R.string.touch_btn_l3, btnL3);
        addEditable("btn_select", R.string.touch_btn_select, btnSelect);
        addEditable("btn_start", R.string.touch_btn_start, btnStart);
        addEditable("btn_r3", R.string.touch_btn_r3, btnR3);
        addEditable("stick_right", R.string.touch_stick_right, stickRight);
        addEditable("btn_y", R.string.touch_btn_y, btnY);
        addEditable("btn_x", R.string.touch_btn_x, btnX);
        addEditable("btn_b", R.string.touch_btn_b, btnB);
        addEditable("btn_a", R.string.touch_btn_a, btnA);
    }

    private void addEditable(String key, int labelId, View v) {
        if (v == null) return;
        String label = getContext().getString(labelId);
        v.setContentDescription(label);
        mEditableEntries.add(new HudControlEntry(key, label, v));
    }

    private void loadAllHudTransforms() {
        SharedPreferences prefs = getContext().getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE);
        String p = TOUCH_PREFIX;
        Insets safe = hudInsets();
        for (HudControlEntry e : mEditableEntries) {
            e.tx = prefs.getFloat(p + e.key + "_tx", 0f);
            e.ty = prefs.getFloat(p + e.key + "_ty", 0f);
            e.scale = Math.max(0.6f, Math.min(2.2f, prefs.getFloat(p + e.key + "_sc", 1.0f)));
            if (Math.abs(e.view.getScaleX() - e.scale) > 0.002f) {
                e.view.setScaleX(e.scale);
                e.view.setScaleY(e.scale);
            }
            applyHudPosition(e, safe);
        }
        mHudPositionsDirty = (getWidth() == 0 || getHeight() == 0);
    }

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        super.onLayout(changed, left, top, right, bottom);
        int w = right - left;
        int h = bottom - top;
        Insets safe = hudInsets();
        boolean insetsChanged = (mLastSafeInsets == null || !mLastSafeInsets.equals(safe));
        if (!changed && !mHudPositionsDirty && !insetsChanged && w == mLastLayoutW && h == mLastLayoutH) {
            return;
        }
        mLastLayoutW = w;
        mLastLayoutH = h;
        mLastSafeInsets = safe;
        mHudPositionsDirty = false;
        for (HudControlEntry entry : mEditableEntries) applyHudPosition(entry, safe);
    }

    private Insets hudInsets() {
        WindowInsetsCompat window = ViewCompat.getRootWindowInsets(this);
        return window == null ? Insets.NONE
                : window.getInsets(WindowInsetsCompat.Type.displayCutout() | WindowInsetsCompat.Type.systemBars());
    }

    private void applyHudPosition(HudControlEntry entry) {
        applyHudPosition(entry, hudInsets());
    }

    private void applyHudPosition(HudControlEntry entry, Insets safe) {
        View view = entry.view;
        if (getWidth() == 0 || getHeight() == 0 || view.getWidth() == 0) {
            view.setTranslationX(entry.tx);
            view.setTranslationY(entry.ty);
            return;
        }

        int parentX = 0;
        int parentY = 0;
        for (android.view.ViewParent node = view.getParent(); node instanceof View && node != this;
                node = node.getParent()) {
            parentX += ((View) node).getLeft();
            parentY += ((View) node).getTop();
        }
        float scaledLeft = parentX + view.getLeft() + view.getPivotX() * (1f - entry.scale);
        float scaledTop = parentY + view.getTop() + view.getPivotY() * (1f - entry.scale);
        float clampedX = GamePerformance.clampOffset(entry.tx, safe.left - scaledLeft,
                getWidth() - safe.right - scaledLeft - view.getWidth() * entry.scale);
        float clampedY = GamePerformance.clampOffset(entry.ty, safe.top - scaledTop,
                getHeight() - safe.bottom - scaledTop - view.getHeight() * entry.scale);
        if (Math.abs(view.getTranslationX() - clampedX) > 0.25f) {
            view.setTranslationX(clampedX);
        }
        if (Math.abs(view.getTranslationY() - clampedY) > 0.25f) {
            view.setTranslationY(clampedY);
        }
    }

    private void saveAllHudTransforms() {
        SharedPreferences.Editor ed = getContext().getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE).edit();
        String p = TOUCH_PREFIX;
        for (HudControlEntry e : mEditableEntries) {
            ed.putFloat(p + e.key + "_tx", e.tx);
            ed.putFloat(p + e.key + "_ty", e.ty);
            ed.putFloat(p + e.key + "_sc", e.scale);
        }
        ed.putInt(GameConfigManager.PREF_CONTROLLER_OPACITY, stagedOpacity);
        ed.apply();
    }

    private void setupFpsCounter() {
        boolean showFps = GameConfigManager.isShowFpsEnabled(getContext());
        if (hudFpsContainer == null) return;

        if (!showFps) {
            hudFpsContainer.setVisibility(mEditMode ? View.VISIBLE : View.GONE);
            if (mEditMode) hudFpsContainer.setAlpha(1f);
            setFpsPollingActive(false);
            return;
        }

        int fpsOpacity = GameConfigManager.getFpsOpacity(getContext());
        hudFpsContainer.setVisibility(View.VISIBLE);
        hudFpsContainer.setAlpha(Math.max(0.15f, Math.min(1.0f, fpsOpacity / 100f)));

        if (mFpsPollRunnable == null) {
            mFpsPollRunnable = new Runnable() {
                @Override
                public void run() {
                    if (!mFpsPollingActive || !isAttachedToWindow()) {
                        return;
                    }
                    float nativeFps = stats.sample(MainActivity.nativeGetGuestFrameCount(),
                            android.os.SystemClock.elapsedRealtime());
                    float nativeFt = nativeFps > 0f ? 1000f / nativeFps : 0f;
                    // Preserve the native rate-limited stall watchdog.
                    if (nativeFps == 0f) MainActivity.nativeGetEngineFps();

                    if (tvHudFps != null) {
                        final String fpsText;
                        final int fpsColor;
                        if (nativeFps >= 0.0f) {
                            int roundedFps = Math.round(nativeFps);
                            fpsText = roundedFps + " FPS";
                            if (roundedFps >= 38) {
                                fpsColor = 0xFFFFE7BE;
                            } else if (roundedFps >= 30) {
                                fpsColor = 0xFFE5BA73;
                            } else {
                                fpsColor = 0xFFFF8060;
                            }
                        } else {
                            fpsText = getContext().getString(R.string.hud_fps_placeholder);
                            fpsColor = 0xFFA69884;
                        }
                        if (!fpsText.equals(mLastFpsText)) {
                            mLastFpsText = fpsText;
                            tvHudFps.setText(fpsText);
                        }
                        if (fpsColor != mLastFpsColor) {
                            mLastFpsColor = fpsColor;
                            tvHudFps.setTextColor(fpsColor);
                        }
                    }

                    if (tvHudFrametime != null) {
                        final String ftText = (nativeFt > 0.0f)
                            ? (Math.round(nativeFt) + " ms")
                            : getContext().getString(R.string.hud_frametime_placeholder);
                        if (!ftText.equals(mLastFtText)) {
                            mLastFtText = ftText;
                            tvHudFrametime.setText(ftText);
                        }
                    }

                    // 1 Hz poll with integer formatting avoids redundant HWUI invalidations
                    handler.postDelayed(this, 1000L);
                }
            };
        }

        setFpsPollingActive(true);
    }

    public void setFpsPollingActive(boolean active) {
        boolean shouldRun = active && !mPauseOverlayOpen && !mEditMode && isAttachedToWindow()
                && GameConfigManager.isShowFpsEnabled(getContext());
        if (shouldRun == mFpsPollingActive) return;
        if (mFpsPollRunnable != null) {
            handler.removeCallbacks(mFpsPollRunnable);
        }
        mFpsPollingActive = shouldRun;
        if (shouldRun && mFpsPollRunnable != null) {
            stats.reset();
            String fpsPh = getContext().getString(R.string.hud_fps_placeholder);
            String ftPh = getContext().getString(R.string.hud_frametime_placeholder);
            if (!fpsPh.equals(mLastFpsText)) {
                mLastFpsText = fpsPh;
                tvHudFps.setText(fpsPh);
            }
            if (!ftPh.equals(mLastFtText)) {
                mLastFtText = ftPh;
                tvHudFrametime.setText(ftPh);
            }
            stats.sample(MainActivity.nativeGetGuestFrameCount(), android.os.SystemClock.elapsedRealtime());
            handler.postDelayed(mFpsPollRunnable, 1000L);
        }
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
        if (mFpsPollRunnable != null && GameConfigManager.isShowFpsEnabled(getContext()) && !mPauseOverlayOpen) {
            setFpsPollingActive(true);
        }
        updateAutoHideMonitor();
    }

    @Override
    protected void onDetachedFromWindow() {
        releaseAllInputs();
        stopAutoHideMonitor();
        super.onDetachedFromWindow();
        mFpsPollingActive = false;
        if (mFpsPollRunnable != null) {
            handler.removeCallbacks(mFpsPollRunnable);
        }
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent ev) {
        if (ev != null && frontMenu.handle(ev, mActivityActive && joystickRegistered
                && !mEditMode && !mPauseOverlayOpen && hasWindowFocus())) return true;
        // A tap may arrive after the last movie frame but before the next
        // poll. Route that first DOWN to the actual control, without replaying
        // input or waking a manually hidden HUD.
        if (ev != null && ev.getActionMasked() == MotionEvent.ACTION_DOWN
                && mLastHudSceneMode == 1 && mAutoHidden && mControlsVisible
                && mAutoHideEnabled && mActivityActive && !mEditMode
                && !mPauseOverlayOpen && hasWindowFocus()) {
            try {
                if (MainActivity.nativeGetHudSceneMode() == 2) {
                    mLastHudSceneMode = 2;
                    mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
                    setAutoHidden(false);
                }
            } catch (UnsatisfiedLinkError ignored) {}
        }
        final boolean wasAutoHidden = mAutoHidden;
        final boolean handled = super.dispatchTouchEvent(ev);
        if (ev != null) {
            final int action = ev.getActionMasked();
            if (action == MotionEvent.ACTION_DOWN) {
                mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
                mAnyTouchActive = handled && !wasAutoHidden;
            } else if (action == MotionEvent.ACTION_POINTER_DOWN || action == MotionEvent.ACTION_MOVE) {
                if (handled && !wasAutoHidden) {
                    mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
                    mAnyTouchActive = true;
                }
            } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
                mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
                mAnyTouchActive = false;
            }
        }
        return handled;
    }

    private void setAutoHidden(boolean hidden) {
        if (mAutoHidden == hidden) return;
        mAutoHidden = hidden;
        applyControlsVisibility();
    }

    private void stopAutoHideMonitor() {
        mAutoHidePollingActive = false;
        handler.removeCallbacks(mAutoHidePollRunnable);
    }

    private void updateAutoHideMonitor() {
        final boolean shouldRun = mAutoHideEnabled && mControlsVisible && !mEditMode
                && !mPauseOverlayOpen && mActivityActive && isAttachedToWindow();
        if (!shouldRun) {
            stopAutoHideMonitor();
            if (mAutoHidden) {
                setAutoHidden(false);
            }
            return;
        }
        if (!mAutoHidePollingActive) {
            mAutoHidePollingActive = true;
            handler.removeCallbacks(mAutoHidePollRunnable);
            handler.postDelayed(mAutoHidePollRunnable, AUTO_HIDE_POLL_MS);
        }
    }

    /**
     * Releases every active virtual button, trigger, stick, ability slide, and camera swipe
     * so focus loss, app switches, pause overlays, or edit mode never leave an input stuck.
     */
    public void releaseAllInputs() {
        finishStartPulse();
        frontMenu.cancel();
        mAnyTouchActive = false;
        stopCameraSwipe();
        if (stickLeft != null) {
            stickLeft.resetJoystick();
        }
        if (stickRight != null) {
            stickRight.resetJoystick();
        }
        if (btnAbilitySlider != null) {
            btnAbilitySlider.cancelActiveGesture();
        }
        cancelPendingSlideCombo(true);
        for (Runnable hook : mInputReleaseHooks) {
            hook.run();
        }
        handler.removeCallbacks(flushStickMotion);
        pendingStickAxes = 0;
        for (int axis = 0; axis < mLastAxisValues.length; axis++) {
            if (!Float.isNaN(mLastAxisValues[axis]) && mLastAxisValues[axis] != 0f) {
                sendAnalog(axis, 0f);
            }
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    private void setupListeners() {
        if (stickLeft != null) {
            stickLeft.setOnJoystickMoveListener((x, y) -> {
                if (mEditMode) return;
                dispatchAnalog(0, x);
                dispatchAnalog(1, y);
            });
        }

        if (stickRight != null) {
            stickRight.setOnJoystickMoveListener((x, y) -> {
                if (mEditMode) return;
                dispatchAnalog(2, x);
                dispatchAnalog(3, y);
            });
        }

        if (btnAbilitySlider != null) {
            btnAbilitySlider.setOnAbilitySlideListener(new SlidingAbilityButtonView.OnAbilitySlideListener() {
                @Override
                public void onMagicHoldChanged(boolean pressed) {
                    if (mEditMode) return;
                    cancelPendingSlideCombo(false);
                    dispatchButton(KeyEvent.KEYCODE_BUTTON_L1, pressed);
                }

                @Override
                public void onAbilitySlideCast(int dir, long lbHeldDurationMs) {
                    if (mEditMode) return;
                    final int faceKey;
                    switch (dir) {
                        case AbilityWheelOverlayView.DIR_UP:    faceKey = KeyEvent.KEYCODE_BUTTON_Y; break;
                        case AbilityWheelOverlayView.DIR_RIGHT: faceKey = KeyEvent.KEYCODE_BUTTON_B; break;
                        case AbilityWheelOverlayView.DIR_DOWN:  faceKey = KeyEvent.KEYCODE_BUTTON_A; break;
                        case AbilityWheelOverlayView.DIR_LEFT:  faceKey = KeyEvent.KEYCODE_BUTTON_X; break;
                        default:
                            dispatchButton(KeyEvent.KEYCODE_BUTTON_L1, false);
                            return;
                    }
                    // Real Xbox 360 Dante's Inferno magic cast: hold LB >= 45 ms so the magic
                    // modifier is registered, pulse the selected face button (Y/B/A/X) for 115 ms,
                    // release the face button, then release LB 35 ms later.
                    cancelPendingSlideCombo(false);
                    dispatchButton(KeyEvent.KEYCODE_BUTTON_L1, true);
                    mPendingComboFaceKey = faceKey;
                    final long leadMs = (lbHeldDurationMs < 45L) ? (45L - lbHeldDurationMs) : 0L;
                    if (leadMs == 0L) {
                        mSlideComboPressFaceRunnable.run();
                    } else {
                        handler.postDelayed(mSlideComboPressFaceRunnable, leadMs);
                    }
                    handler.postDelayed(mSlideComboReleaseFaceRunnable, leadMs + 115L);
                    handler.postDelayed(mSlideComboReleaseLbRunnable, leadMs + 150L);
                }
            });
        } else {
            bindButtonTouch(btnLb, KeyEvent.KEYCODE_BUTTON_L1);
        }

        setupCameraSwipeZone();

        bindButtonTouch(btnA, KeyEvent.KEYCODE_BUTTON_A);
        bindButtonTouch(btnB, KeyEvent.KEYCODE_BUTTON_B);
        bindButtonTouch(btnX, KeyEvent.KEYCODE_BUTTON_X);
        bindButtonTouch(btnY, KeyEvent.KEYCODE_BUTTON_Y);

        bindButtonTouch(btnRb, KeyEvent.KEYCODE_BUTTON_R1);

        bindTriggerTouch(btnLt, KeyEvent.KEYCODE_BUTTON_L2, 4);
        bindTriggerTouch(btnRt, KeyEvent.KEYCODE_BUTTON_R2, 5);

        bindButtonTouch(btnSelect, KeyEvent.KEYCODE_BUTTON_SELECT);
        bindButtonTouch(btnStart, KeyEvent.KEYCODE_BUTTON_START);
        bindButtonTouch(btnL3, KeyEvent.KEYCODE_BUTTON_THUMBL);
        bindButtonTouch(btnR3, KeyEvent.KEYCODE_BUTTON_THUMBR);
    }

    @SuppressLint("ClickableViewAccessibility")
    private void setupCameraSwipeZone() {
        if (cameraSwipeView == null) return;
        // An inactive listener returning false must let taps reach controls behind the camera zone.
        cameraSwipeView.setClickable(false);
        final float density = getResources().getDisplayMetrics().density;
        cameraSwipeView.setOnTouchListener((v, event) -> {
            if (mEditMode || !mCameraSwipeEnabled || !mControlsVisible) {
                return false;
            }
            int action = event.getActionMasked();
            int idx = event.getActionIndex();
            switch (action) {
                case MotionEvent.ACTION_DOWN:
                case MotionEvent.ACTION_POINTER_DOWN:
                    if (mCameraPointerId == -1) {
                        mCameraPointerId = event.getPointerId(idx);
                        mLastCamX = event.getX(idx);
                        mLastCamY = event.getY(idx);
                        mSmoothCamX = 0f;
                        mSmoothCamY = 0f;
                        mCamResetPending = false;
                        handler.removeCallbacks(mResetCamSwipeRunnable);
                        return true;
                    }
                    break;
                case MotionEvent.ACTION_MOVE:
                    if (mCameraPointerId != -1) {
                        int pIdx = event.findPointerIndex(mCameraPointerId);
                        if (pIdx == -1) {
                            stopCameraSwipe();
                            return true;
                        }
                        float x = event.getX(pIdx);
                        float y = event.getY(pIdx);
                        float dx = x - mLastCamX;
                        float dy = y - mLastCamY;
                        mLastCamX = x;
                        mLastCamY = y;

                        float scale = (13.0f * density) / Math.max(0.5f, mCameraSensitivity);
                        float targetX = Math.max(-1f, Math.min(1f, dx / scale));
                        float targetY = Math.max(-1f, Math.min(1f, dy / scale));
                        mSmoothCamX = mSmoothCamX * 0.25f + targetX * 0.75f;
                        mSmoothCamY = mSmoothCamY * 0.25f + targetY * 0.75f;

                        dispatchAnalog(2, mSmoothCamX);
                        dispatchAnalog(3, mSmoothCamY);
                        mLastCamMoveMs = android.os.SystemClock.uptimeMillis();
                        if (!mCamResetPending) {
                            mCamResetPending = true;
                            handler.postDelayed(mResetCamSwipeRunnable, 80L);
                        }
                        return true;
                    }
                    break;
                case MotionEvent.ACTION_POINTER_UP:
                    if (event.getPointerId(idx) == mCameraPointerId) {
                        stopCameraSwipe();
                        return true;
                    }
                    break;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    if (mCameraPointerId != -1) {
                        stopCameraSwipe();
                        return true;
                    }
                    break;
            }
            return false;
        });
    }

    private void cancelPendingSlideCombo(boolean releaseLb) {
        handler.removeCallbacks(mSlideComboPressFaceRunnable);
        handler.removeCallbacks(mSlideComboReleaseFaceRunnable);
        handler.removeCallbacks(mSlideComboReleaseLbRunnable);
        if (mPendingComboFacePressed && mPendingComboFaceKey != 0) {
            dispatchButton(mPendingComboFaceKey, false);
        }
        mPendingComboFacePressed = false;
        mPendingComboFaceKey = 0;
        if (releaseLb) {
            dispatchButton(KeyEvent.KEYCODE_BUTTON_L1, false);
        }
    }

    private void stopCameraSwipe() {
        mCameraPointerId = -1;
        mCamResetPending = false;
        handler.removeCallbacks(mResetCamSwipeRunnable);
        mSmoothCamX = 0f;
        mSmoothCamY = 0f;
        dispatchAnalog(2, 0f);
        dispatchAnalog(3, 0f);
    }

    @SuppressLint("ClickableViewAccessibility")
    private void setupTopUtilityListeners() {
        if (hudWakeOverlay != null) {
            hudWakeOverlay.setOnTouchListener((v, event) -> {
                if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                    mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
                    if (mAutoHidden) {
                        setAutoHidden(false);
                    }
                    return true;
                }
                return false;
            });
        }
        attachDragOrClickListener(btnHudPause, () -> setPauseOverlayVisible(!mPauseOverlayOpen));
        attachDragOrClickListener(btnHudEdit, this::enterEditMode);
        attachDragOrClickListener(btnHudToggle, () -> {
            mControlsVisible = !mControlsVisible;
            mAutoHidden = false;
            mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
            GameConfigManager.setShowVirtualController(getContext(), mControlsVisible);
            applyControlsVisibility();
            updateAutoHideMonitor();
        });
        attachEditOnlyDrag(hudFpsContainer);
        attachEditOnlyDrag(stickLeft);
        attachEditOnlyDrag(stickRight);
        attachEditOnlyDrag(btnAbilitySlider);
    }

    private void applyControlsVisibility() {
        final boolean effectiveVisible = mControlsVisible && (!mAutoHidden || mEditMode);
        if (controlsContainer != null) {
            controlsContainer.setVisibility(effectiveVisible ? View.VISIBLE : View.GONE);
        }
        if (hudWakeOverlay != null) {
            final boolean wakeActive = mControlsVisible && mAutoHidden && !mEditMode && !mPauseOverlayOpen;
            hudWakeOverlay.setVisibility(wakeActive ? View.VISIBLE : View.GONE);
        }
        final boolean autoDimmed = mControlsVisible && mAutoHidden && !mEditMode;
        if (btnHudPause != null) {
            btnHudPause.setAlpha(effectiveVisible ? 0.88f : (autoDimmed ? 0.32f : 0.58f));
        }
        // Keep the HUD hide/show eye button ALWAYS visible & clearly styled with slash state when manually hidden.
        if (btnHudToggle != null) {
            btnHudToggle.setVisibility(View.VISIBLE);
            btnHudToggle.setAlpha(effectiveVisible ? 0.88f : (autoDimmed ? 0.32f : 0.72f));
            if (btnHudToggle instanceof DanteSigilButtonView) {
                ((DanteSigilButtonView) btnHudToggle).setToggledOff(!mControlsVisible);
            }
        }
        if (btnHudEdit != null) {
            btnHudEdit.setVisibility(View.VISIBLE);
            btnHudEdit.setAlpha(mEditMode ? 1f : (effectiveVisible ? 0.88f : (autoDimmed ? 0.32f : 0.58f)));
        }
        if (!effectiveVisible) {
            releaseAllInputs();
        }
    }

    private HudControlEntry findEntryForView(View v) {
        for (HudControlEntry e : mEditableEntries) {
            if (e.view == v) return e;
        }
        return null;
    }

    private void selectEditableEntry(HudControlEntry entry) {
        mSelectedEntry = entry;
        seekbarEditorScale.setEnabled(entry != null);
        updateEditorSelectionHighlights();
        if (entry != null) {
            int pct = Math.round(entry.scale * 100f);
            if (tvEditorSelected != null) {
                tvEditorSelected.setText(getContext().getString(R.string.editor_selected_fmt, entry.label, pct));
            }
            if (seekbarEditorScale != null) {
                mUpdatingSeekBar = true;
                seekbarEditorScale.setProgress(Math.max(0, Math.min(160, pct - 60)));
                mUpdatingSeekBar = false;
            }
        }
    }

    private void updateEditorSelectionHighlights() {
        for (HudControlEntry entry : mEditableEntries) entry.view.setForeground(null);
        if (!mEditMode || mSelectedEntry == null) return;
        GradientDrawable selection = new GradientDrawable();
        selection.setColor(Color.TRANSPARENT);
        selection.setCornerRadius(8 * getResources().getDisplayMetrics().density);
        selection.setStroke(Math.max(1, Math.round(getResources().getDisplayMetrics().density)), 0xFFD4A762);
        mSelectedEntry.view.setForeground(selection);
    }

    private void enterEditMode() {
        if (mEditMode) return;
        // Cancel held inputs before routing the next touches to the editor.
        long now = android.os.SystemClock.uptimeMillis();
        MotionEvent cancel = MotionEvent.obtain(now, now, MotionEvent.ACTION_CANCEL, 0f, 0f, 0);
        controlsContainer.dispatchTouchEvent(cancel);
        cancel.recycle();
        releaseAllInputs();
        mEditMode = true;
        if (btnAbilitySlider != null) {
            btnAbilitySlider.setEditMode(true);
        }
        // Absorb empty-space touches while editing instead of sending them to the SDL surface.
        setClickable(true);
        mAutoHidden = false;
        mControlsVisible = true;
        applyControlsVisibility();
        updateAutoHideMonitor();
        if (mPauseOverlayOpen) setPauseOverlayVisible(false);
        setupFpsCounter();
        syncOpacityBar();
        if (layoutHudEditorBar != null) {
            layoutHudEditorBar.setTranslationX(0f);
            layoutHudEditorBar.setTranslationY(0f);
            layoutHudEditorBar.setVisibility(View.VISIBLE);
        }
        selectEditableEntry(null);
        tvEditorSelected.setText(R.string.editor_tap_hint);
        seekbarEditorScale.setEnabled(false);
    }

    private void exitEditMode(boolean save) {
        mEditMode = false;
        if (btnAbilitySlider != null) {
            btnAbilitySlider.setEditMode(false);
        }
        setClickable(false);
        mAutoHidden = false;
        mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
        mControlsVisible = GameConfigManager.isShowVirtualController(getContext());
        applyControlsVisibility();
        setupFpsCounter();
        updateAutoHideMonitor();
        if (layoutHudEditorBar != null) {
            layoutHudEditorBar.setVisibility(View.GONE);
        }
        updateEditorSelectionHighlights();
        if (!save) {
            loadAllHudTransforms();
            stagedOpacity = GameConfigManager.getControllerOpacity(getContext());
            applyOpacity();
        }
        if (save) {
            saveAllHudTransforms();
            Toast.makeText(getContext(), R.string.editor_saved_toast, Toast.LENGTH_SHORT).show();
        }
    }

    private void syncOpacityBar() {
        int position = 0;
        for (int i = 1; i < OPACITIES.length; i++) {
            if (Math.abs(stagedOpacity - OPACITIES[i]) < Math.abs(stagedOpacity - OPACITIES[position])) position = i;
        }
        opacityBar.setProgress(position);
        applyOpacity();
    }

    @SuppressLint("ClickableViewAccessibility")
    private void setupEditorToolbar() {
        // The header doubles as a drag handle so no control is trapped behind the palette.
        final float[] start = new float[4];
        tvEditorSelected.setOnTouchListener((v,event) -> {
            View bar = layoutHudEditorBar;
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                start[0] = event.getRawX();
                start[1] = event.getRawY();
                start[2] = bar.getTranslationX();
                start[3] = bar.getTranslationY();
            } else if (event.getActionMasked() == MotionEvent.ACTION_MOVE) {
                Insets insets = hudInsets();
                bar.setTranslationX(GamePerformance.clampOffset(start[2]+event.getRawX()-start[0],
                        insets.left-bar.getLeft(), getWidth()-insets.right-bar.getRight()));
                bar.setTranslationY(GamePerformance.clampOffset(start[3]+event.getRawY()-start[1],
                        insets.top-bar.getTop(), getHeight()-insets.bottom-bar.getBottom()));
            }
            return true;
        });
        opacityBar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int position, boolean fromUser) {
                if (!fromUser || !mEditMode) return;
                stagedOpacity = OPACITIES[position];
                applyOpacity();
            }
            @Override public void onStartTrackingTouch(SeekBar bar) {}
            @Override public void onStopTrackingTouch(SeekBar bar) {}
        });

        if (seekbarEditorScale != null) {
            seekbarEditorScale.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                @Override
                public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                    if (mUpdatingSeekBar || mSelectedEntry == null) return;
                    int pct = 60 + progress;
                    float scale = pct / 100f;
                    mSelectedEntry.scale = scale;
                    mSelectedEntry.view.setScaleX(scale);
                    mSelectedEntry.view.setScaleY(scale);
                    applyHudPosition(mSelectedEntry);
                    if (tvEditorSelected != null) {
                        tvEditorSelected.setText(getContext().getString(R.string.editor_selected_fmt, mSelectedEntry.label, pct));
                    }
                }
                @Override public void onStartTrackingTouch(SeekBar seekBar) {}
                @Override public void onStopTrackingTouch(SeekBar seekBar) {}
            });
        }

        Button btnReset = findViewById(R.id.btn_editor_reset);
        if (btnReset != null) {
            btnReset.setOnClickListener(v -> {
                stagedOpacity = 70;
                syncOpacityBar();
                // Stage the reset just like drag and scale. Commit only on Done.
                for (HudControlEntry entry : mEditableEntries) {
                    entry.tx = entry.ty = 0f;
                    entry.scale = 1f;
                    entry.view.setScaleX(1f);
                    entry.view.setScaleY(1f);
                    applyHudPosition(entry);
                }
                if (mSelectedEntry != null) {
                    selectEditableEntry(mSelectedEntry);
                }
                Toast.makeText(getContext(), R.string.hud_layout_reset_toast, Toast.LENGTH_SHORT).show();
            });
        }

        findViewById(R.id.btn_editor_cancel).setOnClickListener(v -> exitEditMode(false));
        Button btnDone = findViewById(R.id.btn_editor_done);
        if (btnDone != null) {
            btnDone.setOnClickListener(v -> exitEditMode(true));
        }
    }

    private void setupPauseOverlay() {
        Button btnResume = findViewById(R.id.btn_pause_resume);
        if (btnResume != null) {
            btnResume.setOnClickListener(v -> setPauseOverlayVisible(false));
        }

        Button btnSendStart = findViewById(R.id.btn_pause_send_start);
        if (btnSendStart != null) {
            btnSendStart.setOnClickListener(v -> {
                setPauseOverlayVisible(false);
                sendStartPulse();
            });
        }

        Button btnEditHud = findViewById(R.id.btn_pause_edit_hud);
        if (btnEditHud != null) {
            btnEditHud.setOnClickListener(v -> enterEditMode());
        }

        Button btnToggleControls = findViewById(R.id.btn_pause_toggle_controls);
        if (btnToggleControls != null) {
            btnToggleControls.setOnClickListener(v -> {
                mControlsVisible = !mControlsVisible;
                mAutoHidden = false;
                mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
                GameConfigManager.setShowVirtualController(getContext(), mControlsVisible);
                applyControlsVisibility();
                updateAutoHideMonitor();
            });
        }

        if (switchPauseCamSwipe != null) {
            switchPauseCamSwipe.setOnCheckedChangeListener((bv, isChecked) -> {
                mCameraSwipeEnabled = isChecked;
                GameConfigManager.setTouchCameraSwipeEnabled(getContext(), isChecked);
                if (!isChecked) stopCameraSwipe();
            });
        }

        if (seekbarPauseCamSens != null) {
            seekbarPauseCamSens.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                @Override
                public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                    int pct = 50 + progress;
                    mCameraSensitivity = pct / 100f;
                    if (tvPauseCamSens != null) {
                        tvPauseCamSens.setText(getContext().getString(R.string.pause_cam_sens_fmt, pct));
                    }
                    if (fromUser) {
                        GameConfigManager.setCameraSensitivity(getContext(), pct);
                    }
                }
                @Override public void onStartTrackingTouch(SeekBar seekBar) {}
                @Override public void onStopTrackingTouch(SeekBar seekBar) {}
            });
        }

        Button btnGoLauncher = findViewById(R.id.btn_pause_go_launcher);
        if (btnGoLauncher != null) {
            btnGoLauncher.setOnClickListener(v -> {
                closePauseOverlayForNavigation();
                if (hostCallback != null) {
                    hostCallback.onReturnToLauncherRequested();
                }
            });
        }

        Button btnExit = findViewById(R.id.btn_pause_exit);
        if (btnExit != null) {
            btnExit.setOnClickListener(v -> {
                closePauseOverlayForNavigation();
                if (hostCallback != null) {
                    hostCallback.onExitGameRequested();
                }
            });
        }

        syncPauseOverlayControls();
    }

    private void syncPauseOverlayControls() {
        Context ctx = getContext();
        if (switchPauseCamSwipe != null) {
            switchPauseCamSwipe.setChecked(GameConfigManager.isTouchCameraSwipeEnabled(ctx));
        }
        int pct = GameConfigManager.getCameraSensitivity(ctx);
        if (seekbarPauseCamSens != null) {
            seekbarPauseCamSens.setProgress(Math.max(0, Math.min(250, pct - 50)));
        }
        if (tvPauseCamSens != null) {
            tvPauseCamSens.setText(ctx.getString(R.string.pause_cam_sens_fmt, pct));
        }
    }

    // The outgoing Activity stays muted until a gameplay resume actually occurs.
    private void closePauseOverlayForNavigation() {
        mPauseOverlayOpen = false;
        if (layoutPauseOverlay != null) layoutPauseOverlay.setVisibility(View.GONE);
    }

    private void setPauseOverlayVisible(boolean visible) {
        mPauseOverlayOpen = visible;
        if (visible) {
            mAutoHidden = false;
            applyControlsVisibility();
            TextView summary = findViewById(R.id.pause_frame_summary);
            boolean ready = stats.seconds() > 0 && hostCallback != null
                    && GameConfigManager.isShowFpsEnabled(getContext());
            int actualMode = MainActivity.activeRenderer();
            String backend = actualMode > 0 ? RendererSession.label(getContext(), actualMode) : "";
            summary.setVisibility(ready || actualMode > 0 ? View.VISIBLE : View.GONE);
            if (!ready) summary.setText(backend);
            if (ready) {
                int edge = hostCallback.sessionEdge();
                String resolution = edge > 0 ? edge + "p" : getContext().getString(R.string.native_output);
                summary.setText((backend.isEmpty() ? "" : backend + " · ") +
                        getContext().getString(R.string.pause_frame_stats, resolution,
                        hostCallback.sessionCap(), stats.seconds(), stats.average(), stats.lowest()));
            }
            syncPauseOverlayControls();
            releaseAllInputs();
        }
        if (layoutPauseOverlay != null) {
            layoutPauseOverlay.setVisibility(visible ? View.VISIBLE : View.GONE);
        }
        if (!visible) {
            mLastTouchActivityMs = android.os.SystemClock.uptimeMillis();
        }
        updateAutoHideMonitor();
        if (hostCallback != null) {
            hostCallback.onPauseStateChanged(visible);
        }
    }

    private boolean handleDragEvent(View view, MotionEvent event, float[] dragState) {
        HudControlEntry entry = findEntryForView(view);
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                selectEditableEntry(entry);
                dragState[0] = event.getRawX();
                dragState[1] = event.getRawY();
                dragState[2] = view.getTranslationX();
                dragState[3] = view.getTranslationY();
                return true;
            case MotionEvent.ACTION_MOVE:
                if (entry != null) {
                    float newTx = dragState[2] + (event.getRawX() - dragState[0]);
                    float newTy = dragState[3] + (event.getRawY() - dragState[1]);
                    entry.tx = newTx;
                    entry.ty = newTy;
                    applyHudPosition(entry);
                    entry.tx = view.getTranslationX();
                    entry.ty = view.getTranslationY();
                }
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                return true;
        }
        return true;
    }

    @SuppressLint("ClickableViewAccessibility")
    private void attachEditOnlyDrag(View view) {
        if (view == null) return;
        final float[] dragState = new float[4];
        view.setOnTouchListener((v, event) -> {
            if (mEditMode) {
                return handleDragEvent(v, event, dragState);
            }
            return false;
        });
    }

    @SuppressLint("ClickableViewAccessibility")
    private void attachDragOrClickListener(View view, Runnable onClick) {
        if (view == null) return;
        view.setOnClickListener(v -> {
            if (!mEditMode) onClick.run();
        });
        final float[] dragState = new float[4];
        view.setOnTouchListener((v, event) -> {
            if (mEditMode) {
                return handleDragEvent(v, event, dragState);
            }
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    v.setPressed(true);
                    return true;
                case MotionEvent.ACTION_MOVE:
                    return v.isPressed();
                case MotionEvent.ACTION_UP:
                    v.setPressed(false);
                    if (event.getX() >= 0 && event.getY() >= 0 && event.getX() < v.getWidth()
                            && event.getY() < v.getHeight()) v.performClick();
                    return true;
                case MotionEvent.ACTION_CANCEL:
                    v.setPressed(false);
                    return true;
            }
            return false;
        });
    }

    @SuppressLint("ClickableViewAccessibility")
    private void bindButtonTouch(View view, int keyCode) {
        if (view == null) return;
        final float[] dragState = new float[4];
        final int[] activePointerId = {-1};
        final Runnable forceRelease = () -> {
            if (activePointerId[0] != -1 || view.isPressed()) {
                activePointerId[0] = -1;
                dispatchButton(keyCode, false);
                if (view.isPressed()) view.setPressed(false);
            }
        };
        mInputReleaseHooks.add(forceRelease);
        view.setOnTouchListener((v, event) -> {
            if (mEditMode) {
                return handleDragEvent(v, event, dragState);
            }
            final int action = event.getActionMasked();
            final int idx = event.getActionIndex();
            switch (action) {
                case MotionEvent.ACTION_DOWN:
                    activePointerId[0] = event.getPointerId(idx);
                    dispatchButton(keyCode, true);
                    if (!v.isPressed()) v.setPressed(true);
                    return true;
                case MotionEvent.ACTION_POINTER_DOWN:
                    if (activePointerId[0] == -1) {
                        activePointerId[0] = event.getPointerId(idx);
                        dispatchButton(keyCode, true);
                        if (!v.isPressed()) v.setPressed(true);
                    }
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (activePointerId[0] != -1) {
                        if (event.findPointerIndex(activePointerId[0]) == -1) {
                            forceRelease.run();
                        }
                        return true;
                    }
                    return false;
                case MotionEvent.ACTION_POINTER_UP:
                    if (activePointerId[0] != -1 && event.getPointerId(idx) == activePointerId[0]) {
                        forceRelease.run();
                        return true;
                    }
                    return activePointerId[0] != -1;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    forceRelease.run();
                    return true;
            }
            return false;
        });
    }

    @SuppressLint("ClickableViewAccessibility")
    private void bindTriggerTouch(View view, int keyCode, int axis) {
        if (view == null) return;
        final float[] dragState = new float[4];
        final int[] activePointerId = {-1};
        final Runnable forceRelease = () -> {
            if (activePointerId[0] != -1 || view.isPressed()) {
                activePointerId[0] = -1;
                dispatchButton(keyCode, false);
                dispatchAnalog(axis, 0.0f);
                if (view.isPressed()) view.setPressed(false);
            }
        };
        mInputReleaseHooks.add(forceRelease);
        view.setOnTouchListener((v, event) -> {
            if (mEditMode) {
                return handleDragEvent(v, event, dragState);
            }
            final int action = event.getActionMasked();
            final int idx = event.getActionIndex();
            switch (action) {
                case MotionEvent.ACTION_DOWN:
                    activePointerId[0] = event.getPointerId(idx);
                    dispatchButton(keyCode, true);
                    dispatchAnalog(axis, 1.0f);
                    if (!v.isPressed()) v.setPressed(true);
                    return true;
                case MotionEvent.ACTION_POINTER_DOWN:
                    if (activePointerId[0] == -1) {
                        activePointerId[0] = event.getPointerId(idx);
                        dispatchButton(keyCode, true);
                        dispatchAnalog(axis, 1.0f);
                        if (!v.isPressed()) v.setPressed(true);
                    }
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (activePointerId[0] != -1) {
                        if (event.findPointerIndex(activePointerId[0]) == -1) {
                            forceRelease.run();
                        }
                        return true;
                    }
                    return false;
                case MotionEvent.ACTION_POINTER_UP:
                    if (activePointerId[0] != -1 && event.getPointerId(idx) == activePointerId[0]) {
                        forceRelease.run();
                        return true;
                    }
                    return activePointerId[0] != -1;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    forceRelease.run();
                    return true;
            }
            return false;
        });
    }

    // The pause overlay sends a short synthetic START. It owns the release
    // until focus is lost or a real touch takes over the virtual button.
    private boolean startPulseActive;
    private final Runnable releaseStartPulse = this::finishStartPulse;

    private void finishStartPulse() {
        if (!startPulseActive) return;
        handler.removeCallbacks(releaseStartPulse);
        startPulseActive = false;
        dispatchButton(KeyEvent.KEYCODE_BUTTON_START, false);
    }

    private void sendStartPulse() {
        if (startPulseActive || (btnStart != null && btnStart.isPressed())) return;
        dispatchButton(KeyEvent.KEYCODE_BUTTON_START, true);
        startPulseActive = true;
        if (!handler.postDelayed(releaseStartPulse, 90L)) finishStartPulse();
    }

    private void dispatchButton(int keyCode, boolean pressed) {
        if (keyCode == KeyEvent.KEYCODE_BUTTON_START && startPulseActive) {
            handler.removeCallbacks(releaseStartPulse);
            startPulseActive = false;
            if (pressed) return; // Already down. The finger now owns the release.
        }
        try {
            if (pressed) {
                SDLControllerManager.onNativePadDown(VIRTUAL_DEVICE_ID, keyCode);
            } else {
                SDLControllerManager.onNativePadUp(VIRTUAL_DEVICE_ID, keyCode);
            }
        } catch (Throwable ignored) {}
    }

    private void dispatchKey(int keyCode, boolean pressed) {
        try {
            if (pressed) {
                SDLControllerManager.onNativePadDown(VIRTUAL_DEVICE_ID, keyCode);
            } else {
                SDLControllerManager.onNativePadUp(VIRTUAL_DEVICE_ID, keyCode);
            }
        } catch (Throwable ignored) {}
    }

    private void dispatchAnalog(int axis, float value) {
        if (axis < 0 || axis >= pendingStickValues.length) {
            sendAnalog(axis, value);
            return;
        }

        int mask = 1 << axis;
        float previous = mLastAxisValues[axis];
        // Send the initial movement and return to neutral immediately, even for quick taps.
        if (value == 0f || previous == 0f || Float.isNaN(previous)) {
            if ((pendingStickAxes & mask) != 0) {
                pendingStickAxes &= ~mask;
                if (pendingStickAxes == 0) handler.removeCallbacks(flushStickMotion);
            }
            sendAnalog(axis, value);
            return;
        }

        // Coalesce analog JNI updates via Handler (12 ms) instead of postOnAnimation()
        // so stick motion does NOT schedule Choreographer/HWUI vsync traversals on UI/RenderThread.
        if (pendingStickAxes == 0) handler.postDelayed(flushStickMotion, 12L);
        pendingStickValues[axis] = value;
        pendingStickAxes |= mask;
    }

    private void flushStickMotion() {
        int axes = pendingStickAxes;
        pendingStickAxes = 0;
        for (int axis = 0; axis < pendingStickValues.length; axis++) {
            if ((axes & (1 << axis)) != 0) sendAnalog(axis, pendingStickValues[axis]);
        }
    }

    private void sendAnalog(int axis, float value) {
        if (axis >= 0 && axis < mLastAxisValues.length) {
            float prev = mLastAxisValues[axis];
            if (!Float.isNaN(prev)) {
                if (value == prev) {
                    return;
                }
                if (value != 0f && Math.abs(value) < 0.995f && Math.abs(value - prev) < 0.008f) {
                    return;
                }
            }
            mLastAxisValues[axis] = value;
        }
        try {
            SDLControllerManager.onNativeJoy(VIRTUAL_DEVICE_ID, axis, value);
        } catch (Throwable ignored) {}
    }
}
