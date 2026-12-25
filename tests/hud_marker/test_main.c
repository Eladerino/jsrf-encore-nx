/* Run with: python tests/hud_marker/run.py
 *
 * The Deck graffiti counter's marker, without the game: a made-up model
 * (a plain ring with two loose triangles inside it, built here from
 * numbers) goes through the kit's reader and is drawn; broken models
 * (no triangles, too many, a non-finite vertex, an outline that is not
 * round) leave the fallback, and the tile still draws its plain ring.
 * The guest walk reads the same made-up model out of a fake guest
 * memory, in the game's own node-tree layout (a node: mesh, its own
 * matrix, first child, next sibling; a mesh: vertices, count, stride
 * in bytes, indices, count, kind), and a bad address falls back too.
 * A child node's own matrix carries its centre piece inside the ring,
 * in a stride that is not 0x18; a read refused partway through leaves
 * the fallback and does not poison the next load. The tile's bar is
 * yellow, and the count turns yellow, not cyan, when every tag is done.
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

    /* too many: an 1100-sided ring is 2200 triangles */
    {
        enum { SEG = 1100 };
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

static uint8_t s_mem[0x40000];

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

/* A node of the game's model tree: the mesh at +0x00, its point (three
 * floats; the origin when pos is NULL) at +0x20 with the rest of that
 * block zero, as the real models have it (0.2.34's log), the first child
 * at +0x60 and the next sibling at +0x64. */
static void put_node(uint32_t addr, uint32_t mesh, const float *pos,
                     uint32_t child, uint32_t sibling)
{
    int i;
    put32(addr + 0x00, mesh);
    for (i = 0; i < 16; i++)
        putf(addr + 0x20 + (uint32_t)i * 4, pos && i < 3 ? pos[i] : 0.0f);
    put32(addr + 0x60, child);
    put32(addr + 0x64, sibling);
}

/* A mesh: vertices at +0x00, their count at +0x04, the vertex stride
 * in bytes at +0x0C, the indices at +0x10 and their count at +0x14,
 * the primitive kind at +0x18 (0 a list, 1 a strip). */
static void put_mesh(uint32_t addr, uint32_t verts, uint32_t vcount, uint32_t stride,
                     uint32_t idx, uint32_t icount, uint32_t type)
{
    put32(addr + 0x00, verts);
    put32(addr + 0x04, vcount);
    put32(addr + 0x0C, stride);
    put32(addr + 0x10, idx);
    put32(addr + 0x14, icount);
    put32(addr + 0x18, type);
}

/* The made-up model as a node tree at 0x1000: a first node whose mesh
 * holds the ring, and a sibling node whose mesh holds the same
 * vertices with no indices, drawn as a list of one triangle -- it is
 * there to prove the walk follows the sibling link. */
static void build_guest_model(void)
{
    static float verts[512 * 3];
    static uint16_t idx[1024];
    int vc = build_ring(verts, idx, 1.0f), j;
    memset(s_mem, 0, sizeof s_mem);
    put_node(0x1000, 0x2000, NULL, 0, 0x1080);
    put_node(0x1080, 0x3000, NULL, 0, 0);
    put_mesh(0x2000, 0x4000, (uint32_t)vc, 0x18, 0x5000, 16 * 6 + 6, 0);
    put_mesh(0x3000, 0x4000, 3, 0x18, 0, 0, 0);
    for (j = 0; j < vc; j++) {                 /* 0x18-byte vertices: position, normal */
        putf(0x4000 + j * 0x18 + 0, verts[j * 3 + 0]);
        putf(0x4000 + j * 0x18 + 4, verts[j * 3 + 1]);
        putf(0x4000 + j * 0x18 + 8, verts[j * 3 + 2]);
    }
    memcpy(s_mem + 0x5000, idx, (16 * 6 + 6) * 2);
}

static void case_guest(void)
{
    HkMarkerStats st;
    build_guest_model();
    hk_marker_reset();
    CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000, 6, &st) == 1);
    CHECK(st.nodes == 2);
    CHECK(st.meshes == 2);
    CHECK(st.tris == (16 * 6 + 6) / 3 + 1);
    CHECK(hk_marker_ok() == 1);
    hk_marker_reset();
    put32(0x1000, 0xF0000);                   /* a mesh outside the memory */
    CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000, 6, &st) == 0);
    CHECK(st.fail != NULL);
    CHECK(hk_marker_ok() == 0);
    CHECK(hk_marker_load_guest(fake_read, NULL, 0, 6, &st) == 0);
    printf("marker_guest: the guest walk loads a made-up model and falls back on a bad one\n");
}

static void case_tree(void)
{
    static float verts[512 * 3];
    static uint16_t idx[1024];
    int vc = build_ring(verts, idx, 1.0f), j, nf, nm;
    HkMarkerStats st;
    /* The ring is stored 50 units off to the left and its node's point
     * moves it back; the centre piece, a flat diamond of two triangles
     * in a 0x20-byte stride, is stored around (100, 0, 0) on a child
     * node whose own point is (-100, 0, 0). At rest each mesh takes its
     * OWN node's point only: if the parent's point carried down to the
     * child (or the block were read as a matrix) the diamond would land
     * outside the ring and the outline would not be round. */
    static const float cv[4][3] = {
        { 103, 0, 0 }, { 100, 0, 3 }, { 97, 0, 0 }, { 100, 0, -3 }
    };
    static const uint16_t ci[6] = { 0, 1, 2, 0, 2, 3 };
    static const float ring_at[3] = { 50.0f, 0.0f, 0.0f };
    static const float piece_at[3] = { -100.0f, 0.0f, 0.0f };
    memset(s_mem, 0, sizeof s_mem);
    put_node(0x1000, 0x2000, ring_at, 0x1100, 0);
    put_node(0x1100, 0x2800, piece_at, 0, 0);
    put_mesh(0x2000, 0x4000, (uint32_t)vc, 0x18, 0x5000, 16 * 6 + 6, 0);
    put_mesh(0x2800, 0x6000, 4, 0x20, 0x6800, 6, 0);
    for (j = 0; j < vc; j++) {
        putf(0x4000 + j * 0x18 + 0, verts[j * 3 + 0] - 50.0f);
        putf(0x4000 + j * 0x18 + 4, verts[j * 3 + 1]);
        putf(0x4000 + j * 0x18 + 8, verts[j * 3 + 2]);
    }
    memcpy(s_mem + 0x5000, idx, (16 * 6 + 6) * 2);
    for (j = 0; j < 4; j++) {
        putf(0x6000 + j * 0x20 + 0, cv[j][0]);
        putf(0x6000 + j * 0x20 + 4, cv[j][1]);
        putf(0x6000 + j * 0x20 + 8, cv[j][2]);
    }
    memcpy(s_mem + 0x6800, ci, sizeof ci);
    hk_marker_reset();
    nf = draw_tags(5, 16);                    /* the fallback ring */
    CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000, 6, &st) == 1);
    CHECK(st.nodes == 2);
    CHECK(st.meshes == 2);
    CHECK(st.tris == (16 * 6 + 6) / 3 + 2);   /* the ring and the diamond */
    /* the diamond landed inside the ring: the outline is the ring's own */
    CHECK(st.ext[0] > 19.9f && st.ext[0] < 20.1f);
    CHECK(st.ext[2] > 19.9f && st.ext[2] < 20.1f);
    CHECK(hk_marker_ok() == 1);
    nm = draw_tags(5, 16);
    CHECK(nm > 0 && nm != nf);
    /* the parent's point carried down would put the diamond at x 50 */
    {
        static const float wrong_at[3] = { -50.0f, 0.0f, 0.0f };   /* -100 + 50 */
        HkMarkerStats st2;
        put_node(0x1100, 0x2800, wrong_at, 0, 0);
        hk_marker_reset();
        CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000, 6, &st2) == 0);
        CHECK(st2.fail != NULL);
    }
    printf("marker_tree: each mesh sits at its own node's point, so the centre piece lands inside the ring\n");
}

/* The 0.2.34 phone log's shape: every node's +0x20 block holds a point
 * and zeros. Read as a 4x4 matrix that block sends every vertex to one
 * place (extents 0, 0, 0); read as a point it keeps the model whole. */
static void case_point_not_matrix(void)
{
    HkMarkerStats st;
    build_guest_model();                       /* points at the origin, rest zero */
    hk_marker_reset();
    CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000, 6, &st) == 1);
    CHECK(st.ext[0] > 19.9f && st.ext[2] > 19.9f);
    CHECK(st.hash != 0);
    /* a non-finite point is refused, not used */
    putf(0x1020, NAN);
    hk_marker_reset();
    CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000, 6, &st) == 0);
    /* a model of ten triangles, as the real items are, falls back and
     * the reason says it may be a card carrying a picture */
    {
        static float cardv[12 * 3];
        static uint16_t cardi[30];
        int k;
        memset(s_mem, 0, sizeof s_mem);
        for (k = 0; k < 12; k++) {
            float a = 6.2831853f * k / 12;
            cardv[k * 3] = cosf(a) * 10; cardv[k * 3 + 1] = 0; cardv[k * 3 + 2] = sinf(a) * 10;
        }
        for (k = 0; k < 10; k++) { cardi[k * 3] = 0; cardi[k * 3 + 1] = (uint16_t)(k + 1); cardi[k * 3 + 2] = (uint16_t)(k + 2); }
        put_node(0x1000, 0x2000, NULL, 0, 0);
        put_mesh(0x2000, 0x4000, 12, 0x18, 0x5000, 30, 0);
        for (k = 0; k < 12; k++) {
            putf(0x4000 + k * 0x18 + 0, cardv[k * 3]);
            putf(0x4000 + k * 0x18 + 4, cardv[k * 3 + 1]);
            putf(0x4000 + k * 0x18 + 8, cardv[k * 3 + 2]);
        }
        memcpy(s_mem + 0x5000, cardi, sizeof cardi);
        hk_marker_reset();
        CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000, 6, &st) == 0);
        CHECK(st.tris == 10);
        CHECK(st.ext[0] > 19.0f);             /* real extents, not 0 */
        CHECK(st.fail && strstr(st.fail, "picture"));
    }
    printf("marker_point: the node block is a point, not a matrix; a ten-triangle card falls back with real extents\n");
}

/* One box of 12 triangles, sx by sy by sz, centred on cx: put at verts
 * (8 vertices) and idx (36 indices), first vertex number base. */
static void put_box(float *v, uint16_t *ix, uint16_t base, float sx, float sy, float sz, float cx)
{
    static const uint8_t f[12][3] = {
        {0,1,2},{0,2,3},{4,6,5},{4,7,6},{0,4,5},{0,5,1},
        {1,5,6},{1,6,2},{2,6,7},{2,7,3},{3,7,4},{3,4,0} };
    int k;
    for (k = 0; k < 8; k++) {
        v[k * 3 + 0] = cx + ((k & 1) ^ ((k >> 1) & 1) ? 0.5f : -0.5f) * sx;
        v[k * 3 + 1] = (k & 4 ? 0.5f : -0.5f) * sy;
        v[k * 3 + 2] = (k & 2 ? 0.5f : -0.5f) * sz;
    }
    for (k = 0; k < 36; k++) ix[k] = (uint16_t)(base + f[k / 3][k % 3]);
}

/* The real items 6 to 10, as 0.2.35's [MARKER] lines describe them: two
 * meshes of 8 vertices, 24 triangles in all, 1.10 by 1.00 by 1.10. They
 * pass the count and look round, and 0.2.35 took them for the ring and
 * drew a square. A box falls back, with a reason that says so; a flat
 * ring with a little depth still loads. */
static void case_box(void)
{
    static float bv[16 * 3];
    static uint16_t bi[72];
    HkMarkerMesh m[2];
    HkMarkerStats st;
    put_box(bv, bi, 0, 1.10f, 1.00f, 1.10f, 0.0f);
    put_box(bv + 24, bi + 36, 0, 0.90f, 0.80f, 0.90f, 0.0f);
    m[0] = (HkMarkerMesh){ bv, 3, 8, bi, 36, 0 };
    m[1] = (HkMarkerMesh){ bv + 24, 3, 8, bi + 36, 36, 0 };
    hk_marker_reset();
    CHECK(hk_marker_load(m, 2) == 0);
    CHECK(hk_marker_ok() == 0);
    CHECK(draw_tags(5, 16) > 0);                   /* the tile's own ring */
    /* the same pair through the guest walk, for the reason and extents */
    memset(s_mem, 0, sizeof s_mem);
    put_node(0x1000, 0x2000, NULL, 0, 0x1100);
    put_node(0x1100, 0x2100, NULL, 0, 0);
    put_mesh(0x2000, 0x4000, 8, 12, 0x5000, 36, 0);
    put_mesh(0x2100, 0x4100, 8, 12, 0x5100, 36, 0);
    memcpy(s_mem + 0x4000, bv, 8 * 12);
    memcpy(s_mem + 0x4100, bv + 24, 8 * 12);
    memcpy(s_mem + 0x5000, bi, 72);
    memcpy(s_mem + 0x5100, bi + 36, 72);
    hk_marker_reset();
    CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000, 6, &st) == 0);
    CHECK(st.tris == 24);
    CHECK(st.ext[0] > 1.09f && st.ext[1] > 0.99f && st.ext[2] > 1.09f);
    CHECK(st.fail && strstr(st.fail, "not flat"));
    /* a ring with a little depth (a tenth of its width) is still a ring */
    {
        static float rv[512 * 3];
        static uint16_t ri[1024];
        int vc = build_ring(rv, ri, 1.0f), k;
        HkMarkerMesh rm;
        for (k = 0; k < vc; k += 2) rv[k * 3 + 1] = 2.0f;   /* outer edge up 2 of 20 */
        rm = (HkMarkerMesh){ rv, 3, (uint32_t)vc, ri, 16 * 6 + 6, 0 };
        hk_marker_reset();
        CHECK(hk_marker_load(&rm, 1) == 1);
    }
    printf("marker_box: two boxes like the real items fall back to the tile's ring; a ring with some depth still loads\n");
}

/* ---- The marker as a picture: made-up textures ------------------------- */

/* A made-up mask on a side x side picture: a ring (outer radius 0.42
 * side, inner 0.32 side) round a bar, on an empty border. Nothing of the
 * game's picture: numbers only. Returns 1 for on, 0 for off, and -1 near
 * an edge (within 1.5 texels), where the cut grid may go either way,
 * when sure_only is set. */
static int pic_mask_at(int x, int y, int side, int sure_only)
{
    float c = side * 0.5f, px = x + 0.5f - c, py = y + 0.5f - c;
    float d = sqrtf(px * px + py * py), ro = 0.42f * side, ri = 0.32f * side, e = 1.5f;
    float bx = 0.06f * side, by = 0.22f * side;
    int ring = d <= ro && d >= ri;
    int bar = fabsf(px) <= bx && fabsf(py) <= by;
    if (sure_only == 0)
        return ring || bar;
    if (fabsf(d - ro) < e || fabsf(d - ri) < e)
        return -1;
    if ((fabsf(fabsf(px) - bx) < e && fabsf(py) <= by + e) || (fabsf(fabsf(py) - by) < e && fabsf(px) <= bx + e))
        return -1;
    return ring || bar;
}

static int pic_mask(int x, int y, int side) { return pic_mask_at(x, y, side, 1); }
static int pic_on(int x, int y, int side) { return pic_mask_at(x, y, side, 0); }

static uint32_t test_swz(uint32_t x, uint32_t y, uint32_t side)
{
    uint32_t off = 0, bit = 0, m;
    for (m = 1; m < side; m <<= 1) {
        off |= ((x & m) ? 1u : 0u) << bit++;
        off |= ((y & m) ? 1u : 0u) << bit++;
    }
    return off;
}

/* A texture record in fake guest memory at addr: key, description
 * (width, height, flags, levels) at +0x10, texels at +0x20. */
static void put_pic_header(uint32_t addr, uint32_t key, uint32_t side, uint32_t flags)
{
    memset(s_mem + addr, 0, 0x20);
    put32(addr, key);
    s_mem[addr + 0x14] = (uint8_t)side; s_mem[addr + 0x15] = (uint8_t)(side >> 8);
    s_mem[addr + 0x16] = (uint8_t)side; s_mem[addr + 0x17] = (uint8_t)(side >> 8);
    put32(addr + 0x18, flags);
    put32(addr + 0x1C, 1);
}

/* on: 1 shape, 0 background; mode picks how it is painted. */
enum { PAINT_ALPHA, PAINT_LIGHT_ON_DARK, PAINT_DARK_ON_LIGHT };

static void put_pic_uncompressed(uint32_t addr, int side, uint32_t flags, int mode)
{
    uint32_t fmt = flags & 0xF;
    int linear = (flags & 0x30000) != 0, x, y;
    put_pic_header(addr, 0xC0FFEE00u | fmt, (uint32_t)side, flags);
    for (y = 0; y < side; y++)
        for (x = 0; x < side; x++) {
            int on = pic_on(x, y, side);
            uint32_t i = linear ? (uint32_t)(y * side + x) : test_swz((uint32_t)x, (uint32_t)y, (uint32_t)side);
            int a = mode == PAINT_ALPHA ? (on ? 255 : 0) : 255;
            int lum = mode == PAINT_LIGHT_ON_DARK ? (on ? 230 : 20) : mode == PAINT_DARK_ON_LIGHT ? (on ? 20 : 230) : 200;
            uint8_t *t = s_mem + addr + 0x20;
            if (fmt == 6 || fmt == 5) {
                t[i * 4] = (uint8_t)lum; t[i * 4 + 1] = (uint8_t)lum; t[i * 4 + 2] = (uint8_t)lum; t[i * 4 + 3] = (uint8_t)a;
            } else {
                uint16_t c;
                if (fmt == 4) c = (uint16_t)((a / 17) << 12 | (lum / 17) << 8 | (lum / 17) << 4 | (lum / 17));
                else if (fmt == 2) c = (uint16_t)((lum >> 3) << 11 | (lum >> 2) << 5 | (lum >> 3));
                else c = (uint16_t)((a ? 0x8000 : 0) | (lum >> 3) << 10 | (lum >> 3) << 5 | (lum >> 3));
                t[i * 2] = (uint8_t)c; t[i * 2 + 1] = (uint8_t)(c >> 8);
            }
        }
}

/* Block compressed: kind 1 DXT1 (punch-through), 5 DXT5. */
static void put_pic_dxt(uint32_t addr, int side, uint32_t flags, int kind)
{
    int bx, by, i;
    uint8_t *t = s_mem + addr + 0x20;
    put_pic_header(addr, 0xD0000000u | (uint32_t)kind, (uint32_t)side, flags);
    for (by = 0; by < side / 4; by++)
        for (bx = 0; bx < side / 4; bx++) {
            uint8_t *b = t + (by * (side / 4) + bx) * (kind == 1 ? 8 : 16);
            uint8_t *cb = kind == 1 ? b : b + 8;
            uint32_t cbits = 0;
            uint64_t abits = 0;
            for (i = 0; i < 16; i++) {
                int on = pic_on(bx * 4 + (i & 3), by * 4 + (i >> 2), side);
                if (kind == 1) cbits |= (uint32_t)(on ? 1 : 3) << (2 * i);   /* 3: punched out */
                else abits |= (uint64_t)(on ? 0 : 1) << (3 * i);             /* 0: a0=255, 1: a1=0 */
            }
            cb[0] = 0x00; cb[1] = 0x00; cb[2] = 0xFF; cb[3] = 0xFF;          /* c0 0000 <= c1 FFFF */
            if (kind == 1) memcpy(cb + 4, &cbits, 4);
            else { memset(cb + 4, 0x55, 4); b[0] = 255; b[1] = 0; for (i = 0; i < 6; i++) b[2 + i] = (uint8_t)(abits >> (8 * i)); }
        }
}

static int point_in_tri(const float t[3][2], float x, float y)
{
    float d0 = (t[1][0] - t[0][0]) * (y - t[0][1]) - (t[1][1] - t[0][1]) * (x - t[0][0]);
    float d1 = (t[2][0] - t[1][0]) * (y - t[1][1]) - (t[2][1] - t[1][1]) * (x - t[1][0]);
    float d2 = (t[0][0] - t[2][0]) * (y - t[2][1]) - (t[0][1] - t[2][1]) * (x - t[2][0]);
    return (d0 >= 0 && d1 >= 0 && d2 >= 0) || (d0 <= 0 && d1 <= 0 && d2 <= 0);
}

/* How many of the mask's sure texels the published triangles get right,
 * in hundredths of a percent; the kit fits the mask's bounds, the ring's
 * outer square here, to -1..1. */
static int pic_agreement(int side)
{
    const float (*tris)[3][2];
    int n = hk_marker_tris(&tris), x, y, i, right = 0, all = 0;
    float c = side * 0.5f, ro = 0.42f * side;
    for (y = 0; y < side; y++)
        for (x = 0; x < side; x++) {
            int m = pic_mask(x, y, side), in = 0;
            float fx = (x + 0.5f - c) / ro, fy = (c - (y + 0.5f)) / ro;
            if (m < 0) continue;
            for (i = 0; i < n && !in; i++) in = point_in_tri(tris[i], fx, fy);
            right += in == m;
            all++;
        }
    return all ? right * 10000 / all : 0;
}

static void case_picture(void)
{
    static const struct { uint32_t flags; int dxt; int paint; const char *what; int alpha; } kinds[] = {
        { 6, 0, PAINT_ALPHA, "A8R8G8B8 swizzled", 1 },
        { 4 | 0x10000, 0, PAINT_ALPHA, "A4R4G4B4 linear", 1 },
        { 3, 0, PAINT_ALPHA, "A1R5G5B5 swizzled", 1 },
        { 1 | 0x100, 1, 0, "DXT1 punch-through", 1 },
        { 6 | 0x80000, 5, 0, "DXT5", 1 },
        { 2, 0, PAINT_LIGHT_ON_DARK, "R5G6B5, light on dark", 0 },
        { 6 | 0x10000, 0, PAINT_DARK_ON_LIGHT, "A8R8G8B8 opaque, dark on light", 0 },
    };
    unsigned k;
    HkMarkerPicStats st;
    uint32_t hash0 = 0;
    for (k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {
        int agree;
        memset(s_mem, 0, sizeof s_mem);
        if (kinds[k].dxt) put_pic_dxt(0x1000, 64, kinds[k].flags, kinds[k].dxt);
        else put_pic_uncompressed(0x1000, 64, kinds[k].flags, kinds[k].paint);
        hk_marker_reset();
        CHECK(hk_marker_load_picture(fake_read, NULL, 0x1000, 6, &st) == 1);
        CHECK(hk_marker_ok() == 1);
        CHECK(st.used_alpha == kinds[k].alpha);
        CHECK(st.tris > 0 && st.tris <= 2000 && st.tris == 2 * st.rects);
        agree = pic_agreement(64);
        CHECK(agree >= 9800);
        CHECK(draw_tags(5, 16) > 0);
        if (!hash0) hash0 = st.hash;
        CHECK(st.hash == hash0);            /* every encoding cuts the same mask */
        printf("  %s: %d%% covered, %d rectangles, %d.%02d%% of sure texels right\n",
               kinds[k].what, st.coverage_pct, st.rects, agree / 100, agree % 100);
    }
    /* a 128-texel picture is cut to the 48-cell grid and still matches */
    memset(s_mem, 0, sizeof s_mem);
    put_pic_uncompressed(0x1000, 128, 6, PAINT_ALPHA);
    hk_marker_reset();
    CHECK(hk_marker_load_picture(fake_read, NULL, 0x1000, 6, &st) == 1);
    CHECK(st.grid == 48 && pic_agreement(128) >= 9500);
    printf("marker_picture: seven encodings of a made-up picture become the same marker\n");
}

static void case_picture_bad(void)
{
    HkMarkerPicStats st;
    memset(s_mem, 0, sizeof s_mem);
    hk_marker_reset();
    put_pic_header(0x1000, 1, 48, 6);                  /* not a power of two */
    CHECK(hk_marker_load_picture(fake_read, NULL, 0x1000, 6, &st) == 0 && strstr(st.fail, "power-of-two"));
    put_pic_header(0x1000, 1, 512, 6);                 /* too big */
    CHECK(hk_marker_load_picture(fake_read, NULL, 0x1000, 6, &st) == 0);
    put_pic_header(0x1000, 1, 64, 6 | 0x8000);         /* volume */
    CHECK(hk_marker_load_picture(fake_read, NULL, 0x1000, 6, &st) == 0);
    put_pic_header(0x1000, 1, 64, 7);                  /* unknown format */
    CHECK(hk_marker_load_picture(fake_read, NULL, 0x1000, 6, &st) == 0 && strstr(st.fail, "format"));
    put_pic_header(0x1000, 1, 64, 6);                  /* all transparent */
    CHECK(hk_marker_load_picture(fake_read, NULL, 0x1000, 6, &st) == 0 && strstr(st.fail, "empty"));
    {   /* scattered dots: 11% covered, but no grid cell is half on */
        uint32_t x, y;
        memset(s_mem, 0, sizeof s_mem);
        put_pic_header(0x1000, 1, 128, 6 | 0x10000);
        for (y = 0; y < 128; y += 3)
            for (x = 0; x < 128; x += 3) s_mem[0x1020 + 4 * (y * 128 + x) + 3] = 255;
        CHECK(hk_marker_load_picture(fake_read, NULL, 0x1000, 6, &st) == 0 && strstr(st.fail, "grid"));
        CHECK(hk_marker_ok() == 0);
    }
    CHECK(hk_marker_load_picture(fake_read, NULL, 0, 6, &st) == 0);        /* no record */
    CHECK(hk_marker_load_picture(fake_read, NULL, 0x3FFF8, 6, &st) == 0);  /* read refused */
    CHECK(hk_marker_ok() == 0);
    CHECK(draw_tags(5, 16) > 0);                       /* the tile's own ring */
    printf("marker_picture_bad: odd sizes, volumes, unknown formats, empty masks and bad reads fall back\n");
}

static uint32_t s_refuse_above;

static int fake_read_refusing(void *ctx, uint32_t addr, void *dst, uint32_t n)
{
    if (s_refuse_above && addr >= s_refuse_above)
        return 1;
    return fake_read(ctx, addr, dst, n);
}

static void case_refused(void)
{
    HkMarkerStats st;
    int n;
    build_guest_model();
    hk_marker_reset();
    /* the vertex array runs 0x4000..0x4390: reads from 0x4200 on are
     * refused, partway through it */
    s_refuse_above = 0x4200;
    CHECK(hk_marker_load_guest(fake_read_refusing, NULL, 0x1000, 6, &st) == 0);
    CHECK(st.fail != NULL);
    CHECK(hk_marker_ok() == 0);               /* no partial model */
    n = draw_tags(5, 16);                     /* the fallback still draws */
    CHECK(n > 0);
    s_refuse_above = 0;
    CHECK(hk_marker_load_guest(fake_read_refusing, NULL, 0x1000, 7, &st) == 1);
    CHECK(hk_marker_ok() == 1);               /* and the next load is clean */
    printf("marker_refused: a read refused partway leaves the fallback, and the next load is clean\n");
}

/* Ported from the other counter-logo build (row 1162): a loop in the
 * node links and an index past the mesh's vertices each fail the item
 * cleanly, with nothing published and the plain ring still drawn. */
static void case_loop_index(void)
{
    HkMarkerStats st;
    build_guest_model();
    hk_marker_reset();
    put32(0x1080 + 0x64, 0x1000);             /* the sibling points back at the first node */
    CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000, 6, &st) == 0);
    CHECK(hk_marker_ok() == 0);
    CHECK(draw_tags(5, 16) > 0);
    build_guest_model();
    hk_marker_reset();
    { uint16_t bad = 500; memcpy(s_mem + 0x5000, &bad, 2); }   /* first index past the ring's vertices */
    CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000, 6, &st) == 0);
    CHECK(hk_marker_ok() == 0);
    CHECK(draw_tags(5, 16) > 0);
    build_guest_model();
    hk_marker_reset();
    CHECK(hk_marker_load_guest(fake_read, NULL, 0x1000, 7, &st) == 1);   /* and a good load after is clean */
    printf("marker_loop_index: a loop in the tree or a bad index falls back with nothing half read\n");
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
    else if (!strcmp(name, "marker_loop_index")) case_loop_index();
    else if (!strcmp(name, "marker_tree")) case_tree();
    else if (!strcmp(name, "marker_point")) case_point_not_matrix();
    else if (!strcmp(name, "marker_box")) case_box();
    else if (!strcmp(name, "marker_picture")) case_picture();
    else if (!strcmp(name, "marker_picture_bad")) case_picture_bad();
    else if (!strcmp(name, "marker_refused")) case_refused();
    else if (!strcmp(name, "marker_colours")) case_colours();
    else { fprintf(stderr, "unknown case %s\n", name); return 2; }
    if (s_failures) {
        printf("%s: %d failures\n", name, s_failures);
        return 1;
    }
    return 0;
}
