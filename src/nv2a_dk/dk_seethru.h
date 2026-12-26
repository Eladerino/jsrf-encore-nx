/* The see-through fix's decisions (nv2a_dk.c's apply_state), as pure
 * functions of one draw's state, so they can be checked on a computer
 * (tests/seethru).
 *
 * The game draws a see-through surface (glass, water) in its own order,
 * blended, with depth writes on, so whatever it draws after it and
 * behind it fails the depth test there: the crowd behind a shop's
 * glass, a moving object behind water. The console does the same; this
 * goes beyond it. The mechanism -- split a depth-writing see-through
 * draw by its pixels' alpha, so only its opaque pixels write depth --
 * is spriteice/JSRF-PC's see-through fix, re-implemented here in
 * Encore's own code for the Deko3D renderer (credit: spriteice).
 *
 * What this renderer can honestly do today is the in-place half of
 * that mechanism: a split draw is drawn as the game draws it but with
 * depth writes off, so what is drawn after it and behind it shows
 * through it, over the surface's colour where the surface was drawn
 * first and under it where it was not. spriteice's held-back half --
 * the see-through pixels drawn again at the pass's end, tinted, in the
 * title's order -- needs a wrapper round the device that replays whole
 * draws (his Nv2aGfx wrapper); this backend records straight into a
 * deko3d command buffer and has no such wrapper, so the tint ordering
 * is not claimed here. The GL renderer is not wired either: it has no
 * equivalent single state point (its state lives in the kernel
 * backend's render-state struct and its own caches), so the mechanism
 * does not map onto it cleanly; this header is the DK renderer's.
 *
 * The keep-whole rules are his, narrowed to what this draw site can
 * prove from the register shadow alone:
 *   - no alpha test: kept whole. Such a draw writes depth where it is
 *     invisible on purpose (his census: the speed bar's cut).
 *   - an alpha function outside LESS/LEQUAL/GREATER/GEQUAL/ALWAYS:
 *     kept whole; the split's two halves are cut by that test.
 *   - a skinned draw: kept whole (his speed trail and crowd rule). The
 *     DK state point cannot see skinning -- it lives in the draw's
 *     program, not its render state -- so the caller passes -1
 *     (unknown) and this rule simply never fires from there; it is
 *     here, tested, for a caller that can prove it.
 *   - over the finished picture, or reading its own surface: kept
 *     whole (menus, fades, the title's logo). The DK site tracks
 *     neither today and passes 0; the rules are here for the same
 *     reason.
 * A draw that writes no depth is already safe (it hides nothing drawn
 * later), and one with no depth test hides nothing either. */
#ifndef DK_SEETHRU_H
#define DK_SEETHRU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Blend destination factors, as the title writes them (GL's codes). */
#define DK_SEE_ZERO 0x0000u

/* Alpha functions (GL's codes, 0x200 NEVER .. 0x207 ALWAYS). */
#define DK_SEE_AF_LESS   0x201u
#define DK_SEE_AF_EQUAL  0x202u
#define DK_SEE_AF_LEQUAL 0x203u
#define DK_SEE_AF_GREATER 0x204u
#define DK_SEE_AF_NOTEQUAL 0x205u
#define DK_SEE_AF_GEQUAL 0x206u
#define DK_SEE_AF_ALWAYS 0x207u

/* One draw's state, as the register shadow holds it. colour_mask is
 * the raw SET_COLOR_MASK word (0 taken as every channel, as the
 * hardware takes it). skinned: 1 skinned, 0 not, -1 unknown. */
typedef struct {
    int      blend_enable;
    uint32_t blend_dst;
    uint32_t colour_mask;
    int      depth_test;
    int      depth_write;
    int      alpha_test;
    uint32_t alpha_func;
    int      stencil_test;
    int      skinned;
    int      over_picture;
    int      reads_surface;
} DkSeeState;

enum { DK_SEE_KEEP = 0, DK_SEE_SPLIT = 1 };

/* See-through: blended onto what is behind it (a destination factor
 * other than ZERO), some colour written, and the depth test on. */
static inline int dk_seethru_is_see(const DkSeeState *s)
{
    uint32_t cm = s->colour_mask ? s->colour_mask : 0x01010101u;
    return s->blend_enable && s->blend_dst != DK_SEE_ZERO
        && (cm & 0x01010101u) != 0 && s->depth_test;
}

/* What to do with this draw while the fix is on: DK_SEE_SPLIT (draw it
 * with depth writes off) or DK_SEE_KEEP (as the game draws it). */
static inline int dk_seethru_decide(const DkSeeState *s, int fix_on)
{
    if (!fix_on) return DK_SEE_KEEP;
    if (!dk_seethru_is_see(s)) return DK_SEE_KEEP;
    if (!s->depth_write) return DK_SEE_KEEP;      /* hides nothing later */
    if (s->over_picture) return DK_SEE_KEEP;
    if (s->reads_surface) return DK_SEE_KEEP;
    if (!s->alpha_test) return DK_SEE_KEEP;       /* the speed bar's cut */
    if (s->skinned == 1) return DK_SEE_KEEP;      /* the trail, the crowd */
    switch (s->alpha_func) {
    case DK_SEE_AF_LESS: case DK_SEE_AF_LEQUAL:
    case DK_SEE_AF_GREATER: case DK_SEE_AF_GEQUAL:
    case DK_SEE_AF_ALWAYS:
        return DK_SEE_SPLIT;
    default:
        return DK_SEE_KEEP;
    }
}

#ifdef __cplusplus
}
#endif

#endif /* DK_SEETHRU_H */
