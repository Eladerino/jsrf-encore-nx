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
#include "dk_hud_test.h"
#include "hud_box.h"
#include "hud_page.h"
#include "soul_live.h"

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
    HkBuf b = { 0 };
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
    /* the pickup on the tape: what the slot and the item agree on */
    if (hud_item_pickup(2, 3, 3, 0, 1, 3) != 3) fail("item_rules: a held skull not taken");
    if (hud_item_pickup(2, 3, 3, 0, 0, 0) != 3) fail("item_rules: not taken by the slot alone");
    if (hud_item_pickup(2, 0, 3, 0, 1, 3) != 3) fail("item_rules: not taken by the stat alone");
    if (hud_item_pickup(2, 10, 10, 0, 0, 10) != HUD_ITEM_BALL) fail("item_rules: the ball not taken");
    if (hud_item_pickup(2, 0, 3, 0, 1, 0) != -1) fail("item_rules: a stale icon taken");
    if (hud_item_pickup(2, 1, 1, 0, 1, 1) != -1) fail("item_rules: the unseen item taken");
    if (hud_item_pickup(2, 11, 11, 0, 0, 0) != -1) fail("item_rules: an unknown item taken");
    if (hud_item_pickup(7, -1, 5, 0, 1, -1) != 5) fail("item_rules: a pickup leaving not faded out");
    if (hud_item_pickup(HUD_ITEM_SPIN, -1, -1, 0, 1, -1) != 0 || hud_item_pickup(HUD_ITEM_SPIN, -1, -1, 8, 1, -1) != 8)
        fail("item_rules: the spin not taken");
    if (hud_item_pickup(HUD_ITEM_SPIN, -1, -1, 9, 1, -1) != -1) fail("item_rules: a spin past its icons taken");
    if (hud_item_pickup(0x41200000u, 3, 3, 0, 1, 3) != -1) fail("item_rules: a state that is none taken");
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
    HkBuf b = { 0 };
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
    HkBuf b = { 0 };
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
        HkBuf b2 = { 0 };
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
    /* every mode it runs in, and no word that is not a mode */
    if (!hud_timer_mode_ok(0) || !hud_timer_mode_ok(3) || !hud_timer_mode_ok(7)) fail("race_rules: a mode not taken");
    if (hud_timer_mode_ok(0x42A60000u) || hud_timer_mode_ok(~0u)) fail("race_rules: a word that is no mode taken");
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
    /* with laps both or neither; without them the place by itself */
    if (!hud_place_take(1, 1, 0.01) || hud_place_take(1, 0, 0.01) || hud_place_take(0, 1, 0.01) || hud_place_take(0, 0, 99))
        fail("race_rules: a place without its lap, or one that isn't one");
    if (!hud_place_take(1, 0, 0.3) || !hud_place_take(1, 0, 1e6)) fail("race_rules: a race with no laps keeps the game's place");
    printf("race_rules: timer, place and lap rules hold\n");
}

static void race_draw(void)
{
    HkState s;
    HkBuf b = { 0 };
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
    if (both <= race_only) fail("race_draw: no score in a race");
    b.v += race_only; b.n -= race_only;
    if (box_of(&b).y0 < rbox.y1 - 1) fail("race_draw: the score over the race block");
    s.show_score = 0; s.laps = 0;
    if (!draw(&b, &s) || b.n >= race_only) fail("race_draw: a lap in a race that has none");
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
    HkBuf b = { 0 }, b2 = { 0 };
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

/* ---- soul_live: the live indicator's reading and state --------------- */

static uint8_t s_live_mem[8u << 20];
#define LIVE_TOP ((uint32_t)sizeof s_live_mem)

static void live_put(uint32_t at, uint32_t v) { memcpy(s_live_mem + at, &v, sizeof v); }
static uint32_t live_word(uint32_t bank, uint32_t index, uint32_t value)
{ return bank | (index << 3) | (value << 19); }
static void live_flag_set(uint32_t bank, uint32_t index)
{
    static const uint32_t off[4] = { 0x6A14u, 0x18u, 0x58u, 0x98u };
    uint32_t at = 0x001EFFB0u + off[bank] + (index >> 5) * 4u;
    uint32_t v;
    memcpy(&v, s_live_mem + at, sizeof v);
    v |= 1u << (index & 31u);
    memcpy(s_live_mem + at, &v, sizeof v);
}
/* A course mission in fake guest memory: flow 0x10000, script 0x20000,
 * triggers 0x40000, course 0x60000, its record 0x63000. */
static void live_course_build(int first_step_fails)
{
    memset(s_live_mem, 0, sizeof s_live_mem);
    live_put(0x10000 + 0x58, 0x910);
    live_put(0x10000 + 0x1040, 0x20000);
    live_put(0x10000 + 0x94, 0x30000);
    live_put(0x20000 + 0x17C, 0x40000);
    live_put(0x20000 + 0x17C + 4, 1);
    live_put(0x20000 + 0xB4 + 4, 1);
    live_put(0x40000 + 0x10, 0x11);                 /* op: course */
    live_put(0x40000 + 0x14, 0);                    /* player 0 */
    live_put(0x40000 + 0x18, 0);                    /* course 0 */
    live_put(0x40000 + 0x00, 0x50000);              /* IF list */
    live_put(0x40000 + 0x04, 1);
    live_put(0x50000, live_word(0, 5, 1));          /* MF[5] = 1 */
    live_put(0x40000 + 0x08, 0x50100);              /* SETS list */
    live_put(0x40000 + 0x0C, 1);
    live_put(0x50100, live_word(3, 0xC0, 1));       /* RT[C0] = 1 */
    live_put(0x30000, 0x60000);
    live_put(0x60000 + 0x00, 0x61000);
    live_put(0x60000 + 0x04, 0x63000);   /* player 0's record, a pointer each */
    live_put(0x61000, 0x64000);
    live_put(0x61000 + 4, 2);
    live_put(0x64000 + 0x1C, first_step_fails ? 1 : 0);
}

static void live_read_case(void)
{
    SoulLiveChallenge c;
    SoulLiveSample s;

    /* No challenge in empty memory, and none from a bad flow. */
    memset(s_live_mem, 0, sizeof s_live_mem);
    if (soul_live_read(s_live_mem, LIVE_TOP, 0x10000, &c)) fail("soul_live_read: challenge in empty memory");
    if (soul_live_read(s_live_mem, LIVE_TOP, 0x40, &c)) fail("soul_live_read: challenge from a low flow");

    live_course_build(0);
    if (!soul_live_read(s_live_mem, LIVE_TOP, 0x10000, &c)) fail("soul_live_read: the course not found");
    if (c.kind != SOUL_LIVE_COURSE || c.course != 0 || c.player != 0) fail("soul_live_read: the course's ids");
    if (c.nif != 1 || c.cond[0] != live_word(0, 5, 1)) fail("soul_live_read: the course's condition");
    if (c.award != live_word(3, 0xC0, 1)) fail("soul_live_read: the course's award");

    /* Not under way until its condition holds. */
    if (!soul_live_sample(s_live_mem, LIVE_TOP, &c, &s)) fail("soul_live_read: the course not sampled");
    if (s.under_way || s.progress) fail("soul_live_read: under way with no condition");
    live_flag_set(0, 5);
    if (!soul_live_sample(s_live_mem, LIVE_TOP, &c, &s)) fail("soul_live_read: the course not sampled 2");
    if (!s.under_way) fail("soul_live_read: not under way with its condition set");
    if (s.progress) fail("soul_live_read: progress before the game can fail it");

    /* Partway through a first step with no fail boxes: still nothing.
     * With fail boxes, the same motion is progress. */
    live_put(0x63000 + 0x0C, 0x3F800000u);          /* the timer, 1.0f */
    if (!soul_live_sample(s_live_mem, LIVE_TOP, &c, &s)) fail("soul_live_read: sample 3");
    if (!s.moving || s.progress) fail("soul_live_read: a safe first step counted");
    live_put(0x64000 + 0x1C, 1);
    if (!soul_live_sample(s_live_mem, LIVE_TOP, &c, &s)) fail("soul_live_read: sample 4");
    if (!s.progress) fail("soul_live_read: a failable first step not counted");

    /* Past the first step: progress, whatever the boxes. */
    live_put(0x64000 + 0x1C, 0);
    live_put(0x63000 + 0x08, 1);                    /* step 1 */
    if (!soul_live_sample(s_live_mem, LIVE_TOP, &c, &s)) fail("soul_live_read: sample 5");
    if (!s.progress || s.done) fail("soul_live_read: step 1 not progress");

    /* The award reads awarded. */
    live_flag_set(3, 0xC0);
    if (!soul_live_sample(s_live_mem, LIVE_TOP, &c, &s)) fail("soul_live_read: sample 6");
    if (!s.awarded) fail("soul_live_read: the award not read");

    /* Sheets: the touch-set condition is the progress, the other is
     * the gate. */
    memset(s_live_mem, 0, sizeof s_live_mem);
    live_put(0x10000 + 0x1040, 0x20000);
    live_put(0x20000 + 0x17C, 0x40000);
    live_put(0x20000 + 0x17C + 4, 2);
    live_put(0x40000 + 0x10, 0x20);                 /* op: sheets */
    live_put(0x40000 + 0x00, 0x50000);
    live_put(0x40000 + 0x04, 2);
    live_put(0x50000, live_word(0, 7, 1));          /* a sheet (touch-set) */
    live_put(0x50004, live_word(0, 9, 1));          /* the gate */
    live_put(0x40000 + 0x08, 0x50100);
    live_put(0x40000 + 0x0C, 1);
    live_put(0x50100, live_word(3, 0xC1, 1));
    live_put(0x40054 + 0x10, 0x01);                 /* op: touch */
    live_put(0x40054 + 0x08, 0x50200);
    live_put(0x40054 + 0x0C, 1);
    live_put(0x50200, live_word(0, 7, 1));
    if (!soul_live_read(s_live_mem, LIVE_TOP, 0x10000, &c)) fail("soul_live_read: the sheets not found");
    if (c.kind != SOUL_LIVE_SHEETS || c.nsheets != 1 || c.nif != 1) fail("soul_live_read: the sheets split wrong");
    live_flag_set(0, 9);
    if (!soul_live_sample(s_live_mem, LIVE_TOP, &c, &s)) fail("soul_live_read: sheets sample");
    if (!s.under_way || s.progress) fail("soul_live_read: sheets under way wrong");
    live_flag_set(0, 7);
    if (!soul_live_sample(s_live_mem, LIVE_TOP, &c, &s)) fail("soul_live_read: sheets sample 2");
    if (s.progress != 1 || !s.done) fail("soul_live_read: the one sheet not done");
    printf("soul_live_read: course and sheets read from the mission's own script\n");
}

/* A page the game has given back, as the kernel's bitmap tells it: what
 * faulted on the way out of Rokkaku-dai Heights. Reading it here is
 * seen by its word: a record there says step 1. */
static uint32_t s_live_gone;
static int live_readable(uint32_t va, uint32_t len)
{ return va + len <= s_live_gone || va >= s_live_gone + 0x1000u; }

static void live_gone_case(void)
{
    static const uint32_t pages[] = { 0x30000, 0x60000, 0x61000, 0x63000, 0x64000, 0x10000, 0x20000 };
    SoulLiveChallenge c, none;
    SoulLiveSample s;
    unsigned i;
    live_course_build(1);
    live_flag_set(0, 5);
    live_put(0x63000 + 0x08, 1);                    /* step 1 */
    live_put(0x63000 + 0x0C, 0x3F800000u);
    if (!soul_live_read(s_live_mem, LIVE_TOP, 0x10000, &c)) fail("soul_live_gone: the course not found");
    soul_live_set_readable_hook(live_readable);
    s_live_gone = 0x700000;                         /* a page nobody asks for */
    if (!soul_live_sample(s_live_mem, LIVE_TOP, &c, &s) || s.step != 1) fail("soul_live_gone: a course in memory not read");
    for (i = 0; i < sizeof pages / sizeof pages[0]; i++) {
        s_live_gone = pages[i];
        if (soul_live_sample(s_live_mem, LIVE_TOP, &c, &s)) {
            if (pages[i] == 0x10000 || pages[i] == 0x20000) fail("soul_live_gone: the flow or the script read off a page given back");
            if (pages[i] <= 0x60000 && s.step) fail("soul_live_gone: the record found through a page given back");
            if (pages[i] == 0x63000 && (s.step || s.moving)) fail("soul_live_gone: the record read off a page given back");
        }
    }
    s_live_gone = 0x40000;                          /* the triggers */
    if (soul_live_read(s_live_mem, LIVE_TOP, 0x10000, &none)) fail("soul_live_gone: a challenge read off a page given back");
    soul_live_set_readable_hook(NULL);
    printf("soul_live_gone: nothing is read off a page the game gave back\n");
}

static void live_state_case(void)
{
    SoulLiveShow show;
    SoulLiveSample s;
    float alpha, red, scale;

    soul_live_reset(&show);
    memset(&s, 0, sizeof s);
    s.under_way = 1;
    if (soul_live_step(&show, SOUL_LIVE_COURSE, &s, 0.0) != SOUL_LIVE_SAME) fail("soul_live_state: an event with no progress");
    if (soul_live_quad(&show, 0.0, &alpha, &red, &scale)) fail("soul_live_state: shown with no progress");

    s.progress = 1;
    if (soul_live_step(&show, SOUL_LIVE_COURSE, &s, 1.0) != SOUL_LIVE_SHOWN) fail("soul_live_state: not shown on progress");
    if (!soul_live_quad(&show, 1.125, &alpha, &red, &scale) || !near(alpha, 0.5f)) fail("soul_live_state: the fade-in");
    if (!soul_live_quad(&show, 1.3, &alpha, &red, &scale) || !near(alpha, 1.0f) || red != 0.0f) fail("soul_live_state: not on");

    s.progress = 0;                                 /* back to nothing: failed */
    if (soul_live_step(&show, SOUL_LIVE_COURSE, &s, 2.0) != SOUL_LIVE_FAILED) fail("soul_live_state: the drop not a failure");
    if (!soul_live_quad(&show, 2.1, &alpha, &red, &scale) || red <= 0.0f) fail("soul_live_state: not turning red");
    soul_live_step(&show, SOUL_LIVE_COURSE, &s, 3.2);   /* the red hold ends: out */
    if (!soul_live_quad(&show, 3.3, &alpha, &red, &scale) || alpha >= 1.0f || red <= 0.0f) fail("soul_live_state: the red fade-out");
    if (soul_live_quad(&show, 3.6, &alpha, &red, &scale)) fail("soul_live_state: still up after failing");

    /* The award fades it out with no red. */
    soul_live_reset(&show);
    memset(&s, 0, sizeof s);
    s.under_way = 1; s.progress = 1;
    soul_live_step(&show, SOUL_LIVE_COURSE, &s, 0.0);
    s.awarded = 1;
    if (soul_live_step(&show, SOUL_LIVE_COURSE, &s, 1.0) != SOUL_LIVE_DONE) fail("soul_live_state: the award not done");
    if (!soul_live_quad(&show, 1.1, &alpha, &red, &scale) || red != 0.0f) fail("soul_live_state: red on the award");

    /* A new sheet pulses the badge. */
    soul_live_reset(&show);
    memset(&s, 0, sizeof s);
    s.under_way = 1; s.progress = 1;
    soul_live_step(&show, SOUL_LIVE_SHEETS, &s, 0.0);
    soul_live_step(&show, SOUL_LIVE_SHEETS, &s, 0.5);
    s.progress = 2;
    if (soul_live_step(&show, SOUL_LIVE_SHEETS, &s, 1.0) != SOUL_LIVE_PULSED) fail("soul_live_state: no pulse on a new sheet");
    if (!soul_live_quad(&show, 1.15, &alpha, &red, &scale) || scale <= 1.0f) fail("soul_live_state: the pulse not grown");
    printf("soul_live_state: shown on track, red on failure, out on the award\n");
}

static void live_draw_case(void)
{
    HkState s;
    HkBuf b = { 0 };
    int i, red_diff = 0;

    memset(&s, 0, sizeof s);
    s.show_soul_live = 1;
    s.soul_live_alpha = 1.0f;
    s.soul_live_scale = 1.0f;
    b.v = s_verts; b.cap = HK_MAX_VERTS;

    b.n = 0; b.dropped = 0;
    if (hk_draw(&b, &s, 640, 480) <= 0) fail("soul_live_draw: nothing in the classic HUD");
    b.n = 0; b.dropped = 0;
    if (hk_draw_refined(&b, &s, 640, 480) <= 0) fail("soul_live_draw: nothing in the refined HUD");
    b.n = 0; b.dropped = 0;
    if (hk_draw_deck(&b, &s, 640, 480) <= 0) fail("soul_live_draw: nothing in the Deck HUD");

    /* Red is a colour change, not just a flag. */
    b.n = 0; b.dropped = 0;
    hk_draw_deck(&b, &s, 640, 480);
    {
        HkVert first[64];
        int n0 = b.n < 64 ? b.n : 64;
        memcpy(first, b.v, (size_t)n0 * sizeof first[0]);
        s.soul_live_red = 0.5f;
        b.n = 0; b.dropped = 0;
        hk_draw_deck(&b, &s, 640, 480);
        for (i = 0; i < n0 && i < b.n; i++)
            if (first[i].col != b.v[i].col) red_diff = 1;
    }
    if (!red_diff) fail("soul_live_draw: red changed no colour");

    /* Alpha 0 draws nothing. */
    s.soul_live_red = 0.0f;
    s.soul_live_alpha = 0.0f;
    b.n = 0; b.dropped = 0;
    if (hk_draw_deck(&b, &s, 640, 480) != 0) fail("soul_live_draw: drawn at alpha 0");
    printf("soul_live_draw: the badge in all three HUD styles, red when failing\n");
}

/* Only the mission pieces: every other piece's flag off. */
static void banner_state(HkState *s, const char *line)
{
    memset(s, 0, sizeof *s);
    s->group = ',';
    if (line) {
        s->show_mission = s->mission_centre = 1;
        snprintf(s->mission, sizeof s->mission, "%s", line);
    }
}

static void banner_rules(void)
{
    HkState s;
    HkDeckAnim an;
    memset(&an, 0, sizeof an);
    banner_state(&s, NULL);
    hk_deck_step(&an, &s, 1.0f / 60);            /* primes, no mission */
    hk_deck_step(&an, &s, 1.0f / 60);
    if (an.banner_line[0]) fail("banner_rules: a banner with no mission");
    if (an.banner_age < 90.0f) fail("banner_rules: the age moved with no mission");
    banner_state(&s, "TAG ALL FIVE WALLS BY THE CANAL!");
    hk_deck_step(&an, &s, 1.0f / 60);            /* the line appears */
    if (strcmp(an.banner_line, s.mission)) fail("banner_rules: the line was not taken");
    if (an.banner_age != 0.0f) fail("banner_rules: the slap did not start");
    hk_deck_step(&an, &s, 0.05f);
    hk_deck_step(&an, &s, 0.05f);
    if (near(an.banner_age, 0.0f)) fail("banner_rules: the age stuck");
    if (strcmp(an.banner_line, s.mission)) fail("banner_rules: the line was lost");
    banner_state(&s, "NOW TAG THE ROOF!");
    hk_deck_step(&an, &s, 0.05f);                /* the line changes */
    if (an.banner_age != 0.0f) fail("banner_rules: a change did not slap again");
    if (strcmp(an.banner_line, s.mission)) fail("banner_rules: the new line was not taken");
    banner_state(&s, NULL);
    hk_deck_step(&an, &s, 0.05f);                /* the mission ends mid-hold */
    if (an.banner_age < 3.7f) fail("banner_rules: the end did not start the exit");
    if (strcmp(an.banner_line, "NOW TAG THE ROOF!")) fail("banner_rules: the exit lost its line");
    {
        int i;
        for (i = 0; i < 10; i++) hk_deck_step(&an, &s, 0.1f);
    }
    if (an.banner_line[0]) fail("banner_rules: the copy was kept past the exit");
    banner_state(&s, "NOW TAG THE ROOF!");
    hk_deck_step(&an, &s, 0.05f);                /* the same line, a new mission */
    if (an.banner_age != 0.0f) fail("banner_rules: a returned line did not slap");
    /* a race keeps the banner down */
    memset(&an, 0, sizeof an);
    banner_state(&s, "RACE THE TRAIN!");
    s.show_race = 1;
    hk_deck_step(&an, &s, 1.0f / 60);
    hk_deck_step(&an, &s, 1.0f / 60);
    if (an.banner_line[0]) fail("banner_rules: it slapped during a race");
    printf("banner_rules: appear, change, end and race rules hold\n");
}

static int band_verts(const HkBuf *b, float *cx, unsigned *amax, Box *bb);

/* Entering Rokkaku-dai Heights (the owner, Dec 31, 2026: "I get it for a
 * moment, then the dialog, then it's back again"): the line comes, a talk
 * box has the corner from a moment later for longer than a banner lasts,
 * another follows, and they stop. Nothing across the middle at any time: the
 * corner's line types in with the game, stands aside for the talk, whole
 * past the edge, and is back in its place after. With the centre banner
 * switched on it shows once, whole, whatever is said. */
static void banner_talk(void)
{
    HkState s;
    HkBuf b = { 0 };
    HkDeckAnim an;
    Box box;
    float cx, home = 0, up = 0;
    unsigned amax;
    int i, slaps = 0, centre;
    for (centre = 0; centre < 2; centre++) {
        memset(&an, 0, sizeof an);
        banner_state(&s, NULL);
        hk_deck_step(&an, &s, 1.0f / 60);
        for (slaps = 0, up = 0, i = 0; i < 60 * 20; i++) {
            const float t = i / 60.0f;
            const int talk = (t >= 1.8f && t < 9) || (t >= 9.8f && t < 13), typed = (int)((t - 1) * 40);
            banner_state(&s, t >= 1 ? "GO TO THE HEIGHTS!" : NULL);
            s.mission_centre = centre;
            s.mission_serial = t >= 1 ? 5 : 0;
            s.mission_typed = t >= 1 && typed < 18 ? (typed < 1 ? 1 : typed) : 0;
            s.show_area = 1;
            strcpy(s.area, "ROKKAKU-DAI HEIGHTS");
            s.corner_busy = talk;
            hk_deck_step(&an, &s, 1.0f / 60);
            if (an.banner_age == 0 && an.banner_line[0]) slaps++;
            if (an.banner_line[0] && an.banner_age < 4.3f) up += 1.0f / 60;
            s.anim = &an;
            draw(&b, &s);
            if (b.dropped) fail("banner_talk: pieces dropped");
            if (!centre && band_verts(&b, &cx, &amax, &box)) fail("banner_talk: something across the middle");
            if (centre) continue;
            if (t > 1.02f && t < 1.1f) {                        /* the line alone */
                s.show_area = 0;
                draw(&b, &s);
                if (box_of(&b).x1 > 110) fail("banner_talk: the line did not type in");
                continue;
            }
            box = box_of(&b);
            if (t > 1.6f && t < 1.75f) home = box.x1;           /* typed whole, in its place */
            if (((t > 2.1f && t < 8.9f) || (t > 10.1f && t < 12.9f)) && box.x1 > 0) fail("banner_talk: the strips are in the talk box's way");
            if (t > 13.3f && fabsf(box.x1 - home) > 0.5f) fail("banner_talk: the strips are not back in place");
        }
        if (slaps != centre) fail("banner_talk: the wrong number of banners");
        if (centre && up < 4.2f) fail("banner_talk: the talk cut the banner short");
    }
    if (home < 150) fail("banner_talk: no line in the corner");
    /* still, with no motion kept: in place, or not there at all */
    banner_state(&s, "GO TO THE HEIGHTS!");
    draw(&b, &s);
    if (box_of(&b).x0 < 0) fail("banner_talk: the still strip is not in place");
    s.corner_busy = 1;
    draw(&b, &s);
    if (box_of(&b).x1 > 0) fail("banner_talk: the still strip is in the way");
    /* a long line's two rows, typed part way: the first whole, the second begun */
    banner_state(&s, "GO BACK TO THE GARAGE AND TALK TO THE PROFESSOR THEN MEET EVERYONE");
    draw(&b, &s);
    i = b.n;
    s.mission_typed = 50;
    draw(&b, &s);
    if (!(b.n < i && b.n > i / 2)) fail("banner_talk: two rows do not type in turn");
    /* the centre banner: play stopping for a scene, then the same line, is no
     * news; another area is */
    memset(&an, 0, sizeof an);
    banner_state(&s, NULL);
    hk_deck_step(&an, &s, 1.0f / 60);
    for (slaps = 0, i = 0; i < 600; i++) {
        banner_state(&s, i < 60 || i > 300 ? "GO TO THE HEIGHTS!" : NULL);
        s.mission_serial = 9;
        hk_deck_step(&an, &s, 1.0f / 60);
        if (an.banner_age == 0 && an.banner_line[0]) slaps++;
    }
    if (slaps != 1) fail("banner_talk: slapped again after a scene");
    s.mission_serial = 10;
    hk_deck_step(&an, &s, 1.0f / 60);
    if (an.banner_age != 0) fail("banner_talk: a new entry has no banner");
    if (!hud_talk_box(1) || !hud_talk_box(7) || hud_talk_box(0) || hud_talk_box(8)) fail("banner_talk: a talk box's states");
    printf("banner_talk: nothing across the middle, the corner's line out of the talk's way and back\n");
}

static void count_rules(void)
{
    const float on[4] = { 0, 1, 0, 0 }, small[4] = { 1, 0.5f, 1, 1 }, bad[4] = { 0, 83.25f, 0, 0 }, nan4[4] = { 0, NAN, 0, 0 };
    unsigned k, w;
    if (!hud_count_ok(0, 1, 2, on, small)) fail("count_rules: a countdown not taken");
    if (hud_count_ok(0, 1, 5, on, small)) fail("count_rules: taken once done");
    {   /* a whole one, a step at a time as the game counts it: ours at every step, and each of the four seen whole */
        float bright[4] = { 0, 0, 0, 0 }, grow[4] = { 1, 1, 1, 1 }, most[4] = { 0, 0, 0, 0 };
        uint32_t at = 0, state = 2;
        int steps = 0, i;
        while (state != 5u && steps < 1000) {
            if (state == 2u) {
                volatile float g = grow[at] - 1.0f / 60.0f;
                bright[at] += 1.0f / 60.0f; if (bright[at] > 1) bright[at] = 1;
                grow[at] = g;
                if (g <= 0 && ++at > 3) { at = 3; state = 4; }
                for (i = 0; i < (int)at; i++) if ((bright[i] -= 1.0f / 30.0f) < 0) bright[i] = 0;
            } else if ((bright[at] -= 1.0f / 30.0f) <= 0) { bright[at] = 0; state = 5; }
            steps++;
            for (i = 0; i < 4; i++) if (bright[i] > most[i]) most[i] = bright[i];
            if (state != 5u && !hud_count_ok(0, at, state, bright, grow)) fail("count_rules: a count goes back to the game on its way");
        }
        if (steps < 240 || most[0] < 0.9f || most[1] < 0.9f || most[2] < 0.9f || most[3] < 0.9f) fail("count_rules: not the whole of it");
        if (grow[0] > -0.016f) fail("count_rules: the step past nothing isn't there, so this proves less than it did");
    }
    if (hud_count_ok(0, 4, 2, on, small) || hud_count_ok(3, 1, 2, on, small)) fail("count_rules: a word that is none taken");
    if (hud_count_ok(0, 1, 2, bad, small) || hud_count_ok(0, 1, 2, nan4, small) || hud_count_ok(0, 1, 2, on, bad))
        fail("count_rules: strengths that are none taken");
    if (!hud_count_ok(1, 77, 2, on, bad) || !hud_count_ok(2, 0, 2, on, small)) fail("count_rules: a lesson's word not taken");
    /* the numbers a sign says, against the kit's own words */
    if (strcmp(hk_word_text(hud_sign_word(0, 0)), "FINISH!") || strcmp(hk_word_text(hud_sign_word(0, 3)), "YOU LOSE")
        || strcmp(hk_word_text(hud_sign_word(0, 7)), "YOU WIN!") || strcmp(hk_word_text(hud_sign_word(0, 11)), "TIME UP")
        || strcmp(hk_word_text(hud_sign_word(0, 12)), "COMPLETE!") || strcmp(hk_word_text(hud_sign_word(0, 0x2C)), "FINAL LAP")
        || strcmp(hk_word_text(hud_sign_word(1, 0x28)), "1ST") || strcmp(hk_word_text(hud_sign_word(1, 0x2B)), "4TH"))
        fail("count_rules: a sign says the wrong word");
    if ((int)HUD_WORD_1ST != (int)HK_WORD_1ST || (int)HUD_WORD_GO != (int)HK_WORD_GO || (int)HUD_WORD_OK != (int)HK_WORD_OK)
        fail("count_rules: the numbers differ");
    for (k = 0; k < 256; k++) {
        const int a = hud_sign_word(0, k), b = hud_sign_word(1, k);
        if (a < 0 || a >= HK_WORDS || b < 0 || b >= HK_WORDS) fail("count_rules: a word out of range");
        if (b && (k < 0x28 || k > 0x2B)) fail("count_rules: an area's name taken for a word");
    }
    if (hud_sign_word(0, 8) || hud_sign_word(0, 13) || hud_sign_word(0, 14) || hud_sign_word(0, ~0u)) fail("count_rules: an unknown sign taken");
    for (w = 1; w < HK_WORDS; w++) if (!hk_word_text((int)w)[0]) fail("count_rules: a word with no lettering");
    if (hk_word_text(0)[0] || hk_word_text(HK_WORDS)[0]) fail("count_rules: lettering for no word");
    printf("count_rules: the countdown and the signs' words hold\n");
}

/* Every word and count, large in the middle at 16:9 and inside the frame at
 * 4:3, fading on the game's own strength; and the fullest race HUD with GO!
 * over it drops nothing. */
static void say_draw(void)
{
    HkState s;
    HkBuf b = { 0 };
    Box full, faint;
    int w, i, most;
    for (w = 1; w < HK_WORDS; w++) {
        memset(&s, 0, sizeof s);
        s.group = ',';
        s.word = w;
        s.word_in = 1;
        if (!draw(&b, &s) || b.dropped) fail("say_draw: a word not drawn whole");
        full = box_of(&b);
        if (full.x0 < 0 || full.x1 > 640) fail("say_draw: a word past the 4:3 frame");
        if (fabsf((full.x0 + full.x1) / 2 - 320) > 25) fail("say_draw: a word not in the middle");
        s.word_in = 0.2f;
        draw(&b, &s);
        faint = box_of(&b);
        if (faint.amax >= full.amax) fail("say_draw: a word leaving did not fade");
        s.word_in = 0;
        if (draw(&b, &s)) fail("say_draw: something left of a word gone");
    }
    memset(&s, 0, sizeof s);
    s.group = ',';
    s.show_count = 1;
    s.count_bright[1] = 1;
    if (!draw(&b, &s)) fail("say_draw: no count");
    full = box_of(&b);
    s.count_grow[1] = 1;
    draw(&b, &s);
    faint = box_of(&b);
    if (!(faint.y1 - faint.y0 > 1.5f * (full.y1 - full.y0))) fail("say_draw: a count does not come in large");
    /* the fullest race there is */
    for (i = 0; i < 4; i++) { s.count_bright[i] = 1; s.count_grow[i] = 0; }
    s.word = HK_WORD_GAME_OVER; s.word_in = 1;
    s.show_health = s.show_cans = s.show_speed = s.show_race = s.show_timer = s.show_soul = s.show_pickup = 1;
    s.boosting = 1; s.speed = s.health = 1; s.cans = s.cans_cap = 30; s.race_pos = 4; s.lap = s.laps = 9; s.soul_no = 119;
    s.pickup = HK_PICK_BOMB3; s.pickup_fade = 1;
    s.deck_fx = HK_FX_RAMP | HK_FX_HOTTIP | HK_FX_STREAKS | HK_FX_GLOW;
    most = draw(&b, &s);
    if (b.dropped) fail("say_draw: the fullest race drops pieces");
    printf("say_draw: %d words and the count hold, %d verts at the fullest race\n", HK_WORDS - 1, most);
}

/* A pickup sits under the deck's left end, clear of the tags' plate however
 * wide that is, kicks as it lands and fades with the slot. */
/* The calls, speech bubbles and notices: the picks of Dec 31, 2026. */
static int talk_only(HkBuf *b, const HkState *s, float w, float h, HkFace *f)
{
    b->v = s_verts; b->n = 0; b->cap = HK_TALK_VERTS; b->dropped = 0;
    hk_draw_talk(b, s, w, h, f);
    if (b->dropped) fail("talk_draw: pieces dropped");
    return b->n;
}
static void talk_put(HkTalk *k, const char *words)
{
    memset(k, 0, sizeof *k);
    k->show = 1;
    snprintf(k->text, sizeof k->text, "%s", words);
    k->shown = (int)strlen(k->text);
}
static void talk_draw(void)
{
    static const float size[][2] = { { 854, 480 }, { 640, 480 }, { 1024, 480 }, { 1920, 1080 } };
    static const char *const words[] = {
        "HI!", "TEST: A CALL OF THE USUAL LENGTH, ABOUT TWO ROWS OF IT.",
        "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW MMMMMMMMMMMMMMMMMMMMMMMMMMMMM AND THE REST",
        "\"POISON-JAM-LONGER\" HAS JOINED YOU! WHAT A LONG LINE THIS ONE IS, THOUGH.", "\"NOVA\" HAS JOINED YOU!", "\"\" ODD", "\"" };
    HkState s;
    HkBuf b = { 0 };
    HkDeckAnim an;
    HkFace f;
    Box box;
    char most[256];
    int i, j, k, worst = 0, up;
    float home = 0;
    for (i = 0; i < 255; i++) most[i] = i % 6 == 5 ? ' ' : (char)('A' + i % 26);
    most[255] = 0;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 8; j++)
            for (k = 0; k < 3; k++) {
                const float w = size[i][0], h = size[i][1], u = h / 480;
                memset(&s, 0, sizeof s);
                strcpy(s.press, k ? "SPACE" : "A");
                talk_put(k == 0 ? &s.call : k == 1 ? &s.bubble : &s.news, j == 7 ? most : words[j]);
                snprintf(s.call.who, sizeof s.call.who, "%s", j ? "ROKKAKU COMMANDER" : "");
                s.call.button = s.bubble.button = s.news.button = 1;
                s.call_picture = j & 1;
                if (talk_only(&b, &s, w, h, &f) < 60) fail("talk_draw: next to nothing drawn");
                if (b.n > worst) worst = b.n;
                box = box_of(&b);
                if (box.x0 < 0 || box.y0 < 0 || box.x1 > w || box.y1 > h) {
                    printf("  %d %d %d: %.0f..%.0f x %.0f..%.0f\n", i, j, k, box.x0, box.x1, box.y0, box.y1);
                    fail("talk_draw: off the picture");
                }
                if (k == 0 && box.y0 < h - 150 * u) fail("talk_draw: a call that fills the picture");
                if (k == 1 && (box.y0 < 105 * u || box.y1 > 260 * u)) fail("talk_draw: a bubble over the deck, or half the picture");
                if (k == 2 && box.x1 > w / 2 + 12 * u) { printf("  %d %d: %.0f of %.0f\n", i, j, box.x1, w); fail("talk_draw: a notice over whoever it is about"); }
                if (k == 0 && (f.s > 0) != (j & 1)) fail("talk_draw: the picture's place");
                if (f.s > 0 && (f.x < box.x0 || f.y < box.y0 || f.x + f.s > box.x1 || f.y + f.s > box.y1)) fail("talk_draw: the picture is outside its cassette");
                /* typed so far: what is there does not move as the rest comes */
                if (k < 2) {
                    HkTalk *t = k ? &s.bubble : &s.call;
                    const Box whole = box;
                    t->shown = 0;
                    talk_only(&b, &s, w, h, &f);
                    box = box_of(&b);
                    if (box.x0 != whole.x0 || box.x1 != whole.x1 || box.y0 != whole.y0) fail("talk_draw: the box grows as it types");
                }
            }
    /* coloured letters stand where plain ones would */
    for (k = 0; k < 2; k++) {
        static HkVert plain[HK_TALK_VERTS];
        HkTalk *t = k ? &s.bubble : &s.call;
        int n;
        memset(&s, 0, sizeof s);
        talk_put(t, words[1]);
        n = talk_only(&b, &s, 854, 480, &f);
        memcpy(plain, b.v, (size_t)n * sizeof *plain);
        for (i = 0; t->text[i]; i++) t->marked[i] = i / 3 % 2;
        if (talk_only(&b, &s, 854, 480, &f) != n) fail("talk_draw: colouring changes the letters");
        for (i = 0; i < n; i++)
            if (!near(plain[i].x, b.v[i].x) || !near(plain[i].y, b.v[i].y)) fail("talk_draw: coloured letters move");
    }
    /* the phone standing in the corner: the call goes beside it */
    memset(&s, 0, sizeof s);
    talk_put(&s.call, words[1]);
    s.phone_x0 = 20; s.phone_x1 = 150;
    talk_only(&b, &s, 854, 480, &f);
    if (box_of(&b).x0 < 150) fail("talk_draw: a call over the phone");
    /* the way in and out: up from under the picture and back, its words with
     * it; and one call straight after another never leaves */
    memset(&an, 0, sizeof an);
    memset(&s, 0, sizeof s);
    for (up = 0, i = 0; i < 60 * 6; i++) {
        const float t = i / 60.0f;
        memset(&s, 0, sizeof s);
        if (t >= 1 && t < 3) talk_put(&s.call, words[1]);
        if (t >= 3 && t < 4) talk_put(&s.call, words[0]);
        if (t >= 1 && t < 2) { talk_put(&s.bubble, words[1]); talk_put(&s.news, words[4]); }
        hk_deck_step(&an, &s, 1.0f / 60);
        s.anim = &an;
        talk_only(&b, &s, 854, 480, &f);
        if ((t < 0.99f || t > 4.6f) && b.n) fail("talk_draw: something there before, or left after");
        if (t > 1.6f && t < 1.9f && !home) home = box_of(&b).y1;
        if (t > 2.6f && t < 3.99f) {
            box = box_of(&b);
            if (box.y1 > 480) fail("talk_draw: a call dips between two");
            up++;
        }
        if (t > 4.05f && t < 4.15f && !strstr(an.call.text, words[0])) fail("talk_draw: a call leaves without its words");
    }
    if (up < 80) fail("talk_draw: no call");
    printf("talk_draw: calls, bubbles and notices fit every picture, %d verts at most\n", worst);
}

/* A match's scores, the questions, Retry and the message box. */
static void box_draw(void)
{
    static const float size[][2] = { { 854, 480 }, { 640, 480 }, { 1024, 480 }, { 1920, 1080 } };
    HkState s;
    HkBuf b = { 0 };
    HkDeckAnim an;
    Box box;
    int i, j, k, n, asked, said, worst = 0;
    if (HK_ASK_READY != (int)ASK_READY || HK_ASK_RETRY != (int)ASK_RETRY || HK_ASK_CONTINUE != (int)ASK_CONTINUE
        || HK_ASK_AGAIN_GARAGE != (int)ASK_AGAIN_GARAGE || HK_ASK_AGAIN_TITLE != (int)ASK_AGAIN_TITLE
        || HK_MSG_LOADING != (int)MSG_LOADING || HK_MSG_SAVING != (int)MSG_SAVING || HK_MSG_LOADED != (int)MSG_LOADED
        || HK_MSG_SAVED != (int)MSG_SAVED || HK_MSG_CANT_LOAD != (int)MSG_CANT_LOAD || HK_MSG_CANT_SAVE != (int)MSG_CANT_SAVE
        || HK_MSG_NO_TAGS != (int)MSG_NO_TAGS || HK_MSG_LOST != (int)MSG_LOST || HK_MSG_LOST_START != (int)MSG_LOST_START
        || HK_MSGS != (int)MSG_KINDS || HK_SIDES != SCORE_SIDES) fail("box_draw: the kit and the port number them apart");
#define BUF(most) (b.v = s_verts, b.n = 0, b.cap = (most), b.dropped = 0)
    for (i = 0; i < 4; i++) {
        const float w = size[i][0], h = size[i][1], u = h / 480;
        for (n = 1; n <= 4; n++)
            for (j = 0; j < 8; j++) {
                memset(&s, 0, sizeof s);
                s.scores.n = n; s.scores.middle = j & 1;
                for (k = 0; k < n; k++) {
                    s.scores.side[k].count = j & 2 ? 999 : k;
                    s.scores.side[k].colour = k;
                    snprintf(s.scores.side[k].name, sizeof s.scores.side[k].name, "%s", k ? "LOVE SHOCKERS" : "");
                }
                if (j & 4) { s.phone_x0 = 20 * u; s.phone_x1 = 150 * u; }
                BUF(HK_TALK_VERTS);
                hk_draw_scores(&b, &s, w, h);
                box = box_of(&b);
                if (b.dropped || b.n < 1000 * n) fail("box_draw: a match's scores don't fit their buffer");
                if (b.n > worst) worst = b.n;
                if (box.x0 < 0 || box.y0 < 0 || box.x1 > w || box.y1 > h) {
                    printf("  %d %d %d: %.0f..%.0f x %.0f..%.0f\n", i, n, j, box.x0, box.x1, box.y0, box.y1);
                    fail("box_draw: a match's scores off the picture");
                }
                if (j & 4 && !(j & 1) && n <= 2 && box.x0 < s.phone_x1) fail("box_draw: scores over the phone");
                if (!(j & 1) && box.x1 > w - 165 * u && box.y1 > h - 34 * u) fail("box_draw: scores over the speed band");
                s.show_mission = 1;
                BUF(HK_TALK_VERTS);
                hk_draw_scores(&b, &s, w, h);
                box = box_of(&b);
                if (!(j & 1) && box.y1 > h - 80 * u) fail("box_draw: scores over the mission's line");
            }
        for (k = 1; k < HK_ASKS; k++) {
            float yes = 0;
            for (j = 0; j < 2; j++) {
                memset(&s, 0, sizeof s);
                s.ask = k; s.ask_pick = j;
                BUF(HK_TALK_VERTS);
                hk_draw_box(&b, &s, w, h, &asked, &said);
                box = box_of(&b);
                if (!asked || said || b.dropped) fail("box_draw: a question not drawn, or not told of");
                if (box.x0 < 0 || box.y0 < 0 || box.x1 > w || box.y1 > h) fail("box_draw: a question off the picture");
                if (b.n > worst) worst = b.n;
                if (j && yes == (float)b.n) fail("box_draw: both answers look the same");
                yes = (float)b.n;
                if (k >= HK_ASK_AGAIN_GARAGE && box.y0 < h * 0.55f) fail("box_draw: Retry over the word the mission ended on");
            }
        }
        for (k = 1; k < HK_MSGS; k++)
            for (j = 0; j < 5; j++) {
                memset(&s, 0, sizeof s);
                s.msg = k; s.msg_port = j; s.msg_button = j & 1;
                strcpy(s.press, "SPACE");
                BUF(HK_TALK_VERTS);
                hk_draw_box(&b, &s, w, h, &asked, &said);
                box = box_of(&b);
                if (asked || !said || b.dropped) fail("box_draw: a message not drawn, or not told of");
                if (b.n > worst) worst = b.n;
                if (box.x0 < 0 || box.y0 < 0 || box.x1 > w || box.y1 > h) fail("box_draw: a message off the picture");
            }
    }
    /* one that isn't whole isn't told of, so the game's own comes back */
    memset(&s, 0, sizeof s);
    s.ask = HK_ASK_READY; s.msg = HK_MSG_SAVING;
    BUF(900); hk_draw_box(&b, &s, 854, 480, &asked, &said);
    if (asked || said) fail("box_draw: told of a box cut short");
    s.ask = HK_ASKS; s.msg = HK_MSGS;
    BUF(HK_TALK_VERTS); hk_draw_box(&b, &s, 854, 480, &asked, &said);
    if (asked || said || b.n) fail("box_draw: something for a number that is none");
    s.ask = s.msg = 0;
    BUF(HK_TALK_VERTS); hk_draw_box(&b, &s, 854, 480, &asked, &said);
    if (asked || said || b.n) fail("box_draw: something for nothing");
    /* there from its first frame, and moving: a question is never away */
    memset(&an, 0, sizeof an);
    hk_deck_step(&an, &s, 1.0f / 60);
    for (i = 0; i < 90; i++) {
        s.ask = HK_ASK_RETRY; s.ask_pick = i / 20 & 1;
        hk_deck_step(&an, &s, 1.0f / 60);
        s.anim = &an;
        BUF(HK_TALK_VERTS); hk_draw_box(&b, &s, 854, 480, &asked, &said);
        box = box_of(&b);
        if (!asked || box.x1 - box.x0 < 60 || box.amax < 250) fail("box_draw: a question that isn't there to see");
    }
    /* scores come up, a count kicks, and they go with their last numbers */
    memset(&an, 0, sizeof an);
    memset(&s, 0, sizeof s);
    hk_deck_step(&an, &s, 1.0f / 60);
    for (i = 0; i < 120; i++) {
        s.scores.n = i < 60 ? 2 : 0;
        for (k = 0; k < 2; k++) s.scores.side[k].count = i < 60 ? i / 30 : 0;
        hk_deck_step(&an, &s, 1.0f / 60);
        if (i == 30 && an.count_age[0] != 0) fail("box_draw: no kick for a count");
        if (i == 65 && (an.scores.n != 2 || an.scores.side[0].count != 1 || !(an.scores_up > 0))) fail("box_draw: scores gone at once");
    }
    if (an.scores_up > 0) fail("box_draw: scores that stay");
    printf("box_draw: scores, questions and messages fit every picture, %d verts at most\n", worst);
}

/* Now Loading and the pause page: whole in their buffer and on the picture,
 * the rows clear of the map, whatever the names, the line and the marks. */
static void page_draw(void)
{
    static const float size[][2] = { { 854, 480 }, { 640, 480 }, { 1024, 480 }, { 1120, 480 }, { 1920, 1080 }, { 1280, 720 } };
    static const char *const line[] = { "", "GO!", "TEST: SPRAY THREE WALLS BY THE GATE!",
        "FIND THE FIRST BY THE BUS STATION, THEN FOLLOW HIM OVER THE ROOFTOPS TO THE OLD TERMINAL AND DOWN INTO THE SEWER BEFORE THE POLICE GET THERE AND SHUT THE GATE, AND COME BACK TO THE GARAGE WITH EVERYONE YOU MET ON THE WAY IN ONE PIECE, IF YOU CAN, TONIGHT, OK?" };
    HkPause p;
    HkRect at, was = { 0, 0, 0, 0 };
    HkBuf b = { 0 };
    Box box;
    int i, j, k, worst = 0;
    if (HK_PAUSE_SKATER != (int)PAUSE_SKATER || HK_PAUSE_SAVE != (int)PAUSE_SAVE || HK_PAUSE_NOTEBOOK != (int)PAUSE_NOTEBOOK
        || HK_PAUSE_BACK != (int)PAUSE_BACK || HK_PAUSE_AGAIN != (int)PAUSE_AGAIN || HK_PAUSE_KINDS != (int)PAUSE_KINDS
        || HK_PAUSE_ROWS != PAUSE_SHOWN) fail("page_draw: the kit and the port number the rows apart");
    if (HK_BOOK_LINES != BOOK_LINES || HK_BOOK_TEXT != BOOK_TEXT || HK_RACK_SLOTS != SKATER_SLOTS || HK_BRIEF_WAY != BRIEF_WAY_MAX || HK_BRIEF_MARKS != BRIEF_THING_MAX || HK_BRIEF_KINDS != MISSION_KINDS
        || HK_GARAGE_PAGES != (int)GARAGE_PAGES || HK_GARAGE_SETTINGS != (int)GARAGE_SETTINGS || HK_GARAGE_SONGS != (int)GARAGE_SONGS || HK_GARAGE_STAGES != (int)GARAGE_STAGES
        || HK_GARAGE_LINES != GARAGE_LIST_MAX || HK_GARAGE_TEXT != GARAGE_TEXT || HK_GARAGE_BEST != BEST_ROWS) fail("page_draw: the kit and the port size them apart");
    for (i = 0; i < 6; i++) {
        const float w = size[i][0], h = size[i][1], u = h / 480;
        for (j = 0; j < 400; j++) {
            BUF(HK_PAGE_VERTS);
            hk_draw_loading(&b, j / 60.0f, w, h);
            box = box_of(&b);
            if (b.dropped || b.n < 600) fail("page_draw: the loading page not whole");
            if (box.x0 < -0.5f || box.y0 < -0.5f || box.x1 > w + 0.5f || box.y1 > h + 0.5f) fail("page_draw: the loading page off the picture");
            if (box.x0 > 0 || box.y0 > 0 || box.x1 < w || box.y1 < h) fail("page_draw: the loading page doesn't cover it");
        }
        for (j = 0; j < 64; j++) {
            const int mission = j & 1;
            memset(&p, 0, sizeof p);
            p.n = pause_rows(mission, p.row);
            p.pick = (j >> 1) % p.n;
            for (k = 0; k < p.n; k++) p.on[k] = (unsigned char)!(j & 8 && k < 2);
            snprintf(p.line, sizeof p.line, "%s", line[j >> 4]);
            snprintf(p.area, sizeof p.area, "%s", j & 8 ? "ROKKAKU EXPO STADIUM, THE LONG WAY RND" : "CANAL YARD");
            p.age = j & 4 ? 0 : 5; p.pick_age = j & 8 ? 0.05f : 5;
            p.city = j >> 1 & 1; p.both = j >> 2 & 1; p.turns = !p.city; p.counts = !mission && !p.city;
            BUF(HK_PAGE_VERTS);
            hk_draw_pause(&b, &p, w, h, &at);
            if (b.dropped) fail("page_draw: the pause page not whole");
            if (b.n > worst) worst = b.n;
            box = box_of(&b);
            if ((box.x0 > 0 || box.y0 > 0 || box.x1 < w || box.y1 < h)) fail("page_draw: the pause page doesn't cover it");
            if (p.age > 1 && (box.x0 < -0.5f || box.y0 < -0.5f || box.x1 > w + 0.5f || box.y1 > h + 0.5f)) {
                printf("  %d %d: %.0f..%.0f x %.0f..%.0f\n", i, j, box.x0, box.x1, box.y0, box.y1);
                fail("page_draw: the pause page off the picture");
            }
            if (at.x0 < 300 * u || at.x1 > w || at.y0 < 47 * u - 0.1f || at.y1 > h - 90 * u) fail("page_draw: the map's place");
            /* where the port puts the game's map is the middle of it, and it fits */
            if (fabsf((at.x0 + at.x1) / 2 - w / 2 - PAUSE_MAP_X * u) > 0.6f * u || fabsf((at.y0 + at.y1) / 2 - PAUSE_MAP_Y * u) > 0.6f * u
                || fabsf(w / u - (at.x1 - at.x0) / u - PAUSE_MAP_SIDES) > 0.6f || fabsf((at.y1 - at.y0) / u - PAUSE_MAP_HIGH) > 0.6f)
                fail("page_draw: the port puts the map somewhere else");
            {   /* nothing over it but the name's tape and the line's, at its edges, nor over the counts */
                const float side = w / u / 2 - 320, off = side > 0 ? (floorf(side / 40.23f + 0.5f) * 40.23f - side) * u : 0;
                const HkRect in[2] = { { at.x0 + 2 * u, at.y0 + 13 * u, at.x1 - 2 * u, at.y1 - 2 * u }, { 48 * u - off, 346 * u, 204 * u - off, 396 * u } };
                int q;
                for (q = 0; q < (p.counts ? 2 : 1); q++) for (k = 0; k + 2 < b.n; k += 3) {
                    const HkVert *t = b.v + k;
                    const float x0 = fminf(t[0].x, fminf(t[1].x, t[2].x)), x1 = fmaxf(t[0].x, fmaxf(t[1].x, t[2].x));
                    const float y0 = fminf(t[0].y, fminf(t[1].y, t[2].y)), y1 = fmaxf(t[0].y, fmaxf(t[1].y, t[2].y));
                    if (x0 < in[q].x1 && x1 > in[q].x0 && y0 < in[q].y1 && y1 > in[q].y0) { printf("  %d %d %d: %.0f..%.0f x %.0f..%.0f\n", i, j, q, x0 / u, x1 / u, y0 / u, y1 / u); fail("page_draw: something over the game's own"); }
                }
            }
            if (j && memcmp(&at, &was, sizeof at)) fail("page_draw: the map moves about");
            was = at;
            if (p.age > 1) {                    /* the rows and the plate keep off each other, and the line off both */
                float rows = 0, low = 0;
                HkBuf bare = { 0 };
                HkPause none = p;
                static HkVert less[HK_PAGE_VERTS];
                none.n = 0; none.line[0] = 0;
                bare.v = less; bare.n = 0; bare.cap = HK_PAGE_VERTS; bare.dropped = 0;
                hk_draw_pause(&bare, &none, w, h, &at);
                for (k = 0; k < bare.n && !memcmp(&less[k], &b.v[k], sizeof less[k]); k++) {}   /* past the wall and the title */
                for (; k < b.n; k++) {
                    if (b.v[k].x < at.x0 - 13.5f * u && b.v[k].y < at.y1 && b.v[k].y > 105 * u && b.v[k].x > rows) rows = b.v[k].x;
                    if (b.v[k].x < at.x0 - 40 * u && b.v[k].y > low && !p.line[0] && !(p.counts && b.v[k].y > 334 * u)) low = b.v[k].y;
                }
                if (low > (p.counts ? 326 : 380) * u) fail("page_draw: the rows down in the line's place");
            }
        }
        for (j = 0; j < 96; j++) {              /* the notebook: any lines, any of them done, as they come and after */
            HkBook k1;
            memset(&k1, 0, sizeof k1);
            k1.n = j % 7;
            for (k = 0; k < k1.n; k++) { snprintf(k1.text[k], sizeof k1.text[k], "%s", j & 1 ? "AS LONG AS THE GAME'S LONGEST, OVER > UNDER > ON" : "JUMP 10 TIMES"); k1.done[k] = (j * 5 >> k) & 1; }
            snprintf(k1.area, sizeof k1.area, "%s", j & 2 ? "SKY DINOSAURIAN SQUARE" : "GARAGE");
            k1.age = j & 4 ? 9 : (j % 32) / 60.0f;
            BUF(HK_PAGE_VERTS);
            hk_draw_book(&b, &k1, w, h);
            if (b.dropped) fail("page_draw: the notebook not whole");
            if (b.n > worst) worst = b.n;
            box = box_of(&b);
            if (box.x0 < -0.5f || box.y0 < -0.5f || box.x1 > w + 0.5f || box.y1 > h + 0.5f) {
                printf("  %d %d: %.0f..%.0f x %.0f..%.0f\n", i, j, box.x0, box.x1, box.y0, box.y1);
                fail("page_draw: the notebook off the picture");
            }
        }
        for (j = 0; j < 96; j++) {              /* the skaters: any of them met, on any slot */
            HkRack k2;
            HkRect in;
            memset(&k2, 0, sizeof k2);
            for (k = 0; k < HK_RACK_SLOTS; k++) { k2.on[k] = (unsigned char)(k == j % 24 ? 1 + (j & 1) : k % 5 % 3); k2.name[k] = j & 4 ? "LOVE SHOCKERS" : "GUM"; }
            k2.pick = j % 24; k2.face = j >> 3 & 1; k2.clock = (float)j; k2.pick_age = j & 2 ? 9 : 0.02f * (j % 9);
            BUF(HK_PAGE_VERTS);
            hk_draw_skaters(&b, &k2, w, h, &in);
            if (b.dropped) fail("page_draw: the rack not whole");
            if (b.n > worst) worst = b.n;
            box = box_of(&b);
            if (box.x0 < -0.5f || box.y0 < -0.5f || box.x1 > w + 0.5f || box.y1 > h + 0.5f) fail("page_draw: the rack off the picture");
            if (in.x0 < w * 0.5f || in.x1 > w - 34 * u || in.x1 - in.x0 < 50 * u || fabsf((in.x1 - in.x0) - (in.y1 - in.y0)) > 0.5f) fail("page_draw: the skater's picture misplaced");
            BUF(HK_PAGE_VERTS);
            hk_draw_skater_name(&b, &k2, w, h);
            box = box_of(&b);
            if (b.n > worst) worst = b.n;
            if (!b.n || b.dropped || box.x1 > w || box.y1 > h || box.y0 < in.y1) {
                printf("  %d %d: %.0f..%.0f x %.0f..%.0f\n", i, j, box.x0, box.x1, box.y0, box.y1);
                fail("page_draw: the skater's name off the picture, or over theirs");
            }
        }
        for (j = 0; j < 13 * 5; j++) {         /* a briefing: every kind, any line, as it comes, with a full map and none */
            HkBrief k3;
            HkRect at;
            int n1;
            memset(&k3, 0, sizeof k3);
            hk_test_brief(&k3, 0);
            k3.kind = j % 13; k3.press = j >> 1 & 1;
            if (j & 4) snprintf(k3.line, sizeof k3.line, "%s", "SPRAY EVERY WALL THAT THE OTHERS HAVE TAKEN BEFORE THEY GET TO YOURS, KEEP OUT OF THE WAY OF THE POLICE, AND THEN BE THE FIRST OF ALL FOUR TO THE GATE!");
            if (!(j & 15)) k3.line[0] = 0;
            if (j & 2) snprintf(k3.key, sizeof k3.key, "%s", "L STICK UP");
            snprintf(k3.area, sizeof k3.area, "%s", j & 8 ? "SKYSCRAPER DISTRICT & PHARAOH PARK" : "GARAGE");
            k3.age = j & 1 ? 9 : (j % 32) / 60.0f; k3.map_age = j % 5 ? k3.age * 1.3f : -1; k3.clock = (float)j;
            k3.ways = j % 7 ? HK_BRIEF_WAY : j % 3;
            for (k = 0; k < k3.ways; k++) { k3.way[k].x = 0.5f + 0.48f * cosf(k * 0.29f); k3.way[k].y = 0.5f + 0.47f * sinf(k * (j & 1 ? 0.29f : 0.6f)); }
            k3.marks = j % 3 ? HK_BRIEF_MARKS : 0;
            for (k = 0; k < k3.marks; k++) { k3.mark[k] = (unsigned char)((k * 5 + j) % HK_MARKS); k3.at[k].x = 0.05f + 0.9f * (k % 8) / 7; k3.at[k].y = 0.08f + 0.84f * (k / 8) / 7; }
            k3.names = HK_BRIEF_NAMES;
            for (k = 0; k < k3.names; k++) { snprintf(k3.name[k], sizeof k3.name[k], "%s", "REGULATORY DISTRICT"); k3.name_at[k].x = -0.03f + 1.06f * (k % 4) / 3; k3.name_at[k].y = 0.1f + 0.2f * (k / 4); }
            BUF(HK_PAGE_VERTS);
            hk_draw_brief(&b, w, h, &at);
            box = box_of(&b);
            if (b.dropped || box.x0 > 0 || box.y0 > 0 || box.x1 < w || box.y1 < h) fail("page_draw: the briefing's wall doesn't cover it");
            if (at.x0 < 0 || at.y0 < 60 * u || at.x1 > w || at.y1 > h - 80 * u || fabsf((at.x1 - at.x0) * 360 - (at.y1 - at.y0) * 800) > 800) fail("page_draw: the briefing's map misplaced");
            BUF(HK_PAGE_VERTS);
            n1 = hk_draw_brief_course(&b, &k3, w, h, &at);
            if (!!n1 != (k3.map_age >= 0) || b.dropped) fail("page_draw: the course not whole, or there before its map");
            if (b.n > worst) worst = b.n;
            box = box_of(&b);
            if (n1 && (box.x0 < -0.5f || box.y0 < -0.5f || box.x1 > w + 0.5f || box.y1 > h + 0.5f)) {
                printf("  %d %d: %.0f..%.0f x %.0f..%.0f\n", i, j, box.x0, box.x1, box.y0, box.y1);
                fail("page_draw: the course off the picture");
            }
            BUF(HK_PAGE_VERTS);
            n1 = hk_draw_brief_words(&b, &k3, w, h);
            if (b.dropped || !n1) fail("page_draw: the briefing not whole");
            if (b.n > worst) worst = b.n;
            box = box_of(&b);
            if (k3.age > 1 && (box.x0 < -0.5f || box.y0 < -0.5f || box.x1 > w + 0.5f || box.y1 > h + 0.5f)) {
                printf("  %d %d: %.0f..%.0f x %.0f..%.0f\n", i, j, box.x0, box.x1, box.y0, box.y1);
                fail("page_draw: the briefing off the picture");
            }
        }
        for (j = 0; j < HK_GARAGE_PAGES * 14; j++) {        /* the Garage: every page, any length of list, on any of it, with long words */
            HkGarage k4;
            const int pg = j % HK_GARAGE_PAGES, v = j / HK_GARAGE_PAGES;
            hk_test_garage(&k4, pg, 0);
            if (v & 1 && pg >= HK_GARAGE_LESSONS) k4.at[0] = pg == HK_GARAGE_SONGS ? 30 : pg == HK_GARAGE_RUNS ? 4 : 13;
            if (v & 1 && pg != HK_GARAGE_SETTINGS) for (k = 0; k < k4.at[0]; k++) { snprintf(k4.text[k], sizeof k4.text[k], "%s", "ALL AS LONG AS THE LONGEST SONG (THE SUPER MIX)"); k4.on[k] = (unsigned char)(k % 3 != 0); k4.done[k] = 1; }
            if (v & 2) { snprintf(k4.line, sizeof k4.line, "%s", "SOMEONE WITH A LONG NAME REMIXED BY SOMEONE ELSE WITH ONE TOO"); snprintf(k4.more, sizeof k4.more, "%s", k4.text[0]); }
            for (k = 0; v & 2 && k < HK_GARAGE_BEST; k++) snprintf(k4.best[k], sizeof k4.best[k], "%s", k == 3 ? "" : "LOVE SHOCKERS|9999999|ENGINE ROOM");
            k4.at[1] = v * 5 % k4.at[0]; k4.at[2] = pg == HK_GARAGE_SONGS ? k4.at[0] - 1 : -1; k4.at[3] = v & 1;
            k4.vol[0] = (float)v / 13; k4.vol[1] = 1 - k4.vol[0];
            k4.age = v & 4 ? 9 : (float)v / 60; k4.pick_age = v & 8 ? 9 : (float)v / 60; k4.clock = (float)j;
            BUF(HK_PAGE_VERTS);
            hk_draw_garage(&b, &k4, w, h);
            if (b.dropped) { printf("  %d %d: %d and %d\n", i, j, b.n, b.dropped); fail("page_draw: the Garage not whole"); }
            if (b.n > worst) worst = b.n;
            box = box_of(&b);
            if (box.x0 > 0 || box.y0 > 0 || box.x1 < w || box.y1 < h) fail("page_draw: the Garage doesn't cover it");
            if (k4.age > 1 && (box.x0 < -0.5f || box.y0 < -0.5f || box.x1 > w + 0.5f || box.y1 > h + 0.5f)) fail("page_draw: the Garage's tape off the picture");
            BUF(HK_PAGE_VERTS);
            hk_draw_garage_list(&b, &k4, w, h);
            if (b.dropped || b.n < 300) { printf("  %d %d: %d and %d\n", i, j, b.n, b.dropped); fail("page_draw: the Garage's list not whole"); }
            if (b.n > worst) worst = b.n;
            box = box_of(&b);
            if (k4.age > 1 && pg != HK_GARAGE_SETTINGS && box.x1 > w - 40 * u - (pg == HK_GARAGE_STAGES ? fminf(396 * u, w * 0.50f) : fminf(356 * u, w * 0.42f)) - 6 * u) printf("  %d %d page %d: list to %.0f of %.0f\n", i, j, pg, box.x1, w), fail("page_draw: the Garage's list over what is beside it");
            if (k4.age > 1 && (box.x0 < -0.5f || box.y0 < -0.5f || box.x1 > w + 0.5f || box.y1 > h + 0.5f)) {
                printf("  %d %d: %.0f..%.0f x %.0f..%.0f\n", i, j, box.x0, box.x1, box.y0, box.y1);
                fail("page_draw: the Garage off the picture");
            }
        }
    }
    printf("page_draw: the loading, pause, notebook, skater, briefing and Garage pages fit every picture, %d verts at most\n", worst);
}

static void pickup_draw(void)
{
    HkState s;
    HkBuf b = { 0 };
    HkDeckAnim an;
    Box tape, tags;
    int p, i;
    memset(&s, 0, sizeof s);
    s.group = ',';
    s.show_pickup = 1; s.pickup_fade = 1;
    for (p = 0; p < HK_PICKS; p++) {
        s.pickup = p;
        if (draw(&b, &s) < 60) fail("pickup_draw: a pickup with no picture");
    }
    s.pickup = HK_PICK_BOLT;
    draw(&b, &s);
    tape = box_of(&b);
    if (tape.x0 < 380 || tape.x1 > 470 || tape.y0 < 80 || tape.y1 > 125) fail("pickup_draw: not under the deck's left end");
    s.pickup_fade = 0.5f;
    draw(&b, &s);
    if (box_of(&b).amax > 140) fail("pickup_draw: does not fade with the slot");
    s.pickup_fade = 1;
    for (i = 0; i < 3; i++) {
        HkState t = s;
        t.show_pickup = 0; t.show_tags = 1; t.tags_done = i == 1 ? 188 : 5; t.tags_total = i == 1 ? 199 : 16;
        t.tags_aside = i == 2 ? 60 : 0;
        draw(&b, &t);
        tags = box_of(&b);
        t.show_tags = 1; t.show_pickup = 1;
        { const int only = b.n; draw(&b, &t); b.v += only; b.n -= only; }
        tape = box_of(&b);
        if (tape.x1 > tags.x0) fail("pickup_draw: over the tags' plate");
    }
    memset(&an, 0, sizeof an);
    s.show_pickup = 0; hk_deck_step(&an, &s, 0.05f);
    s.show_pickup = 1; s.pickup_spin = 1; hk_deck_step(&an, &s, 0.05f);
    if (an.pickup_age < 1) fail("pickup_draw: kicked in the spin");
    s.pickup_spin = 0; hk_deck_step(&an, &s, 0.05f);
    if (an.pickup_age != 0) fail("pickup_draw: no kick as it lands");
    hk_deck_step(&an, &s, 0.05f);
    if (an.pickup_age <= 0) fail("pickup_draw: kicks for ever");
    /* the test views: nothing in any of them drops or runs away */
    for (p = 1; p <= HK_TESTS; p++) {
        memset(&an, 0, sizeof an);
        for (i = 0; i < 60 * 45; i++) {
            memset(&s, 0, sizeof s);
            s.group = ',';
            s.show_health = s.show_cans = s.show_speed = 1; s.health = 1; s.cans = s.cans_cap = 30;
            hk_test_state(&s, p, i / 60.0f);
            hk_deck_step(&an, &s, 1.0f / 60);
            s.anim = &an;
            if (i % 7 == 0) { HkFace f; talk_only(&b, &s, 854, 480, &f); draw(&b, &s); if (b.dropped) fail("pickup_draw: a test view drops pieces"); }
        }
    }
    printf("pickup_draw: %d pickups on tape, clear of the tags\n", HK_PICKS);
}

/* What speech needs is there: each of these has strokes of its own. */
static void letters(void)
{
    static const char need[] = "#>x!?&\"+;%'().,:/-0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    HkBuf b = { s_verts, 0, HK_MAX_VERTS, 0 };
    const char *p;
    for (p = need; *p; p++) {
        const char one[2] = { *p, 0 };
        b.n = 0;
        label(&b, one, 0, 0, 10, C_INK);
        if (!b.n) { fprintf(stderr, "no '%c'\n", *p); fail("letters: one is missing"); }
    }
    b.n = 0;
    label(&b, " ", 0, 0, 10, C_INK);
    if (b.n) fail("letters: a space drew something");
    printf("letters: %d there\n", (int)sizeof need - 1);
}

/* The banner's band across the middle of the frame (the corner strip lives at
 * the bottom, so the band is the banner's alone): how many vertices sit
 * in it, their mean x, their top alpha, and the band's own box. */
static int band_verts(const HkBuf *b, float *cx, unsigned *amax, Box *bb)
{
    int i, n = 0;
    float sx = 0;
    *amax = 0;
    *bb = (Box){ 1e9f, 1e9f, -1e9f, -1e9f, 0 };
    for (i = 0; i < b->n; i++) {
        const HkVert *v = &b->v[i];
        if (v->y < 190.0f || v->y > 320.0f) continue;
        n++;
        sx += v->x;
        if ((v->col >> 24) > *amax) *amax = v->col >> 24;
        if (v->x < bb->x0) bb->x0 = v->x;
        if (v->y < bb->y0) bb->y0 = v->y;
        if (v->x > bb->x1) bb->x1 = v->x;
        if (v->y > bb->y1) bb->y1 = v->y;
    }
    *cx = n ? sx / n : 0;
    return n;
}

static void banner_draw(void)
{
    HkState s;
    HkBuf b = { 0 };
    HkDeckAnim an;
    Box mid, settled;
    float cx;
    unsigned amax;
    int corner, i;
    banner_state(&s, "TAG ALL FIVE WALLS BY THE CANAL!");
    /* the corner strip alone: the banner long gone under the same line */
    memset(&an, 0, sizeof an);
    hk_deck_step(&an, &s, 1.0f / 60);
    for (i = 0; i < 80; i++) hk_deck_step(&an, &s, 0.1f);
    s.anim = &an;
    corner = draw(&b, &s);
    if (!corner) fail("banner_draw: the corner strip drew nothing");
    if (b.dropped) fail("banner_draw: vertices dropped");
    if (band_verts(&b, &cx, &amax, &mid)) fail("banner_draw: a banner after its time");
    /* no anim, no banner */
    s.anim = NULL;
    draw(&b, &s);
    if (band_verts(&b, &cx, &amax, &mid)) fail("banner_draw: a banner with no anim");
    /* mid-slap: the band fills, swung taller than it settles */
    memset(&an, 0, sizeof an);
    hk_deck_step(&an, &s, 1.0f / 60);            /* prime */
    hk_deck_step(&an, &s, 1.0f / 60);            /* the slap starts */
    hk_deck_step(&an, &s, 0.06f);
    hk_deck_step(&an, &s, 0.06f);                /* age 0.12: still travelling, still tilted */
    s.anim = &an;
    if (draw(&b, &s) <= corner) fail("banner_draw: nothing extra mid-slap");
    if (!band_verts(&b, &cx, &amax, &mid)) fail("banner_draw: an empty band mid-slap");
    /* settled in the hold: centred across the frame, at full alpha */
    for (i = 0; i < 12; i++) hk_deck_step(&an, &s, 0.1f);
    draw(&b, &s);
    if (!band_verts(&b, &cx, &amax, &settled)) fail("banner_draw: an empty band in the hold");
    if (fabsf((settled.x0 + settled.x1) / 2 - 320.0f) > 6.0f) fail("banner_draw: not centred across");
    if (amax != 255) fail("banner_draw: not at full alpha in the hold");
    if ((settled.y0 + settled.y1) / 2 < 245.0f || (settled.y0 + settled.y1) / 2 > 275.0f)
        fail("banner_draw: not settled around the middle, a touch below centre");
    if (!(mid.y1 - mid.y0 > settled.y1 - settled.y0 + 4.0f))
        fail("banner_draw: the slap is no taller than the settle");
    /* the mission ends: the banner leaves faded, then nothing is drawn */
    banner_state(&s, NULL);
    s.anim = &an;
    hk_deck_step(&an, &s, 0.1f);                 /* the exit starts */
    hk_deck_step(&an, &s, 0.2f);                 /* and is under way */
    draw(&b, &s);
    if (!band_verts(&b, &cx, &amax, &mid)) fail("banner_draw: the exit drew nothing");
    if (amax >= 255) fail("banner_draw: the exit did not fade");
    for (i = 0; i < 10; i++) hk_deck_step(&an, &s, 0.1f);
    if (draw(&b, &s)) fail("banner_draw: something left after the exit");
    /* a line too long for one row still draws, on two, nothing dropped */
    banner_state(&s, "GO BACK TO THE GARAGE AND TALK TO THE PROFESSOR THEN MEET EVERYONE BACK AT THE CANAL YARD BEFORE THE SUN GOES DOWN ON THE DISTRICT TODAY");
    memset(&an, 0, sizeof an);
    hk_deck_step(&an, &s, 1.0f / 60);
    hk_deck_step(&an, &s, 1.0f / 60);
    for (i = 0; i < 10; i++) hk_deck_step(&an, &s, 0.1f);
    s.anim = &an;
    if (!draw(&b, &s)) fail("banner_draw: a long line drew nothing");
    if (b.dropped) fail("banner_draw: a long line dropped vertices");
    if (!band_verts(&b, &cx, &amax, &mid)) fail("banner_draw: a long line has no banner");
    /* the fullest deck there is, with the banner on top: nothing drops
     * (the banner gives its room back; the strip still shows the line) */
    banner_state(&s, "FIND COMBO BY THE BUS STATION, THEN FOLLOW HIM OVER THE ROOFTOPS TO THE OLD TERMINAL AND DOWN INTO THE SEWER BEFORE THE POLICE GET THERE AND SHUT THE GATE");
    s.show_health = s.show_cans = s.show_speed = s.show_score = s.show_combo = 1;
    s.show_tricks = s.show_name = s.show_tags = s.show_soul = s.show_area = 1;
    s.boosting = 1; s.speed = s.health = 1; s.cans = s.cans_cap = 30;
    s.score = 123456789; s.combo_base = s.combo_accum = 9999999; s.combo_mult = 99; s.combo_fade = 1;
    s.tricks = 999; s.name_fade = s.name_slide = 1; s.tags_done = 38; s.tags_total = 40; s.soul_no = 99;
    s.deck_fx = HK_FX_RAMP | HK_FX_HOTTIP | HK_FX_STREAKS | HK_FX_GLOW;
    snprintf(s.area, sizeof s.area, "ROKKAKU EXPO STADIUM");
    snprintf(s.name, sizeof s.name, "BACKSIDE ROYALE GRIND TRICK X");
    memset(&an, 0, sizeof an);
    hk_deck_step(&an, &s, 1.0f / 60);
    hk_deck_step(&an, &s, 1.0f / 60);
    s.anim = &an;
    if (!draw(&b, &s)) fail("banner_draw: the full deck drew nothing");
    if (b.dropped) fail("banner_draw: the full deck dropped pieces");
    printf("banner_draw: slap, hold, exit and the long line hold\n");
}

/* The game's own mission banner (the text box draw, 0xF8130) stands down
 * in Deck only while the box is provably showing the objective the
 * mission reader published: the typed-so-far text, cleaned of the text
 * box's codes the way the reader cleans the runner's string, is the
 * start of that line. Every other shape calls the game's draw through.
 * The catch itself (the guest reads, the freshness of the reader's
 * line, the skip's stack work) is not in this harness; what is proven
 * here is the decision the catch makes from what it read. */
static void banner_skip(void)
{
    const char *goal = "TAG ALL FIVE WALLS BY THE CANAL!";
    const uint32_t banner = HUD_BANNER_STYLE, talk = 0x00010000u;
    /* the match: typed so far, the whole line, and a line with codes in it */
    if (!hud_banner_is_objective(goal, "TAG ALL")) fail("banner_skip: a typed start is not the objective");
    if (!hud_banner_is_objective(goal, goal)) fail("banner_skip: the whole line is not the objective");
    if (!hud_banner_is_objective("GO TO THE CANAL", "GO TO $x120THE CANAL"))
        fail("banner_skip: a position code broke the match");
    if (!hud_banner_is_objective("GO TO THE CANAL", "$nGO TO"))
        fail("banner_skip: a newline code broke the match");
    if (!hud_banner_is_objective("PAY 5 CANS", "PAY $c3" "5 CANS"))
        fail("banner_skip: a colour code broke the match");
    /* no match: a different line, a line that only shares a start's
     * letters by chance, nothing typed yet, no goal, a bad byte */
    if (hud_banner_is_objective(goal, "TAG ALL SIX WALLS")) fail("banner_skip: a different line matched");
    if (hud_banner_is_objective("TAKE THE ROOF", "TAG")) fail("banner_skip: a near start matched");
    if (hud_banner_is_objective(goal, "")) fail("banner_skip: nothing typed matched");
    if (hud_banner_is_objective("", "TAG")) fail("banner_skip: no goal matched");
    if (hud_banner_is_objective(goal, "TAG \x82")) fail("banner_skip: a non-ASCII byte matched");
    /* the decision: every term needed, any one missing calls through */
    if (!hud_banner_skip(1, banner, 2, 1)) fail("banner_skip: Deck, banner, typing, the objective: not stood down");
    if (!hud_banner_skip(1, banner, 7, 1)) fail("banner_skip: the last drawing state not stood down");
    if (!hud_banner_skip(1, banner | talk, 4, 1)) fail("banner_skip: other style bits cost the stand-down");
    if (hud_banner_skip(0, banner, 4, 1)) fail("banner_skip: Classic stood the game's banner down");
    if (hud_banner_skip(1, talk, 4, 1)) fail("banner_skip: a talk box stood down");
    if (hud_banner_skip(1, banner, 1, 1)) fail("banner_skip: a state the draw skips itself stood down");
    if (hud_banner_skip(1, banner, 8, 1)) fail("banner_skip: a finished box stood down");
    if (hud_banner_skip(1, banner, 4, 0)) fail("banner_skip: an unproven line stood down");
    printf("banner_skip: the game's own banner stands down in Deck, on the objective's line only\n");
}
/* Split screen's cassette: everything a side can have at once, at its widest,
 * stays in that side; the cassette keeps to the line between the players, off
 * the screen's edges and out of the middle with two; and nothing is dropped. */
static void split_draw(void)
{
    static const int size[][2] = { { 1280, 720 }, { 1920, 1080 }, { 960, 720 }, { 640, 480 }, { 2340, 1080 }, { 720, 720 } };
    static HkVert v[HK_SPLIT_VERTS];
    int z, n, line, i, only, k, busiest = 0;
    for (z = 0; z < (int)(sizeof size / sizeof size[0]); z++)
        for (n = 2; n <= 4; n++)
            for (line = 0; line < 2; line++)
                for (only = -1; only < n; only++) {
                    const float w = (float)size[z][0], h = (float)size[z][1], u = h / 480;
                    HkBuf b = { v, 0, HK_SPLIT_VERTS, 0 };
                    HkSplit s;
                    memset(&s, 0, sizeof s);
                    s.n = n; s.line = line && only < 0; s.ball = line ? 0.5f : -1;
                    for (i = 0; i < n; i++) {
                        HkSplitSide *p = &s.side[i];
                        if (only >= 0 && only != i) continue;
                        p->boost = p->cans = p->score = 1; p->place = p->lap = line; p->item = only < 0;
                        snprintf(p->name, sizeof p->name, "%s", i & 1 ? "WWWWWWWWWWWWWWW" : "");
                        p->health = 1; p->health_trail = 1; p->can = 999; p->points = 88888888u;
                        p->pickup = HK_PICK_CANS; p->pickup_fade = 1; p->nth = 4 - i; p->lap_now = p->laps = 8;
                        s.kind[i] = i + 1; s.at[i] = (float)i / 3;
                    }
                    if (hk_draw_split(&b, &s, w, h) != b.n || !b.n || b.dropped) fail("split_draw: dropped or nothing drawn");
                    if (b.n > busiest) busiest = b.n;
                    for (k = 0; k < b.n; k++) {
                        const uint32_t c = v[k].col & 0xFFFFFFu;
                        const int ours = c == (C_WHITE & 0xFFFFFFu) || c == (C_DIM & 0xFFFFFFu);      /* the letters', and no tape's */
                        if (v[k].x < w / 2 - 190 * u || v[k].x > w / 2 + 190 * u || v[k].y < 0 || v[k].y > h) fail("split_draw: off its place");
                        if (n == 2 ? v[k].y < h - 125 * u : fabsf(v[k].y - h / 2) > 95 * u) fail("split_draw: too tall");
                        if (only < 0 || (c == (C_DIM & 0xFFFFFFu) && fabsf(v[k].x - w / 2) > 135 * u)) continue;  /* the plate's screws */
                        if (n == 4 && only != 3 && v[k].x > w / 2 && v[k].y > h / 2 && v[k].y < h / 2 + 34 * u) continue;     /* the fourth's own name, in white */
                        if (ours && !(n == 3 && only == 2) && (only & 1 ? v[k].x < w / 2 : v[k].x > w / 2)) fail("split_draw: a side's words in the other's");
                        if (ours && n > 2 && (only < 2 ? v[k].y > h / 2 : v[k].y < h / 2)) fail("split_draw: a row's words in the other's");
                    }
                }
    /* two stacked: along the line between them, each on their own side of it */
    for (z = 0; z < (int)(sizeof size / sizeof size[0]); z++)
        for (line = 0; line < 2; line++)
            for (only = -1; only < 2; only++) {
                const float w = (float)size[z][0], h = (float)size[z][1], u = w * 480 / h < 640 ? w / 640 : h / 480;
                HkBuf b = { v, 0, HK_SPLIT_VERTS, 0 };
                HkSplit s;
                memset(&s, 0, sizeof s);
                s.n = 2; s.stacked = 1; s.line = line && only < 0; s.ball = line ? 0.5f : -1;
                for (i = 0; i < 2; i++) {
                    HkSplitSide *p = &s.side[i];
                    if (only >= 0 && only != i) continue;
                    p->boost = p->cans = p->score = 1; p->place = p->lap = line; p->item = only < 0;
                    snprintf(p->name, sizeof p->name, "%s", i & 1 ? "WWWWWWWWWWWWWWW" : "");
                    p->health = 1; p->health_trail = 1; p->can = 999; p->points = 88888888u;
                    p->pickup = HK_PICK_CANS; p->pickup_fade = 1; p->nth = 4 - i; p->lap_now = p->laps = 8;
                    s.kind[i] = i + 1; s.at[i] = (float)i / 3;
                }
                if (hk_draw_split(&b, &s, w, h) != b.n || !b.n || b.dropped) fail("split_draw: stacked, dropped or nothing drawn");
                if (b.n > busiest) busiest = b.n;
                for (k = 0; k < b.n; k++) {
                    const uint32_t c = v[k].col & 0xFFFFFFu;
                    if (fabsf(v[k].x - w / 2) > 318 * u) fail("split_draw: stacked, off the picture");
                    if (fabsf(v[k].y - h / 2) > 56 * u) fail("split_draw: stacked, too tall");
                    if (only >= 0 && c == (C_WHITE & 0xFFFFFFu) && (only ? v[k].y < h / 2 : v[k].y > h / 2)) fail("split_draw: a strip's words in the other's");
                }
            }
    {
        HkBuf b = { v, 0, HK_SPLIT_VERTS, 0 };
        HkSplit s;
        memset(&s, 0, sizeof s);
        for (n = 0; n < 7; n++) { s.n = n; if (n < 2 || n > 4) { if (hk_draw_split(&b, &s, 1280, 720)) fail("split_draw: drew for no such number"); } }
    }
    printf("split_draw: two, three and four fit every picture, and two stacked, %d vertices at the most\n", busiest);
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
    else if (!strcmp(argv[1], "banner_rules")) banner_rules();
    else if (!strcmp(argv[1], "banner_draw")) banner_draw();
    else if (!strcmp(argv[1], "banner_talk")) banner_talk();
    else if (!strcmp(argv[1], "count_rules")) count_rules();
    else if (!strcmp(argv[1], "say_draw")) say_draw();
    else if (!strcmp(argv[1], "pickup_draw")) pickup_draw();
    else if (!strcmp(argv[1], "talk_draw")) talk_draw();
    else if (!strcmp(argv[1], "box_draw")) box_draw();
    else if (!strcmp(argv[1], "page_draw")) page_draw();
    else if (!strcmp(argv[1], "split_draw")) split_draw();
    else if (!strcmp(argv[1], "letters")) letters();
    else if (!strcmp(argv[1], "banner_skip")) banner_skip();
    else if (!strcmp(argv[1], "soul_live_read")) live_read_case();
    else if (!strcmp(argv[1], "soul_live_gone")) live_gone_case();
    else if (!strcmp(argv[1], "soul_live_state")) live_state_case();
    else if (!strcmp(argv[1], "soul_live_draw")) live_draw_case();
    else return 2;
    return 0;
}
