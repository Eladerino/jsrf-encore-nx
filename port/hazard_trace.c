/* hazard_trace: which guest words CActMan::draw shares with the rest of the
 * pass, the question draw_behind=2 (port/draw_behind.c) turns on.
 *
 * A hazard build only: the generated code compiled with -DRECOMP_HAZARD_TRACE
 * (JSRF_GEN_OPT), which hooks every guest load and store it makes
 * (templates/runtime/recomp_types.h), and this file, which port/CMakeLists.txt
 * adds, with JSRF_HAZARD_BUILD for the hooks in recomp_manual.c and
 * draw_behind.c, when it sees that flag. Even then it records nothing unless
 * options.txt hazard_trace=1 (RECOMP_HAZARD=1). It refuses draw_behind=2:
 * it measures what mode 2 would overlap by running the passes in turn, with
 * the draw in place (mode 0) or on the draw thread and waited for (1 or 3).
 *
 * A pass, here, is the draw (EXEC: from the sub_00013930 wrapper's entry to
 * its exit, on whichever thread runs the draw body) and then the engine's own
 * work up to the next draw (MAIN: the end of this pass and the logic for the
 * next). Mode 2 runs draw N beside the MAIN after it, so a word both touch is
 * a hazard when
 *   0  MAIN writes a word EXEC read: the draw could read the new value;
 *   1  MAIN reads a word EXEC wrote: MAIN could read the value from before;
 *   2  both write it: in turns MAIN's write is the last, overlapped maybe not.
 * A read EXEC makes after writing the word itself reads its own value, not
 * one MAIN left, so it is not EXEC reading MAIN's word; a MAIN read after a
 * MAIN write of the word likewise. Reads on both sides share nothing.
 *
 * Every hit is counted twice: in all, and among those before the engine's
 * first KickOff after the draw ("open"). In mode 2 a KickOff off the draw
 * thread waits for the draw (the render lock), so only open hits can really
 * overlap it; the rest are what that wait already serialises.
 *
 * Not recorded:
 *  - the engine thread's guest stack, and the first 0x40 bytes of its TIB:
 *    draw_behind gives the draw a stack and a TIB of its own (a pointer into
 *    the engine's stack held past the hand-off is draw_behind's "stack refs");
 *  - draw_behind's own draw stack and TIB, in modes 1 and 3;
 *  - device space, 0xFD000000 and up (NV2A, the MMIO window, kernel thunks):
 *    registers, not shared data, and the render lock covers the GPU's;
 *  - interrupts, DPCs and synchronize routines: in mode 2 they never run on
 *    the draw thread, so they share with both sides at once and the pass
 *    model says nothing about them (draw_behind counts the IRQL raises the
 *    draw thread cannot honour);
 *  - every host thread but the engine's and the draw's.
 * What the hooks cannot see at all: guest memory the runtime's own C reads
 * or writes (kernel calls, recomp_manual.c's hand-written overrides, D3D
 * state kept in host memory), and a copy spelt (memcpy)(...).
 *
 * Words, 4-byte aligned: the game's data is 4-byte fields (floats, pointers,
 * counts), and what a result leads to (double-buffer a field, copy a struct
 * at hand-off, lock one) is decided field by field. 16-byte lines would join
 * neighbours that belong to different sides, an actor's draw-only matrix
 * beside a flag logic owns, and report the pair. A 16-byte vector access is
 * four records.
 *
 * Who did it: the hooks are inlined into the lifted functions and call out
 * of line, so the return address is in the lifted function that made the
 * access. Kept as an offset from this file's own code (32 bits are plenty
 * inside one image), written as nro+0x... on the Switch (module_base in
 * jsrf_switch.c, as the sampling profiler prints, for tools/switch/prof.sh
 * and addr2line), raw elsewhere. A leaf that jsrf_inline_leaves.py inlined
 * is named by its caller.
 *
 * Threads: only two ever record, the engine (MAIN, and EXEC when the draw
 * runs in place) and draw_behind's draw thread (EXEC in modes 1 and 3), and
 * they never run guest code at the same time: in mode 1 the engine waits for
 * the draw. The tables have no lock of their own beyond that; every record
 * takes a flag with acquire and gives it back with release, so records made
 * in turns on two threads see each other's, and a record that finds the
 * flag taken is dropped and counted (collisions) instead of waiting: a
 * nonzero count means the assumption above failed, and the report says so.
 *
 * Every 300 passes (at the start of the 301st draw, so each counted pass has
 * its MAIN) hazards.txt is rewritten beside the log (Logs/ on the Switch,
 * the working directory elsewhere), and one [HAZARD] line goes to the log.
 * Counts are for the whole run so far. */

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "xbox_memory_layout.h"

extern ptrdiff_t g_xbox_mem_offset;
uint32_t xbox_current_thread_stack_top(void);   /* kernel_bridge.c */
int xbox_guest_in_callback_here(void);           /* kernel_bridge.c */
#if defined(__SWITCH__)
const char *jsrf_switch_logs_dir(void);          /* port/switch/jsrf_switch.c */
uint64_t jsrf_switch_module_base(void);
#elif defined(__ELF__)
/* GNU ld's start of the executable: for a PIE, where it was loaded. */
extern char __executable_start[] __attribute__((weak));
#endif

/* The generated code's test, and this thread's phase. */
enum { HZ_OFF, HZ_MAIN, HZ_EXEC };
RECOMP_TLS int g_recomp_hz_phase;

/* Called from port/recomp_manual.c and port/draw_behind.c. */
int  hazard_trace_draw_enter(uint32_t esp);
void hazard_trace_draw_leave(int token);
void hazard_trace_draw_thread(int on, uint32_t stack_lo, uint32_t stack_hi);
void hazard_trace_kick(void);

#if defined(__GNUC__) && !defined(__clang__)
#define HZ_NOINLINE __attribute__((noinline, noclone))
#else
#define HZ_NOINLINE __attribute__((noinline))
#endif

#define HZ_EVERY      300
#define HZ_TOP        500     /* hazards listed */
#define HZ_TOP_PAGES  200
/* What EXEC touched: 2^20 slots, 16 MB. A draw that touches a few hundred
 * thousand words leaves it under a third full, where linear probing stays
 * short. */
#define HZ_WORD_BITS  20
#define HZ_WORDS      (1u << HZ_WORD_BITS)
#define HZ_PROBE      64
/* The hazards: 2^17 slots of (word, MAIN function, kind), 3 MB. */
#define HZ_HAZ_BITS   17
#define HZ_HAZS       (1u << HZ_HAZ_BITS)
#define HZ_HAZ_PROBE  256
#define HZ_DEVICE     0xFD000000u
/* xbox_memory_layout.c's XBOX_THREAD_STACK_SIZE and draw_behind.c's
 * DB_TIB_BYTES; neither is in a header. */
#define HZ_THREAD_STACK (512u * 1024u)
#define HZ_TIB_BYTES    0x40u
/* xbox_memory_layout.c's contiguous window (kernel.h, XBOX_CONTIG_BASE/SIZE). */
#define HZ_CONTIG_LO    0x80000000u
#define HZ_CONTIG_HI    0x84000000u
#define HZ_PC_NONE      INT32_MIN

/* A word EXEC touched this pass. The tag is the pass's number shifted up,
 * with these flags under it: a slot with another pass's number is free, so
 * the table never needs clearing between draws. */
#define HZ_RD 1u   /* EXEC read it before writing it */
#define HZ_WR 2u   /* EXEC wrote it */
#define HZ_MW 4u   /* MAIN has written it since */
typedef struct { uint32_t a, tag; int32_t rd_pc, wr_pc; } HzWord;
typedef struct { uint32_t a, kind, n, n_open; int32_t main_pc, exec_pc; } HzHaz;

static int hz_state;             /* 0 not decided, 1 on, -1 off */
static int hz_mode;
static HzWord *hz_words;
static HzHaz *hz_haz;
static uint32_t hz_frame;
static unsigned long hz_passes;
static int hz_busy;
static int hz_fenced;            /* MAIN thread only */
static uintptr_t hz_anchor;
static char hz_path[1100];
/* Engine stack, engine TIB, draw_behind's draw stack (with its TIB). */
static struct { uint32_t lo, hi; } hz_ign[3];
static struct {
    unsigned long words_frame, words_max;
    unsigned long words_dropped, haz_dropped, device, callback, pc_far;
} hz_st;
static unsigned long hz_collisions;   /* atomic: counted without the flag */

/* The overlap budget: how much of the draw a different cut could still hide.
 * Mode 2 as built overlaps the draw with MAIN up to MAIN's first KickOff, and
 * the open hazards say that window is not clean. A cut that waits for the
 * draw at MAIN's first conflicting access instead (whatever word it is)
 * would keep only the overlap before that access, so per pass this keeps,
 * in microseconds: the draw, MAIN's time to its first open hazard, to its
 * first KickOff, and MAIN's whole length. What such a cut could hide in a
 * pass is the smaller of the draw and the time to the first conflict. It is
 * kept for the last HZ_EVERY passes only, so unlike the hazard table it can
 * never fill up and skew. The access that came first is kept too, by word
 * and MAIN call site: those sites are what a cut would have to move first.
 * All of it is MAIN-thread state except under hz_lock. */
#define HZ_FIRST_SITES 64
static uint64_t hz_t_draw, hz_t_leave;
static uint32_t hz_us_draw, hz_us_first, hz_us_kick;
static int hz_seen_first, hz_seen_kick;
static unsigned hz_bud_n;
static uint32_t hz_bud[4][HZ_EVERY];      /* draw, first, kick, main */
typedef struct { uint32_t a, kind, n; int32_t pc; } HzFirst;
static HzFirst hz_first[HZ_FIRST_SITES];
static unsigned long hz_first_dropped;

static uint64_t hz_now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static uint32_t hz_since_leave(void)
{
    uint64_t d = hz_now_us() - hz_t_leave;
    return d > UINT32_MAX ? UINT32_MAX : (uint32_t)d;
}

/* The pass whose MAIN just ended, as the next draw starts. */
static void hz_budget_close(void)
{
    uint32_t main_us;
    if (!hz_t_leave) return;
    main_us = hz_since_leave();
    if (hz_bud_n < HZ_EVERY) {
        hz_bud[0][hz_bud_n] = hz_us_draw;
        hz_bud[1][hz_bud_n] = hz_seen_first ? hz_us_first : main_us;
        hz_bud[2][hz_bud_n] = hz_seen_kick ? hz_us_kick : main_us;
        hz_bud[3][hz_bud_n] = main_us;
        hz_bud_n++;
    }
    hz_t_leave = 0;
}

static void hz_first_note(uint32_t w, uint32_t kind, int32_t pc)
{
    unsigned i;
    hz_seen_first = 1;
    hz_us_first = hz_since_leave();
    for (i = 0; i < HZ_FIRST_SITES; i++) {
        if (!hz_first[i].n) {
            hz_first[i].a = w; hz_first[i].kind = kind; hz_first[i].pc = pc;
        } else if (hz_first[i].a != w || hz_first[i].kind != kind
                   || hz_first[i].pc != pc) {
            continue;
        }
        hz_first[i].n++;
        return;
    }
    hz_first_dropped++;
}

static const char *const k_kind[3] = {
    "main-writes-exec-read", "main-reads-exec-write", "both-write"
};

static void hz_lock(void)
{
    while (__atomic_exchange_n(&hz_busy, 1, __ATOMIC_ACQUIRE))
        ;
}
static void hz_unlock(void)
{
    __atomic_store_n(&hz_busy, 0, __ATOMIC_RELEASE);
}

static int hz_ignored(uint32_t w)
{
    unsigned i;
    for (i = 0; i < sizeof hz_ign / sizeof hz_ign[0]; i++)
        if (w - hz_ign[i].lo < hz_ign[i].hi - hz_ign[i].lo) return 1;
    return 0;
}

/* This pass's record of word w, made if add and there is room. Slots are
 * only ever claimed within a pass, never given back, so every slot on w's
 * probe path before its own is a live one and a lookup stops correctly at
 * the first free slot. */
static HzWord *hz_find(uint32_t w, int add)
{
    uint32_t i = ((w >> 2) * 2654435761u) >> (32 - HZ_WORD_BITS), k;
    const uint32_t t = hz_frame << 3;
    for (k = 0; k < HZ_PROBE; k++, i = (i + 1) & (HZ_WORDS - 1)) {
        HzWord *x = &hz_words[i];
        if ((x->tag & ~7u) != t) {
            if (!add) return NULL;
            x->a = w; x->tag = t; x->rd_pc = x->wr_pc = HZ_PC_NONE;
            hz_st.words_frame++;
            return x;
        }
        if (x->a == w) return x;
    }
    return NULL;
}

static void hz_hazard(uint32_t w, uint32_t kind, int32_t main_pc, int32_t exec_pc)
{
    uint32_t h = (w >> 2) ^ ((uint32_t)main_pc * 0x9E3779B1u) ^ (kind * 0x85EBCA6Bu);
    uint32_t i = (h * 2654435761u) >> (32 - HZ_HAZ_BITS), k;
    for (k = 0; k < HZ_HAZ_PROBE; k++, i = (i + 1) & (HZ_HAZS - 1)) {
        HzHaz *z = &hz_haz[i];
        if (!z->n) {
            z->a = w; z->kind = kind; z->main_pc = main_pc; z->exec_pc = exec_pc;
            z->n_open = 0;
        } else if (z->a != w || z->kind != kind || z->main_pc != main_pc) {
            continue;
        }
        if (z->n != UINT32_MAX) z->n++;
        if (!hz_fenced && z->n_open != UINT32_MAX) z->n_open++;
        if (!hz_fenced && !hz_seen_first && hz_t_leave) hz_first_note(w, kind, main_pc);
        return;
    }
    hz_st.haz_dropped++;
    if (!hz_fenced && !hz_seen_first && hz_t_leave) hz_first_note(w, kind, main_pc);
}

/* how: 0 read, 1 write, 2 read then write. */
static void hz_exec(uint32_t w, int how, int32_t pc)
{
    HzWord *x = hz_find(w, 1);
    if (!x) { hz_st.words_dropped++; return; }
    if (how != 1 && !(x->tag & (HZ_RD | HZ_WR))) { x->tag |= HZ_RD; x->rd_pc = pc; }
    if (how != 0 && !(x->tag & HZ_WR)) { x->tag |= HZ_WR; x->wr_pc = pc; }
}

static void hz_main(uint32_t w, int how, int32_t pc)
{
    HzWord *x = hz_find(w, 0);
    if (!x) return;
    if (how != 1 && (x->tag & HZ_WR) && !(x->tag & HZ_MW))
        hz_hazard(w, 1, pc, x->wr_pc);
    if (how != 0) {
        if (x->tag & HZ_RD) hz_hazard(w, 0, pc, x->rd_pc);
        else if (x->tag & HZ_WR) hz_hazard(w, 2, pc, x->wr_pc);
        x->tag |= HZ_MW;
    }
}

static void hz_record(uint32_t a, uint32_t n, int how, uintptr_t ra)
{
    const int phase = g_recomp_hz_phase;
    intptr_t d;
    int32_t pc;
    uint32_t w, end;
    if (!phase || !n) return;
    if (__atomic_exchange_n(&hz_busy, 1, __ATOMIC_ACQUIRE)) {
        __atomic_add_fetch(&hz_collisions, 1, __ATOMIC_RELAXED);
        return;
    }
    if (xbox_guest_in_callback_here()) { hz_st.callback++; goto out; }
    if (a >= HZ_DEVICE) { hz_st.device++; goto out; }
    if (n > HZ_DEVICE - a) n = HZ_DEVICE - a;
    /* The call itself, not the instruction after it: addr2line then names
     * the line that made the access. */
    d = (intptr_t)(ra - 1u - hz_anchor);
    if (d != (int32_t)d || d == HZ_PC_NONE) { hz_st.pc_far++; d = HZ_PC_NONE; }
    pc = (int32_t)d;
    end = a + n;
    for (w = a & ~3u; w < end; w += 4) {
        if (hz_ignored(w)) continue;
        if (phase == HZ_EXEC) hz_exec(w, how, pc);
        else hz_main(w, how, pc);
    }
out:
    hz_unlock();
}

HZ_NOINLINE void recomp_hz_rd(uint32_t a, uint32_t n)
{
    hz_record(a, n, 0, (uintptr_t)__builtin_return_address(0));
}

HZ_NOINLINE void recomp_hz_wr(uint32_t a, uint32_t n)
{
    hz_record(a, n, 1, (uintptr_t)__builtin_return_address(0));
}

HZ_NOINLINE void recomp_hz_host(const volatile void *p, size_t n, int how)
{
    uint64_t g = (uint64_t)((uintptr_t)p - (uintptr_t)g_xbox_mem_offset);
    /* A host pointer outside guest memory is the runtime's own copy. */
    if (!n || g > 0xFFFFFFFFull || (uint64_t)n > 0x100000000ull - g) return;
    hz_record((uint32_t)g, (uint32_t)n, how, (uintptr_t)__builtin_return_address(0));
}

/* ---- phases ----------------------------------------------------------- */

static void hz_decide(void)
{
    const char *e = getenv("RECOMP_HAZARD"), *m = getenv("RECOMP_DRAW_BEHIND");
    const char *dir = NULL;
    hz_mode = m ? atoi(m) : 0;          /* as draw_behind_init reads it */
    if (hz_mode < 0 || hz_mode > 3) hz_mode = 0;
    if (!e || atoi(e) <= 0) {
        fprintf(stderr, "[HAZARD] hazard build (RECOMP_HAZARD_TRACE): the tracer is off; "
                        "options.txt hazard_trace=1 turns it on\n");
        __atomic_store_n(&hz_state, -1, __ATOMIC_RELEASE);
        return;
    }
    if (hz_mode == 2) {
        fprintf(stderr, "[HAZARD] hazard_trace=1 with draw_behind=2: refused, nothing is "
                        "traced (the tracer runs the passes in turn to see what mode 2 "
                        "would overlap; use draw_behind=0 or 1)\n");
        __atomic_store_n(&hz_state, -1, __ATOMIC_RELEASE);
        return;
    }
    hz_words = calloc(HZ_WORDS, sizeof *hz_words);
    hz_haz = calloc(HZ_HAZS, sizeof *hz_haz);
    if (!hz_words || !hz_haz) {
        fprintf(stderr, "[HAZARD] no memory for the tables (%u MB): nothing is traced\n",
                (unsigned)((HZ_WORDS * sizeof *hz_words + HZ_HAZS * sizeof *hz_haz) >> 20));
        free(hz_words); free(hz_haz);
        hz_words = NULL; hz_haz = NULL;
        __atomic_store_n(&hz_state, -1, __ATOMIC_RELEASE);
        return;
    }
    hz_anchor = (uintptr_t)&recomp_hz_rd;
#if defined(__SWITCH__)
    dir = jsrf_switch_logs_dir();
#endif
    if (dir && dir[0]) snprintf(hz_path, sizeof hz_path, "%s/hazards.txt", dir);
    else snprintf(hz_path, sizeof hz_path, "hazards.txt");
    fprintf(stderr, "[HAZARD] on: draw_behind=%d, 4-byte words, %u MB of tables; %s "
                    "every %d passes (every guest access on the engine and draw threads "
                    "is recorded: expect it slow)\n",
            hz_mode, (unsigned)((HZ_WORDS * sizeof *hz_words + HZ_HAZS * sizeof *hz_haz) >> 20),
            hz_path, HZ_EVERY);
    fflush(stderr);
    __atomic_store_n(&hz_state, 1, __ATOMIC_RELEASE);
}

static int hz_on(void)
{
    int s = __atomic_load_n(&hz_state, __ATOMIC_ACQUIRE);
    if (!s) {
        hz_decide();
        s = __atomic_load_n(&hz_state, __ATOMIC_ACQUIRE);
    }
    return s > 0;
}

/* The engine's stack as the runtime handed it out: a spawned thread's slice
 * of the heap, or the main thread's region. */
static void hz_engine_ranges(uint32_t esp)
{
    static int said;
    uint32_t top = xbox_current_thread_stack_top(), lo, hi;
    if (top) { hi = top + 16u; lo = hi - HZ_THREAD_STACK; }
    else { lo = XBOX_STACK_BASE; hi = XBOX_STACK_BASE + XBOX_STACK_SIZE; }
    if (esp - lo >= hi - lo) {
        /* Not where the bookkeeping says; a band around esp is a guess, and
         * a wide one could swallow globals, so it is said. */
        lo = (esp & ~0xFFFu) > 0x100000u ? (esp & ~0xFFFu) - 0x100000u : 0x1000u;
        hi = (esp | 0xFFFu) + 1u + 0x10000u;
        if (!said++)
            fprintf(stderr, "[HAZARD] the engine's esp %08X is outside the stack the "
                            "runtime gave it: taking %08X-%08X as its stack\n", esp, lo, hi);
    }
    hz_ign[0].lo = lo; hz_ign[0].hi = hi;
    hz_ign[1].lo = g_fs_base; hz_ign[1].hi = g_fs_base + HZ_TIB_BYTES;
}

static void hz_dump(void);

/* The wrapper's entry, on the engine thread (or the draw thread, for a draw
 * nested in a draw). Returns the token for hazard_trace_draw_leave. */
int hazard_trace_draw_enter(uint32_t esp)
{
    int prev = g_recomp_hz_phase;
    if (!hz_on()) return -1;
    if (prev == HZ_EXEC) return prev;    /* inside a draw already: same pass */
    hz_lock();
    hz_budget_close();
    if (hz_passes && hz_passes % HZ_EVERY == 0) hz_dump();
    if (hz_st.words_frame > hz_st.words_max) hz_st.words_max = hz_st.words_frame;
    hz_st.words_frame = 0;
    hz_passes++;
    hz_frame++;
    hz_engine_ranges(esp);
    hz_t_draw = hz_now_us();
    hz_unlock();
    g_recomp_hz_phase = HZ_EXEC;
    return prev;
}

void hazard_trace_draw_leave(int token)
{
    if (token < 0 || token == HZ_EXEC) return;
    hz_fenced = 0;
    hz_lock();
    hz_t_leave = hz_now_us();
    hz_us_draw = hz_t_draw ? (uint32_t)(hz_t_leave - hz_t_draw) : 0;
    hz_seen_first = hz_seen_kick = 0;
    hz_unlock();
    g_recomp_hz_phase = HZ_MAIN;
}

/* draw_behind's draw thread, around the draw body (modes 1 and 3). */
void hazard_trace_draw_thread(int on, uint32_t stack_lo, uint32_t stack_hi)
{
    if (__atomic_load_n(&hz_state, __ATOMIC_ACQUIRE) <= 0) return;
    if (on) {
        hz_lock();
        hz_ign[2].lo = stack_lo; hz_ign[2].hi = stack_hi;
        hz_unlock();
        g_recomp_hz_phase = HZ_EXEC;
    } else {
        g_recomp_hz_phase = HZ_OFF;
    }
}

/* D3D's KickOff (the sub_001912A0 wrapper), after draw_behind's render lock:
 * in mode 2 that lock has waited for the draw, so MAIN is past it. */
void hazard_trace_kick(void)
{
    if (g_recomp_hz_phase != HZ_MAIN) return;
    hz_fenced = 1;
    if (!hz_seen_kick && hz_t_leave) { hz_seen_kick = 1; hz_us_kick = hz_since_leave(); }
}

/* ---- the report ------------------------------------------------------- */

static void hz_pc(char *out, size_t size, int32_t pc)
{
    uint64_t a;
    if (pc == HZ_PC_NONE) { snprintf(out, size, "?"); return; }
    a = (uint64_t)(hz_anchor + (intptr_t)pc);
#if defined(__SWITCH__)
    {
        uint64_t base = jsrf_switch_module_base();
        if (base && a >= base && a < base + 0x10000000ull) {   /* as crash_code bounds it */
            snprintf(out, size, "nro+0x%llx", (unsigned long long)(a - base));
            return;
        }
    }
#endif
    snprintf(out, size, "0x%llx", (unsigned long long)a);
}

static const char *hz_region(uint32_t a)
{
    if (a < XBOX_STACK_BASE) return "image";
    if (a < XBOX_HEAP_BASE) return "stack-area";
    if (a < xbox_guest_ram()) return "heap";
    if (a >= HZ_CONTIG_LO && a < HZ_CONTIG_HI) return "contiguous";
    return "other";
}

static int hz_by_count(const void *x, const void *y)
{
    const HzHaz *p = x, *q = y;
    if (p->n != q->n) return p->n < q->n ? 1 : -1;
    if (p->a != q->a) return p->a < q->a ? -1 : 1;
    return (int)p->kind - (int)q->kind;
}
static int hz_by_word(const void *x, const void *y)
{
    const HzHaz *p = x, *q = y;
    if (p->a != q->a) return p->a < q->a ? -1 : 1;
    return (int)p->kind - (int)q->kind;
}

typedef struct { uint32_t page, words, entries[3]; uint64_t n, n_open; } HzPage;
static int hz_page_by_count(const void *x, const void *y)
{
    const HzPage *p = x, *q = y;
    if (p->n != q->n) return p->n < q->n ? 1 : -1;
    return p->page < q->page ? -1 : p->page > q->page;
}

/* With the flag held. Counts are the run's so far. */
static int hz_u32_cmp(const void *x, const void *y)
{
    uint32_t a = *(const uint32_t *)x, b = *(const uint32_t *)y;
    return a < b ? -1 : a > b;
}

static int hz_first_by_count(const void *x, const void *y)
{
    uint32_t a = ((const HzFirst *)x)->n, b = ((const HzFirst *)y)->n;
    return a > b ? -1 : a < b;
}

/* The overlap budget for the last window of passes: per column the median
 * and the 90th percentile in milliseconds, then what each cut could hide
 * per pass on average. Into hazards.txt as comment lines, so the hazard
 * and page lines stay the only uncommented ones (log 0), or as one log
 * line, which also clears the window (log 1). */
static void hz_budget_report(FILE *f, int log)
{
    static uint32_t col[HZ_EVERY];
    static const char *const what[4] = {
        "draw", "MAIN to its first open hazard", "MAIN to its first KickOff", "MAIN"
    };
    double med[4] = { 0 }, p90[4] = { 0 }, hide_first = 0, hide_kick = 0, draw = 0;
    unsigned n = hz_bud_n, i, c, sites = 0, total = 0;
    char a1[32];
    if (!n) return;
    for (c = 0; c < 4; c++) {
        memcpy(col, hz_bud[c], n * sizeof col[0]);
        qsort(col, n, sizeof col[0], hz_u32_cmp);
        med[c] = col[n / 2] / 1000.0;
        p90[c] = col[(n * 9) / 10 < n ? (n * 9) / 10 : n - 1] / 1000.0;
    }
    for (i = 0; i < n; i++) {
        uint32_t d = hz_bud[0][i];
        draw += d;
        hide_first += d < hz_bud[1][i] ? d : hz_bud[1][i];
        hide_kick += d < hz_bud[2][i] ? d : hz_bud[2][i];
    }
    draw /= n * 1000.0; hide_first /= n * 1000.0; hide_kick /= n * 1000.0;
    for (i = 0; i < HZ_FIRST_SITES && hz_first[i].n; i++) { sites++; total += hz_first[i].n; }
    qsort(hz_first, sites, sizeof hz_first[0], hz_first_by_count);
    if (!log) {
        if (!f) return;
        fprintf(f, "# overlap budget, last %u passes (median / 90th percentile, ms):\n", n);
        for (c = 0; c < 4; c++)
            fprintf(f, "#   %-32s %7.3f / %7.3f\n", what[c], med[c], p90[c]);
        fprintf(f, "# per pass on average: draw %.3f ms; a cut that waits at MAIN's first "
                   "open hazard could hide %.3f ms of it; one that waits at the first "
                   "KickOff (mode 2 as built, unsafe) %.3f ms\n", draw, hide_first, hide_kick);
        fprintf(f, "# first open hazard of a pass, by word and MAIN site (%u of %u passes "
                   "listed, %lu more had one but the table was full): kind word passes "
                   "main\n", total, n, hz_first_dropped);
        for (i = 0; i < sites; i++) {
            hz_pc(a1, sizeof a1, hz_first[i].pc);
            fprintf(f, "# first %s %08x %u %s\n", k_kind[hz_first[i].kind],
                    hz_first[i].a, hz_first[i].n, a1);
        }
        return;
    }
    fprintf(stderr, "[HAZARD] overlap budget, last %u passes: draw %.2f ms (90th %.2f), "
                    "MAIN to its first open hazard %.2f ms (90th %.2f), to its first "
                    "KickOff %.2f ms, MAIN %.2f ms; hideable per pass: %.2f ms waiting at "
                    "the first hazard, %.2f ms at the first KickOff; %u of %u passes "
                    "had an open hazard, most often first: %s %08x (%u)\n",
            n, med[0], p90[0], med[1], p90[1], med[2], med[3], hide_first, hide_kick,
            total, n, sites ? k_kind[hz_first[0].kind] : "none",
            sites ? hz_first[0].a : 0u, sites ? hz_first[0].n : 0u);
    hz_bud_n = 0;
    memset(hz_first, 0, sizeof hz_first);
    hz_first_dropped = 0;
}

static void hz_dump(void)
{
    HzHaz *s;
    HzPage *pg = NULL;
    unsigned long n = 0, kinds[3] = { 0, 0, 0 }, words = 0, npages = 0, i;
    unsigned long long hits = 0, open = 0;
    char tmp[1110], a1[32], a2[32];
    FILE *f;
    static int said;
    unsigned long coll = __atomic_load_n(&hz_collisions, __ATOMIC_RELAXED);

    for (i = 0; i < HZ_HAZS; i++) if (hz_haz[i].n) n++;
    s = malloc((n ? n : 1) * sizeof *s);
    if (n) pg = malloc(n * sizeof *pg);
    if (!s || (n && !pg)) {
        fprintf(stderr, "[HAZARD] no memory to sort %lu hazards: report skipped\n", n);
        free(s); free(pg);
        return;
    }
    n = 0;
    for (i = 0; i < HZ_HAZS; i++)
        if (hz_haz[i].n) {
            s[n++] = hz_haz[i];
            kinds[hz_haz[i].kind]++;
            hits += hz_haz[i].n;
            open += hz_haz[i].n_open;
        }

    /* By page, from the list in address order. */
    qsort(s, n, sizeof *s, hz_by_word);
    for (i = 0; i < n; i++) {
        uint32_t page = s[i].a & ~0xFFFu;
        if (!npages || pg[npages - 1].page != page) {
            memset(&pg[npages], 0, sizeof pg[npages]);
            pg[npages++].page = page;
        }
        if (!i || s[i].a != s[i - 1].a) { pg[npages - 1].words++; words++; }
        pg[npages - 1].entries[s[i].kind]++;
        pg[npages - 1].n += s[i].n;
        pg[npages - 1].n_open += s[i].n_open;
    }
    qsort(pg, npages, sizeof *pg, hz_page_by_count);
    qsort(s, n, sizeof *s, hz_by_count);

    snprintf(tmp, sizeof tmp, "%s.new", hz_path);
    f = fopen(tmp, "w");
    if (f) {
        fprintf(f, "# JSRF hazard trace: %lu passes, draw_behind=%d, 4-byte words\n",
                hz_passes, hz_mode);
        fprintf(f, "# A pass: the draw (EXEC, sub_00013930) and the engine's work until "
                   "the next draw (MAIN), the two draw_behind=2 overlaps.\n");
        fprintf(f, "#   main-writes-exec-read  MAIN wrote a word the draw read: the "
                   "draw could see the new value\n");
        fprintf(f, "#   main-reads-exec-write  MAIN read a word the draw wrote: MAIN "
                   "could see the old value\n");
        fprintf(f, "#   both-write             both wrote it: the last write could be "
                   "the draw's\n");
        fprintf(f, "# count: MAIN accesses that hit, whole run; open: of those, before "
                   "the engine's first KickOff after the draw (only those overlap the "
                   "draw in mode 2)\n");
        fprintf(f, "# main, exec: the call site of the access (MAIN's, and the draw's "
                   "first that set the hazard up)%s\n",
#if defined(__SWITCH__)
                ": nro offsets, for addr2line on this build's .elf (tools/switch/prof.sh hazards.txt)"
#else
                ""
#endif
                );
#if !defined(__SWITCH__) && defined(__ELF__)
        if (__executable_start)
            fprintf(f, "# image loaded at 0x%llx (subtract for addr2line on a PIE)\n",
                    (unsigned long long)(uintptr_t)__executable_start);
#endif
        fprintf(f, "# %lu hazards (%lu %s, %lu %s, %lu %s) at %lu words on %lu pages, "
                   "%llu hits, %llu open; dropped %lu words and %lu hazards (tables full), "
                   "%lu collisions\n",
                n, kinds[0], k_kind[0], kinds[1], k_kind[1], kinds[2], k_kind[2],
                words, npages, hits, open, hz_st.words_dropped, hz_st.haz_dropped, coll);
        fprintf(f, "# kind word count open main exec\n");
        for (i = 0; i < n && i < HZ_TOP; i++) {
            hz_pc(a1, sizeof a1, s[i].main_pc);
            hz_pc(a2, sizeof a2, s[i].exec_pc);
            fprintf(f, "%s %08x %u %u %s %s\n", k_kind[s[i].kind], s[i].a, s[i].n,
                    s[i].n_open, a1, a2);
        }
        if (n > HZ_TOP) fprintf(f, "# ... %lu more\n", n - HZ_TOP);
        if (hz_st.pc_far)
            fprintf(f, "# %lu accesses came from code too far from this file to name (\"?\")\n",
                    hz_st.pc_far);
        fprintf(f, "# by 4 KB page: page count open words entries(kind 0/1/2) region\n");
        for (i = 0; i < npages && i < HZ_TOP_PAGES; i++)
            fprintf(f, "page %08x %llu %llu %u %u/%u/%u %s\n", pg[i].page,
                    (unsigned long long)pg[i].n, (unsigned long long)pg[i].n_open,
                    pg[i].words, pg[i].entries[0], pg[i].entries[1], pg[i].entries[2],
                    hz_region(pg[i].page));
        if (npages > HZ_TOP_PAGES) fprintf(f, "# ... %lu more pages\n", npages - HZ_TOP_PAGES);
        hz_budget_report(f, 0);
        fclose(f);
        remove(hz_path);
        rename(tmp, hz_path);
    } else if (!said++) {
        fprintf(stderr, "[HAZARD] could not write %s (on the Switch it goes beside the "
                        "log: log=1)\n", tmp);
    }
    fprintf(stderr, "[HAZARD] %lu passes: the last draw touched %lu words (at most %lu "
                    "since the last report); %lu hazards (%lu %s, %lu %s, %lu %s) at %lu "
                    "words on %lu pages, %llu hits, %llu before an engine KickOff; dropped "
                    "%lu words and %lu hazards (tables full), %lu collisions%s; not traced: "
                    "%lu device accesses, %lu in interrupts or DPCs%s\n",
            hz_passes, hz_st.words_frame, hz_st.words_max > hz_st.words_frame
                                          ? hz_st.words_max : hz_st.words_frame,
            n, kinds[0], k_kind[0], kinds[1], k_kind[1], kinds[2], k_kind[2],
            words, npages, hits, open, hz_st.words_dropped, hz_st.haz_dropped, coll,
            coll ? " (two threads recorded at once: the counts are incomplete)" : "",
            hz_st.device, hz_st.callback, f ? "; hazards.txt written" : "");
    hz_budget_report(NULL, 1);
    fflush(stderr);
    hz_st.words_max = 0;
    free(s);
    free(pg);
}
