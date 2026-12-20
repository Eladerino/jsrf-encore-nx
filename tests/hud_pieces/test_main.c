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
 * soul_draw: GET No. N sits large in the middle of the frame, fades out
 * with soul_out and pops in from small when it first shows.
 * item_rules: the game's item slot is left to Deck only with no pickup
 * held or spinning in; a boost is ready by the item stat when it is known
 * (a pickup held is no boost), by ten cans when it is not.
 * item_draw: the deck's BOOST! and Remade's BOOST READY plate follow it.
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

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    if (!strcmp(argv[1], "soul_rules")) soul_rules();
    else if (!strcmp(argv[1], "soul_draw")) soul_draw();
    else if (!strcmp(argv[1], "item_rules")) item_rules();
    else if (!strcmp(argv[1], "item_draw")) item_draw();
    else return 2;
    return 0;
}
