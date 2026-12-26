/* Appended by run.py after the cuts. Everything that decides is the real
 * code; DirectSound, the waiter and the timer thread are stand-ins. */

static int failures;
#define CHECK(cond, what) do { if (cond) printf("  ok   %s\n", what); \
    else { printf("  FAIL %s\n", what); failures++; } } while (0)

/* Stand-in threads: 1 is the game thread inside DirectSound, 2 the timer. */
static int g_tid;

/* DirectSound's critical section and its lock helper (0x0019E438):
 * taken only at PASSIVE_LEVEL, recursive for its owner. A take that would
 * block on another owner is the freeze, recorded instead of hanging. */
static int ds_owner, ds_depth, ds_would_block;
static int ds_enter(void)
{
    if (xbox_KeCurrentIrql() != PASSIVE_LEVEL) return 0;
    if (ds_owner && ds_owner != g_tid) { ds_would_block++; return 0; }
    ds_owner = g_tid; ds_depth++;
    return 1;
}
static void ds_leave(void) { if (!--ds_depth) ds_owner = 0; }

/* The voice the waiter polls: its retiring bit (0x8000 at +0x12). */
static int voice_retiring;
static int dpc_runs, dpc_ran_at_dispatch, dpc_ran_on;
#define DPC_VA     0x2000u
#define CONTEXT_VA 0x3000u

/* The APU DPC (0x001A23CD): asks for the lock, retires the voice. Its
 * __stdcall `ret 16` takes the return address and four arguments. */
static void fake_voice_dpc(void)
{
    int locked;
    CHECK(BRIDGE_MEM32(g_esp + 4) == DPC_VA && BRIDGE_MEM32(g_esp + 8) == CONTEXT_VA,
          "the DPC gets its object and context on the guest stack");
    dpc_runs++;
    dpc_ran_on = g_tid;
    if (xbox_KeCurrentIrql() >= DISPATCH_LEVEL) dpc_ran_at_dispatch++;
    locked = ds_enter();
    if (!ds_would_block) voice_retiring = 0;
    if (locked) ds_leave();
    g_esp += 20;
    g_eax = 0x5A5A;     /* clobbers, which the drain must not leak */
}

/* The APU handler: KeInsertQueueDpc(&dpc, NULL, NULL), from the guest. */
static void isr_queues_dpc(void)
{
    uint32_t sp = g_esp;
    g_esp -= 12;
    BRIDGE_MEM32(g_esp + 0) = DPC_VA;
    BRIDGE_MEM32(g_esp + 4) = 0;
    BRIDGE_MEM32(g_esp + 8) = 0;
    bridge_KeInsertQueueDpc();
    g_esp = sp;
}

static void reset(void)
{
    memset(g_mem, 0, sizeof g_mem);
    BRIDGE_MEM32(DPC_VA + 12) = 0x001A23CDu;    /* DeferredRoutine */
    BRIDGE_MEM32(DPC_VA + 16) = CONTEXT_VA;     /* DeferredContext */
    g_dpc_head = g_dpc_tail = 0;
    ds_owner = ds_depth = ds_would_block = 0;
    dpc_runs = dpc_ran_at_dispatch = dpc_ran_on = 0;
    g_irql = PASSIVE_LEVEL;
    g_esp = 0x8000;
}

int main(void)
{
    const char *h = getenv("RECOMP_DPC_HERE"), *q = getenv("RECOMP_DPC_IRQL");
    int here_on = !(h && *h == '0'), irql_on = !(q && *q == '0');
    printf("dpc_here: RECOMP_DPC_HERE=%s RECOMP_DPC_IRQL=%s\n",
           h ? h : "(unset)", q ? q : "(unset)");

    /* The Garage freeze: thread 1 is inside DirectSound (holding the
     * section) and waiting for a voice to retire. It takes the APU
     * interrupt on itself; the handler queues the voice DPC. */
    reset();
    g_tid = 1; ds_enter(); voice_retiring = 1;
    g_lock_held = 1; g_lock_takes = 0;
    isr_queues_dpc();
    CHECK(g_dpc_tail != g_dpc_head, "the handler's DPC is queued");
    g_eax = 0x1111;
    kernel_drain_dpcs_here();
    if (here_on) {
        CHECK(dpc_runs == 1 && dpc_ran_on == 1, "the DPC runs on the waiting thread, at once");
        CHECK(dpc_ran_at_dispatch == 1, "at DISPATCH_LEVEL");
        CHECK(ds_would_block == 0, "without waiting on the section its own thread holds");
        CHECK(!voice_retiring, "and the voice retires: the wait can end");
        CHECK(g_irql == PASSIVE_LEVEL, "the thread is back at PASSIVE_LEVEL after");
        CHECK(g_esp == 0x8000 && g_eax == 0x1111, "its guest registers are as they were");
        CHECK(g_dpc_head == g_dpc_tail, "and the queue is empty");
        CHECK(g_lock_takes == 0 && g_lock_held == 1, "the waiter's own guest lock is used, not retaken");
    } else {
        CHECK(dpc_runs == 0 && voice_retiring, "the DPC is left queued for the timer thread");
    }

    /* The timer thread drains whatever is left, while thread 1 still
     * holds the section (it has not got back to its poll yet). */
    g_tid = 2; g_irql = PASSIVE_LEVEL; g_lock_held = 0;
    kernel_drain_dpcs();
    if (here_on) {
        CHECK(dpc_runs == 1, "the timer thread finds nothing to run twice");
    } else if (irql_on) {
        CHECK(dpc_runs == 1 && dpc_ran_on == 2, "the timer thread runs the DPC");
        CHECK(ds_would_block == 0 && !voice_retiring,
              "at DISPATCH_LEVEL it skips the section, so the voice retires");
    } else {
        CHECK(dpc_runs == 1 && dpc_ran_on == 2, "the timer thread runs the DPC");
        CHECK(ds_would_block == 1 && voice_retiring,
              "at PASSIVE_LEVEL it would wait on thread 1 for ever: the old hazard");
    }
    CHECK(g_lock_held == 0, "the timer thread's drain leaves the guest lock as it found it");
    CHECK(g_irql == PASSIVE_LEVEL, "and its IRQL");

    /* A thread already inside a routine does not drain: on the console no
     * DPC runs until it returns. */
    reset();
    g_tid = 1; voice_retiring = 1; g_lock_held = 1;
    isr_queues_dpc();
    t_in_callback = 1;
    CHECK(kernel_drain_dpcs_here() == 0 && dpc_runs == 0,
          "no drain from inside an interrupt, DPC or synchronize routine");
    t_in_callback = 0;
    g_irql = DISPATCH_LEVEL;
    CHECK(kernel_drain_dpcs_here() == 0 && dpc_runs == 0, "nor at DISPATCH_LEVEL");
    g_irql = PASSIVE_LEVEL;

    /* Several queued: each runs exactly once, in order. */
    reset();
    g_tid = 1; g_lock_held = 1;
    isr_queues_dpc(); isr_queues_dpc(); isr_queues_dpc();
    kernel_drain_dpcs_here();
    g_tid = 2; g_lock_held = 0;
    kernel_drain_dpcs();
    CHECK(dpc_runs == 3, "three queued, three run, none twice");

    printf("dpc_here: %s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
