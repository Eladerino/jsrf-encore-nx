/* Appended by run.py after the critical-section bridges cut from
 * src/kernel/kernel_bridge.c, so it sees their static tables and calls the
 * bridges themselves. Run once with RECOMP_CS_LEAN=1 and once without; both
 * runs must pass every check. */

static int failures;
#define CHECK(cond, what) do { if (cond) printf("  ok   %s\n", what); \
    else { printf("  FAIL %s\n", what); failures++; } } while (0)

/* Guest memory: section blocks at the bottom, one stack per thread above. */
#define GUEST_BYTES   (1u << 20)
#define SECTIONS      200            /* past the watchdog's 64 slots */
#define SEC_VA(i)     (0x1000u + (uint32_t)(i) * 0x20u)
#define STACK_TOP(t)  (0x80000u + (uint32_t)(t) * 0x1000u)
static unsigned char g_guest[GUEST_BYTES] __attribute__((aligned(64)));
static long g_count[SECTIONS];      /* guarded only by the guest section */

/* What the recompiled caller does before the dispatcher runs a bridge: the
 * argument on the guest stack, and the dispatcher's own clock read. */
static void call_bridge(void (*bridge)(void), uint32_t cs_va, int t)
{
    g_esp = STACK_TOP(t);
    *(uint32_t *)(g_guest + g_esp) = cs_va;
    t_entered = (long long)GetTickCount64();
    bridge();
}
static void enter(uint32_t va, int t) { call_bridge(bridge_RtlEnterCriticalSection, va, t); }
static void leave(uint32_t va, int t) { call_bridge(bridge_RtlLeaveCriticalSection, va, t); }

#define THREADS 6
#define ROUNDS  100000
static void *hammer(void *arg)
{
    int t = (int)(uintptr_t)arg;
    unsigned seed = (unsigned)t * 2654435761u + 1u;
    int r;
    for (r = 0; r < ROUNDS; r++) {
        int i;
        seed = seed * 1103515245u + 12345u;
        /* Later rounds reach sections nobody has used yet, so the watchdog
         * table fills and the shadow table takes inserts while others read. */
        i = (int)((seed >> 8) % (unsigned)(16 + (r * (SECTIONS - 16)) / ROUNDS));
        enter(SEC_VA(i), t);
        g_count[i]++;                       /* torn if two threads are inside */
        if (seed & 0x20000u) {              /* and sometimes recursively */
            enter(SEC_VA(i), t);
            g_count[i]++;
            leave(SEC_VA(i), t);
        }
        leave(SEC_VA(i), t);
    }
    return NULL;
}

/* One thread holds a section while another queues for it through the
 * bridge; the holder's release must see the waiter and hand over. */
static volatile int g_waiter_in;
static void *waiter(void *arg)
{
    (void)arg;
    enter(SEC_VA(3), 1);
    g_waiter_in = 1;
    leave(SEC_VA(3), 1);
    return NULL;
}
static int waiter_published(uint32_t va)
{
    int i;
    for (i = 0; i < GCS_SLOTS; i++)
        if (g_gcs_wait[i].tid && g_gcs_wait[i].cs == va) return 1;
    return 0;
}

/* The guest lock reads the taking thread's priority on every take; the
 * lean read has to give the same answer as the old one, including after
 * another thread changed it through the handle. */
static volatile HANDLE g_prio_handle;
static volatile int g_prio_stage;
static int g_prio_same[3], g_prio_seen[3];
static void *prio_thread(void *arg)
{
    (void)arg;
    g_prio_handle = GetCurrentThread();
    g_prio_seen[0] = xbox_thread_guest_priority_self();
    g_prio_same[0] = g_prio_seen[0] == xbox_thread_guest_priority(GetCurrentThread());
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);
    g_prio_seen[1] = xbox_thread_guest_priority_self();
    g_prio_same[1] = g_prio_seen[1] == xbox_thread_guest_priority(GetCurrentThread());
    __atomic_store_n(&g_prio_stage, 1, __ATOMIC_RELEASE);
    while (__atomic_load_n(&g_prio_stage, __ATOMIC_ACQUIRE) != 2) sched_yield();
    g_prio_seen[2] = xbox_thread_guest_priority_self();
    g_prio_same[2] = g_prio_seen[2] == xbox_thread_guest_priority(GetCurrentThread());
    return NULL;
}

static double ns_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

int main(void)
{
    pthread_t th[THREADS];
    long total = 0, expect = 0;
    int i, t, agree;
    unsigned long handoffs, frees;

    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)g_guest;
    printf("cs_lean: RECOMP_CS_LEAN=%s, lean path %s\n",
           getenv("RECOMP_CS_LEAN") ? getenv("RECOMP_CS_LEAN") : "(unset)",
           cs_lean() ? "on" : "off");

    /* Owner record: the bridge names the taker, and the release clears it.
     * A nested take is the same hold (Review 3, c966f70 #4): the mirror
     * counts the depth, so the nested release keeps the owner -- and the
     * take time -- and only the outer release clears them. This check
     * pinned the old behaviour (owner cleared by the inner release)
     * until the depth was added on purpose. */
    enter(SEC_VA(0), 0);
    {
        int h = gcs_find(SEC_VA(0));
        long long since;
        CHECK(h >= 0 && g_gcs[h].owner == (unsigned long)GetCurrentThreadId(),
              "a take records its thread as the owner");
        since = g_gcs[h].since;
        enter(SEC_VA(0), 0);
        CHECK(g_gcs[h].depth == 2 && g_gcs[h].since == since,
              "a nested take counts the depth and keeps the take time");
        leave(SEC_VA(0), 0);
        CHECK(h >= 0 && g_gcs[h].owner == (unsigned long)GetCurrentThreadId()
              && g_gcs[h].depth == 1,
              "a nested release keeps the owner: the hold is the outer take");
    }
    leave(SEC_VA(0), 0);
    {
        int h = gcs_find(SEC_VA(0));
        CHECK(h >= 0 && g_gcs[h].owner == 0 && g_gcs[h].depth == 0,
              "the outer release clears the owner");
    }

    /* A release with nobody queued must not hand over; one with a waiter
     * queued for that section must. */
    handoffs = g_cs_handoffs; frees = g_cs_free_releases;
    enter(SEC_VA(3), 0);
    leave(SEC_VA(3), 0);
    CHECK(g_cs_handoffs == handoffs && g_cs_free_releases == frees + 1,
          "a release with nobody waiting is a free release");
    enter(SEC_VA(3), 0);
    pthread_create(&th[0], NULL, waiter, NULL);
    while (!waiter_published(SEC_VA(3))) sched_yield();
    usleep(2000);                      /* let it get into the host lock */
    handoffs = g_cs_handoffs;
    leave(SEC_VA(3), 0);
    pthread_join(th[0], NULL);
    CHECK(g_waiter_in, "the waiter got the section");
    CHECK(g_cs_handoffs == handoffs + 1, "the release saw the waiter and handed over");
    CHECK(!cs_lean() || g_gcs_waiting == 0, "the waiter count is back to zero");

    /* Mutual exclusion under load, through the bridges, with the watchdog
     * table filling and then full. Each round adds 1, or 2 when it
     * recursed; replay the seeds so the expected total is exact. */
    for (t = 0; t < THREADS; t++) {
        unsigned seed = (unsigned)t * 2654435761u + 1u;
        int r;
        for (r = 0; r < ROUNDS; r++) {
            seed = seed * 1103515245u + 12345u;
            expect += (seed & 0x20000u) ? 2 : 1;
        }
    }
    for (t = 0; t < THREADS; t++)
        pthread_create(&th[t], NULL, hammer, (void *)(uintptr_t)t);
    for (t = 0; t < THREADS; t++)
        pthread_join(th[t], NULL);
    for (i = 0; i < SECTIONS; i++) total += g_count[i];
    printf("  %d threads x %d rounds on %d sections: %ld increments, %ld expected\n",
           THREADS, ROUNDS, SECTIONS, total, expect);
    CHECK(total == expect, "no increment lost: each section kept its threads apart");
    CHECK(!cs_lean() || g_gcs_waiting == 0, "no waiter left counted after the run");
    {
        int owned = 0;
        for (i = 0; i < GCS_SLOTS; i++) if (g_gcs[i].owner) owned++;
        CHECK(owned == 0, "every section's owner record is clear after the run");
    }
    agree = 1;
    for (t = 0; t < 2; t++)            /* the first pass fills, the second hits */
        for (i = 0; i < SECTIONS; i++)
            if (gcs_find_lean(SEC_VA(i)) != gcs_find(SEC_VA(i))) agree = 0;
    CHECK(agree, "the per-thread slot cache gives gcs_find's answer for every section");
    {
        int full = 1, missing = 0;
        for (i = 0; i < GCS_SLOTS; i++) if (!g_gcs[i].cs) full = 0;
        for (i = 0; i < SECTIONS; i++) if (gcs_find(SEC_VA(i)) < 0) missing++;
        CHECK(full && missing > 0,
              "the watchdog table filled, so misses were exercised too");
    }

    /* Priority: the lean read against the old one, at the default, after the
     * thread set its own, and after another thread set it by handle. */
    pthread_create(&th[0], NULL, prio_thread, NULL);
    while (__atomic_load_n(&g_prio_stage, __ATOMIC_ACQUIRE) != 1) sched_yield();
    SetThreadPriority(g_prio_handle, THREAD_PRIORITY_HIGHEST);
    __atomic_store_n(&g_prio_stage, 2, __ATOMIC_RELEASE);
    pthread_join(th[0], NULL);
    CHECK(g_prio_same[0] && g_prio_seen[0] == THREAD_PRIORITY_NORMAL,
          "priority read: the same at the default");
    CHECK(g_prio_same[1] && g_prio_seen[1] == THREAD_PRIORITY_IDLE,
          "priority read: the same after the thread set its own");
    CHECK(g_prio_same[2] && g_prio_seen[2] == THREAD_PRIORITY_HIGHEST,
          "priority read: the same after another thread set it by handle");

    /* Host cost of one take and release through the bridges, one thread,
     * hot section and a section the full watchdog table does not hold.
     * glibc's rwlock is cheaper than Horizon's, so this understates the
     * Switch difference; it is here to show the direction, not the size. */
    {
        const int n = 2000000;
        double t0, hot, cold, pr_old, pr_new;
        int k;
        volatile int sink = 0;
        int hot_i = 0, cold_i = SECTIONS - 1;
        while (hot_i < SECTIONS && gcs_find(SEC_VA(hot_i)) < 0) hot_i++;
        while (cold_i > 0 && gcs_find(SEC_VA(cold_i)) >= 0) cold_i--;
        t0 = ns_now();
        for (k = 0; k < n; k++) { enter(SEC_VA(hot_i), 0); leave(SEC_VA(hot_i), 0); }
        hot = (ns_now() - t0) / n;
        t0 = ns_now();
        for (k = 0; k < n; k++) { enter(SEC_VA(cold_i), 0); leave(SEC_VA(cold_i), 0); }
        cold = (ns_now() - t0) / n;
        t0 = ns_now();
        for (k = 0; k < n; k++) sink += xbox_thread_guest_priority(GetCurrentThread());
        pr_old = (ns_now() - t0) / n;
        t0 = ns_now();
        for (k = 0; k < n; k++) sink += xbox_thread_guest_priority_self();
        pr_new = (ns_now() - t0) / n;
        printf("  host timing (x86-64, not a Switch figure): take+release %.1f ns "
               "(section in the 64-slot table), %.1f ns (section past it); "
               "priority read by handle %.1f ns, self %.1f ns\n",
               hot, cold, pr_old, pr_new);
    }

    printf(failures ? "cs_lean: %d FAILED\n" : "cs_lean: all passed%.0d\n", failures);
    return failures ? 1 : 0;
}
