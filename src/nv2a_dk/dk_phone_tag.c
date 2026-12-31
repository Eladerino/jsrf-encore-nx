/* dk_phone_tag.c -- see dk_phone_tag.h. */
#include "dk_phone_tag.h"

#include <stdlib.h>
#include <string.h>

static const struct { int w, h; } k_canvas[PH_SIZES] = { { 128, 128 }, { 128, 128 }, { 384, 256 }, { 512, 256 }, { 1024, 256 } };
static const struct { int w, h; } k_room[PH_TAG_PICS] = { { 86, 19 }, { 114, 63 } };

size_t ph_tag_bytes(int size)
{
    return size < 0 || size >= PH_SIZES ? 0 : (size_t)k_canvas[size].w * (size_t)k_canvas[size].h;
}

void ph_tag_room(int pic, int *w, int *h)
{
    if (pic < 0 || pic >= PH_TAG_PICS) { *w = 0; *h = 0; return; }
    *w = k_room[pic].w;
    *h = k_room[pic].h;
}

/* One 4 x 4 block: red, green, blue already times the cover (0 to 15), and the cover. */
static void block(const uint8_t *b, uint16_t out[16][4])
{
    const unsigned c0 = b[8] | (unsigned)b[9] << 8, c1 = b[10] | (unsigned)b[11] << 8;
    unsigned c[4][3], i, k;
    for (k = 0; k < 2; k++) {
        const unsigned v = k ? c1 : c0, r = v >> 11, g = v >> 5 & 63, l = v & 31;
        c[k][0] = r << 3 | r >> 2; c[k][1] = g << 2 | g >> 4; c[k][2] = l << 3 | l >> 2;
    }
    for (k = 0; k < 3; k++) {
        c[2][k] = (2 * c[0][k] + c[1][k]) / 3;
        c[3][k] = (c[0][k] + 2 * c[1][k]) / 3;
    }
    for (i = 0; i < 16; i++) {
        const unsigned a = b[i / 2] >> (i & 1 ? 4 : 0) & 15, *q = c[b[12 + i / 4] >> (i % 4 * 2) & 3];
        for (k = 0; k < 3; k++) out[i][k] = (uint16_t)(q[k] * a);
        out[i][3] = (uint16_t)a;
    }
}

/* The largest w x h of the canvas's shape in the room there is. */
static void fit(int size, int pic, int *w, int *h)
{
    const int cw = k_canvas[size].w, ch = k_canvas[size].h, rw = k_room[pic].w, rh = k_room[pic].h;
    if (rw * ch < rh * cw) { *w = rw; *h = (rw * ch + cw / 2) / cw; }
    else { *h = rh; *w = (rh * cw + ch / 2) / ch; }
}

PhTag *ph_tag_make(const uint8_t *d, size_t n, int size)
{
    const size_t need = ph_tag_bytes(size);
    PhTag *t;
    uint32_t *sum[PH_TAG_PICS] = { 0 };         /* red, green, blue, cover, pixels for each */
    uint32_t solid = 0;
    int cw, ch, x, y, i, k, ok = 1;
    if (!d || !need || n < need || !(t = (PhTag *)calloc(1, sizeof *t))) return NULL;
    cw = k_canvas[size].w; ch = k_canvas[size].h;
    for (k = 0; k < PH_TAG_PICS; k++) {
        size_t m;
        fit(size, k, &t->pic[k].w, &t->pic[k].h);
        m = (size_t)t->pic[k].w * (size_t)t->pic[k].h;
        sum[k] = (uint32_t *)calloc(m, 5 * sizeof **sum);
        t->pic[k].px = (uint8_t *)malloc(m * 4);
        ok = ok && sum[k] && t->pic[k].px;
    }
    for (y = 0; ok && y < ch; y += 4) for (x = 0; x < cw; x += 4, d += 16) {
        uint16_t c[16][4];
        block(d, c);
        for (i = 0; i < 16; i++) {
            solid += c[i][3];
            for (k = 0; k < PH_TAG_PICS; k++) {
                uint32_t *s = sum[k] + 5 * ((size_t)((y + i / 4) * t->pic[k].h / ch) * (size_t)t->pic[k].w
                                            + (size_t)((x + i % 4) * t->pic[k].w / cw));
                s[0] += c[i][0]; s[1] += c[i][1]; s[2] += c[i][2]; s[3] += c[i][3]; s[4]++;
            }
        }
    }
    for (k = 0; ok && k < PH_TAG_PICS; k++) for (i = 0; i < t->pic[k].w * t->pic[k].h; i++) {
        const uint32_t *s = sum[k] + 5 * i, m = s[4] * 15;     /* every small pixel has some: the canvas is larger both ways */
        uint8_t *q = t->pic[k].px + 4 * i;
        q[0] = (uint8_t)((s[0] + m / 2) / m); q[1] = (uint8_t)((s[1] + m / 2) / m); q[2] = (uint8_t)((s[2] + m / 2) / m);
        q[3] = (uint8_t)((s[3] * 255 + m / 2) / m);
    }
    t->solid = (int)(solid / 15 * 100 / need);
    for (k = 0; k < PH_TAG_PICS; k++) free(sum[k]);
    if (!ok) { ph_tag_free(t); return NULL; }
    return t;
}

void ph_tag_free(PhTag *t)
{
    int k;
    if (!t) return;
    for (k = 0; k < PH_TAG_PICS; k++) free(t->pic[k].px);
    free(t);
}
