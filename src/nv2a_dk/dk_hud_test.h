/* dk_hud_test.h -- pieces of the Deck HUD put up on demand, to look at one
 * without having to earn it: RECOMP_DK_HUD_TEST=<n> (a line in options.txt or
 * the environment), 0 or absent for none. Drawn over the game wherever the
 * Deck draws; nothing in the game is read or changed for them.
 *
 *  1 a race's countdown, over and over     5 the mission line typing in, with a
 *  2 the words at the end, one by one        talk box over the corner later
 *  3 the pickups: the spin, then each      6 a timed mission's timer
 *  4 GET No. N                             7 a race's place, lap and timer
 *  8 a call, typing, then waiting for a press, then a long one
 *  9 a character's speech bubble           10 notices, with a name and without
 * 11 a match's scores, two and four sides  12 the questions, and Retry
 * 13 the message box, saying each thing it can
 * 14 another count of things sprayed, and a score that stays up
 * 15 the loading screen                   16 the pause page (without its map)
 * 17 the notebook                         18 the skaters (without a picture)
 * 19 the pause page with the city, likewise   20 a mission's briefing, likewise
 * 21 the Garage's pages, one by one       22 split screen, with two, three and four
 *
 * Pure over HkState and a clock, for the mockup and the host tests. */
#ifndef DK_HUD_TEST_H
#define DK_HUD_TEST_H

#include "dk_hudkit.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define HK_TESTS 22

/* A box with words typing at 30 letters a second, the ones from mark to
 * mark_end coloured, and the button up a moment after the last. */
static inline void hk_test_talk(HkTalk *k, const char *words, float t, int mark, int mark_end)
{
    const int n = (int)strlen(words), at = (int)(t * 30);
    int i;
    memset(k, 0, sizeof *k);
    k->show = 1;
    snprintf(k->text, sizeof k->text, "%s", words);
    for (i = mark; i < mark_end && i < n; i++) k->marked[i] = 1;
    k->shown = at < n ? at : n;
    k->button = at > n + 15;
}

/* The full screens among them: 1 the loading screen, 2 the pause page, which
 * goes down its rows a second each, 3 the notebook, 4 the skaters, 5 a briefing, a kind of mission after another,
 * 6 the Garage, a page a second. */
static inline void hk_test_book(HkBook *k, float t)
{
    static const char *const line[HK_BOOK_LINES] = { "SPRAY EVERY TAG IN THE AREA", "TEN RAILS IN A ROW", "GATE > WALL > ROOF", "50 TRICKS",
        "100,000 POINTS", "RAIL #3, TOP TO BOTTOM, WITHOUT TOUCHING GROUND" };
    int i;
    memset(k, 0, sizeof *k);
    k->n = HK_BOOK_LINES;
    for (i = 0; i < k->n; i++) { snprintf(k->text[i], sizeof k->text[i], "%s", line[i]); k->done[i] = 0x16 >> i & 1; }
    snprintf(k->area, sizeof k->area, "%s", (int)t & 4 ? "OLD HARBOUR" : "CANAL YARD");
    k->age = fmodf(t, 4);
}
static inline void hk_test_rack(HkRack *k, float t)
{
    static const char *const name[HK_RACK_SLOTS] = { "NOVA", "PATCH", "REEL", "HI-FI", "STATIC", "CLICK", "LOOP", "MIXDOWN", "ECHO", "DUB",
        "", "SIDE EFFECT", "", "FLIP" };
    int i;
    memset(k, 0, sizeof *k);
    for (i = 0; i < HK_RACK_SLOTS; i++) { k->name[i] = name[i] ? name[i] : ""; k->on[i] = k->name[i][0] ? i == 1 ? 2 : 1 : 0; }
    k->pick = (int)t % 8;
    k->clock = t;
    k->pick_age = t - (float)(int)t;
}
static inline void hk_test_brief(HkBrief *k, float t)
{
    static const HkSpot corner[] = { { .30f, .80f }, { .06f, .62f }, { .20f, .34f }, { .42f, .24f }, { .62f, .34f }, { .90f, .20f }, { .94f, .56f }, { .72f, .66f }, { .70f, .90f } };
    int i, j;
    memset(k, 0, sizeof *k);
    k->kind = 3 + (int)(t / 4);
    k->press = 1;
    snprintf(k->line, sizeof k->line, "%s", "TEST: BE THE FIRST THROUGH THE LAST GATE. THREE RIVALS KNOW THE SHORT CUT!");
    snprintf(k->area, sizeof k->area, "%s", "CANAL YARD");
    for (i = 0; i < 8; i++)
        for (j = 0; j < 5 + (i == 7); j++) {
            k->way[k->ways].x = corner[i].x + (corner[i + 1].x - corner[i].x) * j / 5;
            k->way[k->ways++].y = corner[i].y + (corner[i + 1].y - corner[i].y) * j / 5;
        }
    k->mark[0] = HK_MARK_START; k->at[0] = corner[0];
    k->mark[1] = HK_MARK_ARROW; k->at[1] = corner[0];
    k->marks = 2;
    k->names = 1; snprintf(k->name[0], sizeof k->name[0], "%s", "OLD HARBOUR"); k->name_at[0].x = 0.97f; k->name_at[0].y = 0.86f;
    k->clock = t;
    k->age = k->map_age = fmodf(t, 4);
}
/* Split screen: two, three, four players, four in a race and two stacked, two
 * seconds each. */
static inline void hk_test_split(HkSplit *k, float t)
{
    static const char *const name[HK_SPLIT_SIDES] = { "NOVA", "HI-FI", "", "SIDE EFFECT" };
    const int at = (int)(t / 2) % 5;
    int i;
    memset(k, 0, sizeof *k);
    k->n = at == 3 ? 4 : at == 4 ? 2 : at + 2;
    k->stacked = at == 4;
    k->line = at == 3 || (k->n == 2 && fmodf(t, 2) > 1);
    k->ball = -1;
    for (i = 0; i < k->n; i++) {
        HkSplitSide *s = &k->side[i];
        s->boost = s->cans = 1;
        s->score = !k->line;
        s->place = s->lap = k->line;
        s->item = i == 1 || i == 2;
        s->pickup = i == 1 ? HK_PICK_BOLT : HK_PICK_BOMB2; s->pickup_fade = 1;
        snprintf(s->name, sizeof s->name, "%s", name[i]);
        s->health = 0.92f - 0.27f * i; s->health_trail = s->health + (i == 1 ? 0.12f : 0);
        s->can = 23 + 9 * i; s->points = 118520u - 9100u * (unsigned)i;
        s->nth = i + 1; s->lap_now = 2; s->laps = 3;
        k->kind[i] = i + 1; k->at[i] = 0.62f - 0.11f * i + 0.02f * fmodf(t, 2);
    }
}
static inline void hk_test_garage(HkGarage *g, int page, float t)
{
    static const char *const main_[] = { "SYSTEM", "SKATERS", "PRACTICE", "GRAFFITI", "MUSIC", "TEST RUN" }, *const sys[] = { "SAVE GAME", "SETTINGS" },
        *const set[] = { "RUMBLE", "MUSIC", "EFFECTS" }, *const learn[] = { "FIRST STEPS", "TURNING", "WALLS", "RAILS", "HALFPIPES", "LONG JUMPS", "SPRAYING", "ROOFTOPS", "COMBOS" },
        *const song[] = { "TEST: SIDE A", "NIGHT BUS", "RUST AND CHROME", "PAPER LANTERN (LONG WAY HOME MIX)", "STATIC BLOOM", "LOW TIDE", "NEON RAIN", "TWELVE STEPS", "OVERPASS", "LAST TRAIN" },
        *const run[] = { "SPRAY", "TRICKS", "RACE", "FLAGS" }, *const stage[] = { "CANAL YARD", "OLD HARBOUR", "SIXTH STREET", "THE LONG WAY ROUND THE STADIUM", "GLASS MARKET", "HILL TOWN" };
    static const struct { const char *const *t; int n; } list[HK_GARAGE_PAGES] = { { main_, 6 }, { sys, 2 }, { set, 3 }, { learn, 9 }, { song, 10 }, { run, 4 }, { stage, 6 } };
    static const char *const best[HK_GARAGE_BEST] = { "NOVA|01:12.40|GOLD", "STATIC|01:15.02|GOLD", "REEL|01:21.77|SILVER", "PATCH|01:30.00|BRONZE", "" };
    int i;
    memset(g, 0, sizeof *g);
    g->page = page;
    g->at[0] = list[page].n;
    g->at[1] = (int)(t * 2) % g->at[0];
    g->at[2] = page == HK_GARAGE_SONGS ? 1 : -1;
    g->at[3] = (int)t & 1;
    g->vol[0] = 0.72f; g->vol[1] = 0.5f;
    for (i = 0; i < g->at[0]; i++) {
        snprintf(g->text[i], sizeof g->text[i], "%s", list[page].t[i]);
        g->on[i] = page != HK_GARAGE_MAIN || i != 5;
        g->done[i] = page == HK_GARAGE_LESSONS && i < 3;
    }
    if (page == HK_GARAGE_MAIN) snprintf(g->line, sizeof g->line, "%s", "TEST: WHAT THIS ONE IS FOR.");
    if (page == HK_GARAGE_SYSTEM) snprintf(g->line, sizeof g->line, "%s", "TEST: KEEP YOUR GAME");
    if (page == HK_GARAGE_SONGS) { snprintf(g->line, sizeof g->line, "%s", "THE TEST BAND, REMIXED BY SOMEONE ELSE"); snprintf(g->more, sizeof g->more, "%s", song[1]); }
    if (page == HK_GARAGE_STAGES) { snprintf(g->line, sizeof g->line, "%s", "RACE"); for (i = 0; i < HK_GARAGE_BEST; i++) snprintf(g->best[i], sizeof g->best[i], "%s", best[i]); }
    g->clock = t;
    g->age = t;
    g->pick_age = t - (float)((int)(t * 2)) / 2;
}
static inline int hk_test_page(HkPause *p, int n, float t)
{
    static const HkSpot spot[6] = { { 0.30f, 0.30f }, { 0.62f, 0.24f }, { 0.74f, 0.52f }, { 0.40f, 0.66f }, { 0.24f, 0.52f }, { 0.58f, 0.78f } };
    int i;
    if (n != 16 && n != 19) return n == 15 ? 1 : n == 17 ? 3 : n == 18 ? 4 : n == 20 ? 5 : n == 21 ? 6 : 0;
    memset(p, 0, sizeof *p);
    p->city = n == 19; p->both = 1; p->souls_all = 41;
    p->n = HK_PAUSE_ROWS;
    p->pick = (int)t % HK_PAUSE_ROWS;
    for (i = 0; i < HK_PAUSE_ROWS; i++) { p->row[i] = (unsigned char)i; p->on[i] = i != HK_PAUSE_SKATER || t < 4; }
    snprintf(p->line, sizeof p->line, "%s", "TEST: SPRAY THREE WALLS BY THE GATE!");
    snprintf(p->area, sizeof p->area, "%s", "CANAL YARD");
    p->tags_done = 5; p->tags_total = 16;
    p->here = 1;
    p->you.x = 0.5f; p->you.y = 0.55f;
    p->face.x = sinf(0.4f); p->face.y = -cosf(0.4f);
    p->spots = 6;
    memcpy(p->spot, spot, sizeof spot);
    p->souls = 1; p->soul[0].x = 0.68f; p->soul[0].y = 0.60f;
    if (p->city) p->here = p->spots = p->souls = 0;
    p->names = 2;
    p->at[0].x = 0.16f; p->at[0].y = 0.14f; snprintf(p->name[0], sizeof p->name[0], "%s", "OLD HARBOUR");
    p->at[1].x = 0.95f; p->at[1].y = 0.70f; snprintf(p->name[1], sizeof p->name[1], "%s", "SIXTH STREET");
    p->seen[1] = 2;
    p->age = t;
    p->pick_age = t - (float)(int)t;
    return 2;
}

/* t: seconds since the test began. */
static inline void hk_test_state(HkState *s, int n, float t)
{
    float f;
    int i;
    switch (n) {
    case 1: {                   /* a second each, GO! held and faded, a second of nothing */
        const float at = fmodf(t, 6.0f);
        s->show_count = at < 5.0f;
        for (i = 0; i < 4; i++) {
            const float a = at - (float)i, life = i == 3 ? 1.6f : 1.0f;
            s->count_bright[i] = a < 0 || a >= life ? 0 : a < 0.1f ? a / 0.1f : a > life - 0.25f ? (life - a) / 0.25f : 1;
            s->count_grow[i] = a < 0 ? 1 : a < 0.25f ? 1 - a / 0.25f : 0;
        }
        break;
    }
    case 2:                     /* 2.5 s each: in, held, out */
        s->word = 1 + (int)(t / 2.5f) % (HK_WORDS - 1);
        f = fmodf(t, 2.5f);
        s->word_in = f < 0.3f ? f / 0.3f : f > 2.0f ? (2.4f - f) / 0.4f : 1;
        break;
    case 3: {                   /* the spin for 3 s, then each pickup for 1.5 s */
        const float at = fmodf(t, 3.0f + 1.5f * (HK_PICKS - HK_PICK_BOLT));
        s->show_pickup = 1;
        s->pickup_fade = 1;
        s->pickup_spin = at < 3.0f;
        s->pickup = s->pickup_spin ? (int)(at * 12) % 9 : HK_PICK_BOLT + (int)((at - 3.0f) / 1.5f);
        if (s->pickup >= HK_PICKS) s->pickup = HK_PICK_BALL;
        break;
    }
    case 4:
        f = fmodf(t, 4.0f);
        s->show_soul = f < 3.5f;
        s->soul_no = 119;
        s->soul_out = f > 3.0f ? (f - 3.0f) / 0.5f : 0;
        break;
    case 5:                     /* the line types in from 1 s, a talk box from 4 to 8 */
        f = fmodf(t, 12.0f);
        s->show_mission = f >= 1.0f;
        if (s->show_mission) {
            snprintf(s->mission, sizeof s->mission, "%s", "TEST: SPRAY THREE WALLS BY THE GATE!");
            s->mission_serial = 1000u + (unsigned)(t / 12.0f);
            i = 1 + (int)((f - 1.0f) * 30);
            s->mission_typed = i < (int)strlen(s->mission) ? i : 0;
        }
        s->corner_busy = f >= 4.0f && f < 8.0f;
        break;
    case 6:
        s->show_timer = 1;
        s->timer_s = 90.0f - fmodf(t, 90.0f);
        break;
    case 7:
        s->show_race = 1;
        s->race_pos = 1 + (int)(t / 3.0f) % 4;
        s->lap = 1 + (int)(t / 12.0f) % 3;
        s->laps = (int)(t / 6.0f) % 3 == 2 ? 0 : 3;             /* and one without laps */
        s->show_score = s->show_combo = fmodf(t, 6.0f) > 3;     /* a combo under it */
        s->score = 1360; s->combo_base = 340; s->combo_mult = 4; s->combo_accum = 1360; s->combo_fade = 1;
        s->show_timer = 1;
        s->timer_s = t;
        break;
    case 8:                     /* one of 5 s, a second of nothing, a long one of 7 */
        f = fmodf(t, 14.0f);
        if (f < 5.0f) hk_test_talk(&s->call, "TEST: THE TAGS ON THE ROOF PAY THE MOST TONIGHT.", f, 18, 26);
        else if (f >= 6.0f && f < 13.0f)
            hk_test_talk(&s->call, "TEST: A LONG CALL, TO SEE THAT IT STILL FITS. TAKE THE STAIRS BEHIND THE STATION, GRIND "
                         "THE LONG RAIL TO THE END AND SPRAY WHATEVER YOU FIND UP THERE!", (f - 6.0f) * 2, 46, 81);
        snprintf(s->call.who, sizeof s->call.who, "%s", "DJ PROFESSOR K");
        s->corner_busy = s->call.show;
        break;
    case 9:
        f = fmodf(t, 6.0f);
        if (f < 5.0f) hk_test_talk(&s->bubble, "TEST: YOU LOOK QUICK. BEAT MY TIME AND THE ROOF KEY IS ALL YOURS.", f, 39, 51);
        break;
    case 10:
        f = fmodf(t, 9.0f);
        if (f < 4.0f) hk_test_talk(&s->news, "\"NOVA\" HAS JOINED YOU!", f + 1, 0, 0);
        else if (f >= 5.0f && f < 8.0f) hk_test_talk(&s->news, "TEST: A NOTICE WITH NO NAME IN IT, ON TWO ROWS OF TAPE.", f - 4, 0, 0);
        break;
    case 11: {                  /* two sides near the bottom for 8 s, then four across the middle */
        static const char *const who[4] = { "NOVA", "HEX", "RUSK", "LUMEN" };
        static const int each[4] = { 2, 3, 4, 5 };
        f = fmodf(t, 16.0f);
        s->scores.middle = f >= 8.0f;
        s->scores.n = s->scores.middle ? 4 : 2;
        if (fmodf(f, 8.0f) >= 7.0f) s->scores.n = 0;
        for (i = 0; i < s->scores.n; i++) {
            snprintf(s->scores.side[i].name, sizeof s->scores.side[i].name, "%s", who[i]);
            s->scores.side[i].count = 4 + (int)(f * 3) / each[i];
            s->scores.side[i].colour = i;
        }
        break;
    }
    case 12:                    /* each question for 4 s, a second on each answer */
        f = fmodf(t, 5.0f);
        s->ask = f < 4.0f ? 1 + (int)(t / 5.0f) % (HK_ASKS - 1) : HK_ASK_NONE;
        s->ask_pick = (int)f & 1;
        break;
    case 13:                    /* each message for 3 s */
        f = fmodf(t, 3.5f);
        s->msg = f < 3.0f ? 1 + (int)(t / 3.5f) % (HK_MSGS - 1) : HK_MSG_NONE;
        s->msg_port = 1;
        s->msg_button = s->msg >= HK_MSG_LOADED && s->msg <= HK_MSG_NO_TAGS;
        break;
    case 14:                    /* the count 1 to 6 of 21, 5 s of 7 */
        f = fmodf(t, 7.0f);
        s->show_sprayed = f < 5.0f;
        s->sprayed = 1 + (int)f;
        s->sprayed_total = 21;
        s->sprayed_in = f < 4.5f ? 1 : (5.0f - f) / 0.5f;
        s->show_score = 1;
        s->score = 1250u * (unsigned)t;
        s->show_combo = f > 3.0f;
        s->combo_base = 340; s->combo_mult = 4; s->combo_accum = 1360; s->combo_fade = 1;
        break;
    default:
        break;
    }
}

#endif
