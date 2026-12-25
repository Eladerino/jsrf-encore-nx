/* Run with: python tests/cutscene_skip/run.py
 *
 * Hold Start to skip a cutscene, without the game: port/cutscene_skip.c as
 * it is (the hold, the seen bit's place, the number's checks, the table of
 * cutscenes, the bit put back, the prompt's strength), and the prompt's
 * drawing in src/nv2a_dk/dk_hudkit.c. Each case is its own run; run.py
 * checks the exit and the log.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cutscene_skip.h"
#include "dk_hudkit.h"

static void check(int ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "FAIL %s\n", what);
        exit(1);
    }
}

static void near(double got, double want, const char *what)
{
    if (fabs(got - want) > 1e-4) {
        fprintf(stderr, "FAIL %s: %.5f, not %.5f\n", what, got, want);
        exit(1);
    }
}

/* n updates with Start held (or not); how many of them fired. */
static int run(CskipHold *h, int held, int n)
{
    int fired = 0;
    while (n-- > 0)
        fired += cskip_step(h, held);
    return fired;
}

static void case_hold(void)
{
    CskipHold h;
    cskip_begin(&h, 0);
    check(run(&h, 1, CSKIP_HOLD_FRAMES - 1) == 0, "no skip one update short of the hold");
    check(cskip_step(&h, 1) == 1, "the skip on the update the hold completes");
    check(run(&h, 1, 600) == 0, "held on, it does not skip again");
    near(cskip_fill(&h), 1.0, "the bar stays full while Start is still down");
    check(run(&h, 0, 1) == 0, "let go");
    near(cskip_fill(&h), 0.0, "the bar empties when Start is let go");
    check(run(&h, 1, CSKIP_HOLD_FRAMES) == 1, "a new hold skips again");
    fprintf(stderr, "hold: a skip at %d updates, one per hold\n", CSKIP_HOLD_FRAMES);
}

static void case_tap(void)
{
    CskipHold h;
    int i, fired = 0;
    cskip_begin(&h, 0);
    /* Taps and short holds, let go in between: never a skip, however many. */
    for (i = 0; i < 50; i++) {
        fired += run(&h, 1, CSKIP_HOLD_FRAMES / 2);
        fired += run(&h, 0, 1);
    }
    check(fired == 0, "short holds let go in between never skip");
    run(&h, 1, CSKIP_HOLD_FRAMES / 2);
    near(cskip_fill(&h), 0.5, "half the hold, half the bar");
    fprintf(stderr, "tap: no skip from 50 half holds\n");
}

static void case_held_before(void)
{
    CskipHold h;
    /* Start held as the cutscene begins (pressed for what came before):
     * nothing until it is let go. */
    cskip_begin(&h, 1);
    check(run(&h, 1, 1000) == 0, "a hold from before the cutscene never skips it");
    near(cskip_fill(&h), 0.0, "and its bar stays empty");
    run(&h, 0, 1);
    check(run(&h, 1, CSKIP_HOLD_FRAMES) == 1, "let go and held again, it skips");
    fprintf(stderr, "held_before: let go first\n");
}

static void case_bits(void)
{
    uint32_t w = 99, m = 99;
    check(cskip_seen_bit(0, &w, &m) && w == 0 && m == 1u, "bit 0");
    check(cskip_seen_bit(31, &w, &m) && w == 0 && m == 0x80000000u, "bit 31");
    check(cskip_seen_bit(32, &w, &m) && w == 1 && m == 1u, "bit 32");
    check(cskip_seen_bit(230, &w, &m) && w == 7 && m == 1u << 6, "bit 230");
    check(cskip_seen_bit(511, &w, &m) && w == 15 && m == 0x80000000u, "bit 511");
    w = m = 77;
    check(!cskip_seen_bit(512, &w, &m) && w == 77 && m == 77, "no bit past 511, nothing written");
    check(!cskip_seen_bit(0xFFFFFFFFu, &w, &m), "nor for a pointer's worth");
    fprintf(stderr, "bits: 512, little end first\n");
}

static void case_number(void)
{
    CskipNumber n;
    int i;
    cskip_number_init(&n, 230);
    check(cskip_number_shown(&n), "a number under 512 has a prompt");
    check(!cskip_number_ok(&n), "but no bit until it held still through a hold");
    for (i = 1; i < CSKIP_HOLD_FRAMES; i++) cskip_number_step(&n, 230);
    check(cskip_number_ok(&n), "still for the whole hold: a bit may be set");
    /* A task that sets its number in its first update: one change. */
    cskip_number_init(&n, 0);
    cskip_number_step(&n, 41);
    check(cskip_number_shown(&n), "one change (set in the first update) still has a prompt");
    for (i = 0; i < CSKIP_HOLD_FRAMES; i++) cskip_number_step(&n, 41);
    check(cskip_number_ok(&n) && n.value == 41, "and a bit once it held still");
    cskip_number_step(&n, 42);
    check(!cskip_number_shown(&n), "a second change: it is not the number");
    for (i = 0; i < 1000; i++) cskip_number_step(&n, 42);
    check(!cskip_number_ok(&n), "and it stays refused");
    /* A field that counts up, a timer say: refused at once. */
    cskip_number_init(&n, 7);
    for (i = 8; i < 100; i++) cskip_number_step(&n, (uint32_t)i);
    check(!cskip_number_shown(&n) && !cskip_number_ok(&n), "a counting field is refused");
    cskip_number_init(&n, 512);
    for (i = 0; i < 100; i++) cskip_number_step(&n, 512);
    check(!cskip_number_shown(&n) && !cskip_number_ok(&n), "512 is past the bits");
    cskip_number_init(&n, 0x0214A3C0u);
    check(!cskip_number_shown(&n), "a pointer is past the bits");
    fprintf(stderr, "number: still, in range, one change allowed\n");
}

static void case_scenes(void)
{
    CskipScene t[CSKIP_SCENES];
    CskipScene *a, *b, *s;
    int fresh, i;
    double now = 10.0;
    memset(t, 0, sizeof t);
    a = cskip_scene(t, 0x1000, now, 5, 0, &fresh);
    check(fresh && a->obj == 0x1000 && a->updates == 1 && a->fed_at == -1, "a new cutscene");
    /* Two running at once, updated in turn: each keeps its own count. */
    for (i = 0; i < 20; i++) {
        now += 1.0 / 60;
        s = cskip_scene(t, 0x1000, now, 5, 0, &fresh);
        check(s == a && !fresh, "the first keeps its entry");
        b = cskip_scene(t, 0x2000, now, 6, 0, &fresh);
        check(b != a && (i > 0 || fresh), "the second has its own");
    }
    check(a->updates == 21 && b->updates == 20, "each counts its own updates");
    check(a->number.same == 21 && b->number.same == 20, "and its own number");
    /* Four more: the fifth takes the place updated longest ago. */
    cskip_scene(t, 0x3000, now, 7, 0, &fresh);
    cskip_scene(t, 0x4000, now, 8, 0, &fresh);
    now += 1.0 / 60;
    cskip_scene(t, 0x2000, now, 6, 0, &fresh);
    cskip_scene(t, 0x3000, now, 7, 0, &fresh);
    cskip_scene(t, 0x4000, now, 8, 0, &fresh);
    s = cskip_scene(t, 0x5000, now, 9, 0, &fresh);
    check(fresh && s == a && s->obj == 0x5000, "with the table full, the one updated longest ago gives way");
    /* A task gone for half a second, then one at the same address: a new
     * cutscene, begun afresh (with Start held from before: let go first). */
    now += CSKIP_GONE_S + 0.01;
    s = cskip_scene(t, 0x2000, now, 11, 1, &fresh);
    check(fresh && s->updates == 1 && s->number.value == 11 && s->number.changes == 0,
          "a task at the same address after a gap is a new cutscene");
    check(s->hold.latched, "begun with Start held: latched");
    fprintf(stderr, "scenes: %d at once, the oldest gives way, a gap starts afresh\n", CSKIP_SCENES);
}

static void case_fired(void)
{
    CskipScene t[CSKIP_SCENES];
    CskipScene *a, *b;
    int fresh, i;
    double now = 1.0;
    memset(t, 0, sizeof t);
    a = cskip_scene(t, 0x1000, now, 230, 0, &fresh);
    b = cskip_scene(t, 0x2000, now, 231, 0, &fresh);
    cskip_fired(t, a, 230, 0);
    check(a->bit_ours && a->bit_n == 230 && a->fed_at == 1, "a bit that was clear is this one's");
    check(a->hold.latched && b->hold.latched, "one hold, one skip: every cutscene's hold latched");
    /* Taken: the task is gone, nothing is put back. Not taken: put back
     * once, CSKIP_TAKE_FRAMES updates on. */
    for (i = 1; i < CSKIP_TAKE_FRAMES; i++) {
        now += 1.0 / 60;
        cskip_scene(t, 0x1000, now, 230, 1, &fresh);
        check(!cskip_put_back(a), "not before the take frames");
    }
    now += 1.0 / 60;
    cskip_scene(t, 0x1000, now, 230, 1, &fresh);
    check(cskip_put_back(a), "put back when the cutscene still runs");
    check(!a->bit_ours && !cskip_put_back(a), "and only once");
    /* A bit that was set already is not this one's to put back. */
    cskip_fired(t, b, 231, 1);
    check(!b->bit_ours, "a bit set already is the game's");
    for (i = 0; i < CSKIP_TAKE_FRAMES + 5; i++) cskip_scene(t, 0x2000, now += 1.0 / 60, 231, 1, &fresh);
    check(!cskip_put_back(b), "so it is never put back");
    /* The task went on to another cutscene: the skip was taken. */
    memset(t, 0, sizeof t);
    a = cskip_scene(t, 0x1000, now, 40, 0, &fresh);
    cskip_fired(t, a, 40, 0);
    cskip_scene(t, 0x1000, now += 1.0 / 60, 41, 0, &fresh);
    for (i = 0; i < CSKIP_TAKE_FRAMES + 5; i++) cskip_scene(t, 0x1000, now += 1.0 / 60, 41, 0, &fresh);
    check(!cskip_put_back(a) && !a->bit_ours, "a task on to another number took the skip");
    /* A second skip in the same cutscene keeps the first one's claim. */
    memset(t, 0, sizeof t);
    a = cskip_scene(t, 0x1000, now, 50, 0, &fresh);
    cskip_fired(t, a, 50, 0);
    cskip_fired(t, a, 50, 1);
    check(a->bit_ours, "the first skip set the bit: still this one's after a second");
    fprintf(stderr, "fired: latched all, put back once after %d updates\n", CSKIP_TAKE_FRAMES);
}

static void case_alpha(void)
{
    near(cskip_alpha(0.0, 0.0, 0, 1), 0.0, "fades in from nothing");
    near(cskip_alpha(0.125, 0.0, 0, 1), 0.5, "half way in");
    near(cskip_alpha(1.0, 0.0, 0, 1), 1.0, "up for three seconds");
    near(cskip_alpha(3.25, 0.0, 0, 1), 0.5, "half way out");
    near(cskip_alpha(4.0, 0.0, 0, 1), 0.0, "then gone");
    near(cskip_alpha(40.0, 0.0, 0.1f, 1), 1.0, "back whenever Start is held");
    near(cskip_alpha(1.0, 0.3, 0.5f, 1), 0.0, "gone once the update stops");
    near(cskip_alpha(1.0, 0.0, 0.5f, 0), 0.0, "hidden when it has nothing to show");
    {
        CskipScene t[CSKIP_SCENES], *s;
        int fresh, i;
        double now = 5.0;
        memset(t, 0, sizeof t);
        s = cskip_scene(t, 0x1000, now, 3, 0, &fresh);
        check(cskip_prompt_show(s), "a cutscene with a number in range has a prompt");
        for (i = 0; i < CSKIP_HOLD_FRAMES; i++) {
            now += 1.0 / 60;
            cskip_scene(t, 0x1000, now, 3, 0, &fresh);
            if (cskip_step(&s->hold, 1)) cskip_fired(t, s, 3, 0);
        }
        check(!cskip_prompt_show(s), "gone once the skip is asked for");
        near(cskip_prompt_alpha(s, now), 0.0, "and no strength");
        cskip_step(&s->hold, 0);
        check(cskip_prompt_show(s), "back once Start is let go (the skip was not taken)");
        s = cskip_scene(t, 0x2000, now, 600, 0, &fresh);
        check(!cskip_prompt_show(s), "none for a number past the bits");
    }
    fprintf(stderr, "alpha: in, three seconds, out; up while held\n");
}

/* A whole session, update by update, as the glue drives it: a cutscene
 * held through, the next starting with Start still down. */
static void case_session(void)
{
    CskipScene t[CSKIP_SCENES];
    CskipScene *s;
    uint32_t seen[CSKIP_SEEN_BITS / 32] = { 0 }, w, mk;
    int fresh, i, skips = 0, refused = 0;
    double now = 0;
    memset(t, 0, sizeof t);
    for (i = 0; i < 400; i++) {
        /* 0..199 cutscene 230 at 0x1000, held from update 20 on; it ends
         * (stops updating) at the skip. 200..399 cutscene 231 at 0x1800,
         * Start still held from the first: nothing until it is let go at
         * 300, then held again from 310. */
        uint32_t obj = i < 200 ? 0x1000 : 0x1800, num = i < 200 ? 230 : 231;
        int held = i < 200 ? i >= 20 : (i < 300 || i >= 310);
        now += 1.0 / 60;
        if (i < 200 && skips) continue;     /* the first one ended at its skip */
        s = cskip_scene(t, obj, now, num, held, &fresh);
        if (cskip_step(&s->hold, held)) {
            if (cskip_number_ok(&s->number) && cskip_seen_bit(num, &w, &mk)) {
                cskip_fired(t, s, num, (seen[w] & mk) != 0);
                seen[w] |= mk;
                skips++;
                fprintf(stderr, "session: skip at update %d of cutscene %u\n", i, num);
            } else {
                refused++;
            }
        }
    }
    check(skips == 2 && refused == 0, "two cutscenes, two skips");
    check(seen[7] == (3u << 6), "bits 230 and 231 set, nothing else");
    fprintf(stderr, "session: %d skips\n", skips);
}

/* The prompt as drawn: inside the frame at any size, nothing at alpha 0,
 * the fade on every vertex, and the bar's paint reaching further with the
 * hold. */
static HkVert g_v[8192];
static int draw(float fill, int bar, float alpha, float w, float h)
{
    HkBuf b = { g_v, 0, (int)(sizeof g_v / sizeof g_v[0]), 0 };
    int n = hk_draw_skip(&b, "+", bar ? "HOLD TO SKIP" : "PRESS TO SKIP", fill, bar, alpha, w, h);
    check(b.dropped == 0, "nothing dropped");
    return n;
}
static int is_cyan(uint32_t c)
{
    unsigned r = c & 255, g = (c >> 8) & 255, b = (c >> 16) & 255;
    return b > 200 && g > 150 && r < 140;
}
static void case_draw(void)
{
    static const float sizes[3][2] = { { 640, 480 }, { 1280, 720 }, { 1920, 1080 } };
    int k, i, n;
    for (k = 0; k < 3; k++) {
        float w = sizes[k][0], h = sizes[k][1], minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
        n = draw(0.5f, 1, 1.0f, w, h);
        check(n > 0 && n % 3 == 0, "triangles drawn");
        for (i = 0; i < n; i++) {
            if (g_v[i].x < minx) minx = g_v[i].x;
            if (g_v[i].x > maxx) maxx = g_v[i].x;
            if (g_v[i].y < miny) miny = g_v[i].y;
            if (g_v[i].y > maxy) maxy = g_v[i].y;
        }
        check(minx > w * 0.5f && maxx < w && miny > h * 0.75f && maxy < h,
              "in the bottom right quarter, inside the frame");
        fprintf(stderr, "draw %gx%g: %d vertices, x %.1f..%.1f y %.1f..%.1f\n", w, h, n, minx, maxx, miny, maxy);
    }
    check(draw(0.5f, 1, 0.0f, 1280, 720) == 0, "nothing at alpha 0");
    {
        static HkVert full[8192];
        int nf = draw(0.5f, 1, 1.0f, 1280, 720);
        memcpy(full, g_v, sizeof(HkVert) * (size_t)nf);
        n = draw(0.5f, 1, 0.5f, 1280, 720);
        check(n == nf, "the same shapes at half strength");
        for (i = 0; i < n; i++) {
            unsigned a = full[i].col >> 24, h2 = g_v[i].col >> 24;
            check(abs((int)h2 - (int)((a * 0.5f) + 0.5f)) <= 1, "every vertex at half its alpha");
        }
    }
    {
        float reach[3] = { 0, 0, 0 };
        float fills[3] = { 0.25f, 0.5f, 1.0f };
        for (k = 0; k < 3; k++) {
            n = draw(fills[k], 1, 1.0f, 1280, 720);
            for (i = 0; i < n; i++)
                if (is_cyan(g_v[i].col) && g_v[i].x > reach[k]) reach[k] = g_v[i].x;
        }
        check(reach[0] > 0 && reach[0] < reach[1] && reach[1] < reach[2], "the paint reaches further as the hold fills");
        fprintf(stderr, "draw: the bar's paint reaches %.1f, %.1f, %.1f\n", reach[0], reach[1], reach[2]);
        n = draw(0.0f, 1, 1.0f, 1280, 720);
        for (i = 0; i < n; i++) check(!is_cyan(g_v[i].col), "no paint before the hold");
        n = draw(0.7f, 0, 1.0f, 1280, 720);
        for (i = 0; i < n; i++) check(!is_cyan(g_v[i].col), "no bar for a tap's prompt");
    }
}

int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "hold")) case_hold();
    else if (!strcmp(c, "tap")) case_tap();
    else if (!strcmp(c, "held_before")) case_held_before();
    else if (!strcmp(c, "bits")) case_bits();
    else if (!strcmp(c, "number")) case_number();
    else if (!strcmp(c, "scenes")) case_scenes();
    else if (!strcmp(c, "fired")) case_fired();
    else if (!strcmp(c, "alpha")) case_alpha();
    else if (!strcmp(c, "session")) case_session();
    else if (!strcmp(c, "draw")) case_draw();
    else {
        fprintf(stderr, "unknown case '%s'\n", c);
        return 2;
    }
    return 0;
}
