/* The game's part, for tests/skater_swap/run.py. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "skater_swap.h"

#define RAM (8u << 20)
ptrdiff_t g_xbox_mem_offset;
size_t g_xbox_total_ram = RAM;
static uint8_t *m;
static double now;

#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

enum { GM = 0x300000, FLOW = 0x310000, FLOW2 = 0x312000, BIN = 0x320000, PLACES = 0x320400,
       DRV = 0x330000, CHR = 0x332000, TAG_A = 0x340000, TAG_B = 0x340200,
       MENU = 0x350000, CURSORS = 0x351000, ITEMS = 0x351100 };
#define MISSION 0x00020001u

static uint32_t rd(uint32_t a) { uint32_t v; memcpy(&v, m + a, 4); return v; }
static void wr(uint32_t a, uint32_t v) { memcpy(m + a, &v, 4); }
static void wf(uint32_t a, float v) { memcpy(m + a, &v, 4); }
static float rf(uint32_t a) { float v; memcpy(&v, m + a, 4); return v; }
static uint32_t var(uint32_t i) { return GM + 0x7868 + 4 * i; }
static uint32_t obj(uint32_t i) { return GM + 0x98 + 4 * i; }
static uint32_t place(uint32_t i) { return PLACES + 0x2C * i; }

static void places_write(void)
{
    uint32_t i, k;
    for (i = 0; i < 4; i++) {
        for (k = 0; k < 11; k++) wf(place(i) + 4 * k, 1000.0f * i + k);
        wr(place(i), i == 3 ? 1 : 2);   /* the last is only somewhere to go */
    }
}
static void flow_write(uint32_t f, uint32_t mission, uint32_t st)
{
    wr(f + 0x58, mission); wr(f + 0x5C, st); wr(f + 0x1038, 0); wr(f + 0x1040, BIN);
}
static void stand(float x, float y, float z, uint32_t angle, uint32_t move)
{
    wf(CHR + 0xCA4, x); wf(CHR + 0xCA8, y); wf(CHR + 0xCAC, z);
    wr(CHR + 0xCC0, angle); wr(CHR + 0xE50, move);
}
static void world(void)
{
    memset(m, 0, RAM);
    wr(0x22FCE0, GM);
    wr(obj(0xC), DRV); wr(obj(0x2C), CHR);
    wr(DRV, 0x1CD570); wr(DRV + 0x8AC, 0); wr(DRV + 0x8B4, 0); wr(DRV + 0x8D4, 0x2C);
    wr(0x251DE8 + 0x34, 0x1234);
    stand(5, 6, 7, 0x4000, 1);
    wr(BIN + 8, 0x08000000); wr(BIN + 0x3C, PLACES); wr(BIN + 0x40, 4);
    places_write();
    flow_write(FLOW, MISSION, 15);
    wr(0x2314B0 + 0x808, TAG_A);
    wr(TAG_A + 0xBC, 3); wr(TAG_A + 0x10C, TAG_B);                              /* a tag to spray */
    wr(TAG_B + 0xBC, 1); wr(TAG_B + 0xE4, 1); wr(TAG_B + 0xF8, 0x341000);       /* a change spot */
    wr(var(0x1B3), 0x80000000u); wr(var(0x198), 0xFFFFFFFFu); wr(var(0x0D), 2);
    wr(0x1EFFB0 + 0x14, 0x0000000Fu);
}

/* The game's update of the mission, as far as it matters here. */
static int refuse;
static uint32_t frame_on(uint32_t f, int pad)
{
    skater_swap_step(m, f, now, pad);
    now += 1.0 / 60;
    if (rd(f + 0x5C) == 109) {
        if (refuse) wr(f + 0x5C, 15);
        else {
            uint32_t at_spot = rd(var(0x1B3)) & 1, i;
            wr(MENU, 0x1CCD18); wr(MENU + 0xA0, CURSORS); wr(MENU + 0xA4, ITEMS);
            wr(MENU + 0x454, at_spot); wr(MENU + 0x458, 0);
            wr(CURSORS + 8, 3);
            for (i = 0; i < 4; i++) wr(ITEMS + 0x20 * i + 8, i > 1 || at_spot);
            wr(obj(0x1167), MENU);
            wr(f + 0x5C, 110);
        }
    }
    return skater_swap_after(m, f);
}
static uint32_t frames(uint32_t f, int n) { uint32_t p = 0; while (n-- > 0) p = frame_on(f, 0); return p; }
/* The pause screen goes, as its destructor leaves things. */
static void menu_gone(uint32_t next)
{
    if (rd(MENU + 0x454) == 1) wr(var(0x1B3), rd(var(0x1B3)) & ~1u);
    wr(obj(0x1167), 0);
    now += 2.0;
    skater_swap_step(m, FLOW, now, 0);
    wr(FLOW + 0x5C, next);
    skater_swap_after(m, FLOW);
}
static uint32_t ask(void) { skater_swap_request(); return frame_on(FLOW, 0); }
static void settle(void) { frames(FLOW, 90); CHECK(skater_swap_ready()); }

static uint8_t before[0x2C];
static int place_own(void) { return !memcmp(m + place(1), before, 0x2C); }
static int place_lent(float x, uint32_t angle)
{
    return rd(place(1)) == 0 && rf(place(1) + 8) == x && rd(place(1) + 0x14) == 0
        && rd(place(1) + 0x18) == angle && rd(place(1) + 0x1C) == 0;
}

static void t_open(void)
{
    CHECK(!skater_swap_ready());
    frames(FLOW, 30);
    CHECK(!skater_swap_ready());          /* a second into play first */
    settle();
    CHECK(rd(FLOW + 0x5C) == 15);         /* nothing happens unasked */
    CHECK(ask() == MENU);
    CHECK(rd(FLOW + 0x5C) == 110 && rd(CURSORS + 8) == 0);
    CHECK(rd(ITEMS + 8) == 1 && rd(ITEMS + 0x28) == 0);
    CHECK(rd(var(0x198)) == 1 && rd(FLOW + 0x103C) == 0);
    CHECK(!skater_swap_ready() && place_own());
}
static void t_spot(void)
{
    settle();
    wr(var(0x1B3), 0x80000001u); wr(var(0x198), 1);
    CHECK(ask() == MENU);
    CHECK(rd(ITEMS + 0x28) == 1);         /* saving is the game's to offer there */
    menu_gone(111);
    frame_on(FLOW, 0);
    CHECK(place_own());
}
static void change(int reload)
{
    CHECK(ask() == MENU);
    wr(var(0x0D), rd(var(0x0D)) ^ 1);
    menu_gone(111);
    CHECK(place_lent(5, 0x4000));
    if (reload) places_write();
    wr(obj(0xC), 0);
    flow_write(FLOW2, MISSION, 14);
    frame_on(FLOW2, 0);
    CHECK(place_lent(5, 0x4000));         /* what the spawn reads */
    wr(FLOW2 + 0x5C, 15);
    frame_on(FLOW2, 0);
    CHECK(place_lent(5, 0x4000));         /* no skater yet */
    wr(obj(0xC), DRV);
    frame_on(FLOW2, 0);
    CHECK(place_own() && rd(var(0x198)) == 0xFFFFFFFFu);
}
static void t_pick(void)
{
    settle(); change(0);
    flow_write(FLOW, MISSION, 15); settle(); change(1);
}
/* One skater asked for by number: the same chain, no page of the game's. */
static int walls;
void skater_swap_keep_walls(void) { CHECK(rd(FLOW + 0x5C) == 15); walls++; }
static uint32_t to(int id) { skater_swap_to(id); return frame_on(FLOW, 0); }
static void t_to(void)
{
    int turn;
    wr(FLOW + 0x50, 1); wr(FLOW + 0x54, 7);   /* this mission 1, the next one 7: the way back is this one */
    skater_swap_to(1);                    /* not ready yet: forgotten */
    settle();
    CHECK(rd(FLOW + 0x5C) == 15 && walls == 0);
    CHECK(skater_swap_have() == 0xF && skater_swap_me() == 2 && skater_swap_object(m, FLOW) == CHR);
    to(2); to(9); to(24); to(-1);         /* already them, not met yet, nobody */
    CHECK(rd(FLOW + 0x5C) == 15 && walls == 0 && place_own());
    for (turn = 0; turn < 2; turn++) {
        const int id = turn ? 3 : 0;
        settle();
        CHECK(to(id) == 0);
        CHECK(rd(FLOW + 0x5C) == 111 && rd(obj(0x1167)) == 0 && walls == turn + 1);
        CHECK(rd(var(0x1AC)) == (uint32_t)id && rd(var(0x198)) == 1 && rd(var(0x1B3)) == 0x80000000u);
        CHECK(rd(0x1EFFB0 + 8) == 1 && rd(0x1EFFB0 + 12) == 1);
        CHECK(place_lent(5, 0x4000) && !skater_swap_ready());
        skater_swap_to(1);                /* pressed again while it runs */
        wr(FLOW + 0x5C, 114); frame_on(FLOW, 0);
        CHECK(place_lent(5, 0x4000) && rd(var(0x1AC)) == (uint32_t)id);
        wr(var(0x0D), (uint32_t)id);
        wr(obj(0xC), 0);
        if (turn) places_write();
        flow_write(FLOW2, MISSION, 14); frame_on(FLOW2, 0);
        CHECK(place_lent(5, 0x4000));
        wr(FLOW2 + 0x5C, 15); wr(obj(0xC), DRV); frame_on(FLOW2, 0);
        CHECK(place_own() && rd(var(0x198)) == 0xFFFFFFFFu);
        frames(FLOW2, 90);
        CHECK(skater_swap_me() == id && rd(FLOW2 + 0x5C) == 15);
        flow_write(FLOW, MISSION, 15); wr(FLOW + 0x50, 1); wr(FLOW + 0x54, 7);   /* this mission 1, the next one 7: the way back is this one */
    }
    settle();
    skater_swap_to(1);
    wr(CHR + 0xE50, 11);                  /* in the air for good: it lapses */
    frames(FLOW, 200);
    wr(CHR + 0xE50, 1);
    frames(FLOW, 60);
    CHECK(rd(FLOW + 0x5C) == 15 && place_own());
    CHECK(ask() == MENU);                 /* the page still opens when asked for */
}
static void t_back(void)
{
    static uint8_t was[0x2000];
    settle();
    memcpy(was, m + var(0), sizeof was);
    CHECK(ask() == MENU);
    menu_gone(15);
    frame_on(FLOW, 0);
    CHECK(!memcmp(was, m + var(0), sizeof was) && place_own());
    settle();
    CHECK(ask() == MENU);
}
static void t_refused(void)
{
    settle();
    refuse = 1;
    CHECK(ask() == 0);
    CHECK(rd(var(0x1B3)) == 0x80000000u && rd(var(0x198)) == 0xFFFFFFFFu && place_own());
    refuse = 0;
    settle();
    CHECK(ask() == MENU);
}
static void t_gates(void)
{
    static const struct { uint32_t at, v; const char *what; } k[] = {
        { GM + 0x7868 + 4 * 0x1B3, 0, "no full pause" },
        { GM + 0x7868 + 4 * 0x1B3, 0xC0000000u, "race or test run" },
        { GM + 0x7868 + 4 * 0x1B4, 1, "countdown" },
        { GM + 0x98 + 4 * 0x1167, MENU, "pause screen up" },
        { GM + 0x98 + 4 * 0xC, 0, "no player" },
        { FLOW + 0x58, 0x5A, "title" },
        { FLOW + 0x5C, 18, "scene" },
        { FLOW + 0x1038, 1, "busy" },
        { BIN + 8, 0, "mission without a pause screen" },
        { DRV + 0x8B4, 3, "scripted" },
        { DRV + 0x8AC, 0xFFFFFFFFu, "no pad" },
        { 0x251DE8 + 0x34, 0, "pad unplugged" },
        { CHR + 0xE50, 11, "drowning" },
        { CHR + 0xE50, 16, "respawning" },
        { CHR + 0xE50, 23, "talking" },
        { TAG_B + 0xE4, 0, "no change spot" },
        { TAG_B + 0xBC, 3, "a spot with nowhere to start" },
        { TAG_B + 0xBC, 9, "a spot past the list" },
        { 0x1EFFB0 + 0x14, 0x4, "nobody else unlocked" },
    };
    size_t i;
    for (i = 0; i < sizeof k / sizeof k[0]; i++) {
        uint32_t f = FLOW, st;
        settle();
        skater_swap_request();            /* asked while it could, then it can't */
        world();
        wr(k[i].at, k[i].v);
        st = rd(f + 0x5C);
        frames(f, 240);
        skater_swap_request();
        frame_on(f, 0);
        if (skater_swap_ready() || rd(f + 0x5C) != st) { printf("opened: %s\n", k[i].what); exit(1); }
        world();
        frames(f, 90);
        CHECK(rd(f + 0x5C) == 15);        /* and the old request is gone */
    }
}
static void t_wait(void)
{
    int i;
    settle();
    skater_swap_request();
    for (i = 0; i < 60; i++) { frame_on(FLOW, 1); CHECK(rd(FLOW + 0x5C) == 15); }
    CHECK(frame_on(FLOW, 0) == MENU);     /* let go: now */
    menu_gone(15);
    settle();
    skater_swap_request();
    wr(CHR + 0xE50, 11);
    frames(FLOW, 60);
    wr(CHR + 0xE50, 1);
    CHECK(frame_on(FLOW, 0) == MENU);     /* on their feet in time */
    menu_gone(15);
    settle();
    skater_swap_request();
    wr(CHR + 0xE50, 11);
    frames(FLOW, 200);
    wr(CHR + 0xE50, 1);
    frames(FLOW, 60);
    CHECK(rd(FLOW + 0x5C) == 15);         /* too late */
    CHECK(ask() == MENU);
    skater_swap_request();                /* pressed again on the page itself */
    menu_gone(15);
    frames(FLOW, 90);
    CHECK(rd(FLOW + 0x5C) == 15);
}
static void t_elsewhere(void)
{
    uint8_t junk[0x2C];
    settle();
    CHECK(ask() == MENU);
    menu_gone(111);
    memset(junk, 0xAB, sizeof junk);
    memcpy(m + place(1), junk, sizeof junk);
    flow_write(FLOW2, 0x00030001, 14);
    frame_on(FLOW2, 0);
    wr(FLOW2 + 0x5C, 15);
    frames(FLOW2, 90);
    CHECK(!memcmp(m + place(1), junk, sizeof junk));
    places_write();
    frame_on(FLOW2, 0);
    CHECK(skater_swap_ready());           /* and it is ready for the next one */
}
static void t_ground(void)
{
    settle();
    stand(50, 90, 70, 0x100, 2);          /* in the air */
    CHECK(ask() == MENU);
    menu_gone(111);
    CHECK(place_lent(5, 0x4000));
    world(); flow_write(FLOW2, MISSION, 15); frame_on(FLOW2, 0);
    flow_write(FLOW, MISSION, 15);
    stand(50, 90, 70, 0x100, 1);
    wr(CHR + 0xA8C, 0x55);                /* riding something, since this area began */
    settle();
    CHECK(ask() == MENU);
    menu_gone(111);
    frame_on(FLOW, 0);
    CHECK(place_own());                   /* so back to the change spot */
}
static void t_broken(void)
{
    static const uint32_t at[] = { 0x22FCE0, FLOW + 0x1040, BIN + 0x3C, BIN + 0x40, GM + 0x98 + 4 * 0xC,
                                   DRV + 0x8D4, DRV + 0x8AC, TAG_A + 0x10C, 0x2314B0 + 0x808 };
    static const uint32_t bad[] = { 0, 4, 0xFFFFFFFFu, 0xFFFFFFF0u, RAM - 4, RAM + 4, 0x80000000u };
    size_t i, k;
    for (i = 0; i < sizeof at / sizeof at[0]; i++)
        for (k = 0; k < sizeof bad / sizeof bad[0]; k++) {
            world();
            settle();
            skater_swap_request();
            wr(at[i], bad[k]);
            frames(FLOW, 100);
            if (rd(FLOW + 0x5C) != 15) menu_gone(15);
            frames(FLOW, 200);
        }
    world();
    wr(TAG_B + 0x10C, TAG_A);             /* a ring */
    settle();
    wr(MENU, 0);
    CHECK(ask() == MENU);
    menu_gone(15); settle();
    skater_swap_step(m, 0, now, 0); skater_swap_step(m, RAM - 8, now, 0);
    CHECK(skater_swap_after(m, 0) == 0 && skater_swap_after(m, 0xFFFFFFF0u) == 0);
}
static void t_again(void)
{
    static uint8_t was[0x1000];
    int i;
    settle();
    memcpy(was, m + BIN, sizeof was);
    for (i = 0; i < 200; i++) {
        change(i & 1);
        flow_write(FLOW, MISSION, 15);
        settle();
    }
    CHECK(!memcmp(was, m + BIN, sizeof was));
}

int main(int argc, char **argv)
{
    static const struct { const char *n; void (*f)(void); } k[] = {
        { "open", t_open }, { "spot", t_spot }, { "pick", t_pick }, { "back", t_back },
        { "refused", t_refused }, { "gates", t_gates }, { "wait", t_wait }, { "elsewhere", t_elsewhere },
        { "ground", t_ground }, { "broken", t_broken }, { "again", t_again }, { "to", t_to } };
    size_t i;
    m = calloc(1, RAM);
    if (!m || argc < 2) return 2;
    g_xbox_mem_offset = (ptrdiff_t)m;
    world();
    memcpy(before, m + place(1), sizeof before);
    now = 100;
    for (i = 0; i < sizeof k / sizeof k[0]; i++)
        if (!strcmp(k[i].n, argv[1])) { k[i].f(); return 0; }
    return 2;
}
