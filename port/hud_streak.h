/* The combo's total and how long it stays up, for the Deck and Remade HUDs
 * (port/recomp_manual.c: sub_001077D0, hud_combo_poll, xbox_hud_read_score),
 * as pure functions, so they can be checked on a computer (tests/hud_streak).
 *
 * The total used to be worked out from the number the game's combo window
 * shows, which is not the combo's: the game starts that number over on every
 * rail, and now and then inside one. Each time it was seen to fall, what it
 * had reached was kept and added. That went wrong in five ways:
 *   - a new rail whose first trick pays as much as the last rail did, or
 *     more, makes no fall to see, so the last rail was lost;
 *   - a trick pressed at the wrong moment on a rail starts the combo over in
 *     the game, with no word to the HUD, and the old total ran on under it
 *     (a phone log of Jan 1, 2027: 57,830 for a combo of 4 small tricks);
 *   - a combo started before the last one's window had begun to fade, two
 *     seconds after its last trick, was added to that one's;
 *   - until a session's first combo had ended, nothing was kept at all;
 *   - with no trick for two and a half seconds the window goes, and the
 *     total went with it in the middle of the combo.
 *
 * So each trick is counted as the game scores it. All three of its trick
 * scorers hand the HUD the trick's points and multiplier, once each, and add
 * points x multiplier to the score in the same call. Whose combo the trick
 * is in is the game's own trick count: 0 before the trick is a new combo. A
 * combo is over when the game says so (the count case of the same call), or
 * when its trick count is found at 0 without it. */
#ifndef JSRF_HUD_STREAK_H
#define JSRF_HUD_STREAK_H

#include <stdint.h>

struct hud_combo {
    uint32_t who;       /* the player window it is for */
    int running;        /* the game still has it */
    int tricks;
    int32_t total;
    double ended;       /* when it was over */
    double polled;      /* when its trick count was last looked at */
};

/* A trick as the game scores it: points x mult, count_before tricks into the
 * combo (-1 where that can't be read). Returns 1 when it starts a combo. */
static inline int hud_combo_trick(struct hud_combo *c, uint32_t who, int32_t count_before,
                                  int32_t points, int32_t mult, double now)
{
    const int fresh = !c->running || who != c->who || count_before == 0;
    const int64_t add = points > 0 && mult > 0 ? (int64_t)points * mult : 0;
    if (fresh) { c->total = 0; c->tricks = 0; }
    c->who = who;
    c->running = 1;
    c->tricks = count_before >= 0 ? count_before + 1 : c->tricks + 1;
    c->total = add > INT32_MAX - c->total ? INT32_MAX : c->total + (int32_t)add;
    c->polled = now;
    return fresh;
}

/* The game's own end of the combo. */
static inline void hud_combo_end(struct hud_combo *c, uint32_t who, double now)
{
    if (!c->running || who != c->who) return;
    c->running = 0;
    c->ended = now;
}

/* The trick count as it stands, once a frame. Returns 1 when the combo is
 * found over with no word from the game. After a gap (an area loading, a
 * cutscene) that is no end to show: it was over some time ago. */
static inline int hud_combo_seen(struct hud_combo *c, uint32_t who, int32_t count, double now)
{
    const double gap = now - c->polled;
    if (!c->running || who != c->who) return 0;
    c->polled = now;
    if (count > 0) return 0;
    c->running = 0;
    c->ended = gap > 0.5 ? now - 60.0 : now;
    return 1;
}

/* What the HUD shows of it, and how strongly. up and window: the game's
 * window is there and not see-through, and its fade. While the combo runs all
 * of it stays. When it is over the strip stays as long as the window is whole,
 * and the total goes with the window, but never before it has been up for
 * HUD_COMBO_HOLD: the window is often gone by then, or nearly. One trick is
 * its own total, so that just goes with the window. */
#define HUD_COMBO_HOLD 1.5
#define HUD_COMBO_OUT  0.5
enum { HUD_COMBO_NONE, HUD_COMBO_RUNS, HUD_COMBO_ENDED };
static inline int hud_combo_shows(int running, int tricks, double since, int up, float window, float *fade)
{
    float held = 0;
    *fade = 1.0f;
    if (running) return HUD_COMBO_RUNS;
    if (up && window >= 1.0f) return HUD_COMBO_RUNS;
    if (!up) window = 0;
    if (tricks > 1 && since >= 0 && since < HUD_COMBO_HOLD + HUD_COMBO_OUT)
        held = since < HUD_COMBO_HOLD ? 1.0f : (float)((HUD_COMBO_HOLD + HUD_COMBO_OUT - since) / HUD_COMBO_OUT);
    *fade = held > window ? held : window;
    return *fade > 0 ? HUD_COMBO_ENDED : HUD_COMBO_NONE;
}

#endif
