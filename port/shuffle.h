/* SHUFFLE: ENHANCED (port/recomp_manual.c, the ground mover sub_000A0F10,
 * the landing picker sub_00099F10 and the combo end sub_0009C350 with its
 * silent clears). The design is SHUFFLE-MOVE-CENSUS-2026-12-26.md.
 *
 * The game's shuffle is a slide inside the ground mover: the left-stick
 * click at speed sets a flag, the speed loses a flat per-character amount
 * and then bleeds by a deceleration set once at entry (speed after the
 * loss over the character's divisor), and the steering is a lean that
 * turns the heading about a degree an update. ORIGINAL is that, untouched:
 * the port does not read the slide at all.
 *
 * ENHANCED keeps the slide and changes four things around it:
 *  - the two rows: STEERING scales the lean's turn, SPEED scales what the
 *    entry wrote (its loss refunded or doubled down on, its deceleration
 *    in proportion), both as shares of the character's own numbers, so
 *    100% is the game's exactly;
 *  - a press of the same button as the skater lands starts the slide by
 *    itself, and the landing's own combo end stands down for it, the way
 *    the game's move-10 landing already keeps a combo;
 *  - while the slide lasts, a bar of SHUFFLE_BAR_FULL updates holds the
 *    combo: the combo end and the silent clears stand down for that
 *    skater, damage included, and when the bar runs out the game's own
 *    combo end banks the combo as usual. There is no combo timer in the
 *    game to borrow, so the bar is the port's own budget, drawn as such;
 *  - the two trick buttons refill the bar, each once a slide. No trick is
 *    done and no score is given: the game reads no trick input while it
 *    slides, so the press is the port watching the same latch the game
 *    reads, and it buys time on the bar and nothing else;
 *  - a boost fired into the slide becomes slide speed instead of fighting
 *    it: the speed is taken up to the skater's boost speed, the
 *    deceleration is set again by the slide's own rule under the SPEED
 *    row, and the timer is cleared before the game's boost branch can
 *    take the pose over. The cans were already paid to the game's own
 *    boost path, which ran first.
 *
 * This is the part with no guest memory in it, so it can be checked on a
 * computer (tests/shuffle). */
#ifndef JSRF_SHUFFLE_H
#define JSRF_SHUFFLE_H

#include <stdint.h>

/* The hold's budget, in mover updates: four seconds at the game's rate. */
#define SHUFFLE_BAR_FULL 240
/* How long a refill's flash lasts on the HUD, in mover updates. */
#define SHUFFLE_FLASH_FRAMES 12

typedef struct {
    uint32_t who;       /* whose slide the hold belongs to; 0 when none */
    int bar;            /* updates of hold left; the hold stands while > 0 */
    int banked;         /* the bar ran out and the combo was banked */
    unsigned used;      /* the trick types that have refilled: bits 1 and 2 */
    int flash;          /* updates the refill flash has left */
} ShuffleHold;

/* A slide begins (the game's own entry, or the landing's made one): the
 * hold is fresh, both trick types can refill it, nothing banked. */
static inline void shuffle_begin(ShuffleHold *h, uint32_t who)
{
    h->who = who;
    h->bar = SHUFFLE_BAR_FULL;
    h->banked = 0;
    h->used = 0;
    h->flash = 0;
}

/* The slide is over: the hold goes with it. */
static inline void shuffle_end(ShuffleHold *h)
{
    h->who = 0;
    h->bar = 0;
    h->banked = 0;
    h->used = 0;
    h->flash = 0;
}

/* Whether the combo end and the clears stand down for this skater now.
 * The caller still checks the guest slide flag itself: the hold stands
 * only while the slide does. */
static inline int shuffle_hold_stands(const ShuffleHold *h, uint32_t who)
{
    return who != 0 && h->who == who && !h->banked && h->bar > 0;
}

/* One mover pass of a slide with the hold live: the bar drains, and the
 * flash with it. Returns 1 on the pass the bar empties, when the caller
 * banks the combo with the game's own call; the hold stands down from
 * then on, though the slide itself runs on as a plain slide. */
static inline int shuffle_bar_step(ShuffleHold *h)
{
    if (!h->who || h->banked) return 0;
    if (h->flash > 0) h->flash--;
    if (h->bar <= 0) return 0;
    if (--h->bar == 0) {
        h->banked = 1;
        return 1;
    }
    return 0;
}

/* A trick button pressed during the slide: its type (1 or 2) refills the
 * bar to full, once a slide. Returns 1 when it did. After the bank there
 * is no combo left to hold, so a press buys nothing. */
static inline int shuffle_refill(ShuffleHold *h, int type)
{
    const unsigned bit = type == 1 ? 1u : type == 2 ? 2u : 0u;
    if (!bit || !h->who || h->banked || (h->used & bit)) return 0;
    h->used |= bit;
    h->bar = SHUFFLE_BAR_FULL;
    h->flash = SHUFFLE_FLASH_FRAMES;
    return 1;
}

/* The SPEED row at an entry, on what the entry wrote: the deceleration
 * scales against the row (200% bleeds half as fast, 50% twice), and the
 * entry loss is refunded or taken again by the same share, so the speed
 * kept moves with the bleed. 100% writes nothing. */
static inline void shuffle_scale_entry(float *speed, float *decel, float loss, int pct)
{
    if (pct == 100) return;
    *speed += loss * (1.0f - 100.0f / (float)pct);
    if (*speed < 0) *speed = 0;
    *decel *= 100.0f / (float)pct;
}

/* The turn a frame of lean steering made, scaled by the STEERING row. */
static inline int32_t shuffle_steer_delta(int32_t delta, int pct)
{
    return delta * pct / 100;
}

/* The deceleration after a boost is fed into the slide: the slide's own
 * rule, the speed over the character's divisor, under the SPEED row. */
static inline float shuffle_boost_decel(float speed, float divisor, int pct)
{
    return -(speed / divisor) * (100.0f / (float)pct);
}

#endif
