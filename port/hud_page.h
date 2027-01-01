/* hud_page.h -- the full screens the Deck draws in the game's place: Now
 * Loading, a mission's briefing, the pause pages and the Garage's
 * (port/recomp_manual.c, "Full screens"). Pure, for tests/hud_catch.
 *
 * The game runs both as it always has: what loads, what is picked, what a
 * button does. Encore only leaves their pictures out and shows what they
 * hold. Where they keep it comes from ReJet's notes and from Jet2Decomp
 * (NOTICE), which has the US disc's own; the code and the pages are Encore's.
 *
 * The game draws nothing of the street while it is paused, only a flat
 * colour, so a page of ours brings its own background. */
#ifndef JSRF_HUD_PAGE_H
#define JSRF_HUD_PAGE_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The pages, in the order the overlay tells of them. */
enum { PAGE_LOAD, PAGE_PAUSE, PAGE_BOOK, PAGE_SKATERS, PAGE_BRIEF, PAGE_GARAGE, PAGE_KINDS };

/* Now Loading (0x66550). The same picture held behind a message (0x66660)
 * stays the game's: what comes next already runs in front of it. */
#define LOAD_UP     0x98u       /* 1 while it is on show */
#define LOAD_FLAGS  0xA4u
#define LOAD_BLACK  2u          /* a black screen in its place */
#define LOAD_NEED   0xA8u

/* The game's objects by their numbers: their holder, and where they start in it. */
#define OBJECT_HOLDER 0x0022FCE0u
#define OBJECT_TABLE  0x98u

/* The pause screen's object (CPauseScreen), which every page of it asks. */
#define PAUSE_OBJECT 0x1167u    /* its number */
#define PAUSE_LISTS  0xA0u      /* its lists' state: how many entries, and the row picked */
#define PAUSE_COUNT  0x04u
#define PAUSE_PICK   0x08u
#define PAUSE_ROWS   0xA4u      /* the entries: which it is, and whether it can be picked */
#define PAUSE_ROW    0x20u
#define PAUSE_ROW_ON 0x08u
#define PAUSE_STAGE  0x134u     /* the area you are in: its id */
#define PAUSE_BOTH   0x144u     /* there is a city map to change to */
#define PAUSE_CITY   0x148u     /* the whole city is on show, not the area */
#define PAUSE_NEED   0x14Cu
#define PAUSE_ROWS_MAX 64u

/* The page's own draws: the pictures of the street's (0x1129E0) and of a
 * mission's or a race's (0x1133A0), each a model's address, and each left out
 * by the game where it is 0. These are the ones left out on a page of ours:
 * the band across the top, the corners, the choices' signs at the right, the
 * buttons and the stick. The ground with its grid, the soul with how many
 * there are and the area's own counts stay. */
#define PAUSE_PICS 11
static const uint8_t k_pause_out[2][PAUSE_PICS] = {
    { 0x44, 0x48, 0x4C, 0x50, 0x58, 0x5C, 0x64, 0x70, 0x80, 0x84, 0x90 },
    { 0x44, 0x48, 0x4C, 0x50, 0x58, 0x5C, 0x6C, 0x78 },
};
#define PAUSE_DRAW_NEED 0x94u

/* The map's place: an area's (0x114A80) and the city's (0x1137B0) both stand
 * at a point before an eye some way back from the middle, and turn about it.
 * The game fits them between its own signs; on a page of ours they go to the
 * middle of the plate's opening, as large as it takes. */
#define PAUSE_MAP_AT    0x13Cu
#define PAUSE_MAP_EYE   0x154u
#define PAUSE_CITY_AT   0x1D8u
#define PAUSE_CITY_EYE  0x1F0u
#define PAUSE_MAP_NEED  0x208u
#define PAUSE_LENS      417.03f     /* 320 over the tangent of half of its 75 degrees */
/* Two areas' don't turn by the stick: Dogenzaka Hill's and the sewer's floor. */
static inline int pause_turns(int city, int here) { return !city && here >= 0 && here != 2 && here != 7; }
/* A point at, moved for a picture w wide to its 480 high; eye is the eye's z.
 * 0 when it holds no such thing, with at as it was. */
#define PAUSE_MAP_X   141.0f        /* the opening's middle, from the picture's, */
#define PAUSE_MAP_Y   216.5f        /* and down from its top: as hk_draw_pause has it */
#define PAUSE_MAP_SIDES 336.0f      /* what of the picture's width is not the opening's */
#define PAUSE_MAP_HIGH  339.0f
static inline int pause_map_put(float at[3], float eye, float w)
{
    const float deep = at[2] - eye, wide = (w - PAUSE_MAP_SIDES) / 430.0f, high = PAUSE_MAP_HIGH / 358.0f;    /* what the game's takes up */
    const float k = wide < high ? wide : high, far = deep / k;
    if (!(deep > 5 && deep < 500) || !(k > 0.3f) || !(at[0] > -500 && at[0] < 500 && at[1] > -500 && at[1] < 500)) return 0;
    at[0] += (PAUSE_MAP_X * far + 28.0f * deep) / PAUSE_LENS;       /* the game's stands about 28 left of the middle */
    at[1] += ((240.0f - PAUSE_MAP_Y) * far + 16.0f * deep) / PAUSE_LENS;    /* and 16 under it */
    at[2] = eye + far;
    return 1;
}

/* A row, by the game's number for it: HK_PAUSE_ in dk_hudkit.h. */
enum { PAUSE_SKATER, PAUSE_SAVE, PAUSE_NOTEBOOK, PAUSE_BACK, PAUSE_AGAIN, PAUSE_KINDS };
#define PAUSE_SHOWN 4           /* the most rows a page has */

/* The rows of the street's pause, or of a mission's or a race's. */
static inline int pause_rows(int mission, uint8_t id[PAUSE_SHOWN])
{
    int i;
    if (mission) { id[0] = PAUSE_BACK; id[1] = PAUSE_AGAIN; return 2; }
    for (i = 0; i < PAUSE_SHOWN; i++) id[i] = (uint8_t)i;
    return PAUSE_SHOWN;
}

/* The notebook's page (0x115030): one area's challenges. */
#define BOOK_AREA    0xE4u
#define BOOK_FLAGS   0xE8u
#define BOOK_NEED    0xECu
#define BOOK_AREAS   14
#define BOOK_LINES   6
#define BOOK_TEXTS   0x0022220Cu    /* five languages' tables, of six pointers an area */
#define BOOK_ENGLISH 4u
#define BOOK_ALL     0x80000000u    /* the five after the first are known too */
#define BOOK_TEXT    72
/* Whether line i is done. */
static inline int book_done(uint32_t flags, int i) { return (flags >> (i ? 31 - i : 25) & 1u) != 0; }

/* One of its lines as the Deck's letters have it: -1 for one with something in
 * it that they haven't. The game's English lines quote three signs of its
 * world in Japanese, which are put in English here. */
static inline int book_text(const uint8_t *src, char *out, size_t cap)
{
    static const struct { const char *sign, *is; } k[] = {
        { "\x81\x63", "..." }, { "\x8F\xE6", "BOARD" }, { "\x82\xBE\x82\xE9\x82\xDC\x8F\xA4\x93X\x8AX", "DARUMA SHOPPING STREET" },
        { "\x93\x8C\x93\xEC\x90\xBC\x96k\x93\x8C", "EAST SOUTH WEST NORTH EAST" }, { "->", " > " } };
    size_t n = 0, i, w;
    const size_t digits = strspn((const char *)src, "0123456789");
    if (digits && !src[digits]) {                   /* a number alone is points to score */
        for (i = 0; i < digits; i++) {
            if (n + 12 >= cap) return -1;
            if (i && (digits - i) % 3 == 0) out[n++] = ',';
            out[n++] = (char)src[i];
        }
        memcpy(out + n, " POINTS", 8);
        return (int)n + 7;
    }
    while (*src) {
        const char *put = NULL;
        char one[2] = { 0, 0 };
        for (i = 0; i < sizeof k / sizeof k[0] && !put; i++) {
            w = strlen(k[i].sign);
            if (!strncmp((const char *)src, k[i].sign, w)) { put = k[i].is; src += w; }
        }
        if (!put) {
            char c = (char)*src;
            if (*src >= 0x7F || (*src < ' ') || strchr("$*<=@[]\\^_`{|}~", c)) return -1;
            src++;
            /* an x that counts ("x 10") is the kit's small one */
            if (c >= 'a' && c <= 'z' && !(c == 'x' && (!n || out[n - 1] == ' ') && *src == ' ')) c -= 32;
            one[0] = c;
            put = one;
        }
        for (; *put; put++) {
            if (*put == ' ' && (!n || out[n - 1] == ' ')) continue;
            if (n + 1 >= cap) return -1;
            out[n++] = *put;
        }
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    return (int)n;
}

/* The page of skaters (0x115A40): its rows are the pause screen's second
 * list, 24 of them, four across. */
#define SKATER_ROWS  0xA8u
#define SKATER_PICK  0x18u      /* in the lists' state */
#define SKATER_SLOTS 24
#define SKATER_NOW   0x0Cu      /* in a row: this one is you */

/* The window at the start of a mission (CMissionStartWindow, 0x111320): it
 * waits for a press, and may ask whether you are ready over that. */
#define BRIEF_STATE    0x7Cu
#define BRIEF_WAITS    1u           /* for A or START; 0 as it comes, 2 it asks, 3 a controller is missing */
#define BRIEF_LEAVES   4u
#define BRIEF_FILE     0x94u        /* the area's id, in two halves */
#define BRIEF_MODEL    0x98u
#define BRIEF_MISSION  0xA0u        /* what the mission says of itself: */
#define BRIEF_NEED     0xA4u
#define MISSION_KIND   0x00u
#define MISSION_LINE   0x04u        /* what to do, 0 for nothing */
#define MISSION_THINGS 0x08u        /* and what is on its map: how many, each what it is and where */
#define MISSION_LIST   0x0Cu
#define MISSION_NEED   0x14u
#define MISSION_THING  0x10u
#define MISSION_KINDS  13
/* Its map (CMissionMap, 0x112470), with the way round if it has one. */
#define BRIEF_STAGE    0x164u
#define BRIEF_HAS_WAY  0x170u
#define BRIEF_WAY_N    0x178u
#define BRIEF_WAY      0x180u
#define BRIEF_MAP_NEED 0x188u
#define BRIEF_WAY_MAX   64
#define BRIEF_THING_MAX 64

/* The Garage's menu (CRoboyMenuFull), which each of its pages asks: Encore's
 * page for each, by the draw that is the game's. Saving is a page of the
 * game's own, and so are the skaters and the graffiti. */
#define GARAGE_OBJECT 0x128Au
#define GARAGE_ITEMS  0xB4u     /* its pages' lists, by the game's number for the page */
#define GARAGE_NEED   0x17Cu
#define GARAGE_ITEM   0x10u     /* an entry: */
#define GARAGE_ID     0x00u
#define GARAGE_ON     0x08u     /* it can be picked */
#define GARAGE_VALUE  0x0Cu
#define GARAGE_PICK   0x48u     /* in every page but the stages' */
#define GARAGE_VALUES 0x50u     /* the settings': rumble, then two volumes, 0 to 1 */
#define GARAGE_PLAYS  0x54u     /* the songs': the one that plays */
#define GARAGE_RUN    0x44u     /* the stages': which kind of test run, */
#define GARAGE_STAGE  0x4Cu     /* and which of them is picked */
#define GARAGE_PAGE_NEED 0x5Cu
/* Encore's numbers for them: HK_GARAGE_ in dk_hudkit.h. */
enum { GARAGE_MAIN, GARAGE_SYSTEM, GARAGE_SETTINGS, GARAGE_LESSONS, GARAGE_SONGS, GARAGE_RUNS, GARAGE_STAGES, GARAGE_PAGES };
#define GARAGE_LIST_MAX 30      /* the most a page has: its songs */
#define GARAGE_TEXT  64
/* The words the pages show, in five languages' tables like the notebook's
 * but for the songs', which are in one. */
#define GARAGE_HINTS   0x00225618u
#define GARAGE_SAVES   0x00225B04u
#define GARAGE_LEARNS  0x002258FCu
#define GARAGE_TITLES  0x002254B0u
#define GARAGE_CREDITS 0x00225528u
#define GARAGE_TESTS   0x0022567Cu
#define GARAGE_PLACES  0x0021BA68u
#define GARAGE_PLACE_N 14
#define GARAGE_WHO     0x0021BC60u     /* the skaters', by the game's number for each, not their picture's */
#define GARAGE_WHO_N   24
#define GARAGE_RANKS   0x0021C624u
#define GARAGE_RANK_N  6
/* A stage's best five, each an object of its own (0x11EDE0). */
#define BEST_STAGE   0x48u      /* the stage's id, as its entry has it */
#define BEST_ROW     0x4Cu
#define BEST_RUN     0x50u      /* the kind of test run: 1, points; the others, a time */
#define BEST_WHO     0x58u
#define BEST_POINTS  0x5Cu
#define BEST_POINT_RANK 0x60u
#define BEST_TIME_RANK  0x64u
#define BEST_MIN     0x70u
#define BEST_SEC     0x74u
#define BEST_HUND    0x78u
#define BEST_NEED    0x7Cu
#define BEST_ROWS    5

/* Which of the game's lists each of ours is, and how many it has: the test
 * runs' stages are four, from 8 on. 0 for the settings, which are in the page. */
static inline int garage_list(int page, int run, int *count)
{
    static const uint8_t list[GARAGE_PAGES] = { 0, 1, 13, 3, 5, 6, 8 }, n[GARAGE_PAGES] = { 6, 2, 3, 13, 30, 4, 0 }, stages[4] = { 13, 13, 6, 7 };
    *count = page == GARAGE_STAGES ? stages[run & 3] : n[page];
    return list[page] + (page == GARAGE_STAGES ? run & 3 : 0);
}

/* On the pages that the game has in a row, only left and right move the pick;
 * ours has them one under the other, so there up and down do it too. What the
 * pad says becomes that: the direction bits of its buttons, and its stick. */
#define GARAGE_UP    1u
#define GARAGE_DOWN  2u
#define GARAGE_LEFT  4u
#define GARAGE_RIGHT 8u
static inline int garage_in_row(int page) { return page == GARAGE_MAIN || page == GARAGE_SYSTEM || page == GARAGE_LESSONS || page == GARAGE_RUNS; }
static inline void garage_turn(uint16_t *buttons, int16_t *lx, int16_t *ly)
{
    const int x = *lx < 0 ? -*lx : *lx, y = *ly < 0 ? -*ly : *ly;
    if (*buttons & (GARAGE_UP | GARAGE_DOWN) && !(*buttons & (GARAGE_LEFT | GARAGE_RIGHT)))
        *buttons |= *buttons & GARAGE_UP ? GARAGE_LEFT : GARAGE_RIGHT;
    *buttons &= (uint16_t)~(GARAGE_UP | GARAGE_DOWN);
    if (y > x) *lx = (int16_t)(*ly > 0 ? -*ly : *ly < -32767 ? 32767 : -*ly);       /* up is the one before */
    *ly = 0;
}

/* Whether a page last drawn at `at`, when the overlay had shown `then`
 * pictures, is still up at now with `shown` of them. By pictures, so one
 * doesn't hang over the screen after it, nor go while the game takes its
 * time over the next. */
static inline int page_up(double at, unsigned then, double now, unsigned shown)
{
    const unsigned past = shown - then;
    return at > 0 && past <= (now - at < 0.1 ? 3u : 1u);
}

#endif
