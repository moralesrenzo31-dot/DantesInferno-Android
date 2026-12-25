package com.dantesinferno.game;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.os.SystemClock;
import android.util.AttributeSet;
import android.view.View;

import androidx.annotation.NonNull;

/**
 * Lightweight full-overlay floating radial wheel rendered ONLY while the user
 * is actively dragging the SlidingAbilityButtonView (GONE during normal play = zero GPU/CPU cost).
 * Avoids RenderNode bounds clipping so the 4-way ability selector expands smoothly around the button.
 */
public class AbilityWheelOverlayView extends View {

    public static final int DIR_NONE = 0;
    public static final int DIR_UP = 1;
    public static final int DIR_RIGHT = 2;
    public static final int DIR_DOWN = 3;
    public static final int DIR_LEFT = 4;

    private float density = 1f;
    private float outerR = 72f;
    private float innerR = 23f;
    private float edgePad = 6f;
    private float dirtyHalfExtent = 82f;
    private float maxTrail = 62f;
    private float minOrbMoveSq = 4f;
    private float labelTextOffset = 0f;
    private float slotLetterTextOffset = 0f;

    private float anchorX = 0f;
    private float anchorY = 0f;
    private float dragDx = 0f;
    private float dragDy = 0f;
    private int activeDir = DIR_NONE;
    private boolean active = false;

    private int lastInvDir = DIR_NONE;
    private float lastInvCx = Float.NaN;
    private float lastInvCy = Float.NaN;
    private float lastInvTx = Float.NaN;
    private float lastInvTy = Float.NaN;
    private long lastInvMs = 0L;
    private boolean hasLastDirtyRect = false;
    private int lastDirtyL = 0, lastDirtyT = 0, lastDirtyR = 0, lastDirtyB = 0;

    private Paint ringFillPaint;
    private Paint ringStrokePaint;
    private Paint wedgeFillPaint;
    private Paint wedgeRimPaint;
    private Paint dividerPaint;
    private Paint centerFillPaint;
    private Paint centerStrokePaint;
    private Paint chevronIdlePaint;
    private Paint chevronActivePaint;
    private Paint labelPaint;
    private Paint slotBadgeFillPaint;
    private Paint slotBadgeStrokePaint;
    private Paint slotLetterPaint;
    private Paint trailLinePaint;
    private Paint thumbOrbPaint;
    private Paint thumbRingPaint;

    private final RectF outerRect = new RectF();
    private final Path chevronPath = new Path();

    public AbilityWheelOverlayView(Context context) {
        super(context);
        init();
    }

    public AbilityWheelOverlayView(Context context, AttributeSet attrs) {
        super(context, attrs);
        init();
    }

    public AbilityWheelOverlayView(Context context, AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);
        init();
    }

    private void init() {
        setFocusable(false);
        setClickable(false);
        density = getResources().getDisplayMetrics().density;
        outerR = 72f * density;
        innerR = 23f * density;
        edgePad = 6f * density;
        dirtyHalfExtent = outerR + 10f * density;
        maxTrail = outerR - 10f * density;
        float minOrbMove = Math.max(2f, 2.0f * density);
        minOrbMoveSq = minOrbMove * minOrbMove;

        ringFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        ringFillPaint.setStyle(Paint.Style.FILL);
        ringFillPaint.setColor(0xC8100807);

        ringStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        ringStrokePaint.setStyle(Paint.Style.STROKE);
        ringStrokePaint.setStrokeWidth(1.6f * density);
        ringStrokePaint.setColor(0xCCE6BC7A);

        wedgeFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        wedgeFillPaint.setStyle(Paint.Style.FILL);
        wedgeFillPaint.setColor(0xC8B8321C);

        wedgeRimPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        wedgeRimPaint.setStyle(Paint.Style.STROKE);
        wedgeRimPaint.setStrokeWidth(2.6f * density);
        wedgeRimPaint.setColor(0xFFFFD99B);

        dividerPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        dividerPaint.setStyle(Paint.Style.STROKE);
        dividerPaint.setStrokeWidth(1.0f * density);
        dividerPaint.setColor(0x55E6BC7A);

        centerFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        centerFillPaint.setStyle(Paint.Style.FILL);
        centerFillPaint.setColor(0xE0140A08);

        centerStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        centerStrokePaint.setStyle(Paint.Style.STROKE);
        centerStrokePaint.setStrokeWidth(1.4f * density);
        centerStrokePaint.setColor(0xD6E8BF84);

        chevronIdlePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        chevronIdlePaint.setStyle(Paint.Style.FILL);
        chevronIdlePaint.setColor(0xD8DFC59A);

        chevronActivePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        chevronActivePaint.setStyle(Paint.Style.FILL);
        chevronActivePaint.setColor(0xFFFFFFFF);

        labelPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        labelPaint.setTextAlign(Paint.Align.CENTER);
        labelPaint.setFakeBoldText(true);
        labelPaint.setTextSize(9.5f * density);
        labelPaint.setColor(0xFFEBD2A4);

        slotBadgeFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        slotBadgeFillPaint.setStyle(Paint.Style.FILL);

        slotBadgeStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        slotBadgeStrokePaint.setStyle(Paint.Style.STROKE);
        slotBadgeStrokePaint.setStrokeWidth(1.5f * density);

        slotLetterPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        slotLetterPaint.setTextAlign(Paint.Align.CENTER);
        slotLetterPaint.setFakeBoldText(true);
        slotLetterPaint.setTextSize(11.5f * density);

        trailLinePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        trailLinePaint.setStyle(Paint.Style.STROKE);
        trailLinePaint.setStrokeCap(Paint.Cap.ROUND);
        trailLinePaint.setStrokeWidth(2.2f * density);
        trailLinePaint.setColor(0xAAFF9A56);

        thumbOrbPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        thumbOrbPaint.setStyle(Paint.Style.FILL);
        thumbOrbPaint.setColor(0xE8FF7E42);

        thumbRingPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        thumbRingPaint.setStyle(Paint.Style.STROKE);
        thumbRingPaint.setStrokeWidth(1.5f * density);
        thumbRingPaint.setColor(0xFFFFE7B8);

        Paint.FontMetrics labelFm = labelPaint.getFontMetrics();
        labelTextOffset = -(labelFm.ascent + labelFm.descent) * 0.5f;
        Paint.FontMetrics slotFm = slotLetterPaint.getFontMetrics();
        slotLetterTextOffset = -(slotFm.ascent + slotFm.descent) * 0.5f;
    }

    @Override
    public boolean hasOverlappingRendering() {
        return false;
    }

    private float clampCenterX(float x) {
        int w = getWidth();
        return w > 0 ? Math.max(outerR + edgePad, Math.min(w - outerR - edgePad, x)) : x;
    }

    private float clampCenterY(float y) {
        int h = getHeight();
        return h > 0 ? Math.max(outerR + edgePad, Math.min(h - outerR - edgePad, y)) : y;
    }

    public void showOrUpdate(float cx, float cy, float dx, float dy, int dir) {
        boolean wasHidden = !this.active || getVisibility() != View.VISIBLE;
        this.anchorX = cx;
        this.anchorY = cy;
        this.dragDx = dx;
        this.dragDy = dy;
        this.activeDir = dir;
        this.active = true;
        if (getVisibility() != View.VISIBLE) {
            setVisibility(View.VISIBLE);
        }

        float clampedCx = clampCenterX(cx);
        float clampedCy = clampCenterY(cy);
        float dist = (float) Math.sqrt(dx * dx + dy * dy);
        float tx = clampedCx + dx;
        float ty = clampedCy + dy;
        if (dist > maxTrail && dist > 0.001f) {
            float k = maxTrail / dist;
            tx = clampedCx + dx * k;
            ty = clampedCy + dy * k;
        }

        long nowMs = SystemClock.uptimeMillis();
        boolean dirChanged = wasHidden || (dir != lastInvDir);
        boolean anchorChanged = Float.isNaN(lastInvCx)
                || Math.abs(clampedCx - lastInvCx) >= 1f
                || Math.abs(clampedCy - lastInvCy) >= 1f;
        float odx = tx - lastInvTx;
        float ody = ty - lastInvTy;
        boolean orbMoved = Float.isNaN(lastInvTx) || (odx * odx + ody * ody) >= minOrbMoveSq;

        if (!dirChanged && !anchorChanged && !(orbMoved && (nowMs - lastInvMs) >= 33L)) {
            return;
        }

        lastInvDir = dir;
        lastInvCx = clampedCx;
        lastInvCy = clampedCy;
        lastInvTx = tx;
        lastInvTy = ty;
        lastInvMs = nowMs;

        if (getWidth() > 0 && getHeight() > 0) {
            int l = Math.max(0, (int) Math.floor(clampedCx - dirtyHalfExtent));
            int t = Math.max(0, (int) Math.floor(clampedCy - dirtyHalfExtent));
            int r = Math.min(getWidth(), (int) Math.ceil(clampedCx + dirtyHalfExtent));
            int b = Math.min(getHeight(), (int) Math.ceil(clampedCy + dirtyHalfExtent));
            if (hasLastDirtyRect && !wasHidden) {
                invalidate(Math.min(l, lastDirtyL), Math.min(t, lastDirtyT),
                        Math.max(r, lastDirtyR), Math.max(b, lastDirtyB));
            } else {
                invalidate(l, t, r, b);
            }
            lastDirtyL = l;
            lastDirtyT = t;
            lastDirtyR = r;
            lastDirtyB = b;
            hasLastDirtyRect = true;
        } else {
            invalidate();
        }
    }

    public void hideOverlay() {
        this.active = false;
        this.activeDir = DIR_NONE;
        this.lastInvDir = DIR_NONE;
        this.lastInvCx = Float.NaN;
        this.lastInvCy = Float.NaN;
        this.lastInvTx = Float.NaN;
        this.lastInvTy = Float.NaN;
        this.lastInvMs = 0L;
        this.hasLastDirtyRect = false;
        if (getVisibility() != View.GONE) {
            setVisibility(View.GONE);
        }
    }

    @Override
    protected void onDraw(@NonNull Canvas canvas) {
        if (!active) return;

        // Keep wheel safely inside screen edges if the button was dragged near a border
        final float cx = clampCenterX(anchorX);
        final float cy = clampCenterY(anchorY);

        outerRect.set(cx - outerR, cy - outerR, cx + outerR, cy + outerR);

        // 1. Base translucent obsidian wheel
        canvas.drawCircle(cx, cy, outerR, ringFillPaint);

        // 2. Highlight active directional 90-degree wedge
        if (activeDir != DIR_NONE) {
            float startAngle;
            switch (activeDir) {
                case DIR_UP:    startAngle = -135f; break;
                case DIR_RIGHT: startAngle = -45f;  break;
                case DIR_DOWN:  startAngle = 45f;   break;
                case DIR_LEFT:  startAngle = 135f;  break;
                default:        startAngle = -135f; break;
            }
            canvas.drawArc(outerRect, startAngle, 90f, true, wedgeFillPaint);
            canvas.drawArc(outerRect, startAngle + 3f, 84f, false, wedgeRimPaint);
        }

        // 3. Outer bronze rim & subtle 45-degree quadrant dividers
        canvas.drawCircle(cx, cy, outerR, ringStrokePaint);
        final float diag = 0.70710678f;
        for (int i = 0; i < 4; i++) {
            float sx = (i == 0 || i == 3) ? diag : -diag;
            float sy = (i == 0 || i == 1) ? -diag : diag;
            canvas.drawLine(cx + sx * innerR, cy + sy * innerR,
                            cx + sx * outerR, cy + sy * outerR, dividerPaint);
        }

        // 4. Center cancel/idle medallion
        canvas.drawCircle(cx, cy, innerR, centerFillPaint);
        canvas.drawCircle(cx, cy, innerR, centerStrokePaint);
        labelPaint.setColor(activeDir == DIR_NONE ? 0xFFFFD99B : 0xB0C9B294);
        canvas.drawText(activeDir == DIR_NONE ? "✕" : "LB", cx, cy + labelTextOffset, labelPaint);

        // 5. Four cardinal Xbox 360 magic combo badges: ↑ LB+Y, → LB+B, ↓ LB+A, ← LB+X
        final float iconDist = (innerR + outerR) * 0.52f;
        final float chevDist = outerR - 8.5f * density;
        final float chevSize = 4.6f * density;
        drawCardinalChevron(canvas, cx, cy - chevDist, 0f, chevSize, activeDir == DIR_UP);
        drawCardinalChevron(canvas, cx + chevDist, cy, 90f, chevSize, activeDir == DIR_RIGHT);
        drawCardinalChevron(canvas, cx, cy + chevDist, 180f, chevSize, activeDir == DIR_DOWN);
        drawCardinalChevron(canvas, cx - chevDist, cy, 270f, chevSize, activeDir == DIR_LEFT);

        drawMagicSlotBadge(canvas, cx, cy - iconDist, "Y", 0xFFF2C249, activeDir == DIR_UP);
        drawMagicSlotBadge(canvas, cx + iconDist, cy, "B", 0xFFE65143, activeDir == DIR_RIGHT);
        drawMagicSlotBadge(canvas, cx, cy + iconDist, "A", 0xFF4EC266, activeDir == DIR_DOWN);
        drawMagicSlotBadge(canvas, cx - iconDist, cy, "X", 0xFF4BA3F2, activeDir == DIR_LEFT);

        // 6. Clamped live thumb drag indicator
        float dist = (float) Math.sqrt(dragDx * dragDx + dragDy * dragDy);
        float tx = cx + dragDx;
        float ty = cy + dragDy;
        if (dist > maxTrail && dist > 0.001f) {
            float k = maxTrail / dist;
            tx = cx + dragDx * k;
            ty = cy + dragDy * k;
        }
        if (dist > 6f * density) {
            canvas.drawLine(cx, cy, tx, ty, trailLinePaint);
            float orbR = (activeDir != DIR_NONE ? 7.5f : 5.5f) * density;
            canvas.drawCircle(tx, ty, orbR, thumbOrbPaint);
            canvas.drawCircle(tx, ty, orbR, thumbRingPaint);
        }
    }

    private void drawMagicSlotBadge(Canvas canvas, float x, float y, String letter,
                                    int accentColor, boolean selected) {
        final float r = (selected ? 13.5f : 11.5f) * density;
        slotBadgeFillPaint.setColor(selected ? accentColor : 0xCC1A0D0A);
        slotBadgeStrokePaint.setColor(selected ? 0xFFFFFFFF : accentColor);
        canvas.drawCircle(x, y, r, slotBadgeFillPaint);
        canvas.drawCircle(x, y, r, slotBadgeStrokePaint);

        slotLetterPaint.setColor(selected ? 0xFF140906 : 0xFFFFF4DC);
        canvas.drawText(letter, x, y + slotLetterTextOffset, slotLetterPaint);
    }

    private void drawCardinalChevron(Canvas canvas, float x, float y, float angleDeg,
                                     float size, boolean selected) {
        canvas.save();
        canvas.translate(x, y);
        canvas.rotate(angleDeg);
        chevronPath.reset();
        chevronPath.moveTo(0f, -size);
        chevronPath.lineTo(size * 0.92f, size * 0.65f);
        chevronPath.lineTo(0f, size * 0.18f);
        chevronPath.lineTo(-size * 0.92f, size * 0.65f);
        chevronPath.close();
        canvas.drawPath(chevronPath, selected ? chevronActivePaint : chevronIdlePaint);
        canvas.restore();
    }
}
