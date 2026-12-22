package io.github.eladerino.jsrfencore;

/**
 * The Deck HUD's block capitals, for the parts of the app Android draws.
 *
 * The HUD itself is drawn by the engine (src/nv2a_dk/dk_hudkit.c). The touch
 * controls and the setup screen are Android views, which the engine's kit
 * cannot reach, so its letters are here a second time. tests/touch_letters
 * compares the two tables, so one cannot change without the other.
 *
 * A letter is a few strokes over a grid 4 wide and 6 tall: pairs of points,
 * -1 ends a stroke and -2 ends the letter. Strokes instead of a font file
 * mean one shape works at every size and nothing has to be licensed.
 * No Android classes in here, so it can be tested on a computer.
 */
final class HudLetters {
    private HudLetters() { }

    /** How far a letter leans: this much sideways for each unit of height. */
    static final float LEAN = 0.20f;

    /* digits */
    private static final byte[][] DIGITS = {
        { 0,0, 3,0, 4,1, 4,6, 1,6, 0,5, 0,0, -1, -2 },  // 0
        { 0,1, 1,0, 1,6, -1, -2 },  // 1
        { 0,0, 3,0, 4,1, 4,3, 0,3, 0,6, 4,6, -1, -2 },  // 2
        { 0,0, 3,0, 4,1, 4,6, 1,6, 0,5, -1, 1,3, 4,3, -1, -2 },  // 3
        { 0,0, 0,3, 4,3, -1, 3,1, 3,6, -1, -2 },  // 4
        { 4,0, 0,0, 0,3, 3,3, 4,4, 4,6, 1,6, 0,5, -1, -2 },  // 5
        { 4,0, 0,0, 0,5, 1,6, 4,6, 4,3, 0,3, -1, -2 },  // 6
        { 0,0, 3,0, 4,1, 2,6, -1, -2 },  // 7
        { 0,0, 3,0, 4,1, 4,6, 1,6, 0,5, 0,0, -1, 0,3, 4,3, -1, -2 },  // 8
        { 4,3, 0,3, 0,0, 3,0, 4,1, 4,6, 1,6, 0,5, -1, -2 },  // 9
    };

    /* capitals */
    private static final byte[][] UPPER = {
        { 0,6, 0,1, 1,0, 4,0, 4,6, -1, 0,3, 4,3, -1, -2 },  // A
        { 0,0, 3,0, 4,1, 4,2, 3,3, 4,4, 4,6, 0,6, 0,0, -1, 0,3, 3,3, -1, -2 },  // B
        { 4,0, 0,0, 0,6, 4,6, -1, -2 },  // C
        { 0,0, 3,0, 4,1, 4,5, 3,6, 0,6, 0,0, -1, -2 },  // D
        { 4,0, 0,0, 0,6, 4,6, -1, 0,3, 3,3, -1, -2 },  // E
        { 4,0, 0,0, 0,6, -1, 0,3, 3,3, -1, -2 },  // F
        { 4,0, 0,0, 0,6, 4,6, 4,3, 2,3, -1, -2 },  // G
        { 0,0, 0,6, -1, 4,0, 4,6, -1, 0,3, 4,3, -1, -2 },  // H
        { 0,0, 4,0, -1, 2,0, 2,6, -1, 0,6, 4,6, -1, -2 },  // I
        { 4,0, 4,6, 0,6, 0,4, -1, -2 },  // J
        { 0,0, 0,6, -1, 4,0, 1,3, 4,6, -1, 0,3, 1,3, -1, -2 },  // K
        { 0,0, 0,6, 4,6, -1, -2 },  // L
        { 0,6, 0,0, 2,3, 4,0, 4,6, -1, -2 },  // M
        { 0,6, 0,0, 4,6, 4,0, -1, -2 },  // N
        { 0,0, 4,0, 4,6, 0,6, 0,0, -1, -2 },  // O
        { 0,6, 0,0, 3,0, 4,1, 4,3, 0,3, -1, -2 },  // P
        { 0,0, 4,0, 4,6, 0,6, 0,0, -1, 2,4, 4,6, -1, -2 },  // Q
        { 0,6, 0,0, 3,0, 4,1, 4,3, 0,3, -1, 2,3, 4,6, -1, -2 },  // R
        { 4,0, 0,0, 0,3, 4,3, 4,6, 0,6, -1, -2 },  // S
        { 0,0, 4,0, -1, 2,0, 2,6, -1, -2 },  // T
        { 0,0, 0,6, 4,6, 4,0, -1, -2 },  // U
        { 0,0, 2,6, 4,0, -1, -2 },  // V
        { 0,0, 0,6, 2,3, 4,6, 4,0, -1, -2 },  // W
        { 0,0, 4,6, -1, 4,0, 0,6, -1, -2 },  // X
        { 0,0, 2,3, 4,0, -1, 2,3, 2,6, -1, -2 },  // Y
        { 0,0, 4,0, 0,6, 4,6, -1, -2 },  // Z
    };

    /** The strokes of a letter, or null for a space and anything the kit lacks. */
    static byte[] glyph(char c) {
        if (c >= '0' && c <= '9') return DIGITS[c - '0'];
        if (c >= 'A' && c <= 'Z') return UPPER[c - 'A'];
        switch (c) {
        case 'o': return new byte[] { 0,3, 3,3, 3,6, 0,6, 0,3, -1, -2 };
        case 'x': return new byte[] { 0,3, 3,6, -1, 3,3, 0,6, -1, -2 };
        case '/': return new byte[] { 3,0, 1,6, -1, -2 };
        case '-': return new byte[] { 0,3, 4,3, -1, -2 };
        case '.': return new byte[] { 1,6, 1,6, -1, -2 };
        case ',': return new byte[] { 1,5, 0,7, -1, -2 };
        case ':': return new byte[] { 1,2, 1,2, -1, 1,5, 1,5, -1, -2 };
        case '!': return new byte[] { 1,0, 1,4, -1, 1,6, 1,6, -1, -2 };
        case '\'': return new byte[] { 1,0, 1,2, -1, -2 };
        case '(': return new byte[] { 2,0, 1,1, 1,5, 2,6, -1, -2 };
        case ')': return new byte[] { 0,0, 1,1, 1,5, 0,6, -1, -2 };
        case '&': return new byte[] { 4,6, 0,2, 1,0, 2,1, 0,4, 0,6, 2,6, 4,3, -1, -2 };
        case '?': return new byte[] { 0,1, 1,0, 3,0, 4,1, 4,2, 2,3, 2,4, -1, 2,6, 2,6, -1, -2 };
        default: return null;
        }
    }

    /** How far the next letter starts from this one, in grid units. */
    static float advance(char c) {
        switch (c) {
        case '1': return 3.8f;
        case 'o': case 'x': case '/': return 5f;
        case '.': case ',': case ':': case '!': case '\'': return 3.2f;
        case '(': case ')': return 4f;
        case '-': case '&': case '?': return 6f;
        default: return glyph(c) != null ? 6f : 4f;
        }
    }

    /** The width of a word set 1 tall, without the lean or the stroke's own thickness. */
    static float width(String s) {
        float w = 0;
        for (int i = 0; i < s.length(); i++) w += advance(s.charAt(i));
        return w > 0 ? (w - 2f) / 6f : 0;     /* no gap after the last letter */
    }

    /** Takes each closed shape of a word: x, y, x, y and so on. */
    interface Shapes {
        void add(float[] xy);
    }

    /**
     * The outline of a word set 1 tall, its top left at 0, 0, drawn with a
     * pen t wide. Every stroke is a bar with an octagon at each end: the
     * octagon's flat sides line up with both the straight and the 45 degree
     * strokes, so corners join with no notch. All the shapes turn the same
     * way round. Filled together by the non-zero rule they then make one
     * solid letter, where opposite turns would cancel out and leave holes
     * at the joins.
     */
    static void outline(String s, float t, Shapes out) {
        float x = 0;
        for (int i = 0; i < s.length(); i++) {
            byte[] g = glyph(s.charAt(i));
            float px = 0, py = 0;
            boolean pen = false;
            for (int k = 0; g != null && g[k] != -2; ) {
                if (g[k] == -1) {
                    pen = false;
                    k++;
                    continue;
                }
                float qy = g[k + 1] / 6f, qx = x + g[k] / 6f + (1f - qy) * LEAN;
                if (pen) bar(px, py, qx, qy, t, out);
                joint(qx, qy, t, out);
                px = qx;
                py = qy;
                pen = true;
                k += 2;
            }
            x += advance(s.charAt(i)) / 6f;
        }
    }

    private static void bar(float x0, float y0, float x1, float y1, float t, Shapes out) {
        float dx = x1 - x0, dy = y1 - y0, l = (float) Math.sqrt(dx * dx + dy * dy);
        if (l < 1e-5f) return;
        float nx = -dy / l * t / 2, ny = dx / l * t / 2;
        out.add(new float[] { x0 - nx, y0 - ny, x1 - nx, y1 - ny, x1 + nx, y1 + ny, x0 + nx, y0 + ny });
    }

    private static void joint(float x, float y, float t, Shapes out) {
        double r = t / 2 / Math.cos(Math.PI / 8);   /* the flats, not the points, are t apart */
        float[] p = new float[16];
        for (int i = 0; i < 8; i++) {
            double a = Math.PI / 8 + Math.PI / 4 * i;
            p[i * 2] = x + (float) (r * Math.cos(a));
            p[i * 2 + 1] = y + (float) (r * Math.sin(a));
        }
        out.add(p);
    }
}
