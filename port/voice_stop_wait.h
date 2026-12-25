/* voice_stop_wait.h -- the DirectSound stop-pending wait, as a loop
 * over caller-supplied operations so it can be driven on a host
 * (tests/voice_stop_wait). The runtime wiring is in
 * port/recomp_manual.c (manual_sub_001A308E); the interrupt delivery
 * is xbox_apu_irq_deliver_here in src/kernel/kernel_bridge.c, and
 * the frame kick is mcpx_apu_kick_frame in src/apu/apu_core.c.
 *
 * The wait itself (0x001A308E, in the XDK's DirectSound library):
 *
 *     test byte  [ecx+0x12], 1        ; voice has a stop pending?
 *     je   done
 *   w: test word  [ecx+0x12], 0x8000  ; ...wait for the ISR to retire it
 *     jne  w
 *   done: ret
 *
 * On the console the APU interrupt preempts the spinning thread
 * itself and clears the bit. Here the interrupt was delivered only
 * by kernel_apu_tick on the kernel timer thread, which needs the
 * guest lock -- and the release builds' generated code has no
 * back-edge calls, so neither on-thread delivery path
 * (xbox_GuestCpuPreempt, recomp_guest_spin_yield) ever runs inside
 * this wait. The shipped replacement dropped the guest lock for
 * 100 us between polls so the timer thread could get in; Brandon's
 * 0.2.28 Garage run (2026-12-22) shows the shape that defeats even
 * that: back from the Garage, the front end sat TRAPPED HALTED with
 * the pipeline stopped, the waiting thread cycled
 * KfRaiseIrql/KfLowerIrql in its caller a hundred thousand times in
 * twenty seconds, the streaming thread sat in
 * RtlEnterCriticalSection behind the waiter's own critical section,
 * and one frame took 22 s. The interrupt that services a trap was
 * pending the whole time (a trapped front end asserts it); nobody
 * delivered it.
 *
 * So the loop now takes the interrupt itself (G1, Handoffs row 988):
 * between polls, when the APU says one is pending, the handler runs
 * on this thread -- same handler, same critical section, same owner,
 * as the console. And when two milliseconds pass with the bit still
 * set, the loop asks the APU thread for one voice frame out of band
 * (G2): a frame is what finds the stopped voice idle and raises the
 * notification, and the APU thread's throttle otherwise answers to
 * the output ring, which can sit a whole device pull away.
 *
 * The 500 ms warning is measured on the clock, not on the poll
 * count. The original counted 5000 polls and called it half a
 * second, which assumes each poll is the 100 us sleep; a poll is
 * however long the guest lock takes to come back. Worse, in the
 * Garage run the wait never accumulated 5000 polls inside one call
 * at all -- it lived in the caller's re-entry loop, the counter
 * reset on every entry -- so the warning could not fire in the one
 * run it was written for. On the clock it means what it says,
 * whichever of the two shapes the wait takes. (The caller-side
 * shape is covered separately: recomp_manual.c takes a pending
 * interrupt on entry, before this loop, when a stop is pending but
 * the retiring bit is not set.) */
#ifndef JSRF_VOICE_STOP_WAIT_H
#define JSRF_VOICE_STOP_WAIT_H

#include <stdint.h>

/* How long without the bit clearing before the frame kick fires
 * (row 988's G2 figure), how long before the wait is worth a line
 * in the log (the figure the original poll count was calibrated
 * to), and the most often the handler is taken on this thread: a
 * caller loop can come back hundreds of thousands of times a
 * second, and a handler that keeps declining is not helped by
 * being run at that rate. */
#define VOICE_STOP_KICK_MS    2u
#define VOICE_STOP_WARN_MS    500u
#define VOICE_STOP_DELIVER_MS 1u

typedef struct {
    /* The voice's flag word (the word at obj+0x12 in the guest),
     * read fresh at every test. Bit 0x8000 is "being retired": the
     * wait ends when it clears. */
    uint16_t (*flags)(void *ctx);
    /* Take the APU's interrupt on this thread, if one is pending
     * (G1). Returns >0 when the handler ran and claimed it, 0 when
     * it ran and declined, <0 when there was nothing to take. */
    int (*deliver)(void *ctx);
    /* Ask the APU thread to run one voice frame now (G2). */
    void (*kick)(void *ctx);
    /* Give the guest lock up for one poll (~100 us) and take it
     * back. */
    void (*yield)(void *ctx);
    /* A millisecond clock. */
    uint32_t (*now_ms)(void *ctx);
    /* The wait has passed VOICE_STOP_WARN_MS with the bit still
     * set: say so. May be NULL. Called once per wait. */
    void (*warn)(void *ctx);
    void *ctx;
} VoiceStopWait;

typedef struct {
    unsigned polls;      /* polls spent waiting */
    unsigned delivered;  /* times the handler was taken, and claimed */
    int kicked;          /* the one-shot frame kick was fired */
} VoiceStopWaitResult;

static inline VoiceStopWaitResult voice_stop_wait(const VoiceStopWait *w)
{
    VoiceStopWaitResult r;
    uint32_t start = w->now_ms(w->ctx);
    /* The first delivery attempt is immediate: a stop that is
     * already being retired behind a pending interrupt should not
     * wait even one poll for it. */
    uint32_t last_deliver = start - VOICE_STOP_DELIVER_MS;
    int warned = 0;
    r.polls = 0;
    r.delivered = 0;
    r.kicked = 0;
    while (w->flags(w->ctx) & 0x8000) {
        uint32_t now = w->now_ms(w->ctx);
        if (now - last_deliver >= VOICE_STOP_DELIVER_MS) {
            last_deliver = now;
            if (w->deliver(w->ctx) > 0) r.delivered++;
        }
        if (!r.kicked && now - start >= VOICE_STOP_KICK_MS) {
            w->kick(w->ctx);
            r.kicked = 1;
        }
        w->yield(w->ctx);
        r.polls++;
        if (!warned && w->now_ms(w->ctx) - start >= VOICE_STOP_WARN_MS) {
            warned = 1;
            if (w->warn) w->warn(w->ctx);
        }
    }
    return r;
}

#endif /* JSRF_VOICE_STOP_WAIT_H */
