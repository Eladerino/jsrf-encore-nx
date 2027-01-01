#include "adx_lock.h"
#include <stdlib.h>
#include <unistd.h>

static int failures;
#define CHECK(cond, what) do { if (cond) printf("  ok   %s\n", what); \
    else { printf("  FAIL %s\n", what); failures++; } } while (0)

#define ME adxl_me()

/* The guest lock, as far as this lock knows it. */
static pthread_mutex_t s_guest = PTHREAD_MUTEX_INITIALIZER;
static __thread int t_guest;
static void guest_take(void) { pthread_mutex_lock(&s_guest); t_guest = 1; }
static void guest_give(void) { t_guest = 0; pthread_mutex_unlock(&s_guest); }
static int guest_drop(void) { if (!t_guest) return 0; guest_give(); return 1; }
static void guest_retake(int held) { if (held) guest_take(); }

static int s_paused, s_jams;
static int paused(void) { return __atomic_load_n(&s_paused, __ATOMIC_RELAXED); }
static void on_jam(AdxLock *l) { (void)l; __atomic_add_fetch(&s_jams, 1, __ATOMIC_RELAXED); }

static AdxLock fresh(void)
{
    AdxLock l = ADX_LOCK_INIT;
    l.guest_drop = guest_drop;
    l.guest_retake = guest_retake;
    l.paused = paused;
    l.on_jam = on_jam;
    return l;
}
static void ms(int n) { usleep((useconds_t)n * 1000); }

/* A thread that takes the lock once, says so, and gives it back. */
typedef struct { AdxLock *l; int server, in, inside_ms; pthread_t t; } Taker;
static void *taker(void *arg)
{
    Taker *t = arg;
    if (t->server) guest_take();
    adxl_take(t->l, ME, t->server);
    __atomic_store_n(&t->in, 1, __ATOMIC_RELEASE);
    if (t->inside_ms) ms(t->inside_ms);
    adxl_give(t->l, ME);
    if (t->server) guest_give();
    return NULL;
}
static void start(Taker *t, AdxLock *l, int server)
{
    t->l = l; t->server = server; t->in = 0; t->inside_ms = 0;
    pthread_create(&t->t, NULL, taker, t);
}
static int got_in(Taker *t) { return __atomic_load_n(&t->in, __ATOMIC_ACQUIRE); }

static void counting(void)
{
    AdxLock l = fresh();
    Taker o;
    CHECK(adxl_give(&l, ME) == ADX_GAVE_NOTHING && l.depth == 0, "a give with nothing held is ignored");
    adxl_take(&l, ME, 0); adxl_take(&l, ME, 0); adxl_take(&l, ME, 0);
    CHECK(l.depth == 3 && l.takes == 1, "the holder may take it again");
    start(&o, &l, 0); ms(60);
    CHECK(!got_in(&o), "another thread waits");
    CHECK(adxl_give(&l, ME) == ADX_GAVE_ONE, "one give of three is not the last");
    ms(20);
    CHECK(!got_in(&o), "so the other thread still waits");
    CHECK(adxl_give_all(&l, ME) == 2, "give all says how many were left");
    pthread_join(o.t, NULL);
    CHECK(got_in(&o), "and lets the other thread in");
    CHECK(adxl_give_all(&l, ME) == 0, "give all by a thread that is not inside does nothing");
    CHECK(l.waits == 1 && l.wait_worst_us > 0, "the wait was counted");
}

static void *give_once(void *arg) { adxl_give(arg, ME); return NULL; }
static void given_by_another(void)
{
    AdxLock l = fresh();
    pthread_t t;
    Taker o;
    adxl_take(&l, ME, 0);
    pthread_create(&t, NULL, give_once, &l); pthread_join(t, NULL);
    CHECK(l.depth == 0 && l.cross == 1, "a give from another thread counts, and is noted");
    start(&o, &l, 0); pthread_join(o.t, NULL);
    CHECK(got_in(&o), "the lock is free after it");
    CHECK(!adxl_mine(&l, ME), "and no longer this thread's");
    { int others;
      adxl_take(&l, ME, 0);
      adxl_give_whose(&l, ME, &others);
      CHECK(!others, "a give by the holder is not noted as another's"); }
}

/* The report on a frozen game asks too. */
static void looking(void)
{
    AdxLock l = fresh();
    AdxLook k;
    adxl_take(&l, ME, 0); adxl_take(&l, ME, 0);
    CHECK(adxl_look(&l, &k) && k.inside && k.depth == 2 && k.takes == 1, "a look says who is inside and how often");
    pthread_mutex_lock(&l.mu);
    CHECK(!adxl_look(&l, &k), "and gives up at once if it cannot look");
    pthread_mutex_unlock(&l.mu);
    adxl_give_all(&l, ME);
    CHECK(adxl_look(&l, &k) && !k.inside, "free again");
}

static void round_a_wait(void)
{
    AdxLock l = fresh();
    Taker o;
    int n;
    CHECK(adxl_wait_begin(&l, ME) == 0, "a wait by a thread that is not inside lets go of nothing");
    adxl_wait_end(&l, ME, 0, 0);
    CHECK(l.depth == 0, "and takes nothing back");
    adxl_take(&l, ME, 0); adxl_take(&l, ME, 0);
    n = adxl_wait_begin(&l, ME);
    start(&o, &l, 0); pthread_join(o.t, NULL);
    CHECK(n == 2 && got_in(&o), "another thread gets in while the holder waits");
    adxl_wait_end(&l, ME, 0, n);
    CHECK(l.depth == 2 && adxl_mine(&l, ME), "the holder has the same count back after");
    adxl_give_all(&l, ME);
}

/* Another thread gives as often as held while the holder waits, works, and
 * takes as many back as it was told: the library's way round a wait of its
 * own. If the library only counts, that is all of them and all of them back;
 * if it asks who holds the lock, none and none. Both leave the holder's. */
static int s_told, s_alone;
static void *gives_all_and_back(void *arg)
{
    AdxLock *l = arg;
    int i;
    s_told = adxl_give_all(l, ME);
    adxl_take(l, ME, 0); s_alone = l->depth == 1; adxl_give(l, ME);
    for (i = 0; i < s_told; i++) adxl_take(l, ME, 0);
    return NULL;
}
static void given_all_by_another(void)
{
    AdxLock l = fresh();
    pthread_t t;
    int n, i;
    for (i = 0; i < 3; i++) adxl_take(&l, ME, 0);
    n = adxl_wait_begin(&l, ME);
    pthread_create(&t, NULL, gives_all_and_back, &l); pthread_join(t, NULL);
    adxl_wait_end(&l, ME, 0, n);
    CHECK(s_told == 0 && s_alone, "give all by another thread while the holder waits: nothing to give, the lock is free");
    CHECK(l.depth == 3 && adxl_mine(&l, ME),
          "and the holder has its own count after, as in the library");
    while (n--) adxl_give(&l, ME);
    CHECK(l.depth == 0 && l.cross == 0, "so its own gives free it");

    /* On two cores the holder may be at work meanwhile. It stays inside. */
    adxl_take(&l, ME, 0); adxl_take(&l, ME, 0);
    { pthread_t u; pthread_create(&u, NULL, gives_all_and_back, &l);
      ms(40);
      CHECK(l.depth == 2 && adxl_mine(&l, ME), "while it works, another thread can't give it away");
      adxl_give_all(&l, ME);
      pthread_join(u, NULL); }
}

/* The music thread (server) against a game thread that hardly lets go. */
static int s_hog_stop; static unsigned long s_hog_takes;
static void *hog(void *arg)
{
    while (!__atomic_load_n(&s_hog_stop, __ATOMIC_RELAXED)) {
        adxl_take(arg, ME, 0);
        usleep(300);
        adxl_give(arg, ME);
        s_hog_takes++;
    }
    return NULL;
}
static void music_first(void)
{
    AdxLock l = fresh();
    pthread_t h;
    long long worst = 0;
    int i;
    s_hog_stop = 0; s_hog_takes = 0;
    pthread_create(&h, NULL, hog, &l);
    ms(10);
    for (i = 0; i < 100; i++) {
        long long t0 = adxl_now_us(), us;
        adxl_take(&l, ME, 1);
        us = adxl_now_us() - t0;
        if (us > worst) worst = us;
        adxl_give(&l, ME);
        usleep(200);
    }
    __atomic_store_n(&s_hog_stop, 1, __ATOMIC_RELAXED);
    pthread_join(h, NULL);
    CHECK(s_hog_takes > 20, "the game's thread gets its turns too");
    CHECK(worst < 40000, "the music thread is never kept out by one that takes it over and over");

    /* Free, but the music thread is on its way in: a newcomer waits. */
    { AdxLock m = fresh();
      m.server_waiting = 1;
      CHECK(!adx_rule_take(&m, ME, 0), "nobody starts while the music thread waits");
      CHECK(adx_rule_take(&m, ME, 1), "except the music thread");
      CHECK(adx_rule_take(&m, ME, 0), "which may take it again"); }
}

/* Four threads, a plain counter, and a holder that waits now and then. */
static AdxLock s_race;
static int s_inside, s_overlaps; static long s_total;
static void *racer(void *arg)
{
    int i, server = arg != NULL;
    for (i = 0; i < 20000; i++) {
        int guest = i % 3 == 0;
        if (guest) guest_take();
        adxl_take(&s_race, ME, server);
        adxl_take(&s_race, ME, server);
        if (__atomic_add_fetch(&s_inside, 1, __ATOMIC_RELAXED) != 1)
            __atomic_add_fetch(&s_overlaps, 1, __ATOMIC_RELAXED);
        s_total++;
        __atomic_sub_fetch(&s_inside, 1, __ATOMIC_RELAXED);
        if (i % 7 == 0) {
            int held = guest_drop(), n = adxl_wait_begin(&s_race, ME);
            sched_yield();
            adxl_wait_end(&s_race, ME, server, n);
            guest_retake(held);
        }
        adxl_give(&s_race, ME);
        adxl_give(&s_race, ME);
        if (guest) guest_give();
    }
    return NULL;
}
static void one_at_a_time(void)
{
    pthread_t t[4];
    int i;
    s_race = fresh();
    for (i = 0; i < 4; i++) pthread_create(&t[i], NULL, racer, i == 0 ? &s_race : NULL);
    for (i = 0; i < 4; i++) pthread_join(t[i], NULL);
    CHECK(s_overlaps == 0 && s_total == 4 * 20000, "four threads are never inside together");
    CHECK(s_race.depth == 0 && s_race.owner == 0 && s_race.cross == 0, "and the count ends at 0");
}

/* The holder needs the guest lock to go on; the one that waits had it. */
typedef struct { AdxLock *l; int started; } Holder;
static void *holder(void *arg)
{
    Holder *h = arg;
    adxl_take(h->l, ME, 1);
    __atomic_store_n(&h->started, 1, __ATOMIC_RELEASE);
    ms(20);
    guest_take(); guest_give();
    adxl_give(h->l, ME);
    return NULL;
}
static void guest_lock_let_go(void)
{
    AdxLock l = fresh();
    Holder h = { &l, 0 };
    pthread_t t;
    pthread_create(&t, NULL, holder, &h);
    while (!__atomic_load_n(&h.started, __ATOMIC_ACQUIRE)) ms(1);
    guest_take();
    adxl_take(&l, ME, 0);
    CHECK(!adxl_jammed(&l) && adxl_mine(&l, ME), "waiting lets the guest lock go, so the holder can finish");
    CHECK(t_guest == 1, "and has it back after");
    adxl_give(&l, ME); guest_give();
    pthread_join(t, NULL);
}

/* A holder that never comes back. */
static void *stuck(void *arg) { adxl_take(arg, ME, 1); return NULL; }
static void jam(void)
{
    AdxLock l = fresh();
    pthread_t t;
    Taker o;
    long long t0;
    int r, i;
    s_jams = 0;
    pthread_create(&t, NULL, stuck, &l); pthread_join(t, NULL);

    __atomic_store_n(&s_paused, 1, __ATOMIC_RELAXED);
    start(&o, &l, 0); ms(40 * (ADX_JAM_WAITS + 3));
    CHECK(!got_in(&o) && !adxl_jammed(&l), "a paused game doesn't count towards giving up");
    __atomic_store_n(&s_paused, 0, __ATOMIC_RELAXED);
    pthread_join(o.t, NULL);
    CHECK(adxl_jammed(&l) && s_jams == 1, "a stuck holder is given up on, and said once");

    t0 = adxl_now_us();
    r = adxl_take(&l, ME, 0);
    for (i = 0; i < 50; i++) { adxl_give(&l, ME); adxl_wait_end(&l, ME, 0, adxl_wait_begin(&l, ME)); adxl_take(&l, ME, 0); }
    CHECK(r == 0 && adxl_now_us() - t0 < 20000, "from then on everybody goes through at once");
    CHECK(adxl_give_all(&l, ME) == 0, "and give all has nothing, so no loop turns on it");

    /* The music thread waits for a stuck game for good. */
    { AdxLock m = fresh();
      s_jams = 0;
      adxl_take(&m, ME, 0);
      start(&o, &m, 1); ms(40 * (ADX_JAM_WAITS + 3));
      CHECK(!got_in(&o) && !adxl_jammed(&m) && s_jams == 0, "the music thread never gives up");
      adxl_give(&m, ME); pthread_join(o.t, NULL); }

    /* A holder that keeps taking and giving inside is at work: it gets longer,
     * but not for ever. */
    { AdxLock m = fresh();
      int n = 0;
      s_jams = 0;
      adxl_take(&m, ME, 0);
      start(&o, &m, 0);
      for (i = 0; i < ADX_JAM_WAITS + 5; i++) {
          long long until = adxl_now_us() + 40000;
          while (adxl_now_us() < until) { adxl_take(&m, ME, 0); usleep(500); adxl_give(&m, ME); }
      }
      CHECK(!adxl_jammed(&m) && !got_in(&o), "a holder that still moves is not a stuck one");
      while (!adxl_jammed(&m) && n++ < 400) { adxl_take(&m, ME, 0); ms(10); adxl_give(&m, ME); }
      pthread_join(o.t, NULL);
      CHECK(adxl_jammed(&m) && s_jams == 1, "but one that moves and never lets go is, in the end"); }

    /* Slow is not stuck: the lock changes hands all the while. */
    { AdxLock m = fresh();
      Taker q[8];
      s_jams = 0;
      adxl_take(&m, ME, 0);
      for (i = 0; i < 8; i++) { start(&q[i], &m, 0); q[i].inside_ms = 90; }
      ms(20); adxl_give(&m, ME);
      for (i = 0; i < 8; i++) pthread_join(q[i].t, NULL);
      CHECK(s_jams == 0 && !adxl_jammed(&m), "a busy lock that still changes hands is not a stuck one"); }
}

int main(void)
{
    counting();
    given_by_another();
    looking();
    round_a_wait();
    given_all_by_another();
    music_first();
    one_at_a_time();
    guest_lock_let_go();
    jam();
    printf("adx_lock: %s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
