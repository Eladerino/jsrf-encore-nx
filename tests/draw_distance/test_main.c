/* Run with: python tests/draw_distance/run.py
 *
 * port/draw_distance.c on its own: the setting's names, the item fade each
 * setting asks for, the step that writes it (only over values it knows),
 * and the flight log's tallies of bytes changed and callers. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "draw_distance.h"

static int fails;

static void check(int ok, const char *what)
{
    if (!ok) fails++;
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
}

static void put(uint8_t *at, float a, float b, float c)
{
    float f[3] = { a, b, c };
    memcpy(at, f, sizeof f);
}

static int holds(const uint8_t *at, float a, float b, float c)
{
    float f[3] = { a, b, c };
    return !memcmp(at, f, sizeof f);
}

static void levels(void)
{
    check(drawdist_level_parse(NULL) == 0, "unset is ORIGINAL");
    check(drawdist_level_parse("0") == 0 && drawdist_level_parse("1") == 1
          && drawdist_level_parse("2") == 2, "0, 1 and 2");
    check(drawdist_level_parse("nearby") == 1 && drawdist_level_parse("FAR") == 2
          && drawdist_level_parse("Original") == 0, "the names, in any case");
    check(drawdist_level_parse("3") == 0 && drawdist_level_parse("12") == 0
          && drawdist_level_parse("") == 0 && drawdist_level_parse("farther") == 0
          && drawdist_level_parse("-1") == 0, "anything else is ORIGINAL");
    check(!strcmp(drawdist_level_name(1), "NEARBY") && !strcmp(drawdist_level_name(2), "FAR")
          && !strcmp(drawdist_level_name(7), "ORIGINAL")
          && !strcmp(drawdist_level_name(-1), "ORIGINAL"), "names back");
    check(drawdist_zones_for(0) == 0 && drawdist_zones_for(1) == 3 && drawdist_zones_for(2) == 6,
          "zones: 0, 3, 6");
}

static void ranges(void)
{
    struct drawdist_range r;
    int l;
    drawdist_range_for(0, &r);
    check(r.scale == 0.02f && r.start == 450.0f && r.end == 500.0f, "ORIGINAL is the game's");
    drawdist_range_for(1, &r);
    check(r.end == 1000.0f && r.start == 900.0f && fabsf(r.scale - 0.01f) < 1e-7f,
          "NEARBY: twice as far, fading over the last tenth");
    drawdist_range_for(2, &r);
    check(r.end == 1500.0f && r.start == 1350.0f && fabsf(r.scale * 150.0f - 1.0f) < 1e-6f,
          "FAR: three times as far, fading over the last tenth");
    for (l = 0; l < DRAWDIST_LEVELS; l++) {
        drawdist_range_for(l, &r);
        if (fabsf((r.end - r.start) * r.scale - 1.0f) > 1e-5f) break;
    }
    check(l == DRAWDIST_LEVELS, "each fade reaches full at its start, as the game's does");
}

static void steps(void)
{
    uint8_t buf[16], game[12];
    int have = 9, r;
    uint8_t *at = buf + 1;              /* unaligned, as guest data can be */
    memset(buf, 0xEE, sizeof buf);
    put(at, 0.02f, 450.0f, 500.0f);
    memcpy(game, at, sizeof game);

    r = drawdist_range_step(at, 0, &have);
    check(r == DRAWDIST_RANGE_KEPT && have == 0 && !memcmp(at, game, 12),
          "ORIGINAL over the game's: nothing written");
    r = drawdist_range_step(at, 1, &have);
    check(r == DRAWDIST_RANGE_WROTE && have == 1 && holds(at, 0.01f, 900.0f, 1000.0f),
          "NEARBY written over the game's");
    check(buf[0] == 0xEE && buf[13] == 0xEE, "only the three floats");
    r = drawdist_range_step(at, 1, &have);
    check(r == DRAWDIST_RANGE_KEPT && have == 1, "NEARBY again: kept");
    r = drawdist_range_step(at, 2, &have);
    check(r == DRAWDIST_RANGE_WROTE && have == 2 && holds(at, 1.0f / 150.0f, 1350.0f, 1500.0f),
          "FAR written over NEARBY");
    r = drawdist_range_step(at, 0, &have);
    check(r == DRAWDIST_RANGE_WROTE && have == 0 && !memcmp(at, game, 12),
          "back to ORIGINAL: the game's own bits");
    r = drawdist_range_step(at, 5, &have);
    check(r == DRAWDIST_RANGE_KEPT && have == 0, "an out of range level is ORIGINAL");

    put(at, 0.02f, 450.0f, 501.0f);
    memcpy(game, at, sizeof game);
    r = drawdist_range_step(at, 1, &have);
    check(r == DRAWDIST_RANGE_FOREIGN && have == -1 && !memcmp(at, game, 12),
          "values it does not know: left alone");
    r = drawdist_range_step(at, 0, &have);
    check(r == DRAWDIST_RANGE_FOREIGN && !memcmp(at, game, 12), "even going back to ORIGINAL");
}

static void watch(void)
{
    struct drawdist_watch w;
    uint8_t a[DRAWDIST_WATCH_BYTES], b[DRAWDIST_WATCH_BYTES];
    unsigned off[DRAWDIST_WATCH_TOP], cnt[DRAWDIST_WATCH_TOP];
    int i, n;
    drawdist_watch_reset(&w);
    memset(a, 0, sizeof a);
    for (i = 0; i < 20; i++) {
        memcpy(b, a, sizeof b);
        b[0x10]++;                      /* every pick: a counter */
        if (i % 5 == 0) b[0x48] ^= 1;  /* a zone crossing */
        if (i % 5 == 0) b[0x44] ^= 2;  /* the zone again, at a lower offset */
        if (i == 3) b[0xFF] = 1;
        drawdist_watch_pick(&w, a, b, sizeof a);
        memcpy(a, b, sizeof a);
    }
    memcpy(b, a, sizeof b);
    drawdist_watch_pick(&w, a, b, sizeof a);
    check(w.picks == 21 && w.changed_picks == 20, "picks and those that changed something");
    n = drawdist_watch_top(&w, DRAWDIST_WATCH_TOP, off, cnt);
    check(n == 4, "four offsets changed");
    check(off[0] == 0x10 && cnt[0] == 20, "the counter first");
    check(off[1] == 0x44 && cnt[1] == 4 && off[2] == 0x48 && cnt[2] == 4,
          "the zone's two bytes, a tie to the lower offset");
    check(off[3] == 0xFF && cnt[3] == 1, "the last byte counts too");
    n = drawdist_watch_top(&w, 2, off, cnt);
    check(n == 2 && off[0] == 0x10 && off[1] == 0x44, "a shorter top keeps the most");

    drawdist_watch_reset(&w);
    memset(a, 0, sizeof a);
    memset(b, 1, sizeof b);
    drawdist_watch_pick(&w, a, b, 0x20);
    n = drawdist_watch_top(&w, DRAWDIST_WATCH_TOP, off, cnt);
    check(n == DRAWDIST_WATCH_TOP && off[DRAWDIST_WATCH_TOP - 1] == DRAWDIST_WATCH_TOP - 1
          && !w.changes[0x20], "a short object: only its bytes");
}

static void callers(void)
{
    struct drawdist_callers c;
    uint32_t i;
    drawdist_callers_reset(&c);
    for (i = 0; i < 12; i++) drawdist_callers_add(&c, 0x1000u + i);
    drawdist_callers_add(&c, 0x1000u);
    drawdist_callers_add(&c, 0x1000u);
    drawdist_callers_add(&c, 0x2000u);
    check(c.kept == DRAWDIST_CALLERS && c.ra[0] == 0x1000u && c.n[0] == 3,
          "the first callers kept, with counts");
    check(c.other == 5, "the rest counted");
}

int main(void)
{
    levels();
    ranges();
    steps();
    watch();
    callers();
    printf("draw_distance pure: %s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
