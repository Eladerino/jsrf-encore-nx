/* The Remade HUD's drawing kit (dk_hudkit.h). */
#include "dk_hudkit.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---- colour ------------------------------------------------------------- */

#define RGBA(r, g, b, a) ((uint32_t)(r) | (uint32_t)(g) << 8 | (uint32_t)(b) << 16 | (uint32_t)(a) << 24)

/* Colour has a job, so each one answers a single question at a glance:
 * yellow is the player's own (health, paint, a boost ready), cyan is
 * movement and progress (speed, tags, laps), red only danger (health under
 * a quarter), pink only while a boost runs. Black carries everything else,
 * as the frame does on the game's own screens. */
#define C_INK      RGBA(12, 12, 18, 255)
#define C_SHADOW   RGBA(0, 0, 0, 110)
#define C_STRIP    RGBA(10, 10, 14, 228)
#define C_EMPTY    RGBA(58, 60, 70, 235)
#define C_DIM      RGBA(96, 98, 108, 255)
#define C_WHITE    RGBA(248, 248, 242, 255)
#define C_YEL_T    RGBA(255, 230, 70, 255)
#define C_YEL_B    RGBA(246, 172, 0, 255)
#define C_OCHRE    RGBA(160, 118, 26, 255)
#define C_RED_T    RGBA(255, 108, 90, 255)
#define C_RED_B    RGBA(214, 30, 38, 255)
#define C_CYAN_T   RGBA(124, 238, 255, 255)
#define C_CYAN_B   RGBA(16, 172, 226, 255)
#define C_PINK_T   RGBA(255, 138, 206, 255)
#define C_PINK_B   RGBA(238, 40, 146, 255)

/* Scales the alpha of every vertex written since n0 by f (defined with
 * the Deck's helpers below). */
static void fade_since(HkBuf *b, int n0, float f);

/* ---- primitives ---------------------------------------------------------- */

static void tri(HkBuf *b, float x0, float y0, uint32_t c0, float x1, float y1, uint32_t c1,
                float x2, float y2, uint32_t c2)
{
    if (b->n + 3 > b->cap) {
        b->dropped++;
        return;
    }
    b->v[b->n++] = (HkVert){ x0, y0, c0 };
    b->v[b->n++] = (HkVert){ x1, y1, c1 };
    b->v[b->n++] = (HkVert){ x2, y2, c2 };
}

/* Corners clockwise from top left; the top pair takes ct, the bottom cb,
 * which is the whole cel shade: a lit top running to a shaded bottom. */
static void quad(HkBuf *b, const float p[8], uint32_t ct, uint32_t cb)
{
    tri(b, p[0], p[1], ct, p[2], p[3], ct, p[4], p[5], cb);
    tri(b, p[0], p[1], ct, p[4], p[5], cb, p[6], p[7], cb);
}

/* A shape leaning right by `lean` (its top shifted right of its bottom):
 * the slant every piece shares, so the HUD reads as moving forward. */
static void para(float out[8], float x, float y, float w, float h, float lean)
{
    out[0] = x + lean; out[1] = y;
    out[2] = x + w + lean; out[3] = y;
    out[4] = x + w; out[5] = y + h;
    out[6] = x; out[7] = y + h;
}

/* Grown by k on every side for a keyline. The slanted sides move out
 * along their own normal, not sideways, so the line is k thick all round. */
static void para_grow(float out[8], const float p[8], float k, float lean_per_h)
{
    float side = k * sqrtf(1.0f + lean_per_h * lean_per_h), dx = k * lean_per_h;
    out[0] = p[0] - side + dx; out[1] = p[1] - k;
    out[2] = p[2] + side + dx; out[3] = p[3] - k;
    out[4] = p[4] + side - dx; out[5] = p[5] + k;
    out[6] = p[6] - side - dx; out[7] = p[7] + k;
}

static void offset(float out[8], const float p[8], float dx, float dy)
{
    int i;
    for (i = 0; i < 8; i += 2) {
        out[i] = p[i] + dx;
        out[i + 1] = p[i + 1] + dy;
    }
}

/* Shadow, keyline, then the paint: the order the eye reads a sticker. */
static void plate(HkBuf *b, float x, float y, float w, float h, float lean, float k,
                  uint32_t ct, uint32_t cb)
{
    float p[8], g[8], s[8];
    para(p, x, y, w, h, lean);
    para_grow(g, p, k, lean / h);
    offset(s, g, k * 1.4f, k * 1.4f);
    quad(b, s, C_SHADOW, C_SHADOW);
    quad(b, g, C_INK, C_INK);
    quad(b, p, ct, cb);
}

/* The black strip every label sits on, drawn as a shape. It carried
 * three white bar marks at its head until the owner's pick (Dec 21,
 * 2026, sheet rows 511/513), so the strip is bare and its callers
 * close up the space. The Deck tape's slash tab went too on Dec 22. */
static void strip(HkBuf *b, float x, float y, float w, float h, float u)
{
    float p[8], s[8];
    para(p, x, y, w, h, h * 0.30f);
    offset(s, p, 1.6f * u, 1.6f * u);
    quad(b, s, C_SHADOW, C_SHADOW);
    quad(b, p, C_STRIP, C_STRIP);
}

static void disc(HkBuf *b, float cx, float cy, float rx, float ry, uint32_t ct, uint32_t cb)
{
    enum { N = 24 };
    int i;
    for (i = 0; i < N; i++) {
        float a0 = 6.2831853f * i / N, a1 = 6.2831853f * (i + 1) / N;
        float y0 = cy + ry * sinf(a0), y1 = cy + ry * sinf(a1);
        uint32_t c0 = y0 < cy ? ct : cb, c1 = y1 < cy ? ct : cb;
        tri(b, cx, cy, ct, cx + rx * cosf(a0), y0, c0, cx + rx * cosf(a1), y1, c1);
    }
}

/* One stroke of the lettering: a band of width t along the segment. The
 * ends are left square and every point gets an octagon of the same
 * width (joint), whose flat sides lie along both the straight and the 45
 * degree strokes, so corners and cut corners join with no spike or notch. */
static void stroke(HkBuf *b, float x0, float y0, float x1, float y1, float t, uint32_t c)
{
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy), p[8];
    float nx, ny;
    if (l < 1e-4f)
        return;
    nx = -dy / l * t * 0.5f; ny = dx / l * t * 0.5f;
    p[0] = x0 + nx; p[1] = y0 + ny; p[2] = x1 + nx; p[3] = y1 + ny;
    p[4] = x1 - nx; p[5] = y1 - ny; p[6] = x0 - nx; p[7] = y0 - ny;
    quad(b, p, c, c);
}

static void joint(HkBuf *b, float x, float y, float t, uint32_t c)
{
    const float r = t * 0.5f / 0.9238795f;     /* flats at t/2: r cos 22.5 */
    float px[8], py[8];
    int i;
    for (i = 0; i < 8; i++) {
        float a = 0.3926991f + 0.7853982f * i;
        px[i] = x + r * cosf(a);
        py[i] = y + r * sinf(a);
    }
    for (i = 1; i < 7; i++)     /* a fan from one corner: six triangles */
        tri(b, px[0], py[0], c, px[i], py[i], c, px[i + 1], py[i + 1], c);
}

/* ---- lettering ----------------------------------------------------------- */

/* Block capitals on a 4 x 6 grid: each glyph is strokes of grid points, a
 * stroke ending at -1 and the glyph at -2. The digits have their top right
 * and bottom left corners cut, the same diagonal as the HUD's slant, which
 * is what makes them read as one set with the plates; a plain square zero
 * reads as a letter O at a glance. */
static const signed char g_digits[10][36] = {
    { 0,0, 3,0, 4,1, 4,6, 1,6, 0,5, 0,0, -1, -2 },
    { 0,1, 1,0, 1,6, -1, -2 },
    { 0,0, 3,0, 4,1, 4,3, 0,3, 0,6, 4,6, -1, -2 },
    { 0,0, 3,0, 4,1, 4,6, 1,6, 0,5, -1, 1,3, 4,3, -1, -2 },
    { 0,0, 0,3, 4,3, -1, 3,1, 3,6, -1, -2 },
    { 4,0, 0,0, 0,3, 3,3, 4,4, 4,6, 1,6, 0,5, -1, -2 },
    { 4,0, 0,0, 0,5, 1,6, 4,6, 4,3, 0,3, -1, -2 },
    { 0,0, 3,0, 4,1, 2,6, -1, -2 },
    { 0,0, 3,0, 4,1, 4,6, 1,6, 0,5, 0,0, -1, 0,3, 4,3, -1, -2 },
    { 4,3, 0,3, 0,0, 3,0, 4,1, 4,6, 1,6, 0,5, -1, -2 },
};
static const signed char g_upper[26][32] = {
    { 0,6, 0,1, 1,0, 4,0, 4,6, -1, 0,3, 4,3, -1, -2 },                  /* A */
    { 0,0, 3,0, 4,1, 4,2, 3,3, 4,4, 4,6, 0,6, 0,0, -1, 0,3, 3,3, -1, -2 }, /* B */
    { 4,0, 0,0, 0,6, 4,6, -1, -2 },                                     /* C */
    { 0,0, 3,0, 4,1, 4,5, 3,6, 0,6, 0,0, -1, -2 },                      /* D */
    { 4,0, 0,0, 0,6, 4,6, -1, 0,3, 3,3, -1, -2 },                       /* E */
    { 4,0, 0,0, 0,6, -1, 0,3, 3,3, -1, -2 },                            /* F */
    { 4,0, 0,0, 0,6, 4,6, 4,3, 2,3, -1, -2 },                           /* G */
    { 0,0, 0,6, -1, 4,0, 4,6, -1, 0,3, 4,3, -1, -2 },                   /* H */
    { 0,0, 4,0, -1, 2,0, 2,6, -1, 0,6, 4,6, -1, -2 },                   /* I */
    { 4,0, 4,6, 0,6, 0,4, -1, -2 },                                     /* J */
    { 0,0, 0,6, -1, 4,0, 1,3, 4,6, -1, 0,3, 1,3, -1, -2 },              /* K */
    { 0,0, 0,6, 4,6, -1, -2 },                                          /* L */
    { 0,6, 0,0, 2,3, 4,0, 4,6, -1, -2 },                                /* M */
    { 0,6, 0,0, 4,6, 4,0, -1, -2 },                                     /* N */
    { 0,0, 4,0, 4,6, 0,6, 0,0, -1, -2 },                                /* O */
    { 0,6, 0,0, 3,0, 4,1, 4,3, 0,3, -1, -2 },                           /* P */
    { 0,0, 4,0, 4,6, 0,6, 0,0, -1, 2,4, 4,6, -1, -2 },                  /* Q */
    { 0,6, 0,0, 3,0, 4,1, 4,3, 0,3, -1, 2,3, 4,6, -1, -2 },             /* R */
    { 4,0, 0,0, 0,3, 4,3, 4,6, 0,6, -1, -2 },                           /* S */
    { 0,0, 4,0, -1, 2,0, 2,6, -1, -2 },                                 /* T */
    { 0,0, 0,6, 4,6, 4,0, -1, -2 },                                     /* U */
    { 0,0, 2,6, 4,0, -1, -2 },                                          /* V */
    { 0,0, 0,6, 2,3, 4,6, 4,0, -1, -2 },                                /* W */
    { 0,0, 4,6, -1, 4,0, 0,6, -1, -2 },                                 /* X */
    { 0,0, 2,3, 4,0, -1, 2,3, 2,6, -1, -2 },                            /* Y */
    { 0,0, 4,0, 0,6, 4,6, -1, -2 },                                     /* Z */
};

static const signed char *glyph(char c, float *adv)
{
    static const signed char lo_o[] = { 0,3, 3,3, 3,6, 0,6, 0,3, -1, -2 };
    static const signed char times[] = { 0,3, 3,6, -1, 3,3, 0,6, -1, -2 };
    static const signed char slash[] = { 3,0, 1,6, -1, -2 };
    static const signed char dash[]  = { 0,3, 4,3, -1, -2 };
    static const signed char dot[]   = { 1,6, 1,6, -1, -2 };
    static const signed char comma[] = { 1,5, 0,7, -1, -2 };
    static const signed char colon[] = { 1,2, 1,2, -1, 1,5, 1,5, -1, -2 };
    static const signed char bang[]  = { 1,0, 1,4, -1, 1,6, 1,6, -1, -2 };
    static const signed char plus[]  = { 0,3, 4,3, -1, 2,1, 2,5, -1, -2 };
    /* for song names on the Deck tape: "Rockin' the Mic (Remix)", "Grace & Glory" */
    static const signed char apos[]  = { 1,0, 1,2, -1, -2 };
    static const signed char lpar[]  = { 2,0, 1,1, 1,5, 2,6, -1, -2 };
    static const signed char rpar[]  = { 0,0, 1,1, 1,5, 0,6, -1, -2 };
    static const signed char amp[]   = { 4,6, 0,2, 1,0, 2,1, 0,4, 0,6, 2,6, 4,3, -1, -2 };
    static const signed char qmark[] = { 0,1, 1,0, 3,0, 4,1, 4,2, 2,3, 2,4, -1, 2,6, 2,6, -1, -2 };
    *adv = 6.0f;
    if (c == '1') *adv = 3.8f;     /* a narrow one keeps numbers from gapping */
    if (c >= '0' && c <= '9') return g_digits[c - '0'];
    if (c >= 'A' && c <= 'Z') return g_upper[c - 'A'];
    switch (c) {
    case 'o': *adv = 5.0f; return lo_o;
    case 'x': *adv = 5.0f; return times;
    case '/': *adv = 5.0f; return slash;
    case '-': return dash;
    case '.': *adv = 3.2f; return dot;
    case ',': *adv = 3.2f; return comma;
    case ':': *adv = 3.2f; return colon;
    case '!': *adv = 3.2f; return bang;
    case '+': return plus;     /* the pad's Start button, for the skip prompt */
    case '\'': *adv = 3.2f; return apos;
    case '(': *adv = 4.0f; return lpar;
    case ')': *adv = 4.0f; return rpar;
    case '&': return amp;
    case '?': return qmark;
    default:  *adv = 4.0f; return NULL;     /* space and anything unknown */
    }
}

#define LEAN 0.20f
/* The Refined style sets its lettering nearly upright and a little wider
 * apart, for its heavier strokes; Remade leans it and sets it tight. */
static float s_lean = LEAN, s_track = 0;

static float text_width(const char *s, float size)
{
    float u = size / 6.0f, w = 0, a;
    for (; *s; s++) {
        glyph(*s, &a);
        w += (a + s_track) * u;
    }
    return w > 0 ? w - (2.0f + s_track) * u : 0;     /* no gap after the last glyph */
}


static void text_pass(HkBuf *b, const char *s, float x, float y, float size, float t, uint32_t c)
{
    const float u = size / 6.0f;
    float a;
    for (; *s; s++) {
        const signed char *g = glyph(*s, &a);
        while (g && *g != -2) {
            float px = x + g[0] * u + (6 - g[1]) * u * s_lean, py = y + g[1] * u;
            joint(b, px, py, t, c);
            while (*g >= 0 && g[2] >= 0) {
                float qx = x + g[2] * u + (6 - g[3]) * u * s_lean, qy = y + g[3] * u;
                stroke(b, px, py, qx, qy, t, c);
                joint(b, qx, qy, t, c);
                px = qx; py = qy;
                g += 2;
            }
            g += 3;     /* the stroke's last point and its -1 */
        }
        x += (a + s_track) * u;
    }
}

/* Lettering at (x, y) top left, `size` tall: a drop shadow, a wide pass in
 * ink for the keyline, then the colour over it. Returns its width. */
static float text(HkBuf *b, const char *s, float x, float y, float size, uint32_t c)
{
    const float t = size * 0.23f, k = size * 0.09f;
    text_pass(b, s, x + k * 1.2f, y + k * 1.4f, size, t + 2 * k, C_SHADOW);
    text_pass(b, s, x, y, size, t + 2 * k, C_INK);
    text_pass(b, s, x, y, size, t, c);
    return text_width(s, size);
}

/* Flat lettering with no keyline, for text on a plate or a strip that
 * already gives the contrast. */
static float label(HkBuf *b, const char *s, float x, float y, float size, uint32_t c)
{
    text_pass(b, s, x, y, size, size * 0.21f, c);
    return text_width(s, size);
}

static void grouped(char *out, size_t n, uint32_t v, char sep)
{
    char raw[16];
    int len = snprintf(raw, sizeof raw, "%u", v), i, o = 0;
    for (i = 0; i < len && o + 2 < (int)n; i++) {
        if (i && (len - i) % 3 == 0 && sep)
            out[o++] = sep;
        out[o++] = raw[i];
    }
    out[o] = 0;
}

/* ---- icons --------------------------------------------------------------- */

/* A square tile with its top right and bottom left corners cut, the same
 * cut as the digits: the frame for every pictogram. */
static void tile(HkBuf *b, float x, float y, float s, float u, uint32_t ct, uint32_t cb)
{
    const float c = s * 0.22f, k = 2.0f * u, lean = s * 0.12f;
    float p[12], g[12], sh[12];
    int i;
    /* Six corners, clockwise from top left; drawn as a fan from the first. */
    p[0] = x + lean;          p[1] = y;
    p[2] = x + s + lean - c;  p[3] = y;
    p[4] = x + s + lean;      p[5] = y + c;
    p[6] = x + s;             p[7] = y + s;
    p[8] = x + c;             p[9] = y + s;
    p[10] = x;                p[11] = y + s - c;
    for (i = 0; i < 12; i += 2) {
        float cx = x + s / 2 + lean / 2, cy = y + s / 2;
        float dx = p[i] - cx, dy = p[i + 1] - cy, l = sqrtf(dx * dx + dy * dy);
        g[i] = p[i] + dx / l * k * 1.3f;
        g[i + 1] = p[i + 1] + dy / l * k * 1.3f;
        sh[i] = g[i] + k * 1.4f;
        sh[i + 1] = g[i + 1] + k * 1.4f;
    }
    for (i = 2; i < 10; i += 2) {
        tri(b, sh[0], sh[1], C_SHADOW, sh[i], sh[i + 1], C_SHADOW, sh[i + 2], sh[i + 3], C_SHADOW);
        tri(b, g[0], g[1], C_INK, g[i], g[i + 1], C_INK, g[i + 2], g[i + 3], C_INK);
    }
    for (i = 2; i < 10; i += 2) {
        uint32_t c0 = p[1] < y + s / 2 ? ct : cb;
        uint32_t c1 = p[i + 1] < y + s / 2 ? ct : cb, c2 = p[i + 3] < y + s / 2 ? ct : cb;
        tri(b, p[0], p[1], c0, p[i], p[i + 1], c1, p[i + 2], p[i + 3], c2);
    }
}

/* A spray can in ink on the tile: body, shoulder, cap and nozzle, with
 * three dots of spray. Plain shapes, nothing traced. */
static void can_glyph(HkBuf *b, float x, float y, float s, uint32_t paint)
{
    const float cx = x + s * 0.47f, bw = s * 0.38f, top = y + s * 0.36f, bot = y + s * 0.86f;
    float p[8];
    para(p, cx - bw / 2, top, bw, bot - top, s * 0.06f);
    quad(b, p, C_INK, C_INK);
    disc(b, cx - bw / 2 + bw / 2 + s * 0.04f, top, bw / 2, s * 0.08f, C_INK, C_INK);
    para(p, cx - s * 0.06f, top - s * 0.17f, s * 0.13f, s * 0.12f, s * 0.02f);
    quad(b, p, C_INK, C_INK);
    /* A band of the tile's own paint across the body: the label. */
    para(p, cx - bw / 2 + s * 0.035f, top + s * 0.20f, bw - s * 0.07f, s * 0.09f, s * 0.012f);
    quad(b, p, paint, paint);
    disc(b, cx + s * 0.17f, top - s * 0.18f, s * 0.035f, s * 0.035f, C_INK, C_INK);
    disc(b, cx + s * 0.27f, top - s * 0.23f, s * 0.03f, s * 0.03f, C_INK, C_INK);
    disc(b, cx + s * 0.26f, top - s * 0.11f, s * 0.025f, s * 0.025f, C_INK, C_INK);
}

/* "A tag to spray here": a downward arrow over a ring on the ground, the
 * idea of the game's own 3D tag marker drawn as a flat sign. */
static void tag_glyph(HkBuf *b, float x, float y, float s, uint32_t bg)
{
    const float cx = x + s * 0.53f, k = s * 0.06f;
    float p[8];
    /* The ring, keyline first, then white, then the tile's colour inside. */
    disc(b, cx - s * 0.03f, y + s * 0.74f, s * 0.32f + k, s * 0.12f + k, C_INK, C_INK);
    disc(b, cx - s * 0.03f, y + s * 0.74f, s * 0.32f, s * 0.12f, C_WHITE, C_WHITE);
    disc(b, cx - s * 0.03f, y + s * 0.74f, s * 0.19f, s * 0.05f, bg, bg);
    /* The arrow: a stem and a head, ink-grown then white. */
    para(p, cx - s * 0.08f - k, y + s * 0.12f - k, s * 0.16f + 2 * k, s * 0.26f + k, s * 0.04f);
    quad(b, p, C_INK, C_INK);
    tri(b, cx - s * 0.26f - k * 1.6f, y + s * 0.34f - k * 0.6f, C_INK,
        cx + s * 0.26f + k * 1.6f, y + s * 0.34f - k * 0.6f, C_INK,
        cx - s * 0.02f, y + s * 0.64f + k * 1.4f, C_INK);
    para(p, cx - s * 0.08f, y + s * 0.12f, s * 0.16f, s * 0.26f, s * 0.04f);
    quad(b, p, C_WHITE, C_WHITE);
    tri(b, cx - s * 0.26f, y + s * 0.34f, C_WHITE, cx + s * 0.26f, y + s * 0.34f, C_WHITE,
        cx - s * 0.02f, y + s * 0.64f, C_WHITE);
}

/* One arrow of the boost row (a boost costs 10 cans). */
static void chevron(HkBuf *b, float x, float y, float h, float u, uint32_t ct, uint32_t cb)
{
    const float wd = h * 0.55f, th = h * 0.34f, k = 1.8f * u;
    float p[8];
    p[0] = x - k; p[1] = y - k; p[2] = x + th + k; p[3] = y - k;
    p[4] = x + wd + th + k * 1.4f; p[5] = y + h / 2; p[6] = x + wd - k; p[7] = y + h / 2;
    quad(b, p, C_INK, C_INK);
    p[0] = x + wd - k; p[1] = y + h / 2; p[2] = x + wd + th + k * 1.4f; p[3] = y + h / 2;
    p[4] = x + th + k; p[5] = y + h + k; p[6] = x - k; p[7] = y + h + k;
    quad(b, p, C_INK, C_INK);
    p[0] = x; p[1] = y; p[2] = x + th; p[3] = y;
    p[4] = x + wd + th; p[5] = y + h / 2; p[6] = x + wd; p[7] = y + h / 2;
    quad(b, p, ct, cb);
    p[0] = x + wd; p[1] = y + h / 2; p[2] = x + wd + th; p[3] = y + h / 2;
    p[4] = x + th; p[5] = y + h; p[6] = x; p[7] = y + h;
    quad(b, p, cb, cb);
}

/* ---- the pieces ---------------------------------------------------------- */

/* Positions are in u, 1/480 of the frame's height: the original's own
 * scale, so a piece takes the same share of the screen at every
 * resolution. x is measured from the frame's left or right edge. */
#define EDGE 22.0f

/* A boost ready: the game's own item stat says so (0) when the port read
 * it, so a pickup held, which takes the boost's place on the button,
 * reads as not ready; without the stat, ten cans, the price of a boost. */
static int boost_ready(const HkState *s)
{
    const int cans = s->cans < 0 ? 0 : s->cans;
    return s->item_known ? s->item == 0 : cans >= 10;
}

/* Health: one slanted bar of segments, keylined, top right. A hit leaves
 * the lost part white for a moment (health_trail) before it drains. */
static void health_bar(HkBuf *b, const HkState *s, float w, float u)
{
    enum { SEGS = 20 };
    const float bw = 150 * u, bh = 11 * u, lean = 7 * u, k = 2.2f * u;
    const float x = w - EDGE * u - bw - lean, y = 16 * u, sw = bw / SEGS;
    float hp = s->health < 0 ? 0 : s->health > 1 ? 1 : s->health;
    float tr = s->health_trail > hp ? (s->health_trail > 1 ? 1 : s->health_trail) : hp;
    int lit = (int)ceilf(hp * SEGS - 0.001f), white = (int)ceilf(tr * SEGS - 0.001f), i;
    int low = hp < 0.25f;
    float p[8], g[8], sh[8];
    para(p, x, y, bw, bh, lean);
    para_grow(g, p, k, lean / bh);
    offset(sh, g, k * 1.4f, k * 1.4f);
    quad(b, sh, C_SHADOW, C_SHADOW);
    quad(b, g, C_INK, C_INK);
    for (i = 0; i < SEGS; i++) {
        float q[8];
        para(q, x + i * sw + 0.7f * u, y + 0.2f * u, sw - 1.4f * u, bh - 0.4f * u, lean);
        if (i < lit)
            quad(b, q, low ? C_RED_T : C_YEL_T, low ? C_RED_B : C_YEL_B);
        else if (i < white)
            quad(b, q, C_WHITE, C_WHITE);
        else
            quad(b, q, C_EMPTY, C_EMPTY);
    }
}

/* Paint: the can tile, the count over this character's cap and one arrow
 * per boost, right-aligned under the health bar. BOOST READY is a small
 * plate under the arrows, there only once a boost can be used; while a
 * boost runs the filled arrows and the same plate go pink and the plate
 * reads BOOSTING, even once the cans drop under ten. */
static void paint_row(HkBuf *b, const HkState *s, float w, float u)
{
    char num[16], cap[16];
    const float y = 37 * u, ah = 15 * u, apitch = 11 * u, ts = 19 * u;
    int cans = s->cans < 0 ? 0 : s->cans;
    int boosts = s->cans_cap > 0 ? (s->cans_cap + 9) / 10 : (cans + 9) / 10, i;
    float right = w - EDGE * u - 2 * u, x, nw, cw = 0;
    if (boosts > 4) boosts = 4;
    if (boosts < 1) boosts = 1;
    snprintf(num, sizeof num, "%d", cans);
    cap[0] = 0;
    if (s->cans_cap > 0)
        snprintf(cap, sizeof cap, "/%d", s->cans_cap);
    x = right - boosts * apitch - 4 * u;
    for (i = 0; i < boosts; i++) {
        int filled = cans >= (i + 1) * 10, filling = cans > i * 10;
        chevron(b, x + i * apitch, y + 2 * u, ah, u,
                filled ? (s->boosting ? C_PINK_T : C_YEL_T)
                       : filling ? C_OCHRE : C_DIM,
                filled ? (s->boosting ? C_PINK_B : C_YEL_B)
                       : filling ? C_OCHRE : C_DIM);
    }
    if (s->boosting || boost_ready(s)) {
        /* Same plate geometry either way: sized for BOOST READY, with
         * the shorter BOOSTING centred in it. */
        const char *msg = s->boosting ? "BOOSTING" : "BOOST READY";
        const float lh = 6.5f * u, rw = text_width("BOOST READY", lh);
        const float pw = rw + 9 * u;
        plate(b, right - pw - 1 * u, y + ah + 6 * u, pw, lh + 4 * u, 2.4f * u, 1.4f * u,
              s->boosting ? C_PINK_T : C_YEL_T,
              s->boosting ? C_PINK_B : C_YEL_B);
        label(b, msg, right - pw + 3.6f * u + (rw - text_width(msg, lh)) * 0.5f,
              y + ah + 8 * u, lh, C_INK);
    }
    x -= 7 * u;
    if (cap[0]) {
        cw = text_width(cap, 8.5f * u);
        x -= cw;
        text(b, cap, x, y + 8.5f * u, 8.5f * u, C_WHITE);
        x -= 3 * u;
    }
    nw = text_width(num, 17 * u);
    x -= nw;
    text(b, num, x, y, 17 * u, C_WHITE);
    x -= ts + 9 * u;
    tile(b, x, y - 1 * u, ts, u, cans ? C_YEL_T : C_RED_T, cans ? C_YEL_B : C_RED_B);
    can_glyph(b, x, y - 1 * u, ts, cans ? C_YEL_B : C_RED_B);
}

/* Speed: a staircase of slanted bars rising to the right, bottom right,
 * cyan as it fills and pink while a boost runs. */
static void speed_meter(HkBuf *b, const HkState *s, float w, float h, float u)
{
    enum { BARS = 12 };
    const float bw = 7.5f * u, gap = 2.6f * u, minh = 5 * u, maxh = 26 * u, lean = 5 * u;
    const float x0 = w - EDGE * u - BARS * (bw + gap) - lean, base = h - 18 * u;
    float sp = s->speed < 0 ? 0 : s->speed > 1 ? 1 : s->speed;
    int lit = (int)(sp * BARS + 0.5f), i;
    for (i = 0; i < BARS; i++) {
        float bh = minh + (maxh - minh) * i / (BARS - 1), p[8], g[8], sh[8];
        para(p, x0 + i * (bw + gap), base - bh, bw, bh, lean * bh / maxh);
        para_grow(g, p, 1.6f * u, lean / maxh);
        offset(sh, g, 1.6f * u, 1.6f * u);
        quad(b, sh, C_SHADOW, C_SHADOW);
        quad(b, g, C_INK, C_INK);
        if (i < lit)
            quad(b, p, s->boosting ? C_PINK_T : C_CYAN_T, s->boosting ? C_PINK_B : C_CYAN_B);
        else
            quad(b, p, C_EMPTY, C_EMPTY);
    }
}

/* The current trick's name, in the kit's lettering: the guest label's
 * own two motions re-keyed to this block -- it slides in from the left
 * on the name node's slide field and fades on its alpha -- never a
 * timer of ours. Returns the height it took. */
static float trick_name(HkBuf *b, const HkState *s, float x, float y, float u)
{
    const float ns = 10 * u;
    const int n0 = b->n;
    float sl = s->name_slide;
    if (sl < 0) sl = 0;
    if (sl > 1) sl = 1;
    text(b, s->name, x - (1.0f - sl) * text_width(s->name, ns), y, ns, C_WHITE);
    fade_since(b, n0, s->name_fade);
    return ns;
}

/* Score: the streak's own total, big keylined digits with a small
 * yellow PTS tag, on the trio window's lifetime only -- there is no
 * standing plate, and between streaks none of this block is drawn.
 * While the combo runs, a black strip under the total carries the
 * trick's base points, its multiplier and the accumulated points.
 * When the combo ends the strip goes: the headline alone is the
 * finished total, fading with the trio node's own fade (combo_fade).
 * Under the strip, the finished combo's trick count and the trick's
 * name in the kit's lettering. */
static void score_block(HkBuf *b, const HkState *s, float u)
{
    char line[48];
    const float x = EDGE * u, y = 14 * u, sz = 21 * u;
    if (s->show_score) {
        char num[24];
        const int hn0 = b->n;
        float tw;
        grouped(num, sizeof num, s->score, s->group);
        tw = text(b, num, x, y, sz, C_WHITE);
        {
            const float lh = 7 * u, pw = text_width("PTS", lh) + 6 * u;
            plate(b, x + tw + 6 * u, y + sz - lh - 5 * u, pw, lh + 4 * u, 2 * u, 1.4f * u,
                  C_YEL_T, C_YEL_B);
            label(b, "PTS", x + tw + 9 * u, y + sz - lh - 3 * u, lh, C_INK);
        }
        if (s->combo_finished)
            fade_since(b, hn0, s->combo_fade);
    }
    if (s->show_combo) {
        const float sy = y + sz + 9 * u, lh = 10 * u;
        /* The name and count keep their place under where the strip
         * sits, whether the strip is up or the combo has finished. */
        const float ny = sy + lh + 14 * u;
        if (!s->combo_finished) {
            char pts[24], acc[24];
            const int n0 = b->n;
            float pw, mw, aw;
            grouped(pts, sizeof pts, s->combo_base, s->group);
            snprintf(line, sizeof line, "x%u", s->combo_mult);
            grouped(acc, sizeof acc, s->combo_accum, s->group);
            pw = text_width(pts, lh);
            mw = text_width(line, lh);
            aw = text_width(acc, lh);
            strip(b, x - 4 * u, sy, pw + mw + aw + 36 * u, lh + 8 * u, u);
            label(b, pts, x + 5 * u, sy + 4 * u, lh, C_WHITE);
            label(b, line, x + 5 * u + pw + 7 * u, sy + 4 * u, lh, C_YEL_T);
            label(b, acc, x + 5 * u + pw + mw + 14 * u, sy + 4 * u, lh, C_WHITE);
            fade_since(b, n0, s->combo_fade);
        }
        if (s->show_name) {
            /* The trick's name under the strip, with the count below
             * it: the name the guest label would have shown for this
             * trick, in the kit's lettering, on the node's own timing. */
            trick_name(b, s, x + 2 * u, ny, u);
            if (s->show_tricks) {
                snprintf(line, sizeof line, "%u TRICKS", s->tricks);
                text(b, line, x + 2 * u, ny + 17 * u, 8 * u, C_WHITE);
            }
        } else if (s->show_tricks) {
            snprintf(line, sizeof line, "%u TRICKS", s->tricks);
            text(b, line, x + 2 * u, ny, 8 * u, C_WHITE);
        }
    } else if (s->show_name || s->show_tricks) {
        /* The name can outlive the strip: it keeps its place under
         * where the strip was, the count below it. */
        const float ny = y + sz + 23 * u;
        float ly = ny;
        if (s->show_name) {
            trick_name(b, s, x + 2 * u, ny, u);
            ly = ny + 17 * u;
        }
        if (s->show_tricks) {
            snprintf(line, sizeof line, "%u TRICKS", s->tricks);
            text(b, line, x + 2 * u, ly, 8 * u, C_WHITE);
        }
    }
}

/* Race: the position large in yellow with its ending small, then a LAP
 * strip with one cyan pip per lap reached. */
static void race_block(HkBuf *b, const HkState *s, float u)
{
    static const char *end[4] = { "TH", "ST", "ND", "RD" };
    char num[16], lap[24];
    const float x = EDGE * u, y = 12 * u, sz = 26 * u;
    int pos = s->race_pos < 1 ? 1 : s->race_pos, laps = s->laps < 1 ? 1 : s->laps, i;
    int e = (pos % 100 >= 11 && pos % 100 <= 13) || pos % 10 > 3 ? 0 : pos % 10;
    float tw, sy, lh = 9 * u, lw;
    snprintf(num, sizeof num, "%d", pos);
    tw = text(b, num, x, y, sz, C_YEL_T);
    text(b, end[e], x + tw + 7 * u, y + sz - 12 * u, 12 * u, C_WHITE);
    sy = y + sz + 8 * u;
    snprintf(lap, sizeof lap, "LAP %d/%d", s->lap, laps);
    lw = text_width(lap, lh);
    strip(b, x - 4 * u, sy, lw + 25 * u, lh + 8 * u, u);
    label(b, lap, x + 5 * u, sy + 4 * u, lh, C_WHITE);
    for (i = 0; i < laps && i < 9; i++) {
        float p[8];
        para(p, x + 2 * u + i * 16 * u, sy + lh + 13 * u, 13 * u, 4 * u, 2 * u);
        quad(b, p, i < s->lap ? C_CYAN_T : C_EMPTY, i < s->lap ? C_CYAN_B : C_EMPTY);
    }
}

/* Area and tags, bottom left: the area's name on a strip, and under it the
 * tag tile with done over total. All done turns the count cyan. tags_below:
 * the tags block sits under the strip (Remade's; Deck has its tags at the
 * top right). */
static void area_block(HkBuf *b, const HkState *s, float h, float u, int tags_below)
{
    const float lh = 9 * u, y = h - (tags_below ? 62 : 36) * u;
    float lw = text_width(s->area, lh);
    strip(b, EDGE * u - 6 * u, y, lw + 25 * u, lh + 8 * u, u);
    label(b, s->area, EDGE * u + 3 * u, y + 4 * u, lh, C_WHITE);
}

/* Wet paint running down a wall: a band of paint with drips of three
 * lengths, each ending in a bead. `g` grows every part, so the same call
 * draws the ink keyline under the white. */
static void drip_shape(HkBuf *b, float x, float y, float s, float g, uint32_t c)
{
    static const float d[3][3] = {        /* x, length, width, of the tile */
        { 0.33f, 0.36f, 0.13f }, { 0.55f, 0.17f, 0.12f }, { 0.76f, 0.27f, 0.12f },
    };
    float p[8];
    int i;
    para(p, x + 0.20f * s - g, y + 0.17f * s - g, 0.66f * s + 2 * g, 0.24f * s + 2 * g, 0.05f * s);
    quad(b, p, c, c);
    for (i = 0; i < 3; i++) {
        float cx = x + d[i][0] * s, w = d[i][2] * s, y1 = y + (0.40f + d[i][1]) * s;
        stroke(b, cx, y + 0.36f * s, cx, y1, w + 2 * g, c);
        disc(b, cx, y1, w * 0.62f + g, w * 0.72f + g, c, c);
    }
}

/* Tags in the area: the cyan tile with a paint drip, done over total in
 * the HUD's lettering, and a pip for every tag spot underneath, filled as
 * each is sprayed (the lap pips' shape, so progress reads one way
 * everywhere). Cyan when every spot is done. */
static void tags_block(HkBuf *b, const HkState *s, float h, float u)
{
    char done[12], tot[12];
    const float x = EDGE * u, y = h - 40 * u, ts = 20 * u, k = 0.06f * ts;
    int all = s->tags_total > 0 && s->tags_done >= s->tags_total, i, n;
    float dw, tx = x + ts + 10 * u, pw, pitch;
    tile(b, x, y, ts, u, C_CYAN_T, C_CYAN_B);
    drip_shape(b, x, y, ts, k, C_INK);
    drip_shape(b, x, y, ts, 0, C_WHITE);
    snprintf(done, sizeof done, "%d", s->tags_done);
    snprintf(tot, sizeof tot, "/%d", s->tags_total);
    dw = text(b, done, tx, y + 1 * u, 16 * u, all ? C_CYAN_T : C_WHITE);
    text(b, tot, tx + 3 * u + dw, y + 8.5f * u, 8.5f * u, all ? C_CYAN_T : C_WHITE);
    /* Pips: one a spot, squeezed to fit 120u when an area has many. */
    n = s->tags_total < 0 ? 0 : s->tags_total > 60 ? 60 : s->tags_total;
    pitch = n > 0 && n * 7.5f * u > 120 * u ? 120 * u / n : 7.5f * u;
    pw = pitch * 0.72f;
    for (i = 0; i < n; i++) {
        float q[8];
        para(q, tx + 1 * u + i * pitch, y + 21 * u, pw, 3.6f * u, 1.4f * u);
        quad(b, q, i < s->tags_done ? C_CYAN_T : C_EMPTY, i < s->tags_done ? C_CYAN_B : C_EMPTY);
    }
}

/* Digits in fixed cells, each centred in the width of a zero, so a
 * ticking number never shifts; ':' keeps its own narrow cell. */
static float mono(HkBuf *b, const char *s, float x, float y, float size, uint32_t c)
{
    const float cell = text_width("0", size) + size / 3.0f;
    float x0 = x;
    char one[2] = { 0, 0 };
    for (; *s; s++) {
        float gw, adv;
        one[0] = *s;
        gw = text_width(one, size);
        glyph(*s, &adv);
        if (*s >= '0' && *s <= '9') {
            label(b, one, x + (cell - size / 3.0f - gw) / 2, y, size, c);
            x += cell;
        } else {
            label(b, one, x, y, size, c);
            x += adv * size / 6.0f;
        }
    }
    return x - x0;
}

/* Race timer, top centre: a black strip with fixed-width digits in cyan,
 * hundredths small and raised. */
static void timer_block(HkBuf *b, const HkState *s, float w, float u)
{
    char big[16], small[8];
    float t = s->timer_s < 0 ? 0 : s->timer_s, bw, sw, x;
    const float y = 14 * u, lh = 14 * u, sh = 7 * u;
    unsigned cs = (unsigned)(t * 100.0f + 0.5f);
    snprintf(big, sizeof big, "%02u:%02u", cs / 6000u % 100u, (cs / 100u) % 60u);
    snprintf(small, sizeof small, ":%02u", cs % 100u);
    bw = 4 * (text_width("0", lh) + lh / 3.0f) + 3.2f * lh / 6.0f;
    sw = 2 * (text_width("0", sh) + sh / 3.0f) + 3.2f * sh / 6.0f;
    x = w / 2 - (bw + sw + 30 * u) / 2;
    strip(b, x, y, bw + sw + 26 * u, lh + 8 * u, u);
    mono(b, big, x + 10 * u, y + 4 * u, lh, C_CYAN_T);
    mono(b, small, x + 11 * u + bw, y + 4 * u, sh, C_CYAN_T);
}

/* A graffiti soul found: GET No. N on a yellow plate in the middle. */
static void soul_block(HkBuf *b, const HkState *s, float w, float h, float u)
{
    char t[24];
    const float sz = 20 * u;
    float tw;
    snprintf(t, sizeof t, "GET No.%d", s->soul_no);
    tw = text_width(t, sz);
    plate(b, w / 2 - tw / 2 - 18 * u, h * 0.30f - 9 * u, tw + 36 * u, sz + 18 * u, 7 * u, 2.6f * u,
          C_YEL_T, C_YEL_B);
    label(b, t, w / 2 - tw / 2 - 2 * u, h * 0.30f, sz, C_INK);
}

/* ---- the Refined style ----------------------------------------------------
 * The original's own layout and pieces (a long bar for health, the can and
 * its count, a wedge for speed, all at the right), redrawn clean: flat
 * colour with a lit top and a shaded bottom, a thin ink outline and a soft
 * shadow, lettering upright and heavier. Closer to the game than Remade,
 * for players who want its HUD as it was, only sharp. Every shape is drawn
 * here; none is taken from the game or from another project. */

#define C_TRACK    RGBA(88, 92, 98, 255)
#define C_GREY_T   RGBA(214, 218, 224, 255)
#define C_GREY_B   RGBA(132, 138, 148, 255)
#define C_BLUE     RGBA(96, 150, 255, 255)
#define C_SLOW     RGBA(92, 62, 214, 255)
#define C_FAST     RGBA(255, 62, 62, 255)

static uint32_t mix(uint32_t a, uint32_t c, float t)
{
    uint32_t out = 0;
    int i;
    for (i = 0; i < 32; i += 8) {
        float x = (float)(a >> i & 0xFF), y = (float)(c >> i & 0xFF);
        out |= (uint32_t)(x + (y - x) * t + 0.5f) << i;
    }
    return out;
}

static void rect(HkBuf *b, float x0, float y0, float x1, float y1, uint32_t ct, uint32_t cb)
{
    float p[8] = { x0, y0, x1, y0, x1, y1, x0, y1 };
    quad(b, p, ct, cb);
}

/* A rectangle with its shadow and keyline, then the paint in three bands:
 * a lit top, the body and a shaded bottom. That banding is the cel look. */
static void cel_rect(HkBuf *b, float x0, float y0, float x1, float y1, float k,
                     uint32_t top, uint32_t mid, uint32_t bot)
{
    float h = y1 - y0;
    rect(b, x0 - k + k * 1.4f, y0 - k + k * 1.4f, x1 + k + k * 1.4f, y1 + k + k * 1.4f, C_SHADOW, C_SHADOW);
    rect(b, x0 - k, y0 - k, x1 + k, y1 + k, C_INK, C_INK);
    rect(b, x0, y0, x1, y1, mid, mid);
    rect(b, x0, y0, x1, y0 + h * 0.36f, top, top);
    rect(b, x0, y1 - h * 0.24f, x1, y1, bot, bot);
}

/* A square with round corners: four corner discs and two crossing bars. */
static void round_sq(HkBuf *b, float x, float y, float s, float r, uint32_t ct, uint32_t cb)
{
    float mid = y + s / 2;
    rect(b, x + r, y, x + s - r, y + s, ct, cb);
    rect(b, x, y + r, x + s, mid, ct, ct);
    rect(b, x, mid, x + s, y + s - r, cb, cb);
    disc(b, x + r, y + r, r, r, ct, ct);
    disc(b, x + s - r, y + r, r, r, ct, ct);
    disc(b, x + r, y + s - r, r, r, cb, cb);
    disc(b, x + s - r, y + s - r, r, r, cb, cb);
}

static void round_tile(HkBuf *b, float x, float y, float s, float u, uint32_t ct, uint32_t cb)
{
    const float k = 1.8f * u, r = s * 0.16f;
    round_sq(b, x - k + k * 1.4f, y - k + k * 1.4f, s + 2 * k, r + k, C_SHADOW, C_SHADOW);
    round_sq(b, x - k, y - k, s + 2 * k, r + k, C_INK, C_INK);
    round_sq(b, x, y, s, r, ct, cb);
}

/* A thick ink line with round-ish joints, for the pictograms. */
static void line(HkBuf *b, float x0, float y0, float x1, float y1, float t, uint32_t c)
{
    stroke(b, x0, y0, x1, y1, t, c);
    joint(b, x0, y0, t, c);
    joint(b, x1, y1, t, c);
}

/* An upright spray can, h tall: grey cap and nozzle, a body in the paint's
 * colour with a lit left edge, a light band for the label. Red when empty
 * and yellow with paint, as the game shows it. */
static void refined_can(HkBuf *b, float x, float y, float h, float u, int full)
{
    const float w = h * 0.42f, k = 1.6f * u, top = y + h * 0.28f;
    const uint32_t pt = full ? C_YEL_T : C_RED_T, pb = full ? C_YEL_B : C_RED_B;
    /* Outline and shadow first, as one silhouette. */
    rect(b, x - k + k * 1.4f, top - k + k * 1.4f, x + w + k + k * 1.4f, y + h + k + k * 1.4f, C_SHADOW, C_SHADOW);
    rect(b, x - k, top - k, x + w + k, y + h + k, C_INK, C_INK);
    disc(b, x + w / 2, top, w / 2 + k, h * 0.07f + k, C_INK, C_INK);
    rect(b, x + w * 0.24f - k, y + h * 0.10f - k, x + w * 0.76f + k, top, C_INK, C_INK);
    rect(b, x + w * 0.40f - k, y - k, x + w * 0.60f + k, y + h * 0.12f, C_INK, C_INK);
    /* Cap and nozzle. */
    rect(b, x + w * 0.24f, y + h * 0.10f, x + w * 0.76f, top, C_GREY_T, C_GREY_B);
    rect(b, x + w * 0.40f, y, x + w * 0.60f, y + h * 0.10f, C_GREY_T, C_GREY_T);
    /* Shoulder and body, with the lit edge and the label band. */
    disc(b, x + w / 2, top, w / 2, h * 0.07f, pt, pt);
    rect(b, x, top, x + w, y + h, pt, pb);
    rect(b, x + w * 0.10f, top + h * 0.02f, x + w * 0.24f, y + h * 0.94f, mix(pt, C_WHITE, 0.55f), mix(pb, C_WHITE, 0.4f));
    rect(b, x, y + h * 0.56f, x + w, y + h * 0.68f, mix(pt, C_WHITE, 0.7f), mix(pt, C_WHITE, 0.7f));
}

/* A runner leaning into a sprint with speed lines behind: "boost ready". */
static void runner_glyph(HkBuf *b, float x, float y, float s)
{
    const float t = s * 0.10f;
    disc(b, x + s * 0.64f, y + s * 0.22f, s * 0.085f, s * 0.085f, C_INK, C_INK);
    line(b, x + s * 0.58f, y + s * 0.34f, x + s * 0.47f, y + s * 0.56f, t * 1.15f, C_INK);
    line(b, x + s * 0.57f, y + s * 0.38f, x + s * 0.70f, y + s * 0.47f, t, C_INK);
    line(b, x + s * 0.70f, y + s * 0.47f, x + s * 0.79f, y + s * 0.39f, t, C_INK);
    line(b, x + s * 0.55f, y + s * 0.39f, x + s * 0.41f, y + s * 0.41f, t, C_INK);
    line(b, x + s * 0.41f, y + s * 0.41f, x + s * 0.34f, y + s * 0.51f, t, C_INK);
    line(b, x + s * 0.47f, y + s * 0.56f, x + s * 0.62f, y + s * 0.68f, t, C_INK);
    line(b, x + s * 0.62f, y + s * 0.68f, x + s * 0.60f, y + s * 0.83f, t, C_INK);
    line(b, x + s * 0.47f, y + s * 0.56f, x + s * 0.35f, y + s * 0.71f, t, C_INK);
    line(b, x + s * 0.35f, y + s * 0.71f, x + s * 0.21f, y + s * 0.73f, t, C_INK);
    line(b, x + s * 0.12f, y + s * 0.36f, x + s * 0.28f, y + s * 0.36f, t * 0.6f, C_INK);
    line(b, x + s * 0.08f, y + s * 0.47f, x + s * 0.25f, y + s * 0.47f, t * 0.6f, C_INK);
    line(b, x + s * 0.12f, y + s * 0.58f, x + s * 0.26f, y + s * 0.58f, t * 0.6f, C_INK);
}

/* A can tipped over to spray, the sign for tags. */
static void spray_glyph(HkBuf *b, float x, float y, float s)
{
    /* The can's axis runs from bottom left to top right. */
    const float ax = 0.62f, ay = -0.78f, nx = -ay, ny = ax;
    float cx = x + s * 0.44f, cy = y + s * 0.58f, l = s * 0.30f, w = s * 0.15f, p[8];
    p[0] = cx - ax * l - nx * w; p[1] = cy - ay * l - ny * w;
    p[2] = cx + ax * l - nx * w; p[3] = cy + ay * l - ny * w;
    p[4] = cx + ax * l + nx * w; p[5] = cy + ay * l + ny * w;
    p[6] = cx - ax * l + nx * w; p[7] = cy - ay * l + ny * w;
    quad(b, p, C_INK, C_INK);
    line(b, cx + ax * l, cy + ay * l, cx + ax * l * 1.40f, cy + ay * l * 1.40f, s * 0.11f, C_INK);
    /* A light band around the body. */
    line(b, cx - nx * w * 0.8f + ax * l * 0.1f, cy - ny * w * 0.8f + ay * l * 0.1f,
         cx + nx * w * 0.8f + ax * l * 0.1f, cy + ny * w * 0.8f + ay * l * 0.1f, s * 0.07f, C_WHITE);
    disc(b, x + s * 0.84f, y + s * 0.20f, s * 0.035f, s * 0.035f, C_INK, C_INK);
    disc(b, x + s * 0.88f, y + s * 0.32f, s * 0.028f, s * 0.028f, C_INK, C_INK);
    disc(b, x + s * 0.76f, y + s * 0.12f, s * 0.028f, s * 0.028f, C_INK, C_INK);
}

static float hwidth(const char *s, float size)
{
    float w;
    s_track = 0.9f;
    w = text_width(s, size);
    s_track = 0;
    return w;
}

/* Upright heavy lettering: the same glyphs as Remade, set nearly straight
 * and drawn thicker, the way the original's numbers sit. */
static float heavy(HkBuf *b, const char *s, float x, float y, float size, uint32_t c)
{
    const float t = size * 0.27f, k = size * 0.085f;
    float w;
    s_lean = 0.06f;
    s_track = 0.9f;
    text_pass(b, s, x + k * 1.2f, y + k * 1.4f, size, t + 2 * k, C_SHADOW);
    text_pass(b, s, x, y, size, t + 2 * k, C_INK);
    text_pass(b, s, x, y, size, t, c);
    w = text_width(s, size);
    s_lean = LEAN;
    s_track = 0;
    return w;
}

/* Health: a long straight bar at the top right, gold, empty in grey. */
static void refined_health(HkBuf *b, const HkState *s, float w, float u)
{
    const float x1 = w - EDGE * u, x0 = x1 - 180 * u, y0 = 16 * u, y1 = y0 + 10 * u;
    float hp = s->health < 0 ? 0 : s->health > 1 ? 1 : s->health, xf = x0 + (x1 - x0) * hp;
    cel_rect(b, x0, y0, x1, y1, 1.8f * u, C_TRACK, C_TRACK, C_TRACK);
    if (hp > 0) {
        int low = hp < 0.25f;
        rect(b, x0, y0, xf, y1, low ? C_RED_B : C_YEL_B, low ? C_RED_B : C_YEL_B);
        rect(b, x0, y0, xf, y0 + 3.6f * u, low ? C_RED_T : C_YEL_T, low ? C_RED_T : C_YEL_T);
        rect(b, x0, y1 - 2.4f * u, xf, y1, low ? RGBA(160, 20, 28, 255) : C_OCHRE,
             low ? RGBA(160, 20, 28, 255) : C_OCHRE);
    }
}

/* Cans: the can and "x23" right-aligned under the bar, and from ten cans
 * the boost sign on a yellow tile to their left. */
static void refined_cans(HkBuf *b, const HkState *s, float w, float u)
{
    char num[16];
    const float y = 33 * u, ch = 34 * u, dh = 21 * u;
    int cans = s->cans < 0 ? 0 : s->cans;
    float x = w - EDGE * u;
    snprintf(num, sizeof num, "x%d", cans);
    x -= hwidth(num, dh) + 2 * u;
    heavy(b, num, x, y + ch - dh - 1 * u, dh, C_WHITE);
    x -= ch * 0.42f + 8 * u;
    refined_can(b, x, y, ch, u, cans > 0);
    if (boost_ready(s)) {
        const float ts = 28 * u;
        x -= ts + 10 * u;
        round_tile(b, x, y + 4 * u, ts, u, C_YEL_T, C_YEL_B);
        runner_glyph(b, x, y + 4 * u, ts);
    }
}

/* Tags in the area, done over total, under the cans; gold when all done. */
static void refined_tags(HkBuf *b, const HkState *s, float w, float u)
{
    char t[24];
    const float y = 78 * u, ts = 22 * u, dh = 15 * u;
    int all = s->tags_total > 0 && s->tags_done >= s->tags_total;
    float x = w - EDGE * u;
    snprintf(t, sizeof t, "%d/%d", s->tags_done, s->tags_total);
    x -= hwidth(t, dh) + 2 * u;
    heavy(b, t, x, y + (ts - dh) / 2, dh, all ? C_YEL_T : C_WHITE);
    x -= ts + 9 * u;
    round_tile(b, x, y, ts, u, C_WHITE, C_GREY_T);
    spray_glyph(b, x, y, ts);
}

/* The streak's total at the top left on the trio window's lifetime
 * (no standing plate), and while the combo runs its points in gold
 * times its multiplier sliding in under it, then the trick count. */
static void refined_score(HkBuf *b, const HkState *s, float u)
{
    char num[24], m[16];
    const float x = EDGE * u, y = 16 * u, sz = 20 * u;
    float tw;
    snprintf(num, sizeof num, "%u", s->score);
    tw = heavy(b, num, x, y, sz, C_WHITE);
    heavy(b, "PTS", x + tw + 6 * u, y + sz - 9 * u, 9 * u, C_WHITE);
    if (s->show_combo) {
        const float cy = y + sz + 12 * u;
        if (!s->combo_finished) {
            snprintf(num, sizeof num, "%u", s->combo_base);
            tw = heavy(b, num, x, cy, 17 * u, C_YEL_T);
            snprintf(m, sizeof m, "x%u", s->combo_mult);
            heavy(b, m, x + tw + 6 * u, cy + 4 * u, 13 * u, C_WHITE);
        }
        if (s->show_tricks) {
            snprintf(m, sizeof m, "%u TRICKS", s->tricks);
            heavy(b, m, x, cy + 26 * u, 10 * u, C_WHITE);
        }
    }
}

/* Race time, top centre, in the game's blue, with fixed-width digits. */
static void refined_timer(HkBuf *b, const HkState *s, float w, float u)
{
    char big[16], small[8];
    float t = s->timer_s < 0 ? 0 : s->timer_s;
    const float lh = 18 * u, sh = 10 * u, cell = hwidth("0", lh) + lh / 3.0f;
    unsigned cs = (unsigned)(t * 100.0f + 0.5f);
    float x, i;
    int k;
    snprintf(big, sizeof big, "%02u:%02u", cs / 6000u % 100u, (cs / 100u) % 60u);
    snprintf(small, sizeof small, "%02u", cs % 100u);
    x = w / 2 - (4 * cell + 3.2f * lh / 6.0f + 2 * (hwidth("0", sh) + sh / 3.0f)) / 2;
    for (k = 0, i = 0; big[k]; k++) {
        char one[2] = { big[k], 0 };
        float gw = hwidth(one, lh), adv;
        glyph(big[k], &adv);
        if (big[k] == ':') {
            heavy(b, one, x, 14 * u, lh, C_BLUE);
            x += adv * lh / 6.0f;
        } else {
            heavy(b, one, x + (cell - lh / 3.0f - gw) / 2, 14 * u, lh, C_BLUE);
            x += cell;
        }
    }
    (void)i;
    x += 2 * u;
    for (k = 0; small[k]; k++) {
        char one[2] = { small[k], 0 };
        float sc = hwidth("0", sh) + sh / 3.0f;
        heavy(b, one, x + (sc - sh / 3.0f - hwidth(one, sh)) / 2, 14 * u, sh, C_BLUE);
        x += sc;
    }
}

/* Speed: the wedge at the bottom right, a right triangle rising to the
 * right; the fill runs from violet at the slow end to red at the fast. */
static void refined_speed(HkBuf *b, const HkState *s, float w, float h, float u)
{
    const float x1 = w - EDGE * u, x0 = x1 - 150 * u, y1 = h - 22 * u, y0 = y1 - 20 * u, k = 1.8f * u;
    float sp = s->speed < 0 ? 0 : s->speed > 1 ? 1 : s->speed;
    float xf = x0 + (x1 - x0) * sp, yf = y1 - (y1 - y0) * sp;
    uint32_t cf = mix(C_SLOW, C_FAST, sp);
    tri(b, x0 + k * 2.4f, y1 + k * 2.4f, C_SHADOW, x1 + k * 2.4f, y0 + k * 1.4f, C_SHADOW,
        x1 + k * 2.4f, y1 + k * 2.4f, C_SHADOW);
    tri(b, x0 - k * 3.2f, y1 + k, C_INK, x1 + k, y0 - k * 2.0f, C_INK, x1 + k, y1 + k, C_INK);
    tri(b, x0, y1, C_TRACK, x1, y0, C_TRACK, x1, y1, C_TRACK);
    if (sp > 0)
        tri(b, x0, y1, C_SLOW, xf, yf, cf, xf, y1, cf);
}

/* A graffiti soul found: GET No. and the number in gold, in the middle. */
static void refined_soul(HkBuf *b, const HkState *s, float w, float h, float u)
{
    char t[16];
    const float wh = 16 * u, dh = 26 * u;
    float tw;
    snprintf(t, sizeof t, "%d", s->soul_no);
    tw = hwidth("GET No.", wh) + 8 * u + hwidth(t, dh);
    tw = heavy(b, "GET No.", w / 2 - tw / 2, h * 0.32f + dh - wh, wh, C_WHITE) + 8 * u + (w / 2 - tw / 2);
    heavy(b, t, tw, h * 0.32f, dh, C_YEL_T);
}

int hk_draw_refined(HkBuf *b, const HkState *s, float w, float h)
{
    const float u = h / 480.0f;
    int n0 = b->n;
    if (s->show_score && !s->show_race) refined_score(b, s, u);
    if (s->show_timer)  refined_timer(b, s, w, u);
    if (s->show_health) refined_health(b, s, w, u);
    if (s->show_cans)   refined_cans(b, s, w, u);
    if (s->show_tags)   refined_tags(b, s, w, u);
    if (s->show_speed)  refined_speed(b, s, w, h, u);
    if (s->show_soul)   refined_soul(b, s, w, h, u);
    return b->n - n0;
}

int hk_draw(HkBuf *b, const HkState *s, float w, float h)
{
    const float u = h / 480.0f;
    int n0 = b->n;
    if (s->show_race)        race_block(b, s, u);
    else if (s->show_score || s->show_name || s->show_tricks)  score_block(b, s, u);
    if (s->show_timer)  timer_block(b, s, w, u);
    if (s->show_health) health_bar(b, s, w, u);
    if (s->show_cans)   paint_row(b, s, w, u);
    if (s->show_area && s->area[0]) area_block(b, s, h, u, s->show_tags);
    if (s->show_tags)   tags_block(b, s, h, u);
    if (s->show_speed)  speed_meter(b, s, w, h, u);
    if (s->show_soul)   soul_block(b, s, w, h, u);
    return b->n - n0;
}

/* ---- the Deck style ------------------------------------------------------ */

/* Encore's own look, from its Side B cassette and its sprayed bands: the
 * deck is a dark plate with a yellow label and a tape window, and the
 * paint on it is sprayed (ragged edges, a little mist) rather than cut.
 * Every shape is drawn here; the ragged edges come from a fixed hash, so
 * the paint looks the same every frame instead of crawling. */
#define C_PLATE    RGBA(18, 18, 26, 238)
#define C_WINDOW   RGBA(10, 10, 15, 255)
#define C_RIM      RGBA(44, 45, 56, 255)
#define C_PRIMER   RGBA(46, 47, 58, 255)
#define C_LAMP     RGBA(30, 31, 40, 255)
#define C_SOFT     RGBA(200, 200, 208, 255)

static float hrand(int i, int seed)
{
    uint32_t x = (uint32_t)i * 2654435761u ^ (uint32_t)seed * 2246822519u;
    x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; x *= 3266489917u; x ^= x >> 16;
    return (x & 0xFFFFFF) / 16777215.0f;
}

static uint32_t with_alpha(uint32_t c, unsigned a) { return (c & 0x00FFFFFFu) | (uint32_t)a << 24; }

/* A rectangle with round corners, any width and height. */
static void round_rect(HkBuf *b, float x0, float y0, float x1, float y1, float r, uint32_t c)
{
    if (r * 2 > y1 - y0) r = (y1 - y0) / 2;
    if (r * 2 > x1 - x0) r = (x1 - x0) / 2;
    rect(b, x0 + r, y0, x1 - r, y1, c, c);
    rect(b, x0, y0 + r, x0 + r, y1 - r, c, c);
    rect(b, x1 - r, y0 + r, x1, y1 - r, c, c);
    disc(b, x0 + r, y0 + r, r, r, c, c);
    disc(b, x1 - r, y0 + r, r, r, c, c);
    disc(b, x0 + r, y1 - r, r, r, c, c);
    disc(b, x1 - r, y1 - r, r, r, c, c);
}

/* A mist dot: a hexagon, cheaper than a disc and as round at its size. */
static void dot(HkBuf *b, float x, float y, float r, uint32_t c)
{
    int i;
    for (i = 0; i < 6; i++) {
        float a0 = 1.0471976f * i, a1 = 1.0471976f * (i + 1);
        tri(b, x, y, c, x + r * cosf(a0), y + r * sinf(a0), c, x + r * cosf(a1), y + r * sinf(a1), c);
    }
}

/* Paint sprayed from x0 to xe over a band whose top runs from ta (at x0)
 * to tb (at x1) and whose bottom is bot: ragged top and bottom edges, a
 * jagged tip, and a little mist past both edges. The band's full length
 * x0..x1 sets its slope, so a wedge fills along its own shape. */
static void spray_fill(HkBuf *b, float x0, float x1, float ta, float tb, float bot, float xe,
                       float u, int seed, uint32_t ct, uint32_t cb, int mist)
{
    /* Every edge point and mist dot is pinned to its own place along the
     * band's full length x0..x1, never to where the paint ends, so as a bar
     * grows or shrinks the paint is uncovered or covered in place and
     * nothing slides. The end between two edge points is the straight line
     * between them. */
    const float step = 3.0f * u, amp = 0.7f * u;
    float px = x0, pt = 0, pb = 0;
    int i, n;
    if (xe <= x0 + 0.5f * u)
        return;
    n = (int)ceilf((xe - x0) / step);
    for (i = 0; i <= n; i++) {
        const int k = i == n ? i - 1 : i;
        const float g = i == n ? (xe - (x0 + k * step)) / step : 0;
        float x = i == n ? xe : x0 + i * step;
        float f = (x - x0) / (x1 - x0);
        float jt = (hrand(k, seed) - 0.5f) * (1 - g) + (hrand(k + 1, seed) - 0.5f) * g;
        float jb = (hrand(k, seed + 7) - 0.5f) * (1 - g) + (hrand(k + 1, seed + 7) - 0.5f) * g;
        float t = ta + (tb - ta) * f + jt * 2 * amp;
        float bt = bot + jb * 2 * amp;
        if (i) {
            float q[8] = { px, pt, x, t, x, bt, px, pb };
            quad(b, q, ct, cb);
        }
        px = x; pt = t; pb = bt;
    }
    /* the tip: a point that leans forward, the way a can's pass trails off;
     * its lean is the band's own, so it doesn't flicker as the end moves */
    tri(b, px, pt, ct, px + (1.5f + 2.0f * hrand(0, seed + 3)) * u, (pt + pb) / 2, mix(ct, cb, 0.5f), px, pb, cb);
    if (mist) {
        /* the dots for the full band, each at its own fixed place; only
         * those over the paint drawn so far show */
        int dots = (int)((x1 - x0) / u * 0.35f);
        for (i = 0; i < dots; i++) {
            float x = x0 + (x1 - x0) * hrand(i, seed + 11);
            float f = (x - x0) / (x1 - x0), top = ta + (tb - ta) * f;
            int above = hrand(i, seed + 13) < 0.5f;
            float d = (0.6f + 2.4f * hrand(i, seed + 17)) * u;
            if (x > xe)
                continue;
            dot(b, x, above ? top - d : bot + d, (0.35f + 0.45f * hrand(i, seed + 19)) * u,
                with_alpha(above ? ct : cb, 150));
        }
    }
}

/* A tape reel: a white flange with three slots, a dark well and a cyan hub
 * with three spokes, turned ang radians (clockwise on screen). */
static void reel(HkBuf *b, float cx, float cy, float r, float u, float ang, int blur)
{
    /* blur: spinning too fast to see, so the slots and spokes smear into
     * faint copies round the turn */
    const int copies = blur ? 5 : 1;
    int i, c;
    disc(b, cx, cy, r + 1.4f * u, r + 1.4f * u, C_INK, C_INK);
    disc(b, cx, cy, r, r, C_WHITE, C_WHITE);
    for (c = 0; c < copies; c++) {
        const int n0 = b->n;
        for (i = 0; i < 3; i++) {
            float a = -1.5707963f + 1.0471976f + 2.0943951f * i + ang - c * 0.22f;
            stroke(b, cx + r * 0.66f * cosf(a), cy + r * 0.66f * sinf(a),
                   cx + r * 0.90f * cosf(a), cy + r * 0.90f * sinf(a), 1.5f * u, C_INK);
        }
        if (blur) fade_since(b, n0, 0.45f - 0.07f * c);
    }
    disc(b, cx, cy, r * 0.62f, r * 0.62f, C_INK, C_INK);
    disc(b, cx, cy, r * 0.42f, r * 0.42f, blur ? C_PINK_T : C_CYAN_T, blur ? C_PINK_B : C_CYAN_B);
    for (c = 0; c < copies; c++) {
        const int n0 = b->n;
        for (i = 0; i < 3; i++) {
            float a = -1.5707963f + 2.0943951f * i + ang - c * 0.22f;
            stroke(b, cx, cy, cx + r * 0.42f * cosf(a), cy + r * 0.42f * sinf(a), 0.9f * u, C_INK);
        }
        if (blur) fade_since(b, n0, 0.5f - 0.08f * c);
    }
}

/* Rotate everything appended since n0 by ang (radians, clockwise on
 * screen) about (cx, cy): the one way the kit draws a tilted piece. */
static void rotate_since(HkBuf *b, int n0, float cx, float cy, float ang)
{
    const float c = cosf(ang), s = sinf(ang);
    int i;
    for (i = n0; i < b->n; i++) {
        float dx = b->v[i].x - cx, dy = b->v[i].y - cy;
        b->v[i].x = cx + dx * c - dy * s;
        b->v[i].y = cy + dx * s + dy * c;
    }
}

/* A round rectangle as one fan of triangles that never overlap, for a
 * see-through glow (round_rect's pieces overlap at the corners, which shows
 * once they are faded). */
static void glow_rect(HkBuf *b, float x0, float y0, float x1, float y1, float r, uint32_t c)
{
    const float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    const float ccx[4] = { x1 - r, x0 + r, x0 + r, x1 - r }, ccy[4] = { y1 - r, y1 - r, y0 + r, y0 + r };
    float px = 0, py = 0;
    int k, i, first = 1;
    if (r * 2 > y1 - y0) r = (y1 - y0) / 2;
    if (r * 2 > x1 - x0) r = (x1 - x0) / 2;
    for (k = 0; k < 4; k++)
        for (i = 0; i <= 6; i++) {
            float a = 1.5707963f * (k + i / 6.0f);
            float x = ccx[k] + r * cosf(a), y = ccy[k] + r * sinf(a);
            if (!first)
                tri(b, cx, cy, c, px, py, c, x, y, c);
            first = 0;
            px = x; py = y;
        }
    tri(b, cx, cy, c, px, py, c, ccx[0] + r, ccy[0], c);
}

/* Scale everything appended since n0 by k about (cx, cy). */
static void scale_since(HkBuf *b, int n0, float cx, float cy, float k)
{
    int i;
    for (i = n0; i < b->n; i++) {
        b->v[i].x = cx + (b->v[i].x - cx) * k;
        b->v[i].y = cy + (b->v[i].y - cy) * k;
    }
}

/* Move everything appended since n0 by (dx, dy). */
static void move_since(HkBuf *b, int n0, float dx, float dy)
{
    int i;
    for (i = n0; i < b->n; i++) {
        b->v[i].x += dx;
        b->v[i].y += dy;
    }
}

/* Fade everything appended since n0 to f of its own alpha. */
static void fade_since(HkBuf *b, int n0, float f)
{
    int i;
    if (f >= 1) return;
    if (f < 0) f = 0;
    for (i = n0; i < b->n; i++) {
        unsigned a = b->v[i].col >> 24;
        b->v[i].col = with_alpha(b->v[i].col, (unsigned)(a * f + 0.5f));
    }
}

/* Recolour everything appended since n0 along x0..x1 with col(f), f the
 * vertex's place 0..1 along it, darker toward the bottom (below ymid), the
 * way the kit's top and bottom colours shade a band. Alpha is kept. */
static void recolour_since(HkBuf *b, int n0, float x0, float x1, float ytop, float ybot,
                           uint32_t (*col)(float f, void *ctx), void *ctx)
{
    int i;
    for (i = n0; i < b->n; i++) {
        float f = (b->v[i].x - x0) / (x1 - x0), d = (b->v[i].y - ytop) / (ybot - ytop);
        uint32_t c;
        unsigned a = b->v[i].col >> 24;
        if (f < 0) f = 0;
        if (f > 1) f = 1;
        if (d < 0) d = 0;
        if (d > 1) d = 1;
        c = col(f, ctx);
        c = mix(c, mix(c, C_INK, 0.42f), d);
        b->v[i].col = with_alpha(c, a);
    }
}

/* Speed's colour: cyan, through green, to yellow at the top. */
static uint32_t ramp_col(float f, void *ctx)
{
    (void)ctx;
    if (f < 0.5f) return mix(RGBA(90, 220, 255, 255), RGBA(110, 240, 120, 255), f / 0.5f);
    return mix(RGBA(110, 240, 120, 255), RGBA(255, 228, 60, 255), (f - 0.5f) / 0.5f);
}

/* A boost's colour: pink, going white-hot over the last stretch to the
 * tip (ctx: the tip's place, and a flicker 0..1). */
static uint32_t hot_col(float f, void *ctx)
{
    const float *k = (const float *)ctx, tip = k[0], fl = k[1];
    float g = (f - (tip - 0.28f)) / 0.28f;
    if (g < 0) g = 0;
    if (g > 1) g = 1;
    g = g * g;
    return mix(RGBA(255, 80, 170, 255), mix(RGBA(255, 190, 120, 255), RGBA(255, 255, 236, 255), fl), g);
}

/* The motion's timings, in seconds. */
#define DK_HEAL_S     0.35f    /* a heal sprays on over this */
#define DK_HIT_S      0.30f    /* a hit's jolt dies away over this */
#define DK_POP_S      0.32f    /* BOOST! pops in and settles */
#define DK_FLASH_S    0.45f    /* a filled lamp's flash */
#define DK_PULSE_HZ   1.6f     /* low health pulses this many times a second */
#define DK_LONG_AGO   99.0f

static float ease_out(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return 1 - (1 - t) * (1 - t) * (1 - t); }

/* Overshoots past 1 and settles back: the pop. */
static float ease_back(float t)
{
    const float c = 2.2f;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    t -= 1;
    return 1 + (c + 1) * t * t * t + c * t * t;
}

void hk_deck_step(HkDeckAnim *a, const HkState *s, float dt)
{
    const float hp = s->health < 0 ? 0 : s->health > 1 ? 1 : s->health;
    const float sp = s->speed < 0 ? 0 : s->speed > 1 ? 1 : s->speed;
    const int cans = s->cans < 0 ? 0 : s->cans;
    const int ready = s->show_cans && boost_ready(s);
    int boosts = s->cans_cap > 0 ? (s->cans_cap + 9) / 10 : 3, lit, k;
    if (dt < 0) dt = 0;
    if (dt > 0.1f) dt = 0.1f;                 /* a pause or a hitch doesn't skip the motion */
    if (boosts > 4) boosts = 4;
    if (boosts < 1) boosts = 1;
    lit = s->show_cans ? cans / 10 : 0;
    if (lit > boosts) lit = boosts;
    if (!a->primed) {
        memset(a, 0, sizeof *a);
        a->primed = 1;
        a->last_health = a->shown_health = a->heal_from = hp;
        a->heal_age = a->hit_age = a->boost_age = DK_LONG_AGO;
        for (k = 0; k < 4; k++) a->lamp_age[k] = DK_LONG_AGO;
        a->was_ready = ready;
        a->lamps_lit = lit;
        a->soul_age = DK_LONG_AGO;
        a->was_soul = s->show_soul;
        a->soul_no = s->soul_no;
        a->tag_age = DK_LONG_AGO;
        a->tag_done = s->tags_done;
        return;
    }
    a->clock += dt;
    /* a soul pops in when it first shows, and again for a second soul
     * found while the first is still up */
    a->soul_age += dt;
    if (s->show_soul && (!a->was_soul || s->soul_no != a->soul_no))
        a->soul_age = 0;
    a->was_soul = s->show_soul;
    a->soul_no = s->soul_no;
    /* a tag done kicks the count; a new area's count (or none) does not */
    a->tag_age += dt;
    if (s->show_tags && s->tags_done == a->tag_done + 1)
        a->tag_age = 0;
    a->tag_done = s->tags_done;
    /* the reels idle slowly and run with speed, faster still on a boost */
    a->reel += dt * (0.8f + 7.0f * sp + (s->boosting ? 4.0f : 0.0f));
    if (a->reel > 62.831853f) a->reel -= 62.831853f;
    a->heal_age += dt; a->hit_age += dt; a->boost_age += dt;
    for (k = 0; k < 4; k++) a->lamp_age[k] += dt;
    if (s->show_health) {
        if (hp > a->last_health + 0.02f) {        /* a heal: spray from where the paint is drawn */
            a->heal_from = a->shown_health;
            a->heal_age = 0;
        } else if (hp < a->last_health - 0.02f) { /* a hit: jolt, and the paint drops at once */
            a->hit_size = a->last_health - hp;
            a->hit_age = 0;
            a->heal_age = DK_LONG_AGO;
        }
        a->last_health = hp;
        a->shown_health = a->heal_age < DK_HEAL_S
            ? a->heal_from + (hp - a->heal_from) * ease_out(a->heal_age / DK_HEAL_S) : hp;
    }
    if (ready && !a->was_ready)
        a->boost_age = 0;
    a->was_ready = ready;
    for (k = a->lamps_lit; k < lit; k++)
        a->lamp_age[k] = 0;
    a->lamps_lit = lit;
}

/* BOOST! tagged at (x, y) top left, size tall: a cyan shadow, an ink
 * keyline and yellow, tilted up a few degrees, with one drip. */
static void boost_tag(HkBuf *b, float x, float y, float size, float u)
{
    const char *t = "BOOST!";
    const float th = size * 0.25f, k = size * 0.10f, tw = text_width(t, size);
    const int n0 = b->n;
    const float dx = x + tw * 0.80f, dy0 = y + size + k, dy1 = dy0 + 5.5f * u;
    text_pass(b, t, x + 1.8f * u, y + 1.8f * u, size, th + 2 * k, C_CYAN_B);
    stroke(b, dx, dy0 - k, dx, dy1, 2.6f * u, C_INK);
    disc(b, dx, dy1, 1.7f * u, 1.9f * u, C_INK, C_INK);
    text_pass(b, t, x, y, size, th + 2 * k, C_INK);
    text_pass(b, t, x, y, size, th, C_YEL_T);
    stroke(b, dx, dy0 - k, dx, dy1, 1.1f * u, C_YEL_B);
    disc(b, dx, dy1, 0.9f * u, 1.1f * u, C_YEL_B, C_YEL_B);
    rotate_since(b, n0, x + tw / 2, y + size / 2, -0.105f);
}

/* The rider's name on the label, in the kit's lettering: full size while
 * it fits, smaller down to a floor, then cut short. Lower case is raised,
 * since the lettering is capitals. */
static void rider_name(HkBuf *b, const char *name, float x, float ymid, float maxw, float size, float u)
{
    char t[sizeof ((HkState *)0)->rider];
    const float floor_sz = 7.0f * u;
    size_t i, n = 0;
    for (i = 0; name[i] && n + 1 < sizeof t; i++)
        t[n++] = name[i] >= 'a' && name[i] <= 'z' ? (char)(name[i] - 32) : name[i];
    t[n] = 0;
    if (!n) {
        strcpy(t, "SIDE B");
        n = strlen(t);
    }
    while (size > floor_sz && text_width(t, size) > maxw)
        size -= 0.25f * u;
    while (n > 1 && text_width(t, size) > maxw)
        t[--n] = 0;
    label(b, t, x, ymid - size / 2, size, C_INK);
}

/* The track playing on the label, like a hand-written tape insert. A name
 * that fits is drawn as it is. A longer one runs past as a ticker: the kit
 * has no clip rectangle, so the ticker moves a whole letter at a time and
 * cuts the window to the label's width, rather than sliding pixels under a
 * mask. Each pass holds on the start of the name for TAPE_HOLD seconds so
 * it can be read before it moves, then the name and a gap wrap around once.
 * Returns the letter the window starts at, for the host test. */
#define TAPE_HOLD 1.5f
#define TAPE_RATE 6.0f   /* letters a second */
static const char k_tape_gap[] = "   *   ";
static size_t tape_window(const char *name, float maxw, float size, float clock, char *out, size_t cap)
{
    char up[sizeof ((HkState *)0)->tape], loop[2 * sizeof up + sizeof k_tape_gap];
    size_t i, n = 0, len, start = 0, k;
    for (i = 0; name[i] && n + 1 < sizeof up; i++) {
        const unsigned char c = (unsigned char)name[i];
        if (c == 0xC3 && (unsigned char)name[i + 1] >= 0x80) {
            /* Latin-1 letters from a song's name file (UTF-8): the kit
             * draws plain capitals only, so an accent folds to its letter */
            static const char k_fold[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPSAAAAAAACEEEEIIIIDNOOOOO/OUUUUYPY";
            up[n++] = k_fold[((unsigned char)name[++i] - 0x80) & 63];
        } else if (c >= 0x80) {
            continue;     /* any other non-ASCII byte: dropped */
        } else {
            up[n++] = c >= 'a' && c <= 'z' ? (char)(c - 32) : (char)c;
        }
    }
    up[n] = 0;
    if (text_width(up, size) <= maxw) {
        snprintf(out, cap, "%s", up);
        return 0;
    }
    snprintf(loop, sizeof loop, "%s%s%s", up, k_tape_gap, up);
    len = n + strlen(k_tape_gap);
    {
        const float period = TAPE_HOLD + (float)len / TAPE_RATE;
        const float t = clock - period * floorf(clock / period);
        if (t >= TAPE_HOLD) start = (size_t)((t - TAPE_HOLD) * TAPE_RATE);
        if (start >= len) start = 0;
    }
    out[0] = 0;
    for (k = 0; loop[start + k] && k + 1 < cap; k++) {
        out[k] = loop[start + k];
        out[k + 1] = 0;
        if (text_width(out, size) > maxw) {
            out[k] = 0;
            break;
        }
    }
    return start;
}

static void tape_name(HkBuf *b, const char *name, float x, float ymid, float maxw, float size, float clock)
{
    char win[sizeof ((HkState *)0)->tape];
    tape_window(name, maxw, size, clock, win, sizeof win);
    label(b, win, x, ymid - size / 2, size, C_INK);
}

/* The cassette deck, top right: health, cans, boosts and the rider. */
static void deck_cluster(HkBuf *b, const HkState *s, float w, float u)
{
    const float R = w - EDGE * u, T = 9 * u, PW = 220 * u, PH = 73 * u, L = R - PW;
    const int cans = s->cans < 0 ? 0 : s->cans, ready = s->show_cans && boost_ready(s);
    const HkDeckAnim *an = s->anim;
    const int blur = s->boosting && (s->deck_fx & HK_FX_GLOW);
    float x, i;
    if (blur) {
        /* boosting: a pink glow round the deck, breathing */
        const float p = 0.5f + 0.5f * sinf((an ? an->clock : 0) * 9.0f);
        int k;
        for (k = 0; k < 3; k++) {
            const float g = (3 + 4 * k + 2 * p) * u;
            const int n0 = b->n;
            glow_rect(b, L - g, T - g, R + g, T + PH + g, 9.6f * u + g, RGBA(255, 60, 170, 255));
            fade_since(b, n0, (0.30f - 0.08f * k) * (0.7f + 0.3f * p));
        }
    }
    /* the plate: shadow, keyline, body and four screws */
    round_rect(b, L - 1.6f * u + 3 * u, T - 1.6f * u + 3 * u, R + 1.6f * u + 3 * u, T + PH + 1.6f * u + 3 * u, 9.6f * u, C_SHADOW);
    round_rect(b, L - 1.6f * u, T - 1.6f * u, R + 1.6f * u, T + PH + 1.6f * u, 9.6f * u, C_INK);
    round_rect(b, L, T, R, T + PH, 8 * u, C_PLATE);
    disc(b, L + 6 * u, T + 6 * u, 1.4f * u, 1.4f * u, C_DIM, C_DIM);
    disc(b, R - 6 * u, T + 6 * u, 1.4f * u, 1.4f * u, C_DIM, C_DIM);
    disc(b, L + 6 * u, T + PH - 6 * u, 1.4f * u, 1.4f * u, C_DIM, C_DIM);
    disc(b, R - 6 * u, T + PH - 6 * u, 1.4f * u, 1.4f * u, C_DIM, C_DIM);
    /* the label: yellow, with the song or the rider across it. Its
     * black tab of three cyan slashes is gone (the owner's call, Dec
     * 22, 2026), so the name starts 5 units in, the same inset it keeps
     * from the label's right end, and scrolls through the width the tab
     * took. BOOST! keeps its place at the right end. */
    rect(b, L + 9 * u, T + 5 * u, R - 9 * u, T + 27 * u, C_YEL_T, C_YEL_B);
    {
        const float nx = L + 14 * u, nr = ready ? R - 66 * u : R - 14 * u;
        if (s->tape[0])
            tape_name(b, s->tape, nx, T + 16 * u, nr - nx, 10 * u, an ? an->clock : 0);
        else
            rider_name(b, s->rider, nx, T + 16 * u, nr - nx, 12 * u, u);
    }
    /* the tape window, its reels and the health sprayed along the tape */
    {
        const float wy0 = T + 31 * u, wy1 = T + 51 * u, cy = (wy0 + wy1) / 2, rr = 7.6f * u;
        const float hx0 = L + 33 * u, hx1 = R - 33 * u, hy0 = cy - 5.3f * u, hy1 = cy + 5.3f * u;
        round_rect(b, L + 9.6f * u, wy0 - 0.9f * u, R - 9.6f * u, wy1 + 0.9f * u, 10.9f * u, C_RIM);
        round_rect(b, L + 10.5f * u, wy0, R - 10.5f * u, wy1, 10 * u, C_WINDOW);
        reel(b, L + 20.5f * u, cy, rr, u, an ? an->reel : 0, blur);
        reel(b, R - 20.5f * u, cy, rr, u, an ? an->reel : 0, blur);
        spray_fill(b, hx0, hx1, hy0, hy0, hy1, hx1, u, 5, C_PRIMER, C_PRIMER, 0);
        if (s->show_health) {
            float real = s->health < 0 ? 0 : s->health > 1 ? 1 : s->health;
            float hp = an && an->shown_health < real ? an->shown_health : real;
            /* white only for health lost, never ahead of a heal spraying on */
            float tr = s->health_trail > real ? (s->health_trail > 1 ? 1 : s->health_trail) : hp;
            int low = real < 0.25f;
            uint32_t ct = low ? C_RED_T : C_YEL_T, cb = low ? C_RED_B : C_YEL_B;
            if (low && an) {
                /* low health: the paint pulses, brighter and back, with a
                 * red glow round the tape window */
                float p = 0.5f - 0.5f * cosf(an->clock * DK_PULSE_HZ * 6.2831853f);
                ct = mix(C_RED_T, RGBA(255, 214, 200, 255), p * 0.55f);
                cb = mix(C_RED_B, RGBA(255, 70, 60, 255), p * 0.6f);
                {
                    const int n0 = b->n;
                    glow_rect(b, L + 6.5f * u, wy0 - 4 * u, R - 6.5f * u, wy1 + 4 * u, 13 * u, RGBA(255, 40, 40, 255));
                    fade_since(b, n0, 0.10f + 0.22f * p);
                    /* the glow goes under the window: redraw the rim and
                     * window over it, then the reels and primer again */
                    round_rect(b, L + 9.6f * u, wy0 - 0.9f * u, R - 9.6f * u, wy1 + 0.9f * u, 10.9f * u, C_RIM);
                    round_rect(b, L + 10.5f * u, wy0, R - 10.5f * u, wy1, 10 * u, C_WINDOW);
                    reel(b, L + 20.5f * u, cy, rr, u, an->reel, blur);
                    reel(b, R - 20.5f * u, cy, rr, u, an->reel, blur);
                    spray_fill(b, hx0, hx1, hy0, hy0, hy1, hx1, u, 5, C_PRIMER, C_PRIMER, 0);
                }
            }
            if (tr > hp)
                spray_fill(b, hx0, hx1, hy0, hy0, hy1, hx0 + (hx1 - hx0) * tr, u, 8, C_WHITE, C_WHITE, 0);
            spray_fill(b, hx0, hx1, hy0, hy0, hy1, hx0 + (hx1 - hx0) * hp, u, 9, ct, cb, 1);
            if (an && an->heal_age < DK_HEAL_S + 0.25f) {
                /* a heal: a burst of mist off the can's tip, thinning out */
                const float tip = hx0 + (hx1 - hx0) * hp, f = an->heal_age / (DK_HEAL_S + 0.25f);
                const int n0 = b->n;
                int k;
                for (k = 0; k < 22; k++) {
                    float ang = 6.2831853f * hrand(k, 41), d = (1.5f + 8.5f * hrand(k, 43)) * u * (0.35f + f);
                    dot(b, tip + 2.5f * u + cosf(ang) * d * 1.4f, cy + sinf(ang) * d * 0.75f,
                        (0.6f + 0.9f * hrand(k, 47)) * u, with_alpha(k & 1 ? C_WHITE : ct, 230));
                }
                fade_since(b, n0, 1 - f);
            }
        }
    }
    if (!s->show_cans)
        return;
    /* the tape counter: three cells of the count, then the cap */
    {
        char num[8];
        const float cy0 = T + 55 * u, cw = 12 * u, chh = 14 * u, sz = 9 * u;
        int k;
        snprintf(num, sizeof num, "%03d", cans > 999 ? 999 : cans);
        for (k = 0; k < 3; k++) {
            char d[2] = { num[k], 0 };
            float cx = L + 12 * u + k * (cw + 2 * u);
            round_rect(b, cx - 0.8f * u, cy0 - 0.8f * u, cx + cw + 0.8f * u, cy0 + chh + 0.8f * u, 2.6f * u, C_EMPTY);
            round_rect(b, cx, cy0, cx + cw, cy0 + chh, 2 * u, C_WINDOW);
            label(b, d, cx + cw / 2 - text_width(d, sz) / 2 - 0.6f * u, cy0 + (chh - sz) / 2, sz, cans ? C_WHITE : C_RED_T);
        }
        if (s->cans_cap > 0) {
            char cap[16];
            snprintf(cap, sizeof cap, "/%d", s->cans_cap);
            label(b, cap, L + 12 * u + 3 * (cw + 2 * u) + 1.5f * u, cy0 + 5 * u, 7 * u, C_SOFT);
        }
    }
    /* the boost lamps, right-aligned: lit yellow with a glow, ochre as
     * they fill, dark when empty */
    {
        int boosts = s->cans_cap > 0 ? (s->cans_cap + 9) / 10 : 3, k;
        const float lw = 21 * u, lh = 11 * u, pitch = 25 * u, ly = T + 56.5f * u;
        if (boosts > 4) boosts = 4;
        if (boosts < 1) boosts = 1;
        x = R - 12 * u - boosts * pitch + (pitch - lw);
        for (k = 0; k < boosts; k++) {
            float lx = x + k * pitch;
            float fill = (cans - k * 10) / 10.0f;
            if (fill >= 1) {
                round_rect(b, lx - 3.5f * u, ly - 3.5f * u, lx + lw + 3.5f * u, ly + lh + 3.5f * u, 6 * u, RGBA(255, 220, 60, 34));
                round_rect(b, lx - 2 * u, ly - 2 * u, lx + lw + 2 * u, ly + lh + 2 * u, 4.6f * u, RGBA(255, 220, 60, 70));
            }
            round_rect(b, lx - 1.1f * u, ly - 1.1f * u, lx + lw + 1.1f * u, ly + lh + 1.1f * u, 3.6f * u, C_INK);
            round_rect(b, lx, ly, lx + lw, ly + lh, 2.6f * u, C_LAMP);
            if (fill >= 1)
                rect(b, lx + 1.3f * u, ly + 1.3f * u, lx + lw - 1.3f * u, ly + lh - 1.3f * u, C_YEL_T, C_YEL_B);
            if (fill >= 1 && an && k < 4 && an->lamp_age[k] < DK_FLASH_S) {
                /* just filled: a white flash on the lamp and a ring of light
                 * that spreads and fades */
                const float f = an->lamp_age[k] / DK_FLASH_S, g = (2 + 7 * ease_out(f)) * u;
                int n0 = b->n;
                glow_rect(b, lx - g, ly - g, lx + lw + g, ly + lh + g, 4 * u + g, RGBA(255, 236, 130, 255));
                fade_since(b, n0, 0.45f * (1 - f));
                n0 = b->n;
                rect(b, lx + 1.3f * u, ly + 1.3f * u, lx + lw - 1.3f * u, ly + lh - 1.3f * u, C_WHITE, C_WHITE);
                fade_since(b, n0, 1 - ease_out(f));
            } else if (fill > 0 && fill < 1)
                rect(b, lx + 1.3f * u, ly + 1.3f * u, lx + 1.3f * u + (lw - 2.6f * u) * fill, ly + lh - 1.3f * u, C_OCHRE, C_OCHRE);
        }
    }
    (void)i;
    if (ready) {
        const int n0 = b->n;
        boost_tag(b, R - 62 * u, T + 9 * u, 13 * u, u);
        if (an && an->boost_age < DK_POP_S) {
            /* BOOST! pops: in from small, past full size, then settles */
            const float f = an->boost_age / DK_POP_S;
            scale_since(b, n0, R - 62 * u + text_width("BOOST!", 13 * u) / 2, T + 15.5f * u, 0.3f + 0.7f * ease_back(f));
            fade_since(b, n0, f < 0.25f ? f / 0.25f : 1);
        }
    }
}

/* Speed, bottom right: a band of sprayed paint that widens to the right,
 * over a dark primer coat that shows its full length; cyan, pink with
 * speed lines while a boost runs. */
static void deck_speed(HkBuf *b, const HkState *s, float w, float h, float u)
{
    const float x1 = w - EDGE * u, x0 = x1 - 143 * u, bot = h - 19 * u, full = 16 * u, k = 2 * u;
    const float ta = bot - full * 0.25f, tb = bot - full;
    float sp = s->speed < 0 ? 0 : s->speed > 1 ? 1 : s->speed, xe = x0 + (x1 - x0) * sp;
    float p[8] = { x0 - k, ta - k, x1 + k, tb - k, x1 + k, bot + k, x0 - k, bot + k }, sh[8];
    offset(sh, p, 1.6f * u, 1.6f * u);
    quad(b, sh, C_SHADOW, C_SHADOW);
    quad(b, p, RGBA(14, 14, 20, 235), RGBA(14, 14, 20, 235));
    spray_fill(b, x0 + 0.6f * u, x1 - 0.6f * u, ta + 0.6f * u, tb + 0.6f * u, bot - 0.6f * u, x1 - 0.6f * u, u, 21, C_PRIMER, C_PRIMER, 0);
    {
        const int n0 = b->n;
        const HkDeckAnim *an = s->anim;
        const float clock = an ? an->clock : 0;
        spray_fill(b, x0, x1, ta, tb, bot, xe, u, 3, s->boosting ? C_PINK_T : C_CYAN_T, s->boosting ? C_PINK_B : C_CYAN_B, 1);
        if (s->boosting && (s->deck_fx & HK_FX_HOTTIP)) {
            float k[2];
            k[0] = sp;
            k[1] = 0.5f + 0.5f * sinf(clock * 37.0f) * sinf(clock * 23.0f + 0.7f);
            recolour_since(b, n0, x0, x1, tb, bot, hot_col, k);
            /* sparks off the tip, flickering */
            {
                int i;
                for (i = 0; i < 6; i++) {
                    float r = hrand(i + (int)(clock * 24) * 7, 61);
                    float sx = xe + (1 + 6 * r) * u, sy = bot - full * sp * (0.15f + 0.7f * hrand(i + (int)(clock * 24) * 7, 67));
                    dot(b, sx, sy, (0.5f + 0.8f * r) * u, RGBA(255, 250, 220, 230));
                }
            }
        } else if (!s->boosting && (s->deck_fx & HK_FX_RAMP)) {
            recolour_since(b, n0, x0, x1, tb, bot, ramp_col, 0);
        }
        if (s->boosting && (s->deck_fx & HK_FX_STREAKS)) {
            /* flecks of paint spattered off the tip: each flies up and
             * back in a short arc, falls a little and fades, then a new
             * one leaves the tip */
            int i;
            for (i = 0; i < 12; i++) {
                const float life = 0.45f + 0.35f * hrand(i, 71);
                float ph = clock / life + hrand(i, 73), f = ph - floorf(ph);
                const int gen = (int)floorf(ph);                 /* a new path each time round */
                const float ang = 1.75f + 1.0f * hrand(i + gen * 13, 79);  /* up and back */
                const float spd = (28 + 36 * hrand(i + gen * 13, 83)) * u;
                const float r = (1.1f + 2.0f * hrand(i + gen * 13, 89)) * u * (1 - 0.4f * f);
                const float fx = xe + 1.5f * u + cosf(ang) * spd * f - 30 * u * f;
                const float fy = bot - full * sp * 0.8f - sinf(ang) * spd * f + 20 * u * f * f;
                const uint32_t fc = hrand(i, 97) < 0.35f ? RGBA(255, 228, 244, 255) : C_PINK_T;
                const int m0 = b->n;
                if (fx < x0) continue;
                dot(b, fx + 0.5f * u, fy + 0.5f * u, r + 0.6f * u, C_INK);   /* a dark edge so it reads off the band */
                dot(b, fx, fy, r, fc);
                if (r > 1.4f * u)                                  /* a bigger fleck sheds a speck */
                    dot(b, fx + 1.6f * r, fy + 0.6f * r, 0.35f * r, fc);
                fade_since(b, m0, f < 0.15f ? 1 : 1 - (f - 0.15f) / 0.85f);
            }
        }
    }
}

/* ---- The graffiti marker -------------------------------------------------
 * The tags tile's symbol is the game's own graffiti marker, read from
 * the player's copy at run time (see dk_hudkit.h): nothing of its shape
 * is in this file. What is ours is the paint under it: three short runs
 * off the ring's lower edge, and the plain ring drawn when the read or
 * the checks fail, so the tile is never empty. */

#define HK_MARKER_MAX_TRIS 400

static float s_marker[HK_MARKER_MAX_TRIS][3][2];  /* projected, ring radius 1 */
static int s_marker_n, s_marker_ok, s_marker_logged;

static int marker_fail(const char *why)
{
    if (!s_marker_logged) {
        fprintf(stderr, "[hudkit] graffiti marker: %s; the plain ring is drawn instead\n", why);
        s_marker_logged = 1;
    }
    s_marker_n = 0;
    s_marker_ok = 0;
    return 0;
}

void hk_marker_reset(void)
{
    s_marker_n = 0;
    s_marker_ok = 0;
    s_marker_logged = 0;
}

int hk_marker_ok(void) { return s_marker_ok; }

/* One vertex of a mesh, by index: the position heads its vertex. */
static int marker_vertex(const HkMarkerMesh *m, uint32_t i, float out[3])
{
    const float *p;
    if (i >= m->vcount || m->stride < 3 || !m->verts)
        return 0;
    p = m->verts + (size_t)i * (size_t)m->stride;
    out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

int hk_marker_load(const HkMarkerMesh *meshes, int nmesh)
{
    static float raw[HK_MARKER_MAX_TRIS][3][3];
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    float ext[3], cen[3];
    int n = 0, mi, thin, horiz, vert, i, k, a;
    float hsign, rad, w, h;

    s_marker_ok = 0;
    s_marker_n = 0;
    if (!meshes || nmesh <= 0)
        return marker_fail("no marker model was read");
    for (mi = 0; mi < nmesh; mi++) {
        const HkMarkerMesh *m = &meshes[mi];
        uint32_t cnt = m->indices ? m->icount : m->vcount, t, ntri;
        if (m->type == 0)
            ntri = cnt / 3;
        else if (m->type == 1)
            ntri = cnt >= 3 ? cnt - 2 : 0;
        else
            return marker_fail("the marker model has a primitive type the counter cannot walk");
        for (t = 0; t < ntri; t++) {
            uint32_t ix[3];
            float p[3][3];
            if (m->type == 0) {
                for (k = 0; k < 3; k++)
                    ix[k] = m->indices ? m->indices[t * 3 + k] : t * 3 + k;
            } else {
                /* a strip: alternate the winding so every triangle
                 * keeps the strip's own facing */
                ix[0] = t; ix[1] = t + 1 + (t & 1); ix[2] = t + 2 - (t & 1);
                if (m->indices) {
                    uint32_t s0 = m->indices[ix[0]], s1 = m->indices[ix[1]], s2 = m->indices[ix[2]];
                    ix[0] = s0; ix[1] = s1; ix[2] = s2;
                }
            }
            for (k = 0; k < 3; k++)
                if (!marker_vertex(m, ix[k], p[k]))
                    return marker_fail("the marker model holds a vertex that is not a finite position");
            /* a degenerate triangle carries no outline: skip it */
            {
                float ux = p[1][0] - p[0][0], uy = p[1][1] - p[0][1], uz = p[1][2] - p[0][2];
                float vx = p[2][0] - p[0][0], vy = p[2][1] - p[0][1], vz = p[2][2] - p[0][2];
                float cx = uy * vz - uz * vy, cy = uz * vx - ux * vz, cz = ux * vy - uy * vx;
                if (cx * cx + cy * cy + cz * cz < 1e-20f)
                    continue;
            }
            if (n >= HK_MARKER_MAX_TRIS)
                return marker_fail("the marker model has too many triangles");
            for (k = 0; k < 3; k++) {
                for (a = 0; a < 3; a++) {
                    raw[n][k][a] = p[k][a];
                    if (p[k][a] < lo[a]) lo[a] = p[k][a];
                    if (p[k][a] > hi[a]) hi[a] = p[k][a];
                }
            }
            n++;
        }
    }
    if (n <= 20)
        return marker_fail("the marker model has too few triangles to be the marker");
    for (a = 0; a < 3; a++) {
        ext[a] = hi[a] - lo[a];
        cen[a] = (hi[a] + lo[a]) * 0.5f;
    }
    /* The thin axis is the one the model's own bounds make smallest:
     * the marker is a flat ring, so that axis is its depth, whichever
     * axis it is. It is found here, never assumed. */
    thin = 0;
    if (ext[1] < ext[thin]) thin = 1;
    if (ext[2] < ext[thin]) thin = 2;
    /* The screen's up is the model's own up (its second axis) unless
     * that is the thin one; the other kept axis runs across. The
     * across sign is picked so across x up points along the thin axis:
     * the symbol is then seen from the front, the side the thin axis
     * points out of, and is not mirrored. (The look on a phone next to
     * a real marker over a spot is the check of this choice; it is
     * still owed.) */
    vert = thin != 1 ? 1 : 2;
    horiz = 3 - thin - vert;
    {
        /* unit axes: cross(horiz, vert) dotted with thin */
        float cr[3];
        cr[0] = (horiz == 1 && vert == 2) - (horiz == 2 && vert == 1);
        cr[1] = (horiz == 2 && vert == 0) - (horiz == 0 && vert == 2);
        cr[2] = (horiz == 0 && vert == 1) - (horiz == 1 && vert == 0);
        hsign = cr[thin] < 0 ? -1.0f : 1.0f;
    }
    w = ext[horiz];
    h = ext[vert];
    if (w <= 0 || h <= 0)
        return marker_fail("the marker model has no outline");
    if (fabsf(w - h) > 0.05f * (w > h ? w : h))
        return marker_fail("the marker model's outline is not round");
    rad = (w > h ? w : h) * 0.5f;   /* the ring's outer radius becomes 1 */
    for (i = 0; i < n; i++)
        for (k = 0; k < 3; k++) {
            s_marker[i][k][0] = hsign * (raw[i][k][horiz] - cen[horiz]) / rad;
            s_marker[i][k][1] = (raw[i][k][vert] - cen[vert]) / rad;
        }
    s_marker_n = n;
    s_marker_ok = 1;
    return 1;
}

/* The guest walk. An item of the game's Misc file is an array of
 * 0x80-byte records whose first word is the record's mesh (matched
 * decompilation, func_00048190 and func_00069A70); a mesh holds its
 * vertices at +0x00 and their count at +0x04, its 16-bit indices at
 * +0x10 and their count at +0x14, and its primitive type at +0x18
 * (func_00069A70, func_00042D80). A source vertex is 0x18 bytes:
 * position first, then the normal. Every value is read through the
 * caller's bounds-checked callback and checked before use. */
#define HK_MARKER_MAX_BONES 64
#define HK_MARKER_MAX_VERTS 4096
#define HK_MARKER_MAX_INDEX 12288

int hk_marker_load_guest(HkMarkerRead read, void *ctx, uint32_t model)
{
    static HkMarkerMesh meshes[HK_MARKER_MAX_BONES];
    static float gv[HK_MARKER_MAX_VERTS * 3];
    static uint16_t gi[HK_MARKER_MAX_INDEX];
    int nm = 0, i;
    uint32_t voff = 0, ioff = 0;

    if (!read || !model)
        return marker_fail("no marker model was read");
    for (i = 0; i < HK_MARKER_MAX_BONES; i++) {
        uint32_t hdr[7], mesh, verts, vcount, idx, icount, type, j;
        if (read(ctx, model + (uint32_t)i * 0x80u, &mesh, 4))
            return marker_fail("the marker model could not be read");
        if (!mesh)
            break;
        if (read(ctx, mesh, hdr, sizeof hdr))
            return marker_fail("the marker model could not be read");
        verts = hdr[0]; vcount = hdr[1]; idx = hdr[4]; icount = hdr[5]; type = hdr[6];
        if (!verts || vcount == 0 || vcount > HK_MARKER_MAX_VERTS - voff
            || (type != 0 && type != 1) || icount > HK_MARKER_MAX_INDEX - ioff
            || (idx && icount == 0))
            return marker_fail("the marker model's mesh does not read as a marker mesh");
        for (j = 0; j < vcount; j++)
            if (read(ctx, verts + j * 0x18u, &gv[(voff + j) * 3], 12))
                return marker_fail("the marker model could not be read");
        if (idx && read(ctx, idx, &gi[ioff], icount * 2u))
            return marker_fail("the marker model could not be read");
        meshes[nm].verts = &gv[voff * 3];
        meshes[nm].stride = 3;
        meshes[nm].vcount = vcount;
        meshes[nm].indices = idx ? &gi[ioff] : NULL;
        meshes[nm].icount = idx ? icount : vcount;
        meshes[nm].type = (int)type;
        nm++;
        voff += vcount;
        if (idx)
            ioff += icount;
    }
    if (!nm)
        return marker_fail("the marker model holds no meshes");
    return hk_marker_load(meshes, nm);
}

/* Yellow by height: C_YEL_T at the ring's top, C_YEL_B at 1.35 r below
 * its centre. */
static uint32_t marker_col(float y, float cy, float r)
{
    float t = (y - (cy - r)) / (2.35f * r);
    int rr, gg, bb;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    rr = 255 + (int)((246 - 255) * t);
    gg = 230 + (int)((172 - 230) * t);
    bb = 70 + (int)((0 - 70) * t);
    return RGBA(rr, gg, bb, 255);
}

/* The cached triangles at radius r about (cx, cy); ink draws the whole
 * symbol in C_INK at r + grow, the keyline. */
static void marker_tris(HkBuf *b, float cx, float cy, float r, int ink)
{
    int i, k;
    for (i = 0; i < s_marker_n; i++) {
        float x[3], y[3];
        uint32_t c[3];
        for (k = 0; k < 3; k++) {
            x[k] = cx + s_marker[i][k][0] * r;
            y[k] = cy - s_marker[i][k][1] * r;
            c[k] = ink ? C_INK : marker_col(y[k], cy, r);
        }
        tri(b, x[0], y[0], c[0], x[1], y[1], c[1], x[2], y[2], c[2]);
    }
}

/* The fallback's ring: outer radius r, inner 0.86 r, nothing inside. */
static void marker_ring(HkBuf *b, float cx, float cy, float ro, float ri, int ink)
{
    enum { N = 28 };
    int i;
    for (i = 0; i < N; i++) {
        float a0 = 6.2831853f * i / N, a1 = 6.2831853f * (i + 1) / N;
        float ox0 = cx + ro * cosf(a0), oy0 = cy + ro * sinf(a0);
        float ox1 = cx + ro * cosf(a1), oy1 = cy + ro * sinf(a1);
        float ix0 = cx + ri * cosf(a0), iy0 = cy + ri * sinf(a0);
        float ix1 = cx + ri * cosf(a1), iy1 = cy + ri * sinf(a1);
        uint32_t co0 = ink ? C_INK : marker_col(oy0, cy, ro), co1 = ink ? C_INK : marker_col(oy1, cy, ro);
        uint32_t ci0 = ink ? C_INK : marker_col(iy0, cy, ro), ci1 = ink ? C_INK : marker_col(iy1, cy, ro);
        tri(b, ox0, oy0, co0, ox1, oy1, co1, ix1, iy1, ci1);
        tri(b, ox0, oy0, co0, ix1, iy1, ci1, ix0, iy0, ci0);
    }
}

/* Three runs of paint off the ring's lower edge: across, start, end and
 * width, in r from the centre, each a stroke ending in a bead 0.66 by
 * 0.80 of its width (radii). Ours, and part of the fallback too. */
static void marker_runs(HkBuf *b, float cx, float cy, float r, int ink, float grow)
{
    static const float runs[3][4] = {
        { -0.38f, 0.80f, 1.10f, 0.150f },
        {  0.10f, 0.92f, 1.34f, 0.170f },
        {  0.50f, 0.74f, 0.98f, 0.130f },
    };
    int i, k;
    for (i = 0; i < 3; i++) {
        float x = cx + runs[i][0] * r, y0 = cy + runs[i][1] * r, y1 = cy + runs[i][2] * r;
        float wdt = runs[i][3] * r;
        if (ink) {
            stroke(b, x, y0, x, y1, wdt + 2 * grow, C_INK);
            disc(b, x, y1, 0.66f * wdt + grow, 0.80f * wdt + grow, C_INK, C_INK);
        } else {
            for (k = 0; k < 4; k++) {
                float ya = y0 + (y1 - y0) * k / 4, yb = y0 + (y1 - y0) * (k + 1) / 4;
                stroke(b, x, ya, x, yb, wdt, marker_col((ya + yb) * 0.5f, cy, r));
            }
            disc(b, x, y1, 0.66f * wdt, 0.80f * wdt,
                 marker_col(y1, cy, r), marker_col(y1, cy, r));
        }
    }
}

/* The tile's symbol at (x, top) with tile size ts: the marker (or the
 * plain ring) in yellow with its three runs, ink-keylined, no tile
 * behind it. */
static void tags_marker(HkBuf *b, float x, float top, float ts)
{
    const float cx = x + 0.53f * ts, cy = top + 0.40f * ts, r = 0.545f * ts;
    const float grow = 0.06f * ts;
    if (s_marker_ok)
        marker_tris(b, cx, cy, r + grow, 1);
    else
        marker_ring(b, cx, cy, r + grow, 0.86f * r - grow > 0 ? 0.86f * r - grow : 0, 1);
    marker_runs(b, cx, cy, r, 1, grow);
    if (s_marker_ok)
        marker_tris(b, cx, cy, r, 0);
    else
        marker_ring(b, cx, cy, r, 0.86f * r, 0);
    marker_runs(b, cx, cy, r, 0, 0);
}

/* The area's tags, under the deck at the right: the game's own graffiti
 * marker in yellow with three runs of ours under its ring (the plain
 * ring when the marker cannot be read), the done over total as the
 * tile's number, and a strip of tape filling as the tags are done, on
 * a small plate of the deck's own. A tag done kicks the count
 * (tags_pulse, stamped by the game thread at the completion); with all
 * done the count turns yellow, the colour of paint that is yours. The
 * owner's call (Dec 21): the fraction is the tile's face -- the LEFT
 * headline that stood beside it is not drawn. LEFT still gates whether
 * the tile shows (hud_left); it is not drawn on it. */
static void deck_tags(HkBuf *b, const HkState *s, float w, float u)
{
    char pair[24];
    const float R = w - EDGE * u, y0 = (9 + 73 + 7) * u, ph = 25 * u, ts = 18 * u;
    const float ds = 14 * u, bw = 46 * u, bh = 5 * u, mid = y0 + ph / 2;
    const int all = s->tags_total > 0 && s->tags_done >= s->tags_total;
    float fw, L, x, ty, f;
    int n0;
    snprintf(pair, sizeof pair, "%d/%d", s->tags_done < 0 ? 0 : s->tags_done,
             s->tags_total < 0 ? 0 : s->tags_total);
    fw = text_width(pair, ds);
    L = R - (6 * u + ts + 8 * u + fw + 10 * u + bw + 9 * u);
    round_rect(b, L + 1.4f * u, y0 + 1.4f * u, R + 4.6f * u, y0 + ph + 4.6f * u, 7.6f * u, C_SHADOW);
    round_rect(b, L - 1.6f * u, y0 - 1.6f * u, R + 1.6f * u, y0 + ph + 1.6f * u, 7.6f * u, C_INK);
    round_rect(b, L, y0, R, y0 + ph, 6 * u, C_PLATE);
    x = L + 6 * u;
    tags_marker(b, x, mid - ts / 2, ts);
    x += ts + 8 * u;
    ty = mid - ds / 2;
    n0 = b->n;
    text(b, pair, x, ty, ds, all ? C_YEL_T : C_WHITE);
    if (s->tags_pulse >= 0 && s->tags_pulse < DK_POP_S) {
        /* a kick, not an entrance: from a little under full size */
        f = s->tags_pulse / DK_POP_S;
        scale_since(b, n0, x + fw / 2, mid, 0.6f + 0.4f * ease_back(f));
    }
    /* the tape: a dark track, filled yellow for the share done */
    x = R - 9 * u - bw;
    round_rect(b, x - 1.1f * u, mid - bh / 2 - 1.1f * u, x + bw + 1.1f * u, mid + bh / 2 + 1.1f * u,
               2.6f * u, C_INK);
    rect(b, x, mid - bh / 2, x + bw, mid + bh / 2, C_PRIMER, C_PRIMER);
    f = s->tags_total > 0 ? (float)s->tags_done / (float)s->tags_total : 0;
    if (f > 1) f = 1;
    if (f > 0)
        rect(b, x, mid - bh / 2, x + bw * f, mid + bh / 2, C_YEL_T, C_YEL_B);
}

/* A graffiti soul found: GET No. N, large in the middle of the screen, as
 * a cassette label on the deck's own plate (its screws, ink lettering
 * on the yellow label), tilted a little like BOOST!. It pops in when a
 * soul shows and fades out with the game's
 * own popup (soul_out). Centred on the frame, so a widescreen frame keeps
 * it in the middle. */
static void deck_soul(HkBuf *b, const HkState *s, float w, float h, float u)
{
    char num[12];
    const HkDeckAnim *an = s->anim;
    const float gs = 14 * u, ns = 30 * u, cx = w / 2, cy = h * 0.36f;
    const int n0 = b->n;
    float gw, nw, lw, L, R, T, B, x;
    snprintf(num, sizeof num, "%d", s->soul_no < 0 ? 0 : s->soul_no);
    gw = text_width("GET No.", gs);
    nw = text_width(num, ns);
    /* the label's run: margin, GET No., gap, the number, margin.
     * The margins carry the width the slash tab took (rows 511/513
     * removed the tab, nothing added in its place), so the popup
     * keeps the large presence it was designed with. */
    lw = 32 * u + gw + 9 * u + nw + 32 * u;
    L = cx - lw / 2 - 9 * u; R = cx + lw / 2 + 9 * u;
    T = cy - ns / 2 - 14 * u; B = cy + ns / 2 + 14 * u;
    round_rect(b, L + 1.4f * u, T + 1.4f * u, R + 4.6f * u, B + 4.6f * u, 9.6f * u, C_SHADOW);
    round_rect(b, L - 1.6f * u, T - 1.6f * u, R + 1.6f * u, B + 1.6f * u, 9.6f * u, C_INK);
    round_rect(b, L, T, R, B, 8 * u, C_PLATE);
    disc(b, L + 4.8f * u, T + 4.8f * u, 1.3f * u, 1.3f * u, C_DIM, C_DIM);
    disc(b, R - 4.8f * u, T + 4.8f * u, 1.3f * u, 1.3f * u, C_DIM, C_DIM);
    disc(b, L + 4.8f * u, B - 4.8f * u, 1.3f * u, 1.3f * u, C_DIM, C_DIM);
    disc(b, R - 4.8f * u, B - 4.8f * u, 1.3f * u, 1.3f * u, C_DIM, C_DIM);
    rect(b, L + 9 * u, T + 8 * u, R - 9 * u, B - 8 * u, C_YEL_T, C_YEL_B);
    x = L + 9 * u + 32 * u;
    /* GET No. sits on the number's baseline */
    label(b, "GET No.", x, cy + ns / 2 - gs, gs, C_INK);
    label(b, num, x + gw + 9 * u, cy - ns / 2, ns, C_INK);
    rotate_since(b, n0, cx, cy, -0.04f);
    if (an && an->soul_age < DK_POP_S) {
        const float f = an->soul_age / DK_POP_S;
        scale_since(b, n0, cx, cy, 0.3f + 0.7f * ease_back(f));
        fade_since(b, n0, f < 0.25f ? f / 0.25f : 1);
    }
    if (s->soul_out > 0)
        fade_since(b, n0, 1 - (s->soul_out > 1 ? 1 : s->soul_out));
}

int hk_draw_deck(HkBuf *b, const HkState *s, float w, float h)
{
    const float u = h / 480.0f;
    int n0 = b->n;
    if (s->show_race)        race_block(b, s, u);
    else if (s->show_score || s->show_name || s->show_tricks)  score_block(b, s, u);
    if (s->show_timer)  timer_block(b, s, w, u);
    if (s->show_health || s->show_cans) {
        const HkDeckAnim *an = s->anim;
        const int n1 = b->n;
        deck_cluster(b, s, w, u);
        if (an && an->hit_age < DK_HIT_S) {
            /* a hit jolts the whole deck, harder for a bigger hit, dying
             * away */
            const float f = an->hit_age / DK_HIT_S, d = (1 - f) * (1 - f);
            const float amp = (2.5f + 9 * (an->hit_size > 0.5f ? 0.5f : an->hit_size)) * u;
            move_since(b, n1, amp * d * sinf(an->hit_age * 70.0f), amp * 0.35f * d * sinf(an->hit_age * 53.0f + 1.3f));
        }
    }
    if (s->show_area && s->area[0]) area_block(b, s, h, u, 0);
    if (s->show_tags)   deck_tags(b, s, w, u);
    if (s->show_speed)  deck_speed(b, s, w, h, u);
    if (s->show_soul)   deck_soul(b, s, w, h, u);
    return b->n - n0;
}

int hk_draw_skip(HkBuf *b, const char *key, const char *verb, float fill, int bar, float alpha,
                 float w, float h)
{
    const float u = h / 480.0f, ks = 8 * u, ts = 8.5f * u, pad = 6 * u;
    const float kh = 14 * u, ph = (bar ? 26.0f : 22.0f) * u, r = 6 * u, k = 1.6f * u;
    /* The bottom right, where the deck's speed band sits in play: a
     * cutscene shows no HUD, and its captions run along the bottom middle. */
    const float x1 = w - EDGE * u, y1 = h - 19 * u, y0 = y1 - ph;
    float kw = text_width(key, ks) + 7 * u, tw = text_width(verb, ts), x0, kx, ky;
    const int n0 = b->n;
    if (!(alpha > 0))
        return 0;
    if (kw < kh)
        kw = kh;                    /* a one-glyph key gets a round cap */
    /* the lettering leans right by a fifth of its height past its width */
    x0 = x1 - (pad + kw + pad + tw + ts * LEAN + pad);
    /* the plate, the deck's own: shadow, keyline, body */
    round_rect(b, x0 - k + 3 * u, y0 - k + 3 * u, x1 + k + 3 * u, y1 + k + 3 * u, r + k, C_SHADOW);
    round_rect(b, x0 - k, y0 - k, x1 + k, y1 + k, r + k, C_INK);
    round_rect(b, x0, y0, x1, y1, r, C_PLATE);
    /* the button as a cap with its name on it, then what holding it does */
    kx = x0 + pad;
    ky = y0 + (bar ? 4 * u : (ph - kh) / 2);
    round_rect(b, kx, ky, kx + kw, ky + kh, kh / 2, C_SOFT);
    label(b, key, kx + (kw - text_width(key, ks)) / 2, ky + (kh - ks) / 2, ks, C_INK);
    label(b, verb, kx + kw + pad, ky + (kh - ts) / 2, ts, C_WHITE);
    if (bar) {
        /* the hold sprayed along a primer track, as the deck sprays speed:
         * cyan, the kit's colour for progress */
        const float bx0 = x0 + pad, bx1 = x1 - pad, bt = y1 - 7.5f * u, bb = y1 - 3.5f * u;
        const float f = fill < 0 ? 0 : fill > 1 ? 1 : fill;
        spray_fill(b, bx0, bx1, bt, bt, bb, bx1, u, 33, C_PRIMER, C_PRIMER, 0);
        spray_fill(b, bx0, bx1, bt, bt, bb, bx0 + (bx1 - bx0) * f, u, 34, C_CYAN_T, C_CYAN_B, 0);
    }
    fade_since(b, n0, alpha);
    return b->n - n0;
}

int hk_draw_specimen(HkBuf *b, float w, float h)
{
    const float u = h / 480.0f;
    int n0 = b->n;
    (void)w;
    text(b, "0123456789", 30 * u, 30 * u, 48 * u, C_WHITE);
    text(b, "ABCDEFGHIJKLM", 30 * u, 104 * u, 28 * u, C_WHITE);
    text(b, "NOPQRSTUVWXYZ", 30 * u, 148 * u, 28 * u, C_WHITE);
    text(b, "1,250 x4 /30 GET No.34 !", 30 * u, 194 * u, 28 * u, C_YEL_T);
    /* Icons at about four times their HUD size, then at HUD size beside. */
    tile(b, 40 * u, 250 * u, 80 * u, u * 3, C_YEL_T, C_YEL_B);
    can_glyph(b, 40 * u, 250 * u, 80 * u, C_YEL_B);
    tile(b, 150 * u, 250 * u, 80 * u, u * 3, C_RED_T, C_RED_B);
    can_glyph(b, 150 * u, 250 * u, 80 * u, C_RED_B);
    tile(b, 260 * u, 250 * u, 80 * u, u * 3, C_CYAN_T, C_CYAN_B);
    tag_glyph(b, 260 * u, 250 * u, 80 * u, C_CYAN_B);
    chevron(b, 370 * u, 254 * u, 64 * u, u * 3, C_YEL_T, C_YEL_B);
    chevron(b, 420 * u, 254 * u, 64 * u, u * 3, C_OCHRE, C_OCHRE);
    chevron(b, 470 * u, 254 * u, 64 * u, u * 3, C_DIM, C_DIM);
    tile(b, 40 * u, 360 * u, 19 * u, u, C_YEL_T, C_YEL_B);
    can_glyph(b, 40 * u, 360 * u, 19 * u, C_YEL_B);
    tile(b, 70 * u, 360 * u, 20 * u, u, C_CYAN_T, C_CYAN_B);
    tag_glyph(b, 70 * u, 360 * u, 20 * u, C_CYAN_B);
    chevron(b, 104 * u, 362 * u, 15 * u, u, C_YEL_T, C_YEL_B);
    chevron(b, 115 * u, 362 * u, 15 * u, u, C_OCHRE, C_OCHRE);
    chevron(b, 126 * u, 362 * u, 15 * u, u, C_DIM, C_DIM);
    return b->n - n0;
}
