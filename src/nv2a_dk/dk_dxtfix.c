/* The DXT edge fix: see dk_dxtfix.h. Plain C, no deko3d, so the host
 * tests (tools/switch/test_dxtfix.c) build it as it is. */
#include "dk_dxtfix.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* How far, in texels, colour spreads into transparent areas. Bilinear
 * filtering reads one texel past an edge, and a mip level halves the
 * distances; three covers both with room to spare. */
#define DILATE_PASSES 3

static void rgb565(uint16_t c, int out[3])
{
    int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    out[0] = (r << 3) | (r >> 2);
    out[1] = (g << 2) | (g >> 4);
    out[2] = (b << 3) | (b >> 2);
}

static uint16_t pack565(const float c[3])
{
    int r = (int)(c[0] * 31.0f / 255.0f + 0.5f);
    int g = (int)(c[1] * 63.0f / 255.0f + 0.5f);
    int b = (int)(c[2] * 31.0f / 255.0f + 0.5f);
    r = r < 0 ? 0 : r > 31 ? 31 : r;
    g = g < 0 ? 0 : g > 63 ? 63 : g;
    b = b < 0 ? 0 : b > 31 ? 31 : b;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

int dk_bc1_has_transparency(const uint8_t *bc1, uint32_t w, uint32_t h)
{
    uint32_t n = ((w + 3) / 4) * ((h + 3) / 4), i, k;
    for (i = 0; i < n; i++) {
        const uint8_t *b = bc1 + (size_t)i * 8;
        uint32_t idx = (uint32_t)b[4] | ((uint32_t)b[5] << 8)
                     | ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
        if (rd16(b) > rd16(b + 2))
            continue;                   /* four-colour mode: opaque */
        for (k = 0; k < 16; k++)
            if (((idx >> (2 * k)) & 3) == 3)
                return 1;
    }
    return 0;
}

/* The palette a BC3 colour block decodes to (always four colours). */
static void palette4(uint16_t c0, uint16_t c1, int p[4][3])
{
    int i;
    rgb565(c0, p[0]);
    rgb565(c1, p[1]);
    for (i = 0; i < 3; i++) {
        p[2][i] = (2 * p[0][i] + p[1][i]) / 3;
        p[3][i] = (p[0][i] + 2 * p[1][i]) / 3;
    }
}

/* A colour block for 16 texels: endpoints on the colours' main axis,
 * then each texel's nearest of the four. Only opaque texels and the
 * transparent ones that were given a colour weigh in the fit. */
static void encode_color(const uint8_t rgb[16][3], const uint8_t use[16], uint8_t out[8])
{
    float mean[3] = { 0, 0, 0 }, cov[6] = { 0, 0, 0, 0, 0, 0 }, axis[3] = { 1, 1, 1 };
    float lo = 1e30f, hi = -1e30f, e0[3], e1[3];
    int i, k, n = 0, p[4][3];
    uint16_t c0, c1;
    uint32_t idx = 0;

    for (i = 0; i < 16; i++)
        if (use[i]) {
            for (k = 0; k < 3; k++) mean[k] += rgb[i][k];
            n++;
        }
    if (!n) {
        memset(out, 0, 8);              /* nothing to fit: black, index 0 */
        return;
    }
    for (k = 0; k < 3; k++) mean[k] /= (float)n;
    for (i = 0; i < 16; i++) {
        float d[3];
        if (!use[i]) continue;
        for (k = 0; k < 3; k++) d[k] = rgb[i][k] - mean[k];
        cov[0] += d[0] * d[0]; cov[1] += d[0] * d[1]; cov[2] += d[0] * d[2];
        cov[3] += d[1] * d[1]; cov[4] += d[1] * d[2]; cov[5] += d[2] * d[2];
    }
    /* Start the power iteration from the covariance row of the channel
     * that varies most. A fixed (1, 1, 1) start is orthogonal to every
     * spread whose r + g + b stays the same (pure red against pure green,
     * say): the first product is then zero, the loop stops at once and
     * every texel collapses onto the mean colour. The row of the widest
     * channel always has a part along the main axis unless a second axis
     * is nearly as wide, and then that one serves. */
    {
        int c = cov[3] > cov[0] ? (cov[5] > cov[3] ? 2 : 1) : (cov[5] > cov[0] ? 2 : 0);
        float sx = c == 0 ? cov[0] : c == 1 ? cov[1] : cov[2];
        float sy = c == 0 ? cov[1] : c == 1 ? cov[3] : cov[4];
        float sz = c == 0 ? cov[2] : c == 1 ? cov[4] : cov[5];
        float m = sx * sx + sy * sy + sz * sz;
        if (m >= 1e-12f) {
            m = 1.0f / sqrtf(m);
            axis[0] = sx * m; axis[1] = sy * m; axis[2] = sz * m;
        }
    }
    for (i = 0; i < 8; i++) {           /* power iteration: the main axis */
        float x = cov[0] * axis[0] + cov[1] * axis[1] + cov[2] * axis[2];
        float y = cov[1] * axis[0] + cov[3] * axis[1] + cov[4] * axis[2];
        float z = cov[2] * axis[0] + cov[4] * axis[1] + cov[5] * axis[2];
        float m = x * x + y * y + z * z;
        if (m < 1e-12f) break;
        m = 1.0f / sqrtf(m);
        axis[0] = x * m; axis[1] = y * m; axis[2] = z * m;
    }
    for (i = 0; i < 16; i++) {
        float t;
        if (!use[i]) continue;
        t = (rgb[i][0] - mean[0]) * axis[0] + (rgb[i][1] - mean[1]) * axis[1]
          + (rgb[i][2] - mean[2]) * axis[2];
        if (t < lo) lo = t;
        if (t > hi) hi = t;
    }
    for (k = 0; k < 3; k++) {
        e0[k] = mean[k] + hi * axis[k];
        e1[k] = mean[k] + lo * axis[k];
    }
    c0 = pack565(e0);
    c1 = pack565(e1);
    if (c0 < c1) { uint16_t s = c0; c0 = c1; c1 = s; }
    palette4(c0, c1, p);
    for (i = 0; i < 16; i++) {
        int best = 0, bd = 0x7FFFFFFF, j;
        for (j = 0; j < 4; j++) {
            int dr = rgb[i][0] - p[j][0], dg = rgb[i][1] - p[j][1], db = rgb[i][2] - p[j][2];
            int d = dr * dr + dg * dg + db * db;
            if (d < bd) { bd = d; best = j; }
        }
        if (c0 == c1) best = 0;
        idx |= (uint32_t)best << (2 * i);
    }
    out[0] = (uint8_t)c0; out[1] = (uint8_t)(c0 >> 8);
    out[2] = (uint8_t)c1; out[3] = (uint8_t)(c1 >> 8);
    out[4] = (uint8_t)idx; out[5] = (uint8_t)(idx >> 8);
    out[6] = (uint8_t)(idx >> 16); out[7] = (uint8_t)(idx >> 24);
}

int dk_bc1_to_bc3(const uint8_t *bc1, uint32_t w, uint32_t h, uint8_t *out)
{
    uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4, W = bw * 4, H = bh * 4;
    uint32_t bx, by, x, y, i, k;
    uint8_t *rgb, *cov, *next;
    int pass;

    rgb = (uint8_t *)malloc((size_t)W * H * 3);
    cov = (uint8_t *)malloc((size_t)W * H);     /* 2 opaque, 1 given a colour, 0 neither */
    next = (uint8_t *)malloc((size_t)W * H);
    if (!rgb || !cov || !next) {
        free(rgb); free(cov); free(next);
        return 0;
    }

    /* Decode the whole level: the colour of every texel and whether it
     * is opaque. */
    for (by = 0; by < bh; by++)
        for (bx = 0; bx < bw; bx++) {
            const uint8_t *b = bc1 + ((size_t)by * bw + bx) * 8;
            uint16_t c0 = rd16(b), c1 = rd16(b + 2);
            uint32_t idx = (uint32_t)b[4] | ((uint32_t)b[5] << 8)
                         | ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
            int p[4][3];
            rgb565(c0, p[0]);
            rgb565(c1, p[1]);
            for (k = 0; k < 3; k++) {
                if (c0 > c1) {
                    p[2][k] = (2 * p[0][k] + p[1][k]) / 3;
                    p[3][k] = (p[0][k] + 2 * p[1][k]) / 3;
                } else {
                    p[2][k] = (p[0][k] + p[1][k]) / 2;
                    p[3][k] = 0;
                }
            }
            for (i = 0; i < 16; i++) {
                uint32_t s = (idx >> (2 * i)) & 3;
                size_t t = (size_t)(by * 4 + i / 4) * W + bx * 4 + i % 4;
                for (k = 0; k < 3; k++) rgb[t * 3 + k] = (uint8_t)p[s][k];
                cov[t] = (c0 <= c1 && s == 3) ? 0 : 2;
            }
        }

    /* Spread colour into the transparent texels next to art, a ring at
     * a time: each takes the average of its covered neighbours. */
    for (pass = 0; pass < DILATE_PASSES; pass++) {
        int changed = 0;
        memcpy(next, cov, (size_t)W * H);
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++) {
                size_t t = (size_t)y * W + x;
                int sum[3] = { 0, 0, 0 }, n = 0, dx, dy;
                if (cov[t]) continue;
                for (dy = -1; dy <= 1; dy++)
                    for (dx = -1; dx <= 1; dx++) {
                        int nx = (int)x + dx, ny = (int)y + dy;
                        size_t u;
                        if ((dx | dy) == 0 || nx < 0 || ny < 0 || nx >= (int)W || ny >= (int)H)
                            continue;
                        u = (size_t)ny * W + (size_t)nx;
                        if (!cov[u]) continue;
                        for (k = 0; k < 3; k++) sum[k] += rgb[u * 3 + k];
                        n++;
                    }
                if (!n) continue;
                for (k = 0; k < 3; k++) rgb[t * 3 + k] = (uint8_t)(sum[k] / n);
                next[t] = 1;
                changed = 1;
            }
        memcpy(cov, next, (size_t)W * H);
        if (!changed) break;
    }

    /* Each block: BC3's alpha (255 or 0, exact), then its colour, the
     * BC1 bits as they were where four-colour mode kept them. */
    for (by = 0; by < bh; by++)
        for (bx = 0; bx < bw; bx++) {
            const uint8_t *b = bc1 + ((size_t)by * bw + bx) * 8;
            uint8_t *o = out + ((size_t)by * bw + bx) * 16;
            uint8_t px[16][3], use[16];
            uint64_t aidx = 0;
            int clear = 0;
            for (i = 0; i < 16; i++) {
                size_t t = (size_t)(by * 4 + i / 4) * W + bx * 4 + i % 4;
                if (cov[t] != 2) {
                    aidx |= (uint64_t)1 << (3 * i);     /* index 1: a1, 0 */
                    clear = 1;
                }
                for (k = 0; k < 3; k++) px[i][k] = rgb[t * 3 + k];
                use[i] = cov[t] != 0;
            }
            o[0] = 255; o[1] = 0;       /* a0 > a1: index 0 opaque, 1 clear */
            for (i = 0; i < 6; i++) o[2 + i] = (uint8_t)(aidx >> (8 * i));
            if (rd16(b) > rd16(b + 2) && !clear)
                memcpy(o + 8, b, 8);
            else
                encode_color(px, use, o + 8);
        }

    free(rgb); free(cov); free(next);
    return 1;
}
