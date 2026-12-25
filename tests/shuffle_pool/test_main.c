/* Run with: python tests/shuffle_pool/run.py
 *
 * The cross-pool shuffle draw (port/shuffle_pool.h) without the
 * game: GAME ONLY never leaves the game's list, CUSTOM ONLY never
 * leaves the folder, BOTH lands on both sides weighted by what
 * each holds, an empty scoped pool reports back instead of
 * inventing a pick, and a seed replays exactly.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shuffle_pool.h"

static void fail(const char *what)
{
    fprintf(stderr, "FAIL %s\n", what);
    exit(1);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    if (!strcmp(name, "game")) {
        int hits[20] = { 0 };
        uint32_t st = 12345u;
        int i;
        for (i = 0; i < 20000; i++) {
            struct shuffle_pool_pick p;
            if (!shuffle_pool_draw(&st, SHUFFLE_POOL_GAME_ONLY, 20, 5, &p))
                fail("game draw came back empty");
            if (p.custom) fail("game only drew a custom track");
            if (p.index < 0 || p.index >= 20) fail("game index out of range");
            hits[p.index]++;
        }
        for (i = 0; i < 20; i++)
            if (!hits[i]) fail("game list not fully drawn");
        printf("game: game only, the whole list drawn\n");
    } else if (!strcmp(name, "custom")) {
        int hits[5] = { 0 };
        uint32_t st = 12345u;
        int i;
        for (i = 0; i < 20000; i++) {
            struct shuffle_pool_pick p;
            if (!shuffle_pool_draw(&st, SHUFFLE_POOL_CUSTOM_ONLY, 20, 5, &p))
                fail("custom draw came back empty");
            if (!p.custom) fail("custom only drew a game track");
            if (p.index < 0 || p.index >= 5) fail("custom index out of range");
            hits[p.index]++;
        }
        for (i = 0; i < 5; i++)
            if (!hits[i]) fail("custom folder not fully drawn");
        printf("custom: custom only, the whole folder drawn\n");
    } else if (!strcmp(name, "both")) {
        int ghits[20] = { 0 }, chits[5] = { 0 };
        uint32_t st = 777u;
        long game_total = 0;
        double share;
        int i;
        for (i = 0; i < 25000; i++) {
            struct shuffle_pool_pick p;
            if (!shuffle_pool_draw(&st, SHUFFLE_POOL_BOTH, 20, 5, &p))
                fail("both draw came back empty");
            if (p.custom) {
                if (p.index < 0 || p.index >= 5) fail("custom index out of range");
                chits[p.index]++;
            } else {
                if (p.index < 0 || p.index >= 20) fail("game index out of range");
                ghits[p.index]++;
                game_total++;
            }
        }
        for (i = 0; i < 20; i++)
            if (!ghits[i]) fail("both: a game track never drawn");
        for (i = 0; i < 5; i++)
            if (!chits[i]) fail("both: a custom track never drawn");
        share = (double)game_total / 25000.0;
        if (share < 0.74 || share > 0.86)
            fail("both: the draw is not weighted by pool size");
        printf("both: both sides, weighted by what each holds (game %.3f)\n",
               share);
    } else if (!strcmp(name, "degrade")) {
        struct shuffle_pool_pick p;
        uint32_t st = 42u;
        int i;
        /* BOTH with an empty folder is the game's list alone. */
        for (i = 0; i < 2000; i++) {
            if (!shuffle_pool_draw(&st, SHUFFLE_POOL_BOTH, 20, 0, &p))
                fail("both/empty folder came back empty");
            if (p.custom) fail("both/empty folder drew a custom track");
            if (p.index < 0 || p.index >= 20) fail("game index out of range");
        }
        /* CUSTOM ONLY with an empty folder reports back. */
        if (shuffle_pool_draw(&st, SHUFFLE_POOL_CUSTOM_ONLY, 20, 0, &p))
            fail("custom only/empty folder invented a pick");
        /* Nothing anywhere: every scope reports back. */
        if (shuffle_pool_draw(&st, SHUFFLE_POOL_GAME_ONLY, 0, 0, &p))
            fail("empty world, game scope invented a pick");
        if (shuffle_pool_draw(&st, SHUFFLE_POOL_CUSTOM_ONLY, 0, 0, &p))
            fail("empty world, custom scope invented a pick");
        if (shuffle_pool_draw(&st, SHUFFLE_POOL_BOTH, 0, 0, &p))
            fail("empty world, both scope invented a pick");
        if (shuffle_pool_draw(&st, SHUFFLE_POOL_GAME_ONLY, 0, 5, &p))
            fail("game scope with no game tracks invented a pick");
        /* CUSTOM ONLY with no game tracks still draws the folder. */
        if (!shuffle_pool_draw(&st, SHUFFLE_POOL_CUSTOM_ONLY, 0, 5, &p))
            fail("custom only with no game tracks came back empty");
        if (!p.custom || p.index < 0 || p.index >= 5)
            fail("custom only with no game tracks drew wrong");
        /* An out-of-range scope reads as GAME ONLY. */
        if (!shuffle_pool_draw(&st, 7, 20, 5, &p))
            fail("unknown scope came back empty");
        if (p.custom) fail("unknown scope did not read as game only");
        printf("degrade: empty pools fall back, never a dead draw\n");
    } else if (!strcmp(name, "repeat")) {
        struct shuffle_pool_pick a[100], b[100];
        uint32_t sa = 999u, sb = 999u;
        int i;
        for (i = 0; i < 100; i++)
            if (!shuffle_pool_draw(&sa, SHUFFLE_POOL_BOTH, 20, 5, &a[i]))
                fail("repeat run A came back empty");
        for (i = 0; i < 100; i++)
            if (!shuffle_pool_draw(&sb, SHUFFLE_POOL_BOTH, 20, 5, &b[i]))
                fail("repeat run B came back empty");
        for (i = 0; i < 100; i++)
            if (a[i].custom != b[i].custom || a[i].index != b[i].index)
                fail("the same seed drew differently");
        printf("repeat: a seed replays exactly\n");
    } else {
        fprintf(stderr, "unknown case %s\n", name);
        return 1;
    }
    return 0;
}
