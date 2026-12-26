/* The parts of src/nv2a_gl/nv2a_gl.c, over a table of a few textures. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "grfi_live.h"
#include "nv2a_rewritten.h"

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("%s:%d: %s\n", __func__, __LINE__, #x); } } while (0)

#define TEX_CACHE 16
static struct { uint32_t offset, format, w, h, pitch, hash, tex, va; int used; size_t held; } g_tcache[TEX_CACHE];
static struct { unsigned n_tex_rewritten, tex_held; unsigned long long tex_held_bytes; } g_prof;
static int g_freed;
static void t_free(uint32_t t) { (void)t; g_freed++; }
static struct { void (*tex_free)(uint32_t); } s_dev = { t_free }, *G = &s_dev;
static void texbind_forget(uint32_t t) { (void)t; }
static int fmt_is_dxt(uint32_t c) { return c == 0x0C || c == 0x0E || c == 0x0F; }
static int fmt_is_swz(uint32_t c) { return c < 0x0C; }
static uint32_t d3d8_format_dxt_block_bytes(uint32_t c) { return c == 0x0C ? 8 : 16; }
static uint32_t swz_to_linear(uint32_t c) { return c; }
static uint32_t linear_bpp(uint32_t c) { (void)c; return 4; }
#include "parts.inc"

static void tex(int k, uint32_t va, uint32_t format, uint32_t w, uint32_t h, uint32_t pitch)
{ g_tcache[k].used = 1; g_tcache[k].tex = 100 + k; g_tcache[k].va = va; g_tcache[k].format = format; g_tcache[k].w = w; g_tcache[k].h = h; g_tcache[k].pitch = pitch; }

static void t_sample(void)
{
    /* a design's edges are clear in nearly all of them: DXT3's alpha comes first in a block, and it is 0 there */
    static uint8_t sheet[GRFI_SHEET_BYTES], a[0x40000], b[0x40000];
    grfi_place p;
    uint32_t was, i;
    int size, unseen = 0;
    for (i = 0; i < GRFI_SHEET_BYTES; i++) sheet[i] = i % 4096 < 64 ? 0 : (uint8_t)(i * 7);
    for (size = 0; size < 5; size++) {
        const uint32_t n = (uint32_t)ph_tag_bytes(size);
        CHECK(grfi_place_of(size, &p) && p.w * p.h == n);
        for (i = 0; i < n; i++) { const int edge = i % p.w < 64 || i % p.w >= p.w - 64; a[i] = edge ? 0 : (uint8_t)(i * 3 + 1); b[i] = edge ? 0 : (uint8_t)(i * 5 + 2); }
        grfi_place_put(&p, sheet + p.y * GRFI_SHEET_PITCH, a);
        was = tex_sample(0x0E, sheet, GRFI_SHEET_BYTES, 0);
        grfi_place_put(&p, sheet + p.y * GRFI_SHEET_PITCH, b);
        unseen += was == tex_sample(0x0E, sheet, GRFI_SHEET_BYTES, 0);
    }
    CHECK(unseen == 5);
    CHECK(!grfi_place_of(5, &p) && !grfi_place_of(-1, &p));
}

static void t_drop(void)
{
    uint32_t va, n;
    int i;
    tex(0, 0x80100000u, 0x0E, 1024, 1024, 0);           /* the sheet */
    tex(1, 0x80200000u, 0x0E, 1024, 1024, 0);           /* the next one begins where it ends */
    tex(2, 0x800F0000u, 0x0E, 256, 256, 0);             /* and this one ends where it begins */
    tex(3, 0x80100000u, 0x0E, 1024, 1024, 0);           /* the sheet, sampled another way */
    tex(4, 0x800FF000u, 0x12, 16, 64, 4096);            /* a linear one, whose rows reach into it */
    tex(5, 0, 0x0E, 1024, 1024, 0); g_tcache[5].tex = 0; g_tcache[5].va = 0x80100000u;     /* a place let go before */
    tcache_rewritten(); CHECK(!g_freed);
    nv2a_rewritten_post(0x80100000u, 0x40000); tcache_rewritten();
    CHECK(g_freed == 3 && !g_tcache[0].tex && g_tcache[1].tex && g_tcache[2].tex && !g_tcache[3].tex && !g_tcache[4].tex && g_prof.n_tex_rewritten == 3);
    CHECK(g_tcache[0].used && g_tcache[0].offset == 0xFFFFFFFFu);       /* its place in the chains is kept */
    tcache_rewritten(); CHECK(g_freed == 3);
    /* more than there is room for: everything */
    for (i = 0; i < 9; i++) nv2a_rewritten_post(0x1000u, 4);
    tcache_rewritten(); CHECK(g_freed == 5 && !nv2a_rewritten_take(&va, &n));
    nv2a_rewritten_post(0x1000u, 0); CHECK(!nv2a_rewritten_take(&va, &n));
}

static int g_done;
static void *posts(void *a)
{
    uint32_t i;
    (void)a;
    for (i = 1; i <= 200000; i++) nv2a_rewritten_post(i, 4);
    __atomic_store_n(&g_done, 1, __ATOMIC_RELEASE);
    return NULL;
}
static void t_threads(void)
{
    pthread_t t;
    uint32_t va, n, last = 0, got = 0, all = 0;
    int done = 0;
    pthread_create(&t, NULL, posts, NULL);
    for (;;) {
        done = __atomic_load_n(&g_done, __ATOMIC_ACQUIRE);
        while (nv2a_rewritten_take(&va, &n)) {
            if (n == 0xFFFFFFFFu) { all++; continue; }
            CHECK(n == 4 && va > last);
            last = va; got++;
        }
        if (done) break;
    }
    pthread_join(t, NULL);
    CHECK(got == 200000 || all);        /* what had no room is owed as "everything" */
}

int main(void)
{
    t_sample(); t_drop(); t_threads();
    printf("tex_rewritten: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
