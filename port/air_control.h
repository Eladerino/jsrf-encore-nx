/* AIR STEERING, AIR DASH and BOOST STEERING (port/recomp_manual.c,
 * sub_0009A170 and sub_000A0F10): what the menu's three rows change about a
 * jump and a boost.
 *
 * In the air the game turns the skater toward the stick by a fixed step a
 * frame, half a degree for most, so a whole jump bends by about a twelfth
 * of a turn. AIR STEERING multiplies the skater's own step, so the light
 * ones still turn faster than the heavy, and leaves the rest: the stick has
 * to be past half, ten degrees off counts as straight on, and pulling
 * straight back brakes. The dash is new to this game: the boost button
 * pressed in the air, once until something is touched, throws the skater
 * the way the stick is held.
 *
 * Skating, the game turns (1 - speed / most) * spread + base a frame, of ten
 * degrees. At an ordinary 1.62 that is 2.8 degrees for most; a boost has a
 * spread and a base of its own, and at its full speed is left with the base,
 * 0.6 degrees. BOOST STEERING multiplies that base alone, so it turns up
 * the hold a boost has at speed and not the already quick turn of its
 * start. 4.7 times it is ordinary skating.
 *
 * This is the part with no guest memory in it, so it can be checked on a
 * computer (tests/air_control). */
#ifndef JSRF_AIR_CONTROL_H
#define JSRF_AIR_CONTROL_H

#include <stdint.h>

/* How much more the skater turns while a dash pushes, so that it can be bent
 * and does not run on a rail: by 5/3, which is 2.5 degrees a frame at 3X for
 * most. */
#define AIR_DASH_STEER(pct) ((pct) * 5 / 3)
/* The dash at full speed, how much longer the button held down keeps it
 * there, and the frames it takes to ease out of it. The first one was a
 * straight fade over 20 frames: "stiff and ending too quick". */
#define AIR_DASH_FULL 8
#define AIR_DASH_HOLD 20
#define AIR_DASH_EASE 26
/* How long the button is down before it counts as held, for a boost that
 * goes on from the dash on the ground, and what the burst's look and sound
 * run on by once the full speed is over. */
#define AIR_PRESS_HELD 20
#define AIR_BURST_AFTER 12

/* The turn a frame, of 65536 to a circle, at pct hundredths of the
 * skater's own. A step wider than the game's straight-on band would swing
 * from side to side of the stick. */
static inline int32_t air_steer_step(int32_t step, int32_t band, int pct)
{
    int32_t s;
    if (step < 1 || step > 0x2000) return step;     /* not a turn: left as it is */
    s = step * pct / 100;
    if (band > 0 && s > band) s = band > step ? band : step;
    return s;
}

typedef struct {
    int spent;          /* dashed since the last thing touched */
    int full;           /* frames of it left at full speed */
    int hold;           /* frames the button can still add to those */
    int left;           /* frames of easing out still to come; 0: no push */
    float base, push;   /* the speed under the push, and the push at its start */
    float set;          /* what the last look left the speed at */
} AirDash;

/* Off the air, or a new jump: the dash is there again. */
static inline void air_dash_ready(AirDash *d) { d->spent = 0; d->full = d->left = 0; }

/* The dash itself. speed is the skater's own, forwards or backwards; turn
 * is how far the new way is from the way they were going, -32768..32767;
 * skate and top are the character's ordinary and boost speeds. What they
 * had is kept, less up to half for turning right round, and never under
 * three quarters of ordinary speed, so it also gets a standing jump going.
 * On top comes a push up to boost speed, which holds and then eases out. */
static inline void air_dash_begin(AirDash *d, float speed, int32_t turn, float skate, float top)
{
    float had = speed < 0 ? -speed : speed, away = (float)(turn < 0 ? -turn : turn) / 32768.0f;
    d->base = had * (1.0f - 0.5f * away);
    if (d->base < skate * 0.75f) d->base = skate * 0.75f;
    d->push = top > d->base ? top - d->base : 0;
    d->full = AIR_DASH_FULL;
    d->hold = AIR_DASH_HOLD;
    d->left = AIR_DASH_EASE;
    d->spent = 1;
    d->set = d->base + d->push;
}

/* The speed for this frame of the push, given what the game has made of the
 * last one and whether the button has been down since the press. A game that
 * has cut the speed (a wall, a hit) ends the push there; its own braking, a
 * hundredth or so a frame, comes off the speed underneath. The ease starts
 * and ends flat, so there is no frame at which the push stops. */
static inline float air_dash_step(AirDash *d, float speed, int held)
{
    float lost = d->set - speed, t;
    if (d->left <= 0) return speed;
    if (lost > 0.1f || lost < -0.1f) { d->full = d->left = 0; return speed; }
    if (lost > 0) d->base = d->base > lost ? d->base - lost : 0;
    if (!held) d->hold = 0;
    if (d->full > 0) d->full--;
    else if (d->hold > 0) d->hold--;
    else d->left--;
    t = (float)d->left / AIR_DASH_EASE;
    d->set = d->base + d->push * t * t * (3.0f - 2.0f * t);
    return d->set;
}

#endif
