/* A real lock for CRI ADX, the game's music library: the rules.
 *
 * The library's own lock (0x0013B0A0, left by 0x0013B0E0) is not one. It
 * raises the caller to time-critical priority and counts, and on the
 * console's one processor nothing else then runs. Three more places in the
 * library lean on the same thing with less: a nested lock that is skipped
 * while its own count is not 0, a buffer lock that only counts, and the
 * music thread's turn, once a vblank, which takes no lock at all because the
 * game's thread cannot interrupt it. On more than one core none of that
 * holds. The game's thread can empty a stream while the turn is taking sound
 * out of it; the library finds the buffer inconsistent and goes to
 * 0x0013F900, which jumps to itself, and the music never comes back.
 *
 * That the library works this way, and that all four places have to become
 * one lock which the game's five stream calls take too, was found by
 * Rossybergg for ReJet, on Steam Decks that froze (NOTICE). The code here is
 * Encore's own.
 *
 * This file is the lock with no game in it, so tests/adx_lock can drive it
 * with threads of its own. port/adx_lock.c puts it under the game's calls.
 *
 * The rules:
 *   - One thread inside at a time. The one inside may take it again.
 *   - A give lowers the count whoever makes it, as the library's shared
 *     count does. A give with nothing held is ignored. "Give as often as
 *     held" (0x001437B0) is the holder's alone, and anybody else is told 0.
 *     That is right whether the library's own asks if its caller holds the
 *     lock or only counts down. On the console another thread can only get
 *     there while the holder waits, since the holder outranks it. Here the
 *     holder has let go for that wait and takes its own count back after it,
 *     so there is nothing for the other thread to give, and nothing for it
 *     to take back when it is done.
 *   - Like the original, it only shuts others out while its holder runs. A
 *     holder that is about to wait lets it go and takes the same count back
 *     afterwards (adxl_wait_begin, adxl_wait_end).
 *   - The music thread goes first: while it waits, nobody else starts. On
 *     the console it outranks the game's thread, and a game thread that
 *     takes and gives in a tight loop would otherwise keep it out.
 *   - Nobody waits for it while holding the guest lock. The holder may need
 *     that one to go on.
 *   - If the game's thread waits ADX_JAM_WAITS separate seconds and the lock
 *     has not changed hands once in that time, its holder is stuck. From then
 *     on everybody goes through: the player loses the music, not the game.
 *     Separate waits, so a phone that slept counts as one, and none are
 *     counted while the game is paused. A holder that still takes and gives
 *     inside is working, not stuck, and gets ADX_JAM_ALIVE of them before
 *     the game stops believing it. The music thread never gives up, since
 *     letting it through a stuck game helps nobody.
 *   - A lock that was given up on stays that way until the game is started
 *     again. By then threads have gone through without taking it, and their
 *     gives would count against whoever took it next.
 */
#ifndef JSRF_ADX_LOCK_RULES_H
#define JSRF_ADX_LOCK_RULES_H

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#ifndef ADX_WAIT_MS
#define ADX_WAIT_MS 1000        /* one look at a lock that is not coming free */
#endif
#define ADX_JAM_WAITS 5         /* that many of them, and the holder is stuck */
#define ADX_JAM_ALIVE 30        /* or that many, if it does move */

typedef struct AdxLock {
    pthread_mutex_t mu;         /* guards the fields; never held while waiting */
    pthread_cond_t  cv;
    uintptr_t owner;            /* the thread inside (adxl_me), 0 when free */
    int depth;                  /* locks outstanding */
    int server_waiting;         /* the music thread wants it */
    int jammed;                 /* given up on: everybody goes through */
    unsigned long takes;        /* times it changed hands */
    unsigned long moves;        /* takes and gives of any kind: the holder is alive */
    unsigned long cross;        /* gives by a thread other than the holder */
    unsigned long waits;        /* takes that had to wait */
    long long wait_total_us, wait_worst_us;
    /* What the lock needs from the rest of the engine. Each may be NULL. */
    int  (*guest_drop)(void);           /* let the guest lock go: 1 if it was held */
    void (*guest_retake)(int held);
    int  (*paused)(void);               /* 1 while the game is held on purpose */
    void (*on_jam)(struct AdxLock *l);  /* told once, by the thread that gave up */
} AdxLock;

#define ADX_LOCK_INIT { .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER }

/* ---- the rules; the caller holds mu --------------------------------------- */

/* Written with the rest under mu, but read without it by adxl_mine. */
static inline void adx_set_owner(AdxLock *l, uintptr_t who)
{
    __atomic_store_n(&l->owner, who, __ATOMIC_RELAXED);
}

static inline int adx_rule_take(AdxLock *l, uintptr_t me, int server)
{
    if (l->depth > 0 && l->owner == me) { l->depth++; l->moves++; return 1; }
    if (l->depth > 0 || (l->server_waiting && !server)) return 0;
    adx_set_owner(l, me);
    l->depth = 1;
    l->takes++;
    return 1;
}

enum { ADX_GAVE_NOTHING = 0, ADX_GAVE_ONE, ADX_GAVE_LAST };
static inline int adx_rule_give(AdxLock *l, uintptr_t me)
{
    if (l->depth <= 0) return ADX_GAVE_NOTHING;
    if (l->owner != me) l->cross++;
    l->moves++;
    if (--l->depth > 0) return ADX_GAVE_ONE;
    adx_set_owner(l, 0);
    return ADX_GAVE_LAST;
}

static inline int adx_rule_give_all(AdxLock *l, uintptr_t me)
{
    int n = l->depth;
    if (n <= 0 || l->owner != me) return 0;
    l->depth = 0;
    adx_set_owner(l, 0);
    return n;
}

/* ---- the same, between threads -------------------------------------------- */

static inline long long adxl_now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static inline int adxl_jammed(AdxLock *l) { return __atomic_load_n(&l->jammed, __ATOMIC_ACQUIRE); }

/* Who a thread is. A number of its own, never used again: an address or a
 * system thread id can come back for a later thread, and one that took over
 * the number of a thread that ended inside would walk straight in. */
static inline uintptr_t adxl_me(void)
{
    static uintptr_t next;
    static __thread uintptr_t mine;
    if (!mine) mine = __atomic_add_fetch(&next, 1, __ATOMIC_RELAXED);
    return mine;
}

/* 1 if this thread is inside. Only a thread itself ever makes itself the
 * owner, so a no is always true. A yes can be out of date by one give from
 * another thread, which takes the lock out of its hands: whoever acts on it
 * looks again under mu. */
static inline int adxl_mine(AdxLock *l, uintptr_t me)
{
    return !adxl_jammed(l) && __atomic_load_n(&l->owner, __ATOMIC_RELAXED) == me;
}

/* 1 if it was taken, 0 if the lock is jammed and the caller goes on without. */
static inline int adxl_take(AdxLock *l, uintptr_t me, int server)
{
    int held = 0, looks = 0, still = 0, gave_up = 0, got;
    unsigned long seen, moved;
    long long t0;

    if (adxl_jammed(l)) return 0;
    pthread_mutex_lock(&l->mu);
    got = adx_rule_take(l, me, server);
    pthread_mutex_unlock(&l->mu);
    if (got) return 1;

    if (l->guest_drop) held = l->guest_drop();
    t0 = adxl_now_us();
    pthread_mutex_lock(&l->mu);
    if (server) l->server_waiting++;
    seen = l->takes;
    moved = l->moves;
    while (!l->jammed && !(got = adx_rule_take(l, me, server))) {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);      /* the clock cv was made with */
        until.tv_sec += ADX_WAIT_MS / 1000;
        until.tv_nsec += (ADX_WAIT_MS % 1000) * 1000000L;
        if (until.tv_nsec >= 1000000000L) { until.tv_nsec -= 1000000000L; until.tv_sec++; }
        if (pthread_cond_timedwait(&l->cv, &l->mu, &until) != ETIMEDOUT) continue;
        if (server || l->takes != seen || (l->paused && l->paused())) {
            seen = l->takes;
            moved = l->moves;
            looks = still = 0;
            continue;
        }
        still = l->moves == moved ? still + 1 : 0;
        moved = l->moves;
        if (++looks >= ADX_JAM_ALIVE || still >= ADX_JAM_WAITS) {
            __atomic_store_n(&l->jammed, 1, __ATOMIC_RELEASE);
            pthread_cond_broadcast(&l->cv);
            gave_up = 1;
        }
    }
    if (server) l->server_waiting--;
    { long long us = adxl_now_us() - t0;
      l->waits++;
      l->wait_total_us += us;
      if (us > l->wait_worst_us) l->wait_worst_us = us; }
    pthread_mutex_unlock(&l->mu);
    if (gave_up && l->on_jam) l->on_jam(l);
    if (l->guest_retake) l->guest_retake(held);
    return got;
}

/* One of ADX_GAVE_*; *others is 1 if another thread had taken it. */
static inline int adxl_give_whose(AdxLock *l, uintptr_t me, int *others)
{
    int r;
    *others = 0;
    if (adxl_jammed(l)) return ADX_GAVE_NOTHING;
    pthread_mutex_lock(&l->mu);
    *others = l->depth > 0 && l->owner != me;
    r = adx_rule_give(l, me);
    if (r == ADX_GAVE_LAST) pthread_cond_broadcast(&l->cv);
    pthread_mutex_unlock(&l->mu);
    return r;
}

static inline int adxl_give(AdxLock *l, uintptr_t me)
{
    int others;
    return adxl_give_whose(l, me, &others);
}

/* How many it let go of: 0 for a thread that is not inside. */
static inline int adxl_give_all(AdxLock *l, uintptr_t me)
{
    int n;
    if (!adxl_mine(l, me)) return 0;
    pthread_mutex_lock(&l->mu);
    n = adx_rule_give_all(l, me);
    if (n) pthread_cond_broadcast(&l->cv);
    pthread_mutex_unlock(&l->mu);
    return n;
}

/* Round a wait: let go, and take the same count back. Call the end with the
 * guest lock let go, or adxl_take lets it go itself. */
static inline int adxl_wait_begin(AdxLock *l, uintptr_t me) { return adxl_give_all(l, me); }
static inline void adxl_wait_end(AdxLock *l, uintptr_t me, int server, int count)
{
    if (count <= 0 || !adxl_take(l, me, server)) return;
    pthread_mutex_lock(&l->mu);
    if (l->owner == me) l->depth = count;
    pthread_mutex_unlock(&l->mu);
}

/* What the log says about it. Never waits: mu is held for a few instructions
 * at a time, but a report on a frozen game must not freeze too. 0 if it could
 * not look. */
typedef struct {
    int inside, depth, jammed;
    unsigned long takes, cross, waits;
    long long wait_total_us, wait_worst_us;
} AdxLook;
static inline int adxl_look(AdxLock *l, AdxLook *out)
{
    int tries = 0;
    while (pthread_mutex_trylock(&l->mu)) {
        if (++tries > 200) return 0;
        sched_yield();
    }
    out->inside = l->owner != 0;
    out->depth = l->depth;
    out->jammed = l->jammed;
    out->takes = l->takes;
    out->cross = l->cross;
    out->waits = l->waits;
    out->wait_total_us = l->wait_total_us;
    out->wait_worst_us = l->wait_worst_us;
    pthread_mutex_unlock(&l->mu);
    return 1;
}

#endif
