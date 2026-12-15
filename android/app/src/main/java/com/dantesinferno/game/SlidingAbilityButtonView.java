package com.dantesinferno.game;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.AttributeSet;
import android.view.MotionEvent;
import android.view.View;

import androidx.annotation.NonNull;
import androidx.core.graphics.PathParser;

/**
 * Unified single sliding Magic/Ability button for Dante's Inferno (Xbox 360 mapping):
 * - Touch / Hold center: holds LB immediately (reveals in-game magic HUD, allows manual LB+RB
 *   Redemption or LB+Y/B/A/X combos with zero delay).
 * - Touch & Slide Up / Right / Down / Left: opens the floating 4-way AbilityWheelOverlayView
 *   showing Y (↑), B (→), A (↓), X (←), and on release executes the real Xbox 360 magic combo
 *   (LB + Y / B / A / X) in a single fluid thumb swipe.
 * - Slide back to center before releasing to cancel cleanly without casting.
 */
public class SlidingAbilityButtonView extends View {

    public interface OnAbilitySlideListener {
        void onMagicHoldChanged(boolean pressed);
        void onAbilitySlideCast(int dir, long lbHeldDurationMs);
    }

    private Bitmap idleBitmap;
    private Bitmap pressedBitmap;
    private int cachedW = 0;
    private int cachedH = 0;
    private float density = 1f;

    private AbilityWheelOverlayView wheelOverlay;
    private OnAbilitySlideListener listener;

    private boolean editMode = false;
    private int activePointerId = -1;
    private float downX = 0f;
    private float downY = 0f;
    private long downUptimeMs = 0L;
    private boolean sliding = false;
    private boolean holdingMagic = false;
    private int activeDir = AbilityWheelOverlayView.DIR_NONE;

    public SlidingAbilityButtonView(Context context) {
        super(context);
        init();
    }

    public SlidingAbilityButtonView(Context context, AttributeSet attrs) {
        super(context, attrs);
        init();
    }

    public SlidingAbilityButtonView(Context context, AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);
        init();
    }

    private void init() {
        setFocusable(false);
        setClickable(true);
        density = getResources().getDisplayMetrics().density;
    }

    public void setWheelOverlay(AbilityWheelOverlayView overlay) {
        this.wheelOverlay = overlay;
    }

    public void setOnAbilitySlideListener(OnAbilitySlideListener l) {
        this.listener = l;
    }

    public void setEditMode(boolean enabled) {
        this.editMode = enabled;
        if (enabled) {
            cancelActiveGesture();
        }
    }

    public void cancelActiveGesture() {
        if (wheelOverlay != null) {
            wheelOverlay.hideOverlay();
        }
        activeDir = AbilityWheelOverlayView.DIR_NONE;
        if (holdingMagic) {
            holdingMagic = false;
            if (listener != null) {
                listener.onMagicHoldChanged(false);
            }
        }
        activePointerId = -1;
        sliding = false;
        if (isPressed()) {
            setPressed(false);
        }
    }

    @Override
    public boolean hasOverlappingRendering() {
        return false;
    }

    @Override
    public void setPressed(boolean pressed) {
        boolean changed = (isPressed() != pressed);
        super.setPressed(pressed);
        if (changed) {
            invalidate();
        }
    }

    private void recycleBitmaps() {
        cachedW = 0;
        cachedH = 0;
        if (idleBitmap != null) {
            idleBitmap.recycle();
            idleBitmap = null;
        }
        if (pressedBitmap != null) {
            pressedBitmap.recycle();
            pressedBitmap = null;
        }
    }

    @Override
    protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        cancelActiveGesture();
        recycleBitmaps();
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        rebuildBitmaps(w, h);
    }

    private void rebuildBitmaps(int w, int h) {
        if (w <= 0 || h <= 0) {
            recycleBitmaps();
            return;
        }
        if (w == cachedW && h == cachedH && idleBitmap != null && !idleBitmap.isRecycled()) {
            return;
        }
        recycleBitmaps();
        cachedW = w;
        cachedH = h;
        idleBitmap = renderState(w, h, false);
    }

    private static Paint ink(int color, float width) {
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setColor(color);
        if (width > 0) {
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(width);
        }
        return p;
    }

    private static void shape(Canvas c, String data, Paint skin) {
        if (data.isEmpty()) return;
        Path path = PathParser.createPathFromPathData(data);
        path.setFillType(Path.FillType.EVEN_ODD);
        c.drawPath(path, skin);
    }

    private static Bitmap renderState(int w, int h, boolean pressed) {
        Bitmap bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(bmp);

        final int rim = pressed ? 0xFFFFD99B : 0xFFEF8452;
        final int tint = pressed ? 0xFFFFD37A : 0xFFFF8042;
        final int glyph = pressed ? 0xFFFFFFFF : 0xFFFFF2D6;

        c.save();
        c.translate(w * 0.5f, h * 0.5f);
        float scale = Math.min(w, h) / 100f;
        c.scale(scale, scale);

        // Main circular obsidian plate + crimson-gold rim (slightly inset for generous touch halo)
        float r = 37f;
        c.drawCircle(0, 0, r, ink(pressed ? 0xDBAE3920 : 0xA8240B08, 0));
        c.drawCircle(0, 0, r, ink(0xBA1E0C07, 3.6f));
        c.drawCircle(0, 0, r, ink(rim, pressed ? 2.3f : 1.8f));

        // Four subtle etched compass pips hinting 4-way slide ability selector
        Paint pipPaint = ink(pressed ? 0xFFFFE5A8 : 0xCCE8B978, 0);
        for (int i = 0; i < 4; i++) {
            c.save();
            c.rotate(i * 90f);
            shape(c, "M-3.5 -39 L0 -44 L3.5 -39 Z", pipPaint);
            c.restore();
        }

        // Magic flame sigil
        c.save();
        float k = pressed ? 0.68f : 0.74f;
        c.scale(k, k);
        c.translate(-50f, -50f);
        Paint body = ink(glyph, 0);
        body.setShadowLayer(3f, 0f, 2f, 0xEE160602);
        shape(c, "M48 12 C69 28 48 39 64 48 Q72 41 68 30 C91 56 72 78 57 81 Q67 68 53 51 Q54 61 45 64 Q44 57 41 55 Q32 70 42 81 Q15 71 26 39 Q27 49 34 51 C29 32 50 32 48 12 Z", body);
        shape(c, "M49 83 Q38 73 50 65 L53 60 Q61 76 49 83 Z", ink(tint, 0));
        c.restore();

        // Crisp circular Xbox key badge ("LB") in upper-right corner (never obscured by thumb)
        DanteSigilButtonView.drawKeyBadge(c, "LB", 27f, -27f, 13.5f, pressed);
        c.restore();
        return bmp;
    }

    @Override
    protected void onDraw(@NonNull Canvas canvas) {
        int w = getWidth();
        int h = getHeight();
        if (w <= 0 || h <= 0) return;
        if (idleBitmap == null || idleBitmap.isRecycled() || w != cachedW || h != cachedH) {
            rebuildBitmaps(w, h);
        }
        Bitmap bmp;
        if (isPressed()) {
            if (pressedBitmap == null || pressedBitmap.isRecycled()) {
                pressedBitmap = renderState(w, h, true);
            }
            bmp = pressedBitmap;
        } else {
            bmp = idleBitmap;
        }
        if (bmp != null && !bmp.isRecycled()) {
            canvas.drawBitmap(bmp, 0f, 0f, null);
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (editMode) {
            return super.onTouchEvent(event);
        }

        final int action = event.getActionMasked();
        final int idx = event.getActionIndex();
        final float slideStartPx = 17f * density;
        final float centerCancelPx = 15f * density;

        switch (action) {
            case MotionEvent.ACTION_DOWN: {
                if (activePointerId != -1) {
                    finishTouch(false);
                }
                activePointerId = event.getPointerId(idx);
                downX = event.getX(idx);
                downY = event.getY(idx);
                downUptimeMs = SystemClock.uptimeMillis();
                sliding = false;
                activeDir = AbilityWheelOverlayView.DIR_NONE;
                setPressed(true);
                // Hold LB immediately so Dante's in-game magic slots appear right away and
                // manual LB+RB Redemption or LB+Y/B/A/X combos respond with zero latency.
                holdingMagic = true;
                if (listener != null) {
                    listener.onMagicHoldChanged(true);
                }
                return true;
            }

            case MotionEvent.ACTION_POINTER_DOWN: {
                if (activePointerId == -1) {
                    activePointerId = event.getPointerId(idx);
                    downX = event.getX(idx);
                    downY = event.getY(idx);
                    downUptimeMs = SystemClock.uptimeMillis();
                    sliding = false;
                    activeDir = AbilityWheelOverlayView.DIR_NONE;
                    setPressed(true);
                    holdingMagic = true;
                    if (listener != null) {
                        listener.onMagicHoldChanged(true);
                    }
                }
                return true;
            }

            case MotionEvent.ACTION_MOVE: {
                if (activePointerId == -1) break;
                int pIdx = event.findPointerIndex(activePointerId);
                if (pIdx == -1) {
                    // Pointer vanished: release cleanly so LB never sticks held.
                    finishTouch(false);
                    return true;
                }

                float dx = (event.getX(pIdx) - downX) * getScaleX();
                float dy = (event.getY(pIdx) - downY) * getScaleY();
                float dist = (float) Math.hypot(dx, dy);

                if (!sliding && dist >= slideStartPx) {
                    sliding = true;
                }

                if (sliding) {
                    int newDir = AbilityWheelOverlayView.DIR_NONE;
                    if (dist >= centerCancelPx) {
                        if (Math.abs(dx) >= Math.abs(dy)) {
                            newDir = (dx > 0f) ? AbilityWheelOverlayView.DIR_RIGHT : AbilityWheelOverlayView.DIR_LEFT;
                        } else {
                            newDir = (dy < 0f) ? AbilityWheelOverlayView.DIR_UP : AbilityWheelOverlayView.DIR_DOWN;
                        }
                    }
                    activeDir = newDir;
                    if (wheelOverlay != null) {
                        float anchorX = getX() + getWidth() * 0.5f;
                        float anchorY = getY() + getHeight() * 0.5f;
                        wheelOverlay.showOrUpdate(anchorX, anchorY, dx, dy, activeDir);
                    }
                }
                return true;
            }

            case MotionEvent.ACTION_POINTER_UP: {
                if (event.getPointerId(idx) == activePointerId) {
                    finishTouch(true);
                    return true;
                }
                break;
            }

            case MotionEvent.ACTION_UP: {
                if (activePointerId != -1) {
                    finishTouch(true);
                    return true;
                }
                break;
            }

            case MotionEvent.ACTION_CANCEL: {
                if (activePointerId != -1) {
                    finishTouch(false);
                    return true;
                }
                break;
            }
        }
        return super.onTouchEvent(event);
    }

    private void finishTouch(boolean committed) {
        if (wheelOverlay != null) {
            wheelOverlay.hideOverlay();
        }
        final boolean wasSliding = sliding;
        final boolean wasHolding = holdingMagic;
        final int finalDir = activeDir;
        final long heldMs = Math.max(0L, SystemClock.uptimeMillis() - downUptimeMs);

        activePointerId = -1;
        sliding = false;
        holdingMagic = false;
        activeDir = AbilityWheelOverlayView.DIR_NONE;
        setPressed(false);

        if (committed && wasSliding && finalDir != AbilityWheelOverlayView.DIR_NONE && listener != null) {
            // Keep LB held while VirtualControllerLayout pulses the chosen face key (Y/B/A/X)
            // and then releases both face key and LB cleanly.
            listener.onAbilitySlideCast(finalDir, heldMs);
        } else if (wasHolding && listener != null) {
            listener.onMagicHoldChanged(false);
        }
    }
}
