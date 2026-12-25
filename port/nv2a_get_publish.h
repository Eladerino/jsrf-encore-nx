/* nv2a_get_publish.h -- D10: publishing DMA_GET, and waking its waiters.
 *
 * The one-second stalls: with fast_gpu on (the flush-ack thread), the
 * NV2A ack thread copies the pushbuffer segment it is about to
 * acknowledge (nv2a_pb_snapshot_take) and then publishes DMA_GET to say
 * the ring is free again. The copy's result was thrown away and GET was
 * published with a plain store, so GET could move past a segment whose
 * copy had been refused (the snapshot table or buffer full) -- the ring
 * was freed for reuse before its commands were safely copied, and the
 * walk that delivers the software method D3D's make-space wait sleeps
 * on could lose that wake; the wait then sat out the freeze watchdog's
 * full second (ten ~1000 ms [FREEZE-FIX] waits in the Dec 22 Switch
 * logs).
 *
 * The ordering here is the one spriteice's JSRF-PC established for the
 * same class of bug: GET reports how far the walk has actually read
 * (their f62e007), published only after the copy completes, with the
 * publish and the waiter signal under one lock (their d76ce9c models
 * the queue and interrupt registers at MMIO access). Mechanism after
 * spriteice/JSRF-PC (GPL-2.0-or-later, reusable with credit; see
 * NOTICE); the code here is this project's own.
 *
 * nv2a_get_publish_commit() is the only way the ack thread moves GET
 * on a copied path: with copy_ok it stores GET (release, so the copy's
 * words are visible before GET is) and broadcasts to waiters, all
 * under the publish mutex; without it, GET stays where the last
 * completed copy left it. nv2a_get_publish_wait() checks and waits
 * under that same mutex, so a waiter can never check, miss a publish
 * that lands in between, and sleep anyway -- the lost wake above.
 * The guest itself reads GET from the register word, which is the
 * store commit makes under the lock.
 *
 * One release valve (row 967 fix 7): a copy that is refused forever
 * would pin GET forever with it, and the title would spin in D3D's
 * make-space wait for the rest of the run. After
 * NV2A_GET_PUBLISH_REFUSAL_MS of refused copies of the SAME target
 * (250 ms), commit releases GET to that target anyway and logs it.
 * The bound is the clock alone (Review 3): the valve once also
 * fired at 100 refused copies, but a lap's length is not bounded
 * the way a clock is -- on a loaded Pi a lap can take milliseconds,
 * so the count released GET after a few milliseconds of a merely
 * slow copy, the exact segment-skipping the valve exists to make
 * rare. The refusals are still counted per target, for the log
 * line and the 10 s report; the count is evidence, not a trigger.
 * The window is per target: while PUT still moves, the title is
 * still writing, not spinning, and each new target restarts it.
 * A forced release leaves the segment [published GET, target)
 * uncopied -- the walk may skip or misread it; the log line says
 * so, because the alternative reading of a forced release is that
 * the data was fine.
 */
#ifndef JSRF_NV2A_GET_PUBLISH_H
#define JSRF_NV2A_GET_PUBLISH_H

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

/* Row 967 fix (7), the bound as Review 3 left it: 250 ms of refused
 * copies of one target is what GET waits through before it is
 * released anyway. The clock is the only bound -- the 100-copy
 * count that shared the trigger until Review 3 could fire after a
 * few milliseconds of slow laps on a loaded machine, releasing GET
 * past a segment whose copy was merely slow, so the count is kept
 * only as the log's evidence (see the valve's note at the top). */
#define NV2A_GET_PUBLISH_REFUSAL_MS 250u

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t  cv;
    volatile uint32_t *reg;   /* the DMA_GET word (a plain word in tests) */
    uint32_t published;       /* the last GET value published under mu */
    uint32_t refused_target;  /* the target the refusals below are counting */
    unsigned refused;         /* consecutive refused copies of refused_target */
    uint32_t refused_since;   /* the caller's clock at the first of them */
    unsigned refused_total;   /* every refused copy, for the 10 s report */
    unsigned forced_releases; /* GET releases the refusal bound has forced */
} Nv2aGetPublish;

static inline void nv2a_get_publish_init(Nv2aGetPublish *s, volatile uint32_t *reg)
{
    pthread_mutex_init(&s->mu, NULL);
    pthread_cond_init(&s->cv, NULL);
    s->reg = reg;
    s->published = reg ? *reg : 0;
    s->refused_target = 0;
    s->refused = 0;
    s->refused_since = 0;
    s->refused_total = 0;
    s->forced_releases = 0;
}

/* Publish GET = v after the copy of the segment it covers completed.
 * copy_ok == 0 publishes nothing and wakes nobody: GET keeps the value
 * the last completed copy earned -- up to the refusal bound, after
 * which GET is released to v anyway (and logged), so a copy that can
 * never complete cannot pin the ring for the rest of the run.
 * now_ms is the caller's monotonic clock in milliseconds: the caller
 * passes it in so the unit itself stays testable on a driven clock.
 * Returns the published value. */
static inline uint32_t nv2a_get_publish_commit(Nv2aGetPublish *s, uint32_t v,
                                               int copy_ok, uint32_t now_ms)
{
    uint32_t now, from = 0, elapsed = 0;
    unsigned refused_n = 0;
    int forced = 0;
    pthread_mutex_lock(&s->mu);
    if (copy_ok) {
        if (s->reg) __atomic_store_n(s->reg, v, __ATOMIC_RELEASE);
        s->published = v;
        s->refused = 0;
        pthread_cond_broadcast(&s->cv);
    } else if (v == s->published) {
        s->refused = 0;   /* nothing to free: GET is already there */
    } else {
        s->refused_total++;
        if (s->refused && s->refused_target == v) s->refused++;
        else { s->refused_target = v; s->refused = 1; s->refused_since = now_ms; }
        if (now_ms - s->refused_since >= NV2A_GET_PUBLISH_REFUSAL_MS) {
            from = s->published;
            refused_n = s->refused;
            elapsed = now_ms - s->refused_since;
            if (s->reg) __atomic_store_n(s->reg, v, __ATOMIC_RELEASE);
            s->published = v;
            s->refused = 0;
            s->forced_releases++;
            forced = 1;
            pthread_cond_broadcast(&s->cv);
        }
    }
    now = s->published;
    pthread_mutex_unlock(&s->mu);
    if (forced)
        fprintf(stderr, "  [NV2A] GET released to 0x%X after %u refused copies over "
                        "%u ms: the segment [0x%X, 0x%X) was never copied, so the "
                        "walk may skip or misread it; a pinned GET leaves the game "
                        "spinning in its make-space wait\n",
                v, refused_n, elapsed, from, v);
    return now;
}

/* How many times the refusal bound has forced a GET release. */
static inline unsigned nv2a_get_publish_forced_releases(Nv2aGetPublish *s)
{
    unsigned n;
    pthread_mutex_lock(&s->mu);
    n = s->forced_releases;
    pthread_mutex_unlock(&s->mu);
    return n;
}

/* Every refused copy so far, forced or not (the 10 s report). */
static inline unsigned nv2a_get_publish_refused_total(Nv2aGetPublish *s)
{
    unsigned n;
    pthread_mutex_lock(&s->mu);
    n = s->refused_total;
    pthread_mutex_unlock(&s->mu);
    return n;
}

static inline uint32_t nv2a_get_publish_value(Nv2aGetPublish *s)
{
    uint32_t v;
    pthread_mutex_lock(&s->mu);
    v = s->published;
    pthread_mutex_unlock(&s->mu);
    return v;
}

/* Wait until the published GET is `target` (the drained equality D3D's
 * make-space check uses: GET == PUT) or the timeout passes. 0 when
 * reached, 1 on timeout. The check and the wait are under the same
 * mutex commit stores and broadcasts under, so a publish that lands
 * between a waiter's check and its wait is not lost. */
static inline int nv2a_get_publish_wait(Nv2aGetPublish *s, uint32_t target, long timeout_ms)
{
    struct timespec ts;
    int rc = 0;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeout_ms / 1000;
    ts.tv_nsec += (timeout_ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_nsec -= 1000000000L; ts.tv_sec++; }
    pthread_mutex_lock(&s->mu);
    while (s->published != target && rc == 0)
        rc = pthread_cond_timedwait(&s->cv, &s->mu, &ts);
    pthread_mutex_unlock(&s->mu);
    return s->published == target ? 0 : 1;
}

#endif /* JSRF_NV2A_GET_PUBLISH_H */
