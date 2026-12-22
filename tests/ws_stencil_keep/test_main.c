/* Run with: python tests/ws_stencil_keep/run.py
 *
 * True wide's stencil keep rule (src/nv2a_dk/dk_ws_keep.h), the decision
 * ws_squeeze_set (nv2a_dk.c) makes for a draw with the stencil test on:
 *
 *   1. RECOMP_WS_STENCIL_FLAT is on unless its value starts with 0.
 *   2. A flat stencil draw (the darkening quad) stays full width; a 3D one
 *      (a shadow volume) is squeezed with the world, unless the switch is 0,
 *      which keeps every stencil draw as v0.6.0 did. Without depth or
 *      without the stencil test the rule never keeps a draw.
 *   3. Where the marks land: through the clip-x squeeze nv2a_clip applies
 *      (clip.x = k * clip.x + a * clip.w) and present()'s stretch of the
 *      whole 640-wide frame across the 16:9 screen, a volume squeezed with
 *      the world marks the pixel its receiver is drawn at at every point of
 *      a pan; one kept at k = 1 is off by |x| (1 - k), nothing at the centre
 *      and growing toward the edges, which is the slide the player saw. The
 *      kept full-width quad still covers marks from the widened view out
 *      to the screen's edge.
 */
#include <math.h>
#include <stdio.h>

#include "dk_ws_keep.h"

static int s_failures;

static void check(int ok, const char *what)
{
    if (!ok) {
        printf("ws_stencil_keep: %s\n", what);
        s_failures++;
    }
}

/* nv2a_clip's x line for a full-screen view (centre 0, so a = 0), as NDC. */
static float shown_x(float ndc_x, float k)
{
    float w = 2.0f, cx = ndc_x * w, a = 0.0f;
    return (k * cx + a * w) / w;
}

/* The k ws_squeeze_set gives a stencil draw in a live wide scene. */
static float stencil_k(int flat, int flat_only, float s)
{
    return dk_ws_stencil_keep(flat, 1, 1u, flat_only) ? 1.0f : s;
}

int main(void)
{
    const float s = 0.75f;              /* (4/3) / (16/9) */
    float x, worst_new = 0.0f, worst_old = 0.0f;

    /* 1. */
    check(dk_ws_stencil_flat_from_env(NULL) == 1, "unset is not the flat-only rule");
    check(dk_ws_stencil_flat_from_env("") == 1, "empty is not the flat-only rule");
    check(dk_ws_stencil_flat_from_env("1") == 1, "1 is not the flat-only rule");
    check(dk_ws_stencil_flat_from_env("0") == 0, "0 does not bring back the old rule");

    /* 2. */
    check(dk_ws_stencil_keep(1, 1, 1u, 1), "the flat darkening quad squeezed");
    check(dk_ws_stencil_keep(1, 1, 1u, 0), "the flat quad squeezed under the old rule");
    check(!dk_ws_stencil_keep(0, 1, 1u, 1), "a 3D stencil draw kept full width");
    check(dk_ws_stencil_keep(0, 1, 1u, 0), "the old rule no longer keeps a 3D stencil draw");
    check(!dk_ws_stencil_keep(1, 0, 1u, 1), "kept with no depth buffer");
    check(!dk_ws_stencil_keep(0, 1, 0u, 0), "kept with the stencil test off");

    /* 3. A point the camera pans across the widened view, authored NDC
     * -1.333 to +1.333: the receiver (3D, squeezed) and the volume's mark
     * at the same clip position. */
    for (x = -4.0f / 3.0f; x <= 4.0f / 3.0f + 1e-4f; x += 1.0f / 64.0f) {
        float world = shown_x(x, s);
        float mark_new = shown_x(x, stencil_k(0, 1, s));
        float mark_old = shown_x(x, stencil_k(0, 0, s));
        float e_new = fabsf(mark_new - world), e_old = fabsf(mark_old - world);
        if (e_new > worst_new) worst_new = e_new;
        if (e_old > worst_old) worst_old = e_old;
        check(fabsf(e_old - fabsf(x) * (1.0f - s)) < 1e-5f,
              "the old rule's error is not |x| (1 - k)");
        /* The kept quad spans -1..1 on the surface: every squeezed mark of
         * the widened view lies inside it. */
        check(fabsf(mark_new) <= shown_x(1.0f, stencil_k(1, 1, s)) + 1e-5f,
              "a mark past the full-width quad");
    }
    check(worst_new < 1e-6f, "a squeezed volume's mark off its receiver");
    check(fabsf(shown_x(0.0f, 1.0f) - shown_x(0.0f, s)) < 1e-6f,
          "the old rule is off at the centre, where it should agree");
    check(worst_old > 0.3f, "the old rule's worst error is not a third of the half-width");
    /* A squeezed quad would cover only the middle three quarters: the
     * widened view's marks past it would go undarkened. */
    check(shown_x(1.2f, s) > shown_x(1.0f, s), "a widened mark inside a squeezed quad");

    printf("ws_stencil_keep: worst mark error, squeezed %.4f, kept %.4f (NDC)\n",
           (double)worst_new, (double)worst_old);
    if (s_failures)
        return 1;
    printf("ws_stencil_keep: all cases pass\n");
    return 0;
}
