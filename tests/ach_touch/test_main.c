/* test_main.c -- the inlay card's touch hit areas, against the
 * layout port/ach_card.c draws (see port/ach_touch.h). */
#include <stdio.h>

#include "ach_touch.h"

static int fails;

static void eq(int got, int want, const char *what)
{
    if (got != want) {
        printf("FAIL %s: got %d, want %d\n", what, got, want);
        fails++;
    }
}

int main(void)
{
    /* Row centres: column k starts at card x 346 + k*441, its
     * rows at y 128 + r*42.5, band centre +21. */
    eq(ach_hit_track(346 + 195, 128 + 21, 0), 0, "A1 centre");
    eq(ach_hit_track(787 + 195, 128 + 21, 0), 10, "B1 centre");
    eq(ach_hit_track(346 + 195, 128 + 9 * 42.5f + 21, 0), 9, "A10 centre");
    eq(ach_hit_track(787 + 195, 128 + 9 * 42.5f + 21, 0), 19, "B10 centre");
    eq(ach_hit_track(346 + 195, 128 + 21, 1), 20, "C1 centre");
    eq(ach_hit_track(787 + 195, 128 + 9 * 42.5f + 21, 1), 39, "D10 centre");

    /* Row edges and misses. */
    eq(ach_hit_track(346, 128, 0), 0, "A1 top-left corner");
    eq(ach_hit_track(541, 169, 0), 0, "just under row 1 is still its band");
    eq(ach_hit_track(345.9f, 149, 0), -1, "left of column A");
    eq(ach_hit_track(760, 149, 0), -1, "between the columns");
    eq(ach_hit_track(541, 127.9f, 0), -1, "above the first row");
    eq(ach_hit_track(541, 553, 0), -1, "below the last row's band");
    eq(ach_hit_track(541, 600, 0), -1, "the detail pane is not a row");
    eq(ach_hit_track(150, 149, 0), -1, "the left rail is not a row");

    /* Side letters: centres at (96, 344 + i*45), lamps and the
     * count running right to x 288. */
    eq(ach_hit_side(96, 344), 0, "A letter");
    eq(ach_hit_side(96, 389), 1, "B letter");
    eq(ach_hit_side(96, 434), 2, "C letter");
    eq(ach_hit_side(96, 479), 3, "D letter");
    eq(ach_hit_side(200, 344), 0, "A's lamps");
    eq(ach_hit_side(280, 479), 3, "D's count");
    eq(ach_hit_side(400, 344), -1, "right of the rail");
    eq(ach_hit_side(96, 300), -1, "above A");
    eq(ach_hit_side(96, 510), -1, "below D");
    eq(ach_hit_side(150, 100), -1, "the cassette is not a side");

    if (fails) {
        printf("ach_touch: %d FAIL\n", fails);
        return 1;
    }
    printf("ach_touch: all checks passed\n");
    return 0;
}
