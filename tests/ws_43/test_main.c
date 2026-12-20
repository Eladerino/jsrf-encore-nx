/* Run with: python tests/ws_43/run.py
 *
 * True wide's boost targets (src/nv2a_dk/dk_ws_43.h):
 *
 *   1. The boost's targets: a 128x128 or 512x512 target is squeezed only
 *      while the haze paste was seen in the last two frames. The graffiti
 *      editor's canvas, drawn into the same sizes with no boost, is never
 *      squeezed; a boost's targets are from its second frame to two frames
 *      after its last haze; RECOMP_WS_FX_BOOST=0 is the size-only rule. The
 *      512 blur copy is kept full width only while its target is squeezed.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dk_ws_43.h"

static int s_failures;

static void check(int ok, const char *what)
{
    if (!ok) {
        printf("ws_43: %s\n", what);
        s_failures++;
    }
}

/* ---- 1. the boost's targets ---------------------------------------------- */

/* One renderer frame: targets of size t drawn (0 none), then the haze paste
 * or not. Returns what ws_fx_target would answer for the targets. */
typedef struct { uint32_t frame, last; int seen; } Boost;

static uint32_t frame_targets(Boost *bs, uint32_t t, int haze, int boost_only)
{
    int live = !boost_only || dk_ws_boost_live(bs->frame, bs->last, bs->seen);
    uint32_t fx = t ? dk_ws_fx_size(t, t, 1, live) : 0;
    if (dk_ws_haze_sig(1, haze, 128, 128, 6)) {
        bs->last = bs->frame;
        bs->seen = 1;
    }
    bs->frame++;
    return fx;
}

static void test_boost(void)
{
    Boost bs = { 0, 0, 0 };
    uint32_t i;

    check(dk_ws_haze_sig(1, 1, 128, 128, 6), "the haze signature");
    check(!dk_ws_haze_sig(0, 1, 128, 128, 6), "haze off the screen");
    check(!dk_ws_haze_sig(1, 0, 128, 128, 6), "haze with no target");
    check(!dk_ws_haze_sig(1, 1, 512, 512, 6), "a 512 target is not the haze");
    check(!dk_ws_haze_sig(1, 1, 128, 128, 1), "mode 1 is not the haze");

    check(!dk_ws_boost_live(5, 5, 0), "never seen is never live");
    check(dk_ws_boost_live(5, 5, 1) && dk_ws_boost_live(6, 5, 1) && dk_ws_boost_live(7, 5, 1),
          "live for two frames after the haze");
    check(!dk_ws_boost_live(8, 5, 1), "over three frames after the haze");
    check(dk_ws_boost_live(1u, 0xFFFFFFFFu, 1), "live across a wrapped frame counter");

    check(dk_ws_fx_size(128, 128, 1, 1) == 128 && dk_ws_fx_size(512, 512, 1, 1) == 512,
          "the two sizes in a boost");
    check(!dk_ws_fx_size(256, 256, 1, 1) && !dk_ws_fx_size(512, 128, 1, 1),
          "no other size");
    check(!dk_ws_fx_size(128, 128, 0, 1), "RECOMP_WS_FX_FULL=0 squeezes none");

    /* The blur copy is kept full width only while its target is squeezed. */
    check(dk_ws_blur_keep(1, 1, 0, 1, 1, 512, 512, 1), "a boost's blur copy kept");
    check(!dk_ws_blur_keep(1, 0, 0, 1, 1, 512, 512, 1), "a 4:3 512 paste (the editor) kept full width");
    check(!dk_ws_blur_keep(0, 1, 0, 1, 1, 512, 512, 1), "RECOMP_WS_FX_FULL=0 keeps the blur");
    check(!dk_ws_blur_keep(1, 1, 1, 1, 1, 512, 512, 1), "a tagged draw kept as blur");
    check(!dk_ws_blur_keep(1, 1, 0, 0, 1, 512, 512, 1), "a 3D draw kept as blur");
    check(!dk_ws_blur_keep(1, 1, 0, 1, 0, 512, 512, 1), "no target kept as blur");
    check(!dk_ws_blur_keep(1, 1, 0, 1, 1, 128, 128, 1), "a 128 target kept as blur");
    check(!dk_ws_blur_keep(1, 1, 0, 1, 1, 512, 512, 6), "mode 6 kept as blur");

    /* The editor: 300 frames drawing its canvas into each size, no haze. */
    for (i = 0; i < 300; i++)
        check(!frame_targets(&bs, (i & 1) ? 512u : 128u, 0, 1), "an editor canvas was squeezed");

    /* A boost of 20 frames: targets every frame, haze every frame. */
    check(!frame_targets(&bs, 512u, 1, 1), "a boost's first frame is squeezed (no haze yet)");
    for (i = 1; i < 20; i++)
        check(frame_targets(&bs, 512u, 1, 1) == 512u, "a boost frame left unsqueezed");
    /* The boost ends: the next two frames still count, then none. */
    check(frame_targets(&bs, 128u, 0, 1) == 128u, "first frame after the last haze");
    check(frame_targets(&bs, 128u, 0, 1) == 128u, "second frame after the last haze");
    check(!frame_targets(&bs, 128u, 0, 1), "third frame after the last haze");
    for (i = 0; i < 100; i++)
        check(!frame_targets(&bs, 128u, 0, 1), "the editor after a boost was squeezed");

    /* A haze pasted every other frame keeps its targets every frame. */
    check(frame_targets(&bs, 512u, 1, 1) == 0u, "a 30 fps boost's first frame");
    for (i = 0; i < 40; i++)
        check(frame_targets(&bs, 512u, (i & 1) != 0, 1) == 512u, "a 30 fps boost frame dropped");

    /* RECOMP_WS_FX_BOOST=0: the size-only rule, the editor squeezed again. */
    check(frame_targets(&bs, 128u, 0, 0) == 128u, "the size-only rule");

    check(dk_ws_on_from_env(NULL) && dk_ws_on_from_env("1") && dk_ws_on_from_env(""),
          "switches on when unset, 1 or empty");
    check(!dk_ws_on_from_env("0") && !dk_ws_on_from_env("0x"), "switches off at 0");
}

int main(void)
{
    test_boost();
    if (s_failures) {
        printf("ws_43: %d failures\n", s_failures);
        return 1;
    }
    printf("ws_43: all cases pass\n");
    return 0;
}
