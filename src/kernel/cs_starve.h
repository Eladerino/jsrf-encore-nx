/* cs_starve.h -- the bounded guest-lock yield for a critical-section
 * holder whose wait can only be satisfied by work that needs the guest
 * lock (Handoffs row 1057).
 *
 * The shape, from Brandon's 0.2.31 Garage runs (both sessions, identical):
 * the DirectSound service thread takes the title's DirectSound critical
 * section (guest 0x001BA050) and then waits -- inside guest code that
 * cycles KfRaiseIrql/KfLowerIrql thousands of times a second -- for APU
 * progress: a voice assignment completing, a trapped front end being
 * serviced and retired. That progress is made by the kernel thread (the
 * APU interrupt, the DPC queue), and the kernel thread can only run
 * guest code under the guest lock, which the waiting thread holds the
 * whole time. The kernel thread got in about 1.4 times a second; the
 * hold lasted 265,049 ms in one run and 254,551 ms in the other, and
 * the ADX streaming thread sat in RtlEnterCriticalSection behind the
 * section for all of it, so presenting stopped and the APU ended
 * TRAPPED HALTED.
 *
 * On the console none of this can happen: the APU is hardware, its
 * counter advances and its interrupt preempts no matter what any thread
 * holds. Here the wait itself has to let the other side run -- the same
 * remedy as the DirectSound stop-pending wait (port/voice_stop_wait.h),
 * which drops the guest lock between polls, applied one level up: the
 * holder of a starved section drops the guest lock for a millisecond
 * at a time so the kernel thread can take the interrupt and drain its
 * queue on its own thread, off the holder's stack.
 *
 * The policy is this header, so it can be driven on a host
 * (tests/cs_starve). The wiring is dsloop_yield_check in
 * kernel_bridge.c, called from the KfRaiseIrql bridge beside the
 * DSLOOP witness: a raise is the one call the looping holder provably
 * keeps making.
 *
 * The bounds are the point. A hold younger than CS_STARVE_AFTER_MS is
 * ordinary work and never yields. No queue, no yield: the yield exists
 * for the starved thread, not as a general tax. Once armed, at most one
 * yield per CS_STARVE_PERIOD_MS of hold, each at most
 * CS_STARVE_SLEEP_US long, so over the whole 265 s freeze this could
 * have cost the holder at most about 13 s of sleep spread across it.
 * What a yield buys is a hand-over, not a promise: the guest lock is
 * not FIFO, so the wiring stands back until a queued thread has
 * actually taken the lock (or the bound is spent) and counts how many
 * yields the kernel thread itself won, rather than claiming fifty
 * guaranteed wins a second (Review 3, c966f70 #2).
 * The section itself is never released early: the waiter still waits
 * for the holder's real RtlLeaveCriticalSection, exactly as before.
 * Nothing here touches the APU emulation, the trap logic, or any guest
 * code. */
#ifndef JSRF_CS_STARVE_H
#define JSRF_CS_STARVE_H

#include <stdint.h>

/* How old a hold must be before it is a stall rather than work, the
 * closest two yields of one hold may sit, and how long a yield drops
 * the guest lock for. */
#define CS_STARVE_AFTER_MS   250u
#define CS_STARVE_PERIOD_MS  20u
#define CS_STARVE_SLEEP_US   1000u

typedef struct {
    uint32_t last_yield_ms;  /* clock of this hold's last yield */
    unsigned yields;         /* yields so far in this hold */
} CsStarve;

/* Decide, on one of the holder's raises, whether it should drop the
 * guest lock now. Records the yield when it answers yes, so the caller
 * performs exactly the yields this approves and no others. now_ms and
 * held_ms are the same millisecond clock (held_ms is now less the
 * take time); lock_queued is whether the guest lock has a queue. The
 * queue is the lock's, not the section's (Review 3, c966f70 #3): the
 * work the holder waits for is made under the guest lock, and the
 * kernel thread queues there whether or not any thread happens to be
 * waiting on the section itself. */
static inline int cs_starve_should_yield(CsStarve *s, uint32_t now_ms,
                                         uint32_t held_ms,
                                         int lock_queued)
{
    if (!lock_queued) return 0;
    if (held_ms < CS_STARVE_AFTER_MS) return 0;
    if (s->yields && now_ms - s->last_yield_ms < CS_STARVE_PERIOD_MS)
        return 0;
    s->last_yield_ms = now_ms;
    s->yields++;
    return 1;
}

/* A new hold starts clean: call when this thread is not the owner. */
static inline void cs_starve_reset(CsStarve *s)
{
    s->last_yield_ms = 0;
    s->yields = 0;
}

#endif /* JSRF_CS_STARVE_H */
