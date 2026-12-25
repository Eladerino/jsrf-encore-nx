/* tests/nv2a_ack_order -- D10: the lost make-space wake, and the fix.
 *
 * "old" models the ordering the ack thread had: a waiter checks GET,
 * the publisher stores GET and signals in two separate steps with no
 * lock shared with the waiter, and a publish that lands between the
 * check and the wait is lost -- the waiter sleeps out its full
 * timeout even though GET already says the ring is free. That is the
 * ~1000 ms wait the freeze watchdog kept rescuing.
 *
 * "new" drives the real unit (port/nv2a_get_publish.h): the waiter
 * checks and waits under the publish lock, the publisher copies first
 * and only then commits, and the commit stores GET and broadcasts
 * under that same lock. The waiter wakes at once.
 *
 * "refused" is the copy-failure half: a commit whose copy did not
 * complete must not move GET at all, and a later completed copy must.
 *
 * "forced" is the release valve (row 967 fix 7): refused copies of
 * one target are counted, and GET is released to the target anyway
 * once they span 250 ms (the commit logs it), so a copy that can
 * never complete cannot pin the ring forever. The bound is the
 * clock alone (Review 3): the count that shared the trigger until
 * then -- 100 refusals -- is only counted now, and the first half
 * of the case drives 150 of them on a frozen clock to prove it.
 * A different target restarts the window, and a completed copy
 * still publishes normally afterwards. The clock is the case's own
 * (t_now), driven by hand.
 */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "nv2a_get_publish.h"

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void sleep_ms(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

/* ---- the old ordering, modelled ---- */
static pthread_mutex_t old_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  old_cv = PTHREAD_COND_INITIALIZER;
static volatile uint32_t old_get;
static uint32_t old_target;

static volatile int old_checked, old_published;

static void *old_waiter(void *arg)
{
    long *slept = (long *)arg;
    struct timespec ts;
    long t0;
    /* check, outside any lock the publisher uses */
    if (old_get == old_target) { *slept = 0; return NULL; }
    old_checked = 1;
    while (!old_published) sleep_ms(1);  /* the publish lands here: after the check, before the wait */
    t0 = now_ms();
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += 300L * 1000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_nsec -= 1000000000L; ts.tv_sec++; }
    pthread_mutex_lock(&old_mu);
    /* The publisher has already stored GET and broadcast: the broadcast
     * found no waiter, and this wait never re-checks the value. */
    pthread_cond_timedwait(&old_cv, &old_mu, &ts);
    pthread_mutex_unlock(&old_mu);
    *slept = now_ms() - t0;
    return NULL;
}

static int case_old(void)
{
    pthread_t th;
    long slept = -1;
    old_get = 0;
    old_target = 0x4000;
    old_checked = 0;
    old_published = 0;
    pthread_create(&th, NULL, old_waiter, &slept);
    while (!old_checked) sleep_ms(1);
    old_get = old_target;                /* publish: store ... */
    pthread_mutex_lock(&old_mu);
    pthread_cond_broadcast(&old_cv);     /* ... then signal, in a separate step */
    pthread_mutex_unlock(&old_mu);
    old_published = 1;
    pthread_join(th, NULL);
    if (old_get != old_target) { printf("old: GET never published\n"); return 1; }
    if (slept < 250) { printf("old: waiter slept only %ld ms -- the wake was not lost, model wrong\n", slept); return 1; }
    printf("old: waiter slept %ld ms with GET already published -- the lost wake, reproduced\n", slept);
    return 0;
}

/* ---- the new ordering, the real unit ---- */
static Nv2aGetPublish pub;
static volatile uint32_t fake_get;
static uint32_t t_now;   /* the publish unit's clock, driven by the cases */
static uint32_t new_target;
static int wait_rc;
static long wait_slept;

static void *new_waiter(void *arg)
{
    long t0 = now_ms();
    (void)arg;
    wait_rc = nv2a_get_publish_wait(&pub, new_target, 2000);
    wait_slept = now_ms() - t0;
    return NULL;
}

static int case_new(void)
{
    pthread_t th;
    uint32_t words[256];
    fake_get = 0;
    new_target = 0x4000;
    nv2a_get_publish_init(&pub, &fake_get);
    pthread_create(&th, NULL, new_waiter, NULL);
    sleep_ms(50);                       /* the waiter is inside the wait */
    memset(words, 0xA5, sizeof words);   /* the copy, completing first */
    if (nv2a_get_publish_commit(&pub, new_target, 1, t_now) != new_target) {
        printf("new: commit did not publish\n");
        return 1;
    }
    pthread_join(th, NULL);
    if (wait_rc != 0) { printf("new: waiter timed out -- wake lost again\n"); return 1; }
    if (wait_slept >= 1000) { printf("new: waiter slept %ld ms\n", wait_slept); return 1; }
    if (fake_get != new_target) { printf("new: register holds 0x%X, not the target\n", fake_get); return 1; }
    printf("new: waiter woke in %ld ms, GET published after the copy, signal under the publish lock\n", wait_slept);
    return 0;
}

static int case_refused(void)
{
    fake_get = 0;
    nv2a_get_publish_init(&pub, &fake_get);
    if (nv2a_get_publish_commit(&pub, 0x4000, 0, t_now) != 0 || fake_get != 0) {
        printf("refused: a failed copy moved GET to 0x%X\n", fake_get);
        return 1;
    }
    if (nv2a_get_publish_wait(&pub, 0x4000, 150) != 1) {
        printf("refused: a waiter was woken by a copy that never completed\n");
        return 1;
    }
    if (nv2a_get_publish_commit(&pub, 0x4000, 1, t_now) != 0x4000
        || nv2a_get_publish_wait(&pub, 0x4000, 150) != 0) {
        printf("refused: the completed copy did not publish and wake\n");
        return 1;
    }
    printf("refused: a failed copy leaves GET unmoved; the completed copy publishes and wakes\n");
    return 0;
}

static int case_forced(void)
{
    int i;
    fake_get = 0;
    nv2a_get_publish_init(&pub, &fake_get);
    /* The count alone releases nothing (Review 3): 150 refusals of
     * one target on a frozen clock -- half as many again as the
     * count that used to trigger the release -- move nothing and
     * force nothing. They are still all counted: the count is the
     * log's evidence, not a bound. */
    for (i = 0; i < 150; i++)
        if (nv2a_get_publish_commit(&pub, 0x4000, 0, t_now) != 0 || fake_get != 0) {
            printf("forced: GET moved after %d refusals on a frozen clock\n", i + 1);
            return 1;
        }
    if (nv2a_get_publish_forced_releases(&pub) != 0) {
        printf("forced: a release was forced by the count alone\n");
        return 1;
    }
    if (nv2a_get_publish_refused_total(&pub) != 150) {
        printf("forced: the refused copies were not all counted\n");
        return 1;
    }
    /* A different target restarts the window: one refusal of 0x8000
     * on the same frozen clock still forces nothing. */
    nv2a_get_publish_commit(&pub, 0x8000, 0, t_now);
    if (fake_get != 0 || nv2a_get_publish_forced_releases(&pub) != 0) {
        printf("forced: the window did not restart with the target\n");
        return 1;
    }
    /* The clock is the bound: a refusal of 0x4000 opens a fresh
     * window at t_now = 2000, one at 249 ms into it does nothing,
     * and the one at 250 ms releases GET to the target -- counted,
     * and a waiter wakes. */
    t_now = 2000;
    if (nv2a_get_publish_commit(&pub, 0x4000, 0, t_now) != 0 || fake_get != 0) {
        printf("forced: GET moved at the fresh window's first refusal\n");
        return 1;
    }
    t_now = 2249;
    if (nv2a_get_publish_commit(&pub, 0x4000, 0, t_now) != 0 || fake_get != 0
     || nv2a_get_publish_forced_releases(&pub) != 0) {
        printf("forced: GET moved inside the 250 ms bound\n");
        return 1;
    }
    t_now = 2250;
    if (nv2a_get_publish_commit(&pub, 0x4000, 0, t_now) != 0x4000 || fake_get != 0x4000) {
        printf("forced: GET was not released at 250 ms of refusals\n");
        return 1;
    }
    if (nv2a_get_publish_forced_releases(&pub) != 1) {
        printf("forced: the release was not counted\n");
        return 1;
    }
    if (nv2a_get_publish_wait(&pub, 0x4000, 150) != 0) {
        printf("forced: a waiter was not woken by the release\n");
        return 1;
    }
    /* And a completed copy after a forced release publishes as ever. */
    if (nv2a_get_publish_commit(&pub, 0x8000, 1, t_now) != 0x8000 || fake_get != 0x8000) {
        printf("forced: the completed copy after a release did not publish\n");
        return 1;
    }
    t_now = 0;
    /* The clock's bound, on a fresh unit: three refusals inside
     * 250 ms of the first do nothing; the one at 250 ms forces the
     * release. */
    fake_get = 0;
    nv2a_get_publish_init(&pub, &fake_get);
    t_now = 1000;
    nv2a_get_publish_commit(&pub, 0x4000, 0, t_now);
    t_now = 1100;
    nv2a_get_publish_commit(&pub, 0x4000, 0, t_now);
    t_now = 1249;
    if (nv2a_get_publish_commit(&pub, 0x4000, 0, t_now) != 0 || fake_get != 0
     || nv2a_get_publish_forced_releases(&pub) != 0) {
        printf("forced: GET moved inside the 250 ms bound\n");
        return 1;
    }
    t_now = 1250;
    if (nv2a_get_publish_commit(&pub, 0x4000, 0, t_now) != 0x4000 || fake_get != 0x4000
     || nv2a_get_publish_forced_releases(&pub) != 1) {
        printf("forced: GET was not released at 250 ms of refusals\n");
        return 1;
    }
    if (nv2a_get_publish_refused_total(&pub) != 4) {
        printf("forced: the refused copies were not all counted\n");
        return 1;
    }
    t_now = 0;
    printf("forced: the count alone releases nothing, however many refusals; the window restarts per target; 250 ms of refusals of one target releases GET\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    if (!strcmp(argv[1], "old")) return case_old();
    if (!strcmp(argv[1], "new")) return case_new();
    if (!strcmp(argv[1], "refused")) return case_refused();
    if (!strcmp(argv[1], "forced")) return case_forced();
    return 2;
}
