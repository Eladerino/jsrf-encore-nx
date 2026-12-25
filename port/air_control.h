/* AIR CONTROL (port/recomp_manual.c, sub_0009A170): what the menu's
 * STEERING and STEERING + DASH change about a jump.
 *
 * In the air the game turns the skater toward the stick by a fixed step a
 * frame, half a degree for most, so a whole jump bends by about a twelfth
 * of a turn. STEERING makes the step three times that and leaves the rest:
 * the stick has to be past half, ten degrees off counts as straight on, and
 * pulling straight back brakes. A dash is new to this game: the boost
 * button pressed in the air, once until something is touched, throws the
 * skater the way the stick is held.
 *
 * This is the part with no guest memory in it, so it can be checked on a
 * computer (tests/air_control). */
#ifndef JSRF_AIR_CONTROL_H
#define JSRF_AIR_CONTROL_H

#include <stdint.h>

#define AIR_STEER_TIMES 3
#define AIR_DASH_FRAMES 20

/* The turn a frame, of 65536 to a circle. A step wider than the game's
 * straight-on band would swing from side to side of the stick. */
static inline int32_t air_steer_step(int32_t step, int32_t band)
{
    int32_t s;
    if (step < 1 || step > 0x2000) return step;     /* not a turn: left as it is */
    s = step * AIR_STEER_TIMES;
    if (band > 0 && s > band) s = band > step ? band : step;
    return s;
}

typedef struct {
    int spent;          /* dashed since the last thing touched */
    int left;           /* frames of the push still to come */
    float base, push;   /* the speed under the push, and the push at its start */
    float set;          /* what the last look left the speed at */
} AirDash;

/* Off the air, or a new jump: the dash is there again. */
static inline void air_dash_ready(AirDash *d) { d->spent = 0; d->left = 0; }

/* The dash itself. speed is the skater's own, forwards or backwards; turn
 * is how far the new way is from the way they were going, -32768..32767;
 * skate and top are the character's ordinary and boost speeds. What they
 * had is kept, less up to half for turning right round, and never under
 * three quarters of ordinary speed, so it also gets a standing jump going.
 * On top comes a push up to boost speed that fades over AIR_DASH_FRAMES. */
static inline void air_dash_begin(AirDash *d, float speed, int32_t turn, float skate, float top)
{
    float had = speed < 0 ? -speed : speed, away = (float)(turn < 0 ? -turn : turn) / 32768.0f;
    d->base = had * (1.0f - 0.5f * away);
    if (d->base < skate * 0.75f) d->base = skate * 0.75f;
    d->push = top > d->base ? top - d->base : 0;
    d->left = AIR_DASH_FRAMES;
    d->spent = 1;
    d->set = d->base + d->push;
}

/* The speed for this frame of the push, given what the game has made of the
 * last one. A game that has cut it (a wall, a hit) ends the push there; its
 * own braking, a hundredth or so a frame, comes off the speed underneath. */
static inline float air_dash_step(AirDash *d, float speed)
{
    float lost = d->set - speed;
    if (d->left <= 0) return speed;
    if (lost > 0.1f || lost < -0.1f) { d->left = 0; return speed; }
    if (lost > 0) d->base = d->base > lost ? d->base - lost : 0;
    d->left--;
    d->set = d->base + d->push * (float)d->left / AIR_DASH_FRAMES;
    return d->set;
}

#endif
