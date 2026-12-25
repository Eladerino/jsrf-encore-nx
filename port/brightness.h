/* brightness.h -- D4: the BRIGHTNESS row and the game's gamma ramp.
 *
 * The pure curve and ramp maths lives here so it can be checked on
 * a computer (tests/brightness); the runtime state -- the row's
 * value, and the ramp the game last handed the DAC -- lives in
 * port/recomp_manual.c beside the gamma wrap that captures it.
 *
 * The terms (Handoffs row 852, D4):
 *  - The game calls its gamma ramp setter every frame; the device
 *    side (sub_0018E584) uploads a 256-entry red, green and blue
 *    table (768 bytes) that the console's DAC applies at scan-out.
 *    Encore's wrap used to only log it (JSRF_GAMMA_LOG); now it
 *    captures the ramp, and the renderers apply it in the post pass
 *    when it is not the identity ramp. It should be identity in
 *    normal play; the first non-identity ramp is logged once.
 *  - BRIGHTNESS on the PICTURE page: 0.70 to 1.50 in 0.05 steps,
 *    default 1.00, applied as a curve in the post pass Encore
 *    already has (the CRT/vignette/AA/sharpen pass on GL, the
 *    present pass on deko3d): out = in ^ (1 / brightness), a gamma
 *    curve that keeps black at black and white at white and lifts
 *    or drops the middle. At exactly 1.00 with an identity ramp
 *    the pass is skipped entirely, so the default costs nothing.
 *  - The game's own ramp applies first (it is what the DAC would
 *    have done), the brightness curve second (the player's curve
 *    over the game's picture).
 */
#ifndef JSRF_BRIGHTNESS_H
#define JSRF_BRIGHTNESS_H

#include <math.h>
#include <stdint.h>

/* The row: steps 0..16 over 0.70..1.50 by 0.05; step 6 is 1.00. */
#define BRIGHTNESS_STEPS        17
#define BRIGHTNESS_DEFAULT_STEP 6

static inline float brightness_from_step(int step)
{
    if (step < 0) step = 0;
    if (step > BRIGHTNESS_STEPS - 1) step = BRIGHTNESS_STEPS - 1;
    return 0.70f + 0.05f * (float)step;
}

static inline int brightness_step_from_value(float b)
{
    int step = (int)((b - 0.70f) / 0.05f + 0.5f);
    if (step < 0) step = 0;
    if (step > BRIGHTNESS_STEPS - 1) step = BRIGHTNESS_STEPS - 1;
    return step;
}

/* One channel through the brightness curve. Exactly the identity
 * at 1.00 (no pow, no rounding), monotone in the input for every
 * brightness, black stays black and white stays white. */
static inline float brightness_curve(float c, float b)
{
    if (c <= 0.0f) return 0.0f;
    if (c >= 1.0f) return 1.0f;
    if (b == 1.0f) return c;
    return powf(c, 1.0f / b);
}

/* One channel through one channel of the game's ramp: the table
 * the DAC would have indexed, 256 entries of 0..255. */
static inline float brightness_ramp_apply(float c, const uint8_t *table)
{
    int i;
    if (c <= 0.0f) i = 0;
    else if (c >= 1.0f) i = 255;
    else i = (int)(c * 255.0f + 0.5f);
    return table[i] / 255.0f;
}

/* The whole treatment for one channel of one colour: the game's
 * ramp for that colour first (ramp is the full 768-byte table,
 * red then green then blue; NULL means identity), then the
 * player's brightness curve. */
static inline float brightness_apply(float c, float b,
                                     const uint8_t *ramp, int channel)
{
    if (ramp) c = brightness_ramp_apply(c, ramp + channel * 256);
    return brightness_curve(c, b);
}

/* Is this 768-byte table the identity ramp (every entry its own
 * index, in all three colours)? */
static inline int brightness_ramp_is_identity(const uint8_t *ramp)
{
    int c, i;
    for (c = 0; c < 3; c++)
        for (i = 0; i < 256; i++)
            if (ramp[c * 256 + i] != (uint8_t)i) return 0;
    return 1;
}

/* The pass runs only when there is something to do: a brightness
 * other than 1.00, or a captured ramp that is not the identity.
 * At 1.00 with an identity ramp the pass is skipped entirely and
 * the default costs nothing. */
static inline int brightness_needs_pass(float b, int ramp_identity)
{
    return b != 1.0f || !ramp_identity;
}

/* ---- the runtime (port/recomp_manual.c) ------------------------- */
#ifdef __cplusplus
extern "C" {
#endif
/* The row's live value (1.00 until pushed; RECOMP_BRIGHTNESS seeds
 * it), and the captured game ramp: its identity, a version that
 * changes whenever a different ramp is captured, and a copy of the
 * 768 bytes (red, green, blue) for a renderer building its table. */
void     encore_brightness_set(float b);
float    encore_brightness_value(void);
int      encore_game_ramp_identity(void);
unsigned encore_game_ramp_version(void);
void     encore_game_ramp_copy(uint8_t out[768]);
#ifdef __cplusplus
}
#endif

#endif /* JSRF_BRIGHTNESS_H */
