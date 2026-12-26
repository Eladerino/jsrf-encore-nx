/* Run with: python tests/hud_pieces/run.py
 *
 * The Deck HUD's popups without the game: the catches' decisions
 * (port/hud_rules.h) fed what a catch could read, and the kit's pieces
 * (src/nv2a_dk/dk_hudkit.c) fed what the overlay would publish.
 *
 * soul_rules: the popup's number is taken only when the game's own count
 * agrees with it; its fade reads as 0..1 whichever form the field takes,
 * and anything that is not a fade reads as fully shown; ours shows from
 * the first confirmed frame until the fade ends, through a moment unseen.
 * Its numbers run past 99.
 * soul_log: a line in the log for each soul caught, one more if the popup
 * changes hands, never a flood, and the reason when it stays the game's.
 * soul_draw: GET No. N sits large in the middle of the frame, fades out
 * with soul_out and pops in from small when it first shows.
 * item_rules: the game's item slot is left to Deck only with no pickup
 * held or spinning in; a boost is ready by the item stat when it is known
 * (a pickup held is no boost), by ten cans when it is not.
 * item_draw: the deck's BOOST! and Remade's BOOST READY plate follow it.
 * tags_rules: a count is an area's only if it could be one, and a popup's
 * count is the area's tags only with the area's own total and no step
 * back (the police in a fight count with a total of their own).
 * tags_draw: the count sits under the deck at the right edge, its tape
 * fills as tags are done, every tag done turns it yellow, one more tag
 * kicks it (a new area's count does not), and Deck leaves the area strip
 * where it is.
 * race_rules: the timer is a time only while shown and in range, and the
 * place and lap nodes are taken only where the stat getter's count
 * agrees (from 0 or from 1).
 * race_draw: Deck draws the timer at the top centre, and the place and lap
 * block at the top left in the score's place.
 * name_draw: the trick's name sits under the combo strip in the kit's
 * lettering, slides in on the name node's own slide and fades on its
 * own alpha, the count moving below it while it shows.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dk_hudkit.h"
#include "hud_rules.h"

static HkVert s_verts[HK_MAX_VERTS];

static void fail(const char *what)
{
    fprintf(stderr, "FAIL %s\n", what);
    exit(1);
}

static uint32_t float_bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}

static int near(float a, float b) { return fabsf(a - b) < 0.01f; }

static int draw(HkBuf *b, const HkState *s)
{
    b->v = s_verts;
    b->n = 0;
    b->cap = HK_MAX_VERTS;
    b->dropped = 0;
    return hk_draw_deck(b, s, 640.0f, 480.0f);
}

typedef struct { float x0, y0, x1, y1; unsigned amax; } Box;

static Box box_of(const HkBuf *b)
{
    Box r = { 1e9f, 1e9f, -1e9f, -1e9f, 0 };
    int i;
    for (i = 0; i < b->n; i++) {
        const HkVert *v = &b->v[i];
        if (v->x < r.x0) r.x0 = v->x;
        if (v->y < r.y0) r.y0 = v->y;
        if (v->x > r.x1) r.x1 = v->x;
        if (v->y > r.y1) r.y1 = v->y;
        if ((v->col >> 24) > r.amax) r.amax = v->col >> 24;
    }
    return r;
}

/* Only the soul piece: every other piece's flag off. */
static void soul_state(HkState *s, int no)
{
    memset(s, 0, sizeof *s);
    s->group = ',';
    s->show_soul = 1;
    s->soul_no = no;
}

static void soul_rules(void)
{
    /* stat 0xB counts from 0, the popup from 1 */
    if (!hud_soul_confirmed(34, 3, 33)) fail("soul_rules: 34 with the count at 33 not taken");
    if (hud_soul_confirmed(34, 3, 34)) fail("soul_rules: a number off by one taken");
    if (hud_soul_confirmed(34, 3, -1)) fail("soul_rules: taken with no count");
    if (hud_soul_confirmed(0, 3, -1)) fail("soul_rules: number 0 taken");
    if (hud_soul_confirmed(34, 0x41200000u, 33)) fail("soul_rules: a state that is no state taken");
    /* the numbers run past 99: every one the game can keep, and no more */
    {
        uint32_t n;
        for (n = 1; n <= 256; n++)
            if (!hud_soul_confirmed(n, 3, (int32_t)n - 1)) fail("soul_rules: a soul's number not taken");
    }
    if (hud_soul_confirmed(257, 3, 256)) fail("soul_rules: number 257 taken");
    if (hud_soul_confirmed(119, 3, 117)) fail("soul_rules: 119 taken with another soul's count");
    /* the fade, whichever form it takes; NaN and huge floats read as shown */
    if (!near(hud_soul_alpha(255), 1.0f) || !near(hud_soul_alpha(0), 0.0f)
        || !near(hud_soul_alpha(51), 0.2f))
        fail("soul_rules: integer fade");
    if (!near(hud_soul_alpha(float_bits(127.5f)), 0.5f)) fail("soul_rules: float 0..255 fade");
    if (!near(hud_soul_alpha(float_bits(0.25f)), 0.25f)) fail("soul_rules: float 0..1 fade");
    if (!near(hud_soul_alpha(0x7FC00000u), 1.0f)) fail("soul_rules: NaN not read as shown");
    if (!near(hud_soul_alpha(float_bits(4000.0f)), 1.0f)) fail("soul_rules: out of range not shown");
    if (!near(hud_soul_alpha(0x12345678u), 1.0f)) fail("soul_rules: a pointer-like word not shown");
    /* only the popup's own fade moves ours out */
    if (!near(hud_soul_out(3, 0), 0.0f)) fail("soul_rules: faded out while holding");
    if (!near(hud_soul_out(HUD_SOUL_FADING, 0), 1.0f)) fail("soul_rules: fade 0 not gone");
    if (!near(hud_soul_out(HUD_SOUL_FADING, 255), 0.0f)) fail("soul_rules: fade 255 not shown");
    /* shown: seen now; unseen 2 s while holding (the camera spin); not 3.5 s;
     * not unseen while fading; never once done or unconfirmed */
    if (!hud_soul_shown(1, 3, 0.05)) fail("soul_rules: not shown while seen");
    if (!hud_soul_shown(1, 3, 2.0)) fail("soul_rules: dropped through the spin");
    if (hud_soul_shown(1, 3, 3.5)) fail("soul_rules: kept 3.5 s unseen");
    if (hud_soul_shown(1, HUD_SOUL_FADING, 0.5)) fail("soul_rules: kept unseen while fading");
    if (hud_soul_shown(1, HUD_SOUL_DONE, 0.0)) fail("soul_rules: shown once done");
    if (hud_soul_shown(0, 3, 0.0)) fail("soul_rules: shown unconfirmed");
    printf("soul_rules: confirm, fade and show rules hold\n");
}

/* The log's line for each soul caught (hud_soul_say, hud_soul_why). */
static void soul_log(void)
{
    HudSoulSaid h;
    double t = 100;
    int i, n;
    memset(&h, 0, sizeof h);
    /* one line for a popup, however many frames it draws */
    for (i = n = 0; i < 180; i++) n += hud_soul_say(&h, 0x1000, 119, 3, 1, t += 1 / 60.0);
    if (n != 1) fail("soul_log: not one line for one popup");
    /* its fade says nothing more; done, the same popup can be said again */
    if (hud_soul_say(&h, 0x1000, 119, HUD_SOUL_FADING, 1, t)) fail("soul_log: a line for the fade");
    if (hud_soul_say(&h, 0x1000, 119, HUD_SOUL_DONE, 0, t)) fail("soul_log: a line once done");
    if (!hud_soul_say(&h, 0x1000, 119, 3, 1, t)) fail("soul_log: caught again, no line");
    /* the next number at the same place, and the same one long after */
    if (!hud_soul_say(&h, 0x1000, 120, 3, 0, t)) fail("soul_log: the next soul got no line");
    if (!hud_soul_say(&h, 0x1000, 120, 3, 0, t + 60)) fail("soul_log: a minute on, no line");
    /* the game's first and then ours: both are said */
    if (!hud_soul_say(&h, 0x1000, 120, 3, 1, t + 60.1)) fail("soul_log: changed hands, no line");
    /* two popups taking turns: one line each */
    memset(&h, 0, sizeof h);
    for (i = n = 0; i < 100; i++)
        n += hud_soul_say(&h, 0x1000, 7, 3, 0, t) + hud_soul_say(&h, 0x2000, 8, 3, 1, t);
    if (n != 2) fail("soul_log: two popups, not two lines");
    /* one that can't make up its mind is held to a few */
    memset(&h, 0, sizeof h);
    for (i = n = 0; i < 1000; i++) n += hud_soul_say(&h, 0x1000, 7, 3, i & 1, t);
    if (n != HUD_SOUL_LINES) fail("soul_log: a flicker filled the log");
    /* more popups than there is room for still says each one */
    memset(&h, 0, sizeof h);
    for (i = n = 0; i < 9; i++) n += hud_soul_say(&h, 0x1000u + 0x100u * i, 7, 3, 1, t + i);
    if (n != 9) fail("soul_log: a popup past the fourth got no line");
    if (hud_soul_say(&h, 0x1000, 0, 3, 0, t) || hud_soul_say(&h, 0, 7, 3, 0, t))
        fail("soul_log: a line for no soul");
    /* the reasons */
    if (!strstr(hud_soul_why(119, 3, 118, 0, 1), "Classic")
        || !strstr(hud_soul_why(119, 3, 118, 1, 0), "second player")
        || !strstr(hud_soul_why(300, 3, 299, 1, 1), "not a soul")
        || !strstr(hud_soul_why(119, 9, 118, 1, 1), "not a state")
        || !strstr(hud_soul_why(119, 3, -1, 1, 1), "wasn't there")
        || !strstr(hud_soul_why(119, 3, 100, 1, 1), "another soul"))
        fail("soul_log: a wrong reason");
    printf("soul_log: a line for each soul caught, and no more\n");
}

static void soul_draw(void)
{
    HkState s;
    HkBuf b;
    HkDeckAnim an;
    Box settled, faded, popping;
    float cx, cy;
    soul_state(&s, 34);
    if (!draw(&b, &s)) fail("soul_draw: drew nothing");
    settled = box_of(&b);
    cx = (settled.x0 + settled.x1) / 2;
    cy = (settled.y0 + settled.y1) / 2;
    /* large and in the middle: at least a third of the frame across,
     * centred within 4 px, its middle about a third down */
    if (settled.x1 - settled.x0 < 640.0f / 3) fail("soul_draw: not large");
    if (fabsf(cx - 320.0f) > 4.0f) fail("soul_draw: not centred across");
    if (fabsf(cy - 480.0f * 0.36f) > 8.0f) fail("soul_draw: not at its height");
    if (settled.amax != 255) fail("soul_draw: not at full alpha");
    s.soul_out = 0.5f;
    draw(&b, &s);
    faded = box_of(&b);
    if (faded.amax > 128) fail("soul_draw: soul_out did not fade it");
    /* a two-digit number widens the label */
    soul_state(&s, 7);
    draw(&b, &s);
    if (!(box_of(&b).x1 - box_of(&b).x0 < settled.x1 - settled.x0))
        fail("soul_draw: one digit as wide as two");
    /* three digits: wider again, still centred and on a 4:3 frame */
    {
        Box three;
        soul_state(&s, 119);
        if (!draw(&b, &s)) fail("soul_draw: 119 drew nothing");
        three = box_of(&b);
        if (!(three.x1 - three.x0 > settled.x1 - settled.x0)) fail("soul_draw: 119 no wider than 34");
        if (three.x0 < 0 || three.x1 > 640.0f) fail("soul_draw: 119 runs off the frame");
        if (fabsf((three.x0 + three.x1) / 2 - 320.0f) > 4.0f) fail("soul_draw: 119 not centred");
    }
    /* the pop: just shown, it starts small */
    soul_state(&s, 34);
    memset(&an, 0, sizeof an);
    s.show_soul = 0;
    hk_deck_step(&an, &s, 1.0f / 60);      /* primes with no soul */
    s.show_soul = 1;
    hk_deck_step(&an, &s, 1.0f / 60);      /* the soul shows: the pop starts */
    s.anim = &an;
    draw(&b, &s);
    popping = box_of(&b);
    if (!(popping.x1 - popping.x0 < (settled.x1 - settled.x0) * 0.6f))
        fail("soul_draw: did not pop in from small");
    printf("soul_draw: %.0f x %.0f at (%.1f, %.1f), faded alpha %u, popping %.0f wide\n",
           settled.x1 - settled.x0, settled.y1 - settled.y0, cx, cy, faded.amax,
           popping.x1 - popping.x0);
}

static void item_rules(void)
{
    if (!hud_item_plausible(-1) || !hud_item_plausible(0) || !hud_item_plausible(8))
        fail("item_rules: a real item not plausible");
    if (hud_item_plausible(9) || hud_item_plausible(-2) || hud_item_plausible(0x41200000))
        fail("item_rules: a value the stat cannot hold taken");
    /* idle: a boost ready or nothing, no spin */
    if (!hud_item_slot_idle(2, 0, 1, 0)) fail("item_rules: boost ready not idle");
    if (!hud_item_slot_idle(2, -1, 1, -1)) fail("item_rules: empty slot not idle");
    if (hud_item_slot_idle(HUD_ITEM_SPIN, 0, 1, 0)) fail("item_rules: idle while spinning");
    if (hud_item_slot_idle(2, 3, 1, 0)) fail("item_rules: idle with a pickup's icon");
    if (hud_item_slot_idle(2, 0, 1, 4)) fail("item_rules: idle with a pickup held");
    if (!hud_item_slot_idle(2, 0, 0, 4)) fail("item_rules: an unknown item blocked the slot");
    /* ready: the stat when known, whatever the cans; else ten cans */
    if (!hud_boost_ready(1, 0, 3, 10)) fail("item_rules: item 0 not ready");
    if (hud_boost_ready(1, 3, 30, 10)) fail("item_rules: a pickup read as a boost ready");
    if (hud_boost_ready(1, -1, 30, 10)) fail("item_rules: ready with the stat saying nothing");
    if (!hud_boost_ready(0, 3, 12, 10) || hud_boost_ready(0, 0, 9, 10))
        fail("item_rules: the cans fallback");
    printf("item_rules: slot and boost-ready rules hold\n");
}

/* The cassette deck with 30 cans, held item as given. */
static int deck_with_item(HkBuf *b, int known, int item)
{
    HkState s;
    memset(&s, 0, sizeof s);
    s.group = ',';
    s.show_health = 1; s.health = 0.7f; s.health_trail = 0.7f;
    s.show_cans = 1; s.cans = 30; s.cans_cap = 30;
    s.item_known = known; s.item = item;
    return draw(b, &s);
}

static void item_draw(void)
{
    HkBuf b;
    HkState s;
    int ready, pickup, nothing, cans_only, remade_ready, remade_pickup;
    ready = deck_with_item(&b, 1, 0);
    pickup = deck_with_item(&b, 1, 3);
    nothing = deck_with_item(&b, 1, -1);
    cans_only = deck_with_item(&b, 0, 0);
    if (!(ready > pickup)) fail("item_draw: no BOOST! with a boost ready");
    if (pickup != nothing) fail("item_draw: a pickup drew something BOOST!-like");
    if (cans_only != ready) fail("item_draw: the cans fallback lost BOOST!");
    /* Remade's BOOST READY plate follows the same rule */
    memset(&s, 0, sizeof s);
    s.group = ',';
    s.show_cans = 1; s.cans = 30; s.cans_cap = 30;
    s.item_known = 1; s.item = 0;
    b.v = s_verts; b.n = 0; b.cap = HK_MAX_VERTS; b.dropped = 0;
    remade_ready = hk_draw(&b, &s, 640.0f, 480.0f);
    s.item = 5;
    b.n = 0;
    remade_pickup = hk_draw(&b, &s, 640.0f, 480.0f);
    if (!(remade_ready > remade_pickup)) fail("item_draw: Remade's plate ignored the item");
    printf("item_draw: deck %d verts ready, %d with a pickup, %d with nothing, %d by cans\n",
           ready, pickup, nothing, cans_only);
}

static void tags_rules(void)
{
    if (!hud_tags_plausible(16, 5) || !hud_tags_plausible(35, 35) || !hud_tags_plausible(35, 0))
        fail("tags_rules: an area's count refused");
    if (hud_tags_plausible(0, 0) || hud_tags_plausible(16, 17) || hud_tags_plausible(-1, 0)
        || hud_tags_plausible(300, 2) || hud_tags_plausible(16, -1))
        fail("tags_rules: a count no area has taken");
    /* the area: 35 tags, 20 done */
    if (!hud_tags_is_area(21, 35, 1, 35, 20)) fail("tags_rules: the next tag not the area's");
    if (!hud_tags_is_area(20, 35, 1, 35, 20)) fail("tags_rules: the same count not the area's");
    if (hud_tags_is_area(6, 21, 1, 35, 20)) fail("tags_rules: the police taken for tags");
    if (hud_tags_is_area(19, 35, 1, 35, 20)) fail("tags_rules: a count that went back taken");
    if (hud_tags_is_area(21, 35, 0, 35, 20)) fail("tags_rules: taken with no area count");
    printf("tags_rules: plausibility and the area's total hold\n");
}

static void tags_state(HkState *s, int done, int total)
{
    memset(s, 0, sizeof *s);
    s->group = ',';
    s->show_tags = 1;
    s->tags_done = done;
    s->tags_total = total;
    s->tags_left = total - done;
    s->tags_pulse = -1.0f;
}

static int count_colour(const HkBuf *b, uint32_t col)
{
    int n = 0, i;
    for (i = 0; i < b->n; i++)
        if (b->v[i].col == col) n++;
    return n;
}

/* The tape's fill, counted where the tape sits (x past 550 in the
 * 640-wide test frame): yellow there is the fill and nothing else. */
static int tape_fill(const HkBuf *b)
{
    const uint32_t ct = 255u | 230u << 8 | 70u << 16 | 255u << 24;
    const uint32_t cb = 246u | 172u << 8 | 0u << 16 | 255u << 24;
    int n = 0, i;
    for (i = 0; i < b->n; i++)
        if (b->v[i].x > 550.0f && (b->v[i].col == ct || b->v[i].col == cb)) n++;
    return n;
}

static void tags_draw(void)
{
    HkState s;
    HkBuf b;
    HkDeckAnim an;
    Box box;
    int none, some, all_yellow, part_yellow;
    const uint32_t yel_top = 255u | 230u << 8 | 70u << 16 | 255u << 24;
    tags_state(&s, 5, 16);
    if (!draw(&b, &s)) fail("tags_draw: drew nothing");
    box = box_of(&b);
    /* under the deck at the right edge: the deck ends 82 down, 22 in */
    if (!(box.x1 > 640.0f - 22.0f - 1.0f && box.x1 < 640.0f - 22.0f + 6.0f))
        fail("tags_draw: not at the right edge");
    if (!(box.y0 > 82.0f && box.y0 < 92.0f)) fail("tags_draw: not under the deck");
    part_yellow = count_colour(&b, yel_top);
    tags_state(&s, 0, 16);
    draw(&b, &s);
    none = tape_fill(&b);
    tags_state(&s, 1, 16);
    draw(&b, &s);
    some = tape_fill(&b);
    if (!(some > none)) fail("tags_draw: the tape did not fill");
    tags_state(&s, 16, 16);
    draw(&b, &s);
    all_yellow = count_colour(&b, yel_top);
    if (!(all_yellow > part_yellow)) fail("tags_draw: every tag done did not turn the count yellow");
    /* the kick: a completion's pulse moves the drawing inside its
     * window and is gone past it */
    {
        static float px[HK_MAX_VERTS], py[HK_MAX_VERTS];
        HkBuf b2;
        int i, n0, moved = 0;
        tags_state(&s, 5, 16);
        draw(&b, &s);
        n0 = b.n;
        for (i = 0; i < n0; i++) { px[i] = b.v[i].x; py[i] = b.v[i].y; }
        s.tags_pulse = 0.05f;
        draw(&b2, &s);
        if (b2.n != n0) fail("tags_draw: the pulse changed the drawing's shape");
        for (i = 0; i < n0; i++)
            if (b2.v[i].x != px[i] || b2.v[i].y != py[i]) moved = 1;
        if (!moved) fail("tags_draw: a tag done did not kick the count");
        s.tags_pulse = 1.0f;
        draw(&b2, &s);
        for (i = 0; i < n0; i++)
            if (b2.v[i].x != px[i] || b2.v[i].y != py[i])
                fail("tags_draw: the kick outlived its window");
    }
    /* the deck's own motion still notices a tag done, for its other pieces */
    memset(&an, 0, sizeof an);
    tags_state(&s, 5, 16);
    hk_deck_step(&an, &s, 1.0f / 60);
    hk_deck_step(&an, &s, 1.0f / 60);
    s.tags_done = 6;
    hk_deck_step(&an, &s, 1.0f / 60);
    if (!(an.tag_age < 0.01f)) fail("tags_draw: a tag done did not kick");
    hk_deck_step(&an, &s, 1.0f);
    s.tags_done = 30; s.tags_total = 35;
    hk_deck_step(&an, &s, 1.0f / 60);
    if (an.tag_age < 0.05f) fail("tags_draw: a new count kicked like a tag");
    /* Deck keeps the area name at the bottom: the tags are not under it.
     * The name sits on masking tape, a little crooked, so its top edge is
     * not one line: compare it with the tags hidden, and keep it low. */
    tags_state(&s, 5, 16);
    s.show_area = 1;
    strcpy(s.area, "DOGENZAKA HILL");
    {
        float y0 = 1e9f, y1 = 1e9f;
        int i;
        draw(&b, &s);
        for (i = 0; i < b.n; i++)
            if (b.v[i].x < 320.0f && b.v[i].y < y0) y0 = b.v[i].y;
        s.show_tags = 0;
        draw(&b, &s);
        for (i = 0; i < b.n; i++)
            if (b.v[i].x < 320.0f && b.v[i].y < y1) y1 = b.v[i].y;
        s.show_tags = 1;
        if (y0 != y1 || !(y0 > 480.0f - 50.0f && y0 < 480.0f - 30.0f)) fail("tags_draw: Deck lifted the area strip");
    }
    printf("tags_draw: plate %.0f..%.0f x %.0f..%.0f, tape fill %d -> %d verts, yellow %d -> %d\n",
           box.x0, box.x1, box.y0, box.y1, none, some, part_yellow, all_yellow);
}

/* LEFT: the number is the pair read each frame; the machine only
 * decides when a pair may be shown. */
static void left_rules(void)
{
    hud_left L;
    memset(&L, 0, sizeof L);
    L.stage = -2; L.cand_total = -1;
    /* a stage's total needs two agreeing frames before anything shows */
    hud_left_frame(&L, 3, 16, 0);
    if (L.show) fail("left_rules: shown on the first frame");
    hud_left_frame(&L, 3, 16, 0);
    if (!L.show || hud_left_value(&L) != 16) fail("left_rules: not shown once agreed");
    /* a done against a steady total moves LEFT on its own frame */
    hud_left_frame(&L, 3, 16, 1);
    if (!L.show || hud_left_value(&L) != 15) fail("left_rules: a completion did not move LEFT at once");
    hud_left_frame(&L, 3, 16, 5);
    if (hud_left_value(&L) != 11 || L.done != 5) fail("left_rules: the pair behind LEFT is not the read");
    /* a kick is allowed once the area has settled (the change that
     * brought the counter up hushed kicks for thirty frames first) */
    {
        int i;
        if (hud_left_kick(&L)) fail("left_rules: a kick before the area settled");
        for (i = 0; i < 30; i++) hud_left_frame(&L, 3, 16, 5);
        if (!hud_left_kick(&L)) fail("left_rules: no kick in a settled area");
        if (hud_left_value(&L) != 11) fail("left_rules: the settling frames moved LEFT");
    }
    /* cleared: LEFT 0 stands */
    hud_left_frame(&L, 3, 16, 16);
    if (!L.show || hud_left_value(&L) != 0) fail("left_rules: a cleared area did not stand at 0");
    /* a new stage with the same total still re-agrees, and kicks wait */
    hud_left_frame(&L, 4, 16, 0);
    if (L.show) fail("left_rules: the last area's number carried into the next");
    if (hud_left_kick(&L)) fail("left_rules: a kick inside the settling window");
    hud_left_frame(&L, 4, 16, 0);
    if (!L.show || hud_left_value(&L) != 16) fail("left_rules: the new area never showed");
    if (L.suppress == 0) fail("left_rules: kicks not suppressed after an area change");
    if (hud_left_kick(&L)) fail("left_rules: a kick while pulses are suppressed");
    /* the total moving mid-area is a change too: hold, suppress */
    hud_left_frame(&L, 4, 20, 0);
    if (L.show) fail("left_rules: shown on a moved total's first frame");
    hud_left_frame(&L, 4, 20, 0);
    if (!L.show || hud_left_value(&L) != 20) fail("left_rules: the moved total never showed");
    /* no spots: nothing shows, and it is not a bad count */
    {
        hud_left M;
        memset(&M, 0, sizeof M);
        M.stage = -2; M.cand_total = -1;
        if (hud_left_frame(&M, 5, 0, 0) & HUD_LEFT_LOG_BAD)
            fail("left_rules: a spotless area logged as bad");
        hud_left_frame(&M, 5, 0, 0);
        if (M.show) fail("left_rules: a spotless area showed a counter");
    }
    /* done past the total: hide, log once per episode */
    {
        int ev1, ev2, ev3;
        hud_left_frame(&L, 4, 20, 3);
        ev1 = hud_left_frame(&L, 4, 20, 21);
        if (L.show) fail("left_rules: an impossible count still showed");
        ev2 = hud_left_frame(&L, 4, 20, 22);
        ev3 = hud_left_frame(&L, 4, 20, 3);
        if (!(ev1 & HUD_LEFT_LOG_BAD)) fail("left_rules: the bad count was not logged");
        if (ev2 & HUD_LEFT_LOG_BAD) fail("left_rules: the bad count was logged twice");
        if (ev3 & HUD_LEFT_LOG_BAD) fail("left_rules: the recovery was logged as bad");
        hud_left_frame(&L, 4, 20, 3);
        if (!L.show || hud_left_value(&L) != 17) fail("left_rules: no recovery after a bad count");
    }
    /* a total that was shown and is gone: hide, log once */
    {
        int ev = hud_left_frame(&L, 4, 0, 0);
        if (L.show) fail("left_rules: a vanished total still showed");
        if (!(ev & HUD_LEFT_LOG_BAD)) fail("left_rules: the vanished total was not logged");
    }
    printf("left_rules: agreement, settling, bad counts and recovery hold\n");
}

/* Whose popup: only the completion the stamp names, and only once. */
static void left_popup(void)
{
    hud_left_stamp st;
    memset(&st, 0, sizeof st);
    /* no stamp: nobody's */
    if (hud_left_popup_is_player(&st, 5, 16, 100, 100)) fail("left_popup: a popup with no stamp taken");
    st.valid = 1; st.done = 5; st.total = 16; st.frame = 100;
    /* another count entirely: not the player's */
    if (hud_left_popup_is_player(&st, 3, 7, 100, 100)) fail("left_popup: the police count taken");
    if (st.consumed) fail("left_popup: a refused popup consumed the stamp");
    /* the completion's own popup: its life begins on the stamp's frame */
    if (!hud_left_popup_is_player(&st, 5, 16, 100, 101)) fail("left_popup: the player's popup refused");
    if (!st.consumed) fail("left_popup: the stamp was not consumed");
    /* a second popup with the same numbers is not the player's */
    if (hud_left_popup_is_player(&st, 5, 16, 102, 103)) fail("left_popup: the second popup taken");
    /* a life already running when the stamp lands was rebuilt by it */
    st.valid = 1; st.consumed = 0; st.done = 6; st.total = 16; st.frame = 200;
    if (!hud_left_popup_is_player(&st, 6, 16, 150, 205)) fail("left_popup: the rebuilt popup refused");
    /* a stale stamp names nothing */
    st.valid = 1; st.consumed = 0; st.frame = 200;
    if (hud_left_popup_is_player(&st, 6, 16, 150, 200 + HUD_LEFT_STAMP_FRAMES + 1))
        fail("left_popup: a stale stamp taken");
    /* a life that begins long after the completion is a later popup */
    st.valid = 1; st.consumed = 0; st.frame = 200;
    if (hud_left_popup_is_player(&st, 6, 16, 220, 230)) fail("left_popup: a later life taken");
    printf("left_popup: the stamp names one popup, once\n");
}

static void race_rules(void)
{
    if (!hud_timer_ok(83.25f, 0) || !hud_timer_ok(0.0f, 0x1u))
        fail("race_rules: a shown time refused");
    if (hud_timer_ok(83.25f, HUD_TIMER_HIDDEN | 1u)) fail("race_rules: a hidden timer taken");
    if (hud_timer_ok(-1.0f, 0) || hud_timer_ok(6000.0f, 0) || hud_timer_ok(NAN, 0))
        fail("race_rules: a time the timer could not show taken");
    if (!hud_place_ok(2, 1, 2) || !hud_place_ok(2, 1, 1))
        fail("race_rules: a place agreeing from 1 or from 0 refused");
    if (hud_place_ok(2, 1, 3) || hud_place_ok(2, 0, 2) || hud_place_ok(0, 1, 0)
        || hud_place_ok(9, 1, 9))
        fail("race_rules: a place that does not agree, or could not be one, taken");
    if (!hud_lap_ok(2, 3, 1, 2) || !hud_lap_ok(2, 3, 1, 1) || !hud_lap_ok(3, 3, 1, 3))
        fail("race_rules: a lap agreeing refused");
    if (hud_lap_ok(4, 3, 1, 4) || hud_lap_ok(0, 3, 1, 0) || hud_lap_ok(1, 0, 1, 1)
        || hud_lap_ok(2, 3, 0, 2) || hud_lap_ok(2, 3, 1, 5))
        fail("race_rules: a lap that does not agree, or could not be one, taken");
    printf("race_rules: timer, place and lap rules hold\n");
}

static void race_draw(void)
{
    HkState s;
    HkBuf b;
    Box tbox, rbox;
    int race_only, both;
    memset(&s, 0, sizeof s);
    s.group = ',';
    s.show_timer = 1;
    s.timer_s = 83.25f;
    if (!draw(&b, &s)) fail("race_draw: no timer drawn");
    tbox = box_of(&b);
    if (fabsf((tbox.x0 + tbox.x1) / 2 - 320.0f) > 12.0f || tbox.y1 > 60.0f)
        fail("race_draw: timer not at the top centre");
    memset(&s, 0, sizeof s);
    s.group = ',';
    s.show_race = 1;
    s.race_pos = 2; s.lap = 2; s.laps = 3;
    if (!draw(&b, &s)) fail("race_draw: no race block drawn");
    rbox = box_of(&b);
    race_only = b.n;
    if (rbox.x0 > 40.0f || rbox.x1 > 320.0f || rbox.y1 > 120.0f)
        fail("race_draw: race block not at the top left");
    s.show_score = 1;
    s.score = 12345;
    draw(&b, &s);
    both = b.n;
    if (both != race_only) fail("race_draw: the score drew beside the race block");
    printf("race_draw: timer %.0f..%.0f x %.0f..%.0f, race %.0f..%.0f x %.0f..%.0f, %d verts\n",
           tbox.x0, tbox.x1, tbox.y0, tbox.y1, rbox.x0, rbox.x1, rbox.y0, rbox.y1, race_only);
}

static void name_state(HkState *s, int with_name)
{
    memset(s, 0, sizeof *s);
    s->group = ',';
    s->show_score = 1;
    s->score = 1200;
    s->show_combo = 1;
    s->combo_base = 100; s->combo_mult = 2; s->combo_accum = 300;
    s->combo_total = 500; s->combo_fade = 1.0f;
    if (with_name) {
        s->show_name = 1;
        strcpy(s->name, "MADE UP TRICK");
        s->name_fade = 1.0f;
        s->name_slide = 1.0f;
    }
}

static void name_draw(void)
{
    HkState s;
    HkBuf b, b2;
    Box plain, named;
    int n0, i;
    float minx_full, minx_slid;
    unsigned amax_full, amax_half;

    name_state(&s, 0);
    if (!draw(&b, &s)) fail("name_draw: drew nothing");
    n0 = b.n;
    plain = box_of(&b);
    name_state(&s, 1);
    draw(&b, &s);
    if (!(b.n > n0)) fail("name_draw: the name drew nothing");
    named = box_of(&b);
    /* under the strip: the block reaches lower with the name in it */
    if (!(named.y1 > plain.y1)) fail("name_draw: not under the strip");
    /* the name's verts are the block's tail */
    minx_full = 1e9f; amax_full = 0;
    for (i = n0; i < b.n; i++) {
        if (b.v[i].x < minx_full) minx_full = b.v[i].x;
        if ((b.v[i].col >> 24) > amax_full) amax_full = b.v[i].col >> 24;
    }
    /* slide 0: the same drawing, pushed left by its own slide */
    s.name_slide = 0.0f;
    draw(&b2, &s);
    if (b2.n != b.n) fail("name_draw: the slide changed the drawing's shape");
    minx_slid = 1e9f;
    for (i = n0; i < b2.n; i++)
        if (b2.v[i].x < minx_slid) minx_slid = b2.v[i].x;
    if (!(minx_full - minx_slid > 10.0f))
        fail("name_draw: the slide did not move the name");
    /* the node's fade halves the name's alpha */
    s.name_slide = 1.0f;
    s.name_fade = 0.5f;
    draw(&b2, &s);
    amax_half = 0;
    for (i = n0; i < b2.n; i++)
        if ((b2.v[i].col >> 24) > amax_half) amax_half = b2.v[i].col >> 24;
    if (!(amax_half < amax_full && amax_half > amax_full / 4))
        fail("name_draw: the fade did not halve the name's alpha");
    /* with the count on too, the count moves below the name */
    name_state(&s, 1);
    s.show_tricks = 1; s.tricks = 7;
    draw(&b, &s);
    named = box_of(&b);
    name_state(&s, 0);
    s.show_tricks = 1; s.tricks = 7;
    draw(&b2, &s);
    plain = box_of(&b2);
    if (!(named.y1 > plain.y1))
        fail("name_draw: the count did not move below the name");
    printf("name_draw: under the strip, sliding in, fading with the node\n");
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    if (!strcmp(argv[1], "soul_rules")) soul_rules();
    else if (!strcmp(argv[1], "soul_log")) soul_log();
    else if (!strcmp(argv[1], "soul_draw")) soul_draw();
    else if (!strcmp(argv[1], "item_rules")) item_rules();
    else if (!strcmp(argv[1], "item_draw")) item_draw();
    else if (!strcmp(argv[1], "tags_rules")) tags_rules();
    else if (!strcmp(argv[1], "tags_draw")) tags_draw();
    else if (!strcmp(argv[1], "left_rules")) left_rules();
    else if (!strcmp(argv[1], "left_popup")) left_popup();
    else if (!strcmp(argv[1], "race_rules")) race_rules();
    else if (!strcmp(argv[1], "race_draw")) race_draw();
    else if (!strcmp(argv[1], "name_draw")) name_draw();
    else return 2;
    return 0;
}
