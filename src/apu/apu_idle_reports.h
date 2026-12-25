/* apu_idle_reports.h -- the voice processor's idle-voice reports, queued.
 *
 * When a voice in one of the three voice lists is no longer active, the
 * voice processor tells the title so: it raises the SE2FE_IDLE_VOICE
 * software method, the front end traps, and the title's interrupt handler
 * reads the voice number from FEDECPARAM and decides what to do with it.
 * DirectSound only acts on some of these reports. It takes a voice out of
 * its list only when the voice is the last one of its client, the voice is
 * not marked to persist, and no thread has the voice map locked; every
 * other report it lets go, and that voice stays in its list, idle.
 *
 * The voice processor used to report only the first idle voice it met on
 * each frame, and only while the front end was free-running. So an idle
 * voice the handler lets go, sitting ahead of another idle voice in the
 * walk, was reported again on every frame and the voice behind it never
 * was. A DirectSound thread waiting for that second voice to be retired
 * (ActivateVoice and DeactivateVoice spin until it is) then spun forever,
 * holding the DirectSound lock: the 0.2.35 freeze, where the interrupt
 * handler ran on every pass of that spin and the front end was always
 * found trapped again.
 *
 * The hardware keeps these reports in a queue and hands them over one trap
 * at a time. This does the same: every idle voice a walk finds is queued
 * once, in walk order, and one report is handed over each time the front
 * end is free, the next one as soon as the title's handler returns it to
 * free-running. A voice the handler let go goes to the back of the queue
 * when the next walk finds it again, so nothing waits behind it twice.
 *
 * Before a report goes out it is checked again, because the title may have
 * changed things since the walk: a voice that is active again, or one the
 * handler has already taken out of its list (DirectSound links a removed
 * voice to itself), or one the latest walk no longer found idle, is skipped.
 * Reporting a voice the title has freed would make it dereference an empty
 * voice map slot.
 *
 * Plain C, no APU types, so tests/apu_idle_reports can build it alone. */
#ifndef APU_IDLE_REPORTS_H
#define APU_IDLE_REPORTS_H

#include <stdint.h>
#include <string.h>

#define APU_IDLE_REPORT_VOICES 256

typedef struct ApuIdleReports {
    uint16_t ring[APU_IDLE_REPORT_VOICES];  /* queued voices, oldest first */
    unsigned head, count;
    uint32_t walk;                          /* walks begun so far */
    uint32_t seen[APU_IDLE_REPORT_VOICES];  /* walk that last found it idle */
    uint32_t since[APU_IDLE_REPORT_VOICES]; /* walk that queued it */
    uint8_t queued[APU_IDLE_REPORT_VOICES];
    uint8_t behind[APU_IDLE_REPORT_VOICES]; /* another idle voice came first */
    uint16_t repeats[APU_IDLE_REPORT_VOICES]; /* reports since it was last
                                                 found active */
    unsigned found_this_walk;

    /* Counters for the log. */
    uint64_t delivered;      /* reports handed to the front end */
    uint64_t skipped;        /* dropped at the check before delivery */
    uint64_t held_back;      /* delivered, but behind another idle voice in
                                its walk: the old rule would not have sent
                                these on that frame */
    uint16_t last_held_back; /* the latest such voice */
    uint32_t last_wait;      /* walks it waited in the queue */
    uint32_t longest_wait;
} ApuIdleReports;

static inline void apu_idle_reports_reset(ApuIdleReports *q)
{
    memset(q, 0, sizeof *q);
}

/* Call before each walk of the voice lists. */
static inline void apu_idle_reports_begin_walk(ApuIdleReports *q)
{
    q->walk++;
    q->found_this_walk = 0;
}

/* The walk found voice v in a list and not active. */
static inline void apu_idle_reports_found(ApuIdleReports *q, uint16_t v)
{
    if (v >= APU_IDLE_REPORT_VOICES) return;
    q->seen[v] = q->walk;
    if (!q->queued[v] && q->count < APU_IDLE_REPORT_VOICES) {
        q->ring[(q->head + q->count) % APU_IDLE_REPORT_VOICES] = v;
        q->count++;
        q->queued[v] = 1;
        q->since[v] = q->walk;
        q->behind[v] = q->found_this_walk != 0;
    }
    q->found_this_walk++;
}

/* The walk found voice v active: its report count starts over. */
static inline void apu_idle_reports_active(ApuIdleReports *q, uint16_t v)
{
    if (v < APU_IDLE_REPORT_VOICES) q->repeats[v] = 0;
}

/* Hand reports over while the front end is free to take one.
 *
 *   free_running(ctx)  -- may the front end take a report now?
 *   still_idle(ctx, v) -- is v still inactive and still linked in a list?
 *   report(ctx, v)     -- raise the report (it traps the front end, or
 *                         does nothing when the title has not asked for
 *                         idle-voice traps)
 *
 * Returns the number of reports handed over. */
static inline unsigned apu_idle_reports_deliver(
    ApuIdleReports *q, void *ctx,
    int (*free_running)(void *ctx),
    int (*still_idle)(void *ctx, uint16_t v),
    void (*report)(void *ctx, uint16_t v))
{
    unsigned n = 0;
    while (q->count && free_running(ctx)) {
        uint16_t v = q->ring[q->head];
        q->head = (q->head + 1) % APU_IDLE_REPORT_VOICES;
        q->count--;
        q->queued[v] = 0;
        if (q->seen[v] != q->walk || !still_idle(ctx, v)) {
            q->skipped++;
            continue;
        }
        if (q->behind[v]) {
            q->held_back++;
            q->last_held_back = v;
            q->last_wait = q->walk - q->since[v];
            if (q->last_wait > q->longest_wait) q->longest_wait = q->last_wait;
        }
        if (q->repeats[v] < 0xFFFF) q->repeats[v]++;
        q->delivered++;
        report(ctx, v);
        n++;
    }
    return n;
}

#endif /* APU_IDLE_REPORTS_H */
