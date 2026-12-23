/* Host test for port/recomp_neg_cache.h: the negative cache behind
 * recomp_lookup_manual. Proves the contract the wiring relies on:
 * a stored miss hits, nothing else does -- not an unstored VA, not a
 * colliding VA (a collision costs a re-walk, never a wrong answer),
 * and not VA 0. */
#include <stdio.h>
#include <string.h>

#include "recomp_neg_cache.h"

static int failures;
static int checks;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); \
    } \
} while (0)

static uint32_t table[RECOMP_NEG_CACHE_SLOTS];

static void clear(void)
{
    memset(table, 0, sizeof table);
}

/* Two distinct VAs that hash to the same slot. */
static void find_collision(uint32_t *a, uint32_t *b)
{
    uint32_t seen[RECOMP_NEG_CACHE_SLOTS];
    memset(seen, 0, sizeof seen);
    for (uint32_t va = 0x00011000u; va < 0x00400000u; va += 4u) {
        unsigned idx = recomp_neg_cache_index(va);
        if (seen[idx]) {
            *a = seen[idx];
            *b = va;
            return;
        }
        seen[idx] = va;
    }
    *a = *b = 0;
}

int main(void)
{
    /* Every VA lands inside the table. */
    for (uint32_t va = 0; va < 0x01000000u; va += 0x1111u)
        CHECK(recomp_neg_cache_index(va) < RECOMP_NEG_CACHE_SLOTS);
    CHECK(recomp_neg_cache_index(0xFFFFFFFFu) < RECOMP_NEG_CACHE_SLOTS);

    /* An empty table hits nothing. */
    clear();
    CHECK(!recomp_neg_cache_hit(table, 0x00012340u));
    CHECK(!recomp_neg_cache_hit(table, 0x001A308Eu));

    /* A stored miss hits; its neighbours do not. */
    clear();
    recomp_neg_cache_store(table, 0x00012340u);
    CHECK(recomp_neg_cache_hit(table, 0x00012340u));
    CHECK(!recomp_neg_cache_hit(table, 0x00012344u));
    CHECK(!recomp_neg_cache_hit(table, 0x00013340u));

    /* Storing again is idempotent. */
    recomp_neg_cache_store(table, 0x00012340u);
    CHECK(recomp_neg_cache_hit(table, 0x00012340u));

    /* A collision never answers for the wrong VA: storing the second
     * evicts the first, and each checks as itself only. */
    {
        uint32_t a, b;
        find_collision(&a, &b);
        CHECK(a != 0 && b != 0 && a != b);
        CHECK(recomp_neg_cache_index(a) == recomp_neg_cache_index(b));
        clear();
        recomp_neg_cache_store(table, a);
        CHECK(recomp_neg_cache_hit(table, a));
        CHECK(!recomp_neg_cache_hit(table, b));
        recomp_neg_cache_store(table, b);
        CHECK(recomp_neg_cache_hit(table, b));
        CHECK(!recomp_neg_cache_hit(table, a));
    }

    /* VA 0 is the empty-slot value: never stored, never a hit. */
    clear();
    recomp_neg_cache_store(table, 0u);
    CHECK(!recomp_neg_cache_hit(table, 0u));

    /* Many misses coexist (direct-mapped losses aside, distinct
     * slots hold distinct VAs at once). */
    clear();
    {
        int stored = 0, hits = 0;
        for (uint32_t va = 0x00020000u; va < 0x00040000u; va += 0x1000u) {
            recomp_neg_cache_store(table, va);
            stored++;
        }
        for (uint32_t va = 0x00020000u; va < 0x00040000u; va += 0x1000u)
            if (recomp_neg_cache_hit(table, va))
                hits++;
        /* The stride-0x1000 VAs hash apart (index folds va>>12), so
         * all of them survive. */
        CHECK(hits == stored);
    }

    if (failures) {
        fprintf(stderr, "recomp_neg_cache: %d of %d checks FAILED\n",
                failures, checks);
        return 1;
    }
    printf("recomp_neg_cache: all %d checks passed\n", checks);
    return 0;
}
