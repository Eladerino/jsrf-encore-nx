package io.github.eladerino.jsrfencore;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.DashPathEffect;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Shader;

import java.util.HashMap;
import java.util.Map;

/**
 * The Deck HUD's parts on an Android canvas: lettering, plate, strip, cut
 * tab, reel and sprayed paint, in the HUD's own colours, for the touch
 * controls and the setup screen. The shapes follow src/nv2a_dk/dk_hudkit.c.
 *
 * Yellow is what is yours or live (a held button, the main choice), cyan is
 * movement (the stick's reel, the line under a title), and the rest is
 * charcoal with an ink keyline.
 */
final class HudKit {
    static final int INK = Color.rgb(12, 12, 18), WHITE = Color.rgb(248, 248, 242),
            SOFT = Color.rgb(200, 200, 208), DIM = Color.rgb(96, 98, 108),
            YEL_T = Color.rgb(255, 230, 70), YEL_B = Color.rgb(246, 172, 0),
            CYAN_T = Color.rgb(124, 238, 255), CYAN_B = Color.rgb(16, 172, 226),
            PLATE = Color.argb(238, 18, 18, 26), WINDOW = Color.rgb(10, 10, 15),
            PRIMER = Color.rgb(46, 47, 58), STRIP = Color.argb(228, 10, 10, 14),
            SHADOW = Color.argb(110, 0, 0, 0),
            TAB_T = Color.rgb(40, 41, 52), TAB_B = Color.rgb(24, 24, 32);

    /* The pen's width against the letter's height: on a plate, over the
     * picture, and the keyline round the one over the picture. */
    private static final float PEN_FLAT = 0.21f, PEN = 0.23f, PEN_KEY = PEN + 0.18f;

    private final Paint mFill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint mLine = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path mPath = new Path();
    private final RectF mBox = new RectF();
    /* Words set once, 1 tall, and scaled when drawn: a held stick redraws
     * the controls on every move, and building outlines is the slow part. */
    private final Map<String, Path> mWords = new HashMap<>();

    /* Above 1, the see-through parts fill in (the Opacity setting's 85%). */
    private float mSolid = 1f;

    HudKit() {
        mLine.setStyle(Paint.Style.STROKE);
    }

    void solid(float k) {
        mSolid = Math.max(1f, k);
    }

    private int glass(int alpha, int colour) {
        return Color.argb(Math.min(255, Math.round(alpha * mSolid)),
                          Color.red(colour), Color.green(colour), Color.blue(colour));
    }

    /* ---- lettering ------------------------------------------------------- */

    private void word(Canvas c, String s, float pen, float x, float y, float size, int colour) {
        Path p = mWords.get(pen + s);
        if (p == null) {
            final Path made = new Path();       /* non-zero winding, a Path's default */
            HudLetters.outline(s, pen, q -> {
                made.moveTo(q[0], q[1]);
                for (int i = 2; i < q.length; i += 2) made.lineTo(q[i], q[i + 1]);
                made.close();
            });
            mWords.put(pen + s, p = made);
        }
        mFill.setColor(colour);
        c.save();
        c.translate(x, y);
        c.scale(size, size);
        c.drawPath(p, mFill);
        c.restore();
    }

    static float width(String s, float size) {
        return HudLetters.width(s) * size;
    }

    /** The size a word is set at to fit maxWidth, at most `size`. */
    static float fit(String s, float size, float maxWidth) {
        float w = width(s, size) + size * (HudLetters.LEAN + PEN);
        return w > maxWidth ? size * maxWidth / w : size;
    }

    /** Lettering over the picture: a shadow, an ink keyline, then the colour. x, y is its top left. */
    void text(Canvas c, String s, float x, float y, float size, int colour) {
        word(c, s, PEN_KEY, x + size * 0.108f, y + size * 0.126f, size, SHADOW);
        word(c, s, PEN_KEY, x, y, size, INK);
        word(c, s, PEN, x, y, size, colour);
    }

    /** Lettering on a plate or strip, which gives the contrast itself. */
    void label(Canvas c, String s, float x, float y, float size, int colour) {
        word(c, s, PEN_FLAT, x, y, size, colour);
    }

    /** A label centred on a point. The lean pushes a word right by half of it. */
    void labelMid(Canvas c, String s, float cx, float cy, float size, int colour) {
        label(c, s, cx - width(s, size) / 2 - size * HudLetters.LEAN / 2, cy - size / 2, size, colour);
    }

    /* ---- parts ----------------------------------------------------------- */

    private void round(Canvas c, float x0, float y0, float x1, float y1, float r, int colour) {
        mBox.set(x0, y0, x1, y1);
        mFill.setColor(colour);
        c.drawRoundRect(mBox, r, r, mFill);
    }

    private void disc(Canvas c, float x, float y, float r, int colour) {
        mFill.setColor(colour);
        c.drawCircle(x, y, r, mFill);
    }

    private void ring(Canvas c, float x, float y, float r, float w, int colour) {
        mLine.setColor(colour);
        mLine.setStrokeWidth(w);
        c.drawCircle(x, y, r, mLine);
    }

    private void bar(Canvas c, float x0, float y0, float x1, float y1, float w, int colour) {
        mLine.setColor(colour);
        mLine.setStrokeWidth(w);
        c.drawLine(x0, y0, x1, y1, mLine);
    }

    /** One of the pad's buttons, r in radius. */
    void button(Canvas c, String s, float x, float y, float r, boolean held) {
        float u = r / 56;       /* the size the look was drawn at */
        disc(c, x + 3 * u, y + 3 * u, r + 3 * u, Color.argb(70, 0, 0, 0));
        disc(c, x, y, r, held ? YEL_T : glass(150, PLATE));
        ring(c, x, y, r + 1.6f * u, 3.4f * u, INK);
        ring(c, x, y, r - 3.4f * u, 2.2f * u, held ? INK : glass(190, WHITE));
        float size = fit(s, r * 0.62f, r * 1.6f);
        float left = x - width(s, size) / 2 - size * HudLetters.LEAN / 2;
        if (held) label(c, s, left, y - size / 2, size, INK);
        else text(c, s, left, y - size / 2, size, WHITE);
    }

    /** The stick: its ground at x, y and the thumb's reel at kx, ky. */
    void stick(Canvas c, float x, float y, float r, float kx, float ky) {
        float u = r / 78;
        disc(c, x, y, r, glass(120, PLATE));
        ring(c, x, y, r + 1.6f * u, 3.4f * u, INK);
        ring(c, x, y, r - 3.5f * u, 2 * u, glass(120, WHITE));
        reel(c, kx, ky, r * 0.42f);
    }

    /** A tape reel: white flange with three slots, dark well, cyan hub with three spokes. */
    void reel(Canvas c, float x, float y, float r) {
        final float u = r / 15, turn = 0.35f - (float) Math.PI / 2, third = (float) Math.PI * 2 / 3;
        disc(c, x, y, r + 1.4f * u, INK);
        disc(c, x, y, r, WHITE);
        for (int i = 0; i < 3; i++) {
            float a = turn + third / 2 + third * i, ca = (float) Math.cos(a), sa = (float) Math.sin(a);
            bar(c, x + r * 0.66f * ca, y + r * 0.66f * sa, x + r * 0.9f * ca, y + r * 0.9f * sa, 1.5f * u, INK);
        }
        disc(c, x, y, r * 0.62f, INK);
        disc(c, x, y, r * 0.42f, CYAN_B);
        mBox.set(x - r * 0.42f, y - r * 0.42f, x + r * 0.42f, y + r * 0.42f);
        mFill.setColor(CYAN_T);
        c.drawArc(mBox, 180, 180, true, mFill);
        for (int i = 0; i < 3; i++) {
            float a = turn + third * i;
            bar(c, x, y, x + r * 0.42f * (float) Math.cos(a), y + r * 0.42f * (float) Math.sin(a), 0.9f * u, INK);
        }
    }

    /** A leaning black strip with a word on it, centred in the box a finger can hit. */
    void strip(Canvas c, String s, RectF hit, boolean held) {
        float h = hit.height() * 0.43f, size = hit.height() * 0.186f, lean = h * 0.3f;
        float w = width(s, size) + hit.height() * 0.486f;
        float x = hit.centerX() - w / 2, y = hit.centerY() - h / 2, d = h * 0.055f;
        for (int pass = 0; pass < 2; pass++) {
            float o = pass == 0 ? d : 0;
            mPath.rewind();
            mPath.moveTo(x + lean + o, y + o);
            mPath.lineTo(x + lean + w + o, y + o);
            mPath.lineTo(x + w + o, y + h + o);
            mPath.lineTo(x + o, y + h + o);
            mPath.close();
            mFill.setColor(pass == 0 ? SHADOW : held ? YEL_T : STRIP);
            c.drawPath(mPath, mFill);
        }
        labelMid(c, s, x + (w + lean) / 2, hit.centerY(), size, held ? INK : WHITE);
    }

    /** The Deck's plate: shadow, keyline, body and a screw in each corner. */
    void plate(Canvas c, float x0, float y0, float x1, float y1, float r, float u, int colour) {
        round(c, x0 + 2 * u, y0 + 2 * u, x1 + 5 * u, y1 + 5 * u, r + 2 * u, SHADOW);
        round(c, x0 - 2.6f * u, y0 - 2.6f * u, x1 + 2.6f * u, y1 + 2.6f * u, r + 2.4f * u, INK);
        round(c, x0, y0, x1, y1, r, colour);
        float in = 7 * u, d = 1.8f * u;
        disc(c, x0 + in, y0 + in, d, DIM);
        disc(c, x1 - in, y0 + in, d, DIM);
        disc(c, x0 + in, y1 - in, d, DIM);
        disc(c, x1 - in, y1 - in, d, DIM);
    }

    /** The way into the menu: a gear on a plate, centred in the box a finger can hit. */
    void gear(Canvas c, RectF hit, boolean held) {
        float half = hit.width() * 0.4f, u = half / 28, x = hit.centerX(), y = hit.centerY(), r = 15 * u;
        plate(c, x - half, y - half, x + half, y + half, 9 * u, u, held ? YEL_T : PLATE);
        int col = held ? INK : WHITE;
        for (int i = 0; i < 8; i++) {
            float a = (float) Math.PI / 4 * i, ca = (float) Math.cos(a), sa = (float) Math.sin(a);
            bar(c, x + r * 0.6f * ca, y + r * 0.6f * sa, x + r * ca, y + r * sa, r * 0.34f, col);
        }
        ring(c, x, y, r * 0.55f, r * 0.34f, col);
    }

    /** A leaning tab with two corners cut: yellow for the main choice, charcoal for the rest. */
    void tab(Canvas c, float x, float y, float w, float h, boolean yellow, int edge) {
        float lean = h * 0.185f, cut = h * 0.22f, k = h * 0.055f;
        cut(x + k, y + k, w, h, lean, cut, k);
        mFill.setColor(SHADOW);
        c.drawPath(mPath, mFill);
        cut(x, y, w, h, lean, cut, k);
        mFill.setColor(edge);
        c.drawPath(mPath, mFill);
        cut(x, y, w, h, lean, cut, 0);
        mFill.setShader(new LinearGradient(0, y, 0, y + h, yellow ? YEL_T : TAB_T, yellow ? YEL_B : TAB_B,
                                           Shader.TileMode.CLAMP));
        mFill.setColor(Color.BLACK);
        c.drawPath(mPath, mFill);
        mFill.setShader(null);
    }

    private void cut(float x, float y, float w, float h, float lean, float cut, float grow) {
        float s = lean / h, sx = 1 + 2 * grow / w, sy = 1 + 2 * grow / h, mx = x + w / 2, my = y + h / 2;
        float[] p = { x + lean, y, x + w - cut, y, x + w - s * cut, y + cut,
                      x + w - lean, y + h, x + cut, y + h, x + s * cut, y + h - cut };
        mPath.rewind();
        for (int i = 0; i < p.length; i += 2) {
            float px = mx + (p[i] - mx) * sx, py = my + (p[i + 1] - my) * sy;
            if (i == 0) mPath.moveTo(px, py); else mPath.lineTo(px, py);
        }
        mPath.close();
    }

    /**
     * Paint sprayed along a bar from x0 to xe, of a bar that ends at x1. The
     * ragged edge is pinned to places along the whole bar, so as it grows the
     * paint is uncovered where it lies and does not crawl.
     */
    void spray(Canvas c, float x0, float x1, float y0, float y1, float xe, float u, int seed, int top, int bottom) {
        if (xe <= x0 + 0.5f * u) return;
        float step = 3 * u, amp = 0.7f * u;
        int n = (int) Math.ceil((xe - x0) / step);
        mPath.rewind();
        mPath.moveTo(x0, y0 + (rand(0, seed) - 0.5f) * 2 * amp);
        for (int i = 1; i <= n; i++)
            mPath.lineTo(Math.min(xe, x0 + i * step), y0 + (rand(i, seed) - 0.5f) * 2 * amp);
        mPath.lineTo(xe + (1.5f + 2 * rand(0, seed + 3)) * u, (y0 + y1) / 2);
        for (int i = n; i >= 0; i--)
            mPath.lineTo(Math.min(xe, x0 + i * step), y1 + (rand(i, seed + 7) - 0.5f) * 2 * amp);
        mPath.close();
        mFill.setShader(new LinearGradient(0, y0, 0, y1, top, bottom, Shader.TileMode.CLAMP));
        mFill.setColor(Color.BLACK);
        c.drawPath(mPath, mFill);
        mFill.setShader(null);
    }

    /** A short run of paint under a sprayed line. */
    void drip(Canvas c, float x, float y, float len, float w, int colour) {
        bar(c, x, y, x, y + len, w, colour);
        disc(c, x, y + len, w * 0.9f, colour);
    }

    /* The kit's own hash, so an edge is ragged the same way every time. */
    private static float rand(int i, int seed) {
        int x = i * 0x9E3779B1 ^ seed * 0x85EBCA77;
        x ^= x >>> 15; x *= 0x85EBCA77; x ^= x >>> 13; x *= 0xC2B2AE3D; x ^= x >>> 16;
        return (x & 0xFFFFFF) / 16777215f;
    }

    /* ---- the layout editor ------------------------------------------------ */

    /** A dashed ring or box round a control that is hidden. */
    void dashed(Canvas c, RectF b, boolean oval, float w, float dash) {
        mLine.setPathEffect(new DashPathEffect(new float[] { dash, dash * 0.8f }, 0));
        mLine.setColor(WHITE);
        mLine.setStrokeWidth(w);
        if (oval) c.drawOval(b, mLine); else c.drawRoundRect(b, dash, dash, mLine);
        mLine.setPathEffect(null);
    }

    /** Round the control that is picked: yellow, with ink either side. */
    void picked(Canvas c, RectF b, float r, float w) {
        mLine.setColor(INK);
        mLine.setStrokeWidth(w * 2);
        c.drawRoundRect(b, r, r, mLine);
        mLine.setColor(YEL_T);
        mLine.setStrokeWidth(w);
        c.drawRoundRect(b, r, r, mLine);
    }
}
