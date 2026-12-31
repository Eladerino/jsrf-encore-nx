/* stage.h -- a made-up area in the layout of the game's stageNN.dat and
 * stageNN.bin, for the tests: streets between blocks, one street's name on a
 * texture with holes. Nothing in it is from the game. */
#ifndef PHONE_MAP_STAGE_H
#define PHONE_MAP_STAGE_H
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t *p; uint32_t n, cap; } Buf;
static uint32_t b_grow(Buf *b, uint32_t n)
{
    uint32_t at = b->n;
    if (b->n + n > b->cap) { b->cap = (b->n + n) * 2 + 64; b->p = (uint8_t *)realloc(b->p, b->cap); }
    memset(b->p + at, 0, n);
    b->n += n;
    return at;
}
static void b_u32(Buf *b, uint32_t at, uint32_t v) { memcpy(b->p + at, &v, 4); }
static void b_f(Buf *b, uint32_t at, float v) { memcpy(b->p + at, &v, 4); }
static uint32_t b_put(Buf *b, const void *d, uint32_t n) { uint32_t at = b_grow(b, (n + 15) & ~15u); memcpy(b->p + at, d, n); return at; }

/* A section of n blobs, an empty one for a blob of no size. */
static Buf section(const Buf *part, uint32_t n)
{
    Buf b = { 0, 0, 0 };
    uint32_t i;
    b_grow(&b, 0x10 + 16 * n);
    b_u32(&b, 4, n);
    for (i = 0; i < n; i++) {
        uint32_t at = part[i].n ? b_put(&b, part[i].p, part[i].n) : 0;
        b_u32(&b, 0x10 + 16 * i, at);
        b_u32(&b, 0x14 + 16 * i, 0x10 + 16 * (i + 1));
        b_u32(&b, 0x18 + 16 * i, part[i].n);
    }
    return b;
}

#define ST_STRIDE 32        /* place, normal, texture place: 0x112 */
typedef struct { float v[4096][8]; uint16_t ix[12288]; uint32_t nv, ni; } Shape;

/* Four corners round a face, clockwise from the side it is seen from. */
static void face(Shape *s, const float (*c)[3], float nx, float ny, float nz)
{
    static const float uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    static const int q[6] = { 0, 1, 2, 0, 2, 3 };
    uint32_t i, b = s->nv;
    for (i = 0; i < 4; i++) {
        float *v = s->v[s->nv++];
        v[0] = c[i][0]; v[1] = c[i][1]; v[2] = c[i][2]; v[3] = nx; v[4] = ny; v[5] = nz; v[6] = uv[i][0]; v[7] = uv[i][1];
    }
    for (i = 0; i < 6; i++) s->ix[s->ni++] = (uint16_t)(b + (uint32_t)q[i]);
}
static void flat(Shape *s, float x0, float z0, float x1, float z1, float y)
{ const float c[4][3] = { { x0, y, z1 }, { x1, y, z1 }, { x1, y, z0 }, { x0, y, z0 } }; face(s, c, 0, 1, 0); }
static void walls(Shape *s, float x0, float z0, float x1, float z1, float y0, float y1)
{
    const float a[4][3] = { { x0, y1, z0 }, { x1, y1, z0 }, { x1, y0, z0 }, { x0, y0, z0 } };
    const float b[4][3] = { { x1, y1, z1 }, { x0, y1, z1 }, { x0, y0, z1 }, { x1, y0, z1 } };
    const float c[4][3] = { { x0, y1, z1 }, { x0, y1, z0 }, { x0, y0, z0 }, { x0, y0, z1 } };
    const float d[4][3] = { { x1, y1, z0 }, { x1, y1, z1 }, { x1, y0, z1 }, { x1, y0, z0 } };
    face(s, a, 0, 0, -1); face(s, b, 0, 0, 1); face(s, c, -1, 0, 0); face(s, d, 1, 0, 0);
}

#define ST_NODES 4
#define ST_KEY 0x1234u
/* One model: an empty root, then the ground, the blocks (two materials in two
 * parts) and the name. off is where it puts the world's origin. */
static Buf model(const float *off)
{
    static Shape sh[3];
    static const uint32_t mat[3][2][5] = {      /* diffuse, specular, ambient, emissive, power */
        { { 0xFF54B49Fu }, { 0xFF54B49Fu } }, { { 0xFF35607Cu }, { 0xFF303038u } }, { { 0xFF101010u }, { 0xFF101010u } } };
    static const uint32_t part_tex[3] = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0 };
    Buf b = { 0, 0, 0 };
    uint32_t i, j, base = 0x10, top_ix;
    memset(sh, 0, sizeof sh);
    flat(&sh[0], -10, -8, 10, 8, 0);
    flat(&sh[0], 10, -2, 15, 1, 0);
    flat(&sh[0], -16, 2, -10, 5, 0);
    { static const float at[5][4] = { { -10, 7, 10, 8.5f }, { -11, -8, -9.5f, 1 }, { 9.5f, 2, 11, 7 }, { -4, -3, -1, 0 }, { 3, -5, 6, -3 } };
      for (i = 0; i < 5; i++) flat(&sh[1], at[i][0], at[i][1], at[i][2], at[i][3], 2);
      top_ix = sh[1].ni;
      for (i = 0; i < 5; i++) walls(&sh[1], at[i][0], at[i][1], at[i][2], at[i][3], 0, 2); }
    flat(&sh[2], -6, 2, 2, 4, .02f);
    b_grow(&b, 0x10 + 0x80 * ST_NODES);
    b_u32(&b, 4, ST_NODES);
    for (i = 0; i < ST_NODES; i++) {
        uint32_t n = base + 0x80 * i, mesh, parts, np = i == 2 ? 2 : 1, at;
        if (i == 1) for (j = 0; j < 3; j++) b_f(&b, n + 0x20 + 4 * j, off[j]);
        if (!i) continue;
        { const Shape *s = &sh[i - 1];
          mesh = b_grow(&b, 0x20);
          at = b_put(&b, s->v, s->nv * ST_STRIDE); b_u32(&b, mesh, at - base);
          b_u32(&b, mesh + 4, s->nv); b_u32(&b, mesh + 8, 0x112); b_u32(&b, mesh + 12, ST_STRIDE);
          at = b_put(&b, s->ix, s->ni * 2); b_u32(&b, mesh + 16, at - base); b_u32(&b, mesh + 20, s->ni);
          b_u32(&b, n, mesh - base);
          at = b_put(&b, mat[i - 1], sizeof mat[0]); b_u32(&b, n + 4, at - base); b_u32(&b, n + 0x6C, 2);
          if (i == 1) { b_u32(&b, n + 0xC, part_tex[0]); continue; }      /* no parts: all of it is one */
          parts = b_grow(&b, 0x20 * np);
          for (j = 0; j < np; j++) {
              uint32_t g = parts + 0x20 * j, first = np == 2 && j ? top_ix : 0, last = np == 2 && !j ? top_ix : s->ni;
              b_u32(&b, g, (last - first) / 3); b_u32(&b, g + 4, first); b_u32(&b, g + 0xC, part_tex[i - 1]); b_u32(&b, g + 0x10, j);
          }
          b_u32(&b, n + 0x70, parts - base); b_u32(&b, n + 0x74, np); }
    }
    return b;
}

/* 64 x 64, DXT3: thick bars that stand for letters, clear between. */
static Buf name_tex(void)
{
    Buf b = { 0, 0, 0 };
    uint32_t x, y, i;
    b_grow(&b, 0x20 + 64 * 64);
    b_u32(&b, 0, ST_KEY); b_u32(&b, 0x14, 64); b_u32(&b, 0x18, 0x106); b_u32(&b, 0x1C, 1);
    b.p[0x18 + 1] = 1;
    for (y = 0; y < 64; y++) for (x = 0; x < 64; x++) {
        uint8_t *k = b.p + 0x20 + (y / 4 * 16 + x / 4) * 16;
        i = y % 4 * 4 + x % 4;
        if (x % 12 < 4 && y > 8 && y < 56) k[i / 2] |= (uint8_t)(15 << (i % 2 * 4));
        k[8] = k[9] = 0xFF; k[10] = k[11] = 0xFF;
    }
    return b;
}

/* With a crowd, 40 other pictures come first in the file, as the Garage's
 * menus' do; the model asks for none of them. */
static void stage_of(Buf *dat, Buf *bin, int crowd)
{
    static const float off[3] = { 1, 0, -2 };
    static Buf t[42];
    Buf m[4], s[2], l[4], tb;
    uint32_t i, others = crowd ? 40 : 0;
    memset(t, 0, sizeof t); memset(m, 0, sizeof m); memset(l, 0, sizeof l);
    for (i = 0; i <= others; i++) { t[i] = name_tex(); if (i < others) b_u32(&t[i], 0, 0x9000u + i); }
    m[2] = model(off);                          /* the area's first place is model 2 */
    b_grow(&l[2], 16); b_u32(&l[2], 0, 1); b_u32(&l[2], 4, ST_KEY);
    s[0] = section(t, others + 2); s[1] = section(m, 4);
    *dat = section(s, 2);
    free(s[1].p);
    tb = section(l, 4);
    *bin = section(&tb, 1);
    free(tb.p); free(s[0].p); for (i = 0; i <= others; i++) free(t[i].p);
    free(m[2].p); free(l[2].p);
}
static void stage(Buf *dat, Buf *bin) { stage_of(dat, bin, 0); }

/* A made-up city in the layout of the menus' file: a model a place, each a
 * block of its own in the one space they share, and portraits after. The
 * models are the area's, moved. seen: which places there are. */
static void city_of(Buf *dat, Buf *bin, uint32_t seen)
{
    enum { MODELS = 238 };
    static const float off[3] = { 0, 0, 0 };
    static Buf m[MODELS], l[MODELS];
    Buf t[2], s[2], tb;
    uint32_t i, k, j;
    memset(m, 0, sizeof m); memset(l, 0, sizeof l); memset(t, 0, sizeof t);
    t[0] = name_tex();
    for (i = 0; i < 23 + 24; i++) {
        const int face = i >= 23;
        const uint32_t at = face ? 214 + i - 23 : 167 + i;
        const float x = face ? 0 : (float)(i % 6) * 9 - 22, y = face ? 0 : 12 - (float)(i / 6) * 8;
        Buf q;
        if (!face && !(seen >> i & 1)) continue;
        q = model(off);
        for (j = 1; j < ST_NODES; j++) {        /* shrunk, stood up to face the camera, and moved */
            const uint32_t mesh = 0x10 + *(const uint32_t *)(void *)(q.p + 0x10 + 0x80 * j), v = 0x10 + *(const uint32_t *)(void *)(q.p + mesh), n = *(const uint32_t *)(void *)(q.p + mesh + 4);
            for (k = 0; k < n; k++) {
                float a[3];
                memcpy(a, q.p + v + k * ST_STRIDE, 12);
                b_f(&q, v + k * ST_STRIDE, a[0] * .25f + x); b_f(&q, v + k * ST_STRIDE + 4, a[2] * .25f + y); b_f(&q, v + k * ST_STRIDE + 8, -a[1] * .25f);
            }
        }
        b_f(&q, 0x10 + 0x20, x); b_f(&q, 0x10 + 0x24, y); b_f(&q, 0x10 + 0x28, 0);
        m[at] = q;
        b_grow(&l[at], 16); b_u32(&l[at], 0, 1); b_u32(&l[at], 4, ST_KEY);
    }
    s[0] = section(t, 2); s[1] = section(m, MODELS);
    *dat = section(s, 2);
    tb = section(l, MODELS);
    *bin = section(&tb, 1);
    free(tb.p); free(s[0].p); free(s[1].p); free(t[0].p);
    for (i = 0; i < MODELS; i++) { free(m[i].p); free(l[i].p); }
}
#endif
