/* The Encore phone's behaviour (src/nv2a_dk/dk_phone.c), with a stand-in game. */
#include "dk_phone.h"
#include "dk_phone_geom.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../phone_map/stage.h"

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("%s:%d: %s\n", __func__, __LINE__, #x); } } while (0)

static int now_track, own_played, nexts, randoms, skaters, fulls, ready, vol, sw_hits[PH_SW_COUNT], area_set_to[14];
static int tracks(void) { return 47; }
static const char *track(int i) { static char b[16]; snprintf(b, sizeof b, "Song %d", i); return b; }
static int track_now(void) { return now_track; }
static void track_play(int i) { now_track = i; }
static void track_next(void) { nexts++; }
static void track_random(void) { randoms++; }
static int shuffles;
static void track_shuffle(void) { shuffles++; }
static int mix_at[4], mix_sets[4], vol_sets;
static int sw_values(int s) { return s == PH_SW_VOLUME || (s >= PH_SW_MUSIC && s <= PH_SW_NPC) ? 21 : 0; }
static const char *sw_value(int s, int i) { static char b[8]; (void)s; snprintf(b, sizeof b, "%d", i * 5); return b; }
static int sw_at(int s) { return s == PH_SW_VOLUME ? vol / 5 : mix_at[s - PH_SW_MUSIC]; }
static void sw_set(int s, int i) { if (s == PH_SW_VOLUME) { vol = i * 5; vol_sets++; } else { mix_at[s - PH_SW_MUSIC] = i; mix_sets[s - PH_SW_MUSIC]++; } }
static int own_n;
static int own(void) { return own_n; }
static const char *own_name(int i) { static char b[16]; snprintf(b, sizeof b, "Mine %d", i); return b; }
static void own_play(int i) { own_played = i; }
static int areas(void) { return 14; }
static const char *area(int i) { (void)i; return "Dogenzaka Hill"; }
static int choices(void) { return 49; }
static const char *choice(int j) { return j ? "Fly Like a Butterfly" : "Game music"; }
static int area_get(int i) { return area_set_to[i]; }
static void area_set(int i, int j) { area_set_to[i] = j; }
static int skater_ready(void) { return ready; }
static int me, met, picked, home, map_is;
static int skater_n(void) { return met; }
static const char *skater(int i) { static char b[16]; snprintf(b, sizeof b, "Skater %d", i); return b; }
static int skater_now(void) { return me; }
static void skater_pick(int i) { picked = i; skaters++; }
static PhMap *the_map;
static int map_asked, marks_ok;
static int map_state(void) { return map_is; }
static const PhMap *map_get(void) { map_asked++; return map_is == PH_MAPS_READY ? the_map : NULL; }
static int map_marks(PhMarks *k) { if (!marks_ok) return 0; memset(k, 0, sizeof *k); k->here = 1; k->spots = 2; k->souls = 1; k->spot[1][0] = 300; k->soul[0][2] = -400; return 1; }
static const char *sw_text(int s) { static char b[8]; if (s == PH_SW_VOLUME) { snprintf(b, sizeof b, "%d", vol); return b; } if (s >= PH_SW_MUSIC && s <= PH_SW_NPC) { snprintf(b, sizeof b, "%d", mix_at[s - PH_SW_MUSIC] * 5); return b; } if (s == PH_SW_HOME) return home ? "MAP" : "TAPE"; return "ON"; }
static void sw_next(int s) { sw_hits[s]++; if (s == PH_SW_VOLUME) vol = (vol + 5) % 105; if (s == PH_SW_HOME) home = !home; }
static void full(void) { fulls++; }

static int restarts, backs, zoomed;
static void track_restart(void) { restarts++; }
static void track_back(void) { backs++; }
static int zoom_now(void) { return zoomed; }
static void zoom_set(int z) { if (z < -1 || z > 1) { fails++; printf("zoom %d\n", z); } zoomed = z; }
static int can, read_ok, on_it[5], res, opened, fresh, set_size, set_to, designs;
static int grfi_can(void) { return can; }
static void grfi_open(void) { opened++; }
static int grfi_ready(void) { return read_ok; }
static int grfi_count(int s) { return s == 4 ? 0 : designs; }
static const char *grfi_name(int s, int i, int *mine) { static char b[16]; (void)s; *mine = i > 3; snprintf(b, sizeof b, "No. %d", i + 1); return b; }
static int grfi_now(int s) { return on_it[s]; }
static void grfi_set(int s, int i) { set_size = s; set_to = i; res = PH_GRFI_WAIT; }
static int grfi_result(void) { return res; }
static void grfi_fresh(void) { fresh++; on_it[set_size] = set_to; }
static PhTag *tags[5];
static int tag_state, tag_size, tag_i, tag_asked;
static const PhTag *grfi_tag(int s, int i, int *state)
{
    if (s < 0 || s > 4 || i < 0) { fails++; printf("asked for design %d of size %d\n", i, s); }
    if (i >= grfi_count(s)) { *state = PH_TAG_NONE; return NULL; }     /* the lists can grow shorter under it */
    if (!tag_asked++) { tag_size = s; tag_i = i; }
    *state = tag_state;
    return tag_state == PH_TAG_READY ? tags[s] : NULL;
}

static int in_garage;
static int garage(void) { return in_garage; }
static float stands = .3f;
static float place(void) { return stands; }
static const PhHost host = { tracks, track, track_now, track_play, track_next, track_random, own, own_name, own_play,
    areas, area, choices, choice, area_get, area_set, skater_ready, skater_n, skater, skater_now, skater_pick, sw_text, sw_next, full, "0.2.34",
    grfi_can, grfi_open, grfi_ready, grfi_count, grfi_name, grfi_now, grfi_set, grfi_result, grfi_fresh, grfi_tag, map_state, map_get, map_marks,
    track_restart, track_back, zoom_now, zoom_set, garage, place, track_shuffle, sw_values, sw_value, sw_at, sw_set };
static const PhHost bare = { 0 };
static const PhHost *H = &host;

static Phone p;
static PhInfo in;
static int shell;                               /* argv[1]: every test runs in each */
static const PhFrame *f;

static void reset(void)
{
    ph_init(&p, -1);
    memset(&in, 0, sizeof in);
    in.on = in.in_play = 1; in.shell = shell;
    in.area = "Shibuya Terminal"; in.track = "Fly Like a Butterfly"; in.track_serial = 5;
    in.hour = 9; in.minute = 5; in.wday = 4; in.mday = 24;
    can = 0; read_ok = 1; designs = 12; res = 0; opened = fresh = 0; set_size = set_to = -1;
    on_it[0] = 1; on_it[1] = 2; on_it[2] = 6; on_it[3] = -1; on_it[4] = -1; tag_state = PH_TAG_READY; tag_asked = 0;
    me = 2; met = 12; picked = -1; skaters = home = 0; map_is = PH_MAPS_NONE; map_asked = 0; marks_ok = 1;
    nexts = restarts = backs = zoomed = shuffles = vol_sets = 0; memset(mix_at, 0, sizeof mix_at); memset(mix_sets, 0, sizeof mix_sets);
    H = &host; ready = 1; own_n = 3; vol = 80; now_track = -1;
    f = ph_step(&p, H, &in, 1 / 60.f);
}
static void run(int n) { while (n-- > 0) f = ph_step(&p, H, &in, 1 / 60.f); }
static void tap(int k)
{
    unsigned char b = (unsigned char)k;
    in.press = &b; in.presses = 1; in.held = (unsigned)k;
    f = ph_step(&p, H, &in, 1 / 60.f);
    in.press = NULL; in.presses = 0;
    run(2); in.held = 0; run(14);
}
static void open_it(void) { tap(PH_UP); run(10); }

static void t_open(void)
{
    static const int want[] = { PH_D_FLIP0, PH_D_FLIP1, PH_D_FLIP2, PH_D_FLIP3, PH_D_FLIP4, PH_D_FLIP5, PH_D_FLIP6, PH_D_REST };
    unsigned char up = PH_UP;
    int i, at = 0, n = 0;
    reset();
    CHECK(f->drawing == -1 && !ph_is_up(&p));               /* the song already on says nothing */
    in.press = &up; in.presses = 1;
    for (i = 0; i < 40; i++) {
        f = ph_step(&p, H, &in, 1 / 60.f);
        in.presses = 0;
        if (at < 7 && f->drawing == want[at + 1]) { CHECK(n == (at == 6 ? 3 : 2)); at++; n = 0; }
        CHECK(f->drawing == want[at]);
        n++;
    }
    CHECK(at == 7 && ph_is_up(&p) && f->screen && !f->outer);
    tap(PH_LEFT); run(20);
    CHECK(f->drawing == -1 && !ph_is_up(&p));
}

static void t_only_up_opens(void)
{
    reset(); tap(PH_LEFT); tap(PH_RIGHT); tap(PH_DOWN); CHECK(f->drawing == -1);
    in.in_play = 0; tap(PH_UP); CHECK(f->drawing == -1);
    in.in_play = 1; in.on = 0; tap(PH_UP); CHECK(f->drawing == -1);
}

static void t_lets_go(void)
{
    int why;
    for (why = 0; why < 3; why++) {
        reset(); open_it(); CHECK(ph_is_up(&p));
        if (why == 0) in.hit = 1; else if (why == 1) in.in_play = 0; else in.on = 0;
        run(1); CHECK(!ph_is_up(&p));                       /* the D-pad is back the same step */
        in.hit = 0;
        run(4); CHECK(f->drawing == -1);
    }
    /* just starting: it is still off the picture, so nothing to shut */
    reset(); { static unsigned char up = PH_UP; in.press = &up; in.presses = 1; } run(1); in.presses = 0;
    in.hit = 1; run(1); CHECK(f->drawing == -1);
}

static void t_nav(void)
{
    reset(); open_it();
    CHECK(p.depth == 0);
    tap(PH_RIGHT); CHECK(p.depth == 1 && ph_last_app(&p) == PH_MUSIC);
    tap(PH_RIGHT); CHECK(p.depth == 2);
    tap(PH_RIGHT); CHECK(nexts == 1);
    tap(PH_DOWN); tap(PH_RIGHT); CHECK(randoms == 1);
    tap(PH_DOWN); tap(PH_RIGHT); CHECK(sw_hits[PH_SW_SHUFFLE] == 1 && p.depth == 2);
    tap(PH_DOWN); tap(PH_RIGHT); CHECK(shuffles == 1 && p.depth == 2);      /* the setting's own action, under it */
    tap(PH_DOWN); now_track = 20; tap(PH_RIGHT); CHECK(p.depth == 3);
    tap(PH_DOWN); tap(PH_RIGHT); CHECK(now_track == 21);
    tap(PH_LEFT); CHECK(p.depth == 2);
    tap(PH_DOWN); tap(PH_RIGHT); tap(PH_UP); tap(PH_RIGHT); CHECK(own_played == 2);    /* round the end */
    tap(PH_LEFT); tap(PH_DOWN); tap(PH_RIGHT); CHECK(p.depth == 3);
    tap(PH_DOWN); tap(PH_RIGHT); CHECK(p.depth == 4);
    tap(PH_DOWN); tap(PH_DOWN); tap(PH_RIGHT); CHECK(area_set_to[1] == 2 && p.depth == 3);
    tap(PH_LEFT); tap(PH_LEFT); tap(PH_LEFT); CHECK(p.depth == 0 && ph_is_up(&p));
    tap(PH_LEFT); run(12); CHECK(f->drawing == -1);
    open_it(); tap(PH_RIGHT); CHECK(p.depth == 1 && ph_last_app(&p) == PH_MUSIC);       /* opens on standby, last app picked */
}

static void t_greyed(void)
{
    reset(); open_it(); tap(PH_RIGHT);
    tap(PH_DOWN); CHECK(ph_last_app(&p) == PH_GRAFFITI); tap(PH_RIGHT); CHECK(p.depth == 1);
    tap(PH_UP); tap(PH_UP); CHECK(ph_last_app(&p) == PH_MAP); tap(PH_RIGHT); CHECK(p.depth == 1);
    while (ph_last_app(&p) != PH_SKATER) tap(PH_DOWN);
    ready = 0; tap(PH_RIGHT); CHECK(!skaters && ph_is_up(&p));
    met = 0; ready = 1;                                     /* a list that emptied since */
    tap(PH_RIGHT); CHECK(p.depth == 2); tap(PH_RIGHT); CHECK(!skaters && p.depth == 2);
}

static void t_skater(void)
{
    static PhLcd was;
    reset(); open_it(); tap(PH_RIGHT);
    while (ph_last_app(&p) != PH_SKATER) tap(PH_DOWN);
    tap(PH_RIGHT); CHECK(p.depth == 2 && p.sel[p.screen[2]] == 2 && ph_is_up(&p));      /* on whoever is skating */
    tap(PH_RIGHT); CHECK(!skaters && ph_is_up(&p));                                     /* who can't be picked again */
    was = p.lcd; tap(PH_UP); tap(PH_UP); tap(PH_UP); CHECK(p.sel[p.screen[2]] == 11 && memcmp(&was, &p.lcd, sizeof was));
    ready = 0; tap(PH_RIGHT); CHECK(!skaters && ph_is_up(&p));                          /* in the air */
    ready = 1; tap(PH_RIGHT); run(6); CHECK(skaters == 1 && picked == 11 && f->drawing == -1);
}

static int same(const PhLcd *a) { return !memcmp(a, &p.lcd, sizeof *a); }
/* No change of skater from the phone: Roboy's to do in the Garage, and it says so. */
static void t_roboy(void)
{
    static PhLcd can, no, roboy;
    reset(); open_it(); tap(PH_RIGHT);
    while (ph_last_app(&p) != PH_SKATER) tap(PH_DOWN);
    #define AS_IT_WAS() (p.clock_t = 0, p.reel = 0, run(8))
    AS_IT_WAS(); can = p.lcd;
    ready = 0; AS_IT_WAS(); no = p.lcd; CHECK(!same(&can));
    in_garage = 1; AS_IT_WAS(); roboy = p.lcd; CHECK(!same(&no) && !same(&can));
    tap(PH_RIGHT); CHECK(p.depth == 1 && ph_is_up(&p) && !skaters);
    in_garage = 0; AS_IT_WAS(); CHECK(same(&no));
    in_garage = 1; AS_IT_WAS(); CHECK(same(&roboy));
    ready = 1; AS_IT_WAS(); CHECK(same(&can)); in_garage = 0;                                /* where it can, it can */
#undef AS_IT_WAS
}
static void t_map(void)
{
    static PhLcd tape, map, wait, whole;
    reset(); open_it(); run(8); tape = p.lcd; CHECK(!map_asked);                        /* the tape asks for no map */
    reset(); home = 1; open_it(); run(8); CHECK(!map_asked);                            /* nowhere with one: the tape */
    p.reel = 0; map_is = PH_MAPS_READING; run(8); CHECK(map_asked && !same(&tape)); wait = p.lcd;
    map_is = PH_MAPS_READY; run(8); CHECK(!same(&wait)); map = p.lcd;
    marks_ok = 0; run(8); CHECK(!same(&map)); marks_ok = 1; run(8); CHECK(same(&map));
    tap(PH_LEFT); run(12); map_asked = 0; { unsigned char up = PH_UP; in.press = &up; in.presses = 1; f = ph_step(&p, H, &in, 1 / 60.f); in.presses = 0; }
    CHECK(map_asked == 1 && f->drawing == PH_D_FLIP0);                                  /* asked for while the lid is on its way */
    run(40);
    tap(PH_RIGHT); while (ph_last_app(&p) != PH_MAP) tap(PH_UP);
    tap(PH_RIGHT); CHECK(p.depth == 2 && !p.map_close); run(8); whole = p.lcd;
    tap(PH_DOWN); run(8); CHECK(!p.map_close && same(&whole));
    tap(PH_RIGHT); run(8); CHECK(p.map_close && !same(&whole));
    tap(PH_UP); CHECK(p.map_close); tap(PH_DOWN); run(8); CHECK(!p.map_close && same(&whole));
    tap(PH_UP); CHECK(p.map_close); tap(PH_RIGHT); run(8); CHECK(!p.map_close && same(&whole));
    tap(PH_UP); map_is = PH_MAPS_READING; tap(PH_RIGHT); tap(PH_DOWN); CHECK(p.map_close && p.depth == 2);
    tap(PH_LEFT); CHECK(p.depth == 1);
    map_is = PH_MAPS_NONE; tap(PH_RIGHT); CHECK(p.depth == 1);
    map_is = PH_MAPS_READY; tap(PH_RIGHT); CHECK(p.depth == 2 && !p.map_close);          /* the whole of it again */
    tap(PH_LEFT); while (ph_last_app(&p) != PH_SETUP) tap(PH_DOWN);
    tap(PH_RIGHT); { int i; for (i = 0; i < 8; i++) tap(PH_DOWN); } tap(PH_RIGHT); CHECK(sw_hits[PH_SW_HOME] == 1 && !home);
}

static void finger(float x0, float y0, float x1, float y1);
static void grfi_page(void)
{
    can = 1; open_it(); tap(PH_RIGHT);
    while (ph_last_app(&p) != PH_GRAFFITI) tap(PH_DOWN);
    tap(PH_RIGHT);
}
static void t_grfi(void)
{
    const float x = 0, list = -198 + 99;
    int i, up;
    /* sizes, its designs from the one on it, SET, and back at the sizes at once */
    reset(); grfi_page(); CHECK(p.depth == 2 && opened == 1);
    tap(PH_DOWN); tap(PH_DOWN); tap(PH_RIGHT); CHECK(p.depth == 3 && p.size == 2 && p.sel[p.screen[3]] == 6);
    tap(PH_RIGHT); CHECK(p.depth == 3 && set_to < 0);       /* that one is on it already */
    tap(PH_DOWN); tag_asked = 0; run(8); CHECK(tag_asked && tag_size == 2 && tag_i == 7);       /* its picture is what shows */
    tap(PH_LEFT); CHECK(p.depth == 2 && set_to < 0);        /* back out changes nothing */
    tap(PH_RIGHT); CHECK(p.sel[p.screen[3]] == 6); tap(PH_DOWN); tap(PH_RIGHT);
    CHECK(p.depth == 2 && set_size == 2 && set_to == 7 && p.grfi == PH_GRFI_WAIT && p.sel[p.screen[2]] == 2);
    /* another waits for that one to be done */
    set_to = -9; tap(PH_RIGHT); CHECK(p.depth == 3); tap(PH_DOWN); tap(PH_RIGHT); CHECK(set_to == -9 && p.depth == 3); set_to = 7;
    res = PH_GRFI_DONE; run(20); CHECK(fresh == 1 && on_it[2] == 7 && p.grfi == PH_GRFI_DONE);
    run(300); CHECK(p.grfi == PH_GRFI_NONE); tap(PH_DOWN); tap(PH_RIGHT); CHECK(set_to == 8 || set_to == 9);
    /* kept, but the live sheets weren't to be had: a change all the same */
    reset(); grfi_page(); tap(PH_RIGHT); tap(PH_DOWN); tap(PH_RIGHT); res = PH_GRFI_LOAD; run(20); CHECK(fresh == 1 && p.grfi == PH_GRFI_LOAD);
    /* no moment came, or it was gone: it says so for a while, and it can be tried again */
    for (i = PH_GRFI_LATE; i <= PH_GRFI_GONE; i++) {
        reset(); grfi_page(); tap(PH_RIGHT); tap(PH_DOWN); tap(PH_RIGHT);
        res = i; run(20); CHECK(p.depth == 2 && !fresh && ph_is_up(&p) && p.grfi == i);
        tap(PH_RIGHT); tap(PH_DOWN); set_to = -1; tap(PH_RIGHT); CHECK(set_to >= 0 && p.grfi == PH_GRFI_WAIT && p.depth == 2);
    }
    /* shut, or gone back from, or opened again while it waits: it still goes on, and nothing jumps */
    for (up = 0; up < 3; up++) {
        reset(); grfi_page(); tap(PH_RIGHT); tap(PH_DOWN); tap(PH_RIGHT);
        if (up == 1) tap(PH_LEFT); else { in.hit = 1; run(6); in.hit = 0; run(60); }
        if (up == 2) open_it();
        res = PH_GRFI_DONE; run(20); CHECK(fresh == 1 && ph_is_up(&p) == !!up && (!up || p.depth == 2 - up));
    }
    /* still being read, a size with none, and a design we have no name for */
    reset(); read_ok = 0; grfi_page(); CHECK(p.depth == 2); tap(PH_RIGHT); CHECK(p.depth == 2); read_ok = 1; tap(PH_RIGHT); CHECK(p.depth == 3);
    reset(); grfi_page(); tap(PH_UP); tap(PH_RIGHT); CHECK(p.depth == 3 && p.size == 4); tap(PH_RIGHT); CHECK(p.depth == 3);
    reset(); grfi_page(); for (i = 0; i < 3; i++) tap(PH_DOWN); tap(PH_RIGHT); CHECK(p.depth == 3 && p.sel[p.screen[3]] == 0); tap(PH_RIGHT); CHECK(p.depth == 2 && set_to == 0);
    /* a race began meanwhile: nothing is asked for */
    reset(); grfi_page(); tap(PH_RIGHT); tap(PH_DOWN); can = 0; tap(PH_RIGHT); CHECK(set_to < 0);
    /* pictures being read, there, and none to be had */
    for (up = PH_TAG_NONE; up <= PH_TAG_READY; up++) { reset(); tag_state = up; grfi_page(); tap(PH_RIGHT); run(30); for (i = 0; i < 12; i++) tap(PH_DOWN); }
    /* by touch: a tap picks a row, another goes in, and there the row or its picture sets it */
    reset(); grfi_page(); finger(x, -198 + 33 + 25 + 9, x, -198 + 33 + 25 + 9); CHECK(p.depth == 2 && p.sel[p.screen[2]] == 1);
    finger(x, -198 + 33 + 25 + 9, x, -198 + 33 + 25 + 9); CHECK(p.depth == 3 && p.size == 1);
    p.sel[p.screen[3]] = 2; p.top[p.screen[3]] = 1; p.dirty = 1; run(8);        /* rows 1 to 5, and yours from the fourth of them: design 4 */
    finger(x, list + 5, x, list + 5); CHECK(p.sel[p.screen[3]] == 1);
    finger(x, list + 27, x, list + 27); CHECK(p.sel[p.screen[3]] == 3);
    finger(x, list + 38, x, list + 38); CHECK(p.sel[p.screen[3]] == 3 && p.depth == 3);        /* YOURS is no row */
    finger(x, list + 48, x, list + 48); CHECK(p.sel[p.screen[3]] == 4);
    finger(x, list + 59, x, list + 59); CHECK(p.sel[p.screen[3]] == 5 && set_to < 0);
    finger(x, list + 59, x, list + 59); CHECK(p.depth == 2 && set_size == 1 && set_to == 5);
    reset(); grfi_page(); tap(PH_RIGHT); tap(PH_DOWN); finger(x, -198 + 60, x, -198 + 60); CHECK(p.depth == 2 && set_to == 2);
}

/* SETUP's level rows, each with its own number: the host's texts come
 * out of one shared buffer, as the game's do, and the page is drawn in one
 * go, so a row that kept only the pointer would end up wearing the last
 * row's number. Change NPC alone and only NPC's row may change. */
static void t_setup_values(void)
{
    static PhLcd base, after;
    int y, moved = 0, kept = 1;
    reset();
    vol = 80; mix_at[0] = 20; mix_at[1] = 17; mix_at[2] = 1; mix_at[3] = 6;    /* 100, 85, 5, 30 under VOLUME's 80 */
    open_it(); tap(PH_RIGHT);
    while (ph_last_app(&p) != PH_SETUP) tap(PH_DOWN);
    tap(PH_RIGHT); CHECK(p.depth == 2);
    p.clock_t = 0; p.reel = 0; p.row_t = 0; p.dirty = 1; run(8); base = p.lcd;
    mix_at[3] = 11;                                                            /* NPC alone: 30 to 55 */
    p.clock_t = 0; p.reel = 0; p.row_t = 0; p.dirty = 1; run(8); after = p.lcd;
    CHECK(memcmp(&base, &after, sizeof base));                                 /* the page moved */
    for (y = 33 + 4 * 14; y < 33 + 5 * 14; y++) if (memcmp(base.px[y], after.px[y], sizeof base.px[y])) moved = 1;
    CHECK(moved);                                                              /* on NPC's row */
    for (y = 33; y < 33 + 4 * 14; y++) if (memcmp(base.px[y], after.px[y], sizeof base.px[y])) kept = 0;
    CHECK(kept);                                                               /* and on no other level row */
}

/* The value column stops at its ends: up from the top stays at the top
 * and down from 100 stays at 100, instead of going round to the other end
 * (a step past 100 used to land on 0). */
static void t_column_ends(void)
{
    int i;
    reset(); open_it(); tap(PH_RIGHT);
    while (ph_last_app(&p) != PH_SETUP) tap(PH_DOWN);
    tap(PH_RIGHT); tap(PH_RIGHT); CHECK(p.depth == 3 && p.sel[p.screen[3]] == 16);   /* VOLUME's column, on 80 */
    for (i = 0; i < 25; i++) tap(PH_UP);
    CHECK(p.sel[p.screen[3]] == 0);
    for (i = 0; i < 25; i++) tap(PH_DOWN);
    CHECK(p.sel[p.screen[3]] == 20);
    tap(PH_LEFT); CHECK(p.depth == 2 && vol == 80 && !vol_sets);                     /* out again, nothing set */
}

/* Into the value column and back out of it there is no slide: on the step
 * the column opens, and on the step it shuts, no push is under way. Other
 * hops keep theirs. */
static void press_until(int k, int depth)
{
    unsigned char b = (unsigned char)k;
    int i;
    in.press = &b; in.presses = 1; in.held = (unsigned)k;
    for (i = 0; i < 40 && p.depth != depth; i++) { f = ph_step(&p, H, &in, 1 / 60.f); in.presses = 0; }
    in.held = 0;
}
static void t_level_cut(void)
{
    reset(); open_it(); tap(PH_RIGHT);
    while (ph_last_app(&p) != PH_SETUP) tap(PH_DOWN);
    press_until(PH_RIGHT, 2); CHECK(p.depth == 2 && p.push_t >= 0);   /* into SETUP: the slide, as ever */
    press_until(PH_RIGHT, 3); CHECK(p.depth == 3 && p.push_t < 0);    /* into the column: a cut */
    run(4);
    press_until(PH_LEFT, 2); CHECK(p.depth == 2 && p.push_t < 0);     /* back out of it: a cut */
}

static void t_switches(void)
{
    int i;
    reset(); open_it(); tap(PH_RIGHT);
    while (ph_last_app(&p) != PH_SETUP) tap(PH_DOWN);
    tap(PH_RIGHT); CHECK(p.depth == 2);
    tap(PH_RIGHT); CHECK(p.depth == 3 && p.sel[p.screen[3]] == 16);   /* VOLUME opens its column, on the value it has */
    tap(PH_DOWN); CHECK(p.sel[p.screen[3]] == 17);
    tap(PH_RIGHT); CHECK(p.depth == 2 && vol == 85 && vol_sets == 1); /* Right sets it, and back */
    tap(PH_RIGHT); tap(PH_DOWN); tap(PH_LEFT); CHECK(p.depth == 2 && vol == 85 && vol_sets == 1);  /* Left goes back, setting nothing */
    tap(PH_DOWN); tap(PH_RIGHT); CHECK(p.depth == 3 && p.sel[p.screen[3]] == 0);  /* a mixer's column, from its own value */
    tap(PH_DOWN); tap(PH_DOWN); tap(PH_RIGHT); CHECK(p.depth == 2 && mix_at[0] == 2 && mix_sets[0] == 1);
    for (i = 0; i < 12; i++) tap(PH_DOWN);
    CHECK(p.top[p.screen[2]] == 6);             /* FULL MENU is a row past what shows over the version */
    tap(PH_RIGHT); run(6); CHECK(fulls == 1 && f->drawing == -1);
    open_it(); tap(PH_RIGHT); tap(PH_UP); tap(PH_RIGHT); tap(PH_RIGHT); CHECK(sw_hits[PH_SW_HUD] == 1);
}

/* PLACE: Left and Right move it, Up puts it back, Down is the way out; and
 * however it is left, it is told to keep where it is, once. */
static float slid;
static int settled, keeps;
static void run_place(int n) { while (n-- > 0) { run(1); slid += f->slide; settled |= f->settle & PH_PLACE_RESET; keeps += !!(f->settle & PH_PLACE_KEEP); } }
static void press_place(int k) { unsigned char c = (unsigned char)k; in.press = &c; in.presses = 1; run_place(1); in.presses = 0; run_place(12); }
static void place_page(void)
{
    int i;
    reset(); open_it(); tap(PH_RIGHT);
    while (ph_last_app(&p) != PH_SETUP) tap(PH_DOWN);
    tap(PH_RIGHT); for (i = 0; i < 9; i++) tap(PH_DOWN);
    tap(PH_RIGHT); CHECK(p.depth == 3);
    slid = 0; settled = keeps = 0;
}
static void t_place(void)
{
    const float list = -198 + PH_PLACE_ROWS;
    int i;
    place_page();
    press_place(PH_RIGHT); CHECK(slid == 3 && p.depth == 3); press_place(PH_LEFT); press_place(PH_LEFT); CHECK(slid == -3 && !settled && !keeps);
    press_place(PH_UP); CHECK(settled == PH_PLACE_RESET && slid == -3 && p.depth == 3);
    /* held, it goes on and faster; Down held goes back once and no further */
    in.held = PH_RIGHT; press_place(PH_RIGHT); run_place(30); CHECK(slid > 15); { const float was = slid; run_place(60); CHECK(slid - was > 200 && slid - was <= 240); } in.held = 0; run_place(2);
    { const float was = slid; run_place(20); CHECK(slid == was); }
    press_place(PH_DOWN); CHECK(p.depth == 2 && keeps == 1 && ph_is_up(&p)); run_place(30); CHECK(keeps == 1 && p.sel[p.screen[2]] == 9);
    /* hit, sprayed or shut while on it */
    for (i = 0; i < 2; i++) { place_page(); press_place(PH_RIGHT); if (i) ph_shut(&p); else in.hit = 1; run_place(30); in.hit = 0; CHECK(!ph_is_up(&p) && keeps == 1); }
    /* a finger: dragged by how far it has come from where it took hold, a small wobble is still a tap */
    place_page();
    ph_touch(&p, &host, 10, -100, PH_TOUCH_DOWN); ph_touch(&p, &host, 12, -98, PH_TOUCH_MOVE); run_place(1); CHECK(slid == 0);
    ph_touch(&p, &host, 30, -98, PH_TOUCH_MOVE); run_place(1); CHECK(slid == 20);
    ph_touch(&p, &host, 10, -60, PH_TOUCH_MOVE); run_place(1); CHECK(slid == 20);       /* it came along */
    ph_touch(&p, &host, 5, -60, PH_TOUCH_MOVE); ph_touch(&p, &host, 5, -60, PH_TOUCH_UP); run_place(20); CHECK(slid == 15 && p.depth == 3 && !settled);
    place_page(); ph_touch(&p, &host, 0, list + 7, PH_TOUCH_DOWN); ph_touch(&p, &host, 0, list + 7, PH_TOUCH_UP); run_place(12); CHECK(settled && p.depth == 3);       /* RESET */
    ph_touch(&p, &host, 40, -30, PH_TOUCH_DOWN); ph_touch(&p, &host, 40, -30, PH_TOUCH_UP); run_place(12); CHECK(slid == 3);        /* MOVE, right */
    ph_touch(&p, &host, 0, list + 22, PH_TOUCH_DOWN); ph_touch(&p, &host, 0, list + 22, PH_TOUCH_UP); run_place(12); CHECK(p.depth == 2 && keeps == 1);      /* DONE */
    /* nothing asks for a move anywhere else, and with no way to move it there is no row */
    reset(); open_it(); slid = 0; for (i = 0; i < 4; i++) press_place(i & 1 ? PH_LEFT : PH_RIGHT); CHECK(slid == 0 && !f->settle);
    stands = -1; reset(); open_it(); tap(PH_RIGHT); while (ph_last_app(&p) != PH_SETUP) tap(PH_DOWN);
    tap(PH_RIGHT); for (i = 0; i < 9; i++) tap(PH_DOWN);
    tap(PH_RIGHT); CHECK(p.depth == 2 && sw_hits[PH_SW_SHELL] == 1); tap(PH_DOWN); tap(PH_RIGHT); CHECK(sw_hits[PH_SW_COVER] == 1); stands = .3f;
}

static void t_hold(void)
{
    unsigned char d = PH_DOWN;
    int was;
    reset(); open_it(); tap(PH_RIGHT); tap(PH_RIGHT); tap(PH_DOWN); tap(PH_DOWN); tap(PH_DOWN); tap(PH_DOWN); tap(PH_RIGHT);
    was = p.sel[3];
    in.press = &d; in.presses = 1; in.held = PH_DOWN; run(1); in.presses = 0; run(12);
    CHECK(p.sel[3] == was + 1);
    run(60); CHECK(p.sel[3] >= was + 8 && p.sel[3] <= was + 11);
    in.held = 0; was = p.sel[3]; run(30); CHECK(p.sel[3] == was);
}

/* One sound for what happened, on the frame it did, and none for nothing. */
static unsigned heard;
static unsigned hear(int k)
{
    unsigned char b = (unsigned char)k;
    int i;
    heard = 0;
    in.press = &b; in.presses = k != 0; in.held = (unsigned)k;
    f = ph_step(&p, H, &in, 1 / 60.f); heard |= f->tones; in.presses = 0;
    for (i = 0; i < 20; i++) { if (i == 2) in.held = 0; f = ph_step(&p, H, &in, 1 / 60.f); heard |= f->tones; }
    return heard;
}
static void t_tones(void)
{
    reset(); CHECK(!f->tones && !hear(0) && !hear(PH_DOWN));
    CHECK(hear(PH_UP) == 1u << PH_TONE_OPEN);
    CHECK(!hear(0) && hear(PH_DOWN) == 1u << PH_TONE_MOVE && restarts == 1);
    CHECK(hear(PH_RIGHT) == 1u << PH_TONE_IN && hear(PH_DOWN) == 1u << PH_TONE_MOVE);
    CHECK(hear(PH_RIGHT) == 1u << PH_TONE_NO);              /* GRAFFITI, greyed */
    CHECK(hear(PH_LEFT) == 1u << PH_TONE_BACK && hear(PH_LEFT) == 1u << PH_TONE_SHUT);
    in.track_serial++; in.track = "Funky Dealer"; CHECK(hear(0) == 1u << PH_TONE_SONG);
    hear(PH_UP); in.hit = 1; CHECK(hear(0) == 1u << PH_TONE_SNAP); in.hit = 0; CHECK(!hear(0));
}

/* A long goal goes through whole, for the screen to scroll. */
static void t_goal(void)
{
    static const char g[] = "Tag every spot in the Terminal before the police turn up, then find Combo by the bus station and beat him.";
    reset(); in.goal = g; run(1); CHECK(!strcmp(p.goal, g));
    in.goal = ""; run(1); CHECK(!*p.goal);
}

static void t_peek(void)
{
    int seen = 0, i;
    reset();
    in.track_serial++; in.track = "Funky Dealer";
    for (i = 0; i < 125; i++) { run(1); if (f->drawing == PH_D_PEEK) { seen++; CHECK(shell ? f->screen && !f->outer : f->outer && !f->screen); } CHECK(!ph_is_up(&p)); }
    CHECK(seen == 98 && f->drawing == -1);
    in.track_serial++; run(20); CHECK(f->drawing == PH_D_PEEK); tap(PH_UP); run(10); CHECK(ph_is_up(&p) && f->drawing == PH_D_REST);
    in.track_serial++; run(3); CHECK(ph_is_up(&p) && p.wind_t > 0);
    reset(); in.on = 0; in.track_serial++; run(5); CHECK(f->drawing == -1);
    reset(); in.in_play = 0; in.track_serial++; run(5); in.in_play = 1; run(5); CHECK(f->drawing == -1);    /* loading: not saved up */
    reset(); in.track_serial++; in.track = ""; run(5); CHECK(f->drawing == -1);
}

static void finger(float x0, float y0, float x1, float y1)
{
    int i;
    ph_touch(&p, H, x0, y0, PH_TOUCH_DOWN); run(1);
    for (i = 1; i <= 10; i++) { ph_touch(&p, H, x0 + (x1 - x0) * i / 10, y0 + (y1 - y0) * i / 10, PH_TOUCH_MOVE); run(1); }
    ph_touch(&p, H, x1, y1, PH_TOUCH_UP); run(20);
}

/* What takes Up and Down by touch: the phone's ring, the others' side buttons. */
static void updown(int k) { const float x = shell ? 90 : 0, y = shell ? k == PH_UP ? -150 : -96 : k == PH_UP ? 18 : 52; finger(x, y, x, y); }

static void t_touch(void)
{
    reset(); finger(0, -100, 0, -100); CHECK(f->drawing == -1);             /* shut: nothing to touch */
    open_it(); finger(0, -100, 0, -100); CHECK(p.depth == 1);               /* a tap on standby goes in */
    finger(0, -198 + 20, 0, -198 + 20); CHECK(ph_last_app(&p) == PH_MAP && p.depth == 1);
    finger(0, -198 + 14 + 41 + 10, 0, -198 + 14 + 41 + 10); CHECK(ph_last_app(&p) == PH_MUSIC && p.depth == 1);
    finger(0, -198 + 14 + 21 + 20, 0, -198 + 14 + 21 + 20); CHECK(p.depth == 2);
    finger(0, -198 + 79 + 14 * 2 + 5, 2, -198 + 79 + 14 * 2 + 7); CHECK(p.sel[2] == 2 && p.depth == 2);
    finger(0, -150, 0, -105); CHECK(p.sel[2] == 4);                         /* two rows down */
    finger(0, -105, 5, -130); CHECK(p.sel[2] == 3);
    finger(40, -100, -30, -96); CHECK(p.depth == 1);                        /* across: back, once */
    finger(-30, -100, 40, -100); CHECK(p.depth == 2);
    finger(-40, -30, -40, -30); CHECK(p.depth == 1);                        /* the BACK caption */
    updown(PH_DOWN); CHECK(ph_last_app(&p) == PH_GRAFFITI && p.depth == 1);
    finger(-52, 20, -52, 20); CHECK(p.depth == 0);
    finger(-52, 20, -52, 20); run(12); CHECK(f->drawing == -1);
}

/* The watch and the radio: a new song is on the one screen while it is up, and moves; it goes down the way it came. Turned over
 * from SETUP it changes at once, open as it is, with the same page and pick. */
static void t_watch(void)
{
    static PhLcd was;
    int i, last = 999, k;
    if (!shell) return;
    reset(); in.track_serial++; in.track = "A song with a name too long for it"; run(12); CHECK(f->drawing == PH_D_PEEK);
    was = p.lcd; run(30); CHECK(!same(&was));
    for (i = 0; i < 110 && f->drawing >= 0; i++) { run(1); if (f->drawing != PH_D_PEEK) { CHECK(f->drawing <= last); last = f->drawing; } }
    CHECK(f->drawing == -1);
    reset(); in.shell = 0; open_it(); tap(PH_RIGHT); tap(PH_DOWN); run(8); p.clock_t = 0; run(8); was = p.lcd; k = p.sel[1];
    in.shell = shell; p.clock_t = 0; run(8); CHECK(same(&was) && ph_is_up(&p) && p.depth == 1 && p.sel[1] == k && f->drawing == PH_D_REST);
    /* under each caption, and the speaker's foot and the strap, which are no keys */
    finger(40, 45, 40, 45); CHECK(p.depth == 1); finger(-50, 12, -50, 12); CHECK(p.depth == 0); finger(50, 12, 50, 12); CHECK(p.depth == 1);
    finger(90, -200, 90, -200); CHECK(p.depth == 1 && p.sel[1] == k);
}

/* Up and Down on the first screen: songs on the tape, the zoom on the map. */
static void t_first(void)
{
    static PhLcd at[3], lit;
    unsigned char up2[2] = { PH_UP, PH_UP }, k = PH_DOWN;
    int i;
    reset(); in.press = up2; in.presses = 2; f = ph_step(&p, H, &in, 1 / 60.f); in.presses = 0; in.held = PH_UP; run(90); in.held = 0; run(5);
    CHECK(ph_is_up(&p) && !nexts);                          /* pressed twice, or held, to open: no song change */
    tap(PH_UP); CHECK(nexts == 1 && p.depth == 0);
    tap(PH_DOWN); CHECK(restarts == 1 && !backs);
    CHECK(p.wind_t > 0 && p.wind_back && p.track_t < 20);   /* the tape runs back */
    in.track_serial++; run(1); CHECK(p.wind_back); run(60); CHECK(!p.wind_t && !p.wind_back);
    tap(PH_DOWN); CHECK(restarts == 1 && backs == 1); run(150); tap(PH_DOWN); CHECK(backs == 2);      /* each soon after the last */
    run(200); tap(PH_DOWN); CHECK(restarts == 2 && backs == 2);
    tap(PH_UP); tap(PH_DOWN); CHECK(nexts == 2 && restarts == 3 && backs == 2);     /* the new one, from its start */
    run(200); in.press = &k; in.presses = 1; in.held = PH_DOWN; run(1); in.presses = 0; run(200); in.held = 0; run(5);
    CHECK(restarts == 4 && backs == 2);                     /* held: once */
    /* by touch: once a swipe, on the signs, and the captions beside them as before */
    finger(0, -60, 0, -160); CHECK(nexts == 3 && ph_is_up(&p) && p.depth == 0);
    finger(0, -160, 0, -60); CHECK(restarts == 5);
    finger(-12, -30, -12, -30); CHECK(nexts == 4); finger(12, -30, 12, -30); CHECK(restarts == 6 && p.depth == 0);
    updown(PH_UP); CHECK(nexts == 5); updown(PH_DOWN); CHECK(restarts == 7);
    finger(50, -30, 50, -30); CHECK(p.depth == 1); tap(PH_LEFT); finger(-50, -30, -50, -30); run(12); CHECK(!ph_is_up(&p));
    /* the map */
    reset(); home = 1; map_is = PH_MAPS_READY; open_it(); run(8);
    for (i = 0; i < 3; i++) { zoomed = i - 1; run(8); at[i] = p.lcd; }
    zoomed = 0; p.key_t = 0; run(8); CHECK(same(&at[1]) && memcmp(&at[0], &at[1], sizeof lit) && memcmp(&at[1], &at[2], sizeof lit));
    in.press = up2; in.presses = 1; f = ph_step(&p, H, &in, 1 / 60.f); in.presses = 0; lit = p.lcd; CHECK(zoomed == 1 && !same(&at[2]));
    run(12); CHECK(same(&at[2]) && memcmp(&lit, &p.lcd, sizeof lit));                   /* its sign lights and goes out */
    CHECK(!hear(PH_UP) && zoomed == 1); CHECK(hear(PH_DOWN) == 1u << PH_TONE_MOVE && zoomed == 0);
    tap(PH_DOWN); tap(PH_DOWN); CHECK(zoomed == -1); finger(0, -60, 0, -160); CHECK(zoomed == 0);
    tap(PH_LEFT); run(12); open_it(); CHECK(zoomed == 0 && !nexts && !restarts && !backs);
    map_is = PH_MAPS_NONE; tap(PH_UP); CHECK(nexts == 1);   /* no map of here: the tape, and its keys */
    /* nothing behind them */
    reset(); H = &bare; open_it(); tap(PH_UP); tap(PH_DOWN); CHECK(ph_is_up(&p) && !nexts && !restarts);
}

/* The same half second is the same however it is cut up. */
static void t_rates(void)
{
    static const int fps[] = { 30, 60, 120, 144, 40 };
    int i, k;
    for (i = 0; i < 5; i++) {
        unsigned char up = PH_UP;
        reset(); in.press = &up; in.presses = 1;
        for (k = 0; k < fps[i] / 10 * 2; k++) { f = ph_step(&p, H, &in, 1.f / fps[i]); in.presses = 0; }
        CHECK(f->drawing == PH_D_FLIP5 || f->drawing == PH_D_FLIP6);
        for (k = 0; k < fps[i] / 5; k++) f = ph_step(&p, H, &in, 1.f / fps[i]);
        CHECK(f->drawing == PH_D_REST);
    }
    reset(); open_it(); f = ph_step(&p, H, &in, 40.f); CHECK(f->drawing == PH_D_REST);
    f = ph_step(&p, H, &in, -3.f); CHECK(f->drawing == PH_D_REST);
}

/* Buttons, switches and songs at random, with nothing behind some rows. */
static void t_mash(void)
{
    static const unsigned char keys[4] = { PH_UP, PH_DOWN, PH_LEFT, PH_RIGHT };
    unsigned char b[40];
    int i, k;
    srand(7);
    for (k = 0; k < 2; k++) {
        reset();
        if (k) H = &bare;
        for (i = 0; i < 60000; i++) {
            int r = rand() % 1000;
            in.presses = r < 120 ? 1 : r < 122 ? 40 : 0;
            for (r = 0; r < in.presses; r++) b[r] = keys[rand() % 4];
            in.press = b;
            in.held = in.presses ? b[0] : rand() % 9 ? in.held : (unsigned)rand() % 16;
            if (rand() % 400 == 0) in.track_serial++;
            in.hit = rand() % 900 == 0;
            if (rand() % 700 == 0) in.in_play ^= 1;
            if (!in.in_play && rand() % 20 == 0) in.in_play = 1;
            if (rand() % 500 == 0) own_n = rand() % 200;
            if (rand() % 500 == 0) ready ^= 1;
            if (rand() % 60 == 0) can = rand() % 5 != 0;
            if (rand() % 200 == 0) read_ok ^= 1;
            if (rand() % 100 == 0) designs = rand() % 40;
            if (rand() % 50 == 0) res = rand() % 5;
            if (rand() % 800 == 0) in.shell = rand() % PH_SHELLS;
            if (rand() % 6 == 0) ph_touch(&p, H, (float)(rand() % 240 - 120), (float)(rand() % 400 - 260), rand() % 4);
            f = ph_step(&p, H, &in, (float)(rand() % 40) / 1000);
            checks++;
            if (f->drawing < -1 || f->drawing >= PH_D_COUNT || f->cord < -27 || f->cord > 35
                || p.depth < 0 || p.depth >= PH_DEPTH || p.sel[p.screen[p.depth]] < 0) { fails++; printf("mash %d: broken\n", i); return; }
        }
    }
}

int main(int argc, char **argv)
{
    {
        static const PhMapCam cam = { { 0, 0, -18.4f }, { -1.22f, -.8f, 12.461f }, { -68.714f, 0, 0 } };
        Buf dat, bin;
        stage(&dat, &bin);
        the_map = ph_map_make(dat.p, dat.n, bin.p, bin.n, 2, &cam, NULL);
        free(dat.p); free(bin.p);
        CHECK(the_map != NULL);
        if (!the_map) return 1;
    }
    {
        static uint8_t dxt[1024 * 256];
        int i;
        memset(dxt, 0x7B, sizeof dxt);
        for (i = 0; i < 5; i++) { tags[i] = ph_tag_make(dxt, sizeof dxt, i); CHECK(tags[i] != NULL); }
    }
    shell = argc < 2 || !strcmp(argv[1], "phone") ? PH_SHELL_PHONE : !strcmp(argv[1], "watch") ? PH_SHELL_WATCH : PH_SHELL_RADIO;
    t_open(); t_only_up_opens(); t_lets_go(); t_nav(); t_greyed(); t_skater(); t_map(); t_roboy(); t_grfi(); t_switches(); t_setup_values(); t_column_ends(); t_level_cut(); t_place(); t_hold(); t_peek(); t_tones(); t_goal(); t_touch(); t_first(); t_rates(); t_mash(); t_watch();
    printf("phone_state: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
