/* dk_hud_test.h -- pieces of the Deck HUD put up on demand, to look at one
 * without having to earn it: RECOMP_DK_HUD_TEST=<n> (a line in options.txt or
 * the environment), 0 or absent for none. Drawn over the game wherever the
 * Deck draws; nothing in the game is read or changed for them.
 *
 *  1 a race's countdown, over and over     5 the mission line typing in, with a
 *  2 the words at the end, one by one        talk box over the corner later
 *  3 the pickups: the spin, then each      6 a timed mission's timer
 *  4 GET No. N                             7 a race's place, lap and timer
 *
 * Pure over HkState and a clock, for the mockup and the host tests. */
#ifndef DK_HUD_TEST_H
#define DK_HUD_TEST_H

#include "dk_hudkit.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define HK_TESTS 7

/* t: seconds since the test began. */
static inline void hk_test_state(HkState *s, int n, float t)
{
    float f;
    int i;
    switch (n) {
    case 1: {                   /* a second each, GO! held and faded, a second of nothing */
        const float at = fmodf(t, 6.0f);
        s->show_count = at < 5.0f;
        for (i = 0; i < 4; i++) {
            const float a = at - (float)i, life = i == 3 ? 1.6f : 1.0f;
            s->count_bright[i] = a < 0 || a >= life ? 0 : a < 0.1f ? a / 0.1f : a > life - 0.25f ? (life - a) / 0.25f : 1;
            s->count_grow[i] = a < 0 ? 1 : a < 0.25f ? 1 - a / 0.25f : 0;
        }
        break;
    }
    case 2:                     /* 2.5 s each: in, held, out */
        s->word = 1 + (int)(t / 2.5f) % (HK_WORDS - 1);
        f = fmodf(t, 2.5f);
        s->word_in = f < 0.3f ? f / 0.3f : f > 2.0f ? (2.4f - f) / 0.4f : 1;
        break;
    case 3: {                   /* the spin for 3 s, then each pickup for 1.5 s */
        const float at = fmodf(t, 3.0f + 1.5f * (HK_PICKS - HK_PICK_BOLT));
        s->show_pickup = 1;
        s->pickup_fade = 1;
        s->pickup_spin = at < 3.0f;
        s->pickup = s->pickup_spin ? (int)(at * 12) % 9 : HK_PICK_BOLT + (int)((at - 3.0f) / 1.5f);
        if (s->pickup >= HK_PICKS) s->pickup = HK_PICK_BALL;
        break;
    }
    case 4:
        f = fmodf(t, 4.0f);
        s->show_soul = f < 3.5f;
        s->soul_no = 119;
        s->soul_out = f > 3.0f ? (f - 3.0f) / 0.5f : 0;
        break;
    case 5:                     /* the line types in from 1 s, a talk box from 4 to 8 */
        f = fmodf(t, 12.0f);
        s->show_mission = f >= 1.0f;
        if (s->show_mission) {
            snprintf(s->mission, sizeof s->mission, "%s", "TEST: SPRAY THREE WALLS BY THE GATE!");
            s->mission_serial = 1000u + (unsigned)(t / 12.0f);
            i = 1 + (int)((f - 1.0f) * 30);
            s->mission_typed = i < (int)strlen(s->mission) ? i : 0;
        }
        s->corner_busy = f >= 4.0f && f < 8.0f;
        break;
    case 6:
        s->show_timer = 1;
        s->timer_s = 90.0f - fmodf(t, 90.0f);
        break;
    case 7:
        s->show_race = 1;
        s->race_pos = 1 + (int)(t / 3.0f) % 4;
        s->lap = 1 + (int)(t / 12.0f) % 3;
        s->laps = 3;
        s->show_timer = 1;
        s->timer_s = t;
        break;
    default:
        break;
    }
}

#endif
