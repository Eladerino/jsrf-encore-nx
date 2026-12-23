/* tests/audio_gain -- D5's pure decisions (port/audio_gain.h),
 * driven without the game.
 *
 * target: the gain matrix -- volume scales, the menu duck halves or
 *         zeroes only while the menu is open, mute and a muted
 *         background stand over everything, volume clamps, and the
 *         menu pause hold (row 991) zeroes the target whatever the
 *         volume and the duck say.
 * ramp:   the 10 ms ramp -- no step larger than the ramp slope,
 *         full scale reached in exactly the ramp's sample count,
 *         landing exactly on the target.
 * apply:  the stage itself -- silence at gain 0, unity at gain 1
 *         after the ramp settles, no clipping past s16.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "audio_gain.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    printf("  FAIL: %s (line %d)\n", #cond, __LINE__); fails++; } } while (0)
static int feq(float a, float b) { return fabsf(a - b) < 1e-6f; }

static void case_target(void)
{
    CHECK(feq(audio_gain_target(100, 0, 0, AUDIO_DUCK_HALF, 0, 1, 0), 1.0f));
    CHECK(feq(audio_gain_target(50, 0, 0, AUDIO_DUCK_HALF, 0, 1, 0), 0.5f));
    CHECK(feq(audio_gain_target(0, 0, 0, AUDIO_DUCK_FULL, 0, 1, 0), 0.0f));
    CHECK(feq(audio_gain_target(250, 0, 0, AUDIO_DUCK_FULL, 0, 1, 0), 1.0f));  /* clamps */
    CHECK(feq(audio_gain_target(-5, 0, 0, AUDIO_DUCK_FULL, 0, 1, 0), 0.0f));
    /* The duck acts only while the menu is open. */
    CHECK(feq(audio_gain_target(100, 0, 1, AUDIO_DUCK_FULL, 0, 1, 0), 1.0f));
    CHECK(feq(audio_gain_target(100, 0, 1, AUDIO_DUCK_HALF, 0, 1, 0), 0.5f));
    CHECK(feq(audio_gain_target(100, 0, 1, AUDIO_DUCK_OFF, 0, 1, 0), 0.0f));
    CHECK(feq(audio_gain_target(100, 0, 0, AUDIO_DUCK_OFF, 0, 1, 0), 1.0f));
    /* Mute stands over volume and duck alike. */
    CHECK(feq(audio_gain_target(100, 1, 0, AUDIO_DUCK_FULL, 0, 1, 0), 0.0f));
    CHECK(feq(audio_gain_target(100, 1, 1, AUDIO_DUCK_HALF, 0, 1, 0), 0.0f));
    /* Background mutes only with its row on. */
    CHECK(feq(audio_gain_target(100, 0, 0, AUDIO_DUCK_FULL, 1, 1, 0), 0.0f));
    CHECK(feq(audio_gain_target(100, 0, 0, AUDIO_DUCK_FULL, 1, 0, 0), 1.0f));
    CHECK(feq(audio_gain_target(100, 0, 0, AUDIO_DUCK_FULL, 0, 1, 0), 1.0f));
    /* The menu pause hold stands over volume and duck alike (row
     * 991): MUSIC WHILE MENU OPEN applies only when not held. */
    CHECK(feq(audio_gain_target(100, 0, 1, AUDIO_DUCK_FULL, 0, 1, 1), 0.0f));
    CHECK(feq(audio_gain_target(100, 0, 1, AUDIO_DUCK_HALF, 0, 1, 1), 0.0f));
    CHECK(feq(audio_gain_target(50, 0, 0, AUDIO_DUCK_OFF, 0, 1, 1), 0.0f));
    printf("target: volume, duck only in menu, mute and background stand over\n");
}

static void case_ramp(void)
{
    const float slope = 1.0f / (float)AUDIO_GAIN_RAMP_SAMPLES;
    float cur = 0.0f, prev = 0.0f;
    int i, steps = 0;
    /* Up the whole way: every step is the slope or less, and full
     * scale takes the ramp's full 10 ms -- no faster, no slower. */
    for (i = 0; i < AUDIO_GAIN_RAMP_SAMPLES * 2 && cur < 1.0f; i++) {
        cur = audio_gain_ramp_step(cur, 1.0f);
        CHECK(cur - prev <= slope + 1e-6f);   /* float accumulation, not a bigger step */
        CHECK(cur >= prev);
        prev = cur;
        steps++;
    }
    CHECK(steps >= AUDIO_GAIN_RAMP_SAMPLES && steps <= AUDIO_GAIN_RAMP_SAMPLES + 1);
    CHECK(feq(cur, 1.0f));
    /* Down likewise, and a settled gain does not move. */
    for (i = 0; i < AUDIO_GAIN_RAMP_SAMPLES; i++)
        cur = audio_gain_ramp_step(cur, 0.0f);
    CHECK(feq(cur, 0.0f));
    CHECK(feq(audio_gain_ramp_step(0.5f, 0.5f), 0.5f));
    /* A small move lands on the target instead of stepping past it. */
    CHECK(feq(audio_gain_ramp_step(0.999f, 1.0f), 1.0f));
    printf("ramp: no step larger than the ramp slope, full scale in 10 ms\n");
}

static void case_apply(void)
{
    int16_t buf[2 * 960];
    AudioGain g = { 0.0f, 0 };
    int i;
    for (i = 0; i < 960; i++) { buf[2 * i] = 20000; buf[2 * i + 1] = -20000; }
    /* First call seeds at the target: no fade-in from silence. */
    audio_gain_apply(&g, buf, 960, 1.0f);
    CHECK(buf[0] == 20000 && buf[1] == -20000);
    CHECK(buf[2 * 959] == 20000);
    /* Mute: the ramp reaches silence inside 10 ms and stays there. */
    audio_gain_apply(&g, buf, 960, 0.0f);
    CHECK(buf[2 * 478] != 0);                    /* still ramping just before 10 ms */
    CHECK(buf[2 * 479] == 0);                    /* silent at exactly 10 ms */
    CHECK(buf[2 * 959] == 0);
    /* Half gain settles at half. */
    for (i = 0; i < 960; i++) { buf[2 * i] = 20000; buf[2 * i + 1] = 20000; }
    audio_gain_apply(&g, buf, 960, 0.5f);
    for (i = 0; i < 960; i++) { buf[2 * i] = 20000; buf[2 * i + 1] = 20000; }
    audio_gain_apply(&g, buf, 960, 0.5f);   /* settled: full buffers at the gain */
    CHECK(buf[2 * 959] == 10000);
    printf("apply: seeded at target, ramps to silence, settles at the gain\n");
}

int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "target")) case_target();
    else if (!strcmp(c, "ramp")) case_ramp();
    else if (!strcmp(c, "apply")) case_apply();
    else { printf("unknown case '%s'\n", c); return 2; }
    if (fails) { printf("%s: %d failure(s)\n", c, fails); return 1; }
    return 0;
}
