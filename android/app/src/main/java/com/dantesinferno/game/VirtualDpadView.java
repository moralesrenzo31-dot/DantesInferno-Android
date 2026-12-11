package com.dantesinferno.game;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.CornerPathEffect;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.util.AttributeSet;
import android.view.MotionEvent;
import android.view.View;

import androidx.annotation.NonNull;

/**
 * Minimalist Dante's Inferno crusader-cross beveled D-Pad.
 * Static cross geometry & etched chevrons are cached once in baseCacheBitmap.
 */
public class VirtualDpadView extends View {

    public interface OnDpadListener {
        void onDpadChanged(boolean up, boolean down, boolean left, boolean right, int hatX, int hatY);
    }

    private float density = 1f;
    private Paint highlightPaint;
    private final RectF tmpRect = new RectF();
    private Bitmap baseCacheBitmap;

    private float centerX = 0f;
    private float centerY = 0f;
    private float radius = 0f;
    private float armWidth = 0f;
    private float cornerRadius = 8f;

    private boolean upPressed = false;
    private boolean downPressed = false;
    private boolean leftPressed = false;
    private boolean rightPressed = false;
    private int activePointerId = -1;

    private OnDpadListener listener;

    public VirtualDpadView(Context context) {
        super(context);
        init();
    }

    public VirtualDpadView(Context context, AttributeSet attrs) {
        super(context, attrs);
        init();
    }

    public VirtualDpadView(Context context, AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);
        init();
    }

    private void init() {
        setFocusable(false);
        density = getResources().getDisplayMetrics().density;
        cornerRadius = 6.5f * density;

        highlightPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        highlightPaint.setStyle(Paint.Style.FILL);
        highlightPaint.setColor(0x78A82B20);
    }

    public void setOnDpadListener(OnDpadListener l) {
        this.listener = l;
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        centerX = w / 2f;
        centerY = h / 2f;
        radius = Math.min(w, h) / 2f - (2.0f * density);
        armWidth = radius * 0.36f;
        rebuildBaseCache(w, h);
    }

    private void rebuildBaseCache(int w, int h) {
        if (baseCacheBitmap != null) {
            baseCacheBitmap.recycle();
            baseCacheBitmap = null;
        }
        if (w <= 0 || h <= 0 || radius <= 0f) return;

        baseCacheBitmap = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(baseCacheBitmap);
        float cx = centerX;
        float cy = centerY;
        float r = radius;
        float aw = armWidth;

        // Single unified continuous hollow Templar Cross contour (zero overlapping box seams)
        Path crossContour = new Path();
        float flare = aw * 1.08f;
        float neck = aw * 0.86f;
        crossContour.moveTo(cx - flare, cy - r);
        crossContour.lineTo(cx + flare, cy - r);
        crossContour.lineTo(cx + neck, cy - neck);
        crossContour.lineTo(cx + r, cy - flare);
        crossContour.lineTo(cx + r, cy + flare);
        crossContour.lineTo(cx + neck, cy + neck);
        crossContour.lineTo(cx + flare, cy + r);
        crossContour.lineTo(cx - flare, cy + r);
        crossContour.lineTo(cx - neck, cy + neck);
        crossContour.lineTo(cx - r, cy + flare);
        crossContour.lineTo(cx - r, cy - flare);
        crossContour.lineTo(cx - neck, cy - neck);
        crossContour.close();

        CornerPathEffect smoothCorners = new CornerPathEffect(4.0f * density);

        Paint basePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        basePaint.setStyle(Paint.Style.FILL);
        basePaint.setPathEffect(smoothCorners);
        basePaint.setColor(0x1E090605);
        c.drawPath(crossContour, basePaint);

        Paint strokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        strokePaint.setStyle(Paint.Style.STROKE);
        strokePaint.setPathEffect(smoothCorners);
        strokePaint.setStrokeWidth(0.95f * density);
        strokePaint.setColor(0x82D8BE90);
        c.drawPath(crossContour, strokePaint);

        // Subtle hollow center diamond sigil
        Paint diamondPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        diamondPaint.setStyle(Paint.Style.STROKE);
        diamondPaint.setStrokeWidth(0.85f * density);
        diamondPaint.setColor(0x72C84B3E);
        float ds = aw * 0.34f;
        Path diamond = new Path();
        diamond.moveTo(cx, cy - ds);
        diamond.lineTo(cx + ds, cy);
        diamond.lineTo(cx, cy + ds);
        diamond.lineTo(cx - ds, cy);
        diamond.close();
        c.drawPath(diamond, diamondPaint);

        // Crisp razor-thin directional chevrons
        Paint chev = new Paint(Paint.ANTI_ALIAS_FLAG);
        chev.setStyle(Paint.Style.STROKE);
        chev.setStrokeCap(Paint.Cap.ROUND);
        chev.setStrokeJoin(Paint.Join.ROUND);
        chev.setStrokeWidth(1.15f * density);
        chev.setColor(0xC8F3E6D0);

        float dist = r * 0.67f;
        float s = aw * 0.25f;
        Path p = new Path();
        // Up
        p.moveTo(cx - s, cy - dist + s * 0.55f);
        p.lineTo(cx, cy - dist - s * 0.55f);
        p.lineTo(cx + s, cy - dist + s * 0.55f);
        // Down
        p.moveTo(cx - s, cy + dist - s * 0.55f);
        p.lineTo(cx, cy + dist + s * 0.55f);
        p.lineTo(cx + s, cy + dist - s * 0.55f);
        // Left
        p.moveTo(cx - dist + s * 0.55f, cy - s);
        p.lineTo(cx - dist - s * 0.55f, cy);
        p.lineTo(cx - dist + s * 0.55f, cy + s);
        // Right
        p.moveTo(cx + dist - s * 0.55f, cy - s);
        p.lineTo(cx + dist + s * 0.55f, cy);
        p.lineTo(cx + dist - s * 0.55f, cy + s);
        c.drawPath(p, chev);
    }

    @Override
    protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        if (baseCacheBitmap != null) {
            baseCacheBitmap.recycle();
            baseCacheBitmap = null;
        }
    }

    @Override
    protected void onDraw(@NonNull Canvas canvas) {
        if (radius <= 0f) return;

        if (baseCacheBitmap == null || baseCacheBitmap.isRecycled()) {
            rebuildBaseCache(getWidth(), getHeight());
        }
        if (baseCacheBitmap != null) {
            canvas.drawBitmap(baseCacheBitmap, 0f, 0f, null);
        }

        float cx = centerX;
        float cy = centerY;
        float r = radius;
        float aw = armWidth;

        if (upPressed) {
            tmpRect.set(cx - aw + density, cy - r + density, cx + aw - density, cy - aw);
            canvas.drawRoundRect(tmpRect, cornerRadius, cornerRadius, highlightPaint);
        }
        if (downPressed) {
            tmpRect.set(cx - aw + density, cy + aw, cx + aw - density, cy + r - density);
            canvas.drawRoundRect(tmpRect, cornerRadius, cornerRadius, highlightPaint);
        }
        if (leftPressed) {
            tmpRect.set(cx - r + density, cy - aw + density, cx - aw, cy + aw - density);
            canvas.drawRoundRect(tmpRect, cornerRadius, cornerRadius, highlightPaint);
        }
        if (rightPressed) {
            tmpRect.set(cx + aw, cy - aw + density, cx + r - density, cy + aw - density);
            canvas.drawRoundRect(tmpRect, cornerRadius, cornerRadius, highlightPaint);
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
                if (activePointerId == -1) {
                    activePointerId = event.getPointerId(actionIndex);
                    updateDpadState(event.getX(actionIndex), event.getY(actionIndex));
                    return true;
                }
                break;
            }

            case MotionEvent.ACTION_MOVE: {
                int pointerIndex = event.findPointerIndex(activePointerId);
                if (pointerIndex != -1) {
                    updateDpadState(event.getX(pointerIndex), event.getY(pointerIndex));
                    return true;
                }
                break;
            }

            case MotionEvent.ACTION_POINTER_UP: {
                if (event.getPointerId(actionIndex) == activePointerId) {
                    resetDpad();
                    return true;
                }
                break;
            }

            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL: {
                resetDpad();
                return true;
            }
        }

        return super.onTouchEvent(event);
    }

    private void updateDpadState(float touchX, float touchY) {
        float dx = touchX - centerX;
        float dy = touchY - centerY;
        float deadzone = radius * 0.18f;

        boolean newUp = (dy < -deadzone) && (Math.abs(dx) <= Math.abs(dy) * 1.5f);
        boolean newDown = (dy > deadzone) && (Math.abs(dx) <= Math.abs(dy) * 1.5f);
        boolean newLeft = (dx < -deadzone) && (Math.abs(dy) <= Math.abs(dx) * 1.5f);
        boolean newRight = (dx > deadzone) && (Math.abs(dy) <= Math.abs(dx) * 1.5f);

        int hatX = 0;
        int hatY = 0;
        if (newLeft) hatX = -1;
        else if (newRight) hatX = 1;
        if (newUp) hatY = -1;
        else if (newDown) hatY = 1;

        if (newUp != upPressed || newDown != downPressed || newLeft != leftPressed || newRight != rightPressed) {
            upPressed = newUp;
            downPressed = newDown;
            leftPressed = newLeft;
            rightPressed = newRight;

            if (listener != null) {
                listener.onDpadChanged(upPressed, downPressed, leftPressed, rightPressed, hatX, hatY);
            }
            invalidate();
        }
    }

    private void resetDpad() {
        activePointerId = -1;
        if (upPressed || downPressed || leftPressed || rightPressed) {
            upPressed = false;
            downPressed = false;
            leftPressed = false;
            rightPressed = false;
            if (listener != null) {
                listener.onDpadChanged(false, false, false, false, 0, 0);
            }
            invalidate();
        }
    }
}
