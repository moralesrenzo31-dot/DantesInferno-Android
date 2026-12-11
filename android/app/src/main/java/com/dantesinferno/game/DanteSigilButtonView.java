package com.dantesinferno.game;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.CornerPathEffect;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.util.AttributeSet;
import android.view.View;

import androidx.annotation.NonNull;

/**
 * Minimalist dark-fantasy etched sigil button for Dante's Inferno.
 * Pre-bakes idle and pressed states once per size change into lightweight Bitmaps
 * so runtime rendering is a single zero-allocation drawBitmap() call with zero
 * child ImageView/TextView layout overhead and zero "pasted sticker" look.
 */
public class DanteSigilButtonView extends View {

    private float density = 1f;
    private Bitmap idleBitmap;
    private Bitmap pressedBitmap;

    public DanteSigilButtonView(Context context) {
        super(context);
        init();
    }

    public DanteSigilButtonView(Context context, AttributeSet attrs) {
        super(context, attrs);
        init();
    }

    public DanteSigilButtonView(Context context, AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);
        init();
    }

    private void init() {
        setFocusable(false);
        setClickable(true);
        density = getResources().getDisplayMetrics().density;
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
        recycleBitmaps();
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        rebuildBitmaps(w, h);
    }

    private void rebuildBitmaps(int w, int h) {
        recycleBitmaps();
        if (w <= 0 || h <= 0) return;
        idleBitmap = renderState(w, h, false);
        pressedBitmap = renderState(w, h, true);
    }

    private Bitmap renderState(int w, int h, boolean pressed) {
        Bitmap bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(bmp);
        int id = getId();

        if (id == R.id.btn_x || id == R.id.btn_y || id == R.id.btn_b || id == R.id.btn_a) {
            drawCombatSigil(c, w, h, id, pressed);
        } else if (id == R.id.btn_lt || id == R.id.btn_lb || id == R.id.btn_rt || id == R.id.btn_rb) {
            drawLancetTrigger(c, w, h, id, pressed);
        } else if (id == R.id.btn_hud_pause || id == R.id.btn_hud_toggle || id == R.id.btn_hud_edit) {
            drawTopUtilitySigil(c, w, h, id, pressed);
        } else {
            drawMicroCapsule(c, w, h, id, pressed);
        }
        return bmp;
    }

    private void drawCombatSigil(Canvas c, int w, int h, int id, boolean pressed) {
        float cx = w * 0.5f;
        float cy = h * 0.5f;
        float r = Math.min(w, h) * 0.5f - (1.8f * density);
        if (r <= 2f) return;

        int rimColor;
        int glyphColor;
        int glowCore;
        String subLetter;

        if (id == R.id.btn_b) {
            // Holy Absolution Cross: warm crimson-gold
            rimColor = pressed ? 0xFFFAD8D2 : 0xA8E07468;
            glyphColor = pressed ? 0xFFFFF2EE : 0xEAF5D2CC;
            glowCore = 0x88A82920;
            subLetter = "B";
        } else if (id == R.id.btn_y) {
            // Heavy Cleave: antique amber-gold
            rimColor = pressed ? 0xFFFFEFC8 : 0xA4DEC084;
            glyphColor = pressed ? 0xFFFFF8E8 : 0xEAF3DFB6;
            glowCore = 0x829A6722;
            subLetter = "Y";
        } else if (id == R.id.btn_a) {
            // Jump / Ascend: weathered bronze-ivory
            rimColor = pressed ? 0xFFF8EAD2 : 0x94D2BC9A;
            glyphColor = pressed ? 0xFFFFF6E8 : 0xE2EADAC2;
            glowCore = 0x787A603E;
            subLetter = "A";
        } else {
            // Primary Death's Scythe (X): signature bone-ivory & antique gold
            rimColor = pressed ? 0xFFFFF4E0 : 0xB2E6CFA2;
            glyphColor = pressed ? 0xFFFFFFFF : 0xF0F7ECDA;
            glowCore = 0x84965826;
            subLetter = "X";
        }

        // 1. Ultra-transparent smoked glass veil (blooms softly only when pressed)
        Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        fill.setStyle(Paint.Style.FILL);
        if (pressed) {
            fill.setShader(new RadialGradient(
                cx, cy, r,
                glowCore, 0x2E120B09, Shader.TileMode.CLAMP
            ));
        } else {
            fill.setColor(0x20090605);
        }
        c.drawCircle(cx, cy, r, fill);

        // 2. Hairline outer ring
        Paint rim = new Paint(Paint.ANTI_ALIAS_FLAG);
        rim.setStyle(Paint.Style.STROKE);
        rim.setStrokeWidth((pressed ? 1.35f : 0.95f) * density);
        rim.setColor(rimColor);
        c.drawCircle(cx, cy, r, rim);

        // 3. Broken inner filigree arc + 4 micro cardinal ticks
        Paint filigree = new Paint(Paint.ANTI_ALIAS_FLAG);
        filigree.setStyle(Paint.Style.STROKE);
        filigree.setStrokeCap(Paint.Cap.ROUND);
        filigree.setStrokeWidth(0.7f * density);
        filigree.setColor((rimColor & 0x00FFFFFF) | (pressed ? 0x78000000 : 0x3C000000));
        float ir = r * 0.84f;
        RectF arcRect = new RectF(cx - ir, cy - ir, cx + ir, cy + ir);
        c.drawArc(arcRect, 196f, 148f, false, filigree);

        float tIn = r * 0.90f;
        float tOut = r - (0.3f * density);
        c.drawLine(cx, cy - tIn, cx, cy - tOut, filigree);
        c.drawLine(cx, cy + tIn, cx, cy + tOut, filigree);
        c.drawLine(cx - tIn, cy, cx - tOut, cy, filigree);
        c.drawLine(cx + tIn, cy, cx + tOut, cy, filigree);

        // 4. Fine-stroke engraved Dante sigil at center
        Paint glyph = new Paint(Paint.ANTI_ALIAS_FLAG);
        glyph.setStyle(Paint.Style.STROKE);
        glyph.setStrokeCap(Paint.Cap.ROUND);
        glyph.setStrokeJoin(Paint.Join.ROUND);
        glyph.setStrokeWidth((pressed ? 1.65f : 1.4f) * density);
        glyph.setColor(glyphColor);

        if (id == R.id.btn_x) {
            // Sweeping Bone Scythe crescent + spine shaft
            Path blade = new Path();
            blade.moveTo(cx - r * 0.34f, cy - r * 0.06f);
            blade.cubicTo(cx - r * 0.14f, cy - r * 0.44f,
                          cx + r * 0.28f, cy - r * 0.40f,
                          cx + r * 0.38f, cy - r * 0.14f);
            blade.cubicTo(cx + r * 0.18f, cy - r * 0.25f,
                          cx - r * 0.06f, cy - r * 0.22f,
                          cx - r * 0.20f, cy - r * 0.04f);
            c.drawPath(blade, glyph);

            Path shaft = new Path();
            shaft.moveTo(cx + r * 0.22f, cy - r * 0.24f);
            shaft.lineTo(cx - r * 0.24f, cy + r * 0.34f);
            c.drawPath(shaft, glyph);
        } else if (id == R.id.btn_y) {
            // Heavy Cleave: twin descending reaper arcs
            Path arc1 = new Path();
            arc1.moveTo(cx - r * 0.34f, cy - r * 0.14f);
            arc1.quadTo(cx + r * 0.04f, cy - r * 0.42f, cx + r * 0.34f, cy - r * 0.02f);
            c.drawPath(arc1, glyph);

            Path arc2 = new Path();
            arc2.moveTo(cx - r * 0.26f, cy + r * 0.10f);
            arc2.quadTo(cx + r * 0.06f, cy - r * 0.16f, cx + r * 0.28f, cy + r * 0.22f);
            c.drawPath(arc2, glyph);

            c.drawLine(cx - r * 0.20f, cy + r * 0.30f, cx + r * 0.14f, cy - r * 0.26f, glyph);
        } else if (id == R.id.btn_b) {
            // Dante's Flared Templar Cross Pattee (hollow engraved contour)
            glyph.setStrokeWidth((pressed ? 1.45f : 1.25f) * density);
            float a = r * 0.36f;
            float n = r * 0.09f;
            float f = r * 0.17f;
            Path cross = new Path();
            cross.moveTo(cx - f, cy - a);
            cross.lineTo(cx + f, cy - a);
            cross.lineTo(cx + n, cy - n);
            cross.lineTo(cx + a, cy - f);
            cross.lineTo(cx + a, cy + f);
            cross.lineTo(cx + n, cy + n);
            cross.lineTo(cx + f, cy + a * 1.12f);
            cross.lineTo(cx - f, cy + a * 1.12f);
            cross.lineTo(cx - n, cy + n);
            cross.lineTo(cx - a, cy + f);
            cross.lineTo(cx - a, cy - f);
            cross.lineTo(cx - n, cy - n);
            cross.close();
            c.drawPath(cross, glyph);
        } else {
            // Ascend / Jump: sleek twin gothic wing-chevrons
            Path wingTop = new Path();
            wingTop.moveTo(cx - r * 0.32f, cy + r * 0.06f);
            wingTop.quadTo(cx - r * 0.12f, cy - r * 0.14f, cx, cy - r * 0.30f);
            wingTop.quadTo(cx + r * 0.12f, cy - r * 0.14f, cx + r * 0.32f, cy + r * 0.06f);
            c.drawPath(wingTop, glyph);

            Path wingLow = new Path();
            wingLow.moveTo(cx - r * 0.20f, cy + r * 0.24f);
            wingLow.lineTo(cx, cy + r * 0.02f);
            wingLow.lineTo(cx + r * 0.20f, cy + r * 0.24f);
            c.drawPath(wingLow, glyph);
        }

        // 5. Micro QTE serif watermark tucked unobtrusively near bottom-right inner rim
        Paint sub = new Paint(Paint.ANTI_ALIAS_FLAG);
        sub.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        sub.setTextAlign(Paint.Align.CENTER);
        sub.setTextSize(7.5f * density);
        sub.setColor((rimColor & 0x00FFFFFF) | (pressed ? 0xD8000000 : 0x80000000));
        c.drawText(subLetter, cx + r * 0.44f, cy + r * 0.56f, sub);
    }

    private void drawLancetTrigger(Canvas c, int w, int h, int id, boolean pressed) {
        float pad = 1.4f * density;
        float left = pad;
        float top = pad;
        float right = w - pad;
        float bottom = h - pad;
        float cy = h * 0.5f;
        float bevel = Math.min(h * 0.34f, 8.5f * density);

        String label;
        int accent;
        if (id == R.id.btn_lt) {
            label = "LT";
            accent = 0xFFD9C298;
        } else if (id == R.id.btn_lb) {
            label = "LB";
            accent = 0xFFCDB4E0;
        } else if (id == R.id.btn_rt) {
            label = "RT";
            accent = 0xFFE07A70;
        } else {
            label = "RB";
            accent = 0xFFDCC08A;
        }

        // Faceted gothic lancet path (sleek hexagonal taper, zero boxy sticker look)
        Path lancet = new Path();
        lancet.moveTo(left + bevel, top);
        lancet.lineTo(right - bevel, top);
        lancet.lineTo(right, cy);
        lancet.lineTo(right - bevel, bottom);
        lancet.lineTo(left + bevel, bottom);
        lancet.lineTo(left, cy);
        lancet.close();

        Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        fill.setStyle(Paint.Style.FILL);
        fill.setPathEffect(new CornerPathEffect(3.0f * density));
        fill.setColor(pressed ? ((accent & 0x00FFFFFF) | 0x52000000) : 0x1C090605);
        c.drawPath(lancet, fill);

        Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setPathEffect(new CornerPathEffect(3.0f * density));
        stroke.setStrokeWidth((pressed ? 1.3f : 0.9f) * density);
        stroke.setColor(pressed ? 0xFFF8ECDA : ((accent & 0x00FFFFFF) | 0x86000000));
        c.drawPath(lancet, stroke);

        Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
        text.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        text.setTextAlign(Paint.Align.CENTER);
        text.setTextSize(10.5f * density);
        text.setLetterSpacing(0.10f);
        text.setColor(pressed ? 0xFFFFFFFF : 0xE0F4E7D3);
        Paint.FontMetrics fm = text.getFontMetrics();
        float ty = cy - (fm.ascent + fm.descent) * 0.5f;
        c.drawText(label, w * 0.5f, ty, text);
    }

    private void drawTopUtilitySigil(Canvas c, int w, int h, int id, boolean pressed) {
        float cx = w * 0.5f;
        float cy = h * 0.5f;
        float r = Math.min(w, h) * 0.5f - (1.4f * density);
        if (r <= 2f) return;

        Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        fill.setStyle(Paint.Style.FILL);
        fill.setColor(pressed ? 0x588C5E28 : 0x1A090605);
        c.drawCircle(cx, cy, r, fill);

        Paint rim = new Paint(Paint.ANTI_ALIAS_FLAG);
        rim.setStyle(Paint.Style.STROKE);
        rim.setStrokeWidth((pressed ? 1.2f : 0.85f) * density);
        rim.setColor(pressed ? 0xFFF7EBD6 : 0x74D8BE92);
        c.drawCircle(cx, cy, r, rim);

        Paint icon = new Paint(Paint.ANTI_ALIAS_FLAG);
        icon.setStyle(Paint.Style.STROKE);
        icon.setStrokeCap(Paint.Cap.ROUND);
        icon.setStrokeJoin(Paint.Join.ROUND);
        icon.setStrokeWidth(1.25f * density);
        icon.setColor(pressed ? 0xFFFFFFFF : 0xD8F2E4CE);

        if (id == R.id.btn_hud_pause) {
            // Minimalist etched pause / menu bars
            float bw = r * 0.42f;
            float gap = r * 0.24f;
            c.drawLine(cx - bw, cy - gap, cx + bw, cy - gap, icon);
            c.drawLine(cx - bw * 0.72f, cy + gap, cx + bw * 0.72f, cy + gap, icon);
        } else if (id == R.id.btn_hud_toggle) {
            // Minimalist eye sigil (only shown when controls are hidden)
            Path eye = new Path();
            float ew = r * 0.52f;
            float eh = r * 0.32f;
            eye.moveTo(cx - ew, cy);
            eye.quadTo(cx, cy - eh, cx + ew, cy);
            eye.quadTo(cx, cy + eh, cx - ew, cy);
            c.drawPath(eye, icon);
            icon.setStyle(Paint.Style.FILL);
            c.drawCircle(cx, cy, 1.3f * density, icon);
        } else {
            // Minimalist crosshair edit glyph
            float s = r * 0.42f;
            c.drawLine(cx - s, cy, cx + s, cy, icon);
            c.drawLine(cx, cy - s, cx, cy + s, icon);
        }
    }

    private void drawMicroCapsule(Canvas c, int w, int h, int id, boolean pressed) {
        String label;
        if (id == R.id.btn_select) label = "BACK";
        else if (id == R.id.btn_start) label = "START";
        else if (id == R.id.btn_l3) label = "L3";
        else if (id == R.id.btn_r3) label = "R3";
        else label = "";

        float pad = 1.2f * density;
        RectF rect = new RectF(pad, pad, w - pad, h - pad);
        float rad = rect.height() * 0.5f;

        Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        fill.setStyle(Paint.Style.FILL);
        fill.setColor(pressed ? 0x4E8A5C28 : 0x14090605);
        c.drawRoundRect(rect, rad, rad, fill);

        Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeWidth(0.75f * density);
        stroke.setColor(pressed ? 0xFFF5E6CE : 0x54CBB288);
        c.drawRoundRect(rect, rad, rad, stroke);

        Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
        text.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        text.setTextAlign(Paint.Align.CENTER);
        text.setTextSize(8.2f * density);
        text.setLetterSpacing(0.06f);
        text.setColor(pressed ? 0xFFFFFFFF : 0xB8EADBC4);
        Paint.FontMetrics fm = text.getFontMetrics();
        float ty = h * 0.5f - (fm.ascent + fm.descent) * 0.5f;
        c.drawText(label, w * 0.5f, ty, text);
    }

    @Override
    protected void onDraw(@NonNull Canvas canvas) {
        if (idleBitmap == null || idleBitmap.isRecycled()) {
            rebuildBitmaps(getWidth(), getHeight());
        }
        Bitmap bmp = isPressed() ? pressedBitmap : idleBitmap;
        if (bmp != null && !bmp.isRecycled()) {
            canvas.drawBitmap(bmp, 0f, 0f, null);
        }
    }
}
