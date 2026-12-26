/* tests/grfi_random -- host tests for port/grfi_random.h, the pure
 * half of RANDOM GRAFFITI Phase 1, the Slot Shuffle.
 *
 * Everything here is synthetic: a hand-set unlock bitset and a
 * fake saved-design probe, the same fixtures CHANGE GRAFFITI's
 * suite uses. Covers the pool (the shared enumeration with the
 * POOL row's source laid over it: unlocked stock, own saved --
 * imported tags among them -- or both; the empty pool), the draw
 * (the game's own LCG and pick model; no immediate repetition
 * where the pool allows; every entry reachable), and the plan
 * (one pick per size against the current cells; a size whose
 * pool is empty or single keeps or takes exactly what it must).
 * Phase 1 is one design per size per area; the per-spot deal is
 * Phase 2 and has no tests here because it has no code here.
 */
#include <stdio.h>
#include <string.h>

#include "grfi_random.h"

static int failures;
#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while (0)

static grfi_pick poolbuf[GRFI_RANDOM_POOL_MAX];
static grfi_pick scratch[GRFI_RANDOM_POOL_MAX];
static grfi_pick out[GRFI_RANDOM_POOL_MAX];

/* Unlock S items 0 and 11, L item 3; nothing else. */
static void fixture_bits(uint32_t bits[8])
{
    int i;
    for (i = 0; i < 8; i++) bits[i] = 0;
    bits[(1 * 28 + 0) >> 5] |= 1u << ((1 * 28 + 0) & 31);
    bits[(1 * 28 + 11) >> 5] |= 1u << ((1 * 28 + 11) & 31);
    bits[(3 * 28 + 3) >> 5] |= 1u << ((3 * 28 + 3) & 31);
}

/* Saved designs: slot 41 an S editor tag, slot 7 an S imported
 * tag, slot 200 an XL editor tag. */
static const grfi_change_saved fixture_saved[] = {
    { 41, 1, 0 },
    { 7, 1, 1 },
    { 200, 4, 0 },
};
#define FIXTURE_NSAVED 3

static int pool_has(const grfi_pick *pool, int n, int value, int custom)
{
    int i;
    for (i = 0; i < n; i++)
        if (pool[i].value == value && pool[i].custom == custom) return 1;
    return 0;
}

/* ---- the pool ------------------------------------------------- */

static void test_pool(void)
{
    uint32_t bits[8];
    int n;
    fixture_bits(bits);

    /* BOTH is the whole list, in the game's own order: unlocked
     * stock by item, then saved designs by slot. */
    n = grfi_random_pool(1, bits, fixture_saved, FIXTURE_NSAVED,
                         GRFI_RANDOM_BOTH, out, GRFI_RANDOM_POOL_MAX,
                         scratch);
    CHECK(n == 4);
    CHECK(out[0].value == 1 * 28 + 0 && !out[0].custom);
    CHECK(out[1].value == 1 * 28 + 11 && !out[1].custom);
    CHECK(out[2].value == 7 && out[2].custom);
    CHECK(out[3].value == 41 && out[3].custom);
    /* ... and it is exactly CHANGE GRAFFITI's list for the class:
     * the pool builder is the shared enumeration, not a second one. */
    {
        grfi_pick shared[GRFI_RANDOM_POOL_MAX];
        int m = grfi_change_build_list(1, bits, fixture_saved,
                                       FIXTURE_NSAVED, shared,
                                       GRFI_RANDOM_POOL_MAX);
        CHECK(m == n);
        CHECK(memcmp(shared, out, (size_t)n * sizeof(grfi_pick)) == 0);
    }

    /* UNLOCKED keeps only the stock designs. */
    n = grfi_random_pool(1, bits, fixture_saved, FIXTURE_NSAVED,
                         GRFI_RANDOM_UNLOCKED, out,
                         GRFI_RANDOM_POOL_MAX, scratch);
    CHECK(n == 2);
    CHECK(pool_has(out, n, 1 * 28 + 0, 0));
    CHECK(pool_has(out, n, 1 * 28 + 11, 0));
    CHECK(!pool_has(out, n, 7, 1));

    /* OWN keeps only the saved designs, imported tags among them
     * (the imported mark does not filter a design out). */
    n = grfi_random_pool(1, bits, fixture_saved, FIXTURE_NSAVED,
                         GRFI_RANDOM_OWN, out, GRFI_RANDOM_POOL_MAX,
                         scratch);
    CHECK(n == 2);
    CHECK(pool_has(out, n, 7, 1));
    CHECK(pool_has(out, n, 41, 1));
    CHECK(!pool_has(out, n, 1 * 28 + 0, 0));

    /* A class with only a stock unlock: OWN is empty there, and
     * an empty pool is the caller's keep-the-garage-pick case. */
    n = grfi_random_pool(3, bits, fixture_saved, FIXTURE_NSAVED,
                         GRFI_RANDOM_OWN, out, GRFI_RANDOM_POOL_MAX,
                         scratch);
    CHECK(n == 0);
    n = grfi_random_pool(3, bits, fixture_saved, FIXTURE_NSAVED,
                         GRFI_RANDOM_UNLOCKED, out,
                         GRFI_RANDOM_POOL_MAX, scratch);
    CHECK(n == 1 && out[0].value == 3 * 28 + 3 && !out[0].custom);

    /* A class with nothing at all: empty under every source. */
    {
        int src;
        for (src = 0; src <= 2; src++)
            CHECK(grfi_random_pool(0, bits, fixture_saved,
                                   FIXTURE_NSAVED, src, out,
                                   GRFI_RANDOM_POOL_MAX, scratch) == 0);
    }

    /* A source outside the three named values reads as BOTH. */
    n = grfi_random_pool(1, bits, fixture_saved, FIXTURE_NSAVED, 7,
                         out, GRFI_RANDOM_POOL_MAX, scratch);
    CHECK(n == 4);
    n = grfi_random_pool(1, bits, fixture_saved, FIXTURE_NSAVED, -1,
                         out, GRFI_RANDOM_POOL_MAX, scratch);
    CHECK(n == 4);

    /* Saved designs of another class never leak into this one. */
    n = grfi_random_pool(4, bits, fixture_saved, FIXTURE_NSAVED,
                         GRFI_RANDOM_BOTH, out, GRFI_RANDOM_POOL_MAX,
                         scratch);
    CHECK(n == 1 && out[0].value == 200 && out[0].custom);

    /* A bad class is an empty pool, not a crash. */
    CHECK(grfi_random_pool(5, bits, fixture_saved, FIXTURE_NSAVED,
                           GRFI_RANDOM_BOTH, out,
                           GRFI_RANDOM_POOL_MAX, scratch) == 0);
    CHECK(grfi_random_pool(-1, bits, fixture_saved, FIXTURE_NSAVED,
                           GRFI_RANDOM_BOTH, out,
                           GRFI_RANDOM_POOL_MAX, scratch) == 0);
}

/* ---- the draw ------------------------------------------------- */

static void test_draw(void)
{
    grfi_pick pool[4] = { { 10, 0 }, { 11, 0 }, { 12, 0 }, { 5, 1 } };
    grfi_pick got;
    uint32_t state;
    int i;

    /* An empty pool has no draw. */
    state = 12345u;
    CHECK(grfi_random_draw(&state, pool, 0, pool[0], 1, &got) == 0);
    CHECK(grfi_random_draw(&state, pool, -2, pool[0], 1, &got) == 0);

    /* A pool of one returns its only design, even when it is the
     * previous pick: repetition is only avoided where the pool
     * allows a choice. */
    state = 777u;
    CHECK(grfi_random_draw(&state, pool, 1, pool[0], 1, &got) == 1);
    CHECK(got.value == 10 && !got.custom);

    /* No immediate repetition: over many seeds and every choice
     * of previous pick, a pool of 2..4 never returns it. */
    {
        int n, p, seed;
        for (n = 2; n <= 4; n++)
            for (p = 0; p < n; p++)
                for (seed = 0; seed < 200; seed++) {
                    state = (uint32_t)(seed * 7919 + 13);
                    CHECK(grfi_random_draw(&state, pool, n, pool[p],
                                           1, &got) == 1);
                    CHECK(!grfi_random_pick_equal(got, pool[p]));
                }
    }

    /* Without a previous pick the draw is the plain LCG pick:
     * the state steps exactly once, by the game's own step. */
    state = 4242u;
    {
        uint32_t want_state = shuffle_lcg_step(4242u);
        int want_idx = shuffle_pick_index(want_state, 4);
        if (want_idx >= 4) want_idx = 3;
        CHECK(grfi_random_draw(&state, pool, 4, pool[0], 0,
                               &got) == 1);
        CHECK(state == want_state);
        CHECK(grfi_random_pick_equal(got, pool[want_idx]));
    }

    /* Every entry is reachable: a long run with no previous pick
     * lands on each of the four. */
    {
        int seen[4] = { 0, 0, 0, 0 };
        state = 99u;
        for (i = 0; i < 4000; i++) {
            int j;
            CHECK(grfi_random_draw(&state, pool, 4, pool[0], 0,
                                   &got) == 1);
            for (j = 0; j < 4; j++)
                if (grfi_random_pick_equal(got, pool[j])) seen[j]++;
        }
        for (i = 0; i < 4; i++) CHECK(seen[i] > 0);
    }

    /* Deterministic: the same seed walks the same draws. */
    {
        grfi_pick a[16], b[16];
        uint32_t sa = 20261226u, sb = 20261226u;
        for (i = 0; i < 16; i++)
            CHECK(grfi_random_draw(&sa, pool, 4, pool[0], 0,
                                   &a[i]) == 1);
        for (i = 0; i < 16; i++)
            CHECK(grfi_random_draw(&sb, pool, 4, pool[0], 0,
                                   &b[i]) == 1);
        CHECK(memcmp(a, b, sizeof a) == 0);
        CHECK(sa == sb);
    }

    /* Identity is the pair: a stock index and a slot number that
     * coincide numerically are different designs, so a pool
     * holding both can repeat the number but not the design. */
    {
        grfi_pick pair_pool[2] = { { 28, 0 }, { 28, 1 } };
        state = 5u;
        for (i = 0; i < 100; i++) {
            CHECK(grfi_random_draw(&state, pair_pool, 2,
                                   pair_pool[0], 1, &got) == 1);
            CHECK(got.value == 28 && got.custom == 1);
        }
    }
}

/* ---- the plan ------------------------------------------------- */

static void test_plan(void)
{
    uint32_t bits[8];
    grfi_pick current[GRFI_CHANGE_CLASSES];
    grfi_pick want[GRFI_CHANGE_CLASSES];
    int change[GRFI_CHANGE_CLASSES];
    uint32_t state;
    int n, i;
    fixture_bits(bits);
    for (i = 0; i < GRFI_CHANGE_CLASSES; i++) {
        current[i].value = i * 28 + 1;   /* a stock design per size */
        current[i].custom = 0;
    }

    /* Class S (1) has a pool of four whose current pick is in it:
     * the plan must move it (no-repeat). Class L (3) has a pool
     * of one, the unlock, which is not the current pick: it
     * takes it. Class XL (4) has a pool of one, its saved tag,
     * not current: it takes it. Classes SS (0) and M (2) have
     * empty pools: they keep the garage pick. */
    current[1].value = 1 * 28 + 0;       /* in S's pool */
    state = 31337u;
    n = grfi_random_plan(&state, bits, fixture_saved, FIXTURE_NSAVED,
                         GRFI_RANDOM_BOTH, current, want, change,
                         poolbuf, scratch);
    CHECK(n == 3);
    CHECK(change[0] == 0 && grfi_random_pick_equal(want[0], current[0]));
    CHECK(change[1] == 1 && !grfi_random_pick_equal(want[1], current[1]));
    CHECK(change[2] == 0 && grfi_random_pick_equal(want[2], current[2]));
    CHECK(change[3] == 1 && want[3].value == 3 * 28 + 3 && !want[3].custom);
    CHECK(change[4] == 1 && want[4].value == 200 && want[4].custom);

    /* S's new pick is one of its pool: stock 11, saved 7 or 41. */
    CHECK((want[1].value == 1 * 28 + 11 && !want[1].custom) ||
          (want[1].value == 7 && want[1].custom) ||
          (want[1].value == 41 && want[1].custom));

    /* Keep the BOTH plan's result for the re-plan below. */
    {
        grfi_pick want1[GRFI_CHANGE_CLASSES];
        grfi_pick want_own[GRFI_CHANGE_CLASSES];
        int change_own[GRFI_CHANGE_CLASSES];
        memcpy(want1, want, sizeof want1);

        /* With OWN as the source, S still moves (to a saved
         * design), L's stock-only pool is empty so L keeps its
         * pick, and XL still takes its saved tag: two changes. */
        state = 31337u;
        n = grfi_random_plan(&state, bits, fixture_saved,
                             FIXTURE_NSAVED, GRFI_RANDOM_OWN, current,
                             want_own, change_own, poolbuf, scratch);
        CHECK(n == 2);
        CHECK(change_own[1] == 1 && want_own[1].custom);
        CHECK(change_own[3] == 0 &&
              grfi_random_pick_equal(want_own[3], current[3]));
        CHECK(change_own[4] == 1 && want_own[4].value == 200 &&
              want_own[4].custom);

        /* A second plan against the first plan's result never
         * repeats a size whose pool gives it a choice: S moves
         * again, the single-entry sizes stay where they landed. */
        {
            grfi_pick want2[GRFI_CHANGE_CLASSES];
            int change2[GRFI_CHANGE_CLASSES];
            state = 777777u;
            n = grfi_random_plan(&state, bits, fixture_saved,
                                 FIXTURE_NSAVED, GRFI_RANDOM_BOTH,
                                 want1, want2, change2, poolbuf,
                                 scratch);
            CHECK(change2[1] == 1 &&
                  !grfi_random_pick_equal(want2[1], want1[1]));
            CHECK(change2[3] == 0 && change2[4] == 0);
            (void)n;
        }
    }

    /* Nothing unlocked and nothing saved: the plan is all keep,
     * whatever the source. */
    {
        uint32_t none[8];
        int src;
        for (i = 0; i < 8; i++) none[i] = 0;
        for (src = 0; src <= 2; src++) {
            state = 1u + (uint32_t)src;
            n = grfi_random_plan(&state, none, NULL, 0, src, current,
                                 want, change, poolbuf, scratch);
            CHECK(n == 0);
            for (i = 0; i < GRFI_CHANGE_CLASSES; i++)
                CHECK(change[i] == 0 &&
                      grfi_random_pick_equal(want[i], current[i]));
        }
    }
}

int main(void)
{
    test_pool();
    test_draw();
    test_plan();
    if (failures) {
        fprintf(stderr, "grfi_random: %d failure(s)\n", failures);
        return 1;
    }
    printf("grfi_random: pool, draw and plan all pass\n");
    return 0;
}
