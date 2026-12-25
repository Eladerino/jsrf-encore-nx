/* Run with: python tests/shuffle_seed/run.py
 *
 * The shuffle reseed (port/shuffle_seed.h) without the game:
 * the LCG step is the game's own (sub_00066950: state * 141 + 971,
 * masked to 15 bits), the pick model is the stage dispatcher's
 * (step, scale by the set's count, truncate, clamp), a clock seed
 * is 15-bit and well spread (neighbouring seconds walk different
 * opening picks), and the reseed fires once per new nonzero
 * mission.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shuffle_seed.h"

static void fail(const char *what)
{
    fprintf(stderr, "FAIL %s\n", what);
    exit(1);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    if (!strcmp(name, "lcg")) {
        /* hand-computed from the game's own constants */
        if (shuffle_lcg_step(0) != 971u) fail("step from 0");
        if (shuffle_lcg_step(1) != 1112u) fail("step from 1");
        if (shuffle_lcg_step(971) != 6810u) fail("step from 971");
        if (shuffle_lcg_step(0x7FFFu) !=
            ((0x7FFFu * 141u + 971u) & 0x7FFFu)) fail("step wraps at 15 bits");
        printf("lcg: the game's step, exact\n");
    } else if (!strcmp(name, "pick")) {
        int count;
        for (count = 1; count <= 11; count++) {
            uint32_t st;
            for (st = 0; st < 0x8000u; st += 97u) {
                int idx = shuffle_pick_index(st, count);
                if (idx < 0 || idx > count) fail("pick out of range");
            }
        }
        if (shuffle_pick_index(0, 8) != 0) fail("pick at state 0");
        if (shuffle_pick_index(0x7FFFu, 8) != 7) fail("pick at top state");
        if (shuffle_pick_index(0x4000u, 8) != 4) fail("pick at half state");
        if (shuffle_pick_index(12345u, 0) != 0) fail("pick of no songs");
        printf("pick: in range, ends and middle exact\n");
    } else if (!strcmp(name, "seed")) {
        /* a minute of neighbouring seconds, at a few microsecond
         * offsets: the first pick of a 9-song set must not be one
         * fixed song, and seeds must stay 15-bit */
        int seen[10] = { 0 };
        uint32_t sec;
        int distinct = 0, i;
        for (sec = 1700000000u; sec < 1700000060u; sec++) {
            uint32_t seed = shuffle_seed_from_clock(sec, 250000u);
            int idx;
            if (seed & ~0x7FFFu) fail("seed wider than the state");
            idx = shuffle_pick_index(shuffle_lcg_step(seed), 9);
            if (idx < 0 || idx > 9) fail("seeded pick out of range");
            seen[idx] = 1;
        }
        for (i = 0; i < 10; i++) distinct += seen[i];
        if (distinct < 6) fail("neighbouring seconds barely spread");
        if (shuffle_seed_from_clock(1700000000u, 250000u)
         == shuffle_seed_from_clock(1700000001u, 250000u))
            fail("adjacent seconds, same seed");
        printf("seed: 15-bit, neighbouring seconds spread (%d/10 first picks)\n",
               distinct);
    } else if (!strcmp(name, "reseed")) {
        struct shuffle_reseed r = { 0 };
        if (shuffle_reseed_check(&r, 0)) fail("no mission, no reseed");
        if (!shuffle_reseed_check(&r, 0x5A)) fail("first mission reseeds");
        if (shuffle_reseed_check(&r, 0x5A)) fail("same mission, no reseed");
        if (!shuffle_reseed_check(&r, 0x6E)) fail("new mission reseeds");
        if (shuffle_reseed_check(&r, 0)) fail("zero mission, no reseed");
        if (shuffle_reseed_check(&r, 0x6E)) fail("back to same, no reseed");
        printf("reseed: once per new nonzero mission\n");
    } else {
        fprintf(stderr, "unknown case %s\n", name);
        return 1;
    }
    return 0;
}
