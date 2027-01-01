#include "check.h"
#include "nv2a_pace_meter.h"

#define T60 (1.0 / 60.0)
static PaceMeter m;
static uint64_t s_id;
static double s_t0 = 1000.0;

/* Frame n of a run: due at n sixtieths, shown at `at` refreshes after that,
 * ready `ready` ms from due. at < 0: never shown. */
static void frame(int arm, int n, double refresh, double at, double ready, int late)
{
    PmFrame f;
    PmFrame *p;
    memset(&f, 0, sizeof f);
    f.id = ++s_id; f.arm = arm; f.counted = 1; f.late = late;
    f.due = s_t0 + n * T60; f.period = T60; f.refresh = refresh;
    f.swapped = f.due + 0.001;
    pm_swapped(&m, &f);
    p = pm_at(&m, m.n - 1);
    p->ready = f.due + ready / 1000.0;
    p->shown = at < 0.0 ? PM_PENDING : f.due + at * refresh;
    pm_settle(&m);
}
static void fresh(void) { memset(&m, 0, sizeof m); }

int main(void)
{
    char line[512];
    int i;
    PmArm *a = &m.arm[PM_OLD], *b = &m.arm[PM_NEW];
    printf("pace_tail meter\n");

    fresh();
    for (i = 0; i < 100; i++) frame(PM_NEW, i, T60, 2.0, -4.0, 0);
    CHECK(b->frames == 100 && b->right == 99 && !b->longer && !b->shorter && !b->never,
          "an even run at 60 Hz: every frame shown for one refresh");
    CHECK(b->ready_ok == 100 && fabs(pm_ready_by(b, 0.5) + 4.0) < 0.3, "and ready 4 ms early");
    CHECK(a->frames == 0 && !pm_line(&m, PM_OLD, line, sizeof line), "nothing on the other order's account");
    CHECK(pm_line(&m, PM_NEW, line, sizeof line) && strstr(line, "shown for the right time 100.00%")
          && strstr(line, "display 60.0 Hz"), "%s", line);

    fresh();
    for (i = 0; i < 100; i++) frame(PM_OLD, i, 1.0 / 120.0, 3.0, 4.0, 0);
    CHECK(a->right == 99 && a->ready_ok == 0, "at 120 Hz two refreshes are right; 4 ms late is not in time");

    fresh();            /* frame 50 comes a refresh late: 49 stays on for two, 50 for none */
    for (i = 0; i < 100; i++) frame(PM_OLD, i, T60, i == 50 ? -1.0 : 2.0, 1.0, 0);
    CHECK(a->never == 1 && a->longer == 1 && a->right == 97 && a->frames == 100,
          "a frame that is replaced: never shown, and the one before it too long");

    fresh();
    for (i = 0; i < 100; i++) frame(PM_OLD, i, T60, i >= 50 ? 3.0 : 2.0, 1.0, i == 50);
    CHECK(a->longer == 1 && a->longer_late == 1 && a->right == 98, "one the game was late with is told apart");

    fresh();
    for (i = 0; i < 100; i++) frame(i < 50 ? PM_OLD : PM_NEW, i, T60, 2.0, 0.0, 0);
    CHECK(a->right + b->right == 98, "the step from one order to the other is nobody's");

    fresh();            /* no answers at all: nothing hangs, nothing is made up */
    for (i = 0; i < 100; i++) frame(PM_OLD, i, T60, -1.0, 0.0, 0);
    CHECK(m.n == PM_RING && a->unknown == 100 - PM_RING && !a->right && !a->never, "without answers nothing is claimed");
    pm_drop(&m);
    CHECK(m.n == 0 && m.last.id == 0, "a new window drops what was under way");

    { PmTurn t = { 0, 0 };
      int counted, ended, arm, ends = 0, skipped = 0, seq[5], s = 0, was = -1;
      for (i = 0; i < 4 * 600; i++) {
          arm = pm_turn(&t, 2, 600, &counted, &ended);
          ends += ended; skipped += !counted;
          if (arm != was && s < 5) { seq[s++] = arm; was = arm; }
      }
      CHECK(s == 3 && seq[0] == PM_OLD && seq[1] == PM_NEW && seq[2] == PM_OLD && ends == 3,
            "comparing goes old, new, new, old");
      CHECK(skipped == 3 * PM_SETTLE, "and leaves out the second after each change");
      for (i = 0; i < 10; i++) if (pm_turn(&t, 1, 600, &counted, &ended) != PM_NEW) break;
      CHECK(i == 10, "asked for one order, it is that one"); }
    return failures != 0;
}
