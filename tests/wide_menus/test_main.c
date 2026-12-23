/* Run with: python tests/wide_menus/run.py
 *
 * The widescreen menus maths (src/nv2a_gl/nv2a_wide.c, ported from
 * spriteice/JSRF-PC under GPL-2.0-or-later): the marks round trip, and
 * the placements at 16:9 and 21:9. The deko3d side of the plan applies
 * its (k, a) table in nv2a_dk.c instead of the GL uniforms; the table
 * is checked against the GL result for the same input here, so the two
 * renderers place a part the same way by construction.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "nv2a_wide.h"

static int s_failures;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); s_failures++; } } while (0)
#define NEAR(a, b, tol) (fabsf((a) - (b)) <= (tol))

static void codec(void)
{
    static const int sides[] = {
        NV2A_WIDE_HUD_NONE, NV2A_WIDE_HUD_LEFT, NV2A_WIDE_HUD_RIGHT,
        NV2A_WIDE_HUD_MIDDLE, NV2A_WIDE_HUD_LEFT_HALF, NV2A_WIDE_HUD_RIGHT_HALF,
        NV2A_WIDE_HUD_ACROSS, NV2A_WIDE_HUD_OVER, NV2A_WIDE_HUD_WHOLE,
        NV2A_WIDE_HUD_BARS, NV2A_WIDE_HUD_LINES,
    };
    static const unsigned flagsets[] = {
        0, NV2A_WIDE_HUD_OWN_VIEW, NV2A_WIDE_HUD_ON_GRID,
        NV2A_WIDE_HUD_ANCHOR, NV2A_WIDE_HUD_FROM_ANCHOR,
        NV2A_WIDE_HUD_ANCHOR | NV2A_WIDE_HUD_FROM_ANCHOR,
        NV2A_WIDE_HUD_OWN_VIEW | NV2A_WIDE_HUD_ON_GRID | NV2A_WIDE_HUD_ANCHOR,
    };
    unsigned i, j, piece, flags;
    int side;
    for (i = 0; i < sizeof sides / sizeof sides[0]; i++)
        for (j = 0; j < sizeof flagsets / sizeof flagsets[0]; j++) {
            uint32_t v = nv2a_wide_hud_mark(37, sides[i], flagsets[j]);
            CHECK((v & 0xFFFF0000u) == NV2A_WIDE_MARK_TAG);
            CHECK(nv2a_wide_hud_read(v, &piece, &side, &flags));
            CHECK(piece == 37 && side == sides[i] && flags == flagsets[j]);
        }
    /* The plain across variant: its own code; PLAIN itself reads back. */
    {
        uint32_t v = nv2a_wide_hud_mark(5, NV2A_WIDE_HUD_ACROSS, NV2A_WIDE_HUD_PLAIN);
        CHECK(nv2a_wide_hud_read(v, &piece, &side, &flags));
        CHECK(piece == 5 && side == NV2A_WIDE_HUD_ACROSS && flags == NV2A_WIDE_HUD_PLAIN);
        v |= 0x10u;      /* a flag bit on the plain code: not a mark */
        CHECK(!nv2a_wide_hud_read(v, &piece, &side, &flags));
    }
    /* Not marks: the boost tag, zero, the codes past the table. */
    CHECK(!nv2a_wide_hud_read(0x57534202u, &piece, &side, &flags));
    CHECK(!nv2a_wide_hud_read(0, &piece, &side, &flags));
    CHECK(!nv2a_wide_hud_read(NV2A_WIDE_MARK_TAG | (3u << 8) | 14u, &piece, &side, &flags));
    CHECK(!nv2a_wide_hud_read(NV2A_WIDE_MARK_TAG | (3u << 8) | 15u, &piece, &side, &flags));
}

/* The GL placement of a squeezed 2D draw whose vertex sits at title
 * pixel p, under a WIDESHIFT of shift title pixels (the shader takes
 * the shift off x before the viewport mapping; see nv2a_vsh.c). */
static float gl_ndc(float p, float shift, float s)
{
    return (p - shift - 320.0f) * s / 320.0f;
}

static void placements(float s)
{
    static const float ps[] = { 0.0f, 160.0f, 320.0f, 480.0f, 640.0f };
    unsigned i;
    float m = nv2a_wide_half_move(s);
    CHECK(m > 0.0f);
    for (i = 0; i < sizeof ps / sizeof ps[0]; i++) {
        float p = ps[i], xn = (p - 320.0f) / 320.0f;
        /* LEFT / RIGHT, plain: the deko table's k = s, a = -(1-s) / +(1-s). */
        CHECK(NEAR(gl_ndc(p, nv2a_wide_hud_shift(NV2A_WIDE_HUD_LEFT, s, 1, 320.0f), s),
                   s * xn - (1.0f - s), 1e-3f));
        CHECK(NEAR(gl_ndc(p, nv2a_wide_hud_shift(NV2A_WIDE_HUD_RIGHT, s, 1, 320.0f), s),
                   s * xn + (1.0f - s), 1e-3f));
        /* On the grid, and the halves: a = -s*M/320 / +s*M/320. */
        CHECK(NEAR(gl_ndc(p, nv2a_wide_hud_grid_shift(NV2A_WIDE_HUD_LEFT, s, 1, 320.0f), s),
                   s * xn - s * m / 320.0f, 1e-3f));
        CHECK(NEAR(gl_ndc(p, nv2a_wide_half_shift(NV2A_WIDE_HUD_LEFT_HALF, s, 1), s),
                   s * xn - s * m / 320.0f, 1e-3f));
        CHECK(NEAR(gl_ndc(p, nv2a_wide_half_shift(NV2A_WIDE_HUD_RIGHT_HALF, s, 1), s),
                   s * xn + s * m / 320.0f, 1e-3f));
    }
    /* The across stretch and the anchor's offset. */
    CHECK(NEAR(nv2a_wide_across_stretch(s), 1.0f / s, 1e-6f));
    CHECK(NEAR(nv2a_wide_anchor_off(0.5f, 0.25f), -0.125f, 1e-6f));
    {
        float x;
        CHECK(nv2a_wide_origin_x(0.0f, 1.0f, 320.0f, 0.0f, 640.0f, &x));
        CHECK(NEAR(x, 0.0f, 1e-4f));    /* (0/1 + 320 - 0) * 2/640 - 1 */
        CHECK(!nv2a_wide_origin_x(0.0f, 0.0f, 320.0f, 0.0f, 640.0f, &x));
    }
    /* The framed shift: a narrow part moves with its centre. */
    CHECK(NEAR(nv2a_wide_shift(0.0f, 319.0f, 0.0f, 479.0f, s),
               (1.0f - s) * (160.0f - 320.0f), 1e-3f));
    CHECK(nv2a_wide_shift(0.0f, 639.0f, 0.0f, 479.0f, s) == 0.0f);
}

static void fill_and_friends(float s, uint32_t pw, uint32_t ph)
{
    uint32_t l, r, sl, sr, x0, x1, src, x1s, r0, r1;
    float k, off, ext[4];
    CHECK(nv2a_wide_fill_cols(pw, s, &l, &r, &sl, &sr));
    CHECK(l < sl && sl < sr && sr < r - 1);
    CHECK(NEAR((float)l, (1.0f - s) * 0.5f * (float)pw, 1.5f));
    CHECK(NEAR((float)r, (1.0f + s) * 0.5f * (float)pw, 1.5f));
    /* The middle copy: the band as drawn, no magnification. */
    CHECK(nv2a_wide_fill_copy(pw, s, NV2A_WIDE_HUD_NONE, &x0, &x1, &src, &k, &off));
    CHECK(x0 == sl && x1 == sr + 1 && src == sr + 1 && k == 1.0f && off == 0.0f);
    /* A side copy: magnified (K = 2 x raster width) about its column. */
    CHECK(nv2a_wide_fill_copy(pw, s, NV2A_WIDE_HUD_LEFT, &x0, &x1, &src, &k, &off));
    CHECK(x0 == 0 && x1 == sl && src == sl);
    CHECK(NEAR(k, 2.0f * (float)pw, 1e-3f));
    CHECK(NEAR(off, (1.0f - k) * (((float)src + 0.5f) * 2.0f / (float)pw - 1.0f), 1e-2f));
    /* The strip's extent. */
    CHECK(nv2a_wide_fill_strip(pw, ph, s, 121, &x1s, &r0, &r1));
    CHECK(r0 == 0 && r1 > 0 && x1s > l && x1s < r);
    /* 4:3 itself fills nothing. */
    CHECK(!nv2a_wide_fill_cols(pw, 1.0f, &l, &r, &sl, &sr));
    /* The fill's fits test: a small extent is an overlay and always
     * fits; a frame-sized one fits only textured, sampling nothing. */
    ext[0] = -0.2f; ext[1] = 0.2f; ext[2] = -0.2f; ext[3] = 0.2f;   /* [x0, x1, y0, y1] */
    CHECK(nv2a_wide_fill_fits(ext, 0, 0) == 1);
    CHECK(nv2a_wide_fill_fits(ext, 1, 1) == 1);
    ext[0] = -1.0f; ext[1] = 1.0f; ext[2] = -1.0f; ext[3] = 1.0f;
    CHECK(nv2a_wide_fill_fits(ext, 1, 0) == 1);          /* textured, samples nothing */
    CHECK(nv2a_wide_fill_fits(ext, 1, 1) == 0);          /* samples a surface: no */
    CHECK(nv2a_wide_fill_fits(ext, 0, 0) == 0);          /* flat colour: no */
    /* The clips. */
    {
        uint32_t cx0, cx1;
        cx0 = 0; cx1 = pw;
        nv2a_wide_hud_clip_x(pw, s, NV2A_WIDE_HUD_LEFT, &cx0, &cx1);
        CHECK(cx0 == 0 && cx1 > pw / 2);
        cx0 = 0; cx1 = pw;
        nv2a_wide_hud_clip_x(pw, s, NV2A_WIDE_HUD_RIGHT, &cx0, &cx1);
        CHECK(cx1 == pw && cx0 < pw / 2 && cx0 > 0);
        cx0 = 0; cx1 = pw;
        nv2a_wide_hud_clip_x(pw, s, NV2A_WIDE_HUD_MIDDLE, &cx0, &cx1);
        CHECK(cx0 == l || cx0 + 1 == l || cx0 == l + 1);
        cx0 = 0; cx1 = pw;
        nv2a_wide_clip_x(pw, s, &cx0, &cx1);
        CHECK(cx0 + 1 >= l && cx0 <= l + 1 && cx1 + 1 >= r && cx1 <= r + 1);
        CHECK(nv2a_wide_half_seam(pw, s) < pw / 2 && nv2a_wide_half_seam(pw, s) > 0);
    }
}

int main(void)
{
    float s16, s21;
    codec();
    CHECK(nv2a_wide_frame_sized(640, 480) == 1);
    CHECK(nv2a_wide_frame_sized(512, 512) == 0);
    CHECK(nv2a_wide_frame_sized(0, 0) == 0);
    s16 = nv2a_wide_squeeze_of(16.0f / 9.0f);
    s21 = nv2a_wide_squeeze_of(21.0f / 9.0f);
    CHECK(NEAR(s16, 0.75f, 1e-6f));
    CHECK(NEAR(s21, 4.0f / 7.0f, 1e-6f));
    CHECK(nv2a_wide_squeeze_of(nv2a_wide_clamp(1.0f)) == 1.0f);
    placements(s16);
    placements(s21);
    fill_and_friends(s16, 1920, 1080);
    fill_and_friends(s21, 2560, 1080);
    /* Bars, slabs, lines. */
    CHECK(nv2a_wide_bar(4, 10.0f, 100.0f) == 1);
    CHECK(nv2a_wide_bar(4, 100.0f, 10.0f) == 0);
    CHECK(nv2a_wide_bar(2, 10.0f, 100.0f) == 0);
    CHECK(nv2a_wide_bar(7, 10.0f, 100.0f) == 0);
    CHECK(nv2a_wide_slab(NV2A_WIDE_SLAB_VERTS, s16) == 1);
    CHECK(nv2a_wide_slab(NV2A_WIDE_SLAB_VERTS - 1, s16) == 0);
    CHECK(nv2a_wide_slab(NV2A_WIDE_SLAB_VERTS, 1.0f) == 0);
    CHECK(nv2a_wide_lines(200.0f) == 1 && nv2a_wide_lines(199.0f) == 0);
    CHECK(NEAR(nv2a_wide_lines_coord(100.0f, 200.0f), 800.0f, 1e-3f));
    CHECK(NEAR(nv2a_wide_lines_coord(10.0f, 200.0f), 10.0f, 1e-6f));
    CHECK(nv2a_wide_hud_whole_view(320.0f) == 1);
    CHECK(nv2a_wide_hud_whole_view(160.0f) == 0);

    if (s_failures) return 1;
    printf("wide_menus: all cases pass\n");
    return 0;
}
