/* phone_tone.h -- the Encore phone's own sounds: a key's tick, going in,
 * going back, a key with nothing to do, the hinge both ways, and the two
 * notes of a new song. Worked out from the numbers below as they play:
 * nothing is recorded, and nothing comes from a game.
 *
 * They are mixed into the APU's output just before its one gain stage
 * (apu_core.c, mcpx_apu_monitor_frame), so VOLUME, MUTE, MUTE IN BACKGROUND
 * and the menu's hold rule them as they do everything else. The phone asks
 * from the overlay's thread, the APU's takes them: one of each, so the ring
 * needs no lock. Pure, for tests/phone_tone. */
#ifndef JSRF_PHONE_TONE_H
#define JSRF_PHONE_TONE_H

#include <math.h>
#include <stdint.h>

enum { PHONE_TONE_MOVE, PHONE_TONE_IN, PHONE_TONE_BACK, PHONE_TONE_NO,
       PHONE_TONE_OPEN, PHONE_TONE_SHUT, PHONE_TONE_SNAP, PHONE_TONE_SONG, PHONE_TONES };

/* A sound is up to four parts: a note (hz) or a click (hz 0), when it starts
 * and how long until it is gone, in milliseconds, and how loud at its peak,
 * where 1 is full scale (then PHONE_TONE_LOUD, over the lot). */
typedef struct { short at, ms, hz; float amp; } PhonePart;
static const PhonePart k_phone_tone[PHONE_TONES][4] = {
    [PHONE_TONE_MOVE] = { { 0, 26, 1976, .040f } },
    [PHONE_TONE_IN]   = { { 0, 30, 1568, .044f }, { 34, 46, 2349, .044f } },
    [PHONE_TONE_BACK] = { { 0, 30, 1568, .040f }, { 34, 46, 1175, .040f } },
    [PHONE_TONE_NO]   = { { 0, 60, 392, .044f } },
    [PHONE_TONE_OPEN] = { { 0, 12, 0, .060f }, { 130, 16, 0, .085f }, { 190, 55, 1319, .036f }, { 245, 90, 1976, .036f } },
    [PHONE_TONE_SHUT] = { { 0, 12, 0, .050f }, { 130, 20, 0, .095f } },
    [PHONE_TONE_SNAP] = { { 40, 20, 0, .080f } },
    [PHONE_TONE_SONG] = { { 0, 90, 1760, .040f }, { 120, 150, 2217, .040f } },
};

#define PHONE_TONE_LOUD 1.9f    /* all of them, louder or softer */
#define PHONE_TONE_RATE 48000
#define PHONE_TONE_VOICES 4
#define PHONE_TONE_RING 8

typedef struct {
    /* the ring: w is the phone's, r the APU's */
    unsigned char ring[PHONE_TONE_RING];
    unsigned w, r;
    /* the APU's alone from here */
    struct { int kind, t; } voice[PHONE_TONE_VOICES];   /* t samples in; kind is one up, 0 none */
    unsigned noise;
    float low;
} PhoneTone;

static inline void phone_tone_ask(PhoneTone *p, int kind)
{
    const unsigned w = __atomic_load_n(&p->w, __ATOMIC_RELAXED);
    if (kind < 0 || kind >= PHONE_TONES) return;
    if (w - __atomic_load_n(&p->r, __ATOMIC_ACQUIRE) >= PHONE_TONE_RING) return;    /* no sound output: drop it */
    p->ring[w % PHONE_TONE_RING] = (unsigned char)kind;
    __atomic_store_n(&p->w, w + 1, __ATOMIC_RELEASE);
}

/* Nothing asked for and nothing sounding, which is nearly always. */
static inline int phone_tone_idle(const PhoneTone *p)
{
    int i;
    if (__atomic_load_n(&p->w, __ATOMIC_ACQUIRE) != p->r) return 0;
    for (i = 0; i < PHONE_TONE_VOICES; i++) if (p->voice[i].kind) return 0;
    return 1;
}

static inline void phone_tone_mix(PhoneTone *p, int16_t *stereo, int nsamples)
{
    const float tau = 6.2831853f;
    int i, v, k;
    if (phone_tone_idle(p)) return;
    for (; p->r != __atomic_load_n(&p->w, __ATOMIC_ACQUIRE); __atomic_store_n(&p->r, p->r + 1, __ATOMIC_RELEASE)) {
        /* a free voice, or the one that has sounded longest */
        int at = 0;
        for (v = 0; v < PHONE_TONE_VOICES; v++) {
            if (!p->voice[v].kind) { at = v; break; }
            if (p->voice[v].t > p->voice[at].t) at = v;
        }
        p->voice[at].kind = p->ring[p->r % PHONE_TONE_RING] + 1;
        p->voice[at].t = 0;
    }
    if (!p->noise) p->noise = 0x9E3779B9u;
    for (i = 0; i < nsamples; i++) {
        float s = 0;
        for (v = 0; v < PHONE_TONE_VOICES; v++) {
            const PhonePart *q;
            const int t = p->voice[v].t++;
            int left = 0;
            if (!p->voice[v].kind) continue;
            q = k_phone_tone[p->voice[v].kind - 1];
            for (k = 0; k < 4 && q[k].ms; k++) {
                const int from = q[k].at * (PHONE_TONE_RATE / 1000), len = q[k].ms * (PHONE_TONE_RATE / 1000);
                const float x = (float)(t - from) / (float)len;
                float e;
                if (t < from + len) left = 1;
                if (x < 0 || x >= 1) continue;
                /* up in a millisecond, down by the end: no edge to click */
                e = (1 - x) * (1 - x) * q[k].amp;
                if (t - from < PHONE_TONE_RATE / 1000) e *= (float)(t - from) / (PHONE_TONE_RATE / 1000);
                if (q[k].hz) {
                    /* a small speaker's square: the note, and a little of its third */
                    const float a = tau * (float)((unsigned)q[k].hz * (unsigned)(t - from) % PHONE_TONE_RATE) / PHONE_TONE_RATE;
                    s += e * (.82f * sinf(a) + .18f * sinf(3 * a));
                } else {
                    p->noise ^= p->noise << 13; p->noise ^= p->noise >> 17; p->noise ^= p->noise << 5;
                    p->low += .35f * ((float)(p->noise >> 16) / 32768.f - 1 - p->low);
                    s += e * p->low;
                }
            }
            if (!left) p->voice[v].kind = 0;
        }
        for (k = 0; k < 2; k++) {
            const float o = (float)stereo[i * 2 + k] + s * (PHONE_TONE_LOUD * 32767.f);
            stereo[i * 2 + k] = (int16_t)(o > 32767.f ? 32767 : o < -32768.f ? -32768 : (int)lrintf(o));
        }
    }
}

#endif
