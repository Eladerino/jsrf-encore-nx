/* Which refresh of the display a frame is for. No GL and no clock in it, so
 * tests/pace_tail can drive it with a phone of its own.
 *
 * Android shows a frame at the first refresh after the GPU has finished it.
 * Where that is well clear of a refresh, frames sixty a second come out even.
 * In the cities, on a phone at 120 Hz, the GPU finishes anywhere in the 8 ms
 * after a frame is due, so now and then one makes the refresh before the
 * usual one or misses it, and the picture is on for 8 or 25 ms instead of 17.
 *
 * An app may say when a frame is wanted instead (nv2a_pace_egl.c), and it is
 * then kept back until then. This works out the time to ask for: late enough
 * that nearly every frame is finished by it, no later than that, and each
 * frame the same number of refreshes after the one before.
 *
 *   ready    when frames are finished, counted from when they were due: a
 *            count that forgets, and the time by which 98 in 100 were
 *   lead     how long before a refresh the system has to have a frame to show
 *            it there. Nothing says what it is, but every frame shown is a
 *            proof that it is no more than shown less finished, so the least
 *            of those is used. When frames that had that much come late now
 *            and then all the same it goes up, to a refresh at most, or two
 *            if it is one time in twenty, and not below that again on this
 *            display.
 *   ahead    how much earlier to ask than for the refresh meant. The system
 *            goes by its own idea of when a frame will be seen, and where
 *            that is off by half a refresh or more, every frame comes one
 *            later than meant, however long it is given: a phone did that to
 *            3,094 of 3,600. Giving them longer, as this once did, only made
 *            all of them late. What helps is to ask earlier, and where not
 *            even that does, they are left as they are: late, but even.
 *   grid     where the refreshes are: the last one known, and how far apart
 *
 * The refresh a frame is for is the first after due + ready + lead. Where a
 * frame is a whole number of refreshes long, the next one is simply that many
 * on, and that changes only when it no longer fits by a margin (SHOW_SLACK):
 * the game's clock and the display's drift against each other, and without
 * the margin every frame near the change would go to and fro. The system is
 * asked for half a refresh before the one meant, as far as can be from both,
 * less what it is known to be ahead.
 */
#ifndef NV2A_PACE_SHOW_H
#define NV2A_PACE_SHOW_H

#include <math.h>
#include <stdio.h>

#define SHOW_BINS     160         /* quarter milliseconds from SHOW_FROM */
#define SHOW_FROM     (-10.0)
#define SHOW_LEARN    60          /* frames seen before it asks for anything */
#define SHOW_FORGET   600         /* frames after which the count is halved */
#define SHOW_SLACK    0.25        /* of a refresh */
#define SHOW_MOST     1.5         /* of a frame: no later than this after due */
#define SHOW_STEADY   20          /* frames in a row as far off as each other: that is how it is */
#define SHOW_STEP     0.25        /* of a refresh: asked for earlier by this much at a time */

typedef struct {
    double refresh, grid;               /* seconds; grid: a moment one began */
    int    off_grid;
    double lead, least;                 /* least: what late frames have shown it to be */
    unsigned seen, short_of;            /* frames learned from; times some came late with the lead they needed */
    unsigned since_late, often, soon, in_all;   /* times some came late at all, and early, in this many */
    double ahead;                       /* seconds */
    int    off, run, run_off;           /* refreshes later than meant: as a rule; the last few; how many those are */
    double run_had;                     /* the most any of them had to spare */
    int    run_just;                    /* one had just the lead */
    int    as_it_is;                    /* asking still earlier has been tried */
    unsigned moved;
    float  bins[SHOW_BINS], all;
    unsigned counted;
    double ready, hold;                 /* in use: 98 in 100 by, and ready + lead */
    double due, target;                 /* the last frame given a refresh */
    /* for the log */
    unsigned long asked, on_it, after, before;
    double hold_sum;
} PaceShow;

static inline void show_forget_display(PaceShow *p)
{
    p->seen = 0; p->grid = 0.0; p->target = 0.0; p->lead = p->least = 0.0; p->short_of = p->often = p->soon = p->in_all = 0;
    p->ahead = p->run_had = 0.0; p->off = p->run = p->run_off = p->run_just = p->as_it_is = 0;
}

static inline double show_wrap(double x, double t) { x = fmod(x, t); return x < -t / 2 ? x + t : x >= t / 2 ? x - t : x; }

/* The refresh nearest to t. */
static inline double show_near(const PaceShow *p, double t) { return t - show_wrap(t - p->grid, p->refresh); }

static inline void show_hold(PaceShow *p, double period)
{
    double want = 0.98 * p->all, sum = 0.0, ready, hold;
    int i;
    for (i = 0; i < SHOW_BINS - 1; i++) if ((sum += p->bins[i]) >= want) break;
    ready = (SHOW_FROM + (i + 1) * 0.25) / 1000.0;
    hold = ready + p->lead;
    if (hold > SHOW_MOST * period) hold = SHOW_MOST * period;
    if (hold < 0.0) hold = 0.0;
    /* Up at once, down only for something worth a change. */
    if (hold > p->hold || hold < p->hold - 0.001) { p->hold = hold; p->ready = ready; }
}

static inline void show_earlier(PaceShow *p, double to)
{
    p->ahead = to;
    p->moved++;
    p->run = -4;                        /* those on their way were asked for before this */
    p->run_had = 0.0;
    p->run_just = 0;
    p->short_of = p->often = p->soon = 0;
}

/* Too early for some: a step back, and no further again. */
static inline void show_back(PaceShow *p)
{
    p->as_it_is = 1;
    show_earlier(p, fmax(p->ahead - SHOW_STEP * p->refresh, 0.0));
}

/* A frame finished with the lead to spare was shown `off` refreshes later
 * than meant; `had` is what it had, and `just` that it was not far more. */
static inline void show_came(PaceShow *p, int off, double had, int just)
{
    if (++p->in_all >= SHOW_FORGET) p->in_all = p->often = p->soon = 0;
    if (off == p->run_off || p->run < 0) {
        if (off != p->run_off) p->run_had = 0.0;
        p->run_off = off;
        if (had > p->run_had) p->run_had = had;
        p->run_just |= just;
        if (++p->run == SHOW_STEADY && off > 0 && !p->as_it_is) {
            double to = p->ahead + SHOW_STEP * p->refresh;
            p->as_it_is = to > 1.01 * p->refresh;
            show_earlier(p, p->as_it_is ? 0.0 : to);
        } else if (p->run == SHOW_STEADY && off < 0 && p->ahead > 0.0) show_back(p);
        else if (p->run >= SHOW_STEADY) p->off = off;
        if (++p->since_late >= SHOW_FORGET) p->short_of = 0;
        return;
    }
    /* It has changed. Some were late and are over: once is the system's
     * business, three times in ten seconds not, nor one time in twenty
     * whatever they had. Asking a little earlier costs nothing, so that is
     * first; then they need longer. */
    if (p->run < SHOW_STEADY && p->run_off > p->off) {
        if (p->run_just) { p->since_late = 0; p->short_of++; }
        p->often++;
        if (p->short_of >= 3 || p->often >= SHOW_FORGET / 20) {
            double most = (p->often >= SHOW_FORGET / 20 ? 2.0 : 1.0) * p->refresh;
            if (p->ahead <= 0.0 && !p->as_it_is) { show_earlier(p, SHOW_STEP * p->refresh); return; }
            p->lead = p->least = fmax(p->lead, fmin(p->run_had + 0.0005, most));
            p->short_of = p->often = 0;
        }
    } else if (p->run < SHOW_STEADY && p->run_off < p->off && ++p->soon >= 3 && p->ahead > 0.0) {
        show_back(p);
        return;
    }
    p->run = 1;
    p->run_off = off;
    p->run_had = had;
    p->run_just = just;
}

/* What became of a frame, all in seconds. target: the refresh it was meant
 * for, 0 if none was asked for. tail: the window was drawn before the wait,
 * so its finish says when the next ones will be. late: the game was. */
static inline void show_learn(PaceShow *p, double refresh, double due, double period, double ready,
                            double shown, double target, int tail, int late)
{
    double had;
    if (refresh <= 0.0 || ready <= 0.0 || shown <= ready) return;
    if (fabs(refresh - p->refresh) > 0.02 * refresh) { show_forget_display(p); p->refresh = refresh; }
    /* The grid follows what is seen, a fifth of the way; three in a row that
     * are nowhere near it, and it is somewhere else. */
    if (p->grid <= 0.0) p->grid = shown;
    else {
        double e = show_wrap(shown - p->grid, p->refresh);
        if (fabs(e) > 0.25 * p->refresh && ++p->off_grid < 3) return;
        if (p->off_grid >= 3) { p->grid = shown; p->target = 0.0; }
        else p->grid = shown - 0.8 * e;
        p->off_grid = 0;
    }
    had = shown - ready;
    if (!p->seen || had < p->lead) p->lead = fmax(had, p->least);
    p->seen++;
    if (target > 0.0) {
        double by = (shown - target) / p->refresh;
        if (by > 0.5) p->after++; else if (by < -0.5) p->before++; else p->on_it++;
        had = target - ready;
        if (had >= p->lead) show_came(p, (int)floor(by + 0.5), had, had < p->lead + 0.5 * p->refresh);
    }
    if (tail && !late && due > 0.0) {
        double ms = (ready - due) * 1000.0;
        int i, b = (int)floor((ms - SHOW_FROM) * 4.0);
        p->bins[b < 0 ? 0 : b >= SHOW_BINS ? SHOW_BINS - 1 : b] += 1.0f;
        p->all += 1.0f;
        if (p->all >= SHOW_FORGET) { for (i = 0; i < SHOW_BINS; i++) p->bins[i] *= 0.5f; p->all *= 0.5f; }
        if (++p->counted % 30 == 0) show_hold(p, period);
    }
}

/* The time to ask for a frame that is due at `due` and about to be swapped,
 * and the refresh that is meant; 0: nothing, show it when it is ready. */
static inline double show_ask(PaceShow *p, double due, double period, double *target)
{
    double t, n, by;
    *target = 0.0;
    if (due <= 0.0 || period <= 0.0 || p->refresh <= 0.0 || p->seen < SHOW_LEARN || p->counted < SHOW_LEARN) {
        p->target = 0.0;
        return 0.0;
    }
    n = floor(period / p->refresh + 0.5);
    by = due + p->hold;
    if (p->target > 0.0 && n >= 1.0 && fabs(period - n * p->refresh) < 0.02 * period
        && fabs(due - p->due - period) < 0.001) {
        t = show_near(p, p->target + n * p->refresh);
        if (t < by) t += p->refresh;
        else if (t > by + (1.0 + SHOW_SLACK) * p->refresh) t -= p->refresh;
    } else {
        t = show_near(p, by);
        if (t < by) t += p->refresh;
    }
    p->due = due;
    p->target = *target = t;
    p->asked++;
    p->hold_sum += t - due;
    return t - 0.5 * p->refresh - p->ahead;
}

static inline int show_line(const PaceShow *p, char *out, size_t n)
{
    unsigned long all = p->on_it + p->after + p->before;
    if (!p->asked || !all) return 0;
    snprintf(out, n, "show times: %lu frames asked for, %.1f ms after due; shown at the refresh meant %.2f%% "
             "(later %lu, earlier %lu); 98 in 100 ready by %+.1f ms, the system needs %.1f ms before a refresh; "
             "asked for %.1f ms earlier (changed %u times%s)",
             p->asked, 1000.0 * p->hold_sum / (double)p->asked, 100.0 * (double)p->on_it / (double)all,
             p->after, p->before, p->ready * 1000.0, p->lead * 1000.0,
             p->ahead * 1000.0, p->moved, p->as_it_is ? ", as far as helps" : "");
    return 1;
}

#endif
