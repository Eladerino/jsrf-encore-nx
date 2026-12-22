/*
 * dk_zrev.h -- PRECISE DEPTH's arithmetic (nv2a_dk.c, zrev_on): the depth
 * buffer holds 1 - z in 32-bit floating point instead of z in the console's
 * 24-bit fixed point. Pure functions, so a host test can run them
 * (tests/dk_precise_depth).
 *
 * Why. A 24-bit buffer has the same step everywhere, 1/16777215. The title's
 * projection (near about 1, far about 5000) bunches z up against 1 for
 * anything far away, so at 3000 units one step is several units of
 * distance. JSRF puts windows, signs and panels on their wall's plane or
 * 0.025 to 0.2 units in front of it, which at that range is a small fraction
 * of a step: both surfaces round to the same depth, and which one wins a
 * pixel changes as the camera moves (the shimmer; ReJet's SHIMMER.md, by
 * Rossybergg, measured these offsets and found the ties within 1 to 3 steps).
 *
 * A float has its finest steps near 0, and z has all of its range near 1.
 * Storing 1 - z puts the far end of the scene next to 0, where a float's
 * step shrinks with the value: about 1e-11 at the depths of a distant wall
 * instead of 6e-8. That only helps if 1 - z is never formed as "1 minus a
 * float close to 1" on the way, since that subtraction throws the precision
 * away again. So for fixed-function draws (the city's buildings and what is
 * painted on them) the reversed value is made in one dot product from a row
 * folded out of the composite matrix in double precision; the GL renderer
 * does the same (nv2a_gl.c, zrev_row). Vertex-program and pre-transformed
 * draws leave the vertex shaders as they are and have the viewport turn
 * their depth round instead (near 1, far 0), which is exact for z >= 0.5 and
 * no coarser than the 24-bit buffer below that.
 */
#ifndef DK_ZREV_H
#define DK_ZREV_H

#include <stdint.h>

/* The NV2A depth function (SET_DEPTH_FUNC, GL's 0x200-0x207) for reversed
 * depth: nearer is larger, so every ordering test turns round. NEVER,
 * EQUAL, NOTEQUAL and ALWAYS do not depend on the direction. */
static inline uint32_t dk_zrev_func(uint32_t f)
{
    switch (f) {
    case 0x201: return 0x204;           /* LESS    -> GREATER */
    case 0x203: return 0x206;           /* LEQUAL  -> GEQUAL  */
    case 0x204: return 0x201;           /* GREATER -> LESS    */
    case 0x206: return 0x203;           /* GEQUAL  -> LEQUAL  */
    default:    return f;
    }
}

/*
 * The fixed-function z row, folded for reversed depth.
 *
 * nv2a_vs_fixed.glsl makes clip z from the composite's z and w rows (m2,
 * m3) and the viewport offset: z_clip = (m2.p + vpoff_z * w) / zmax with
 * w = m3.p, so depth = z_clip / w. The reversed depth times w is then
 *
 *     (1 - depth) * w = ((zmax - vpoff_z) * m3.p - m2.p) / zmax
 *                     = R.p,  R = ((zmax - vpoff_z) * m3 - m2) / zmax
 *
 * R is worked out here in double from the title's single-precision rows.
 * At a distance m2 is nearly zmax * m3, and the difference that matters is a
 * few parts in ten thousand of either: taken on the GPU in single precision
 * it would keep only the leading bits of that difference.
 */
static inline void dk_zrev_row(const float m2[4], const float m3[4], double vpoff_z, double zmax,
                               float out[4])
{
    int k;
    for (k = 0; k < 4; k++)
        out[k] = (float)(((zmax - vpoff_z) * (double)m3[k] - (double)m2[k]) / zmax);
}

/*
 * A fixed-function draw's VsDraw uniforms, rewritten in place so the
 * unchanged shader yields the reversed depth: its z row becomes R, the
 * viewport's z offset 0 (already inside R) and 1/zmax 1 (likewise), so the
 * shader's (R.p + 0 * w) * 1 is R.p exactly. Rows are m[4 * row + col], as
 * UboVsDraw.m and the shader's u_m[] hold them; only z changes, x, y and w
 * stay the title's.
 */
static inline void dk_zrev_ff(float m[16], float vpoff[4], float surf[4], double zmax)
{
    float r[4];
    int k;
    dk_zrev_row(m + 8, m + 12, (double)vpoff[2], zmax, r);
    for (k = 0; k < 4; k++)
        m[8 + k] = r[k];
    vpoff[2] = 0.0f;
    surf[2] = 1.0f;
}

/* Which draws the viewport reverses: all but fixed-function ones
 * (Nv2aRawBatch.xform 1), whose uniforms carry the reversal instead. A
 * draw must never get both, or its depth is turned round twice. */
static inline int dk_zrev_vp_flip(uint32_t xform)
{
    return xform != 1;
}

/* The viewport's depth range: deko3d's z is near + (far - near) * z, so
 * near 1 and far 0 store 1 - z. deko3d gives the hardware's depth range
 * (and so the depth clamp) as min..max, 0..1 either way. */
static inline void dk_zrev_range(int flip, float *vp_near, float *vp_far)
{
    *vp_near = flip ? 1.0f : 0.0f;
    *vp_far  = flip ? 0.0f : 1.0f;
}

/* A depth clear: the title's z of zmax steps, kept as 1 - z. In double, so
 * the far plane's z = zmax clears to exactly 0. */
static inline float dk_zrev_clear(uint32_t z, uint32_t zmax)
{
    return (float)(1.0 - (double)z / (double)zmax);
}

/* Polygon offset: the rasterizer adds it to the stored depth, and the stored
 * depth is 1 - z, so both terms turn round to move a surface the same way.
 * On a float buffer the constant term's unit is a float step at the
 * primitive's own depth, not a 24-bit step: far smaller at a distance, but
 * so is everything it has to separate there. */
static inline void dk_zrev_bias(float *units, float *slope)
{
    *units = -*units;
    *slope = -*slope;
}

#endif
