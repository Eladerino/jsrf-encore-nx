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
    HkBuf b = { 0 };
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
    } else if (!strcmp(argv[1], "hold")) {
        /* a slide holding the combo: the tape runs on past the numbers by
         * what is left of it, and nothing else on it moves */
        static HkVert still[HK_MAX_VERTS];
        HkDeckAnim an;
        float w0, w1, wh, last;
        int i, n, moved = 0;
        n = draw(&b, &s);
        w0 = band_max_x(&b);
        memcpy(still, s_verts, sizeof(HkVert) * (size_t)n);
        s.combo_hold = 0.5f;
        if (draw(&b, &s) != n) fail("hold: the tape changed its pieces");
        wh = band_max_x(&b);
        for (i = 0; i < n; i++)
            if (still[i].col == C_INK || still[i].col == RGBA(0, 95, 215, 255))
                moved += still[i].x - s_verts[i].x > 1.0f || s_verts[i].x - still[i].x > 1.0f;
        if (moved) fail("hold: the numbers moved");
        s.combo_hold = 1;
        draw(&b, &s);
        w1 = band_max_x(&b);
        if (w1 - w0 < 86 || w1 - w0 > 94 || wh - w0 < 43 || wh - w0 > 47) fail("hold: the tape is not as long as the hold");
        /* in motion: out within an eighth of a second, never past it, then
         * the hold's own pace, back at a jump, and none on a finished combo */
        memset(&an, 0, sizeof an);
        s.anim = &an; s.combo_hold = 0;
        hk_deck_step(&an, &s, 1.0f / 60); hk_deck_step(&an, &s, 1.0f / 60);
        if (an.hold != 0) fail("hold: some with no slide");
        s.combo_hold = 1;
        for (i = 0, last = 0; i < 8; i++, last = an.hold) {
            hk_deck_step(&an, &s, 1.0f / 60);
            if (an.hold <= last && last < 1) fail("hold: the tape does not run out");
        }
        if (an.hold != 1) fail("hold: the tape is slow to run out");
        for (i = 240; i-- > 0;) {
            s.combo_hold = (float)i / 240;
            hk_deck_step(&an, &s, 1.0f / 60);
            if (an.hold != s.combo_hold) fail("hold: the tape is behind the slide");
        }
        s.combo_hold = 1;
        for (i = 0; i < 9; i++) hk_deck_step(&an, &s, 1.0f / 60);
        s.combo_hold = 0;
        hk_deck_step(&an, &s, 1.0f / 60);
        if (!(an.hold > 0 && an.hold < 1)) fail("hold: the tape jumps back");
        for (i = 0; i < 8; i++) hk_deck_step(&an, &s, 1.0f / 60);
        if (an.hold != 0) fail("hold: the tape stays out");
        s.combo_hold = 7; for (i = 0; i < 9; i++) hk_deck_step(&an, &s, 1.0f / 60);
        if (an.hold != 1) fail("hold: past its full run");
        s.combo_hold = 0.0f / 0.0f; for (i = 0; i < 9; i++) hk_deck_step(&an, &s, 1.0f / 60);
        if (an.hold != 0) fail("hold: a bad number drew a tape");
        s.combo_hold = 1; hk_deck_step(&an, &s, 1.0f / 60); s.show_combo = 0; hk_deck_step(&an, &s, 1.0f / 60);
        if (an.hold != 0) fail("hold: left over for the next combo");
        printf("hold: strip %.1f, %.1f at half, %.1f at full\n", w0, wh, w1);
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
        if (draw(&b, &s)) fail("tricks: left in the corner with the combo gone");
        s.show_name = 1; s.name_fade = 0.5f; snprintf(s.name, sizeof s.name, "%s", "TEST SLIDE");
        s.show_tricks = 0; without = draw(&b, &s);
        s.show_tricks = 1; with = draw(&b, &s);
        if (!(with > without) || head_max_alpha(&b) > 128) fail("tricks: doesn't go with the trick's name");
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
