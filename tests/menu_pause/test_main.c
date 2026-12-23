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
 * freeze: row 991's APU freeze as reworked (Review 2), driven as
 *         a fake pipeline -- a moving wave behind the gate
 *         apu_core.c uses, and the D5 gain stage at the output:
 *         the voices keep playing while the output ramps down,
 *         the freeze engages only at silence (no click at the
 *         edge), the retire pass runs while frozen, and on
 *         release the voices resume at once, gain ramping back.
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

/* Row 991's freeze as reworked, at the level the pure decisions
 * allow: a fake voice processor putting out a moving wave (a
 * triangle at near full scale, WAVE_STEP the largest step it can
 * take in one sample), stepped in 32-sample VP frames -- a VP
 * frame is 32 samples; 256 is the output chunk the monitor frame
 * hands the sink -- behind the gate apu_core.c uses, and the D5
 * stage fed the target apu_core.c computes. The hold is sampled
 * once per VP frame, as se_frame samples it into s_frame_held,
 * and that one sample feeds both the gate and the target; the
 * stage ramps per sample.
 *
 * What this proves (Review 2, row 991 item 4): the freeze does not
 * engage while the gain is still ramping, so the fade has a signal
 * to fade and the output step at the hold edge stays within the
 * wave's own step plus one ramp step of full scale -- no click.
 * The control run below drives the same pipeline with the gate as
 * first built (freeze the moment the hold engages) and shows the
 * full-scale step this case exists to catch. While frozen, the
 * model counts the retire-only passes apu_core.c runs in place of
 * the full frame. The one line it cannot prove is se_frame's call
 * itself. */
#define VP_FRAME 32             /* samples per voice-processor frame */
#define WAVE_STEP 240           /* the fake wave's largest 1-sample step */

static int16_t fake_wave(long i)
{
    long ph = i % 512;
    long tri = ph < 256 ? ph : 511 - ph;    /* 0..255 */
    return (int16_t)((tri - 128) * WAVE_STEP);
}

typedef struct {
    AudioGain gain;
    int held;
    int held_frame;             /* the hold, sampled once per VP frame */
    int frozen;                 /* the gate, sampled per VP frame */
    long pos;                   /* voice position, in samples */
    long retire_passes;         /* retire-only passes while frozen */
    int16_t prev_out;
    int max_step;
} FakePipeline;

static void fake_run(FakePipeline *fp, long samples, long *sample_no,
                     int old_gate)
{
    int16_t buf[2];
    long i;
    for (i = 0; i < samples; i++, (*sample_no)++) {
        float target;
        int step;
        if (*sample_no % VP_FRAME == 0) {
            /* se_frame samples the hold once, at the top of the
             * frame, and both the voice gate and (through the
             * monitor frame) the gain target read that one value
             * for the whole frame -- so the model latches it too.
             * Feeding the target the live flag instead would let
             * the gain ramp for up to a frame against a still
             * gated input on release, a step the real pipeline
             * cannot take. */
            fp->held_frame = fp->held;
            fp->frozen = old_gate ? fp->held_frame
                                  : menu_pause_apu_freeze(fp->held_frame,
                                                          fp->gain.cur == 0.0f);
            if (!fp->frozen) fp->pos += VP_FRAME;
            else fp->retire_passes++;
        }
        buf[0] = buf[1] = fp->frozen ? 0 : fake_wave(*sample_no);
        target = audio_gain_target(100, 0, 1, AUDIO_DUCK_HALF, 0, 1,
                                   fp->held_frame);
        audio_gain_apply(&fp->gain, buf, 1, target);
        step = buf[0] - fp->prev_out;
        if (step < 0) step = -step;
        if (step > fp->max_step) fp->max_step = step;
        fp->prev_out = buf[0];
    }
}

static void case_freeze(void)
{
    /* The step bound for a clean edge: the wave's own step plus
     * one ramp step of full scale (32767 / 480), and rounding. */
    const int EDGE = WAVE_STEP + 32767 / AUDIO_GAIN_RAMP_SAMPLES + 2;
    FakePipeline fp;
    long n = 0, pos_at_hold, samples_to_silence;
    int froze_early = 0;

    /* The target decision, unchanged: while held, the hold's zero
     * stands over every duck. */
    CHECK(feq(audio_gain_target(100, 0, 1, AUDIO_DUCK_FULL, 0, 1, 1), 0.0f));
    CHECK(feq(audio_gain_target(100, 0, 1, AUDIO_DUCK_HALF, 0, 1, 1), 0.0f));
    CHECK(feq(audio_gain_target(100, 0, 1, AUDIO_DUCK_OFF, 0, 1, 1), 0.0f));
    /* The gate itself: held alone is not enough any more. */
    CHECK(menu_pause_apu_freeze(1, 0) == 0);
    CHECK(menu_pause_apu_freeze(1, 1) == 1);
    CHECK(menu_pause_apu_freeze(0, 1) == 0);

    /* Menu open, pause off: settle at the half duck. The first
     * apply seeds the ramp at the target, as the stage does. */
    memset(&fp, 0, sizeof fp);
    fake_run(&fp, 64, &n, 0);
    CHECK(feq(fp.gain.cur, 0.5f));
    CHECK(fp.pos == 64);

    /* The hold engages. From the half duck the ramp has half its
     * span to run: silence at half the 480-sample ramp (240), plus
     * at most one step of the slope's float rounding -- the stage
     * moves cur by the inexact 1/480f each sample, so the iterated
     * subtraction can land a sample late; its contract is the
     * per-sample bound and the exact landing, not the count.
     * Until silence the gate must stay open -- the voices keep
     * playing under the fade -- and the output must reach 0 by
     * the ramp, never by a cut. */
    fp.held = 1;
    pos_at_hold = fp.pos;
    fp.max_step = 0;
    samples_to_silence = -1;
    {
        long i;
        for (i = 0; i < 2048 && !fp.frozen; i++) {
            fake_run(&fp, 1, &n, 0);
            if (fp.frozen && fp.gain.cur != 0.0f) froze_early = 1;
            if (samples_to_silence < 0 && fp.gain.cur == 0.0f)
                samples_to_silence = i + 1;
        }
    }
    CHECK(samples_to_silence >= AUDIO_GAIN_RAMP_SAMPLES / 2);
    CHECK(samples_to_silence <= AUDIO_GAIN_RAMP_SAMPLES / 2 + 1);
    CHECK(!froze_early);                /* never froze over a live gain */
    CHECK(fp.frozen && fp.gain.cur == 0.0f);
    CHECK(fp.pos > pos_at_hold);        /* the voices played through the fade */
    CHECK(fp.max_step <= EDGE);         /* and the edge did not click */

    /* Frozen: the position stands, the retire pass runs in place
     * of the full frame, and the output stays exactly 0. */
    {
        long pos_frozen = fp.pos, passes = fp.retire_passes;
        fake_run(&fp, 320, &n, 0);
        CHECK(fp.pos == pos_frozen);
        CHECK(fp.retire_passes > passes);
        CHECK(fp.prev_out == 0);
    }

    /* Release: the gate opens at the next VP frame, the voice
     * resumes from the same sample, and the gain ramps back to
     * the duck over the same half ramp, again without a step. */
    fp.held = 0;
    fp.max_step = 0;
    fake_run(&fp, VP_FRAME, &n, 0);
    CHECK(!fp.frozen);
    {
        long pos_release = fp.pos;
        fake_run(&fp, AUDIO_GAIN_RAMP_SAMPLES / 2, &n, 0);
        CHECK(fp.pos > pos_release);
        CHECK(feq(fp.gain.cur, 0.5f));
        CHECK(fp.max_step <= EDGE);
    }

    /* Control: the gate as first built -- freeze the moment the
     * hold engages -- cuts the wave at the first VP frame while
     * the gain is still at the duck: a step more than ten times
     * the clean-edge bound, the click this case exists to catch.
     * (The wave's phase at the cut sets the exact size; the bound
     * multiple is what the control proves.) */
    {
        FakePipeline old;
        long m = 0;
        memset(&old, 0, sizeof old);
        fake_run(&old, 64, &m, 1);
        old.held = 1;
        old.max_step = 0;
        fake_run(&old, 512, &m, 1);
        CHECK(old.max_step > 10 * EDGE);
    }
    printf("freeze: no freeze until the fade lands, no click at the edge, stops retire, resume on release\n");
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
