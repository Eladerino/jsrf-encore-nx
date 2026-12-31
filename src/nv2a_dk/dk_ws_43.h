/*
 * dk_ws_43.h -- true wide's rules for what is not the widened world: when a
 * 128x128 or 512x512 render target belongs to the boost, and when a squeezed
 * 2D draw is cut to the 4:3 band. Pure, so tests/ws_43 runs them on a host;
 * nv2a_dk.c calls them from ws_fx_target, ws_squeeze_set and ws_band_apply.
 *
 * The boost's targets. While boosting, the game renders the scene into a
 * 512x512 and a 128x128 target and pastes the small one back over the frame
 * as the heat haze (stage 1 sampling a 128x128 target with bump mode 6).
 * True wide squeezes what is rendered into those targets as it squeezes the
 * frame, so the paste lines up. But a target's size alone does not say it
 * is the boost's: the graffiti editor draws its canvas into targets of the
 * same sizes (ReJet, by Rossybergg, met the same clash), and a squeezed
 * canvas is a wrong canvas. The editor never runs during a boost, so a
 * target counts as the boost's only while a boost is live, and a boost
 * is live two ways: the haze paste was seen within the last
 * DK_WS_BOOST_FRAMES frames, or the boost's start was seen within the
 * last DK_WS_BOOST_ARM_FRAMES frames. The start is the port's own
 * watch of the game's boost timer (xbox_boost_starts, in
 * recomp_manual.c): it lands when a boost begins, before that boost's
 * first frame is drawn, so the first frame's targets -- rendered
 * before its haze -- count as the boost's too. Before the arm, that
 * one frame stayed unsqueezed and showed as a split second of 4:3 at
 * boost start (issue #81). The arm cannot reach the canvas either: it
 * is set only by a boost actually beginning, it lasts a handful of
 * frames, and the editor never runs while a boost is live.
 *
 * The pastes back follow the targets. A boost's blur copy (stage 0, a
 * 512x512 target, mode 1) stays full width because its target already
 * holds the squeezed picture. A 512 target left unsqueezed holds a 4:3
 * picture, so its flat paste is squeezed like any other 2D, which puts the
 * editor's canvas inside the 4:3 picture instead of stretched across the
 * wide frame.
 *
 * The 4:3 band. A squeezed 2D draw keeps the 4:3 picture's proportions in
 * the middle of the wide frame. Whatever its author parked just past the
 * 4:3 edges (a menu's hidden pieces, a banner waiting to slide in) then
 * lands in the wide frame's sides, which on the console were off screen.
 * Such a draw is cut to the band the 4:3 picture fills, but only when its
 * clip spans the whole width: a narrower clip is already squeezed with the
 * draw (surface_scissor). Never for a draw true wide keeps full width
 * (k = 1: a fade, a backdrop), the tagged boost icon, or the HUD the port
 * moves out to the edges on purpose (ws_hud: set by the port's marker at
 * each edge move, and held to the flip, so it also covers the sprite quads
 * that are moved when queued and drawn later, outside any scope).
 *
 * The producer-tag anchor. A direct-draw HUD scope's offset injection
 * is rewritten by the guest's own transform setup, so the port tags
 * those draws in stream order instead and the renderer moves them:
 * the boost icon first, then the VS lap count, race position and
 * trick name (issue #82). dk_ws_tag_anchor below is the move.
 */
#ifndef DK_WS_43_H
#define DK_WS_43_H

#include <stdint.h>

/* Frames after the last haze paste during which a target is still the
 * boost's. Two, so a haze pasted every other frame keeps its targets. */
#define DK_WS_BOOST_FRAMES 2u

/* The haze paste: a draw on the 640x480 screen whose stage 1 samples a
 * 128x128 render target with bump mode 6. */
static inline int dk_ws_haze_sig(int screen, int rt1, uint32_t w1, uint32_t h1, uint32_t mode1)
{
    return screen && rt1 && w1 == 128u && h1 == 128u && mode1 == 6u;
}

/* A boost is live: the haze was seen (seen != 0) at frame last, at most
 * DK_WS_BOOST_FRAMES before now. Unsigned, so a wrapped frame counter still
 * compares. */
static inline int dk_ws_boost_live(uint32_t now, uint32_t last, int seen)
{
    return seen && now - last <= DK_WS_BOOST_FRAMES;
}

/* Frames after a boost's start during which a target counts as the
 * boost's on the start's word alone, until the first haze paste
 * lands and the rule above takes over. Long enough to cover the
 * boost's first frame and the renderer noticing the start; a boost
 * runs far longer, and the graffiti editor never runs during one,
 * so the arm cannot reach the canvas. */
#define DK_WS_BOOST_ARM_FRAMES 6u

/* A boost is armed: its start was seen (seen != 0) at frame arm, at
 * most DK_WS_BOOST_ARM_FRAMES before now. Unsigned, like the haze
 * rule, so a wrapped frame counter still compares. */
static inline int dk_ws_boost_armed(uint32_t now, uint32_t arm, int seen)
{
    return seen && now - arm <= DK_WS_BOOST_ARM_FRAMES;
}

/* The boost target a w x h surface is (128 or 512), or 0. fx_full is
 * RECOMP_WS_FX_FULL; live is dk_ws_boost_live, or 1 when
 * RECOMP_WS_FX_BOOST=0 brings back the size-only rule. */
static inline uint32_t dk_ws_fx_size(uint32_t w, uint32_t h, int fx_full, int live)
{
    if (!fx_full || !live)
        return 0;
    return (w == 128u && h == 128u) || (w == 512u && h == 512u) ? w : 0;
}

/* The blur-copy keep rule: a flat, untagged draw on the screen sampling a
 * 512x512 target with mode 1 at stage 0, kept full width only while that
 * target is the boost's (live as for dk_ws_fx_size). */
static inline int dk_ws_blur_keep(int fx_full, int live, uint32_t ws_tag, int flat, int rt0,
                                  uint32_t w0, uint32_t h0, uint32_t mode0)
{
    return fx_full && live && !ws_tag && flat && rt0 && w0 == 512u && h0 == 512u && mode0 == 1u;
}

/* RECOMP_WS_CLIP43 and RECOMP_WS_FX_BOOST: unset (or empty) they follow the
 * widescreen menus setting (menus), so true wide alone draws as it did
 * before either rule; set, on unless the value starts with 0. */
static inline int dk_ws_on_from_env(const char *v, int menus)
{
    return v && v[0] ? v[0] != '0' : menus != 0;
}

/* Whether a draw is cut to the band: on (RECOMP_WS_CLIP43), on the 640x480
 * screen, flat, squeezed (k below 1 after the keep rules), its clip the
 * whole width, not the tagged boost icon, no HUD marker yet this frame. */
static inline int dk_ws_band_wanted(int on, int screen, int flat, float k, int clip_full,
                                    uint32_t ws_tag, uint32_t ws_hud)
{
    return on && screen && flat && k > 0.2f && k < 0.9999f && clip_full && !ws_tag && !ws_hud;
}

/* Widescreen menus: a part the game side moved to a side, one that goes
 * across the whole width, one over a filled frame's sides or one whose
 * bars go across already has its own scissor (surface_scissor), so the
 * band leaves it alone -- the band would cut the piece of it that
 * reached the edge. menu_side is nv2a_wide.h's NV2A_WIDE_HUD_* value:
 * LEFT -1, RIGHT 1, ACROSS 2, WHOLE 3, LEFT_HALF 4, RIGHT_HALF 5,
 * OVER 7, BARS 8. NONE (0), LINES (10) and MIDDLE (11) are not exempt:
 * an unmarked draw and those two parts still take the band. FILL (6)
 * and STRIP (9) are the frame's marks, never a part's side here. */
static inline int dk_ws_band_menu_exempt(int menu_side)
{
    return menu_side == -1 || menu_side == 1 || menu_side == 2
        || menu_side == 3 || menu_side == 4 || menu_side == 5
        || menu_side == 7 || menu_side == 8;
}

/* The band in surface pixels: where the 4:3 edges 0 and width land under
 * the squeeze about the middle (x' = c + (x - c) k, c = width / 2). Rounded
 * outward, so the cut never eats into the picture it frames. */
static inline void dk_ws_band_x(float k, uint32_t width, uint32_t *x0, uint32_t *x1)
{
    float c = 0.5f * (float)width, half = c * k;
    float lo = c - half, hi = c + half;
    uint32_t h;
    if (lo < 0.0f) lo = 0.0f;
    if (hi > (float)width) hi = (float)width;
    *x0 = (uint32_t)lo;
    h = (uint32_t)hi;
    *x1 = (float)h < hi ? h + 1u : h;
    if (*x1 > width) *x1 = width;
}

/* A scissor [*x, *x + *w) narrowed to [b0, b1) in the same pixels. Returns
 * 0 and leaves it alone when nothing would be left, so the band never cuts
 * a draw to nothing. */
static inline int dk_ws_band_cut(uint32_t *x, uint32_t *w, uint32_t b0, uint32_t b1)
{
    uint32_t lo = *x, hi = *x + *w;
    if (b0 > lo) lo = b0;
    if (b1 < hi) hi = b1;
    if (hi <= lo)
        return 0;
    *x = lo;
    *w = hi - lo;
    return 1;
}

/* The producer-tag anchor's move: the x delta a tagged draw takes, in
 * the same terms the squeeze uses (the boost icon's 1 - s, +0.25 at
 * s = 0.75). Tags 1 (boost icon), 3 (VS lap count) and 4 (VS race
 * position) belong to the right edge, tag 5 (the trick name) to the
 * left; any other tag (0 none, 2 the GL framed picture) does not move.
 * The move needs the HUD latch on and a genuinely wide squeeze, the
 * boost icon's own conditions, so a 4:3 frame never moves a tagged
 * draw, and with the latch off the tag changes nothing. */
static inline float dk_ws_tag_anchor(uint32_t ws_tag, int hud_on, float s)
{
    if (!hud_on || s <= 0.2f || s >= 0.9999f)
        return 0.0f;
    if (ws_tag == 1u || ws_tag == 3u || ws_tag == 4u)
        return 1.0f - s;
    if (ws_tag == 5u)
        return -(1.0f - s);
    return 0.0f;
}

#endif
