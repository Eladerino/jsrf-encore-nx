/* The Deck headline's streak total (port/recomp_manual.c, hud_trio_caught
 * and xbox_hud_read_score) as a pure function of what the trio catch
 * read, so it can be checked on a computer (tests/hud_streak).
 *
 * The headline is meant to be the streak's own total through one set of
 * tricks (rows 419, 421, 495). The owner's phone run of 0.2.34-test
 * (Dec 24) found it starting over when he landed on a new rail from a
 * rail jump, or landed on one from anything else that shouldn't break the
 * combo. Two things in the old reader could do that, and this answers
 * both:
 *
 *   - The trio window's fade. The old reader called a combo finished the
 *     moment the window's fade dipped below 1, and the Deck then dropped
 *     the combo strip and faded the headline. A window that dips between
 *     rails read as an ended combo and a new one.
 *   - The window's own total. The headline was the total the window shows
 *     (combo score before this trick, plus this trick's points x
 *     multiplier). If the game starts that total over for a new segment
 *     without ending the combo, the headline started over with it.
 *
 * The end of a combo is the game's own: the hub's call of the four-case
 * setter with its count case (CASE=1), which hands over the finished
 * combo's trick count (sub_001077D0's wrapper counts these). There is no
 * timer. Until that call, the streak runs:
 *   - a fade dip is not an end: the combo stays live and the strip stays;
 *   - a total that falls is a segment the game started over inside the
 *     same combo: what the segment had reached is carried, and the
 *     headline is carried + the new segment's total. A game that keeps
 *     the total running never falls, so it never carries and the
 *     headline is its total as before.
 * After that call the combo is finished: the headline is the finished
 * total and fades with the window. The next combo starts when the window
 * is up at full fade again after it has dipped, or after it was gone.
 *
 * Where no count case has ever been seen (the scoring offsets failed
 * their check, so the setter wrapper publishes nothing), there is no end
 * signal to trust: the streak falls back to the old reading (finished
 * when the fade dips, no carry), which is what every build did before.
 */
#ifndef JSRF_HUD_STREAK_H
#define JSRF_HUD_STREAK_H

#include <stdint.h>

struct hud_streak {
    int active;             /* a streak is running or finishing */
    int ended;              /* the game's count case arrived since it began */
    int dipped;             /* the fade has left 1 (or the window went) since it ended */
    int32_t carry;          /* what earlier segments of this combo reached */
    int32_t last;           /* the window's total at the last sample */
    unsigned long case_seq; /* count cases seen, as of the last sample */
};

/* One sample per trio draw-pass call. visible and fade are the window's;
 * total is the window's own total; case_seq counts the count-case calls
 * seen so far and case_known says whether any ever has. Writes the
 * headline total and whether the combo is finished. Returns 1 when this
 * sample carried a segment (for the HUD log). */
static inline int hud_streak_sample(struct hud_streak *s, int visible, float fade,
                                    int32_t total, unsigned long case_seq, int case_known,
                                    int32_t *shown, int *finished)
{
    int carried = 0;
    if (total < 0) total = 0;
    if (!case_known) {
        /* no end signal: the old reading */
        s->active = visible;
        s->ended = 0;
        s->dipped = 0;
        s->carry = 0;
        s->last = total;
        s->case_seq = case_seq;
        *shown = total;
        *finished = fade < 1.0f;
        return 0;
    }
    if (s->active && s->ended) {
        if (!visible || fade < 1.0f)
            s->dipped = 1;
        if (!visible && fade <= 0.0f)
            s->active = 0;                      /* the finished window is gone */
        else if (visible && fade >= 1.0f && s->dipped)
            s->active = 0;                      /* a new combo's window is up */
    }
    if (!s->active) {
        if (!visible) {
            s->case_seq = case_seq;
            *shown = 0;
            *finished = 0;
            return 0;
        }
        s->active = 1;
        s->ended = 0;
        s->dipped = 0;
        s->carry = 0;
        s->last = total;
        s->case_seq = case_seq;
    }
    if (!s->ended && case_seq != s->case_seq)
        s->ended = 1;                           /* the game's own end of the combo */
    s->case_seq = case_seq;
    if (visible) {
        if (!s->ended && total < s->last) {
            /* the game started this segment's total over, inside the combo */
            if (s->carry <= INT32_MAX - s->last) s->carry += s->last;
            carried = 1;
        }
        s->last = total;
    }
    *shown = s->carry <= INT32_MAX - s->last ? s->carry + s->last : INT32_MAX;
    *finished = s->ended && fade < 1.0f;
    return carried;
}

/* The window has not been drawn for a while: the game takes it away two and
 * a half seconds after the last trick. If the combo has ended since the last
 * sample, whatever window comes next is another combo's. Call before the
 * sample that finds it back. */
static inline void hud_streak_gone(struct hud_streak *s, unsigned long case_seq)
{
    if (!s->active) return;
    if (case_seq != s->case_seq) s->ended = 1;
    s->case_seq = case_seq;
    if (s->ended) s->dipped = 1;
}

/* What the headline shows of a combo that is kept going on the ground, past
 * the life of the game's window. alive: the skater still has it. same: the
 * window's last sample was of this combo, no end since. up: that window is
 * still up, and says it all. gone_for: how long the window had been away when
 * the combo ended; since: how long ago that was. The finished total then
 * holds a moment and fades, as it does in the game's window. */
enum { HUD_COMBO_NONE, HUD_COMBO_RUNS, HUD_COMBO_ENDED };
static inline int hud_streak_without_window(int alive, int same, int up, double gone_for, double since, float *fade)
{
    if (up) return HUD_COMBO_NONE;
    if (alive && same) { *fade = 1.0f; return HUD_COMBO_RUNS; }
    if (alive || same || gone_for < 0.1 || since < 0 || since >= 1.0) return HUD_COMBO_NONE;
    *fade = since < 0.5 ? 1.0f : (float)(2.0 * (1.0 - since));
    return HUD_COMBO_ENDED;
}

#endif
