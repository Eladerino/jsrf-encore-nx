/* Run with: python tests/seethru/run.py
 *
 * The see-through fix's decisions (src/nv2a_dk/dk_seethru.h) without the
 * renderer: a depth-writing see-through draw with the alpha test is
 * split; every keep-whole rule holds on its own; the fix off keeps
 * everything. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dk_seethru.h"

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

/* A glass pane as the game draws it: blended, depth test and writes on,
 * the alpha test on with GREATER. */
static DkSeeState glass(void)
{
    DkSeeState s;
    memset(&s, 0, sizeof s);
    s.blend_enable = 1;
    s.blend_dst = 0x0303u;          /* ONE_MINUS_SRC_ALPHA */
    s.colour_mask = 0x01010101u;
    s.depth_test = 1;
    s.depth_write = 1;
    s.alpha_test = 1;
    s.alpha_func = DK_SEE_AF_GREATER;
    s.skinned = -1;
    return s;
}

int main(void)
{
    DkSeeState s = glass();

    /* The pane itself splits, under every splittable alpha function. */
    CHECK(dk_seethru_is_see(&s));
    CHECK(dk_seethru_decide(&s, 1) == DK_SEE_SPLIT);
    s.alpha_func = DK_SEE_AF_LESS;   CHECK(dk_seethru_decide(&s, 1) == DK_SEE_SPLIT);
    s.alpha_func = DK_SEE_AF_LEQUAL; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_SPLIT);
    s.alpha_func = DK_SEE_AF_GEQUAL; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_SPLIT);
    s.alpha_func = DK_SEE_AF_ALWAYS; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_SPLIT);
    s = glass();

    /* The fix off keeps everything, the pane included. */
    CHECK(dk_seethru_decide(&s, 0) == DK_SEE_KEEP);

    /* Not see-through at all: no blend, a ZERO destination, no colour,
     * or no depth test. */
    s.blend_enable = 0; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP); s = glass();
    s.blend_dst = DK_SEE_ZERO; CHECK(!dk_seethru_is_see(&s));
    CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP); s = glass();
    s.colour_mask = 0x02020202u;    /* alpha only: no colour channel */
    CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP); s = glass();
    s.depth_test = 0; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP); s = glass();

    /* A colour mask of 0 is every channel, as the hardware takes it. */
    s.colour_mask = 0; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_SPLIT); s = glass();

    /* No depth writes: already safe, nothing to split. */
    s.depth_write = 0; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP); s = glass();

    /* No alpha test: kept whole (the speed bar's cut). */
    s.alpha_test = 0; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP); s = glass();

    /* Alpha functions the split cannot cut by: kept whole. */
    s.alpha_func = DK_SEE_AF_EQUAL;    CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP);
    s.alpha_func = DK_SEE_AF_NOTEQUAL; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP);
    s.alpha_func = 0x200u;             CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP);
    s = glass();

    /* A proven skinned draw is kept whole; an unknown one (the DK
     * renderer's state point) is not held back by the rule. */
    s.skinned = 1; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP);
    s.skinned = 0; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_SPLIT);
    s.skinned = -1; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_SPLIT);
    s = glass();

    /* Over the finished picture, or reading its surface: kept whole. */
    s.over_picture = 1; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP); s = glass();
    s.reads_surface = 1; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_KEEP); s = glass();

    /* The stencil test alone never keeps a draw whole (the water and
     * the characters use it and still split). */
    s.stencil_test = 1; CHECK(dk_seethru_decide(&s, 1) == DK_SEE_SPLIT);

    printf("seethru: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
