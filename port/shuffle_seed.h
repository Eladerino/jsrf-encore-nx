/* shuffle_seed.h -- reseeding the game's own shuffle from the
 * clock (master list item 39, second half).
 *
 * The game's rand is one LCG over a single state word at guest
 * 0x251F28 (sub_00066950, inlined at every call site the generated
 * code shows):
 *
 *     state = (state * 141 + 971) & 0x7FFF
 *
 * and the stage dispatcher's shuffle path (sub_00117350, for a
 * request id of 0x50..0x63: set = id - 0x50) turns it into a pick:
 * the state steps once, scales by 1/32768 into [0,1), multiplies
 * by the set's song count (at 0x1D37F0[set]) and truncates, and
 * the id comes out of the table at 0x1D37F4[set * 11 + index].
 * The state starts at the same value every boot and the call
 * sequence up to the first shuffled pick is fixed, so the first
 * song after load is always the same. On the console the state
 * had drifted with real time by then; here it cannot.
 *
 * The reseed writes a clock-mixed value into that one word, once
 * per area entry (the flow wrapper's mission change, beside the
 * district consumer that already keys on it), so the shuffle --
 * and everything else the game rolls for -- starts from a new
 * place each area, the way timing alone used to arrange. The
 * mixing, the step and the pick model live here as pure functions
 * so a computer can check them (tests/shuffle_seed); the write
 * itself is a few lines in recomp_manual.c.
 */
#ifndef JSRF_SHUFFLE_SEED_H
#define JSRF_SHUFFLE_SEED_H

#include <stdint.h>

#define SHUFFLE_RAND_STATE_ADDR 0x251F28u

/* The game's own step, exactly as sub_00066950 computes it. */
static inline uint32_t shuffle_lcg_step(uint32_t state)
{
    return (state * 141u + 971u) & 0x7FFFu;
}

/* The dispatcher's pick for a set of count songs, from the state
 * one step has just produced: the float scale and the truncation,
 * with the dispatcher's own clamp (an index of count reads the
 * table's next slot, as it does in the game). count <= 0 cannot
 * happen in the game (its sets are populated); it reads as 0. */
static inline int shuffle_pick_index(uint32_t state, int count)
{
    int idx;
    if (count <= 0) return 0;
    idx = (int)((double)count * ((double)state / 32768.0));
    if (idx >= count) idx = count;
    if (idx < 0) idx = 0;
    return idx;
}

/* A clock reading (wall seconds, wall microseconds) folded into
 * a 15-bit LCG state. splitmix32 spreads neighbouring seconds
 * apart; eight warm steps of the game's own LCG then decorrelate
 * the stored state from the raw mix, so two boots a second apart
 * do not walk the same opening picks. */
static inline uint32_t shuffle_seed_from_clock(uint32_t secs, uint32_t usecs)
{
    uint32_t z = secs * 1000003u ^ usecs;
    int i;
    z = (z ^ (z >> 16)) * 0x21F0AAADu;
    z = (z ^ (z >> 15)) * 0x735A2D97u;
    z = z ^ (z >> 15);
    z &= 0x7FFFu;
    for (i = 0; i < 8; i++) z = shuffle_lcg_step(z);
    return z;
}

/* Once per area entry: fires when the mission becomes a new
 * nonzero value, and remembers it. */
struct shuffle_reseed { uint32_t mission; };
static inline int shuffle_reseed_check(struct shuffle_reseed *r,
                                       uint32_t mission)
{
    if (!mission || mission == r->mission) return 0;
    r->mission = mission;
    return 1;
}

#endif /* JSRF_SHUFFLE_SEED_H */
