package com.dantesinferno.game;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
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

    @Override
    public boolean hasOverlappingRendering() {
        // Avoids HWUI offscreen saveLayer FBO allocation when alpha < 1.
        return false;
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

        c.translate(cx,cy);
        Paint plate = new Paint(Paint.ANTI_ALIAS_FLAG);
        plate.setColor(0x750C0806);
        Paint edge = new Paint(Paint.ANTI_ALIAS_FLAG);
        edge.setColor(0xE7F2D4A6);
        edge.setStyle(Paint.Style.STROKE);
        edge.setStrokeWidth(1.45f * density);
        Path tile = new Path();
        tile.moveTo(-aw, -r*.74f);
        tile.lineTo(0, -r);
        tile.lineTo(aw, -r*.74f);
        tile.lineTo(aw*.68f, -r*.34f);
        tile.lineTo(0, -r*.18f);
        tile.lineTo(-aw*.68f, -r*.34f);
        tile.close();
        Path tip = new Path();
        tip.moveTo(-aw*.54f, -r*.61f);
        tip.lineTo(0, -r*.77f);
        tip.lineTo(aw*.54f, -r*.61f);
        for (int i = 0; i < 4; i++) {
            c.drawPath(tile, plate);
            c.drawPath(tip, edge);
            c.rotate(90);
        }
        plate.setColor(0xFFF1744B);
        c.rotate(45);
        float d = .083f*r;
        c.drawRect(-d,-d,d,d,plate);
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
                if (activePointerId != -1) {
                    int pointerIndex = event.findPointerIndex(activePointerId);
                    if (pointerIndex != -1) {
                        updateDpadState(event.getX(pointerIndex), event.getY(pointerIndex));
                    } else {
                        // Pointer vanished (e.g. HyperOS edge gesture): never leave a direction stuck!
                        resetDpad();
                    }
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
