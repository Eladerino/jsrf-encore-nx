/* tests/fov -- D8's pure FOV scale maths (port/fov_scale.h),
 * driven without the game.
 *
 * scale: exactly 1.0 at the stock 75, the tan-half-angle ratios at
 *        60, 90 and 100, monotone over the whole row, clamped
 *        outside it.
 * apply: the device's tan and angle scaled; at 75 both come back
 *        exactly as they went in (the stock projection, bit for
 *        bit), a wider field of view widens the tan, a narrower
 *        one narrows it, and the angle follows the degree ratio.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "fov_scale.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    printf("  FAIL: %s (line %d)\n", #cond, __LINE__); fails++; } } while (0)
static int closed(double a, double b) { return fabs(a - b) < 1e-9; }

static void case_scale(void)
{
    int deg;
    double prev = 0.0;
    /* Exactly 1.0 at stock: no float drift. */
    CHECK(jsrf_fov_tan_scale(75) == 1.0);
    CHECK(jsrf_fov_angle_ratio(75) == 1.0);
    /* The tan-half-angle ratios (tan(deg/2) / tan(37.5 deg)). */
    CHECK(closed(jsrf_fov_tan_scale(60), 0.7524175198246205));
    CHECK(closed(jsrf_fov_tan_scale(90), 1.3032253728412055));
    CHECK(closed(jsrf_fov_tan_scale(100), 1.5531235200434357));
    /* The angle ratio is the plain degree ratio. */
    CHECK(closed(jsrf_fov_angle_ratio(60), 0.8));
    CHECK(closed(jsrf_fov_angle_ratio(90), 1.2));
    CHECK(closed(jsrf_fov_angle_ratio(100), 100.0 / 75.0));
    /* Monotone over the whole row, in both scales. */
    for (deg = FOV_MIN; deg <= FOV_MAX; deg++) {
        double s = jsrf_fov_tan_scale(deg);
        CHECK(s > prev);
        prev = s;
        CHECK(closed(jsrf_fov_angle_ratio(deg), deg / 75.0));
    }
    /* Clamped outside the row. */
    CHECK(jsrf_fov_clamp(0) == FOV_MIN);
    CHECK(jsrf_fov_clamp(200) == FOV_MAX);
    CHECK(jsrf_fov_tan_scale(0) == jsrf_fov_tan_scale(FOV_MIN));
    CHECK(jsrf_fov_tan_scale(200) == jsrf_fov_tan_scale(FOV_MAX));
    if (!fails) printf("scale: exactly 1 at 75, tan ratios at 60/90/100, monotone, clamped\n");
}

static void case_apply(void)
{
    /* Stock values, as SetCamera leaves them: the angle for 75
     * degrees (0x10000 to a turn) and tan(37.5 degrees). */
    const uint32_t angle75 = 0x10000u * 75u / 360u;
    const float tan75 = 0.76732699f;
    int deg;
    /* At 75 both come back exactly: the stock projection. */
    CHECK(jsrf_fov_scaled_tan(tan75, 75) == tan75);
    CHECK(jsrf_fov_scaled_angle(angle75, 75) == angle75);
    for (deg = FOV_MIN; deg <= FOV_MAX; deg++) {
        float t = jsrf_fov_scaled_tan(tan75, deg);
        uint32_t a = jsrf_fov_scaled_angle(angle75, deg);
        if (deg < 75) { CHECK(t < tan75); CHECK(a < angle75); }
        if (deg > 75) { CHECK(t > tan75); CHECK(a > angle75); }
        /* The scaled tan is tan(deg/2) again, to float accuracy. */
        CHECK(fabs((double)t - tan(deg * 3.14159265358979323846 / 360.0)) < 1e-6);
    }
    if (!fails) printf("apply: identity at 75 exactly, tan and angle follow the row\n");
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    if (!strcmp(argv[1], "scale")) case_scale();
    else if (!strcmp(argv[1], "apply")) case_apply();
    else return 2;
    return fails ? 1 : 0;
}
