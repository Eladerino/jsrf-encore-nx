/* Run with: python tests/hud_score_trick/run.py
 *
 * The Deck score block without the game: dk_hudkit.c as it is, fed
 * the states the port's scoring snapshot publishes. The headline is
 * the streak's own total on the trio window's lifetime: with no
 * combo published (the core live alone, or the window gone) the
 * block draws nothing at all -- there is no standing plate. A
 * running combo shows the streak total as the headline and base,
 * multiplier and accumulated in the strip at full alpha; the
 * multiplier's second digit (x16) widens the strip instead of
 * truncating; a finished combo drops the strip and the headline
 * alone is the finished total, its alpha following the trio fade;
 * the trick count is its own flag, drawn only when set.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dk_hudkit.h"

static HkVert s_verts[HK_MAX_VERTS];

static void fail(const char *what)
{
    fprintf(stderr, "FAIL %s\n", what);
    exit(1);
}

/* The combo strip's band at 640x480 (u = 1): score_block puts it at
 * y 44 with height 18, plus its shadow's offset. */
static int in_band(const HkVert *v) { return v->y >= 43.0f && v->y <= 65.0f; }

/* The headline's band: the big digits and the PTS plate sit at
 * y 14..~38 at 640x480. */
static int in_head(const HkVert *v) { return v->y >= 10.0f && v->y <= 40.0f; }

static unsigned head_max_alpha(const HkBuf *b)
{
    unsigned m = 0;
    int i;
    for (i = 0; i < b->n; i++)
        if (in_head(&b->v[i]) && (b->v[i].col >> 24) > m) m = b->v[i].col >> 24;
    return m;
}

static int head_count(const HkBuf *b)
{
    int n = 0, i;
    for (i = 0; i < b->n; i++)
        if (in_head(&b->v[i])) n++;
    return n;
}

static float band_max_x(const HkBuf *b)
{
    float m = 0;
    int i;
    for (i = 0; i < b->n; i++)
        if (in_band(&b->v[i]) && b->v[i].x > m) m = b->v[i].x;
    return m;
}

static unsigned band_max_alpha(const HkBuf *b)
{
    unsigned m = 0;
    int i;
    for (i = 0; i < b->n; i++)
        if (in_band(&b->v[i]) && (b->v[i].col >> 24) > m) m = b->v[i].col >> 24;
    return m;
}

static int band_count(const HkBuf *b)
{
    int n = 0, i;
    for (i = 0; i < b->n; i++)
        if (in_band(&b->v[i])) n++;
    return n;
}

static void base_state(HkState *s)
{
    memset(s, 0, sizeof *s);
    s->group = ',';
    s->show_score = 1;
    s->score = 1850;   /* the streak total, as the read publishes it */
    s->show_combo = 1;
    s->combo_base = 150;
    s->combo_mult = 4;
    s->combo_accum = 1250;
    s->combo_total = 1850;
    s->combo_fade = 1.0f;
    s->combo_finished = 0;
    s->show_tricks = 1;
    s->tricks = 7;
}

static int draw(HkBuf *b, const HkState *s)
{
    b->v = s_verts;
    b->n = 0;
    b->cap = HK_MAX_VERTS;
    b->dropped = 0;
    return hk_draw_deck(b, s, 640.0f, 480.0f);
}

int main(int argc, char **argv)
{
    HkState s;
    HkBuf b;
    if (argc < 2) return 2;
    base_state(&s);
    if (!strcmp(argv[1], "running")) {
        if (!draw(&b, &s)) fail("running drew nothing");
        if (!band_count(&b)) fail("running: no strip");
        if (band_max_alpha(&b) != 255) fail("running: strip not at full alpha");
        printf("running: strip to %.1f, alpha %u\n", band_max_x(&b), band_max_alpha(&b));
    } else if (!strcmp(argv[1], "x16")) {
        float w9, w16;
        s.combo_mult = 9;
        draw(&b, &s);
        w9 = band_max_x(&b);
        s.combo_mult = 16;
        draw(&b, &s);
        w16 = band_max_x(&b);
        if (!(w16 > w9)) fail("x16: strip did not widen for the second digit");
        printf("x16: strip %.1f at x9, %.1f at x16\n", w9, w16);
    } else if (!strcmp(argv[1], "finished")) {
        s.combo_finished = 1;
        s.combo_fade = 0.5f;
        if (!draw(&b, &s)) fail("finished drew nothing");
        /* No strip: the band may still catch the headline digits'
         * lowest spray specks (x < 60, shadow colour), but nothing
         * of the strip's wide rect and labels (which reach x ~150). */
        if (band_max_x(&b) > 60.0f) fail("finished: the strip is still drawn");
        if (!head_count(&b)) fail("finished: no headline");
        if (head_max_alpha(&b) > 128) fail("finished: headline alpha not scaled by the fade");
        printf("finished: headline only, alpha %u, no strip\n", head_max_alpha(&b));
    } else if (!strcmp(argv[1], "tricks")) {
        int with, without;
        s.show_tricks = 0;
        without = draw(&b, &s);
        s.show_tricks = 1;
        with = draw(&b, &s);
        if (!(with > without)) fail("tricks: the count added no vertices");
        s.show_combo = 0;
        s.show_score = 0;
        if (!draw(&b, &s)) fail("tricks alone drew nothing");
        printf("tricks: %d verts without, %d with\n", without, with);
    } else if (!strcmp(argv[1], "nopublish")) {
        /* Core live alone, and the window gone, are the same state at
         * this seam: nothing of the score family is published, so the
         * block must draw nothing -- no standing plate. */
        s.show_score = 0;
        s.show_combo = 0;
        s.show_tricks = 0;
        if (draw(&b, &s)) fail("nopublish: the block drew with nothing published");
        printf("nopublish: nothing drawn\n");
    } else {
        return 2;
    }
    return 0;
}
