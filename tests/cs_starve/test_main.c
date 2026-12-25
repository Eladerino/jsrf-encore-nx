/* tests/cs_starve -- drive the starved-section yield policy
 * (src/kernel/cs_starve.h) on a fake clock, then reproduce the
 * lock-out's shape with real threads.
 *
 * policy: the bounds themselves -- nothing before 250 ms of hold,
 * nothing while the guest lock has no queue, at most one yield per
 * 20 ms after that,
 * and a clean slate for a new hold.
 *
 * starve / yield: three threads in the freeze's roles. The holder
 * takes the section, then the "guest lock", then spins in a fake
 * raise, waiting for a completion flag. The kernel thread can only
 * set that flag under the guest lock. The waiter blocks on the
 * section. In "starve" the holder never consults the policy (the
 * shipped behaviour): after 400 ms the flag is still unset and the
 * waiter is still outside. In "yield" the holder's raises consult
 * cs_starve_should_yield and drop the guest lock when it says so:
 * the kernel thread runs, the holder finishes and releases, and the
 * waiter gets in. run.py also builds this file against a mutated
 * header whose bound is a day and requires the "yield" case to
 * starve then -- the policy is what saves the waiter, not the
 * scaffolding around it.
 *
 * Cases: policy, starve, yield. See run.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>

#include "cs_starve.h"

static int failures;
#define CHECK(cond, what) do { if (cond) printf("  ok   %s\n", what); \
    else { printf("  FAIL %s\n", what); failures++; } } while (0)

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + (unsigned)ts.tv_nsec / 1000000u);
}

/* ── the policy, on a fake clock ─────────────────────────────────── */
static void case_policy(void)
{
    CsStarve s = { 0, 0 };
    uint32_t t;
    unsigned total = 0;

    CHECK(!cs_starve_should_yield(&s, 100, 100, 1),
          "policy: no yield before the bound");
    CHECK(!cs_starve_should_yield(&s, 100000, 100000, 0),
          "policy: no yield while the guest lock has no queue");
    CHECK(cs_starve_should_yield(&s, 250, 250, 1),
          "policy: first yield at the bound");
    CHECK(!cs_starve_should_yield(&s, 269, 269, 1),
          "policy: no second yield inside the period");
    CHECK(cs_starve_should_yield(&s, 270, 270, 1),
          "policy: second yield a full period later");

    /* A whole freeze's worth of raises: 265 s of hold, a raise every
     * millisecond, the guest lock queued throughout. The yield count
     * is the hard bound made visible. */
    cs_starve_reset(&s);
    for (t = 0; t <= 265000u; t++)
        if (cs_starve_should_yield(&s, t, t, 1)) total++;
    CHECK(total > 13000 && total <= 13250,
          "policy: a 265 s hold yields at most 13250 times");

    cs_starve_reset(&s);
    CHECK(s.yields == 0 && cs_starve_should_yield(&s, 250, 250, 1),
          "policy: reset starts a new hold clean");
}

/* ── the shape, with real threads ────────────────────────────────── */
static pthread_mutex_t g_guest_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_section = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_complete;     /* set by the kernel thread only */
static volatile int g_abort;        /* lets the starve case unwind */
static volatile int g_waiter_in;
static volatile int g_holder_ready;
static volatile unsigned g_yields;
static int g_use_policy;

static void *holder(void *arg)
{
    CsStarve s = { 0, 0 };
    uint32_t start;
    (void)arg;
    pthread_mutex_lock(&g_section);
    pthread_mutex_lock(&g_guest_lock);
    start = now_ms();
    g_holder_ready = 1;
    while (!g_complete && !g_abort) {
        /* The fake raise: the one call the looping holder keeps
         * making. With the policy, it is also where the holder lets
         * go of the guest lock for a millisecond at a time. */
        if (g_use_policy &&
            cs_starve_should_yield(&s, now_ms(), now_ms() - start, 1)) {
            g_yields++;
            pthread_mutex_unlock(&g_guest_lock);
            usleep(CS_STARVE_SLEEP_US);
            pthread_mutex_lock(&g_guest_lock);
        }
        usleep(50);
    }
    pthread_mutex_unlock(&g_guest_lock);
    pthread_mutex_unlock(&g_section);
    return NULL;
}

static void *kernel_thread(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&g_guest_lock);   /* the lock the holder holds */
    g_complete = 1;
    pthread_mutex_unlock(&g_guest_lock);
    return NULL;
}

static void *waiter(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&g_section);      /* the section the holder holds */
    g_waiter_in = 1;
    pthread_mutex_unlock(&g_section);
    return NULL;
}

static void case_shape(int use_policy)
{
    pthread_t h, k, w;
    uint32_t deadline;

    g_complete = 0; g_abort = 0; g_waiter_in = 0; g_yields = 0;
    g_holder_ready = 0;
    g_use_policy = use_policy;
    pthread_create(&h, NULL, holder, NULL);
    while (!g_holder_ready) usleep(1000);
    pthread_create(&k, NULL, kernel_thread, NULL);
    pthread_create(&w, NULL, waiter, NULL);

    if (!use_policy) {
        usleep(400 * 1000);
        CHECK(!g_complete, "starve: completion never set");
        CHECK(!g_waiter_in, "starve: waiter still outside after 400 ms");
        g_abort = 1;
        /* The kernel thread is still queued on the guest lock; free
         * it by hand so the case can end. */
        pthread_mutex_unlock(&g_guest_lock);
    } else {
        int in_time;
        deadline = now_ms() + 5000;
        while (!g_waiter_in && now_ms() < deadline) usleep(1000);
        in_time = g_waiter_in;
        CHECK(in_time && g_complete,
              "yield: completion set during a yield");
        CHECK(in_time, "yield: waiter in once the holder finished");
        CHECK(g_yields >= 1 && g_yields <= 250,
              "yield: holder yields bounded, at least once");
        if (in_time)
            printf("yield: waiter completed after the holder yielded "
                   "%u time(s)\n", g_yields);
        else {
            /* Starved after all (the mutation case): unwind the same
             * way as the starve case so the threads can be joined. */
            g_abort = 1;
            pthread_mutex_unlock(&g_guest_lock);
        }
    }
    pthread_join(h, NULL);
    pthread_join(k, NULL);
    pthread_join(w, NULL);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "case?\n"); return 2; }
    if (!strcmp(argv[1], "policy")) case_policy();
    else if (!strcmp(argv[1], "starve")) case_shape(0);
    else if (!strcmp(argv[1], "yield")) case_shape(1);
    else { fprintf(stderr, "unknown case %s\n", argv[1]); return 2; }
    if (failures) { printf("%s: %d check(s) failed\n", argv[1], failures); return 1; }
    return 0;
}
