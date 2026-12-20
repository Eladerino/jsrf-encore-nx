/* The HUD catches' decisions (port/recomp_manual.c) as pure functions of
 * what a catch read, so they can be checked on a computer
 * (tests/hud_pieces). Each one leans toward the game's own piece: when
 * what was read does not hold together, the catch calls the game's draw
 * through and the overlay draws nothing in its place.
 *
 * The node offsets these read are the PAL disc's, from ReJet's HUD notes
 * (Rossybergg), and are still to be confirmed on this disc by a logged
 * session; the checks against the game's own counts below are what keep
 * a wrong offset from showing a wrong number. */
#ifndef JSRF_HUD_RULES_H
#define JSRF_HUD_RULES_H

#include <stdint.h>
#include <string.h>

/* ---- the graffiti soul popup, "GET No. N" -------------------------------- */

/* Its state: 3 while it holds, 5 while it fades, 6 once it is done. */
#define HUD_SOUL_FADING 5u
#define HUD_SOUL_DONE   6u

/* The number is taken only when the game's own count agrees: stat 0xB is
 * the last soul found, counted from 0, and the popup shows it counted
 * from 1. A number read where the field is not fails this. found < 0:
 * the count could not be read, so nothing is taken. */
static inline int hud_soul_confirmed(uint32_t no, uint32_t state, int32_t found)
{
    return found >= 0 && no >= 1u && no <= 99u && (uint32_t)found + 1u == no
        && state <= HUD_SOUL_DONE;
}

/* The popup's fade as 0..1. The notes give it as 0..255; until a session
 * names its form on this disc it is read as an integer or a float in that
 * range, or as a float 0..1. Anything else is not a fade and reads as
 * fully shown, so a wrong guess can never hide the number: that includes
 * a float under a millionth, which is what a guest pointer or a small
 * count looks like when read as a float, never a fade a game would keep. */
static inline float hud_soul_alpha(uint32_t raw)
{
    float f;
    if (raw <= 255u) return (float)raw / 255.0f;
    memcpy(&f, &raw, sizeof f);
    if (f >= 1e-6f && f <= 1.0f) return f;
    if (f > 1.0f && f <= 255.0f) return f / 255.0f;
    return 1.0f;
}

/* How far ours has faded out, 0..1. Only the popup's own fade moves it:
 * before that ours is fully shown, whatever the fade field holds. */
static inline float hud_soul_out(uint32_t state, uint32_t fade_raw)
{
    return state == HUD_SOUL_FADING ? 1.0f - hud_soul_alpha(fade_raw) : 0.0f;
}

/* Ours shows from the popup's first confirmed frame until its fade ends:
 * while its draw is being seen, and before the fade even when the draw
 * goes unseen for a moment (the pickup's camera spin), up to 3 s. */
static inline int hud_soul_shown(int confirmed, uint32_t state, double since_seen)
{
    if (!confirmed || state >= HUD_SOUL_DONE) return 0;
    if (since_seen < 0.15) return 1;
    return state < HUD_SOUL_FADING && since_seen < 3.0;
}

/* ---- the item slot and a boost ready --------------------------------------- */

/* The item stat (0xC): -1 nothing, 0 a boost ready, 1-8 a pickup. Any
 * other value is not this stat, and the item counts as unknown. */
static inline int hud_item_plausible(int32_t item) { return item >= -1 && item <= 8; }

/* The slot's state while it spins through the icons after a pickup. */
#define HUD_ITEM_SPIN 8u

/* The game's item slot is left to Deck only while it shows nothing Deck
 * draws in its place: no pickup held, no pickup's spin. A boost ready
 * (item and icon 0) is BOOST! on the deck; a pickup is the game's own
 * slot, since Deck draws none. Every sign of a pickup counts: the slot's
 * state, the icon it shows, and the item stat when it is known. */
static inline int hud_item_slot_idle(uint32_t state, int32_t icon, int item_known, int32_t item)
{
    if (state == HUD_ITEM_SPIN || icon > 0) return 0;
    return !(item_known && item > 0);
}

/* A boost is ready when the item stat says so (0), whatever the cans: a
 * pickup held (1-8) takes the boost's place on the button. Without the
 * stat, the cans as before: a boost costs `cost` of them. */
static inline int hud_boost_ready(int item_known, int32_t item, int32_t cans, int32_t cost)
{
    return item_known ? item == 0 : cans >= cost;
}

/* ---- the area's tags -------------------------------------------------------- */

/* Numbers that could be an area's tags: some spots, no more done than
 * there are. Anything else did not come from a tag count. */
static inline int hud_tags_plausible(int32_t total, int32_t done)
{
    return total >= 1 && total <= 200 && done >= 0 && done <= total;
}

/* The tags popup counts other things sprayed too (the police in a fight,
 * with a total of their own), so its numbers are the area's tags only
 * when its total is the area's, as the game's own summary gave it in
 * this stage, and its count has not gone back (a tag once done stays
 * done; the summary itself may set any count). */
static inline int hud_tags_is_area(int32_t done, int32_t total, int area_known,
                                   int32_t area_total, int32_t area_done)
{
    return area_known && hud_tags_plausible(total, done) && total == area_total
        && done >= area_done;
}

/* A count from our own call of the stage's summary, made before the
 * area's first tag, is taken only when two reads at least a second apart
 * give the same numbers. The summary counts the tag spots that have
 * reached their ready state, so a read while the stage is still setting
 * them up could give a total short of the area's; the game's own call,
 * on the first tag, overwrites ours either way. prev_at < 0: no earlier
 * read this stage. */
static inline int hud_tags_early_stable(int32_t prev_total, int32_t prev_done, double prev_at,
                                        int32_t total, int32_t done, double now)
{
    return prev_at >= 0.0 && now - prev_at >= 1.0 && hud_tags_plausible(total, done)
        && total == prev_total && done == prev_done;
}

/* ---- the race: timer, place and lap ------------------------------------- */

#define HUD_TIMER_HIDDEN 0x80000000u   /* the timer node's flags: set, it draws nothing */
#define HUD_RACE_MODE 3                /* the timer node's mode in a race */

/* A time the timer could be showing, in seconds, and the node not hidden.
 * The kit draws up to 99:59:99, so anything past that is not a time it
 * could show (nor, on this game's courses, one the game would). */
static inline int hud_timer_ok(float secs, uint32_t flags)
{
    return !(flags & HUD_TIMER_HIDDEN) && secs == secs && secs >= 0.0f && secs < 6000.0f;
}

/* The place and lap nodes hold the number the game shows; the stat getter's
 * own count (8 the place, 9 the lap) may start from 0 or from 1, which a
 * logged race will settle, so it agrees either way. Without the getter's
 * count a node's number is never taken: an offset wrong on this disc then
 * leaves the game's own piece drawing. */
static inline int hud_race_agrees(int32_t shown, int32_t stat)
{
    return shown == stat || shown == stat + 1;
}

static inline int hud_place_ok(int32_t place, int stat_known, int32_t stat)
{
    return place >= 1 && place <= 8 && stat_known && hud_race_agrees(place, stat);
}

static inline int hud_lap_ok(int32_t lap, int32_t laps, int stat_known, int32_t stat)
{
    return laps >= 1 && laps <= 9 && lap >= 1 && lap <= laps && stat_known
        && hud_race_agrees(lap, stat);
}

#endif
