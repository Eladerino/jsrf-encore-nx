/* hud_page.h -- the full screens the Deck draws in the game's place: Now
 * Loading, a mission's briefing and the pause pages (port/recomp_manual.c, "Full screens"). Pure,
 * for tests/hud_catch.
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
enum { PAGE_LOAD, PAGE_PAUSE, PAGE_BOOK, PAGE_SKATERS, PAGE_BRIEF, PAGE_KINDS };

/* Now Loading (0x66550). The same picture held behind a message (0x66660)
 * stays the game's: what comes next already runs in front of it. */
#define LOAD_UP     0x98u       /* 1 while it is on show */
#define LOAD_FLAGS  0xA4u
#define LOAD_BLACK  2u          /* a black screen in its place */
#define LOAD_NEED   0xA8u

/* The pause screen's object (CPauseScreen), which every page of it asks. */
#define PAUSE_OBJECT 0x1167u    /* its number among the game's objects, */
#define PAUSE_HOLDER 0x0022FCE0u
#define PAUSE_TABLE  0x98u      /* which start here in their holder */
#define PAUSE_LISTS  0xA0u      /* its lists' state: how many entries, and the row picked */
#define PAUSE_COUNT  0x04u
#define PAUSE_PICK   0x08u
#define PAUSE_ROWS   0xA4u      /* the entries: which it is, and whether it can be picked */
#define PAUSE_ROW    0x20u
#define PAUSE_ROW_ON 0x08u
#define PAUSE_STAGE  0x134u     /* the area you are in: its id */
#define PAUSE_BOTH   0x144u     /* there is a city map to change to */
#define PAUSE_CITY   0x148u     /* the whole city is on show, not the area */
#define PAUSE_OPEN   0x154u     /* for each of 23 places, 1 if you have been */
#define PAUSE_PLACES 23
#define PAUSE_SOULS  0x1B0u     /* how many souls you hold, in all */
#define PAUSE_TAGS   0x1B8u     /* the area's tags, and how many of them are done */
#define PAUSE_DONE   0x1BCu
#define PAUSE_NEED   0x1C0u
#define PAUSE_ROWS_MAX 64u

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
