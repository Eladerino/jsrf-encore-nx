/* Host tests for the pure pieces of port/ach_probe.h: popcount
 * ranges, the designs layout, the Test Run stats, the blank-save
 * score and the counter delta rule. */
#include <stdio.h>
#include <string.h>
#include "ach_probe.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static void set_bit(uint32_t *words, unsigned idx) { words[idx >> 5] |= 1u << (idx & 31); }

int main(void)
{
    /* range popcounts over bank 3's layout */
    {
        uint32_t w[16];
        unsigned i;
        memset(w, 0, sizeof w);
        for (i = 0; i < 13; i++) set_bit(w, i);                    /* tapes 0..12 */
        for (i = 0; i < 65; i++) set_bit(w, 0xC0 + i);            /* challenges */
        for (i = 0; i < 13; i++) set_bit(w, 0x1A0 + i);           /* tutorials */
        for (i = 0; i < 13; i++) set_bit(w, 0x180 + i);           /* tut unlocks */
        CHECK(achp_range_popcount(w, ACHP_TAPES_FIRST, ACHP_TAPES_COUNT) == 13);
        CHECK(achp_range_popcount(w, ACHP_CHAL_FIRST, ACHP_CHAL_COUNT) == 65);
        CHECK(achp_range_popcount(w, ACHP_TUT_FIRST, ACHP_TUT_COUNT) == 13);
        CHECK(achp_range_popcount(w, ACHP_TUT_UNLOCK, ACHP_TUT_COUNT) == 13);
        CHECK(achp_bank_popcount(w) == 13 + 65 + 13 + 13);
        /* the challenge range is exactly 0xC0..0x100 inclusive */
        CHECK(ACHP_CHAL_FIRST + ACHP_CHAL_COUNT - 1 == 0x100);
        /* a bit just outside a range does not count */
        memset(w, 0, sizeof w);
        set_bit(w, 0x1AD);
        CHECK(achp_range_popcount(w, ACHP_TUT_FIRST, ACHP_TUT_COUNT) == 0);
        set_bit(w, 0x101);
        CHECK(achp_range_popcount(w, ACHP_CHAL_FIRST, ACHP_CHAL_COUNT) == 0);
    }
    /* designs: group*28+item over +0xF8 */
    {
        uint32_t d[8];
        unsigned g;
        memset(d, 0, sizeof d);
        for (g = 0; g < 5; g++) set_bit(d, g * 28 + 3);
        set_bit(d, 139);                       /* last used bit */
        set_bit(d, 200);                       /* beyond the 140: not counted */
        CHECK(achp_designs_total(d) == 6);
        for (g = 0; g < 5; g++) CHECK(achp_designs_group(d, g) == (g == 4 ? 2 : 1));
        CHECK(achp_designs_group(d, 5) == 0);
        memset(d, 0xFF, sizeof d);
        CHECK(achp_designs_total(d) == 140);
    }
    /* Test Run stats: both representations counted */
    {
        achp_tr_entry e[ACHP_TR_COUNT];
        unsigned v5, b5;
        int32_t mx;
        memset(e, 0, sizeof e);
        e[0].value = 5;
        e[1].bytes[2] = 5;
        e[2].value = 123456;
        achp_tr_stats(e, ACHP_TR_COUNT, &v5, &b5, &mx);
        CHECK(v5 == 1 && b5 == 1 && mx == 123456);
        {
            int32_t grid[40];
            unsigned c5;
            int32_t gmx;
            memset(grid, 0, sizeof grid);
            grid[7] = 5; grid[9] = -3;
            achp_grid_stats(grid, 40, &c5, &gmx);
            CHECK(c5 == 1 && gmx == 5);
        }
    }
    /* blank / swapped save */
    {
        achp_save_view v;
        memset(&v, 0, sizeof v);
        CHECK(achp_save_blank(&v) == 1);
        v.chapter = 3;
        CHECK(achp_save_blank(&v) == 0);
        memset(&v, 0, sizeof v);
        v.design_words[0] = 0xFFFFF;           /* the 20 starters alone un-blank it */
        CHECK(achp_save_blank(&v) == 0);
    }
    /* counter delta: rises credit, drops are resets */
    CHECK(achp_counter_delta(10, 25) == 15);
    CHECK(achp_counter_delta(10, 10) == 0);
    CHECK(achp_counter_delta(25, 3) == 0);
    if (fails) { fprintf(stderr, "ach_probe: %d failures\n", fails); return 1; }
    printf("ach_probe: all checks passed\n");
    return 0;
}
