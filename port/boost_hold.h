/* BOOST: HOLD (port/recomp_manual.c, sub_0009C690 and boost_hold_frame).
 *
 * The Xbox's boost takes ten cans at once and runs three seconds. HOLD
 * takes the same paint at the same rate, a can at a time, for as long as
 * the button is held: a can at the press, then the next one when that is
 * used up. The skater, the speed and the way it ends stay the game's; only
 * how long its own timer lasts and what it costs are decided here.
 *
 * This is the part with no guest memory in it, so it can be checked on a
 * computer (tests/boost_hold). */
#ifndef JSRF_BOOST_HOLD_H
#define JSRF_BOOST_HOLD_H

#include <stdint.h>
#include <string.h>

/* What the timer is set back to while a boost is held. Nothing in the game
 * asks how much is left, only whether any is; if this step ever stops being
 * called, a boost ends by itself within this many frames. */
#define BOOST_HOLD_KEEP 60

typedef struct {
    uint32_t who;       /* whose boost it is; 0 when none runs */
    int per;            /* frames a can lasts */
    int left;           /* frames left of the can being used */
    int first;          /* still on the can the press paid for */
    unsigned frames;    /* how long it has run */
} BoostHold;

/* Frames one can lasts: the character's own boost time over its own price.
 * Values no character has read as the game's usual 180 frames for ten. */
static inline int boost_hold_per(int32_t price, int32_t time)
{
    int per;
    if (price < 1 || price > 99 || time < 1 || time > 3600) { price = 10; time = 180; }
    per = (time + price / 2) / price;
    return per < 1 ? 1 : per;
}

/* The game has just started a boost: it is held from here. */
static inline void boost_hold_begin(BoostHold *h, uint32_t who, int per)
{
    h->who = who;
    h->per = h->left = per;
    h->first = 1;
    h->frames = 0;
}

/* One look at the skater, after the game's update. timer is the game's own
 * and cans the count; free takes no paint (INFINITE SPRAY CANS). The frames
 * used are the ones the game itself counted down, so a pause costs nothing.
 * Ending sets the timer to 1 rather than 0: the game's next frame counts it
 * out and does what it does at the end of any boost. Returns 1 while held
 * boosts go on. */
static inline int boost_hold_step(BoostHold *h, uint32_t who, uint32_t *timer, int32_t *cans,
                                  int held, int free)
{
    int used;
    if (!h->who) return 0;
    if (h->who != who || *timer == 0) {     /* another skater, or the game stopped it: a brake, a hit */
        h->who = 0;
        return 0;
    }
    used = *timer < BOOST_HOLD_KEEP ? BOOST_HOLD_KEEP - (int)*timer : 0;
    h->left -= used;
    h->frames += (unsigned)used;
    if (!h->first && !held) goto end;       /* let go; a tap still gets the whole can it paid for */
    while (h->left <= 0) {
        if (!held) goto end;
        if (!free) {
            if (*cans <= 0) goto end;       /* out of paint */
            --*cans;
        }
        h->first = 0;
        h->left += h->per;
    }
    *timer = BOOST_HOLD_KEEP;
    return 1;
end:
    *timer = 1;
    h->who = 0;
    return 0;
}

/* CANS FROM TRICKS: the game counts the tricks timed on to each other in a
 * grind, and in the same way the ones chained in a jump. It goes back to 0
 * on a miss, a new rail or a new jump, so a lower count is what has been
 * landed since that. */
static inline uint32_t boost_tricks_since(uint32_t was, uint32_t now)
{
    return now < was ? now : now - was;
}

/* The trick a skater comes down on a rail with is the first of every grind:
 * the game names it and scores it, but leaves it out of that count, and on
 * a short rail there is time for no other. One for each rail come to from
 * off the rails, once: a rail made of several pieces, or one lost and
 * caught again in less than this many looks, is the same rail. off is how
 * long the skater has been off the rails. */
#define GRIND_NEW_RAIL 12u
static inline uint32_t boost_grind_landed(uint32_t *off, int grinding)
{
    const uint32_t was = *off;
    if (grinding) *off = 0;
    else if (was < GRIND_NEW_RAIL) *off = was + 1;
    return grinding && was >= GRIND_NEW_RAIL;
}

/* A can for each trick landed since the last look, up to the cap. More than
 * a look has room for is another skater or a new area, not tricks. */
static inline int boost_trick_cans(uint32_t got, int32_t cans, int32_t cap)
{
    if (got == 0 || got > 4 || cans < 0 || cans >= cap) return 0;
    return (int32_t)got < cap - cans ? (int)got : (int)(cap - cans);
}

/* The spare frame count the camera fades its boost blur by: it fades the
 * blur out near the end of an ordinary boost, so a long one is held in the
 * steady part of it. By an even step, since every second frame swaps the
 * picture it blurs. */
static inline uint32_t boost_blur_frame(uint32_t frame)
{
    return frame >= 0x80u && frame < 0x400u ? 0x40u + (frame & 0x3Fu) : frame;
}

#endif
