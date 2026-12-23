/* ach_card.c -- the inlay card drawing. See ach_card.h.
 *
 * The geometry is card-reference.c's, copied number for number
 * (INLAY-CARD-SPEC-v2.md: the reference's numbers win). Differences
 * are plumbing only: the buffer is a parameter, the track values
 * come from the live ach_state, and sans() collects ach_sans lines
 * instead of writing a file. K is the reference's scale (1.5 at
 * 1920x1080), passed in as `scale`.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The kit's primitives come from dk_hudkit.h (dk_hudkit.c exports
 * them since the bridge Brandon approved, Handoffs row 955); this
 * file links against the kit's own object. */

#include "ach_card.h"

/* The card body's top/bottom shades (card-reference.c's own). */
#define FT RGBA(34, 35, 44, 250)
#define FB RGBA(17, 17, 23, 250)

typedef struct {
    const char *id, *n, *d;
    int max, v;
    const char *date;   /* stored "YYYY-MM-DD" when recorded */
} Tr;

static const Tr k_tracks[ACH_TRACKS] = {
    {"A1","Press Play","Get past the story's first chapter.",1,0,0},
    {"A2","Sound Check","Finish every tutorial in the Garage.",13,0,0},
    {"A3","Run-Out Groove","Finish the story.",1,0,0},
    {"A4","Block by Block","Finish every graffiti spot in any one area.",1,0,0},
    {"A5","Shibuya, Signed","Finish every graffiti spot in all four Shibuya-cho areas.",4,0,0},
    {"A6","Kogane, Signed","Finish every graffiti spot in all five Kogane-cho areas.",5,0,0},
    {"A7","Benten, Signed","Finish every graffiti spot in all five Benten-cho areas.",5,0,0},
    {"A8","Open Mic","Finish a graffiti spot as eight different skaters.",8,0,0},
    {"A9","Guest List","Skate for two minutes as each of the 24 skaters.",24,0,0},
    {"A10","Fourteen Stops","Skate in all 14 areas in one sitting.",14,0,0},
    {"B1","Long Groove","Hold one grind for 12 seconds.",1,0,0},
    {"B2","Straight Up","Ride one pole or upright rail for three seconds.",1,0,0},
    {"B3","Wallpaper","Six wall rides in one combo.",6,0,0},
    {"B4","Four-Piece","A grind, a wall ride, a handplant and an air trick in one combo.",4,0,0},
    {"B5","Pipe Dream","Ten halfpipe airs in a row without leaving the pipe.",10,0,0},
    {"B6","Back to Back","Three boosts, each within two seconds of the last one ending.",1,0,0},
    {"B7","Splice","Drop below a tenth of your health, then get back to full without going down.",1,0,0},
    {"B8","Comeback Single","Win a race after sitting third or lower on the last lap.",1,0,0},
    {"B9","Endless Loop","Keep one combo alive for 45 seconds.",45,0,0},
    {"B10","Four-Track","Earn a JET rank once in each of the four kinds of Test Run.",4,0,0},
    {"C1","Quick Hands","Finish four graffiti spots inside a minute.",4,0,0},
    {"C2","Last Drop","Finish a graffiti spot with your very last can.",1,0,0},
    {"C3","No Witnesses","Take an area from half done or less to finished in one visit, with no health lost.",1,0,0},
    {"C4","Crate Digger","Own 30 graffiti designs beyond the 20 you start with.",30,0,0},
    {"C5","Size Run","Own all 28 designs of any one tag size.",28,0,0},
    {"C6","Complete Discography","Own all 140 graffiti designs.",140,0,0},
    {"C7","Lost Tapes","Find five Mystery Tapes.",5,0,0},
    {"C8","Bootlegger","Find all 13 Mystery Tapes.",13,0,0},
    {"C9","Street Credit","Finish all five street challenges in one area.",5,0,0},
    {"C10","Every Last Dare","Finish all 65 street challenges.",65,0,0},
    {"D1","Flip the Tape","Skate 15 minutes with the Deck HUD and 15 with Classic.",2,0,0},
    {"D2","Your Name Here","Finish a graffiti spot with a picture you brought in yourself.",1,0,0},
    {"D3","House Style","Take an area from half done or less to finished using only your own pictures.",1,0,0},
    {"D4","Resident DJ","Give all 14 areas a soundtrack of your choosing.",14,0,0},
    {"D5","White Label","Skate for three minutes to a track file of your own.",1,0,0},
    {"D6","Selector","Hear 15 different songs start while you skate.",15,0,0},
    {"D7","C90","Skate for 90 minutes in one sitting.",90,0,0},
    {"D8","Weekly Residency","Play on seven different days.",7,0,0},
    {"D9","Pin the Needle","Hold top speed for five seconds without boosting.",1,0,0},
    {"D10","Encore","Finish the story, then go back out and skate for another hour.",1,0,0}
};

/* ---- own buffers (row 927: never the shared HK_MAX_VERTS buffer) -- */

static HkBuf s_page_buf, s_banner_buf;

static HkBuf *ach_buf(HkBuf *b, int cap)
{
    if (!b->v) {
        b->v = (HkVert *)malloc((size_t)cap * sizeof(HkVert));
        b->cap = b->v ? cap : 0;
    }
    return b;
}

static void ach_buf_reset(HkBuf *b)
{
    b->n = 0;
    b->dropped = 0;
}

HkBuf *ach_card_page_buffer(void) { return ach_buf(&s_page_buf, ACH_CARD_PAGE_CAP); }
HkBuf *ach_card_banner_buffer(void) { return ach_buf(&s_banner_buf, ACH_CARD_BANNER_CAP); }

void ach_card_release(void)
{
    free(s_page_buf.v); s_page_buf.v = 0; s_page_buf.cap = 0; s_page_buf.n = 0;
    free(s_banner_buf.v); s_banner_buf.v = 0; s_banner_buf.cap = 0; s_banner_buf.n = 0;
}

/* ---- the reference drawing, with cb / K / sans as context ---------- */

static HkBuf *cb;
static float K;
static ach_sans *g_sans;
static int g_sans_cap, g_sans_n;

static void sans(const char *s, float x, float y, float z, const char *col,
                 char a, float max)
{
    ach_sans *e;
    if (!g_sans || g_sans_n >= g_sans_cap) return;
    e = &g_sans[g_sans_n++];
    memset(e, 0, sizeof *e);
    snprintf(e->text, sizeof e->text, "%s", s);
    e->x = x; e->y = y; e->size = z;
    snprintf(e->col, sizeof e->col, "%s", col);
    e->align = a; e->widest = max; e->is_desc = 0;
}

static void up(char *o, const char *s)
{
    for (; *s; s++) *o++ = *s >= 'a' && *s <= 'z' ? *s - 32 : *s;
    *o = 0;
}
static float fit(const char *s, float z, float max)
{
    float w = text_width(s, z * K) / K;
    return w > max ? z * max / w : z;
}
static void lab(const char *s, float x, float y, float z, uint32_t c, char a, float max)
{
    char t[96];
    float w;
    up(t, s);
    z = max ? fit(t, z, max) : z;
    w = text_width(t, z * K) / K;
    if (a == 'm') x -= w / 2;
    if (a == 'e') x -= w;
    label(cb, t, x * K, y * K, z * K, c);
}
static void let(const char *s, float x, float y, float z, uint32_t c, char a, float max)
{
    char t[96];
    float w;
    up(t, s);
    z = max ? fit(t, z, max) : z;
    w = text_width(t, z * K) / K;
    if (a == 'm') x -= w / 2;
    if (a == 'e') x -= w;
    text(cb, t, x * K, y * K, z * K, c);
}
static void rr(float x0, float y0, float x1, float y1, float r, uint32_t c)
{
    round_rect(cb, x0 * K, y0 * K, x1 * K, y1 * K, r * K, c);
}
static void rc(float x0, float y0, float x1, float y1, uint32_t t, uint32_t c)
{
    rect(cb, x0 * K, y0 * K, x1 * K, y1 * K, t, c);
}
static void dt(float x, float y, float r, uint32_t c)
{
    disc(cb, x * K, y * K, r * K, r * K, c, c);
}
static void plate_(float x0, float y0, float x1, float y1, float r, uint32_t c)
{
    rr(x0 + 2, y0 + 2, x1 + 7, y1 + 7, r + 2, C_SHADOW);
    rr(x0 - 2.6f, y0 - 2.6f, x1 + 2.6f, y1 + 2.6f, r + 2.4f, C_INK);
    rr(x0, y0, x1, y1, r, c);
    dt(x0 + 9, y0 + 9, 2.4f, C_DIM);
    dt(x1 - 9, y0 + 9, 2.4f, C_DIM);
    dt(x0 + 9, y1 - 9, 2.4f, C_DIM);
    dt(x1 - 9, y1 - 9, 2.4f, C_DIM);
}
static void lampx(float x, float y, float w, float h, int on)
{
    if (on) rr(x - 2.2f, y - 2.2f, x + w + 2.2f, y + h + 2.2f, 4, RGBA(255, 220, 60, 60));
    rr(x - 1.4f, y - 1.4f, x + w + 1.4f, y + h + 1.4f, 3, C_INK);
    rr(x, y, x + w, y + h, 2, on ? C_YEL_B : C_LAMP);
    if (on) rc(x + 1, y + 1, x + w - 1, y + h - 1, C_YEL_T, C_YEL_B);
}
static void drip1(float x, float y, float l, float w, uint32_t c)
{
    stroke(cb, x * K, y * K, x * K, (y + l) * K, w * K, c);
    disc(cb, x * K, (y + l) * K, w * .85f * K, w * .95f * K, c, c);
}
static void rule(float x0, float x1, float y, float h, float f, int seed)
{
    float xe = x0 + (x1 - x0) * f;
    spray_fill(cb, x0 * K, x1 * K, y * K, y * K, (y + h) * K, x1 * K, K, seed,
               C_PRIMER, C_PRIMER, 0);
    if (f <= 0) return;
    spray_fill(cb, x0 * K, x1 * K, y * K, y * K, (y + h) * K, xe * K, K, seed + 3,
               C_YEL_T, C_YEL_B, 1);
    drip1(x0 + (xe - x0) * .27f, y + h - 1, 7, 1.8f, C_YEL_B);
    drip1(x0 + (xe - x0) * .74f, y + h - 1, 4.5f, 1.8f, C_YEL_B);
}
static void tickm(float x, float y, float s, uint32_t c, int key)
{
    float p[6] = {x, y + .55f * s, x + .36f * s, y + .92f * s, x + s, y};
    int i;
    if (key) {
        for (i = 0; i < 2; i++)
            stroke(cb, p[i * 2] * K, p[i * 2 + 1] * K, p[i * 2 + 2] * K,
                   p[i * 2 + 3] * K, (.26f * s + 3) * K, C_INK);
        for (i = 0; i < 3; i++)
            joint(cb, p[i * 2] * K, p[i * 2 + 1] * K, (.26f * s + 3) * K, C_INK);
    }
    for (i = 0; i < 2; i++)
        stroke(cb, p[i * 2] * K, p[i * 2 + 1] * K, p[i * 2 + 2] * K,
               p[i * 2 + 3] * K, .26f * s * K, c);
    for (i = 0; i < 3; i++) joint(cb, p[i * 2] * K, p[i * 2 + 1] * K, .26f * s * K, c);
}

static Tr T[ACH_TRACKS];

static const Tr *by(const char *id)
{
    int i;
    for (i = 0; i < 40; i++)
        if (!strcmp(T[i].id, id)) return T + i;
    return 0;
}
static int done(const Tr *t) { return t->max == t->v; }
static int nside(char s)
{
    int i, n = 0;
    for (i = 0; i < 40; i++) n += T[i].id[0] == s && done(T + i);
    return n;
}
static const char *SN(char s)
{
    return s == 'A' ? "the streets" : s == 'B' ? "the moves"
           : s == 'C' ? "the paint" : "the encore";
}
static void cassette_(float x, float y, float w, float f)
{
    float h = w * .64f;
    float lx0 = x + 12, lx1 = x + w - 12, wy0, wy1, cy, r = 17;
    rr(x + 2, y + 2, x + w + 5, y + h + 5, 11, C_SHADOW);
    rr(x - 2, y - 2, x + w + 2, y + h + 2, 11, C_INK);
    rr(x, y, x + w, y + h, 9, RGBA(40, 40, 52, 255));
    dt(x + 7, y + 7, 1.7f, C_DIM);
    dt(x + w - 7, y + 7, 1.7f, C_DIM);
    dt(x + 7, y + h - 7, 1.7f, C_DIM);
    dt(x + w - 7, y + h - 7, 1.7f, C_DIM);
    rc(lx0 - 1.6f, y + 12.4f, lx1 + 1.6f, y + 55.6f, C_INK, C_INK);
    rc(lx0, y + 14, lx1, y + 54, C_YEL_T, C_YEL_B);
    lab("MIXTAPE", (lx0 + lx1) / 2 - 2, y + 22, 24, C_INK, 'm', lx1 - lx0 - 24);
    wy0 = y + 64;
    wy1 = y + 104;
    cy = (wy0 + wy1) / 2;
    rr(lx0 + 4 - 1.4f, wy0 - 1.4f, lx1 - 4 + 1.4f, wy1 + 1.4f, 21, C_RIM);
    rr(lx0 + 4, wy0, lx1 - 4, wy1, 20, C_WINDOW);
    reel(cb, (lx0 + 25) * K, cy * K, r * K, 1.5f * K, .35f, 0);
    reel(cb, (lx1 - 25) * K, cy * K, r * K, 1.5f * K, .35f, 0);
    {
        float a = lx0 + 48, z = lx1 - 48;
        spray_fill(cb, a * K, z * K, (cy - 8) * K, (cy - 8) * K, (cy + 8) * K, z * K,
                   K, 5, C_PRIMER, C_PRIMER, 0);
        spray_fill(cb, a * K, z * K, (cy - 8) * K, (cy - 8) * K, (cy + 8) * K,
                   (a + (z - a) * f) * K, K, 9, C_YEL_T, C_YEL_B, 1);
    }
    {
        float q[8] = {(x + w * .24f) * K, (y + h - 17) * K, (x + w * .76f) * K,
                      (y + h - 17) * K, (x + w * .82f) * K, (y + h) * K,
                      (x + w * .18f) * K, (y + h) * K};
        quad(cb, q, C_INK, C_INK);
        q[0] += 2 * K; q[1] += 2 * K; q[2] -= 2 * K; q[3] += 2 * K;
        q[4] -= 2.5f * K; q[6] += 2.5f * K;
        quad(cb, q, RGBA(30, 30, 40, 255), RGBA(24, 24, 32, 255));
    }
}
static void keycap(const char *s, float x, float y)
{
    rr(x, y, x + 22, y + 22, 7, RGBA(70, 70, 76, 255));
    lab(s, x + 10.5f, y + 6, 10, C_SOFT, 'm', 0);
}
static void row(const Tr *t, float x, float y, float w, int sel)
{
    char s[32];
    int d = done(t);
    uint32_t ink = C_INK;
    const float h = 40;
    if (sel) {
        float a = x - 9, z = x + w + 9, t0 = y + 3, b0 = y + h - 4;
        rc(a - 3, t0 - 3.4f, z + 3, b0 + 3.4f, C_INK, C_INK);
        rc(a - 1.6f, t0 - 2, z + 1.6f, b0 + 2, C_YEL_B, C_YEL_B);
        rc(a, t0 - .4f, z, b0 + .4f, C_INK, C_INK);
        spray_fill(cb, a * K, z * K, (t0 + 1.4f) * K, (t0 + 1.4f) * K,
                   (b0 - 1.4f) * K, (z - 3) * K, K, 31, C_YEL_T, C_YEL_B, 0);
        drip1(x + w * .22f, b0 - 1, 9, 4.4f, C_INK);
        drip1(x + w * .22f, b0 - 1, 8.5f, 2, C_YEL_B);
        drip1(x + w * .63f, b0 - 1, 6, 4.4f, C_INK);
        drip1(x + w * .63f, b0 - 1, 5.5f, 2, C_YEL_B);
    } else rc(x, y + h - .6f, x + w, y + h + .6f, C_RIM, C_RIM);
    lab(t->id, x, y + 14, 12.5f, sel ? ink : d ? C_YEL_B : C_DIM, 's', 0);
    if (d) {
        lab(t->n, x + 44, y + 12, 16, sel ? ink : C_WHITE, 's', w - 80);
        tickm(x + w - 19, y + 12.5f, 16, sel ? ink : C_YEL_T, 0);
    } else {
        sans(t->n, x + 44, y + 26.5f, 18, sel ? "#0c0c12" : "#b4b6c0", 's', w - 110);
        if (t->max > 1) {
            snprintf(s, sizeof s, "%d of %d", t->v, t->max);
            sans(s, x + w, y + 26.5f, 16, sel ? "#0c0c12" : "#b4b6c0", 'e', 0);
        } else rr(x + w - 18, y + 11, x + w, y + 29, 2, sel ? C_INK : C_EMPTY);
    }
}
static void list(char S1, char S2, const char *sel, const char *paused,
                 float fw, float fh)
{
    int i, n = 0;
    char s[64];
    const Tr *q = by(sel);
    float x0 = 66, y0 = 36, x1 = 1214, y1 = 684;
    {
        float g[8] = {0, 0, fw, 0, fw, fh, 0, fh};
        quad(cb, g, RGBA(8, 8, 12, 150), RGBA(8, 8, 12, 150));
    }
    for (i = 0; i < 40; i++) n += done(T + i);
    {
        int m0 = cb->n, i2;
        plate_(x0, y0, x1, y1, 13, FB);
        for (i2 = m0; i2 < cb->n; i2++)
            if (cb->v[i2].col == FB) {
                float t = (cb->v[i2].y / K - y0) / (y1 - y0);
                cb->v[i2].col = mix(FT, FB, t);
            }
    }
    cassette_(x0 + 22, y0 + 26, 202, n / 40.0f);
    {
        float cx = x0 + 123, cy = y0 + 178;
        int k;
        snprintf(s, sizeof s, "%02d", n);
        for (k = 0; k < 2; k++) {
            char d[2] = {s[k], 0};
            float X = cx - 84 + k * 58;
            rr(X - 1.6f, cy - 1.6f, X + 54 + 1.6f, cy + 68 + 1.6f, 8, C_EMPTY);
            rr(X, cy, X + 54, cy + 68, 7, C_WINDOW);
            lab(d, X + 25.5f, cy + 13, 42, C_WHITE, 'm', 0);
        }
        lab("/40", cx + 37, cy + 39, 22, C_SOFT, 's', 0);
        sans("tracks recorded", cx, cy + 93, 17, "#c8c8d0", 'm', 0);
    }
    for (i = 0; i < 4; i++) {
        char c[2] = {(char)('A' + i), 0};
        float y = y0 + 308 + i * 45;
        int k, m = nside('A' + i), on = c[0] == S1 || c[0] == S2;
        if (on) {
            rr(x0 + 19, y - 9, x0 + 42, y + 22, 5, C_INK);
            rc(x0 + 21, y - 7, x0 + 40, y + 20, C_YEL_T, C_YEL_B);
        }
        lab(c, x0 + 30, y - 1, 15, on ? C_INK : C_SOFT, 'm', 0);
        for (k = 0; k < 10; k++) lampx(x0 + 52 + k * 14.2f, y - 2, 9.5f, 17, k < m);
        snprintf(s, sizeof s, "%d", m);
        lab(s, x0 + 222, y - .5f, 14, C_SOFT, 'e', 0);
    }
    if (paused) {
        rr(x0 + 20, y0 + 481, x0 + 226, y0 + 536, 6, C_WINDOW);
        lab("PAUSED", x0 + 34, y0 + 491, 13, C_YEL_T, 's', 0);
        sans(paused, x0 + 34, y0 + 527, 15, "#c8c8d0", 's', 182);
    }
    keycap("L", x0 + 24, y1 - 60);
    keycap("R", x0 + 50, y1 - 60);
    sans("turn the card over", x0 + 82, y1 - 43, 16, "#c8c8d0", 's', 0);
    rc(x0 + 246, y0 + 3, x0 + 247.5f, y1 - 3, C_INK, C_INK);
    rc(x0 + 247.5f, y0 + 3, x0 + 249, y1 - 3, RGBA(62, 64, 78, 255), RGBA(40, 41, 52, 255));
    {
        const char SS2[2] = {S1, S2};
        int k;
        for (k = 0; k < 2; k++) {
            float X = x0 + 262 + k * 441, W = 427, lx = X + 18, w = W - 36;
            int r = 0;
            char h[8];
            rr(X, y0 + 20, X + W, y0 + 530, 6, C_WINDOW);
            snprintf(h, sizeof h, "SIDE %c", SS2[k]);
            let(h, lx, y0 + 36, 23, C_YEL_T, 's', 0);
            lab(SN(SS2[k]), lx + w, y0 + 45, 12.5f, C_SOFT, 'e', 0);
            rule(lx, lx + w, y0 + 70, 6, nside(SS2[k]) / 10.0f, 11 + k * 4);
            for (i = 0; i < 40; i++)
                if (T[i].id[0] == SS2[k]) {
                    row(T + i, lx, y0 + 92 + r * 42.5f, w, !strcmp(T[i].id, sel));
                    r++;
                }
        }
    }
    {
        float X = x0 + 262, Y = y0 + 542, X1 = x0 + 1130;
        rr(X, Y, X1, y1 - 20, 6, C_WINDOW);
        let(q->n, X + 18, Y + 16, 21, done(q) ? C_YEL_T : C_WHITE, 's', 560);
        sans(q->d, X + 18, Y + 67, 18.5f, "#c8c8d0", 's', 690);
        if (done(q)) {
            lab("RECORDED", X1 - 20, Y + 17, 14, C_YEL_T, 'e', 0);
            sans(q->date ? q->date : "", X1 - 20, Y + 66, 17, "#c8c8d0", 'e', 0);
        } else if (q->max > 1) {
            snprintf(s, sizeof s, "%d of %d", q->v, q->max);
            sans(s, X1 - 20, Y + 34, 18, "#f8f8f2", 'e', 0);
        } else sans("Not yet", X1 - 20, Y + 34, 18, "#f8f8f2", 'e', 0);
    }
}
static void stampx(float x, float y, float z)
{
    const char *t = "RECORDED";
    float w = text_width(t, z * K) / K;
    const int n0 = cb->n;
    float p = 9;
    rr(x - p - 2, y - p - 2, x + w + p + 3, y + z + p + 2, 6, C_INK);
    rr(x - p, y - p, x + w + p + 1, y + z + p, 4.5f, C_YEL_B);
    rr(x - p + 2.4f, y - p + 2.4f, x + w + p - 1.4f, y + z + p - 2.4f, 3, C_INK);
    label(cb, t, x * K, y * K, z * K, C_YEL_T);
    rotate_since(cb, n0, (x + w / 2) * K, (y + z / 2) * K, -.085f);
}
static void banner_draw(float x, float y, const char *id, const char *spine,
                        const char *name, const char *desc, float reel_turn)
{
    float w = 470, h = 112;
    char s[16];
    plate_(x, y, x + w, y + h, 12, C_PLATE);
    {
        int n0;
        float lx = x + 18, lw = 34, cy = y + h / 2;
        const char *t = spine;
        float z = 14, tw;
        if (!t) {
            snprintf(s, sizeof s, "SIDE %c", id[0]);
            t = s;
        }
        z = fit(t, z, h - 40);
        tw = text_width(t, z * K) / K;
        rc(lx - 1.6f, y + 9.4f, lx + lw + 1.6f, y + h - 9.4f, C_INK, C_INK);
        rect(cb, lx * K, (y + 11) * K, (lx + lw) * K, (y + h - 11) * K, C_YEL_T, C_YEL_B);
        n0 = cb->n;
        label(cb, t, (lx + lw / 2 - tw / 2) * K, (cy - z / 2) * K, z * K, C_INK);
        rotate_since(cb, n0, (lx + lw / 2) * K, cy * K, -1.5707963f);
    }
    {
        float tx = x + 68, nx = tx, rr0 = 16;
        if (*id) {
            lab(id, tx, y + 23, 14, C_YEL_B, 's', 0);
            nx += text_width(id, 14 * K) / K + 13;
        }
        let(name, nx, y + 18, 21, C_WHITE, 's', x + w - 60 - nx);
        reel(cb, (x + w - 33) * K, (y + 29) * K, rr0 * K, 1.4f * K, reel_turn, 0);
        if (g_sans && g_sans_n < g_sans_cap) {
            ach_sans *e = &g_sans[g_sans_n++];
            memset(e, 0, sizeof *e);
            snprintf(e->text, sizeof e->text, "%s", desc);
            e->x = tx; e->y = y + 66; e->size = 17;
            snprintf(e->col, sizeof e->col, "#c8c8d0");
            e->align = 's'; e->widest = w - 90; e->is_desc = 1;
        }
    }
    stampx(x + w - 138, y + h - 25, 13);
}

/* ---- public entry points ------------------------------------------- */

static void ach_card_begin(const ach_state *st, float scale,
                           ach_sans *sans, int sans_cap)
{
    int i;
    K = scale;
    g_sans = sans; g_sans_cap = sans_cap; g_sans_n = 0;
    for (i = 0; i < ACH_TRACKS; i++) {
        T[i] = k_tracks[i];
        T[i].max = (int)ach_track_target[i];
        T[i].v = st->unlocked[i] ? T[i].max
               : (int)(st->progress[i] > (uint32_t)T[i].max
                           ? (uint32_t)T[i].max : st->progress[i]);
        T[i].date = st->unlocked[i] && st->date[i][0] ? st->date[i] : 0;
    }
}

int ach_card_draw_page(const ach_state *st, int pair, int sel,
                       const char *paused_reason, float scale,
                       float fw, float fh,
                       ach_sans *sans, int sans_cap, int *sans_n)
{
    HkBuf *b = ach_card_page_buffer();
    if (sel < 0 || sel >= ACH_TRACKS) sel = 0;
    ach_card_begin(st, scale, sans, sans_cap);
    ach_buf_reset(b);
    cb = b;
    list(pair ? 'C' : 'A', pair ? 'D' : 'B', ach_track_keys[sel],
         paused_reason, fw, fh);
    if (sans_n) *sans_n = g_sans_n;
    return b->n;
}

int ach_card_draw_banner(const ach_state *st, int track, int summary_count,
                         float x, float reel_turn, float scale,
                         ach_sans *sans, int sans_cap, int *sans_n)
{
    HkBuf *b = ach_card_banner_buffer();
    ach_card_begin(st, scale, sans, sans_cap);
    ach_buf_reset(b);
    cb = b;
    if (track == -2) {
        char name[32];
        snprintf(name, sizeof name, "%d TRACKS", summary_count);
        banner_draw(x, 532, "", "MIXTAPE", name, "Found on this save.", reel_turn);
    } else {
        if (track < 0 || track >= ACH_TRACKS) track = 0;
        banner_draw(x, 532, T[track].id, 0, T[track].n, T[track].d, reel_turn);
    }
    if (sans_n) *sans_n = g_sans_n;
    return b->n;
}
