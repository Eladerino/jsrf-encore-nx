/* dk_phone.c -- the Encore phone's behaviour (see dk_phone.h). */
#include "dk_phone.h"
#include "dk_phone_geom.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum { PHS_SHUT, PHS_PEEK, PHS_OPENING, PHS_OPEN, PHS_SHUTTING, PHS_SNAP };
enum { S_STANDBY, S_MENU, S_MUSIC, S_TRACKS, S_OWN, S_AREAS, S_CHOICES, S_HUD, S_SETUP, S_SIZES, S_DESIGNS, S_MAP, S_SKATERS, S_PLACE, S_LEVEL };
static const char *const k_size[PH_SIZES] = { "SS", "S", "M", "L", "XL" };

/* A run of drawings and how many steps each is held. */
typedef struct { signed char d; unsigned char t; } Run;
static const Run k_peek[] = { { PH_D_RISE0, 2 }, { PH_D_RISE1, 2 }, { PH_D_RISE2, 2 }, { PH_D_RISE3, 2 },
                              { PH_D_PEEK, 98 }, { PH_D_SHUT4, 2 }, { PH_D_SHUT5, 2 }, { -1, 0 } };
/* The watch's and the radio's: up, and down again, square to you all the way. */
static const Run k_peek_one[] = { { PH_D_RISE0, 2 }, { PH_D_RISE1, 2 }, { PH_D_RISE2, 2 }, { PH_D_RISE3, 2 },
                                    { PH_D_PEEK, 98 }, { PH_D_RISE1, 2 }, { PH_D_RISE0, 2 }, { -1, 0 } };
static const Run k_open[] = { { PH_D_FLIP0, 2 }, { PH_D_FLIP1, 2 }, { PH_D_FLIP2, 2 }, { PH_D_FLIP3, 2 },
                              { PH_D_FLIP4, 2 }, { PH_D_FLIP5, 2 }, { PH_D_FLIP6, 3 }, { -1, 0 } };
static const Run k_shut[] = { { PH_D_SHUT0, 2 }, { PH_D_SHUT1, 2 }, { PH_D_SHUT2, 2 }, { PH_D_SHUT3, 2 },
                              { PH_D_SHUT4, 2 }, { PH_D_SHUT5, 2 }, { -1, 0 } };
static const Run k_snap[] = { { PH_D_SHUT1, 2 }, { PH_D_SHUT5, 2 }, { -1, 0 } };

#define PRESS_T 4       /* a pressed row stays white, and the key down */
#define PUSH_T  2       /* one of a push's four steps */
#define GROW_T  2       /* one of the paint's three */
#define WIND_T  34      /* the tape running to a new song */
#define BACK_T  180     /* after a Down on the tape, another goes one song back */
#define HOLD_T  15      /* before Up or Down repeats, then every */
#define REPEAT_T 6
#define NUDGE   3       /* PLACE: phone pixels a press moves it */
#define SAY_T   240     /* how a change of graffiti ended, in the status bar's place */

static const Run *run_of(int state, int shell)
{
    return state == PHS_PEEK ? shell != PH_SHELL_PHONE ? k_peek_one : k_peek : state == PHS_OPENING ? k_open : state == PHS_SHUTTING ? k_shut : k_snap;
}

static void go(Phone *p, int state)
{
    if (state == PHS_OPENING) p->tones |= 1u << PH_TONE_OPEN;
    if (state == PHS_SHUTTING) p->tones |= 1u << PH_TONE_SHUT;
    if (state == PHS_SNAP) p->tones |= 1u << PH_TONE_SNAP;
    if (state == PHS_PEEK) p->tones |= 1u << PH_TONE_SONG;
    p->state = state;
    p->step = p->tick = 0;
    if (state == PHS_SHUTTING || state == PHS_SNAP || state == PHS_SHUT) {
        p->queued = p->press = p->press_t = p->key = p->key_t = p->hold = 0;
        p->push_t = -1;
    }
    if (state == PHS_OPENING) {
        p->depth = 0;
        if (p->grfi != PH_GRFI_WAIT) p->grfi = PH_GRFI_NONE;    /* one still on its way is still on its way */
        p->screen[0] = S_STANDBY;
        p->queued = 0;
        p->push_t = -1;
        p->row_t = 0;
        p->grow_t = 99;
    }
    p->dirty = 1;
}

void ph_init(Phone *p, int last_app)
{
    memset(p, 0, sizeof *p);
    p->push_t = -1;
    p->grow_t = 99;
    p->last_drawing = -1;
    p->f.drawing = -1;
    p->sel[S_MENU] = last_app >= 0 && last_app < PH_APPS ? last_app : PH_MUSIC;
}

int ph_is_up(const Phone *p) { return p->state == PHS_OPENING || p->state == PHS_OPEN; }
void ph_shut(Phone *p) { if (ph_is_up(p)) go(p, PHS_SHUTTING); }
int ph_last_app(const Phone *p) { return p->sel[S_MENU]; }

/* ---- the rows ------------------------------------------------------------------ */

enum { R_NEXT, R_RANDOM, R_TRACKS, R_OWN, R_AREAS, R_FULL, R_PLACE, R_SHUFFLE, R_SW = 100 };
#define ROWS_MAX 16     /* a page's rows, whole: PH_ROWS is only how many show at once */

static const char *sw(const PhHost *h, int s) { return h->sw_text ? h->sw_text(s) : NULL; }

/* The fixed pages' rows, in order, leaving out what this build hasn't got. */
static int page_rows(const PhHost *h, int s, int *id)
{
    static const int hud[] = { PH_SW_HUD, PH_SW_FPS, PH_SW_FPS_MS, PH_SW_DRAWS, PH_SW_TAPE, PH_SW_LOCATION, PH_SW_SOUL };
    static const int set[] = { PH_SW_VOLUME, PH_SW_MUSIC, PH_SW_EFFECTS, PH_SW_CHARACTER, PH_SW_NPC,
                               PH_SW_MUTE, PH_SW_MENU_MUSIC, PH_SW_SOUNDS, PH_SW_HOME, PH_SW_SHELL, PH_SW_COVER, PH_SW_CHARM };
    int n = 0, i;
    if (s == S_MUSIC) {
        if (h->track_next) id[n++] = R_NEXT;
        if (h->track_random) id[n++] = R_RANDOM;
        if (sw(h, PH_SW_SHUFFLE)) id[n++] = R_SW + PH_SW_SHUFFLE;
        if (h->track_shuffle) id[n++] = R_SHUFFLE;
        if (h->tracks) id[n++] = R_TRACKS;
        if (h->own) id[n++] = R_OWN;
        if (h->areas) id[n++] = R_AREAS;
    } else if (s == S_HUD) {
        for (i = 0; i < (int)(sizeof hud / sizeof hud[0]); i++) if (sw(h, hud[i])) id[n++] = R_SW + hud[i];
    } else if (s == S_SETUP) {
        for (i = 0; i < (int)(sizeof set / sizeof set[0]); i++) {
            if (sw(h, set[i])) id[n++] = R_SW + set[i];
            if (set[i] == PH_SW_HOME && h->place && h->place() >= 0) id[n++] = R_PLACE;
        }
        if (h->full_menu) id[n++] = R_FULL;
    }
    return n;
}

static int count(const Phone *p, const PhHost *h, int s)
{
    int id[ROWS_MAX];
    switch (s) {
    case S_MENU:    return PH_APPS;
    case S_TRACKS:  return h->tracks ? h->tracks() : 0;
    case S_OWN:     return h->own ? h->own() : 0;
    case S_AREAS:   return h->areas ? h->areas() : 0;
    case S_CHOICES: return h->choices ? h->choices() : 0;
    case S_SIZES:   return PH_SIZES;
    case S_DESIGNS: return h->grfi_count ? h->grfi_count(p->size) : 0;
    case S_MAP: return 1;
    case S_SKATERS: return h->skaters ? h->skaters() : 0;
    case S_LEVEL:   return h->sw_values ? h->sw_values(p->level_sw) : 0;
    default:        return page_rows(h, s, id);
    }
}

static int maps(const PhHost *h) { return h->map_state && h->map ? h->map_state() : PH_MAPS_NONE; }
static int skater_ready(const PhHost *h) { return h->skaters && h->skater_pick && h->skater_ready && h->skater_ready(); }

static unsigned menu_dim(const PhHost *h)
{
    unsigned d = 0;
    if (maps(h) == PH_MAPS_NONE) d |= 1u << PH_MAP;
    if (!h->grfi_can || !h->grfi_can()) d |= 1u << PH_GRAFFITI;
    if (!skater_ready(h)) d |= 1u << PH_SKATER;
    return d;
}

static int shown(int s) { return s == S_MUSIC ? 6 : s == S_SIZES ? PH_SIZES : s == S_DESIGNS ? PH_DESIGNS : s == S_SKATERS || s == S_SETUP ? 8 : PH_ROWS; }
static int grfi_ready(const PhHost *h) { return h->grfi_can && h->grfi_can() && h->grfi_ready(); }

/* Keep the pick in the list and on the screen. */
static void settle(Phone *p, const PhHost *h, int s)
{
    int n = count(p, h, s), v = shown(s);
    if (p->sel[s] >= n) p->sel[s] = n - 1;
    if (p->sel[s] < 0) p->sel[s] = 0;
    if (p->top[s] > p->sel[s]) p->top[s] = p->sel[s];
    if (p->top[s] < p->sel[s] - v + 1) p->top[s] = p->sel[s] - v + 1;
    if (p->top[s] > n - v) p->top[s] = n - v;
    if (p->top[s] < 0) p->top[s] = 0;
}

/* A design other than the one already on it, and none on its way. */
static int can_pick(const Phone *p, const PhHost *h)
{ return grfi_ready(h) && p->grfi != PH_GRFI_WAIT && p->sel[S_DESIGNS] < count(p, h, S_DESIGNS) && p->sel[S_DESIGNS] != h->grfi_now(p->size); }

static int can_change(const Phone *p, const PhHost *h)
{ return skater_ready(h) && p->sel[S_SKATERS] < count(p, h, S_SKATERS) && p->sel[S_SKATERS] != h->skater_now(); }

/* What Right would do on this screen, for its caption; "" is nothing. */
static const char *caption(const Phone *p, const PhHost *h, int s)
{
    int id[ROWS_MAX], n;
    switch (s) {
    case S_TRACKS: case S_OWN: return count(p, h, s) ? "PLAY" : "";
    case S_AREAS:   return "CHANGE";
    case S_CHOICES: return "SET";
    case S_SIZES:   return grfi_ready(h) ? "DESIGNS" : "";
    case S_DESIGNS: return can_pick(p, h) ? "SET" : "";
    case S_MAP:     return maps(h) != PH_MAPS_READY ? "" : p->map_close ? "WHOLE" : "CLOSER";
    case S_SKATERS: return can_change(p, h) ? "CHANGE" : "";
    case S_LEVEL:   return "SET";
    }
    n = page_rows(h, s, id);
    if (p->sel[s] >= n) return "";
    switch (id[p->sel[s]]) {
    case R_NEXT: case R_RANDOM: case R_SHUFFLE: return "PLAY";
    case R_TRACKS: case R_OWN: case R_AREAS: case R_FULL: case R_PLACE: return "OPEN";
    default: return id[p->sel[s]] >= R_SW && h->sw_values && h->sw_values(id[p->sel[s]] - R_SW) > 0 ? "OPEN" : "CHANGE";
    }
}

/* ---- the pictures ----------------------------------------------------------------- */

static int home_is_map(const PhHost *h) { const char *v = sw(h, PH_SW_HOME); return v && !strcmp(v, "MAP") && maps(h) != PH_MAPS_NONE; }
static int zoom(const PhHost *h) { const int z = h->zoom ? h->zoom() : 0; return z < 0 ? -1 : z > 0; }
static const PhTag *picture(const PhHost *h, int size, int i, int *state)
{
    int none;
    if (!state) state = &none;
    *state = PH_TAG_NONE;
    return h->grfi_tag ? h->grfi_tag(size, i, state) : NULL;
}

/* What GRAFFITI has to say for itself, if anything. */
static const char *grfi_say(const Phone *p, const PhHost *h)
{
    if (p->grfi == PH_GRFI_DONE) return "It's on the walls now";
    if (p->grfi == PH_GRFI_LOAD) return "Save and reload to see it";     /* kept, but the live pictures weren't to be had */
    if (p->grfi == PH_GRFI_LATE) return "No safe moment. Try again.";
    if (p->grfi == PH_GRFI_GONE) return "That one isn't there now.";
    if (!h->grfi_can()) return "Not right now";
    if (p->grfi == PH_GRFI_WAIT) return p->grfi_t > 45 ? "Once you stop spraying" : "Setting it";
    return h->grfi_ready() ? "" : "Reading your designs";
}

static const PhMarks *marks(Phone *p, const PhHost *h) { return h->map_marks && h->map_marks(&p->marks) ? &p->marks : NULL; }

static void draw(Phone *p, const PhHost *h, const PhInfo *in, int s, PhLcd *out)
{
    static const char *const dow[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    static const char *const sw_name[PH_SW_COUNT] = { "HUD", "FRAME RATE", "FRAME TIME", "DRAWS", "TAPE LABEL", "LOCATION",
                                                      "VOLUME", "MUTE", "MENU MUSIC", "COVER", "CHARM",
                                                      "KEY SOUNDS", "SHUFFLE POOL", "HOME",
                                                      "MUSIC", "EFFECTS", "CHARACTER", "NPC", "SOUL INDICATOR", "SHELL" };
    char clock[16], day[16], text[PH_ROWS][80], vtext[PH_ROWS][40], foot[32], title[12], note[24], tags[24];
    PhKeys keys = { p->press == PH_LEFT && p->press_t > 0, p->press == PH_RIGHT && p->press_t > 0 };
    int flash = keys.right, idle = p->clock_t / 4 * 4, i;
    double grow = p->grow_t < GROW_T ? .35 : p->grow_t < GROW_T * 2 ? .8 : 1;
    const char *song = p->wind_t > 0 && p->wind_t / 4 % 2 ? "- - -" : p->track;
    double prog = p->wind_t > 0 && p->wind_back ? p->wind_from * p->wind_t / WIND_T : p->wind_t > 0 ? .35 + .6 * (WIND_T - p->wind_t) / WIND_T : p->track_t / 14400.0;
    int scroll = (int)(p->track_t / 4 * 4 * .35);
    if (prog > .95) prog = .95;
    snprintf(clock, sizeof clock, "%d:%02d", in->hour % 24, in->minute % 60);
    snprintf(day, sizeof day, "%d", in->mday % 100);
    if (s == S_STANDBY) {
        PhStandby a = { 0 };
        a.clock = clock; a.dow = dow[(in->wday % 7 + 7) % 7]; a.day = day;
        a.area = p->area_name; a.goal = p->goal; a.track = p->track;
        if (in->tags_show && in->tags_total > 0) { snprintf(tags, sizeof tags, "%d/%d", in->tags_done, in->tags_total); a.tags = tags; }
        a.reel = p->reel; a.prog = (float)prog; a.scroll = scroll; a.frames = p->row_t; a.keys = keys;
        a.up = p->key == PH_UP && p->key_t > 0; a.down = p->key == PH_DOWN && p->key_t > 0;
        if (home_is_map(h)) {
            a.map = h->map(); a.marks = marks(p, h); a.print = 1;
            a.zoom = zoom(h); a.hint = h->zoom && h->zoom_set ? 1 : 0;
            a.dim = (a.zoom > 0) | (a.zoom < 0) << 1;
        } else a.hint = h->track_next && h->track_restart && h->track_back ? 2 : 0;
        ph_lcd_standby(out, &a);
        return;
    }
    if (s == S_MENU) {
        PhMenu a = { 0 };
        const char *hud = sw(h, PH_SW_HUD);
        a.clock = clock; a.dim = menu_dim(h); a.sel = p->sel[s]; a.tick = idle / 2; a.grow = grow; a.flash = flash; a.keys = keys;
        a.sub[PH_MAP] = a.dim >> PH_MAP & 1 ? "None of this place" : "Where you are";
        a.sub[PH_GRAFFITI] = a.dim >> PH_GRAFFITI & 1 ? "Not right now" : "Your designs";
        a.sub[PH_MUSIC] = p->track_low;
        a.sub[PH_SKATER] = !(a.dim >> PH_SKATER & 1) ? "Change player" : h->garage && h->garage() ? "Ask Roboy" : "Not right now";
        a.sub[PH_HUD] = !hud ? "Counters" : !strcmp(hud, "ON") ? "Shown" : "Hidden";
        a.sub[PH_SETUP] = "Sound, cover, charm";
        ph_lcd_menu(out, &a);
        return;
    }
    if (s == S_MAP) {
        PhMapPage a = { 0 };
        a.clock = clock; a.area = p->area_name; a.right = caption(p, h, s);
        a.map = h->map ? h->map() : NULL; a.marks = marks(p, h);
        a.close = p->map_close; a.frames = p->row_t; a.keys = keys;
        ph_lcd_map(out, &a);
        return;
    }
    if (s == S_PLACE) {
        PhPlacePage a = { 0 };
        a.clock = clock; a.at = h->place ? h->place() : 0; a.touch = p->by_touch; a.shell = p->shell;
        a.keys.left = p->key == PH_LEFT && p->key_t > 0; a.keys.right = p->key == PH_RIGHT && p->key_t > 0;
        ph_lcd_place(out, &a);
        return;
    }
    if (s == S_SIZES) {
        PhSizes a = { 0 };
        const int ok = grfi_ready(h);
        a.clock = clock; a.sel = p->sel[s]; a.grow = grow; a.flash = flash; a.keys = keys;
        a.right = caption(p, h, s); a.say = grfi_say(p, h);
        for (i = 0; i < PH_SIZES; i++) {
            int mine = 0, now = !ok ? -1 : p->grfi == PH_GRFI_WAIT && i == p->size ? p->want : h->grfi_now(i);
            const char *name = now >= 0 ? h->grfi_name(i, now, &mine) : ok ? "Another" : "...";
            ph_text(text[i], sizeof text[i], mine ? "MINE" : name ? name : "", 0);
            a.size[i] = k_size[i];
            a.name[i] = text[i];
            if (now >= 0) a.tag[i] = picture(h, i, now, NULL);
        }
        ph_lcd_sizes(out, &a);
        return;
    }
    if (s == S_DESIGNS) {
        PhDesigns a = { 0 };
        const int n = count(p, h, s);
        int state = PH_TAG_NONE, at, mine, was = 0;
        settle(p, h, s);
        p->yours_y = 999;
        a.clock = clock; a.keys = keys; a.grow = grow; a.flash = flash; a.frames = p->row_t;
        a.right = caption(p, h, s); a.say = grfi_say(p, h);
        snprintf(title, sizeof title, "SIZE %s", k_size[p->size]);
        a.title = title;
        a.now = a.mine = -1;
        a.sel = p->sel[s] - p->top[s];
        a.more_up = p->top[s] > 0;
        a.more_down = p->top[s] + PH_DESIGNS < n;
        if (p->top[s] > 0) h->grfi_name(p->size, p->top[s] - 1, &was);
        for (i = 0; i < PH_DESIGNS && (at = p->top[s] + i) < n; i++) {
            const char *name = h->grfi_name(p->size, at, &mine);
            ph_text(text[i], sizeof text[i], name ? name : "", 0);
            a.row[i] = text[i];
            if (mine && !was) { a.mine = i; p->yours_y = 99 + 11 * i; }
            if (h->grfi_now(p->size) == at) a.now = i;
            was = mine;
        }
        a.rows = i;
        a.none = !grfi_ready(h) ? "" : "No designs this size";
        if (n) {
            snprintf(note, sizeof note, "%d of %d", p->sel[s] + 1, n);
            a.count = note;
            a.tag = picture(h, p->size, p->sel[s], &state);
            a.none = state == PH_TAG_READING ? "Loading" : "No picture of it";
            if (a.tag && n > 1) {               /* the ones either side, while there is time */
                picture(h, p->size, (p->sel[s] + 1) % n, &state);
                if (state != PH_TAG_READING) picture(h, p->size, (p->sel[s] + n - 1) % n, &state);
            }
        }
        ph_lcd_designs(out, &a);
        return;
    }
    if (s == S_LEVEL) {
        PhList a = { 0 };
        const int n = count(p, h, s), v = shown(s), cur = h->sw_at ? h->sw_at(p->level_sw) : -1;
        int at;
        char head[24];
        settle(p, h, s);
        a.clock = clock; a.keys = keys; a.grow = grow; a.flash = flash; a.frames = p->row_t;
        a.right = caption(p, h, s);
        a.sel = p->sel[s] - p->top[s];
        a.more_up = p->top[s] > 0;
        a.more_down = p->top[s] + v < n;
        snprintf(head, sizeof head, "%s", sw_name[p->level_sw]);
        a.title = head;
        for (i = 0; i < v && (at = p->top[s] + i) < n; i++) {
            const char *val = h->sw_value ? h->sw_value(p->level_sw, at) : "";
            ph_text(text[i], sizeof text[i], val ? val : "", 0);
            a.row[i] = text[i];
            a.val[i] = at == cur ? "NOW" : "";
        }
        a.rows = i;
        ph_lcd_list(out, &a);
        return;
    }
    {
        PhList a = { 0 };
        int n = count(p, h, s), id[ROWS_MAX], v = shown(s), at;
        settle(p, h, s);
        a.clock = clock; a.keys = keys; a.grow = grow; a.flash = flash; a.frames = p->row_t;
        a.right = caption(p, h, s);
        a.sel = p->sel[s] - p->top[s];
        a.more_up = p->top[s] > 0;
        a.more_down = p->top[s] + v < n;
        a.title = s == S_MUSIC ? "MUSIC" : s == S_TRACKS ? "TRACKS" : s == S_OWN ? "MY TRACKS" : s == S_AREAS ? "DISTRICTS"
                : s == S_CHOICES ? "PLAYS HERE" : s == S_HUD ? "HUD" : s == S_SKATERS ? "SKATER" : "SETUP";
        if (s == S_MUSIC || s == S_HUD || s == S_SETUP) page_rows(h, s, id);
        for (i = 0; i < v && (at = p->top[s] + i) < n; i++) {
            const char *name = "", *val = "";
            if (s == S_TRACKS) { name = h->track(at); val = h->track_now && h->track_now() == at ? "NOW" : ""; }
            else if (s == S_OWN) name = h->own_name(at);
            else if (s == S_AREAS) { int j = h->area_get(at); name = h->area(at); val = j >= 0 && j < h->choices() ? h->choice(j) : ""; }
            else if (s == S_CHOICES) { name = h->choice(at); val = h->area_get(p->area) == at ? "NOW" : ""; }
            else if (s == S_SKATERS) { name = h->skater(at); val = h->skater_now() == at ? "NOW" : ""; }
            else if (id[at] >= R_SW) { name = sw_name[id[at] - R_SW]; val = sw(h, id[at] - R_SW); }
            else {
                static const char *const nm[] = { "NEXT TRACK", "RANDOM TRACK", "PLAY A TRACK", "CUSTOM TRACKS", "DISTRICTS", "FULL MENU", "PLACE", "SHUFFLE" };
                name = nm[id[at]];
                val = id[at] >= R_TRACKS ? ">" : "";
            }
            ph_text(text[i], sizeof text[i], name ? name : "", 0);
            a.row[i] = text[i];
            if (val && ph_text_width(val) > 58) val = "SET";
            ph_text(vtext[i], sizeof vtext[i], val ? val : "", 0);    /* a copy, like the name: a host's text can be one shared buffer, and the rows are drawn together */
            a.val[i] = vtext[i];
        }
        a.rows = i;
        if (!n) {
            a.rows = 1;
            a.sel = -1;
            a.row[0] = s == S_OWN ? "No tracks of your own yet." : "Nothing here.";
            a.val[0] = "";
            a.dim = 1;
        }
        if (s == S_MUSIC) {
            a.tape = 1; a.track = song; a.reel = p->reel; a.prog = (float)prog;
            a.scroll = p->wind_t > 0 ? 0 : scroll;
        }
        if (s == S_SKATERS && n) {
            a.foot[0] = "The area starts again.";
            a.feet = 1;
        }
        if (s == S_SETUP && h->version) {
            snprintf(foot, sizeof foot, "Encore %.20s", h->version);
            a.foot[0] = foot;
            a.feet = 1;
        }
        ph_lcd_list(out, &a);
    }
}

static int here(const Phone *p) { return p->screen[p->depth]; }

/* ---- what the keys do ---------------------------------------------------------------- */

static void push_to(Phone *p, const PhHost *h, const PhInfo *in, int back)
{
    p->press = p->press_t = 0;
    draw(p, h, in, here(p), &p->to);
    p->push_t = 0;
    p->push_back = back;
    p->grow_t = 99;
    p->row_t = 0;
}

static void enter(Phone *p, const PhHost *h, const PhInfo *in, int s)
{
    if (p->depth + 1 >= PH_DEPTH) return;
    p->from = p->lcd;
    p->screen[++p->depth] = s;
    settle(p, h, s);
    push_to(p, h, in, 0);
    if (s == S_LEVEL) { p->push_t = -1; p->dirty = 1; }   /* the value column cuts in: a slide on every open and set read as a glitch */
}

static void back(Phone *p, const PhHost *h, const PhInfo *in)
{
    if (!p->depth) { go(p, PHS_SHUTTING); return; }
    p->from = p->lcd;
    int was_level = here(p) == S_LEVEL;
    p->depth--;
    push_to(p, h, in, 1);
    if (was_level) { p->push_t = -1; p->dirty = 1; }      /* and cuts back out, the same */
}

/* Right, once the row has flashed. */
static void act(Phone *p, const PhHost *h, const PhInfo *in)
{
    int s = here(p), at = p->sel[s], id[ROWS_MAX], n;
    switch (s) {
    case S_STANDBY: enter(p, h, in, S_MENU); return;
    case S_MENU:
        if (menu_dim(h) >> at & 1) return;
        if (at == PH_SKATER) {
            p->sel[S_SKATERS] = h->skater_now();
            p->top[S_SKATERS] = p->sel[S_SKATERS] - 4;
        }
        if (at == PH_MAP) p->map_close = 0;
        if (at == PH_GRAFFITI) h->grfi_open();
        enter(p, h, in, at == PH_MUSIC ? S_MUSIC : at == PH_GRAFFITI ? S_SIZES : at == PH_HUD ? S_HUD
                      : at == PH_MAP ? S_MAP : at == PH_SKATER ? S_SKATERS : S_SETUP);
        return;
    case S_SIZES:
        p->size = at;
        p->sel[S_DESIGNS] = h->grfi_now(at);
        p->top[S_DESIGNS] = p->sel[S_DESIGNS] - 2;
        enter(p, h, in, S_DESIGNS);
        return;
    case S_DESIGNS:                             /* set, and back to the sizes, where it shows */
        p->want = at;
        p->grfi = PH_GRFI_WAIT;
        p->grfi_t = 0;
        h->grfi_set(p->size, at);
        back(p, h, in);
        return;
    case S_MAP: p->map_close = !p->map_close; return;
    case S_SKATERS: go(p, PHS_SNAP); h->skater_pick(at); return;     /* they skate off: out of their way */
    case S_TRACKS: if (at < count(p, h, s)) h->track_play(at); return;
    case S_OWN:    if (at < count(p, h, s)) h->own_play(at); return;
    case S_AREAS:
        p->area = at;
        p->sel[S_CHOICES] = h->area_get(at);
        p->top[S_CHOICES] = p->sel[S_CHOICES] - 4;
        enter(p, h, in, S_CHOICES);
        return;
    case S_CHOICES: h->area_set(p->area, at); back(p, h, in); return;
    case S_LEVEL:   if (h->sw_set) h->sw_set(p->level_sw, at); back(p, h, in); return;
    }
    n = page_rows(h, s, id);
    if (at >= n) return;
    switch (id[at]) {
    case R_NEXT:   h->track_next(); return;
    case R_RANDOM: h->track_random(); return;
    case R_SHUFFLE: h->track_shuffle(); return;
    case R_TRACKS:
        if (h->track_now && h->track_now() >= 0) p->sel[S_TRACKS] = h->track_now(), p->top[S_TRACKS] = p->sel[S_TRACKS] - 4;
        enter(p, h, in, S_TRACKS);
        return;
    case R_OWN:    enter(p, h, in, S_OWN); return;
    case R_AREAS:  enter(p, h, in, S_AREAS); return;
    case R_PLACE:  enter(p, h, in, S_PLACE); return;
    case R_FULL:   go(p, PHS_SNAP); h->full_menu(); return;
    default:
        if (id[at] >= R_SW && h->sw_values && h->sw_values(id[at] - R_SW) > 0) {
            p->level_sw = id[at] - R_SW;         /* a column of its values, to pick from */
            p->sel[S_LEVEL] = h->sw_at ? h->sw_at(p->level_sw) : 0;
            p->top[S_LEVEL] = p->sel[S_LEVEL] - 4;
            enter(p, h, in, S_LEVEL);
            return;
        }
        if (h->sw_next) h->sw_next(id[at] - R_SW);
        return;
    }
}

static int can_act(const Phone *p, const PhHost *h)
{
    int s = here(p);
    if (s == S_STANDBY) return 1;
    if (s == S_MENU) return !(menu_dim(h) >> p->sel[s] & 1);
    if (s == S_SIZES) return grfi_ready(h);
    if (s == S_DESIGNS) return can_pick(p, h);
    if (s == S_MAP) return maps(h) == PH_MAPS_READY;
    if (s == S_SKATERS) return can_change(p, h);
    return count(p, h, s) > 0;
}

/* Up and Down on the first screen: the map closer or away, or the next song
 * and this one from its start, and soon after that the one before it. */
static void first(Phone *p, const PhHost *h, int d)
{
    if (home_is_map(h)) {
        const int z = zoom(h), to = z - d;
        if (!h->zoom || !h->zoom_set || to < -1 || to > 1) return;
        h->zoom_set(to);
        p->tones |= 1u << PH_TONE_MOVE;
        return;
    }
    if (!h->track_next || !h->track_restart || !h->track_back) return;
    p->tones |= 1u << PH_TONE_MOVE;
    if (d < 0) { p->back_t = p->wind_back = 0; h->track_next(); return; }
    if (p->back_t > 0) h->track_back(); else h->track_restart();
    p->back_t = BACK_T;
    p->wind_from = p->track_t < 14400 * .95 ? (float)(p->track_t / 14400.0) : .95f;
    if (p->wind_from < .3f) p->wind_from = .3f;     /* enough of it to see */
    p->wind_t = WIND_T;
    p->wind_back = 1;
    p->track_t = 0;
}

static void move(Phone *p, const PhHost *h, int d)
{
    int s = here(p), n = count(p, h, s), was = p->sel[s];
    if (s == S_MAP && maps(h) == PH_MAPS_READY && p->map_close != (d < 0)) {
        p->map_close = d < 0;                   /* Up closer, Down away */
        p->tones |= 1u << PH_TONE_MOVE;
        p->dirty = 1;
    }
    if (s == S_STANDBY) { first(p, h, d); return; }
    if (s == S_MAP || n < 1) return;
    if (s == S_LEVEL) {                         /* a column of values stops at its ends: round would put 0 one step past 100 */
        p->sel[s] = was + d < 0 ? 0 : was + d >= n ? n - 1 : was + d;
    } else p->sel[s] = (was + d + n) % n;       /* round the ends */
    settle(p, h, s);
    if (p->sel[s] != was) { p->grow_t = 0; p->row_t = 0; p->tones |= 1u << PH_TONE_MOVE; }
}

/* PLACE: Left and Right move the phone, so Down is what goes back. */
static void place_key(Phone *p, const PhHost *h, const PhInfo *in, int k)
{
    p->key = k;
    p->key_t = PRESS_T;
    p->dirty = 1;
    if (k == PH_DOWN) { p->tones |= 1u << PH_TONE_IN; back(p, h, in); return; }
    if (k == PH_UP) p->settle |= PH_PLACE_RESET;
    else p->slide += k == PH_LEFT ? -NUDGE : NUDGE;
    p->tones |= 1u << PH_TONE_MOVE;
}

static void key(Phone *p, const PhHost *h, const PhInfo *in, int k)
{
    if (here(p) == S_PLACE) { place_key(p, h, in, k); return; }
    if (k == PH_UP || k == PH_DOWN) {
        move(p, h, k == PH_UP ? -1 : 1);
        p->key = k;
        p->key_t = 5;
    } else if (k == PH_LEFT || can_act(p, h)) {
        p->press = p->key = k;
        p->press_t = p->key_t = PRESS_T;
        if (k == PH_RIGHT) p->tones |= 1u << PH_TONE_IN;
        else if (p->depth) p->tones |= 1u << PH_TONE_BACK;      /* from standby it shuts, which has its own */
    } else p->tones |= 1u << PH_TONE_NO;
    p->dirty = 1;
}

/* ---- a finger ------------------------------------------------------------------------- */

static void put(Phone *p, int k)
{
    if (p->state == PHS_OPENING && (k == PH_UP || k == PH_DOWN)) return;     /* as with the pad, below */
    if (ph_is_up(p) && p->queued < (int)sizeof p->queue) p->queue[p->queued++] = (unsigned char)k;
}

static void tap(Phone *p, const PhHost *h, float x, float y)
{
    int s = here(p), row = -1, v;
    if (p->shell != PH_SHELL_PHONE) {           /* two buttons on the right edge; under the screen, each half for the caption over it */
        if (x > 74 && y > -174 && y < -72) { put(p, y < -123 ? PH_UP : PH_DOWN); return; }
        if (y > -10) { if (y < 34) put(p, x < 0 ? PH_LEFT : PH_RIGHT); return; }
    }
    if (y > -10) {                              /* the keys */
        if (x > -28 && x < 28 && y > 10 && y < 64) put(p, y < 30 ? PH_UP : y > 44 || s == S_PLACE ? PH_DOWN : PH_RIGHT);
        else if (y < 64) put(p, x < 0 ? PH_LEFT : PH_RIGHT);
        return;
    }
    if (p->state != PHS_OPEN || p->push_t >= 0 || p->press_t > 0 || x < -76 || x > 76 || y < -198) return;
    y += 198;                                   /* down the screen */
    if (s == S_PLACE) {
        if (y >= 160) put(p, x < 0 ? PH_LEFT : PH_RIGHT);
        else if (y >= PH_PLACE_ROWS) put(p, y < PH_PLACE_ROWS + 15 ? PH_UP : PH_DOWN);
        return;
    }
    if (y >= 160 && s == S_STANDBY && x > -30 && x < 30) { put(p, x < 0 ? PH_UP : PH_DOWN); return; }   /* their signs */
    if (y >= 160 || s == S_STANDBY || s == S_MAP) { put(p, y >= 160 && x < 0 ? PH_LEFT : PH_RIGHT); return; }
    if (s == S_MENU) {
        int i, at = 14;
        for (i = 0; i < PH_APPS; at += i == p->sel[s] ? 41 : 21, i++) if (y >= at) row = i;
    } else if (s == S_DESIGNS) {
        if (y < 97) { put(p, PH_RIGHT); return; }       /* its picture sets it, as its row does */
        v = (int)floorf((y - 99 - (y >= p->yours_y + 10 ? 10 : 0)) / 11);
        if (y >= 99 && (y < p->yours_y || y >= p->yours_y + 10) && v < shown(s)) row = p->top[s] + v;
    } else {
        v = s == S_SIZES ? (int)floorf((y - 33) / 25) : (int)floorf((y - (s == S_MUSIC ? 79 : 33)) / 14);
        if (v >= 0 && v < shown(s)) row = p->top[s] + v;
    }
    if (row < 0 || row >= count(p, h, s)) return;
    if (row == p->sel[s]) { put(p, PH_RIGHT); return; }
    p->sel[s] = row;
    p->grow_t = p->row_t = 0;
    p->tones |= 1u << PH_TONE_MOVE;
    p->dirty = 1;
}

void ph_touch(Phone *p, const PhHost *h, float x, float y, int what)
{
    const float row = 21;
    if (what == PH_TOUCH_DOWN) {
        p->touch = 1; p->touch_moved = 0;
        p->touch_x = x; p->touch_y = y;
        p->by_touch = 1;
        return;
    }
    if (!p->touch) return;
    if (what == PH_TOUCH_MOVE) {
        const float dx = x - p->touch_x;
        float dy = y - p->touch_y;
        int i;
        if (here(p) == S_PLACE && p->state == PHS_OPEN) {
            /* It moves under the finger, which so comes back to where it was on it. */
            if (!p->touch_moved && fabsf(dx) < 4 && fabsf(dy) < 12) return;
            p->touch_moved = 2;
            p->slide += dx;
            return;
        }
        if (p->touch_moved != 2 && fabsf(dy) >= row && fabsf(dy) > fabsf(dx)) {
            for (i = 0; i < (here(p) == S_STANDBY ? 1 : 4) && fabsf(dy) >= row; i++) {       /* a fast one goes several rows */
                put(p, dy < 0 ? PH_UP : PH_DOWN);
                p->touch_y += dy < 0 ? -row : row;
                dy = y - p->touch_y;
            }
            p->touch_x = x;
            p->touch_moved = here(p) == S_STANDBY ? 2 : 1;      /* one zoom or one song a swipe */
        } else if (!p->touch_moved && fabsf(dx) >= row) {
            put(p, dx < 0 ? PH_LEFT : PH_RIGHT);
            p->touch_moved = 2;                 /* once a swipe */
        }
        return;
    }
    p->touch = 0;
    if (what == PH_TOUCH_UP && !p->touch_moved && ph_is_up(p)) tap(p, h, x, y);
}

/* ---- one step ---------------------------------------------------------------------------- */

/* The hinge's moves and the keys set the cassette swinging. Worked out as if
 * it hung on the left; it hangs on the right, so the frame has it turned. */
static void charm(Phone *p, int drawing, int kick_dir)
{
    const PhGeom *g, *q;
    double kick = 0;
    if (drawing < 0) { p->a = p->v = p->b = p->w = 0; return; }
    g = &ph_geom(p->shell)[drawing];
    if (p->last_drawing >= 0) {
        q = &ph_geom(p->shell)[p->last_drawing];
        kick = -(g->lid - q->lid) * .10 + (g->hinge - q->hinge) * .16;
    }
    kick -= kick_dir * 1.6;
    p->v += kick - .045 * (p->a - 6) - .055 * p->v;
    p->a += p->v;
    p->w += (p->a - p->b) * .10 - .09 * p->w;
    p->b += p->w;
    p->a = p->a < -34 ? -34 : p->a > 26 ? 26 : p->a;
    p->b = p->b < -42 ? -42 : p->b > 36 ? 36 : p->b;
}

static void one_step(Phone *p, const PhHost *h, const PhInfo *in)
{
    int kick = 0, d = -1, lit;

    p->clock_t = (p->clock_t + 1) & 0x3FFFFFFF;
    if (p->track_t < 0x3FFFFFFF) p->track_t++;
    if (p->back_t > 0) p->back_t--;
    if (p->wind_t > 0 && --p->wind_t == 0) p->wind_back = 0;
    p->reel += p->wind_t > 0 ? p->wind_back ? -.55f : .55f : .045f;
    if (p->reel > 62.83185f) p->reel -= 62.83185f;
    if (p->reel < 0) p->reel += 62.83185f;
    p->row_t++;
    if (p->grow_t < 99) p->grow_t++;

    /* The game's business comes first, and the phone lets go at once. */
    if (!in->on || !in->in_play || in->hit) {
        if (p->state == PHS_OPEN || (p->state == PHS_OPENING && p->step > 2)) go(p, PHS_SNAP);
        else if (p->state == PHS_OPENING || (p->state == PHS_PEEK && !in->hit)) go(p, PHS_SHUT);
    }

    /* A change on its way: the game says when it is on. */
    if (p->grfi == PH_GRFI_WAIT && h->grfi_result) {
        const int r = h->grfi_result();
        if (r != PH_GRFI_WAIT) {
            p->grfi = r;
            p->grfi_t = SAY_T;
            p->dirty = 1;
            if (r == PH_GRFI_DONE || r == PH_GRFI_LOAD) h->grfi_fresh();
        } else if (p->grfi_t < SAY_T) p->grfi_t++;
    } else if (p->grfi_t > 0 && --p->grfi_t == 0) { p->grfi = PH_GRFI_NONE; p->dirty = 1; }

    if (p->state == PHS_OPEN) {
        if (p->push_t >= 0) {
            if (++p->push_t >= PUSH_T * 4) p->push_t = -1;
        } else if (p->press_t > 0) {
            if (p->press_t == PRESS_T) kick = p->press == PH_RIGHT ? 1 : -1;
            if (--p->press_t == 0) {
                int k = p->press;
                p->press = 0;
                p->dirty = 1;
                if (k == PH_LEFT) back(p, h, in);
                else act(p, h, in);
            }
        } else if (p->queued) {
            int k = p->queue[0];
            memmove(p->queue, p->queue + 1, sizeof p->queue - 1);
            p->queued--;
            key(p, h, in, k);
        } else if (here(p) == S_PLACE && (p->held == PH_LEFT || p->held == PH_RIGHT)) {
            if (++p->hold >= HOLD_T) {          /* on its way, and faster the longer */
                const float v = 1 + (p->hold - HOLD_T) / 20.0f;
                p->slide += (p->held == PH_LEFT ? -1 : 1) * (v > 4 ? 4 : v);
                p->key = (int)p->held;
                p->key_t = 2;
            }
        } else if ((p->held == PH_UP || p->held == PH_DOWN) && here(p) != S_STANDBY && here(p) != S_PLACE) {     /* there, a press each */
            if (++p->hold >= HOLD_T && (p->hold - HOLD_T) % REPEAT_T == 0) key(p, h, in, (int)p->held);
        } else p->hold = 0;
        if (p->key_t > 0) p->key_t--;
    }

    switch (p->state) {
    case PHS_OPEN: d = PH_D_REST; break;
    case PHS_SHUT: break;
    default: {
        const Run *r = run_of(p->state, p->shell);
        if (++p->tick > r[p->step].t) { p->tick = 1; p->step++; }
        if (r[p->step].d < 0) {
            if (p->state == PHS_OPENING) { go(p, PHS_OPEN); d = PH_D_REST; }
            else go(p, PHS_SHUT);
        } else d = r[p->step].d;
    }
    }

    charm(p, d, kick);
    p->last_drawing = d;
    if (p->clock_t % 2 == 0) { p->f.cord = (float)-p->a; p->f.charm = (float)-p->b; }
    lit = p->state == PHS_OPEN && p->key_t > 0 ? p->key : 0;
    p->f.drawing = d;
    p->f.key = lit;
}

/* ---- a frame -------------------------------------------------------------------------------- */

static void note_info(Phone *p, const PhInfo *in)
{
    char a[sizeof p->goal];
    if (!p->track_seen || in->track_serial != p->track_serial) {
        const int first = !p->track_seen;
        p->track_seen = 1;
        p->track_serial = in->track_serial;
        p->track_t = 0;
        ph_text(p->track, sizeof p->track, in->track ? in->track : "", 1);
        ph_text(p->track_low, sizeof p->track_low, in->track ? in->track : "", 0);
        p->dirty = 1;
        if (!first && in->track && *in->track) {
            if (p->state == PHS_OPEN && !(p->wind_t > 0 && p->wind_back)) p->wind_t = WIND_T;
            else if (p->state == PHS_SHUT && in->on && in->in_play && !in->hit) go(p, PHS_PEEK);
        }
    }
    ph_text(a, sizeof p->area_name, in->area ? in->area : "", 1);
    if (strcmp(a, p->area_name)) { memcpy(p->area_name, a, sizeof p->area_name); p->dirty = 1; }
    ph_text(a, sizeof p->goal, in->goal ? in->goal : "", 0);
    if (strcmp(a, p->goal)) { memcpy(p->goal, a, sizeof p->goal); p->dirty = 1; }
}

/* What a new song shows on the shut phone, and on the others. */
static const char *song_line(const Phone *p) { return *p->track ? p->track : *p->area_name ? p->area_name : "ENCORE"; }

const PhFrame *ph_step(Phone *p, const PhHost *h, const PhInfo *in, float dt)
{
    int i, n, was_state = p->state, was_step = p->step;

    if (p->shell != in->shell) { p->shell = in->shell; p->dirty = 1; }
    note_info(p, in);
    p->held = in->held & 15u;
    for (i = 0; i < in->presses; i++) {
        int k = in->press[i];
        p->by_touch = 0;
        if (!in->on || !in->in_play) break;
        if (p->state == PHS_SHUT || p->state == PHS_PEEK) {
            if (k == PH_UP && !in->hit) go(p, PHS_OPENING);
        } else if (p->state == PHS_OPENING) {
            if (k == PH_UP || k == PH_DOWN) continue;       /* a second Up to open it is no song change */
            p->queue[0] = (unsigned char)k;     /* the last one waits for standby */
            p->queued = 1;
        } else if (p->state == PHS_OPEN && p->queued < (int)sizeof p->queue) {
            p->queue[p->queued++] = (unsigned char)k;
            p->hold = 0;
        }
    }

    /* Whole steps at 60 a second; a long stall is not caught up on. */
    if (dt < 0) dt = 0;
    if (dt > .1f) dt = .1f;
    p->acc += dt * 60;
    n = (int)(p->acc + .02f);
    p->acc -= (float)n;
    if (p->acc < 0) p->acc = 0;
    for (i = 0; i < n; i++) one_step(p, h, in);
    if (p->state == PHS_OPENING && home_is_map(h)) h->map();    /* so it is there with the light */

    /* The displays, only when they have something new. A 2002 screen moves
     * on fifteen times a second; a press shows at once. */
    p->f.tones = p->tones;
    p->tones = 0;
    /* PLACE: gone from by any road, it is kept where it is. */
    i = p->state == PHS_OPEN && here(p) == S_PLACE;
    p->f.slide = i ? p->slide : 0;
    p->f.settle = p->settle | (p->placing && !i ? PH_PLACE_KEEP : 0);
    p->slide = 0;
    p->settle = 0;
    p->placing = i;
    p->f.screen = p->f.outer = 0;
    if (p->f.drawing < 0) return &p->f;
    {
        const PhGeom *g = &ph_geom(p->shell)[p->f.drawing];
        p->f.screen = g->screen;
        p->f.outer = g->outer;
        if (p->state != was_state || p->step != was_step) p->dirty = 1;
        if (g->screen && n) {
            int busy = p->push_t >= 0 || p->press_t > 0 || p->grow_t < GROW_T * 2 + 2 || p->wind_t > 0;
            if (p->dirty || busy || p->clock_t / 4 != (p->clock_t - n) / 4) {
                if (p->state == PHS_OPENING) {
                    if (p->f.drawing <= PH_D_FLIP3) ph_lcd_dark(&p->lcd);
                    else if (p->f.drawing == PH_D_FLIP4) ph_lcd_flash(&p->lcd);
                    else ph_lcd_bars(&p->lcd);
                } else if (p->state == PHS_PEEK) {      /* the watch and the radio: they have no outer display */
                    char clock[16];
                    snprintf(clock, sizeof clock, "%d:%02d", in->hour % 24, in->minute % 60);
                    ph_lcd_peek(&p->lcd, clock, song_line(p), (int)(p->track_t * .75));
                } else if (p->state != PHS_OPEN) ph_lcd_dark(&p->lcd);
                else if (p->push_t >= 0) ph_lcd_push(&p->lcd, &p->from, &p->to, p->push_t / PUSH_T, p->push_back);
                else draw(p, h, in, here(p), &p->lcd);
                p->f.screen_serial++;
                p->dirty = 0;
            }
        }
        if (g->outer && n && (p->dirty || p->clock_t / 4 != (p->clock_t - n) / 4)) {
            char clock[16];
            snprintf(clock, sizeof clock, "%d:%02d", in->hour % 24, in->minute % 60);
            ph_lcd_outer(&p->out, clock, song_line(p), (int)(p->track_t * .75), p->state == PHS_PEEK && p->clock_t / 12 % 2 == 0);
            p->f.outer_serial++;
            p->dirty = 0;
        }
    }
    return &p->f;
}
