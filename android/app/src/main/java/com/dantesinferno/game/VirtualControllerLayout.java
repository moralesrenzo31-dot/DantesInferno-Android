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

    private View controlsContainer;
    private View cameraSwipeView;
    private VirtualJoystickView stickLeft;
    private VirtualJoystickView stickRight;
    private VirtualDpadView dpad;

    private View btnA, btnB, btnX, btnY;
    private View btnLb, btnLt, btnRb, btnRt;
    private View btnStart, btnSelect, btnL3, btnR3;

    // Top Minimalist Utility Sigils
    private View btnHudPause, btnHudEdit, btnHudToggle;

    // Real-Time FPS HUD (2 Hz handler poll instead of 120 Hz Choreographer callback)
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
    private boolean mEditMode = false;
    private final List<HudControlEntry> mEditableEntries = new ArrayList<>();
    private HudControlEntry mSelectedEntry = null;
    private View layoutHudEditorBar;
    private TextView tvEditorSelected;
    private SeekBar seekbarEditorScale;
    private boolean mUpdatingSeekBar = false;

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

    public boolean isPauseOverlayOpen() {
        return mPauseOverlayOpen;
    }

    public void togglePauseOverlay() {
        if (mEditMode) {
            exitEditMode(true);
        }
        setPauseOverlayVisible(!mPauseOverlayOpen);
    }

    public void refreshPreferences() {
        Context ctx = getContext();
        mCameraSwipeEnabled = GameConfigManager.isTouchCameraSwipeEnabled(ctx);
        mCameraSensitivity = GameConfigManager.getCameraSensitivity(ctx) / 100f;
        applyOpacity();
        mControlsVisible = GameConfigManager.isShowVirtualController(ctx);
        applyControlsVisibility();
        loadAllHudTransforms();
        syncPauseOverlayControls();
    }

    private void init() {
        setFocusable(false);
        setFocusableInTouchMode(false);
        setClipChildren(false);
        setClipToPadding(false);

        LayoutInflater.from(getContext()).inflate(R.layout.layout_virtual_controller, this, true);

        registerVirtualJoystick();
        bindViews();
        registerEditableControls();
        refreshPreferences();
        setupListeners();
        setupTopUtilityListeners();
        setupEditorToolbar();
        setupPauseOverlay();
        setupFpsCounter();
    }

    private void applyOpacity() {
        int opacity = GameConfigManager.getControllerOpacity(getContext());
        float raw = Math.max(0.15f, Math.min(1.0f, opacity / 100f));
        // Etched glass sigils are already 87-91% transparent in their fills; keep hairlines
        // effortlessly legible against bright lava/snow at default 70% while allowing ghost 25%.
        float alpha = 0.25f + 0.75f * raw;
        // Never set alpha < 1.0 on full-screen MATCH_PARENT controlsContainer: Android HWUI
        // allocates a full-screen 3200x1440 (18.4 MB) offscreen saveLayerAlpha FBO on every
        // joystick/button redraw. Apply alpha per control leaf instead.
        if (controlsContainer != null) {
            controlsContainer.setAlpha(1.0f);
        }
        View[] controlViews = {
            stickLeft, stickRight, dpad,
            btnA, btnB, btnX, btnY,
            btnLt, btnLb, btnRt, btnRb,
            btnStart, btnSelect, btnL3, btnR3
        };
        for (View v : controlViews) {
            if (v != null) {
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
        dpad = findViewById(R.id.dpad);

        btnA = findViewById(R.id.btn_a);
        btnB = findViewById(R.id.btn_b);
        btnX = findViewById(R.id.btn_x);
        btnY = findViewById(R.id.btn_y);

        btnLt = findViewById(R.id.btn_lt);
        btnLb = findViewById(R.id.btn_lb);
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

        layoutHudEditorBar = findViewById(R.id.layout_hud_editor_bar);
        tvEditorSelected = findViewById(R.id.tv_editor_selected);
        seekbarEditorScale = findViewById(R.id.seekbar_editor_scale);

        layoutPauseOverlay = findViewById(R.id.layout_pause_overlay);
        switchPauseCamSwipe = findViewById(R.id.switch_pause_cam_swipe);
        tvPauseCamSens = findViewById(R.id.tv_pause_cam_sens);
        seekbarPauseCamSens = findViewById(R.id.seekbar_pause_cam_sens);
    }

    private void registerEditableControls() {
        mEditableEntries.clear();
        addEditable("fps_hud", "FPS", hudFpsContainer);
        addEditable("hud_pause", "Menú Pausa", btnHudPause);
        addEditable("hud_edit", "Editar HUD", btnHudEdit);
        addEditable("hud_toggle", "Ocultar HUD", btnHudToggle);
        addEditable("btn_lt", "Bloqueo LT", btnLt);
        addEditable("btn_lb", "Magia LB", btnLb);
        addEditable("btn_rt", "Agarre RT", btnRt);
        addEditable("btn_rb", "Usar RB", btnRb);
        addEditable("stick_left", "Stick Izquierdo", stickLeft);
        addEditable("dpad", "Cruceta", dpad);
        addEditable("btn_l3", "L3", btnL3);
        addEditable("btn_select", "BACK", btnSelect);
        addEditable("btn_start", "START", btnStart);
        addEditable("btn_r3", "R3", btnR3);
        addEditable("stick_right", "Stick Derecho", stickRight);
        addEditable("btn_y", "Fuerte Y", btnY);
        addEditable("btn_x", "Ligero X", btnX);
        addEditable("btn_b", "Cruz B", btnB);
        addEditable("btn_a", "Salto A", btnA);
    }

    private void addEditable(String key, String label, View v) {
        if (v != null) {
            mEditableEntries.add(new HudControlEntry(key, label, v));
        }
    }

    private void loadAllHudTransforms() {
        SharedPreferences prefs = getContext().getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE);
        String p = GameConfigManager.HUD_PREF_PREFIX;
        for (HudControlEntry e : mEditableEntries) {
            e.tx = prefs.getFloat(p + e.key + "_tx", 0f);
            e.ty = prefs.getFloat(p + e.key + "_ty", 0f);
            e.scale = Math.max(0.6f, Math.min(1.6f, prefs.getFloat(p + e.key + "_sc", 1.0f)));
            e.view.setTranslationX(e.tx);
            e.view.setTranslationY(e.ty);
            e.view.setScaleX(e.scale);
            e.view.setScaleY(e.scale);
        }
    }

    private void saveAllHudTransforms() {
        SharedPreferences.Editor ed = getContext().getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE).edit();
        String p = GameConfigManager.HUD_PREF_PREFIX;
        for (HudControlEntry e : mEditableEntries) {
            ed.putFloat(p + e.key + "_tx", e.tx);
            ed.putFloat(p + e.key + "_ty", e.ty);
            ed.putFloat(p + e.key + "_sc", e.scale);
        }
        ed.apply();
    }

    private void setupFpsCounter() {
        boolean showFps = GameConfigManager.isShowFpsEnabled(getContext());
        if (hudFpsContainer == null) return;

        if (!showFps) {
            hudFpsContainer.setVisibility(View.GONE);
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
                    float nativeFps = 0.0f;
                    float nativeFt = 0.0f;
                    try {
                        nativeFps = MainActivity.nativeGetEngineFps();
                        nativeFt = MainActivity.nativeGetEngineFrametime();
                    } catch (Throwable ignored) {}

                    if (tvHudFps != null) {
                        final String fpsText;
                        final int fpsColor;
                        if (nativeFps > 0.0f) {
                            int roundedFps = Math.round(nativeFps);
                            fpsText = roundedFps + " FPS";
                            if (roundedFps >= 50) {
                                fpsColor = 0xFF7EE787;
                            } else if (roundedFps >= 35) {
                                fpsColor = 0xFFE5BA73;
                            } else {
                                fpsColor = 0xFFE85D54;
                            }
                        } else {
                            fpsText = "-- FPS";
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
                            : "-- ms";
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
        boolean shouldRun = active && !mPauseOverlayOpen && GameConfigManager.isShowFpsEnabled(getContext());
        if (mFpsPollRunnable != null) {
            handler.removeCallbacks(mFpsPollRunnable);
        }
        mFpsPollingActive = shouldRun;
        if (shouldRun && mFpsPollRunnable != null && isAttachedToWindow()) {
            handler.postDelayed(mFpsPollRunnable, 1000L);
        }
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        if (mFpsPollRunnable != null && GameConfigManager.isShowFpsEnabled(getContext()) && !mPauseOverlayOpen) {
            setFpsPollingActive(true);
        }
    }

    @Override
    protected void onDetachedFromWindow() {
        stopCameraSwipe();
        for (int axis = 0; axis < 2; axis++) {
            if (!Float.isNaN(mLastAxisValues[axis])) dispatchAnalog(axis, 0f);
        }
        handler.removeCallbacks(flushStickMotion);
        pendingStickAxes = 0;
        super.onDetachedFromWindow();
        mFpsPollingActive = false;
        if (mFpsPollRunnable != null) {
            handler.removeCallbacks(mFpsPollRunnable);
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

        if (dpad != null) {
            dpad.setOnDpadListener((up, down, left, right, hatX, hatY) -> {
                if (mEditMode) return;
                try {
                    SDLControllerManager.onNativeHat(VIRTUAL_DEVICE_ID, 0, hatX, hatY);
                } catch (Throwable ignored) {}
                dispatchKey(KeyEvent.KEYCODE_DPAD_UP, up);
                dispatchKey(KeyEvent.KEYCODE_DPAD_DOWN, down);
                dispatchKey(KeyEvent.KEYCODE_DPAD_LEFT, left);
                dispatchKey(KeyEvent.KEYCODE_DPAD_RIGHT, right);
            });
        }

        setupCameraSwipeZone();

        bindButtonTouch(btnA, KeyEvent.KEYCODE_BUTTON_A);
        bindButtonTouch(btnB, KeyEvent.KEYCODE_BUTTON_B);
        bindButtonTouch(btnX, KeyEvent.KEYCODE_BUTTON_X);
        bindButtonTouch(btnY, KeyEvent.KEYCODE_BUTTON_Y);

        bindButtonTouch(btnLb, KeyEvent.KEYCODE_BUTTON_L1);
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
                        handler.removeCallbacks(mResetCamSwipeRunnable);
                        return true;
                    }
                    break;
                case MotionEvent.ACTION_MOVE:
                    if (mCameraPointerId != -1) {
                        int pIdx = event.findPointerIndex(mCameraPointerId);
                        if (pIdx != -1) {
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

    private void stopCameraSwipe() {
        mCameraPointerId = -1;
        mCamResetPending = false;
        handler.removeCallbacks(mResetCamSwipeRunnable);
        mSmoothCamX = 0f;
        mSmoothCamY = 0f;
        dispatchAnalog(2, 0f);
        dispatchAnalog(3, 0f);
    }

    private void setupTopUtilityListeners() {
        attachDragOrClickListener(btnHudPause, () -> setPauseOverlayVisible(!mPauseOverlayOpen));
        attachDragOrClickListener(btnHudEdit, () -> {
            if (mEditMode) {
                exitEditMode(true);
            } else {
                enterEditMode();
            }
        });
        attachDragOrClickListener(btnHudToggle, () -> {
            mControlsVisible = !mControlsVisible;
            GameConfigManager.setShowVirtualController(getContext(), mControlsVisible);
            applyControlsVisibility();
        });
        attachEditOnlyDrag(hudFpsContainer);
        attachEditOnlyDrag(stickLeft);
        attachEditOnlyDrag(stickRight);
        attachEditOnlyDrag(dpad);
    }

    private void applyControlsVisibility() {
        if (controlsContainer != null) {
            controlsContainer.setVisibility(mControlsVisible ? View.VISIBLE : View.GONE);
        }
        if (btnHudPause != null) {
            btnHudPause.setAlpha(mControlsVisible ? 0.85f : 0.55f);
        }
        // Keep the top screen completely clutter-free during normal gameplay (Edit & Hide live
        // inside the Pause Menu); only show the ghost quick-restore eye sigil when HUD is hidden.
        if (btnHudToggle != null) {
            btnHudToggle.setVisibility(mControlsVisible ? View.GONE : View.VISIBLE);
            btnHudToggle.setAlpha(0.55f);
        }
        if (btnHudEdit != null) {
            btnHudEdit.setVisibility(View.GONE);
        }
        if (!mControlsVisible) {
            stopCameraSwipe();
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
        updateEditorSelectionHighlights();
        if (entry != null) {
            int pct = Math.round(entry.scale * 100f);
            if (tvEditorSelected != null) {
                tvEditorSelected.setText(getContext().getString(R.string.editor_selected_fmt, entry.label, pct));
            }
            if (seekbarEditorScale != null) {
                mUpdatingSeekBar = true;
                seekbarEditorScale.setProgress(Math.max(0, Math.min(100, pct - 60)));
                mUpdatingSeekBar = false;
            }
        }
    }

    private void updateEditorSelectionHighlights() {
        for (HudControlEntry e : mEditableEntries) {
            if (!mEditMode) {
                e.view.setForeground(null);
            } else {
                GradientDrawable gd = new GradientDrawable();
                gd.setColor(Color.TRANSPARENT);
                gd.setCornerRadius(12f);
                if (e == mSelectedEntry) {
                    gd.setStroke(5, 0xFFFBBF24);
                } else {
                    gd.setStroke(2, 0x9938BDF8);
                }
                e.view.setForeground(gd);
            }
        }
    }

    private void enterEditMode() {
        mControlsVisible = true;
        applyControlsVisibility();
        setPauseOverlayVisible(false);
        mEditMode = true;
        if (layoutHudEditorBar != null) {
            layoutHudEditorBar.setVisibility(View.VISIBLE);
        }
        if (mSelectedEntry == null && !mEditableEntries.isEmpty()) {
            mSelectedEntry = mEditableEntries.get(0);
        }
        selectEditableEntry(mSelectedEntry);
    }

    private void exitEditMode(boolean save) {
        mEditMode = false;
        if (layoutHudEditorBar != null) {
            layoutHudEditorBar.setVisibility(View.GONE);
        }
        updateEditorSelectionHighlights();
        if (save) {
            saveAllHudTransforms();
            Toast.makeText(getContext(), R.string.editor_saved_toast, Toast.LENGTH_SHORT).show();
        }
    }

    private void setupEditorToolbar() {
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
                GameConfigManager.resetAllHudTransforms(getContext());
                loadAllHudTransforms();
                if (mSelectedEntry != null) {
                    selectEditableEntry(mSelectedEntry);
                }
                Toast.makeText(getContext(), R.string.hud_layout_reset_toast, Toast.LENGTH_SHORT).show();
            });
        }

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
                dispatchButton(KeyEvent.KEYCODE_BUTTON_START, true);
                handler.postDelayed(() -> dispatchButton(KeyEvent.KEYCODE_BUTTON_START, false), 90L);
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
                GameConfigManager.setShowVirtualController(getContext(), mControlsVisible);
                applyControlsVisibility();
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
            syncPauseOverlayControls();
            stopCameraSwipe();
        }
        if (layoutPauseOverlay != null) {
            layoutPauseOverlay.setVisibility(visible ? View.VISIBLE : View.GONE);
        }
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
                    int pw = getWidth();
                    int ph = getHeight();
                    if (pw > 0 && ph > 0) {
                        float minTx = -view.getLeft();
                        float maxTx = pw - view.getRight();
                        float minTy = -view.getTop();
                        float maxTy = ph - view.getBottom();
                        newTx = Math.max(minTx, Math.min(maxTx, newTx));
                        newTy = Math.max(minTy, Math.min(maxTy, newTy));
                    }
                    entry.tx = newTx;
                    entry.ty = newTy;
                    view.setTranslationX(newTx);
                    view.setTranslationY(newTy);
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
        final float[] dragState = new float[4];
        view.setOnTouchListener((v, event) -> {
            if (mEditMode) {
                return handleDragEvent(v, event, dragState);
            }
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    v.setPressed(true);
                    return true;
                case MotionEvent.ACTION_UP:
                    v.setPressed(false);
                    if (onClick != null) onClick.run();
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
        view.setOnTouchListener((v, event) -> {
            if (mEditMode) {
                return handleDragEvent(v, event, dragState);
            }
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    if (!v.isPressed()) v.setPressed(true);
                    dispatchButton(keyCode, true);
                    return true;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    if (v.isPressed()) v.setPressed(false);
                    dispatchButton(keyCode, false);
                    return true;
            }
            return false;
        });
    }

    @SuppressLint("ClickableViewAccessibility")
    private void bindTriggerTouch(View view, int keyCode, int axis) {
        if (view == null) return;
        final float[] dragState = new float[4];
        view.setOnTouchListener((v, event) -> {
            if (mEditMode) {
                return handleDragEvent(v, event, dragState);
            }
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    if (!v.isPressed()) v.setPressed(true);
                    dispatchButton(keyCode, true);
                    dispatchAnalog(axis, 1.0f);
                    return true;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    if (v.isPressed()) v.setPressed(false);
                    dispatchButton(keyCode, false);
                    dispatchAnalog(axis, 0.0f);
                    return true;
            }
            return false;
        });
    }

    private void dispatchButton(int keyCode, boolean pressed) {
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
