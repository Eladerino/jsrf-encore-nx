/* tests/cheats -- the pure decisions of Cheats batch 1 (port/cheats.h):
 * the button index mapping, the no-damage amount gate, the stage
 * unlock's type gate, the save-block latch machine, the restart
 * apply decision, and the position-slot record (round trip plus the
 * same-stage restore decision). Synthetic values only. */
#include <stdio.h>
#include <string.h>
#include "cheats.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define CHECKF(a, b) CHECK((a) > (b) - 1e-4f && (a) < (b) + 1e-4f)

static void test_button_map(void)
{
    int s = -1, g = -1;
    CHECK(cheats_button_indices(CHEATS_BTN_HEALTH, &s, &g) == 1);
    CHECK(s == 1 && g == 0);            /* health := health cap */
    CHECK(cheats_button_indices(CHEATS_BTN_CANS, &s, &g) == 1);
    CHECK(s == 5 && g == 4);            /* cans := can cap */
    CHECK(cheats_button_indices(2, &s, &g) == 0);
    CHECK(cheats_button_indices(-1, &s, &g) == 0);
}

static void test_gate_amount(void)
{
    /* off: everything passes through, including 0 and negatives */
    CHECK(cheats_gate_amount(0, 0) == 0);
    CHECK(cheats_gate_amount(0, 250) == 250);
    CHECK(cheats_gate_amount(0, -30) == -30);
    CHECK(cheats_gate_amount(0, 2147483647) == 2147483647);
    /* on: every amount is zeroed */
    CHECK(cheats_gate_amount(1, 0) == 0);
    CHECK(cheats_gate_amount(1, 250) == 0);
    CHECK(cheats_gate_amount(1, -30) == 0);
    CHECK(cheats_gate_amount(1, 2147483647) == 0);
}

static void test_unlock_gate(void)
{
    int type;
    for (type = 0; type < 8; type++) {
        CHECK(cheats_unlock_forced(0, type) == 0);
        CHECK(cheats_unlock_forced(1, type) == (type == 3));
    }
}

static void test_latch(void)
{
    cheats_save_latch l = { 0 };
    CHECK(cheats_latch_blocked(&l) == 0);
    cheats_latch_on_load(&l);                    /* load while unarmed: still clear */
    CHECK(cheats_latch_blocked(&l) == 0);
    cheats_latch_arm(&l);
    CHECK(cheats_latch_blocked(&l) == 1);
    cheats_latch_arm(&l);                        /* arming twice stays armed */
    CHECK(cheats_latch_blocked(&l) == 1);
    cheats_latch_on_load(&l);                    /* a load replaces the bits: clears */
    CHECK(cheats_latch_blocked(&l) == 0);
    cheats_latch_arm(&l);
    CHECK(cheats_latch_blocked(&l) == 1);        /* and it can arm again */
}

static void test_restart_apply(void)
{
    CHECK(cheats_restart_apply(0, 0x10001u) == 0);
    CHECK(cheats_restart_apply(0, CHEATS_TITLE_MISSION) == 0);
    CHECK(cheats_restart_apply(1, CHEATS_TITLE_MISSION) == 0);   /* holds at title */
    CHECK(cheats_restart_apply(1, 0x10001u) == 1);
    CHECK(cheats_restart_apply(1, 0u) == 1);
}

static void test_slot_round_trip(void)
{
    cheats_slot in, out;
    char line[160];
    memset(&in, 0, sizeof in);
    in.used = 1;
    snprintf(in.name, sizeof in.name, "Dogenzaka Hill");
    in.stage = 0x0001000Cu;
    in.pos[0] = -123.25f; in.pos[1] = 45.5f; in.pos[2] = 0.125f;
    in.yaw = -123456;
    CHECK(cheats_slot_format(&in, line, sizeof line) == 1);
    CHECK(cheats_slot_parse(line, &out) == 1);
    CHECK(out.used == 1);
    CHECK(out.stage == in.stage);
    CHECKF(out.pos[0], in.pos[0]);
    CHECKF(out.pos[1], in.pos[1]);
    CHECKF(out.pos[2], in.pos[2]);
    CHECK(out.yaw == in.yaw);
    CHECK(strcmp(out.name, in.name) == 0);
    /* the restore decision: same stage only, and only when filled */
    CHECK(cheats_slot_restore_ok(&out, in.stage) == 1);
    CHECK(cheats_slot_restore_ok(&out, in.stage + 1) == 0);
    CHECK(cheats_slot_restore_ok(&out, 0u) == 0);
    {
        cheats_slot empty;
        memset(&empty, 0, sizeof empty);
        CHECK(cheats_slot_restore_ok(&empty, in.stage) == 0);
        CHECK(cheats_slot_format(&empty, line, sizeof line) == 0);
    }
    CHECK(cheats_slot_restore_ok(NULL, in.stage) == 0);
}

static void test_slot_parse_refusals(void)
{
    cheats_slot out;
    CHECK(cheats_slot_parse("", &out) == 0);
    CHECK(cheats_slot_parse("garbage", &out) == 0);
    CHECK(cheats_slot_parse("v2|0001000C|1,2,3|4|Name", &out) == 0);
    CHECK(cheats_slot_parse("v1|0001000C|1,2|4|Name", &out) == 0);
    CHECK(cheats_slot_parse("v1|XYZ|1,2,3|4|Name", &out) == 0);
    CHECK(cheats_slot_parse(NULL, &out) == 0);
}

static void test_slot_name_sanitised(void)
{
    cheats_slot in, out;
    char line[160];
    memset(&in, 0, sizeof in);
    in.used = 1;
    snprintf(in.name, sizeof in.name, "Bad|Name\nHere");
    in.stage = 7u;
    in.pos[0] = 1.0f; in.pos[1] = 2.0f; in.pos[2] = 3.0f; in.yaw = 42;
    CHECK(cheats_slot_format(&in, line, sizeof line) == 1);
    CHECK(strchr(line + 3, '|') != NULL);        /* the separators survive */
    CHECK(cheats_slot_parse(line, &out) == 1);
    CHECK(strcmp(out.name, "Bad Name Here") == 0);
}

int main(void)
{
    test_button_map();
    test_gate_amount();
    test_unlock_gate();
    test_latch();
    test_restart_apply();
    test_slot_round_trip();
    test_slot_parse_refusals();
    test_slot_name_sanitised();
    if (fails) { fprintf(stderr, "cheats: %d failures\n", fails); return 1; }
    printf("cheats: all checks passed\n");
    return 0;
}
