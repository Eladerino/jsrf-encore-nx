/* Run with: python tests/hud_streak/run.py
 *
 * The Deck headline's streak total (port/hud_streak.h) without the game:
 * a combo runs until the game's own count case ends it, through fade dips
 * and segments the game starts over, and only then is finished.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_streak.h"

static void fail(const char *what, int32_t got, int32_t want)
{
    fprintf(stderr, "FAIL %s: got %d want %d\n", what, (int)got, (int)want);
    exit(1);
}

static struct hud_streak s;
static unsigned long seq;
static int32_t shown;
static int fin;

static void step(int vis, float fade, int32_t total)
{
    hud_streak_sample(&s, vis, fade, total, seq, 1, &shown, &fin);
}
static void want(const char *what, int32_t sh, int f)
{
    if (shown != sh) fail(what, shown, sh);
    if (fin != f) fail(what, fin, f);
}

int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    memset(&s, 0, sizeof s);
    seq = 5;                        /* counts from earlier combos */
    if (!strcmp(c, "railtorail")) {
        /* grind, jump to a second rail: the game starts the total over */
        step(1, 1.0f, 100); want("first rail", 100, 0);
        step(1, 1.0f, 600); want("first rail grows", 600, 0);
        step(1, 1.0f, 50);  want("second rail carries", 650, 0);
        step(1, 1.0f, 300); want("second rail grows", 900, 0);
        step(1, 1.0f, 40);  want("third rail carries", 940, 0);
        seq++;                      /* the game's count case: the combo ends */
        step(1, 0.8f, 40);  want("finished total", 940, 1);
        step(1, 0.2f, 40);  want("finished fading", 940, 1);
        puts("railtorail: segments carry through one combo");
    } else if (!strcmp(c, "carryon")) {
        /* a game that keeps the total running never carries */
        step(1, 1.0f, 100); step(1, 1.0f, 600); step(1, 1.0f, 650);
        want("running total", 650, 0);
        step(1, 1.0f, 900); want("no carry", 900, 0);
        seq++; step(1, 0.9f, 900); want("finished", 900, 1);
        puts("carryon: a running total is shown as it is");
    } else if (!strcmp(c, "dip")) {
        /* the window's fade dips between rails: not an end */
        step(1, 1.0f, 400);
        step(1, 0.6f, 400); want("dip is not finished", 400, 0);
        step(0, 0.0f, 400); want("gone between rails is not finished", 400, 0);
        step(1, 0.3f, 80);  want("new rail while fading in carries", 480, 0);
        step(1, 1.0f, 200); want("same streak", 600, 0);
        puts("dip: a fade dip or a gap inside a combo is not its end");
    } else if (!strcmp(c, "next")) {
        /* after the game ends a combo, the next one starts fresh */
        step(1, 1.0f, 500); step(1, 1.0f, 20); want("carried", 520, 0);
        seq++; step(1, 0.7f, 20); want("finished", 520, 1);
        step(0, 0.0f, 20);  want("window gone", 0, 0);
        step(1, 1.0f, 30);  want("next combo starts fresh", 30, 0);
        step(1, 1.0f, 10);  want("next combo carries its own", 40, 0);
        puts("next: the next combo starts from its own total");
    } else if (!strcmp(c, "quick")) {
        /* a new combo while the finished one is still fading out */
        step(1, 1.0f, 500);
        seq++; step(1, 0.5f, 500); want("finished", 500, 1);
        step(1, 1.0f, 60);  want("new combo, no carry from the last", 60, 0);
        puts("quick: a new combo during the fade starts fresh");
    } else if (!strcmp(c, "gone")) {
        /* the combo ends after its window has gone: the next is not its */
        step(1, 1.0f, 500); step(1, 1.0f, 20); want("carried", 520, 0);
        seq++;
        hud_streak_gone(&s, seq);
        step(1, 1.0f, 30);  want("next combo starts fresh", 30, 0);
        step(1, 0.6f, 30);  want("and a dip doesn't end it", 30, 0);
        /* the same combo, its window back after a while: still one */
        hud_streak_gone(&s, seq);
        step(1, 1.0f, 10);  want("no end, no new combo", 40, 0);
        puts("gone: a combo that ends without its window is over");
    } else if (!strcmp(c, "without")) {
        float fade = -1;
#define W(alive, same, up, gone, since) hud_streak_without_window(alive, same, up, gone, since, &fade)
        if (W(1, 1, 1, 0, 9) != HUD_COMBO_NONE) fail("the window says it", 1, 0);
        if (W(1, 1, 0, -9, 60) != HUD_COMBO_RUNS || fade != 1.0f) fail("kept", 0, 1);
        if (W(1, 0, 0, 2, 0.2) != HUD_COMBO_NONE) fail("another combo", 1, 0);
        if (W(0, 1, 0, 2, 0.2) != HUD_COMBO_NONE) fail("not alive, no end seen", 1, 0);
        if (W(0, 0, 0, 0.01, 0.2) != HUD_COMBO_NONE) fail("the window was up at the end", 1, 0);
        if (W(0, 0, 0, 2, 0.2) != HUD_COMBO_ENDED || fade != 1.0f) fail("the total holds", 0, 2);
        if (W(0, 0, 0, 2, 0.75) != HUD_COMBO_ENDED || fade != 0.5f) fail("and fades", 0, 2);
        if (W(0, 0, 0, 2, 1.0) != HUD_COMBO_NONE) fail("and goes", 2, 0);
        puts("without: a combo outlives its window");
    } else if (!strcmp(c, "nocase")) {
        /* no count case ever seen: the old reading, no carry */
        hud_streak_sample(&s, 1, 1.0f, 600, 0, 0, &shown, &fin); want("old running", 600, 0);
        hud_streak_sample(&s, 1, 1.0f, 50, 0, 0, &shown, &fin);  want("old no carry", 50, 0);
        hud_streak_sample(&s, 1, 0.9f, 50, 0, 0, &shown, &fin);  want("old dip finishes", 50, 1);
        puts("nocase: without an end signal the old reading stands");
    } else {
        fprintf(stderr, "unknown case %s\n", c);
        return 2;
    }
    return 0;
}
