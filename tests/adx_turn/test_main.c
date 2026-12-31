/* Appended by run.py after the cuts from src/kernel/kernel_bridge.c. */
#define GUEST_BYTES (4u << 20)
#define TURN_CS 0x00002000u         /* one nobody else enters */
#define SHARED_CS 0x00003000u       /* one the game's thread holds now and then */
#define TURNS 400

static int failures;
#define CHECK(cond, what) do { if (cond) printf("  ok   %s\n", what); \
    else { printf("  FAIL %s\n", what); failures++; } } while (0)

static uint8_t *g_guest;
#define FLAG (*(volatile uint32_t *)(g_guest + ADX_TURN_FLAG))

static void b_enter(void) { xbox_RtlEnterCriticalSection(XBOX_TO_NATIVE(STACK_ARG(0))); }
static void b_sleep(void) { usleep(300); }
static void enter(uint32_t cs) { *(uint32_t *)(g_guest + g_esp) = cs; dispatch(277, b_enter); }
static void leave(uint32_t cs) { xbox_RtlLeaveCriticalSection(XBOX_TO_NATIVE(cs)); }

static void guest_thread(int n, int priority)
{
    static KThreadState slots[4];
    t_kthread = &slots[n];
    g_esp = 0x00010000u + 0x1000u * (uint32_t)n;
    SetThreadPriority(GetCurrentThread(), priority);
}
static void burn_us(int us)
{
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    do clock_gettime(CLOCK_MONOTONIC, &b);
    while ((b.tv_sec - a.tv_sec) * 1000000L + (b.tv_nsec - a.tv_nsec) / 1000 < us);
}

static int s_stop, s_in_wait;
static unsigned long s_seen, s_seen_in_wait, s_game_runs;

/* The game's thread: runs whenever it gets the guest lock, and looks. */
static void *game(void *arg)
{
    int i;
    guest_thread(1, THREAD_PRIORITY_NORMAL);
    for (i = 0; !__atomic_load_n(&s_stop, __ATOMIC_RELAXED); i++) {
        xbox_guest_lock_acquire();
        s_game_runs++;
        if (FLAG) { if (s_in_wait) s_seen_in_wait++; else s_seen++; }
        if (arg && i % 8 == 0) {            /* hold a section, and need the lock to give it back */
            enter(SHARED_CS); burn_us(200); leave(SHARED_CS);
        }
        xbox_guest_lock_release();
        usleep(20);
    }
    return NULL;
}

enum { SECTIONS, SLICES, SHARED, WAITS };
static void turn(int what)
{
    int i;
    xbox_guest_lock_acquire();
    FLAG = 1;
    switch (what) {
    case SECTIONS:                      /* as DirectSound calls do */
        for (i = 0; i < 6; i++) { enter(TURN_CS); burn_us(20); leave(TURN_CS); }
        break;
    case SLICES:                        /* 7 ms: past one slice end, short of the cap */
        for (i = 0; i < 70; i++) { burn_us(100); xbox_guest_lock_yield_now(); }
        break;
    case SHARED:                        /* one the game's thread may be holding */
        s_in_wait = 1; enter(SHARED_CS); s_in_wait = 0;
        leave(SHARED_CS);
        break;
    case WAITS:                         /* a real wait */
        s_in_wait = 1; dispatch(99, b_sleep); s_in_wait = 0;
        break;
    }
    FLAG = 0;
    xbox_guest_lock_release();
    usleep(100);
}

static void run(int what, int turns, int sharing)
{
    pthread_t t;
    int i;
    s_stop = 0; s_seen = s_seen_in_wait = s_game_runs = 0;
    pthread_create(&t, NULL, game, sharing ? &s_stop : NULL);
    usleep(5000);
    for (i = 0; i < turns; i++) turn(what);
    __atomic_store_n(&s_stop, 1, __ATOMIC_RELAXED);
    pthread_join(t, NULL);
}

int main(void)
{
    const char *k = getenv("RECOMP_ADX_TURN_KEEP");
    int keep = !(k && !atoi(k));
    unsigned long before;
    g_guest = calloc(1, GUEST_BYTES);
    g_xbox_mem_offset = (ptrdiff_t)g_guest;
    guest_thread(0, THREAD_PRIORITY_ABOVE_NORMAL);
    printf("adx_turn: RECOMP_ADX_TURN_KEEP=%d\n", keep);

    run(SECTIONS, 400, 0);
    CHECK(s_game_runs > 100, "the game's thread runs between turns");
    if (keep) CHECK(s_seen == 0 && xbox_adx_turn_breaks() == 0,
                    "a turn that enters free sections is never broken into");
    else      CHECK(s_seen > 0 && xbox_adx_turn_breaks() > 0,
                    "without the rule it is, and the witness counts it");

    before = xbox_adx_turn_breaks();
    run(SLICES, 40, 0);
    if (keep) CHECK(s_seen == 0 && xbox_adx_turn_breaks() == before && g_slice_turn_kept > 0,
                    "nor one that outlasts a time slice");
    else      CHECK(s_seen > 0 && xbox_adx_turn_breaks() > before,
                    "and so is one that outlasts a time slice");

    before = xbox_adx_turn_breaks();
    run(WAITS, 200, 0);
    CHECK(s_seen_in_wait > 0, "a turn that really waits lets the game's thread run");
    CHECK(xbox_adx_turn_breaks() == before, "which the witness does not count");

    before = xbox_adx_turn_breaks();
    run(SHARED, 400, 1);
    CHECK(1, "a section the game's thread holds is waited for without a deadlock");
    CHECK(s_seen == 0 && (!keep || xbox_adx_turn_breaks() == before),
          "and the turn is only entered in that wait");

    printf("adx_turn: %s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
