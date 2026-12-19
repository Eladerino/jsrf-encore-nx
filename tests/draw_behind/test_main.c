/* draw_behind on host threads, with a stand-in for CActMan::draw.
 *
 * Built with the real port/draw_behind.c and the two wrappers cut from
 * port/recomp_manual.c (sub_00013930, sub_001912A0) by run.py. The mode
 * comes from RECOMP_DRAW_BEHIND, as in the game. The stand-in reads and
 * writes the thread-local guest registers and a fake guest stack the way
 * a lifted __thiscall method with one stack argument and `ret 4` does:
 * it saves and restores ebx/esi/edi on the guest stack, balances the x87
 * stack, reads its caller's frame through g_ebp (as a lifted frameless
 * routine does), writes its own argument slot and a word of the caller's
 * frame, advances D3D's pushbuffer put and KickOffs twice.
 *
 * First the passes run with the stand-in called directly (the reference),
 * then through the wrapper over a fresh copy of the same memory. The
 * engine holds a stand-in guest lock, as the game's does, and after each
 * pass scribbles its registers and the stack window and issues a KickOff
 * of its own, as LOGIC for the next pass would. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "xbox_memory_layout.h"
#include "platform/win32_compat.h"

/* ---- the guest state the runtime defines ---- */
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi;
RECOMP_TLS int g_fp_top;
RECOMP_TLS double g_fp_stack[8];
RECOMP_TLS uint32_t g_seh_ebp, g_ebp, g_eflags = 0x202u, g_mxcsr = 0x1F80u;
RECOMP_TLS int g_df, g_fp_cmp;
RECOMP_TLS uint16_t g_fp_control_word = 0x037Fu, g_fp_cc;
RECOMP_TLS RecompXmm g_xmm0, g_xmm1, g_xmm2, g_xmm3, g_xmm4, g_xmm5, g_xmm6, g_xmm7;
RECOMP_TLS RecompMmx g_mm0, g_mm1, g_mm2, g_mm3, g_mm4, g_mm5, g_mm6, g_mm7;
RECOMP_TLS uint32_t g_fs_base = 0x1000u;
ptrdiff_t g_xbox_mem_offset;
size_t g_xbox_total_ram = 32u << 20;

#define RAM (32u << 20)
#define MEM32(va) (*(volatile uint32_t *)((uint8_t *)(uintptr_t)g_xbox_mem_offset + (uint32_t)(va)))
#define PUSH32(v) do { g_esp -= 4; MEM32(g_esp) = (v); } while (0)
static uint32_t pop32(void) { uint32_t v = MEM32(g_esp); g_esp += 4; return v; }

static uint32_t s_heap_next = 0x01000000u;
uint32_t xbox_HeapAlloc(uint32_t size, uint32_t alignment)
{
    uint32_t a = (s_heap_next + alignment - 1) & ~(alignment - 1);
    s_heap_next = a + size;
    return s_heap_next <= RAM ? a : 0;
}

/* ---- a guest lock with kernel_bridge.c's semantics ---- */
static pthread_mutex_t s_gil = PTHREAD_MUTEX_INITIALIZER;
static __thread int t_holds, t_exempt, t_cs_held, t_is_engine, t_in_draw;
void xbox_guest_lock_acquire(void)
{
    if (t_holds || t_exempt) return;
    pthread_mutex_lock(&s_gil);
    t_holds = 1;
}
void xbox_guest_lock_release(void)
{
    if (!t_holds) return;
    t_holds = 0;
    pthread_mutex_unlock(&s_gil);
}
int xbox_guest_lock_drop(void)
{
    if (!t_holds) return 0;
    xbox_guest_lock_release();
    return 1;
}
void xbox_guest_lock_retake(int held) { if (held) xbox_guest_lock_acquire(); }
void xbox_guest_lock_set_exempt(int on)
{
    if (on && !t_exempt) { xbox_guest_lock_release(); t_exempt = 1; }
    else if (!on) t_exempt = 0;
}
int xbox_guest_cs_held_here(void) { return t_cs_held; }
void xbox_guest_exempt_kernel_take(unsigned long *raises, unsigned long *total,
                                   unsigned *ord, unsigned long *n, int k)
{
    int i;
    *raises = 0; *total = 0;
    for (i = 0; i < k; i++) { ord[i] = 0; n[i] = 0; }
}

static int s_threads_made;
struct tramp { LPTHREAD_START_ROUTINE start; LPVOID p; };
static void *tramp_main(void *v)
{
    struct tramp t = *(struct tramp *)v;
    free(v);
    t.start(t.p);
    return NULL;
}
HANDLE CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stack, LPTHREAD_START_ROUTINE start,
                    LPVOID p, DWORD flags, LPDWORD id)
{
    pthread_attr_t a;
    pthread_t t;
    struct tramp *c = malloc(sizeof *c);
    (void)sa; (void)flags; (void)id;
    c->start = start; c->p = p;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, stack);
    if (pthread_create(&t, &a, tramp_main, c)) { free(c); return NULL; }
    pthread_attr_destroy(&a);
    pthread_detach(t);
    s_threads_made++;
    return (HANDLE)(uintptr_t)1;
}

/* ---- KickOff: the wrapper from recomp_manual.c, and its body here ---- */
void sub_001912A0(void);   /* the wrapper (cut from recomp_manual.c) */
void xbox_nv2a_hurry(int on) { (void)on; }
void xbox_nv2a_kick(void) { }
static int s_ref_phase;
static volatile int s_in_flight, s_max_in_flight, s_done;
static volatile int s_in_kick, s_kick_overlap, s_engine_kick_during_draw;
#define DEV_VA 0x00300000u
void sub_001912A0_gen(void)
{
    if (__atomic_add_fetch(&s_in_kick, 1, __ATOMIC_SEQ_CST) != 1) s_kick_overlap++;
    if (t_is_engine && !t_in_draw && __atomic_load_n(&s_in_flight, __ATOMIC_SEQ_CST))
        s_engine_kick_during_draw++;
    MEM32(DEV_VA) += 0x10u;   /* the KickOff's own use of the device */
    usleep(500);
    __atomic_sub_fetch(&s_in_kick, 1, __ATOMIC_SEQ_CST);
}
static void kick(void)
{
    if (s_ref_phase) sub_001912A0_gen(); else sub_001912A0();
}

/* ---- the stand-in for sub_00013930_gen ---- */
#define NPASS 12
#define DRAW_MS 40
#define LOGIC_MS 20
#define CS_PASS 5
#define E_VA 0x00EFFE00u
#define THIS_VA 0x00200000u
typedef struct {
    uint32_t ecx, arg, ret, ebx, esi, edi, local, seh_word, seh_word2, fs, fs_self;
    int on_engine, holds, holds_after_acq, ran;
    uint64_t acq_ns, t_end;
} Seen;
static Seen s_seen[NPASS + 2];
static int s_draw_ms;

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void sub_00013930_gen(void)
{
    uint32_t ret = MEM32(g_esp), arg = MEM32(g_esp + 4), entry_esp = g_esp, caller_ebp;
    int k = (int)arg - 1, f;
    Seen *s = &s_seen[k];
    uint64_t t0;
    t_in_draw = 1;
    f = __atomic_add_fetch(&s_in_flight, 1, __ATOMIC_SEQ_CST);
    if (f > s_max_in_flight) s_max_in_flight = f;
    s->on_engine = t_is_engine;
    s->holds = t_holds;
    s->fs = g_fs_base;
    s->fs_self = MEM32(g_fs_base + 0x18u);
    s->seh_word = MEM32(MEM32(g_fs_base));
    t0 = now_ns();
    xbox_guest_lock_acquire();          /* as a kernel call's retake does */
    s->acq_ns = now_ns() - t0;
    s->holds_after_acq = t_holds;
    if (!s->holds && t_holds) xbox_guest_lock_release();
    if (!s_ref_phase && s_draw_ms) usleep((useconds_t)s_draw_ms * 1000u);
    /* Read after the sleep: in mode 2 the engine has scribbled its own
     * registers and stack by now. */
    s->ecx = g_ecx; s->arg = MEM32(g_esp + 4); s->ret = MEM32(g_esp);
    s->ebx = g_ebx; s->esi = g_esi; s->edi = g_edi;
    s->local = MEM32(g_ebp + 8u);       /* a frameless read of the caller's frame */
    s->seh_word2 = MEM32(MEM32(g_fs_base));
    caller_ebp = g_ebp;

    PUSH32(g_ebx); PUSH32(g_esi); PUSH32(g_edi);
    PUSH32(g_ebp); g_ebp = g_esp; g_seh_ebp = g_esp;
    g_ebx = 0x1111u; g_esi = 0x2222u; g_edi = 0x3333u;
    g_fp_top = (g_fp_top - 1) & 7; g_fp_stack[g_fp_top] = arg * 2.0;
    g_fp_top = (g_fp_top - 1) & 7; g_fp_stack[g_fp_top] = 0.5;
    g_fp_stack[(g_fp_top + 1) & 7] += g_fp_stack[g_fp_top];
    g_fp_top = (g_fp_top + 2) & 7;
    g_xmm0.u[1] = arg * 7u; g_eflags = 0x202u | (arg & 1u); g_fp_cmp = (int)(arg & 3u);
    g_fp_cc = (uint16_t)arg; g_mm1.ud[0] = arg;
    MEM32(MEM32(0x0019DCE0u)) += 0x100u;   /* pushbuffer writes */
    kick();
    MEM32(g_ecx) += arg;
    MEM32(caller_ebp + 12u) = 0xF00D0000u + arg;   /* the caller's frame */
    MEM32(entry_esp + 4u) = 0xA5A50000u + arg;      /* its own argument */
    kick();
    g_esp = g_ebp; (void)pop32();
    g_edi = pop32(); g_esi = pop32(); g_ebx = pop32();
    g_eax = (arg * 3u) ^ 0x5A5Au; g_ecx = 0x00C0FFEEu; g_edx = ret ^ arg;
    g_esp += 8;   /* ret 4 */
    s->t_end = now_ns();
    s->ran = 1;
    t_in_draw = 0;
    __atomic_sub_fetch(&s_in_flight, 1, __ATOMIC_SEQ_CST);
    __atomic_add_fetch(&s_done, 1, __ATOMIC_SEQ_CST);
}
void sub_00013930(void);   /* the wrapper (cut from recomp_manual.c) */
void draw_behind_report(double window_s);

/* ---- one pass, and what to compare ---- */
typedef struct {
    uint32_t eax, ecx, edx, ebx, esi, edi, esp, ebp, seh_ebp, eflags, mxcsr;
    int df, fp_top, fp_cmp;
    uint16_t fp_cw, fp_cc;
    double fp_stack[8];
    RecompXmm xmm0;
    RecompMmx mm1;
    uint32_t obj, put;
    uint8_t window[0x200];   /* [E - 0x100, E + 0x100) */
} State;
static State s_ref[NPASS + 2];

static void setup_pass(int i)
{
    int r;
    g_esp = E_VA;
    MEM32(E_VA) = 0x00013AB5u;              /* return address */
    MEM32(E_VA + 4) = (uint32_t)i + 1u;      /* the argument */
    MEM32(E_VA + 0x40) = 0x10C00000u + (uint32_t)i;   /* a caller local */
    MEM32(E_VA + 0x80) = 0x5E400000u + (uint32_t)i;   /* an SEH record */
    MEM32(0x1000u) = E_VA + 0x80u;
    g_ebp = g_seh_ebp = E_VA + 0x38u;
    g_ecx = THIS_VA; g_eax = 0xA0000000u + (uint32_t)i; g_edx = 0xE0000000u + (uint32_t)i;
    g_ebx = 0xB0000000u + (uint32_t)i; g_esi = 0x51000000u + (uint32_t)i;
    g_edi = 0xD1000000u + (uint32_t)i;
    g_fp_top = 5;
    for (r = 0; r < 8; r++) g_fp_stack[r] = i * 1.5 + r;
    g_fp_control_word = 0x027Fu; g_mxcsr = 0x1F80u; g_df = 0; g_eflags = 0x202u;
    g_xmm0.u[0] = (uint32_t)i;
}

static void capture(State *st)
{
    st->eax = g_eax; st->ecx = g_ecx; st->edx = g_edx; st->ebx = g_ebx;
    st->esi = g_esi; st->edi = g_edi; st->esp = g_esp; st->ebp = g_ebp;
    st->seh_ebp = g_seh_ebp; st->eflags = g_eflags; st->mxcsr = g_mxcsr;
    st->df = g_df; st->fp_top = g_fp_top; st->fp_cmp = g_fp_cmp;
    st->fp_cw = g_fp_control_word; st->fp_cc = g_fp_cc;
    memcpy(st->fp_stack, g_fp_stack, sizeof st->fp_stack);
    st->xmm0 = g_xmm0; st->mm1 = g_mm1;
    st->obj = MEM32(THIS_VA); st->put = MEM32(DEV_VA);
    memcpy(st->window, (uint8_t *)(uintptr_t)g_xbox_mem_offset + E_VA - 0x100u, sizeof st->window);
}

/* LOGIC for the next pass: it reuses the registers and the stack, and
 * issues D3D of its own. */
static void logic(int i, int logic_ms)
{
    g_eax = 0xDEAD0000u + (uint32_t)i; g_ecx = 0xDEAD1000u; g_edx = 0xDEAD2000u;
    g_ebx = 0xDEAD3000u; g_esi = 0xDEAD4000u; g_edi = 0xDEAD5000u;
    memset((uint8_t *)(uintptr_t)g_xbox_mem_offset + E_VA - 0x100u, 0xCC, 0x300);
    if (logic_ms) usleep((useconds_t)logic_ms * 1000u);
    kick();
}

static int s_fail;
#define CHECK(cond, ...) do { if (!(cond)) { s_fail++; printf("  FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static void init_memory(uint8_t *m)
{
    memset(m, 0, RAM);
    *(uint32_t *)(m + 0x1000u + 0x18u) = 0x1000u;      /* TIB self */
    *(uint32_t *)(m + 0x0019DCE0u) = DEV_VA;           /* D3D's device */
    *(uint32_t *)(m + DEV_VA) = 0x80001000u;           /* its put */
}

/* A guest thread waiting for the lock, as the timer thread does to
 * deliver interrupts: does it get the lock while a draw runs? */
static volatile int s_probe_stop, s_probe_hits;
static void *probe_main(void *v)
{
    (void)v;
    while (!s_probe_stop) {
        xbox_guest_lock_acquire();
        if (__atomic_load_n(&s_in_flight, __ATOMIC_SEQ_CST)) s_probe_hits++;
        xbox_guest_lock_release();
        usleep(300);
    }
    return NULL;
}

static unsigned long field(const char *text, const char *after)
{
    const char *p = strstr(text, after);
    return p ? strtoul(p + strlen(after), NULL, 10) : 999999ul;
}

int main(void)
{
    uint8_t *mem_ref = malloc(RAM), *mem = malloc(RAM);
    const char *e = getenv("RECOMP_DRAW_BEHIND");
    int mode = e ? atoi(e) : 0, i, overlapped = 0, sync_passes = 0;
    pthread_t probe;
    uint64_t t0, elapsed;
    char report[4096] = "";

    t_is_engine = 1;
    s_draw_ms = DRAW_MS;
    printf("draw_behind mode %d:\n", mode);

    /* The reference: the stand-in called directly. */
    init_memory(mem_ref);
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)mem_ref;
    s_ref_phase = 1;
    xbox_guest_lock_acquire();
    for (i = 0; i < NPASS; i++) {
        setup_pass(i);
        sub_00013930_gen();
        capture(&s_ref[i]);
        logic(i, 0);
    }
    s_ref[NPASS].obj = MEM32(THIS_VA);
    s_ref[NPASS].put = MEM32(DEV_VA);
    memset(s_seen, 0, sizeof s_seen);
    s_done = 0;

    /* Through the wrapper, over the same memory. */
    init_memory(mem);
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)mem;
    s_ref_phase = 0;
    pthread_create(&probe, NULL, probe_main, NULL);
    t0 = now_ns();
    for (i = 0; i < NPASS; i++) {
        State st;
        int early;
        setup_pass(i);
        t_cs_held = (i == CS_PASS);
        sub_00013930();
        t_cs_held = 0;
        early = !s_seen[i].ran;
        capture(&st);
        if (early) overlapped++; else sync_passes++;
        /* What must hold in every mode. */
        CHECK(st.esp == s_ref[i].esp, "pass %d esp %08X, direct %08X", i, st.esp, s_ref[i].esp);
        CHECK(st.ebx == s_ref[i].ebx && st.esi == s_ref[i].esi && st.edi == s_ref[i].edi,
              "pass %d callee-saved registers differ", i);
        CHECK(st.fp_top == s_ref[i].fp_top && st.fp_cw == s_ref[i].fp_cw
              && st.mxcsr == s_ref[i].mxcsr && st.df == s_ref[i].df,
              "pass %d x87 depth or control words differ", i);
        if (!early) {
            /* A draw that has finished: everything as the direct call left it. */
            CHECK(st.eax == s_ref[i].eax && st.ecx == s_ref[i].ecx && st.edx == s_ref[i].edx,
                  "pass %d eax/ecx/edx %08X/%08X/%08X, direct %08X/%08X/%08X", i,
                  st.eax, st.ecx, st.edx, s_ref[i].eax, s_ref[i].ecx, s_ref[i].edx);
            CHECK(st.ebp == s_ref[i].ebp && st.seh_ebp == s_ref[i].seh_ebp,
                  "pass %d ebp/seh_ebp %08X/%08X, direct %08X/%08X", i,
                  st.ebp, st.seh_ebp, s_ref[i].ebp, s_ref[i].seh_ebp);
            CHECK(st.eflags == s_ref[i].eflags && st.fp_cmp == s_ref[i].fp_cmp
                  && st.fp_cc == s_ref[i].fp_cc
                  && !memcmp(st.fp_stack, s_ref[i].fp_stack, sizeof st.fp_stack)
                  && !memcmp(&st.xmm0, &s_ref[i].xmm0, sizeof st.xmm0)
                  && !memcmp(&st.mm1, &s_ref[i].mm1, sizeof st.mm1),
                  "pass %d flags, x87 or SIMD state differ", i);
            CHECK(st.obj == s_ref[i].obj && st.put == s_ref[i].put,
                  "pass %d object %08X put %08X, direct %08X %08X", i, st.obj, st.put,
                  s_ref[i].obj, s_ref[i].put);
            /* From the caller's esp up; below it is the dead stack, which
             * only running in place reproduces. */
            CHECK(!memcmp(st.window + 0x100, s_ref[i].window + 0x100, 0x100),
                  "pass %d the caller's stack differs from the direct call's", i);
            if (mode == 0 || i == CS_PASS)
                CHECK(!memcmp(st.window, s_ref[i].window, sizeof st.window),
                      "pass %d (in place) the stack below esp differs", i);
        } else {
            /* Returned before the draw ran: the scratch registers are the
             * draw before's. */
            CHECK(st.eax == s_ref[i - 1].eax && st.ecx == s_ref[i - 1].ecx
                  && st.edx == s_ref[i - 1].edx,
                  "pass %d eax/ecx/edx %08X/%08X/%08X, the draw before left %08X/%08X/%08X",
                  i, st.eax, st.ecx, st.edx, s_ref[i - 1].eax, s_ref[i - 1].ecx,
                  s_ref[i - 1].edx);
        }
        logic(i, LOGIC_MS);
    }
    /* Drain: the last draw may still run. */
    {
        uint64_t wait0 = now_ns();
        while (s_done < NPASS && now_ns() - wait0 < 5000000000ull) usleep(1000);
    }
    elapsed = now_ns() - t0;
    if (mode == 1) {
        /* One draw past the watchdog's 500 ms. */
        s_draw_ms = 700;
        setup_pass(NPASS);
        sub_00013930();
        s_draw_ms = DRAW_MS;
    }
    xbox_guest_lock_release();   /* so the probe can finish */
    s_probe_stop = 1;
    pthread_join(probe, NULL);

    /* The counters, from the report itself. */
    {
        FILE *tmp = tmpfile();
        int saved = dup(2);
        size_t n;
        fflush(stderr);
        dup2(fileno(tmp), 2);
        draw_behind_report(1.0);
        fflush(stderr);
        dup2(saved, 2);
        close(saved);
        rewind(tmp);
        n = fread(report, 1, sizeof report - 1, tmp);
        report[n] = 0;
        fclose(tmp);
    }

    CHECK(s_done == NPASS + (mode == 1), "%d of %d draws ran", s_done, NPASS + (mode == 1));
    CHECK(MEM32(THIS_VA) == s_ref[NPASS].obj + (mode == 1 ? NPASS + 1u : 0u),
          "the object ends at %08X, direct %08X", MEM32(THIS_VA), s_ref[NPASS].obj);
    CHECK(s_max_in_flight == 1, "%d draws were in flight at once", s_max_in_flight);
    CHECK(s_kick_overlap == 0, "%d KickOffs overlapped another", s_kick_overlap);
    CHECK(s_engine_kick_during_draw == 0,
          "%d engine KickOffs ran while a draw was in flight", s_engine_kick_during_draw);
    for (i = 0; i < NPASS; i++) {
        const Seen *s = &s_seen[i];
        int moved = mode != 0 && i != CS_PASS;
        CHECK(s->ecx == THIS_VA && s->arg == (uint32_t)i + 1u && s->ret == 0x00013AB5u
              && s->ebx == 0xB0000000u + (uint32_t)i && s->esi == 0x51000000u + (uint32_t)i
              && s->edi == 0xD1000000u + (uint32_t)i,
              "pass %d the draw saw ecx %08X arg %u ret %08X ebx %08X", i, s->ecx, s->arg,
              s->ret, s->ebx);
        CHECK(s->local == 0x10C00000u + (uint32_t)i,
              "pass %d the draw read the caller's frame as %08X", i, s->local);
        CHECK(s->seh_word == 0x5E400000u + (uint32_t)i && s->seh_word2 == s->seh_word,
              "pass %d the draw's SEH head led to %08X then %08X", i, s->seh_word, s->seh_word2);
        CHECK(s->on_engine == !moved, "pass %d ran on the %s thread", i,
              s->on_engine ? "engine" : "draw");
        if (moved) {
            CHECK(s->fs != 0x1000u && s->fs_self == s->fs,
                  "pass %d the draw's TIB %08X self %08X", i, s->fs, s->fs_self);
            if (mode == 3)
                CHECK(s->holds, "pass %d mode 3's draw did not hold the guest lock", i);
            else
                CHECK(!s->holds && !s->holds_after_acq && s->acq_ns < 5000000ull,
                      "pass %d the draw held or waited for the guest lock (%d %d %.1f ms)",
                      i, s->holds, s->holds_after_acq, s->acq_ns / 1e6);
        } else {
            CHECK(s->fs == 0x1000u, "pass %d in place, TIB %08X", i, s->fs);
        }
    }
    CHECK(s_threads_made == (mode ? 1 : 0), "%d draw threads made", s_threads_made);
    if (mode == 2) {
        unsigned long waited = field(report, "on the engine (");
        /* Three draws learn the return, the one holding a lock runs in
         * place, the rest overlap. */
        CHECK(overlapped == NPASS - 4 && sync_passes == 4,
              "%d passes overlapped, %d waited for", overlapped, sync_passes);
        /* The engine's KickOff during an overlapped draw waits for it. */
        CHECK(waited == (unsigned long)overlapped,
              "%lu engine KickOffs waited for a draw, %d passes overlapped", waited, overlapped);
        CHECK(elapsed < (uint64_t)NPASS * (DRAW_MS + LOGIC_MS) * 1000000ull,
              "%.0f ms is no faster than serial (%d ms)", elapsed / 1e6,
              NPASS * (DRAW_MS + LOGIC_MS));
    } else if (mode) {
        unsigned long waited = field(report, "on the engine (");
        CHECK(overlapped == 0, "%d passes returned before their draw", overlapped);
        CHECK(waited == 0, "%lu engine KickOffs waited in a mode without overlap", waited);
        if (mode == 1)
            CHECK(s_probe_hits > 0, "no other guest thread got the lock during a draw");
    }
    if (mode) {
        /* Two KickOffs per handed-off draw; the put moved outside the draw
         * after every pass whose draw and next draw were both handed off. */
        unsigned long handed = NPASS - 1 + (mode == 1), kd = field(report, "kickoffs: ");
        unsigned long moved = field(report, "outside the draw in ");
        CHECK(kd == 2 * handed, "%lu KickOffs on the draw thread, expected %lu", kd, 2 * handed);
        CHECK(moved == NPASS - 3 + (mode == 1),
              "put moved outside the draw %lu times, expected %d", moved,
              NPASS - 3 + (mode == 1));
        CHECK(strstr(report, "return esp +8") != NULL, "the learned return is not esp +8");
        CHECK(strstr(report, "CONTRACT BROKEN") == NULL, "the contract was reported broken");
    } else {
        CHECK(report[0] == 0, "mode 0 printed a report");
    }
    printf("  %d passes, %d returned before their draw, %d waited for; %.0f ms "
           "(draw and logic one after the other: %d ms); the lock probe got in "
           "%d times during a draw\n",
           NPASS, overlapped, sync_passes, elapsed / 1e6, NPASS * (DRAW_MS + LOGIC_MS),
           s_probe_hits);
    if (mode) printf("%s", report);
    printf("  %s\n", s_fail ? "FAILED" : "ok");
    free(mem_ref); free(mem);
    return s_fail ? 1 : 0;
}
