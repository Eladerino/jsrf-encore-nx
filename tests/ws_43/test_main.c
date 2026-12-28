/* Run with: python tests/ws_43/run.py
 *
 * True wide on the screens built for 4:3 (src/nv2a_dk/dk_ws_43.h) and the
 * caller walk behind the 4:3 screen census (port/ws_callers.h):
 *
 *   1. The boost's targets: a 128x128 or 512x512 target is squeezed only
 *      while a boost is live: the haze paste seen in the last two frames,
 *      or the boost's start seen in the last six (the arm, which makes
 *      its targets count from the first frame, before any haze). The
 *      graffiti editor's canvas, drawn into the same sizes with no boost,
 *      is never squeezed; on the haze rule alone a boost's targets are
 *      from its second frame to two frames after its last haze;
 *      RECOMP_WS_FX_BOOST=0 is the size-only rule. The 512 blur copy is
 *      kept full width only while its target is squeezed.
 *   2. The 4:3 band: which draws are cut (flat, squeezed, full-width clip,
 *      untagged, no HUD marker), where the band lies for a range of k, and
 *      that a piece parked past a 4:3 edge lands outside it while the 4:3
 *      picture stays inside. A widescreen-menus part at a side, across,
 *      over the fill or with bars across is exempt: its scissor is its
 *      own already.
 *   3. The caller walk: every call form ending at a return address is
 *      found at its own length, and no other; a stale return word from a
 *      call that went elsewhere is passed over; the chain hash tells
 *      chains apart.
 *   4. The producer-tag anchor: the right-edge tags (1, 3, 4) take
 *      1 - s and the left-edge tag (5) its negative, only with the HUD
 *      latch on and a genuinely wide squeeze; untagged draws, the GL
 *      framed picture's tag and a 4:3 frame never move.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dk_ws_43.h"
#include "ws_callers.h"
#include "nv2a_wide.h"   /* NV2A_WIDE_HUD_*: the band exemption's sides */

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

    check(!dk_ws_on_from_env(NULL, 0) && !dk_ws_on_from_env("", 0),
          "unset with the widescreen menus off: off, as before either rule");
    check(dk_ws_on_from_env(NULL, 1) && dk_ws_on_from_env("", 1),
          "unset with the widescreen menus on: on");
    check(dk_ws_on_from_env("1", 0) && dk_ws_on_from_env("1", 1), "1 is on either way");
    check(!dk_ws_on_from_env("0", 1) && !dk_ws_on_from_env("0x", 1), "0 is off either way");
}

/* ---- 1b. the boost's arm ------------------------------------------------- */

/* One renderer frame under the combined rule: a boost start noticed
 * (start) or not, targets of size t drawn, then the haze paste or not.
 * Returns what ws_fx_target would answer for the targets. */
typedef struct { uint32_t frame, last, arm; int seen, arm_seen; } ArmBoost;

static uint32_t arm_frame_targets(ArmBoost *bs, uint32_t t, int start, int haze)
{
    int live;
    uint32_t fx;
    if (start) { bs->arm = bs->frame; bs->arm_seen = 1; }
    live = dk_ws_boost_live(bs->frame, bs->last, bs->seen)
        || dk_ws_boost_armed(bs->frame, bs->arm, bs->arm_seen);
    fx = t ? dk_ws_fx_size(t, t, 1, live) : 0;
    if (dk_ws_haze_sig(1, haze, 128, 128, 6)) {
        bs->last = bs->frame;
        bs->seen = 1;
    }
    bs->frame++;
    return fx;
}

static void test_boost_arm(void)
{
    ArmBoost bs = { 0, 0, 0, 0, 0 };
    ArmBoost s2 = { 0, 0, 0, 0, 0 };
    uint32_t i;

    check(!dk_ws_boost_armed(5, 5, 0), "no start noticed is never armed");
    check(dk_ws_boost_armed(5, 5, 1) && dk_ws_boost_armed(11, 5, 1),
          "armed for six frames after the start");
    check(!dk_ws_boost_armed(12, 5, 1), "the arm is over seven frames after the start");
    check(dk_ws_boost_armed(1u, 0xFFFFFFFFu, 1), "armed across a wrapped frame counter");

    /* The editor, never armed: 300 frames of canvas, never squeezed. */
    for (i = 0; i < 300; i++)
        check(!arm_frame_targets(&bs, (i & 1) ? 512u : 128u, 0, 0),
              "an editor canvas was squeezed under the arm rule");

    /* A boost: the start is noticed on its first frame, whose targets
     * render before its haze -- they count from that very frame. */
    check(arm_frame_targets(&bs, 512u, 1, 1) == 512u,
          "a boost's first frame is not squeezed under the arm");
    for (i = 1; i < 20; i++)
        check(arm_frame_targets(&bs, 512u, 0, 1) == 512u,
              "a boost frame left unsqueezed under the arm");
    /* The haze rule holds it two frames past the end, as before. */
    check(arm_frame_targets(&bs, 128u, 0, 0) == 128u, "first frame after the last haze (arm)");
    check(arm_frame_targets(&bs, 128u, 0, 0) == 128u, "second frame after the last haze (arm)");
    check(!arm_frame_targets(&bs, 128u, 0, 0), "third frame after the last haze (arm)");

    /* A start noticed but no haze ever (a boost too short to paste):
     * the arm alone covers six frames past the start, then frees. */
    check(arm_frame_targets(&s2, 512u, 1, 0) == 512u, "the arm alone: the start's frame");
    for (i = 1; i < 6; i++)
        check(arm_frame_targets(&s2, 512u, 0, 0) == 512u, "the arm alone: inside the window");
    check(arm_frame_targets(&s2, 512u, 0, 0) == 512u, "the arm alone: sixth frame after the start");
    check(!arm_frame_targets(&s2, 512u, 0, 0), "the arm alone: seventh frame is free");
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

    /* Widescreen menus (S3): the band leaves a marked part alone when
     * the part is at a side, goes across, lies over the fill or has
     * bars across; an unmarked draw, a menu's map and a part in the
     * middle still take the band. */
    check(dk_ws_band_menu_exempt(NV2A_WIDE_HUD_LEFT), "a part at the left edge is left alone");
    check(dk_ws_band_menu_exempt(NV2A_WIDE_HUD_RIGHT), "a part at the right edge is left alone");
    check(dk_ws_band_menu_exempt(NV2A_WIDE_HUD_LEFT_HALF), "a grid's left half is left alone");
    check(dk_ws_band_menu_exempt(NV2A_WIDE_HUD_RIGHT_HALF), "a grid's right half is left alone");
    check(dk_ws_band_menu_exempt(NV2A_WIDE_HUD_WHOLE), "the ticker is left alone");
    check(dk_ws_band_menu_exempt(NV2A_WIDE_HUD_ACROSS), "a part across is left alone");
    check(dk_ws_band_menu_exempt(NV2A_WIDE_HUD_OVER), "a part over the fill is left alone");
    check(dk_ws_band_menu_exempt(NV2A_WIDE_HUD_BARS), "a part whose bars go across is left alone");
    check(!dk_ws_band_menu_exempt(NV2A_WIDE_HUD_NONE), "an unmarked draw still takes the band");
    check(!dk_ws_band_menu_exempt(NV2A_WIDE_HUD_LINES), "a menu's map still takes the band");
    check(!dk_ws_band_menu_exempt(NV2A_WIDE_HUD_MIDDLE), "a part in the middle still takes the band");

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

/* ---- 3. the caller walk ---------------------------------------------------- */

#define CODE_LO 0x00010000u
#define CODE_HI 0x00030000u
#define STACK   0x00040000u

static uint8_t s_mem[0x50000];

static int mem_read(void *ctx, uint32_t va, void *out, uint32_t n)
{
    (void)ctx;
    if (va < CODE_LO || va + n > sizeof s_mem)
        return 0;
    memcpy(out, s_mem + va, n);
    return 1;
}

/* Places bytes so that they end exactly at ret; returns ret. */
static uint32_t put_call(uint32_t ret, const uint8_t *bytes, uint32_t n)
{
    memcpy(s_mem + ret - n, bytes, n);
    return ret;
}

static uint32_t put_e8(uint32_t ret, uint32_t target)
{
    uint32_t rel = target - ret;
    uint8_t b[5] = { 0xE8, (uint8_t)rel, (uint8_t)(rel >> 8), (uint8_t)(rel >> 16), (uint8_t)(rel >> 24) };
    return put_call(ret, b, 5);
}

static int kind_at(uint32_t ret, uint32_t *target)
{
    uint8_t b[7];
    memcpy(b, s_mem + ret - 7, 7);
    return wsc_call_before(b, ret, target);
}

static void test_forms(void)
{
    static const struct { uint8_t b[7]; uint32_t n; const char *what; } forms[] = {
        { { 0xFF, 0xD0 }, 2, "call eax" },
        { { 0xFF, 0x11 }, 2, "call [ecx]" },
        { { 0xFF, 0x50, 0x7C }, 3, "call [eax+0x7C]" },
        { { 0xFF, 0x14, 0x24 }, 3, "call [esp]" },
        { { 0xFF, 0x54, 0x24, 0x08 }, 4, "call [esp+8]" },
        { { 0xFF, 0x15, 0x10, 0x20, 0x01, 0x00 }, 6, "call [d32]" },
        { { 0xFF, 0x90, 0x00, 0x01, 0x00, 0x00 }, 6, "call [eax+d32]" },
        { { 0xFF, 0x14, 0x85, 0x00, 0x30, 0x02, 0x00 }, 7, "call [eax*4+d32]" },
        { { 0xFF, 0x94, 0x24, 0x00, 0x01, 0x00, 0x00 }, 7, "call [esp+d32]" },
    };
    unsigned i;
    uint32_t t = 0;

    for (i = 0; i < sizeof forms / sizeof forms[0]; i++) {
        uint32_t ret = 0x00012000u + i * 0x40u;
        char what[96];
        memset(s_mem + ret - 16, 0x90, 16);
        put_call(ret, forms[i].b, forms[i].n);
        snprintf(what, sizeof what, "%s not found", forms[i].what);
        check(kind_at(ret, &t) == WSC_CALL_INDIRECT, what);
        /* One byte further on, the same bytes end before the address. */
        memset(s_mem + ret - 16, 0x90, 16);
        put_call(ret - 1, forms[i].b, forms[i].n);
        s_mem[ret - 1] = 0x90;
        snprintf(what, sizeof what, "%s found one byte short of its end", forms[i].what);
        check(kind_at(ret, &t) == WSC_CALL_NONE, what);
    }
    /* Not calls: FF /4 (jmp), FF /6 (push), and plain code. */
    memset(s_mem + 0x00013000u - 16, 0x90, 16);
    put_call(0x00013000u, (const uint8_t[]){ 0xFF, 0xE0 }, 2);
    check(kind_at(0x00013000u, &t) == WSC_CALL_NONE, "jmp eax taken for a call");
    put_call(0x00013040u, (const uint8_t[]){ 0xFF, 0x35, 0, 0, 0, 0 }, 6);
    check(kind_at(0x00013040u, &t) == WSC_CALL_NONE, "push [d32] taken for a call");
    memset(s_mem + 0x00013080u - 16, 0x90, 16);
    check(kind_at(0x00013080u, &t) == WSC_CALL_NONE, "nops taken for a call");
    put_e8(0x00013100u, 0x00011F00u);
    check(kind_at(0x00013100u, &t) == WSC_CALL_DIRECT && t == 0x00011F00u, "E8 target read");
}

static void test_chain(void)
{
    uint32_t chain[6], words[16];
    uint32_t r0, r1, r2, stale, h1, h2;
    int n, i;

    memset(s_mem, 0x90, sizeof s_mem);
    /* SetCamera reached through a vtable from inside function A
     * (0x14000..), which B (0x18000..) called directly, which C called
     * through a pointer. */
    r0 = put_call(0x00014123u, (const uint8_t[]){ 0xFF, 0x50, 0x7C }, 3);
    r1 = put_e8(0x00018456u, 0x00014000u);
    r2 = put_call(0x0001C789u, (const uint8_t[]){ 0xFF, 0x15, 0, 0x20, 0x01, 0 }, 6);
    /* A finished call's return word: E8 to 0x00020000, which holds none of
     * the frames above. */
    stale = put_e8(0x00016000u, 0x00020000u);
    words[0] = r0;
    words[1] = 0x00000005u;         /* an argument */
    words[2] = stale;
    words[3] = 0x00015000u;         /* in the code range, not after a call */
    words[4] = r1;
    words[5] = 0x80001234u;         /* a heap pointer */
    words[6] = r2;
    for (i = 0; i < 7; i++)
        memcpy(s_mem + STACK + (uint32_t)i * 4u, &words[i], 4);
    memset(s_mem + STACK + 28, 0, 64);

    n = wsc_chain(mem_read, NULL, STACK, CODE_LO, CODE_HI, 23, chain, 6);
    check(n == 3, "chain length");
    check(n >= 1 && chain[0] == r0, "the vtable call into SetCamera");
    check(n >= 2 && chain[1] == r1, "the direct call into the function holding it");
    check(n >= 3 && chain[2] == r2, "the indirect call above that");

    /* max bounds the walk. */
    n = wsc_chain(mem_read, NULL, STACK, CODE_LO, CODE_HI, 23, chain, 2);
    check(n == 2 && chain[1] == r1, "the walk stops at max");

    /* An unmapped stack ends the walk at once. */
    n = wsc_chain(mem_read, NULL, 0x00001000u, CODE_LO, CODE_HI, 23, chain, 6);
    check(n == 0, "an unmapped stack gave a chain");

    /* The chain hash tells chains apart, and is stable. */
    h1 = wsc_chain_hash((const uint32_t[]){ r0, r1, r2 }, 3);
    h2 = wsc_chain_hash((const uint32_t[]){ r0, r1 }, 2);
    check(h1 != h2, "a chain and its prefix hash alike");
    check(h1 == wsc_chain_hash((const uint32_t[]){ r0, r1, r2 }, 3), "the hash is not stable");
    check(wsc_chain_hash((const uint32_t[]){ r1, r0 }, 2) != h2, "order does not change the hash");
}

/* ---- 4. the producer-tag anchor ------------------------------------------ */

static void test_tag_anchor(void)
{
    /* 16:9 (s = 0.75): the full move is a quarter of the NDC span. */
    check(dk_ws_tag_anchor(1, 1, 0.75f) == 0.25f, "the boost icon anchors right");
    check(dk_ws_tag_anchor(3, 1, 0.75f) == 0.25f, "the lap count anchors right");
    check(dk_ws_tag_anchor(4, 1, 0.75f) == 0.25f, "the race position anchors right");
    check(dk_ws_tag_anchor(5, 1, 0.75f) == -0.25f, "the trick name anchors left");
    /* A narrower wide (s = 0.5) moves by the other half. */
    check(dk_ws_tag_anchor(3, 1, 0.5f) == 0.5f, "the lap count at s = 0.5");
    check(dk_ws_tag_anchor(5, 1, 0.5f) == -0.5f, "the trick name at s = 0.5");
    /* No tag, the framed picture's tag and an unknown tag never move. */
    check(dk_ws_tag_anchor(0, 1, 0.75f) == 0.0f, "an untagged draw moved");
    check(dk_ws_tag_anchor(2, 1, 0.75f) == 0.0f, "the framed picture moved");
    check(dk_ws_tag_anchor(9, 1, 0.75f) == 0.0f, "an unknown tag moved");
    /* The latch off, no tag moves: 4:3 behaviour is bit-identical. */
    check(dk_ws_tag_anchor(1, 0, 0.75f) == 0.0f, "the boost icon moved with the latch off");
    check(dk_ws_tag_anchor(3, 0, 0.75f) == 0.0f, "the lap count moved with the latch off");
    check(dk_ws_tag_anchor(5, 0, 0.75f) == 0.0f, "the trick name moved with the latch off");
    /* Not a genuinely wide squeeze: 4:3 itself and the ends of the range. */
    check(dk_ws_tag_anchor(3, 1, 1.0f) == 0.0f, "the lap count moved at 4:3");
    check(dk_ws_tag_anchor(5, 1, 1.0f) == 0.0f, "the trick name moved at 4:3");
    check(dk_ws_tag_anchor(3, 1, 0.2f) == 0.0f, "the lap count moved at the range's low end");
    check(dk_ws_tag_anchor(3, 1, 0.9999f) == 0.0f, "the lap count moved at the range's high end");
}

int main(void)
{
    test_boost();
    test_boost_arm();
    test_band();
    test_forms();
    test_chain();
    test_tag_anchor();
    if (s_failures) {
        printf("ws_43: %d failures\n", s_failures);
        return 1;
    }
    printf("ws_43: all cases pass\n");
    return 0;
}
