/* grfi_random.h -- RANDOM GRAFFITI, Phase 1: the Slot Shuffle.
 *
 * The feature is spriteice's (JSRF-PC): designs drawn from the
 * player's own pool instead of the garage's one pick per size.
 * Encore's is a re-implementation in its own code and idioms, and
 * the introducing change carries the credit: design by
 * spriteice/JSRF-PC. The design record is
 * RANDOM-GRAFFITI-SPEC-2026-12-26.md in the lane record; this is
 * its Phase 1 (section 5), the small half, built first because the
 * pool and the draw are shared with Phase 2 untouched.
 *
 * What Phase 1 is, plainly: at each area load, one design is drawn
 * from the pool for each size and written into that size's cell --
 * the player's page 0, row 0 cells, the same five the game's own
 * graffiti screen writes -- through CHANGE GRAFFITI's shipped
 * write path (the cell writes, then the design into the live
 * sheet). Every spot of a size then shows the area's pick, and
 * already-sprayed spots of that size follow it, because spots
 * render from the shared sheet. The area's picks become the
 * player's picks, kept when the game saves; the menu's hint says
 * so. What Phase 1 is NOT: the per-spot deal. Two different
 * designs of one size live in one level is Phase 2, which widens
 * the slot itself; nothing here deals per spot, and no text for
 * this phase claims it does.
 *
 * The pure half lives here: the pool (per size, from the same
 * producers CHANGE GRAFFITI's lists are built from -- the unlock
 * set and the saved-design probe -- filtered by the POOL row's
 * source) and the draw (the game's own LCG from shuffle_seed.h,
 * stepped once per size, with no immediate repetition where the
 * pool allows). The wiring in recomp_manual.c supplies the
 * snapshot and lands the picks. Everything here is host-tested
 * (tests/grfi_random).
 */
#ifndef JSRF_GRFI_RANDOM_H
#define JSRF_GRFI_RANDOM_H

#include <stdint.h>

#include "grfi_change.h"    /* grfi_pick, grfi_change_build_list,
                             * GRFI_CHANGE_CLASSES, GRFI_SLOTS */
#include "shuffle_seed.h"   /* shuffle_lcg_step, shuffle_pick_index */

/* The POOL row's sources, in the row's own order. The setting's
 * stored value is one of these; anything else reads as BOTH. */
enum {
    GRFI_RANDOM_UNLOCKED = 0,   /* the stock designs the player has unlocked */
    GRFI_RANDOM_OWN      = 1,   /* the player's saved designs, imported tags among them */
    GRFI_RANDOM_BOTH     = 2    /* the two together: the shipped default */
};

/* The largest pool a size can hold: its stock designs plus every
 * saved slot there is. Scratch and pool buffers are this big. */
#define GRFI_RANDOM_POOL_MAX (GRFI_SLOTS + GRFI_CHANGE_PER_CLASS)

/* Identity is the pair (grfi_change.h): a stock index and a slot
 * number can coincide numerically and are different designs. */
static int grfi_random_pick_equal(grfi_pick a, grfi_pick b)
{
    return a.value == b.value && a.custom == b.custom;
}

/* One size's pool: the class's pick list (grfi_change_build_list,
 * the game's own order) with the source filter laid over it --
 * UNLOCKED keeps the stock designs, OWN keeps the saved ones
 * (imported tags are saved designs the ledger knows; the probe's
 * enumeration already carries them, and they are in by default),
 * BOTH keeps the list whole. scratch holds the unfiltered list
 * and must have room for GRFI_RANDOM_POOL_MAX picks. Returns the
 * count stored in out (at most max); a size with nothing in the
 * selected source returns 0, and the caller keeps the garage's
 * design for that size -- the draw never invents a design, and
 * never deals an unowned one. */
static int grfi_random_pool(int cls, const uint32_t bits[8],
                            const grfi_change_saved *saved, int nsaved,
                            int src, grfi_pick *out, int max,
                            grfi_pick *scratch)
{
    int total, n = 0, i;
    if (cls < 0 || cls >= GRFI_CHANGE_CLASSES || !out || max <= 0 ||
        !scratch)
        return 0;
    if (src != GRFI_RANDOM_UNLOCKED && src != GRFI_RANDOM_OWN)
        src = GRFI_RANDOM_BOTH;
    total = grfi_change_build_list(cls, bits, saved, nsaved, scratch,
                                   GRFI_RANDOM_POOL_MAX);
    for (i = 0; i < total; i++) {
        if (src == GRFI_RANDOM_UNLOCKED && scratch[i].custom) continue;
        if (src == GRFI_RANDOM_OWN && !scratch[i].custom) continue;
        if (n < max) out[n] = scratch[i];
        n++;
    }
    return n < max ? n : max;
}

/* One draw from a pool. *state is the caller's LCG state (seeded
 * from the clock by shuffle_seed_from_clock); it steps once per
 * draw, the game's own step, and the index comes from the game's
 * scale-and-truncate pick model, with shuffle_pool_draw's clamp:
 * an index of n reads back to the last entry, there being no next
 * slot to read. When the pool holds more than the previous pick,
 * the draw never repeats it: a draw landing on it takes the next
 * entry instead, so an area's shuffle visibly changes a size
 * whenever the pool gives it a choice. Returns 1 and fills *out,
 * or 0 when the pool is empty (the caller keeps what the size
 * already has). */
static int grfi_random_draw(uint32_t *state, const grfi_pick *pool,
                            int n, grfi_pick prev, int have_prev,
                            grfi_pick *out)
{
    int idx;
    if (!state || !pool || !out || n <= 0) return 0;
    *state = shuffle_lcg_step(*state);
    idx = shuffle_pick_index(*state, n);
    if (idx >= n) idx = n - 1;
    if (have_prev && n > 1 && grfi_random_pick_equal(pool[idx], prev))
        idx = (idx + 1) % n;
    *out = pool[idx];
    return 1;
}

/* The whole area draw: one pick per size from the snapshot's
 * producers, against the cells the snapshot read. want[] takes
 * each size's drawn design (or its current pick, where the pool
 * is empty or the draw is the current pick again); change[]
 * marks the sizes whose cell actually moves. The state steps
 * once per size that has a pool. Returns how many sizes change.
 * poolbuf and scratch are the caller's buffers, each with room
 * for GRFI_RANDOM_POOL_MAX picks. */
static int grfi_random_plan(uint32_t *state, const uint32_t bits[8],
                            const grfi_change_saved *saved, int nsaved,
                            int src,
                            const grfi_pick current[GRFI_CHANGE_CLASSES],
                            grfi_pick want[GRFI_CHANGE_CLASSES],
                            int change[GRFI_CHANGE_CLASSES],
                            grfi_pick *poolbuf, grfi_pick *scratch)
{
    int cls, nchange = 0;
    for (cls = 0; cls < GRFI_CHANGE_CLASSES; cls++) {
        int n = grfi_random_pool(cls, bits, saved, nsaved, src,
                                 poolbuf, GRFI_RANDOM_POOL_MAX, scratch);
        grfi_pick drawn;
        want[cls] = current[cls];
        change[cls] = 0;
        if (!grfi_random_draw(state, poolbuf, n, current[cls], 1,
                              &drawn))
            continue;               /* empty pool: the garage pick stays */
        want[cls] = drawn;
        change[cls] = !grfi_random_pick_equal(drawn, current[cls]);
        if (change[cls]) nchange++;
    }
    return nchange;
}

#endif /* JSRF_GRFI_RANDOM_H */
