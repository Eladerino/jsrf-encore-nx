/* The Remade HUD's drawing kit (dk_hudkit.h). */
#include "dk_hudkit.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- colour ------------------------------------------------------------- */


/* Colour has a job, so each one answers a single question at a glance:
 * yellow is the player's own (health, paint, a boost ready), cyan is
 * movement and progress (speed, tags, laps), red only danger (health under
 * a quarter), pink only while a boost runs. Black carries everything else,
 * as the frame does on the game's own screens. */
#define C_STRIP    RGBA(10, 10, 14, 228)
#define C_OCHRE    RGBA(160, 118, 26, 255)
#define C_RED_T    RGBA(255, 108, 90, 255)
#define C_RED_B    RGBA(214, 30, 38, 255)
#define C_CYAN_T   RGBA(124, 238, 255, 255)
#define C_CYAN_B   RGBA(16, 172, 226, 255)
#define C_PINK_T   RGBA(255, 138, 206, 255)
#define C_PINK_B   RGBA(238, 40, 146, 255)
/* Ink-on-tape blue (Dec 24, owner's pick): the boost bar's cyan, deepened
 * so it reads on masking tape; the combo multiplier. */
#define C_TAPE_BLUE RGBA(0, 95, 215, 255)

/* Scales the alpha of every vertex written since n0 by f (defined with
 * the Deck's helpers below). */
static void fade_since(HkBuf *b, int n0, float f);
static void fade_each(HkBuf *b, int n0, float f);
static void glow_rect(HkBuf *b, float x0, float y0, float x1, float y1, float r, uint32_t c);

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
void hk_quad(HkBuf *b, const float p[8], uint32_t ct, uint32_t cb)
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
    hk_quad(b, s, C_SHADOW, C_SHADOW);
    hk_quad(b, g, C_INK, C_INK);
    hk_quad(b, p, ct, cb);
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
    hk_quad(b, s, C_SHADOW, C_SHADOW);
    hk_quad(b, p, C_STRIP, C_STRIP);
}

void disc(HkBuf *b, float cx, float cy, float rx, float ry, uint32_t ct, uint32_t cb)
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
/* Two colours mixed, t from 0 (a) to 1 (b), alpha too. */
static uint32_t mix_col(uint32_t a, uint32_t b, float t)
{
    uint32_t out = 0;
    int k;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    for (k = 0; k < 32; k += 8) {
        const float ca = (float)((a >> k) & 255u), cb = (float)((b >> k) & 255u);
        out |= (uint32_t)(ca + (cb - ca) * t + 0.5f) << k;
    }
    return out;
}

/* Encore's one paint drip (Dec 24, 2026): it grows out of the shape it
 * hangs from instead of being stuck under it. It starts inside the
 * shape's edge at y, wide, and curves in at a shoulder, so the join has
 * no corner; the neck thins as it falls; it ends in a round bead where
 * the paint gathers. Its colour runs from ct (the paint's own colour at
 * that edge) to cb down its length, so it is the same paint carried on.
 * w is the neck's width at the top, len the whole run from the edge to
 * the bead's foot. g grows it all round, for the ink keyline (draw that
 * before the shape's own keyline, and the paint after the shape's fill,
 * so keyline and paint each read as one with the shape). */
void hk_drip(HkBuf *b, float x, float y, float len, float w, float g, uint32_t ct, uint32_t cb)
{
    enum { N = 14 };
    const float r = 0.66f * w, ry = 0.76f * w;
    const float y0 = y - 0.45f * w, yb = y + len - ry;
    float px[N + 1], ly[N + 1];
    int i;
    if (len < 1.2f * w) {               /* too short to run: just a bead of gathered paint */
        disc(b, x, y + 0.25f * w, 0.80f * w + g, 0.62f * w + g, ct, mix_col(ct, cb, 0.5f));
        return;
    }
    for (i = 0; i <= N; i++) {
        const float t = (float)i / N;               /* 0 at the shoulder, 1 at the bead's middle */
        float half;
        ly[i] = y0 + (yb - y0) * t;
        if (t < 0.22f) {                             /* the shoulder: curves in from wide */
            const float q = 1.0f - t / 0.22f;
            half = w * (0.48f + 1.05f * q * q);
        } else {                                     /* the neck: thins, then swells into the bead */
            const float q = (t - 0.22f) / 0.78f;
            half = w * (0.48f - 0.22f * q + 0.36f * q * q * q);
        }
        px[i] = half + g;
    }
    for (i = 0; i < N; i++) {
        const uint32_t c0 = mix_col(ct, cb, (float)i / N), c1 = mix_col(ct, cb, (float)(i + 1) / N);
        const float ya = ly[i] - (i == 0 ? g : 0), yb2 = ly[i + 1];
        tri(b, x - px[i], ya, c0, x + px[i], ya, c0, x + px[i + 1], yb2, c1);
        tri(b, x - px[i], ya, c0, x + px[i + 1], yb2, c1, x - px[i + 1], yb2, c1);
    }
    disc(b, x, yb, r + g, ry + g, mix_col(ct, cb, 0.85f), cb);
}

void stroke(HkBuf *b, float x0, float y0, float x1, float y1, float t, uint32_t c)
{
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy), p[8];
    float nx, ny;
    if (l < 1e-4f)
        return;
    nx = -dy / l * t * 0.5f; ny = dx / l * t * 0.5f;
    p[0] = x0 + nx; p[1] = y0 + ny; p[2] = x1 + nx; p[3] = y1 + ny;
    p[4] = x1 - nx; p[5] = y1 - ny; p[6] = x0 - nx; p[7] = y0 - ny;
    hk_quad(b, p, c, c);
}

void joint(HkBuf *b, float x, float y, float t, uint32_t c)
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
    /* for speech, which quotes and lists */
    static const signed char quote[] = { 0,0, 0,2, -1, 2,0, 2,2, -1, -2 };
    /* for the notebook's lines */
    static const signed char hash[]  = { 1,1, 1,5, -1, 3,1, 3,5, -1, 0,2, 4,2, -1, 0,4, 4,4, -1, -2 };
    static const signed char then[]  = { 0,1, 3,3, 0,5, -1, -2 };
    static const signed char semi[]  = { 1,2, 1,2, -1, 1,5, 0,7, -1, -2 };
    static const signed char pct[]   = { 0,0, 1,0, 1,1, 0,1, 0,0, -1, 4,0, 0,6, -1, 3,5, 4,5, 4,6, 3,6, 3,5, -1, -2 };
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
    case '"': *adv = 4.0f; return quote;
    case ';': *adv = 3.2f; return semi;
    case '%': return pct;
    case '#': return hash;
    case '>': *adv = 5.0f; return then;
    default:  *adv = 4.0f; return NULL;     /* space and anything unknown */
    }
}

#define LEAN 0.20f
/* The Refined style sets its lettering nearly upright and a little wider
 * apart, for its heavier strokes; Remade leans it and sets it tight. */
static float s_lean = LEAN, s_track = 0;

float text_width(const char *s, float size)
{
    float u = size / 6.0f, w = 0, a;
    for (; *s; s++) {
        glyph(*s, &a);
        w += (a + s_track) * u;
    }
    return w > 0 ? w - (2.0f + s_track) * u : 0;     /* no gap after the last glyph */
}

/* How many of its letters fit in most: text_width's sum, kept as it goes. */
static size_t text_fit(const char *s, float size, float most)
{
    float u = size / 6.0f, w = 0, a;
    size_t n;
    for (n = 0; s[n]; n++) {
        glyph(s[n], &a);
        w += (a + s_track) * u;
        if ((w > 0 ? w - (2.0f + s_track) * u : 0) > most) break;
    }
    return n;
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
float text(HkBuf *b, const char *s, float x, float y, float size, uint32_t c)
{
    const float t = size * 0.23f, k = size * 0.09f;
    text_pass(b, s, x + k * 1.2f, y + k * 1.4f, size, t + 2 * k, C_SHADOW);
    text_pass(b, s, x, y, size, t + 2 * k, C_INK);
    text_pass(b, s, x, y, size, t, c);
    return text_width(s, size);
}

/* Flat lettering with no keyline, for text on a plate or a strip that
 * already gives the contrast. */
float label(HkBuf *b, const char *s, float x, float y, float size, uint32_t c)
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
    hk_quad(b, p, C_INK, C_INK);
    disc(b, cx - bw / 2 + bw / 2 + s * 0.04f, top, bw / 2, s * 0.08f, C_INK, C_INK);
    para(p, cx - s * 0.06f, top - s * 0.17f, s * 0.13f, s * 0.12f, s * 0.02f);
    hk_quad(b, p, C_INK, C_INK);
    /* A band of the tile's own paint across the body: the label. */
    para(p, cx - bw / 2 + s * 0.035f, top + s * 0.20f, bw - s * 0.07f, s * 0.09f, s * 0.012f);
    hk_quad(b, p, paint, paint);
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
    hk_quad(b, p, C_INK, C_INK);
    tri(b, cx - s * 0.26f - k * 1.6f, y + s * 0.34f - k * 0.6f, C_INK,
        cx + s * 0.26f + k * 1.6f, y + s * 0.34f - k * 0.6f, C_INK,
        cx - s * 0.02f, y + s * 0.64f + k * 1.4f, C_INK);
    para(p, cx - s * 0.08f, y + s * 0.12f, s * 0.16f, s * 0.26f, s * 0.04f);
    hk_quad(b, p, C_WHITE, C_WHITE);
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
    hk_quad(b, p, C_INK, C_INK);
    p[0] = x + wd - k; p[1] = y + h / 2; p[2] = x + wd + th + k * 1.4f; p[3] = y + h / 2;
    p[4] = x + th + k; p[5] = y + h + k; p[6] = x - k; p[7] = y + h + k;
    hk_quad(b, p, C_INK, C_INK);
    p[0] = x; p[1] = y; p[2] = x + th; p[3] = y;
    p[4] = x + wd + th; p[5] = y + h / 2; p[6] = x + wd; p[7] = y + h / 2;
    hk_quad(b, p, ct, cb);
    p[0] = x + wd; p[1] = y + h / 2; p[2] = x + wd + th; p[3] = y + h / 2;
    p[4] = x + th; p[5] = y + h; p[6] = x; p[7] = y + h;
    hk_quad(b, p, cb, cb);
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
    hk_quad(b, sh, C_SHADOW, C_SHADOW);
    hk_quad(b, g, C_INK, C_INK);
    for (i = 0; i < SEGS; i++) {
        float q[8];
        para(q, x + i * sw + 0.7f * u, y + 0.2f * u, sw - 1.4f * u, bh - 0.4f * u, lean);
        if (i < lit)
            hk_quad(b, q, low ? C_RED_T : C_YEL_T, low ? C_RED_B : C_YEL_B);
        else if (i < white)
            hk_quad(b, q, C_WHITE, C_WHITE);
        else
            hk_quad(b, q, C_EMPTY, C_EMPTY);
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
        hk_quad(b, sh, C_SHADOW, C_SHADOW);
        hk_quad(b, g, C_INK, C_INK);
        if (i < lit)
            hk_quad(b, p, s->boosting ? C_PINK_T : C_CYAN_T, s->boosting ? C_PINK_B : C_CYAN_B);
        else
            hk_quad(b, p, C_EMPTY, C_EMPTY);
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
    if (s->laps < 1) return;
    snprintf(lap, sizeof lap, "LAP %d/%d", s->lap, laps);
    lw = text_width(lap, lh);
    strip(b, x - 4 * u, sy, lw + 25 * u, lh + 8 * u, u);
    label(b, lap, x + 5 * u, sy + 4 * u, lh, C_WHITE);
    for (i = 0; i < laps && i < 9; i++) {
        float p[8];
        para(p, x + 2 * u + i * 16 * u, sy + lh + 13 * u, 13 * u, 4 * u, 2 * u);
        hk_quad(b, p, i < s->lap ? C_CYAN_T : C_EMPTY, i < s->lap ? C_CYAN_B : C_EMPTY);
    }
}

/* The protected-save notice (item 17, Review 3): while the kernel
 * says a diverted save just landed, the player is told on screen --
 * a strip across the top centre, in the area block's own idiom. */
static void notice_block(HkBuf *b, const HkState *s, float w, float u)
{
    const float lh = 9 * u, y = 14 * u;
    float lw = text_width(s->notice, lh);
    float x = (w - (lw + 25 * u)) * 0.5f;
    if (x < 0) x = 0;
    strip(b, x, y, lw + 25 * u, lh + 8 * u, u);
    label(b, s->notice, x + 9 * u, y + 4 * u, lh, C_WHITE);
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
    hk_quad(b, p, c, c);
    for (i = 0; i < 3; i++)
        hk_drip(b, x + d[i][0] * s, y + 0.39f * s, (0.06f + d[i][1]) * s, d[i][2] * s, g, c, c);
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
        hk_quad(b, q, i < s->tags_done ? C_CYAN_T : C_EMPTY, i < s->tags_done ? C_CYAN_B : C_EMPTY);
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

uint32_t mix(uint32_t a, uint32_t c, float t)
{
    uint32_t out = 0;
    int i;
    for (i = 0; i < 32; i += 8) {
        float x = (float)(a >> i & 0xFF), y = (float)(c >> i & 0xFF);
        out |= (uint32_t)(x + (y - x) * t + 0.5f) << i;
    }
    return out;
}

void rect(HkBuf *b, float x0, float y0, float x1, float y1, uint32_t ct, uint32_t cb)
{
    float p[8] = { x0, y0, x1, y0, x1, y1, x0, y1 };
    hk_quad(b, p, ct, cb);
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
    hk_quad(b, p, C_INK, C_INK);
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

/* The live soul indicator's badge: a soul disc at the bottom left,
 * level with the gauge at the bottom right and as far from its edge
 * (53 of 640 across, centred on 414.5 of 480 down, 40 across), cyan
 * on track and turning red as the challenge fails, at the fade and
 * size port/soul_live.h's state gives it. The disc is the kit's own
 * shape -- a fan of triangles with a bright core -- not the game's
 * badge art, which stays on the player's disc. */
static void soul_live_block(HkBuf *b, const HkState *s, float w, float h, float u)
{
    float a = s->soul_live_alpha, red = s->soul_live_red, scale = s->soul_live_scale;
    float cx, cy, r;
    uint32_t body, core;
    const int n0 = b->n;
    int k;
    (void)w;
    if (a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    if (red < 0.0f) red = 0.0f;
    if (red > 1.0f) red = 1.0f;
    if (scale < 0.5f) scale = 0.5f;
    if (scale > 1.5f) scale = 1.5f;
    cx = 73.0f * u;
    cy = h * (414.5f / 480.0f);
    r = 20.0f * u * scale;
    body = mix(RGBA(64, 200, 255, 255), RGBA(255, 64, 48, 255), red);
    core = RGBA(240, 252, 255, 255);
    for (k = 0; k < 8; k++) {
        float a0 = (float)k * 0.7853982f, a1 = (float)(k + 1) * 0.7853982f;
        tri(b, cx, cy, body,
            cx + r * cosf(a0), cy + r * sinf(a0), body,
            cx + r * cosf(a1), cy + r * sinf(a1), body);
    }
    for (k = 0; k < 8; k++) {
        float a0 = (float)k * 0.7853982f, a1 = (float)(k + 1) * 0.7853982f;
        tri(b, cx, cy, core,
            cx + r * 0.45f * cosf(a0), cy + r * 0.45f * sinf(a0), core,
            cx + r * 0.45f * cosf(a1), cy + r * 0.45f * sinf(a1), core);
    }
    fade_since(b, n0, a);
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
    if (s->show_soul_live) soul_live_block(b, s, w, h, u);
    if (s->show_notice && s->notice[0]) notice_block(b, s, w, u);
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
    if (s->show_soul_live) soul_live_block(b, s, w, h, u);
    if (s->show_notice && s->notice[0]) notice_block(b, s, w, u);
    return b->n - n0;
}

/* ---- the Deck style ------------------------------------------------------ */

/* Encore's own look, from its Side B cassette and its sprayed bands: the
 * deck is a dark plate with a yellow label and a tape window, and the
 * paint on it is sprayed (ragged edges, a little mist) rather than cut.
 * Every shape is drawn here; the ragged edges come from a fixed hash, so
 * the paint looks the same every frame instead of crawling. */

static float hrand(int i, int seed)
{
    uint32_t x = (uint32_t)i * 2654435761u ^ (uint32_t)seed * 2246822519u;
    x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; x *= 3266489917u; x ^= x >> 16;
    return (x & 0xFFFFFF) / 16777215.0f;
}

static uint32_t with_alpha(uint32_t c, unsigned a) { return (c & 0x00FFFFFFu) | (uint32_t)a << 24; }

/* A rectangle with round corners, any width and height. */
void round_rect(HkBuf *b, float x0, float y0, float x1, float y1, float r, uint32_t c)
{
    if (r * 2 > y1 - y0) r = (y1 - y0) / 2;
    if (r * 2 > x1 - x0) r = (x1 - x0) / 2;
    if (c >> 24 != 255) { glow_rect(b, x0, y0, x1, y1, r, c); return; }    /* see-through: no part over another */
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
void spray_fill(HkBuf *b, float x0, float x1, float ta, float tb, float bot, float xe,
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
            hk_quad(b, q, ct, cb);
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
void reel(HkBuf *b, float cx, float cy, float r, float u, float ang, int blur)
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
        if (blur) fade_each(b, n0, 0.45f - 0.07f * c);
    }
    disc(b, cx, cy, r * 0.62f, r * 0.62f, C_INK, C_INK);
    disc(b, cx, cy, r * 0.42f, r * 0.42f, blur ? C_PINK_T : C_CYAN_T, blur ? C_PINK_B : C_CYAN_B);
    for (c = 0; c < copies; c++) {
        const int n0 = b->n;
        for (i = 0; i < 3; i++) {
            float a = -1.5707963f + 2.0943951f * i + ang - c * 0.22f;
            stroke(b, cx, cy, cx + r * 0.42f * cosf(a), cy + r * 0.42f * sinf(a), 0.9f * u, C_INK);
        }
        if (blur) fade_each(b, n0, 0.5f - 0.08f * c);
    }
}

/* Rotate everything appended since n0 by ang (radians, clockwise on
 * screen) about (cx, cy): the one way the kit draws a tilted piece. */
void rotate_since(HkBuf *b, int n0, float cx, float cy, float ang)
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

/* Each vertex since n0 to f of its own alpha: for what doesn't overlap itself. */
static void fade_each(HkBuf *b, int n0, float f)
{
    int i;
    if (f >= 1) return;
    if (f < 0) f = 0;
    for (i = n0; i < b->n; i++) {
        unsigned a = b->v[i].col >> 24;
        b->v[i].col = with_alpha(b->v[i].col, (unsigned)(a * f + 0.5f));
    }
}

/* Fade everything appended since n0 to f of its own alpha, as one picture
 * where the renderer can (HkBuf's `whole`). */
static void fade_since(HkBuf *b, int n0, float f)
{
    int i;
    if (f >= 1 || b->n <= n0) return;
    if (f * 255 < 0.5f) {                       /* none of it, or of what fades in it */
        while (b->fades && b->fade[b->fades - 1].n0 >= n0) b->fades--;
        fade_each(b, n0, 0);
        return;
    }
    if (!b->whole || b->n - n0 <= 6) { fade_each(b, n0, f); return; }
    for (i = b->fades - 1; i >= 0 && b->fade[i].n0 >= n0; i--)
        if (b->fade[i].n0 == n0 && b->fade[i].n1 == b->n) { b->fade[i].f *= f; return; }  /* the same piece again */
    if (b->fades >= HK_FADES) { fade_each(b, n0, f); return; }
    b->fade[b->fades++] = (HkFade){ n0, b->n, f };
}

/* A step's box: the vertices at..at + n, out to whole pixels and no further
 * than the picture. 0 when none of it is in there. */
static int fade_box(const HkBuf *b, int at, int n, float w, float h, float r[4])
{
    int i;
    r[0] = r[1] = 1e9f; r[2] = r[3] = -1e9f;
    for (i = at; i < at + n; i++) {
        const HkVert *v = &b->v[i];
        if (v->x < r[0]) r[0] = v->x;
        if (v->x > r[2]) r[2] = v->x;
        if (v->y < r[1]) r[1] = v->y;
        if (v->y > r[3]) r[3] = v->y;
    }
    r[0] = fmaxf(floorf(r[0]) - 1, 0); r[1] = fmaxf(floorf(r[1]) - 1, 0);
    r[2] = fminf(ceilf(r[2]) + 1, w);  r[3] = fminf(ceilf(r[3]) + 1, h);
    return r[2] > r[0] && r[3] > r[1];
}

/* Is anything in at..at + n within r? */
static int fade_touches(const HkBuf *b, int at, int n, const float r[4])
{
    int i;
    for (i = at; i + 2 < at + n; i += 3) {
        const HkVert *v = &b->v[i];
        if (fminf(v[0].x, fminf(v[1].x, v[2].x)) < r[2] && fmaxf(v[0].x, fmaxf(v[1].x, v[2].x)) > r[0]
         && fminf(v[0].y, fminf(v[1].y, v[2].y)) < r[3] && fmaxf(v[0].y, fmaxf(v[1].y, v[2].y)) > r[1]) return 1;
    }
    return 0;
}

typedef struct { const HkBuf *b; const HkFade *f[HK_FADES]; int n, i, steps, levels, want; float w, h; HkStep *step; } FadePlan;

static void plan_tris(FadePlan *p, int at, int end, float mul)
{
    if (end > at) p->step[p->steps++] = (HkStep){ HK_STEP_TRIS, 0, at, end - at, mul, 0, 0, 0, 0 };
}

/* at..end, which fades no more than mul already says, and the pieces in it
 * that do: p->i is the next of them. */
static void plan_run(FadePlan *p, int at, int end, int level, float mul)
{
    int good = -1;                              /* the pieces up to here have what they need kept */
    while (p->i < p->n && p->f[p->i]->n0 < end) {
        const int me = p->i++;
        const HkFade *f = p->f[me];
        float r[4];
        plan_tris(p, at, f->n0, mul);
        at = f->n1;
        if (level + 1 > p->want) p->want = level + 1;
        if (level >= p->levels) { plan_run(p, f->n0, f->n1, level, mul * f->f); continue; }
        if (!fade_box(p->b, f->n0, f->n1 - f->n0, p->w, p->h, r)) {     /* out of the picture */
            while (p->i < p->n && p->f[p->i]->n0 < f->n1) p->i++;
            continue;
        }
        if (me > good) {
            /* kept for this one, and for the next ones along that nothing
             * drawn since has reached */
            HkStep *k = &p->step[p->steps++];
            const HkFade *last = f;
            float had[HK_FADES][4], all[4] = { r[0], r[1], r[2], r[3] }, q[4];
            int j, c, n = 1;
            memcpy(had[0], r, sizeof r);
            good = me;
            for (j = p->i; j < p->n && p->f[j]->n0 < end; j++) {
                if (p->f[j]->n0 < last->n1) { good = j; continue; }    /* inside the last one */
                if (!fade_box(p->b, p->f[j]->n0, p->f[j]->n1 - p->f[j]->n0, p->w, p->h, q)) { good = j; last = p->f[j]; continue; }
                for (c = 0; c < n; c++)
                    if (had[c][0] < q[2] && had[c][2] > q[0] && had[c][1] < q[3] && had[c][3] > q[1]) break;
                if (c < n || fade_touches(p->b, f->n0, p->f[j]->n0 - f->n0, q)) break;
                memcpy(had[n++], q, sizeof q);
                all[0] = fminf(all[0], q[0]); all[1] = fminf(all[1], q[1]);
                all[2] = fmaxf(all[2], q[2]); all[3] = fmaxf(all[3], q[3]);
                good = j; last = p->f[j];
            }
            *k = (HkStep){ HK_STEP_KEEP, level, 0, 0, 0, all[0], all[1], all[2], all[3] };
        }
        plan_run(p, f->n0, f->n1, level + 1, mul);
        p->step[p->steps++] = (HkStep){ HK_STEP_BACK, level, 0, 0, 1 - f->f, r[0], r[1], r[2], r[3] };
    }
    plan_tris(p, at, end, mul);
}

int hk_fade_plan(const HkBuf *b, float w, float h, int levels, HkStep *step, int *want)
{
    FadePlan p = { b, { 0 }, 0, 0, 0, levels, 0, w, h, step };
    int i, j;
    for (i = 0; i < b->fades; i++) {            /* in the order they are drawn, the outer one first */
        const HkFade *f = &b->fade[i];
        for (j = p.n++; j > 0 && (p.f[j - 1]->n0 > f->n0 || (p.f[j - 1]->n0 == f->n0 && p.f[j - 1]->n1 < f->n1)); j--) p.f[j] = p.f[j - 1];
        p.f[j] = f;
    }
    plan_run(&p, 0, b->n, 0, 1);
    *want = p.want;
    return p.steps;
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
#define DK_HOLD_S     0.12f    /* the combo tape pulls out to its full run */
#define DK_FLASH_S    0.45f    /* a filled lamp's flash */
#define DK_PULSE_HZ   1.6f     /* low health pulses this many times a second */
#define DK_LONG_AGO   99.0f
#define DK_BANNER_IN_S   0.24f   /* the centre banner's slap: the flight and the stick */
#define DK_BANNER_HIT_S  0.13f   /* ... the label lands at this age, at full speed */
#define DK_BANNER_HOLD_S 3.6f    /* ... then holds, settled */
#define DK_BANNER_OUT_S  0.55f   /* ... and slides away over this */
#define DK_SCORES_S   0.25f    /* a match's scores come up, and go, over this */
#define DK_CALL_S     0.28f    /* a call's cassette comes up, and goes, over this */
#define DK_BUBBLE_S   0.18f    /* a speech bubble pops out of its tail, and back */
#define DK_NOTICE_IN_S 0.14f   /* a notice's name stamps down, and its tape comes after */
#define DK_NOTICE_OUT_S 0.24f  /* a notice slides off */
#define DK_ASIDE_S    0.20f    /* the corner's strips slide out for a talk box, and back, over this */

static float ease_out(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return 1 - (1 - t) * (1 - t) * (1 - t); }

/* Overshoots past 1 and settles back: the pop. */
static float ease_back(float t)
{
    const float c = 2.2f;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    t -= 1;
    return 1 + (c + 1) * t * t * t + c * t * t;
}

/* One of the talk's boxes from one frame to the next: the last of it is kept
 * for the way out, whole as it stood. */
static void talk_step(HkTalk *was, const HkTalk *now, float *up, float by, float *press, float dt)
{
    *press = now->show && now->button && was->button ? *press + dt : 0;
    if (now->show) *was = *now;
    else was->button = 0;
    *up += now->show ? by : -by;
    if (*up < 0) *up = 0;
    if (*up > 1) *up = 1;
}

/* Near the bottom, the scores rise over what the corner there holds: the
 * mission's line, a talk, or an area's name long enough to reach them where
 * the picture is narrowest (both in units of 1/480 of its height). */
static int scores_over(const HkState *s)
{
    return s->show_mission || s->corner_busy || s->call.show
        || (s->show_area && EDGE + text_width(s->area, 9) + 24 > 146);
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
        a->heal_age = a->hit_age = a->boost_age = a->can_age = DK_LONG_AGO;
        a->trick_cans = s->trick_cans;
        for (k = 0; k < 4; k++) a->lamp_age[k] = DK_LONG_AGO;
        a->was_ready = ready;
        a->lamps_lit = lit;
        a->soul_age = DK_LONG_AGO;
        a->was_soul = s->show_soul;
        a->soul_no = s->soul_no;
        a->tag_age = DK_LONG_AGO;
        a->tag_done = s->tags_done;
        a->banner_age = DK_LONG_AGO;
        a->strip_age = DK_LONG_AGO;
        snprintf(a->strip_line, sizeof a->strip_line, "%s", s->show_mission ? s->mission : "");
        a->corner_away = s->corner_busy ? 1 : 0;
        a->call = s->call; a->bubble = s->bubble; a->news = s->news;
        a->call_up = s->call.show ? 1 : 0;
        a->bubble_up = s->bubble.show ? 1 : 0;
        a->notice_age = s->news.show ? DK_LONG_AGO : 0;
        a->notice_out = s->news.show ? 0 : 1;
        a->sprayed = -1;
        a->sprayed_age = DK_LONG_AGO;
        a->pickup_age = DK_LONG_AGO;
        a->was_pickup = s->show_pickup ? s->pickup + (s->pickup_spin ? 100 : 0) : -1;
        a->scores = s->scores;
        a->scores_up = s->scores.n ? 1 : 0;
        for (k = 0; k < HK_SIDES; k++) a->count_age[k] = DK_LONG_AGO;
        a->ask = s->ask; a->ask_pick = s->ask_pick; a->msg = s->msg;
        a->ask_age = a->pick_age = a->msg_age = DK_LONG_AGO;
        return;
    }
    a->clock += dt;
    /* a soul pops in when it first shows, and again for a second soul
     * found while the first is still up */
    a->soul_age += dt;
    /* a pickup kicks as it lands: when it first shows, and as the spin stops on it */
    a->pickup_age += dt;
    k = s->show_pickup ? s->pickup + (s->pickup_spin ? 100 : 0) : -1;
    if (k >= 0 && k < 100 && k != a->was_pickup) a->pickup_age = 0;
    a->was_pickup = k;
    if (s->show_soul && (!a->was_soul || s->soul_no != a->soul_no))
        a->soul_age = 0;
    a->was_soul = s->show_soul;
    a->soul_no = s->soul_no;
    /* a tag done kicks the count; a new area's count (or none) does not */
    a->tag_age += dt;
    if (s->show_tags && s->tags_done == a->tag_done + 1)
        a->tag_age = 0;
    a->tag_done = s->tags_done;
    /* the centre banner: a mission line that is new (appeared or
     * changed) slaps it on. The line going away (the mission done, a
     * race up, the row switched off) cuts the hold short and starts the
     * slide away, with the copy kept so the exit still has its line;
     * the same line coming back during that exit slaps it on again.
     * Once the banner is long gone and the line is not current, the
     * copy is dropped, so the line returning later shows it afresh.
     * Where the lines are counted (mission_serial), one that has had its
     * banner never gets a second: entering Rokkaku-dai Heights used to
     * slap it on, take it down as the police spoke, and slap the same one
     * on again when they stopped. Only with mission_centre. */
    a->banner_age += dt;
    if (s->mission_centre && s->show_mission && s->mission[0] && !s->show_race) {
        if (s->mission_serial && s->mission_serial == a->banner_serial) {
            /* shown already, or showing now */
        } else if (s->mission_serial || strcmp(s->mission, a->banner_line)) {
            a->banner_serial = s->mission_serial;
            snprintf(a->banner_line, sizeof a->banner_line, "%s", s->mission);
            a->banner_age = 0;
            a->banner_cut = 0;
        } else if (a->banner_cut) {
            a->banner_age = 0;
            a->banner_cut = 0;
        }
    } else {
        if (a->banner_line[0] && a->banner_age < DK_BANNER_IN_S + DK_BANNER_HOLD_S) {
            a->banner_age = DK_BANNER_IN_S + DK_BANNER_HOLD_S;
            a->banner_cut = 1;
        }
        if (a->banner_age >= DK_BANNER_IN_S + DK_BANNER_HOLD_S + DK_BANNER_OUT_S)
            a->banner_line[0] = 0;
    }
    /* the corner's strips: a new mission line slides in, and both slide out
     * past the edge while a talk box has the corner and back after it */
    a->strip_age += dt;
    if (!s->show_mission) a->strip_line[0] = 0;
    else if (strcmp(s->mission, a->strip_line)) {
        snprintf(a->strip_line, sizeof a->strip_line, "%s", s->mission);
        a->strip_age = 0;
    }
    a->corner_away += (s->corner_busy ? dt : -dt) / DK_ASIDE_S;
    if (a->corner_away < 0) a->corner_away = 0;
    if (a->corner_away > 1) a->corner_away = 1;
    talk_step(&a->call, &s->call, &a->call_up, dt / DK_CALL_S, &a->press_age[0], dt);
    talk_step(&a->bubble, &s->bubble, &a->bubble_up, dt / DK_BUBBLE_S, &a->press_age[1], dt);
    a->notice_age += dt;
    if (s->news.show && (a->notice_out > 0 || strcmp(s->news.text, a->news.text))) {
        a->notice_age = 0;                      /* a notice, or the next of them, slaps on */
        a->notice_out = 0;
    }
    if (!s->news.show) {
        a->notice_out += dt / DK_NOTICE_OUT_S;
        if (a->notice_out > 1) a->notice_out = 1;
    }
    {
        float up = 1;
        talk_step(&a->news, &s->news, &up, 0, &a->press_age[2], dt);
    }
    /* a match's scores come up, and a count kicks as it changes; a question
     * and a message pop in, and the answer kicks as it moves */
    a->press_age[3] = s->msg && s->msg_button ? a->press_age[3] + dt : 0;
    for (k = 0; k < HK_SIDES; k++) {
        a->count_age[k] += dt;
        if (k < s->scores.n && k < a->scores.n && a->scores_up > 0 && s->scores.side[k].count != a->scores.side[k].count)
            a->count_age[k] = 0;
    }
    /* and another count, as it comes and as it goes up */
    k = s->show_sprayed ? s->sprayed : -1;
    a->sprayed_age = k >= 0 && k != a->sprayed ? 0 : a->sprayed_age + dt;
    a->sprayed = k;
    if (s->scores.n) a->scores = s->scores;
    a->scores_up += (s->scores.n ? dt : -dt) / DK_SCORES_S;
    a->scores_up = a->scores_up < 0 ? 0 : a->scores_up > 1 ? 1 : a->scores_up;
    {
        const int over = scores_over(s);
        a->scores_lift += (over ? dt : -dt) / DK_ASIDE_S;
        a->scores_lift = a->scores_lift < 0 ? 0 : a->scores_lift > 1 ? 1 : a->scores_lift;
    }
    a->ask_age += dt; a->pick_age += dt; a->msg_age += dt;
    if (s->ask != a->ask) a->ask_age = 0;
    else if (s->ask_pick != a->ask_pick) a->pick_age = 0;
    a->ask = s->ask; a->ask_pick = s->ask_pick;
    if (s->msg != a->msg) a->msg_age = 0;
    a->msg = s->msg;
    /* the reels idle slowly and run with speed, faster still on a boost */
    a->reel += dt * (0.8f + 7.0f * sp + (s->boosting ? 4.0f : 0.0f));
    if (a->reel > 62.831853f) a->reel -= 62.831853f;
    a->heal_age += dt; a->hit_age += dt; a->boost_age += dt; a->can_age += dt;
    if (s->trick_cans != a->trick_cans)
        a->can_age = 0;
    a->trick_cans = s->trick_cans;
    for (k = 0; k < 4; k++) a->lamp_age[k] += dt;
    /* the combo tape is pulled out as a slide takes the combo and snaps back
     * if a jump does; between the two it is as long as the hold that's left */
    {
        const float to = !s->show_combo || s->combo_finished || !(s->combo_hold > 0) ? 0
                         : s->combo_hold > 1 ? 1 : s->combo_hold;
        const float most = dt / DK_HOLD_S;
        if (!s->show_combo) a->hold = 0;
        else if (to > a->hold + most) a->hold += most;
        else if (to < a->hold - most) a->hold -= most;
        else a->hold = to;
    }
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
    const float dx = x + tw * 0.80f, dy = y + size - 0.5f * th, dl = 0.80f * size, dw = 0.20f * size;
    const uint32_t deep = mix_col(C_YEL_T, C_YEL_B, 0.55f);
    text_pass(b, t, x + 1.8f * u, y + 1.8f * u, size, th + 2 * k, C_CYAN_B);
    hk_drip(b, dx + 1.8f * u, dy + 1.8f * u, dl, dw, k, C_CYAN_B, C_CYAN_B);
    hk_drip(b, dx, dy, dl, dw, k, C_INK, C_INK);
    text_pass(b, t, x, y, size, th + 2 * k, C_INK);
    text_pass(b, t, x, y, size, th, C_YEL_T);
    hk_drip(b, dx, dy, dl, dw, 0, C_YEL_T, deep);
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
    n = text_fit(t, size, maxw);
    if (n) t[n] = 0;
    else t[1] = 0;                                   /* one letter at the least */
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
    k = text_fit(loop + start, size, maxw);
    if (k + 1 > cap) k = cap ? cap - 1 : 0;
    if (cap) { memcpy(out, loop + start, k); out[k] = 0; }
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
            fade_each(b, n0, (0.30f - 0.08f * k) * (0.7f + 0.3f * p));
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
                    fade_each(b, n0, 0.10f + 0.22f * p);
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
        if (an && an->can_age < DK_FLASH_S) {
            /* a trick has earned a can: a ring of light spreads from the
             * count and a flash fades off it, as on a lamp that fills */
            const float f = an->can_age / DK_FLASH_S, g = (2 + 7 * ease_out(f)) * u;
            const float x0 = L + 12 * u, x1 = x0 + 3 * cw + 4 * u;
            int n0 = b->n;
            glow_rect(b, x0 - g, cy0 - g, x1 + g, cy0 + chh + g, 4 * u + g, RGBA(255, 236, 130, 255));
            fade_each(b, n0, 0.45f * (1 - f));
            n0 = b->n;
            rect(b, x0, cy0, x1, cy0 + chh, C_WHITE, C_WHITE);
            fade_since(b, n0, 0.8f * (1 - ease_out(f)));
        }
    }
    /* BOOST: HOLD, the cans as one level: slanted segments, right of the
     * count, yellow, and pink while the boost runs it down */
    if (s->boost_hold) {
        enum { SEGS = 15 };
        const float x0 = L + 84 * u, x1 = R - 13 * u, y0 = T + 56 * u, bh = 12 * u, lean = 3.5f * u;
        const float sw = (x1 - x0 - lean) / SEGS, seg = sw - 1.7f * u;
        const float cap = s->cans_cap > 0 ? (float)s->cans_cap : 30.0f;
        const float lit = cans >= cap ? SEGS : cans / cap * SEGS;
        int k;
        round_rect(b, x0 - 3 * u, y0 - 2.4f * u, x1 + 2.6f * u, y0 + bh + 2.4f * u, 3.4f * u, C_LAMP);
        for (k = 0; k < SEGS; k++) {
            const float sx = x0 + k * sw + 0.6f * u, f = lit - k;
            float p[8];
            para(p, sx, y0, seg, bh, lean);
            hk_quad(b, p, C_EMPTY, C_EMPTY);
            if (f > 0.02f) {
                para(p, sx, y0, f < 1 ? seg * f : seg, bh, lean);
                hk_quad(b, p, s->boosting ? C_PINK_T : C_YEL_T, s->boosting ? C_PINK_B : C_YEL_B);
            }
        }
    } else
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
                fade_each(b, n0, 0.45f * (1 - f));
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

#define SPEED_W 143.0f                         /* the speed band's length, in u */
#define TAGS_REST (6 + 18 + 8 + 10 + 46 + 9)    /* and the tags plate's, but for its count */

/* Speed, bottom right: a band of sprayed paint that widens to the right,
 * over a dark primer coat that shows its full length; cyan, pink with
 * speed lines while a boost runs. */
static void deck_speed(HkBuf *b, const HkState *s, float w, float h, float u)
{
    const float x1 = w - EDGE * u - s->speed_aside, x0 = x1 - SPEED_W * u, bot = h - 19 * u, full = 16 * u, k = 2 * u;
    const float ta = bot - full * 0.25f, tb = bot - full;
    float sp = s->speed < 0 ? 0 : s->speed > 1 ? 1 : s->speed, xe = x0 + (x1 - x0) * sp;
    float p[8] = { x0 - k, ta - k, x1 + k, tb - k, x1 + k, bot + k, x0 - k, bot + k }, sh[8];
    offset(sh, p, 1.6f * u, 1.6f * u);
    hk_quad(b, sh, C_SHADOW, C_SHADOW);
    hk_quad(b, p, RGBA(14, 14, 20, 235), RGBA(14, 14, 20, 235));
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
                /* each by itself: a dozen of them, gone in half a second, aren't worth a copy each */
                fade_each(b, m0, f < 0.15f ? 1 : 1 - (f - 0.15f) / 0.85f);
            }
        }
    }
}

/* ---- The graffiti marker -------------------------------------------------
 * The tags tile's symbol is the game's own graffiti marker, read from
 * the player's copy at run time (see dk_hudkit.h): nothing of its shape
 * is in this file. What is ours is the paint under it: three short runs
 * off the ring's lower edge, and the plain ring drawn when the read or
 * the checks fail, so the tile is never empty.
 *
 * The Misc file holds one marker model per tag size (items 6 to 10).
 * The ReadMisc wrapper in port/recomp_manual.c hands each item's node
 * tree to hk_marker_load_guest while the file is still in memory --
 * the file is freed as soon as that load returns, so nothing is read
 * from the guest after this point; the copies below are host memory.
 * One copy is kept per item and the tile draws the first that passes,
 * in order. The copies are replaced per Misc load (hk_marker_reset at
 * the wrapper's head), never per area: Misc is global and stays loaded
 * across areas. The walk runs on the loading thread and the tile on
 * the render thread, so the chosen copy is published with a release
 * store of s_marker_ready once it is complete, and tags_marker reads
 * it back with an acquire load. */

#define HK_MARKER_MAX_TRIS 2000
#define HK_MARKER_FIRST_ITEM 6
#define HK_MARKER_ITEMS 5    /* Misc items 6..10 */

static float s_marker_items[HK_MARKER_ITEMS][HK_MARKER_MAX_TRIS][3][2];
static int s_marker_items_n[HK_MARKER_ITEMS];
static int s_marker_items_ok[HK_MARKER_ITEMS];
static int s_marker_item_logged[HK_MARKER_ITEMS];
static int s_marker_active = -1;   /* the item slot the tile draws, or -1 */
static int s_marker_ready;         /* atomic: a chosen copy is complete */
static int s_marker_logged;        /* the host road's one failure line */

/* Pick the first cached item, in order, and publish it. */
static void marker_publish(void)
{
    int i;
    s_marker_active = -1;
    for (i = 0; i < HK_MARKER_ITEMS; i++)
        if (s_marker_items_ok[i]) { s_marker_active = i; break; }
    if (s_marker_active >= 0)
        __atomic_store_n(&s_marker_ready, 1, __ATOMIC_RELEASE);
}

static int marker_published(void)
{
    return __atomic_load_n(&s_marker_ready, __ATOMIC_ACQUIRE)
        && s_marker_active >= 0;
}

void hk_marker_reset(void)
{
    __atomic_store_n(&s_marker_ready, 0, __ATOMIC_RELEASE);
    memset(s_marker_items_n, 0, sizeof s_marker_items_n);
    memset(s_marker_items_ok, 0, sizeof s_marker_items_ok);
    memset(s_marker_item_logged, 0, sizeof s_marker_item_logged);
    s_marker_active = -1;
    s_marker_logged = 0;
}

int hk_marker_ok(void) { return marker_published(); }

int hk_marker_tris(const float (**tris)[3][2])
{
    if (!marker_published()) return 0;
    if (tris) *tris = (const float (*)[3][2])s_marker_items[s_marker_active];
    return s_marker_items_n[s_marker_active];
}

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

/* The checks and the projection, shared by both roads in: validate the
 * meshes (host memory), drop the model's thin axis, fit the ring's
 * outer radius to 1 and write the projected triangles to dest. Returns
 * 1 and sets *dest_n on success; on failure returns 0 and st->fail says
 * why. st takes the counts either way. */
static int marker_project(const HkMarkerMesh *meshes, int nmesh,
                          float dest[][3][2], int *dest_n, HkMarkerStats *st)
{
    static float raw[HK_MARKER_MAX_TRIS][3][3];
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    float ext[3], cen[3];
    int n = 0, mi, thin, horiz, vert, i, k, a;
    float hsign, rad, w, h;

    if (!meshes || nmesh <= 0) {
        st->fail = "no marker model was read";
        return 0;
    }
    for (mi = 0; mi < nmesh; mi++) {
        const HkMarkerMesh *m = &meshes[mi];
        uint32_t cnt = m->indices ? m->icount : m->vcount, t, ntri;
        if (m->type == 0)
            ntri = cnt / 3;
        else if (m->type == 1)
            ntri = cnt >= 3 ? cnt - 2 : 0;
        else {
            st->fail = "the marker model has a primitive type the counter cannot walk";
            return 0;
        }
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
                if (!marker_vertex(m, ix[k], p[k])) {
                    st->fail = "the marker model holds a vertex that is not a finite position";
                    return 0;
                }
            /* a degenerate triangle carries no outline: skip it */
            {
                float ux = p[1][0] - p[0][0], uy = p[1][1] - p[0][1], uz = p[1][2] - p[0][2];
                float vx = p[2][0] - p[0][0], vy = p[2][1] - p[0][1], vz = p[2][2] - p[0][2];
                float cx = uy * vz - uz * vy, cy = uz * vx - ux * vz, cz = ux * vy - uy * vx;
                if (cx * cx + cy * cy + cz * cz < 1e-20f)
                    continue;
            }
            if (n >= HK_MARKER_MAX_TRIS) {
                st->fail = "the marker model has too many triangles";
                return 0;
            }
            for (k = 0; k < 3; k++) {
                for (a = 0; a < 3; a++) {
                    raw[n][k][a] = p[k][a];
                    if (p[k][a] < lo[a]) lo[a] = p[k][a];
                    if (p[k][a] > hi[a]) hi[a] = p[k][a];
                }
            }
            if (m->type == 0)
                st->tris_list++;
            else
                st->tris_strip++;
            st->tris++;
            n++;
        }
    }
    /* The extents go into the stats before any check, so a refused
     * model still logs its real size (0.2.34 logged 0, 0, 0 for every
     * item only because this came after the count check). */
    for (a = 0; a < 3; a++) {
        ext[a] = n ? hi[a] - lo[a] : 0.0f;
        cen[a] = n ? (hi[a] + lo[a]) * 0.5f : 0.0f;
        st->ext[a] = ext[a];
    }
    if (n <= 20) {
        st->fail = "the marker model has too few triangles to be a ring with a letter (a flat card that carries the marker as a picture?)";
        return 0;
    }
    /* The thin axis is the one the model's own bounds make smallest:
     * the marker is a flat ring, so that axis is its depth, whichever
     * axis it is. It is found here, never assumed. */
    thin = 0;
    if (ext[1] < ext[thin]) thin = 1;
    if (ext[2] < ext[thin]) thin = 2;
    st->thin = thin;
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
    if (w <= 0 || h <= 0) {
        st->fail = "the marker model has no outline";
        return 0;
    }
    /* A ring is flat: its depth is a small part of its width. The real
     * items 6 to 10 (0.2.35's [MARKER] lines) are two boxes of 12
     * triangles, 1.10 by 1.00 by 1.10, which pass the count and look
     * round from any side; they carry the marker as a picture on their
     * faces, so drawing their outline drew a square. Anything thicker
     * than a quarter of its width is not the ring, and the tile keeps
     * its own. */
    if (ext[thin] > 0.25f * (w > h ? w : h)) {
        st->fail = "the marker model is not flat (a box, not a ring: the marker is likely a picture on its faces)";
        return 0;
    }
    st->round_pct = 100.0f * (w < h ? w : h) / (w > h ? w : h);
    if (fabsf(w - h) > 0.05f * (w > h ? w : h)) {
        st->fail = "the marker model's outline is not round";
        return 0;
    }
    rad = (w > h ? w : h) * 0.5f;   /* the ring's outer radius becomes 1 */
    for (i = 0; i < n; i++)
        for (k = 0; k < 3; k++) {
            dest[i][k][0] = hsign * (raw[i][k][horiz] - cen[horiz]) / rad;
            dest[i][k][1] = (raw[i][k][vert] - cen[vert]) / rad;
        }
    /* A hash of the quantised outline: two items with the same shape
     * hash the same, so the [MARKER] lines can say whether the five
     * tag sizes share one marker. */
    {
        uint32_t hash = 2166136261u;
        for (i = 0; i < n; i++)
            for (k = 0; k < 3; k++) {
                int32_t qx = (int32_t)lrintf(dest[i][k][0] * 256.0f);
                int32_t qy = (int32_t)lrintf(dest[i][k][1] * 256.0f);
                hash = (hash ^ (uint32_t)qx) * 16777619u;
                hash = (hash ^ (uint32_t)qy) * 16777619u;
            }
        st->hash = hash;
    }
    *dest_n = n;
    return 1;
}

/* The host road: meshes already in host memory fill the first item's
 * copy, and a failure logs the one line the guest road's [MARKER]
 * lines replace there. */
int hk_marker_load(const HkMarkerMesh *meshes, int nmesh)
{
    HkMarkerStats st;
    memset(&st, 0, sizeof st);
    s_marker_items_ok[0] = 0;
    s_marker_items_n[0] = 0;
    if (!marker_project(meshes, nmesh, s_marker_items[0],
                        &s_marker_items_n[0], &st)) {
        if (!s_marker_logged) {
            fprintf(stderr, "[hudkit] graffiti marker: %s; the plain ring is drawn instead\n",
                    st.fail ? st.fail : "the marker model could not be read");
            s_marker_logged = 1;
        }
        marker_publish();
        return 0;
    }
    s_marker_items_ok[0] = 1;
    marker_publish();
    return 1;
}

/* The guest walk. A Misc item's model is a tree of 0x80-byte nodes:
 * the mesh at +0x00, the node's pivot (three floats) at +0x20, the
 * first child at +0x60 and the next sibling at +0x64 (matched
 * decompilation: FileManager::ReadMisc 0x2F7F0 and the RelocateModels
 * it runs, which has already run by the time the caller calls here, so
 * every pointer below is an absolute guest address). A mesh holds its
 * vertices at +0x00 and their count at +0x04, the vertex stride in
 * bytes at +0x0C (never assumed), its 16-bit indices at +0x10 and their
 * count at +0x14, and its primitive type at +0x18: 0 a triangle list, 1
 * a triangle strip, 2 a kind the counter skips. A vertex's position
 * heads the vertex.
 *
 * The block at +0x20 is NOT a 4x4 matrix: the game only ever uses its
 * first three floats, as a point. DrawMeshTreeAtKeys 0x5E9B0 moves to
 * it, applies the animation, moves back and stores the matrix; the mesh
 * draw (ProgressMeshDraw, and LoadMeshMatrix 0x47FF0 for the unanimated
 * draw) then moves to it once more. With no animation the parents'
 * moves cancel, so a mesh at rest sits at its vertices plus its OWN
 * node's point, not the sum down the tree. Reading the block as a
 * matrix collapsed every vertex to one point on the phone (0.2.34:
 * extents 0, 0, 0 for all five items), which is what this walk fixes.
 *
 * Every value is read through the caller's bounds-checked callback and
 * checked before use, and every count is capped; a read refused partway
 * fails the whole item, never a partial model. */
#define HK_MARKER_MAX_NODES 64
#define HK_MARKER_MAX_VERTS 8192
#define HK_MARKER_MAX_INDEX 8192

struct MarkerWalk {
    HkMarkerRead read;
    void *ctx;
    HkMarkerStats *st;
    const char *fail;
    int failed;
    int nmesh;
    uint32_t voff, ioff;
    HkMarkerMesh mesh[HK_MARKER_MAX_NODES];
    float verts[HK_MARKER_MAX_VERTS * 3];
    uint16_t idx[HK_MARKER_MAX_INDEX];
};

static void marker_mat_identity(float m[16])
{
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void marker_mat_point(const float m[16], const float p[3], float out[3])
{
    const float x = p[0], y = p[1], z = p[2];
    out[0] = x * m[0] + y * m[4] + z * m[8] + m[12];
    out[1] = x * m[1] + y * m[5] + z * m[9] + m[13];
    out[2] = x * m[2] + y * m[6] + z * m[10] + m[14];
}

static void marker_walk_fail(struct MarkerWalk *w, const char *why)
{
    if (!w->failed) {
        w->failed = 1;
        w->fail = why;
    }
}

static void marker_walk_mesh(struct MarkerWalk *w, uint32_t mesh, const float world[16])
{
    uint32_t hdr[7], verts, vcount, stride, idx, icount, type, j;
    if (w->failed)
        return;
    if (w->read(w->ctx, mesh, hdr, sizeof hdr)) {
        marker_walk_fail(w, "the marker model could not be read");
        return;
    }
    verts = hdr[0]; vcount = hdr[1]; stride = hdr[3];
    idx = hdr[4]; icount = hdr[5]; type = hdr[6];
    if (type == 2) {
        /* A kind the counter does not draw. It is counted as skipped,
         * in the triangles a fan would make of its indices. */
        uint32_t cnt = idx ? icount : vcount;
        w->st->tris_skipped += cnt >= 3 ? (int)cnt - 2 : 0;
        return;
    }
    if (type != 0 && type != 1) {
        marker_walk_fail(w, "the marker model has a primitive type the counter cannot walk");
        return;
    }
    if (!verts || vcount == 0 || vcount > HK_MARKER_MAX_VERTS - w->voff
        || stride < 12 || stride > 512 || (stride & 3)
        || (idx && (icount == 0 || icount > HK_MARKER_MAX_INDEX - w->ioff))) {
        marker_walk_fail(w, "the marker model's mesh does not read as a marker mesh");
        return;
    }
    for (j = 0; j < vcount; j++) {
        float p[3];
        if (w->read(w->ctx, verts + j * stride, p, 12)) {
            marker_walk_fail(w, "the marker model could not be read");
            return;
        }
        marker_mat_point(world, p, &w->verts[(w->voff + j) * 3]);
    }
    if (idx && w->read(w->ctx, idx, &w->idx[w->ioff], icount * 2u)) {
        marker_walk_fail(w, "the marker model could not be read");
        return;
    }
    w->mesh[w->nmesh].verts = &w->verts[w->voff * 3];
    w->mesh[w->nmesh].stride = 3;
    w->mesh[w->nmesh].vcount = vcount;
    w->mesh[w->nmesh].indices = idx ? &w->idx[w->ioff] : NULL;
    w->mesh[w->nmesh].icount = idx ? icount : vcount;
    w->mesh[w->nmesh].type = (int)type;
    w->nmesh++;
    w->st->meshes++;
    w->voff += vcount;
    if (idx)
        w->ioff += icount;
}

static void marker_walk_node(struct MarkerWalk *w, uint32_t node)
{
    while (node && !w->failed) {
        uint32_t words[26];   /* the node up to its sibling pointer */
        float pivot[3], at[16];
        uint32_t mesh, child, sibling;
        if (w->read(w->ctx, node, words, sizeof words)) {
            marker_walk_fail(w, "the marker model could not be read");
            return;
        }
        if (++w->st->nodes > HK_MARKER_MAX_NODES) {
            marker_walk_fail(w, "the marker model has too many nodes");
            return;
        }
        mesh = words[0];
        memcpy(pivot, &words[8], sizeof pivot);   /* the point at +0x20 */
        child = words[24];                        /* +0x60 */
        sibling = words[25];                      /* +0x64 */
        if (!isfinite(pivot[0]) || !isfinite(pivot[1]) || !isfinite(pivot[2])) {
            marker_walk_fail(w, "the marker model holds a node point that is not finite");
            return;
        }
        /* the node's own point only: the parents' moves cancel at rest */
        marker_mat_identity(at);
        at[12] = pivot[0];
        at[13] = pivot[1];
        at[14] = pivot[2];
        if (mesh)
            marker_walk_mesh(w, mesh, at);
        if (child)
            marker_walk_node(w, child);
        node = sibling;
    }
}

int hk_marker_load_guest(HkMarkerRead read, void *ctx, uint32_t model,
                         int item, HkMarkerStats *stats)
{
    static struct MarkerWalk walk;
    HkMarkerStats st;
    const int slot = item - HK_MARKER_FIRST_ITEM;
    int ok = 0;

    memset(&st, 0, sizeof st);
    if (slot < 0 || slot >= HK_MARKER_ITEMS) {
        if (stats) {
            memset(stats, 0, sizeof *stats);
            stats->fail = "no marker model was read";
        }
        return 0;
    }
    s_marker_items_ok[slot] = 0;
    s_marker_items_n[slot] = 0;
    if (!read || !model) {
        st.fail = "no marker model was read";
    } else {
        memset(&walk, 0, sizeof walk);
        walk.read = read;
        walk.ctx = ctx;
        walk.st = &st;
        marker_walk_node(&walk, model);
        if (walk.failed)
            st.fail = walk.fail;
        else if (!walk.nmesh)
            st.fail = "the marker model holds no meshes";
        else
            ok = marker_project(walk.mesh, walk.nmesh, s_marker_items[slot],
                                &s_marker_items_n[slot], &st);
    }
    if (ok) {
        s_marker_items_ok[slot] = 1;
        marker_publish();
    }
    if (!s_marker_item_logged[slot]) {
        char tail[128];
        s_marker_item_logged[slot] = 1;
        if (ok && s_marker_active == slot)
            snprintf(tail, sizeof tail, "used");
        else if (ok)
            snprintf(tail, sizeof tail, "fallback (passed, but item %d is used)",
                     HK_MARKER_FIRST_ITEM + s_marker_active);
        else
            snprintf(tail, sizeof tail, "fallback (%s)",
                     st.fail ? st.fail : "the marker model could not be read");
        fprintf(stderr,
                "[MARKER] item %d: nodes %d, meshes %d, tris %d (list %d, strip %d, skipped %d), "
                "extents %.2f %.2f %.2f, thin axis %d, round %.0f%%, shape hash %08x -> %s\n",
                item, st.nodes, st.meshes, st.tris, st.tris_list, st.tris_strip,
                st.tris_skipped, (double)st.ext[0], (double)st.ext[1], (double)st.ext[2],
                st.thin, (double)st.round_pct, st.hash, tail);
    }
    if (stats)
        *stats = st;
    return ok;
}

/* ---- The marker as a picture ----------------------------------------------
 * The real marker models (Misc items 6 to 10) are two small boxes that
 * carry the marker as a texture on their faces (0.2.35's [MARKER] lines:
 * drawMode 5, two part texture keys per item), so their outline is no
 * use. hk_marker_load_picture reads the item's texture instead, from the
 * texture record the Misc file holds for its key, while the file is
 * still in memory, and turns its first level into a mask, the mask into
 * rectangles, and the rectangles into the item's cached triangles.
 *
 * A texture record (matched decompilation: CTextureSlots::ParseTexture
 * 0x6E1C0 and CMGameGL::LoadTexture's level loader 0x14EF20): the key at
 * +0x00, then a texture description at +0x10 whose width and height are
 * 16-bit at +0x14 and +0x16, flags at +0x18 and level count at +0x1C,
 * and the texels at +0x20, already in the layout the GPU takes (the
 * game copies them as they are). The flags' low four bits are the
 * format: 1 X1R5G5B5, 2 R5G6B5, 3 A1R5G5B5, 4 A4R4G4B4, 5 X8R8G8B8,
 * 6 A8R8G8B8, 15 eight-bit. Bits 0x1C0300 mean block compressed: DXT1
 * when only 0x100 is set and the format is not 4 or 6, DXT3 for 0x100
 * with format 4 or 6 and for 0x200 or 0x40000, DXT5 for 0x80000 or
 * 0x100000. Uncompressed texels are swizzled unless 0x30000 is set.
 * Textures are square with power-of-two sides.
 *
 * Nothing of the picture is in this file or its tests: the kit only ever
 * sees the player's copy, as with the model. */

#define HK_PIC_MAX_SIDE 256
#define HK_PIC_GRID 48

/* The Xbox swizzle of a square texture: the address bits deal out to
 * x and y in turn, x first. */
static uint32_t pic_swizzle(uint32_t x, uint32_t y, uint32_t side)
{
    uint32_t off = 0, bit = 0, m;
    for (m = 1; m < side; m <<= 1) {
        if (x & m) off |= 1u << bit;
        bit++;
        if (y & m) off |= 1u << bit;
        bit++;
    }
    return off;
}

static void pic_565(uint16_t c, int rgb[3])
{
    rgb[0] = ((c >> 11) & 31) * 255 / 31;
    rgb[1] = ((c >> 5) & 63) * 255 / 63;
    rgb[2] = (c & 31) * 255 / 31;
}

/* One 4x4 DXT colour block at b into alpha (0 or 255, DXT1 punch-through
 * only when one_bit) and luminance. */
static void pic_dxt_colour(const uint8_t *b, int one_bit, uint8_t a[16], uint8_t l[16])
{
    uint16_t c0 = (uint16_t)(b[0] | b[1] << 8), c1 = (uint16_t)(b[2] | b[3] << 8);
    uint32_t bits = (uint32_t)b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
    int p[4][3], i, k;
    pic_565(c0, p[0]);
    pic_565(c1, p[1]);
    for (k = 0; k < 3; k++) {
        if (c0 > c1 || !one_bit) {
            p[2][k] = (2 * p[0][k] + p[1][k]) / 3;
            p[3][k] = (p[0][k] + 2 * p[1][k]) / 3;
        } else {
            p[2][k] = (p[0][k] + p[1][k]) / 2;
            p[3][k] = 0;
        }
    }
    for (i = 0; i < 16; i++) {
        int s = (bits >> (2 * i)) & 3;
        l[i] = (uint8_t)((p[s][0] * 3 + p[s][1] * 6 + p[s][2]) / 10);
        a[i] = (one_bit && c0 <= c1 && s == 3) ? 0 : 255;
    }
}

/* DXT5's alpha block at b. */
static void pic_dxt5_alpha(const uint8_t *b, uint8_t a[16])
{
    int a0 = b[0], a1 = b[1], v[8], i;
    uint64_t bits = 0;
    for (i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
    v[0] = a0; v[1] = a1;
    if (a0 > a1) {
        for (i = 1; i < 7; i++) v[i + 1] = ((7 - i) * a0 + i * a1) / 7;
    } else {
        for (i = 1; i < 5; i++) v[i + 1] = ((5 - i) * a0 + i * a1) / 5;
        v[6] = 0; v[7] = 255;
    }
    for (i = 0; i < 16; i++) a[i] = (uint8_t)v[(bits >> (3 * i)) & 7];
}

/* Decode level 0 of a side x side texture in data into alpha and
 * luminance, row-major. Returns 0 for a format it does not know. */
static int pic_decode(const uint8_t *data, uint32_t side, uint32_t flags,
                      uint8_t *alpha, uint8_t *luma, int *has_alpha)
{
    uint32_t fmt = flags & 0xF, x, y;
    if (flags & 0x1C0300) {
        int kind;                     /* 1 DXT1, 3 DXT3, 5 DXT5 */
        uint32_t bx, by, bs;
        if (flags & 0x100) kind = (fmt == 4 || fmt == 6) ? 3 : 1;
        else if (flags & (0x200 | 0x40000)) kind = 3;
        else kind = 5;
        if (kind != 1 && fmt != 4 && fmt != 6)
            return 0;
        bs = kind == 1 ? 8 : 16;
        *has_alpha = 1;      /* DXT1 can punch texels out; the spread test decides */
        for (by = 0; by < side / 4; by++)
            for (bx = 0; bx < side / 4; bx++) {
                const uint8_t *b = data + (by * (side / 4) + bx) * bs;
                uint8_t a[16], l[16], ea[16];
                int i;
                pic_dxt_colour(b + (kind == 1 ? 0 : 8), kind == 1, a, l);
                if (kind == 3)
                    for (i = 0; i < 16; i++)
                        ea[i] = (uint8_t)(((b[i / 2] >> (4 * (i & 1))) & 15) * 17);
                else if (kind == 5)
                    pic_dxt5_alpha(b, ea);
                for (i = 0; i < 16; i++) {
                    uint32_t px = bx * 4 + (uint32_t)(i & 3), py = by * 4 + (uint32_t)(i >> 2);
                    alpha[py * side + px] = kind == 1 ? a[i] : ea[i];
                    luma[py * side + px] = l[i];
                }
            }
        return 1;
    }
    if (!((fmt >= 1 && fmt <= 6) || fmt == 15))
        return 0;
    *has_alpha = fmt == 3 || fmt == 4 || fmt == 6;
    for (y = 0; y < side; y++)
        for (x = 0; x < side; x++) {
            uint32_t i = (flags & 0x30000) ? y * side + x : pic_swizzle(x, y, side);
            uint8_t *o = alpha + y * side + x, *lo = luma + y * side + x;
            int r, g, bb, a = 255;
            if (fmt == 15) {
                *o = 255;
                *lo = data[i];
                continue;
            }
            if (fmt >= 5) {
                const uint8_t *p = data + i * 4;    /* B, G, R, A in memory */
                bb = p[0]; g = p[1]; r = p[2];
                if (fmt == 6) a = p[3];
            } else {
                uint16_t c = (uint16_t)(data[i * 2] | data[i * 2 + 1] << 8);
                if (fmt == 2) {
                    int rgb[3];
                    pic_565(c, rgb);
                    r = rgb[0]; g = rgb[1]; bb = rgb[2];
                } else if (fmt == 4) {
                    a = ((c >> 12) & 15) * 17;
                    r = ((c >> 8) & 15) * 17; g = ((c >> 4) & 15) * 17; bb = (c & 15) * 17;
                } else {
                    if (fmt == 3) a = (c & 0x8000) ? 255 : 0;
                    r = ((c >> 10) & 31) * 255 / 31; g = ((c >> 5) & 31) * 255 / 31; bb = (c & 31) * 255 / 31;
                }
            }
            *o = (uint8_t)a;
            *lo = (uint8_t)((r * 3 + g * 6 + bb) / 10);
        }
    return 1;
}

/* Otsu's threshold over a histogram of n values. */
static int pic_otsu(const uint8_t *v, uint32_t n)
{
    uint32_t hist[256], i;
    double sum = 0, sumb = 0, wb = 0, best = -1;
    int t, pick = 128;
    memset(hist, 0, sizeof hist);
    for (i = 0; i < n; i++) { hist[v[i]]++; sum += v[i]; }
    for (t = 0; t < 256; t++) {
        double wf, mb, mf, between;
        wb += hist[t];
        if (wb == 0) continue;
        wf = n - wb;
        if (wf == 0) break;
        sumb += (double)t * hist[t];
        mb = sumb / wb;
        mf = (sum - sumb) / wf;
        between = wb * wf * (mb - mf) * (mb - mf);
        if (between > best) { best = between; pick = t; }
    }
    return pick;
}

int hk_marker_load_picture(HkMarkerRead read, void *ctx, uint32_t record,
                           int item, HkMarkerPicStats *stats)
{
    static uint8_t data[HK_PIC_MAX_SIDE * HK_PIC_MAX_SIDE * 4];
    static uint8_t alpha[HK_PIC_MAX_SIDE * HK_PIC_MAX_SIDE];
    static uint8_t luma[HK_PIC_MAX_SIDE * HK_PIC_MAX_SIDE];
    static uint8_t fg[HK_PIC_MAX_SIDE * HK_PIC_MAX_SIDE];
    static uint8_t grid[HK_PIC_GRID][HK_PIC_GRID];
    const int slot = item - HK_MARKER_FIRST_ITEM;
    HkMarkerPicStats st;
    uint8_t hdr[0x20];
    uint32_t side, flags, size, fmt, i, x, y;
    int has_alpha = 0, g, ok = 0;
    float (*dest)[3][2];

    memset(&st, 0, sizeof st);
    if (slot < 0 || slot >= HK_MARKER_ITEMS || !read || !record) {
        st.fail = "no texture record for the marker";
        goto out;
    }
    s_marker_items_ok[slot] = 0;
    s_marker_items_n[slot] = 0;
    if (read(ctx, record, hdr, sizeof hdr)) {
        st.fail = "the texture record could not be read";
        goto out;
    }
    memcpy(&st.key, hdr, 4);
    side = (uint32_t)(hdr[0x14] | hdr[0x15] << 8);
    memcpy(&flags, hdr + 0x18, 4);
    st.side = side;
    st.flags = flags;
    fmt = flags & 0xF;
    {
        uint32_t h = (uint32_t)(hdr[0x16] | hdr[0x17] << 8);
        if (side < 8 || side > HK_PIC_MAX_SIDE || (side & (side - 1)) || (h && h != side)) {
            st.fail = "the texture is not a square power-of-two picture of 8 to 256 texels";
            goto out;
        }
    }
    if (flags & 0x8000) {
        st.fail = "the texture is a volume texture";
        goto out;
    }
    if (flags & 0x1C0300)
        size = side * side / 16 * ((fmt == 4 || fmt == 6) ? 16 : 8);
    else
        size = side * side * (fmt == 15 ? 1 : (fmt >= 5 && fmt <= 6) ? 4 : 2);
    if (read(ctx, record + 0x20, data, size)) {
        st.fail = "the texture's texels could not be read";
        goto out;
    }
    if (!pic_decode(data, side, flags, alpha, luma, &has_alpha)) {
        st.fail = "the texture's format is not one the kit reads";
        goto out;
    }
    /* The mask: alpha where the texture has a working alpha channel,
     * else luminance split at Otsu's threshold. Either way the side
     * that holds more of the picture's border is the background. */
    {
        const uint8_t *src = alpha;
        uint32_t n = side * side, lo = 255, hi = 0, border_on = 0, border = 0;
        int t;
        if (has_alpha)
            for (i = 0; i < n; i++) {
                if (alpha[i] < lo) lo = alpha[i];
                if (alpha[i] > hi) hi = alpha[i];
            }
        st.used_alpha = has_alpha && lo < 64 && hi > 192;
        if (!st.used_alpha)
            src = luma;
        t = st.used_alpha ? 128 : pic_otsu(luma, n);
        for (i = 0; i < n; i++)
            fg[i] = st.used_alpha ? src[i] >= t : src[i] > t;
        for (i = 0; i < side; i++) {
            border_on += fg[i] + fg[(side - 1) * side + i] + fg[i * side] + fg[i * side + side - 1];
            border += 4;
        }
        if (!st.used_alpha && border_on * 2 > border)
            for (i = 0; i < n; i++) fg[i] = !fg[i];
        for (i = 0; i < n; i++) st.coverage_pct += fg[i];
        st.coverage_pct = st.coverage_pct * 100 / (int)n;
    }
    if (st.coverage_pct < 3 || st.coverage_pct > 90) {
        st.fail = "the texture's mask is nearly empty or nearly full (no marker shape in it)";
        goto out;
    }
    /* Down to a grid of at most HK_PIC_GRID cells a side, a cell on when
     * half its texels are. */
    g = side < HK_PIC_GRID ? (int)side : HK_PIC_GRID;
    st.grid = g;
    {
        int gx, gy;
        for (gy = 0; gy < g; gy++)
            for (gx = 0; gx < g; gx++) {
                uint32_t x0 = (uint32_t)gx * side / (uint32_t)g, x1 = (uint32_t)(gx + 1) * side / (uint32_t)g;
                uint32_t y0 = (uint32_t)gy * side / (uint32_t)g, y1 = (uint32_t)(gy + 1) * side / (uint32_t)g;
                uint32_t on = 0, all = 0;
                for (y = y0; y < y1; y++)
                    for (x = x0; x < x1; x++) { on += fg[y * side + x]; all++; }
                grid[gy][gx] = on * 2 >= all;
            }
    }
    /* Rectangles: each row's runs, merged down while the row below has
     * the same run; then fitted so the larger side of the mask's bounds
     * spans -1..1. */
    {
        int gx, gy, minx = g, miny = g, maxx = -1, maxy = -1, n = 0;
        static uint8_t used[HK_PIC_GRID][HK_PIC_GRID];
        float span, cxm, cym;
        memset(used, 0, sizeof used);
        for (gy = 0; gy < g; gy++)
            for (gx = 0; gx < g; gx++)
                if (grid[gy][gx]) {
                    if (gx < minx) minx = gx;
                    if (gx > maxx) maxx = gx;
                    if (gy < miny) miny = gy;
                    if (gy > maxy) maxy = gy;
                }
        span = (float)((maxx - minx > maxy - miny ? maxx - minx : maxy - miny) + 1);
        cxm = (minx + maxx + 1) * 0.5f;
        cym = (miny + maxy + 1) * 0.5f;
        dest = s_marker_items[slot];
        for (gy = 0; gy < g; gy++) {
            gx = 0;
            while (gx < g) {
                int x0, x1, y1, k;
                float fx0, fx1, fy0, fy1;
                if (!grid[gy][gx] || used[gy][gx]) { gx++; continue; }
                x0 = gx;
                while (gx < g && grid[gy][gx] && !used[gy][gx]) gx++;
                x1 = gx;                          /* run [x0, x1) */
                y1 = gy + 1;
                while (y1 < g) {
                    int same = (x0 == 0 || !grid[y1][x0 - 1]) && (x1 == g || !grid[y1][x1]);
                    for (k = x0; same && k < x1; k++)
                        if (!grid[y1][k] || used[y1][k]) same = 0;
                    if (!same) break;
                    y1++;
                }
                for (k = gy; k < y1; k++) memset(&used[k][x0], 1, (size_t)(x1 - x0));
                if (n + 2 > HK_MARKER_MAX_TRIS) {
                    st.fail = "the texture's mask needs too many triangles";
                    goto out;
                }
                fx0 = (x0 - cxm) * 2.0f / span; fx1 = (x1 - cxm) * 2.0f / span;
                fy0 = (cym - gy) * 2.0f / span; fy1 = (cym - y1) * 2.0f / span;
                dest[n][0][0] = fx0; dest[n][0][1] = fy0;
                dest[n][1][0] = fx1; dest[n][1][1] = fy0;
                dest[n][2][0] = fx1; dest[n][2][1] = fy1;
                n++;
                dest[n][0][0] = fx0; dest[n][0][1] = fy0;
                dest[n][1][0] = fx1; dest[n][1][1] = fy1;
                dest[n][2][0] = fx0; dest[n][2][1] = fy1;
                n++;
                st.rects++;
            }
        }
        if (n == 0) {
            /* Thin or scattered marks can pass the coverage test and still
             * leave no cell half on: an empty copy would draw nothing where
             * the ring belongs, so the tile keeps its ring. */
            st.fail = "the texture's mask is empty once cut to the grid";
            goto out;
        }
        st.tris = n;
        s_marker_items_n[slot] = n;
        {
            uint32_t hash = 2166136261u;
            for (gy = 0; gy < g; gy++)
                for (gx = 0; gx < g; gx++) hash = (hash ^ grid[gy][gx]) * 16777619u;
            st.hash = hash;
        }
    }
    ok = 1;
    s_marker_items_ok[slot] = 1;
    marker_publish();
out:
    if (slot >= 0 && slot < HK_MARKER_ITEMS) {
        static const char *const fmts[16] = { "?", "X1R5G5B5", "R5G6B5", "A1R5G5B5", "A4R4G4B4",
                                              "X8R8G8B8", "A8R8G8B8", "?", "?", "?", "?", "?",
                                              "?", "?", "?", "8-bit" };
        fprintf(stderr,
                "[MARKER] item %d picture %08X: %ux%u %s%s%s, mask from %s, %d%% covered, "
                "grid %d, %d rectangles, %d tris, mask hash %08x -> %s%s%s\n",
                item, st.key, st.side, st.side, fmts[st.flags & 0xF],
                (st.flags & 0x1C0300) ? " block-compressed" : "",
                (st.flags & 0x1C0300) ? "" : (st.flags & 0x30000) ? " linear" : " swizzled",
                st.used_alpha ? "alpha" : "luminance", st.coverage_pct, st.grid, st.rects,
                st.tris, st.hash, ok ? (s_marker_active == slot ? "used" : "passed") : "fallback (",
                ok ? "" : (st.fail ? st.fail : "?"), ok ? "" : ")");
    }
    if (stats)
        *stats = st;
    return ok;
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
    const float (*tris)[3][2];
    int i, k, n;
    if (s_marker_active < 0)
        return;
    tris = s_marker_items[s_marker_active];
    n = s_marker_items_n[s_marker_active];
    for (i = 0; i < n; i++) {
        float x[3], y[3];
        uint32_t c[3];
        for (k = 0; k < 3; k++) {
            x[k] = cx + tris[i][k][0] * r;
            y[k] = cy - tris[i][k][1] * r;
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
        (void)k;
        if (ink)
            hk_drip(b, x, y0, y1 - y0 + 0.8f * wdt, wdt, grow, C_INK, C_INK);
        else
            hk_drip(b, x, y0, y1 - y0 + 0.8f * wdt, wdt, 0, marker_col(y0, cy, r), marker_col(y1 + 0.8f * wdt, cy, r));
    }
}

/* The tile's symbol at (x, top) with tile size ts: the marker (or the
 * plain ring) in yellow with its three runs, ink-keylined, no tile
 * behind it. */
static void tags_marker(HkBuf *b, float x, float top, float ts)
{
    const float cx = x + 0.53f * ts, cy = top + 0.40f * ts, r = 0.545f * ts;
    const float grow = 0.06f * ts;
    const int have = marker_published();
    if (have)
        marker_tris(b, cx, cy, r + grow, 1);
    else
        marker_ring(b, cx, cy, r + grow, 0.86f * r - grow > 0 ? 0.86f * r - grow : 0, 1);
    marker_runs(b, cx, cy, r, 1, grow);
    if (have)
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
static float deck_tags_pair(const HkState *s, char *pair, size_t n, float ds)
{
    snprintf(pair, n, "%d/%d", s->tags_done < 0 ? 0 : s->tags_done,
             s->tags_total < 0 ? 0 : s->tags_total);
    return text_width(pair, ds);
}

static void deck_tags(HkBuf *b, const HkState *s, float w, float u)
{
    char pair[24];
    const float R = w - EDGE * u - s->tags_aside, y0 = (9 + 73 + 7) * u, ph = 25 * u, ts = 18 * u;
    const float ds = 14 * u, bw = 46 * u, bh = 5 * u, mid = y0 + ph / 2;
    const int all = s->tags_total > 0 && s->tags_done >= s->tags_total;
    float fw, L, x, ty, f;
    int n0;
    fw = deck_tags_pair(s, pair, sizeof pair, ds);
    L = R - (TAGS_REST * u + fw);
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

/* Things sprayed that aren't the area's tags (the police in a fight, say): a
 * strip of tape under the tags' plate, for as long as the game has its own
 * up. It says what is true of all of them and no more, since the game's count
 * doesn't say what it counts. */
static void deck_sprayed(HkBuf *b, const HkState *s, float w, float u)
{
    char line[32];
    const HkDeckAnim *an = s->anim;
    const float lh = 10 * u, R = w - EDGE * u - s->tags_aside + 3 * u, y = (9 + 73 + 7 + 25 + 9) * u;
    const int n0 = b->n;
    float wide;
    snprintf(line, sizeof line, "SPRAYED %d/%d", s->sprayed, s->sprayed_total);
    wide = text_width(line, lh) + 16 * u;
    hk_tape_label(b, line, R - wide, y, lh, u, 67, 0.02f, 0);
    if (an && an->sprayed_age < DK_POP_S)
        scale_since(b, n0, R - wide / 2, y + 9 * u, 0.7f + 0.3f * ease_back(an->sprayed_age / DK_POP_S));
    fade_since(b, n0, s->sprayed_in);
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

/* ---- Masking tape for names (Dec 24, 2026; the owner's pick) -------------
 * The area's name, and the menu's section heads, written in ink on a
 * strip of masking tape, in place of the black leaning strip. */
#define C_TAPE_T   RGBA(240, 232, 206, 246)
#define C_TAPE_B   RGBA(222, 210, 178, 246)

/* A strip of masking tape, x..x+w by y..y+h, with torn ends: each end is
 * a ragged line from the fixed hash, so a strip keeps its tear from
 * frame to frame. A faint shadow sits under it. */
static void masking_tape(HkBuf *b, float x, float y, float w, float h, float u, int seed)
{
    const int teeth = 5;
    float lx[6], rx[6], ys[6];
    int i;
    for (i = 0; i <= teeth; i++) {
        ys[i] = y + h * i / teeth;
        lx[i] = x + (hrand(i, seed) - 0.5f) * 3.2f * u;
        rx[i] = x + w + (hrand(i, seed + 5) - 0.5f) * 3.2f * u;
    }
    for (i = 0; i < teeth; i++) {
        float q[8] = { lx[i] + 1.6f * u, ys[i] + 1.8f * u, rx[i] + 1.6f * u, ys[i] + 1.8f * u,
                       rx[i + 1] + 1.6f * u, ys[i + 1] + 1.8f * u, lx[i + 1] + 1.6f * u, ys[i + 1] + 1.8f * u };
        hk_quad(b, q, RGBA(0, 0, 0, 70), RGBA(0, 0, 0, 70));
    }
    for (i = 0; i < teeth; i++) {
        float q[8] = { lx[i], ys[i], rx[i], ys[i], rx[i + 1], ys[i + 1], lx[i + 1], ys[i + 1] };
        float f0 = (float)i / teeth, f1 = (float)(i + 1) / teeth;
        hk_quad(b, q, mix(C_TAPE_T, C_TAPE_B, f0), mix(C_TAPE_T, C_TAPE_B, f1));
    }
    /* the tape's own grain: two faint lines along it */
    rect(b, x + 2 * u, y + h * 0.30f, x + w - 2 * u, y + h * 0.30f + 0.5f * u, RGBA(200, 186, 150, 120), RGBA(200, 186, 150, 120));
    rect(b, x + 2 * u, y + h * 0.74f, x + w - 2 * u, y + h * 0.74f + 0.5f * u, RGBA(200, 186, 150, 120), RGBA(200, 186, 150, 120));
}

/* The area's name, bottom left, written on a strip of masking tape
 * stuck on a little crooked. */
/* The flip phone stands on some of x0 to x1. */
static int under_phone(const HkState *s, float x0, float x1)
{
    return s->phone_x1 > s->phone_x0 && x0 < s->phone_x1 && x1 > s->phone_x0;
}

void hk_deck_aside(const HkState *s, float w, float h, float *tags, float *speed)
{
    const float u = h / 480.0f, R = w - EDGE * u, to = s->phone_x0 - 5 * u;
    char pair[24];
    const float wide[2] = { TAGS_REST * u + deck_tags_pair(s, pair, sizeof pair, 14 * u), SPEED_W * u };
    float *const out[2] = { tags, speed };
    int i;
    for (i = 0; i < 2; i++)
        *out[i] = under_phone(s, R - wide[i], R) && to - wide[i] > w * 0.5f ? R - to : 0;
}

/* How far left a corner strip stands for a talk box: its own width and the
 * margin it keeps, so a strip of any length is wholly past the edge. */
static float corner_aside(const HkState *s, float wide, float u)
{
    const float t = s->anim ? s->anim->corner_away : s->corner_busy ? 1 : 0;
    return t > 0 ? ease_out(t) * (EDGE * u + wide + 8 * u) : 0;
}

static void deck_area(HkBuf *b, const HkState *s, float h, float u)
{
    const float lh = 9 * u, th = 17 * u, y = h - 38 * u, x = EDGE * u;
    const float lw = text_width(s->area, lh);
    const int n0 = b->n;
    if (under_phone(s, x - 3 * u, x + lw + 19 * u)) return;
    masking_tape(b, x - 3 * u, y, lw + 22 * u, th, u, 31);
    label(b, s->area, x + 8 * u, y + (th - lh) / 2, lh, C_INK);
    rotate_since(b, n0, x + lw / 2, y + th / 2, -0.03f);
    move_since(b, n0, -corner_aside(s, lw + 22 * u, u), 0);
}

/* The mission's line, on tape of its own above the area's name (or in its
 * place with no name up), the cyan marker line along it because it points
 * to a place. Up to half the picture wide; a longer one goes on over a
 * second strip, smaller if it must, and past that is cut at a word. */
static void deck_mission(HkBuf *b, const HkState *s, float w, float h, float u)
{
    const float room = w * 0.5f, x = EDGE * u - 3 * u;
    const int named = s->show_area && s->area[0];
    char row[2][sizeof s->mission + 4];
    float size = 8.5f * u;
    int n = 0, pass;
    for (pass = 0; pass < 2; pass++, size = 7 * u) {
        const char *p = s->mission;
        for (n = 0; n < 2 && *p; n++) {
            size_t end = 0, k;
            for (k = 1; ; k++) {            /* the most whole words that fit */
                if (p[k] && p[k] != ' ') continue;
                memcpy(row[n], p, k); row[n][k] = 0;
                if (text_width(row[n], size) > room) break;
                end = k;
                if (!p[k]) break;
            }
            if (!end) end = strcspn(p, " ");    /* one word wider than the room */
            memcpy(row[n], p, end); row[n][end] = 0;
            p += end;
            while (*p == ' ') p++;
        }
        if (!*p) break;
        if (pass == 1) strcat(row[1], "...");
    }
    if (n) {
        const float th = size + 8 * u, gap = 1.5f * u;
        const HkDeckAnim *an = s->anim;
        const int n0 = b->n;
        float y = h - (named ? 41 : 21) * u - n * (th + gap), wide = 0;
        int k, left = s->mission_typed > 0 ? s->mission_typed : (int)sizeof s->mission;
        for (k = 0; k < n; k++) {
            const float to = k * 5 * u + text_width(row[k], size) + 16 * u;
            if (under_phone(s, x, x + to)) return;
            if (to > wide) wide = to;
        }
        for (k = 0; k < n && left > 0; k++, y += th + gap) {
            const int len = (int)strlen(row[k]);
            if (left < len) {               /* the game is still typing it: the tape for what is up */
                row[k][left] = 0;
                while (left && row[k][left - 1] == ' ') row[k][--left] = 0;
                if (!left) break;
                left = 0;
            } else left -= len + 1;         /* and the space the row ends at */
            hk_tape_label(b, row[k], x + k * 5 * u, y, size, u, 43 + 6 * k, k ? 0.008f : -0.012f,
                          k == n - 1 || left <= 0);
        }
        move_since(b, n0, -corner_aside(s, wide, u), 0);
        if (an && an->strip_age < DK_ASIDE_S)
            move_since(b, n0, -(1 - ease_out(an->strip_age / DK_ASIDE_S)) * (EDGE * u + wide + 8 * u), 0);
    }
}

/* The mission's line across the middle of the frame, a touch below
 * centre (lowered on the owner's word, Dec 26, 2026), on a wide strip
 * of the same masking tape as the corner strip's, with the yellow
 * MISSION chip
 * on its top edge (mockup A v3's composition; the owner's tape slap,
 * Dec 26, 2026). It slaps on when the line appears or changes: thrown
 * in tilted from up-left, gathering speed, it lands hard a touch past
 * home, spreads under the slap and snaps through level as it sticks,
 * all of it inside a few frames. It holds, then slides up and fades. The corner strip keeps the line
 * for as long as the mission runs. The text is the anim's own copy of
 * the line, so the banner can finish leaving after the mission ends.
 * With no anim there is no banner. Returns the vertices written.
 * (Drawn a touch smaller since the owner's first hands-on with it,
 * Dec 26, 2026: the same banner at about seven eighths the size.) */
static int deck_banner(HkBuf *b, const HkState *s, float w, float u)
{
    const HkDeckAnim *an = s->anim;
    const int start = b->n;
    const float out_at = DK_BANNER_IN_S + DK_BANNER_HOLD_S, total = out_at + DK_BANNER_OUT_S;
    const float pad = 21 * u, room = w * 0.92f;
    char row[2][sizeof s->mission + 4];
    float size = 19.5f * u, tw = 0, th, x, y = 0, dx = 0, dy = 0, ang = -0.015f, alpha = 1, scl = 1;
    int n = 0, pass, n0;
    if (!an || !an->banner_line[0] || an->banner_age >= total) return 0;
    /* the line at full size if it fits, shrunk to the room if not, and
     * over two rows past that (the corner strip's own way with it) */
    for (pass = 0; pass < 2 && !n; pass++, size = 13 * u) {
        const char *p = an->banner_line;
        int rows = 0;
        tw = 0;
        while (rows < 2 && *p) {
            size_t end = 0, k;
            for (k = 1; ; k++) {            /* the most whole words that fit */
                if (p[k] && p[k] != ' ') continue;
                memcpy(row[rows], p, k); row[rows][k] = 0;
                if (text_width(row[rows], size) > room - 2 * pad) break;
                end = k;
                if (!p[k]) break;
            }
            if (!end) end = strcspn(p, " ");    /* one word wider than the room */
            memcpy(row[rows], p, end); row[rows][end] = 0;
            if (text_width(row[rows], size) > tw) tw = text_width(row[rows], size);
            rows++;
            p += end;
            while (*p == ' ') p++;
        }
        if (!*p) n = rows;
        else if (pass == 1) {
            float w1;
            n = 2;
            strcat(row[1], "...");
            w1 = text_width(row[1], size);
            if (w1 > tw) tw = w1;
        }
    }
    if (!n) return 0;
    th = n * size + (n - 1) * 5 * u + 17 * u;
    /* settled around the frame's vertical middle, a touch below it:
     * the frame stands 480u tall by the kit's own measure (u = h/480),
     * and the middle is clear of the score at the top and of the
     * corner strip and combo tape at the bottom */
    y = (480.0f * u - th) / 2 + 20.0f * u;
    x = (w - (tw + 2 * pad)) / 2;
    n0 = b->n;
    masking_tape(b, x, y, tw + 2 * pad, th, u, 79);
    /* the cyan marker line along the lower edge, as on the mission's
     * corner strip: the line points to a place */
    rect(b, x + 3 * u, y + th - 3.2f * u, x + tw + 2 * pad - 4 * u, y + th - 2 * u, C_CYAN_T, C_CYAN_B);
    {
        const float block = n * size + (n - 1) * 5 * u;
        float ty = y + (th - block) / 2 - 0.6f * u;
        int k;
        for (k = 0; k < n; k++, ty += size + 5 * u)
            label(b, row[k], x + (tw + 2 * pad - text_width(row[k], size)) / 2, ty, size, C_INK);
    }
    /* the chip: yellow with an ink keyline, MISSION in block capitals,
     * straddling the tape's top edge at the left (the sheet's label) */
    {
        const float cs = 8.5f * u, cw = text_width("MISSION", cs) + 11.5f * u, ch = 14.5f * u;
        const float cx = x + 13 * u, cy = y - 5.5f * u;
        rect(b, cx + 2 * u, cy + 2.5f * u, cx + cw + 2 * u, cy + ch + 2.5f * u, C_SHADOW, C_SHADOW);
        rect(b, cx - 1.3f * u, cy - 1.3f * u, cx + cw + 1.3f * u, cy + ch + 1.3f * u, C_INK, C_INK);
        rect(b, cx, cy, cx + cw, cy + ch, C_YEL_T, C_YEL_B);
        label(b, "MISSION", cx + (cw - text_width("MISSION", cs)) / 2, cy + (ch - cs) / 2, cs, C_INK);
    }
    if (an->banner_age < DK_BANNER_HIT_S) {
        /* the flight: thrown in from up-left, gathering speed the whole
         * way, so it reaches the screen at full pace and sticks, instead
         * of easing in like it was placed there */
        const float q = an->banner_age / DK_BANNER_HIT_S, e = q * q;
        dx = -64 * u * (1 - e);
        dy = -42 * u * (1 - e);
        ang = -0.065f - 0.21f * (1 - e);
        scl = 1.18f - 0.18f * e;
    } else if (an->banner_age < DK_BANNER_IN_S) {
        /* the stick: planted a hair past home along its travel, spread
         * by the slap, the angle snapping through level and back, and
         * every bit of it spent inside a few frames */
        const float r = (an->banner_age - DK_BANNER_HIT_S) / (DK_BANNER_IN_S - DK_BANNER_HIT_S);
        const float press = sinf(r * 3.14159265f) * (1 - r);
        dx = 6 * u * press;
        dy = 7 * u * press;
        ang = -0.015f - 0.05f * (1 - r) * (1 - r) * (1 - r) + 0.05f * press;
        scl = 1 + 0.13f * sinf(r * 3.14159265f) * (1 - 0.35f * r);
    } else if (an->banner_age >= out_at) {
        const float f = (an->banner_age - out_at) / DK_BANNER_OUT_S;
        dy = -34 * u * ease_out(f);
        ang = -0.015f - 0.05f * f;
        alpha = 1 - f;
    }
    move_since(b, n0, dx, dy);
    if (scl != 1) scale_since(b, n0, x + (tw + 2 * pad) * 0.22f + dx, y + th / 2 + dy, scl);
    rotate_since(b, n0, x + (tw + 2 * pad) * 0.22f + dx, y + th / 2 + dy, ang);
    if (alpha < 1) fade_since(b, n0, alpha);
    return b->n - start;
}

/* A name or label on masking tape, for any piece that takes the tape:
 * text in ink at size, the tape `pad` wider than the text each side,
 * tilted by ang. pointer draws a thin cyan marker line along the tape's
 * lower edge, for a line that points to a place (the mission line). */
float hk_tape_label(HkBuf *b, const char *t, float x, float y, float size, float u, int seed, float ang,
                    int pointer)
{
    const float lw = text_width(t, size), th = size + 8 * u, pad = 8 * u;
    const int n0 = b->n;
    masking_tape(b, x, y, lw + 2 * pad, th, u, seed);
    if (pointer)
        rect(b, x + 3 * u, y + th - 3.2f * u, x + lw + 2 * pad - 4 * u, y + th - 2 * u, C_CYAN_T, C_CYAN_B);
    label(b, t, x + pad, y + (th - size) / 2 - (pointer ? 0.6f * u : 0), size, C_INK);
    rotate_since(b, n0, x + lw / 2 + pad, y + th / 2, ang);
    return lw + 2 * pad;
}

/* ---- Deck score and combo (Dec 24, 2026) ---------------------------------
 * The owner's pick of three takes, "tape window": the total large and loose
 * in the kit's own lettering with a thin yellow line under it, no plate and
 * no tag, and the combo playing in a small tape window of the deck's own.
 * It replaces the Remade score block in the Deck look only. */

/* The trick's name and count under the score. */
static void take_tail(HkBuf *b, const HkState *s, float x, float y, float u)
{
    char line[32];
    if (s->show_name) {
        trick_name(b, s, x + 2 * u, y, u);
        y += 17 * u;
    }
    else if (s->show_combo && s->combo_finished) y += 17 * u;       /* its room is kept, so the count doesn't hop up */
    if (s->show_tricks) {
        /* The count goes with what it counts: the game keeps its own up for
         * two seconds more, alone in the corner (Dec 31, 2026, the first run). */
        const int n0 = b->n;
        float left = s->show_combo ? s->combo_finished ? s->combo_fade : 1 : 0;
        if (s->show_name && s->name_fade > left) left = s->name_fade;
        snprintf(line, sizeof line, s->tricks == 1 ? "%u TRICK" : "%u TRICKS", s->tricks);
        if (left > 0) text(b, line, x + 2 * u, y, 8 * u, C_WHITE);
        fade_since(b, n0, left);
    }
}

#define HOLD_TAPE 90            /* how far past its numbers a full hold runs the combo's tape */

/* The total large and loose in white, with a
 * thin yellow line under it. The combo plays in a small tape window of
 * the deck's own (dark, rounded, a reel at each end turning while it
 * lasts): base points, multiplier in yellow, points so far.
 * In a race it stands under the place, and the laps if there are any. */
static void deck_score(HkBuf *b, const HkState *s, float u)
{
    char num[24], pts[24], acc[24], mul[16];
    const float x = EDGE * u, y = (!s->show_race ? 10 : s->laps > 0 ? 74 : 50) * u, sz = 24 * u;
    float by = y + sz + 8 * u;
    if (s->show_score) {
        const int n0 = b->n;
        float tw;
        grouped(num, sizeof num, s->score, s->group);
        tw = text(b, num, x, y, sz, C_WHITE);
        (void)tw;
        if (s->combo_finished)
            fade_since(b, n0, s->combo_fade);
        by = y + sz + 12 * u;
    }
    if (s->show_combo && !s->combo_finished) {
        /* The combo on a strip of masking tape (Dec 24, owner's ask), the
         * same tape as the area name: base and running total in ink, the
         * multiplier in the ink-on-tape blue so it reads on the tape, set
         * a touch crooked. */
        const int n0 = b->n;
        const float cs = 10 * u, wh = 20 * u, pad = 9 * u;
        float tw, cx, hold;
        grouped(pts, sizeof pts, s->combo_base, s->group);
        grouped(acc, sizeof acc, s->combo_accum, s->group);
        snprintf(mul, sizeof mul, "x%u", s->combo_mult);
        tw = text_width(pts, cs) + 6 * u + text_width(mul, cs) + 6 * u + text_width(acc, cs);
        /* While a slide holds the combo the tape runs on past the numbers,
         * and shortens to them as the hold runs out (Dec 28, 2026, the
         * owner's pick of two). The numbers don't move. */
        hold = s->anim ? s->anim->hold : s->combo_hold;
        masking_tape(b, x - 2 * u, by, tw + 2 * pad + HOLD_TAPE * u * hold, wh, u, 23);
        cx = x - 2 * u + pad;
        cx += label(b, pts, cx, by + (wh - cs) / 2, cs, C_INK) + 6 * u;
        cx += label(b, mul, cx, by + (wh - cs) / 2, cs, C_TAPE_BLUE) + 6 * u;
        label(b, acc, cx, by + (wh - cs) / 2, cs, C_INK);
        rotate_since(b, n0, x + tw / 2 + pad, by + wh / 2, -0.02f);
        fade_since(b, n0, s->combo_fade);
        by += wh + 2 * u;
    } else if (s->show_combo) {
        /* The combo has finished: its window is gone, but the trick's name
         * and count keep their place under it while the total fades, so
         * they don't jump up into the empty space. */
        by += 20 * u + 2 * u;
    }
    take_tail(b, s, x, by + 6 * u, u);
}
/* ---- Deck race place, laps and timer (Dec 24, 2026) ---------------------
 * The owner's pick of three takes, "tag and tape": the place as a big
 * white numeral with its ending as a tilted yellow tag, laps and timer
 * lettered in ink on masking tape. It replaces the Remade race and timer
 * blocks (on the black leaning strip) in the Deck look only. */

/* A short tag in the BOOST! manner: tilted, ink keyline, a cyan shadow
 * and one drip, yellow. */
static void tag_word(HkBuf *b, const char *t, float x, float y, float size, float u, float ang)
{
    const float th = size * 0.25f, k = size * 0.10f, tw = text_width(t, size);
    const int n0 = b->n;
    const float dx = x + tw * 0.55f, dy = y + size - 0.5f * th, dl = 0.75f * size, dw = 0.20f * size;
    const uint32_t deep = mix_col(C_YEL_T, C_YEL_B, 0.55f);
    text_pass(b, t, x + 1.6f * u, y + 1.6f * u, size, th + 2 * k, C_CYAN_B);
    hk_drip(b, dx + 1.6f * u, dy + 1.6f * u, dl, dw, k, C_CYAN_B, C_CYAN_B);
    hk_drip(b, dx, dy, dl, dw, k, C_INK, C_INK);
    text_pass(b, t, x, y, size, th + 2 * k, C_INK);
    text_pass(b, t, x, y, size, th, C_YEL_T);
    hk_drip(b, dx, dy, dl, dw, 0, C_YEL_T, deep);
    rotate_since(b, n0, x + tw / 2, y + size / 2, ang);
}

static const char *place_end(int pos)
{
    static const char *end[4] = { "TH", "ST", "ND", "RD" };
    int e = (pos % 100 >= 11 && pos % 100 <= 13) || pos % 10 > 3 ? 0 : pos % 10;
    return end[e];
}

static void timer_text(const HkState *s, char *big, size_t nb, char *small, size_t ns)
{
    float t = s->timer_s < 0 ? 0 : s->timer_s;
    unsigned cs = (unsigned)(t * 100.0f + 0.5f);
    snprintf(big, nb, "%02u:%02u", cs / 6000u % 100u, (cs / 100u) % 60u);
    snprintf(small, ns, ".%02u", cs % 100u);
}

/* The place as a big white numeral, the ending
 * as a tilted yellow tag with a drip (BOOST!'s manner). LAP 2/3 on
 * masking tape under it with a cyan dash for each lap done. The timer is
 * ink on a strip of masking tape, centred at the top. */
static void deck_race_timer(HkBuf *b, const HkState *s, float w, float u)
{
    if (s->show_race) {
        char num[16], lap[24];
        const float x = EDGE * u, y = 10 * u, sz = 28 * u;
        int pos = s->race_pos < 1 ? 1 : s->race_pos, laps = s->laps < 1 ? 1 : s->laps, i;
        float tw, ty, lw;
        snprintf(num, sizeof num, "%d", pos);
        tw = text(b, num, x, y, sz, C_WHITE);
        tag_word(b, place_end(pos), x + tw + 4 * u, y + 2 * u, 13 * u, u, -0.14f);
        ty = y + sz + 10 * u;
        snprintf(lap, sizeof lap, "LAP %d/%d", s->lap, laps);
        lw = s->laps < 1 ? 0 : hk_tape_label(b, lap, x - 2 * u, ty, 9 * u, u, 41, -0.025f, 0);     /* from a start to a finish: no laps */
        for (i = 0; s->laps > 0 && i < laps && i < 9; i++)
            stroke(b, x + lw + 4 * u + i * 9 * u, ty + 12 * u, x + lw + 10 * u + i * 9 * u, ty + 9 * u,
                   2.6f * u, i < s->lap ? C_CYAN_T : C_EMPTY);
    }
    if (s->show_timer) {
        char big[16], small[8], all[24];
        const float lh = 12 * u;
        float tw;
        timer_text(s, big, sizeof big, small, sizeof small);
        snprintf(all, sizeof all, "%s%s", big, small);
        tw = text_width(all, lh) + 16 * u;
        hk_tape_label(b, all, w / 2 - tw / 2, 12 * u, lh, u, 59, 0.02f, 0);
    }
}

/* ---- Wet paint words: the countdown and the words at the end --------------
 * The owner's pick (Dec 31, 2026): the lettering sprayed large in BOOST!'s
 * manner, an ink keyline and cyan behind it, with paint running from some
 * of the letters. A run is always the letter's own paint carried on: it
 * grows out of a bottom stroke (hk_drip), or it is the foot of an upright
 * one stretching, so nothing is stuck on underneath. */

/* Where a letter can run, in the glyph's grid: 1 and a place along a bottom
 * stroke, 2 and the foot of an upright one, 0 nowhere. */
static int run_at(char c, int right, float *at)
{
    float adv;
    const signed char *g = glyph(c, &adv);
    int kind = 0;
    *at = 0;
    while (g && *g != -2) {
        while (*g >= 0) {
            if (g[1] == 6) {
                if (g[2] >= 0 && g[3] == 6 && abs(g[0] - g[2]) >= 3) {
                    *at = (float)(g[0] < g[2] ? g[0] : g[2]) + (right ? 2.6f : 1.1f);
                    return 1;
                }
                if (!kind || (right ? g[0] > *at : g[0] < *at)) { *at = g[0]; kind = 2; }
            }
            g += 2;
        }
        g++;                                /* the stroke's -1 */
    }
    return kind;
}

/* An upright stroke's foot, th wide, carried on down for len: as wide as the
 * stroke where it leaves it and leaning with it, then hanging straight, a
 * thin neck and a bead. g grows it all round, for the keyline. */
static void foot_run(HkBuf *b, float x, float y, float len, float th, float g, uint32_t ct, uint32_t cb)
{
    enum { N = 12 };
    const float ry = 0.42f * th, yb = y + len - ry;
    float ph = 0, py = 0, pl = 0;
    int i;
    for (i = 0; i <= N; i++) {
        const float t = (float)i / N, q = 1 - t, yy = y + (yb - y) * t, lean = -LEAN * (yy - y) * q;
        const float half = 0.5f * th * (0.34f + 0.66f * q * q * q) + 0.17f * th * t * t * t * t + g;
        if (i) {
            const uint32_t c0 = mix_col(ct, cb, (float)(i - 1) / N), c1 = mix_col(ct, cb, t);
            tri(b, x + pl - ph, py, c0, x + pl + ph, py, c0, x + lean + half, yy, c1);
            tri(b, x + pl - ph, py, c0, x + lean + half, yy, c1, x + lean - half, yy, c1);
        }
        ph = half; py = yy; pl = lean;
    }
    disc(b, x, yb, 0.36f * th + g, ry + g, mix_col(ct, cb, 0.85f), cb);
}

/* The runs of a word's letters: bit i of which has letter i run. */
static void word_runs(HkBuf *b, const char *t, float x, float y, float size, float th, float g,
                      unsigned which, uint32_t ct, uint32_t cb)
{
    const float gu = size / 6.0f;
    int i;
    for (i = 0; t[i]; i++) {
        const float len = (0.36f + 0.34f * hrand(i, 21)) * size;
        float adv, at;
        glyph(t[i], &adv);
        if (which >> i & 1) {
            const int kind = run_at(t[i], i & 1, &at);
            if (kind == 1) hk_drip(b, x + at * gu, y + size + 0.5f * th - 0.01f * size, 0.8f * len, 0.125f * size, g, ct, cb);
            else if (kind) foot_run(b, x + at * gu, y + size - 0.05f * size, len, th, g, ct, cb);
        }
        x += adv * gu;
    }
}

/* t in wet paint, centred on (cx, cy): paint ct running to cb, back showing
 * behind it, mist flecks of both round it. */
static void paint_word(HkBuf *b, const char *t, float cx, float cy, float size, float ang,
                       uint32_t ct, uint32_t cb, uint32_t back, unsigned which, int mist)
{
    const float th = size * 0.25f, k = size * 0.085f, o = size * 0.055f, tw = text_width(t, size);
    const float x = cx - tw / 2, y = cy - size / 2;
    const int n0 = b->n;
    int i;
    for (i = 0; i < mist; i++) {
        const float a = hrand(i, 5) * 6.2831853f, r = 0.72f + 0.55f * hrand(i, 9);
        dot(b, cx + cosf(a) * r * (tw / 2 + 0.2f * size), cy + sinf(a) * r * 0.78f * size,
            (0.012f + 0.03f * hrand(i, 12)) * size, with_alpha(i & 1 ? ct : back, 210));
    }
    word_runs(b, t, x + o, y + o, size, th, k, which, back, back);
    text_pass(b, t, x + o, y + o, size, th + 2 * k, back);
    word_runs(b, t, x, y, size, th, k, which, C_INK, C_INK);
    text_pass(b, t, x, y, size, th + 2 * k, C_INK);
    text_pass(b, t, x, y, size, th, ct);
    word_runs(b, t, x, y, size, th, 0, which, ct, cb);
    rotate_since(b, n0, cx, cy, ang);
}

/* Each word: what it says, its size, its lean, which letters run, and its
 * paint: yellow for good news, pink for bad, white in the middle of play. */
enum { PAINT_YELLOW, PAINT_PINK, PAINT_WHITE };
static const struct { const char *say; float size, ang; unsigned runs; int paint; } k_words[HK_WORDS] = {
    [HK_WORD_FINISH]    = { "FINISH!",   64, -0.06f, 0x12, PAINT_YELLOW },
    [HK_WORD_GAME_OVER] = { "GAME OVER", 56,  0.04f, 0x48, PAINT_PINK },
    [HK_WORD_GAME_SET]  = { "GAME SET",  58, -0.05f, 0x48, PAINT_YELLOW },
    [HK_WORD_YOU_LOSE]  = { "YOU LOSE",  58,  0.04f, 0x92, PAINT_PINK },
    [HK_WORD_CLEARED]   = { "CLEARED!",  60, -0.06f, 0x4A, PAINT_YELLOW },
    [HK_WORD_PERFECT]   = { "PERFECT!",  60, -0.06f, 0x49, PAINT_YELLOW },
    [HK_WORD_TIME_OVER] = { "TIME OVER", 56,  0.04f, 0x12, PAINT_PINK },
    [HK_WORD_YOU_WIN]   = { "YOU WIN!",  64, -0.06f, 0x4A, PAINT_YELLOW },
    [HK_WORD_TIME_UP]   = { "TIME UP",   58,  0.04f, 0x42, PAINT_PINK },
    [HK_WORD_COMPLETE]  = { "COMPLETE!", 56, -0.06f, 0x92, PAINT_YELLOW },
    [HK_WORD_FINAL_LAP] = { "FINAL LAP", 30, -0.03f, 0x42, PAINT_WHITE },
    [HK_WORD_1ST]       = { "1ST",      100, -0.07f, 0x5,  PAINT_YELLOW },
    [HK_WORD_2ND]       = { "2ND",       96, -0.07f, 0x3,  PAINT_WHITE },
    [HK_WORD_3RD]       = { "3RD",       96, -0.07f, 0x2,  PAINT_WHITE },
    [HK_WORD_4TH]       = { "4TH",       96,  0.05f, 0x2,  PAINT_PINK },
    [HK_WORD_GO]        = { "GO!",      112, -0.08f, 0x7,  PAINT_YELLOW },
    [HK_WORD_OK]        = { "OK!",       84, -0.06f, 0x3,  PAINT_YELLOW },
};

const char *hk_word_text(int word)
{
    return word > HK_WORD_NONE && word < HK_WORDS ? k_words[word].say : "";
}

static void paint_word_as(HkBuf *b, const char *t, float cx, float cy, float size, float ang, unsigned which,
                          int paint, int mist)
{
    const uint32_t deep = mix_col(C_YEL_T, C_YEL_B, 0.6f);
    if (paint == PAINT_PINK) paint_word(b, t, cx, cy, size, ang, C_PINK_T, C_PINK_B, C_INK, which, mist);
    else if (paint == PAINT_WHITE) paint_word(b, t, cx, cy, size, ang, C_WHITE, C_GREY_T, C_CYAN_B, which, mist);
    else paint_word(b, t, cx, cy, size, ang, C_YEL_T, deep, C_CYAN_B, which, mist);
}

/* 3, 2, 1, GO!, each on the game's own strength and size, so it lands on
 * the beat the game counts to: it comes in large and stamps down. */
static void deck_count(HkBuf *b, const HkState *s, float w, float h, float u)
{
    static const char *const say[4] = { "3", "2", "1", "GO!" };
    int i;
    for (i = 0; i < 4; i++) {
        const float br = s->count_bright[i], g = s->count_grow[i] < 0 ? 0 : s->count_grow[i] > 1 ? 1 : s->count_grow[i];
        const int n0 = b->n;
        if (!(br > 0.01f)) continue;
        if (i == 3) paint_word_as(b, say[i], w / 2, h * 0.42f, 112 * u, -0.08f, 7, PAINT_YELLOW, 40);
        else paint_word_as(b, say[i], w / 2, h * 0.42f, 118 * u, i & 1 ? 0.06f : -0.07f, 1, PAINT_WHITE, 24);
        scale_since(b, n0, w / 2, h * 0.42f, 1 + 0.8f * g * g);
        fade_since(b, n0, br);
    }
}

static void deck_word(HkBuf *b, const HkState *s, float w, float h, float u)
{
    const float in = s->word_in < 0 ? 0 : s->word_in > 1 ? 1 : s->word_in;
    const float cy = h * (s->word == HK_WORD_FINAL_LAP ? 0.27f : 0.42f);
    const char *t = hk_word_text(s->word);
    float size;
    const int n0 = b->n;
    if (!t[0] || in <= 0.01f) return;
    size = k_words[s->word].size * u;
    if (text_width(t, size) > w * 0.86f) size *= w * 0.86f / text_width(t, size);     /* 4:3 */
    paint_word_as(b, t, w / 2, cy, size, k_words[s->word].ang, k_words[s->word].runs, k_words[s->word].paint,
                  s->word == HK_WORD_FINAL_LAP ? 0 : 36);
    scale_since(b, n0, w / 2, cy, 1 + 0.5f * (1 - ease_out(in)));
    fade_since(b, n0, in * 1.6f);
}

/* ---- The pickup held ------------------------------------------------------
 * A square of masking tape with the pickup inked on it, stuck under the
 * deck's left corner (the owner's pick, Dec 31, 2026: tape, for contrast in
 * that corner). The pictures are the kit's own. */
static void fan(HkBuf *b, const float *p, int n, float cx, float cy, float s, uint32_t c)
{
    int i;
    for (i = 1; i + 1 < n; i++)
        tri(b, cx + p[0] * s, cy + p[1] * s, c, cx + p[2 * i] * s, cy + p[2 * i + 1] * s, c,
            cx + p[2 * i + 2] * s, cy + p[2 * i + 3] * s, c);
}

/* One pickup's picture in a box s wide centred on (cx, cy), in ink with
 * paper showing through where it is cut. */
static void pick_glyph(HkBuf *b, int pick, float cx, float cy, float s, uint32_t ink, uint32_t paper)
{
    static const float bolt0[] = { 0.12f, -0.50f, -0.30f, 0.08f, 0.02f, 0.08f, 0.28f, -0.50f };
    static const float bolt1[] = { -0.02f, -0.10f, 0.30f, -0.10f, -0.16f, 0.52f, -0.06f, 0.08f };
    static const float nose[] = { 0, 0.07f, 0.055f, 0.18f, -0.055f, 0.18f };
    static const float neck[] = { -0.13f, -0.32f, 0.13f, -0.32f, 0.20f, -0.20f, -0.20f, -0.20f };
    static const float bombs[3][3][2] = { { { 0, 0.06f } }, { { -0.20f, 0.12f }, { 0.20f, 0.12f } },
                                          { { 0, -0.14f }, { -0.23f, 0.22f }, { 0.23f, 0.22f } } };
    const int n0 = b->n;
    int i;
    switch (pick) {
    case HK_PICK_BOOST:                         /* only going by in the spin */
        for (i = 0; i < 2; i++) {
            const float a[] = { -0.36f + 0.34f * i, -0.32f, -0.12f + 0.34f * i, -0.32f, 0.12f + 0.34f * i, 0,
                                -0.12f + 0.34f * i, 0 };
            const float c[] = { -0.12f + 0.34f * i, 0, 0.12f + 0.34f * i, 0, -0.12f + 0.34f * i, 0.32f,
                                -0.36f + 0.34f * i, 0.32f };
            fan(b, a, 4, cx, cy, s, ink);
            fan(b, c, 4, cx, cy, s, ink);
        }
        break;
    case HK_PICK_BOLT:
        fan(b, bolt0, 4, cx, cy, s, ink);
        fan(b, bolt1, 4, cx, cy, s, ink);
        break;
    case HK_PICK_SKULL:
        disc(b, cx, cy - 0.10f * s, 0.40f * s, 0.36f * s, ink, ink);
        rect(b, cx - 0.22f * s, cy + 0.10f * s, cx + 0.22f * s, cy + 0.44f * s, ink, ink);
        disc(b, cx - 0.16f * s, cy - 0.06f * s, 0.11f * s, 0.12f * s, paper, paper);
        disc(b, cx + 0.16f * s, cy - 0.06f * s, 0.11f * s, 0.12f * s, paper, paper);
        fan(b, nose, 3, cx, cy, s, paper);
        for (i = -1; i < 2; i++)
            rect(b, cx + (i * 0.11f - 0.018f) * s, cy + 0.27f * s, cx + (i * 0.11f + 0.018f) * s, cy + 0.45f * s, paper, paper);
        break;
    case HK_PICK_BOMB1: case HK_PICK_BOMB2: case HK_PICK_BOMB3: {
        const int n = pick - HK_PICK_BOMB1 + 1;
        const float r = (n == 1 ? 0.33f : n == 2 ? 0.22f : 0.20f) * s;
        for (i = 0; i < n; i++) {
            const float x = cx + bombs[n - 1][i][0] * s, y = cy + bombs[n - 1][i][1] * s;
            stroke(b, x + 0.5f * r, y - 0.7f * r, x + 0.95f * r, y - 1.35f * r, 0.26f * r, ink);
            disc(b, x + 1.05f * r, y - 1.45f * r, 0.24f * r, 0.24f * r, ink, ink);
            disc(b, x, y, r, r, ink, ink);
            stroke(b, x - 0.55f * r, y - 0.05f * r, x - 0.2f * r, y - 0.5f * r, 0.18f * r, paper);
        }
        break;
    }
    case HK_PICK_TUBE: {
        const float hw = 0.15f * s, t = cy - 0.44f * s, bt = cy + 0.30f * s;
        rect(b, cx - hw - 0.08f * s, t, cx + hw + 0.08f * s, t + 0.10f * s, ink, ink);
        rect(b, cx - hw, t, cx + hw, bt, ink, ink);
        disc(b, cx, bt, hw, hw, ink, ink);
        rect(b, cx - hw + 0.05f * s, t + 0.14f * s, cx + hw - 0.05f * s, cy, paper, paper);
        disc(b, cx + 0.01f * s, cy + 0.17f * s, 0.035f * s, 0.035f * s, paper, paper);
        disc(b, cx - 0.04f * s, cy + 0.29f * s, 0.028f * s, 0.028f * s, paper, paper);
        rotate_since(b, n0, cx, cy, 0.5f);
        break;
    }
    case HK_PICK_CAN: case HK_PICK_CANS: {
        const float x = pick == HK_PICK_CANS ? cx - 0.24f * s : cx;     /* the many: x20 beside it */
        rect(b, x - 0.20f * s, cy - 0.20f * s, x + 0.20f * s, cy + 0.48f * s, ink, ink);
        fan(b, neck, 4, x, cy, s, ink);
        rect(b, x - 0.07f * s, cy - 0.47f * s, x + 0.07f * s, cy - 0.32f * s, ink, ink);
        rect(b, x - 0.20f * s, cy - 0.15f * s, x + 0.20f * s, cy - 0.10f * s, paper, paper);
        rect(b, x - 0.20f * s, cy + 0.32f * s, x + 0.20f * s, cy + 0.37f * s, paper, paper);
        disc(b, x, cy + 0.10f * s, 0.10f * s, 0.10f * s, paper, paper);
        if (pick == HK_PICK_CANS) label(b, "20", cx + 0.04f * s, cy - 0.06f * s, 0.34f * s, ink);
        break;
    }
    case HK_PICK_BALL:
        disc(b, cx, cy, 0.42f * s, 0.42f * s, ink, ink);
        disc(b, cx, cy, 0.13f * s, 0.13f * s, paper, paper);
        for (i = 0; i < 5; i++) {
            const float a = -1.5707963f + 1.2566371f * i, ca = cosf(a) * s, sa = sinf(a) * s;
            stroke(b, cx + 0.12f * ca, cy + 0.12f * sa, cx + 0.28f * ca, cy + 0.28f * sa, 0.04f * s, paper);
            disc(b, cx + 0.34f * ca, cy + 0.34f * sa, 0.07f * s, 0.07f * s, paper, paper);
        }
        break;
    default:
        label(b, "?", cx - 0.32f * s, cy - 0.42f * s, 0.84f * s, ink);
        break;
    }
}

static void deck_pickup(HkBuf *b, const HkState *s, float w, float u)
{
    const float sd = 34 * u, cy = 102 * u;
    const HkDeckAnim *an = s->anim;
    const int n0 = b->n;
    float cx = w - (EDGE + 220) * u + 22 * u;       /* the deck's left end */
    if (s->show_tags) {                             /* and always clear of the tags' plate */
        char pair[24];
        const float left = w - EDGE * u - s->tags_aside - (TAGS_REST * u + deck_tags_pair(s, pair, sizeof pair, 14 * u));
        if (cx > left - 8 * u - sd * 0.56f) cx = left - 8 * u - sd * 0.56f;
    }
    masking_tape(b, cx - sd * 0.56f, cy - sd * 0.48f, sd * 1.12f, sd * 0.96f, u, 31);
    pick_glyph(b, s->pickup, cx, cy, sd * 0.72f, C_INK, C_TAPE_T);
    rotate_since(b, n0, cx, cy, -0.05f);
    if (an && !s->pickup_spin && an->pickup_age < DK_POP_S)
        scale_since(b, n0, cx, cy, 0.6f + 0.4f * ease_back(an->pickup_age / DK_POP_S));
    fade_since(b, n0, s->pickup_fade);
}

static int hk_draw_deck_pass(HkBuf *b, const HkState *s, float w, float h, int banner)
{
    const float u = h / 480.0f;
    int n0 = b->n, banner_used = 0;
    deck_race_timer(b, s, w, u);         /* the race place and laps take the score's place, and it goes under them */
    if (s->show_score || s->show_combo || s->show_name || s->show_tricks)
        deck_score(b, s, u);
    if (s->show_count) deck_count(b, s, w, h, u);   /* the middle's words first: the deck goes over them */
    if (s->word) deck_word(b, s, w, h, u);
    if (banner) banner_used = deck_banner(b, s, w, u);   /* the centre banner, under the deck that follows */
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
    if (s->show_area && s->area[0]) deck_area(b, s, h, u);
    if (s->show_mission && s->mission[0] && !s->show_race) deck_mission(b, s, w, h, u);
    if (s->show_tags)   deck_tags(b, s, w, u);
    if (s->show_sprayed) deck_sprayed(b, s, w, u);
    if (s->show_pickup) deck_pickup(b, s, w, u);
    if (s->show_speed)  deck_speed(b, s, w, h, u);
    if (s->show_soul)   deck_soul(b, s, w, h, u);
    if (s->show_soul_live) soul_live_block(b, s, w, h, u);
    if (s->show_notice && s->notice[0]) notice_block(b, s, w, u);
    (void)n0;
    return banner_used;
}

int hk_draw_deck(HkBuf *b, const HkState *s, float w, float h)
{
    const int n0 = b->n, d0 = b->dropped, f0 = b->fades;
    if (hk_draw_deck_pass(b, s, w, h, 1) > 0 && b->dropped > d0) {
        /* The fullest deck there is, with the banner on top of it, runs
         * past the vertex buffer and pieces drop. The banner gives its
         * room back and the deck is drawn again without it; the corner
         * strip still shows the line, so nothing is lost. */
        b->n = n0;
        b->dropped = d0;
        b->fades = f0;
        hk_draw_deck_pass(b, s, w, h, 0);
    }
    return b->n - n0;
}

/* ---- Calls, speech bubbles and notices -----------------------------------
 * The owner's picks, Dec 31, 2026: a call on a cassette with the caller's
 * picture in its window, a character's words in a painted bubble, a notice
 * with its name in paint and the rest on tape. */

typedef struct { int a, z; } TalkRow;
#define TALK_ROWS 4

static float talk_wide_of(const char *t, int a, int z, float size)
{
    char run[256];
    if (z - a >= (int)sizeof run) z = a + (int)sizeof run - 1;
    memcpy(run, t + a, (size_t)(z - a));
    run[z - a] = 0;
    return text_width(run, size);
}

/* t's words dealt out to rows no wider than most: how many, or most_rows + 1
 * when they don't fit. A word wider than a row keeps one to itself. */
static int talk_rows(const char *t, float size, float most, TalkRow *row, int most_rows)
{
    int n = 0, a = 0, z = 0, i = 0;
    while (t[i]) {
        int e = i;
        while (t[e] && t[e] != ' ') e++;
        if (z > a && talk_wide_of(t, a, e, size) > most) {
            if (n == most_rows) return most_rows + 1;
            row[n].a = a; row[n++].z = z;
            a = i;
        }
        z = e;
        i = t[e] ? e + 1 : e;
    }
    if (z > a) {
        if (n == most_rows) return most_rows + 1;
        row[n].a = a; row[n++].z = z;
    }
    return n;
}

static float talk_widest(const char *t, const TalkRow *row, int n, float size)
{
    float wide = 0;
    int i;
    for (i = 0; i < n; i++) wide = fmaxf(wide, talk_wide_of(t, row[i].a, row[i].z, size));
    return wide;
}

/* The same at the largest size, from *size down, that keeps to most_rows, and
 * to most for a word wider than that by itself. */
static int talk_fit(const char *t, float *size, float most, TalkRow *row, int most_rows)
{
    float wide;
    int k, n = 0;
    for (k = 0; k < 14; k++, *size *= 0.93f)
        if ((n = talk_rows(t, *size, most, row, most_rows)) <= most_rows) break;
    if (n > most_rows) n = most_rows;
    if ((wide = talk_widest(t, row, n, *size)) > most) *size *= most / wide;
    return n;
}

/* A row's letters as far as the game has typed, the marked ones in cm. */
static void talk_row(HkBuf *b, const HkTalk *k, TalkRow r, float x, float y, float size, uint32_t c, uint32_t cm)
{
    int i = r.a;
    if (r.z > k->shown) r.z = k->shown;
    while (i < r.z) {
        char run[256];
        const int m = k->marked[i] != 0;
        int n = 0;
        while (i < r.z && (k->marked[i] != 0) == m) run[n++] = k->text[i++];
        run[n] = 0;
        label(b, run, x, y, size, m ? cm : c);
        x += text_width(run, size) + (2.0f + s_track) * size / 6;   /* and the gap before the next run */
    }
}

/* The button to press, on a cap that pops in and bobs. */
static void talk_press(HkBuf *b, const HkState *s, int which, float cx, float cy, float r, uint32_t cap, uint32_t ink)
{
    const HkDeckAnim *an = s->anim;
    const char *key = s->press[0] ? s->press : "A";
    const float ks = r * 1.02f, kw = text_width(key, ks), wide = fmaxf(2 * r, kw + 1.1f * r);
    const float age = an ? an->press_age[which] : 1;
    const int n0 = b->n;
    round_rect(b, cx - wide / 2 - 0.16f * r, cy - 1.16f * r, cx + wide / 2 + 0.16f * r, cy + 1.16f * r, 1.16f * r, ink);
    round_rect(b, cx - wide / 2, cy - r, cx + wide / 2, cy + r, r, cap);
    label(b, key, cx - kw / 2 - 0.04f * ks, cy - ks / 2, ks, ink);
    if (age < 0.18f) scale_since(b, n0, cx, cy, ease_back(age / 0.18f));
    move_since(b, n0, 0, 0.12f * r * sinf((an ? an->clock : 0) * 6.0f));
}

static void talk_call(HkBuf *b, const HkState *s, const HkTalk *k, float up, float w, float h, float u, HkFace *face)
{
    TalkRow row[TALK_ROWS];
    float t = 10.5f * u, x = EDGE * u - 4 * u, y, wide, ch, L, R, dy;
    const int rows = talk_fit(k->text, &t, 330 * u, row, TALK_ROWS);
    const float line = t + 6.5f * u, ph = 58 * u;
    const char *who = k->who[0] ? k->who : "ON AIR";
    const int n0 = b->n;
    float clock = s->anim ? s->anim->clock : 0.6f;
    int i;
    ch = fmaxf(74 * u, 34 * u + rows * line + 5 * u);
    wide = fmaxf(talk_widest(k->text, row, rows, t) + 0.2f * t, text_width(who, 10.5f * u) + 74 * u);
    wide = fmaxf(wide, 190 * u);
    y = h - ch - 16 * u;
    if (under_phone(s, x, x + 74 * u + wide + 24 * u)) x = s->phone_x1 + 9 * u;
    L = x + 74 * u; R = L + wide + 22 * u;
    if (R > w - (EDGE + SPEED_W + 8) * u - s->speed_aside) y -= 26 * u;     /* over the speed band, not on it */
    if (R > w - 6 * u) { x -= R - (w - 6 * u); L = x + 74 * u; R = w - 6 * u; }
    round_rect(b, x + 2 * u, y + 2 * u, R + 5 * u, y + ch + 5 * u, 9 * u, C_SHADOW);
    round_rect(b, x - 2 * u, y - 2 * u, R + 2 * u, y + ch + 2 * u, 9 * u, C_INK);
    round_rect(b, x, y, R, y + ch, 7 * u, C_PLATE);
    /* the window, and in it the caller, or a reel for one without a picture */
    rect(b, x + 7 * u, y + 7 * u, x + 9 * u + ph, y + 9 * u + ph, C_INK, C_INK);
    rect(b, x + 8 * u, y + 8 * u, x + 8 * u + ph, y + 8 * u + ph, C_CYAN_T, C_CYAN_B);
    if (!s->call_picture) reel(b, x + 8 * u + ph / 2, y + 8 * u + ph / 2, 20 * u, 1.6f * u, clock * 1.5f, 0);
    /* the label, its reels turning for as long as they talk */
    rect(b, L + 2 * u, y + 8 * u, R - 9 * u, y + 28 * u, C_YEL_T, C_YEL_B);
    label(b, who, L + 8 * u, y + 12.8f * u, 10.5f * u, C_INK);
    reel(b, R - 45 * u, y + 18 * u, 7.6f * u, 0.7f * u, clock * 2.6f, 0);
    reel(b, R - 22 * u, y + 18 * u, 7.6f * u, 0.7f * u, clock * 2.6f + 0.7f, 0);
    for (i = 0; i < rows; i++)
        talk_row(b, k, row[i], L + 5 * u, y + 34.5f * u + i * line, t, C_WHITE, C_YEL_T);
    for (i = 0; i < 2; i++) disc(b, R - 4.6f * u, y + (i ? ch - 4.6f * u : 4.6f * u), 1.5f * u, 1.5f * u, C_DIM, C_DIM);
    if (k->button) talk_press(b, s, 0, R - 12 * u, y + ch, 8.5f * u, C_YEL_T, C_INK);
    dy = (1 - (up < 1 ? ease_out(up) : 1)) * (h - y + 12 * u);
    move_since(b, n0, 0, dy);
    if (face && s->call_picture) { face->x = x + 8 * u; face->y = y + 8 * u + dy; face->s = ph; }
}

/* The bubble's shape, g larger all round: its body, and the tail that points
 * down to whoever is speaking. */
static void bubble_shape(HkBuf *b, float x, float y, float bw, float bh, float g, float dx, float dy, float u, uint32_t c)
{
    const float tx = x + bw * 0.72f + dx, ty = y + bh + dy;
    round_rect(b, x - g + dx, y - g + dy, x + bw + g + dx, y + bh + g + dy, 13 * u + g, c);
    tri(b, tx - 13 * u - 1.4f * g, ty - 3 * u, c, tx + 13 * u + 1.4f * g, ty - 3 * u, c, tx - 24 * u - g, ty + 20 * u + 1.5f * g, c);
}

static void talk_bubble(HkBuf *b, const HkState *s, const HkTalk *k, float up, float w, float u)
{
    TalkRow row[TALK_ROWS];
    float t = 12 * u;
    const int rows = talk_fit(k->text, &t, 350 * u, row, 3);
    const float line = t + 6 * u, bw = fmaxf(talk_widest(k->text, row, rows, t) + 40 * u, 150 * u);
    const float bh = 20 * u + rows * line, x = (w - bw) / 2 - 24 * u, y = 116 * u;
    const float g = 2.8f * u;
    const int n0 = b->n;
    int i;
    bubble_shape(b, x, y, bw, bh, 2.4f * u, 4 * u, 4.5f * u, u, C_CYAN_B);
    bubble_shape(b, x, y, bw, bh, g, 0, 0, u, C_INK);
    hk_drip(b, x + bw * 0.2f, y + bh + 2 * u, 15 * u, 5 * u, 1.4f * u, C_INK, C_INK);
    hk_drip(b, x + bw * 0.27f, y + bh + 2 * u, 9 * u, 4 * u, 1.2f * u, C_INK, C_INK);
    bubble_shape(b, x, y, bw, bh, 0, 0, 0, u, C_WHITE);
    for (i = 0; i < rows; i++)
        talk_row(b, k, row[i], x + 18 * u, y + 13 * u + i * line, t, C_INK, C_CYAN_B);
    if (k->button) talk_press(b, s, 1, x + bw - 6 * u, y + bh - 1 * u, 9 * u, C_YEL_T, C_INK);
    if (up < 1) scale_since(b, n0, x + bw * 0.72f - 24 * u, y + bh + 20 * u, s->bubble.show ? ease_back(up) : ease_out(up));
}

/* ---- Score boxes, questions, Retry and messages --------------------------
 * The owner's pick, Dec 31, 2026, after "the whole of the hud/ui design
 * campaign should be cohesive": the cassette is a skater's, or the deck's own
 * business, so a match has a small deck for each side and saving is the deck
 * recording; paint is for the big moments, so the answer you are on is
 * painted, and the other is on tape. */

/* The deck's own plate, with its four screws. */
static void small_plate(HkBuf *b, float L, float T, float R, float B, float u)
{
    int i;
    round_rect(b, L + 1.4f * u, T + 1.4f * u, R + 4.6f * u, B + 4.6f * u, 9.6f * u, C_SHADOW);
    round_rect(b, L - 1.6f * u, T - 1.6f * u, R + 1.6f * u, B + 1.6f * u, 9.6f * u, C_INK);
    round_rect(b, L, T, R, B, 8 * u, C_PLATE);
    for (i = 0; i < 4; i++)
        disc(b, i & 1 ? R - 5 * u : L + 5 * u, i & 2 ? B - 5 * u : T + 5 * u, 1.3f * u, 1.3f * u, C_DIM, C_DIM);
}

/* A tape window with paint along the tape as far as f. */
static void small_tape(HkBuf *b, float x0, float y0, float x1, float y1, float in, float u, float f,
                       uint32_t ct, uint32_t cb)
{
    const float r = (y1 - y0) / 2, p = 0.27f * (y1 - y0);
    round_rect(b, x0 - 0.9f * u, y0 - 0.9f * u, x1 + 0.9f * u, y1 + 0.9f * u, r + 0.9f * u, C_RIM);
    round_rect(b, x0, y0, x1, y1, r, C_WINDOW);
    spray_fill(b, x0 + in, x1 - in, y0 + p, y0 + p, y1 - p, x1 - in, u, 5, C_PRIMER, C_PRIMER, 0);
    if (f > 0.02f)
        spray_fill(b, x0 + in, x1 - in, y0 + p, y0 + p, y1 - p, x0 + in + (x1 - x0 - 2 * in) * (f > 1 ? 1 : f), u, 9,
                   ct, cb, 1);
}

#define SIDE_W 148.0f
#define SIDE_H 60.0f

static uint32_t side_col(int i, int low)
{
    static const uint32_t c[4][2] = { { C_YEL_T, C_YEL_B }, { C_PINK_T, C_PINK_B }, { C_CYAN_T, C_CYAN_B }, { C_RED_T, C_RED_B } };
    return c[i & 3][low];
}

/* One side's deck: its name on the label in its colour, a reel in the window,
 * its count, and how that stands to the leader's along the tape. */
static void side_deck(HkBuf *b, const HkScores *k, int i, float most, float x, float y, float u, const HkDeckAnim *an)
{
    const uint32_t ct = side_col(k->side[i].colour, 0), cb = side_col(k->side[i].colour, 1);
    const int count = k->side[i].count < 0 ? 0 : k->side[i].count > 999 ? 999 : k->side[i].count;
    const char *who = k->side[i].name[0] ? k->side[i].name : "RIVAL";
    const float s = 42 * u, c = x + s + 15 * u, R = x + SIDE_W * u, room = R - 9 * u - c - 9 * u;
    const float age = an ? an->count_age[i] : 1, clock = an ? an->clock : 0.6f;
    float size = 9 * u, cx = c + 1 * u;
    char num[8];
    int j, digits;
    small_plate(b, x, y, R, y + SIDE_H * u, u);
    rect(b, x + 8 * u, y + 8 * u, x + 10 * u + s, y + 10 * u + s, C_INK, C_INK);
    rect(b, x + 9 * u, y + 9 * u, x + 9 * u + s, y + 9 * u + s, ct, cb);
    reel(b, x + 9 * u + s / 2, y + 9 * u + s / 2, 15 * u, 1.3f * u, clock * (count >= most && most > 0 ? 2.6f : 0.8f), 0);
    rect(b, c, y + 8 * u, R - 9 * u, y + 23 * u, ct, cb);
    if (text_width(who, size) > room) size *= room / text_width(who, size);
    label(b, who, c + 5 * u, y + 15.5f * u - size / 2, size, k->side[i].colour == 3 ? C_WHITE : C_INK);
    digits = snprintf(num, sizeof num, "%02d", count);
    for (j = 0; j < digits; j++) {
        const char d[2] = { num[j], 0 };
        const float cw = (digits > 2 ? 12.0f : 15.5f) * u, ch = 22 * u, cy = y + 30 * u, sz = (digits > 2 ? 12 : 14) * u;
        int n0;
        round_rect(b, cx - 0.8f * u, cy - 0.8f * u, cx + cw + 0.8f * u, cy + ch + 0.8f * u, 2.6f * u, C_EMPTY);
        round_rect(b, cx, cy, cx + cw, cy + ch, 2 * u, C_WINDOW);
        n0 = b->n;
        label(b, d, cx + cw / 2 - text_width(d, sz) / 2 - 0.6f * u, cy + (ch - sz) / 2, sz,
              j == 0 && count < 10 ? C_DIM : age < 0.25f ? mix(ct, C_WHITE, age / 0.25f) : C_WHITE);
        if (age < 0.25f) scale_since(b, n0, cx + cw / 2, cy + ch / 2, 1 + 0.45f * (1 - ease_out(age / 0.25f)));
        cx += cw + 2 * u;
    }
    small_tape(b, cx + 3 * u, y + 33 * u, R - 9 * u, y + 49 * u, 5 * u, u, most > 0 ? count / most : 0, ct, cb);
}

static float scores_left(const HkScores *k, float w, float u, float *k_out)
{
    const float gap = (k->n > 2 ? 12 : 28) * u, all = k->n * SIDE_W * u + (k->n - 1) * gap;
    *k_out = all > w - 24 * u ? (w - 24 * u) / all : 1;     /* four of them on 4:3 */
    return (w - all * *k_out) / 2;
}

int hk_draw_scores(HkBuf *b, const HkState *s, float w, float h)
{
    const HkDeckAnim *an = s->anim;
    const HkScores *k = an ? &an->scores : &s->scores;
    const float u = h / 480.0f, up = an ? an->scores_up : s->scores.n ? 1 : 0;
    float x, y, z, step, most = 0;
    const int n0 = b->n;
    int i;
    if (k->n < 1 || k->n > HK_SIDES || !(up > 0)) return 0;
    for (i = 0; i < k->n; i++) if (k->side[i].count > most) most = (float)k->side[i].count;
    x = scores_left(k, w, u, &z);
    step = (SIDE_W + (k->n > 2 ? 12 : 28)) * u * z;
    if (k->middle) y = h * 0.46f;
    else {
        const float all = step * (k->n - 1) + SIDE_W * u * z, right = w - (EDGE + SPEED_W + 6) * u - s->speed_aside;
        y = h - (SIDE_H * z + 18) * u;
        if (x + all > right && x - (x + all - right) >= EDGE * u) x = right - all;          /* off the speed band */
        if (under_phone(s, x, x + all)) x = s->phone_x1 + 9 * u;
        if (x + all > w - 6 * u) x = w - 6 * u - all;
        y -= (an ? ease_out(an->scores_lift) : scores_over(s)) * 74 * u;
        if (x + all > right) y = fminf(y, h - (SIDE_H * z + 46) * u);
    }
    for (i = 0; i < k->n; i++) side_deck(b, k, i, most, x + i * step, y, u * z, an);
    if (up < 1) {
        if (k->middle) fade_since(b, n0, up);
        else move_since(b, n0, 0, (1 - ease_out(up)) * (h - y + 8 * u));
    }
    return b->n - n0;
}

/* The answer you are on in wet paint, the other on tape; both keep their
 * places, so the eye goes to the one that changes. */
static void answer(HkBuf *b, const char *t, float cx, float cy, float size, float most, int on, int seed, float age, float u)
{
    const int n0 = b->n;
    if (text_width(t, size) > most) size *= most / text_width(t, size);
    if (on) {
        paint_word(b, t, cx, cy, size, -0.05f, C_YEL_T, mix_col(C_YEL_T, C_YEL_B, 0.6f), C_CYAN_B, 0x12, 0);
        if (age < 0.16f) scale_since(b, n0, cx, cy, 0.72f + 0.28f * ease_back(age / 0.16f));
    } else {
        const float s = size * 0.5f;
        hk_tape_label(b, t, cx - text_width(t, s) / 2 - 8 * u, cy - s / 2 - 4 * u, s, u, seed, 0.012f, 0);
    }
}

static void ask_box(HkBuf *b, const HkState *s, float w, float h, float u)
{
    static const char *const title[HK_ASKS] = { "", "ARE YOU READY?", "RETRY?", "CONTINUE?", "", "" };
    const HkDeckAnim *an = s->anim;
    const float age = an ? an->ask_age : 1, pick = an ? an->pick_age : 1, cx = w / 2;
    const int n0 = b->n, on = s->ask_pick != 0;
    float cy;
    if (title[s->ask][0]) {
        float size = 36 * u, os = 36 * u, a, z, gap = 30 * u;
        cy = h * 0.45f;
        if (text_width(title[s->ask], size) > w * 0.86f) size *= w * 0.86f / text_width(title[s->ask], size);
        paint_word(b, title[s->ask], cx, cy, size, -0.035f, C_WHITE, C_WHITE, C_CYAN_B, 0x9, 0);
        a = text_width("YES", os); z = text_width("NO", os);
        answer(b, "YES", cx - (a + z + gap) / 2 + a / 2, cy + 62 * u, os, w, !on, 63, pick, u);
        answer(b, "NO", cx + (a + z + gap) / 2 - z / 2, cy + 62 * u, os, w, on, 67, pick, u);
    } else {
        /* under the word the mission ended on */
        cy = h * 0.66f;
        answer(b, "TRY AGAIN", cx, cy, 44 * u, w * 0.86f, !on, 63, pick, u);
        answer(b, s->ask == HK_ASK_AGAIN_GARAGE ? "BACK TO THE GARAGE" : "QUIT TO THE TITLE", cx, cy + 54 * u, 34 * u,
               w * 0.86f, on, 67, pick, u);
        cy += 27 * u;
    }
    if (age < 0.18f) scale_since(b, n0, cx, cy, 0.6f + 0.4f * ease_back(age / 0.18f));
}

static void msg_box(HkBuf *b, const HkState *s, float w, float h, float u)
{
    static const struct { const char *title, *line, *mode; int run, red; } say[HK_MSGS] = {
        [HK_MSG_LOADING]    = { "LOADING...",     "ONE MOMENT.",               "PLAY", 1, 0 },
        [HK_MSG_SAVING]     = { "SAVING...",      "DON'T TURN THE POWER OFF.", "REC",  1, 1 },
        [HK_MSG_LOADED]     = { "LOADED",         "READY TO ROLL.",            "",     0, 0 },
        [HK_MSG_SAVED]      = { "SAVED",          "IT'S ALL ON TAPE.",         "",     0, 1 },
        [HK_MSG_CANT_LOAD]  = { "CAN'T LOAD",     "THIS SAVE WON'T OPEN.",     "STOP", 0, -1 },
        [HK_MSG_CANT_SAVE]  = { "CAN'T SAVE",     "NOTHING WAS SAVED.",        "STOP", 0, -1 },
        [HK_MSG_NO_TAGS]    = { "NO GRAFFITI",    "YOUR OWN WON'T OPEN.",      "STOP", 0, -1 },
        [HK_MSG_LOST]       = { "NO CONTROLLER",  "",                          "PAUSE", 0, -1 },
        [HK_MSG_LOST_START] = { "NO CONTROLLER",  "",                          "PAUSE", 0, -1 },
    };
    const HkDeckAnim *an = s->anim;
    const float clock = an ? an->clock : 0.6f, age = an ? an->msg_age : 1;
    const int m = s->msg, n0 = b->n, bad = say[m].red < 0;
    const float H = 88 * u, y = h * 0.5f - H / 2, tw = text_width(say[m].title, 14 * u);
    float W = 236 * u, x, R;
    const uint32_t ct = say[m].red ? C_RED_T : C_YEL_T, cb = say[m].red ? C_RED_B : C_YEL_B;
    char line[64];
    const float ls = 9 * u;
    float mx, f;
    snprintf(line, sizeof line, "%s", say[m].line);
    if (m == HK_MSG_LOST || m == HK_MSG_LOST_START) {
        const char *then = m == HK_MSG_LOST_START ? ", THEN PRESS START." : ".";
        if (s->msg_port > 0 && s->msg_port < 5) snprintf(line, sizeof line, "RECONNECT CONTROLLER %d%s", s->msg_port, then);
        else snprintf(line, sizeof line, "RECONNECT YOUR CONTROLLER%s", then);
    }
    W = fmaxf(W, fmaxf(tw + text_width(say[m].mode, 9 * u) + 62 * u, text_width(line, ls) + 30 * u));
    x = (w - W) / 2; R = x + W;
    small_plate(b, x, y, R, y + H, u);
    rect(b, x + 9 * u, y + 8 * u, R - 9 * u, y + 31 * u, C_YEL_T, C_YEL_B);
    label(b, say[m].title, x + 16 * u, y + 12.5f * u, 14 * u, C_INK);
    if (say[m].mode[0]) {
        /* what the deck is doing, its lamp blinking while it runs */
        mx = R - 16 * u - text_width(say[m].mode, 9 * u);
        label(b, say[m].mode, mx, y + 15 * u, 9 * u, C_INK);
        if (!say[m].run || fmodf(clock, 0.9f) < 0.6f)
            disc(b, mx - 8 * u, y + 19.5f * u, 3.8f * u, 3.8f * u, say[m].red ? C_RED_B : C_INK, say[m].red ? C_RED_B : C_INK);
    }
    /* how long it takes isn't known: the tape is painted over and over until
     * it is done, and full when it is */
    f = say[m].run ? fmodf(clock, 1.8f) / 1.5f : bad ? 0 : 1;
    small_tape(b, x + 10 * u, y + 37 * u, R - 10 * u, y + 61 * u, 28 * u, u, f, ct, cb);
    reel(b, x + 21.7f * u, y + 49 * u, 9.5f * u, u, say[m].run ? clock * 4 : 0.4f, 0);
    reel(b, R - 21.7f * u, y + 49 * u, 9.5f * u, u, say[m].run ? clock * 4 : 1.1f, 0);
    label(b, line, x + W / 2 - text_width(line, ls) / 2, y + 74 * u - ls / 2, ls, C_WHITE);
    if (s->msg_button) talk_press(b, s, 3, R - 12 * u, y + H, 8.5f * u, C_YEL_T, C_INK);
    if (age < 0.16f) scale_since(b, n0, x + W / 2, y + H / 2, 0.7f + 0.3f * ease_back(age / 0.16f));
}

int hk_draw_box(HkBuf *b, const HkState *s, float w, float h, int *asked, int *said)
{
    const float u = h / 480.0f;
    const int n0 = b->n;
    int was = b->dropped, n = b->n;
    *asked = *said = 0;
    if (s->ask > HK_ASK_NONE && s->ask < HK_ASKS) {
        ask_box(b, s, w, h, u);
        *asked = b->n > n && b->dropped == was;
    }
    was = b->dropped; n = b->n;
    if (s->msg > HK_MSG_NONE && s->msg < HK_MSGS) {
        msg_box(b, s, w, h, u);
        *said = b->n > n && b->dropped == was;
    }
    return b->n - n0;
}

/* "NOVA" HAS JOINED YOU!: the name, and where the words after it start; 0 for
 * a notice that starts with none. */
/* The deck's plate, with its four screws. */
static void page_plate(HkBuf *b, float L, float T, float R, float B, float u)
{
    int i;
    round_rect(b, L + 1.4f * u, T + 1.4f * u, R + 4.6f * u, B + 4.6f * u, 9.6f * u, C_SHADOW);
    round_rect(b, L - 1.6f * u, T - 1.6f * u, R + 1.6f * u, B + 1.6f * u, 9.6f * u, C_INK);
    round_rect(b, L, T, R, B, 8 * u, C_PLATE);
    for (i = 0; i < 4; i++)
        disc(b, i & 1 ? R - 5 * u : L + 5 * u, i & 2 ? B - 5 * u : T + 5 * u, 1.3f * u, 1.3f * u, C_DIM, C_DIM);
}

/* ---- Now Loading ----------------------------------------------------------
 * The owner's pick, Dec 31, 2026: a small tape in the corner, and dark. */
int hk_draw_loading(HkBuf *b, float clock, float w, float h)
{
    const float u = h / 480.0f, L = w - 236 * u, T = h - 150 * u, W0 = T + 53 * u, W1 = T + 87 * u;
    const float run = fmodf(clock, 2.4f) / 2.4f, x0 = L + 74 * u, x1 = L + 122 * u;
    const int n0 = b->n;
    int n1, i;
    rect(b, 0, 0, w, h, RGBA(34, 36, 50, 255), RGBA(15, 16, 25, 255));
    n1 = b->n;
    page_plate(b, L, T, L + 196 * u, T + 112 * u, u);
    rect(b, L + 12 * u, T + 11 * u, L + 184 * u, T + 44 * u, C_YEL_T, C_YEL_B);
    label(b, "ENCORE", L + 20 * u, T + 20 * u, 15 * u, C_INK);
    round_rect(b, L + 33.1f * u, W0 - 0.9f * u, L + 162.9f * u, W1 + 0.9f * u, 17.9f * u, C_RIM);
    round_rect(b, L + 34 * u, W0, L + 162 * u, W1, 17 * u, C_WINDOW);
    for (i = 0; i < 2; i++)
        reel(b, i ? L + 145.8f * u : L + 50.2f * u, (W0 + W1) / 2, 14 * u, 1.3f * u, clock * 3.2f + i * 0.7f, 0);
    /* the paint goes by between the reels, over and over */
    rect(b, x0, T + 61 * u, x1, T + 79 * u, C_PRIMER, C_PRIMER);
    {
        const float a = x0 + (x1 - x0) * (run * 1.5f - 0.5f), z = a + (x1 - x0) * 0.5f;
        rect(b, a < x0 ? x0 : a, T + 61 * u, z > x1 ? x1 : z, T + 79 * u, C_YEL_T, C_YEL_B);
    }
    rotate_since(b, n1, L + 98 * u, T + 56 * u, -0.05f);
    hk_tape_label(b, "NOW LOADING", L - 62 * u, T + 92 * u, 18 * u, 1.25f * u, 63, 0.03f, 0);
    return b->n - n0;
}

/* The wall that the pause's pages stand on: the game draws nothing of the
 * street while it is paused. */
static void page_wall(HkBuf *b, float w, float h)
{
    const float u = h / 480.0f, bw = 100 * u, bh = 54 * u, step = 15 * u, y0 = h * 0.72f;
    const int ny = (int)((h - y0) / step) + 1;
    int i, j;
    rect(b, 0, 0, w, h, RGBA(30, 32, 45, 255), RGBA(15, 16, 25, 255));
    for (j = 0; j * bh < h; j++)
        for (i = -1; i * bw < w; i++) {
            const float x = i * bw + (j & 1 ? bw / 2 : 0), y = j * bh, x1 = fminf(x + bw - 1.2f * u, w), y1 = fminf(y + bh - 1.2f * u, h);
            if (x1 > 0 && x + 1.2f * u < w) rect(b, fmaxf(x + 1.2f * u, 0), y + 1.2f * u, x1, y1, RGBA(34, 36, 49, 255), RGBA(29, 31, 43, 255));
        }
    for (j = 0; j < ny; j++)                    /* the print at its foot, heavier the lower */
        for (i = 0; i * step < w + step; i++) {
            const float r = step * 0.36f * (float)j / ny, x = (i + (j & 1 ? 0.5f : 0)) * step, y = y0 + j * step;
            float q[8] = { x - r, y, x, y - r, x + r, y, x, y + r };
            if (r > 0.35f && x - r >= 0 && x + r <= w && y + r <= h) hk_quad(b, q, RGBA(15, 16, 25, 255), RGBA(15, 16, 25, 255));
        }
}

/* ---- The pause page -------------------------------------------------------
 * The owner's pick, Dec 31, 2026: the row you are on in wet paint, the rest
 * on tape, on a wall, and the area's map or the city's on the deck's plate. */
static const char *const k_pause_row[HK_PAUSE_KINDS] = { "CHANGE SKATER", "SAVE GAME", "GG NOTEBOOK", "BACK TO GAME", "START OVER" };
#define PAUSE_MAP_RATIO (326.0f / 444.0f)       /* PH_MAP_PAUSE_H over _W */

int hk_draw_pause(HkBuf *b, const HkPause *p, float w, float h, HkRect *map)
{
    const float u = h / 480.0f, wide = fminf(396 * u, w - 34 * u - 330 * u), x = 34 * u;
    const float R = w - 34 * u, L = R - wide, mw = wide - 26 * u, mh = mw * PAUSE_MAP_RATIO;
    const float T = fmaxf(54 * u, 214 * u - (mh + 50 * u) / 2), B = T + mh + 50 * u, room = L - x - 24 * u;
    const float in = p->age < 0.18f ? ease_out(p->age / 0.18f) : 1;
    const int n0 = b->n;
    float y = 118 * u, tw;
    int i, n1;
    char num[32];
    page_wall(b, w, h);
    n1 = b->n;
    paint_word(b, "PAUSED", 34 * u + text_width("PAUSED", 34 * u) / 2, 52 * u, 34 * u, -0.05f, C_WHITE, C_WHITE, C_CYAN_B, 0x1, 0);
    for (i = 0; i < p->n; i++) {
        const char *t = p->row[i] < HK_PAUSE_KINDS ? k_pause_row[p->row[i]] : "";
        const int n2 = b->n;
        if (i == p->pick) {
            float s = 30 * u, cx;
            if ((tw = text_width(t, s)) > room) { s *= room / tw; tw = room; }
            cx = x + tw / 2;
            y += i ? 4 * u : 0;
            if (p->on[i]) paint_word(b, t, cx, y + 15 * u, s, -0.045f, C_YEL_T, C_YEL_B, C_CYAN_B, 0x410, 0);
            else paint_word(b, t, cx, y + 15 * u, s, -0.045f, C_DIM, C_DIM, C_INK, 0, 0);
            if (p->pick_age < DK_POP_S) scale_since(b, n2, cx, y + 15 * u, 0.75f + 0.25f * ease_back(p->pick_age / DK_POP_S));
            y += 60 * u;
        } else {
            hk_tape_label(b, t, x + i * 3 * u, y, 18 * u, 1.15f * u, 31 + 9 * i, i & 1 ? 0.014f : -0.012f, 0);
            if (!p->on[i]) fade_since(b, n2, 0.45f);
            y += 46 * u;
        }
    }
    move_since(b, n1, -(1 - in) * 60 * u, 0);
    n1 = b->n;
    page_plate(b, L, T, R, B, u);
    round_rect(b, L + 11 * u, T + 11 * u, R - 11 * u, T + 15 * u + mh, 3 * u, C_INK);
    map->x0 = L + 13 * u; map->y0 = T + 13 * u; map->x1 = map->x0 + mw; map->y1 = map->y0 + mh;
    rect(b, map->x0, map->y0, map->x1, map->y1, RGBA(70, 146, 146, 255), RGBA(56, 126, 128, 255));
    tw = L + 16 * u;
    if (p->city) {
        if (p->souls_all >= 0) {
            snprintf(num, sizeof num, "%d SOUL%s", p->souls_all, p->souls_all == 1 ? "" : "S");
            disc(b, tw + 5 * u, B - 19 * u, 5 * u, 5 * u, C_RED_T, C_RED_B);
            label(b, num, tw + 16 * u, B - 26 * u, 13 * u, C_WHITE);
        }
    } else if (p->tags_total > 0) {
        tags_marker(b, tw, B - 29 * u, 19 * u);
        snprintf(num, sizeof num, "%d/%d", p->tags_done, p->tags_total);
        label(b, num, tw + 26 * u, B - 26 * u, 13 * u, C_WHITE);
        tw += 26 * u + text_width(num, 13 * u) + 20 * u;
    }
    if (!p->city && p->souls > 0) {
        snprintf(num, sizeof num, "%d SOUL%s LEFT", p->souls, p->souls == 1 ? "" : "S");
        disc(b, tw + 5 * u, B - 19 * u, 5 * u, 5 * u, C_RED_T, C_RED_B);
        label(b, num, tw + 16 * u, B - 26 * u, 13 * u, C_WHITE);
    }
    if (p->both) {                              /* the shoulder buttons change it */
        const char *t = p->city ? "L R  AREA MAP" : "L R  CITY MAP";
        const float s = fminf(9.5f * u, 9.5f * u * mw / (430 * u) * 1.16f);
        label(b, t, R - 16 * u - text_width(t, s), B - 19 * u - s / 2, s, C_DIM);
    }
    if (p->line[0]) {                           /* on up to three strips, the last underlined as the corner's is */
        TalkRow row[3];
        float s = 13 * u;
        const int rows = talk_fit(p->line, &s, w - 90 * u, row, 3);
        const float step = s + 9.5f * u;
        for (i = 0; i < rows; i++) {
            char part[sizeof p->line];
            memcpy(part, p->line + row[i].a, (size_t)(row[i].z - row[i].a));
            part[row[i].z - row[i].a] = 0;
            hk_tape_label(b, part, x - 3 * u + i * 5 * u, h - 33 * u - (rows - i) * step, s, 1.1f * u, 43 + 6 * i, i ? 0.006f : -0.008f, i == rows - 1);
        }
    }
    fade_since(b, n1, in);
    return b->n - n0;
}

int hk_draw_pause_map(HkBuf *b, const HkPause *p, float w, float h, const HkRect *m)
{
    const float u = h / 480.0f, mw = m->x1 - m->x0, mh = m->y1 - m->y0, k = mw / (370 * u);
    const int n0 = b->n;
    float put[HK_PAUSE_NAMES][3];
    int i, j;
    (void)w;
#define ON_MAP(s) ((s).x >= 0.01f && (s).x <= 0.99f && (s).y >= 0.012f && (s).y <= 0.988f)
    if (p->here && ON_MAP(p->you)) {            /* the two lines through you, cut to the picture */
        const float ux = m->x0 + p->you.x * mw, uy = m->y0 + p->you.y * mh;
        for (i = 0; i < 2; i++) {
            const float dx = i ? p->face.y : p->face.x, dy = i ? -p->face.x : p->face.y;
            float lo = -1e6f, hi = 1e6f, a, z;
            if (fabsf(dx) > 1e-4f) { a = (m->x0 - ux) / dx; z = (m->x1 - ux) / dx; lo = fmaxf(lo, fminf(a, z)); hi = fminf(hi, fmaxf(a, z)); }
            if (fabsf(dy) > 1e-4f) { a = (m->y0 - uy) / dy; z = (m->y1 - uy) / dy; lo = fmaxf(lo, fminf(a, z)); hi = fminf(hi, fmaxf(a, z)); }
            if (hi > lo && hi < 1e5f && lo > -1e5f) {
                const float c = 0.65f * u;
                float q[8] = { ux + dx * lo - dy * c, uy + dy * lo + dx * c, ux + dx * hi - dy * c, uy + dy * hi + dx * c,
                               ux + dx * hi + dy * c, uy + dy * hi - dx * c, ux + dx * lo + dy * c, uy + dy * lo - dx * c };
                hk_quad(b, q, C_YEL_T, C_YEL_T);
            }
        }
    }
    for (i = 0; i < p->spots; i++) {
        const float x = m->x0 + p->spot[i].x * mw, y = m->y0 + p->spot[i].y * mh;
        if (!ON_MAP(p->spot[i])) continue;
        disc(b, x, y, 4.2f * u * k, 4.2f * u * k, C_INK, C_INK);
        disc(b, x, y, 2.8f * u * k, 2.8f * u * k, C_YEL_B, C_YEL_B);
    }
    for (i = 0; i < p->souls; i++) {
        const float x = m->x0 + p->soul[i].x * mw, y = m->y0 + p->soul[i].y * mh;
        if (!ON_MAP(p->soul[i])) continue;
        for (j = 0; j < 2; j++) {
            const float r = (j ? 5.2f : 7.4f) * u * k;
            float q[8] = { x - r, y, x, y - r, x + r, y, x, y + r };
            hk_quad(b, q, j ? C_RED_T : C_INK, j ? C_RED_B : C_INK);
        }
    }
    for (i = 0; i < p->names; i++) {            /* the places round it, kept on the picture */
        const float s = (p->city ? 5.8f : 6.5f) * u, tw = text_width(p->name[i], s) + 13 * u;
        if (b->cap - b->n < 7200) break;        /* you and the area's name come first */
        float x = m->x0 + p->at[i].x * mw - tw / 2, y = m->y0 + p->at[i].y * mh + (p->city ? 6 : -6) * u;
        x = fminf(fmaxf(x, m->x0 + 3 * u), m->x1 - tw - 3 * u);
        y = fminf(fmaxf(y, m->y0 + 12 * u), m->y1 - 16 * u);
        if (p->city) {                          /* and the city's off each other, above or below */
            static const float step[] = { 0, 1, -1, 2, -2, 3, -3 };
            const float high = 12.5f * u, y0 = y;
            for (j = 0; j < 7; j++) {
                int q;
                y = y0 + step[j] * high;
                if (y < m->y0 + 12 * u || y > m->y1 - 16 * u) continue;
                for (q = 0; q < i && !(x < put[q][1] && x + tw > put[q][0] && fabsf(y - put[q][2]) < high * 0.96f); q++) {}
                if (q == i) break;
            }
            if (j == 7) y = y0;
            put[i][0] = x; put[i][1] = x + tw; put[i][2] = y;
        }
        {
            const int n1 = b->n;
            hk_tape_label(b, p->name[i], x, y, s, 0.7f * u, 71 + i, i & 1 ? 0.02f : -0.02f, p->city && p->seen[i] == 2);
            if (p->city && !p->seen[i]) fade_since(b, n1, 0.55f);
        }
    }
    if (p->here && ON_MAP(p->you)) {
        const float x = m->x0 + p->you.x * mw, y = m->y0 + p->you.y * mh, dx = p->face.x, dy = p->face.y;
        for (j = 0; j < 2; j++) {
            const float r = (j ? 10 : 14) * u * k;
            const uint32_t c = j ? C_YEL_T : C_INK;
#define YOU(f, s) x + dx * r * (f) - dy * r * (s), y + dy * r * (f) + dx * r * (s)
            tri(b, YOU(1.0f, 0), c, YOU(-0.8f, 0.8f), c, YOU(-0.35f, 0), c);
            tri(b, YOU(1.0f, 0), c, YOU(-0.35f, 0), c, YOU(-0.8f, -0.8f), c);
#undef YOU
        }
    }
#undef ON_MAP
    if (p->area[0]) {
        const float most = mw, tw = text_width(p->area, 15 * u) + 20 * u, s = tw > most ? 15 * u * most / tw : 15 * u;
        hk_tape_label(b, p->area, m->x0 - 21 * u, m->y0 - 25 * u, s, 1.1f * u, 31, -0.03f, 0);
    }
    if (p->age < 0.18f) fade_since(b, n0, ease_out(p->age / 0.18f));
    return b->n - n0;
}

/* ---- The GG notebook ------------------------------------------------------
 * The owner's pick, Dec 31, 2026: a challenge a strip, ticked in paint. */
static void book_tick(HkBuf *b, float x, float y, float s)
{
    static const float at[3][2] = { { -0.45f, 0 }, { -0.10f, 0.38f }, { 0.62f, -0.55f } };
    int j, k;
    for (j = 0; j < 2; j++)
        for (k = 0; k < 2; k++) {
            const float r = (j ? 0.13f : 0.20f) * s, ax = x + at[k][0] * s, ay = y + at[k][1] * s, bx = x + at[k + 1][0] * s, by = y + at[k + 1][1] * s;
            const float dx = bx - ax, dy = by - ay, l = sqrtf(dx * dx + dy * dy), nx = -dy / l * r, ny = dx / l * r;
            const uint32_t c = j ? C_YEL_T : C_INK;
            float q[8] = { ax + nx, ay + ny, bx + nx, by + ny, bx - nx, by - ny, ax - nx, ay - ny };
            hk_quad(b, q, c, c);
            disc(b, ax, ay, r, r, c, c);
            disc(b, bx, by, r, r, c, c);
        }
}

int hk_draw_book(HkBuf *b, const HkBook *k, float w, float h)
{
    const float u = h / 480.0f, side = 40 * u;
    const int n0 = b->n;
    int i, n = 0;
    float s = 30 * u, tw = text_width("GG NOTEBOOK", s), at, room;
    char num[32];
    page_wall(b, w, h);
    paint_word(b, "GG NOTEBOOK", 34 * u + tw / 2, 48 * u, s, -0.045f, C_WHITE, C_WHITE, C_CYAN_B, 0x1, 0);
    room = w - side - (34 * u + tw + 36 * u);
    s = 27 * u;
    if (text_width(k->area, s) > room) s *= room / text_width(k->area, s);
    at = w - side - text_width(k->area, s) / 2;
    {
        const int n1 = b->n;
        paint_word(b, k->area, at, 50 * u, s, -0.03f, C_YEL_T, C_YEL_B, C_CYAN_B, 0x90, 0);
        if (k->age < DK_POP_S) scale_since(b, n1, at, 50 * u, 0.75f + 0.25f * ease_back(k->age / DK_POP_S));
    }
    for (i = 0; i < k->n; i++) {
        const float y = (106 + i * 53) * u, x = (92 + (i * 7) % 15) * u, late = k->age - 0.04f * i;
        const int n1 = b->n;
        snprintf(num, sizeof num, "%d", i + 1);
        label(b, num, 48 * u, y + 2 * u, 20 * u, k->done[i] ? C_YEL_T : C_DIM);
        s = 17 * u;
        tw = text_width(k->text[i], s);
        if (tw > w - x - 92 * u) { s *= (w - x - 92 * u) / tw; tw = w - x - 92 * u; }
        hk_tape_label(b, k->text[i], x, y + (17 * u - s) / 2, s, 1.2f * u, 31 + 11 * i, i & 1 ? 0.007f : -0.008f, 0);
        if (k->done[i]) book_tick(b, x + tw + 44 * u, y + 11 * u, 24 * u);
        if (late < 0.16f) {
            const float in = late > 0 ? ease_out(late / 0.16f) : 0;
            move_since(b, n1, -(1 - in) * 40 * u, 0);
            fade_since(b, n1, in);
        }
        n += k->done[i] != 0;
    }
    if (k->n) snprintf(num, sizeof num, "%d OF %d", n, k->n);
    else snprintf(num, sizeof num, "%s", "NOTHING YET");
    label(b, num, w - side - text_width(num, 20 * u), h - 66 * u, 20 * u, C_WHITE);
    tw = text_width("LEFT, RIGHT: OTHER AREAS", 10 * u);
    hk_tape_label(b, "LEFT, RIGHT: OTHER AREAS", w - side - tw - 12 * u, h - 38 * u, 10 * u, u, 77, 0.006f, 0);
    return b->n - n0;
}

/* ---- Change skater --------------------------------------------------------
 * The owner's pick, Dec 31, 2026: a rack of tapes, a skater on each, and the
 * picked one's pulled out. */
static void rack_at(float w, float h, float *L, float *T, float *R, float *B)
{
    const float u = h / 480.0f;
    *R = w - 34 * u;
    *L = *R - fminf(268 * u, w * 0.36f);
    *T = 96 * u;
    *B = *T + (*R - *L) * 210.0f / 268.0f;
}

int hk_draw_skaters(HkBuf *b, const HkRack *k, float w, float h, HkRect *face)
{
    const float u = h / 480.0f, X = 34 * u, Y = 96 * u, ch = 45 * u;
    const int n0 = b->n;
    float L, T, R, B, cw, v, tw = text_width("CHANGE SKATER", 30 * u);
    int i, n1;
    rack_at(w, h, &L, &T, &R, &B);
    cw = (L - 26 * u - X - 3 * 8 * u) / 4;
    page_wall(b, w, h);
    paint_word(b, "CHANGE SKATER", 34 * u + tw / 2, 48 * u, 30 * u, -0.045f, C_WHITE, C_WHITE, C_CYAN_B, 0x1, 0);
    for (i = 0; i < HK_RACK_SLOTS; i++) {
        const float x = X + (i % 4) * (cw + 8 * u), y = Y + (i / 4) * (ch + 10 * u);
        const int on = i == k->pick, there = k->on[i] && k->name[i] && k->name[i][0];
        const char *t = there ? k->name[i] : "";
        float s = 13 * u;
        n1 = b->n;
        round_rect(b, x - 2 * u, y - 2 * u, x + cw + 2 * u, y + ch + 2 * u, 5 * u, C_INK);
        if (!there) { round_rect(b, x, y, x + cw, y + ch, 4 * u, RGBA(22, 23, 33, 255)); continue; }
        round_rect(b, x, y, x + cw, y + ch, 4 * u, on ? C_YEL_B : C_PLATE);
        rect(b, x + 5 * u, y + 9 * u, x + cw - 5 * u, y + ch - 9 * u, on ? C_YEL_T : C_TAPE_T, on ? C_YEL_T : C_TAPE_B);
        if (text_width(t, s) > cw - 22 * u) s *= (cw - 22 * u) / text_width(t, s);
        label(b, t, x + cw / 2 - text_width(t, s) / 2, y + ch / 2 - s / 2, s, C_INK);
        if (k->on[i] == 2 && !on) fade_since(b, n1, 0.5f);      /* you: not one to change to */
        if (on && k->pick_age < DK_POP_S) scale_since(b, n1, x + cw / 2, y + ch / 2, 0.88f + 0.12f * ease_back(k->pick_age / DK_POP_S));
    }
    v = (R - L) / (268 * u);                    /* the tape, pulled out */
    n1 = b->n;
    page_plate(b, L, T, R, B, u * v);
    rect(b, L + 14 * u * v, T + 13 * u * v, R - 14 * u * v, T + 50 * u * v, C_YEL_T, C_YEL_B);
    label(b, "SIDE B", L + 24 * u * v, T + 23 * u * v, 17 * u * v, C_INK);
    round_rect(b, L + 13 * u * v, T + 65 * u * v, R - 13 * u * v, T + 159 * u * v, 47 * u * v, C_RIM);
    round_rect(b, L + 14 * u * v, T + 66 * u * v, R - 14 * u * v, T + 158 * u * v, 46 * u * v, C_WINDOW);
    reel(b, L + 58 * u * v, T + 112 * u * v, 34 * u * v, 2.6f * u * v, k->clock * 1.4f, 0);
    reel(b, R - 58 * u * v, T + 112 * u * v, 34 * u * v, 2.6f * u * v, k->clock * 1.4f + 0.7f, 0);
    face->x0 = (L + R) / 2 - 37 * u * v; face->x1 = (L + R) / 2 + 37 * u * v;
    face->y0 = T + 75 * u * v; face->y1 = T + 149 * u * v;
    if (!k->face) {                             /* no picture: the tape itself */
        const float y = (face->y0 + face->y1) / 2, r = 13 * u * v, x0 = L + 96 * u * v, x1 = R - 96 * u * v;
        rect(b, x0, y - r, x1, y + r, C_PRIMER, C_PRIMER);
        rect(b, x0, y - r, x0 + (x1 - x0) * 0.6f, y + r, C_YEL_T, C_YEL_B);
    }
    return b->n - n0;
}

int hk_draw_skater_name(HkBuf *b, const HkRack *k, float w, float h)
{
    const float u = h / 480.0f;
    const int n0 = b->n;
    float L, T, R, B, s = 41 * u, cx, tw;
    const char *t = k->pick >= 0 && k->pick < HK_RACK_SLOTS && k->name[k->pick] ? k->name[k->pick] : "";
    rack_at(w, h, &L, &T, &R, &B);
    if (!t[0]) return 0;
    if ((tw = text_width(t, s)) > R - L) s *= (R - L) / tw;
    cx = (L + R) / 2;
    paint_word(b, t, cx, B + 18 * u, s, -0.06f, C_YEL_T, C_YEL_B, C_CYAN_B, 0x22, 1);
    if (k->pick_age < DK_POP_S) scale_since(b, n0, cx, B + 18 * u, 0.7f + 0.3f * ease_back(k->pick_age / DK_POP_S));
    if (k->on[k->pick] == 2) hk_tape_label(b, "THAT'S YOU", cx - text_width("THAT'S YOU", 11 * u) / 2 - 7 * u, B + 62 * u, 11 * u, u, 43, 0.012f, 0);
    return b->n - n0;
}

static int notice_name(const char *t, char *name, size_t cap, const char **rest)
{
    size_t n = 0;
    *rest = t;
    if (*t != '"') return 0;
    while (t[n + 1] && t[n + 1] != '"') n++;
    if (!n || t[n + 1] != '"' || n >= cap) return 0;
    memcpy(name, t + 1, n);
    name[n] = 0;
    for (t += n + 2; *t == ' '; t++) {}
    *rest = t;
    return 1;
}

static void talk_notice(HkBuf *b, const HkState *s, const HkTalk *k, float w, float h, float u)
{
    const HkDeckAnim *an = s->anim;
    const float age = an ? an->notice_age : DK_LONG_AGO, out = an ? an->notice_out : 0;
    const float x = 46 * u, most = w / 2 - 70 * u - x;      /* whoever has joined stands in the middle */
    const int n0 = b->n;
    TalkRow row[TALK_ROWS];
    char name[20], part[256];
    const char *rest;
    float y = h * 0.62f, t = 13 * u, px, py = y, tape;
    int i, rows, n1;
    if (notice_name(k->text, name, sizeof name, &rest)) {
        float size = 58 * u, tw = text_width(name, size);
        if (tw > most) { size *= most / tw; tw = most; }
        paint_word(b, name, x + tw / 2, y, size, -0.06f, C_YEL_T, mix_col(C_YEL_T, C_YEL_B, 0.6f), C_CYAN_B, 0x5, 0);
        if (age < DK_NOTICE_IN_S) {
            const float f = 1 - age / DK_NOTICE_IN_S;
            scale_since(b, n0, x + tw / 2, y, 1 + 0.6f * f * f);
        }
        px = x + 0.45f * tw;
        py = y + 0.74f * size;
    } else {
        px = x;
        t = 15 * u;
    }
    n1 = b->n;
    rows = talk_fit(rest, &t, w / 2 - 50 * u - px, row, TALK_ROWS);
    tape = 0;
    for (i = 0; i < rows; i++, py += t + 10.5f * u) {
        const float in = 8 * u * (i & 1);
        memcpy(part, rest + row[i].a, (size_t)(row[i].z - row[i].a));
        part[row[i].z - row[i].a] = 0;
        tape = in + hk_tape_label(b, part, px + in, py, t, u, 49 + 6 * i, i & 1 ? -0.008f : 0.012f, i == rows - 1);
    }
    if (k->button) talk_press(b, s, 2, px + tape + 12 * u, py - 0.5f * t - 6.5f * u, 9 * u, C_WHITE, C_INK);
    if (age < 2 * DK_NOTICE_IN_S) fade_since(b, n1, age < DK_NOTICE_IN_S ? 0 : age / DK_NOTICE_IN_S - 1);
    if (out > 0) move_since(b, n0, -ease_out(out) * (w / 2 + 40 * u), 0);
}

int hk_draw_talk(HkBuf *b, const HkState *s, float w, float h, HkFace *face)
{
    const HkDeckAnim *an = s->anim;
    const float u = h / 480.0f;
    const int n0 = b->n;
    if (face) face->x = face->y = face->s = 0;
    if (an ? an->notice_out < 1 && an->news.text[0] : s->news.show) talk_notice(b, s, an ? &an->news : &s->news, w, h, u);
    if (an ? an->bubble_up > 0 : s->bubble.show) talk_bubble(b, s, an ? &an->bubble : &s->bubble, an ? an->bubble_up : 1, w, u);
    if (an ? an->call_up > 0 : s->call.show) talk_call(b, s, an ? &an->call : &s->call, an ? an->call_up : 1, w, h, u, face);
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

/* ---- The Garage -----------------------------------------------------------
 * The owner's pick, Dec 31, 2026: the menu on the pause's wall, the line you
 * are on in wet paint and the rest on tape, with a tape beside it. Its pages
 * are the same: the settings painted as far as they are up, and a stage's best
 * five in the tape's place. */
#define GARAGE_SEEN 7           /* lines on the wall at once: a longer list goes by */

/* A tape on the wall, its reels turning. */
static void garage_tape(HkBuf *b, const char *t, float L, float T, float R, float clock, float u)
{
    const float v = (R - L) / (356 * u), z = u * v, cy = T + 134 * z, r = 38 * z, x0 = L + 120 * z, x1 = R - 120 * z;
    float s = 18 * z;
    page_plate(b, L, T, R, T + 224 * z, z);
    rect(b, L + 15 * z, T + 14 * z, R - 15 * z, T + 52 * z, C_YEL_T, C_YEL_B);
    if (text_width(t, s) > R - L - 50 * z) s *= (R - L - 50 * z) / text_width(t, s);
    label(b, t, L + 25 * z, T + 33 * z - s / 2, s, C_INK);
    round_rect(b, L + 14 * z, cy - r - 8 * z, R - 14 * z, cy + r + 8 * z, r + 8 * z, C_RIM);
    round_rect(b, L + 15.5f * z, cy - r - 6.5f * z, R - 15.5f * z, cy + r + 6.5f * z, r + 6.5f * z, C_WINDOW);
    reel(b, L + 62 * z, cy, r, 3.4f * z, clock * 1.4f, 0);
    reel(b, R - 62 * z, cy, r, 3.4f * z, clock * 1.4f + 0.7f, 0);
    rect(b, x0, cy - 15 * z, x1, cy + 15 * z, C_PRIMER, C_PRIMER);
    rect(b, x0, cy - 15 * z, x0 + (x1 - x0) * 0.55f, cy + 15 * z, C_YEL_T, C_YEL_B);
}

/* The list, the pick in its place among what can be seen of it. */
static void garage_list(HkBuf *b, const HkGarage *g, float x, float y, float room, float u)
{
    const int n = g->at[0], pick = g->at[1];
    int from = n > GARAGE_SEEN ? pick - GARAGE_SEEN / 2 : 0, i;
    if (from > n - GARAGE_SEEN) from = n - GARAGE_SEEN;
    if (from < 0) from = 0;
    for (i = 0; i < 2; i++)                     /* there is more this way */
        if (i ? from + GARAGE_SEEN < n : from > 0) {
            const float ax = x - 15 * u, ay = i ? y + 312 * u : y + 6 * u, r = i ? 6 * u : -6 * u;
            tri(b, ax - 6 * u, ay, C_YEL_T, ax + 6 * u, ay, C_YEL_T, ax, ay + r * 1.3f, C_YEL_T);
        }
    for (i = from; i < n && i < from + GARAGE_SEEN; i++) {
        const char *t = g->text[i];
        const float mark = g->done[i] || i == g->at[2] ? 46 * u : 0;
        const int n1 = b->n;
        float s = i == pick ? 32 * u : 18 * u, tw = text_width(t, s), most = room - mark - (i == pick ? 0 : 24 * u);
        if (tw > most) { s *= most / tw; tw = most; }
        if (i == pick) {
            y += i > from ? 14 * u : 4 * u;
            if (g->on[i]) paint_word(b, t, x + tw / 2, y + 14 * u, s, -0.045f, C_YEL_T, C_YEL_B, C_CYAN_B, 0x8, 0);
            else paint_word(b, t, x + tw / 2, y + 14 * u, s, -0.045f, C_DIM, C_DIM, C_INK, 0, 0);
            if (g->pick_age < DK_POP_S) scale_since(b, n1, x + tw / 2, y + 14 * u, 0.75f + 0.25f * ease_back(g->pick_age / DK_POP_S));
            if (mark) book_tick(b, x + tw + 31 * u, y + 10 * u, 22 * u);
            y += 62 * u;
        } else {
            hk_tape_label(b, t, x + (i % 3) * 4 * u, y + (18 * u - s) / 2, s, 1.2f * u, 31 + 9 * i, i & 1 ? 0.010f : -0.010f, 0);
            if (!g->on[i]) fade_since(b, n1, 0.45f);
            if (mark) book_tick(b, x + tw + 42 * u, y + 10 * u, 20 * u);
            y += 41 * u;
        }
    }
}

/* One setting's paint, as far as it is up. */
static void garage_meter(HkBuf *b, float x0, float x1, float y, float v, int on, float u)
{
    const float r = 13 * u;
    if (v > 1) v = 1;
    spray_fill(b, x0, x1, y - r, y - r, y + r, x1, 1.5f * u, 5, C_PRIMER, C_PRIMER, 0);
    if (v > 0.004f) spray_fill(b, x0, x1, y - r, y - r, y + r, x0 + (x1 - x0) * v, 1.5f * u, 9, on ? C_YEL_T : C_TAPE_T, on ? C_YEL_B : C_TAPE_B, 1);
}

static void garage_settings(HkBuf *b, const HkGarage *g, float w, float u)
{
    const float x = 44 * u, m = fminf(330 * u, w * 0.42f), end = w - 60 * u;
    int i, j;
    for (i = 0; i < g->at[0] && i < 3; i++) {
        const float y = (150 + i * 84) * u, tw = text_width(g->text[i], 38 * u);
        const int on = i == g->at[1], n1 = b->n;
        if (on) {
            paint_word(b, g->text[i], x + tw / 2, y + 12 * u, 38 * u, -0.045f, C_YEL_T, C_YEL_B, C_CYAN_B, 0x4, 0);
            if (g->pick_age < DK_POP_S) scale_since(b, n1, x + tw / 2, y + 12 * u, 0.75f + 0.25f * ease_back(g->pick_age / DK_POP_S));
        } else hk_tape_label(b, g->text[i], x + i * 4 * u, y, 21 * u, 1.3f * u, 31 + 9 * i, i & 1 ? 0.010f : -0.012f, 0);
        if (i) { garage_meter(b, m, end, y + 12 * u, g->vol[i - 1], on, u); continue; }
        for (j = 0; j < 2; j++) {               /* on or off, the one it is in paint */
            const char *t = j ? "OFF" : "ON";
            const float at = m + (j ? 118 * u : 0);
            if (j == !g->at[3]) paint_word(b, t, at + text_width(t, 32 * u) / 2, y + 12 * u, 32 * u, -0.05f, on ? C_YEL_T : C_WHITE, on ? C_YEL_B : C_WHITE, C_CYAN_B, 0x1, 0);
            else hk_tape_label(b, t, at, y + 2 * u, 18 * u, 1.2f * u, 81 + j, 0.015f, 0);
        }
    }
}

/* A stage's best five: who, their time or points, and the rank it earned. */
static void garage_best(HkBuf *b, const HkGarage *g, float L, float R, float T, float u)
{
    static const char *const nth[HK_GARAGE_BEST] = { "1ST", "2ND", "3RD", "4TH", "5TH" };
    int i, j;
    for (i = 0; i < HK_GARAGE_BEST; i++) {
        const float y = T + i * 58 * u;
        char part[3][HK_GARAGE_TEXT];
        const char *p = g->best[i];
        page_plate(b, L, y, R, y + 48 * u, u);
        label(b, nth[i], L + 14 * u, y + 17 * u, 14 * u, i ? C_DIM : C_YEL_T);
        for (j = 0; j < 3; j++) {
            size_t k = 0;
            while (*p && *p != '|' && k + 1 < sizeof part[j]) part[j][k++] = *p++;
            part[j][k] = 0;
            if (*p == '|') p++;
        }
        if (!part[0][0]) continue;
        {
            const float a = L + 64 * u, half = (R - a) * 0.5f;
            float s = 13 * u;
            if (text_width(part[0], s) > R - a - 14 * u) s *= (R - a - 14 * u) / text_width(part[0], s);
            label(b, part[0], a, y + 9 * u, s, C_WHITE);
            s = 13 * u;
            if (text_width(part[1], s) > half) s *= half / text_width(part[1], s);
            label(b, part[1], a, y + 27 * u, s, i ? C_WHITE : C_YEL_T);
            s = 11 * u;
            if (text_width(part[2], s) > half - 20 * u) s *= (half - 20 * u) / text_width(part[2], s);
            label(b, part[2], R - 14 * u - text_width(part[2], s), y + 28 * u, s, C_CYAN_T);
        }
    }
}

static float garage_wide(const HkGarage *g, float w, float u) { return g->page == HK_GARAGE_STAGES ? fminf(396 * u, w * 0.50f) : fminf(356 * u, w * 0.42f); }

int hk_draw_garage(HkBuf *b, const HkGarage *g, float w, float h)
{
    static const char *const title[HK_GARAGE_PAGES] = { "GARAGE", "SYSTEM", "SETTINGS", "PRACTICE", "MUSIC", "TEST RUN", "" };
    const float u = h / 480.0f, in = g->age < 0.18f ? ease_out(g->age / 0.18f) : 1;
    const char *t = g->page == HK_GARAGE_STAGES ? g->line : title[g->page];
    const float wide = garage_wide(g, w, u), R = w - 40 * u, L = R - wide;
    const int n0 = b->n;
    float s = 38 * u;
    int n1, i, learned = 0;
    page_wall(b, w, h);
    if (text_width(t, s) > w - 80 * u) s *= (w - 80 * u) / text_width(t, s);
    paint_word(b, t, 34 * u + text_width(t, s) / 2, 52 * u, s, -0.05f, C_WHITE, C_WHITE, C_CYAN_B, 0x1, 0);
    n1 = b->n;
    if (g->page == HK_GARAGE_SETTINGS) return b->n - n0;
    if (g->page == HK_GARAGE_STAGES) garage_best(b, g, L, R, 112 * u, u);
    else {
        const float z = wide / 356, T = 112 * u, B = T + 224 * z + 18 * u;
        char say[HK_GARAGE_TEXT + 4];
        garage_tape(b, g->page == HK_GARAGE_SONGS && g->more[0] ? g->more : "SIDE B", L, T, R, g->clock, u);
        for (i = 0; i < g->at[0]; i++) learned += g->done[i] != 0;
        if (g->page == HK_GARAGE_LESSONS) snprintf(say, sizeof say, "%d OF %d DONE", learned, g->at[0]);
        else snprintf(say, sizeof say, "%s%s", g->page == HK_GARAGE_SONGS && g->line[0] ? "BY " : "", g->line);
        if (say[0]) {                           /* under it, on up to two strips */
            TalkRow row[2];
            const int rows = (s = 15 * u, talk_fit(say, &s, wide - 16 * u, row, 2));
            for (i = 0; i < rows; i++) {
                char part[sizeof say];
                memcpy(part, say + row[i].a, (size_t)(row[i].z - row[i].a));
                part[row[i].z - row[i].a] = 0;
                hk_tape_label(b, part, L - 4 * u + i * 8 * u, B + i * (s + 13 * u), s, 1.1f * u, 71 + 6 * i, i ? 0.008f : -0.010f, i == rows - 1);
            }
        }
    }
    fade_since(b, n1, in);
    return b->n - n0;
}

int hk_draw_garage_list(HkBuf *b, const HkGarage *g, float w, float h)
{
    const float u = h / 480.0f, x = 36 * u, in = g->age < 0.18f ? ease_out(g->age / 0.18f) : 1;
    const int n0 = b->n;
    if (g->page == HK_GARAGE_SETTINGS) garage_settings(b, g, w, u);
    else garage_list(b, g, x, 112 * u, w - 40 * u - garage_wide(g, w, u) - x - 26 * u, u);
    move_since(b, n0, -(1 - in) * 50 * u, 0);
    fade_since(b, n0, in);
    return b->n - n0;
}

/* ---- A mission's briefing -------------------------------------------------
 * The owner's pick, Dec 31, 2026: the course painted across a wall. */
const char *hk_mission_text(int kind)
{
    static const char *const k[HK_BRIEF_KINDS] = { "STREET TAG", "STREET CHALLENGE", "SHOWDOWN", "CITY RUSH", "FLAG", "GRAFFITI WARS",
        "TAGGER'S TAG", "BALL HOG", "URBAN BATTLE", "JET GRAFFITI", "JET TECH", "JET DASH", "JET FLAG" };
    return kind >= 0 && kind < HK_BRIEF_KINDS ? k[kind] : "";
}

#define BRIEF_MAP_RATIO (360.0f / 800.0f)       /* PH_MAP_WALL_H over _W */
int hk_draw_brief(HkBuf *b, float w, float h, HkRect *map)
{
    const float u = h / 480.0f, mw = fminf(w - 44 * u, 316 * u / BRIEF_MAP_RATIO), mh = mw * BRIEF_MAP_RATIO;
    const int n0 = b->n;
    page_wall(b, w, h);
    map->x0 = (w - mw) / 2; map->x1 = map->x0 + mw;
    map->y0 = 72 * u + (316 * u - mh) / 2; map->y1 = map->y0 + mh;
    return b->n - n0;
}

/* A stroke of paint with round ends. */
static void round_stroke(HkBuf *b, float ax, float ay, float bx, float by, float r, uint32_t c)
{
    const float dx = bx - ax, dy = by - ay, l = sqrtf(dx * dx + dy * dy) + 1e-4f, nx = -dy / l * r, ny = dx / l * r;
    float q[8] = { ax + nx, ay + ny, bx + nx, by + ny, bx - nx, by - ny, ax - nx, ay - ny };
    hk_quad(b, q, c, c);
    disc(b, ax, ay, r, r, c, c);
    disc(b, bx, by, r, r, c, c);
}

/* The way round, painted on from its start, and running where it's wet. */
static void brief_way(HkBuf *b, const HkBrief *k, const HkRect *m, float u)
{
    const float mw = m->x1 - m->x0, mh = m->y1 - m->y0, z = mw / (702 * u);
    const float grown = k->map_age <= 0.2f ? 0 : ease_out(fminf((k->map_age - 0.2f) / 1.6f, 1));
    float x[HK_BRIEF_WAY + 1], y[HK_BRIEF_WAY + 1], far = 0, all = 0, hx, hy;
    int n = 0, i, j;
    if (k->ways < 2 || grown <= 0) return;
    for (i = 0; i < k->ways; i++) {             /* its points, but for those on top of each other */
        const float X = m->x0 + k->way[i].x * mw, Y = m->y0 + k->way[i].y * mh;
        if (n && hypotf(X - x[n - 1], Y - y[n - 1]) < 1.5f * u) continue;
        x[n] = X; y[n] = Y;
        if (n) all += hypotf(X - x[n - 1], Y - y[n - 1]);
        n++;
    }
    if (n < 2) return;
    hx = x[0]; hy = y[0];
    all *= grown;
    for (i = 1; i < n; i++) {                   /* cut where the paint has got to */
        const float l = hypotf(x[i] - x[i - 1], y[i] - y[i - 1]);
        if (far + l >= all) {
            const float f = (all - far) / l;
            x[i] = x[i - 1] + (x[i] - x[i - 1]) * f;
            y[i] = y[i - 1] + (y[i] - y[i - 1]) * f;
            n = i + 1;
            break;
        }
        far += l;
    }
    for (j = 0; j < 2; j++)
        for (i = 1; i < n; i++) round_stroke(b, x[i - 1], y[i - 1], x[i], y[i], (j ? 4.4f : 6.6f) * u * z, j ? C_YEL_T : C_INK);
    for (i = 4; i < n - 2; i += 9) {            /* the runs */
        const float dry = fminf(fmaxf((k->map_age - 0.6f - 1.2f * i / k->ways) / 0.7f, 0), 1);
        const float l = (9 + (i * 5) % 11) * u * z * ease_out(dry), X = x[i], Y = y[i] + 2 * u * z;
        if (dry <= 0) continue;
        rect(b, X - 2.7f * u * z, Y, X + 2.7f * u * z, Y + l, C_INK, C_INK);
        disc(b, X, Y + l, 3.4f * u * z, 4 * u * z, C_INK, C_INK);
        rect(b, X - 1.5f * u * z, Y, X + 1.5f * u * z, Y + l, C_YEL_T, C_YEL_B);
        disc(b, X, Y + l, 2.2f * u * z, 2.7f * u * z, C_YEL_B, C_YEL_B);
    }
    {                                           /* and its head, the way it goes */
        float dx, dy, l;
        for (i = n - 2; i > 0 && hypotf(x[n - 1] - x[i], y[n - 1] - y[i]) < 6 * u; i--) {}
        dx = x[n - 1] - x[i]; dy = y[n - 1] - y[i]; l = sqrtf(dx * dx + dy * dy) + 1e-4f;
        dx /= l; dy /= l;
        for (j = 0; j < 2; j++) {
            const float r = (j ? 13 : 18) * u * z;
            const uint32_t c = j ? C_YEL_T : C_INK;
            tri(b, x[n - 1] + dx * r, y[n - 1] + dy * r, c, x[n - 1] - (dx * 0.7f + dy * 0.95f) * r, y[n - 1] - (dy * 0.7f - dx * 0.95f) * r, c,
                x[n - 1] - (dx * 0.7f - dy * 0.95f) * r, y[n - 1] - (dy * 0.7f + dx * 0.95f) * r, c);
        }
    }
    disc(b, hx, hy, 9.5f * u * z, 9.5f * u * z, C_INK, C_INK);
    disc(b, hx, hy, 7 * u * z, 7 * u * z, C_WHITE, C_WHITE);
}

static void brief_mark(HkBuf *b, int what, float x, float y, float s, int i)
{
    int j, k;
    switch (what) {
    case HK_MARK_TAG:
    case HK_MARK_POINT:
        disc(b, x, y, 5 * s, 5 * s, C_INK, C_INK);
        disc(b, x, y, 3.4f * s, 3.4f * s, what == HK_MARK_TAG ? C_YEL_B : C_WHITE, what == HK_MARK_TAG ? C_YEL_B : C_WHITE);
        break;
    case HK_MARK_FLAG:                          /* on its pole */
        round_stroke(b, x, y, x, y - 20 * s, 2.4f * s, C_INK);
        tri(b, x - 1 * s, y - 24 * s, C_INK, x + 19 * s, y - 15.5f * s, C_INK, x - 1 * s, y - 7 * s, C_INK);
        round_stroke(b, x, y, x, y - 20 * s, 1.1f * s, C_WHITE);
        tri(b, x + 1.2f * s, y - 20.5f * s, C_RED_T, x + 14 * s, y - 15.5f * s, C_RED_T, x + 1.2f * s, y - 10.5f * s, C_RED_B);
        break;
    case HK_MARK_BALL:
        disc(b, x, y, 9 * s, 9 * s, C_INK, C_INK);
        disc(b, x, y, 6.8f * s, 6.8f * s, C_YEL_T, C_YEL_B);
        break;
    case HK_MARK_PERSON:
    case HK_MARK_PLAYER:                        /* a head and shoulders */
        for (j = 0; j < 2; j++) {
            const uint32_t c = j ? what == HK_MARK_PLAYER ? C_YEL_T : C_WHITE : C_INK;
            const float g = j ? 0 : 1.8f * s;
            disc(b, x, y - 10 * s, 4 * s + g, 4 * s + g, c, c);
            round_rect(b, x - 6 * s - g, y - 5 * s - g, x + 6 * s + g, y + 3 * s + g, 3 * s, c);
        }
        break;
    case HK_MARK_STAR:
        for (j = 0; j < 2; j++)
            for (k = 0; k < 5; k++) {
                const float R = (j ? 9 : 13) * s, a = (k * 0.4f - 0.5f) * 3.14159265f, d = 0.2f * 3.14159265f;
                const uint32_t c = j ? C_RED_T : C_INK;
                const float x0 = x + cosf(a - d) * R * 0.45f, y0 = y + sinf(a - d) * R * 0.45f, x1 = x + cosf(a + d) * R * 0.45f, y1 = y + sinf(a + d) * R * 0.45f;
                tri(b, x + cosf(a) * R, y + sinf(a) * R, c, x1, y1, c, x0, y0, c);
                tri(b, x, y, c, x0, y0, c, x1, y1, c);
            }
        break;
    case HK_MARK_ENEMY:
        for (j = 0; j < 2; j++) {
            const float R = (j ? 5.2f : 7.6f) * s;
            float q[8] = { x - R, y, x, y - R, x + R, y, x, y + R };
            hk_quad(b, q, j ? C_RED_T : C_INK, j ? C_RED_B : C_INK);
        }
        break;
    case HK_MARK_EXIT:
    case HK_MARK_START: {
        const char *t = what == HK_MARK_EXIT ? "EXIT" : "START";
        hk_tape_label(b, t, x - text_width(t, 10.5f * s) / 2 - 8 * s, y + 10 * s, 10.5f * s, s, 41 + i, i & 1 ? 0.02f : -0.02f, 0);
        break;
    }
    default: break;                             /* the arrow says that there is a way round, no more */
    }
}

int hk_draw_brief_course(HkBuf *b, const HkBrief *k, float w, float h, const HkRect *m)
{
    const float u = h / 480.0f, mw = m->x1 - m->x0, mh = m->y1 - m->y0, z = 0.72f * u + 0.28f * mw / 702;
    const int n0 = b->n;
    int n1, i;
    float x, y;
#define ON_WALL(p) ((p).x > -0.04f && (p).x < 1.04f && (p).y > -0.06f && (p).y < 1.06f)
    if (k->map_age < 0) return 0;
    {
        brief_way(b, k, m, u);
        n1 = b->n;
        for (i = 0; i < k->marks; i++) {
            if (!ON_WALL(k->at[i])) continue;
            x = m->x0 + k->at[i].x * mw;
            y = m->y0 + k->at[i].y * mh;
            if (k->mark[i] == HK_MARK_LINE) {   /* from it to the next */
                if (i + 1 < k->marks && k->mark[i + 1] == HK_MARK_LINE && ON_WALL(k->at[i + 1])) {
                    const float x1 = m->x0 + k->at[i + 1].x * mw, y1 = m->y0 + k->at[i + 1].y * mh;
                    round_stroke(b, x, y, x1, y1, 5 * z, C_INK);
                    round_stroke(b, x, y, x1, y1, 3 * z, C_CYAN_B);
                    i++;
                }
                continue;
            }
            if (b->cap - b->n < 9000) break;    /* the places' names come first */
            brief_mark(b, k->mark[i], x, y, z, i);
        }
        for (i = 0; i < k->names && b->cap - b->n >= 6000; i++) {
            const float ns = 9 * z, nw = text_width(k->name[i], ns) + 16 * z;
            if (!ON_WALL(k->name_at[i])) continue;
            x = fminf(fmaxf(m->x0 + k->name_at[i].x * mw - nw / 2, 10 * u), w - nw - 10 * u);
            y = m->y0 + k->name_at[i].y * mh - 8 * z;
            hk_tape_label(b, k->name[i], x, y, ns, 0.85f * z, 71 + i, i & 1 ? 0.02f : -0.02f, 0);
        }
        if (k->map_age < 0.3f) fade_since(b, n1, k->map_age / 0.3f);
    }
#undef ON_WALL
    return b->n - n0;
}

int hk_draw_brief_words(HkBuf *b, const HkBrief *k, float w, float h)
{
    const float u = h / 480.0f, in = k->age < 0.2f ? ease_out(k->age / 0.2f) : 1, X = 34 * u, room = w - 2 * X;
    const char *t = hk_mission_text(k->kind);
    char press[24];
    float s = 46 * u, tw = text_width(t, s), aw;
    const int n0 = b->n;
    int n1, i;
    /* the kind of mission, and the area beside it, or under it for want of room */
    n1 = b->n;
    if (tw > room * 0.8f) { s *= room * 0.8f / tw; tw = room * 0.8f; }
    paint_word(b, t, X + tw / 2, 48 * u, s, -0.04f, C_WHITE, C_WHITE, C_CYAN_B, 0x5, 0);
    if (k->area[0]) {
        float as = 17 * u;
        aw = text_width(k->area, as) + 22 * u;
        if (aw > room) { as *= room / aw; aw = room; }
        if (X + tw + 18 * u + aw <= w - 20 * u) hk_tape_label(b, k->area, X + tw + 18 * u, 38 * u, as, 1.2f * u, 23, -0.02f, 0);
        else hk_tape_label(b, k->area, X + 18 * u, 82 * u, as, 1.2f * u, 23, -0.02f, 0);
    }
    move_since(b, n1, -(1 - in) * 60 * u, 0);
    /* what to do, on up to three strips, clear of the press */
    s = 36 * u;
    snprintf(press, sizeof press, "PRESS %s", k->key[0] ? k->key : "A");
    aw = text_width(press, s);
    if (aw > w * 0.36f) { s *= w * 0.36f / aw; aw = w * 0.36f; }
    n1 = b->n;
    if (k->line[0]) {
        TalkRow row[3];
        float ls = 14.5f * u;
        const int rows = talk_fit(k->line, &ls, w - 2 * X - aw - 46 * u, row, 3);
        const float step = ls + 12 * u;
        for (i = 0; i < rows; i++) {
            char part[sizeof k->line];
            memcpy(part, k->line + row[i].a, (size_t)(row[i].z - row[i].a));
            part[row[i].z - row[i].a] = 0;
            hk_tape_label(b, part, X + i * 5 * u, h - 22 * u - (rows - i) * step, ls, 1.1f * u, 43 + 6 * i, i & 1 ? 0.005f : -0.006f, 0);
        }
    }
    move_since(b, n1, 0, (1 - in) * 30 * u);
    if (k->press) {                             /* it breathes, so it's seen to wait */
        const float cx = w - X - aw / 2 - 4 * u, cy = h - 50 * u;
        n1 = b->n;
        paint_word(b, press, cx, cy, s, -0.05f, C_YEL_T, C_YEL_B, C_CYAN_B, 0x22, 1);
        scale_since(b, n1, cx, cy, k->age < DK_POP_S ? 0.7f + 0.3f * ease_back(k->age / DK_POP_S) : 1 + 0.025f * sinf(k->clock * 4));
    }
    return b->n - n0;
}

/* ---- Split screen ---------------------------------------------------------
 * One cassette for everybody, across the line between their parts of the
 * screen (the owner's pick, Dec 31, 2026), so nobody has a whole deck in
 * theirs. A player's side of it is a tape with the name and the cans, the
 * boost, and the score, or the place and lap in a race; a pickup is stuck to
 * the end of it on masking tape. */
static uint32_t split_ink(int i, int low)
{
    static const uint32_t c[HK_SPLIT_SIDES][2] = { { C_YEL_T, C_YEL_B }, { C_PINK_T, C_PINK_B }, { C_CYAN_T, C_CYAN_B }, { C_RED_T, C_RED_B } };
    return c[i & 3][low];
}

static void split_fit(HkBuf *b, const char *t, float x, float y, float size, float most, uint32_t c)
{
    const float wide = text_width(t, size), k = wide > most ? most / wide : 1;
    label(b, t, x, y + size * (1 - k) / 2, size * k, c);
}

static void split_side(HkBuf *b, const HkSplitSide *s, int i, float x, float y, float cw, float u)
{
    static const char *const nth[] = { "1ST", "2ND", "3RD", "4TH" };
    const uint32_t t0 = split_ink(i, 0), t1 = split_ink(i, 1), on = i == 3 ? C_WHITE : C_INK;
    const float f = s->health < 0 ? 0 : s->health > 1 ? 1 : s->health, my = y + 24 * u, mh = 8 * u;
    float right = x + cw - 10 * u;                   /* the letters lean, so the last one needs room */
    char t[24];
    rect(b, x, y, x + cw, y + 20 * u, t0, t1);
    if (s->cans) {
        snprintf(t, sizeof t, "%d", s->can < 0 ? 0 : s->can > 999 ? 999 : s->can);
        right -= text_width(t, 12 * u);
        label(b, t, right, y + 4 * u, 12 * u, on);
        right -= 9 * u;
        pick_glyph(b, HK_PICK_CAN, right, y + 10 * u, 14 * u, on, t0);
        right -= 9 * u;
    }
    if (s->name[0]) snprintf(t, sizeof t, "%s", s->name);
    else snprintf(t, sizeof t, "P%d", i + 1);
    split_fit(b, t, x + 7 * u, y + 4.5f * u, 11 * u, right - x - 8 * u, on);
    if (s->boost) {
        spray_fill(b, x, x + cw, my, my, my + mh, x + cw, u, 5 + i, C_PRIMER, C_PRIMER, 0);
        if (s->health_trail > f) spray_fill(b, x, x + cw, my, my, my + mh, x + cw * (s->health_trail > 1 ? 1 : s->health_trail), u, 8, C_WHITE, C_WHITE, 0);
        if (f > 0) spray_fill(b, x, x + cw, my, my, my + mh, x + cw * f, u, 9 + i, t0, t1, 1);
    }
    if (s->place || s->lap) {                       /* with a score too, everything a little smaller */
        const float z = s->score ? 11 * u : 15 * u, ty = y + 37 * u + (17 * u - z) / 2;
        float at = x + cw - 5 * u;
        if (s->lap) {
            snprintf(t, sizeof t, "%d/%d", s->lap_now, s->laps);
            at -= text_width(t, z);
            label(b, t, at, ty, z, C_WHITE);
            at -= text_width("LAP", z * 0.6f) + 5 * u;
            label(b, "LAP", at, ty + z * 0.36f, z * 0.6f, C_DIM);
            at -= 8 * u;
        }
        if (s->place && s->nth >= 1 && s->nth <= 4) {
            const char *p = nth[s->nth - 1];
            label(b, p, s->score ? at - text_width(p, z) : x, ty, z, s->nth == 1 ? C_YEL_T : C_WHITE);
        }
        if (s->score) {
            const char *p = (grouped(t, sizeof t, s->points, ','), t);
            split_fit(b, p, x, ty, z, cw * 0.42f, C_WHITE);
        }
    } else if (s->score) {
        const char *p = (grouped(t, sizeof t, s->points, ','), t);
        const float wide = text_width(p, 17 * u);
        split_fit(b, p, wide < cw ? x + (cw - wide) / 2 : x, y + 37 * u, 17 * u, cw, C_WHITE);
    }
}

/* The way round, with a spot of paint for each on it, and a ring on whoever
 * has the ball. The first player's is on top of the others. */
static void split_line(HkBuf *b, const HkSplit *s, float x0, float x1, float y, float u)
{
    int i;
    rect(b, x0, y - 1.5f * u, x1, y + 1.5f * u, C_EMPTY, C_EMPTY);
    rect(b, x0 - 1 * u, y - 5 * u, x0 + 1 * u, y + 5 * u, C_DIM, C_DIM);
    for (i = 0; i < 6; i++)                          /* the end of it is chequered */
        rect(b, x1 + (i & 1 ? 2.5f : 0) * u, y + (-6 + 4 * (i / 2)) * u + (i & 1 ? 2 : 0) * u,
             x1 + (i & 1 ? 5 : 2.5f) * u, y + (-4 + 4 * (i / 2)) * u + (i & 1 ? 2 : 0) * u, C_WHITE, C_WHITE);
    if (s->ball >= 0) disc(b, x0 + (x1 - x0) * (s->ball > 1 ? 1 : s->ball), y, 8 * u, 8 * u, C_WHITE, C_WHITE);
    for (i = HK_SPLIT_SIDES - 1; i >= 0; i--) {
        const int k = s->kind[i];
        const float f = s->at[i] < 0 ? 0 : s->at[i] > 1 ? 1 : s->at[i], x = x0 + (x1 - x0) * f;
        if (k < 1 || k > 6) continue;
        disc(b, x, y, 6.4f * u, 6.4f * u, C_INK, C_INK);
        disc(b, x, y, 5 * u, 5 * u, k > 4 ? C_DIM : split_ink(k - 1, 0), k > 4 ? C_DIM : split_ink(k - 1, 1));
    }
}

/* Two stacked: a strip each, the upper player's above the line and the lower
 * one's below, the other way round. */
static void split_strip(HkBuf *b, const HkSplitSide *s, int i, float x, float y, float sw, float u)
{
    static const char *const nth[] = { "1ST", "2ND", "3RD", "4TH" };
    const uint32_t t0 = split_ink(i, 0), t1 = split_ink(i, 1);
    const float f = s->health < 0 ? 0 : s->health > 1 ? 1 : s->health, my = y + 7 * u, mh = 8 * u;
    char t[24];
#define AT(from, wide) (i ? x + sw - (from) * u - (wide) * u : x + (from) * u)
    rect(b, AT(0, 104), y, AT(0, 104) + 104 * u, y + 22 * u, t0, t1);
    if (s->name[0]) snprintf(t, sizeof t, "%s", s->name);
    else snprintf(t, sizeof t, "P%d", i + 1);
    split_fit(b, t, AT(0, 104) + 7 * u, y + 5.5f * u, 12 * u, 88 * u, C_INK);
    if (s->boost) {
        const float m0 = AT(114, 150), m1 = m0 + 150 * u;
        spray_fill(b, m0, m1, my, my, my + mh, m1, u, 5 + i, C_PRIMER, C_PRIMER, 0);
        if (s->health_trail > f) spray_fill(b, m0, m1, my, my, my + mh, m0 + 150 * u * (s->health_trail > 1 ? 1 : s->health_trail), u, 8, C_WHITE, C_WHITE, 0);
        if (f > 0) spray_fill(b, m0, m1, my, my, my + mh, m0 + 150 * u * f, u, 9 + i, t0, t1, 1);
    }
    if (s->cans) {
        const float c = AT(276, 52);
        snprintf(t, sizeof t, "%d", s->can < 0 ? 0 : s->can > 999 ? 999 : s->can);
        pick_glyph(b, HK_PICK_CAN, c + 8 * u, y + 11 * u, 15 * u, t0, C_PRIMER);
        split_fit(b, t, c + 18 * u, y + 5 * u, 13 * u, 32 * u, C_WHITE);
    }
    if (s->place || s->lap) {                       /* where the score would be, or before it and smaller */
        const float z = (s->score ? 12 : 17) * u, ty = y + 11.5f * u - z / 2, lap = z * 0.6f;
        const char *p = s->place && s->nth >= 1 && s->nth <= 4 ? nth[s->nth - 1] : "";
        float at, wide = text_width(p, z);
        t[0] = 0;
        if (s->lap) {
            snprintf(t, sizeof t, "%d/%d", s->lap_now, s->laps);
            wide += text_width("LAP", lap) + text_width(t, z) + 8 * u + (p[0] ? 14 * u : 0);
        }
        at = s->score ? AT(338, 112) : i ? AT(442, 110) + 2 * u : AT(442, 110) + 106 * u - wide;
        label(b, p, at, ty, z, s->nth == 1 ? C_YEL_T : C_WHITE);
        if (p[0]) at += text_width(p, z) + 14 * u;
        if (s->lap) {
            label(b, "LAP", at, ty + z * 0.36f, lap, C_DIM);
            label(b, t, at + text_width("LAP", lap) + 8 * u, ty, z, C_WHITE);
        }
    }
    if (s->score) {
        const char *p = (grouped(t, sizeof t, s->points, ','), t);
        const float wide = text_width(p, 17 * u), most = 92 * u, end = AT(454, 98) + 96 * u;
        split_fit(b, p, i ? AT(454, 98) + 2 * u : wide < most ? end - wide : end - most, y + 2.5f * u, 17 * u, most - 2 * u, C_WHITE);
    }
#undef AT
}

static int split_stacked(HkBuf *b, const HkSplit *s, float w, float h)
{
    const int n0 = b->n;
    float u = h / 480;
    if (w < 640 * u) u = w / 640;                    /* a narrow picture has it all smaller */
    {
        const float L = w / 2 - 290 * u, R = w / 2 + 290 * u, half = (s->line ? 47 : 38) * u, T = h / 2 - half, B = h / 2 + half;
        int i;
        small_plate(b, L, T, R, B, u);
        for (i = 0; i < 2; i++) {
            const float y = i ? B - 31 * u : T + 9 * u;
            split_strip(b, &s->side[i], i, L + 14 * u, y, R - L - 28 * u, u);
            if (s->side[i].item) {                   /* on the plate's edge, at the name's end */
                const int p0 = b->n;
                const float sd = 27 * u, cx = i ? R + 4 * u : L - 4 * u, cy = y + 11 * u;
                masking_tape(b, cx - sd * 0.56f, cy - sd * 0.48f, sd * 1.12f, sd * 0.96f, u, 31 + i);
                pick_glyph(b, s->side[i].pickup, cx, cy, sd * 0.72f, C_INK, C_TAPE_T);
                rotate_since(b, p0, cx, cy, i ? 0.05f : -0.05f);
                fade_since(b, p0, s->side[i].pickup_fade);
            }
        }
        if (s->line) split_line(b, s, L + 22 * u, R - 24 * u, h / 2, u);
        else rect(b, L + 14 * u, h / 2 - 0.8f * u, R - 14 * u, h / 2 + 0.8f * u, C_EMPTY, C_EMPTY);
    }
    return b->n - n0;
}

int hk_draw_split(HkBuf *b, const HkSplit *s, float w, float h)
{
    const int n0 = b->n, two = s->n == 2;
    const float u = h / 480, cw = 128 * u, ch = 56 * u, gap = 9 * u, pad = 8 * u, bar = s->line ? 17 * u : 0;
    const float R = w / 2 + gap * 2 + cw, L = w - R, high = two ? pad * 2 + ch + bar : pad * 4 + ch * 2 + bar;
    const float T = two ? h - 14 * u - high : (h - high) / 2, B = T + high, line = two ? B - pad - bar / 2 + 2 * u : h / 2;
    int i;
    if (s->n < 2 || s->n > HK_SPLIT_SIDES) return 0;
    if (two && s->stacked) return split_stacked(b, s, w, h);
    small_plate(b, L, T, R, B, u);
    for (i = 0; i < s->n; i++) {
        const int alone = s->n == 3 && i == 2;       /* the third has the middle of the bottom to itself */
        const float x = alone ? w / 2 - cw / 2 : i & 1 ? w / 2 + gap : w / 2 - gap - cw;
        const float y = i < 2 ? T + pad : B - pad - ch;
        split_side(b, &s->side[i], i, x, y, cw, u);
        if (s->side[i].item) {                       /* off the end of the tape, over the plate's edge */
            const int p0 = b->n, left = !alone && !(i & 1);
            const float sd = 27 * u, cx = alone ? x + cw + 22 * u : left ? L - 11 * u : R + 11 * u, cy = y + ch / 2;
            masking_tape(b, cx - sd * 0.56f, cy - sd * 0.48f, sd * 1.12f, sd * 0.96f, u, 31 + i);
            pick_glyph(b, s->side[i].pickup, cx, cy, sd * 0.72f, C_INK, C_TAPE_T);
            rotate_since(b, p0, cx, cy, left ? -0.05f : 0.05f);
            fade_since(b, p0, s->side[i].pickup_fade);
        }
    }
    {                                                /* the seams: between the sides, and between the rows */
        const float end = two ? T + pad + ch : s->n == 3 ? T + pad + ch : B - pad;
        if (s->n != 4) rect(b, w / 2 - 0.8f * u, T + pad, w / 2 + 0.8f * u, end, C_EMPTY, C_EMPTY);
        else {
            rect(b, w / 2 - 0.8f * u, T + pad, w / 2 + 0.8f * u, T + pad + ch, C_EMPTY, C_EMPTY);
            rect(b, w / 2 - 0.8f * u, B - pad - ch, w / 2 + 0.8f * u, B - pad, C_EMPTY, C_EMPTY);
        }
        if (!two && !s->line) rect(b, L + 12 * u, h / 2 - 0.8f * u, R - 12 * u, h / 2 + 0.8f * u, C_EMPTY, C_EMPTY);
    }
    if (s->line) split_line(b, s, L + 16 * u, R - 18 * u, line, u);
    return b->n - n0;
}
