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
 * freeze: row 991's APU freeze as reworked (Reviews 2 and 3),
 *         driven as a fake pipeline -- a moving wave behind the
 *         gate apu_core.c uses, and the D5 gain stage at the
 *         output, applied once per 256-sample chunk as the
 *         monitor frame applies it: the voices keep playing
 *         while the output ramps down, the freeze engages only
 *         at silence (no click at the edge), the retire pass
 *         runs while frozen, and on release the voices resume
 *         at the next chunk boundary, gain ramping back --
 *         at every point in the chunk the release can land.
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
 * take in one sample), stepped in 32-sample VP frames behind the
 * gate apu_core.c uses, filling a 256-sample output chunk -- the
 * chunk the monitor frame hands the sink -- and the D5 stage
 * applied ONCE per chunk, fed the target apu_core.c computes, as
 * mcpx_apu_monitor_frame applies it. The hold is latched once per
 * chunk, at the chunk's first frame, as se_frame latches it into
 * s_frame_held (ep_frame_div % 8 == 0), and that one latch feeds
 * both the gate and the target for the whole chunk.
 *
 * What this proves (Review 2, row 991 item 4): the freeze does not
 * engage while the gain is still ramping, so the fade has a signal
 * to fade and the output step at the hold edge stays within the
 * wave's own step plus one ramp step of full scale -- no click.
 * And (Review 3): because the gain moves per chunk while the
 * earlier latch moved per frame, a release landing mid-chunk moved
 * the target inside the chunk and the ramp crossed up to eight
 * frame-steps of level in one flush -- the click on menu CLOSE.
 * The release sweep below lands the release at every frame offset
 * in a chunk and holds the step to the same bound at each; the
 * control run drives the same pipeline with the per-frame latch
 * and shows the step at the last offset. A second control keeps
 * the gate as first built (freeze the moment the hold engages).
 * While frozen, the model counts the retire-only passes
 * apu_core.c runs in place of the full frame. The one line it
 * cannot prove is se_frame's call itself. */
#define VP_FRAME 32             /* samples per voice-processor frame */
#define CHUNK 256               /* samples per output chunk: 8 VP frames */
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
    int held_chunk;             /* the hold, latched once per chunk */
    int frozen;                 /* the gate, from the chunk latch */
    long pos;                   /* voice position, in samples */
    long retire_passes;         /* retire-only passes while frozen */
    int16_t prev_out;
    int max_step;
    int16_t chunk[CHUNK * 2];   /* the output chunk being filled */
    float chunk_target;         /* the target the flush will apply */
    int per_frame_latch;        /* control: latch per VP frame instead */
    int old_gate;               /* control: freeze the moment it is held */
} FakePipeline;

/* The monitor frame's step: the stage is applied to the whole
 * chunk at once, with the one target the chunk was filled under,
 * and the output steps are measured across the flush. */
static void fake_flush(FakePipeline *fp)
{
    int i, step;
    audio_gain_apply(&fp->gain, fp->chunk, CHUNK, fp->chunk_target);
    for (i = 0; i < CHUNK; i++) {
        step = fp->chunk[2 * i] - fp->prev_out;
        if (step < 0) step = -step;
        if (step > fp->max_step) fp->max_step = step;
        fp->prev_out = fp->chunk[2 * i];
    }
}

static void fake_run(FakePipeline *fp, long samples, long *sample_no)
{
    long i;
    for (i = 0; i < samples; i++, (*sample_no)++) {
        long at = *sample_no;
        if (fp->per_frame_latch ? at % VP_FRAME == 0 : at % CHUNK == 0)
            fp->held_chunk = fp->held;
        if (at % VP_FRAME == 0) {
            /* The gate and the target read the latch, never the
             * live flag; the gate also reads the gain as the last
             * flush left it, which is the value the whole chunk
             * between flushes is mixed under. */
            fp->frozen = fp->old_gate ? fp->held_chunk
                                      : menu_pause_apu_freeze(fp->held_chunk,
                                                              fp->gain.cur == 0.0f);
            if (fp->frozen) fp->retire_passes++;
            fp->chunk_target = audio_gain_target(100, 0, 1, AUDIO_DUCK_HALF,
                                                 0, 1, fp->held_chunk);
        }
        fp->chunk[2 * (at % CHUNK)] = fp->chunk[2 * (at % CHUNK) + 1]
            = fp->frozen ? 0 : fake_wave(fp->pos + at % VP_FRAME);
        if (at % VP_FRAME == VP_FRAME - 1 && !fp->frozen) fp->pos += VP_FRAME;
        if (at % CHUNK == CHUNK - 1) fake_flush(fp);
    }
}

/* Settle at the half duck, take the hold at a chunk boundary, and
 * run the fade chunk plus one frozen chunk: the state every
 * release below starts from. */
static void fake_freeze(FakePipeline *fp, long *n)
{
    fake_run(fp, 2 * CHUNK, n);         /* settle: cur seeds, then holds 0.5 */
    fp->held = 1;
    fake_run(fp, 2 * CHUNK, n);         /* the fade chunk, then a frozen one */
}

static void case_freeze(void)
{
    /* The step bound for a clean edge: the wave's own step plus
     * one ramp step of full scale (32767 / 480), and rounding. */
    const int EDGE = WAVE_STEP + 32767 / AUDIO_GAIN_RAMP_SAMPLES + 2;
    FakePipeline fp;
    long n = 0;
    int k;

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
    fake_run(&fp, 2 * CHUNK, &n);
    CHECK(feq(fp.gain.cur, 0.5f));
    CHECK(fp.pos == 2 * CHUNK);

    /* The hold engages at a chunk boundary. The chunk latches it:
     * the target is zero for the whole chunk, the ramp runs from
     * the half duck to silence inside that one flush (240 of its
     * 256 samples), and the gate stays open throughout -- the
     * gain only reads zero once the flush has landed, so the
     * voices keep playing under the fade and the output reaches
     * 0 by the ramp, never by a cut. */
    fp.held = 1;
    fp.max_step = 0;
    fake_run(&fp, CHUNK, &n);
    CHECK(!fp.frozen);                  /* never froze over a live gain */
    CHECK(feq(fp.gain.cur, 0.0f));      /* the fade landed, by the ramp */
    CHECK(fp.pos == 3 * CHUNK);         /* the voices played through it */
    CHECK(fp.max_step <= EDGE);         /* and the edge did not click */

    /* Frozen: from the next chunk the gate is shut -- the position
     * stands, the retire pass runs in place of the full frame,
     * and the output stays exactly 0. */
    {
        long pos_frozen = fp.pos, passes = fp.retire_passes;
        fake_run(&fp, CHUNK, &n);
        CHECK(fp.frozen);
        CHECK(fp.pos == pos_frozen);
        CHECK(fp.retire_passes > passes);
        CHECK(fp.prev_out == 0);
    }

    /* Release, at every point it can land: the hold is released
     * k VP frames into a chunk, for every k in 0..7. The chunk's
     * latch was taken at its first frame, so the release is not
     * seen until the next chunk boundary; that chunk then resumes
     * whole -- the gate opens at its first frame, the voice
     * resumes from the sample it stopped at, the gain ramps back
     * to the duck inside the one flush -- and the step at the
     * edge stays within the bound at every k. Before the latch
     * moved to the chunk, k = 7 put seven frozen frames and one
     * live frame in a chunk whose single flush ramped toward the
     * duck across all of it: the live frame entered at nearly
     * half scale in one sample. */
    for (k = 0; k < 8; k++) {
        FakePipeline rp;
        long m = 0, pos_held;
        memset(&rp, 0, sizeof rp);
        fake_freeze(&rp, &m);
        CHECK(rp.frozen && rp.pos == 3 * CHUNK);
        /* Into the chunk and one sample past its latch, so the
         * release lands in frame k with the latch already taken. */
        fake_run(&rp, (long)k * VP_FRAME + 1, &m);
        rp.held = 0;
        fake_run(&rp, CHUNK - ((long)k * VP_FRAME + 1), &m);
        CHECK(rp.frozen);               /* the release is not seen yet */
        pos_held = rp.pos;
        rp.max_step = 0;
        fake_run(&rp, CHUNK, &m);       /* the resume chunk */
        CHECK(!rp.frozen);
        CHECK(rp.pos == pos_held + CHUNK);
        CHECK(feq(rp.gain.cur, 0.5f));
        CHECK(rp.max_step <= EDGE);
    }

    /* Control for the latch: the same release in the chunk's last
     * frame with the hold latched per VP frame, as se_frame
     * latched it before Review 3 -- the flip lands just before the
     * frame's own latch, the target moves inside the chunk, and
     * the live frame enters at a step more than ten times the
     * bound. */
    {
        FakePipeline old;
        long m = 0;
        memset(&old, 0, sizeof old);
        old.per_frame_latch = 1;
        fake_freeze(&old, &m);
        fake_run(&old, 7 * VP_FRAME, &m);
        old.held = 0;
        old.max_step = 0;
        fake_run(&old, CHUNK - 7 * VP_FRAME, &m);
        CHECK(old.max_step > 10 * EDGE);
    }

    /* Control for the gate: the gate as first built -- freeze the
     * moment the hold engages -- cuts the wave at the first VP
     * frame while the gain is still at the duck: a step more than
     * ten times the bound, the click Review 2's case exists to
     * catch. (The wave's phase at the cut sets the exact size;
     * the bound multiple is what the control proves.) */
    {
        FakePipeline old;
        long m = 0;
        memset(&old, 0, sizeof old);
        old.old_gate = 1;
        fake_run(&old, 2 * CHUNK, &m);
        old.held = 1;
        old.max_step = 0;
        fake_run(&old, CHUNK, &m);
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
