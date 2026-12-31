/* hud_page.h -- the full screens the Deck draws in the game's place, Now
 * Loading and the pause page (port/recomp_manual.c, "Full screens"). Pure,
 * for tests/hud_catch.
 *
 * The game runs both as it always has: what loads, what is picked, what a
 * button does. Encore only leaves their pictures out and shows what they
 * hold. Where they keep it comes from ReJet's notes (NOTICE); the code and
 * the pages are Encore's own. */
#ifndef JSRF_HUD_PAGE_H
#define JSRF_HUD_PAGE_H

#include <stdint.h>

/* Now Loading (0x66550). The same picture held behind a message (0x66660)
 * stays the game's: what comes next already runs in front of it. */
#define LOAD_UP     0x98u       /* 1 while it is on show */
#define LOAD_FLAGS  0xA4u
#define LOAD_BLACK  2u          /* a black screen in its place */
#define LOAD_NEED   0xA8u

/* The map object, which the pause page is made of. */
#define PAUSE_OBJECT 0x1167u    /* its number among the game's objects, */
#define PAUSE_HOLDER 0x0022FCE0u
#define PAUSE_TABLE  0x98u      /* which start here in their holder */
#define PAUSE_LISTS  0xA0u      /* its lists' state: how many entries, and the row picked */
#define PAUSE_COUNT  0x04u
#define PAUSE_PICK   0x08u
#define PAUSE_ROWS   0xA4u      /* the entries: which it is, and whether it can be picked */
#define PAUSE_ROW    0x20u
#define PAUSE_ROW_ON 0x08u
#define PAUSE_CITY   0x148u     /* the whole city is on show, not the area */
#define PAUSE_NEED   0x14Cu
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
