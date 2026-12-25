package com.dantesinferno.game;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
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
    private int knobDim = 0;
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

    @Override
    public boolean hasOverlappingRendering() {
        // Avoids HWUI offscreen saveLayer FBO allocation on every analog redraw when alpha < 1.
        return false;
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

        baseCacheBitmap = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas bc = new Canvas(baseCacheBitmap);
        bc.translate(centerX, centerY);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(density);
        p.setColor(0xACDEC19A);
        float r = baseRadius * .86f;
        for (int i = 0; i < 4; i++) {
            bc.drawArc(-r,-r,r,r, 13,64,false,p);
            bc.drawLine(0,-r*.90f,0,-r*1.08f,p);
            bc.rotate(90f);
        }
        int pad = Math.max(4, Math.round(3f * density));
        knobDim = Math.max(8, Math.round((knobRadius + pad) * 2f));
        knobHalfSize = knobDim / 2f;

        idleKnobBitmap = buildKnobBitmap(knobDim, false);
        // pressedKnobBitmap is rasterized lazily on first press.
    }

    private Bitmap buildKnobBitmap(int dim, boolean pressed) {
        Bitmap bmp = Bitmap.createBitmap(dim, dim, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(bmp);
        float cx = dim / 2f;
        float cy = dim / 2f;

        c.translate(cx, cy);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        float r = knobRadius;
        Path kite = new Path();
        kite.moveTo(0,-r);
        kite.lineTo(.78f*r,0);
        kite.lineTo(0,r);
        kite.lineTo(-.78f*r,0);
        kite.close();
        p.setColor(pressed ? 0xBA701D10 : 0x860F0908);
        c.drawPath(kite,p);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(density * 1.1f);
        p.setColor(pressed ? 0xFFFFF0CF : 0xDFEACC9E);
        c.drawPath(kite,p);
        p.setStyle(Paint.Style.FILL);
        p.setColor(pressed ? 0xFFFFE7BC : accentColor);
        c.scale(.33f,.46f);
        c.drawPath(kite,p);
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
        // Keep a forgiving outer touch halo inside View bounds while preserving the minimalist ring.
        baseRadius = Math.max(8f * density, Math.min(w, h) / 2f - (6.0f * density));
        knobRadius = baseRadius * 0.34f;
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

        Bitmap knob;
        if (isPressed) {
            if ((pressedKnobBitmap == null || pressedKnobBitmap.isRecycled()) && knobDim > 0) {
                pressedKnobBitmap = buildKnobBitmap(knobDim, true);
            }
            knob = pressedKnobBitmap;
        } else {
            knob = idleKnobBitmap;
        }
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
            case MotionEvent.ACTION_DOWN: {
                // Fresh touch stream: replace any prior pointer cleanly without spurious neutral dispatch.
                activePointerId = event.getPointerId(actionIndex);
                isPressed = true;
                updatePosition(event.getX(actionIndex), event.getY(actionIndex), true);
                return true;
            }

            case MotionEvent.ACTION_POINTER_DOWN: {
                if (!isPressed) {
                    activePointerId = event.getPointerId(actionIndex);
                    isPressed = true;
                    updatePosition(event.getX(actionIndex), event.getY(actionIndex), true);
                }
                return true;
            }

            case MotionEvent.ACTION_MOVE: {
                if (isPressed) {
                    int pointerIndex = event.findPointerIndex(activePointerId);
                    if (pointerIndex != -1) {
                        updatePosition(event.getX(pointerIndex), event.getY(pointerIndex), false);
                    } else {
                        // Pointer vanished (e.g. HyperOS edge gesture): never leave stick stuck!
                        resetJoystick();
                    }
                    return true;
                }
                break;
            }

            case MotionEvent.ACTION_POINTER_UP: {
                if (isPressed && event.getPointerId(actionIndex) == activePointerId) {
                    resetJoystick();
                    return true;
                }
                return isPressed;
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

        // Keep analog input immediate while capping visual knob redraws to <= 30 Hz (>= 2dp)
        // for responsive feedback without flooding HWUI RenderThread.
        long nowMs = SystemClock.uptimeMillis();
        float ddx = fingerX - lastDrawnFingerX;
        float ddy = fingerY - lastDrawnFingerY;
        float minMovePx = Math.max(4.0f, 2.0f * density);
        boolean movedEnough = Float.isNaN(lastDrawnFingerX) || (ddx * ddx + ddy * ddy) >= (minMovePx * minMovePx);
        if (forceDraw || (movedEnough && (nowMs - lastDrawInvalidateMs) >= 33L)) {
            lastDrawnFingerX = fingerX;
            lastDrawnFingerY = fingerY;
            lastDrawInvalidateMs = nowMs;
            invalidate();
        }
    }

    public void resetJoystick() {
        boolean wasActive = isPressed || fingerX != 0f || fingerY != 0f;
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
        if (wasActive) {
            invalidate();
        }
    }
}
