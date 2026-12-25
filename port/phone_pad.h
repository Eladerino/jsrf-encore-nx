/* phone_pad.h -- the pad's side of the Encore phone (src/nv2a_dk/dk_phone.c).
 *
 * The phone lives on the D-pad while you skate. Every poll of player one's
 * pad comes through phone_pad_take on the game's thread; it queues the new
 * presses for the overlay's thread and says which directions to keep from
 * the game: Up while the phone is shut (it opens it), all four while it is
 * up. A direction taken stays taken until it is let go, so the game never
 * sees the tail of one. Only a real pad's D-pad comes here: the on-screen
 * stick and the keyboard send D-pad bits of their own as they steer.
 * The right trigger is watched too: spraying shuts the phone.
 *
 * Pure, so tests/phone_pad can drive it; port/recomp_manual.c has the lock. */
#ifndef JSRF_PHONE_PAD_H
#define JSRF_PHONE_PAD_H

#include <string.h>

typedef struct {
    unsigned char ring[16];
    int      n;                 /* presses waiting, oldest first */
    unsigned held;              /* what the phone sees held */
    unsigned was, taken;
    int      rt_was, spray;
    double   last;
} PhonePad;

#define PHONE_PAD_GAP_S 0.25    /* no poll for this long: start afresh, so nothing held across it is a press */

/* have: the phone can open or is open. up: it is open. dpad: up 1, down 2,
 * left 4, right 8. rt: 0 to 255. Returns the directions to hide. */
static inline unsigned phone_pad_take(PhonePad *p, int have, int up, unsigned dpad, unsigned rt, double now)
{
    const unsigned fresh = now - p->last > PHONE_PAD_GAP_S || now < p->last ? 0 : dpad & ~p->was & 15u;
    const int pull = rt > 30;
    unsigned b;
    p->last = now;
    p->was = dpad & 15u;
    p->taken &= dpad;
    if (have) {
        p->taken |= fresh & (up ? 15u : 1u);
        for (b = 1; b < 16; b <<= 1)
            if (p->taken & fresh & b && p->n < (int)sizeof p->ring) p->ring[p->n++] = (unsigned char)b;
        if (pull && !p->rt_was) p->spray = 1;
    } else {
        p->n = 0;
        p->spray = 0;
    }
    p->rt_was = pull;
    p->held = have ? p->taken : 0;
    return p->taken;
}

/* The overlay's side: the presses since last time, and whether a spray began. */
static inline int phone_pad_poll(PhonePad *p, unsigned *held, unsigned char *press, int cap, int *spray)
{
    int n = p->n < cap ? p->n : cap;
    memcpy(press, p->ring, (size_t)n);
    memmove(p->ring, p->ring + n, sizeof p->ring - (size_t)n);
    p->n -= n;
    *held = p->held;
    *spray = p->spray;
    p->spray = 0;
    return n;
}
#endif
