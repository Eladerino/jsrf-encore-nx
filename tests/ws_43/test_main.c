/* Run with: python tests/ws_43/run.py
 *
 * True wide on the screens built for 4:3 (src/nv2a_dk/dk_ws_43.h):
 *
 *   1. The boost's targets: a 128x128 or 512x512 target is squeezed only
 *      while the haze paste was seen in the last two frames. The graffiti
 *      editor's canvas, drawn into the same sizes with no boost, is never
 *      squeezed; a boost's targets are from its second frame to two frames
 *      after its last haze; RECOMP_WS_FX_BOOST=0 is the size-only rule. The
 *      512 blur copy is kept full width only while its target is squeezed.
 *   2. The 4:3 band: which draws are cut (flat, squeezed, full-width clip,
 *      untagged, no HUD marker), where the band lies for a range of k, and
 *      that a piece parked past a 4:3 edge lands outside it while the 4:3
 *      picture stays inside.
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

/* ---- 2. the 4:3 band ------------------------------------------------------- */

static float squeezed_px(float x, float k)
{
    return 320.0f + (x - 320.0f) * k;
}

static void test_band(void)
{
    const float ks[] = { 0.75f, 0.5625f, 0.5f, 0.8f, 0.9f, 0.6667f, 0.7135f };
    unsigned i;
    uint32_t x0, x1, sx, sw;

    check(dk_ws_band_wanted(1, 1, 1, 0.75f, 1, 0, 0), "a squeezed full-width 2D draw is cut");
    check(!dk_ws_band_wanted(0, 1, 1, 0.75f, 1, 0, 0), "RECOMP_WS_CLIP43=0 cuts none");
    check(!dk_ws_band_wanted(1, 0, 1, 0.75f, 1, 0, 0), "off the screen");
    check(!dk_ws_band_wanted(1, 1, 0, 0.75f, 1, 0, 0), "a 3D draw is never cut");
    check(!dk_ws_band_wanted(1, 1, 1, 1.0f, 1, 0, 0), "a kept full-width draw is never cut");
    check(!dk_ws_band_wanted(1, 1, 1, 0.75f, 0, 0, 0), "a sub-box clip is squeezed, not cut");
    check(!dk_ws_band_wanted(1, 1, 1, 0.75f, 1, 1, 0), "the boost icon is never cut");
    check(!dk_ws_band_wanted(1, 1, 1, 0.75f, 1, 0, 1), "nothing after the HUD marker is cut");
    check(!dk_ws_band_wanted(1, 1, 1, 0.1f, 1, 0, 0), "a nonsense k is left alone");

    dk_ws_band_x(0.75f, 640, &x0, &x1);
    check(x0 == 80 && x1 == 560, "16:9 band is 80..560");
    dk_ws_band_x(1.0f, 640, &x0, &x1);
    check(x0 == 0 && x1 == 640, "k 1 band is the whole width");
    for (i = 0; i < sizeof ks / sizeof ks[0]; i++) {
        float k = ks[i], lo = squeezed_px(0.0f, k), hi = squeezed_px(640.0f, k);
        float x;
        dk_ws_band_x(k, 640, &x0, &x1);
        check((float)x0 <= lo && lo - (float)x0 < 1.0f, "band left edge rounded outward by under 1 px");
        check((float)x1 >= hi && (float)x1 - hi < 1.0f, "band right edge rounded outward by under 1 px");
        /* The 4:3 picture stays in; what is parked past its edges does not. */
        for (x = 0.0f; x <= 640.0f; x += 8.0f) {
            float p = squeezed_px(x, k);
            check(p >= (float)x0 && p <= (float)x1, "a 4:3 pixel fell outside the band");
        }
        for (x = 2.0f; x <= 200.0f; x += 6.0f) {
            check(squeezed_px(-x, k) < (float)x0, "a piece parked left of 0 shows");
            check(squeezed_px(640.0f + x, k) > (float)x1, "a piece parked right of 640 shows");
        }
    }

    sx = 0; sw = 640;
    check(dk_ws_band_cut(&sx, &sw, 80, 560) && sx == 80 && sw == 480, "full width cut to the band");
    sx = 100; sw = 600;
    check(dk_ws_band_cut(&sx, &sw, 80, 560) && sx == 100 && sw == 460, "a scissor already inside on the left");
    sx = 600; sw = 40;
    check(!dk_ws_band_cut(&sx, &sw, 80, 560) && sx == 600 && sw == 40,
          "a scissor outside the band is left alone, not cut to nothing");
    /* At an internal resolution the band is cut in the image's pixels. */
    sx = 0; sw = 1920;
    check(dk_ws_band_cut(&sx, &sw, 240, 1680) && sx == 240 && sw == 1440, "the band at 3x");
}

int main(void)
{
    test_boost();
    test_band();
    if (s_failures) {
        printf("ws_43: %d failures\n", s_failures);
        return 1;
    }
    printf("ws_43: all cases pass\n");
    return 0;
}
