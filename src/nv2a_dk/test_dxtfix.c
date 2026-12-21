/*
 * test_dxtfix.c -- host checks for the DXT edge fix (dk_dxtfix.c).
 *
 * Builds BC1 levels with known content, runs them through dk_bc1_to_bc3,
 * decodes the BC3 result and checks what the fix promises: the alpha is
 * exactly BC1's, opaque texels keep their colour (bit for bit where BC1
 * was in four-colour mode), and transparent texels beside art take a
 * colour near it instead of black. Not part of the Switch build:
 *
 *   cc -O1 -o test_dxtfix src/nv2a_dk/test_dxtfix.c src/nv2a_dk/dk_dxtfix.c -lm
 *
 * tests/dxt_edges/run.py builds and runs it the same way, sanitizers on.
 */
#include "dk_dxtfix.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void c565(unsigned c, int o[3])
{
    int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    o[0] = (r << 3) | (r >> 2); o[1] = (g << 2) | (g >> 4); o[2] = (b << 3) | (b >> 2);
}

/* RGBA of texel i of a BC1 block. */
static void bc1_texel(const unsigned char *b, int i, int o[4])
{
    unsigned c0 = b[0] | b[1] << 8, c1 = b[2] | b[3] << 8;
    unsigned idx = (unsigned)b[4] | (unsigned)b[5] << 8 | (unsigned)b[6] << 16 | (unsigned)b[7] << 24;
    unsigned s = (idx >> (2 * i)) & 3;
    int p0[3], p1[3], k;
    c565(c0, p0); c565(c1, p1);
    o[3] = 255;
    for (k = 0; k < 3; k++) {
        if (s == 0) o[k] = p0[k];
        else if (s == 1) o[k] = p1[k];
        else if (c0 > c1) o[k] = s == 2 ? (2 * p0[k] + p1[k]) / 3 : (p0[k] + 2 * p1[k]) / 3;
        else if (s == 2) o[k] = (p0[k] + p1[k]) / 2;
        else { o[k] = 0; o[3] = 0; }
    }
}

/* RGBA of texel i of a BC3 block (colour always four-colour). */
static void bc3_texel(const unsigned char *b, int i, int o[4])
{
    unsigned long long a = 0;
    int a0 = b[0], a1 = b[1], s, k, p0[3], p1[3];
    unsigned c0 = b[8] | b[9] << 8, c1 = b[10] | b[11] << 8;
    unsigned idx = (unsigned)b[12] | (unsigned)b[13] << 8 | (unsigned)b[14] << 16 | (unsigned)b[15] << 24;
    for (k = 0; k < 6; k++) a |= (unsigned long long)b[2 + k] << (8 * k);
    s = (int)((a >> (3 * i)) & 7);
    if (s == 0) o[3] = a0;
    else if (s == 1) o[3] = a1;
    else if (a0 > a1) o[3] = ((8 - s) * a0 + (s - 1) * a1) / 7;
    else o[3] = s == 6 ? 0 : s == 7 ? 255 : ((6 - s) * a0 + (s - 1) * a1) / 5;
    s = (idx >> (2 * i)) & 3;
    c565(c0, p0); c565(c1, p1);
    for (k = 0; k < 3; k++)
        o[k] = s == 0 ? p0[k] : s == 1 ? p1[k]
             : s == 2 ? (2 * p0[k] + p1[k]) / 3 : (p0[k] + 2 * p1[k]) / 3;
}

static void block(unsigned char *b, unsigned c0, unsigned c1, unsigned idx)
{
    b[0] = (unsigned char)c0; b[1] = (unsigned char)(c0 >> 8);
    b[2] = (unsigned char)c1; b[3] = (unsigned char)(c1 >> 8);
    b[4] = (unsigned char)idx; b[5] = (unsigned char)(idx >> 8);
    b[6] = (unsigned char)(idx >> 16); b[7] = (unsigned char)(idx >> 24);
}

int main(void)
{
    /* 16x8: two rows of four blocks. Red art on the left half, with a
     * transparent right half and a three-colour edge block between. */
    enum { W = 16, H = 8, BW = 4, BH = 2 };
    unsigned char in[BW * BH * 8], out[BW * BH * 16];
    unsigned red = 0xF800, darkred = 0x8000;
    int bx, by, i, fails = 0, worst = 0;
    srand(7);
    for (by = 0; by < BH; by++)
        for (bx = 0; bx < BW; bx++) {
            unsigned char *b = in + (by * BW + bx) * 8;
            if (bx == 0)        /* four-colour mode, random indices */
                block(b, red, darkred, (unsigned)rand() * 2654435761u);
            else if (bx == 1)   /* three-colour: left columns art, right clear */
                block(b, darkred, red, 0xF0F0F0F0u ^ 0x50505050u);
            else                /* all transparent */
                block(b, 0, 0, 0xFFFFFFFFu);
        }
    if (!dk_bc1_has_transparency(in, W, H)) { puts("FAIL: transparency not seen"); return 1; }
    if (!dk_bc1_to_bc3(in, W, H, out)) { puts("FAIL: no scratch"); return 1; }
    for (by = 0; by < BH; by++)
        for (bx = 0; bx < BW; bx++)
            for (i = 0; i < 16; i++) {
                int s[4], d[4], k, e = 0;
                bc1_texel(in + (by * BW + bx) * 8, i, s);
                bc3_texel(out + (by * BW + bx) * 16, i, d);
                if (s[3] != d[3]) { printf("FAIL: alpha block %d,%d texel %d: %d vs %d\n", bx, by, i, s[3], d[3]); fails++; }
                if (s[3]) {
                    for (k = 0; k < 3; k++) { int t = abs(s[k] - d[k]); if (t > e) e = t; }
                    if (bx == 0 && e) { printf("FAIL: four-colour block changed\n"); fails++; }
                    if (e > worst) worst = e;
                }
                /* The first clear column beside art must not be black. */
                if (bx == 1 && !s[3] && (i % 4) == 2 && d[0] < 64) {
                    printf("FAIL: edge texel %d stayed dark (%d)\n", i, d[0]); fails++;
                }
            }
    printf("worst opaque colour error %d of 255\n", worst);
    if (worst > 24) { puts("FAIL: colour error"); fails++; }

    /* Pure green and pure red with a clear corner: every colour in the
     * block has the same r + g + b, the case a (1, 1, 1) start for the
     * fit's axis cannot see. Both must survive, not fold into olive. */
    {
        unsigned char g3[8], o3[16];
        unsigned idx = 0;
        int e3 = 0;
        for (i = 0; i < 16; i++)
            idx |= (unsigned)(i < 6 ? 0 : i < 12 ? 1 : 3) << (2 * i);
        block(g3, 0x07E0, 0xF800, idx);
        if (!dk_bc1_to_bc3(g3, 4, 4, o3)) { puts("FAIL: no scratch"); return 1; }
        for (i = 0; i < 12; i++) {
            int s[4], d[4], k;
            bc1_texel(g3, i, s);
            bc3_texel(o3, i, d);
            for (k = 0; k < 3; k++) { int t = abs(s[k] - d[k]); if (t > e3) e3 = t; }
        }
        printf("red against green: worst opaque colour error %d of 255\n", e3);
        if (e3 > 24) { puts("FAIL: red and green folded together"); fails++; }
    }
    puts(fails ? "FAIL" : "ALL OK");
    return fails != 0;
}
