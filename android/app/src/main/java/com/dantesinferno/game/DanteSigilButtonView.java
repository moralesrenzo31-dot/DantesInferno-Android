package com.dantesinferno.game;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import androidx.core.graphics.PathParser;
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

    private Bitmap idleBitmap;
    private Bitmap pressedBitmap;
    private int cachedW = 0;
    private int cachedH = 0;
    private boolean toggledOff = false;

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
    }

    @Override
    public boolean hasOverlappingRendering() {
        // Draws a single pre-baked bitmap; avoids HWUI offscreen saveLayer FBO per button when alpha < 1.
        return false;
    }

    public void setToggledOff(boolean off) {
        if (this.toggledOff == off) return;
        this.toggledOff = off;
        recycleBitmaps();
        invalidate();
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
        // Build only the idle bitmap at startup; pressedBitmap is rasterized lazily on first press.
        idleBitmap = renderState(w, h, false);
    }

    private Bitmap renderState(int w, int h, boolean pressed) {
        Bitmap bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(bmp);
        int id = getId();

        drawAction(c, w, h, id, pressed, toggledOff);
        return bmp;
    }

    // Rasterize the two states only when the touch target changes size.
    private static Paint ink(int color, float width) {
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setColor(color);
        if (width > 0) {
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(width);
        }
        return p;
    }

    private static String glyph(int id, boolean accent) {
        if (id == R.id.btn_x) return accent ? "M47 78 Q69 66 80 46 Q76 69 47 78 Z" : "M18 66 Q22 35 77 19 Q39 37 34 55 Q50 38 83 32 Q53 45 43 61 L56 58 Q38 71 24 79 L28 64 Z";
        if (id == R.id.btn_y) return accent ? "M13 77 L36 66 L30 74 L49 82 L19 84 L26 78 Z M87 77 L64 66 L70 74 L51 82 L81 84 L74 78 Z" : "M28 18 L48 26 L53 50 L59 21 L73 14 L65 53 L76 46 L51 76 L27 45 L38 52 Z";
        if (id == R.id.btn_b) return accent ? "M31 22 L41 30 L39 34 Z M69 22 L59 30 L61 34 Z M31 64 L39 51 L41 56 Z M69 64 L61 51 L59 56 Z" : "M45 24 L50 14 L55 24 L54 38 L69 37 L79 42 L69 48 L54 46 L55 74 L50 87 L45 74 L46 46 L31 48 L21 42 L31 37 L46 38 Z";
        if (id == R.id.btn_a) return accent ? "M35 80 L50 69 L65 80 L50 76 Z" : "M50 15 L78 50 L53 37 L50 70 L47 37 L22 50 Z M18 52 L43 46 L43 54 L28 57 Z M82 52 L57 46 L57 54 L72 57 Z M30 62 L44 58 L44 65 L38 67 Z M70 62 L56 58 L56 65 L62 67 Z";
        if (id == R.id.btn_lt) return accent ? "M50 31 L64 38 Q62 54 50 65 Z" : "M50 15 Q63 25 79 26 Q78 64 50 84 Q22 64 21 26 Q37 25 50 15 Z M50 25 Q41 31 30 33 Q32 58 50 73 Q68 58 70 33 Q59 31 50 25 Z";
        if (id == R.id.btn_lb) return accent ? "M49 83 Q38 73 50 65 L53 60 Q61 76 49 83 Z" : "M48 12 C69 28 48 39 64 48 Q72 41 68 30 C91 56 72 78 57 81 Q67 68 53 51 Q54 61 45 64 Q44 57 41 55 Q32 70 42 81 Q15 71 26 39 Q27 49 34 51 C29 32 50 32 48 12 Z";
        if (id == R.id.btn_rt) return accent ? "" : "M31 45 L30 33 Q31 26 38 29 L39 46 Z M41 43 L40 25 Q43 19 49 23 L50 43 Z M52 43 L52 24 Q57 21 61 26 L61 44 Z M63 45 L64 30 Q71 29 72 35 L71 47 Z M23 44 Q25 39 30 46 L54 48 Q59 54 50 57 L38 56 Q47 60 46 68 Q52 63 52 61 Q62 59 59 49 L72 51 L70 63 L62 75 L61 81 L37 81 L37 74 L25 60 Z";
        if (id == R.id.btn_rb) return accent ? "M26 43 C11 6 77 0 68 40 L62 38 C66 9 21 16 32 40 Z" : "M42 48 L42 29 Q47 22 52 29 L52 46 Q58 41 62 48 Q69 44 72 52 Q80 49 79 61 L73 82 L45 82 L23 59 Q22 51 30 52 L42 62 Z";
        if (id == R.id.btn_hud_pause) return accent ? "" : "M30 22 L44 22 L44 76 L30 80 Z M56 22 L70 22 L70 76 L56 80 Z";
        if (id == R.id.btn_hud_edit) return accent ? "M48 80 L82 76 L82 83 L45 83 Z" : "M21 79 L26 59 L62 23 L77 38 L41 74 Z M66 19 L72 13 Q76 9 81 14 L87 20 Q90 24 86 29 L81 34 Z M29 70 L38 68 L31 61 Z";
        if (id == R.id.btn_hud_toggle) return accent ? "" : "M10 50 Q50 1 90 50 Q50 99 10 50 Z M22 50 Q50 84 78 50 Q50 16 22 50 Z M38 50 Q50 25 62 50 Q50 75 38 50 Z";
        if (id == R.id.btn_start) return accent ? "" : "M13 23 Q33 19 47 29 L47 79 Q30 69 13 74 Z M53 29 Q67 19 87 23 L87 74 Q70 69 53 79 Z M63 34 L63 54 L69 49 L75 54 L75 31 Z";
        if (id == R.id.btn_select) return accent ? "" : "M18 47 L49 19 L49 38 Q83 38 82 79 Q72 55 49 57 L49 75 Z";
        if (id == R.id.btn_l3) return accent ? "M71 34 L79 34 L79 50 L71 50 Z" : "M20 42 L49 18 L49 34 L66 34 L66 50 L49 50 L49 65 Z M23 73 L77 73 L77 81 L23 81 Z";
        if (id == R.id.btn_r3) return accent ? "M29 34 L21 34 L21 50 L29 50 Z" : "M80 42 L51 18 L51 34 L34 34 L34 50 L51 50 L51 65 Z M23 73 L77 73 L77 81 L23 81 Z";
        return "";
    }

    private static void shape(Canvas c, String data, Paint skin) {
        if (data.isEmpty()) return;
        Path path = PathParser.createPathFromPathData(data);
        path.setFillType(Path.FillType.EVEN_ODD);
        c.drawPath(path, skin);
    }

    private static String keyBadgeLabel(int id) {
        if (id == R.id.btn_x) return "X";
        if (id == R.id.btn_y) return "Y";
        if (id == R.id.btn_b) return "B";
        if (id == R.id.btn_a) return "A";
        if (id == R.id.btn_lt) return "LT";
        if (id == R.id.btn_lb) return "LB";
        if (id == R.id.btn_rt) return "RT";
        if (id == R.id.btn_rb) return "RB";
        if (id == R.id.btn_l3) return "L3";
        if (id == R.id.btn_r3) return "R3";
        if (id == R.id.btn_select) return "SEL";
        if (id == R.id.btn_start) return "ST";
        return "";
    }

    static void drawKeyBadge(Canvas c, String label, float cx, float cy, float radius, boolean pressed) {
        if (label == null || label.isEmpty()) return;
        Paint fill = ink(pressed ? 0xF53A140B : 0xF0120908, 0);
        c.drawCircle(cx, cy, radius, fill);
        Paint border = ink(pressed ? 0xFFFFE5A6 : 0xECE2BE82, 1.8f);
        c.drawCircle(cx, cy, radius, border);

        Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
        text.setColor(pressed ? 0xFFFFFFFF : 0xFFFFF5E0);
        text.setTextAlign(Paint.Align.CENTER);
        text.setFakeBoldText(true);
        if (label.length() <= 1) {
            text.setTextSize(17.5f);
        } else if (label.length() == 2) {
            text.setTextSize(13.0f);
        } else {
            text.setTextSize(10.0f);
        }
        Paint.FontMetrics fm = text.getFontMetrics();
        float baseline = cy - (fm.ascent + fm.descent) * 0.5f;
        c.drawText(label, cx, baseline, text);
    }

    private static void drawAction(Canvas c, int w, int h, int id, boolean pressed, boolean toggledOff) {
        boolean utility = id == R.id.btn_hud_edit || id == R.id.btn_hud_pause || id == R.id.btn_hud_toggle
                || id == R.id.btn_select || id == R.id.btn_start || id == R.id.btn_l3 || id == R.id.btn_r3;
        boolean primary = id == R.id.btn_x;
        boolean hot = primary || id == R.id.btn_lb || id == R.id.btn_y;
        int rim = pressed ? 0xFFFFD99B : hot ? 0xFFEF8452 : 0xD6E8BF84;
        int tint = pressed ? 0xFFFFD37A : hot ? 0xFFFF8042 : 0xFFF6BC65;
        int glyph = pressed ? 0xFFFFFFFF : id == R.id.btn_hud_edit ? 0xFFFFCD80 : 0xFFFFF2D6;
        c.translate(w * .5f, h * .5f);
        float scale = Math.min(w, h) / 100f;
        c.scale(scale, scale);
        c.save();
        if (utility) {
            c.drawCircle(0,0,35,ink(pressed ? 0xD788351E : 0x81110908,0));
            if (id == R.id.btn_hud_edit || id == R.id.btn_hud_toggle || pressed) {
                c.drawArc(-35,-35,35,35,-20,270,false,ink(rim,2.2f));
            }
            c.scale(.65f,.65f);
        } else {
            // Slightly inset visual plate so View bounds include a forgiving invisible touch halo
            // while keeping the minimalist gothic sigil silhouette clean and compact.
            float r = primary ? 39 : 36;
            c.drawCircle(0,0,r,ink(pressed ? 0xDBAE3920 : primary ? 0xBD4B100A : 0x99110807,0));
            c.drawCircle(0,0,r,ink(0xBA1E0C07,3.6f));
            c.drawCircle(0,0,r,ink(rim,primary ? 2.3f : 1.7f));
            if (primary || pressed) {
                float outer = primary ? 44 : 41;
                c.drawArc(-outer,-outer,outer,outer,128,110,false,ink(tint,1.7f));
                c.drawArc(-outer,-outer,outer,outer,-52,110,false,ink(tint,1.7f));
            }
            if (!primary) shape(c,"M-7 36 L0 33 L7 36 L0 41 Z",ink(tint,0));
            float k = pressed ? .68f : primary ? .86f : .74f;
            c.scale(k,k);
        }
        c.translate(-50,-50);
        Paint body = ink(glyph,0);
        body.setShadowLayer(3f,0,2f,0xEE160602);
        shape(c,glyph(id,false),body);
        shape(c,glyph(id,true),ink(tint,0));
        if (id == R.id.btn_hud_toggle && toggledOff) {
            Paint slash = ink(0xFFF27970, 8.5f);
            slash.setStrokeCap(Paint.Cap.ROUND);
            c.drawLine(18f, 82f, 82f, 18f, slash);
        }
        c.restore();

        // Crisp circular Xbox button key indicator badge in upper-right rim
        String badge = keyBadgeLabel(id);
        if (!badge.isEmpty()) {
            float bPos = utility ? 27f : (primary ? 28f : 26.5f);
            float bRad = utility ? 15.0f : 13.5f;
            drawKeyBadge(c, badge, bPos, -bPos, bRad, pressed);
        }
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
}
