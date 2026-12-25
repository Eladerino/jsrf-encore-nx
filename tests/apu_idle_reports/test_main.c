/* tests/apu_idle_reports -- the idle-voice report queue
 * (src/apu/apu_idle_reports.h) against a model of the voice processor's
 * walk, the front end's trap and DirectSound's handler.
 *
 * The model handler follows the title's rules (CMcpxAPU::HandleIdleVoice,
 * RemoveIdleVoice): a report is acted on only for the last voice of its
 * client, a voice not marked to persist, while the voice map is unlocked;
 * acting on it unlinks the client's voices (each linked to itself) and
 * clears the client's voice-off flag, which is what a thread in
 * ActivateVoice or DeactivateVoice spins on. Every other report is let go.
 *
 * Each case runs the old rule (only the first idle voice met on a frame,
 * only while the front end is free) and the queue, side by side.
 *
 * Cases: freeze, stereo, latency, dedupe, stale, counters. See run.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "apu_idle_reports.h"

#define NV 16
#define NONE 0xFFFF

typedef struct {
    /* hardware */
    int active[NV];
    uint16_t next[NV];
    uint16_t top;
    int trapped;
    uint16_t param;          /* FEDECPARAM */
    /* title */
    int client_of[NV];       /* -1: none */
    int persist[NV];
    int map_lock;
    int voiceoff[4];         /* per client: the flag a thread waits on */
    uint16_t cvoices[4][2];
    int ccount[4];
    int handler_runs, handler_acted;
    /* rule under test */
    int use_queue;
    ApuIdleReports q;
    int reports;
} Model;

static void link_list(Model *m, const uint16_t *order, int n)
{
    m->top = n ? order[0] : NONE;
    for (int i = 0; i < n; i++) m->next[order[i]] = i + 1 < n ? order[i + 1] : NONE;
}

static void add_client(Model *m, int c, const uint16_t *v, int n)
{
    m->ccount[c] = n;
    for (int i = 0; i < n; i++) { m->cvoices[c][i] = v[i]; m->client_of[v[i]] = c; }
}

/* fe_method(SE2FE_IDLE_VOICE): trap and publish. */
static void fe_report(Model *m, uint16_t v)
{
    m->trapped = 1;
    m->param = v;
    m->reports++;
}

static int cb_free(void *ctx) { return !((Model *)ctx)->trapped; }
static int cb_still(void *ctx, uint16_t v)
{
    Model *m = (Model *)ctx;
    return !m->active[v] && m->next[v] != v;    /* as idle_still_idle */
}
static void cb_report(void *ctx, uint16_t v) { fe_report((Model *)ctx, v); }

static void deliver(Model *m)
{
    if (m->use_queue) apu_idle_reports_deliver(&m->q, m, cb_free, cb_still, cb_report);
}

/* One voice processor frame: walk the list. */
static void frame(Model *m)
{
    if (m->use_queue) apu_idle_reports_begin_walk(&m->q);
    int guard = 0;
    for (uint16_t v = m->top; v != NONE && guard < NV; v = m->next[v], guard++) {
        if (!m->active[v]) {
            if (m->use_queue) apu_idle_reports_found(&m->q, v);
            else if (!m->trapped) fe_report(m, v);         /* the old rule */
        } else if (m->use_queue) {
            apu_idle_reports_active(&m->q, v);
        }
    }
    deliver(m);
}

/* DirectSound's RemoveIdleVoice: unlink the client's voices. */
static void remove_client(Model *m, int c)
{
    uint16_t first = m->cvoices[c][0], last = m->cvoices[c][m->ccount[c] - 1];
    uint16_t after = m->next[last];
    if (m->top == first) m->top = after;
    else
        for (uint16_t v = m->top; v != NONE; v = m->next[v])
            if (m->next[v] == first) { m->next[v] = after; break; }
    for (int i = 0; i < m->ccount[c]; i++) m->next[m->cvoices[c][i]] = m->cvoices[c][i];
    m->voiceoff[c] = 0;
}

/* The interrupt handler: HandleFETrap, then free-running (which drains and
 * hands over the next report). */
static void handler(Model *m)
{
    if (!m->trapped) return;
    m->handler_runs++;
    uint16_t v = m->param;
    int c = m->client_of[v];
    if (!m->map_lock && !m->persist[v] && c >= 0
        && v == m->cvoices[c][m->ccount[c] - 1] && m->next[v] != v) {
        remove_client(m, c);
        m->handler_acted++;
    }
    m->trapped = 0;
    deliver(m);
}

static void init(Model *m, int use_queue)
{
    memset(m, 0, sizeof *m);
    for (int i = 0; i < NV; i++) { m->client_of[i] = -1; m->next[i] = NONE; }
    m->top = NONE;
    m->use_queue = use_queue;
    apu_idle_reports_reset(&m->q);
}

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL: "); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Frames until client c's voice-off flag clears, the handler running
 * after every `latency` frames (0: between every pair of frames, the way
 * the spin-site delivery runs it). -1 if it never clears. */
static int run_until_clear(Model *m, int c, int latency, int limit)
{
    for (int f = 1; f <= limit; f++) {
        frame(m);
        if (latency == 0 || f % latency == 0) handler(m);
        if (!m->voiceoff[c]) return f;
    }
    return -1;
}

/* The 0.2.35 shape: a persisting voice that has gone idle sits ahead of
 * the voice a thread is waiting on. */
static void setup_freeze(Model *m, int use_queue)
{
    init(m, use_queue);
    uint16_t order[] = { 3, 5, 7, 9 };
    link_list(m, order, 4);
    uint16_t a[] = { 3 }, b[] = { 5 }, c[] = { 7 }, d[] = { 9 };
    add_client(m, 0, a, 1); add_client(m, 1, b, 1);
    add_client(m, 2, c, 1); add_client(m, 3, d, 1);
    m->active[3] = 0; m->persist[3] = 1;   /* idle, kept by the title */
    m->active[5] = 1;                      /* playing */
    m->active[7] = 0; m->voiceoff[2] = 1;  /* switched off; a thread waits */
    m->active[9] = 1;
}

static void case_freeze(void)
{
    Model m;
    setup_freeze(&m, 0);
    int old = run_until_clear(&m, 2, 0, 5000);
    CHECK(old == -1, "old rule: expected the waiting voice never to clear, cleared at frame %d", old);
    printf("freeze, old rule: waiting voice cleared at frame %d after %d reports, all for voice %u\n",
           old, m.reports, m.param);

    setup_freeze(&m, 1);
    int neu = run_until_clear(&m, 2, 0, 5000);
    /* Frame 1 reports the kept voice; the handler lets it go and the
     * waiting voice's report goes out at once; the next handler run (after
     * frame 2 here, one run per frame) retires it. */
    CHECK(neu > 0 && neu <= 2, "queue: expected the waiting voice to clear by frame 2, got %d", neu);
    CHECK(m.q.held_back >= 1, "queue: the report from behind was not counted");
    printf("freeze, queue: waiting voice cleared at frame %d (held back %llu)\n",
           neu, (unsigned long long)m.q.held_back);
    /* The kept voice goes on being reported, one trap per frame, as now. */
    for (int f = 0; f < 300; f++) { frame(&m); handler(&m); }
    CHECK(m.q.repeats[3] >= 200, "queue: the kept voice's repeat count is %u", m.q.repeats[3]);
}

/* A two-voice client: only its last voice's report retires it, and the
 * first voice is met first in the walk. */
static void case_stereo(void)
{
    for (int uq = 0; uq < 2; uq++) {
        Model m;
        init(&m, uq);
        uint16_t order[] = { 10, 11, 2 };
        link_list(&m, order, 3);
        uint16_t s[] = { 10, 11 }, o[] = { 2 };
        add_client(&m, 0, s, 2); add_client(&m, 1, o, 1);
        m.active[2] = 1;
        m.voiceoff[0] = 1;
        int f = run_until_clear(&m, 0, 0, 5000);
        if (uq) CHECK(f > 0 && f <= 2, "stereo, queue: expected by frame 2, got %d", f);
        else    CHECK(f == -1, "stereo, old rule: expected never, got %d", f);
        printf("stereo, %s: cleared at frame %d\n", uq ? "queue" : "old rule", f);
    }
}

/* The handler slower than a frame: reports must still rotate. */
static void case_latency(void)
{
    for (int lat = 1; lat <= 7; lat++) {
        Model m;
        setup_freeze(&m, 1);
        int f = run_until_clear(&m, 2, lat, 5000);
        CHECK(f > 0 && f <= 2 * lat, "latency %d: cleared at frame %d", lat, f);
        Model o;
        setup_freeze(&o, 0);
        int g = run_until_clear(&o, 2, lat, 5000);
        CHECK(g == -1, "latency %d, old rule: cleared at %d", lat, g);
        if (lat == 1 || lat == 7)
            printf("latency %d frames: queue cleared at frame %d, old rule %d\n", lat, f, g);
    }
}

/* While the trap is never serviced, the queue holds each idle voice once:
 * the one already reported is queued again behind the rest. */
static void case_dedupe(void)
{
    Model m;
    init(&m, 1);
    uint16_t order[] = { 1, 2, 3, 4, 5, 6 };
    link_list(&m, order, 6);
    for (int f = 0; f < 1000; f++) frame(&m);
    CHECK(m.reports == 1, "dedupe: %d reports out while trapped", m.reports);
    CHECK(m.q.count == 6, "dedupe: queue holds %u, expected 6", m.q.count);
    CHECK(m.q.ring[(m.q.head + 5) % APU_IDLE_REPORT_VOICES] == 1,
          "dedupe: the voice already reported should be last");
    printf("dedupe: 1000 frames trapped, queue %u, reports %d\n", m.q.count, m.reports);
}

/* Reports the title has overtaken are dropped at delivery. */
static void case_stale(void)
{
    Model m;
    init(&m, 1);
    uint16_t order[] = { 1, 2, 3, 4 };
    link_list(&m, order, 4);
    uint16_t a[] = { 1 }, b[] = { 2 }, c[] = { 3 }, d[] = { 4 };
    add_client(&m, 0, a, 1); add_client(&m, 1, b, 1);
    add_client(&m, 2, c, 1); add_client(&m, 3, d, 1);
    m.map_lock = 1;               /* every report is let go for now */
    frame(&m);                    /* reports 1; queue 2 3 4 */
    CHECK(m.reports == 1 && m.param == 1, "stale: first report %u", m.param);
    m.active[2] = 1;              /* switched on again (VOICE_ON drained) */
    m.next[3] = 3;                /* taken out of its list by the title */
    m.next[2] = 4;
    handler(&m);                  /* lets 1 go, then hands over the next */
    CHECK(m.param == 4, "stale: expected voice 4 next, got %u", m.param);
    CHECK(m.q.skipped == 2, "stale: skipped %llu, expected 2", (unsigned long long)m.q.skipped);
    /* A voice queued in one walk and not found idle in the latest one. */
    init(&m, 1);
    link_list(&m, order, 4);
    m.trapped = 1;
    frame(&m);                    /* queue 1 2 3 4, nothing out */
    m.active[1] = m.active[2] = m.active[3] = 1;
    frame(&m);                    /* only 4 found idle now */
    m.trapped = 0;
    deliver(&m);
    CHECK(m.param == 4 && m.q.skipped == 3, "stale walk: param %u skipped %llu",
          m.param, (unsigned long long)m.q.skipped);
    printf("stale: skipped as expected\n");
}

static void case_counters(void)
{
    Model m;
    init(&m, 1);
    uint16_t order[] = { 1, 2 };
    link_list(&m, order, 2);
    uint16_t a[] = { 1 }, b[] = { 2 };
    add_client(&m, 0, a, 1); add_client(&m, 1, b, 1);
    m.voiceoff[0] = m.voiceoff[1] = 1;
    frame(&m);                    /* 1 out; 2 queued behind it */
    CHECK(m.q.delivered == 1 && m.q.held_back == 0, "counters: after frame");
    handler(&m);                  /* retires 1, hands over 2 */
    CHECK(m.q.delivered == 2 && m.q.held_back == 1 && m.q.last_held_back == 2,
          "counters: delivered %llu held %llu last %u", (unsigned long long)m.q.delivered,
          (unsigned long long)m.q.held_back, m.q.last_held_back);
    handler(&m);
    CHECK(!m.voiceoff[0] && !m.voiceoff[1], "counters: both should be retired");
    printf("counters: delivered %llu, held back %llu (voice %u, waited %u)\n",
           (unsigned long long)m.q.delivered, (unsigned long long)m.q.held_back,
           m.q.last_held_back, m.q.last_wait);
}

int main(int argc, char **argv)
{
    const char *only = argc > 1 ? argv[1] : NULL;
#define RUN(name) if (!only || !strcmp(only, #name)) case_##name()
    RUN(freeze); RUN(stereo); RUN(latency); RUN(dedupe); RUN(stale); RUN(counters);
    printf(failures ? "FAILED (%d)\n" : "ok\n", failures);
    return failures ? 1 : 0;
}
