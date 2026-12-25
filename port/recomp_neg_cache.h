/**
 * A negative cache for recomp_lookup_manual (port/recomp_manual.c):
 * the guest VAs that missed everything, remembered, so the next
 * indirect call to the same VA does not walk the miss path again.
 *
 * recomp_lookup_manual runs first in recomp_icall_resolve, and a miss
 * there walks the seeded and hole tables' binary searches before
 * falling through to the generated table. Only generated-table HITS
 * are ever cached at the call site; a VA that misses everything paid
 * the full walk on every indirect call, forever -- and indirect calls
 * to never-resolving VAs are not rare (the icall_kfirst note in
 * recomp_manual.c counts ~184 kernel calls a frame that used to walk
 * all the miss paths). This cache remembers the "no".
 *
 * Placement is the safety property: recomp_manual.c consults the
 * cache AFTER hud_producer_hook, so a HUD hook's answer can never be
 * shadowed by a remembered "no", and stores only on the full-walk
 * miss return, which is downstream of the manual_on gate -- so the
 * first store can only happen after the environment has fixed what
 * the walk consults, and every cached answer is one the walk itself
 * produced. The tables the walk searches are static for the life of
 * the process, so a remembered miss cannot go stale; there is
 * deliberately no invalidation API.
 *
 * Shape: direct-mapped, one word per slot, lock-free. Two guest
 * threads resolving at once can race a store; the worst case is a
 * lost entry and one more walk, never a wrong answer -- a hit
 * requires the slot to hold exactly the VA asked about, and
 * collisions only ever cost a re-walk. VA 0 is never stored (it is
 * the empty-slot value, and page zero is never a function).
 *
 * The mechanism follows the shape JuMatt's Unleashed 0.6.11 took for
 * the same cost (his count: the skipped misses were 6% of the game
 * thread in 99th Street; Encore has no profile isolating the figure
 * here). The implementation is Encore's own, and the placement after
 * the HUD hook is Encore's construction difference, made because the
 * hook's answers here are not build-static.
 */

#ifndef RECOMP_NEG_CACHE_H
#define RECOMP_NEG_CACHE_H

#include <stdint.h>

#define RECOMP_NEG_CACHE_SLOTS 4096u

/* The slot a VA hashes to: the page-ish bits folded down, so the
 * sequential function addresses that dominate the miss traffic do
 * not pile onto neighbouring slots. */
static inline unsigned recomp_neg_cache_index(uint32_t va)
{
    return (unsigned)((va ^ (va >> 12)) & (RECOMP_NEG_CACHE_SLOTS - 1u));
}

/* 1 if this VA is a remembered miss. */
static inline int recomp_neg_cache_hit(uint32_t *table, uint32_t va)
{
    if (!va)
        return 0;
    return __atomic_load_n(&table[recomp_neg_cache_index(va)],
                           __ATOMIC_RELAXED) == va;
}

/* Remember a miss. */
static inline void recomp_neg_cache_store(uint32_t *table, uint32_t va)
{
    if (!va)
        return;
    __atomic_store_n(&table[recomp_neg_cache_index(va)], va,
                     __ATOMIC_RELAXED);
}

#endif /* RECOMP_NEG_CACHE_H */
