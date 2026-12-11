package com.dantesinferno.game;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RadialGradient;
import android.graphics.Shader;
import android.os.SystemClock;
import android.util.AttributeSet;
import android.view.MotionEvent;
import android.view.View;

import androidx.annotation.NonNull;

/**
 * Minimalist Dante's Inferno gothic relic virtual analog stick.
 * Pre-renders BOTH the base ring and sculpted thumb cap into cached Bitmaps on resize
 * so touch/movement performs zero allocations and only two fast drawBitmap() calls.
 */
public class VirtualJoystickView extends View {

    public interface OnJoystickMoveListener {
        void onValueChanged(float x, float y);
    }

    private float density = 1f;
    private float centerX = 0f;
    private float centerY = 0f;
    private float baseRadius = 0f;
    private float knobRadius = 0f;

    private float fingerX = 0f;
    private float fingerY = 0f;
    private float lastDrawnFingerX = Float.NaN;
    private float lastDrawnFingerY = Float.NaN;
    private long lastDrawInvalidateMs = 0L;
    private boolean isPressed = false;
    private int activePointerId = -1;

    // Antique relic gold default (crimson for right dodge stick)
    private int accentColor = 0xFFD4A762;
    private String hintLabel = "";

    private Bitmap baseCacheBitmap;
    private Bitmap idleKnobBitmap;
    private Bitmap pressedKnobBitmap;
    private float knobHalfSize = 0f;

    private OnJoystickMoveListener listener;

    public VirtualJoystickView(Context context) {
        super(context);
        init();
    }

    public VirtualJoystickView(Context context, AttributeSet attrs) {
        super(context, attrs);
        init();
    }

    public VirtualJoystickView(Context context, AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);
        init();
    }

    private void init() {
        setFocusable(false);
        density = getResources().getDisplayMetrics().density;
    }

    public void setAccentColor(int color) {
        if (this.accentColor == color) return;
        this.accentColor = color;
        if (getWidth() > 0 && getHeight() > 0) {
            rebuildCaches(getWidth(), getHeight());
            invalidate();
        }
    }

    public void setHintLabel(String label) {
        this.hintLabel = (label != null) ? label : "";
    }

    public void setOnJoystickMoveListener(OnJoystickMoveListener l) {
        this.listener = l;
    }

    private void recycleCaches() {
        if (baseCacheBitmap != null) {
            baseCacheBitmap.recycle();
            baseCacheBitmap = null;
        }
        if (idleKnobBitmap != null) {
            idleKnobBitmap.recycle();
            idleKnobBitmap = null;
        }
        if (pressedKnobBitmap != null) {
            pressedKnobBitmap.recycle();
            pressedKnobBitmap = null;
        }
    }

    private void rebuildCaches(int w, int h) {
        recycleCaches();
        if (w <= 0 || h <= 0 || baseRadius <= 0f || knobRadius <= 0f) return;

        // 1. Floating Astral Hairline Base Ring (91% transparent — zero heavy dark puck)
        baseCacheBitmap = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas bc = new Canvas(baseCacheBitmap);

        Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        fillPaint.setStyle(Paint.Style.FILL);
        fillPaint.setColor(0x16090605);
        bc.drawCircle(centerX, centerY, baseRadius, fillPaint);

        Paint outerRing = new Paint(Paint.ANTI_ALIAS_FLAG);
        outerRing.setStyle(Paint.Style.STROKE);
        outerRing.setStrokeWidth(0.95f * density);
        outerRing.setColor((accentColor & 0x00FFFFFF) | 0x76000000);
        bc.drawCircle(centerX, centerY, baseRadius, outerRing);

        // Four delicate etched cardinal relic ticks
        Paint notchPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        notchPaint.setStyle(Paint.Style.STROKE);
        notchPaint.setStrokeCap(Paint.Cap.ROUND);
        notchPaint.setStrokeWidth(1.05f * density);
        notchPaint.setColor((accentColor & 0x00FFFFFF) | 0x7A000000);
        float nIn = baseRadius * 0.87f;
        float nOut = baseRadius * 0.98f;
        bc.drawLine(centerX, centerY - nIn, centerX, centerY - nOut, notchPaint);
        bc.drawLine(centerX, centerY + nIn, centerX, centerY + nOut, notchPaint);
        bc.drawLine(centerX - nIn, centerY, centerX - nOut, centerY, notchPaint);
        bc.drawLine(centerX + nIn, centerY, centerX + nOut, centerY, notchPaint);

        // 2. Sculpted Minimalist Relic Thumb Cap (idle & pressed Bitmaps built ONCE)
        int pad = Math.max(4, Math.round(3f * density));
        int kDim = Math.max(8, Math.round((knobRadius + pad) * 2f));
        knobHalfSize = kDim / 2f;

        idleKnobBitmap = buildKnobBitmap(kDim, false);
        pressedKnobBitmap = buildKnobBitmap(kDim, true);
    }

    private Bitmap buildKnobBitmap(int dim, boolean pressed) {
        Bitmap bmp = Bitmap.createBitmap(dim, dim, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(bmp);
        float cx = dim / 2f;
        float cy = dim / 2f;

        Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        fill.setStyle(Paint.Style.FILL);
        if (pressed) {
            fill.setShader(new RadialGradient(
                cx, cy, knobRadius * 1.15f,
                (accentColor & 0x00FFFFFF) | 0x9C000000,
                0x48160C0A,
                Shader.TileMode.CLAMP
            ));
        } else {
            fill.setColor(0x36140E0C);
        }
        c.drawCircle(cx, cy, knobRadius, fill);

        Paint rim = new Paint(Paint.ANTI_ALIAS_FLAG);
        rim.setStyle(Paint.Style.STROKE);
        rim.setStrokeWidth((pressed ? 1.45f : 1.05f) * density);
        rim.setColor(pressed ? 0xFFF7EBD6 : ((accentColor & 0x00FFFFFF) | 0xAE000000));
        c.drawCircle(cx, cy, knobRadius, rim);

        // Delicate etched Templar cross inside the thumb ring
        Paint cross = new Paint(Paint.ANTI_ALIAS_FLAG);
        cross.setStyle(Paint.Style.STROKE);
        cross.setStrokeCap(Paint.Cap.ROUND);
        cross.setStrokeWidth(1.15f * density);
        cross.setColor(pressed ? 0xF0FFF3E0 : ((accentColor & 0x00FFFFFF) | 0x92000000));
        float arm = knobRadius * 0.28f;
        c.drawLine(cx, cy - arm, cx, cy + arm * 1.18f, cross);
        c.drawLine(cx - arm * 0.85f, cy - arm * 0.12f, cx + arm * 0.85f, cy - arm * 0.12f, cross);

        return bmp;
    }

    @Override
    protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        recycleCaches();
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        centerX = w / 2f;
        centerY = h / 2f;
        baseRadius = Math.min(w, h) / 2f - (2.2f * density);
        knobRadius = baseRadius * 0.33f;
        rebuildCaches(w, h);
    }

    @Override
    protected void onDraw(@NonNull Canvas canvas) {
        if (baseRadius <= 0f) return;

        if (baseCacheBitmap == null || baseCacheBitmap.isRecycled()) {
            rebuildCaches(getWidth(), getHeight());
        }
        if (baseCacheBitmap != null) {
            canvas.drawBitmap(baseCacheBitmap, 0f, 0f, null);
        }

        Bitmap knob = isPressed ? pressedKnobBitmap : idleKnobBitmap;
        if (knob != null && !knob.isRecycled()) {
            float left = centerX + fingerX - knobHalfSize;
            float top = centerY + fingerY - knobHalfSize;
            canvas.drawBitmap(knob, left, top, null);
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    @Override
    public boolean onTouchEvent(MotionEvent event) {
        int actionMasked = event.getActionMasked();
        int actionIndex = event.getActionIndex();

        switch (actionMasked) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                if (!isPressed) {
                    activePointerId = event.getPointerId(actionIndex);
                    isPressed = true;
                    updatePosition(event.getX(actionIndex), event.getY(actionIndex), true);
                    return true;
                }
                break;
            }

            case MotionEvent.ACTION_MOVE: {
                if (isPressed) {
                    int pointerIndex = event.findPointerIndex(activePointerId);
                    if (pointerIndex != -1) {
                        updatePosition(event.getX(pointerIndex), event.getY(pointerIndex), false);
                        return true;
                    }
                }
                break;
            }

            case MotionEvent.ACTION_POINTER_UP: {
                if (event.getPointerId(actionIndex) == activePointerId) {
                    resetJoystick();
                    return true;
                }
                break;
            }

            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL: {
                resetJoystick();
                return true;
            }
        }

        return super.onTouchEvent(event);
    }

    private void updatePosition(float touchX, float touchY, boolean forceDraw) {
        float dx = touchX - centerX;
        float dy = touchY - centerY;
        float maxDist = baseRadius * 0.85f;
        if (maxDist <= 0f) return;
        float dist = (float) Math.sqrt(dx * dx + dy * dy);

        if (dist > maxDist && dist > 0f) {
            dx = (dx / dist) * maxDist;
            dy = (dy / dist) * maxDist;
        }

        fingerX = dx;
        fingerY = dy;

        float normX = Math.max(-1.0f, Math.min(1.0f, dx / maxDist));
        float normY = Math.max(-1.0f, Math.min(1.0f, dy / maxDist));

        if (listener != null) {
            listener.onValueChanged(normX, normY);
        }

        // Keep analog input immediate while capping visual knob redraws to <= 10 Hz (>= 10px)
        // so RenderThread does not re-composite full-screen QHD+ HUD frames during heavy combat.
        long nowMs = SystemClock.uptimeMillis();
        float ddx = fingerX - lastDrawnFingerX;
        float ddy = fingerY - lastDrawnFingerY;
        boolean movedEnough = Float.isNaN(lastDrawnFingerX) || (ddx * ddx + ddy * ddy) >= 100.0f;
        if (forceDraw || (movedEnough && (nowMs - lastDrawInvalidateMs) >= 100L)) {
            lastDrawnFingerX = fingerX;
            lastDrawnFingerY = fingerY;
            lastDrawInvalidateMs = nowMs;
            invalidate();
        }
    }

    private void resetJoystick() {
        isPressed = false;
        activePointerId = -1;
        fingerX = 0f;
        fingerY = 0f;
        lastDrawnFingerX = 0f;
        lastDrawnFingerY = 0f;
        lastDrawInvalidateMs = SystemClock.uptimeMillis();
        if (listener != null) {
            listener.onValueChanged(0f, 0f);
        }
        invalidate();
    }
}
