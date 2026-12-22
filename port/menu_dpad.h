/* menu_dpad.h -- dpad steps while one of the game's own list menus is up.
 *
 * The decision (the owner asked, Dec 21; Sudo called it): on the phone, the
 * game's own menus are navigated with the on-screen stick, and the stick
 * is the wrong tool for a list -- it drifts, slips diagonally, and one
 * push reaches the menu three ways at once (the d-pad bits the Java side
 * derives past 0.6 of travel, the guest's own stick-threshold crossing,
 * and jitter between the two). Touch support for the guest menus was
 * rejected: the game draws them itself and keeps its own cursor, so the
 * host would have to hit-test every screen it does not own.
 *
 * So while a list menu is open, the on-screen stick stops being a stick:
 * the analog feed is centred, the derived d-pad bits are masked out, and
 * this machine turns the thumb's direction into discrete d-pad steps --
 * one on the push, then repeats at the game's own cadence. The guest's
 * save/load menu (func_00069040) repeats a held direction on a limit of
 * 15 frames shrinking to 10; mirrored here in milliseconds (250 down to
 * 167), so a held thumb walks a list the way the game itself would.
 *
 * Detection is not this header's business: recomp_manual.c stamps a
 * timestamp from the menu handlers it already wraps (the MENU_NAV_WRAP
 * set, the pause family's frame start sub_00077730, the Hold43 select
 * screens) and from the title's flow mission, and answers through
 * xbox_guest_list_menu_open() while the stamp is fresher than
 * MENU_DPAD_WINDOW_S. This header is only the pure step machine, so the
 * host tests can drive it poll by poll.
 *
 * The bits returned are the keyboard-bit layout the touch controls
 * report in (TouchPadView's KB_ constants): the caller ORs them into the
 * buttons word nv_touch_keys hands to nv_window_keys, whose kb_merge
 * maps them onto the pad's d-pad. One step is one call's worth of bit:
 * the caller pulses, never holds, so the guest sees one new press per
 * step and its own held-repeat never engages alongside.
 */
#ifndef JSRF_MENU_DPAD_H
#define JSRF_MENU_DPAD_H

#include <stdint.h>

#define MENU_DPAD_UP     0x0001u
#define MENU_DPAD_DOWN   0x0002u
#define MENU_DPAD_LEFT   0x0004u
#define MENU_DPAD_RIGHT  0x0008u
#define MENU_DPAD_ALL    0x000Fu

/* Engage at half travel -- the guest's own stick threshold in its list
 * menus is 0.5 of full (func_00069040 tests the stick float against
 * 0.5f). Release lower, so a thumb resting near the line keeps its
 * direction instead of chattering in and out. */
#define MENU_DPAD_ENGAGE   16384   /* 0.50 * 32767 */
#define MENU_DPAD_RELEASE  11469   /* 0.35 * 32767 */

/* The guest's repeat cadence, in milliseconds: 15 frames before the
 * first repeat, a frame less per step, 10 frames at the floor (60 fps). */
#define MENU_DPAD_DELAY_MS  250u
#define MENU_DPAD_SHRINK_MS 17u
#define MENU_DPAD_FLOOR_MS  167u

/* A menu handler runs every frame while its menu is up (16.7 ms at
 * 60 fps); a stamp this fresh counts as open, with room for a hitch. */
#define MENU_DPAD_WINDOW_S 0.12

typedef struct {
    int dir;            /* the direction being stepped: -1, 0, +1 */
    uint32_t gap_ms;    /* the repeat gap in force (delay, shrinking) */
    uint32_t next_ms;   /* when the next repeat falls due */
} menu_dpad_axis;

typedef struct {
    menu_dpad_axis x, y;
} menu_dpad;

static inline void menu_dpad_reset(menu_dpad *d)
{
    d->x.dir = 0; d->x.gap_ms = 0; d->x.next_ms = 0;
    d->y.dir = 0; d->y.gap_ms = 0; d->y.next_ms = 0;
}

/* One axis. v is the stick component (-32767..32767; + is right on x,
 * up on y). Returns the direction stepped on this call (-1/0/+1). */
static inline int menu_dpad_axis_step(menu_dpad_axis *a, short v, uint32_t now_ms)
{
    int want = 0;
    if (v >= MENU_DPAD_ENGAGE) want = 1;
    else if (v <= -MENU_DPAD_ENGAGE) want = -1;
    else if (a->dir > 0 && v >= MENU_DPAD_RELEASE) want = 1;
    else if (a->dir < 0 && v <= -MENU_DPAD_RELEASE) want = -1;

    if (want != a->dir) {
        /* A fresh push (or a flip, or a release): a push steps at once,
         * and the repeat clock starts over from the full delay. */
        a->dir = want;
        if (!want) return 0;
        a->gap_ms = MENU_DPAD_DELAY_MS;
        a->next_ms = now_ms + MENU_DPAD_DELAY_MS;
        return want;
    }
    if (want && (int32_t)(now_ms - a->next_ms) >= 0) {
        a->gap_ms = a->gap_ms > MENU_DPAD_FLOOR_MS + MENU_DPAD_SHRINK_MS
                        ? a->gap_ms - MENU_DPAD_SHRINK_MS : MENU_DPAD_FLOOR_MS;
        a->next_ms = now_ms + a->gap_ms;
        return want;
    }
    return 0;
}

/* One input poll. While no menu is open the machine is reset and
 * returns 0, so a menu closing mid-hold leaves nothing behind: the next
 * open starts from a fresh push. Each axis steps on its own clock, so a
 * diagonal push steps both ways, as two d-pad buttons would. */
static inline unsigned menu_dpad_poll(menu_dpad *d, short x, short y,
                                      uint32_t now_ms, int menu_open)
{
    int sx, sy;
    unsigned bits = 0;
    if (!menu_open) {
        menu_dpad_reset(d);
        return 0;
    }
    sx = menu_dpad_axis_step(&d->x, x, now_ms);
    sy = menu_dpad_axis_step(&d->y, y, now_ms);
    if (sx > 0) bits |= MENU_DPAD_RIGHT;
    if (sx < 0) bits |= MENU_DPAD_LEFT;
    if (sy > 0) bits |= MENU_DPAD_UP;
    if (sy < 0) bits |= MENU_DPAD_DOWN;
    return bits;
}

#endif /* JSRF_MENU_DPAD_H */
