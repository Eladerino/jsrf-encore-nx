/* Run with: python tests/hud_marker/run.py
 *
 * The Deck graffiti counter's marker, without the game: a made-up model
 * (a plain ring with two loose triangles inside it, built here from
 * numbers) goes through the kit's reader and is drawn; broken models
 * (no triangles, too many, a non-finite vertex, an outline that is not
 * round) leave the fallback, and the tile still draws its plain ring.
 * The guest walk reads the same made-up model out of a fake guest
 * memory, in the game's own mesh layout, and a bad address falls back
 * too. The tile's bar is yellow, and the count turns yellow, not cyan,
 * when every tag is done.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dk_hudkit.h"

#define RGBA(r, g, b, a) ((uint32_t)(r) | (uint32_t)(g) << 8 | (uint32_t)(b) << 16 | (uint32_t)(a) << 24)
#define C_YEL_T  RGBA(255, 230, 70, 255)
#define C_CYAN_T RGBA(124, 238, 255, 255)
#define C_CYAN_B RGBA(16, 172, 226, 255)

static int s_failures;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); s_failures++; } } while (0)

static HkVert s_verts[HK_MAX_VERTS];

static int draw_tags(int done, int total)
{
    HkBuf b = { s_verts, 0, HK_MAX_VERTS, 0 };
    HkState s;
    memset(&s, 0, sizeof s);
    s.show_tags = 1;
    s.tags_done = done;
    s.tags_total = total;
    s.tags_left = total - done;
    s.tags_pulse = -1;
    s.group = ',';
    return hk_draw_deck(&b, &s, 640.0f, 480.0f);
}

static int has_col(uint32_t col, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (s_verts[i].col == col)
            return 1;
    return 0;
}

/* A made-up marker: a 16-sided ring in the XZ plane (thin in Y) with
 * two loose triangles inside it. Fills verts (3 floats a vertex) and
 * idx; returns the vertex count. scale_x stretches the outline. */
static int build_ring(float *verts, uint16_t *idx, float scale_x)
{
    enum { SEG = 16 };
    int v = 0, t = 0, i;
    for (i = 0; i < SEG; i++) {
        float a = 6.2831853f * i / SEG;
        verts[v * 3 + 0] = cosf(a) * 10.0f * scale_x; verts[v * 3 + 1] = 0; verts[v * 3 + 2] = sinf(a) * 10.0f; v++;
        verts[v * 3 + 0] = cosf(a) * 8.0f * scale_x;  verts[v * 3 + 1] = 0; verts[v * 3 + 2] = sinf(a) * 8.0f;  v++;
    }
    for (i = 0; i < SEG; i++) {
        int o0 = i * 2, n0 = ((i + 1) % SEG) * 2;
        idx[t++] = o0;     idx[t++] = n0;     idx[t++] = n0 + 1;
        idx[t++] = o0;     idx[t++] = n0 + 1; idx[t++] = o0 + 1;
    }
    /* two loose triangles inside, the stand-in for the letter */
    verts[v * 3 + 0] = -2; verts[v * 3 + 1] = 0; verts[v * 3 + 2] = -3; idx[t++] = v++;
    verts[v * 3 + 0] = 4;  verts[v * 3 + 1] = 0; verts[v * 3 + 2] = 0;  idx[t++] = v++;
    verts[v * 3 + 0] = -2; verts[v * 3 + 1] = 0; verts[v * 3 + 2] = 3;  idx[t++] = v++;
    verts[v * 3 + 0] = -2; verts[v * 3 + 1] = 0; verts[v * 3 + 2] = -3; idx[t++] = v++;
    verts[v * 3 + 0] = 1;  verts[v * 3 + 1] = 0; verts[v * 3 + 2] = 0;  idx[t++] = v++;
    verts[v * 3 + 0] = -2; verts[v * 3 + 1] = 0; verts[v * 3 + 2] = 1;  idx[t++] = v++;
    return v;
}

static void case_load(void)
{
    static float verts[512 * 3];
    static uint16_t idx[1024];
    int vc = build_ring(verts, idx, 1.0f);
    HkMarkerMesh m = { verts, 3, (uint32_t)vc, idx, 16 * 6 + 6, 0 };
    int nf, nm;
    hk_marker_reset();
    nf = draw_tags(5, 16);                    /* the fallback ring */
    CHECK(nf > 0);
    CHECK(hk_marker_load(&m, 1) == 1);
    CHECK(hk_marker_ok() == 1);
    nm = draw_tags(5, 16);                    /* the marker itself */
    CHECK(nm > 0 && nm != nf);                /* its own triangles, not the ring's */
    /* the same ring as one triangle strip, vertices in draw order */
    {
        static float sv[40 * 3];
        int v = 0, i;
        HkMarkerMesh sm;
        for (i = 0; i <= 16; i++) {
            float a = 6.2831853f * (i % 16) / 16;
            sv[v * 3] = cosf(a) * 10; sv[v * 3 + 1] = 0; sv[v * 3 + 2] = sinf(a) * 10; v++;
            sv[v * 3] = cosf(a) * 8;  sv[v * 3 + 1] = 0; sv[v * 3 + 2] = sinf(a) * 8;  v++;
        }
        sm = (HkMarkerMesh){ sv, 3, (uint32_t)v, NULL, (uint32_t)v, 1 };
        hk_marker_reset();
        CHECK(hk_marker_load(&sm, 1) == 1);
        CHECK(hk_marker_ok() == 1);
    }
    printf("marker_load: a made-up model loads and draws over the fallback\n");
}

static void case_broken(void)
{
    static float verts[4096 * 3];
    static uint16_t idx[8192];
    HkMarkerMesh m;
    int vc, n;

    hk_marker_reset();
    CHECK(hk_marker_load(NULL, 0) == 0);      /* nothing read */
    CHECK(hk_marker_ok() == 0);

    vc = build_ring(verts, idx, 1.0f);
    m = (HkMarkerMesh){ verts, 3, 0, idx, 0, 0 };
    CHECK(hk_marker_load(&m, 1) == 0);        /* no triangles */

    /* too many: a 220-sided ring is 440 triangles */
    {
        enum { SEG = 220 };
        int v = 0, t = 0, i;
        static float bv[SEG * 2 * 3];
        static uint16_t bi[SEG * 6];
        for (i = 0; i < SEG; i++) {
            float a = 6.2831853f * i / SEG;
            bv[v * 3] = cosf(a) * 10; bv[v * 3 + 1] = 0; bv[v * 3 + 2] = sinf(a) * 10; v++;
            bv[v * 3] = cosf(a) * 8;  bv[v * 3 + 1] = 0; bv[v * 3 + 2] = sinf(a) * 8;  v++;
        }
        for (i = 0; i < SEG; i++) {
            int o0 = i * 2, n0 = ((i + 1) % SEG) * 2;
            bi[t++] = o0; bi[t++] = n0; bi[t++] = n0 + 1;
            bi[t++] = o0; bi[t++] = n0 + 1; bi[t++] = o0 + 1;
        }
        m = (HkMarkerMesh){ bv, 3, (uint32_t)v, bi, (uint32_t)t, 0 };
        CHECK(hk_marker_load(&m, 1) == 0);
    }

    vc = build_ring(verts, idx, 1.0f);
    verts[0] = NAN;
    m = (HkMarkerMesh){ verts, 3, (uint32_t)vc, idx, 16 * 6 + 6, 0 };
    CHECK(hk_marker_load(&m, 1) == 0);        /* not finite */

    vc = build_ring(verts, idx, 2.0f);
    m = (HkMarkerMesh){ verts, 3, (uint32_t)vc, idx, 16 * 6 + 6, 0 };
    CHECK(hk_marker_load(&m, 1) == 0);        /* not round */

    CHECK(hk_marker_ok() == 0);
    n = draw_tags(5, 16);                     /* never an empty tile */
    CHECK(n > 0);
    printf("marker_broken: no, too many, non-finite and not-round models all fall back\n");
}

static uint8_t s_mem[0x10000];

static int fake_read(void *ctx, uint32_t addr, void *dst, uint32_t n)
{
    (void)ctx;
    if (addr + n > sizeof s_mem)
        return 1;
    memcpy(dst, s_mem + addr, n);
    return 0;
}

static void put32(uint32_t addr, uint32_t v) { memcpy(s_mem + addr, &v, 4); }
static void putf(uint32_t addr, float f) { memcpy(s_mem + addr, &f, 4); }

static void case_guest(void)
{
    static float verts[512 * 3];
    static uint16_t idx[1024];
    int vc = build_ring(verts, idx, 1.0f), j;
    /* the model at 0x1000: two 0x80-byte records, then a zero word.
     * Record 0's mesh holds every vertex; its indices are the ring's.
     * Record 1's mesh holds the same vertices with no indices drawn
     * as a list of none: it is there to prove the walk goes on. */
    memset(s_mem, 0, sizeof s_mem);
    put32(0x1000, 0x2000);
    put32(0x1080, 0x3000);
    put32(0x2000, 0x4000);                    /* vertices */
    put32(0x2004, (uint32_t)vc);              /* vertexCount */
    put32(0x2010, 0x5000);                    /* indices */
    put32(0x2014, 16 * 6 + 6);                /* indexCount */
    put32(0x2018, 0);                         /* type: a list */
    put32(0x3000, 0x4000);
    put32(0x3004, 3);
    put32(0x3010, 0);
    put32(0x3014, 0);
    put32(0x3018, 0);
    for (j = 0; j < vc; j++) {                 /* 0x18-byte vertices: position, normal */
        putf(0x4000 + j * 0x18 + 0, verts[j * 3 + 0]);
        putf(0x4000 + j * 0x18 + 4, verts[j * 3 + 1]);
        putf(0x4000 + j * 0x18 + 8, verts[j * 3 + 2]);
    }
    memcpy(s_mem + 0x5000, idx, (16 * 6 + 6) * 2);
    hk_marker_reset();
    CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000) == 1);
    CHECK(hk_marker_ok() == 1);
    hk_marker_reset();
    put32(0x1000, 0xF0000);                   /* a mesh outside the memory */
    CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000) == 0);
    CHECK(hk_marker_ok() == 0);
    CHECK(hk_marker_load_guest(fake_read, NULL, 0) == 0);
    printf("marker_guest: the guest walk loads a made-up model and falls back on a bad one\n");
}

static void case_colours(void)
{
    int n;
    hk_marker_reset();
    n = draw_tags(5, 16);
    CHECK(n > 0);
    CHECK(!has_col(C_CYAN_T, n));             /* the bar is no longer cyan */
    CHECK(!has_col(C_CYAN_B, n));
    n = draw_tags(16, 16);
    CHECK(has_col(C_YEL_T, n));               /* all done: the count is yellow */
    CHECK(!has_col(C_CYAN_T, n));
    printf("marker_colours: the bar fills yellow and the finished count is yellow\n");
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    if (!strcmp(name, "marker_load")) case_load();
    else if (!strcmp(name, "marker_broken")) case_broken();
    else if (!strcmp(name, "marker_guest")) case_guest();
    else if (!strcmp(name, "marker_colours")) case_colours();
    else { fprintf(stderr, "unknown case %s\n", name); return 2; }
    if (s_failures) {
        printf("%s: %d failures\n", name, s_failures);
        return 1;
    }
    return 0;
}
