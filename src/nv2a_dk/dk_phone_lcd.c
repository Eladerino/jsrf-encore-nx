/* dk_phone_lcd.c -- the Encore phone's screens (see dk_phone_lcd.h).
 *
 * The parts are ENCORE-LOOK's, cut to phone pixels: Paint for the picked
 * row and nothing else, masking Tape for titles and place names, the Reel
 * and the cassette, the kit's lettering. Rounding is to the nearest whole
 * with halves to even (lrint's default), which the approved pictures were
 * drawn with. */
#include "dk_phone_lcd.h"
#include "dk_phone_font.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t r, g, b; } Rgb;
/* Either display, as the drawing calls see it. */
typedef struct { uint8_t *p; int w, h; } Surf;

static const Rgb INK = { 12, 12, 18 }, WIN = { 10, 10, 15 }, F1 = { 34, 35, 44 }, LINE = { 48, 50, 62 },
    WHITE = { 248, 248, 242 }, GREY = { 168, 170, 182 }, DIM = { 104, 107, 122 },
    Y0 = { 255, 240, 140 }, Y1 = { 255, 230, 70 }, Y2 = { 250, 200, 30 }, Y3 = { 246, 172, 0 },
    C1 = { 124, 238, 255 }, C2 = { 60, 206, 244 }, C3 = { 16, 172, 226 }, C4 = { 8, 98, 140 },
    TAPE = { 66, 46, 40 }, PAPER = { 236, 230, 206 }, PAPER_LOW = { 206, 198, 170 },
    BAR = { 8, 8, 12 }, SHELL = { 44, 46, 57 }, SHELL_TOP = { 92, 96, 114 }, SHELL_LOW = { 26, 27, 35 },
    SHADE = { 6, 6, 9 }, RULE = { 40, 42, 54 };

static Surf lcd(PhLcd *s) { Surf f = { (uint8_t *)s->px, PH_LCD_W, PH_LCD_H }; return f; }

static int rnd_i(double v) { return (int)lrint(v); }

static void dot(Surf s, int x, int y, Rgb c)
{
    if (x < 0 || y < 0 || x >= s.w || y >= s.h) return;
    uint8_t *p = s.p + (y * s.w + x) * 3;
    p[0] = c.r; p[1] = c.g; p[2] = c.b;
}

static void box(Surf s, int x0, int y0, int x1, int y1, Rgb c)
{
    int x, y;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s.w) x1 = s.w;
    if (y1 > s.h) y1 = s.h;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) dot(s, x, y, c);
}

static void rbox(Surf s, int x0, int y0, int x1, int y1, Rgb c, int cut)
{
    box(s, x0 + cut, y0, x1 - cut, y1, c);
    box(s, x0, y0 + cut, x1, y1 - cut, c);
}

/* A filled disc; with x1 > x0, only inside that window. */
static void disc_in(Surf s, double cx, double cy, double r, Rgb c, int x0, int y0, int x1, int y1)
{
    int x, y;
    for (y = (int)floor(cy - r); y <= (int)ceil(cy + r); y++)
        for (x = (int)floor(cx - r); x <= (int)ceil(cx + r); x++) {
            if (x1 > x0 && (x < x0 || x >= x1 || y < y0 || y >= y1)) continue;
            if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r) dot(s, x, y, c);
        }
}
static void disc(Surf s, double cx, double cy, double r, Rgb c) { disc_in(s, cx, cy, r, c, 0, 0, 0, 0); }

/* The rough edges: the same number for the same place, every frame. */
static double rnd(uint32_t i, uint32_t seed)
{
    uint32_t x = i * 2654435761u ^ seed * 2246822519u;
    x ^= x >> 15; x *= 2246822519u;
    x ^= x >> 13; x *= 3266489917u;
    x ^= x >> 16;
    return (x & 0xFFFFFFu) / 16777215.0;
}

/* ---- lettering ------------------------------------------------------------ */

static const PhGlyph *glyph(char c)
{
    size_t i;
    for (i = 0; i < sizeof k_ph_small / sizeof k_ph_small[0]; i++)
        if (k_ph_small[i].c == c) return &k_ph_small[i];
    return NULL;
}

int ph_text_width(const char *s)
{
    int w = 0;
    for (; *s; s++) { const PhGlyph *g = glyph(*s); w += (g ? g->w : 2) + 1; }
    return w - 1;
}

/* Small letters from x, y; with c1 > c0, only the columns between them. */
static void small_in(Surf s, const char *t, int x, int y, Rgb c, int c0, int c1)
{
    int i, j;
    for (; *t; t++) {
        const PhGlyph *g = glyph(*t);
        if (!g) { x += 3; continue; }
        for (j = 0; j < 8; j++)
            for (i = 0; i < g->w; i++)
                if (g->r[j] >> (4 - i) & 1 && (c1 <= c0 || (x + i >= c0 && x + i < c1)))
                    dot(s, x + i, y + j, c);
        x += g->w + 1;
    }
}
static void small(Surf s, const char *t, int x, int y, Rgb c) { small_in(s, t, x, y, c, 0, 0); }

static const PhStroke *stroke(char c)
{
    size_t i;
    for (i = 0; i < sizeof k_ph_head / sizeof k_ph_head[0]; i++)
        if (k_ph_head[i].c == c) return &k_ph_head[i];
    return NULL;
}

/* cw, ch: a letter's box; t: the stroke; gap: between letters; one pixel of
 * lean for every `lean` rows. */
typedef struct { int cw, ch, t, gap, lean; } Kit;
static const Kit KIT4 = { 4, 7, 2, 2, 4 }, KIT5 = { 5, 7, 2, 2, 4 };

static int kit_width(const char *s, int cw)
{
    int x = 0;
    for (; *s; s++) {
        const PhStroke *k = stroke(*s);
        int q = *s == 'M' || *s == 'W' ? cw + 2 : cw;
        x += k ? rnd_i(k->w * q / 4.0) + 4 : cw / 2 + 2;
    }
    return x - 2;
}
int ph_head_width(const char *s) { return kit_width(s, 4); }

static int kit_in(Surf s, const char *q, int x, int y, Rgb c, Kit k, int c0, int c1)
{
    for (; *q; q++) {
        const PhStroke *g = stroke(*q);
        unsigned char cell[32][32];
        int cw = *q == 'M' || *q == 'W' ? k.cw + 2 : k.cw, i, j, n, u, v;
        const double *a;
        if (!g) { x += k.cw / 2 + 2; continue; }
        memset(cell, 0, sizeof cell);
        for (a = g->s; *a > -1.5; ) {
            if (*a < 0) { a++; continue; }
            if (a[2] < 0) { a += 2; continue; }    /* the stroke's last point */
            {
                int x0 = rnd_i(a[0] * cw / 4), y0 = rnd_i(a[1] * k.ch / 6);
                int x1 = rnd_i(a[2] * cw / 4), y1 = rnd_i(a[3] * k.ch / 6);
                n = abs(x1 - x0) > abs(y1 - y0) ? abs(x1 - x0) : abs(y1 - y0);
                if (n < 1) n = 1;
                for (i = 0; i <= n; i++) {
                    int X = rnd_i(x0 + (double)((x1 - x0) * i) / n), Y = rnd_i(y0 + (double)((y1 - y0) * i) / n);
                    for (v = 0; v < k.t; v++)
                        for (u = 0; u < k.t; u++)
                            if (Y + v < 32 && X + u < 32) cell[Y + v][X + u] = 1;
                }
            }
            a += 2;
        }
        for (j = 0; j < k.ch + k.t; j++) {
            int sh = k.lean ? (k.ch + k.t - 1 - j) / k.lean : 0;
            for (i = 0; i < 32; i++)
                if (cell[j][i] && (c1 <= c0 || (x + i + sh >= c0 && x + i + sh < c1)))
                    dot(s, x + i + sh, y + j, c);
        }
        x += rnd_i(g->w * cw / 4.0) + k.t + k.gap;
    }
    return x - k.gap;
}
static void kit(Surf s, const char *q, int x, int y, Rgb c, Kit k) { kit_in(s, q, x, y, c, k, 0, 0); }

void ph_text(char *out, int n, const char *u, int up)
{
    /* U+00C0 to U+017F with the accents off; '?' where there is no letter. */
    static const char latin[] =
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"
        "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRr"
        "SsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
    int o = 0;
    while (*u && o < n - 1) {
        unsigned c = (unsigned char)*u++, more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (c >= 0x80) {
            c &= more == 3 ? 7 : more == 2 ? 15 : 31;
            while (more-- && ((unsigned char)*u & 0xC0) == 0x80) c = c << 6 | ((unsigned char)*u++ & 63);
            if (c >= 0xC0 && c < 0xC0 + sizeof latin - 1) c = (unsigned char)latin[c - 0xC0];
            else if (c == 0x2018 || c == 0x2019 || c == 0x2BC) c = '\'';
            else if (c == 0x2010 || c == 0x2011 || c == 0x2013 || c == 0x2014) c = '-';
            else if (c == 0xA0 || c == 0x3000) c = ' ';
            else c = '?';
        }
        if (c < 32 || c == 127 || c == '_') c = ' ';
        if (up) {
            c = (unsigned)toupper((int)c);
            if (c != ' ' && !stroke((char)c)) c = c == '(' || c == ')' || c == '&' || c == ',' ? ' ' : '-';
        } else if (c != ' ' && !glyph((char)c)) c = '?';
        out[o++] = (char)c;
    }
    out[o] = 0;
}

/* ---- the look's parts ------------------------------------------------------ */

static void halftone(Surf s, int y0, int y1, Rgb c)
{
    int j, y, x;
    for (j = 0, y = y0; y < y1; j++, y += 3) {
        double r = (double)(y - y0) / (y1 - y0);
        for (x = 3 * (j % 2); x < s.w; x += 6) {
            if (r > .7) { box(s, x - 1, y, x + 2, y + 1, c); box(s, x, y - 1, x + 1, y + 2, c); }
            else if (r > .4) box(s, x, y, x + 2, y + 2, c);
            else if (r > .1) box(s, x, y, x + 1, y + 1, c);
        }
    }
}

static void ground(Surf s, Rgb top, Rgb bot)
{
    static const Rgb dots = { 31, 32, 42 };
    int y;
    for (y = 0; y < s.h; y++) {
        double f = lrint((double)y / s.h * 5) / 5.0;
        Rgb c;
        c.r = (uint8_t)(int)(top.r + (bot.r - top.r) * f);
        c.g = (uint8_t)(int)(top.g + (bot.g - top.g) * f);
        c.b = (uint8_t)(int)(top.b + (bot.b - top.b) * f);
        box(s, 0, y, s.w, y + 1, c);
    }
    halftone(s, 80, s.h, dots);
}
static void ground_plain(Surf s)
{
    static const Rgb top = { 24, 25, 34 }, bot = { 11, 11, 16 };
    ground(s, top, bot);
}

/* Torn masking tape: Encore's own, for names and titles. */
static void tape(Surf s, int x0, int y0, int w, int h, uint32_t seed)
{
    int j;
    for (j = 0; j < h; j++) {
        int a = (int)(rnd((uint32_t)j / 2, seed) * 2.9), b = (int)(rnd((uint32_t)j / 2, seed + 9) * 3.9);
        int l = x0 + (x0 > 0 ? a : 0);
        box(s, l + 1, y0 + j + 1, x0 + w - b + 1, y0 + j + 2, SHADE);
        box(s, l, y0 + j, x0 + w - b, y0 + j + 1, j < h - 2 ? PAPER : PAPER_LOW);
    }
}

typedef struct { double at; int len; } Drip;

/* The look's Paint: ragged edges, a pointed tip, mist, and drips that grow
 * out of the stroke's own edge in its own colour. Pinned: it never slides. */
static void paint(Surf s, int x0, int y0, int x1, int y1, uint32_t seed, const Drip *d, int nd, double grow, int mist)
{
    int n = x1 - x0, e = rnd_i(n * grow), i, j, k;
    for (i = 0; i < e; i++) {
        int a = (int)(rnd((uint32_t)i / 3, seed) * 2.4) - 1, b = (int)(rnd((uint32_t)i / 3, seed + 7) * 2.4) - 1;
        int tip = e > 4 && 3 - (e - 1 - i) > 0 ? 3 - (e - 1 - i) : 0;
        int t = y0 + a + tip * 2, q = y1 + b - tip * 2, h = q - t;
        for (j = t; j < q; j++) {
            double f = (double)(j - t) / h;
            dot(s, x0 + i, j, f < .42 ? Y1 : f < .76 ? Y2 : Y3);
        }
        if (h > 4 && rnd((uint32_t)i / 2, seed + 3) > .55) dot(s, x0 + i, t > 0 ? t : 0, Y0);
    }
    for (k = 0; k < nd; k++) {
        int l = d[k].len, thin = y1 - y0 < 6, edge[8], b0 = -99, t;
        i = x0 + (int)(n * d[k].at);
        if (i - x0 >= e - 4 || i - x0 < 2) continue;
        for (j = 0; j < 8; j++) {
            edge[j] = y1 + (int)(rnd((uint32_t)(i - 3 + j - x0) / 3, seed + 7) * 2.4) - 1;
            if (edge[j] > b0) b0 = edge[j];
        }
        for (j = 0; j < 8; j++) box(s, i - 3 + j, edge[j], i - 2 + j, b0, Y3);
        t = b0 + 1;
        if (thin) box(s, i - 1, b0, i + 2, b0 + 1, Y3);
        else if (l > 3) { box(s, i - 3, b0, i + 5, b0 + 1, Y3); box(s, i - 1, b0 + 1, i + 3, b0 + 2, Y3); t++; }
        else box(s, i - 2, b0, i + 4, b0 + 1, Y3);
        j = y1 + l + !thin;
        if (j < t + 1) j = t + 1;
        box(s, i, t, i + (thin ? 1 : 2), j, Y3);
        if (l > 4 && !thin) box(s, i, j, i + 1, j + 1, Y3);
    }
    if (mist)
        for (k = 0; k < n / 4; k++) {
            double f = rnd((uint32_t)k, seed + 11);
            int Y;
            if (f >= grow) continue;
            Y = rnd((uint32_t)k, seed + 13) < .5 ? y0 - 2 - (int)(rnd((uint32_t)k, seed + 5) * 2)
                                                 : y1 + 1 + (int)(rnd((uint32_t)k, seed + 6) * 2);
            dot(s, x0 + (int)(f * n), Y, Y3);
        }
}

static void spoke(Surf s, double cx, double cy, double a, double from, double to)
{
    int i, n = (int)ceil((to - from) / .5);
    for (i = 0; i < n; i++) {
        double q = from + i * .5;
        dot(s, rnd_i(cx + q * cos(a)), rnd_i(cy + q * sin(a)), INK);
    }
}

static void reel(Surf s, int cx, int cy, int r, double ang)
{
    int k;
    disc(s, cx, cy, r + 1.2, INK);
    disc(s, cx, cy, r + .3, WHITE);
    for (k = 0; k < 3; k++) spoke(s, cx, cy, ang + k * 2.0944 + 1.05, r * .7, r * .95);
    disc(s, cx, cy, r * .62, INK);
    disc(s, cx, cy, r * .46, C2);
    for (k = 0; k < (r >= 6 ? 3 : 1); k++) spoke(s, cx, cy, ang + k * 2.0944, r >= 6 ? 0 : r * .3, r * .5);
}

static void cassette(Surf s, int x, int y, int w, int h, double ang, double prog, const char *label, int scroll, int rr)
{
    static const Rgb drop = { 5, 5, 8 };
    const int screw[4][2] = { { 4, 4 }, { w - 5, 4 }, { 4, h - 5 }, { w - 5, h - 5 } };
    int lh = rr >= 7 ? 15 : 13, lx0 = x + 9, lx1 = x + w - 9, ly = y + 4, wy = ly + lh + 3, wh = rr * 2 + 7;
    int cy = wy + wh / 2, a = x + 13 + rr + 6, b = x + w - 14 - rr - 6, i, j, ww, ty;
    rbox(s, x + 2, y + 2, x + w + 2, y + h + 2, drop, 3);
    rbox(s, x, y, x + w, y + h, INK, 3);
    rbox(s, x + 1, y + 1, x + w - 1, y + h - 1, SHELL, 2);
    box(s, x + 3, y + 1, x + w - 3, y + 2, SHELL_TOP);
    box(s, x + 2, y + h - 4, x + w - 2, y + h - 1, SHELL_LOW);
    for (i = 0; i < 4; i++) {
        dot(s, x + screw[i][0], y + screw[i][1], GREY);
        dot(s, x + screw[i][0] - 1, y + screw[i][1], INK);
    }
    box(s, lx0, ly, lx1, ly + lh, Y2);
    box(s, lx0, ly, lx1, ly + lh / 2, Y1);
    box(s, lx0, ly + lh - 2, lx1, ly + lh, Y3);
    rbox(s, x + 12, wy, x + w - 12, wy + wh, INK, 3);
    rbox(s, x + 13, wy + 1, x + w - 13, wy + wh - 1, WIN, 3);
    disc_in(s, a, cy, rr + 1 + (1 - prog) * rr * 1.2, TAPE, x + 14, wy + 2, x + w - 14, wy + wh - 2);
    disc_in(s, b, cy, rr + 1 + prog * rr * 1.2, TAPE, x + 14, wy + 2, x + w - 14, wy + wh - 2);
    reel(s, a, cy, rr, ang);
    reel(s, b, cy, rr, ang);
    if (h > 55) {
        ty = wy + wh + 3;
        for (j = ty; j < y + h - 1; j++) {
            int o = (y + h - 1 - j) / 4;
            box(s, x + 24 + o, j, x + w - 24 - o, j + 1, j > ty ? F1 : SHELL_TOP);
        }
        for (i = -20; i <= 20; i += 40) box(s, x + w / 2 + i - 1, ty + 5, x + w / 2 + i + 2, ty + 8, INK);
        for (i = -9; i <= 9; i += 18) box(s, x + w / 2 + i - 1, ty + 7, x + w / 2 + i + 1, ty + 9, INK);
    }
    for (i = -2; i < 3; i++) box(s, x + w / 2 + i * 4, i % 2 ? cy + 2 : cy, x + w / 2 + i * 4 + 1, cy + 4, DIM);
    ty = ly + (lh - 9) / 2 + (lh % 2 == 0);
    ww = kit_width(label, 4) + 2;
    if (ww <= lx1 - lx0 - 6) kit_in(s, label, lx0 + (lx1 - lx0 - ww) / 2, ty, INK, KIT4, lx0 + 2, lx1 - 2);
    else {
        int o = scroll % (ww + 16);
        kit_in(s, label, lx0 + 4 - o, ty, INK, KIT4, lx0 + 2, lx1 - 2);
        kit_in(s, label, lx0 + 4 - o + ww + 16, ty, INK, KIT4, lx0 + 2, lx1 - 2);
    }
}

/* A small-letter name in the columns x0 to x1: still if it fits, else it
 * waits a second and then goes round, a pixel every third frame. */
static void name_in(Surf s, const char *t, int x0, int x1, int y, Rgb c, int frames)
{
    int w = ph_text_width(t), turn = w + 24, o;
    if (w <= x1 - x0) { small(s, t, x0, y, c); return; }
    frames %= 60 + turn * 3;
    o = frames < 60 ? 0 : (frames - 60) / 3;
    small_in(s, t, x0 - o, y, c, x0, x1);
    small_in(s, t, x0 - o + turn, y, c, x0, x1);
}

/* ---- the bars and the title ------------------------------------------------- */

static void status(Surf s, const char *clock)
{
    int i, x = s.w - 18;
    box(s, 0, 0, s.w, 11, BAR);
    box(s, 0, 11, s.w, 12, LINE);
    for (i = 0; i < 3; i++) { dot(s, 3 + i, 2 + i, C2); dot(s, 7 - i, 2 + i, C2); }
    box(s, 5, 3, 6, 9, C2);
    for (i = 0; i < 4; i++) box(s, 9 + i * 4, 8 - 2 * i, 12 + i * 4, 9, C2);
    if (clock) small(s, clock, (s.w - ph_text_width(clock)) / 2, 2, WHITE);
    box(s, x, 3, x + 13, 9, WHITE);
    box(s, x + 1, 4, x + 12, 8, BAR);
    box(s, x + 13, 5, x + 15, 7, WHITE);
    for (i = 0; i < 3; i++) box(s, x + 2 + i * 3, 5, x + 4 + i * 3, 7, Y1);
}

static void soft(Surf s, const char *l, const char *r, PhKeys k)
{
    int y = s.h - 13, w;
    box(s, 0, y, s.w, s.h, BAR);
    box(s, 0, y, s.w, y + 1, LINE);
    if (*l) {
        if (k.left) box(s, 0, y + 1, ph_text_width(l) + 14, s.h, WHITE);
        small(s, "<", 3, y + 3, k.left ? INK : GREY);
        small(s, l, 10, y + 3, k.left ? INK : WHITE);
    }
    if (*r) {
        w = ph_text_width(r);
        if (k.right) box(s, s.w - w - 14, y + 1, s.w, s.h, Y1);
        small(s, ">", s.w - 7, y + 3, k.right ? INK : Y1);
        small(s, r, s.w - 10 - w, y + 3, k.right ? INK : Y1);
    }
}

/* An app's title: ink on tape, one pixel crooked from the middle letter on. */
static void header(Surf s, const char *t)
{
    char a[16];
    uint8_t under[PH_LCD_W * 3];
    int w = kit_width(t, 5) + 16, half = ((int)strlen(t) + 1) / 2, x, y, m;
    if (half > 15) half = 15;
    memcpy(a, t, (size_t)half);
    a[half] = 0;
    memcpy(under, s.p + 31 * s.w * 3, sizeof under);
    tape(s, 0, 14, w, 15, 5);
    x = 7 + kit_width(a, 5) + 2;
    m = x + 1;
    for (y = 13; y < 31; y++) memcpy(s.p + (y * s.w + m) * 3, s.p + ((y + 1) * s.w + m) * 3, (size_t)(w + 3 - m) * 3);
    memcpy(s.p + (31 * s.w + m) * 3, under + m * 3, (size_t)(w + 3 - m) * 3);
    kit(s, a, 7, 17, INK, KIT5);
    kit(s, t + half, x, 16, INK, KIT5);
    box(s, w + 7, 27, s.w - 4, 28, LINE);
}

/* ---- the icons, 17 x 17; on: sitting on paint and moving ---------------------- */

typedef struct { uint8_t px[17 * 17 * 3]; uint8_t set[17 * 17]; } Icon;
static void ib(Icon *o, int x0, int y0, int x1, int y1, Rgb c)
{
    int x, y;
    for (y = y0 < 0 ? 0 : y0; y < y1 && y < 17; y++)
        for (x = x0 < 0 ? 0 : x0; x < x1 && x < 17; x++) {
            uint8_t *p = o->px + (y * 17 + x) * 3;
            p[0] = c.r; p[1] = c.g; p[2] = c.b;
            o->set[y * 17 + x] = 1;
        }
}
static void id1(Icon *o, int x, int y, Rgb c) { ib(o, x, y, x + 1, y + 1, c); }

static void icon_make(Icon *o, int app, int on, int t)
{
    const Rgb a = on ? INK : WHITE, f = on ? WHITE : C2;
    int i, b, n, u;
    memset(o, 0, sizeof *o);
    switch (app) {
    case PH_MAP: {
        static const Rgb pale = { 200, 240, 250 };
        static const int rt[5][2] = { { 4, 11 }, { 5, 10 }, { 6, 9 }, { 7, 9 }, { 8, 8 } };
        b = on ? t / 5 % 2 : 0;
        for (i = 0; i < 3; i++) {
            u = 1 + i * 5; n = (i + b) % 2;
            ib(o, u, 2 + n, u + 5, 14 + n, on ? WHITE : i != 1 ? C2 : pale);
            ib(o, u, 2 + n, u + 5, 3 + n, INK);
            ib(o, u, 13 + n, u + 5, 14 + n, INK);
            ib(o, u, 2 + n, u + 1, 14 + n, INK);
        }
        ib(o, 15, 2, 16, 14 + b, INK);
        for (i = 0; i < 5; i++) id1(o, rt[i][0], rt[i][1], INK);
        ib(o, 9, 3, 14, 7, INK); ib(o, 10, 4, 13, 6, on ? Y3 : Y1);
        ib(o, 10, 7, 13, 8, INK); ib(o, 11, 8, 12, 10, INK);
        break;
    }
    case PH_MUSIC:
        ib(o, 0, 3, 17, 14, a); ib(o, 1, 4, 16, 13, SHELL); ib(o, 2, 4, 15, 6, Y1); ib(o, 2, 7, 15, 12, INK);
        for (u = 5; u <= 11; u += 6) {
            ib(o, u - 1, 7, u + 2, 12, WHITE); ib(o, u - 2, 8, u + 3, 11, WHITE); id1(o, u, 9, INK);
            if (t / 4 % 2 == 0) { id1(o, u - 1, 9, C3); id1(o, u + 1, 9, C3); id1(o, u, 8, C3); id1(o, u, 10, C3); }
            else { id1(o, u - 1, 8, C3); id1(o, u + 1, 10, C3); id1(o, u - 1, 10, C3); id1(o, u + 1, 8, C3); }
        }
        break;
    case PH_GRAFFITI: {
        static const int sp[8][2] = { { 11, 3 }, { 13, 1 }, { 13, 3 }, { 13, 5 }, { 15, 0 }, { 15, 2 }, { 15, 4 }, { 15, 6 } };
        ib(o, 3, 6, 11, 17, on ? INK : WHITE); ib(o, 4, 7, 10, 16, on ? WHITE : Y1);
        ib(o, 4, 10, 10, 13, on ? INK : C3); ib(o, 4, 4, 10, 6, a); ib(o, 5, 2, 9, 4, on ? INK : GREY);
        for (i = 0; i < 8; i++) if (!on || (i + t / 3) % 4) id1(o, sp[i][0], sp[i][1], on ? C4 : C1);
        break;
    }
    case PH_SKATER:
        b = on ? t / 5 % 2 : 0;
        ib(o, 2, b, 9, 8 + b, a); ib(o, 3, 1 + b, 8, 8 + b, f); ib(o, 2, 7 + b, 16, 12 + b, a);
        ib(o, 3, 7 + b, 8, 11 + b, f); ib(o, 8, 8 + b, 15, 11 + b, f);
        ib(o, 3, 3 + b, 8, 4 + b, a); ib(o, 3, 5 + b, 8, 6 + b, a); ib(o, 1, 12 + b, 17, 13 + b, a);
        for (u = 1; u <= 13; u += 4) { ib(o, u, 13 + b, u + 3, 16 + b, a); id1(o, u + 1, 14 + b, on ? WHITE : INK); }
        break;
    case PH_HUD:
        ib(o, 0, 2, 17, 14, a); ib(o, 1, 3, 16, 13, SHELL); ib(o, 2, 4, 15, 7, Y1);
        n = on ? 4 + t / 3 % 9 : 9;
        ib(o, 2, 8, 15, 10, LINE); ib(o, 2, 8, 2 + n, 10, Y2); ib(o, 2, 11, 6, 12, WHITE);
        for (i = 0; i < 3; i++) ib(o, 8 + i * 3, 11, i < 2 ? 10 + i * 3 : 15, 12, i < 2 ? Y1 : DIM);
        break;
    default: {
        static const int sl[3][2] = { { 3, 10 }, { 8, 4 }, { 13, 11 } };
        for (i = 0; i < 3; i++) {
            int v = sl[i][1] + (on ? rnd_i(2 * sin(t * .3 + i * 2)) : 0);
            u = sl[i][0];
            ib(o, u, 1, u + 1, 16, a); ib(o, u - 2, v - 1, u + 3, v + 2, a);
            ib(o, u - 1, v, u + 2, v + 1, on ? WHITE : i == 1 ? Y1 : C2);
        }
    }
    }
}

static void icon(Surf s, int app, int x, int y, int zoom, int on, int t, int dim)
{
    Icon o;
    int i, j;
    icon_make(&o, app, on, t);
    for (j = 0; j < 17 * zoom; j++)
        for (i = 0; i < 17 * zoom; i++) {
            int k = j / zoom * 17 + i / zoom;
            if (o.set[k]) {
                Rgb c = { o.px[k * 3], o.px[k * 3 + 1], o.px[k * 3 + 2] };
                if (dim) {      /* its shape in greys */
                    int v = (c.r * 3 + c.g * 6 + c.b) / 10 * 2 / 5 + 12;
                    c.r = (uint8_t)v; c.g = (uint8_t)(v + 1); c.b = (uint8_t)(v + 8);
                }
                dot(s, x + i, y + j, c);
            }
        }
}

/* ---- the screens ------------------------------------------------------------- */

static void pin(Surf s, int x, int y)
{
    static const unsigned char r[7] = { 0x0E, 0x1F, 0x1B, 0x1F, 0x0E, 0x04, 0x04 };
    int i, j;
    for (j = 0; j < 7; j++) for (i = 0; i < 5; i++) if (r[j] >> (4 - i) & 1) dot(s, x + i, y + j, C3);
}

void ph_lcd_bars(PhLcd *p)
{
    static const Rgb top = { 30, 32, 43 }, bot = { 12, 12, 17 };
    static const PhKeys none = { 0, 0 };
    Surf s = lcd(p);
    ground(s, top, bot);
    status(s, NULL);
    soft(s, "", "", none);
}

/* ---- the map ---------------------------------------------------------------- */

static void seg(Surf s, float x0, float y0, float x1, float y1, Rgb c)
{
    float dx = x1 - x0, dy = y1 - y0, n = fabsf(dx) > fabsf(dy) ? fabsf(dx) : fabsf(dy);
    int i;
    for (i = 0; i <= (int)n; i++)
        dot(s, (int)floorf(x0 + dx * (float)i / n + .5f), (int)floorf(y0 + dy * (float)i / n + .5f), c);
}

static void arrow(Surf s, float x, float y, float dx, float dy, float r, Rgb c)
{
    static const float tip[4][2] = { { 8, 0 }, { -6, 6 }, { -2, 0 }, { -6, -6 } };
    float q[4][2];
    int i, k, X, Y, R = (int)(r * 9) + 2;
    for (i = 0; i < 4; i++) { q[i][0] = x + r * (tip[i][0] * dx + tip[i][1] * dy); q[i][1] = y + r * (tip[i][0] * dy - tip[i][1] * dx); }
    for (Y = (int)y - R; Y <= (int)y + R; Y++) for (X = (int)x - R; X <= (int)x + R; X++) {
        int in = 0;
        for (i = 0, k = 3; i < 4; k = i++)
            if ((q[i][1] > (float)Y) != (q[k][1] > (float)Y)
             && (float)X < (q[k][0] - q[i][0]) * ((float)Y - q[i][1]) / (q[k][1] - q[i][1]) + q[i][0]) in = !in;
        if (in) dot(s, X, Y, c);
    }
}

/* A place's name over where it is, black as the pause screen's with the
 * street's colour round it, so the dark walls don't swallow it. inside: the
 * window is small, so a name whose place shows is moved in to be read. */
static void map_name(Surf s, const PhMap *m, const PhMarks *k, int i, int ox, int oy, int inside)
{
    static const Rgb street = { 78, 166, 148 };
    const char *t = ph_map_name(k->name[i]), *e;
    char line[24];
    float fx, fy;
    int lines = 1, x, y, u, v;
    if (!t || !ph_map_at(m, PH_MAP_CLOSE, k->name_at[i], &fx, &fy)) return;
    if (inside && (fx - ox < -6 || fx - ox >= s.w + 6 || fy - oy < -4 || fy - oy >= s.h + 4)) return;
    for (e = t; *e; e++) lines += *e == '|';
    y = (int)lrintf(fy) - oy - lines * 9 / 2;
    if (inside) y = y > s.h - 2 - lines * 9 ? s.h - 2 - lines * 9 : y;
    if (inside && y < 3) y = 3;
    for (; *t; t = *e ? e + 1 : e, y += 9) {
        for (e = t; *e && *e != '|'; e++) ;
        snprintf(line, sizeof line, "%.*s", (int)(e - t), t);
        x = (int)lrintf(fx) - ox - ph_text_width(line) / 2;
        if (inside) x = x > s.w - 3 - ph_text_width(line) ? s.w - 3 - ph_text_width(line) : x;
        if (inside && x < 3) x = 3;
        if (x < -200 || x > s.w + 200 || y < -20 || y > s.h + 20) continue;
        for (v = -1; v <= 1; v++) for (u = -1; u <= 1; u++) if (u || v) small(s, line, x + u, y + v, street);
        small(s, line, x, y, INK);
    }
}

/* The map in a w x h window at x0, y0: the game's teal and its grid, the
 * area, the two long lines through you, what's left to spray and to pick
 * up, and you. */
static void map_in(Surf full, int x0, int y0, int w, int h, const PhMap *m, const PhMarks *k, int pic, int inside)
{
    static const Rgb teal = { 70, 146, 146 }, grid = { 56, 126, 128 }, cross = { 226, 222, 60 }, dark = { 30, 26, 8 }, you = { 255, 240, 40 };
    static const Rgb spot0 = { 120, 64, 14 }, spot1 = { 250, 206, 40 }, spot2 = { 255, 240, 140 };
    static const Rgb soul0 = { 70, 18, 6 }, soul1 = { 238, 92, 20 }, soul2 = { 255, 170, 90 };
    static const int step[PH_MAP_PICS] = { 6, 6, 13, 5, 20 };
    const PhMapPic *p = m ? &m->pic[pic] : NULL;
    const int close = pic == PH_MAP_CLOSE;
    uint8_t win[PH_MAP_PAGE_H * PH_MAP_PAGE_W * 3];     /* drawn on its own, so no mark can leave the window */
    Surf s = { win, w, h };
    float ux = 0, uy = 0, dx = 0, dy = -1;
    int x, y, i, r, ox = 0, oy = 0, here = m && k && k->here && ph_map_at(m, pic, k->you, &ux, &uy);
    if (here) {
        float a[3] = { k->you[0] + 400 * sinf(k->yaw), k->you[1], k->you[2] + 400 * cosf(k->yaw) }, len;
        if (ph_map_at(m, pic, a, &dx, &dy)) { dx -= ux; dy -= uy; }
        len = sqrtf(dx * dx + dy * dy);
        if (len > 1e-3f) { dx /= len; dy /= len; } else { dx = 0; dy = -1; }
    }
    if (p && pic != PH_MAP_WHOLE) {              /* it slides under you */
        const int you_in = here && pic != PH_MAP_FAR;       /* the whole of it stays put */
        ox = (you_in ? (int)lrintf(ux) : p->w / 2) - w / 2;
        oy = (you_in ? (int)lrintf(uy) : p->h / 2) - h / 2;
        ux -= (float)ox; uy -= (float)oy;
    }
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        int gx = (x + ox) % step[pic], gy = (y + oy) % step[pic], px = x + ox, py = y + oy, c;
        Rgb b = !gx || !gy ? grid : teal;
        if (p && px >= 0 && py >= 0 && px < p->w && py < p->h) {
            const uint8_t *q = p->px + 4 * ((size_t)py * p->w + px);
            c = 255 - q[3];
            b.r = (uint8_t)(q[0] + b.r * c / 255); b.g = (uint8_t)(q[1] + b.g * c / 255); b.b = (uint8_t)(q[2] + b.b * c / 255);
        }
        dot(s, x, y, b);
    }
    if (here) {
        seg(s, ux - dx * 300, uy - dy * 300, ux + dx * 300, uy + dy * 300, cross);
        seg(s, ux + dy * 300, uy - dx * 300, ux - dy * 300, uy + dx * 300, cross);
    }
    for (i = 0; m && k && i < k->spots; i++) {
        float fx, fy;
        if (!ph_map_at(m, pic, k->spot[i], &fx, &fy)) continue;
        x = (int)lrintf(fx) - ox; y = (int)lrintf(fy) - oy;
        if (!close) { box(s, x, y + 1, x + 2, y + 3, spot0); box(s, x, y, x + 2, y + 2, spot1); }
        else { disc(s, x, y, 2.5, spot0); disc(s, x, y, 1.5, spot1); dot(s, x - 1, y - 1, spot2); }
    }
    for (i = 0; m && k && i < k->souls; i++) {
        float fx, fy;
        if (!ph_map_at(m, pic, k->soul[i], &fx, &fy)) continue;
        r = close ? 3 : 2;
        x = (int)lrintf(fx) - ox; y = (int)lrintf(fy) - oy;
        disc(s, x, y, r + 1, soul0); disc(s, x, y, r, soul1); dot(s, x - 1, y - 1, soul2);
    }
    for (i = 0; close && m && k && i < k->names; i++) map_name(s, m, k, i, ox, oy, inside);
    if (here) {
        float z = close ? 1.25f : .8f;
        arrow(s, ux, uy, dx, dy, z + .42f, dark);
        arrow(s, ux, uy, dx, dy, z, you);
    }
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        const uint8_t *q = win + (y * w + x) * 3;
        Rgb c = { q[0], q[1], q[2] };
        dot(full, x0 + x, y0 + y, c);
    }
}

void ph_lcd_map(PhLcd *p, const PhMapPage *a)
{
    static const Rgb soul0 = { 70, 18, 6 }, soul1 = { 238, 92, 20 }, spot0 = { 120, 64, 14 }, spot1 = { 250, 206, 40 };
    Surf s = lcd(p);
    const int y0 = 31, y1 = y0 + PH_MAP_PAGE_H, y = y1 + 3;
    char n[24];
    int w;
    ground_plain(s);
    status(s, a->clock);
    if (a->map) map_in(s, 0, y0, s.w, PH_MAP_PAGE_H, a->map, a->marks, a->close ? PH_MAP_CLOSE : PH_MAP_WHOLE, 0);
    else small(s, "Reading the map.", (s.w - ph_text_width("Reading the map.")) / 2, (y0 + y1) / 2 - 4, GREY);
    box(s, 0, y0 - 1, s.w, y0, INK);
    box(s, 0, y1, s.w, y1 + 1, LINE);
    if (a->area && *a->area) {
        w = ph_text_width(a->area) + 20;
        if (w > s.w - 4) w = s.w - 4;
        tape(s, 0, 14, w, 14, 2);
        pin(s, 4, 17);
        name_in(s, a->area, 13, w - 6, 17, INK, a->frames);
    }
    if (a->map && a->marks) {
        disc(s, 8, y + 4, 3, soul0); disc(s, 8, y + 4, 2, soul1);
        snprintf(n, sizeof n, "%d soul%s", a->marks->souls, a->marks->souls == 1 ? "" : "s");
        small(s, n, 15, y + 1, WHITE);
        disc(s, 70, y + 4, 2, spot0); disc(s, 70, y + 4, 1, spot1);
        snprintf(n, sizeof n, "%d spot%s", a->marks->spots, a->marks->spots == 1 ? "" : "s");
        small(s, n, 76, y + 1, WHITE);
    }
    soft(s, "BACK", a->right ? a->right : "", a->keys);
}

/* What Up and Down do on the first screen, small, between its two captions:
 * + and - for the map, the next song and the one before for the tape. */
static void hints(Surf s, int kind, int up, int down, int dim)
{
    static const char *const sign[2][2][5] = {
        { { "..#..", "..#..", "#####", "..#..", "..#.." }, { ".....", ".....", "#####", ".....", "....." } },
        { { "#..#..#", "##.##.#", "#######", "##.##.#", "#..#..#" }, { "#..#..#", "#.##.##", "#######", "#.##.##", "#..#..#" } } };
    static const Rgb off = { 70, 72, 84 };
    const int w = kind == 1 ? 5 : 7, n = 8 + w, y = s.h - 13;
    int x = 68 - (2 * n + 9) / 2, i, u, v;
    if (!kind) return;
    for (i = 0; i < 2; i++, x += n + 9) {
        const int lit = i ? down : up, no = dim >> i & 1;
        if (lit) box(s, x - 2, y + 1, x + n + 2, s.h, WHITE);
        for (v = 0; v < 3; v++) for (u = -v; u <= v; u++) dot(s, x + 2 + u, y + (i ? 7 - v : 5 + v), lit ? INK : no ? off : GREY);
        for (v = 0; v < 5; v++) for (u = 0; u < w; u++) if (sign[kind - 1][i][v][u] == '#') dot(s, x + 8 + u, y + 4 + v, lit ? INK : no ? off : WHITE);
    }
}

void ph_lcd_standby(PhLcd *p, const PhStandby *a)
{
    static const Rgb top = { 30, 32, 43 }, bot = { 12, 12, 17 }, under = { 4, 4, 7 };
    static const Kit big = { 13, 19, 4, 3, 5 };
    static const Drip gd[2] = { { .3, 3 }, { .8, 4 } };
    Surf s = lcd(p);
    int w;
    ground(s, top, bot);
    if (a->print) {                     /* from edge to edge, down to the keys; higher with nothing to do */
        const int y = a->goal && *a->goal ? 81 : 63;
        map_in(s, 0, y, s.w, s.h - 13 - y, a->map, a->marks, a->zoom < 0 ? PH_MAP_FAR : a->zoom ? PH_MAP_CLOSE : PH_MAP_HOME, 1);
        box(s, 0, y - 1, s.w, y, INK);
    } else if (a->track && *a->track) cassette(s, 13, 92, 105, 63, a->reel, a->prog, a->track, a->scroll, 7);
    else cassette(s, 13, 92, 105, 63, a->reel, a->prog, "SIDE B", 0, 7);
    kit(s, a->clock, 7, 17, under, big);
    kit(s, a->clock, 6, 16, WHITE, big);
    small(s, a->dow, s.w - 4 - ph_text_width(a->dow), 18, GREY);
    kit(s, a->day, strlen(a->day) > 1 ? s.w - 20 : s.w - 12, 28, C2, KIT4);
    w = 0;
    if (a->area && *a->area) {
        w = ph_text_width(a->area) + 20;
        if (w > s.w - 4) w = s.w - 4;
        tape(s, 0, 46, w, 14, 2);
        pin(s, 4, 49);
        name_in(s, a->area, 13, a->tags && *a->tags ? s.w - 20 - ph_text_width(a->tags) : w - 6, 49, INK, a->frames);   /* the count keeps its end of the row */
    }
    if (a->tags && *a->tags) {          /* the area's spots, at the right of its row: the tile's own numbers */
        const int tx = s.w - 4 - ph_text_width(a->tags);
        small(s, a->tags, tx, 49, tx < w ? INK : Y1);
    }
    if (a->goal && *a->goal) {
        w = ph_text_width(a->goal);
        if (w > s.w - 16) w = s.w - 16;
        name_in(s, a->goal, 8, s.w - 8, 66, WHITE, a->frames);
        paint(s, 8, 76, 8 + w, 78, 5, gd, 2, 1, 0);
    }
    status(s, NULL);
    soft(s, "CLOSE", "MENU", a->keys);
    hints(s, a->hint, a->up, a->down, a->dim);
}

void ph_lcd_menu(PhLcd *p, const PhMenu *a)
{
    static const char *const name[PH_APPS] = { "MAP", "MUSIC", "GRAFFITI", "SKATER", "HUD", "SETUP" };
    static const Drip d[3] = { { .1, 3 }, { .47, 4 }, { .9, 3 } };
    static const Kit head = { 6, 8, 2, 2, 4 };
    Surf s = lcd(p);
    int i, y = 14;
    ground_plain(s);
    status(s, a->clock);
    for (i = 0; i < PH_APPS; i++) {
        int on = i == a->sel, h = on ? 41 : 21, dim = a->dim >> i & 1;
        if (on) {
            int e = (int)((s.w - 2) * (double)a->grow) - 4, e2;
            paint(s, 0, y + 2, s.w - 2, y + h - 5, 3, d, 3, a->grow, 1);
            if (a->flash) box(s, 0, y + 2, s.w - 3, y + h - 5, WHITE);
            icon(s, i, 3, y + 3, 2, 1, a->tick, 0);
            if (e > 42) kit_in(s, name[i], 42, y + 8, INK, head, 42, e);
            e2 = e < s.w - 6 ? e : s.w - 6;
            if (e2 > 42 && a->sub[i]) small_in(s, a->sub[i], 42, y + 23, INK, 42, e2);
        } else {
            icon(s, i, 6, y + 2, 1, 0, 0, dim);
            kit(s, name[i], 31, y + 6, dim ? DIM : WHITE, KIT5);
            if (i + 1 != a->sel && i < 5) box(s, 31, y + h - 1, s.w - 5, y + h, RULE);
        }
        y += h;
    }
    soft(s, "BACK", a->dim >> a->sel & 1 ? "" : "OPEN", a->keys);
}

void ph_lcd_list(PhLcd *p, const PhList *a)
{
    static const Drip d[2] = { { .2, 2 }, { .7, 3 } };
    Surf s = lcd(p);
    int i, y = a->tape ? 79 : 33;
    ground_plain(s);
    status(s, a->clock);
    header(s, a->title);
    if (a->tape) cassette(s, 14, 32, 103, 45, a->reel, a->prog, a->track && *a->track ? a->track : "SIDE B", a->scroll, 5);
    for (i = 0; i < a->rows; i++, y += 14) {
        int on = i == a->sel, dim = a->dim >> i & 1, right = s.w - 9;
        const char *v = a->val[i];
        if (on) {
            if (a->flash) box(s, 2, y, s.w - 2, y + 13, WHITE);
            else paint(s, 2, y + 1, s.w - 3, y + 12, 20 + (uint32_t)i, d, 2, a->grow, 1);
        }
        if (v && *v) {
            right -= ph_text_width(v);
            small(s, v, right, y + 3, on ? INK : dim ? DIM : !strcmp(v, "OFF") || !strcmp(v, ">") ? GREY : Y1);
            right -= 4;
        }
        name_in(s, a->row[i], 8, right, y + 3, on ? INK : dim ? DIM : WHITE, on ? a->frames : 0);
    }
    if (a->more_up) for (i = 0; i < 3; i++) box(s, s.w - 8 - i, 30 + i - (a->tape ? 0 : 1), s.w - 7 + i, 31 + i - (a->tape ? 0 : 1), Y1);
    if (a->more_down) for (i = 0; i < 3; i++) box(s, s.w - 8 - i, s.h - 15 - i, s.w - 7 + i, s.h - 14 - i, Y1);
    for (i = 0; i < a->feet; i++) small(s, a->foot[i], 8, s.h - 15 - 10 * a->feet + i * 10, GREY);
    soft(s, "BACK", a->right ? a->right : "", a->keys);
}

/* ---- PLACE ------------------------------------------------------------------- */

void ph_lcd_place(PhLcd *p, const PhPlacePage *a)
{
    static const Rgb sky = { 44, 47, 62 }, road = { 33, 35, 46 }, far = { 56, 60, 78 }, glass = { 14, 14, 20 };
    static const unsigned char roof[] = { 14, 22, 9, 17, 27, 12, 20, 8, 24, 15, 11, 19 };
    static const char *const you[] = { "..##..", "..##..", ".####.", "######", "#.##.#", "..##..", ".####.", ".#..#.", ".#..#.", "##..##" };
    const int x0 = 7, y0 = 34, w = 118, hh = 66, y1 = y0 + hh, pw = 30;
    const char *say = a->touch ? a->shell == 2 ? "Drag the radio across" : a->shell == 1 ? "Drag the watch across" : "Drag the phone across" : "Left and Right move it";
    const float at = a->at < 0 ? 0 : a->at > 1 ? 1 : a->at;
    const int x = x0 + 2 + (int)(at * (float)(w - 4 - pw) + .5f);
    Surf s = lcd(p);
    int i, j, y;
    ground_plain(s);
    status(s, a->clock);
    header(s, "PLACE");
    box(s, x0 - 1, y0 - 1, x0 + w + 1, y1 + 1, LINE);
    box(s, x0, y0, x0 + w, y1, sky);
    for (i = 0; i < 12; i++) box(s, x0 + i * 10, y0 + 42 - roof[i], x0 + i * 10 + 8, y0 + 42, far);
    box(s, x0, y0 + 42, x0 + w, y1, road);
    for (j = 0; j < 10; j++) for (i = 0; i < 6; i++) if (you[j][i] == '#') box(s, x0 + w / 2 - 6 + i * 2, y0 + 32 + j * 2, x0 + w / 2 - 4 + i * 2, y0 + 34 + j * 2, C2);
    /* the phone, the watch or the radio, in the size it is on the picture */
    y = y0 + 14;
    if (a->shell == 1) {
        box(s, x + 5, y - 6, x + pw - 5, y1, INK);
        box(s, x + 6, y - 5, x + pw - 6, y1, GREY); box(s, x + pw / 2 - 1, y - 4, x + pw / 2 + 1, y - 2, INK); box(s, x + pw / 2 - 1, y1 - 4, x + pw / 2 + 1, y1 - 2, INK);
        box(s, x + pw - 1, y + 10, x + pw + 1, y + 15, INK); box(s, x + pw - 1, y + 20, x + pw + 1, y + 25, INK);
        rbox(s, x, y, x + pw, y + 47, INK, 4);
        rbox(s, x + 1, y + 1, x + pw - 1, y + 46, WHITE, 3);
        box(s, x + 9, y + 2, x + pw - 9, y + 4, Y1);
        rbox(s, x + 3, y + 5, x + pw - 3, y + 38, glass, 1);
        box(s, x + 5, y + 16, x + pw - 5, y + 20, Y1);
        box(s, x + 5, y + 24, x + pw - 8, y + 25, GREY);
        box(s, x + 5, y + 29, x + pw - 11, y + 30, GREY);
        for (i = 0; i < 3; i++) box(s, x + 11, y + 40 + i * 2, x + pw - 11, y + 41 + i * 2, INK);
    } else if (a->shell == 2) {
        box(s, x + 21, y - 6, x + 25, y + 2, INK);
        box(s, x + 22, y - 5, x + 24, y + 2, GREY);
        box(s, x + pw - 1, y + 10, x + pw + 1, y + 15, INK); box(s, x + pw - 1, y + 20, x + pw + 1, y + 25, INK);
        rbox(s, x, y, x + pw, y + 20, INK, 3); box(s, x, y + 10, x + pw, y1, INK);
        rbox(s, x + 1, y + 1, x + pw - 1, y + 20, WHITE, 2); box(s, x + 1, y + 10, x + pw - 1, y1, WHITE);
        box(s, x + 9, y + 2, x + pw - 9, y + 4, Y1);
        box(s, x + 3, y + 5, x + pw - 3, y + 38, glass);
        box(s, x + 5, y + 16, x + pw - 5, y + 20, Y1);
        box(s, x + 5, y + 24, x + pw - 8, y + 25, GREY);
        box(s, x + 5, y + 29, x + pw - 11, y + 30, GREY);
        box(s, x + 3, y + 40, x + 10, y + 43, GREY); box(s, x + pw - 10, y + 40, x + pw - 3, y + 43, GREY);
        for (j = 0; j < 3; j++) for (i = 0; i < 9; i++) if (y + 45 + j * 2 < y1) box(s, x + 6 + i * 2, y + 45 + j * 2, x + 7 + i * 2, y + 46 + j * 2, INK);
    } else {
        box(s, x + 22, y - 6, x + 25, y + 2, INK);
        box(s, x + 23, y - 5, x + 24, y + 2, WHITE);
        rbox(s, x, y, x + pw, y + 36, INK, 3);
        rbox(s, x + 1, y + 1, x + pw - 1, y + 35, WHITE, 2);
        box(s, x + 3, y + 5, x + pw - 3, y + 32, glass);
        box(s, x + 5, y + 14, x + pw - 5, y + 18, Y1);
        box(s, x + 5, y + 21, x + pw - 8, y + 22, GREY);
        box(s, x + 5, y + 25, x + pw - 11, y + 26, GREY);
        box(s, x, y + 35, x + pw, y + 39, INK);
        box(s, x + 9, y + 36, x + pw - 9, y + 38, Y1);
        box(s, x, y + 39, x + pw, y1, INK);
        box(s, x + 1, y + 39, x + pw - 1, y1, WHITE);
        disc_in(s, x + pw / 2, y + 47, 4, INK, x, y, x + pw, y1);
        disc_in(s, x + pw / 2, y + 47, 2.6, C2, x, y, x + pw, y1);
    }
    small(s, say, (s.w - ph_text_width(say)) / 2, 104, WHITE);
    for (i = 0; i < 2; i++) {
        y = PH_PLACE_ROWS + 15 * i;
        box(s, 8, y, s.w - 8, y + 1, RULE);
        for (j = 0; j < 4; j++) box(s, 14 - j, y + (i ? 9 - j : 5 + j), 15 + j, y + (i ? 10 - j : 6 + j), i ? Y1 : GREY);
        small(s, i ? "DONE" : "RESET", 24, y + 4, i ? Y1 : WHITE);
    }
    soft(s, "MOVE", "MOVE", a->keys);
}

/* ---- GRAFFITI ---------------------------------------------------------------- */

/* The status bar, or what there is to say in its place. */
static void say_or_status(Surf s, const char *say, const char *clock)
{
    if (!say || !*say) { status(s, clock); return; }
    box(s, 0, 0, s.w, 11, Y1);
    box(s, 0, 11, s.w, 12, INK);
    small(s, say, (s.w - ph_text_width(say)) / 2, 2, INK);
}

/* A design on a dull brick wall, so a light one shows as well as a dark one. */
static void on_wall(Surf s, int x0, int y0, int x1, int y1, const PhTag *t, int pic)
{
    static const Rgb brick = { 62, 64, 76 }, gap = { 50, 52, 62 };
    int x, y, r, w, h, k;
    box(s, x0, y0, x1, y1, gap);
    for (r = 0, y = y0; y < y1; r++, y += 6) for (x = x0 - r % 2 * 6; x < x1; x += 12)
        box(s, x < x0 ? x0 : x, y, x + 11 > x1 ? x1 : x + 11, y + 5 > y1 ? y1 : y + 5, brick);
    if (!t || !t->pic[pic].px) return;
    w = t->pic[pic].w; h = t->pic[pic].h;
    x0 += (x1 - x0 - w) / 2; y0 += (y1 - y0 - h) / 2;
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        const uint8_t *q = t->pic[pic].px + 4 * (y * w + x);
        uint8_t *o = s.p + ((y0 + y) * s.w + x0 + x) * 3;
        if (x0 + x < 0 || x0 + x >= s.w || y0 + y < 0 || y0 + y >= s.h) continue;
        for (k = 0; k < 3; k++) o[k] = (uint8_t)(q[k] + (o[k] * (255 - q[3]) + 127) / 255);
    }
}

static void more(Surf s, int x, int y, int up)
{
    int j, k;
    for (j = 0; j < 3; j++) { k = up ? j : 2 - j; box(s, x - k, y + j, x + k + 1, y + j + 1, C2); }
}

void ph_lcd_sizes(PhLcd *p, const PhSizes *a)
{
    static const Drip d[2] = { { .12, 3 }, { .2, 2 } };
    static const int wide[PH_SIZES] = { 22, 22, 33, 44, 88 };
    static const Rgb edge = { 8, 8, 12 };
    Surf s = lcd(p);
    int i, y = 33;
    ground_plain(s);
    say_or_status(s, a->say, a->clock);
    header(s, "GRAFFITI");
    for (i = 0; i < PH_SIZES; i++, y += 25) {
        const int on = i == a->sel, x = 30;
        const char *n = a->name[i];
        if (on) {
            if (a->flash) box(s, 0, y, s.w - 2, y + 25, WHITE);
            else paint(s, 0, y + 1, s.w - 3, y + 24, 31, d, 2, a->grow, 1);
        }
        kit(s, a->size[i], 5 + (18 - kit_width(a->size[i], 4)) / 2, y + 8, on ? INK : WHITE, KIT4);
        box(s, x - 1, y + 1, x + wide[i] + 1, y + 24, edge);
        on_wall(s, x, y + 2, x + wide[i], y + 23, a->tag[i], PH_TAG_ROW);
        if (n && wide[i] < 60) small(s, n, x + wide[i] + 6, y + 9, on ? INK : !strcmp(n, "MINE") ? Y1 : WHITE);
    }
    soft(s, "BACK", a->right, a->keys);
}

void ph_lcd_designs(PhLcd *p, const PhDesigns *a)
{
    static const Drip d[2] = { { .2, 2 }, { .7, 2 } };
    static const Rgb edge = { 8, 8, 12 };
    Surf s = lcd(p);
    int i, y = 99;
    ground_plain(s);
    say_or_status(s, a->say, a->clock);
    header(s, a->title);
    if (a->count) small(s, a->count, s.w - 4 - ph_text_width(a->count), 16, C1);
    box(s, 0, 30, s.w, 97, edge);
    on_wall(s, 0, 31, s.w, 96, a->tag, PH_TAG_BIG);
    if (!a->tag && a->none) small(s, a->none, (s.w - ph_text_width(a->none)) / 2, 60, GREY);
    for (i = 0; i < a->rows; i++, y += 11) {
        const int on = i == a->sel;
        int right = s.w - 14;
        if (i == a->mine) {
            small(s, "YOURS", 8, y, Y1);
            box(s, 38, y + 3, s.w - 8, y + 4, LINE);
            y += 10;
        }
        if (on) {
            if (a->flash) box(s, 2, y, s.w - 2, y + 11, WHITE);
            else paint(s, 2, y, s.w - 3, y + 10, 20 + (uint32_t)i, d, 2, a->grow, 1);
        }
        if (i == a->now) {
            right -= ph_text_width("NOW");
            small(s, "NOW", right, y + 2, on ? INK : GREY);
            right -= 4;
        }
        name_in(s, a->row[i], 8, right, y + 2, on ? INK : WHITE, on ? a->frames : 0);
    }
    if (a->more_up) more(s, s.w - 6, 102, 1);
    if (a->more_down) more(s, s.w - 6, 156, 0);
    soft(s, "BACK", a->right, a->keys);
}

void ph_lcd_dark(PhLcd *p)
{
    static const Rgb c = { 14, 14, 20 };
    box(lcd(p), 0, 0, PH_LCD_W, PH_LCD_H, c);
}

void ph_lcd_flash(PhLcd *p)
{
    static const Rgb c = { 226, 240, 246 }, m = { 250, 252, 252 };
    box(lcd(p), 0, 0, PH_LCD_W, PH_LCD_H, c);
    box(lcd(p), 0, 50, PH_LCD_W, 126, m);
}

void ph_lcd_push(PhLcd *out, const PhLcd *a, const PhLcd *b, int k, int back)
{
    static const int at[4] = { 50, 97, 122, 132 };      /* 38, 74, 93 and 100% of the way */
    int o = at[k < 0 ? 0 : k > 3 ? 3 : k], y, r = PH_LCD_W - o;
    memcpy(out, b, sizeof *out);
    for (y = 12; y < 163; y++) {
        if (back) {
            if (r) memcpy(out->px[y][o], a->px[y][0], (size_t)r * 3);
            memcpy(out->px[y][0], b->px[y][r], (size_t)o * 3);
            if (r) { out->px[y][o][0] = 8; out->px[y][o][1] = 8; out->px[y][o][2] = 12; }
        } else {
            if (r) memcpy(out->px[y][0], a->px[y][o], (size_t)r * 3);
            memcpy(out->px[y][r], b->px[y][0], (size_t)o * 3);
        }
    }
}

void ph_lcd_outer(PhOuter *p, const char *clock, const char *line, int scroll, int note)
{
    static const Rgb bg = { 150, 222, 230 }, k = { 18, 36, 46 };
    Surf s = { (uint8_t *)p->px, PH_OUT_W, PH_OUT_H };
    int i, w;
    box(s, 0, 0, s.w, s.h, bg);
    small(s, clock, 3, 2, k);
    for (i = 0; i < 4; i++) box(s, 77 + i * 3, 8 - 2 * i, 79 + i * 3, 9, k);
    if (note) {
        box(s, 31, 6, 34, 9, k); box(s, 33, 1, 34, 8, k); box(s, 34, 1, 38, 3, k);
        box(s, 37, 1, 38, 6, k); box(s, 35, 5, 38, 8, k);
    }
    box(s, 2, 11, 90, 12, k);
    w = kit_width(line, 4) + 3;
    if (w <= 86) kit(s, line, (92 - w) / 2, 14, k, KIT4);
    else {
        i = scroll % (w + 18);
        kit(s, line, 4 - i, 14, k, KIT4);
        kit(s, line, 4 - i + w + 18, 14, k, KIT4);
    }
}

void ph_lcd_peek(PhLcd *p, const char *clock, const char *line, int scroll)
{
    static const Drip d[2] = { { .2, 3 }, { .72, 4 } };
    static const Kit k = { 6, 9, 2, 2, 4 };
    Surf s = lcd(p);
    const int w = kit_width(line, k.cw);
    ground_plain(s);
    status(s, clock);
    paint(s, 3, 19, 129, 39, 3, d, 2, 1, 0);
    if (w <= 114) kit(s, line, (PH_LCD_W - w) / 2, 24, INK, k);
    else {
        const int at = 9 - scroll % (w + 24);
        kit_in(s, line, at, 24, INK, k, 9, 123);
        kit_in(s, line, at + w + 24, 24, INK, k, 9, 123);
    }
}
