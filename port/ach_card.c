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
static int s_page_kept;     /* the page buffer holds s_page_key's page */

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
    s_page_kept = 0;
    free(s_banner_buf.v); s_banner_buf.v = 0; s_banner_buf.cap = 0; s_banner_buf.n = 0;
}

/* ---- the reference drawing, with cb / K / sans as context ---------- */

static HkBuf *cb;
static float K;
static ach_sans *g_sans;
static int g_sans_cap, g_sans_n;

/* A block: a piece of the page drawn from its own origin at its own
 * scale. K is the block's; the kit draws at 0,0 and blk_end moves the
 * run into place. K0 is the page's, which the sans lines are in. */
static float K0, OX, OY;
static int s_blk0;
static void blk_begin(float k, float ox, float oy)
{
    K = k; OX = ox; OY = oy;
    s_blk0 = cb->n;
}
static void blk_end(void)
{
    int i;
    for (i = s_blk0; i < cb->n; i++) {
        cb->v[i].x += OX;
        cb->v[i].y += OY;
    }
    s_blk0 = cb->n;
}
static ach_zone *g_zones;
static int g_zones_cap, g_zones_n;
static void zone(int what, float x0, float y0, float x1, float y1)
{
    ach_zone *z;
    if (g_zones_n >= g_zones_cap) return;
    z = &g_zones[g_zones_n++];
    z->x0 = x0 * K + OX; z->y0 = y0 * K + OY;
    z->x1 = x1 * K + OX; z->y1 = y1 * K + OY;
    z->what = what;
}

static void sans(const char *s, float x, float y, float z, const char *col,
                 char a, float max)
{
    ach_sans *e;
    if (!g_sans || g_sans_n >= g_sans_cap) return;
    e = &g_sans[g_sans_n++];
    memset(e, 0, sizeof *e);
    snprintf(e->text, sizeof e->text, "%s", s);
    e->x = (x * K + OX) / K0; e->y = (y * K + OY) / K0; e->size = z * K / K0;
    snprintf(e->col, sizeof e->col, "%s", col);
    e->align = a; e->widest = max * K / K0; e->is_desc = 0;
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
/* Encore's one paint drip (hk_drip), in card units: it grows out of
 * the edge at y, keyline grown by g, the paint running ct to c2. */
static void drip1(float x, float y, float l, float w, float g, uint32_t ct, uint32_t c2)
{
    hk_drip(cb, x * K, y * K, l * K, w * K, g * K, ct, c2);
}
static void rule(float x0, float x1, float y, float h, float f, int seed)
{
    float xe = x0 + (x1 - x0) * f;
    spray_fill(cb, x0 * K, x1 * K, y * K, y * K, (y + h) * K, x1 * K, K, seed,
               C_PRIMER, C_PRIMER, 0);
    if (f <= 0) return;
    spray_fill(cb, x0 * K, x1 * K, y * K, y * K, (y + h) * K, xe * K, K, seed + 3,
               C_YEL_T, C_YEL_B, 1);
    drip1(x0 + (xe - x0) * .27f, y + h - .6f, 7.5f, 1.9f, 0, C_YEL_B, RGBA(238, 152, 0, 255));
    drip1(x0 + (xe - x0) * .74f, y + h - .6f, 4.5f, 1.9f, 0, C_YEL_B, RGBA(238, 152, 0, 255));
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
        hk_quad(cb, q, C_INK, C_INK);
        q[0] += 2 * K; q[1] += 2 * K; q[2] -= 2 * K; q[3] += 2 * K;
        q[4] -= 2.5f * K; q[6] += 2.5f * K;
        hk_quad(cb, q, RGBA(30, 30, 40, 255), RGBA(24, 24, 32, 255));
    }
}
static void keycap(const char *s, float x, float y)
{
    rr(x, y, x + 22, y + 22, 7, RGBA(70, 70, 76, 255));
    lab(s, x + 10.5f, y + 6, 10, C_SOFT, 'm', 0);
}
static float s_row_type = 1;    /* the phone's rows set their plain type larger */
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
        drip1(x + w * .22f, b0 - 1, 9, 2.4f, 1.4f, C_INK, C_INK);
        drip1(x + w * .63f, b0 - 1, 6, 2.4f, 1.4f, C_INK, C_INK);
        drip1(x + w * .22f, b0 - 1, 9, 2.4f, 0, C_YEL_B, RGBA(238, 152, 0, 255));
        drip1(x + w * .63f, b0 - 1, 6, 2.4f, 0, C_YEL_B, RGBA(238, 152, 0, 255));
    } else rc(x, y + h - .6f, x + w, y + h + .6f, C_RIM, C_RIM);
    lab(t->id, x, y + 14, 12.5f, sel ? ink : d ? C_YEL_B : C_DIM, 's', 0);
    if (d) {
        lab(t->n, x + 44, y + 12, 16, sel ? ink : C_WHITE, 's', w - 80);
        tickm(x + w - 19, y + 12.5f, 16, sel ? ink : C_YEL_T, 0);
    } else {
        sans(t->n, x + 44, y + 26.5f, 18 * s_row_type, sel ? "#0c0c12" : "#b4b6c0", 's', w - 110);
        if (t->max > 1) {
            snprintf(s, sizeof s, "%d of %d", t->v, t->max);
            sans(s, x + w, y + 26.5f, 16 * s_row_type, sel ? "#0c0c12" : "#b4b6c0", 'e', 0);
        } else rr(x + w - 18, y + 11, x + w, y + 29, 2, sel ? C_INK : C_EMPTY);
    }
}
static void scrim(float fw, float fh)
{
    float g[8] = {0, 0, fw, 0, fw, fh, 0, fh};
    hk_quad(cb, g, RGBA(8, 8, 12, 150), RGBA(8, 8, 12, 150));
}
/* the page's plate, lit at the top like the menu's window */
static void body(float x0, float y0, float x1, float y1)
{
    int i, m0 = cb->n;
    plate_(x0, y0, x1, y1, 13, FB);
    for (i = m0; i < cb->n; i++)
        if (cb->v[i].col == FB)
            cb->v[i].col = mix(FT, FB, (cb->v[i].y / K - y0) / (y1 - y0));
}
static void list(char S1, char S2, const char *sel, const char *paused)
{
    int i, n = 0;
    char s[64];
    const Tr *q = by(sel);
    float x0 = 66, y0 = 36, x1 = 1214, y1 = 684;
    for (i = 0; i < 40; i++) n += done(T + i);
    body(x0, y0, x1, y1);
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

/* ---- the phone's layout --------------------------------------------- */

/* A cut tab (ENCORE-LOOK): two corners cut, ink keyline, shadow. */
static void cut_tab(float x, float y, float w, float h, float c, uint32_t t, uint32_t bo)
{
    int k, i;
    for (k = 0; k < 3; k++) {
        const float g = k < 2 ? 2.4f : 0, d = k == 0 ? 4.0f : 0;
        const uint32_t ct = k == 0 ? C_SHADOW : k == 1 ? C_INK : t;
        const uint32_t cbo = k == 0 ? C_SHADOW : k == 1 ? C_INK : bo;
        const uint32_t mt = mix(ct, cbo, c / h), mb = mix(ct, cbo, 1 - c / h);
        const float X0 = x - g + d, Y0 = y - g + d, X1 = x + w + g + d, Y1 = y + h + g + d;
        float a[8] = {X0, Y0, X1 - c, Y0, X1, Y0 + c, X0, Y0 + c};
        float m[8] = {X0, Y0 + c, X1, Y0 + c, X1, Y1 - c, X0, Y1 - c};
        float z[8] = {X0, Y1 - c, X1, Y1 - c, X1, Y1, X0 + c, Y1};
        for (i = 0; i < 8; i++) { a[i] *= K; m[i] *= K; z[i] *= K; }
        hk_quad(cb, a, ct, mt);
        hk_quad(cb, m, mt, mb);
        hk_quad(cb, z, mb, cbo);
    }
}
static void bar(float x0, float y0, float x1, float y1, float t, uint32_t c)
{
    stroke(cb, x0 * K, y0 * K, x1 * K, y1 * K, t * K, c);
    joint(cb, x0 * K, y0 * K, t * K, c);
    joint(cb, x1 * K, y1 * K, t * K, c);
}
/* Plain type on the phone: the menu font's size is its line's height,
 * so its letters come out smaller than the number says; this puts
 * them at the size the layout was drawn with. */
#define PH_TYPE 1.17f

/* U is the frame's width in card units, 1280 (16:9) to 1700. Four
 * side buttons down the left, the side's ten rows in the middle (all
 * of them, so nothing scrolls), the picked track at the right with
 * the cassette under it. */
static void phone(int sel, const char *paused, int pad, float ox, float oy, float U)
{
    const float x0 = 16, y0 = 16, x1 = U - 16, y1 = 704;
    const float railw = 250, lx0 = 312, gap = 18, nx1 = U - 38;
    const float listw = (nx1 - lx0 - gap) * .523f, lx1 = lx0 + listw;
    const float nx0 = lx1 + gap, nw = nx1 - nx0;
    const int side = sel / 10;
    const char S = (char)('A' + side);
    const Tr *q = T + sel;
    char s[64];
    int i, k, n = 0;
    for (i = 0; i < 40; i++) n += done(T + i);

    blk_begin(K0, ox, oy);
    body(x0, y0, x1, y1);

    /* the sides */
    for (i = 0; i < 4; i++) {
        const char c[2] = {(char)('A' + i), 0};
        const float x = 40, y = 38 + i * 166.0f, h = 152;
        const int on = i == side, m = nside(c[0]);
        cut_tab(x, y, railw, h, 14, on ? C_YEL_T : RGBA(40, 41, 52, 255),
                on ? C_YEL_B : RGBA(24, 24, 32, 255));
        lab(c, x + 20, y + 24, 54, on ? C_INK : C_WHITE, 's', 0);
        lab(SN(c[0]), x + 82, y + 30, 17, on ? C_INK : C_WHITE, 's', 156);
        snprintf(s, sizeof s, "%d of 10", m);
        sans(s, x + 82, y + 76, 21 * PH_TYPE, on ? "#0c0c12" : "#c8c8d0", 's', 156);
        for (k = 0; k < 10; k++) {
            const float a = x + 20 + k * 21.4f, b = y + 106;
            if (on) rc(a, b, a + 15, b + 20, k < m ? C_INK : RGBA(12, 12, 18, 60),
                       k < m ? C_INK : RGBA(12, 12, 18, 60));
            else lampx(a, b, 15, 20, k < m);
        }
        /* the gaps belong to a button too, half to each */
        zone(ACH_Z_SIDE + i, x0, y - 7, x + railw + 10, y + h + 7);
    }

    /* the side's heading */
    rr(lx0, 38, lx1, 688, 6, C_WINDOW);
    snprintf(s, sizeof s, "SIDE %c", S);
    let(s, lx0 + 22, 52, 27, C_YEL_T, 's', 0);
    if (pad) {
        const float kx = lx0 + 22 + text_width(s, 27 * K) / K + 22;
        keycap("L", kx, 54);
        keycap("R", kx + 28, 54);
    }
    lab(SN(S), lx1 - 22, 62, 16, C_SOFT, 'e', pad ? listw - 260 : listw - 180);
    rule(lx0 + 22, lx1 - 22, 92, 6, nside(S) / 10.0f, 11);

    /* the picked track */
    rr(nx0, 38, nx1, 446, 6, C_WINDOW);
    {
        const float X = nx0 + 22, X1 = nx1 - 22;
        lab(q->id, X, 60, 22, C_YEL_B, 's', 0);
        let(q->n, X, 100, 31, done(q) ? C_YEL_T : C_WHITE, 's', nw - 134);
        sans(q->d, X, 186, 27 * PH_TYPE, "#c8c8d0", 's', X1 - X);
        if (g_sans_n) g_sans[g_sans_n - 1].line = 37;
        if (done(q)) {
            lab("RECORDED", X, 392, 22, C_YEL_T, 's', 0);
            sans(q->date ? q->date : "", X1, 412, 24 * PH_TYPE, "#c8c8d0", 'e', nw - 230);
        } else if (q->max > 1) {
            snprintf(s, sizeof s, "%d of %d", q->v, q->max);
            sans(s, X, 370, 26 * PH_TYPE, "#f8f8f2", 's', 0);
            rule(X, X1, 392, 16, (float)q->v / (float)q->max, 21);
        } else sans("Not yet", X, 412, 26 * PH_TYPE, "#f8f8f2", 's', 0);
        if (paused) {
            const float w = text_width("PAUSED", 18 * K) / K;
            lab("PAUSED", X, 318, 18, C_YEL_T, 's', 0);
            sans(paused, X + w + 14, 335, 20 * PH_TYPE, "#c8c8d0", 's', X1 - X - w - 14);
        }
    }
    {   /* the way back to the menu */
        const float z = 76, x = nx1 - 12 - z, y = 50, c = z * .2f, mx = x + z / 2, my = y + z / 2;
        cut_tab(x, y, z, z, 10, RGBA(40, 41, 52, 255), RGBA(24, 24, 32, 255));
        bar(mx - c, my - c, mx + c, my + c, 4, C_WHITE);
        bar(mx - c, my + c, mx + c, my - c, 4, C_WHITE);
        zone(ACH_Z_CLOSE, x - 14, y0, x1, y + z + 14);
    }

    /* the tape and the count */
    rr(nx0, 460, nx1, 688, 6, C_WINDOW);
    blk_end();
    {
        const float cw = fminf(275, nw * .484f), ck = cw / 202;
        const float cy = 574 - cw * .32f;
        blk_begin(K0 * ck, ox + (nx0 + 22) * K0, oy + cy * K0);
        cassette_(0, 0, 202, n / 40.0f);
        blk_end();
        blk_begin(K0, ox, oy);
        {
            const float dx = nx0 + 22 + cw + 32, room = nx1 - 18 - dx, f = fminf(1, room / 208);
            snprintf(s, sizeof s, "%02d", n);
            for (k = 0; k < 2; k++) {
                const char d[2] = {s[k], 0};
                const float X = dx + k * 66 * f, w = 62 * f, y = 490;
                rr(X - 1.6f, y - 1.6f, X + w + 1.6f, y + 78 * f + 1.6f, 8, C_EMPTY);
                rr(X, y, X + w, y + 78 * f, 7, RGBA(24, 24, 32, 255));
                lab(d, X + 29 * f, y + 15 * f, 48 * f, C_WHITE, 'm', 0);
            }
            lab("/40", dx + 138 * f, 490 + 46 * f, 26 * f, C_SOFT, 's', 0);
            sans("tracks recorded", dx, 616, 23 * PH_TYPE, "#c8c8d0", 's', room);
        }
        blk_end();
    }

    /* the ten rows: the card's own, a third larger */
    {
        const float rk = 57.4f / 42.5f, w = (listw - 44) / rk;
        blk_begin(K0 * rk, ox + (lx0 + 22) * K0, oy + 106 * K0);
        s_row_type = PH_TYPE;
        for (i = 0; i < 10; i++) {
            const int t = side * 10 + i;
            row(T + t, 0, i * 42.5f, w, t == sel);
            zone(ACH_Z_ROW + t, -22 / rk, i * 42.5f - 1.0f, w + 22 / rk, (i + 1) * 42.5f - 1.0f);
        }
        s_row_type = 1;
        blk_end();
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
    K = K0 = scale;
    OX = OY = 0;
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

/* All that a page's picture depends on. */
typedef struct {
    int layout, sel, pad;
    float fw, fh;
    char paused[64];
    int v[ACH_TRACKS];
    char date[ACH_TRACKS][12];
} page_key;

static page_key s_page_key;
static ach_sans s_page_sans[96];
static ach_zone s_page_zones[20];
static int s_page_sans_n, s_page_zones_n;
static float s_page_scale;

int ach_card_draw_page(const ach_state *st, const ach_page_in *in, ach_page_out *out)
{
    HkBuf *b = ach_card_page_buffer();
    page_key key;
    int i, sel = in->sel < 0 || in->sel >= ACH_TRACKS ? 0 : in->sel, rebuilt = 0;
    /* 1280 x 720 units, fitted to the frame both ways */
    const float scale = fminf(in->fh / 720, in->fw / 1280);

    ach_card_begin(st, scale, s_page_sans, (int)(sizeof s_page_sans / sizeof s_page_sans[0]));
    memset(&key, 0, sizeof key);
    key.layout = in->layout; key.sel = sel; key.pad = in->pad != 0;
    key.fw = in->fw; key.fh = in->fh;
    if (in->paused) snprintf(key.paused, sizeof key.paused, "%s", in->paused);
    for (i = 0; i < ACH_TRACKS; i++) {
        key.v[i] = T[i].v;
        if (T[i].date) snprintf(key.date[i], sizeof key.date[i], "%.10s", T[i].date);
    }
    if (!s_page_kept || memcmp(&key, &s_page_key, sizeof key)) {
        const char *paused = in->paused ? key.paused : 0;
        const float oy = (in->fh - 720 * scale) / 2;
        ach_buf_reset(b);
        cb = b;
        g_zones = s_page_zones; g_zones_n = 0;
        g_zones_cap = (int)(sizeof s_page_zones / sizeof s_page_zones[0]);
        scrim(in->fw, in->fh);
        if (in->layout == ACH_LAYOUT_PHONE) {
            const float U = fminf(in->fw / scale, 1700);
            phone(sel, paused, in->pad, (in->fw - U * scale) / 2, oy, U);
        } else {
            blk_begin(scale, (in->fw - 1280 * scale) / 2, oy);
            list(sel < 20 ? 'A' : 'C', sel < 20 ? 'B' : 'D', T[sel].id, paused);
            blk_end();
        }
        s_page_sans_n = g_sans_n;
        s_page_zones_n = g_zones_n;
        s_page_scale = scale;
        s_page_key = key;
        s_page_kept = b->cap > 0;
        rebuilt = 1;
    }
    out->scale = s_page_scale;
    out->sans = s_page_sans; out->sans_n = s_page_sans_n;
    out->zones = s_page_zones; out->zone_n = s_page_zones_n;
    out->rebuilt = rebuilt;
    return b->n;
}

int ach_card_zone_at(const ach_page_out *out, float x, float y)
{
    int i;
    for (i = 0; i < out->zone_n; i++) {
        const ach_zone *z = &out->zones[i];
        if (x >= z->x0 && x < z->x1 && y >= z->y0 && y < z->y1) return z->what;
    }
    return ACH_Z_NONE;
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
