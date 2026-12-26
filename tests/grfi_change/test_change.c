/* tests/grfi_change -- host tests for port/grfi_change.h, the pure
 * half of CHANGE GRAFFITI (row 1080).
 *
 * Everything here is synthetic: a dummy save object (the two equip
 * grids with sentinel values in the cells the feature must never
 * touch), a hand-set unlock bitset, and a fake saved-design probe.
 * Covers the identity model (a stock index and a slot number are
 * different designs even when the numbers coincide), the list
 * building from the proven producers (unlock bits, probe results,
 * the ledger's imported marks), the grid write against the dummy
 * object, the gate table, and the request's 3-second time box.
 */
#include <stdio.h>
#include <string.h>

#include "grfi_change.h"

static int failures;
#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while (0)

/* ---- the identity model and the unlock bits -------------------- */

static void test_unlock(void)
{
    uint32_t bits[8];
    int i;
    for (i = 0; i < 8; i++) bits[i] = 0;
    /* Unlock S items 0 and 11, M item 27 (the last of the class),
     * and bit 200 (past the 140 used: a bit the game never offers). */
    bits[(1 * 28 + 0) >> 5] |= 1u << ((1 * 28 + 0) & 31);
    bits[(1 * 28 + 11) >> 5] |= 1u << ((1 * 28 + 11) & 31);
    bits[(2 * 28 + 27) >> 5] |= 1u << ((2 * 28 + 27) & 31);
    bits[200 >> 5] |= 1u << (200 & 31);

    CHECK(grfi_change_stock_unlocked(bits, 1, 0) == 1);
    CHECK(grfi_change_stock_unlocked(bits, 1, 11) == 1);
    CHECK(grfi_change_stock_unlocked(bits, 1, 12) == 0);
    CHECK(grfi_change_stock_unlocked(bits, 2, 27) == 1);
    CHECK(grfi_change_stock_unlocked(bits, 0, 0) == 0);
    /* Out-of-range asks are refused, never read out of the set. */
    CHECK(grfi_change_stock_unlocked(bits, 5, 0) == 0);
    CHECK(grfi_change_stock_unlocked(bits, 1, 28) == 0);
    CHECK(grfi_change_stock_unlocked(bits, -1, 0) == 0);

    CHECK(grfi_change_stock_value(1, 11) == 39);
    CHECK(grfi_change_stock_value(2, 27) == 83);
    CHECK(grfi_change_stock_value(4, 27) == 139);
}

static void test_list(void)
{
    uint32_t bits[8];
    grfi_change_saved saved[5];
    grfi_pick out[40];
    int i, n;

    for (i = 0; i < 8; i++) bits[i] = 0;
    bits[(1 * 28 + 0) >> 5] |= 1u << ((1 * 28 + 0) & 31);
    bits[(1 * 28 + 11) >> 5] |= 1u << ((1 * 28 + 11) & 31);

    /* Probe order is slot order; kinds interleave. Slot 39 is a
     * saved S design whose number equals stock No. 12's value:
     * the pair keeps them apart. */
    saved[0].slot = 200; saved[0].kind = 2; saved[0].imported = 0;
    saved[1].slot = 41;  saved[1].kind = 1; saved[1].imported = 1;
    saved[2].slot = 7;   saved[2].kind = 1; saved[2].imported = 0;
    saved[3].slot = 39;  saved[3].kind = 1; saved[3].imported = 0;
    saved[4].slot = 280; saved[4].kind = 1; saved[4].imported = 0;

    n = grfi_change_build_list(1, bits, saved, 5, out, 40);
    CHECK(n == 5);
    CHECK(out[0].value == 28 && out[0].custom == 0);   /* stock item 0 */
    CHECK(out[1].value == 39 && out[1].custom == 0);   /* stock No. 12 */
    CHECK(out[2].value == 7 && out[2].custom == 1);
    CHECK(out[3].value == 39 && out[3].custom == 1);   /* saved slot 39 */
    CHECK(out[4].value == 41 && out[4].custom == 1);
    /* Slot 280 is past the game's cap and never offered; slot 200
     * is another size's design and not in this list. */

    {
        grfi_pick stock39, saved39, absent;
        stock39.value = 39; stock39.custom = 0;
        saved39.value = 39; saved39.custom = 1;
        absent.value = 40; absent.custom = 0;
        CHECK(grfi_change_find(out, n, stock39) == 1);
        CHECK(grfi_change_find(out, n, saved39) == 3);
        CHECK(grfi_change_find(out, n, absent) == -1);
    }

    /* An empty class lists nothing. */
    n = grfi_change_build_list(3, bits, saved, 5, out, 40);
    CHECK(n == 0);
    /* A bad class lists nothing. */
    CHECK(grfi_change_build_list(5, bits, saved, 5, out, 40) == 0);
}

static void test_labels(void)
{
    char buf[64];
    grfi_pick stock12, saved41;
    stock12.value = grfi_change_stock_value(1, 11); stock12.custom = 0;
    saved41.value = 41; saved41.custom = 1;

    grfi_change_pick_label(stock12, 1, buf, sizeof buf);
    CHECK(strcmp(buf, "No. 12") == 0);
    grfi_change_pick_label(saved41, 1, buf, sizeof buf);
    CHECK(strcmp(buf, "GRAFFITI042") == 0);
    grfi_change_pick_describe(stock12, 1, buf, sizeof buf);
    CHECK(strcmp(buf, "S stock No. 12") == 0);
    grfi_change_pick_describe(saved41, 1, buf, sizeof buf);
    CHECK(strcmp(buf, "S GRAFFITI042 (saved 41)") == 0);
    grfi_change_pick_tail(saved41, 1, buf, sizeof buf);
    CHECK(strcmp(buf, "GRAFFITI042 (saved 41)") == 0);
}

/* ---- the grid write against a dummy save object ---------------- */

static void test_apply(void)
{
    grfi_change_grids g;
    int p, r, c;
    grfi_pick stock12, saved41;
    stock12.value = grfi_change_stock_value(1, 11); stock12.custom = 0;
    saved41.value = 41; saved41.custom = 1;

    for (p = 0; p < 2; p++)
        for (r = 0; r < 4; r++)
            for (c = 0; c < 5; c++) {
                g.value[p][r][c] = 1000 + p * 100 + r * 10 + c;
                g.custom[p][r][c] = (p + r + c) & 1;
            }

    grfi_change_apply(&g, 1, saved41);
    CHECK(g.value[0][0][1] == 41 && g.custom[0][0][1] == 1);
    grfi_change_apply(&g, 1, stock12);
    CHECK(g.value[0][0][1] == 39 && g.custom[0][0][1] == 0);

    /* Every other cell is exactly as it was: rows 1..3 are the
     * rebuild's refill business, page 1 is the versus side, and
     * the builder's fallback for a vanished saved design lives in
     * the builder, not here. */
    for (p = 0; p < 2; p++)
        for (r = 0; r < 4; r++)
            for (c = 0; c < 5; c++) {
                if (p == 0 && r == 0 && c == 1) continue;
                CHECK(g.value[p][r][c] == 1000 + p * 100 + r * 10 + c);
                CHECK(g.custom[p][r][c] == ((p + r + c) & 1));
            }

    /* The neighbouring player cells are untouched too. */
    CHECK(g.value[0][0][0] == 1000 && g.value[0][0][4] == 1004);
}

/* ---- the gate table --------------------------------------------- */

static grfi_change_env good_env(void)
{
    grfi_change_env e;
    memset(&e, 0, sizeof e);
    e.guest_ready = 1;
    e.accessors_linked = 1;
    e.in_play = 1;
    e.obj7_idle = 1;
    e.design_read = 1;
    return e;
}

static void test_gates(void)
{
    grfi_change_env e = good_env();
    CHECK(grfi_change_gates_missing(&e) == 0);

    e = good_env(); e.guest_ready = 0;
    CHECK(grfi_change_gates_missing(&e) == GRFI_GATE_GUEST);
    e = good_env(); e.accessors_linked = 0;
    CHECK(grfi_change_gates_missing(&e) == GRFI_GATE_ACCESSORS);
    e = good_env(); e.importer_running = 1;
    CHECK(grfi_change_gates_missing(&e) == GRFI_GATE_IMPORTER);
    e = good_env(); e.removal_pending = 1;
    CHECK(grfi_change_gates_missing(&e) == GRFI_GATE_REMOVAL);
    e = good_env(); e.scan_in_flight = 1;
    CHECK(grfi_change_gates_missing(&e) == GRFI_GATE_SCAN);
    e = good_env(); e.screen_open = 1;
    CHECK(grfi_change_gates_missing(&e) == GRFI_GATE_SCREEN);
    e = good_env(); e.in_play = 0;
    CHECK(grfi_change_gates_missing(&e) == GRFI_GATE_INPLAY);
    e = good_env(); e.race_or_scene = 1;
    CHECK(grfi_change_gates_missing(&e) == GRFI_GATE_RACE);
    e = good_env(); e.spray_active = 1;
    CHECK(grfi_change_gates_missing(&e) == GRFI_GATE_SPRAY);
    e = good_env(); e.obj7_idle = 0;
    CHECK(grfi_change_gates_missing(&e) == GRFI_GATE_OBJ7);
    e = good_env(); e.design_read = 0;
    CHECK(grfi_change_gates_missing(&e) == GRFI_GATE_READ);

    /* Several closed gates report together. */
    e = good_env(); e.design_read = 0; e.spray_active = 1; e.obj7_idle = 0;
    CHECK(grfi_change_gates_missing(&e) ==
          (GRFI_GATE_READ | GRFI_GATE_SPRAY | GRFI_GATE_OBJ7));
    CHECK(grfi_change_gates_missing(NULL) != 0);
}

/* ---- the request's time box ------------------------------------- */

static void test_request(void)
{
    grfi_change_req r;
    grfi_pick p;
    p.value = 41; p.custom = 1;
    memset(&r, 0, sizeof r);

    /* Nothing armed: steps are quiet. */
    CHECK(grfi_change_req_step(&r, 10.0, 0) == GRFI_STEP_WAIT);
    CHECK(grfi_change_req_rebuild_step(&r, 1) == GRFI_STEP_WAIT);

    /* Armed at t=10: the deadline is 13. Gates closed: wait,
     * then lapse whole once past it. */
    grfi_change_req_arm(&r, 1, p, 10.0);
    CHECK(r.active == 1 && r.cls == 1 && r.pick.value == 41);
    CHECK(grfi_change_req_step(&r, 11.0, GRFI_GATE_OBJ7) == GRFI_STEP_WAIT);
    CHECK(r.active == 1);
    CHECK(grfi_change_req_step(&r, 13.0, GRFI_GATE_OBJ7) == GRFI_STEP_WAIT);
    CHECK(grfi_change_req_step(&r, 13.01, GRFI_GATE_OBJ7 | GRFI_GATE_SPRAY) == GRFI_STEP_LAPSE);
    CHECK(r.active == 0);
    /* A lapsed request stays lapsed, even if the moment clears. */
    CHECK(grfi_change_req_step(&r, 14.0, 0) == GRFI_STEP_WAIT);

    /* A wall being sprayed, or a slow drive, alone: up to 20 seconds. */
    grfi_change_req_arm(&r, 1, p, 50.0);
    CHECK(grfi_change_req_step(&r, 69.0, GRFI_GATE_SPRAY | GRFI_GATE_READ) == GRFI_STEP_WAIT);
    CHECK(grfi_change_req_step(&r, 70.0, 0) == GRFI_STEP_LAND);
    grfi_change_req_arm(&r, 1, p, 50.0);
    CHECK(grfi_change_req_step(&r, 70.01, GRFI_GATE_SPRAY) == GRFI_STEP_LAPSE);

    /* A safe moment inside the box lands, even at the deadline. */
    grfi_change_req_arm(&r, 1, p, 20.0);
    CHECK(grfi_change_req_step(&r, 21.5, GRFI_GATE_SPRAY) == GRFI_STEP_WAIT);
    CHECK(grfi_change_req_step(&r, 23.0, 0) == GRFI_STEP_LAND);
    CHECK(r.active == 0);

    /* Landed with the rebuild accepted at once: nothing owed. */
    grfi_change_req_landed(&r, 1);
    CHECK(r.rebuild_owed == 0);
    CHECK(grfi_change_req_rebuild_step(&r, 1) == GRFI_STEP_WAIT);

    /* Landed with the start refused: the rebuild is owed, and
     * retried when object 7 is idle (the stock screen's own
     * state-0x18 retry), never while it is busy. */
    grfi_change_req_arm(&r, 1, p, 30.0);
    CHECK(grfi_change_req_step(&r, 30.5, 0) == GRFI_STEP_LAND);
    grfi_change_req_landed(&r, 0);
    CHECK(r.rebuild_owed == 1);
    CHECK(grfi_change_req_rebuild_step(&r, 0) == GRFI_STEP_WAIT);
    CHECK(grfi_change_req_rebuild_step(&r, 1) == GRFI_STEP_START);
    grfi_change_req_rebuild_done(&r);
    CHECK(r.rebuild_owed == 0);
    CHECK(grfi_change_req_rebuild_step(&r, 1) == GRFI_STEP_WAIT);
}

int main(void)
{
    test_unlock();
    test_list();
    test_labels();
    test_apply();
    test_gates();
    test_request();
    if (failures) {
        fprintf(stderr, "grfi_change: %d failure(s)\n", failures);
        return 1;
    }
    printf("grfi_change: all checks passed\n");
    return 0;
}
