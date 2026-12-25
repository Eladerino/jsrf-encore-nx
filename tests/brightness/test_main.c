/* tests/brightness -- D4's pure curve and ramp maths
 * (port/brightness.h), driven without the game.
 *
 * curve: identity at 1.00 exactly, monotone at the ends of the
 *        range, black and white held at every step, a brighter
 *        value lifts the middle and a darker one drops it.
 * ramp:  the identity ramp is recognised and changes nothing; a
 *        real ramp maps through its own table, per colour.
 * pass:  needed only for a non-1.00 brightness or a non-identity
 *        ramp -- at 1.00 with the identity ramp there is no pass.
 * steps: 0..16 over 0.70..1.50 by 0.05, step 8 is 1.00.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "brightness.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    printf("  FAIL: %s (line %d)\n", #cond, __LINE__); fails++; } } while (0)
static int closef(float a, float b) { return fabsf(a - b) < 0.0011f; }

static void case_curve(void)
{
    static const float xs[] = { 0.0f, 0.1f, 0.25f, 0.5f, 0.75f, 0.9f, 1.0f };
    unsigned i;
    int step;
    /* Identity at 1.00, exactly, sample by sample. */
    for (i = 0; i < sizeof xs / sizeof xs[0]; i++)
        CHECK(brightness_curve(xs[i], 1.0f) == xs[i]);
    /* Endpoints held at every step the row offers. */
    for (step = 0; step < BRIGHTNESS_STEPS; step++) {
        float b = brightness_from_step(step);
        CHECK(brightness_curve(0.0f, b) == 0.0f);
        CHECK(brightness_curve(1.0f, b) == 1.0f);
    }
    /* Monotone in the input at both ends of the range. */
    for (step = 0; step < BRIGHTNESS_STEPS; step += BRIGHTNESS_STEPS - 1) {
        float b = brightness_from_step(step), prev = -1.0f, c;
        for (c = 0.0f; c <= 1.001f; c += 0.01f) {
            float y = brightness_curve(c, b);
            CHECK(y >= prev);
            CHECK(y >= 0.0f && y <= 1.0f);
            prev = y;
        }
    }
    /* The middle moves the way the number says. */
    CHECK(brightness_curve(0.5f, 1.3f) > 0.5f);
    CHECK(brightness_curve(0.5f, 0.8f) < 0.5f);
    CHECK(closef(brightness_curve(0.5f, 1.5f), powf(0.5f, 1.0f / 1.5f)));
    printf("curve: identity at 1.00, monotone, endpoints held, middle moves\n");
}

static void case_ramp(void)
{
    uint8_t ident[768], dbl[768];
    int c, i;
    float x;
    for (c = 0; c < 3; c++)
        for (i = 0; i < 256; i++) {
            ident[c * 256 + i] = (uint8_t)i;
            dbl[c * 256 + i] = (uint8_t)(i * 2 > 255 ? 255 : i * 2);
        }
    CHECK(brightness_ramp_is_identity(ident) == 1);
    CHECK(brightness_ramp_is_identity(dbl) == 0);
    /* The identity ramp, composed with 1.00, is the input itself,
     * to the table's own resolution: an 8-bit table quantises to
     * the nearest 1/255, as the DAC itself would. */
    for (x = 0.0f; x <= 1.001f; x += 0.05f)
        CHECK(fabsf(brightness_apply(x, 1.0f, ident, 1) - x) < 0.0021f);
    /* A doubling ramp maps through its table, per colour: channel
     * 1's green table is the one that answers for green. */
    CHECK(closef(brightness_apply(0.25f, 1.0f, dbl, 1), 128.0f / 255.0f));
    CHECK(closef(brightness_apply(0.75f, 1.0f, dbl, 0), 1.0f));
    CHECK(closef(brightness_apply(0.0f, 1.0f, dbl, 2), 0.0f));
    /* And the curve composes after the ramp, not instead of it. */
    CHECK(closef(brightness_apply(0.25f, 1.5f, dbl, 1),
                 powf(128.0f / 255.0f, 1.0f / 1.5f)));
    printf("ramp: identity recognised, table applied per colour, curve composes\n");
}

static void case_pass(void)
{
    CHECK(brightness_needs_pass(1.0f, 1) == 0);   /* the default: no pass */
    CHECK(brightness_needs_pass(1.3f, 1) == 1);
    CHECK(brightness_needs_pass(0.8f, 1) == 1);
    CHECK(brightness_needs_pass(1.0f, 0) == 1);   /* a real ramp alone runs it */
    /* The row's steps. */
    CHECK(BRIGHTNESS_STEPS == 17);
    CHECK(BRIGHTNESS_DEFAULT_STEP == 6);
    CHECK(closef(brightness_from_step(0), 0.70f));
    CHECK(closef(brightness_from_step(6), 1.00f));
    CHECK(closef(brightness_from_step(8), 1.10f));
    CHECK(closef(brightness_from_step(16), 1.50f));
    CHECK(brightness_step_from_value(1.0f) == 6);
    CHECK(brightness_step_from_value(0.7f) == 0);
    CHECK(brightness_step_from_value(1.5f) == 16);
    printf("pass: skipped at 1.00 with the identity ramp; steps 0.70..1.50\n");
}

int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "curve")) case_curve();
    else if (!strcmp(c, "ramp")) case_ramp();
    else if (!strcmp(c, "pass")) case_pass();
    else { printf("unknown case '%s'\n", c); return 2; }
    if (fails) { printf("%s: %d FAILURES\n", c, fails); return 1; }
    return 0;
}
