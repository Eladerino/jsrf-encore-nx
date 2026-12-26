/* Run with: python tests/rcam_turn/run.py
 *
 * The right-stick camera made on the game's own camera, without the game:
 * port/rcam_turn.c as it is (the turn round the skater, the tilt, the eye
 * brought in to a wall, Tracking's heading hold), and a model of a smoothed
 * follow camera (the eye drawn a fifth of the way each frame to a point a
 * set distance from the skater, on the line to the eye it keeps), to show
 * what the turn does to it over frames. Each
 * case is its own run; run.py checks the exit and the log.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rcam_turn.h"

#define PI 3.14159265358979

static void check(int ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "FAIL %s\n", what);
        exit(1);
    }
}

static void near(double got, double want, double tol, const char *what)
{
    if (fabs(got - want) > tol) {
        fprintf(stderr, "FAIL %s: %.5f, not %.5f\n", what, got, want);
        exit(1);
    }
}

/* The heading the game takes from the eye to what it looks at: atan2 of
 * x over z, radians here (the game's 0x10000 a turn). */
static double heading(const float eye[3], const float at[3])
{
    return atan2((double)at[0] - eye[0], (double)at[2] - eye[2]);
}

static double wrap(double a)
{
    while (a > PI) a -= 2 * PI;
    while (a < -PI) a += 2 * PI;
    return a;
}

static double dist(const float a[3], const float b[3])
{
    double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrt(x * x + y * y + z * z);
}

static void case_turn(void)
{
    const float at[3] = { 10, 2, -4 };
    float eye[3] = { 10, 6, -39 }, start[3];
    int i;
    memcpy(start, eye, sizeof eye);
    /* Behind the skater, looking along +z; a quarter turn to the right
     * looks along +x (the right of +z in this left-handed world). */
    rcam_turn_about(eye, at, (float)(PI / 2));
    near(eye[0], 10 - 35, 1e-3, "a quarter turn right: the eye goes to the left side");
    near(eye[2], -4, 1e-3, "and level with the skater");
    near(eye[1], 6, 1e-6, "the height is kept");
    near(heading(eye, at), PI / 2, 1e-5, "the view looks along +x");
    for (i = 0; i < 3; i++) rcam_turn_about(eye, at, (float)(PI / 2));
    near(dist(eye, start), 0, 1e-3, "four quarter turns come back");
    /* Small turns, as the stick makes them a frame at a time: the heading
     * moves by each turn and the distance stays. */
    for (i = 0; i < 360; i++) {
        double h0 = heading(eye, at), d0 = dist(eye, at);
        float yaw = (float)(0.0433 * sin(i * 0.05));
        rcam_turn_about(eye, at, yaw);
        near(wrap(heading(eye, at) - h0), yaw, 1e-4, "the heading moves by the turn");
        near(dist(eye, at), d0, 1e-3, "the distance stays");
    }
    fprintf(stderr, "turn: right is right, the heading follows, nothing drifts\n");
}

static void case_tilt(void)
{
    const float tgt[3] = { 0, 10, 0 };
    float eye[3], h0;
    double el;
    /* 30 units behind, 10 up: elevation atan(1/3). */
    eye[0] = 0; eye[1] = 20; eye[2] = -30;
    h0 = (float)heading(eye, tgt);
    rcam_tilt_about(tgt, eye, 0.2f, -0.30f, 1.2f);
    el = atan2(eye[1] - tgt[1], sqrt(eye[0] * eye[0] + eye[2] * eye[2]));
    near(el, atan2(10, 30) - 0.2, 1e-5, "looking up lowers the eye by the pitch");
    near(dist(eye, tgt), sqrt(1000.0), 1e-3, "at the same distance");
    near(heading(eye, tgt), h0, 1e-6, "facing the same way");
    rcam_tilt_about(tgt, eye, 5.0f, -0.30f, 1.2f);
    el = atan2(eye[1] - tgt[1], sqrt(eye[0] * eye[0] + eye[2] * eye[2]));
    near(el, -0.30, 1e-5, "no lower than the least elevation");
    rcam_tilt_about(tgt, eye, -5.0f, -0.30f, 1.2f);
    el = atan2(eye[1] - tgt[1], sqrt(eye[0] * eye[0] + eye[2] * eye[2]));
    near(el, 1.2, 1e-5, "no higher than the most");
    /* An eye the game put below the least: a tilt never forces it up past
     * where it started. */
    eye[0] = 0; eye[1] = 10 - 30 * tanf(0.5f); eye[2] = -30;
    rcam_tilt_about(tgt, eye, 0.1f, -0.30f, 1.2f);
    el = atan2(eye[1] - tgt[1], sqrt(eye[0] * eye[0] + eye[2] * eye[2]));
    near(el, -0.5, 1e-4, "an eye below the least stays where the game put it");
    /* Straight overhead: no tilt. */
    eye[0] = 0; eye[1] = 40; eye[2] = 0;
    rcam_tilt_about(tgt, eye, 0.3f, -0.30f, 1.2f);
    near(eye[1], 40, 1e-6, "straight above, no tilt");
    fprintf(stderr, "tilt: up lowers the eye, within its limits\n");
}

static void case_pull_in(void)
{
    const float tgt[3] = { 0, 0, 0 };
    float eye[3] = { 0, 0, -20 };
    check(rcam_pull_in(tgt, eye, 1.0, 0.5, 2.0) && eye[2] == -20, "an open line leaves the eye");
    check(rcam_pull_in(tgt, eye, 0.5, 0.5, 2.0), "a wall half way: room");
    near(eye[2], -9.5, 1e-4, "brought in to half a unit short of the wall");
    eye[2] = -20;
    check(!rcam_pull_in(tgt, eye, 0.1, 0.5, 2.0) && eye[2] == -20,
          "a wall at two units: no room, the eye left for the caller");
    eye[2] = -20;
    check(!rcam_pull_in(tgt, eye, 0.0, 0.5, 2.0), "a wall at the target: no room");
    fprintf(stderr, "pull_in: in front of the wall, or no room\n");
}

static void case_hold(void)
{
    RcamHold h = { 0, 0 };
    int i;
    /* A turn with the left stick held: held at the heading from before
     * it, through the turn and after the right stick is let go. */
    check(!rcam_hold_step(&h, 0, 1, 0, 100), "no turn yet: no hold");
    check(rcam_hold_step(&h, 1, 1, 0, 1200) && h.heading == 1200, "held from the turn's start");
    for (i = 0; i < 40; i++)
        check(rcam_hold_step(&h, 1, 1, 0, 1200 + 50 * i) && h.heading == 1200, "through the turn");
    for (i = 0; i < 40; i++)
        check(rcam_hold_step(&h, 0, 1, 0, 9000) && h.heading == 1200, "right stick let go, left still held");
    /* A second turn under the same hold keeps the first course. */
    check(rcam_hold_step(&h, 1, 1, 0, 9000) && h.heading == 1200, "a second turn keeps the first course");
    /* Letting go of the left stick ends it; the next push is not held. */
    check(!rcam_hold_step(&h, 0, 0, 0, 9000), "left stick let go: hold ends");
    check(!rcam_hold_step(&h, 0, 1, 0, 9000), "a new push goes where the camera looks");
    /* A turn made at rest holds nothing until the left stick is pushed
     * during it, and then from that heading. */
    check(!rcam_hold_step(&h, 1, 0, 0, 500), "turning at rest: no hold");
    check(rcam_hold_step(&h, 1, 1, 0, 700) && h.heading == 700, "pushed during the turn: held from there");
    /* The L trigger ends it. */
    check(!rcam_hold_step(&h, 1, 1, 1, 700), "the L trigger ends the hold");
    fprintf(stderr, "hold: from a turn's start, while the left stick stays held\n");
}

/* A model of a smoothed follow camera, not the game's measured one: each
 * frame the kept eye moves a fifth of the way to the point R from the
 * skater on the line to it. Turned round the skater before that step, a
 * frame at a time, to show the turn the stick makes adds up and stays,
 * whatever the game's real smoothing turns out to be like this. */
#define TETHER_R 35.0f
static void tether(float kept[3], const float at[3])
{
    float dx = kept[0] - at[0], dz = kept[2] - at[2], d = sqrtf(dx * dx + dz * dz);
    float want[3];
    want[0] = at[0] + dx / d * TETHER_R;
    want[1] = at[1] + 6;
    want[2] = at[2] + dz / d * TETHER_R;
    kept[0] += (want[0] - kept[0]) * 0.2f;
    kept[1] += (want[1] - kept[1]) * 0.2f;
    kept[2] += (want[2] - kept[2]) * 0.2f;
}

static void case_tether(void)
{
    float at[3] = { 0, 0, 0 }, kept[3] = { 0, 6, -TETHER_R };
    const float yaw_rate = 2.6f;        /* the right-stick camera's full-stick turn, radians a second */
    double h0 = heading(kept, at), turned;
    int i;
    /* Standing still, a second at full stick: the camera goes round by
     * the stick's rate and stays there, at the tether's distance. */
    for (i = 0; i < 60; i++) {
        rcam_turn_about(kept, at, yaw_rate / 60.0f);
        tether(kept, at);
    }
    turned = wrap(heading(kept, at) - h0);
    near(turned, wrap(2.6), 1e-3, "a second at full stick turns 2.6 radians");
    near(sqrt(kept[0] * kept[0] + kept[2] * kept[2]), TETHER_R, 1e-2, "at the tether's distance");
    for (i = 0; i < 300; i++) tether(kept, at);
    near(wrap(heading(kept, at) - h0), wrap(2.6), 1e-3, "let go, standing: it stays where it was put");
    /* Then skating along +x: the tether brings it in behind, by itself. */
    for (i = 0; i < 600; i++) {
        at[0] += 0.8f;
        tether(kept, at);
    }
    near(heading(kept, at), PI / 2, 0.05, "skating, it swings in behind the skater");
    fprintf(stderr, "tether: turned %.3f in a second, stays, swings behind when skating\n", turned);
}

/* STAYS PUT: nothing until the first turn; then the direction, whatever the
 * camera does, by the short way round. */
static void case_stay(void)
{
    RcamStay s = { 0, 0 };
    check(rcam_stay_step(&s, 0, 1.0f) == 0 && !s.set, "no turn yet: nothing held");
    near(rcam_stay_step(&s, 0.5f, 1.0f), 0.5, 1e-6, "the first turn holds from where the camera looks");
    near(rcam_stay_step(&s, 0, 0.2f), 1.3, 1e-6, "the camera swings: turned back to it");
    near(rcam_stay_step(&s, 0.1f, 0.2f), 1.4, 1e-6, "another turn moves what is held");
    s.at = 3.1f;
    near(rcam_stay_step(&s, 0, -3.1f), 6.2 - 2 * PI, 1e-5, "the short way round");
    near(rcam_wrap(7), 7 - 2 * PI, 1e-5, "wrapped");
    fprintf(stderr, "stay: held from the first turn on, the short way round\n");
}

/* BACK AS YOU SKATE where the camera does not trail by itself: as far as a
 * tether does, by the distance skated. */
static void case_trail(void)
{
    float at[3] = { 0, 0, 0 }, eye[3] = { -35, 0, 0 }, turn = (float)(PI / 2);
    int i;
    check(rcam_trail(1.0f, 0, 35) == 1.0f, "standing still, nothing goes");
    check(rcam_trail(1.0f, 1, 0) == 1.0f, "no distance to go by: left as it is");
    for (i = 0; i < 100; i++) {                 /* skating along +z, a rope 35 long */
        float d;
        at[2] += 0.8f;
        d = sqrtf(eye[0] * eye[0] + (eye[2] - at[2]) * (eye[2] - at[2]));
        eye[0] *= 35 / d; eye[2] = at[2] + (eye[2] - at[2]) * 35 / d;
        turn = rcam_trail(turn, 0.8f, 35);
        near(turn, heading(eye, at), 0.02, "as a rope trails");
    }
    check(turn < 0.25f && rcam_trail(-1.0f, 5, 35) > -1.0f, "it goes, from either side");
    fprintf(stderr, "trail: as a tether does, by the distance skated\n");
}

static void case_close(void)
{
    const float tgt[3] = { 5, 14, 5 };
    float eye[3] = { 5, 18, -33 }, e[3];
    memcpy(e, eye, sizeof e); rcam_close(tgt, e, 0, 0, 0, -0.3f);
    check(memcmp(e, eye, sizeof e) == 0, "none of it: the eye as it was");
    rcam_close(tgt, e, 0, 0, 1, -0.3f);
    near(e[2], 5 - 38 * 0.78, 1e-4, "nearer"); near(e[1], 18 * 0.8, 1e-4, "lower over the skater");
    near(heading(e, tgt), heading(eye, tgt), 1e-6, "looking the same way");
    memcpy(e, eye, sizeof e); rcam_close(tgt, e, 0, 0, 0.5f, -0.3f);
    near(e[2], 5 - 38 * 0.89, 1e-4, "half of it on");
    /* 40 up: the eye has risen 20, and half of that is taken back, no
     * lower than the limit. */
    { const float up[3] = { 5, 54, 5 }; float a[3] = { 5, 48, -33 };
      rcam_close(up, a, 40, 20, 1, -0.6f); near(a[1], 48 - 1.6 - 10, 1e-3, "half the air lift");
      a[1] = 48; a[2] = -33; rcam_close(up, a, 40, 60, 1, -0.3f);
      near(atan2(a[1] - 54, 5 - a[2]), -0.3, 1e-4, "no lower than the limit"); }
    fprintf(stderr, "close: nearer and lower, the same way round\n");
}

int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "turn")) case_turn();
    else if (!strcmp(c, "tilt")) case_tilt();
    else if (!strcmp(c, "pull_in")) case_pull_in();
    else if (!strcmp(c, "hold")) case_hold();
    else if (!strcmp(c, "tether")) case_tether();
    else if (!strcmp(c, "stay")) case_stay();
    else if (!strcmp(c, "trail")) case_trail();
    else if (!strcmp(c, "close")) case_close();
    else {
        fprintf(stderr, "unknown case '%s'\n", c);
        return 2;
    }
    return 0;
}
