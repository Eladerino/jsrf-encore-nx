/* tests/menu_pause -- D1's pure decisions (port/menu_pause.h),
 * driven without the game.
 *
 * hold:   the hold needs the menu open and the row on; a build with
 *         no menu (-1) never holds.
 * guest:  a fake guest loop that presents while the flag toggles --
 *         while held its frame counter does not move, the host's
 *         redraw counter does, and no vblank is delivered.
 * clock:  after release the grid is re-anchored: the first delivery
 *         lands one period after release (delta under one frame
 *         from the re-anchor point, never a burst of late ticks).
 * late:   the shipped advance rule the release reuses -- catch up
 *         under four periods late, re-anchor beyond that.
 * freeze: row 991's APU freeze, driven as a fake pipeline -- a
 *         voice position that advances only when the gate allows,
 *         and the D5 gain stage at the output: while held the
 *         position does not move and the output ramps to 0 in
 *         exactly 10 ms; on release it resumes and ramps back.
 */
#include <stdio.h>
#include <string.h>
#include "menu_pause.h"
#include "audio_gain.h"   /* D5: the output stage the freeze ramps */

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    printf("  FAIL: %s (line %d)\n", #cond, __LINE__); fails++; } } while (0)
static int feq(float a, float b) { float d = a - b; return (d < 0 ? -d : d) < 1e-6f; }

static void case_hold(void)
{
    CHECK(menu_pause_should_hold(1, 1) == 1);
    CHECK(menu_pause_should_hold(1, 0) == 0);
    CHECK(menu_pause_should_hold(0, 1) == 0);
    CHECK(menu_pause_should_hold(-1, 1) == 0);   /* no menu in this build */
    CHECK(menu_pause_vblank_deliver(0) == 1);
    CHECK(menu_pause_vblank_deliver(1) == 0);
    printf("hold: menu open and row on only, no-menu never holds\n");
}

/* A fake guest loop: each iteration is one guest frame -- a present
 * and one grid tick per period. While the hold flag is on, the
 * present hook keeps the guest in the redraw loop: the host redraws
 * the menu over the last frame, the guest frame never completes. */
static void case_guest(void)
{
    const uint64_t P = 16666667ull;   /* one frame at 60 Hz */
    MenuPauseClock clk;
    uint64_t now = 0;
    unsigned long delivered = 0, guest_frames = 0, host_redraws = 0;
    unsigned long delivered_at_hold = 0, swallowed_at_hold = 0;
    int i;

    menu_pause_clock_init(&clk, P);

    /* Five frames of play. */
    for (i = 0; i < 5; i++) {
        now += P;
        delivered += menu_pause_clock_tick(&clk, 0, now);
        guest_frames++;
    }
    CHECK(guest_frames == 5);
    delivered_at_hold = delivered;
    swallowed_at_hold = clk.swallowed;

    /* The menu opens with the row on: ten periods in the menu. The
     * guest is held in its present hook -- it redraws, it does not
     * present a new frame, and no vblank is delivered to it. */
    for (i = 0; i < 10; i++) {
        int held = menu_pause_should_hold(1, 1);
        now += P;
        delivered += menu_pause_clock_tick(&clk, held, now);
        host_redraws++;                 /* the menu over the last frame */
        /* guest_frames does not move: the game is paused. */
    }
    CHECK(guest_frames == 5);
    CHECK(host_redraws == 10);
    CHECK(delivered == delivered_at_hold);            /* none delivered */
    CHECK(clk.swallowed - swallowed_at_hold == 10);   /* all swallowed */

    /* Release: re-anchor, then the guest runs again. */
    menu_pause_clock_release(&clk, now);
    {
        uint64_t release_at = now;
        unsigned long before = delivered;
        /* Nothing before the re-anchored due time... */
        now = release_at + P - 1;
        delivered += menu_pause_clock_tick(&clk, 0, now);
        CHECK(delivered == before);
        /* ...one delivery at it (delta: exactly one frame)... */
        now = release_at + P;
        delivered += menu_pause_clock_tick(&clk, 0, now);
        CHECK(delivered == before + 1);  /* exactly one step, no burst */
        /* ...and nothing more inside the same period. */
        now = release_at + P + P / 2;
        delivered += menu_pause_clock_tick(&clk, 0, now);
        CHECK(delivered == before + 1);
    }
    printf("guest: held guest presents nothing, host redraws, no vblank while held\n");
    printf("clock: first delivery after release within one period, single step\n");
}

static void case_late(void)
{
    const uint64_t P = 16666667ull;
    MenuPauseClock clk;
    menu_pause_clock_init(&clk, P);
    /* Anchor, then arrive 3 periods late: catch up by one period. */
    CHECK(menu_pause_clock_tick(&clk, 0, 1000) == 0);
    CHECK(clk.next_ns == 1000 + P);
    CHECK(menu_pause_clock_tick(&clk, 0, 1000 + 4 * P) == 1);
    CHECK(clk.next_ns == 1000 + 2 * P);
    /* Arrive 10 periods late: re-anchor at now + period. */
    {
        uint64_t now = 1000 + 20 * P;
        CHECK(menu_pause_clock_tick(&clk, 0, now) == 1);
        CHECK(clk.next_ns == now + P);
    }
    printf("late: catch up under four periods, re-anchor beyond\n");
}

/* Row 991's freeze, at the level the pure decisions allow: a fake
 * voice (a play position advancing one frame per voice-processor
 * step) behind the gate apu_core.c uses, and the D5 stage fed the
 * target apu_core.c computes. This proves the gate decision, the
 * target decision and the ramp timing; the one line it cannot prove
 * is se_frame's call itself. */
static void case_freeze(void)
{
    const int FRAME = 256;              /* samples per VP frame */
    AudioGain g = { 0.0f, 0 };
    int16_t buf[2];
    long pos = 0;
    int i;
    float target;

    /* Menu open, pause off: the voice advances, and MUSIC WHILE
     * MENU OPEN (the duck at half) applies -- target 0.5 at full
     * volume. */
    target = audio_gain_target(100, 0, 1, AUDIO_DUCK_HALF, 0, 1, 0);
    CHECK(feq(target, 0.5f));
    for (i = 0; i < 3; i++)
        if (!menu_pause_apu_freeze(0)) pos += FRAME;
    CHECK(pos == 3 * FRAME);
    buf[0] = buf[1] = 20000;
    audio_gain_apply(&g, buf, 1, target);   /* first call seeds the ramp */
    CHECK(feq(g.cur, 0.5f));

    /* The hold engages. The freeze stands over the duck -- target 0
     * for every duck -- the voice does not advance a sample in ten
     * frames, and the output reaches silence in exactly the 10 ms
     * ramp (480 samples at the output's rate). */
    CHECK(feq(audio_gain_target(100, 0, 1, AUDIO_DUCK_FULL, 0, 1, 1), 0.0f));
    CHECK(feq(audio_gain_target(100, 0, 1, AUDIO_DUCK_HALF, 0, 1, 1), 0.0f));
    CHECK(feq(audio_gain_target(100, 0, 1, AUDIO_DUCK_OFF, 0, 1, 1), 0.0f));
    for (i = 0; i < 10; i++)
        if (!menu_pause_apu_freeze(1)) pos += FRAME;
    CHECK(pos == 3 * FRAME);
    target = audio_gain_target(100, 0, 1, AUDIO_DUCK_HALF, 0, 1, 1);
    for (i = 0; i < AUDIO_GAIN_RAMP_SAMPLES / 2 - 1; i++) {
        buf[0] = buf[1] = 20000;
        audio_gain_apply(&g, buf, 1, target);
    }
    CHECK(g.cur > 0.0f);                /* still ramping just before 10 ms */
    buf[0] = buf[1] = 20000;
    audio_gain_apply(&g, buf, 1, target);
    CHECK(feq(g.cur, 0.0f));            /* silent at exactly 10 ms */
    CHECK(buf[0] == 0 && buf[1] == 0);

    /* Release, the menu still open: the voice resumes from the same
     * sample, and the gain ramps back to the duck target. */
    for (i = 0; i < 2; i++)
        if (!menu_pause_apu_freeze(0)) pos += FRAME;
    CHECK(pos == 5 * FRAME);
    target = audio_gain_target(100, 0, 1, AUDIO_DUCK_HALF, 0, 1, 0);
    for (i = 0; i < AUDIO_GAIN_RAMP_SAMPLES; i++) {
        buf[0] = buf[1] = 20000;
        audio_gain_apply(&g, buf, 1, target);
    }
    CHECK(feq(g.cur, 0.5f));
    printf("freeze: voices stand still while held, output ramps to 0 in 10 ms and back on release\n");
}

int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "hold")) case_hold();
    else if (!strcmp(c, "guest")) case_guest();
    else if (!strcmp(c, "late")) case_late();
    else if (!strcmp(c, "freeze")) case_freeze();
    else { printf("unknown case '%s'\n", c); return 2; }
    if (fails) { printf("%s: %d failure(s)\n", c, fails); return 1; }
    return 0;
}
