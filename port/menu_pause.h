/* menu_pause.h -- D1: pause the game while the menu is open.
 *
 * The pure decisions live here so they can be checked on a computer
 * (tests/menu_pause); the runtime -- a condition-variable hold in the
 * guest present hook, the vblank swallow, the freeze-watchdog
 * exemption and the game-clock re-anchor -- lives in
 * src/kernel/kernel_bridge.c, which owns the vblank grid and the
 * watchdog, and is declared at the bottom of this header.
 *
 * The terms (Handoffs row 849, D1):
 *  - While the menu is open and the PAUSE GAME IN MENU row is on
 *    (default on), the guest is held in its present hook: the game
 *    thread waits on a condition variable while the host keeps
 *    drawing the menu over the last frame.
 *  - While held, vblank interrupts are swallowed: not queued, not
 *    delivered late.
 *  - The APU's guest voices freeze while held (row 991): once the
 *    output has ramped to silence through the D5 gain stage
 *    (audio_gain.h's held input), the voice processor stops
 *    stepping, so play positions, envelopes and the stream voice
 *    stand where they were. The freeze waits for the ramp: stepping
 *    down at the hold's first frame would cut the sound the ramp
 *    exists to fade (Review 2). While frozen, a retire-only pass
 *    still walks the voice lists, so a voice the game stops during
 *    the hold is reported and retired instead of leaving a guest
 *    thread spinning in the stop-pending wait until the menu
 *    closes. The APU thread keeps running -- it produces the ramp
 *    and then silence -- so the sink never starves; on release the
 *    voices resume from the same sample and the gain ramps back.
 *    As first built, D1 left the APU running under the menu and the
 *    stream voice looped its buffered second; row 991 is the
 *    revision, and MUSIC WHILE MENU OPEN applies only when the
 *    game is not held.
 *  - The freeze watchdog is told the hold is deliberate, so it does
 *    not report [FROZEN] for a picture that stopped on purpose.
 *  - On release the vblank grid is re-anchored the way the tick
 *    already re-anchors after a late period (next = now + period),
 *    so there is no catch-up burst: the guest clock's first step
 *    after release is a single period.
 */
#ifndef JSRF_MENU_PAUSE_H
#define JSRF_MENU_PAUSE_H

#include <stdint.h>

/* The hold engages only while the menu is open AND the row is on.
 * xbox_MenuIsOpen() returns -1 in a build or moment with no menu:
 * that is not open, so it never holds. */
static inline int menu_pause_should_hold(int menu_open, int row_on)
{
    return menu_open > 0 && row_on != 0;
}

/* A vblank is delivered only while the guest is not held. A held
 * vblank is swallowed whole -- it is not queued for later. */
static inline int menu_pause_vblank_deliver(int held)
{
    return !held;
}

/* Row 991: while the guest is held, the APU's guest voices freeze --
 * but only once the output stage has reached silence. The APU
 * runtime (src/apu/apu_core.c) gates its voice-processor step on
 * this decision: while held and the gain is still ramping, the
 * voices keep playing under the fade; the frame the gain lands on
 * 0 they stand still, and the retire-only pass takes over. The
 * output stage takes the same held moment as its input
 * (audio_gain.h), so the freeze's two halves -- voices standing
 * still, output at 0 -- always agree, and a menu open never clicks. */
static inline int menu_pause_apu_freeze(int held, int gain_silent)
{
    return held != 0 && gain_silent != 0;
}

/* The guest clock the tick keeps: a grid of period_ns-spaced due
 * times. The advance rule is the shipped one (kernel_vblank_tick):
 * catch up one period while late by less than four, else re-anchor
 * at now + period. The release rule is that same re-anchor, applied
 * the moment the hold ends, however long the hold lasted -- so the
 * time spent in the menu never becomes a burst of late ticks. */
typedef struct {
    uint64_t next_ns;      /* next due time; 0 = unanchored */
    uint64_t period_ns;
    unsigned long swallowed; /* vblanks swallowed while held */
} MenuPauseClock;

static inline void menu_pause_clock_init(MenuPauseClock *c, uint64_t period_ns)
{
    c->next_ns = 0;
    c->period_ns = period_ns;
    c->swallowed = 0;
}

/* One tick of the grid at time now_ns. Returns 1 when a vblank is
 * delivered. While held, returns 0 and counts the swallow; the grid
 * does not advance, so nothing queues up behind the hold. */
static inline int menu_pause_clock_tick(MenuPauseClock *c, int held,
                                        uint64_t now_ns)
{
    if (!menu_pause_vblank_deliver(held)) {
        c->swallowed++;
        return 0;
    }
    if (!c->next_ns) {
        c->next_ns = now_ns + c->period_ns;
        return 0;
    }
    if (now_ns < c->next_ns)
        return 0;
    c->next_ns = (now_ns - c->next_ns < c->period_ns * 4)
               ? c->next_ns + c->period_ns
               : now_ns + c->period_ns;
    return 1;
}

/* The hold ends: re-anchor at now + period, the tick's own
 * late-period rule, so the first delivery after release is one
 * period away and the guest clock steps once, not in a burst. */
static inline void menu_pause_clock_release(MenuPauseClock *c, uint64_t now_ns)
{
    c->next_ns = now_ns + c->period_ns;
}

/* ---- the runtime (src/kernel/kernel_bridge.c) -------------------- */
#ifdef __cplusplus
extern "C" {
#endif
/* Called by a guest present hook right after it presents: returns 1
 * while the caller must present again (the menu over the last frame)
 * instead of letting the guest run on. The first call that engages
 * the hold, and every call while it lasts, waits one slice on the
 * hold's condition variable, so the game thread sleeps rather than
 * spins; the call that finds the menu closed (or the row off) ends
 * the hold and re-anchors the vblank grid before returning 0. */
int  menu_pause_hold_after_present(void);
/* The menu row's live value, pushed by the menu core's setter and
 * sampled when the menu opens. Before any push, RECOMP_MENU_PAUSE
 * stands over the default (on). */
void menu_pause_set_enabled(int on);
int  menu_pause_enabled(void);
/* 1 while a present hook is holding the guest. The vblank tick and
 * the freeze watchdog read it. */
int  menu_pause_is_held(void);
/* Wake a held present hook at once (the menu closed, or the row was
 * turned off from inside the menu): it re-checks and releases
 * without waiting out its slice. */
void menu_pause_notify(void);
/* Vblanks swallowed by the current/last hold, for the log. */
unsigned long menu_pause_swallowed(void);
#ifdef __cplusplus
}
#endif

#endif /* JSRF_MENU_PAUSE_H */
