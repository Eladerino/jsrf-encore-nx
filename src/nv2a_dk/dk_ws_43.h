/*
 * dk_ws_43.h -- true wide's rule for when a 128x128 or 512x512 render target
 * belongs to the boost. Pure, so tests/ws_43 runs it on a host; nv2a_dk.c
 * calls it from ws_fx_target and ws_squeeze_set.
 *
 * The boost's targets. While boosting, the game renders the scene into a
 * 512x512 and a 128x128 target and pastes the small one back over the frame
 * as the heat haze (stage 1 sampling a 128x128 target with bump mode 6).
 * True wide squeezes what is rendered into those targets as it squeezes the
 * frame, so the paste lines up. But a target's size alone does not say it
 * is the boost's: the graffiti editor draws its canvas into targets of the
 * same sizes (ReJet, by Rossybergg, met the same clash), and a squeezed
 * canvas is a wrong canvas. The editor never runs during a boost, so a
 * target counts as the boost's only while the haze paste has been seen
 * within the last DK_WS_BOOST_FRAMES frames. A boost's first frame renders
 * its targets before its haze, so that one frame of targets stays
 * unsqueezed: one frame of misplaced haze is the price of never touching
 * the canvas.
 *
 * The pastes back follow the targets. A boost's blur copy (stage 0, a
 * 512x512 target, mode 1) stays full width because its target already
 * holds the squeezed picture. A 512 target left unsqueezed holds a 4:3
 * picture, so its flat paste is squeezed like any other 2D, which puts the
 * editor's canvas inside the 4:3 picture instead of stretched across the
 * wide frame.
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

/* RECOMP_WS_FX_BOOST: on unless the value starts with 0. */
static inline int dk_ws_on_from_env(const char *v)
{
    return !(v && v[0] == '0');
}

#endif
