/* Run with: python tests/rcam_sens/run.py
 *
 * The right-stick camera's shaping step: at the shipped defaults (both
 * inverts off, speed 100%) the turn is today's, bit for bit; each invert
 * flips only its own axis; the speed scales both steps; a centred stick
 * never turns. The reference values below are the pre-change integration
 * from rcam_apply, written out in the test so the comparison is against
 * the shipped behaviour, not against the new code's own arithmetic.
 */
static int checks, fails;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) fails++;
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
}

static float ref_yaw(float rx, float dt)   { return RCAM_CURVE(rx) * RCAM_YAW * dt; }
static float ref_pitch(float ry, float dt) { return RCAM_CURVE(ry) * RCAM_PITCH * dt; }

int main(void)
{
    static const float sticks[] = { -1.0f, -0.75f, -0.5f, -0.3f, -0.21f, 0.0f,
                                     0.21f, 0.3f, 0.5f, 0.75f, 1.0f };
    static const float dts[] = { 1.0f / 60.0f, 2.0f / 60.0f, 6.0f / 60.0f };
    unsigned i, j, k;
    int ok;

    /* Defaults reproduce today, bit for bit, over the whole grid. */
    ok = 1;
    for (i = 0; i < sizeof sticks / sizeof sticks[0]; i++)
        for (j = 0; j < sizeof sticks / sizeof sticks[0]; j++)
            for (k = 0; k < sizeof dts / sizeof dts[0]; k++) {
                float ys, ps;
                rcam_shape(sticks[i], sticks[j], 0, 0, 100, dts[k], &ys, &ps);
                if (ys != ref_yaw(sticks[i], dts[k])) ok = 0;
                if (ps != ref_pitch(sticks[j], dts[k])) ok = 0;
            }
    check(ok, "defaults (off, off, 100%): yaw and pitch steps bit-identical to the shipped integration");

    /* Invert X flips only the yaw step, exactly. */
    ok = 1;
    for (i = 0; i < sizeof sticks / sizeof sticks[0]; i++)
        for (j = 0; j < sizeof sticks / sizeof sticks[0]; j++) {
            float ys, ps;
            rcam_shape(sticks[i], sticks[j], 1, 0, 100, dts[0], &ys, &ps);
            if (ys != -ref_yaw(sticks[i], dts[0])) ok = 0;
            if (ps != ref_pitch(sticks[j], dts[0])) ok = 0;
        }
    check(ok, "invert X: yaw step negated, pitch step untouched");

    /* Invert Y flips only the pitch step, exactly. */
    ok = 1;
    for (i = 0; i < sizeof sticks / sizeof sticks[0]; i++)
        for (j = 0; j < sizeof sticks / sizeof sticks[0]; j++) {
            float ys, ps;
            rcam_shape(sticks[i], sticks[j], 0, 1, 100, dts[0], &ys, &ps);
            if (ys != ref_yaw(sticks[i], dts[0])) ok = 0;
            if (ps != -ref_pitch(sticks[j], dts[0])) ok = 0;
        }
    check(ok, "invert Y: pitch step negated, yaw step untouched");

    /* Both inverts together flip both. */
    {
        float ys, ps;
        rcam_shape(0.5f, -0.5f, 1, 1, 100, dts[0], &ys, &ps);
        check(ys == -ref_yaw(0.5f, dts[0]) && ps == -ref_pitch(-0.5f, dts[0]),
              "both inverts: both steps negated");
    }

    /* Speed scales: 200% doubles exactly, 50% halves exactly,
     * 150% and 25% match the same expression the code computes. */
    {
        float ys, ps;
        rcam_shape(0.5f, 0.5f, 0, 0, 200, dts[0], &ys, &ps);
        check(ys == 2.0f * ref_yaw(0.5f, dts[0]) && ps == 2.0f * ref_pitch(0.5f, dts[0]),
              "speed 200%: both steps doubled");
        rcam_shape(0.5f, 0.5f, 0, 0, 50, dts[0], &ys, &ps);
        check(ys == 0.5f * ref_yaw(0.5f, dts[0]) && ps == 0.5f * ref_pitch(0.5f, dts[0]),
              "speed 50%: both steps halved");
        rcam_shape(0.5f, -0.25f, 0, 0, 150, dts[0], &ys, &ps);
        check(ys == ref_yaw(0.5f, dts[0]) * ((float)150 * 0.01f) &&
              ps == ref_pitch(-0.25f, dts[0]) * ((float)150 * 0.01f),
              "speed 150%: both steps scaled by the percent");
        rcam_shape(-0.75f, 0.75f, 0, 0, 25, dts[0], &ys, &ps);
        check(ys == ref_yaw(-0.75f, dts[0]) * ((float)25 * 0.01f) &&
              ps == ref_pitch(0.75f, dts[0]) * ((float)25 * 0.01f),
              "speed 25%: both steps scaled by the percent");
    }

    /* Invert and speed compose: the flip is exact at any speed. */
    {
        float ys, ps;
        rcam_shape(0.5f, 0.5f, 1, 1, 200, dts[0], &ys, &ps);
        check(ys == -2.0f * ref_yaw(0.5f, dts[0]) && ps == -2.0f * ref_pitch(0.5f, dts[0]),
              "invert at 200%: steps negated and doubled");
    }

    /* A centred stick never turns, at any setting. */
    ok = 1;
    {
        static const int inv[4][2] = { {0,0}, {1,0}, {0,1}, {1,1} };
        static const int spd[5] = { 25, 50, 100, 200, 300 };
        unsigned a, b;
        for (a = 0; a < 4; a++)
            for (b = 0; b < 5; b++) {
                float ys, ps;
                rcam_shape(0.0f, 0.0f, inv[a][0], inv[a][1], spd[b], dts[0], &ys, &ps);
                if (ys != 0.0f || ps != 0.0f) ok = 0;
            }
    }
    check(ok, "centred stick: no turn at any invert/speed setting");

    printf("%d checks, %d failures\n", checks, fails);
    return fails != 0;
}
