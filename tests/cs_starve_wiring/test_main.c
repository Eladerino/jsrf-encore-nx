/* ── test driver, appended by run.py after the cuts ────────────────
 *
 * The cases drive the real bridges (so the mirror's depth and take
 * time are the game's own bookkeeping) and the real
 * dsloop_yield_check, with the wiring's far-below pieces doubled in
 * the stub block run.py puts between the cuts: g_stub_irql and
 * g_stub_callback are what the guards read, g_stub_drops counts the
 * hand-overs, g_xbox_guest_cpu_preempt is the guest lock's queue, and
 * g_stub_kernel_tid_v is who the kernel thread is. A hold is made
 * old by moving its take time back, exactly as a long hold would
 * read; the 20 ms yield period is waited out for real. */

#define GUEST_BYTES (4u << 20)
#define DS_CS DSLOOP_CS
#define OTHER_CS 0x00002000u
#define KERNEL_TID 987654ul
#define OTHER_TID 777ul

static int failures;
#define CHECK(cond, ...) do { \
    if (!(cond)) { printf("  FAIL: " __VA_ARGS__); putchar('\n'); failures++; } \
} while (0)

static uint8_t *g_guest;

/* What the recompiled caller does before the dispatcher runs a
 * bridge, as tests/cs_lean's driver does it: the argument on the
 * guest stack at the stack pointer (STACK_ARG(0) reads it there),
 * and the dispatcher's own clock read. */
static void call_bridge(void (*bridge)(void), uint32_t cs_va)
{
    *(uint32_t *)(g_guest + g_esp) = cs_va;
    t_entered = (long long)GetTickCount64();
    bridge();
}

static void enter(uint32_t cs_va) { call_bridge(bridge_RtlEnterCriticalSection, cs_va); }
static void leave(uint32_t cs_va) { call_bridge(bridge_RtlLeaveCriticalSection, cs_va); }

static int ds_slot(void) { return gcs_find_lean(DS_CS); }

/* Take the DirectSound section and age the hold past the arming
 * bound, as a hold that has really lasted that long would read. */
static void aged_hold(void)
{
    int h;
    enter(DS_CS);
    h = ds_slot();
    if (h >= 0) g_gcs[h].since -= 300;
}

static void reset_wiring(void)
{
    g_xbox_guest_cpu_preempt = 0;
    g_stub_irql = 0;
    g_stub_callback = 0;
    g_stub_take_on_drop = 0;
    memset((void *)g_gcs_wait, 0, sizeof(g_gcs_wait));
}

static void fake_waiter(uint32_t cs, unsigned long tid)
{
    g_gcs_wait[0].cs = cs;
    g_gcs_wait[0].tid = tid;
}

static void case_guards(void)
{
    reset_wiring();
    aged_hold();
    g_xbox_guest_cpu_preempt = 1;
    g_stub_drops = 0;
    dsloop_yield_check();
    CHECK(g_stub_drops == 1, "guards: a plain raise yields when armed");
    usleep(25000);
    g_stub_irql = DISPATCH_LEVEL;
    dsloop_yield_check();
    CHECK(g_stub_drops == 1, "guards: no yield at DISPATCH_LEVEL");
    g_stub_irql = 0;
    g_stub_callback = 1;
    dsloop_yield_check();
    CHECK(g_stub_drops == 1, "guards: no yield inside a callback");
    g_stub_callback = 0;
    dsloop_yield_check();
    CHECK(g_stub_drops == 2, "guards: the yield resumes once both clear");
    leave(DS_CS);
    if (!failures) printf("guards: no yield at DISPATCH_LEVEL or inside a callback\n");
}

static void case_queue(void)
{
    reset_wiring();
    aged_hold();
    g_stub_drops = 0;
    fake_waiter(OTHER_CS, OTHER_TID);
    dsloop_yield_check();
    CHECK(g_stub_drops == 0,
          "queue: a waiter on another section does not arm the yield");
    g_xbox_guest_cpu_preempt = 1;
    dsloop_yield_check();
    CHECK(g_stub_drops == 1,
          "queue: the guest lock's queue arms it, whatever waits where");
    leave(DS_CS);
    if (!failures) printf("queue: the guest lock's queue arms the yield, "
                          "a waiter on another section does not\n");
}

static void case_kernelwaiter(void)
{
    reset_wiring();
    g_stub_kernel_tid_v = KERNEL_TID;
    aged_hold();
    g_xbox_guest_cpu_preempt = 1;
    g_stub_drops = 0;
    fake_waiter(DS_CS, KERNEL_TID);
    dsloop_yield_check();
    CHECK(g_stub_drops == 0,
          "kernelwaiter: no yield when the kernel thread is the only waiter");
    fake_waiter(DS_CS, OTHER_TID);
    dsloop_yield_check();
    CHECK(g_stub_drops == 1,
          "kernelwaiter: the yield resumes when another waiter joins");
    leave(DS_CS);
    if (!failures) printf("kernelwaiter: the yield stops for a kernel-only "
                          "waiter and resumes when another joins\n");
}

static void case_recurse(void)
{
    int h;
    reset_wiring();
    g_xbox_guest_cpu_preempt = 1;
    g_stub_drops = 0;
    enter(DS_CS);
    enter(DS_CS);
    h = ds_slot();
    CHECK(h >= 0 && g_gcs[h].depth == 2, "recurse: the depth counts both takes");
    g_gcs[h].since -= 300;
    dsloop_yield_check();
    CHECK(g_stub_drops == 1,
          "recurse: a recursive hold yields on its outer take's age");
    leave(DS_CS);
    h = ds_slot();
    CHECK(h >= 0 && g_gcs[h].owner == (unsigned long)GetCurrentThreadId()
          && g_gcs[h].depth == 1,
          "recurse: the inner leave keeps the owner");
    usleep(25000);
    dsloop_yield_check();
    CHECK(g_stub_drops == 2, "recurse: the hold still yields at depth 1");
    leave(DS_CS);
    h = ds_slot();
    CHECK(h >= 0 && g_gcs[h].owner == 0, "recurse: the outer leave clears it");
    dsloop_yield_check();
    CHECK(g_stub_drops == 2, "recurse: no yield once the hold is gone");
    if (!failures) printf("recurse: a recursive hold keeps its age and "
                          "owner until the outer leave\n");
}

static void case_wins(void)
{
    reset_wiring();
    aged_hold();
    g_xbox_guest_cpu_preempt = 1;
    g_stub_take_on_drop = 2;    /* a queued thread and the kernel thread take it */
    g_stub_drops = 0;
    dsloop_yield_check();
    CHECK(g_stub_drops == 1 && t_dsloop_wins == 1,
          "wins: the first yield is a counted kernel win");
    /* Make the once-a-second summary due, then yield again: the line
     * must carry the wins so far, this yield's included. */
    t_dsloop_last_log_ms = (long long)GetTickCount64() - 2000;
    usleep(25000);
    dsloop_yield_check();
    CHECK(g_stub_drops == 2 && t_dsloop_wins == 2,
          "wins: the second yield is counted too");
    leave(DS_CS);
    if (!failures) printf("wins: a yield the kernel thread used is counted\n");
}

int main(int argc, char **argv)
{
    g_guest = calloc(1, GUEST_BYTES);
    if (!g_guest) { printf("no guest memory\n"); return 1; }
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)g_guest;
    g_xbox_code_lo = 0x10000u;
    g_xbox_code_hi = 0xF0000u;
    g_esp = 0x80000u;

    if (argc < 2) return 1;
    if (!strcmp(argv[1], "guards")) case_guards();
    else if (!strcmp(argv[1], "queue")) case_queue();
    else if (!strcmp(argv[1], "kernelwaiter")) case_kernelwaiter();
    else if (!strcmp(argv[1], "recurse")) case_recurse();
    else if (!strcmp(argv[1], "wins")) case_wins();
    else return 1;
    return failures ? 1 : 0;
}
