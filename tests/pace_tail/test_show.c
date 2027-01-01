#include "check.h"
#include "nv2a_pace_show.h"

#define R (1.0 / 120.0)
#define F (1.0 / 60.0)
static PaceShow p;
static double due = 50.0, target, on;    /* on: how long after due the last was for */
/* A frame finished `ready` ms after it is due and shown at its refresh, or
 * `by` refreshes from it; without one, lead ms after it was finished. */
static void frame(double ready, double by, double lead)
{
    double at = due + ready / 1e3, shown;
    (void)show_ask(&p, due, F, &target);
    shown = target > 0.0 ? target + by * R : at + lead / 1e3;
    show_learn(&p, R, due, F, at, shown, target, 1, 0);
    on = target - due;
    due += F;
}
int main(void)
{
    double t, was;
    int i;
    printf("pace_tail show\n");
    CHECK(show_ask(&p, due, F, &target) == 0.0 && target == 0.0, "nothing known: nothing asked for");
    /* Every frame finished 6 ms before a refresh. */
    for (i = 0; i < SHOW_LEARN; i++) frame(2.0, 0.0, 6.0);
    CHECK(!p.asked && fabs(p.lead - 0.006) < 1e-6, "a second of frames to learn from: the system needs %.1f ms", p.lead * 1e3);
    t = show_ask(&p, due, F, &target);
    CHECK(t > 0.0 && fabs(target - t - R / 2) < 1e-9, "then half a refresh before the one meant");
    CHECK(target >= due + 0.008 && target < due + 0.00826 + R && fabs(show_wrap(target - p.grid, R)) < 1e-6,
          "which is the first that %.1f ms after due allows", (target - due) * 1e3);
    for (i = 0; i < 300; i++) frame(2.0, 0.0, 0.0);
    CHECK(p.on_it == 300 && !p.after && !p.before && fabs(p.hold - 0.00825) < 0.0003, "frames where they were meant change nothing");
    was = p.lead;
    for (i = 0; i < 9; i++) { frame(2.0, 1.0, 0.0); frame(2.0, 0.0, 0.0); }
    CHECK(p.lead == was && !p.ahead, "late with %.1f ms to spare: the system's business", on * 1e3 - 2.0);
    for (i = 0; i < 2; i++) { frame(9.5, 1.0, 0.0); frame(2.0, 0.0, 0.0); }
    CHECK(p.lead == was && !p.ahead, "two late ones with just enough are, too");
    for (i = 0; i < SHOW_FORGET; i++) frame(2.0, 0.0, 0.0);
    for (i = 0; i < 2; i++) { frame(9.5, 1.0, 0.0); frame(2.0, 0.0, 0.0); }
    CHECK(p.lead == was && !p.ahead, "and forgotten in time");
    frame(9.5, 1.0, 0.0); frame(2.0, 0.0, 0.0);
    CHECK(p.lead == was && p.ahead > 0.0, "three are not: asked for %.1f ms earlier", p.ahead * 1e3);
    t = show_ask(&p, due, F, &target);
    CHECK(fabs(target - t - R / 2 - p.ahead) < 1e-9, "than half a refresh before the one meant");
    for (i = 0; i < 20; i++) frame(2.0, 0.0, 0.0);
    for (i = 0; i < 3; i++) { frame(9.5, 1.0, 0.0); frame(9.5, 1.0, 0.0); frame(2.0, 0.0, 0.0); }
    CHECK(p.lead > was && p.lead < was + R / 2 + 0.0006, "three more: it needs %.1f ms", p.lead * 1e3);
    was = p.lead;
    for (i = 0; i < 300; i++) frame(2.0, 0.0, 0.0);
    frame(11.0, 0.0, 0.0);
    CHECK(p.lead == was, "and that stays");
    for (i = 0; i < 300; i++) frame(9.0, 0.0, 0.0);
    CHECK(p.ready > 0.0089 && on >= 0.009 + was && p.hold <= 1.5 * F + 1e-9, "frames finished later are held longer (%.1f ms)", on * 1e3);
    for (i = 0; i < 6000; i++) frame(2.0, 0.0, 0.0);
    CHECK(p.ready < 0.0026, "and shorter again once they aren't (%.1f ms)", on * 1e3);
    was = target; due += 0.005;
    (void)show_ask(&p, due, F, &target);
    CHECK(target >= due + p.hold && target < due + p.hold + R, "the game's clock jumps: picked afresh");
    /* The game's clock and the display's drift: one change, and not to and fro. */
    { int changes = 0; double last = target;
      for (i = 0; i < 2000; i++) {
          due += F + 4e-6 + (i % 2 ? 2e-5 : -2e-5);
          (void)show_ask(&p, due, F, &target);
          changes += fabs(target - last - 2 * R) > R / 2;
          last = target;
      }
      CHECK(changes == 1, "a drift of one refresh in %d frames: %d change", 2000, changes); }
    /* Every frame a refresh after the one meant, whatever is done. */
    due = target; p.target = 0.0;
    for (i = 0; i < 100; i++) frame(2.0, 0.0, 0.0);
    was = p.lead;
    for (i = 0; i < 2000; i++) frame(2.0, 1.0, 0.0);
    CHECK(p.as_it_is && !p.ahead && p.off == 1 && p.lead == was, "all late by one: no longer for it, and left alone after %u tries", p.moved);
    show_forget_display(&p);
    CHECK(show_ask(&p, due, F, &target) == 0.0, "another display: learned again");
    return failures != 0;
}
