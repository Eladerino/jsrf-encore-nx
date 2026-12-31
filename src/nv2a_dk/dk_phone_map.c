/* dk_phone_map.c -- the pause screen's map, small (see dk_phone_map.h). */
#include "dk_phone_map.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---- the file ------------------------------------------------------------------- */

/* Both files are sections in sections: a count at +4 and from +0x10 a chain of
 * entries { offset, next, size, 0 }, each offset from the section's own start. */
typedef struct { const uint8_t *p; size_t n; } Span;

static uint32_t u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static float f32(const uint8_t *p) { uint32_t v = u32(p); float f; memcpy(&f, &v, 4); return isfinite(f) ? f : 0; }

static int has(Span s, uint32_t at, uint64_t len) { return at <= s.n && len <= s.n - at; }
static uint32_t span_count(Span s) { return has(s, 0, 0x20) ? u32(s.p + 4) : 0; }

/* Entry i of a section, or an empty span. */
static Span entry(Span s, uint32_t i)
{
    Span out = { 0, 0 };
    uint32_t at = 0x10, k, off, size;
    if (i >= span_count(s) || i > 4096) return out;
    for (k = 0; k < i; k++) {
        if (!has(s, at, 16)) return out;
        at = u32(s.p + at + 4);
    }
    if (!has(s, at, 16)) return out;
    off = u32(s.p + at);
    size = u32(s.p + at + 8);
    if (!size || !has(s, off, 16)) return out;
    /* A section inside a file goes by its own offsets, so its size here is only a hint. */
    out.p = s.p + off;
    out.n = s.n - off;
    return out;
}

/* ---- textures ------------------------------------------------------------------- */

#define TEX_MAX 32
#define MIPS 10
typedef struct { uint32_t key; int size, mips, clear; uint8_t *mip[MIPS]; } Tex;     /* red green blue alpha */

static uint32_t swizzle(uint32_t x, uint32_t y)
{
    uint32_t v = 0, b;
    for (b = 0; b < 11; b++) v |= (x >> b & 1) << (2 * b) | (y >> b & 1) << (2 * b + 1);
    return v;
}

static void rgb565(uint32_t c, int *o)
{
    o[0] = (int)((c >> 11 & 31) * 255 / 31); o[1] = (int)((c >> 5 & 63) * 255 / 63); o[2] = (int)((c & 31) * 255 / 31);
}

/* One 4 x 4 block; kind 1, 3 or 5. */
static void block(const uint8_t *s, int kind, uint8_t *out, int w, int bx, int by)
{
    const uint8_t *c = kind == 1 ? s : s + 8;
    uint32_t c0 = u16(c), c1 = u16(c + 2), bits = u32(c + 4);
    int pal[4][4], i, k, a[8], four = kind != 1 || c0 > c1;
    rgb565(c0, pal[0]); rgb565(c1, pal[1]);
    for (k = 0; k < 3; k++) {
        pal[2][k] = four ? (2 * pal[0][k] + pal[1][k]) / 3 : (pal[0][k] + pal[1][k]) / 2;
        pal[3][k] = four ? (pal[0][k] + 2 * pal[1][k]) / 3 : 0;
    }
    pal[0][3] = pal[1][3] = pal[2][3] = 255; pal[3][3] = four ? 255 : 0;
    if (kind == 5) {
        a[0] = s[0]; a[1] = s[1];
        if (a[0] > a[1]) for (k = 1; k < 7; k++) a[k + 1] = ((7 - k) * a[0] + k * a[1]) / 7;
        else { for (k = 1; k < 5; k++) a[k + 1] = ((5 - k) * a[0] + k * a[1]) / 5; a[6] = 0; a[7] = 255; }
    }
    for (i = 0; i < 16; i++) {
        int x = bx + i % 4, y = by + i / 4;
        const int *p = pal[bits >> (2 * i) & 3];
        uint8_t *o;
        if (x >= w || y >= w) continue;
        o = out + 4 * (y * w + x);
        for (k = 0; k < 3; k++) o[k] = (uint8_t)p[k];
        if (kind == 3) o[3] = (uint8_t)((s[i / 2] >> (i % 2 * 4) & 15) * 17);
        else if (kind == 5) {
            int b = 3 * i, at = 2 + b / 8;
            uint32_t v = (uint32_t)s[at] | (at < 7 ? (uint32_t)s[at + 1] << 8 : 0);
            o[3] = (uint8_t)a[v >> (b % 8) & 7];
        } else o[3] = (uint8_t)p[3];
    }
}

/* A record: its key, then at +0x10 { 0, width, flags, levels } and the texels.
 * Bits 0-3 of the flags are the format; 0x1C0300 the packed ones. */
static int tex_read(Span s, Tex *t)
{
    uint32_t w, flags, fmt, x, y, i, clear = 0;
    uint64_t need;
    const uint8_t *d;
    int m;
    memset(t, 0, sizeof *t);
    if (!has(s, 0, 0x20)) return 0;
    t->key = u32(s.p);
    w = u32(s.p + 0x14) & 0xFFFF;
    flags = u32(s.p + 0x18);
    fmt = flags & 15;
    if (w < 4 || w > 1024 || (w & (w - 1)) || (flags & 0x8000)) return 0;
    if (flags & 0x1C0300) need = (uint64_t)w * w / 16 * (fmt == 4 || fmt == 6 ? 16 : 8);
    else need = (uint64_t)w * w * (fmt == 15 ? 1 : fmt == 5 || fmt == 6 ? 4 : 2);
    if (!has(s, 0x20, need)) return 0;
    d = s.p + 0x20;
    t->size = (int)w;
    t->mip[0] = (uint8_t *)malloc((size_t)w * w * 4);
    if (!t->mip[0]) return 0;
    if (flags & 0x1C0300) {
        int kind = fmt != 4 && fmt != 6 ? 1 : (flags & 0x40300) ? 3 : 5, step = kind == 1 ? 8 : 16;
        for (i = 0; i < w * w / 16; i++) block(d + (size_t)i * step, kind, t->mip[0], (int)w, (int)(i % (w / 4) * 4), (int)(i / (w / 4) * 4));
    } else for (y = 0; y < w; y++) for (x = 0; x < w; x++) {
        uint32_t at = flags & 0x20000 ? y * w + x : swizzle(x, y), v;
        uint8_t *o = t->mip[0] + 4 * ((size_t)y * w + x);
        int c[3];
        o[3] = 255;
        if (fmt == 15) { o[0] = o[1] = o[2] = d[at]; }
        else if (fmt == 5 || fmt == 6) {
            v = u32(d + 4 * at); o[0] = (uint8_t)(v >> 16); o[1] = (uint8_t)(v >> 8); o[2] = (uint8_t)v;
            if (fmt == 6) o[3] = (uint8_t)(v >> 24);
        } else {
            v = u16(d + 2 * at);
            if (fmt == 2) { rgb565(v, c); o[0] = (uint8_t)c[0]; o[1] = (uint8_t)c[1]; o[2] = (uint8_t)c[2]; }
            else if (fmt == 4) { o[0] = (uint8_t)((v >> 8 & 15) * 17); o[1] = (uint8_t)((v >> 4 & 15) * 17); o[2] = (uint8_t)((v & 15) * 17); o[3] = (uint8_t)((v >> 12) * 17); }
            else {
                o[0] = (uint8_t)((v >> 10 & 31) * 255 / 31); o[1] = (uint8_t)((v >> 5 & 31) * 255 / 31); o[2] = (uint8_t)((v & 31) * 255 / 31);
                if (fmt == 3) o[3] = v >> 15 ? 255 : 0;
            }
        }
    }
    for (i = 0; i < w * w; i++) {           /* times the alpha, so a clear texel's colour can't leak */
        uint8_t *o = t->mip[0] + 4 * (size_t)i;
        if (o[3] < 128) clear++;
        o[0] = (uint8_t)(o[0] * o[3] / 255); o[1] = (uint8_t)(o[1] * o[3] / 255); o[2] = (uint8_t)(o[2] * o[3] / 255);
    }
    t->clear = clear * 4 > w * w;           /* mostly holes: a street's name, not ground */
    t->mips = 1;
    for (m = 1, w /= 2; w && m < MIPS; m++, w /= 2) {
        const uint8_t *a = t->mip[m - 1];
        uint8_t *o = (uint8_t *)malloc((size_t)w * w * 4);
        if (!o) break;
        for (y = 0; y < w; y++) for (x = 0; x < w; x++) for (i = 0; i < 4; i++) {
            size_t q = 4 * ((size_t)(2 * y) * (2 * w) + 2 * x) + i, r = 4 * (size_t)(2 * w);
            o[4 * ((size_t)y * w + x) + i] = (uint8_t)((a[q] + a[q + 4] + a[q + r] + a[q + r + 4] + 2) / 4);
        }
        t->mip[m] = o;
        t->mips = m + 1;
    }
    return 1;
}

/* ---- the model ------------------------------------------------------------------ */

typedef struct { float v[3][3], uv[3][2]; uint8_t c[4]; int tex; } Tri;   /* v in view space; the colour lit */
typedef struct { Tri *t; int n, cap; } Tris;

#define TRIS_MAX 60000

static void view_of(const PhMap *m, const float *p, float *o)
{
    int k;
    for (k = 0; k < 3; k++) o[k] = p[0] * m->m[0][k] + p[1] * m->m[1][k] + p[2] * m->m[2][k] + m->m[3][k];
}

/* The game's own steps: back from the target, over by the place, then the
 * angles, Z first and X last, each turning the rows. */
static void camera(PhMap *m, const PhMapCam *c)
{
    static const int row[3][2] = { { 0, 1 }, { 2, 0 }, { 1, 2 } };        /* Z, Y, X: the rows each one mixes */
    int k, i;
    memset(m->m, 0, sizeof m->m);
    for (k = 0; k < 3; k++) { m->m[k][k] = 1; m->m[3][k] = c->pos[k] - c->target[k]; }
    for (i = 0; i < 3; i++) {
        float a = c->angle[2 - i] * 3.14159265f / 180, s = sinf(a), q = cosf(a), *r0 = m->m[row[i][0]], *r1 = m->m[row[i][1]];
        for (k = 0; k < 3; k++) {
            float x = r0[k], y = r1[k];
            r0[k] = q * x + s * y;
            r1[k] = q * y - s * x;
        }
    }
}

typedef struct { Span s; uint32_t verts, count, flags, stride, uv, col, nrm; } Verts;

static int verts_of(Span s, uint32_t mesh, Verts *v)
{
    static const uint8_t place[8] = { 12, 12, 16, 16, 20, 24, 28, 32 };   /* by bits 1-3: the position and its weights */
    uint32_t at;
    v->s = s;
    v->verts = u32(s.p + mesh); v->count = u32(s.p + mesh + 4); v->flags = u32(s.p + mesh + 8); v->stride = u32(s.p + mesh + 12);
    at = place[v->flags >> 1 & 7];
    v->nrm = v->col = v->uv = 0;
    if (v->flags & 0x10) { v->nrm = at; at += 12; }
    if (v->flags & 0x20) at += 4;
    if (v->flags & 0x40) { v->col = at; at += 4; }
    if (v->flags & 0x80) at += 4;
    if (v->flags >> 8 & 15) { v->uv = at; at += 8; }
    return v->count && v->count <= 65536 && v->stride >= at && v->stride <= 256 && has(s, v->verts, (uint64_t)v->count * v->stride);
}

/* lit: 0 as it comes, 1 by the light from the camera, 2 in full light (the menus' own pieces). */
static int add(Tris *a, const PhMap *m, const Verts *v, const uint32_t *ix, const uint8_t *mat, int lit, int tex)
{
    float n[3] = { 0, 0, 0 }, col[3] = { 0, 0, 0 }, alpha = 255;
    Tri *t;
    int i, k;
    if (ix[0] == ix[1] || ix[1] == ix[2] || ix[0] == ix[2]) return 1;     /* a strip turning a corner */
    for (i = 0; i < 3; i++) if (ix[i] >= v->count) return 0;
    if (a->n >= TRIS_MAX) return 0;
    if (a->n == a->cap) {
        int cap = a->cap ? a->cap * 2 : 512;
        Tri *q = (Tri *)realloc(a->t, (size_t)cap * sizeof *q);
        if (!q) return 0;
        a->t = q; a->cap = cap;
    }
    t = &a->t[a->n];
    t->tex = tex;
    for (i = 0; i < 3; i++) {
        const uint8_t *p = v->s.p + v->verts + (size_t)ix[i] * v->stride;
        float at[3] = { f32(p), f32(p + 4), f32(p + 8) }, full[3] = { 255, 255, 255 };
        view_of(m, at, t->v[i]);
        if (t->v[i][2] < .5f) return 1;                                   /* no map comes this near the camera */
        t->uv[i][0] = v->uv ? f32(p + v->uv) : 0;
        t->uv[i][1] = v->uv ? f32(p + v->uv + 4) : 0;
        if (v->col) { const uint8_t *q = p + v->col; full[0] = q[2]; full[1] = q[1]; full[2] = q[0]; alpha = q[3]; }
        else if (lit && mat) { full[0] = mat[2]; full[1] = mat[1]; full[2] = mat[0]; alpha = mat[3]; }
        if (lit) {
            float nz = 1, len;
            if (v->nrm) {
                const uint8_t *q = p + v->nrm;
                for (k = 0; k < 3; k++) n[k] = f32(q) * m->m[0][k] + f32(q + 4) * m->m[1][k] + f32(q + 8) * m->m[2][k];
                len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                nz = len > 0 ? -n[2] / len : 0;                           /* the light comes from the camera */
            }
            if (nz < 0) nz = 0;
            if (lit == 2) nz = 1;
            for (k = 0; k < 3; k++) full[k] = full[k] * nz + (mat ? mat[12 + 2 - k] : 0);    /* and what glows by itself */
        }
        for (k = 0; k < 3; k++) col[k] += (full[k] > 255 ? 255 : full[k]) / 3;
    }
    for (k = 0; k < 3; k++) t->c[k] = (uint8_t)(col[k] + .5f);
    t->c[3] = (uint8_t)alpha;
    a->n++;
    return 1;
}

static int part(Tris *a, const PhMap *m, const Verts *v, uint32_t mesh, uint32_t first, uint32_t tris, const uint8_t *mat, int lit, int tex)
{
    uint32_t at = u32(v->s.p + mesh + 0x10), n = u32(v->s.p + mesh + 0x14), strip = u32(v->s.p + mesh + 0x18), i, ix[3];
    if (strip > 1) return 1;                                              /* loose quads: nothing the maps are made of */
    if (n > 200000 || !has(v->s, at, (uint64_t)n * 2)) return 0;
    if (tris > n || first > n || (strip ? (uint64_t)first + tris + 2 : (uint64_t)first + (uint64_t)tris * 3) > n) return tris == 0;
    for (i = 0; i < tris; i++) {
        uint32_t k = first + (strip ? i : i * 3), odd = strip && (i & 1);
        ix[0] = u16(v->s.p + at + 2 * k);
        ix[1] = u16(v->s.p + at + 2 * (k + 1 + odd));
        ix[2] = u16(v->s.p + at + 2 * (k + 2 - odd));
        if (!add(a, m, v, ix, mat, lit, tex)) return 0;
    }
    return 1;
}

#define NODE 0x80u
static int tex_of(const Tex *t, int n, Span list, uint32_t i)
{
    uint32_t key;
    int k;
    if (!list.p || i >= u32(list.p) || !has(list, 4 + 4 * i, 4)) return -1;
    key = u32(list.p + 4 + 4 * i);
    for (k = 0; k < n; k++) if (t[k].key == key) return k;
    return -1;
}

/* The model's own: the Garage's file holds its menus' pictures as well, more
 * than are kept here and some of them large. */
static int tex_wanted(Span t, Span list)
{
    uint32_t i, n = list.p && has(list, 0, 4) ? u32(list.p) : 0;
    for (i = 0; i < n && has(list, 4 + 4 * i, 4); i++) if (u32(list.p + 4 + 4 * i) == u32(t.p)) return 1;
    return 0;
}

static int model_read(Span box, Span list, const Tex *tex, int texs, PhMap *m, Tris *a, int full, const char **why)
{
    uint32_t n = u32(box.p + 4), i, j;
    Span s;
    int lit = 1;
    *why = "the model's shape";
    if (!has(box, 0x10, (uint64_t)n * NODE) || !n || n > 256) return 0;
    s.p = box.p + 0x10; s.n = box.n - 0x10;                               /* its offsets are from here */
    if (n > 1) for (i = 0; i < 3; i++) m->off[i] = f32(s.p + NODE + 0x20 + 4 * i);
    i = u32(s.p + (n - 1) * NODE);
    if (i && has(s, i, 0x20)) lit = (u32(s.p + i + 8) & 0x10) != 0;
    if (full) lit = 2;
    for (i = 0; i < n; i++) {
        const uint8_t *q = s.p + i * NODE;
        uint32_t mesh = u32(q), mats = u32(q + 4), nmat = u32(q + 0x6C), parts = u32(q + 0x70), np = u32(q + 0x74);
        Verts v;
        if (!mesh) continue;
        if (!has(s, mesh, 0x20) || !verts_of(s, mesh, &v)) return 0;
        if (mats && (nmat > 256 || !has(s, mats, (uint64_t)(nmat ? nmat : 1) * 20))) return 0;
        if (!np) {
            uint32_t ni = u32(s.p + mesh + 0x14), strip = u32(s.p + mesh + 0x18);
            if (!part(a, m, &v, mesh, 0, strip ? (ni > 2 ? ni - 2 : 0) : ni / 3, mats ? s.p + mats : NULL, lit, tex_of(tex, texs, list, u32(q + 0xC)))) return 0;
            continue;
        }
        if (np > 256 || !has(s, parts, (uint64_t)np * 0x20)) return 0;
        for (j = 0; j < np; j++) {
            const uint8_t *g = s.p + parts + j * 0x20;
            uint32_t mi = u32(g + 0x10);
            if (!part(a, m, &v, mesh, u32(g + 4), u32(g), mats && mi < nmat ? s.p + mats + mi * 20 : NULL, lit,
                      tex_of(tex, texs, list, u32(g + 0xC)))) return 0;
        }
    }
    *why = a->n ? "" : "the model is empty";
    return a->n > 0;
}

/* ---- drawing it ------------------------------------------------------------------- */

/* Dots across a pixel: fewer for the large picture, whose pixels are small already. */
#define FINE_OF(p) ((p)->w >= PH_MAP_PAUSE_W ? 2 : 3)

static void sample(const Tex *t, int m, float u, float v, float *o)
{
    int w = t->size >> m, x, y, k;
    const uint8_t *p;
    u -= floorf(u); v -= floorf(v);
    x = (int)(u * (float)w); y = (int)(v * (float)w);
    if (x >= w) x = w - 1;
    if (y >= w) y = w - 1;
    p = t->mip[m] + 4 * ((size_t)y * w + x);
    for (k = 0; k < 4; k++) o[k] = p[k] / 255.f;
}

/* who: which piece each dot is, or NULL; it is `id`'s. sides: seen from both. */
static void tri(const PhMapPic *pic, float *zb, float *px, const Tri *t, const Tex *tex, uint8_t *who, uint8_t id, int sides)
{
    const int FINE = FINE_OF(pic), w = pic->w * FINE, h = pic->h * FINE;
    float x[3], y[3], iz[3], area, mx = 1e9f, my = 1e9f, nx = -1e9f, ny = -1e9f;
    int i, k, X, Y, x0, x1, y0, y1, mip = 0;
    for (i = 0; i < 3; i++) {
        iz[i] = 1 / t->v[i][2];
        x[i] = (pic->ox + pic->zoom * t->v[i][0] * iz[i]) * FINE;
        y[i] = (pic->oy - pic->zoom * t->v[i][1] * iz[i]) * FINE;
        if (x[i] < mx) mx = x[i];
        if (x[i] > nx) nx = x[i];
        if (y[i] < my) my = y[i];
        if (y[i] > ny) ny = y[i];
    }
    area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (!((sides ? fabsf(area) : area) > 1e-6f)) return;                  /* seen from behind: the game leaves it out too */
    if (nx < 0 || ny < 0 || mx >= (float)w || my >= (float)h) return;
    x0 = mx > 0 ? (int)mx : 0; y0 = my > 0 ? (int)my : 0;
    x1 = nx < (float)(w - 1) ? (int)nx : w - 1; y1 = ny < (float)(h - 1) ? (int)ny : h - 1;
    if (tex) {
        float ta = fabsf((t->uv[1][0] - t->uv[0][0]) * (t->uv[2][1] - t->uv[0][1]) - (t->uv[2][0] - t->uv[0][0]) * (t->uv[1][1] - t->uv[0][1]))
                   * (float)tex->size * (float)tex->size / fabsf(area);
        while (ta > 2 && mip + 1 < tex->mips) { ta /= 4; mip++; }
    }
    for (Y = y0; Y <= y1; Y++) for (X = x0; X <= x1; X++) {
        float cx = (float)X + .5f, cy = (float)Y + .5f, b[3], z, c[4], *o;
        size_t at = (size_t)Y * w + X;
        b[0] = ((x[1] - cx) * (y[2] - cy) - (x[2] - cx) * (y[1] - cy)) / area;
        b[1] = ((x[2] - cx) * (y[0] - cy) - (x[0] - cx) * (y[2] - cy)) / area;
        b[2] = 1 - b[0] - b[1];
        if (b[0] < 0 || b[1] < 0 || b[2] < 0) continue;
        z = b[0] * iz[0] + b[1] * iz[1] + b[2] * iz[2];
        if (z < zb[at] * .9999f) continue;                                /* .9999: a name lies on its street */
        if (tex) {
            float u = 0, v = 0;
            for (k = 0; k < 3; k++) { u += b[k] * iz[k] * t->uv[k][0]; v += b[k] * iz[k] * t->uv[k][1]; }
            sample(tex, mip, u / z, v / z, c);
        } else c[0] = c[1] = c[2] = c[3] = 1;
        for (k = 0; k < 3; k++) c[k] *= t->c[k] / 255.f * (t->c[3] / 255.f);
        c[3] *= t->c[3] / 255.f;
        if (c[3] < .02f) continue;
        o = px + 4 * at;
        for (k = 0; k < 4; k++) o[k] = o[k] * (1 - c[3]) + c[k];
        if (c[3] > .5f) { zb[at] = z; if (who) who[at] = id; }
    }
}

static int picture(PhMapPic *p, const Tris *a, const Tex *tex, int names)
{
    const int FINE = FINE_OF(p);
    const size_t n = (size_t)p->w * FINE * p->h * FINE;
    float *zb = (float *)calloc(n, sizeof *zb), *px = (float *)calloc(n * 4, sizeof *px);
    int i, x, y, k, u, v, pass;
    p->px = (uint8_t *)malloc((size_t)p->w * p->h * 4);
    if (!zb || !px || !p->px) { free(zb); free(px); free(p->px); p->px = NULL; return 0; }
    for (pass = 0; pass < 2; pass++) for (i = 0; i < a->n; i++) {         /* what has holes goes over the rest */
        const Tri *t = &a->t[i];
        const Tex *q = t->tex >= 0 ? &tex[t->tex] : NULL;
        if ((q && q->clear) != pass || (pass && !names)) continue;
        tri(p, zb, px, t, q, NULL, 0, 0);
    }
    for (y = 0; y < p->h; y++) for (x = 0; x < p->w; x++) for (k = 0; k < 4; k++) {
        float s = 0;
        for (v = 0; v < FINE; v++) for (u = 0; u < FINE; u++) s += px[4 * (((size_t)y * FINE + v) * p->w * FINE + x * FINE + u) + k];
        p->px[4 * ((size_t)y * p->w + x) + k] = (uint8_t)(s / (FINE * FINE) * 255 + .5f);
    }
    free(zb); free(px);
    return 1;
}

/* The large one, a half at a time: whole it would want twice the memory of any
 * other. The map can do without it, so it says nothing if there is none. */
static void wall(PhMapPic *p, const Tris *a, const Tex *tex, float x0, float y0, float x1, float y1)
{
    const float zx = (PH_MAP_WALL_W - 24) / (x1 - x0), zy = (PH_MAP_WALL_H - 24) / (y1 - y0);
    const size_t half = (size_t)PH_MAP_WALL_W * (PH_MAP_WALL_H / 2) * 4;
    int i;
    p->w = PH_MAP_WALL_W; p->h = PH_MAP_WALL_H;
    p->zoom = zx < zy ? zx : zy;
    p->ox = PH_MAP_WALL_W / 2.f - p->zoom * (x0 + x1) / 2;
    p->oy = PH_MAP_WALL_H / 2.f - p->zoom * (y0 + y1) / 2;
    p->px = (uint8_t *)malloc(half * 2);
    for (i = 0; i < 2 && p->px; i++) {
        PhMapPic q = *p;
        q.h = PH_MAP_WALL_H / 2;
        q.oy -= (float)(i * q.h);
        if (picture(&q, a, tex, 1)) memcpy(p->px + i * half, q.px, half);
        else { free(p->px); p->px = NULL; }
        free(q.px);
    }
}

/* The textures the file has for this list; how many. */
static int texs_read(Span texs, Span list, Tex *tex, PhMap *m)
{
    int i, n = 0;
    for (i = 0; i < (int)span_count(texs) && n < TEX_MAX; i++) {
        Span t = entry(texs, (uint32_t)i);
        if (i == 0 && m && has(t, 0, 0x20)) { m->tex_w0 = u32(t.p + 0x14); m->tex_flags0 = u32(t.p + 0x18); }
        if (!has(t, 0, 0x20) || !tex_wanted(t, list)) continue;
        if (tex_read(t, &tex[n])) n++;
        else if (tex[n].mip[0]) { free(tex[n].mip[0]); tex[n].mip[0] = NULL; }
    }
    return n;
}
static void texs_drop(Tex *tex)
{
    int i, k;
    if (tex) for (i = 0; i < TEX_MAX; i++) for (k = 0; k < MIPS; k++) { free(tex[i].mip[k]); tex[i].mip[k] = NULL; }
}

PhMap *ph_map_make(const uint8_t *dat, size_t dat_n, const uint8_t *bin, size_t bin_n,
                   unsigned model, const PhMapCam *cam, const char **why)
{
    const char *none;
    Span d = { dat, dat_n }, b = { bin, bin_n }, texs = entry(d, 0), models = entry(d, 1), box = entry(models, model), list = { 0, 0 };
    Tex *tex = (Tex *)calloc(TEX_MAX, sizeof *tex);
    PhMap *m = (PhMap *)calloc(1, sizeof *m);
    Tris a = { 0, 0, 0 };
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    int n = 0, i, k, ok = 0;
    if (!why) why = &none;
    *why = "no memory";
    if (!tex || !m) goto out;
    *why = "no such model in the file";
    if (!box.p) goto out;
    if (bin) list = entry(entry(b, 0), model);
    m->tex_records = (int)span_count(texs);
    n = texs_read(texs, list, tex, m);
    camera(m, cam);
    if (!model_read(box, list, tex, n, m, &a, 0, why)) goto out;
    m->tris = a.n;
    m->textures = n;
    for (i = 0; i < a.n; i++) {
        if (a.t[i].tex >= 0 && tex[a.t[i].tex].clear) m->names++;
    }
    if (m->names == a.n) {                  /* all of it is: then that's the map, and no part of it a name */
        for (i = 0; i < n; i++) tex[i].clear = 0;
        m->names = 0;
    }
    for (i = 0; i < a.n; i++) {
        if (a.t[i].tex >= 0 && tex[a.t[i].tex].clear) continue;
        for (k = 0; k < 3; k++) {
            float x = a.t[i].v[k][0] / a.t[i].v[k][2], y = -a.t[i].v[k][1] / a.t[i].v[k][2];
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
    }
    *why = "the map has no size";
    if (!(x1 - x0 > 1e-4f) || !(y1 - y0 > 1e-4f)) goto out;
    *why = "no memory";
    for (i = 0; i < 2; i++) {               /* all of it, in the middle: the phone's page, and the pause page */
        PhMapPic *p = &m->pic[i ? PH_MAP_PAUSE : PH_MAP_WHOLE];
        float zx, zy;
        p->w = i ? PH_MAP_PAUSE_W : PH_MAP_PAGE_W; p->h = i ? PH_MAP_PAUSE_H : PH_MAP_PAGE_H;
        zx = (float)(p->w - (i ? 34 : 10)) / (x1 - x0); zy = (float)(p->h - (i ? 46 : 16)) / (y1 - y0);
        p->zoom = zx < zy ? zx : zy;
        p->ox = (float)p->w / 2 - p->zoom * (x0 + x1) / 2;
        p->oy = (float)p->h / 2 - p->zoom * (y0 + y1) / 2;
        if (!picture(p, &a, tex, i)) goto out;
    }
    for (i = 0; i < PH_MAP_PICS; i++) {     /* two that slide under you, and the home screen's whole */
        PhMapPic *p = &m->pic[i];
        float zx = 104 / (x1 - x0), zy = 66 / (y1 - y0);
        if (i == PH_MAP_WHOLE || i == PH_MAP_PAUSE || i == PH_MAP_WALL) continue;
        p->zoom = i == PH_MAP_CLOSE ? m->pic[PH_MAP_WHOLE].zoom * PH_MAP_CLOSER : (zx < zy ? zx : zy) * (i == PH_MAP_FAR ? 1 : PH_MAP_HOME_CLOSER);
        p->w = (int)(p->zoom * (x1 - x0)) + 4; p->h = (int)(p->zoom * (y1 - y0)) + 4;
        p->ox = 2 - p->zoom * x0; p->oy = 2 - p->zoom * y0;
        if (!picture(p, &a, tex, i == PH_MAP_CLOSE)) goto out;
    }
    wall(&m->pic[PH_MAP_WALL], &a, tex, x0, y0, x1, y1);
    *why = "";
    ok = 1;
out:
    free(a.t);
    texs_drop(tex);
    free(tex);
    if (!ok) { ph_map_free(m); m = NULL; }
    return m;
}

void ph_map_free(PhMap *m)
{
    int i;
    if (!m) return;
    for (i = 0; i < PH_MAP_PICS; i++) free(m->pic[i].px);
    free(m);
}

/* ---- the city, and the skaters' portraits ------------------------------------------- */

/* The game's steps for the city are the other way about from an area's: over
 * by the place, the angles, and back from the target last. */
static void city_camera(PhMap *m, const PhMapCam *c)
{
    PhMapCam turn = *c;
    float o[3];
    int k;
    memset(turn.target, 0, sizeof turn.target);
    memset(turn.pos, 0, sizeof turn.pos);
    camera(m, &turn);
    for (k = 0; k < 3; k++) o[k] = -(c->target[0] * m->m[0][k] + c->target[1] * m->m[1][k] + c->target[2] * m->m[2][k]) + c->pos[k];
    memcpy(m->m[3], o, sizeof o);
}

/* The places that are on it: the last stage, the train and the versus games' never are. */
static int city_place(int n) { return n < 14 || n == 22; }

static void bounds(const Tri *t, float *x0, float *y0, float *x1, float *y1)
{
    int k;
    for (k = 0; k < 3; k++) {
        const float x = t->v[k][0] / t->v[k][2], y = -t->v[k][1] / t->v[k][2];
        if (x < *x0) *x0 = x;
        if (x > *x1) *x1 = x;
        if (y < *y0) *y0 = y;
        if (y > *y1) *y1 = y;
    }
}

/* Dots to pixels: the four parts' mean, and the place that has the most of each. */
static void dots_down(const PhMapPic *p, const float *px, const uint8_t *who, uint8_t *out, uint8_t *mine)
{
    const int FINE = FINE_OF(p), w = p->w * FINE;
    int x, y, u, v, k;
    for (y = 0; y < p->h; y++) for (x = 0; x < p->w; x++) {
        float s[4] = { 0, 0, 0, 0 };
        int n[PH_CITY_PLACES + 1] = { 0 }, best = 0;
        for (v = 0; v < FINE; v++) for (u = 0; u < FINE; u++) {
            const size_t at = ((size_t)y * FINE + v) * w + x * FINE + u;
            for (k = 0; k < 4; k++) s[k] += px[4 * at + k];
            if (who && who[at] && who[at] <= PH_CITY_PLACES && ++n[who[at]] > n[best]) best = who[at];
        }
        for (k = 0; k < 4; k++) out[4 * ((size_t)y * p->w + x) + k] = (uint8_t)(s[k] / (FINE * FINE) * 255 + .5f);
        if (mine) mine[(size_t)y * p->w + x] = (uint8_t)best;
    }
}

/* One portrait, as large as fits its square. */
static uint8_t *portrait(Span box, Span list, Span texs, Tex *tex)
{
    static const PhMapCam far = { { 0, 0, 0 }, { 0, 0, 2000 }, { 0, 0, 0 } };      /* flat, near enough */
    PhMapPic p = { PH_CITY_FACE, PH_CITY_FACE, 0, 0, 0, NULL };
    const int FINE = FINE_OF(&p);
    const size_t dots = (size_t)p.w * FINE * p.h * FINE;
    const char *why;
    PhMap *m = (PhMap *)calloc(1, sizeof *m);
    Tris a = { 0, 0, 0 };
    uint8_t *out = NULL;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, *zb = NULL, *px = NULL;
    int n, i;
    if (!m || !box.p) { free(m); return NULL; }
    n = texs_read(texs, list, tex, NULL);
    camera(m, &far);
    if (model_read(box, list, tex, n, m, &a, 1, &why)) {
        for (i = 0; i < a.n; i++) bounds(&a.t[i], &x0, &y0, &x1, &y1);
        zb = (float *)calloc(dots, sizeof *zb);
        px = (float *)calloc(dots * 4, sizeof *px);
        if (zb && px && x1 > x0 && y1 > y0 && (out = (uint8_t *)malloc((size_t)p.w * p.h * 4)) != NULL) {
            const float zx = (float)(p.w - 4) / (x1 - x0), zy = (float)(p.h - 4) / (y1 - y0);
            p.zoom = zx < zy ? zx : zy;
            p.ox = (float)p.w / 2 - p.zoom * (x0 + x1) / 2;
            p.oy = (float)p.h / 2 - p.zoom * (y0 + y1) / 2;
            for (i = 0; i < a.n; i++) tri(&p, zb, px, &a.t[i], a.t[i].tex >= 0 ? &tex[a.t[i].tex] : NULL, NULL, 0, 1);
            dots_down(&p, px, NULL, out, NULL);
        }
    }
    free(zb); free(px); free(a.t); free(m);
    texs_drop(tex);
    return out;
}

PhCity *ph_city_make(const uint8_t *dat, size_t dat_n, const uint8_t *bin, size_t bin_n, const PhMapCam *cam, const char **why)
{
    const char *none, *one;
    Span d = { dat, dat_n }, b = { bin, bin_n }, texs = entry(d, 0), models = entry(d, 1), lists = bin ? entry(b, 0) : (Span){ 0, 0 };
    PhMapPic p = { PH_MAP_PAUSE_W, PH_MAP_PAUSE_H, 0, 0, 0, NULL };
    const int FINE = FINE_OF(&p);
    const size_t dots = (size_t)p.w * FINE * p.h * FINE;
    Tex *tex = (Tex *)calloc(TEX_MAX, sizeof *tex);
    PhMap *m = (PhMap *)calloc(1, sizeof *m);
    PhCity *c = (PhCity *)calloc(1, sizeof *c);
    Tris a[PH_CITY_PLACES];
    uint8_t *who = (uint8_t *)calloc(dots, 1);
    float *zb = (float *)calloc(dots, sizeof *zb), *px = (float *)calloc(dots * 4, sizeof *px);
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, name[PH_CITY_PLACES][3];
    int i, k, n, ok = 0;
    memset(a, 0, sizeof a);
    memset(name, 0, sizeof name);
    if (!why) why = &none;
    *why = "no memory";
    if (!tex || !m || !c || !who || !zb || !px) goto out;
    c->px = (uint8_t *)malloc((size_t)p.w * p.h * 4);
    c->who = (uint8_t *)malloc((size_t)p.w * p.h);
    if (!c->px || !c->who) goto out;
    city_camera(m, cam);
    for (i = 0; i < PH_CITY_PLACES; i++) {                                /* all of it first, for its size */
        const Span box = entry(models, (uint32_t)(PH_CITY_MODEL + i));
        if (!city_place(i) || !box.p || !has(box, 0x10, NODE)) continue;
        if (!model_read(box, (Span){ 0, 0 }, NULL, 0, m, &a[i], 1, &one)) { a[i].n = 0; continue; }
        for (k = 0; k < 3; k++) name[i][k] = f32(box.p + 0x10 + 0x20 + 4 * k);
        for (k = 0; k < a[i].n; k++) bounds(&a[i].t[k], &x0, &y0, &x1, &y1);
        c->have |= 1u << i;
        c->tris += a[i].n;
    }
    *why = "the places aren't in the file";
    if (!c->have || !(x1 - x0 > 1e-4f) || !(y1 - y0 > 1e-4f)) goto out;
    {
        const float zx = (float)(p.w - 40) / (x1 - x0), zy = (float)(p.h - 48) / (y1 - y0);
        p.zoom = zx < zy ? zx : zy;
        p.ox = (float)p.w / 2 - p.zoom * (x0 + x1) / 2;
        p.oy = (float)p.h / 2 - p.zoom * (y0 + y1) / 2;
    }
    for (i = 0; i < PH_CITY_PLACES; i++) {
        const Span list = entry(lists, (uint32_t)(PH_CITY_MODEL + i));
        float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f, v[3], x, y;
        if (!(c->have >> i & 1)) continue;
        n = texs_read(texs, list, tex, NULL);
        if (n) {                                                         /* again, with its own textures */
            a[i].n = 0;
            if (!model_read(entry(models, (uint32_t)(PH_CITY_MODEL + i)), list, tex, n, m, &a[i], 1, &one)) a[i].n = 0;
        }
        for (k = 0; k < a[i].n; k++) {
            bounds(&a[i].t[k], &bx0, &by0, &bx1, &by1);
            tri(&p, zb, px, &a[i].t[k], a[i].t[k].tex >= 0 ? &tex[a[i].t[k].tex] : NULL, who, (uint8_t)(i + 1), 1);
        }
        texs_drop(tex);
        view_of(m, name[i], v);
        x = v[2] > .5f ? v[0] / v[2] : 1e9f;
        y = v[2] > .5f ? -v[1] / v[2] : 1e9f;
        if (!(x >= bx0 && x <= bx1 && y >= by0 && y <= by1)) { x = (bx0 + bx1) / 2; y = (by0 + by1) / 2; }  /* not on itself: the middle of it */
        c->at[i][0] = (p.ox + p.zoom * x) / (float)p.w;
        c->at[i][1] = (p.oy + p.zoom * y) / (float)p.h;
    }
    dots_down(&p, px, who, c->px, c->who);
    for (i = 0; i < PH_CITY_FACES; i++)
        c->face[i] = portrait(entry(models, (uint32_t)(PH_CITY_SKATER + i)), entry(lists, (uint32_t)(PH_CITY_SKATER + i)), texs, tex);
    *why = "";
    ok = 1;
out:
    for (i = 0; i < PH_CITY_PLACES; i++) free(a[i].t);
    free(who); free(zb); free(px); free(m);
    texs_drop(tex);
    free(tex);
    if (!ok) { ph_city_free(c); c = NULL; }
    return c;
}

void ph_city_free(PhCity *c)
{
    int i;
    if (!c) return;
    for (i = 0; i < PH_CITY_FACES; i++) free(c->face[i]);
    free(c->px);
    free(c->who);
    free(c);
}

void ph_map_ground(int x, int y, uint8_t rgb[3])
{
    static const uint8_t ground[2][3] = { { 70, 146, 146 }, { 56, 126, 128 } };
    memcpy(rgb, ground[x % 18 == 0 || y % 18 == 0], 3);
}

void ph_city_paint(const PhCity *c, uint32_t open, int here, uint8_t *rgba)
{
    int x, y, k;
    for (y = 0; y < PH_MAP_PAUSE_H; y++) for (x = 0; x < PH_MAP_PAUSE_W; x++) {
        const size_t at = (size_t)y * PH_MAP_PAUSE_W + x;
        const uint8_t *q = c->px + 4 * at;
        const int n = c->who[at] - 1, a = q[3];
        int o[3] = { q[0], q[1], q[2] };
        uint8_t g[3];
        ph_map_ground(x, y, g);
        if (n >= 0 && (n == here || !(open >> n & 1))) {                  /* in one colour, by how light it is */
            const int l = (q[0] * 3 + q[1] * 5 + q[2] * 2) / 10;
            static const int you[3] = { 255, 206, 40 }, none[3] = { 54, 104, 112 };
            for (k = 0; k < 3; k++) o[k] = n == here ? you[k] * (a * 2 + l * 3) / (255 * 4) : none[k] * (a * 3 + l) / (255 * 4);
        }
        for (k = 0; k < 3; k++) {
            const int v = o[k] + g[k] * (255 - a) / 255;
            rgba[4 * at + k] = (uint8_t)(v > 255 ? 255 : v);
        }
        rgba[4 * at + 3] = 255;
    }
}

const char *ph_map_name(int n)
{
    static const char *const name[PH_MAP_PLACES] = {
        "Shibuya Terminal", "Chuo Street", "Dogenzaka Hill", "Hikage Street", "Rokkaku-dai|Heights", "Sewage|Facility", "Kibogaoka Hill",
        "Bottom Point", "Residential|Zone", "99th Street", "Sky Dinosaurian|Square", "Expo Stadium", "Highway Zero", "Skyscraper|District",
        [22] = "Garage" };
    return n >= 0 && n < PH_MAP_PLACES ? name[n] : NULL;
}

int ph_map_at(const PhMap *m, int pic, const float world[3], float *x, float *y)
{
    float at[3];
    int k;
    for (k = 0; k < 3; k++) at[k] = world[k] * .01f + m->off[k];
    return ph_map_on(m, pic, at, x, y);
}

int ph_map_on(const PhMap *m, int pic, const float at[3], float *x, float *y)
{
    const PhMapPic *p = &m->pic[pic];
    float v[3];
    view_of(m, at, v);
    if (!(v[2] > .5f)) return 0;
    *x = p->ox + p->zoom * v[0] / v[2];
    *y = p->oy - p->zoom * v[1] / v[2];
    return 1;
}
