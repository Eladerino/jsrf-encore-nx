/*
 * PRECISE DEPTH's arithmetic (src/nv2a_dk/dk_zrev.h), run on the host.
 *
 * The GPU's single-precision steps are imitated with float arithmetic and no
 * contraction (run.py builds with -ffp-contract=off), so a sum is rounded
 * where the shader rounds it. Four groups:
 *   1. the depth function, clear values and polygon offset turned round;
 *   2. the fixed-function uniforms: the unchanged shader's z formula, fed
 *      dk_zrev_ff's uniforms, gives R.p bit for bit, x/y/w untouched;
 *   3. the viewport flip deko3d programs for the other draws (near 1, far 0)
 *      and its error bound against a 24-bit step;
 *   4. the shimmer itself: a window 0.025 or 0.2 units in front of its wall
 *      (ReJet's SHIMMER.md measurements), and a layer 2 depth steps in front
 *      of another (its Garage icon), rasterised at sample points through each
 *      depth path; the window must win every sample with precise depth.
 */
#include "dk_zrev.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int g_fail, g_checks;

#define CHECK(cond, ...) do {                                   \
        g_checks++;                                             \
        if (!(cond)) {                                          \
            g_fail++;                                           \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);         \
            printf(__VA_ARGS__);                                \
            printf("\n");                                       \
        }                                                       \
    } while (0)

/* ---- 1. functions, clears, offset ------------------------------------ */

/* GL's comparison semantics for the NV2A values 0x200-0x207. */
static int passes(uint32_t f, double frag, double stored)
{
    switch (f) {
    case 0x200: return 0;
    case 0x201: return frag <  stored;
    case 0x202: return frag == stored;
    case 0x203: return frag <= stored;
    case 0x204: return frag >  stored;
    case 0x205: return frag != stored;
    case 0x206: return frag >= stored;
    default:    return 1;
    }
}

static void test_functions(void)
{
    static const uint32_t want[8] = { 0x200, 0x204, 0x202, 0x206, 0x201, 0x205, 0x203, 0x207 };
    /* Depths with exact complements in double, so 1 - a is exact. */
    static const double z[] = { 0.0, 0.125, 0.25, 0.5, 0.5, 0.75, 0.9990234375, 1.0 };
    uint32_t f;
    unsigned i, j;
    for (f = 0x200; f <= 0x207; f++) {
        CHECK(dk_zrev_func(f) == want[f - 0x200], "func 0x%X -> 0x%X", f, dk_zrev_func(f));
        CHECK(dk_zrev_func(dk_zrev_func(f)) == f, "func 0x%X not an involution", f);
        /* The reversed test on 1 - z decides as the original on z. */
        for (i = 0; i < sizeof z / sizeof z[0]; i++)
            for (j = 0; j < sizeof z / sizeof z[0]; j++)
                CHECK(passes(f, z[i], z[j]) == passes(dk_zrev_func(f), 1.0 - z[i], 1.0 - z[j]),
                      "func 0x%X differs reversed at %g vs %g", f, z[i], z[j]);
    }
    CHECK(dk_zrev_func(0) == 0 && dk_zrev_func(0x1234) == 0x1234, "out-of-range values move");
}

static void test_clears(void)
{
    CHECK(dk_zrev_clear(0xFFFFFFu, 0xFFFFFFu) == 0.0f, "24-bit far clear not 0");
    CHECK(dk_zrev_clear(0, 0xFFFFFFu) == 1.0f, "24-bit near clear not 1");
    CHECK(dk_zrev_clear(0xFFFFu, 0xFFFFu) == 0.0f, "16-bit far clear not 0");
    CHECK(dk_zrev_clear(0, 0xFFFFu) == 1.0f, "16-bit near clear not 1");
    /* One step short of far is one step's worth, not rounded away to 0
     * (1 - z formed in single precision would have kept only that). */
    CHECK(fabs((double)dk_zrev_clear(0xFFFFFEu, 0xFFFFFFu) * 16777215.0 - 1.0) < 2e-7,
          "one step from far: %.9g", (double)dk_zrev_clear(0xFFFFFEu, 0xFFFFFFu));
    CHECK(fabs((double)dk_zrev_clear(0x800000u, 0xFFFFFFu) - (1.0 - 8388608.0 / 16777215.0)) < 1e-7,
          "mid clear");
}

static void test_bias(void)
{
    static const double z[] = { 0.0, 0.25, 0.5, 0.999, 1.0 };
    static const float units[] = { -4.0f, -1.0f, 0.0f, 2.0f, 256.0f };
    static const float slope[] = { -2.0f, -0.5f, 0.0f, 1.0f, 3.0f };
    const double r = 1.0 / 16777216.0, dzdx = 3e-6;
    unsigned i, j;
    for (i = 0; i < 5; i++)
        for (j = 0; j < 5; j++) {
            float u = units[j], s = slope[j], ur = u, sr = s;
            double moved, moved_rev;
            dk_zrev_bias(&ur, &sr);
            CHECK(ur == -u && sr == -s, "bias not negated");
            /* The offset moves a surface the same way on either buffer:
             * reversed depth plus the turned offset is 1 - (z + offset). */
            moved = z[i] + u * r + s * dzdx;
            moved_rev = (1.0 - z[i]) + ur * r + sr * dzdx;
            CHECK(fabs(moved_rev - (1.0 - moved)) < 1e-15, "offset sense at z %g", z[i]);
        }
}

/* ---- 2. the fixed-function uniforms ----------------------------------- */

/* nv2a_vs_fixed.glsl's position, step by step in single precision:
 * clip = u_m . p; w kept off 0; sw = clip.xyz + u_vpoff.xyz * w;
 * z = sw.z * u_surf.z (nv2a_clip), stored z/w after the GPU's divide. */
static void shader_clip(const float m[16], const float vpoff[4], const float surf[4],
                        const float p[4], float *cz, float *cw)
{
    float clip[4], w, swz;
    int i;
    for (i = 0; i < 4; i++) {
        float d = m[4 * i] * p[0];
        d = d + m[4 * i + 1] * p[1];
        d = d + m[4 * i + 2] * p[2];
        d = d + m[4 * i + 3] * p[3];
        clip[i] = d;
    }
    w = fabsf(clip[3]) < 1e-6f ? 1e-6f : clip[3];
    swz = clip[2] + vpoff[2] * w;
    *cz = swz * surf[2];
    *cw = w;
}

static float dot4(const float a[4], const float p[4])
{
    float d = a[0] * p[0];
    d = d + a[1] * p[1];
    d = d + a[2] * p[2];
    d = d + a[3] * p[3];
    return d;
}

/* A camera and the title's kind of projection: D3D's z = Q (z_v - n),
 * w = z_v, the viewport's z scale zmax folded in, built in single
 * precision as the title builds its matrices. rows[4][4] act on a column
 * position, as UboVsDraw.m does. */
typedef struct { double eye[3], fwd[3], right[3], up[3]; } Cam;

static void cam_make(Cam *c, const double eye[3], double yaw, double pitch)
{
    int i;
    for (i = 0; i < 3; i++) c->eye[i] = eye[i];
    c->fwd[0] = cos(pitch) * sin(yaw); c->fwd[1] = sin(pitch); c->fwd[2] = cos(pitch) * cos(yaw);
    c->right[0] = cos(yaw); c->right[1] = 0.0; c->right[2] = -sin(yaw);
    c->up[0] = c->fwd[1] * c->right[2] - c->fwd[2] * c->right[1];
    c->up[1] = c->fwd[2] * c->right[0] - c->fwd[0] * c->right[2];
    c->up[2] = c->fwd[0] * c->right[1] - c->fwd[1] * c->right[0];
}

static void composite(const Cam *c, double n, double f, double zmax, float m[16])
{
    float q = (float)(f / (f - n)), zs = (float)zmax, fx = 320.0f, fy = 320.0f;
    float vr[3][4];
    int i, k;
    const double *ax[3] = { c->right, c->up, c->fwd };
    for (i = 0; i < 3; i++) {
        float t = 0.0f;
        for (k = 0; k < 3; k++) {
            vr[i][k] = (float)ax[i][k];
            t = t - vr[i][k] * (float)c->eye[k];
        }
        vr[i][3] = t;
    }
    for (k = 0; k < 4; k++) {
        /* x, y: the 640x480 screen with its centre (D3D's viewport) */
        m[k]      = fx * vr[0][k] + 320.0f * vr[2][k];
        m[4 + k]  = -fy * vr[1][k] + 240.0f * vr[2][k];
        /* z: zmax * Q * (z_v - n w), w = z_v */
        m[8 + k]  = zs * q * vr[2][k] - (k == 3 ? zs * q * (float)n : 0.0f);
        m[12 + k] = vr[2][k];
    }
}

static void test_uniforms(void)
{
    static const double eye[3] = { 3092.0, 41.0, 2310.0 };
    const double zmax = 16777215.0, n = 1.0, f = 5000.0;
    Cam c;
    float m[16], mr[16], vpoff[4] = { 0.53125f, 0.53125f, 0.0f, 0.0f }, surf[4];
    float vpoff_r[4], surf_r[4], row[4];
    double worst = 0.0, worst_at = 0.0;
    int t, k;
    cam_make(&c, eye, 0.3, -0.05);
    composite(&c, n, f, zmax, m);
    surf[0] = 2.0f / 640.0f; surf[1] = 2.0f / 480.0f; surf[2] = 1.0f / (float)zmax; surf[3] = -1.0f;
    for (t = 0; t < 2; t++) {
        if (t == 1) vpoff[2] = 1234.5f;     /* a z offset folds in too */
        memcpy(mr, m, sizeof m);
        memcpy(vpoff_r, vpoff, sizeof vpoff);
        memcpy(surf_r, surf, sizeof surf);
        dk_zrev_ff(mr, vpoff_r, surf_r, zmax);
        dk_zrev_row(m + 8, m + 12, (double)vpoff[2], zmax, row);
        CHECK(!memcmp(mr, m, 8 * sizeof(float)) && !memcmp(mr + 12, m + 12, 4 * sizeof(float)),
              "x, y or w rows changed");
        CHECK(!memcmp(mr + 8, row, sizeof row), "z row is not dk_zrev_row's");
        CHECK(vpoff_r[0] == vpoff[0] && vpoff_r[1] == vpoff[1] && vpoff_r[2] == 0.0f,
              "viewport offset: only z goes to 0");
        CHECK(surf_r[0] == surf[0] && surf_r[1] == surf[1] && surf_r[2] == 1.0f
              && surf_r[3] == surf[3], "u_surf: only z goes to 1");
        for (k = 0; k < 200; k++) {
            /* points 10 to 4900 units out along the view, off-axis */
            double d = 10.0 + 24.5 * k, a = 0.002 * (k % 17) - 0.016;
            double ref = 0.0, pw = 0.0, err, grad;
            float p[4], cz, cw, czr, cwr;
            int i;
            for (i = 0; i < 3; i++)
                p[i] = (float)(eye[i] + d * c.fwd[i] + d * a * c.right[i]);
            p[3] = 1.0f;
            shader_clip(m, vpoff, surf, p, &cz, &cw);
            shader_clip(mr, vpoff_r, surf_r, p, &czr, &cwr);
            CHECK(cwr == cw, "w changed");
            /* bit for bit what one dot product with R gives */
            CHECK(czr == dot4(row, p), "shader z is not R.p at %g", d);
            /* (1 - z) w with the title's own rows, unrounded: the fold may
             * add only its own rounding to it. Divided by the shader's w
             * (whose single-precision error is the title's, on either
             * buffer) and turned into distance by the depth's slope there,
             * that error must stay far below the gaps it has to resolve. */
            for (i = 0; i < 4; i++) {
                ref += ((zmax - (double)vpoff[2]) * (double)m[12 + i] - (double)m[8 + i])
                       / zmax * (double)p[i];
                pw += (double)m[12 + i] * (double)p[i];
            }
            grad = n * f / ((f - n) * pw * pw);
            err = fabs((double)czr - ref) / fabs((double)cwr) / grad;
            if (err > worst) { worst = err; worst_at = d; }
            CHECK(err <= 0.005, "fold error %.3g units at %g", err, d);
        }
    }
    printf("  folded row: worst error %.2g units of distance (at %.0f); a 24-bit step is %.2f units"
           " at 3000\n", worst, worst_at, (f - n) * 3000.0 * 3000.0 / (n * f) / 16777215.0);
}

/* ---- 3. the viewport flip --------------------------------------------- */

static void test_viewport(void)
{
    float n, f;
    /* deko3d (dkCmdBufSetViewports, depth 0..1): scale far - near, offset
     * near, and the hardware range min..max of the two. */
    float scale, offset, lo, hi;
    uint32_t bits;
    double worst = 0.0;
    dk_zrev_range(0, &n, &f);
    CHECK(n == 0.0f && f == 1.0f, "plain range");
    dk_zrev_range(1, &n, &f);
    CHECK(n == 1.0f && f == 0.0f, "flipped range");
    scale = f - n; offset = n;
    lo = scale >= 0 ? n : f; hi = scale >= 0 ? f : n;
    CHECK(lo == 0.0f && hi == 1.0f, "the clamp range stays 0..1");
    CHECK(dk_zrev_vp_flip(0) && !dk_zrev_vp_flip(1) && dk_zrev_vp_flip(2),
          "only fixed-function draws skip the viewport flip");
    /* Every float in [0.5, 1] flips exactly (Sterbenz); below, within half
     * a step of [0.5, 1), under a 24-bit step. */
    for (bits = 0x3F000000u; bits <= 0x3F800000u; bits += 37) {
        float z, zw;
        memcpy(&z, &bits, 4);
        zw = z * scale + offset;
        CHECK((double)zw == 1.0 - (double)z, "flip not exact at %.9g", (double)z);
    }
    for (bits = 0x30000000u; bits < 0x3F000000u; bits += 4099) {
        float z, zw;
        double e;
        memcpy(&z, &bits, 4);
        zw = z * scale + offset;
        e = fabs((double)zw - (1.0 - (double)z));
        if (e > worst) worst = e;
    }
    CHECK(worst <= 0.5 / 16777216.0 + 1e-18, "flip error %.3g over half a step", worst);
}

/* ---- 4. the shimmer ----------------------------------------------------- */

typedef struct { float sx, sy, z; } SVert;

/* The rasteriser's plane: depth at (x, y) from the triangle's three
 * vertices, its coefficients and the evaluation in single precision. */
static int tri_depth(const SVert v[3], double x, double y, float *z)
{
    double det = ((double)v[1].sx - v[0].sx) * ((double)v[2].sy - v[0].sy)
               - ((double)v[2].sx - v[0].sx) * ((double)v[1].sy - v[0].sy);
    double l1, l2;
    float dz1, dz2;
    if (fabs(det) < 1e-12)
        return 0;
    l1 = ((x - v[0].sx) * ((double)v[2].sy - v[0].sy) - ((double)v[2].sx - v[0].sx) * (y - v[0].sy)) / det;
    l2 = (((double)v[1].sx - v[0].sx) * (y - v[0].sy) - (x - v[0].sx) * ((double)v[1].sy - v[0].sy)) / det;
    if (l1 < 0.0 || l2 < 0.0 || l1 + l2 > 1.0)
        return 0;
    dz1 = v[1].z - v[0].z;
    dz2 = v[2].z - v[0].z;
    *z = v[0].z + (float)l1 * dz1 + (float)l2 * dz2;
    return 1;
}

enum { PATH_Z24, PATH_FLIP, PATH_REV, PATH_N };
static const char *k_path[PATH_N] = { "24-bit", "viewport flip only", "precise (folded row)" };

/* One vertex through a path: screen x, y and the depth the buffer gets,
 * before the rasteriser's interpolation. */
static SVert vert(int path, const float m[16], const float mr[16], const float p[4], double zmax)
{
    SVert v;
    float vpoff[4] = { 0.53125f, 0.53125f, 0.0f, 0.0f };
    float surf[4] = { 2.0f / 640.0f, 2.0f / 480.0f, 1.0f / (float)zmax, -1.0f };
    float surf_r[4] = { 2.0f / 640.0f, 2.0f / 480.0f, 1.0f, -1.0f }, vpoff_r[4] = { 0.53125f, 0.53125f, 0.0f, 0.0f };
    float cx = dot4(m, p), cy = dot4(m + 4, p), cz, cw;
    if (path == PATH_REV) {
        shader_clip(mr, vpoff_r, surf_r, p, &cz, &cw);
        v.z = cz / cw;
    } else {
        shader_clip(m, vpoff, surf, p, &cz, &cw);
        v.z = cz / cw;
        if (path == PATH_FLIP)
            v.z = v.z * -1.0f + 1.0f;
    }
    v.sx = cx / cw;
    v.sy = cy / cw;
    return v;
}

/* Fraction of samples where the window, drawn after its wall, loses it. */
static double lost_share(int path, double dist, double gap, double yaw, int *samples)
{
    static const double eye[3] = { 3092.0, 41.0, 2310.0 };
    const double zmax = 16777215.0;
    Cam c;
    float m[16], mr[16], vp_r[4] = { 0, 0, 0, 0 }, sf_r[4] = { 0, 0, 0, 0 };
    double centre[3], size = dist * 0.12;
    SVert wall[2][3], win[2][3];
    int lost = 0, n = 0, i, k, ix, iy;
    cam_make(&c, eye, yaw, -0.02);
    composite(&c, 1.0, 5000.0, zmax, m);
    memcpy(mr, m, sizeof m);
    sf_r[2] = 1.0f / (float)zmax;
    dk_zrev_ff(mr, vp_r, sf_r, zmax);
    /* A wall facing the camera, square to the original view direction (so
     * the camera's yaw turns it to a slant), and the window over it,
     * nearer by gap along the wall's normal, cut into other triangles. */
    for (k = 0; k < 3; k++)
        centre[k] = eye[k] + dist * c.fwd[k];
    {
        Cam w0;
        double nrm[3], ra[3], ua[3];
        cam_make(&w0, eye, 0.3, -0.02);
        for (k = 0; k < 3; k++) { nrm[k] = -w0.fwd[k]; ra[k] = w0.right[k]; ua[k] = w0.up[k]; }
        for (i = 0; i < 2; i++) {
            /* two triangles each, split on opposite diagonals */
            static const double wq[2][3][2] = { { { -1, -1 }, { 1, -1 }, { 1, 1 } },
                                                { { -1, -1 }, { 1, 1 }, { -1, 1 } } };
            static const double nq[2][3][2] = { { { -0.8, -0.7 }, { 0.7, -0.8 }, { -0.75, 0.8 } },
                                                { { 0.7, -0.8 }, { 0.8, 0.75 }, { -0.75, 0.8 } } };
            int j;
            for (j = 0; j < 3; j++) {
                float pw[4], pn[4];
                for (k = 0; k < 3; k++) {
                    pw[k] = (float)(centre[k] + size * (wq[i][j][0] * ra[k] + wq[i][j][1] * ua[k]));
                    pn[k] = (float)(centre[k] + size * (nq[i][j][0] * ra[k] + nq[i][j][1] * ua[k])
                                    + gap * nrm[k]);
                }
                pw[3] = pn[3] = 1.0f;
                wall[i][j] = vert(path, m, mr, pw, zmax);
                win[i][j] = vert(path, m, mr, pn, zmax);
            }
        }
    }
    for (iy = 0; iy < 64; iy++)
        for (ix = 0; ix < 64; ix++) {
            double x = 288.0 + ix + 0.5, y = 208.0 + iy + 0.5;
            float zw = 0, zn = 0;
            int hw = tri_depth(wall[0], x, y, &zw) || tri_depth(wall[1], x, y, &zw);
            int hn = tri_depth(win[0], x, y, &zn) || tri_depth(win[1], x, y, &zn);
            if (!hw || !hn)
                continue;
            n++;
            if (path == PATH_Z24) {
                /* the 24-bit buffer: nearest step, LEQUAL */
                double qw = floor((double)zw * 16777215.0 + 0.5);
                double qn = floor((double)zn * 16777215.0 + 0.5);
                lost += !(qn <= qw);
            } else {
                /* float buffer holding 1 - z: GEQUAL */
                lost += !(zn >= zw);
            }
        }
    *samples = n;
    return n ? (double)lost / n : 0.0;
}

static void test_shimmer(void)
{
    static const double gaps[] = { 0.025, 0.2 };
    static const double dists[] = { 300.0, 1000.0, 2000.0, 3000.0 };
    unsigned g, d;
    int path;
    double z24_worst = 0.0;
    for (g = 0; g < 2; g++)
        for (d = 0; d < 4; d++) {
            double share[PATH_N] = { 0, 0, 0 };
            int samples = 0, frame;
            for (path = 0; path < PATH_N; path++) {
                /* a camera turning a little each frame, as in play */
                double worst = 0.0;
                for (frame = 0; frame < 8; frame++) {
                    int s;
                    double l = lost_share(path, dists[d], gaps[g], 0.3 + 0.004 * frame, &s);
                    if (l > worst) worst = l;
                    samples = s;
                }
                share[path] = worst;
            }
            printf("  window %.3f in front at %4.0f units (%d samples): lost %5.1f%% 24-bit,"
                   " %5.1f%% %s, %5.1f%% %s\n", gaps[g], dists[d], samples,
                   100.0 * share[PATH_Z24], 100.0 * share[PATH_FLIP], k_path[PATH_FLIP],
                   100.0 * share[PATH_REV], k_path[PATH_REV]);
            CHECK(samples > 500, "too few samples (%d) at %g", samples, dists[d]);
            CHECK(share[PATH_REV] == 0.0, "precise depth lost %.2f%% of a window %g in front at %g",
                  100.0 * share[PATH_REV], gaps[g], dists[d]);
            if (dists[d] >= 2000.0 && share[PATH_Z24] > z24_worst)
                z24_worst = share[PATH_Z24];
        }
    /* The model has to show the fault it is for: the 24-bit buffer loses
     * windows far out, or a pass above would prove nothing. */
    CHECK(z24_worst > 0.05, "the 24-bit model shows no shimmer (worst %.1f%%)", 100.0 * z24_worst);
}

/* Flat layers a step or two apart (ReJet's Garage icon sits under 2 steps
 * in front of its tile), through the program path: the program writes
 * screen z (0..zmax) as a float, which in the far half keeps whole steps
 * only; the shader scales it by 1/zmax (u_surf.z) and the viewport flips
 * it. This guards the flip, not the icon: the float buffer must add no loss
 * of its own at the program's precision. Whether the icon holds on the
 * console is for a run to show. */
static void test_two_steps(void)
{
    static const double gaps[] = { 1.0, 1.5, 2.0 };
    static const float bary[4][2] = { { 0.333333f, 0.333333f }, { 0.1f, 0.2f },
                                      { 0.6f, 0.15f }, { 0.25f, 0.7f } };
    const double zmax = 16777215.0;
    unsigned g;
    for (g = 0; g < 3; g++) {
        int lost_flip = 0, lost_z24 = 0, n = 0, t, b;
        for (t = 0; t < 4000; t++) {
            /* a base depth in the far half, where a float keeps whole
             * steps at the 0..zmax scale, and a tilted layer */
            double base = 0.55 + 0.0001 * t;
            double tilt = ((t * 7919) % 1000 - 500) * 1.3e-9;
            float zt[3], zi[3];
            int k;
            for (k = 0; k < 3; k++) {
                double z = base + tilt * k + 0.37e-9 * ((t * 31 + k * 17) % 11);
                float st = (float)(z * zmax), si = (float)(z * zmax - gaps[g]);
                zt[k] = st * (float)(1.0 / zmax);
                zi[k] = si * (float)(1.0 / zmax);
            }
            for (b = 0; b < 4; b++) {
                float wt = zt[0] + bary[b][0] * (zt[1] - zt[0]) + bary[b][1] * (zt[2] - zt[0]);
                float wi = zi[0] + bary[b][0] * (zi[1] - zi[0]) + bary[b][1] * (zi[2] - zi[0]);
                double qt = floor((double)wt * 16777215.0 + 0.5);
                double qi = floor((double)wi * 16777215.0 + 0.5);
                float rt = wt * -1.0f + 1.0f, ri = wi * -1.0f + 1.0f;
                n++;
                lost_z24 += !(qi <= qt);
                lost_flip += !(ri >= rt);
            }
        }
        printf("  layer %.1f steps in front, program path (%d samples): lost %d 24-bit, %d precise\n",
               gaps[g], n, lost_z24, lost_flip);
        CHECK(lost_flip <= lost_z24, "precise lost more than 24-bit at %.1f steps", gaps[g]);
        if (gaps[g] >= 2.0)
            CHECK(lost_flip == 0, "precise lost %d of %d at %.1f steps", lost_flip, n, gaps[g]);
    }
}

int main(void)
{
    test_functions();
    test_clears();
    test_bias();
    test_uniforms();
    test_viewport();
    test_shimmer();
    test_two_steps();
    if (g_fail) {
        printf("dk_precise_depth: %d of %d checks failed\n", g_fail, g_checks);
        return 1;
    }
    printf("dk_precise_depth: all cases pass (%d checks)\n", g_checks);
    return 0;
}
