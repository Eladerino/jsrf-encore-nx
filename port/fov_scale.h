/* fov_scale.h -- D8: the FIELD OF VIEW row's pure maths.
 *
 * The game's field of view is 75 degrees: the values the camera
 * presets carry at 0x2153AC and 0x2153D4. Other code may read those,
 * so they are never written. Instead the projection is scaled where
 * the camera is published (the sub_000A28B0 hook in
 * port/recomp_manual.c, which already sees the published eye): the
 * camera device's tan of half its view (device +0x54, the value
 * SetCamera derives from the angle and the projection build,
 * sub_00153EC0, multiplies from) is multiplied by the tan-half-angle
 * ratio of the chosen field of view to the stock one, and the angle
 * itself (device +0x48, in 0x10000-to-a-turn units) by the plain
 * degree ratio, so the culling build (sub_00153A90), which reads
 * both, culls against the view actually drawn. The scaled values are
 * put on after the game publishes and taken off before it next runs,
 * the published eye's own discipline (camwall_take_off), so the
 * game's camera work always sees its own stock values.
 *
 * At 75 the scale is exactly 1 and nothing is put on at all: the
 * stock projection, bit for bit.
 */
#ifndef JSRF_FOV_SCALE_H
#define JSRF_FOV_SCALE_H

#include <math.h>
#include <stdint.h>

#define FOV_MIN   60
#define FOV_MAX   100
#define FOV_STOCK 75

static inline int jsrf_fov_clamp(int deg)
{
    if (deg < FOV_MIN) return FOV_MIN;
    if (deg > FOV_MAX) return FOV_MAX;
    return deg;
}

/* tan(deg/2) / tan(75/2): what the projection's tan is multiplied
 * by. Exactly 1.0 at the stock 75 (special-cased, so no float
 * drift), and monotone in deg over the row's range. */
static inline double jsrf_fov_tan_scale(int deg)
{
    static const double kPi = 3.14159265358979323846;
    deg = jsrf_fov_clamp(deg);
    if (deg == FOV_STOCK) return 1.0;
    return tan(deg * (kPi / 360.0)) / tan(FOV_STOCK * (kPi / 360.0));
}

/* The device's angle field is linear in degrees (0x10000 to a
 * turn), so it scales by the plain ratio. Exactly 1.0 at 75. */
static inline double jsrf_fov_angle_ratio(int deg)
{
    deg = jsrf_fov_clamp(deg);
    if (deg == FOV_STOCK) return 1.0;
    return (double)deg / (double)FOV_STOCK;
}

/* The device's tan (+0x54) at the chosen field of view. At 75 the
 * value comes back exactly as it went in. */
static inline float jsrf_fov_scaled_tan(float tan_half, int deg)
{
    if (jsrf_fov_clamp(deg) == FOV_STOCK) return tan_half;
    return (float)(tan_half * jsrf_fov_tan_scale(deg));
}

/* The device's angle (+0x48) at the chosen field of view. At 75
 * the value comes back exactly as it went in. */
static inline uint32_t jsrf_fov_scaled_angle(uint32_t angle, int deg)
{
    if (jsrf_fov_clamp(deg) == FOV_STOCK) return angle;
    return (uint32_t)(angle * jsrf_fov_angle_ratio(deg) + 0.5);
}

/* ---- the runtime (port/recomp_manual.c) ------------------------- */
#ifdef __cplusplus
extern "C" {
#endif
/* The live value in degrees (75 until pushed; RECOMP_FOV seeds it).
 * No row pushes it since 0.7.0 (port/recomp_manual.c says why). */
void encore_fov_set(int deg);
int  encore_fov_value(void);
#ifdef __cplusplus
}
#endif

#endif /* JSRF_FOV_SCALE_H */
