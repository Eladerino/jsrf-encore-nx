/* draw_behind: CActMan::draw (sub_00013930) on a host thread of its own.
 *
 * options.txt draw_behind=N, RECOMP_DRAW_BEHIND. Experimental, off by
 * default: with 0 the wrapper in recomp_manual.c calls the generated body
 * and nothing here runs.
 *
 * The engine thread is CPU-bound on guest code: at 99th Street a pass is
 * about 36.7 ms, of which about 12 ms is the draw phase. Running the draw
 * for pass N on another core while the engine runs the logic for pass N+1
 * is the one way to overlap the two without the generated code changing.
 * The lifted code keeps all of a guest thread's state in thread-locals
 * (registers, x87 and SSE state, the TIB pointer) and its stack in guest
 * memory, so a call can move to another host thread if that state, and the
 * stack bytes the callee reads, go with it.
 *
 *   1  same work, other thread: the engine hands the call over and waits
 *      for it. No overlap and no speedup; it proves that the draw runs
 *      correctly on another host thread before anything overlaps.
 *   2  one pass behind: the engine waits for the previous draw, hands this
 *      one over and returns at once. Only one draw is ever in flight. The
 *      first DB_LEARN draws are waited for, to learn how the function
 *      returns (see db_contract); if a later draw breaks that, every draw
 *      is waited for from then on.
 *   3  as 1, but the draw thread takes the guest lock like any other guest
 *      thread instead of running outside it. Only for bisecting: if 3 runs
 *      and 1 does not, the lock exemption is what breaks.
 *
 * In 1 and 2 the draw thread is exempt from the guest lock
 * (xbox_guest_lock_set_exempt, kernel_bridge.c): it never takes it, is
 * never switched out by the time slice and takes no interrupts. Mode 2
 * cannot overlap otherwise, and mode 1 runs the draw exactly as mode 2
 * will so that it tests that too. In mode 2 the draw thread shares with
 * the engine, unlocked:
 *   - all of guest memory: the actor lists the draw walks, the objects
 *     LOGIC N+1 frees or rebuilds while draw N still reads them, the
 *     Timer object both may update, the game's own heap if the title
 *     allocates during the draw without a lock of its own;
 *   - the TLS block behind fs:[4] and the context behind fs:[0x28] (the
 *     draw thread's TIB is a copy of the engine's with its own SEH head),
 *     so the CRT's per-thread data and XAPI's last error are one for both;
 *   - D3D's device and its pushbuffer, guarded only at KickOff by the
 *     render lock below; a D3D call from LOGIC that writes the pushbuffer
 *     without kicking races the draw outright;
 *   - the runtime's unlocked state that the guest lock used to cover: the
 *     DPC queue (KeInsertQueueDpc), KeSynchronizeExecution (no lock of its
 *     own), the per-ordinal counters, and every static in recomp_manual.c's
 *     wrappers that the draw passes through.
 * In every mode the engine waits with the guest lock dropped, so other
 * guest threads, the timer thread's interrupts and D3D's DPCs run beside
 * the draw instead of between its instructions; a section D3D protects by
 * raising IRQL is not protected on the draw thread (counted as raises).
 *
 * The render lock R: the draw owns it from hand-off until it returns, and
 * a KickOff anywhere else (sub_001912A0, through draw_behind_kick_enter)
 * waits for it. Lock order is the guest lock, then R, and nobody waits
 * for R holding the guest lock, so the draw thread can always finish.
 * An engine KickOff that finds a draw in flight means LOGIC issues D3D:
 * those are counted and are the answer to whether mode 2 can be safe.
 *
 * Needs a gen run: sub_00013930 becomes a wrap in recomp_manual.c, which
 * the generator has to emit as sub_00013930_gen. Generated code from
 * before the wrap (SKIP_RECOMP=1 on an old port/recomp/gen) may never
 * call the wrapper; [DRAWB] then counts no draws.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>

#include "xbox_memory_layout.h"
#if !defined(_WIN32)
#include "platform/win32_compat.h"
#endif

/* The guest register file, as kernel_bridge.c declares it: with FIX2 the
 * integer registers are global register variables from the force-included
 * recomp_guest_regs.h and have no storage to name here. */
#if !defined(JSRF_GUEST_REGS_IN_CPU)
extern RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
extern RECOMP_TLS uint32_t g_ebx, g_esi, g_edi;
extern RECOMP_TLS int g_fp_top;
#endif
extern RECOMP_TLS double g_fp_stack[8];
#if !defined(RECOMP_REGS_BLOCK)
extern RECOMP_TLS uint32_t g_seh_ebp, g_ebp, g_eflags, g_mxcsr;
extern RECOMP_TLS int g_df, g_fp_cmp;
extern RECOMP_TLS uint16_t g_fp_control_word, g_fp_cc;
extern RECOMP_TLS RecompXmm g_xmm0, g_xmm1, g_xmm2, g_xmm3;
extern RECOMP_TLS RecompXmm g_xmm4, g_xmm5, g_xmm6, g_xmm7;
extern RECOMP_TLS RecompMmx g_mm0, g_mm1, g_mm2, g_mm3;
extern RECOMP_TLS RecompMmx g_mm4, g_mm5, g_mm6, g_mm7;
#endif
extern ptrdiff_t g_xbox_mem_offset;

/* kernel_bridge.c */
int  xbox_guest_lock_drop(void);
void xbox_guest_lock_retake(int held);
void xbox_guest_lock_acquire(void);
void xbox_guest_lock_release(void);
void xbox_guest_lock_set_exempt(int on);
int  xbox_guest_cs_held_here(void);
void xbox_guest_exempt_kernel_take(unsigned long *raises, unsigned long *total,
                                   unsigned *ord, unsigned long *n, int k);

/* Called from recomp_manual.c's two wrappers and the Switch reporter. */
void draw_behind_call(void (*gen)(void));
int  draw_behind_kick_enter(void);
void draw_behind_kick_leave(int token);
void draw_behind_report(double window_s);

#define DB_MEM ((uint8_t *)(uintptr_t)g_xbox_mem_offset)
#define DB_MEM32(va) (*(volatile uint32_t *)(DB_MEM + (uint32_t)(va)))

/* The caller's stack bytes the draw gets a copy of, from its esp up: the
 * return address, the arguments and the caller's own frame. The frame is
 * in it because a lifted function without a prologue reads its caller's
 * frame through g_ebp (translator.py, "frameless: caller's frame"), so
 * g_ebp, g_seh_ebp and the SEH head are moved into the copy when they
 * point into it. 2 KB covers the arguments many times over and an
 * ordinary frame. Nothing is written back blindly (db_finish_sync). A
 * pointer into the caller's stack held anywhere else (another register,
 * an argument) is not moved: in mode 2 the draw would read through it
 * after the engine has moved on, so those are counted (stack refs). */
#define DB_WINDOW      2048u
/* The draw thread's guest stack, from the guest heap (not the thread
 * stack pool, which PsCreateSystemThreadEx needs), with its TIB in the
 * lowest page. 512 KB, as a spawned guest thread gets. */
#define DB_STACK_BYTES (512u * 1024u)
#define DB_TIB_BYTES   0x40u
/* Host stack: lifted code recurses on the host stack as deep as the guest
 * does; the engine thread has 16 MB, the draw is a subtree of its work. */
#define DB_HOST_STACK  (8u << 20)
/* Mode 2 waits for this many draws before overlapping any. */
#define DB_LEARN       3
#define DB_WATCHDOG_NS 500000000ull
/* D3D's device pointer; [dev+0] is its pushbuffer put (recomp_manual.c,
 * ws_inject_words). */
#define DB_D3D_DEVICE_VA 0x0019DCE0u

typedef struct {
    uint32_t eax, ecx, edx, ebx, esi, edi, esp, ebp, seh_ebp, eflags, mxcsr;
    int df, fp_top, fp_cmp;
    uint16_t fp_cw, fp_cc;
    double fp_stack[8];
    RecompXmm xmm[8];
    RecompMmx mm[8];
} DbRegs;

typedef struct {
    void (*gen)(void);
    DbRegs in, out;            /* in.esp is the draw thread's, not the caller's */
    uint32_t caller_esp;
    uint8_t window[DB_WINDOW]; /* the caller's bytes at hand-off */
    uint32_t put_after;
    int put_ok, sync;
    unsigned long seq;
    uint64_t t_post, t_start, t_end;
} DbJob;

enum { DB_R_FREE, DB_R_DRAW, DB_R_KICK };

int g_draw_behind_mode = -1;   /* read by recomp_manual.c's two wrappers */
static int db_mode;

static pthread_mutex_t db_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t db_cv_post = PTHREAD_COND_INITIALIZER;
static pthread_cond_t db_cv_done = PTHREAD_COND_INITIALIZER;
static pthread_cond_t db_cv_r = PTHREAD_COND_INITIALIZER;
/* Under db_mu. */
static int db_posted, db_busy, db_r_owner;
static unsigned long db_seq;
static DbJob db_job;           /* the one draw in flight, or the last one */
static uint64_t db_wd_said;    /* last watchdog line, by the draw's age */

static int db_thread_state;    /* 0 not started, 1 running, -1 none */
static uint32_t db_stack_lo, db_stack_top, db_tib;

/* 1 on a thread that has handed a draw over, 2 on the draw thread. */
static RECOMP_TLS int t_db_role;
static RECOMP_TLS int t_db_nest;

/* What the engine knows about the return, and the last draw's results.
 * Engine side only: read and written by the thread that hands off, after
 * the draw before has finished. */
static int db_learned, db_contract_bad;
static uint32_t db_esp_delta;
static DbRegs db_prev_out;
static int db_prev_unchecked;
static int db_put_valid;
static uint32_t db_put_after;

/* The report's window. Under db_mu, except the draw thread's KickOffs. */
static struct {
    unsigned long handed, sync, overlapped, inline_cs, inline_nested, inline_span;
    uint64_t sync_wait_ns, prev_wait_ns, busy_ns, max_draw_ns;
    unsigned long put_checked, put_moved, put_wraps;
    uint64_t put_bytes;
    unsigned long stack_refs_reg, stack_refs_arg, regs_changed, window_writes;
    unsigned long kicks_engine, kicks_engine_waited, kicks_other, kicks_other_waited;
    uint64_t kick_wait_ns;
} db_w;
static unsigned long db_kicks_draw;   /* atomic */

static uint64_t db_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void db_save(DbRegs *r)
{
    r->eax = g_eax; r->ecx = g_ecx; r->edx = g_edx;
    r->ebx = g_ebx; r->esi = g_esi; r->edi = g_edi; r->esp = g_esp;
    r->ebp = g_ebp; r->seh_ebp = g_seh_ebp; r->eflags = g_eflags; r->df = g_df;
    r->fp_top = g_fp_top; r->fp_cmp = g_fp_cmp; r->fp_cw = g_fp_control_word;
    r->fp_cc = g_fp_cc; r->mxcsr = g_mxcsr;
    memcpy(r->fp_stack, g_fp_stack, sizeof r->fp_stack);
    r->xmm[0] = g_xmm0; r->xmm[1] = g_xmm1; r->xmm[2] = g_xmm2; r->xmm[3] = g_xmm3;
    r->xmm[4] = g_xmm4; r->xmm[5] = g_xmm5; r->xmm[6] = g_xmm6; r->xmm[7] = g_xmm7;
    r->mm[0] = g_mm0; r->mm[1] = g_mm1; r->mm[2] = g_mm2; r->mm[3] = g_mm3;
    r->mm[4] = g_mm4; r->mm[5] = g_mm5; r->mm[6] = g_mm6; r->mm[7] = g_mm7;
}

static void db_load(const DbRegs *r)
{
    g_eax = r->eax; g_ecx = r->ecx; g_edx = r->edx;
    g_ebx = r->ebx; g_esi = r->esi; g_edi = r->edi; g_esp = r->esp;
    g_ebp = r->ebp; g_seh_ebp = r->seh_ebp; g_eflags = r->eflags; g_df = r->df;
    g_fp_top = r->fp_top; g_fp_cmp = r->fp_cmp; g_fp_control_word = r->fp_cw;
    g_fp_cc = r->fp_cc; g_mxcsr = r->mxcsr;
    memcpy(g_fp_stack, r->fp_stack, sizeof r->fp_stack);
    g_xmm0 = r->xmm[0]; g_xmm1 = r->xmm[1]; g_xmm2 = r->xmm[2]; g_xmm3 = r->xmm[3];
    g_xmm4 = r->xmm[4]; g_xmm5 = r->xmm[5]; g_xmm6 = r->xmm[6]; g_xmm7 = r->xmm[7];
    g_mm0 = r->mm[0]; g_mm1 = r->mm[1]; g_mm2 = r->mm[2]; g_mm3 = r->mm[3];
    g_mm4 = r->mm[4]; g_mm5 = r->mm[5]; g_mm6 = r->mm[6]; g_mm7 = r->mm[7];
}

static int db_read_put(uint32_t *put)
{
    uint32_t dev;
    if (!xbox_guest_span(DB_D3D_DEVICE_VA, 4)) return 0;
    dev = DB_MEM32(DB_D3D_DEVICE_VA);
    if (!xbox_guest_span(dev, 4)) return 0;
    *put = DB_MEM32(dev);
    return 1;
}

static void db_deadline(struct timespec *ts, long ms)
{
    clock_gettime(CLOCK_REALTIME, ts);
    ts->tv_nsec += ms * 1000000L;
    ts->tv_sec += ts->tv_nsec / 1000000000L;
    ts->tv_nsec %= 1000000000L;
}

/* Called with db_mu held while somebody waits on the draw: says so once
 * every half second of a draw's age past DB_WATCHDOG_NS. */
static void db_watchdog_locked(const char *who)
{
    uint64_t now, age;
    if (!db_busy || !db_job.t_post) return;
    now = db_now_ns();
    age = now - db_job.t_post;
    if (age < DB_WATCHDOG_NS || age - db_wd_said < DB_WATCHDOG_NS) return;
    db_wd_said = age;
    fprintf(stderr, "[DRAWB] WATCHDOG: draw #%lu has been in flight %.0f ms%s%s "
                    "(a draw takes ~12 ms; past a second this is a hang: a guest lock "
                    "the waiter holds, or a wait only the engine could end)\n",
            db_job.seq, age / 1e6, db_job.t_start ? "" : ", not yet started",
            who);
    fflush(stderr);
}

/* Wait, outside the guest lock, until no draw is in flight. Returns the
 * time waited. The lock is dropped because the draw may wait on something
 * only another guest thread or a DPC delivers, and those need the lock. */
static uint64_t db_wait_idle(void)
{
    uint64_t t0;
    int held;
    pthread_mutex_lock(&db_mu);
    if (!db_busy) { pthread_mutex_unlock(&db_mu); return 0; }
    pthread_mutex_unlock(&db_mu);
    held = xbox_guest_lock_drop();
    t0 = db_now_ns();
    pthread_mutex_lock(&db_mu);
    while (db_busy) {
        struct timespec ts;
        db_deadline(&ts, 100);
        pthread_cond_timedwait(&db_cv_done, &db_mu, &ts);
        db_watchdog_locked(", the engine waiting for it");
    }
    pthread_mutex_unlock(&db_mu);
    t0 = db_now_ns() - t0;
    xbox_guest_lock_retake(held);
    return t0;
}

/* Wait with db_mu held (and the guest lock already dropped) for R. */
static void db_wait_r_locked(void)
{
    while (db_r_owner != DB_R_FREE) {
        struct timespec ts;
        db_deadline(&ts, 100);
        pthread_cond_timedwait(&db_cv_r, &db_mu, &ts);
        db_watchdog_locked(", a KickOff waiting for it");
    }
}

/* ---- the draw thread ----------------------------------------------- */

#ifdef JSRF_HAZARD_BUILD
/* port/hazard_trace.c: the draw body is EXEC on this thread too, and its
 * stack and TIB page are private to it as in mode 2. */
void hazard_trace_draw_thread(int on, uint32_t stack_lo, uint32_t stack_hi);
#endif

static void db_run(DbJob *j)
{
    if (db_mode == 3) xbox_guest_lock_acquire();
    db_load(&j->in);
#ifdef JSRF_HAZARD_BUILD
    hazard_trace_draw_thread(1, db_tib, db_tib + DB_STACK_BYTES);
#endif
    j->gen();
#ifdef JSRF_HAZARD_BUILD
    hazard_trace_draw_thread(0, 0, 0);
#endif
    db_save(&j->out);
    j->put_ok = db_read_put(&j->put_after);
    if (db_mode == 3) xbox_guest_lock_release();
}

static DWORD WINAPI db_thread_main(LPVOID unused)
{
    (void)unused;
    t_db_role = 2;
    if (db_mode != 3) xbox_guest_lock_set_exempt(1);
    g_fs_base = db_tib;
    pthread_mutex_lock(&db_mu);
    for (;;) {
        uint64_t t0, t1;
        while (!db_posted) pthread_cond_wait(&db_cv_post, &db_mu);
        db_posted = 0;
        db_job.t_start = t0 = db_now_ns();
        pthread_mutex_unlock(&db_mu);

        db_run(&db_job);

        t1 = db_now_ns();
        pthread_mutex_lock(&db_mu);
        db_job.t_end = t1;
        db_w.busy_ns += t1 - t0;
        if (t1 - t0 > db_w.max_draw_ns) db_w.max_draw_ns = t1 - t0;
        if (db_r_owner == DB_R_DRAW) db_r_owner = DB_R_FREE;
        db_busy = 0;
        db_wd_said = 0;
        pthread_cond_broadcast(&db_cv_done);
        pthread_cond_broadcast(&db_cv_r);
    }
    return 0;
}

static int db_thread_ready(void)
{
    uint32_t base;
    int ok;
    if (__atomic_load_n(&db_thread_state, __ATOMIC_ACQUIRE))
        return db_thread_state > 0;
    pthread_mutex_lock(&db_mu);
    if (!db_thread_state) {
        /* Atomic, as the unlocked fast path above reads it. */
        __atomic_store_n(&db_thread_state, -1, __ATOMIC_RELAXED);
        base = xbox_HeapAlloc(DB_STACK_BYTES, 4096);
        if (!base) {
            fprintf(stderr, "[DRAWB] no guest memory for the draw thread's stack: "
                            "every draw runs in place\n");
        } else {
            /* The TIB page: what the copy at each hand-off does not cover
             * reads as zero, as past the end of a spawned thread's TIB. */
            memset(DB_MEM + base, 0, 0x1000u);
            db_tib = base;
            db_stack_lo = base + 0x1000u;
            db_stack_top = base + DB_STACK_BYTES - 16u;
            if (!CreateThread(NULL, DB_HOST_STACK, db_thread_main, NULL, 0, NULL)) {
                fprintf(stderr, "[DRAWB] could not start the draw thread: every "
                                "draw runs in place\n");
            } else {
                fprintf(stderr, "[DRAWB] draw thread started: guest stack "
                                "%08X-%08X, TIB %08X\n",
                        db_stack_lo, db_stack_top + 16u, db_tib);
                __atomic_store_n(&db_thread_state, 1, __ATOMIC_RELEASE);
            }
        }
    }
    ok = db_thread_state > 0;
    pthread_mutex_unlock(&db_mu);
    return ok;
}

/* ---- the engine side ---------------------------------------------- */

static void draw_behind_init(void)
{
    static const char *const what[4] = {
        "", "the engine waits for each draw (no overlap: a correctness check)",
        "one pass behind the engine, overlapped once the first draws have "
        "been checked",
        "the engine waits for each draw and the draw thread takes the guest "
        "lock (bisect arm)",
    };
    const char *e = getenv("RECOMP_DRAW_BEHIND");
    int m = e ? atoi(e) : 0;
    if (m < 0 || m > 3) m = 0;
    db_mode = m;
    if (__atomic_exchange_n(&g_draw_behind_mode, m, __ATOMIC_ACQ_REL) < 0 && m)
        fprintf(stderr, "[DRAWB] draw_behind=%d: CActMan::draw runs on its own "
                        "host thread, %s. Needs generated code with the "
                        "sub_00013930 wrap: with older code no draws are counted.\n",
                m, what[m]);
}

/* A frame pointer into the caller's window, moved to the same place in the
 * draw's copy; anything else as it is. */
static uint32_t db_into_copy(uint32_t v, uint32_t e, uint32_t sp)
{
    return v - e < DB_WINDOW ? sp + (v - e) : v;
}
/* And back: a frame pointer the draw left on its own stack, to where the
 * same frame would have been on the caller's, as running in place leaves
 * it. */
static uint32_t db_out_of_copy(uint32_t v, uint32_t e, uint32_t sp)
{
    return v >= db_stack_lo && v < sp + DB_WINDOW ? e + (v - sp) : v;
}

/* The mode, read once from the environment by whichever thread gets here
 * first. The acquire pairs with the exchange above, so a thread that sees
 * the mode also sees db_mode. */
static int db_get_mode(void)
{
    int m = __atomic_load_n(&g_draw_behind_mode, __ATOMIC_ACQUIRE);
    if (m < 0) {
        draw_behind_init();
        m = __atomic_load_n(&g_draw_behind_mode, __ATOMIC_ACQUIRE);
    }
    return m;
}

/* Registers and the copied arguments that point into the caller's stack:
 * in mode 2 the engine has moved on and reuses that memory while the draw
 * may still read through them. The frame pointers moved into the copy are
 * not counted; ones that point past it are. */
static void db_scan_refs(const DbJob *j, uint32_t e)
{
    const uint32_t lo = e, hi = e + 0x100000u;
    uint32_t regs[8], nargs, i;
    regs[0] = j->in.eax; regs[1] = j->in.ecx; regs[2] = j->in.edx;
    regs[3] = j->in.ebx; regs[4] = j->in.esi; regs[5] = j->in.edi;
    regs[6] = j->in.ebp; regs[7] = j->in.seh_ebp;
    for (i = 0; i < 8; i++)
        if (regs[i] >= lo && regs[i] < hi
            && !(regs[i] >= db_stack_lo && regs[i] <= db_stack_top))
            db_w.stack_refs_reg++;
    /* Callee-popped arguments are known from the return; a callee that
     * pops none may still take caller-popped ones, so look at two. */
    nargs = db_esp_delta > 4 ? (db_esp_delta - 4) / 4 : 2;
    for (i = 0; i < nargs && 4 + i * 4 + 4 <= DB_WINDOW; i++) {
        uint32_t w;
        memcpy(&w, j->window + 4 + i * 4, 4);
        if (w >= lo && w < hi) db_w.stack_refs_arg++;
    }
}

static void db_post(void (*gen)(void), uint32_t e, int sync)
{
    static int said;
    DbJob *j = &db_job;
    uint8_t *m = DB_MEM;
    uint32_t sp;
    int held = 0;

    db_save(&j->in);
    j->gen = gen;
    j->caller_esp = e;
    j->sync = sync;
    j->t_start = j->t_end = 0;
    memcpy(j->window, m + e, DB_WINDOW);
    /* Same alignment mod 16 as the caller's: nothing should care, and then
     * nothing can. */
    sp = ((db_stack_top - DB_WINDOW - 16u) & ~15u) | (e & 15u);
    memcpy(m + sp, j->window, DB_WINDOW);
    j->in.esp = sp;
    j->in.ebp = db_into_copy(j->in.ebp, e, sp);
    j->in.seh_ebp = db_into_copy(j->in.seh_ebp, e, sp);
    /* The TIB: the caller's, with the SEH head it has now (moved into the
     * copy if it is there), so a chain walk from the draw continues into
     * the caller's frames as it would have. Self (fs:[0x18]) is repointed
     * when it pointed at the caller's TIB. */
    memcpy(m + db_tib, m + g_fs_base, DB_TIB_BYTES);
    DB_MEM32(db_tib) = db_into_copy(DB_MEM32(db_tib), e, sp);
    if (DB_MEM32(g_fs_base + 0x18u) == g_fs_base) DB_MEM32(db_tib + 0x18u) = db_tib;
    if (!said) {
        uint32_t a1, a2;
        memcpy(&a1, j->window + 4, 4);
        memcpy(&a2, j->window + 8, 4);
        said = 1;
        fprintf(stderr, "[DRAWB] first hand-off: caller esp %08X returns to %08X, "
                        "[esp+4] %08X [esp+8] %08X, ecx %08X, fs %08X\n",
                e, DB_MEM32(e), a1, a2, j->in.ecx, g_fs_base);
    }

    pthread_mutex_lock(&db_mu);
    if (db_r_owner != DB_R_FREE) {
        /* A KickOff elsewhere holds R: let it finish, outside the lock. */
        pthread_mutex_unlock(&db_mu);
        held = xbox_guest_lock_drop();
        pthread_mutex_lock(&db_mu);
        db_wait_r_locked();
    }
    /* Every hand-off, waited for or not: the references are a property
     * of what the draw is handed, the same in every mode, and counting
     * them only for overlapped draws left modes 1 and 3 (and mode 2's
     * learning draws) reporting 0 by construction, though the flight
     * recipe treats any as a no-go in every arm. */
    db_scan_refs(j, e);
    db_r_owner = DB_R_DRAW;
    db_busy = 1;
    db_posted = 1;
    j->seq = ++db_seq;
    j->t_post = db_now_ns();
    db_w.handed++;
    if (sync) db_w.sync++; else db_w.overlapped++;
    pthread_cond_signal(&db_cv_post);
    pthread_mutex_unlock(&db_mu);
    if (held) xbox_guest_lock_retake(held);
}

/* Whether a finished draw kept to what mode 2 assumes when it returns
 * before the draw has run: esp moved by the same amount as every draw
 * before it (its ret and ret N), the callee-saved registers and the x87
 * depth as they were, and the control words and direction flag untouched.
 * eax, ecx and edx are scratch across a call; mode 2 hands back the last
 * draw's, the nearest thing to what this one will leave. */
static int db_kept(const DbJob *j, uint32_t delta)
{
    return delta >= 4 && delta <= DB_WINDOW && !(delta & 3u)
        && j->out.ebx == j->in.ebx && j->out.esi == j->in.esi
        && j->out.edi == j->in.edi && j->out.fp_top == j->in.fp_top
        && j->out.fp_cw == j->in.fp_cw && j->out.mxcsr == j->in.mxcsr
        && j->out.df == j->in.df;
}

static void db_contract(const DbJob *j, uint32_t delta, int overlapped)
{
    int kept = db_kept(j, delta);
    if (kept && !db_learned) db_esp_delta = delta;
    if (kept && delta == db_esp_delta) {
        if (db_learned < DB_LEARN && ++db_learned == DB_LEARN)
            fprintf(stderr, "[DRAWB] CActMan::draw returns with esp +%u, ebx/esi/edi, "
                            "x87 depth and control words kept; eax/ecx/edx "
                            "%08X/%08X/%08X (were %08X/%08X/%08X)%s\n",
                    db_esp_delta, j->out.eax, j->out.ecx, j->out.edx,
                    j->in.eax, j->in.ecx, j->in.edx,
                    db_mode == 2 ? ": overlapping from now on" : "");
        return;
    }
    if (db_contract_bad) return;
    db_contract_bad = 1;
    fprintf(stderr, "[DRAWB] CONTRACT: draw #%lu returned with esp +%u (expected +%u), "
                    "ebx %s, esi %s, edi %s, x87 depth %d -> %d, cw %04X -> %04X, "
                    "mxcsr %08X -> %08X, df %d -> %d%s\n",
            j->seq, delta, db_esp_delta,
            j->out.ebx == j->in.ebx ? "kept" : "CHANGED",
            j->out.esi == j->in.esi ? "kept" : "CHANGED",
            j->out.edi == j->in.edi ? "kept" : "CHANGED",
            j->in.fp_top, j->out.fp_top, j->in.fp_cw, j->out.fp_cw,
            j->in.mxcsr, j->out.mxcsr, j->in.df, j->out.df,
            db_mode != 2 ? " (informational in this mode)"
            : overlapped ? ": the engine already went on with the assumed return; "
                           "every draw is waited for from now on"
                         : ": every draw is waited for from now on");
    fflush(stderr);
}

/* A waited-for draw: everything back as if it had run on this thread. */
static void db_finish_sync(uint32_t e)
{
    DbJob *j = &db_job;
    uint8_t *m = DB_MEM;
    uint32_t sp = j->in.esp, delta = j->out.esp - sp, i;
    DbRegs r = j->out;
    unsigned long wrote = 0;
    /* The callee may write its own arguments, and a frameless one its
     * caller's frame through g_ebp; copy back the bytes it changed in its
     * copy and only those, because the caller's frame may also have been
     * written for real through a pointer. In mode 2 such writes would
     * never reach the caller: counted, above the return address. */
    for (i = 0; i < DB_WINDOW; i++)
        if (m[sp + i] != j->window[i]) {
            m[e + i] = m[sp + i];
            if (i >= 4) wrote++;
        }
    if (wrote) {
        pthread_mutex_lock(&db_mu); db_w.window_writes += wrote; pthread_mutex_unlock(&db_mu);
    }
    db_contract(j, delta, 0);
    r.esp = e + delta;
    r.ebp = db_out_of_copy(r.ebp, e, sp);
    r.seh_ebp = db_out_of_copy(r.seh_ebp, e, sp);
    db_load(&r);
    db_prev_out = j->out;
    db_prev_unchecked = 0;
    db_put_valid = j->put_ok;
    db_put_after = j->put_after;
}

/* A draw still running: return as the function returns, from what the
 * waited-for draws showed. */
static void db_return_early(uint32_t e)
{
    g_esp = e + db_esp_delta;
    g_eax = db_prev_out.eax;
    g_ecx = db_prev_out.ecx;
    g_edx = db_prev_out.edx;
    db_prev_unchecked = 1;
    db_put_valid = 0;
}

/* The overlapped draw before this call, once it has finished. */
static void db_check_prev(void)
{
    DbJob *j = &db_job;
    if (!db_prev_unchecked) return;
    db_prev_unchecked = 0;
    db_contract(j, j->out.esp - j->in.esp, 1);
    if (j->out.eax != db_prev_out.eax || j->out.ecx != db_prev_out.ecx
        || j->out.edx != db_prev_out.edx) {
        pthread_mutex_lock(&db_mu); db_w.regs_changed++; pthread_mutex_unlock(&db_mu);
    }
    db_prev_out = j->out;
    db_put_valid = j->put_ok;
    db_put_after = j->put_after;
}

/* Has the pushbuffer's put moved since the last draw returned? Then
 * something outside the draw (LOGIC, Present, another thread) wrote D3D
 * commands. Exact in modes 1 and 3, where nothing else runs on the engine
 * during the draw; in mode 2 it sees only what happened after the draw
 * finished. */
static void db_note_put(void)
{
    uint32_t put;
    if (!db_put_valid || !db_read_put(&put)) return;
    pthread_mutex_lock(&db_mu);
    db_w.put_checked++;
    if (put != db_put_after) {
        db_w.put_moved++;
        if (put > db_put_after) db_w.put_bytes += put - db_put_after;
        else db_w.put_wraps++;
    }
    pthread_mutex_unlock(&db_mu);
}

static void db_report_due(void)
{
#if !defined(__SWITCH__)
    /* The Switch prints from its 2 s perf reporter; elsewhere the engine
     * prints its own, here between draws. */
    static uint64_t next;
    uint64_t now = db_now_ns();
    if (!next) next = now + 2000000000ull;
    else if (now >= next) {
        next = now + 2000000000ull;
        draw_behind_report(2.0);
    }
#endif
}

void draw_behind_call(void (*gen)(void))
{
    uint32_t e;
    int sync;
    if (!db_get_mode()) { gen(); return; }
    db_report_due();
    if (t_db_role == 2 || t_db_nest) {
        /* Called from the draw itself, or from inside a hand-off. */
        pthread_mutex_lock(&db_mu); db_w.inline_nested++; pthread_mutex_unlock(&db_mu);
        gen();
        return;
    }
    if (!db_thread_ready()) { gen(); return; }
    t_db_role = 1;
    t_db_nest = 1;   /* a call from inside this one runs in place */
    e = g_esp;
    if (!xbox_guest_span(e, DB_WINDOW)) {
        uint64_t w = db_wait_idle();
        pthread_mutex_lock(&db_mu);
        db_w.inline_span++; db_w.prev_wait_ns += w;
        pthread_mutex_unlock(&db_mu);
        db_check_prev();
        gen();
        db_save(&db_prev_out);   /* what the next early return hands back */
        db_put_valid = 0;
        t_db_nest = 0;
        return;
    }

    /* One draw in flight: the one before this finishes first. */
    if (xbox_guest_cs_held_here() > 0 && db_prev_unchecked) {
        static int said;
        if (!said++)
            fprintf(stderr, "[DRAWB] the engine holds a guest critical section while "
                            "waiting for the previous draw: if that draw wants it "
                            "too, this is the hang the watchdog reports\n");
    }
    {
        uint64_t w = db_wait_idle();
        pthread_mutex_lock(&db_mu); db_w.prev_wait_ns += w; pthread_mutex_unlock(&db_mu);
    }
    db_check_prev();

    /* Holding a guest critical section the draw may take: its owner is
     * this host thread, so the draw thread would wait for us while we
     * wait for it. Run this one in place. */
    if (xbox_guest_cs_held_here() > 0) {
        static int said;
        pthread_mutex_lock(&db_mu); db_w.inline_cs++; pthread_mutex_unlock(&db_mu);
        if (!said++)
            fprintf(stderr, "[DRAWB] the engine called CActMan::draw holding %d guest "
                            "critical section(s): that draw runs in place (counted "
                            "as \"holding a lock\")\n", xbox_guest_cs_held_here());
        gen();
        db_save(&db_prev_out);
        db_put_valid = 0;
        t_db_nest = 0;
        return;
    }

    db_note_put();
    sync = db_mode != 2 || db_learned < DB_LEARN || db_contract_bad;
    db_post(gen, e, sync);
    if (sync) {
        uint64_t w = db_wait_idle();
        pthread_mutex_lock(&db_mu); db_w.sync_wait_ns += w; pthread_mutex_unlock(&db_mu);
        db_finish_sync(e);
    } else {
        db_return_early(e);
    }
    t_db_nest = 0;
}

/* ---- KickOff and the render lock ---------------------------------- */

/* Before D3D's KickOff (sub_001912A0). Returns a token for
 * draw_behind_kick_leave: nonzero when this KickOff took R. */
int draw_behind_kick_enter(void)
{
    uint64_t t0;
    int held, engine;
    if (!db_get_mode()) return 0;
    if (t_db_role == 2) {
        __atomic_add_fetch(&db_kicks_draw, 1, __ATOMIC_RELAXED);
        return 0;   /* the draw owns R already */
    }
    engine = t_db_role == 1;
    pthread_mutex_lock(&db_mu);
    if (db_r_owner == DB_R_FREE) {
        db_r_owner = DB_R_KICK;
        if (engine) db_w.kicks_engine++; else db_w.kicks_other++;
        pthread_mutex_unlock(&db_mu);
        return 1;
    }
    pthread_mutex_unlock(&db_mu);
    held = xbox_guest_lock_drop();
    t0 = db_now_ns();
    pthread_mutex_lock(&db_mu);
    db_wait_r_locked();
    db_r_owner = DB_R_KICK;
    if (engine) { db_w.kicks_engine++; db_w.kicks_engine_waited++; }
    else { db_w.kicks_other++; db_w.kicks_other_waited++; }
    db_w.kick_wait_ns += db_now_ns() - t0;
    pthread_mutex_unlock(&db_mu);
    xbox_guest_lock_retake(held);
    return 1;
}

void draw_behind_kick_leave(int token)
{
    if (!token) return;
    pthread_mutex_lock(&db_mu);
    db_r_owner = DB_R_FREE;
    pthread_cond_broadcast(&db_cv_r);
    pthread_mutex_unlock(&db_mu);
}

/* ---- the report --------------------------------------------------- */

/* Every 2 s while the mode is on: the Switch perf reporter calls this
 * (port/switch/jsrf_switch.c); elsewhere db_report_due does. */
void draw_behind_report(double window_s)
{
    static const char *const name[4] = { "", "1 (waits)", "2 (one pass behind)",
                                         "3 (waits, locked)" };
    unsigned long raises, total, n[6], kd;
    unsigned ord[6];
    char calls[160];
    int i, k = 0;
    uint64_t age = 0, now;
    static uint64_t last;
    if (__atomic_load_n(&g_draw_behind_mode, __ATOMIC_ACQUIRE) <= 0) return;
    /* The window as measured: the caller's period, except the first. */
    now = db_now_ns();
    if (last && now > last) window_s = (now - last) / 1e9;
    last = now;
    kd = __atomic_exchange_n(&db_kicks_draw, 0, __ATOMIC_RELAXED);
    xbox_guest_exempt_kernel_take(&raises, &total, ord, n, 6);
    calls[0] = 0;
    for (i = 0; i < 6 && n[i]; i++)
        k += snprintf(calls + k, sizeof calls - (size_t)k, "%s%u x%lu",
                      i ? ", " : "", ord[i], n[i]);

    pthread_mutex_lock(&db_mu);
    if (db_busy && db_job.t_post) age = db_now_ns() - db_job.t_post;
    fprintf(stderr, "[DRAWB] mode %s: %lu draws in %.1f s: %lu overlapped, %lu waited "
                    "for, %lu in place (%lu holding a lock, %lu nested, %lu odd stack); "
                    "engine waited %.2f ms/s for the draw before, %.2f ms/s on "
                    "waited-for draws; draw thread busy %.1f ms/s, longest %.2f ms\n",
            name[db_mode], db_w.handed, window_s, db_w.overlapped, db_w.sync,
            db_w.inline_cs + db_w.inline_nested + db_w.inline_span,
            db_w.inline_cs, db_w.inline_nested, db_w.inline_span,
            db_w.prev_wait_ns / 1e6 / window_s, db_w.sync_wait_ns / 1e6 / window_s,
            db_w.busy_ns / 1e6 / window_s, db_w.max_draw_ns / 1e6);
    fprintf(stderr, "[DRAWB] kickoffs: %lu on the draw thread, %lu on the engine "
                    "(%lu while a draw ran), %lu elsewhere (%lu while a draw ran), "
                    "%.2f ms waiting for the draw; pushbuffer put moved outside "
                    "the draw in %lu of %lu passes (%llu bytes, %lu wraps)\n",
            kd, db_w.kicks_engine, db_w.kicks_engine_waited, db_w.kicks_other,
            db_w.kicks_other_waited, db_w.kick_wait_ns / 1e6,
            db_w.put_moved, db_w.put_checked, (unsigned long long)db_w.put_bytes,
            db_w.put_wraps);
    fprintf(stderr, "[DRAWB] draw thread: %lu kernel calls (%s), %lu IRQL raises; "
                    "return esp +%u%s; engine-stack refs %lu in registers, %lu in "
                    "arguments; %lu bytes written above the return address; "
                    "eax/ecx/edx differed from the draw before %lu times\n",
            total, total ? calls : "none", raises, db_esp_delta,
            db_contract_bad ? " (CONTRACT BROKEN)"
            : db_learned < DB_LEARN ? " (learning)" : "",
            db_w.stack_refs_reg, db_w.stack_refs_arg, db_w.window_writes,
            db_w.regs_changed);
    if (age >= DB_WATCHDOG_NS)
        fprintf(stderr, "[DRAWB] WATCHDOG: draw #%lu has been in flight %.0f ms\n",
                db_job.seq, age / 1e6);
    memset(&db_w, 0, sizeof db_w);
    pthread_mutex_unlock(&db_mu);
    fflush(stderr);
}
