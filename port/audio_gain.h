/* audio_gain.h -- D5: the APU output gain stage.
 *
 * One gain stage at the APU output, before the audren/SDL sink
 * (src/apu/apu_core.c, mcpx_apu_monitor_frame, just before
 * xa2_submit_samples). The pure decisions live here so they can be
 * checked on a computer (tests/audio_gain); the runtime state --
 * the settings the menu rows push, the background flag the window
 * layer pushes, and the ramp itself -- lives in apu_core.c and is
 * declared at the bottom of this header.
 *
 * The terms (Handoffs row 849, D5):
 *  - VOLUME 0 to 100, default 100.
 *  - MUSIC WHILE MENU OPEN: full, half, off; default half. The duck
 *    scales everything the APU puts out while the menu is open (the
 *    stage sits at the output, so it cannot tell music from effects;
 *    the row's name is the plan's).
 *  - MUTE IN BACKGROUND, default on, Android and desktop: the window
 *    layer reports focus, and a backgrounded app goes silent.
 *  - MUTE is a live gain of 0 through this same stage, not a
 *    restart switch.
 *  - The menu pause hold (row 991) stands over everything: while
 *    PAUSE GAME IN MENU holds the guest, this stage's target is 0,
 *    so the output ramps to silence over the same 10 ms and back up
 *    on release. MUSIC WHILE MENU OPEN applies only when the game
 *    is not held -- a held game is not a game running behind the
 *    menu. The voice freeze that goes with it lives in apu_core.c
 *    (the voice processor is not stepped while held).
 *  - The gain is ramped over 10 ms, so a change never clicks: at
 *    the output's 48 kHz, one sample may move the gain by at most
 *    1/480 of full scale.
 */
#ifndef JSRF_AUDIO_GAIN_H
#define JSRF_AUDIO_GAIN_H

#include <stdint.h>

enum { AUDIO_DUCK_FULL = 0, AUDIO_DUCK_HALF = 1, AUDIO_DUCK_OFF = 2 };

#define AUDIO_GAIN_RATE 48000          /* the APU output's rate */
#define AUDIO_GAIN_RAMP_SAMPLES 480    /* 10 ms at that rate */

/* The target gain from the settings and the moment: volume first,
 * then the menu duck, with mute, a muted background and the menu
 * pause hold as hard zeroes that stand over both. The hold's zero
 * is what makes MUSIC WHILE MENU OPEN apply only when the game is
 * not held (row 991). */
static inline float audio_gain_target(int volume_pct, int muted,
                                      int menu_open, int duck,
                                      int background, int mute_in_background,
                                      int held)
{
    float g;
    if (volume_pct < 0) volume_pct = 0;
    if (volume_pct > 100) volume_pct = 100;
    g = (float)volume_pct / 100.0f;
    if (menu_open) {
        if (duck == AUDIO_DUCK_HALF) g *= 0.5f;
        else if (duck == AUDIO_DUCK_OFF) g = 0.0f;
    }
    if (muted) g = 0.0f;
    if (background && mute_in_background) g = 0.0f;
    if (held) g = 0.0f;
    return g;
}

/* One sample's worth of ramp: cur moves toward target by at most
 * the ramp slope (full scale per AUDIO_GAIN_RAMP_SAMPLES samples),
 * and lands exactly on it rather than orbiting it. */
static inline float audio_gain_ramp_step(float cur, float target)
{
    const float slope = 1.0f / (float)AUDIO_GAIN_RAMP_SAMPLES;
    if (cur < target) {
        cur += slope;
        if (cur > target) cur = target;
    } else if (cur > target) {
        cur -= slope;
        if (cur < target) cur = target;
    }
    return cur;
}

typedef struct { float cur; int seeded; } AudioGain;

/* Apply the stage to nsamples stereo frames of s16, ramping the
 * gain a sample at a time toward target. The first call seeds the
 * ramp at the target: a game that starts at full volume must not
 * fade in from silence, and a game that starts muted must not blip. */
static inline void audio_gain_apply(AudioGain *g, int16_t *stereo,
                                    int nsamples, float target)
{
    int i;
    if (!g->seeded) { g->cur = target; g->seeded = 1; }
    for (i = 0; i < nsamples; i++) {
        float v;
        g->cur = audio_gain_ramp_step(g->cur, target);
        v = (float)stereo[2 * i] * g->cur;
        stereo[2 * i] = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int)v);
        v = (float)stereo[2 * i + 1] * g->cur;
        stereo[2 * i + 1] = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int)v);
    }
}

/* ---- the runtime (src/apu/apu_core.c) ---------------------------- */
#ifdef __cplusplus
extern "C" {
#endif
/* The AUDIO rows' live values, pushed by their setters (and sampled
 * at every menu open). Before any push: volume 100, duck half,
 * mute-in-background on, mute from RECOMP_MUTE. */
void encore_audio_set_volume(int pct);
void encore_audio_set_duck(int duck);            /* AUDIO_DUCK_* */
void encore_audio_set_mute_background(int on);
void encore_audio_set_muted(int on);             /* MUTE, live */
void encore_audio_set_background(int on);        /* the window layer's focus */
#ifdef __cplusplus
}
#endif

#endif /* JSRF_AUDIO_GAIN_H */
