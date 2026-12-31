/* Appended by run.py after the slice state and xbox_guest_lock_yield_now cut
 * from src/kernel/kernel_bridge.c. The clock, the lock and the priority are
 * stand-ins the cases set by hand; everything that decides is the real code. */

static int failures;
#define CHECK(cond, what) do { if (cond) printf("  ok   %s\n", what); \
    else { printf("  FAIL %s\n", what); failures++; } } while (0)

static long long g_now = 1000;          /* GetTickCount64, in ms */
static long long g_qpc;                 /* QueryPerformanceCounter, in us */
static int g_prio;                      /* the holder's guest priority */
static int g_queued;                    /* a waiter takes the lock on a yield */
static unsigned long g_releases;

ULONGLONG GetTickCount64(void) { return (ULONGLONG)g_now; }
BOOL QueryPerformanceFrequency(PLARGE_INTEGER f) { f->QuadPart = 1000000; return 1; }
BOOL QueryPerformanceCounter(PLARGE_INTEGER c) { c->QuadPart = g_qpc += 10; return 1; }
HANDLE GetCurrentThread(void) { return (HANDLE)(uintptr_t)1; }
int xbox_thread_guest_priority(HANDLE h) { (void)h; return g_prio; }
unsigned char xbox_KeCurrentIrql(void) { return 0; }
/* The queued thread gets in while this one stands back, as a woken waiter
 * would, so the hand-over wait sees the take count move. */
VOID SwitchToThread(void)
{
    if (g_queued) __atomic_add_fetch(&g_lock_acquires, 1, __ATOMIC_RELEASE);
}
void xbox_guest_lock_release(void) { t_guest_holds = 0; g_releases++; }
void xbox_guest_lock_acquire(void)
{
    t_guest_holds = 1;
    t_guest_since = g_now;
    __atomic_add_fetch(&g_lock_acquires, 1, __ATOMIC_RELEASE);
}

/* A slice that started `ran` ms ago, checked once. 1 if the lock was let go. */
static int tick_at(long long ran)
{
    unsigned long before = g_releases;
    t_guest_holds = 1;
    t_guest_since = g_slice_since;
    g_now = g_slice_since + ran;
    g_xbox_guest_cpu_preempt = g_queued;
    xbox_guest_lock_yield_now();
    return g_releases != before;
}
static void new_slice(void) { g_now += 1000; g_slice_since = g_now; }

int main(void)
{
    const char *e = getenv("RECOMP_SLICE_TC_MS");
    int cap_on = !(e && atoll(e) == 0);
    unsigned long h0;
    const char *k = getenv("RECOMP_ADX_TURN_KEEP");
    int keep_on = !(k && atoi(k) == 0);
    printf("slice_tc: RECOMP_SLICE_TC_MS=%s RECOMP_ADX_TURN_KEEP=%s\n",
           e ? e : "(unset)", k ? k : "(unset)");

    /* An ordinary holder: the 4 ms slice as it always was. */
    g_prio = 0; g_queued = 1; new_slice();
    CHECK(!tick_at(3), "a normal holder keeps the lock inside its 4 ms slice");
    h0 = g_slice_handoffs;
    CHECK(tick_at(5), "a normal holder lets the lock go at the slice's end");
    CHECK(g_slice_handoffs == h0 + 1 && g_slice_tc_handoffs == 0,
          "that counts as a hand-over, not a time-critical one");
    CHECK(g_slice_since == t_guest_since, "and starts a new slice");

    /* A time-critical holder with a thread queued: CRI ADX's case. */
    g_prio = THREAD_PRIORITY_TIME_CRITICAL; g_queued = 1; new_slice();
    if (cap_on) {
        CHECK(!tick_at(5), "a time-critical holder keeps the lock past the slice");
        CHECK(!tick_at(49), "and up to just short of the cap");
        CHECK(g_slice_tc_kept == 2 && g_slice_tc_handoffs == 0,
              "both counted as kept, no time-critical hand-over");
        CHECK(tick_at(50), "at the cap it offers the lock");
        CHECK(g_slice_tc_caps == 1 && g_slice_tc_handoffs == 1,
              "counted as a cap reached and a time-critical hand-over");
        CHECK(g_slice_since == t_guest_since, "and the slice restarts from there");
        CHECK(!tick_at(5), "so the next slice is kept again");

        /* Nobody queued at the cap: an offer, no hand-over. */
        g_queued = 0; new_slice();
        h0 = g_slice_tc_handoffs;
        CHECK(tick_at(60), "past the cap with nobody queued it still offers");
        CHECK(g_slice_tc_caps == 2 && g_slice_tc_handoffs == h0,
              "a cap reached, but no hand-over counted");
    } else {
        CHECK(tick_at(5), "with the cap at 0 a time-critical holder lets go at 4 ms");
        CHECK(g_slice_tc_handoffs == 1 && g_slice_tc_kept == 0 && g_slice_tc_caps == 0,
              "as a time-critical hand-over, nothing kept, no cap");
    }

    /* A holder that dropped from time-critical goes back to the 4 ms slice. */
    g_prio = 0; g_queued = 1; new_slice();
    CHECK(tick_at(5), "back at normal priority the 4 ms slice applies again");

    /* The music library's turn: above normal, far below time-critical. */
    { unsigned long kept = g_slice_turn_kept, tc = g_slice_tc_kept, caps;
      g_prio = THREAD_PRIORITY_ABOVE_NORMAL; g_queued = 1; new_slice();
      CHECK(tick_at(5), "above normal but in no turn, the 4 ms slice applies");
      s_turn_flag = 1; new_slice();
      if (cap_on && keep_on) {
          CHECK(!tick_at(5) && !tick_at(49), "in its turn the music thread keeps the lock past the slice");
          CHECK(g_slice_turn_kept == kept + 2 && g_slice_tc_kept == tc,
                "counted as the turn's, not as time-critical");
          caps = g_slice_turn_caps;
          CHECK(tick_at(50) && g_slice_turn_caps == caps + 1, "and offers it at the same cap");
      } else {
          CHECK(tick_at(5), "with either switch at 0 it lets go at 4 ms");
      }
      g_prio = 0; new_slice();
      CHECK(tick_at(5), "the game's own thread, at normal priority, is not kept in a turn");
      s_turn_flag = 0; }

    printf("slice_tc: %s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
