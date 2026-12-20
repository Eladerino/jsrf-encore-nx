/* Draw distance: the DRAW DISTANCE setting's pieces that need no guest
 * code, so the host test (tests/draw_distance) can drive them. The hook
 * itself, the wrapper of the zone picker sub_0006A970, is in
 * recomp_manual.c.
 *
 * What this version does: NEARBY and FAR widen the range at which items
 * (spray cans and the like) fade in, by rewriting the game's three item
 * fade constants while the setting is on. ORIGINAL leaves them as the
 * game has them. The other half, adding the nearest zones' scenery after
 * the game's own zone pick, is not here yet: the zone records' layout is
 * still to be read from this port's own generated code, and until then
 * the wrapper only watches what the pick changes (the log below), so the
 * flight can confirm where it writes.
 *
 * The addresses (the picker, its object, the fade constants and their
 * values) are ReJet's research, by Rossybergg; the code is this
 * project's own. */
#ifndef JSRF_DRAW_DISTANCE_H
#define JSRF_DRAW_DISTANCE_H

#include <stdint.h>

/* 0 ORIGINAL (the game's own), 1 NEARBY, 2 FAR. */
enum { DRAWDIST_ORIGINAL, DRAWDIST_NEARBY, DRAWDIST_FAR, DRAWDIST_LEVELS };

/* An options.txt or environment value: 0, 1 or 2, or the choice's name in
 * any case. Anything else is ORIGINAL, so a typo never costs frame rate. */
int drawdist_level_parse(const char *s);
const char *drawdist_level_name(int level);

/* How many of the nearest zones a setting is meant to add: 0, 3 or 6.
 * Logged for now; the zone half will use it. */
int drawdist_zones_for(int level);

/* The item fade as three floats, in the game's order: the fade's scale,
 * where the fade starts and where items stop showing (the game's own are
 * 0.02, 450 and 500, which is 1 / (500 - 450): a fade over the last
 * tenth). Each setting keeps that shape and only moves the end. */
struct drawdist_range { float scale, start, end; };
void drawdist_range_for(int level, struct drawdist_range *out);

/* One step towards the setting's range, on the three floats at guest (in
 * guest memory, at the constants' address). They are rewritten only when
 * they read, bit for bit, as one of the three ranges this file makes, the
 * game's own included, so a wrong address or a different disc never gets
 * written over. *have is set to the level they now hold, or -1 when
 * they hold something else. */
enum { DRAWDIST_RANGE_KEPT, DRAWDIST_RANGE_WROTE, DRAWDIST_RANGE_FOREIGN };
int drawdist_range_step(uint8_t *guest, int level, int *have);

/* The flight's watch on the picker: which bytes of its object a pick
 * changed, over a window of picks. A field the pick writes on every call
 * (a counter, a time) changes on nearly every pick; a zone's output
 * changes only when the camera crosses into another zone. */
#define DRAWDIST_WATCH_BYTES 0x100u
#define DRAWDIST_WATCH_TOP   8
struct drawdist_watch {
    unsigned picks, changed_picks;
    uint16_t changes[DRAWDIST_WATCH_BYTES];
};
void drawdist_watch_reset(struct drawdist_watch *w);
/* before and after are n bytes of the object (n at most
 * DRAWDIST_WATCH_BYTES, less when the object sits at the end of RAM). */
void drawdist_watch_pick(struct drawdist_watch *w, const uint8_t *before, const uint8_t *after,
                         unsigned n);
/* The k offsets that changed most often, most first, a tie to the lower
 * offset; returns how many changed at all (at most k). */
int drawdist_watch_top(const struct drawdist_watch *w, int k, unsigned off[], unsigned count[]);

/* The picker's callers by return address: the first few kept with their
 * counts, the rest only counted. */
#define DRAWDIST_CALLERS 8
struct drawdist_callers {
    uint32_t ra[DRAWDIST_CALLERS];
    unsigned n[DRAWDIST_CALLERS];
    unsigned kept, other;
};
void drawdist_callers_reset(struct drawdist_callers *c);
void drawdist_callers_add(struct drawdist_callers *c, uint32_t ra);

#endif
