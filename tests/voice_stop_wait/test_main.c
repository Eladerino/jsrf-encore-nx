/* tests/voice_stop_wait -- drive the DirectSound stop-pending wait
 * (port/voice_stop_wait.h) with a fake APU, on a fake clock.
 *
 * The fake APU's stop-pending bit clears only when its interrupt
 * handler runs, and the handler runs only when the wait itself takes
 * the interrupt (deliver): the fake timer thread never gets the lock
 * -- the yield operation advances the clock and does nothing else --
 * which is the Garage stall's shape (Handoffs row 988). If the wait
 * can still finish there, it finishes anywhere.
 *
 * Cases: deliver, kick, warn, ratelimit. See run.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "voice_stop_wait.h"

typedef struct {
    uint16_t flags;        /* the voice's flag word; 0x8000 = being retired */
    uint32_t us;           /* the fake clock, microseconds */
    int irq_pending;       /* the APU is asking for its interrupt */
    int isr_declines;      /* the handler runs but does not claim it */
    int isr_runs;          /* times the handler ran */
    int deliver_calls;     /* times delivery was attempted */
    int kick_calls;        /* times the frame kick was asked for */
    int warn_calls;        /* times the 500 ms warning fired */
    uint32_t clear_at_us;  /* the bit clears on its own at this time (0 = never) */
} Fake;

static uint16_t fake_flags(void *ctx)
{
    return ((Fake *)ctx)->flags;
}

static int fake_deliver(void *ctx)
{
    Fake *f = (Fake *)ctx;
    f->deliver_calls++;
    if (!f->irq_pending) return -1;
    f->isr_runs++;
    if (f->isr_declines) return 0;
    f->flags &= (uint16_t)~0x8000;   /* the handler retires the voice */
    return 1;
}

static void fake_kick(void *ctx)
{
    ((Fake *)ctx)->kick_calls++;
}

static void fake_yield(void *ctx)
{
    Fake *f = (Fake *)ctx;
    f->us += 100;                    /* one poll: ~100 us, lock dropped and retaken */
    if (f->clear_at_us && f->us >= f->clear_at_us)
        f->flags &= (uint16_t)~0x8000;
}

static uint32_t fake_now_ms(void *ctx)
{
    return ((Fake *)ctx)->us / 1000;
}

static void fake_warn(void *ctx)
{
    ((Fake *)ctx)->warn_calls++;
}

static VoiceStopWait fake_wait(Fake *f)
{
    VoiceStopWait w;
    w.flags = fake_flags;
    w.deliver = fake_deliver;
    w.kick = fake_kick;
    w.yield = fake_yield;
    w.now_ms = fake_now_ms;
    w.warn = fake_warn;
    w.ctx = f;
    return w;
}

static int fail(const char *case_name, const char *what)
{
    fprintf(stderr, "%s: FAIL: %s\n", case_name, what);
    return 1;
}

/* The headline case: the bit clears only when the handler runs, the
 * handler runs only when the wait takes the interrupt, and no timer
 * thread ever gets the lock. The wait must finish well under 5 ms. */
static int case_deliver(void)
{
    Fake f = { 0 };
    VoiceStopWait w;
    VoiceStopWaitResult r;
    f.flags = 0x8001;                /* stop pending, being retired */
    f.irq_pending = 1;
    w = fake_wait(&f);
    r = voice_stop_wait(&w);
    printf("deliver: wait finished in %u ms after %u polls "
           "(handler ran %d times, %u claimed)\n",
           f.us / 1000, r.polls, f.isr_runs, r.delivered);
    if (f.flags & 0x8000) return fail("deliver", "the bit never cleared");
    if (f.us >= 5000) return fail("deliver", "the wait took 5 ms or more");
    if (!f.isr_runs) return fail("deliver", "the handler never ran");
    if (!r.delivered) return fail("deliver", "no delivery was claimed");
    printf("deliver: finished under 5 ms with the timer thread locked out\n");
    return 0;
}

/* No interrupt to take: the kick fires once at 2 ms, and the wait
 * ends when the APU thread's own pacing retires the voice at 3 ms.
 * No warning: 3 ms is not 500. */
static int case_kick(void)
{
    Fake f = { 0 };
    VoiceStopWait w;
    VoiceStopWaitResult r;
    f.flags = 0x8001;
    f.irq_pending = 0;
    f.clear_at_us = 3000;
    w = fake_wait(&f);
    r = voice_stop_wait(&w);
    printf("kick: kick fired %d times (result %d), warning %d times, "
           "%u polls\n", f.kick_calls, r.kicked, f.warn_calls, r.polls);
    if (!r.kicked || f.kick_calls != 1)
        return fail("kick", "the kick did not fire exactly once");
    if (f.warn_calls) return fail("kick", "the warning fired on a 3 ms wait");
    printf("kick: one kick at 2 ms, no warning\n");
    return 0;
}

/* The bit stays set past 500 ms of clock: the warning fires exactly
 * once, at the threshold, while the wait is still waiting. */
static int case_warn(void)
{
    Fake f = { 0 };
    VoiceStopWait w;
    VoiceStopWaitResult r;
    f.flags = 0x8001;
    f.irq_pending = 0;
    f.clear_at_us = 600000;          /* 600 ms */
    w = fake_wait(&f);
    r = voice_stop_wait(&w);
    printf("warn: warning fired %d times over %u polls (%u ms)\n",
           f.warn_calls, r.polls, f.us / 1000);
    if (f.warn_calls != 1) return fail("warn", "the warning did not fire exactly once");
    if (r.polls < 5000) return fail("warn", "the wait ended before 500 ms of polls");
    printf("warn: one warning at 500 ms of clock, not of poll count\n");
    return 0;
}

/* A handler that keeps declining is not run at the caller's rate:
 * delivery attempts are at most one a millisecond. */
static int case_ratelimit(void)
{
    Fake f = { 0 };
    VoiceStopWait w;
    VoiceStopWaitResult r;
    f.flags = 0x8001;
    f.irq_pending = 1;
    f.isr_declines = 1;
    f.clear_at_us = 10000;           /* 10 ms */
    w = fake_wait(&f);
    r = voice_stop_wait(&w);
    printf("ratelimit: %d delivery attempts and %d handler runs in 10 ms, "
           "%u polls\n", f.deliver_calls, f.isr_runs, r.polls);
    if (f.deliver_calls > 11)
        return fail("ratelimit", "delivery was attempted more than once a millisecond");
    if (f.deliver_calls < 5)
        return fail("ratelimit", "delivery was hardly attempted at all");
    if (!r.kicked) return fail("ratelimit", "the kick never fired");
    printf("ratelimit: at most one delivery attempt a millisecond\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s <deliver|kick|warn|ratelimit>\n", argv[0]);
        return 2;
    }
    if (!strcmp(argv[1], "deliver")) return case_deliver();
    if (!strcmp(argv[1], "kick")) return case_kick();
    if (!strcmp(argv[1], "warn")) return case_warn();
    if (!strcmp(argv[1], "ratelimit")) return case_ratelimit();
    fprintf(stderr, "unknown case %s\n", argv[1]);
    return 2;
}
