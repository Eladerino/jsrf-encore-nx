/* Run with: python tests/menu_dpad/run.py
 *
 * Dpad-while-open's host tests: the pure step machine in
 * port/menu_dpad.h, driven poll by poll with scripted stick positions
 * and times. The machine's contract: while a list menu is open, a push
 * steps once at once, repeats follow the guest's own cadence (250 ms,
 * shrinking a frame at a time to a 167 ms floor), a step is one poll's
 * bit and never a held bit, and a shut menu resets everything.
 *
 * Not covered here, stated plainly: the detection (recomp_manual.c's
 * stamps and xbox_guest_list_menu_open) and the Android glue
 * (jsrf_android.c's masking of the Java d-pad bits and centring of the
 * stick) are not host-compilable; they are covered by the Android build
 * and by Brandon's hands-on check (title menu, garage, track list).
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "menu_dpad.h"

static menu_dpad d;
static int failures;

#define CHECK(cond) do { \
    if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

int main(void)
{
    int i;

    /* 1. Menu shut: a held stick steps nothing, however long. */
    menu_dpad_reset(&d);
    for (i = 0; i < 200; i++)
        CHECK(menu_dpad_poll(&d, 0, 32767, 1000 + (uint32_t)i * 16, 0) == 0);

    /* 2. Engage up: the first poll steps, then the guest's cadence --
     * 250 ms, shrinking 17 ms a step to the 167 ms floor. Each step is
     * due at the previous step's time plus the gap in force, and lands
     * on the first poll at or after its due time (polls here: 16 ms). */
    menu_dpad_reset(&d);
    {
        uint32_t due_t = 1000, gap = MENU_DPAD_DELAY_MS;
        int steps = 0, i2;
        for (i2 = 0; i2 < 220; i2++) {
            uint32_t t = 1000 + (uint32_t)i2 * 16;
            unsigned bits = menu_dpad_poll(&d, 0, 32767, t, 1);
            CHECK((bits & ~MENU_DPAD_UP) == 0);
            if (bits & MENU_DPAD_UP) {
                CHECK(t >= due_t && t < due_t + 16);
                due_t = t + gap;
                gap = gap > MENU_DPAD_FLOOR_MS + MENU_DPAD_SHRINK_MS
                          ? gap - MENU_DPAD_SHRINK_MS : MENU_DPAD_FLOOR_MS;
                steps++;
            }
        }
        CHECK(steps >= 12);
        CHECK(gap == MENU_DPAD_FLOOR_MS);   /* the floor was reached */
    }

    /* 3. Release stops the steps; a fresh push steps at once. */
    menu_dpad_reset(&d);
    CHECK(menu_dpad_poll(&d, 0, 32767, 5000, 1) == MENU_DPAD_UP);
    CHECK(menu_dpad_poll(&d, 0, 0, 5016, 1) == 0);
    CHECK(menu_dpad_poll(&d, 0, 0, 9000, 1) == 0);
    CHECK(menu_dpad_poll(&d, 0, 32767, 9016, 1) == MENU_DPAD_UP);

    /* 4. Hysteresis: past engage, a fall to between release and engage
     * keeps the direction (and its cadence); below release it lets go. */
    menu_dpad_reset(&d);
    CHECK(menu_dpad_poll(&d, 0, 20000, 1000, 1) == MENU_DPAD_UP);
    CHECK(menu_dpad_poll(&d, 0, 12000, 1016, 1) == 0);          /* resting, still held */
    CHECK(menu_dpad_poll(&d, 0, 12000, 1250, 1) == MENU_DPAD_UP); /* repeat on schedule */
    CHECK(menu_dpad_poll(&d, 0, 10000, 1266, 1) == 0);          /* below release: let go */
    CHECK(menu_dpad_poll(&d, 0, 12000, 2000, 1) == 0);          /* and stays let go */

    /* 5. Never engaged: below the engage line, nothing ever steps. */
    menu_dpad_reset(&d);
    for (i = 0; i < 200; i++)
        CHECK(menu_dpad_poll(&d, 0, 16000, 1000 + (uint32_t)i * 16, 1) == 0);

    /* 6. A flip steps the new direction at once. */
    menu_dpad_reset(&d);
    CHECK(menu_dpad_poll(&d, 0, 32767, 1000, 1) == MENU_DPAD_UP);
    CHECK(menu_dpad_poll(&d, 0, -32767, 1016, 1) == MENU_DPAD_DOWN);
    CHECK(menu_dpad_poll(&d, 0, -32767, 1032, 1) == 0);

    /* 7. Diagonal: both axes step together, then on their own clocks. */
    menu_dpad_reset(&d);
    CHECK(menu_dpad_poll(&d, 32767, 32767, 1000, 1) == (MENU_DPAD_RIGHT | MENU_DPAD_UP));
    CHECK(menu_dpad_poll(&d, 0, 32767, 1016, 1) == 0);          /* x let go, y held */
    CHECK(menu_dpad_poll(&d, 0, 32767, 1250, 1) == MENU_DPAD_UP);

    /* 8. The menu closing mid-hold resets: reopening with the stick
     * still held is a fresh push, not a resumed repeat. */
    menu_dpad_reset(&d);
    CHECK(menu_dpad_poll(&d, -32767, 0, 1000, 1) == MENU_DPAD_LEFT);
    CHECK(menu_dpad_poll(&d, -32767, 0, 1016, 0) == 0);         /* shut */
    CHECK(menu_dpad_poll(&d, -32767, 0, 1032, 1) == MENU_DPAD_LEFT);

    /* 9. Left and down engage on the negative side, with the sign
     * conventions the caller feeds (x: + right, y: + up). */
    menu_dpad_reset(&d);
    CHECK(menu_dpad_poll(&d, -32767, -32767, 1000, 1) == (MENU_DPAD_LEFT | MENU_DPAD_DOWN));

    if (failures) { printf("menu_dpad: %d FAILURES\n", failures); return 1; }
    printf("menu_dpad: all checks passed\n");
    return 0;
}
