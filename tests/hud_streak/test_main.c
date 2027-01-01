/* Run with: python tests/hud_streak/run.py
 *
 * The combo's total (port/hud_streak.h) without the game: a made-up skater
 * keeps the game's own books (its trick count, its rail score, what the
 * tricks really paid) and tells the HUD what the game tells it.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_streak.h"

#define ME 0x1000u
static struct hud_combo c;
static double now = 100;
static int count;               /* the game's trick count */
static int32_t paid;            /* what this combo's tricks paid */
static int fails;

static void want(const char *what, double got, double w)
{
    if (fabs(got - w) < 1e-4) return;
    fprintf(stderr, "FAIL %s: got %g want %g\n", what, got, w);
    fails++;
}
static void frame(int n) { while (n-- > 0) { now += 1.0 / 60; hud_combo_seen(&c, ME, count, now); } }
static void trick(int points, int mult)
{
    if (!count) paid = 0;
    hud_combo_trick(&c, ME, count, points, mult, now);
    count++;
    paid += points * mult;
}
static void rail(void) {}                       /* the game's rail score starts over: nothing is told */
static void miss(void) { count = 0; }           /* a missed press on a rail: nothing is told either */
static void end(void) { hud_combo_end(&c, ME, now); count = 0; }
static void same(const char *what) { want(what, c.total, paid); want(what, c.tricks, count); want(what, c.running, 1); }

int main(int argc, char **argv)
{
    const char *k = argc > 1 ? argv[1] : "";
    float fade = -1;
#define S(running, tricks, since, up, window) hud_combo_shows(running, tricks, since, up, window, &fade)
    if (!strcmp(k, "rails")) {
        /* each rail's first trick pays the same, more, or less */
        trick(10, 1); rail(); frame(40); trick(10, 1); rail(); frame(40); trick(10, 1); same("one trick a rail"); want("30", c.total, 30);
        rail(); trick(500, 1); same("onto a point rail"); rail(); trick(10, 1); same("and off it");
        trick(10, 2); trick(10, 4); trick(10, 8); same("a multiplier"); want("680", c.total, 680);
        end(); want("over", c.running, 0); want("the total stays", c.total, 680);
        puts("rails: every rail counts");
    } else if (!strcmp(k, "miss")) {
        trick(500, 1); trick(500, 2); trick(500, 4); same("a good run");
        miss(); frame(1); want("over", c.running, 0); want("what it paid", c.total, 3500);
        frame(5); trick(10, 1); same("starts at nothing"); want("10", c.total, 10);
        miss(); trick(20, 1); same("missed and begun again inside a frame"); want("20", c.total, 20);
        puts("miss: a missed trick starts the combo over");
    } else if (!strcmp(k, "next")) {
        trick(500, 1); trick(500, 2); end(); frame(20);
        trick(10, 1); rail(); trick(10, 1); same("soon after another"); want("20", c.total, 20);
        end(); trick(30, 1); same("at once");
        puts("next: a combo soon after another is its own");
    } else if (!strcmp(k, "grind")) {
        trick(10, 1); trick(10, 1); frame(60 * 30); same("half a minute with no trick");
        trick(10, 4); same("and it goes on"); want("60", c.total, 60);
        /* a pause: no frames, and the combo is still there after */
        now += 90; frame(1); same("after a pause");
        puts("grind: a combo lasts as long as the game's");
    } else if (!strcmp(k, "area")) {
        trick(500, 1); trick(500, 1); count = 0; now += 4; frame(1);
        want("over", c.running, 0);
        want("not shown", S(c.running, c.tricks, now - c.ended, 0, 0), HUD_COMBO_NONE);
        puts("area: one lost to a new area isn't shown there");
    } else if (!strcmp(k, "other")) {
        trick(500, 1);
        hud_combo_end(&c, 0x2000u, now); want("another player's end", c.running, 1);
        hud_combo_seen(&c, 0x2000u, 0, now); want("another player's count", c.running, 1);
        hud_combo_trick(&c, 0x2000u, 3, 10, 1, now); want("another player's trick", c.total, 10);
        memset(&c, 0, sizeof c);
        /* the count can't be read: the game's ends are still there */
        hud_combo_trick(&c, ME, -1, 10, 1, now); hud_combo_trick(&c, ME, -1, 10, 2, now); want("unread", c.total, 30); want("unread", c.tricks, 2);
        hud_combo_end(&c, ME, now); hud_combo_trick(&c, ME, -1, 10, 1, now); want("unread, the next", c.total, 10);
        hud_combo_trick(&c, ME, 1, -5, 3, now); want("nonsense", c.total, 10);
        c.total = INT32_MAX - 5; hud_combo_trick(&c, ME, 2, 1500, 16, now); want("the most", c.total, INT32_MAX);
        puts("other: one player's, and bad numbers");
    } else if (!strcmp(k, "shows")) {
        want("running", S(1, 1, 0, 1, 1), HUD_COMBO_RUNS); want("running", fade, 1);
        want("a dip", S(1, 3, 0, 1, 0.3f), HUD_COMBO_RUNS); want("a dip", fade, 1);
        want("no window", S(1, 3, 60, 0, 0), HUD_COMBO_RUNS); want("no window", fade, 1);
        want("over, the window whole", S(0, 3, 1, 1, 1), HUD_COMBO_RUNS);
        want("over in its fade", S(0, 3, 0.1, 1, 0.2f), HUD_COMBO_ENDED); want("holds", fade, 1);
        want("over long after it", S(0, 3, 0.1, 0, 0), HUD_COMBO_ENDED); want("holds", fade, 1);
        want("late", S(0, 3, 1.75, 0, 0.9f), HUD_COMBO_ENDED); want("fades", fade, 0.5);
        want("the window later", S(0, 3, 1.9, 1, 0.8f), HUD_COMBO_ENDED); want("with it", fade, 0.8);
        want("gone", S(0, 3, 2, 0, 0), HUD_COMBO_NONE);
        want("one trick", S(0, 1, 0.1, 0, 0), HUD_COMBO_NONE);
        want("one trick, its window", S(0, 1, 0.1, 1, 0.4f), HUD_COMBO_ENDED); want("with it", fade, 0.4);
        puts("shows: up while it runs, and long enough to read after");
    } else if (!strcmp(k, "random")) {
        /* anything at all, a million times, held against the game's books */
        int i;
        srand(7);
        for (i = 0; i < 1000000 && !fails; i++) {
            const int r = rand() % 100;
            static const int pay[6] = { 10, 20, 30, 500, 1000, 1500 };
            if (r < 45) { trick(pay[rand() % 6], 1 << rand() % 5); same("a trick"); }
            else if (r < 50) rail();
            else if (r < 52) miss();
            else if (r < 54) end();
            else if (r < 55) now += rand() % 10;
            else { frame(1 + rand() % 3); want("as the game has it", c.running, count > 0); if (count) same("a frame"); }
        }
        if (!fails) puts("random: a million steps, the game's own total");
    } else {
        fprintf(stderr, "unknown case %s\n", k);
        return 2;
    }
    return fails != 0;
}
