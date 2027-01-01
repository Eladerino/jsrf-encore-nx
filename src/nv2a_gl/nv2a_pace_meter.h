/* Did a frame make its moment? The counting, with no GL and no clock in it,
 * so tests/pace_meter can drive it with frames of its own.
 *
 * frame_pace lets a frame go at its due time, sixty a second. What the player
 * sees depends on two later moments: when the GPU has finished the picture,
 * and when the display starts to show it. Timing the release alone says 99%
 * of frames are even whatever the other two do. (That a pacing report has to
 * ask about those was learned from Rossybergg's ReJet notes; the code here
 * is Encore's own.) nv2a_pace_egl.c asks the system for both; this puts each
 * answer with its frame and keeps an account for each of the two orders
 * present() can work in:
 *
 *   old  wait for the due time, then draw the window (the picture fitted into
 *        it, the HUD, the menu), then swap
 *   new  draw the window and hand it all to the GPU, then wait, then swap
 *
 * A frame counts as ready if it was finished by PM_READY_MS after it was due,
 * and as shown right if it stayed on the display for the number of refreshes
 * its length asks for: one at 60 Hz, two at 120, one or two at 90.
 */
#ifndef NV2A_PACE_METER_H
#define NV2A_PACE_METER_H

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define PM_READY_MS  3.0
#define PM_RING      16
#define PM_SETTLE    60         /* frames not counted after the order changes */
#define PM_PENDING  (-2.0)      /* not known yet */
#define PM_NEVER    (-1.0)      /* it didn't happen: a frame a newer one replaced */
#define PM_HIST      240        /* quarter milliseconds from PM_HIST_FROM */
#define PM_HIST_FROM (-20.0)

enum { PM_OLD = 0, PM_NEW = 1 };

typedef struct {
    uint64_t id;
    double due, swapped, period, refresh;   /* seconds; due 0: not a paced frame */
    double ready, shown;                    /* seconds, PM_PENDING or PM_NEVER */
    double target;                          /* the refresh asked for, 0: none (nv2a_pace_show.h) */
    int arm, counted, late;                 /* late: it reached the flip after its moment */
    int learned;
} PmFrame;

typedef struct {
    uint64_t frames, ready_n, ready_ok, hist[PM_HIST];
    uint64_t right, longer, longer_late, shorter, shorter_late, never, unknown;
    double swap_sum, screen_sum;            /* due to swap, due to on screen */
    uint64_t screen_n;
} PmArm;

typedef struct {
    PmFrame ring[PM_RING];
    unsigned first, n;
    PmFrame last;                           /* the last one shown; id 0: none */
    PmArm arm[2];
    double refresh;
} PaceMeter;

static inline PmFrame *pm_at(PaceMeter *m, unsigned i) { return &m->ring[(m->first + i) % PM_RING]; }

/* The frames under way belong to a window that is gone. */
static inline void pm_drop(PaceMeter *m) { m->n = 0; m->last.id = 0; }

static inline void pm_settled(PaceMeter *m, const PmFrame *f)
{
    PmArm *a = &m->arm[f->arm];
    if (f->counted) {
        a->frames++;
        a->swap_sum += f->swapped - f->due;
        if (f->ready > 0.0) {
            double ms = (f->ready - f->due) * 1000.0;
            int b = (int)floor((ms - PM_HIST_FROM) * 4.0);
            a->ready_n++;
            if (ms <= PM_READY_MS) a->ready_ok++;
            a->hist[b < 0 ? 0 : b >= PM_HIST ? PM_HIST - 1 : b]++;
        }
        if (f->shown == PM_NEVER) a->never++;
        else if (f->shown <= 0.0) a->unknown++;
        else { a->screen_sum += f->shown - f->due; a->screen_n++; }
    }
    if (f->shown <= 0.0) return;
    /* How long the one before it was on: that one's account. */
    if (m->last.id && m->last.counted && f->counted && m->last.arm == f->arm
        && f->shown > m->last.shown && f->shown - m->last.shown < 0.25 && f->refresh > 0.0) {
        double on = floor((f->shown - m->last.shown) / f->refresh + 0.5);
        double want = m->last.period / f->refresh;
        if (fabs(on - want) < 0.75) a->right++;
        else if (on < want) { a->shorter++; if (m->last.late) a->shorter_late++; }
        else { a->longer++; if (f->late) a->longer_late++; }
    }
    m->last = *f;
}

/* Answers are in: count every frame that has all of its own. A frame whose
 * showing is still open while a later one has been shown never was. */
static inline void pm_settle(PaceMeter *m)
{
    while (m->n) {
        PmFrame *f = pm_at(m, 0);
        unsigned i;
        if (f->shown == PM_PENDING)
            for (i = 1; i < m->n; i++)
                if (pm_at(m, i)->shown > 0.0) { f->shown = PM_NEVER; break; }
        if (f->shown == PM_PENDING) return;
        pm_settled(m, f);
        m->first = (m->first + 1) % PM_RING;
        m->n--;
    }
}

/* A frame was swapped. */
static inline void pm_swapped(PaceMeter *m, const PmFrame *f)
{
    PmFrame *t;
    if (m->n == PM_RING) {                  /* sixteen frames and no answer */
        pm_at(m, 0)->shown = 0.0;
        pm_settle(m);
        if (m->n == PM_RING) { m->first = (m->first + 1) % PM_RING; m->n--; }
    }
    t = pm_at(m, m->n++);
    *t = *f;
    t->ready = t->shown = PM_PENDING;
    if (f->due <= 0.0) t->counted = 0;
    m->refresh = f->refresh;
}

/* The time in ms, from due, by which `part` of the frames were ready. */
static inline double pm_ready_by(const PmArm *a, double part)
{
    uint64_t want = (uint64_t)((double)a->ready_n * part), sum = 0;
    int i;
    for (i = 0; i < PM_HIST - 1; i++) if ((sum += a->hist[i]) > want) break;
    return PM_HIST_FROM + (i + 0.5) / 4.0;
}

/* One account as a line for the log. 0 if there is nothing in it. */
static inline int pm_line(const PaceMeter *m, int arm, char *out, size_t n)
{
    const PmArm *a = &m->arm[arm];
    uint64_t on = a->right + a->longer + a->shorter;
    int k;
    if (!a->frames) return 0;
    k = snprintf(out, n, "%s order, %llu frames: ", arm == PM_NEW ? "new" : "old",
                 (unsigned long long)a->frames);
    if (a->ready_n && (size_t)k < n)
        k += snprintf(out + k, n - (size_t)k, "ready in time %.1f%% (nine in ten between %+.1f and %+.1f ms "
                      "of due); ", 100.0 * (double)a->ready_ok / (double)a->ready_n,
                      pm_ready_by(a, 0.05), pm_ready_by(a, 0.95));
    if (on && (size_t)k < n)
        k += snprintf(out + k, n - (size_t)k, "shown for the right time %.2f%% (longer %llu, of them %llu "
                      "before a frame the game was late with; shorter %llu, of them %llu such a frame itself; "
                      "never shown %llu); ",
                      100.0 * (double)a->right / (double)on, (unsigned long long)a->longer,
                      (unsigned long long)a->longer_late, (unsigned long long)a->shorter,
                      (unsigned long long)a->shorter_late, (unsigned long long)a->never);
    if (a->screen_n && (size_t)k < n)
        k += snprintf(out + k, n - (size_t)k, "on screen %.1f ms after due; ", 1000.0 * a->screen_sum / (double)a->screen_n);
    if ((size_t)k < n)
        snprintf(out + k, n - (size_t)k, "swapped %.1f ms after due; display %.1f Hz",
                 1000.0 * a->swap_sum / (double)a->frames, m->refresh > 0.0 ? 1.0 / m->refresh : 0.0);
    return 1;
}

/* Which order this frame takes: 0 or 1 as asked, or with 2 (compare) both in
 * turn, old new new old, `block` paced frames each, so that a level, the
 * phone's heat and anything else that drifts falls on both alike. *counted
 * is 0 just after a change, and *ended 1 on the frame that starts a block. */
typedef struct { unsigned long frame; int since; } PmTurn;
static inline int pm_turn(PmTurn *t, int mode, unsigned long block, int *counted, int *ended)
{
    static const int order[4] = { PM_OLD, PM_NEW, PM_NEW, PM_OLD };
    unsigned long at = t->frame++, b = at / block;
    int arm = mode == 2 ? order[b % 4] : mode;
    *ended = at && at % block == 0;
    if (!at || (*ended && mode == 2 && arm != order[(b - 1) % 4])) t->since = 0;
    *counted = t->since++ >= PM_SETTLE;
    return arm;
}

#endif
