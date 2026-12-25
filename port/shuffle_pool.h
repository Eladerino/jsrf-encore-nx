/* shuffle_pool.h -- which pool Encore's shuffle pick draws from
 * (the cross-pool extension of master list item 39).
 *
 * Item 39 reseeded the game's own shuffle, but that shuffle only
 * ever picks from the game's own tables: the stage dispatcher
 * (sub_00117350) makes its picks inside the game, from the set
 * tables at 0x1D37F0/0x1D37F4, and a custom track has no table id
 * to pick -- it rides the SET 01A carrier through the kernel's
 * redirect. The two paths cannot be interleaved at the
 * dispatcher's decision point either: substituting a custom file
 * there would mean calling PlayBGM back into the game's own music
 * request while it is still being processed, and the dispatcher
 * would go on believing the table id it picked is what plays.
 * Nor can a host-side rotation tell the picks apart after the
 * fact: at the sound manager watcher a shuffle pick looks exactly
 * like a mission's deliberate music change, so overriding the
 * game's next song would override music it chose on purpose.
 *
 * The one clean decision point the port owns is Encore's own
 * shuffle pick: the Music page's RANDOM TRACK. This header is its
 * pool draw. The scope says which pools are in (GAME ONLY is the
 * standing behaviour and the default); the draw is weighted by
 * what each pool holds, and it runs on item 39's discipline -- a
 * clock-mixed seed (shuffle_seed_from_clock) stepped by the game's
 * own LCG (shuffle_lcg_step), indexed by the dispatcher's
 * scale-and-truncate pick model. No new rand source. The decision
 * is pure so a computer can check it (tests/shuffle_pool); the
 * menu glue is a few lines in nv2a_dk_menu.c, and a win on either
 * side goes through that side's own commit -- track_set for a
 * game track, custom_set for a custom file -- so the latch, the
 * mix reconciliation and the log lines are the picks' own.
 *
 * District assignments are not a pool and are untouched: an
 * assigned area still plays its assignment on entry, ahead of
 * any manual pick, exactly as the district consumer ranks them.
 */
#ifndef JSRF_SHUFFLE_POOL_H
#define JSRF_SHUFFLE_POOL_H

#include <stdint.h>
#include "shuffle_seed.h"

enum shuffle_pool_scope {
    SHUFFLE_POOL_GAME_ONLY   = 0,   /* the game's tracks: the default */
    SHUFFLE_POOL_CUSTOM_ONLY = 1,   /* the player's custom tracks */
    SHUFFLE_POOL_BOTH        = 2    /* the union, weighted by size */
};

/* A draw's answer: which pool, and the index into it. */
struct shuffle_pool_pick { int custom; int index; };

/* One draw. *state is the caller's LCG state, seeded from the
 * clock by shuffle_seed_from_clock; it steps once per draw, the
 * game's own step, and the index comes from the dispatcher's
 * scale-and-truncate model (shuffle_pick_index). One difference
 * from the dispatcher's model, deliberate: an index of the total
 * clamps back to the last entry here, where the dispatcher's own
 * clamp reads its table's next slot -- a pool draw has no next
 * slot to read, so the last entry takes that 1-in-32768 weight.
 *
 * The scoped total is the sum of the pools the scope admits; a
 * pool the scope admits but that is empty contributes nothing,
 * so BOTH with an empty custom folder is the game's list alone.
 * A scope outside the three named values reads as GAME ONLY.
 * Returns 1 and fills *out when a pick exists, 0 when the scoped
 * total is empty (CUSTOM ONLY with no custom tracks, or no
 * tracks at all) -- the caller falls back. */
static inline int shuffle_pool_draw(uint32_t *state, int scope,
                                    int game_count, int custom_count,
                                    struct shuffle_pool_pick *out)
{
    int g = game_count, c = custom_count, total, idx;
    if (scope != SHUFFLE_POOL_CUSTOM_ONLY && scope != SHUFFLE_POOL_BOTH)
        scope = SHUFFLE_POOL_GAME_ONLY;
    if (scope == SHUFFLE_POOL_CUSTOM_ONLY) g = 0;
    if (scope == SHUFFLE_POOL_GAME_ONLY) c = 0;
    if (g < 0) g = 0;
    if (c < 0) c = 0;
    total = g + c;
    if (total <= 0) return 0;
    *state = shuffle_lcg_step(*state);
    idx = shuffle_pick_index(*state, total);
    if (idx >= total) idx = total - 1;
    if (idx < g) { out->custom = 0; out->index = idx; }
    else         { out->custom = 1; out->index = idx - g; }
    return 1;
}

#endif /* JSRF_SHUFFLE_POOL_H */
