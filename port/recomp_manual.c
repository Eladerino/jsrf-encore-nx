#include <time.h>
/**
 * Manual function overrides and ICALL diagnostics
 *
 * This file provides:
 *   - recomp_lookup_manual()  : intercept specific Xbox VAs with hand-written code
 *   - recomp_icall_fail_log() : log when an indirect call target can't be resolved
 *   - ICALL trace ring buffer  : globals used by the RECOMP_ICALL macro
 *
 * The recomp pipeline generates an auto-dispatch table (recomp_lookup) that
 * resolves most function addresses. recomp_lookup_manual() is called FIRST,
 * giving you a chance to override any function with a custom implementation.
 *
 * Common reasons to add manual overrides:
 *   - Trace a function to understand call flow (wrap the generated version)
 *   - Fix a function the lifter translated incorrectly
 *   - Stub out a function that crashes (return early, set eax to a safe value)
 *   - Redirect a function to a native implementation (e.g., skip CRT init)
 *   - Intercept D3D/audio calls for custom rendering or sound
 */

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <string.h>
static double jsrf_now(void);   /* defined further down */

#if defined(_WIN32)
/* No pwrite on Windows: a seek and a write do the same for the one writer here. */
#include <io.h>
static long long jsrf_pwrite(int fd, const void *buf, size_t n, long long off)
{
    if (_lseeki64(fd, off, SEEK_SET) < 0) return -1;
    return _write(fd, buf, (unsigned)n);
}
#define pwrite jsrf_pwrite
#endif

/* The Win32 shim's thread id, so traces here and the kernel's [WAITLOG]
 * name the same thread. (On Windows it is the real one, from <windows.h>.) */
#if !defined(_WIN32)
extern uint32_t GetCurrentThreadId(void);
#else
#include "platform/xbox_winnt.h"     /* <windows.h>, as the runtime includes it */
#endif

/* ── ICALL trace ring buffer ───────────────────────────────── */

/*
 * These globals are written by the RECOMP_ICALL macro (defined in
 * recomp_types.h) every time an indirect call is dispatched. When a
 * crash occurs, the VEH handler or recomp_icall_fail_log() can dump
 * the last 16 call targets to help you trace what happened.
 *
 * The runtime owns them: xbox_kernel defines all three in
 * src/kernel/xbox_memory_layout.c, and recomp_types.h declares them extern.
 * Declare, do not define -- a definition here as well is a duplicate symbol,
 * and a project copied from this template failed to link on all three:
 *
 *   xbox_memory_layout.obj : error LNK2005: g_icall_count already defined
 *                            in recomp_manual.obj
 */
extern volatile uint32_t g_icall_trace[16];
extern volatile uint32_t g_icall_trace_idx;
extern volatile uint64_t g_icall_count;

typedef void (*recomp_func_t)(void);

/* ── Register state (defined in xbox_memory_layout.c) ──────── */

#include "recomp/gen/recomp_types.h"
#include "skater_swap.h"
#include "skater_names.h"
#include "phone_map.h"
#include "phone_tags.h"
#include "hud_skater.h"            /* the DECK tape label's skater */
#include "skater_names.h"          /* the skaters' names, shared with the phone */
#include "xbox_memory_layout.h"   /* xbox_guest_span / xbox_guest_ram: bound by the run's RAM */
#include "stick_feel.h"             /* D2: the stick shaping and its runtime (src/input/xinput_device.c) */
#include "voice_fix.h"              /* D3: Yoyo and NT 3000 voices -- the routing and join */
#include "volume_mixer.h"           /* MUSIC, EFFECTS and VOICE VOLUME: the levels */
#include "voice_stop_wait.h"     /* G1/G2 (row 988): the DirectSound stop-pending wait */
#include "brightness.h"             /* D4: BRIGHTNESS and the game gamma ramp -- the curve and tables */
#include "fov_scale.h"              /* D8: FIELD OF VIEW -- the tan scale (the runtime below) */
#include "lazy_cfg.h"               /* row 967 fix 2: first-use resolution of the D rows' values */
#include "platform/encore_env.h"     /* item 15: live readers + jsrf_dbg_on */
#include "recomp_neg_cache.h"     /* row 999 item 2: the lookup miss cache (Android) */
#include "ach_probe.h"            /* Achievements stage 1 probe: the pure pieces (guest wiring in ach_probe.c, included at the end) */
#include "achievements.h"         /* Achievements stage 2: the rules and storage (pure; guest wiring in ach_runtime.c, included at the end) */
#include "nv2a_wide.h"            /* Widescreen menus: the marks' codec (src/nv2a_gl) */
#include "widescreen_menus.h"    /* Widescreen menus: the game's half (the plain menus, the parts) */
#include "dk_hudkit.h"           /* the Deck kit: the graffiti counter's marker reader (the ReadMisc wrap below) */
#include "shuffle_seed.h"         /* item 39: the game's rand, reseeded from the clock */
#include "music_buttons.h"        /* item 39: Black/White in play -- shuffle, HUD hide */
#include "custom_handback.h"    /* the custom track's hand-back: the area's music returns at its end */
#include "cutscene_music.h"     /* the music a cutscene stopped comes back when the scene ends */
static void ach_probe_tick(void);
static void ach_probe_spot(uint32_t id);
static void ach_probe_spray(uint32_t player);
/* Achievements stage 3 runtime (ach_runtime.c, at the end): inert
 * unless RECOMP_ACHIEVEMENTS=1. */
void ach_on_map_jump(void);
void ach_player_invalidate(void);
void ach_load_begin(void);
void soul_live_load_begin(void);   /* the soul tracker's load begin (its section, below) */
void ach_load_flow_step(uint32_t state, double now);   /* the load window's real end (ach_runtime.c) */
int ach_load_in_progress(void);
void ach_player_set(uint32_t who);
void ach_player_free_hook(uint32_t base, uint32_t size);
void ach_runtime_tick(void);
void ach_runtime_spot(int id);
void ach_runtime_song(int id);
extern ptrdiff_t g_xbox_mem_offset;

/* ── Manual function overrides ─────────────────────────────── */

/*
 * Return a function pointer to override the given Xbox VA, or NULL
 * to fall through to the auto-generated dispatch table.
 *
 * This is called on every indirect call (RECOMP_ICALL) and every
 * direct call through the dispatch table, so keep it fast. A chain
 * of if-statements on uint32_t compiles to a simple comparison
 * sequence; for large override tables, consider a sorted array
 * with binary search.
 *
 * Examples of common override patterns:
 *
 *   // Trace wrapper: log entry/exit around the generated function
 *   extern void sub_00012345(void);
 *   static void traced_sub_00012345(void) {
 *       fprintf(stderr, "[TRACE] sub_00012345 entered, eax=0x%08X\n", g_eax);
 *       sub_00012345();
 *       fprintf(stderr, "[TRACE] sub_00012345 returned, eax=0x%08X\n", g_eax);
 *   }
 *
 *   // Stub: skip a function entirely (return 0 in eax)
 *   static void stub_00067890(void) {
 *       g_eax = 0;
 *   }
 *
 *   // Fix: replace a broken lifted function with correct C
 *   static void fixed_sub_000ABCDE(void) {
 *       // Read arguments from stack/registers per calling convention
 *       uint32_t arg1 = g_ecx;
 *       uint32_t arg2 = MEM32(g_esp + 4);
 *       // ... correct implementation ...
 *       g_eax = result;
 *   }
 */
int g_icall_verbose;
/* In-memory ring of indirect calls: what was called, from where, and what it
 * did to esp. Dumped by the crash handler; never printed live (printing from
 * inside guest code perturbs the run). */
#define ICALLV_RING 256
static struct { uint32_t va, esp0, esp1, eax, ra; } g_icallv[ICALLV_RING];
static unsigned g_icallv_n;
void recomp_icallv_record(uint32_t va, uint32_t esp0, uint32_t esp1, uint32_t eax, uint32_t ra)
{
    unsigned i = g_icallv_n++ & (ICALLV_RING - 1);
    g_icallv[i].va = va; g_icallv[i].esp0 = esp0; g_icallv[i].esp1 = esp1; g_icallv[i].eax = eax; g_icallv[i].ra = ra;
}
void recomp_icallv_dump(void)
{
    unsigned n = g_icallv_n < ICALLV_RING ? g_icallv_n : ICALLV_RING;
    fprintf(stderr, "[ICALLV] last %u indirect calls (oldest first):\n", n);
    for (unsigned k = 0; k < n; k++) {
        unsigned i = (g_icallv_n - n + k) & (ICALLV_RING - 1);
        fprintf(stderr, "   %08X from %08X esp %08X->%08X (%+d) eax=%08X\n",
                g_icallv[i].va, g_icallv[i].ra, g_icallv[i].esp0, g_icallv[i].esp1,
                (int)(g_icallv[i].esp1 - g_icallv[i].esp0), g_icallv[i].eax);
    }
}
/* ── Functions the recompiler never found ──────────────────────
 *
 * The release builds' generated code was made by an earlier discovery pass
 * and carries two tables of functions that pass missed, lifted one at a time
 * (recomp_seeded.c, recomp_holes.c). Code generated with today's tools/recomp
 * (README, "Building from source") finds them in the ordinary pass and has
 * neither file; the build then links empty ones (recomp_tables_none.c) and
 * these lookups find nothing.
 *
 * recomp/gen/recomp_seeded.c holds 40 functions that live in .text, are
 * referenced from vtables and state-handler tables in the data sections,
 * and were not lifted -- 0x0007DBD0 (the title menu's per-frame handler,
 * whose absence made Start do nothing), 0x00096F80 (hit next, 720 times,
 * once the menu worked), 0x000BE190 (a deleting destructor), and 37 more
 * found by the same scan. They are dispatched from here because the
 * ICALL path asks recomp_lookup_manual() before the generated table.
 * JSRF_NO_MANUAL_LIFT=1 switches them off for an A/B against the old
 * behaviour (the calls silently skipped). */
typedef void (*recomp_seeded_func_t)(void);
extern const struct { uint32_t va; recomp_seeded_func_t fn; } g_recomp_seeded[];
extern const unsigned g_recomp_seeded_count;

/* recomp_holes.c: functions reached by direct calls and tail jumps that
 * the discovery pass missed (each was a no-op stub before). Direct calls
 * link straight to them; this table is for an indirect call landing on one. */
typedef void (*recomp_holes_func_t)(void);
extern const struct { uint32_t va; recomp_holes_func_t fn; } g_recomp_holes[];
extern const unsigned g_recomp_holes_count;

static recomp_func_t holes_lookup(uint32_t va)
{
    unsigned lo = 0, hi = g_recomp_holes_count;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (g_recomp_holes[mid].va == va) return (recomp_func_t)g_recomp_holes[mid].fn;
        if (g_recomp_holes[mid].va < va) lo = mid + 1; else hi = mid;
    }
    return (recomp_func_t)0;
}

static recomp_func_t seeded_lookup(uint32_t va)
{
    unsigned lo = 0, hi = g_recomp_seeded_count;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (g_recomp_seeded[mid].va == va) return (recomp_func_t)g_recomp_seeded[mid].fn;
        if (g_recomp_seeded[mid].va < va) lo = mid + 1; else hi = mid;
    }
    return (recomp_func_t)0;
}

/* JSRF_NO_SEEDED=<va>[,<va>...] (test only): leave those seeded functions
 * out, as a build from before they were lifted would -- to reproduce what a
 * player on an older version saw. */
static int seeded_left_out(uint32_t va)
{
    static int n = -1;
    static uint32_t out[16];
    if (n < 0) {
        const char *s = getenv("JSRF_NO_SEEDED");
        char *e;
        n = 0;
        while (s && *s && n < 16) {
            uint32_t v = (uint32_t)strtoul(s, &e, 0);
            if (e == s) break;
            out[n++] = v;
            s = *e == ',' ? e + 1 : e;
        }
        if (n) fprintf(stderr, "[MANUAL] JSRF_NO_SEEDED: %d seeded function(s) left out\n", n);
    }
    for (int i = 0; i < n; i++)
        if (out[i] == va) return 1;
    return 0;
}

/* ── A DirectSound spin, made cooperative ──────────────────────
 *
 * 0x001A308E, in the XDK's DirectSound library:
 *
 *     test byte  [ecx+0x12], 1        ; voice has a stop pending?
 *     je   done
 *   w: test word  [ecx+0x12], 0x8000  ; ...wait for the ISR to retire it
 *     jne  w
 *   done: ret
 *
 * On the console the APU interrupt preempts this loop and clears the bit.
 * Here the loop holds the guest lock, makes no calls (so the entry-hook
 * hand-off never fires), and the ISR runs on the timer thread, which needs
 * that lock: a livelock, seen as "held the guest lock for 143982 ms" with
 * one thread at 98.8% CPU. Same test, same bit, but the lock is dropped
 * for a moment between polls so the interrupt can land. The interrupt
 * itself is delivered by kernel_apu_tick() in the runtime.
 *
 * Row 988 (G1/G2): the wait no longer relies on that alone. Between
 * polls it takes the interrupt itself when one is pending
 * (xbox_apu_irq_deliver_here), asks the APU thread for one voice
 * frame after 2 ms without progress (mcpx_apu_kick_frame), and --
 * when a stop is pending but the retiring bit is not set, the shape
 * the title's caller loops on -- takes a pending interrupt on entry
 * too. The loop itself lives in port/voice_stop_wait.h, where the
 * reasoning and the Garage evidence are written out. */
extern void xbox_guest_lock_acquire(void);
extern void xbox_guest_lock_release(void);
/* G1 (row 988): the APU's interrupt, taken on this thread --
 * kernel_bridge.c. voice_stop_wait.h says why the wait no longer
 * leaves the delivery to the timer thread alone. */
extern int xbox_apu_irq_deliver_here(void);
/* G2 (row 988): one voice frame out of band -- apu_core.c. Weak, as
 * the kernel's own APU references are: a build without the APU
 * leaves the kick a no-op instead of a link error. */
extern void mcpx_apu_kick_frame(void) __attribute__((weak));
int g_manual_trace;

/* The stop-pending wait's operations on the real guest.
 * tests/voice_stop_wait drives the same loop
 * (port/voice_stop_wait.h) with fakes. */
typedef struct { uint32_t obj; } VswReal;
static uint16_t vsw_real_flags(void *ctx)
{
    return MEM16(((VswReal *)ctx)->obj + 0x12);
}
static int vsw_real_deliver(void *ctx)
{
    (void)ctx;
    return xbox_apu_irq_deliver_here();
}
static void vsw_real_kick(void *ctx)
{
    (void)ctx;
    if (mcpx_apu_kick_frame) mcpx_apu_kick_frame();
}
static void vsw_real_yield(void *ctx)
{
    (void)ctx;
    xbox_guest_lock_release();
    usleep(100);
    xbox_guest_lock_acquire();
}
static uint32_t vsw_real_now_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)(jsrf_now() * 1000.0);
}
static void vsw_real_warn(void *ctx)
{
    static int said;
    if (said++ < 3)
        fprintf(stderr, "[MANUAL] sub_001A308E: voice %08X still "
                "has its stop pending after 500 ms (flags %04X)\n",
                ((VswReal *)ctx)->obj,
                MEM16(((VswReal *)ctx)->obj + 0x12));
}

/* For the [FROZEN] report: which voice a thread is waiting on here, since
 * when. The 0.2.37 Garage freeze (Sheet row 1292) left a thread holding
 * DirectSound's section with no kernel calls after the APU handler; this
 * says whether it was in this wait, and on which flags. */
static volatile uint32_t s_vsw_obj, s_vsw_since_ms;
static volatile unsigned long s_vsw_tid;
void manual_vsw_frozen_line(void)
{
    uint32_t obj = s_vsw_obj;
    if (!obj) { fprintf(stderr, "  [FROZEN] DirectSound stop wait: no thread inside\n"); return; }
    fprintf(stderr, "  [FROZEN] DirectSound stop wait: thread %lu on voice %08X, flags %04X, "
                    "for %u ms\n", s_vsw_tid, obj, MEM16(obj + 0x12),
            (uint32_t)(jsrf_now() * 1000.0) - s_vsw_since_ms);
}

static void manual_sub_001A308E(void)
{
    uint32_t obj = g_ecx;
    if (MEM8(obj + 0x12) & 1) {
        s_vsw_since_ms = (uint32_t)(jsrf_now() * 1000.0);
        s_vsw_tid = (unsigned long)GetCurrentThreadId();
        s_vsw_obj = obj;
        VswReal real = { obj };
        VoiceStopWait w = { vsw_real_flags, vsw_real_deliver, vsw_real_kick,
                            vsw_real_yield, vsw_real_now_ms, vsw_real_warn,
                            &real };
        VoiceStopWaitResult r;
        if (!(MEM16(obj + 0x12) & 0x8000)) {
            /* A stop is pending but the voice is not being retired:
             * the title's caller loops on this function until it
             * is, and what retires it is the interrupt -- above all
             * a trapped front end's, which asserts for as long as
             * the trap stands. Take it here, on the caller's
             * thread, rather than leave it to a timer thread that
             * may not get the lock (the 22 s Garage stall, row
             * 988). One attempt a millisecond at most: the caller
             * can come back a hundred thousand times a second. */
            static uint32_t last_entry;
            uint32_t now = vsw_real_now_ms(&real);
            if (now - last_entry >= VOICE_STOP_DELIVER_MS) {
                last_entry = now;
                xbox_apu_irq_deliver_here();
            }
        }
        r = voice_stop_wait(&w);
        s_vsw_obj = 0;
        if (g_manual_trace && r.polls) {
            static unsigned n;
            if (n++ < 5)
                fprintf(stderr, "[MANUAL] sub_001A308E: waited %u polls for "
                        "voice %08X\n", r.polls, obj);
        }
    }
    g_esp += 4; return;                      /* ret */
}

static recomp_func_t hud_producer_hook(uint32_t va);   /* the HUD styles, at the end */

#if defined(__ANDROID__)
/* Row 999 item 2: the miss cache for the walk below (recomp_neg_cache.h
 * has the shape and the safety argument). Android only, like the
 * measured problem. Consulted after hud_producer_hook -- a remembered
 * "no" must never shadow the hook -- and stored into only on the
 * full-walk miss return at the bottom, downstream of the manual_on
 * gate, so the first store happens after the environment has fixed
 * what the walk consults. */
static uint32_t s_neg_cache[RECOMP_NEG_CACHE_SLOTS];
#endif

recomp_func_t recomp_lookup_manual(uint32_t xbox_va)
{
    {
        recomp_func_t h = hud_producer_hook(xbox_va);
        if (h) return h;
    }
#if defined(__ANDROID__)
    if (recomp_neg_cache_hit(s_neg_cache, xbox_va))
        return (recomp_func_t)0;
#endif
    /*
     * TODO: Add your overrides here. Examples:
     *
     * if (xbox_va == 0x00012345) return traced_sub_00012345;
     * if (xbox_va == 0x00067890) return stub_00067890;
     * if (xbox_va == 0x000ABCDE) return fixed_sub_000ABCDE;
     */

    {
        static int manual_on = -1;
        if (manual_on < 0) {
            manual_on = (getenv("JSRF_NO_MANUAL_LIFT") == NULL);
            g_manual_trace = (getenv("JSRF_MANUAL_TRACE") != NULL);
            fprintf(stderr, "[MANUAL] hand-lifted overrides %s: %u seeded "
                    "functions + the DirectSound stop-pending wait; %u hole "
                    "functions (always on)\n",
                    manual_on ? "ON" : "OFF", g_recomp_seeded_count, g_recomp_holes_count);
            /* And what it was compiled with beyond the toolchain's flags
             * (JSRF_GEN_OPT, port/CMakeLists.txt). */
#ifndef JSRF_GEN_OPT_DESC
#define JSRF_GEN_OPT_DESC ""
#endif
            {
                const char *how = JSRF_GEN_OPT_DESC[0]
                                ? "built with " JSRF_GEN_OPT_DESC " added (JSRF_GEN_OPT)"
                                : "built with the toolchain's flags";
#ifdef RECOMP_FAST_MEM
                fprintf(stderr, "[MANUAL] generated code: fast guest memory, %s\n", how);
#else
                fprintf(stderr, "[MANUAL] generated code: plain guest memory, %s\n", how);
#endif
                /* port/CMakeLists.txt: on only in a Debug build unless asked for */
                fprintf(stderr, "[MANUAL] call-site diagnostics: ABI check %s, indirect-call record %s\n",
#ifdef RECOMP_ABI_CHECK
                        "compiled in",
#else
                        "left out",
#endif
#ifdef RECOMP_ICALL_FEEDBACK
                        "compiled in");
#else
                        "left out");
#endif
#ifndef JSRF_HAZARD_BUILD
                /* hazard_trace=1 records nothing without the hooks in the
                 * generated code; port/hazard_trace.c speaks for itself in a
                 * hazard build. */
                {
                    const char *hz = getenv("RECOMP_HAZARD");
                    if (hz && atoi(hz) > 0)
                        fprintf(stderr, "[HAZARD] hazard_trace=1 needs a hazard build "
                                        "(JSRF_GEN_OPT=\"-O2 -DRECOMP_HAZARD_TRACE\"): "
                                        "ignored\n");
                }
#endif
            }
            fflush(stderr);
        }
        if (manual_on) {
            recomp_func_t f;
            if (xbox_va == 0x001A308Eu) return manual_sub_001A308E;
            if (seeded_left_out(xbox_va)) return (recomp_func_t)0;
            f = seeded_lookup(xbox_va);
            if (f) return f;
        }
        {
            recomp_func_t f = holes_lookup(xbox_va);
            if (f) return f;
        }
    }

#if defined(__ANDROID__)
    recomp_neg_cache_store(s_neg_cache, xbox_va);
#endif
    (void)xbox_va;
    return (recomp_func_t)0;
}


/* ── Per-site indirect-call cache resolver ─────────────────────
 *
 * Design: skeammer's (his src/recomp_manual.c), with one deliberate
 * difference. The RECOMP_ICALL_SAFE* macros (recomp_types.h) keep one
 * static word per call site and call this only on a miss; the word
 * holds (guest VA << 32) | the int32 offset of the resolved function
 * from &recomp_icall_resolve, stored atomically (relaxed) and only
 * when the VA is nonzero and the offset fits int32 -- inside one
 * binary it always does.
 *
 * Only generated-table results (recomp_lookup) are ever cached.
 * Manual hooks are returned uncached -- a hand hook can be swapped or
 * is itself stateful, so it must be re-looked-up every call -- and
 * kernel thunks are returned uncached too, because a thunk lookup
 * also selects which thunk runs. Caching either could serve a stale
 * target forever; the table cannot change under a running build.
 */
#if defined(__GNUC__) && !defined(RECOMP_ICALL_FEEDBACK) && !defined(RECOMP_NO_ICALL_CACHE)
/* RECOMP_ICALL_KFIRST=1 (options.txt icall_kfirst=1): look a kernel thunk
 * VA up as a thunk before anything else.
 *
 * Kernel calls are never cached (see above), so every one of them, about
 * 184 a frame at the 99th patrol, used to walk the HUD hook check, the
 * seeded and hole binary searches and the generated table's binary search,
 * all certain to miss, before reaching the thunk lookup. Thunk VAs sit at
 * 0xFE000000 and up (KERNEL_VA_BASE, kernel_bridge.c), where the Xbox never
 * maps title code, so none of those can match there. A VA in that range
 * that is not a thunk still falls through to the old order. Read once. */
#define ICALL_KERNEL_VA_MIN 0xFE000000u
static int icall_kfirst(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RECOMP_ICALL_KFIRST");
        on = (e && atoi(e)) ? 1 : 0;
    }
    return on;
}

recomp_func_t recomp_icall_resolve(uint32_t xbox_va, uint64_t *site)
{
    recomp_func_t fn;
    if (xbox_va >= ICALL_KERNEL_VA_MIN && icall_kfirst()) {
        fn = recomp_lookup_kernel(xbox_va);
        if (fn)
            return fn;                   /* thunks: never cached */
    }
    fn = recomp_lookup_manual(xbox_va);
    if (fn)
        return fn;                       /* hand hooks: never cached */
    fn = recomp_lookup(xbox_va);
    if (fn) {
        intptr_t d = (intptr_t)(uintptr_t)fn - (intptr_t)(uintptr_t)&recomp_icall_resolve;
        if (xbox_va && d == (intptr_t)(int32_t)d)
            __atomic_store_n(site, ((uint64_t)xbox_va << 32) | (uint32_t)(int32_t)d,
                             __ATOMIC_RELAXED);
        return fn;
    }
    return recomp_lookup_kernel(xbox_va);   /* thunks: never cached */
}
/* ---- end recomp_icall_resolve ---- */
#endif

/* ── ICALL failure logging ─────────────────────────────────── */

/*
 * Called when RECOMP_ICALL cannot resolve a target address.
 * This usually means one of:
 *   - A vtable dispatch to an address not in the dispatch table
 *   - A function pointer loaded from uninitialized or corrupt memory
 *   - A kernel thunk address that the bridge doesn't handle
 *
 * During early bring-up you will see many of these. Most are harmless
 * (the ICALL macro pops the dummy return address and continues).
 * Focus on the ones that cause crashes or incorrect behavior.
 *
 * Said in full the first 4 times for an address, then once every 1000: a
 * missing callback runs every frame, and 1590 copies of the same 18 lines
 * made a player's log 1.4 MB without saying anything the first copy had not.
 */
void recomp_icall_fail_log(uint32_t va)
{
    enum { SLOTS = 64 };
    static uint32_t seen[SLOTS];
    static uint64_t hits[SLOTS];
    static int nseen;
    uint64_t n = 0;
    int k;
    for (k = 0; k < nseen && seen[k] != va; k++)
        ;
    if (k == nseen && nseen < SLOTS) { seen[k] = va; hits[k] = 0; nseen++; }
    if (k < nseen) n = ++hits[k];
    if (n > 4 && n % 1000) return;

    fprintf(stderr, "[ICALL] Failed to resolve VA 0x%08X (total calls: %llu)\n",
            va, (unsigned long long)g_icall_count);
    if (n > 4) {
        fprintf(stderr, "  (%llu times for this address)\n", (unsigned long long)n);
        fflush(stderr);
        return;
    }

    /* Dump last 16 call targets from the ring buffer */
    fprintf(stderr, "  Recent ICALL targets:\n");
    for (int i = 0; i < 16; i++) {
        int idx = (g_icall_trace_idx - 16 + i) & 15;
        if (g_icall_trace[idx])
            fprintf(stderr, "    [%2d] 0x%08X\n", i, g_icall_trace[idx]);
    }
    fflush(stderr);
}

/* An indirect call whose target is not code: a null or wild function pointer.
 *
 * Skipping these is right -- calling a data address is worse -- but skipping
 * them *silently* is not. They almost always arrive inside a loop, so the
 * symptom is a hang with no output rather than a diagnosable null vtable call.
 *
 * Rate-limited per address: a spin can produce millions of these, and the
 * useful information is which addresses occur, not how often.
 */
void recomp_icall_not_code_log(uint32_t va)
{
    enum { SLOTS = 16 };
    static uint32_t seen[SLOTS];
    static uint64_t hits[SLOTS];
    static int count;
    int i;

    for (i = 0; i < count; i++)
        if (seen[i] == va)
            break;
    if (i == count) {
        if (count == SLOTS)
            return;
        seen[count] = va;
        hits[count] = 0;
        count++;
    }
    hits[i]++;
    /* Where from: the return address the lifted call pushed is at [esp]. */
    {
        static uint32_t sites[64]; static int nsites;
        uint32_t ra = *(uint32_t *)((uint8_t *)g_xbox_mem_offset + g_esp);
        int k; for (k = 0; k < nsites; k++) if (sites[k] == ra) break;
        if (k == nsites && nsites < 64) {
            sites[nsites++] = ra;
            fprintf(stderr, "[ICALL] not-code target 0x%08X called from site 0x%08X\n", va, ra);
        }
    }
    /* Report at 1, 10, 100, 1000 ... rather than once. A single line says a
     * wild pointer was skipped; the progression says it is being skipped in a
     * loop, which is the difference between a curiosity and the reason the
     * title is hung. */
    {
        uint64_t n = hits[i];
        while (n >= 10 && n % 10 == 0)
            n /= 10;
        if (n != 1)
            return;
    }
    fprintf(stderr, "[ICALL] target 0x%08X is not code -- skipped %llu time(s) "
                    "(null or wild function pointer, at call #%llu)\n",
            va, (unsigned long long)hits[i],
            (unsigned long long)g_icall_count);

    /*
     * The first one, in full.
     *
     * This line turned out to be the precursor to the crash that kills a run
     * now and then: a scene-graph walk calls a virtual on every node it
     * visits, one node's vtable slot reads as zero, the call is skipped, and
     * a few instructions later the walk dereferences a sibling pointer of
     * 0x8B28246C and dies. Waiting for the fault to report it is the wrong
     * end of the problem -- by then the object is three frames of registers
     * away. Here, the object is still in ecx and its vtable is still in eax.
     *
     * Once per address, and only the first time, so a wild pointer inside a
     * loop cannot turn this into the log.
     */
    if (hits[i] == 1) {
        uint32_t obj = g_ecx, vtbl = g_eax;
        fprintf(stderr, "  [ICALL] this=0x%08X vtable=0x%08X "
                "esi=0x%08X edi=0x%08X esp=0x%08X\n",
                obj, vtbl, g_esi, g_edi, g_esp);
        if (g_xbox_mem_offset && xbox_guest_span(obj, 16 * 4)) {
            const uint32_t *o = (const uint32_t *)
                                ((uintptr_t)g_xbox_mem_offset + obj);
            int k;
            fprintf(stderr, "  [ICALL] the object it was called on:\n");
            for (k = 0; k < 16; k += 4)
                fprintf(stderr, "    +%02X: %08X %08X %08X %08X\n",
                        k * 4, o[k], o[k+1], o[k+2], o[k+3]);
        }
        if (g_xbox_mem_offset && g_esp) {
            const uint32_t *sp = (const uint32_t *)
                                 ((uintptr_t)g_xbox_mem_offset + g_esp);
            int shown = 0, k;
            fprintf(stderr, "  [ICALL] guest stack (return addresses):\n");
            for (k = 0; k < 256 && shown < 16; k++) {
                uint32_t v = sp[k];
                if (v > g_xbox_code_lo && v < g_xbox_code_hi) {
                    fprintf(stderr, "    [esp+%-4d] 0x%08X\n", k * 4, v);
                    shown++;
                }
            }
        }
    }
    fflush(stderr);
}


/* ── Untranslated instructions ───────────────────────────────────────────
 *
 * Code generated with today's tools/recomp has RECOMP_UNIMPL(text, va) at
 * every instruction the lifter has no translation for, in place of the bare
 * comment it used to leave. The instruction is still a no-op; this only stops
 * the omission being silent. RECOMP_UNIMPL_TRAP=1 aborts at the first hit, at
 * the guest address of the cause rather than wherever the damage surfaces.
 * From spriteice's fork (f31560d). */
void recomp_unimpl(const char *text, uint32_t va);
void recomp_unimpl(const char *text, uint32_t va)
{
    static int printed;
    const char *trap = getenv("RECOMP_UNIMPL_TRAP");
    int stop = trap && *trap && *trap != '0';

    if (printed < 50 || stop) {
        printed++;
        fprintf(stderr,
                "[UNIMPL] untranslated instruction REACHED: `%s` at 0x%08X"
                " (a no-op; set RECOMP_UNIMPL_TRAP=1 to stop here)\n",
                text, va);
        fflush(stderr);
    }
    if (stop) abort();
}

/* ---- Heap tracing wrappers (bring-up) ---------------------------------- */
#define GARG(n) (*(uint32_t *)((uint8_t *)g_xbox_mem_offset + g_esp + 4 * (n)))
static int g_heap_trace = -1;
static uint32_t g_last_freed;
static int heap_trace_on(void) { if (g_heap_trace < 0) g_heap_trace = getenv("JSRF_HEAP_TRACE") ? 1 : 0; return g_heap_trace; }
extern void sub_00149407_gen(void);
extern void sub_001497DC_gen(void);
extern void sub_00149F5E_gen(void);
extern void sub_0014A12E_gen(void);
void sub_00149407(void) { /* RtlCreateHeap */
    uint32_t f=GARG(1), base=GARG(2), res=GARG(3), com=GARG(4);
    sub_00149407_gen();
    if (heap_trace_on()) fprintf(stderr, "[HEAPX] RtlCreateHeap(flags=%X base=%08X reserve=%X commit=%X) = %08X\n", f, base, res, com, g_eax);
}
void sub_001497DC(void) { /* RtlAllocateHeap(heap, flags, size) */
    uint32_t h=GARG(1), f=GARG(2), sz=GARG(3), ra=GARG(0);
    sub_001497DC_gen();
    if (g_eax == g_last_freed) g_last_freed = 0;
    if (heap_trace_on()) fprintf(stderr, "[HEAPX]   (alloc from %08X)\n", ra);
    if (heap_trace_on()) fprintf(stderr, "[HEAPX] alloc(h=%08X f=%X size=%X) = %08X\n", h, f, sz, g_eax);
}
void sub_00149F5E(void) { /* RtlFreeHeap(heap, flags, ptr) */
    uint32_t h=GARG(1), f=GARG(2), p=GARG(3);
    if (heap_trace_on()) fprintf(stderr, "[HEAPX] free(h=%08X f=%X ptr=%08X) from %08X\n", h, f, p, GARG(0));
    if (p && p == g_last_freed) {
        const uint32_t *sp = (const uint32_t *)((uint8_t *)g_xbox_mem_offset + g_esp);
        fprintf(stderr, "[HEAPX] DOUBLE FREE of %08X -- guest stack code refs:\n", p);
        for (int i = 0; i < 300; i++)
            if (sp[i] > 0x11000 && sp[i] < 0x18CB30) fprintf(stderr, "    [esp+%03X] %08X\n", i*4, sp[i]);
        fflush(stderr); _exit(3);
    }
    g_last_freed = p;
    sub_00149F5E_gen();
}
void sub_0014A12E(void) { /* RtlReAllocateHeap(heap, flags, ptr, size) */
    uint32_t h=GARG(1), f=GARG(2), p=GARG(3), sz=GARG(4);
    sub_0014A12E_gen();
    if (heap_trace_on()) fprintf(stderr, "[HEAPX] realloc(h=%08X f=%X ptr=%08X size=%X) = %08X\n", h, f, p, sz, g_eax);
}

static int g_memcpy_watch = -1;
static int memcpy_watch_on(void) { if (g_memcpy_watch < 0) g_memcpy_watch = getenv("JSRF_MEMCPY_WATCH") ? 1 : 0; return g_memcpy_watch; }

/* ---- CRT memcpy (sub_0017CEC0) ------------------------------------------
 * MSVC's memcpy.asm dispatches its tail copies through jump tables indexed
 * from base+4 and, on the overlap path, with a negated index -- neither of
 * which the disassembler recovers, so the lifted body loses every tail copy.
 * The semantics are memmove's; implement it natively. cdecl: (dst, src, n),
 * returns dst. */
#include <string.h>
void sub_0017CEC0(void)
{
    uint32_t dst = GARG(1), src = GARG(2), n = GARG(3);
    uint8_t *mem = (uint8_t *)g_xbox_mem_offset;
    if (memcpy_watch_on() && n >= 1024 &&
        ((dst < 0x27E074 && dst + n > 0x1EB760) || dst >= 0x04000000)) {
        fprintf(stderr, "[MEMCPY] dst=%08X src=%08X n=%u from %08X -- guest stack:\n", dst, src, n, GARG(0));
        const uint32_t *sp = (const uint32_t *)(mem + g_esp);
        for (int i = 0; i < 120; i++)
            if (sp[i] > 0x11000 && sp[i] < 0x1C3F60) fprintf(stderr, "    [esp+%03X] %08X\n", i*4, sp[i]);
        fflush(stderr);
    }
    if (n) memmove(mem + dst, mem + src, n);
    g_eax = dst;
    g_esp += 4;   /* ret: pop the return address */
}

/* ---- sub_000131A0: the draw-order sort, on the host ------------------------
 * The game sorts its draw list every frame with four radix passes
 * (sub_00012A20 per byte of the key). JSRF_DRAW_SORT=1 (draw_sort=1 in
 * options.txt; off by default) does the same sort once on the host and
 * leaves guest memory exactly as the four passes would (port/draw_sort.h,
 * checked byte for byte against a model of the passes by tests/draw_sort).
 * A list it cannot trust (a node outside guest memory, misaligned, or
 * too long to be one) is left to the game's own code, untouched. */
#include "draw_sort.h"
static int draw_sort_span(uint32_t a, uint32_t len) { return xbox_guest_span(a, len); }
extern void sub_000131A0_gen(void);
void sub_000131A0(void)
{
    static int on = -1;
    static unsigned long native, fallback;
    if (on < 0) {
        const char *e = getenv("JSRF_DRAW_SORT");
        on = e && *e == '1';
        fprintf(stderr, "[DRAWSORT] host draw-order sort %s\n",
                on ? "on" : "off (draw_sort=1 to try it)");
    }
    if (on && draw_sort_run((uint8_t *)g_xbox_mem_offset, g_ecx, draw_sort_span)) {
        native++;
        g_esp += 4;   /* ret: pop the return address */
        return;
    }
    if (on && ++fallback <= 8)
        fprintf(stderr, "[DRAWSORT] list not taken (call %lu), the game sorts it\n", native + fallback);
    sub_000131A0_gen();
}

/* ---- sub_0013B180: JSRF's spin thread --------------------------------------
 * `while (!g_exit) g_counter++;` at raised priority: it never blocks and calls
 * nothing, so under the guest scheduler lock it would hold the CPU forever.
 * It touches nothing shared, so run it outside the lock. */
extern void sub_0013B180_gen(void);
void sub_0013B180(void)
{
    extern void xbox_guest_lock_mark_idle(void);
    xbox_guest_lock_mark_idle();
    /* The loop itself, natively, with a sleep: the guest spins
     * `while (!exit) counter++` at raised priority, which on a two-core host
     * starved every other thread. Nothing reads the counter's rate. */
    {
        uint8_t *m = (uint8_t *)g_xbox_mem_offset;
        volatile uint32_t *exit_flag = (volatile uint32_t *)(m + 0x25EFC0);
        volatile uint32_t *counter = (volatile uint32_t *)(m + 0x25EFA8);
        while (!*exit_flag) {
            (*counter)++;
            struct timespec ts = { 0, 2000000L };
            nanosleep(&ts, NULL);
        }
    }
    sub_0013B180_gen();   /* sees the flag set: goes straight to ExitThread */
}

/* ---- sub_00012770: the "fatal error" handler (writes JSRF_FATAL.ERR) ------
 * Bring-up diagnostic: dump the guest call chain that reached it. */
extern void sub_00012770_gen(void);
void sub_00012770(void)
{
    const uint32_t *sp = (const uint32_t *)((uint8_t *)g_xbox_mem_offset + g_esp);
    fprintf(stderr, "[FATALX] sub_00012770 reached, ecx=%08X -- guest stack code refs:\n", g_ecx);
    for (int i = 0; i < 400; i++)
        if (sp[i] > 0x11000 && sp[i] < 0x1C3F60) fprintf(stderr, "    [esp+%03X] %08X\n", i*4, sp[i]);
    fflush(stderr);
    sub_00012770_gen();
}

/* GUEST-TEXT-START (tests/guest_span) */
/* The guest's string at va, as much of it as can be read and fits: a
 * pointer the title handed over may lie outside its RAM or run onto a
 * page that has been taken away (row 1624). */
static void guest_text(uint32_t va, char *out, size_t n)
{
    size_t i;
    for (i = 0; i + 1 < n && xbox_guest_readable(va + (uint32_t)i, 1); i++) {
        out[i] = *((const char *)g_xbox_mem_offset + va + i);
        if (!out[i]) return;
    }
    snprintf(out + i, n - i, "%s", i ? "" : "?");
}
/* GUEST-TEXT-END */

/* ---- sub_00143240: CRI ADX error reporter (ADXERR) -- print what it says */
extern void sub_00143240_gen(void);
void sub_00143240(void)
{
    char fmt[256], msg[256];
    guest_text(GARG(1), fmt, sizeof fmt);
    fprintf(stderr, "[ADXERR] fmt=\"%s\"\n", fmt);
    sub_00143240_gen();
    guest_text(0x26a280u, msg, sizeof msg);
    fprintf(stderr, "[ADXERR] msg=\"%s\"\n", msg);
    fflush(stderr);
}

/* ---- sub_0006F730: raise the "disc error" screen; eax = ADXT error code */
extern void sub_0006F730_gen(void);
void sub_0006F730(void)
{
    fprintf(stderr, "[ADXTRAP] sub_0006F730: ADXT error code %d (eax=%08X), raised from %08X (255AD: save writer, 664C3: sub_000257B0 state, 116EA8: ADX handle status)\n",
            (int)(int16_t)g_eax, g_eax, MEM32(g_esp));
    fflush(stderr);
    sub_0006F730_gen();
}

/* ---- sub_001403B0: JSRF cvFs device ReqRd(handle, nsct, buf) diagnostic */
extern void sub_001403B0_gen(void);
void sub_001403B0(void)
{
    uint32_t h = GARG(1), nsct = GARG(2), buf = GARG(3);
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    if (h)
        fprintf(stderr, "[CVFS] ReqRd h=%08X state=%u nsct=%d buf=%08X sctsz=%u total=%u pos=%u\n",
                h, m[h + 1], (int)nsct, buf, *(uint32_t *)(m + h + 0xc),
                *(uint32_t *)(m + h + 0x14), *(uint32_t *)(m + h + 0x18));
    sub_001403B0_gen();
    if (h) fprintf(stderr, "[CVFS]   -> %d (state now %u)\n", (int)g_eax, m[h + 1]);
}
/* ---- the cvFs read pipeline, for the stalled tutorial music.
 * sub_001407E0(h): issues ReadFileEx for the pending request (+0x140 offset,
 * +0x144 bytes) with completion routine sub_001401B0, which clears the
 * in-flight flag +0x14C; sub_00140BA0(h), the per-handle server, SleepEx(0,
 * TRUE)s while +0x14C is set, then accounts the bytes and sets state 1. */
static void cvfs_line(const char *what, uint32_t h, int extra)
{
    static int lines;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    if (!xbox_guest_span(h, 0x150u) || lines >= 3000) return;
    lines++;
    fprintf(stderr, "[CVFS2] t=%.2f tid %lu %s h=%08X state=%u pend148=%u inflight14c=%u off=%u bytes=%u pos=%u total=%u %d\n",
            jsrf_now(), (unsigned long)GetCurrentThreadId(), what, h, m[h + 1],
            *(uint32_t *)(m + h + 0x148), *(uint32_t *)(m + h + 0x14c),
            *(uint32_t *)(m + h + 0x140), *(uint32_t *)(m + h + 0x144),
            *(uint32_t *)(m + h + 0x18), *(uint32_t *)(m + h + 0x14), extra);
}
extern void sub_001407E0_gen(void);
void sub_001407E0(void)
{
    uint32_t h = GARG(1);
    cvfs_line("issue>", h, 0);
    sub_001407E0_gen();
    cvfs_line("issue<", h, (int)g_eax);
}
extern void sub_001401B0_gen(void);
void sub_001401B0(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t err = GARG(1), bytes = GARG(2), ov = GARG(3);
    uint32_t h = (ov && xbox_guest_span(ov, 0x14u)) ? *(uint32_t *)(m + ov + 0x10) : 0;
    cvfs_line("done>", h, (int)bytes);
    (void)err;
    sub_001401B0_gen();
    cvfs_line("done<", h, (int)err);
}
extern void sub_00140BA0_gen(void);
void sub_00140BA0(void)
{
    /* Only the interesting calls: a request pending or in flight. */
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t h = GARG(1);
    int busy = h && xbox_guest_span(h, 0x150u) && m[h + 1] == 2;
    static unsigned quiet;
    if (busy && (quiet++ % 64) == 0) cvfs_line("serve>", h, (int)quiet);
    sub_00140BA0_gen();
    if (busy && m[h + 1] != 2) cvfs_line("serve< completed", h, 0);
}

/* ---- sub_001402F0: cvFs device Seek(handle, pos) */
extern void sub_001402F0_gen(void);
void sub_001402F0(void)
{
    uint32_t h = GARG(1), pos = GARG(2);
    fprintf(stderr, "[CVFS] Seek h=%08X pos=%d\n", h, (int)pos);
    sub_001402F0_gen();
}

/* ---- sub_0013D300: ADXT trap/watchdog check -- print the handle's counters */
extern void sub_0013D300_gen(void);
void sub_0013D300(void)
{
    uint32_t h = GARG(1);
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    /* Print a handle's line when any of its fields change (and every 5 s),
     * for the whole run -- the old first-60 cap spent itself on the title
     * and said nothing about the tutorial's stream. On a new stream handle,
     * dump its first words once so the cvFs handle it reads through shows. */
    {
        static struct { uint32_t h, sig[6]; double t; uint32_t stm; } seen[8];
        static int lines;
        if (h && xbox_guest_span(h, 0x80u) && lines < 2000) {
            uint32_t sig[6];
            int i, slot = -1, changed;
            double now = jsrf_now();
            sig[0] = (uint8_t)m[h + 1]; sig[1] = *(uint16_t *)(m + h + 0x60);
            sig[2] = *(uint16_t *)(m + h + 0x68); sig[3] = *(uint16_t *)(m + h + 0x6a);
            sig[4] = m[h + 0x6d]; sig[5] = *(uint32_t *)(m + h + 0x14);
            for (i = 0; i < 8; i++) if (seen[i].h == h) { slot = i; break; }
            if (slot < 0) for (i = 0; i < 8; i++) if (!seen[i].h) { slot = i; seen[i].h = h; break; }
            if (slot >= 0) {
                changed = memcmp(seen[slot].sig, sig, sizeof sig) != 0;
                if (changed || now - seen[slot].t >= 5.0) {
                    lines++;
                    fprintf(stderr, "[ADXT] t=%.1f h=%08X state=%d thresh[0x38]=%d err[0x60]=%d cnt68=%d cnt6a=%d mode6d=%d stm=%08X%s\n",
                            now, h, (int8_t)m[h + 1], *(int32_t *)(m + h + 0x38), *(int16_t *)(m + h + 0x60),
                            *(int16_t *)(m + h + 0x68), *(int16_t *)(m + h + 0x6a), m[h + 0x6d], sig[5],
                            changed ? "  <- changed" : "");
                    if (sig[5] && sig[5] != seen[slot].stm && xbox_guest_span(sig[5], 0x40u)) {
                        const uint32_t *w = (const uint32_t *)(m + sig[5]);
                        fprintf(stderr, "[ADXT]   stm %08X: %08X %08X %08X %08X %08X %08X %08X %08X  %08X %08X %08X %08X %08X %08X %08X %08X\n",
                                sig[5], w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7],
                                w[8], w[9], w[10], w[11], w[12], w[13], w[14], w[15]);
                        seen[slot].stm = sig[5];
                    }
                    memcpy(seen[slot].sig, sig, sizeof sig);
                    seen[slot].t = now;
                }
            }
        }
    }
    /*
     * JSRF_ADX_RATE=1: how often the ADXT server runs, against how often it
     * decides to decode.
     *
     * The voice consumes 44,100 samples a second and the title supplies
     * 1,152 to 4,608 of them, so the music plays as correct fragments in the
     * wrong order. Two quite different faults produce that. If this watchdog
     * runs 38 times a second and decodes 3, the library believes the buffer
     * is full and the play position it reads is wrong. If it runs 3 times a
     * second, nothing is wrong with the library and its thread is starved.
     */
    { static int on = -1; static int runs; static uint64_t last_ms;
      if (on < 0) on = getenv("JSRF_ADX_RATE") ? 1 : 0;
      if (on) {
          struct timespec ts; uint64_t now;
          clock_gettime(CLOCK_MONOTONIC, &ts);
          now = (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
          runs++;
          if (!last_ms) last_ms = now;
          if (now - last_ms >= 1000) {
              fprintf(stderr, "[ADXSERV] watchdog ran %d times/s on tid %lu\n",
                      runs, (unsigned long)GetCurrentThreadId());
              fflush(stderr); runs = 0; last_ms = now;
          }
      } }
    /* JSRF_ADX_STALL=1: while an ADXT handle sits in state 1 (preparing)
     * past a second, dump its stream (+0x14) and the cvFs handle the stream
     * reads through -- what the stream is waiting for. */
    { static int on = -1, dumps;
      if (on < 0) on = getenv("JSRF_ADX_STALL") ? 1 : 0;
      if (on && h && xbox_guest_span(h, 0x80u) && dumps < 12) {
          uint8_t *mm = (uint8_t *)g_xbox_mem_offset;
          int8_t st = (int8_t)mm[h + 1];
          int16_t c6a = *(int16_t *)(mm + h + 0x6a);
          uint32_t stm = *(uint32_t *)(mm + h + 0x14);
          if (st == 1 && c6a > 0 && (c6a % 90) == 60 && xbox_guest_span(stm, 0x100u)) {
              const uint32_t *w = (const uint32_t *)(mm + stm);
              const uint32_t *hw = (const uint32_t *)(mm + h);
              int i;
              dumps++;
              fprintf(stderr, "[ADXSTALL] t=%.1f h=%08X cnt6a=%d\n[ADXSTALL]  adxt:", jsrf_now(), h, c6a);
              for (i = 0; i < 32; i++) fprintf(stderr, " %08X", hw[i]);
              fprintf(stderr, "\n[ADXSTALL]  sj %08X:", stm);
              for (i = 0; i < 16; i++) fprintf(stderr, " %08X", w[i]);
              fprintf(stderr, "\n");
              /* +8 is the ADXSTM (the stream), +4 the decoder, +0xC the
               * sound output (CRI ADX_TALK layout); dump each object. */
              { int f; static const int offs[3] = { 8, 4, 0xC };
                for (f = 0; f < 3; f++) {
                    uint32_t o = hw[offs[f] / 4];
                    if (o && xbox_guest_span(o, 0x80u)) {
                        const uint32_t *ow = (const uint32_t *)(mm + o);
                        fprintf(stderr, "[ADXSTALL]  +%02X -> %08X:", offs[f], o);
                        for (i = 0; i < 32; i++) fprintf(stderr, " %08X", ow[i]);
                        fprintf(stderr, "\n");
                    }
                } }
              { uint32_t fs = 0x00273780u; const uint8_t *f = mm + fs;
                fprintf(stderr, "[ADXSTALL]  cvfs %08X: inuse %u state %u off %u bytes %u pend %u inflight %u\n",
                        fs, f[0], f[1], *(const uint32_t *)(f + 0x140), *(const uint32_t *)(f + 0x144),
                        *(const uint32_t *)(f + 0x148), *(const uint32_t *)(f + 0x14c)); }
              /* CRI's Xbox file layer formats its last error here (wxCi*). */
              fprintf(stderr, "[ADXSTALL]  wxci last error: '%.160s'\n", (const char *)(mm + 0x00273640u));
              fflush(stderr);
          }
      } }
    sub_0013D300_gen();
}

/* ---- sub_00011070: scene-graph walk -- validate node pointers first, so
 * the holder of a corrupted link is named before the walk dereferences it. */
extern void sub_00011070_gen(void);
static int jsrf_node_ok(uint32_t p) { return xbox_guest_span(p, 0x34u) && (p & 3) == 0; }
static void jsrf_check_tree(uint32_t node, int depth, uint32_t holder, const char *field)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    int guard = 0;
    while (node) {
        if (!jsrf_node_ok(node)) {
            fprintf(stderr, "[TREE] bad node %08X held at %08X (%s) depth %d -- guest stack:\n", node, holder, field, depth);
            { const uint32_t *sp = (const uint32_t *)(m + g_esp);
              for (int i = 0; i < 200; i++)
                  if (sp[i] > 0x11000 && sp[i] < 0x1C3F60) fprintf(stderr, "    [esp+%03X] %08X\n", i*4, sp[i]); }
            fflush(stderr);
            abort();
        }
        if (depth < 64 && *(uint32_t *)(m + node + 0x28))
            jsrf_check_tree(*(uint32_t *)(m + node + 0x28), depth + 1, node + 0x28, "child");
        holder = node + 0x30; field = "sibling";
        node = *(uint32_t *)(m + node + 0x30);
        if (++guard > 100000) break;
    }
}
/* JSRF_TASK_DUMP="t1,t2,..." (test only): at each time, one [TASK] line per
 * node of the task tree the frame walks -- depth, address, vtable, its update
 * and draw entries, and the words at +4 (flags: bit 31 set = not updated),
 * +8 and +0xC -- so two runs can be set side by side to see which tasks one
 * of them has switched off. */
static double pad_now(void);
static void jsrf_dump_tree(uint32_t node, int depth)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    int guard = 0;
    while (node && jsrf_node_ok(node) && guard++ < 4000) {
        const uint32_t *w = (const uint32_t *)(m + node);
        uint32_t vt = w[0], upd = 0, drw = 0;
        if (jsrf_node_ok(vt)) { upd = *(uint32_t *)(m + vt + 4); drw = *(uint32_t *)(m + vt + 0xC); }
        fprintf(stderr, "[TASK] %*s%08X vt %08X upd %08X drw %08X f4 %08X f8 %08X fC %08X f10 %08X f14 %08X f18 %08X f1C %08X f20 %08X f24 %08X\n",
                depth * 2, "", node, vt, upd, drw, w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9]);
        if (depth < 32 && w[0x28 / 4]) jsrf_dump_tree(w[0x28 / 4], depth + 1);
        node = w[0x30 / 4];
    }
}
void sub_00011070(void)
{
    static int check = -1, depth;
    static double dump_t[16]; static int ndump = -1, idump;
    if (check < 0) {
        const char *e = getenv("JSRF_TASK_DUMP");
        check = getenv("JSRF_TREE_CHECK") ? 1 : 0;
        ndump = 0;
        while (e && *e && ndump < 16) {
            char *end; double v = strtod(e, &end);
            if (end == e) break;
            dump_t[ndump++] = v;
            e = (*end == ',') ? end + 1 : end;
        }
    }
    if (check && g_ecx) jsrf_check_tree(g_ecx, 0, 0, "root");
    if (depth == 0 && idump < ndump && g_ecx && pad_now() >= dump_t[idump]) {
        idump++;
        fprintf(stderr, "[TASK] ---- t=%.1f root %08X ----\n", pad_now(), g_ecx);
        jsrf_dump_tree(g_ecx, 0);
        fflush(stderr);
    }
    depth++;
    sub_00011070_gen();
    depth--;
}

/* ---- sub_000128C0: game-manager object table lookup -- flag garbage slots */
extern void sub_000128C0_gen(void);
void sub_000128C0(void)
{
    uint32_t idx = GARG(1), gm = g_ecx;
    sub_000128C0_gen();
    if (g_eax && !jsrf_node_ok(g_eax) && getenv("JSRF_TREE_CHECK")) {
        uint8_t *m = (uint8_t *)g_xbox_mem_offset;
        fprintf(stderr, "[OBJTAB] slot %d at %08X holds garbage %08X (gm=%08X) -- guest stack:\n",
                (int)idx, gm + 0x98 + idx * 4, g_eax, gm);
        const uint32_t *sp = (const uint32_t *)(m + g_esp);
        for (int i = 0; i < 200; i++)
            if (sp[i] > 0x11000 && sp[i] < 0x1C3F60) fprintf(stderr, "    [esp+%03X] %08X\n", i*4, sp[i]);
        fflush(stderr);
        abort();
    }
}

/* ---- corruption hunt: poll the sound manager's buffer-pointer array on every
 * traced function entry (JSRF_WATCH_SNDMGR=<va of manager>)
 *
 * The hook below is on the entry of every recompiled function, so the runtime
 * only calls it when something has asked for it -- see RECOMP_TRACE_ENTER.
 * These three switches are what "asked for it" means here, and the
 * constructor tells the runtime so before the first guest function runs. */
__attribute__((constructor))
static void jsrf_hook_switch(void)
{
    extern void recomp_trace_enable_hooks(void);
    if (getenv("JSRF_WATCH_SNDMGR") || getenv("JSRF_DEEP_ESP")
     || getenv("JSRF_BONE_CHECK") || getenv("JSRF_CRI_CALLS")
     || getenv("JSRF_ROBO_LOG"))
        recomp_trace_enable_hooks();
}

/* JSRF_CRI_CALLS=1 (test only): which functions of the CRI library
 * (0x138000-0x145000) the game calls, and from where. Every 10 s, the pairs
 * called since the last report, with counts. */
static double pad_now(void);
static void cri_census(uint32_t va)
{
    static int on = -1;
    static struct { uint32_t va, ra; unsigned n, shown; } tab[768];
    static int ntab; static double next;
    uint32_t ra; int i;
    if (on < 0) on = getenv("JSRF_CRI_CALLS") ? 1 : 0;
    if (!on || va < 0x00138000u || va >= 0x00145000u) return;
    ra = *(uint32_t *)((uint8_t *)g_xbox_mem_offset + g_esp);
    if (ra >= 0x00138000u && ra < 0x00145000u) return;
    for (i = 0; i < ntab; i++) if (tab[i].va == va && tab[i].ra == ra) { tab[i].n++; break; }
    if (i == ntab && ntab < 768) { tab[i].va = va; tab[i].ra = ra; tab[i].n = 1; tab[i].shown = 0; ntab++; }
    if (pad_now() >= next) {
        next = pad_now() + 10.0;
        fprintf(stderr, "[CRI] t=%.1f calls since the last report:\n", pad_now());
        for (i = 0; i < ntab; i++)
            if (tab[i].n != tab[i].shown) {
                fprintf(stderr, "[CRI]   sub_%08X <- %08X x%u\n", tab[i].va, tab[i].ra, tab[i].n - tab[i].shown);
                tab[i].shown = tab[i].n;
            }
        fflush(stderr);
    }
}

/* JSRF_ROBO_LOG=<seconds> (test only): the Rokkaku robots built on
 * Media/Enemy/Robo. Enemy type 27 (made by sub_000ECF50; per-frame update
 * sub_000ECDB0, state at +0x128) is the Terror Drone of the Urban Battle at
 * the future site of the Expo Stadium; type 12 (made by sub_000EAC20; its
 * brain's update is sub_000EA6A0, state at +8) is the other robot. One line
 * per robot whenever its state changes, every that many seconds otherwise,
 * and every few frames while it attacks (states 2 and 3); with the player's
 * position, the robot's grind rails (its component at +0xBC keeps their
 * handles in the rail table at 0x0022FCE8, see sub_000179B0; each rail's
 * bounds at +0x10/+0x1C, its points at +4, how many at +0x28) and its four
 * graffiti spots (+0x174, 16 bytes each). One line too for each enemy a
 * mission creates (sub_000C0B30), with its type.
 * JSRF_ROBO_RIDE=<seconds>[:<rail>[:<point>]][,...] (with the log): at each
 * of those times (up to 8), put the player 40 units above a point of that
 * rail of the drone (rail 0 by default; the point by its index, or -1 for
 * the lowest, the default, -2 for the highest) -- to see whether landing on
 * it starts a grind -- and log the player's position every 0.2 s for 5 s
 * after. */
static float s_player_pos[3];
/* The live player object's guest address, cached here by the camera
 * wrap for the achievements wiring (ach_probe.c / ach_runtime.c,
 * included at the end of this file) and read by the robo and spray
 * diagnostics below. Its writers (the camera wrap's ach_player_set,
 * the stage-load invalidate, the kernel free hook) and its readers
 * (the 1 Hz tick, the probe) mostly run under the one guest lock --
 * the exception is the stage-load invalidate, which stage_note runs
 * from the file-open hook while the dispatcher has the guest lock
 * dropped (review 3). So the ach wiring goes through __atomic loads
 * and stores, each reader works from the one value it loads, and
 * xbox_guest_readable is the backstop behind the pointer: no reader
 * can catch it half-dropped, and a clear lost to a racing set still
 * cannot be read on a dead page (row 1039). */
static uint32_t s_player_va;
static uint32_t robo_rail(const uint8_t *m, uint32_t h)
{
    uint32_t p;
    int guard;
    if (h == 0xFFFFFFFFu) return 0;
    p = *(const uint32_t *)(m + 0x0022FCE8u + 0x890u + (h & 0xFFu) * 4u);
    for (guard = 0; xbox_guest_span(p, 0x98u) && guard < 256; guard++) {
        if (*(const uint32_t *)(m + p + 0x38) == h) return p;
        p = *(const uint32_t *)(m + p + 0x94);
    }
    return 0;
}
static void jsrf_robo_log(uint32_t va)
{
    static double period = -1, ride_t[8], ride_until = -1, ride_next;
    static int ride_rail[8], ride_pt[8], ride_n, ride_cur;
    static struct { uint32_t obj, state, calls; double next; } r[16];
    const uint8_t *m;
    const uint32_t *w;
    const float *f;
    const uint32_t *cw;
    const float *cf;
    uint32_t obj, st, comp;
    int i, k, fine, t27, nrails;
    double now;
    if (va != 0x000ECDB0u && va != 0x000EA6A0u && va != 0x000C0B30u) return;
    if (period < 0) {
        const char *e = getenv("JSRF_ROBO_LOG");
        period = e ? atof(e) : 0;
        e = getenv("JSRF_ROBO_RIDE");
        while (e && *e && ride_n < 8) {
            char *x;
            ride_t[ride_n] = strtod(e, &x);
            if (x == e) break;
            ride_rail[ride_n] = *x == ':' ? (int)strtol(x + 1, &x, 10) : 0;
            ride_pt[ride_n] = *x == ':' ? (int)strtol(x + 1, &x, 10) : -1;
            ride_n++;
            e = *x == ',' ? x + 1 : x;
        }
    }
    if (period <= 0) return;
    m = (const uint8_t *)g_xbox_mem_offset;
    now = pad_now();
    if (va == 0x000C0B30u) {
        uint32_t desc = GARG(2);
        fprintf(stderr, "[ROBO] t=%.1f enemy created: type %d (args %08X %08X)\n", now,
                xbox_guest_span(desc, 4) ? (int)*(const uint32_t *)(m + desc) : -1,
                GARG(1), desc);
        fflush(stderr);
        return;
    }
    obj = g_ecx;
    if (!xbox_guest_span(obj, 0x15Cu)) return;
    w = (const uint32_t *)(m + obj);
    f = (const float *)(m + obj);
    st = va == 0x000ECDB0u ? w[0x128 / 4] : w[0x8 / 4];
    for (i = 0; i < 16 && r[i].obj && r[i].obj != obj; i++)
        ;
    if (i == 16) return;
    if (!r[i].obj) { r[i].obj = obj; r[i].state = 0xFFFFFFFFu; r[i].next = 0; r[i].calls = 0; }
    r[i].calls++;
    t27 = va == 0x000ECDB0u;
    comp = obj + (t27 ? 0xBCu : 0x30u);       /* the rails-and-spots component, sub_000EB830 */
    nrails = t27 ? 2 : 5;
    cw = (const uint32_t *)(m + comp);
    cf = (const float *)(m + comp);
    uint32_t player_va = __atomic_load_n(&s_player_va, __ATOMIC_ACQUIRE);
    if (ride_cur < ride_n && now >= ride_t[ride_cur] && player_va
        && xbox_guest_readable(player_va, ACHP_PLAYER_SPAN)) {   /* row 1039: readable, not just in range (was row 1026 check 3's span check) */
        int rr = ride_rail[ride_cur], rp = ride_pt[ride_cur];
        uint32_t rl = rr >= 0 && rr < nrails ? robo_rail(m, cw[1 + rr]) : 0;
        ride_cur++;
        if (rl) {
            uint32_t pts = *(const uint32_t *)(m + rl + 4), n = *(const uint32_t *)(m + rl + 0x28), lo = 0;
            if (n && n < 64 && xbox_guest_span(pts, n * 24u)) {
                const float *P = (const float *)(m + pts);
                float *pl = (float *)((uint8_t *)g_xbox_mem_offset + player_va + 0xCA4);
                if (rp >= 0) lo = (uint32_t)(rp < (int)n ? rp : (int)n - 1);
                else
                    for (k = 1; k < (int)n; k++)
                        if (rp == -2 ? P[k * 6 + 1] > P[lo * 6 + 1] : P[k * 6 + 1] < P[lo * 6 + 1]) lo = (uint32_t)k;
                fprintf(stderr, "[ROBO] t=%.1f ride: player (%.1f %.1f %.1f) -> 40 above point %u of rail %d"
                        " (%.1f %.1f %.1f) of the type-%d robot\n", now, pl[0], pl[1], pl[2], lo, rr,
                        P[lo * 6], P[lo * 6 + 1], P[lo * 6 + 2], t27 ? 27 : 12);
                pl[0] = P[lo * 6]; pl[1] = P[lo * 6 + 1] + 40.0f; pl[2] = P[lo * 6 + 2];
                ride_until = now + 5.0; ride_next = now;
            }
        } else
            fprintf(stderr, "[ROBO] t=%.1f ride: the robot has no rail %d\n", now, rr);
    }
    if (now < ride_until && now >= ride_next) {
        fprintf(stderr, "[ROBO] t=%.2f riding? player at (%.1f %.1f %.1f)\n", now,
                s_player_pos[0], s_player_pos[1], s_player_pos[2]);
        ride_next = now + 0.2;
    }
    fine = t27 && (st == 2 || st == 3) && r[i].calls % 6 == 0;
    if (st == r[i].state && now < r[i].next && !fine) return;
    if (t27)
        fprintf(stderr, "[ROBO] t=%.2f type27 %08X state %u%s count %u idx %u shot %u flags %08X"
                " motion %08X@%.2f %08X@%.2f at (%.1f %.1f %.1f) ground %.1f dist %.1f player (%.1f %.1f %.1f)\n",
                now, obj, st, st != r[i].state ? " (new)" : "", w[0x12C / 4], w[0x134 / 4],
                w[0x138 / 4], w[0x90 / 4], w[0x148 / 4], f[0x154 / 4], w[0x14C / 4], f[0x158 / 4],
                f[0x48 / 4], f[0x4C / 4], f[0x50 / 4], f[0x88 / 4], f[0x74 / 4],
                s_player_pos[0], s_player_pos[1], s_player_pos[2]);
    else {
        uint32_t ent = w[4 / 4];
        const float *ef = xbox_guest_span(ent, 0xA8u) ? (const float *)(m + ent + 0x44) : 0;
        fprintf(stderr, "[ROBO] t=%.1f type12 %08X state %u%s +10 %08X +144 %08X at (%.1f %.1f %.1f) ground %.1f"
                " entity %08X at (%.1f %.1f %.1f) flags %08X player (%.1f %.1f %.1f)\n", now, obj, st,
                st != r[i].state ? " (new)" : "", w[0x10 / 4], w[0x144 / 4], f[0x14 / 4], f[0x18 / 4],
                f[0x1C / 4], f[0x2C / 4], ent, ef ? ef[0] : 0.0f, ef ? ef[1] : 0.0f, ef ? ef[2] : 0.0f,
                ef ? *(const uint32_t *)(m + ent + 0xA4) : 0u, s_player_pos[0], s_player_pos[1], s_player_pos[2]);
    }
    if (now >= r[i].next) {
        for (k = 0; k < nrails; k++) {
            uint32_t h = cw[1 + k], rl = robo_rail(m, h);
            if (!rl) { fprintf(stderr, "[ROBO]   rail %d: handle %08X, none\n", k, h); continue; }
            {
                const float *R = (const float *)(m + rl);
                fprintf(stderr, "[ROBO]   rail %d: handle %08X, %u points, (%.1f %.1f %.1f) .. (%.1f %.1f %.1f)\n",
                        k, h, *(const uint32_t *)(m + rl + 0x28), R[0x10 / 4], R[0x14 / 4], R[0x18 / 4],
                        R[0x1C / 4], R[0x20 / 4], R[0x24 / 4]);
            }
        }
        fprintf(stderr, "[ROBO]   graffiti: handles %08X %08X %08X %08X progress %.2f %.2f %.2f %.2f\n",
                cw[0x3C / 4], cw[0x40 / 4], cw[0x44 / 4], cw[0x48 / 4], cf[0x4C / 4], cf[0x50 / 4],
                cf[0x54 / 4], cf[0x58 / 4]);
    }
    fflush(stderr);
    if (st != r[i].state || now >= r[i].next) r[i].next = now + period;
    r[i].state = st;
}

void recomp_trace_user_hook(const char *name, uint32_t va)
{
    cri_census(va);
    jsrf_robo_log(va);
    static int init = -1; static uint32_t mgr; static const char *last_name; static uint32_t last_va;
    if (init < 0) { const char *e = getenv("JSRF_WATCH_SNDMGR"); mgr = e ? (uint32_t)strtoul(e, 0, 0) : 0; init = 1; }
    if (mgr) {
        uint8_t *m = (uint8_t *)g_xbox_mem_offset;
        uint32_t n = *(uint32_t *)(m + mgr + 0x3f18);
        if (n < 64) {
            for (uint32_t i = 0; i < n; i++) {
                uint32_t p = *(uint32_t *)(m + mgr + 0x3f1c + i * 4);
                if (p && !jsrf_node_ok(p)) {
                    fprintf(stderr, "[SNDWATCH] entry %u = %08X (n=%u) seen entering %s; previous entry was %s (0x%08X)\n",
                            i, p, n, name, last_name ? last_name : "?", last_va);
                    { const uint32_t *sp = (const uint32_t *)(m + g_esp);
                      for (int k = 0; k < 120; k++)
                          if (sp[k] > 0x11000 && sp[k] < 0x1C3F60) fprintf(stderr, "    [esp+%03X] %08X\n", k*4, sp[k]); }
                    fflush(stderr); abort();
                }
            }
        }
    }
    last_name = name; last_va = va;
    /* Deep-stack snapshot: the first time the main thread's esp goes below
     * JSRF_DEEP_ESP, print who is on the stack. */
    {
        static int init3 = -1; static uint32_t limit; static int done;
        extern uint32_t xbox_current_thread_stack_top(void);
        if (init3 < 0) { const char *e = getenv("JSRF_DEEP_ESP"); limit = e ? (uint32_t)strtoul(e, 0, 0) : 0; init3 = 1; }
        if (limit && !done && g_esp < limit && xbox_current_thread_stack_top() == 0) {
            uint8_t *m = (uint8_t *)g_xbox_mem_offset;
            done = 1;
            fprintf(stderr, "[DEEP] esp=%08X entering %s -- guest stack code refs (sparse):\n", g_esp, name);
            const uint32_t *sp = (const uint32_t *)(m + g_esp);
            int shown = 0;
            for (uint32_t i = 0; i < (0x00F80000 - g_esp) / 4 && shown < 400; i++)
                if (sp[i] > 0x11000 && sp[i] < 0x1C3F60) { fprintf(stderr, "    [esp+%06X] %08X\n", i*4, sp[i]); shown++; }
            fflush(stderr);
        }
    }
    /* JSRF_BONE_CHECK: the node hierarchy sub_00048190 is about to measure.
     *
     * It counts the tree at arg3 by walking child (+0x60) and sibling (+0x64),
     * multiplies by 0x6c and allocates that. A corrupt link therefore shows up
     * as a 3 GB allocation and a wild pointer several frames later, with
     * nothing left to say which node was bad. Walk it here, where the tree is
     * still intact enough to name the offender.
     */
    if (va == 0x00048190) {
        static int on = -1; static int shown;
        if (on < 0) on = getenv("JSRF_BONE_CHECK") ? 1 : 0;
        if (on) {
            uint8_t *m = (uint8_t *)g_xbox_mem_offset;
            uint32_t root = GARG(3), stack[512]; int sp = 0; long n = 0; int bad = 0;
            uint32_t node = root;
            if (shown < 8) {
                fprintf(stderr, "[BONE] sub_00048190 this=%08X a1=%08X a2=%08X a3=%08X from=%08X\n"
                        "       D3D globals: 251d64=%08X 251d68=%08X 251d6c=%08X 251d70=%08X 251d74=%08X 251d78=%08X\n",
                        g_ecx, GARG(1), GARG(2), GARG(3), GARG(0),
                        *(uint32_t *)(m + 0x251d64), *(uint32_t *)(m + 0x251d68),
                        *(uint32_t *)(m + 0x251d6c), *(uint32_t *)(m + 0x251d70),
                        *(uint32_t *)(m + 0x251d74), *(uint32_t *)(m + 0x251d78));
                { uint32_t dev = *(uint32_t *)(m + 0x251d6c);
                  uint32_t vt = dev ? *(uint32_t *)(m + dev) : 0;
                  fprintf(stderr, "       device %08X vtable=%08X  [0x00]=%08X [0xf4]=%08X [0x148]=%08X\n",
                          dev, vt,
                          vt ? *(uint32_t *)(m + vt) : 0,
                          vt ? *(uint32_t *)(m + vt + 0xf4) : 0,
                          vt ? *(uint32_t *)(m + vt + 0x148) : 0); }
                shown++;
            }
            while (node || sp) {
                if (!node) { node = stack[--sp]; continue; }
                if (!jsrf_node_ok(node) || ++n > 200000) { bad = 1; break; }
                { uint32_t c = *(uint32_t *)(m + node + 0x60);
                  if (c && sp < 512) stack[sp++] = c; }
                node = *(uint32_t *)(m + node + 0x64);
            }
            if (bad) {
                fprintf(stderr, "[BONE] tree at %08X is corrupt after %ld nodes"
                        " (stopped at %08X, depth %d)\n", root, n, node, sp);
                for (uint32_t p = root; p && p < root + 0x300; p += 0x80) {
                    fprintf(stderr, "  node %08X:", p);
                    for (int k = 0; k < 8; k++)
                        fprintf(stderr, " %08X", *(uint32_t *)(m + p + 0x60 - 0x20 + k * 4));
                    fprintf(stderr, "  (that is +40..+5C, then +60 child=%08X sib=%08X)\n",
                            *(uint32_t *)(m + p + 0x60), *(uint32_t *)(m + p + 0x64));
                }
                fflush(stderr);
            }
        }
    }
    /* JSRF_SHADOW=<esp limit>: keep a shadow call stack of the main thread
     * (entry esp per traced function) and print the live chain, with the
     * stack each frame owns, the first time esp drops below the limit. */
    {
        static int init4 = -1; static uint32_t limit; static int done;
        static struct { const char *name; uint32_t va, esp; } sh[8192]; static int top;
        extern uint32_t xbox_current_thread_stack_top(void);
        if (init4 < 0) { const char *e = getenv("JSRF_SHADOW"); limit = e ? (uint32_t)strtoul(e, 0, 0) : 0; init4 = 1; }
        static struct { const char *name; uint32_t esp, ret; } ring[64]; static unsigned rn;
        if (limit && !done && xbox_current_thread_stack_top() == 0) {
            ring[rn & 63].name = name; ring[rn & 63].esp = g_esp; ring[rn & 63].ret = *(uint32_t *)((uint8_t *)g_xbox_mem_offset + g_esp); rn++;
            { static uint32_t last_e, last_r; static int nn;
              if (va == 0x00080BD0) {
                  uint32_t r = ring[(rn - 1) & 63].ret;
                  if (last_e && last_e - g_esp == 64 && nn++ < 6)
                      fprintf(stderr, "[SH64] sub_00080BD0 esp=%08X ret=%08X (prev esp=%08X ret=%08X) prev-entry=%s ecx=%08X\n", g_esp, r, last_e, last_r, ring[(rn - 2) & 63].name, g_ecx);
                  last_e = g_esp; last_r = r;
              } }
            while (top > 0 && sh[top - 1].esp <= g_esp) top--;
            if (top < 8192) { sh[top].name = name; sh[top].va = va; sh[top].esp = g_esp; top++; }
            if (g_esp < limit) {
                done = 1;
                fprintf(stderr, "[SHADOW] esp=%08X depth=%d entering %s\n", g_esp, top, name);
                for (unsigned i = 0; i < 64 && i < rn; i++) { unsigned k = (rn - 64 + i) & 63; fprintf(stderr, "    ring %s esp=%08X ret=%08X\n", ring[k].name, ring[k].esp, ring[k].ret); }
                for (int i = top - 1; i >= 0 && i >= top - 400; i--)
                    fprintf(stderr, "    #%-4d %s (0x%08X) esp=%08X frame=%u\n", top - 1 - i, sh[i].name, sh[i].va, sh[i].esp,
                            i > 0 ? sh[i - 1].esp - sh[i].esp : 0);
                fflush(stderr);
            }
        }
    }
    /* JSRF_ESP_WATCH=<va>: print the guest esp at every entry to that function
     * (main thread only), to see whether the frame loop leaks stack. */
    {
        static int init2 = -1; static uint32_t wva; static uint32_t last_esp; static int n;
        extern uint32_t xbox_current_thread_stack_top(void);
        if (init2 < 0) { const char *e = getenv("JSRF_ESP_WATCH"); wva = e ? (uint32_t)strtoul(e, 0, 0) : 0; init2 = 1; }
        if (wva && va == wva && xbox_current_thread_stack_top() == 0) {
            if (g_esp != last_esp && n++ < 400) { fprintf(stderr, "[ESPW] %s esp=%08X (%+d)\n", name, g_esp, (int)(g_esp - last_esp)); fflush(stderr); }
            last_esp = g_esp;
        }
    }
}

/* ---- ADX decoders: report the output buffer they are about to write */
static void jsrf_adx_dec_report(const char *who)
{
    static int n;
    uint32_t h = GARG(1);
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    if (!h || n++ >= 12) return;
    fprintf(stderr, "[ADXDEC] %s h=%08X state=%u outbuf[0x64]=%08X [0x68]=%d [0x6c]=%d [0x54]=%d [0x50]=%08X [0x88]=%08X [0x8c]=%08X\n",
            who, h, *(uint32_t *)(m + h + 4), *(uint32_t *)(m + h + 0x64), *(int32_t *)(m + h + 0x68),
            *(int32_t *)(m + h + 0x6c), *(int32_t *)(m + h + 0x54), *(uint32_t *)(m + h + 0x50),
            *(uint32_t *)(m + h + 0x88), *(uint32_t *)(m + h + 0x8c));
    fflush(stderr);
}
extern void sub_00143EB0_gen(void);
void sub_00143EB0(void) { jsrf_adx_dec_report("stereo"); sub_00143EB0_gen(); }
extern void sub_00143FD0_gen(void);
void sub_00143FD0(void) { jsrf_adx_dec_report("mono"); sub_00143FD0_gen(); }

/* ---- sub_00144F60: ADX block decode core -- print args (out pointers) */
extern void sub_00144F60_gen(void);
void sub_00144F60(void)
{
    static int n;
    uint32_t a3 = GARG(3), a5 = GARG(5);
    int in_data = (a3 >= 0x1EB760 && a3 < 0x27E074) || (a5 >= 0x1EB760 && a5 < 0x27E074);
    if (n++ < 6 || in_data) {
        fprintf(stderr, "[ADXCORE] src=%08X a2=%08X outL=%08X a4=%08X outR=%08X a6=%08X a7=%08X a8=%08X esp=%08X%s\n",
                GARG(1), GARG(2), a3, GARG(4), a5, GARG(6), GARG(7), GARG(8), g_esp, in_data ? "  <-- .data!" : "");
        if (in_data) {
            uint8_t *m = (uint8_t *)g_xbox_mem_offset;
            const uint32_t *sp = (const uint32_t *)(m + g_esp);
            for (int i = 0; i < 120; i++)
                if (sp[i] > 0x11000 && sp[i] < 0x1C3F60) fprintf(stderr, "    [esp+%03X] %08X\n", i*4, sp[i]);
            fflush(stderr); abort();
        }
    }
    /*
     * JSRF_ADX_DUMP=<prefix>: the encoded blocks this call is given and the
     * PCM it produces from them, for the first few calls.
     *
     * The title's own ADX decoder is recompiled x86, and whether it decodes
     * correctly is the one question that separates "the emulated APU plays
     * the music wrongly" from "the music never was the music". Its arguments
     * already name the answer: a7 and a8 are 0x1CA6 and 0xF32D, which are
     * 7334 and -3283 -- exactly the predictor coefficients CRI's formula
     * gives for a 44.1 kHz stream with a 500 Hz highpass. So the same blocks
     * can be decoded here and compared sample for sample.
     *
     * src advances 0x510 = 1296 bytes a call: 72 blocks of 18 bytes, which
     * for a stereo stream is 36 per channel, 1152 samples each.
     */
    /*
     * JSRF_ADX_RATE=1: how fast the title is decoding, against how fast the
     * APU is consuming.
     *
     * The voice plays a 16384-sample ring that the title refills as it goes,
     * and the music comes out as correct fragments in the wrong order: 100 ms
     * of our output matches a reference decode at 0.998, 250 ms at 0.94, a
     * second at 0.35. Fragments that good cannot be a decode fault; an order
     * that bad is a producer and a consumer running at different speeds.
     *
     * Count the samples, not the calls. The first version of this multiplied
     * calls by 1152 because the first few calls carried 72 blocks, and read
     * 59 calls a second as 68,000 samples a second -- a 1.5x over-supply that
     * would have been a second bug to chase. The block count is an argument;
     * a caller topping up a ring passes whatever will fit, so it varies by
     * design. GARG(2) is that count, two blocks (one per channel) giving 32
     * samples.
     */
    { static int on = -1; static int calls; static long long samples;
      static long long blocks; static uint64_t last_ms;
      if (on < 0) on = getenv("JSRF_ADX_RATE") ? 1 : 0;
      if (on) {
          struct timespec ts; uint64_t now;
          uint32_t cnt = GARG(2);
          clock_gettime(CLOCK_MONOTONIC, &ts);
          now = (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
          calls++; blocks += cnt; samples += (long long)(cnt / 2u) * 32;
          if (!last_ms) last_ms = now;
          if (now - last_ms >= 1000) {
              fprintf(stderr, "[ADXRATE] %d decode calls/s, %lld blocks "
                      "(%.1f per call) = %lld samples/s (44100 wanted)\n",
                      calls, blocks, calls ? (double)blocks / calls : 0.0,
                      samples);
              fflush(stderr);
              calls = 0; blocks = 0; samples = 0; last_ms = now;
          }
      } }

    { static int init, n; static const char *pfx;
      if (!init) { init = 1; pfx = getenv("JSRF_ADX_DUMP"); }
      if (pfx && n < 4) {
          uint8_t *m = (uint8_t *)g_xbox_mem_offset;
          uint32_t src = GARG(1), cnt = GARG(2), outL = GARG(3), outR = GARG(5);
          char nm[256]; FILE *f;
          uint32_t src_bytes = cnt * 18u;
          uint32_t out_samples = (cnt / 2u) * 32u;
          sub_00144F60_gen();                      /* decode first */
          snprintf(nm, sizeof nm, "%s_%d_src.bin", pfx, n);
          f = fopen(nm, "wb");
          if (f) { fwrite(m + src, 1, src_bytes, f); fclose(f); }
          snprintf(nm, sizeof nm, "%s_%d_outL.bin", pfx, n);
          f = fopen(nm, "wb");
          if (f) { fwrite(m + outL, 2, out_samples, f); fclose(f); }
          snprintf(nm, sizeof nm, "%s_%d_outR.bin", pfx, n);
          f = fopen(nm, "wb");
          if (f) { fwrite(m + outR, 2, out_samples, f); fclose(f); }
          fprintf(stderr, "[ADXDUMP] call %d: %u blocks from %08X -> %u samples "
                  "at %08X/%08X (coefs %d %d)\n", n, cnt, src, out_samples,
                  outL, outR, (int)(int16_t)GARG(7), (int)(int16_t)GARG(8));
          fflush(stderr);
          n++;
          return;
      } }
    sub_00144F60_gen();
}

/* arm the .data write trap when the title music file is opened */
static double pad_now(void);
static unsigned s_game_frames;   /* sound-manager updates: one per game frame */

/* ---- areas ----------------------------------------------------------------
 * Which stage is loaded, so a run's numbers can be read by place. Every stage
 * load opens Media\Stage\StgNN_.bin (the copy cached on Z: first, then the
 * disc's on D:), and a new NN prints one [AREA] line with the wall clock, the
 * game's frame count and the flip count. The renderer's once-a-second frame
 * rate line and the Switch profiler's ten-second reports carry the same tag.
 * Names come from area_display_name below, the table the Deck HUD's
 * location strip uses; a stage it has no name for goes by number. */
uint32_t nv2a_gl_flips(void);
static int s_stage = -1;
int xbox_current_stage(void) { return s_stage; }
/* The 18 stages that are places, by the number in their StgNN_.bin. The
 * numbering is ReJet's finding on the PAL disc (each one confirmed there
 * with its area jump): 00 the garage, 10-13 Shibuya-cho, 20-24 Kogane-cho,
 * 30-34 Benten-cho, in the same order as jsrf_maps.h's free-skate list, and
 * 50-52 the three parks. The owner's run 9 route saw 00, 10, 11, 12 and 30 on
 * this (US) disc under these names; the others are unconfirmed here. The
 * spellings are jsrf_maps.h's, so the strip says what the map jump and
 * district rows say. 34 also holds Pharaoh Park, which the stage number
 * cannot tell apart, so it is named for the district. 08 is a cutscene's
 * set and has no name. */
static const char *area_display_name(int n)
{
    switch (n) {
    case 0:  return "Garage";
    case 10: return "Shibuya Terminal";
    case 11: return "Chuo Street";
    case 12: return "Dogenzaka Hill";
    case 13: return "Hikage Street";
    case 20: return "Rokkaku-dai Heights";
    case 21: return "Tokyo Underground Sewage Facility";
    case 22: return "Kibogaoka Hill";
    case 23: return "Bottom Point of the Sewage Facility";
    case 24: return "Fortified Residential Zone";
    case 30: return "99th Street";
    case 31: return "Sky Dinosaurian Square";
    case 32: return "Rokkaku Expo Stadium";
    case 33: return "Highway Zero";
    case 34: return "Skyscraper District";
    case 50: return "Showa Park";
    case 51: return "Raden Park";
    case 52: return "Tsuzura Park";
    default: return NULL;
    }
}
const char *xbox_stage_name(int n)
{
    const char *nm = area_display_name(n);
    return nm ? nm : "not named yet";
}
/* The Deck HUD's location strip: the stage being played, or -1 outside
 * play (title, loading, menus). Written by the flow step on the game
 * thread, read by the overlay, one int, so no lock. */
static volatile int s_hud_area_stage = -1;
static void hud_area_leave(void) { __atomic_store_n(&s_hud_area_stage, -1, __ATOMIC_RELEASE); }

/* Defined beside s_obj9 below: forgets the menu stage key and the
 * object it was read from (review 3, dbf16aa). */
void stage_key_forget(void);
/* Defined with their state far below: a stage change forgets a
 * put-on FOV's device and the mission manager (review 3, row
 * 1093). */
static void fov_forget(void);
static void mission_mgr_forget(void);

static void stage_note(const char *path)
{
    static const char key[] = "\\Media\\Stage\\Stg";
    const char *p = strstr(path, key);
    int n;
    if (!p) return;
    p += sizeof key - 1;
    if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9' || strcmp(p + 2, "_.bin") != 0)
        return;
    n = (p[0] - '0') * 10 + (p[1] - '0');
    hud_area_leave();     /* a new stage is loading: no place until play starts in it */
    ach_player_invalidate(); /* Achievements: the player object dies with the old stage (row 1014) */
    if (n == s_stage) return;
    stage_key_forget();   /* Review 3 (dbf16aa): object 9 dies with the old stage too */
    fov_forget();         /* Review 3 (row 1093): the FOV device dies with the old stage */
    mission_mgr_forget(); /* Review 3 (row 1093): so does the mission manager */
    fprintf(stderr, "[AREA] t=%.1f Stg%02d (%s), game frame %u, flip %u\n",
            pad_now(), n, xbox_stage_name(n), s_game_frames, (unsigned)nv2a_gl_flips());
    s_stage = n;
}

void xbox_file_open_hook(const char *path)
{
    stage_note(path);
    extern void jsrf_protect_data_arm(void);
    const char *t = getenv("JSRF_PROTECT_AT");
    if (t && strstr(path, t)) jsrf_protect_data_arm();
    /* When each ADX stream is opened, on the wall clock and the game's own
     * frame count: a cutscene timed in frames drifts from its voice track
     * whenever the game runs below 60 fps, and this is how that shows. */
    if (strstr(path, "Z_ADX") && strstr(path, ".adx"))
        fprintf(stderr, "[ADXOPEN] t=%.2f frame %u %s\n", pad_now(), s_game_frames, path);
}

/* ---- sub_0017CAB0: _chkstk -- report absurd frame sizes */
extern void sub_0017CAB0_gen(void);
void sub_0017CAB0(void)
{
    static int n;
    if (g_eax > 0x10000 && n++ < 10) {
        uint8_t *m = (uint8_t *)g_xbox_mem_offset;
        fprintf(stderr, "[CHKSTK] size=0x%X esp=%08X ret=%08X\n", g_eax, g_esp, *(uint32_t *)(m + g_esp));
        const uint32_t *sp = (const uint32_t *)(m + g_esp);
        for (int i = 0; i < 60; i++)
            if (sp[i] > 0x11000 && sp[i] < 0x1C3F60) fprintf(stderr, "    [esp+%03X] %08X\n", i*4, sp[i]);
        fflush(stderr);
    }
    sub_0017CAB0_gen();
}

/* ======================================================================
 * XInput HLE (XPP section)
 *
 * The XDK's pad API sits on a USB stack that talks to the OHCI controllers
 * through MMIO; nothing answers those registers here, so XGetDevices never
 * reported a pad and the title sat on its attract loop for ever. Replace the
 * eight entry points the game calls with direct host input. On the host the
 * pad is whatever xbox_input has (SDL2 here, GameController on Apple);
 * JSRF_PAD_SCRIPT="20 START;26 A;30 A" presses buttons on a schedule for
 * unattended runs (seconds since start, 250 ms per press).
 *
 *   0x001BD5FF  XGetDevices(type)                        stdcall 4
 *   0x001BD621  XGetDeviceChanges(type, &ins, &rem)      stdcall 12
 *   0x001C3BA1  XInputOpen(type, port, slot, polling)    stdcall 16
 *   0x001C3C16  XInputClose(h)                           stdcall 4
 *   0x001C3C22  XInputGetCapabilities(h, caps)           stdcall 8
 *   0x001C3E14  XInputGetState(h, state)                 stdcall 8
 *   0x001C3E85  XInputSetState(h, feedback)              stdcall 8
 *   0x001C3EBD  XInputPoll(h)                            stdcall 4
 * ====================================================================== */
#include "xinput_xbox.h"
#define XPP_TYPE_GAMEPAD 0x001BC860u
#define XPP_HANDLE_BASE  0x58580000u

static struct { double t, dur; uint16_t buttons; uint8_t analog[8];
                int16_t axis[4]; int has_axis; char name[16]; int said; } s_pad_script[64];
static int s_pad_script_n = -1;
static double pad_now(void)
{
    static struct timespec t0; struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (!t0.tv_sec) t0 = t;
    return (t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) / 1e9;
}
static void pad_script_load(void)
{
    const char *s = getenv("JSRF_PAD_SCRIPT");
    s_pad_script_n = 0;
    if (!s) return;
    while (*s && s_pad_script_n < 64) {
        char name[16] = {0}; double t; int k = 0;
        while (*s == ' ' || *s == ';') s++;
        if (!*s) break;
        t = strtod(s, (char **)&s);
        while (*s == ' ') s++;
        while (*s && *s != ';' && *s != ' ' && k < 15) name[k++] = *s++;
        s_pad_script[s_pad_script_n].t = t;
        s_pad_script[s_pad_script_n].dur = 0.25;
        s_pad_script[s_pad_script_n].buttons = 0;
        s_pad_script[s_pad_script_n].said = 0;
        s_pad_script[s_pad_script_n].has_axis = 0;
        memset(s_pad_script[s_pad_script_n].axis, 0, sizeof s_pad_script[0].axis);
        /* "NAME@secs" holds for that long instead of a 250 ms tap. */
        { char *at = strchr(name, '@');
          if (at) { *at = 0; s_pad_script[s_pad_script_n].dur = atof(at + 1); } }
        memcpy(s_pad_script[s_pad_script_n].name, name, sizeof name);
        memset(s_pad_script[s_pad_script_n].analog, 0, 8);
        /* Sticks: LX+ LX- LY+ LY- RX+ RX- RY+ RY-, full deflection, or a
         * percentage after the sign ("LY+60"). Y is up, as on the pad. */
        if ((name[0] == 'L' || name[0] == 'R') && (name[1] == 'X' || name[1] == 'Y')
            && (name[2] == '+' || name[2] == '-')) {
            int ax = (name[0] == 'R' ? 2 : 0) + (name[1] == 'Y' ? 1 : 0);
            int pct = name[3] ? atoi(name + 3) : 100;
            long v;
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            v = (long)pct * 32767 / 100;
            s_pad_script[s_pad_script_n].axis[ax] = (int16_t)(name[2] == '-' ? -v : v);
            s_pad_script[s_pad_script_n].has_axis = 1;
        }
        if (!strcmp(name, "START")) s_pad_script[s_pad_script_n].buttons = XBOX_GAMEPAD_START;
        else if (!strcmp(name, "BACK")) s_pad_script[s_pad_script_n].buttons = XBOX_GAMEPAD_BACK;
        else if (!strcmp(name, "UP")) s_pad_script[s_pad_script_n].buttons = XBOX_GAMEPAD_DPAD_UP;
        else if (!strcmp(name, "DOWN")) s_pad_script[s_pad_script_n].buttons = XBOX_GAMEPAD_DPAD_DOWN;
        else if (!strcmp(name, "LEFT")) s_pad_script[s_pad_script_n].buttons = XBOX_GAMEPAD_DPAD_LEFT;
        else if (!strcmp(name, "RIGHT")) s_pad_script[s_pad_script_n].buttons = XBOX_GAMEPAD_DPAD_RIGHT;
        else if (!strcmp(name, "A")) s_pad_script[s_pad_script_n].analog[XBOX_BUTTON_A] = 255;
        else if (!strcmp(name, "B")) s_pad_script[s_pad_script_n].analog[XBOX_BUTTON_B] = 255;
        else if (!strcmp(name, "X")) s_pad_script[s_pad_script_n].analog[XBOX_BUTTON_X] = 255;
        else if (!strcmp(name, "Y")) s_pad_script[s_pad_script_n].analog[XBOX_BUTTON_Y] = 255;
        else if (!strcmp(name, "LT")) s_pad_script[s_pad_script_n].analog[XBOX_BUTTON_LTRIGGER] = 255;
        else if (!strcmp(name, "RT")) s_pad_script[s_pad_script_n].analog[XBOX_BUTTON_RTRIGGER] = 255;
        s_pad_script_n++;
    }
    fprintf(stderr, "[PAD] script: %d scheduled presses\n", s_pad_script_n);
}
/* ---- autopilot for headless runs: JSRF_AUTOPILOT="t:x,z;t:x,z;...".
 * Waypoints are taken in order. Once a waypoint's time t has come (same
 * clock as JSRF_PAD_SCRIPT), the left stick steers the player toward world
 * (x, z), relative to where the follow camera looks, until the player is
 * within 12 units (or 40 s pass). The stick is recomputed every frame from
 * the camera update (sub_000A5070), so the loop closes through the game's
 * own camera-relative controls. Off unless the variable is set. */
static struct { double t, t_on, t_done; float x, z; int state; char btn[8]; } s_auto[16];  /* 0 waiting, 1 active, 2 done */
static int s_auto_n = -1;
static int16_t s_auto_lx, s_auto_ly;
/* JSRF_TALK_AUTO_A=1: while the follow camera is in talk mode (12), tap A
 * every 2 s to page through the conversation. */
static int s_talk_auto_a = -1;
static double s_talk_auto_a_until = 1e30;
static volatile uint32_t s_cam_mode_now;
static int s_auto_live;
static void auto_load(void)
{
    const char *s = getenv("JSRF_AUTOPILOT");
    s_auto_n = 0;
    if (!s) return;
    while (*s && s_auto_n < 16) {
        double t; float x, z; int used = 0;
        while (*s == ' ' || *s == ';') s++;
        if (!*s) break;
        if (sscanf(s, "%lf:%f,%f%n", &t, &x, &z, &used) != 3 || used <= 0) break;
        s_auto[s_auto_n].t = t; s_auto[s_auto_n].x = x; s_auto[s_auto_n].z = z;
        s_auto[s_auto_n].state = 0; s_auto[s_auto_n].t_on = 0; s_auto[s_auto_n].t_done = 0;
        memset(s_auto[s_auto_n].btn, 0, sizeof s_auto[0].btn);
        s += used;
        /* "t:x,z:RT" -- on arrival, tap that button three times, 1.5 s apart */
        if (*s == ':') {
            int k = 0; s++;
            while (*s && *s != ';' && *s != ' ' && k < 7) s_auto[s_auto_n].btn[k++] = *s++;
        }
        s_auto_n++;
    }
    fprintf(stderr, "[AUTO] %d waypoints\n", s_auto_n);
}
/* JSRF_TELEPORT="t:x,y,z" -- once, at time t, put the player at (x, y, z).
 * Test-only shortcut to a spot the autopilot cannot path to. */
static volatile int s_menu_infinite_cans;
static volatile uint32_t s_menu_teleport_pending;
static volatile uint32_t s_menu_teleport_xyz[3];
static volatile uint32_t s_menu_player_xyz[3];
static volatile int s_menu_player_seen;
static volatile uint32_t s_menu_map_request;
static volatile int s_menu_map_available;

int recomp_map_jump_available(void)
{
    return __atomic_load_n(&s_menu_map_available, __ATOMIC_ACQUIRE);
}

void recomp_map_jump_request(uint32_t mission)
{
    if (mission) __atomic_store_n(&s_menu_map_request, mission, __ATOMIC_RELEASE);
    if (mission) ach_on_map_jump();   /* Achievements: a map jump latches the story-track block */
}

/* Change skater anywhere (skater_swap.h): the menu's row and, where the
 * button map has one, its button. */
int  recomp_skater_change_ready(void)   { return skater_swap_ready(); }
void recomp_skater_change_request(void) { skater_swap_request(); }

/* The phone's list of them, in the order of the game's change page, those
 * you have met and only those; a pick needs none of the game's screens. */
static int skater_nth(int i)
{
    static const signed char page[SKATERS] = { 0, 2, 1, 3, 9, 8, 4, 10, 6, 5, 20, 21, 12, 16, 14, 13, 15, 11, 17, 23, 19, 7, 18, 22 };
    const uint32_t have = skater_swap_have();
    int k;
    for (k = 0; k < SKATERS; k++) if (have >> page[k] & 1u && i-- == 0) return page[k];
    return -1;
}
int recomp_skater_count(void) { int n = 0; while (skater_nth(n) >= 0) n++; return n; }
const char *recomp_skater_name(int i) { return skater_name(skater_nth(i)); }
int recomp_skater_now(void)
{
    const int me = skater_swap_me();
    int i, id;
    for (i = 0; (id = skater_nth(i)) >= 0; i++) if (id == me) return i;
    return -1;
}
void recomp_skater_pick(int i) { skater_swap_to(skater_nth(i)); }
static int s_pad_down;   /* bit n: the pad on port n has a button down, as the game was last told */
static volatile int s_pad_bw;   /* item 39: port 0's Black (bit 0) and White (bit 1) levels, as last told */

/* ---- on-demand BGM: the menu's track pick --------------------------------
 *
 * The Music page's Tracks row latches a BGM *table id* here (the master
 * table at guest 0x1D3878: DJ sets, the licensed songs and the
 * standalones share one id namespace). music_track_step(), inside the
 * flow wrapper below, fires it through the game's own PlayBGM
 * (sub_00116F50) under exactly the map jump's gating, so the guest's
 * bookkeeping (current id at sndmgr+0x9C/+0xB8, the two alternating
 * channels, the fade of the old stream) stays truthful -- unlike the
 * kernel's filename substitution, which the game never hears about.
 * The stored value is id + 1, so id 0 (title.adx) is a legal pick and
 * 0 means "nothing latched". One shot per pick: the consumer exchanges
 * the latch to 0 before it fires. */
static volatile uint32_t s_menu_track_request;

void recomp_music_track_request(uint32_t bgm_id)
{
    __atomic_store_n(&s_menu_track_request, bgm_id + 1u, __ATOMIC_RELEASE);
}

int recomp_music_track_pending(void)
{
    uint32_t v = __atomic_load_n(&s_menu_track_request, __ATOMIC_ACQUIRE);
    return v ? (int)(v - 1u) : -1;
}

/* Take a latched pick back before it fires. Race-safe by the same
 * atomic the consumer uses: it compare-exchanges the latch to 0
 * before firing, so a 0 stored here either lands first (the pick
 * never fires) or after the exchange (the pick is already firing
 * and there is nothing left to cancel). */
void recomp_music_track_cancel(void)
{
    if (recomp_music_track_pending() >= 0)
        fprintf(stderr, "[TRACK] latched pick cancelled from the menu\n");
    __atomic_store_n(&s_menu_track_request, 0u, __ATOMIC_RELEASE);
}

/* The flip phone's Down key: the song playing starts over, or the one
 * before it comes back (music_back.h). music_back_step(), beside the other
 * consumers, takes it. */
static volatile int s_music_back_request;      /* 1 the same again, 2 the one before */
void recomp_music_restart_request(void) { __atomic_store_n(&s_music_back_request, 1, __ATOMIC_RELEASE); }
void recomp_music_back_request(void)    { __atomic_store_n(&s_music_back_request, 2, __ATOMIC_RELEASE); }

/* What the sound manager last landed on, kept by bgm_watch() further
 * down (the [BGM] observer riding the sound manager's own per-frame
 * update): the newest value written to sndmgr+0x9C (PlayBGM's flip
 * path, and the stage dispatcher's direct-PlayStream path) or to
 * sndmgr+0xB8 (PlayBGM's other-channel-ready fast path). Either write
 * means "this id is what the game most recently asked to hear". */
static volatile uint32_t s_bgm_now_id;
static volatile int s_bgm_now_valid;
static uint32_t s_bgm_sndmgr;   /* the sound manager's guest VA, from bgm_watch */

uint32_t recomp_music_now_id(void)
{
    if (!__atomic_load_n(&s_bgm_now_valid, __ATOMIC_ACQUIRE)) return 0xFFFFFFFFu;
    return __atomic_load_n(&s_bgm_now_id, __ATOMIC_ACQUIRE);
}

static volatile uint32_t s_bgm_now_seq;

static void bgm_now_publish(uint32_t id)
{
    __atomic_store_n(&s_bgm_now_id, id, __ATOMIC_RELEASE);
    __atomic_store_n(&s_bgm_now_valid, 1, __ATOMIC_RELEASE);
    __atomic_add_fetch(&s_bgm_now_seq, 1u, __ATOMIC_RELEASE);
}

/* How many times the watcher has published a "now" id. A consumer
 * that fires its own PlayBGM notes the count at fire time; a later
 * publish of a different id is then provably the game moving on, not
 * the watcher still holding the pre-fire value. */
uint32_t recomp_music_now_seq(void)
{
    return __atomic_load_n(&s_bgm_now_seq, __ATOMIC_ACQUIRE);
}

/* ---- on-demand BGM: a user-supplied custom track ---------------------
 *
 * The Music page's Custom Tracks row latches a leaf name here -- a
 * .adx the menu's scan found (and header-validated) in the app dir's
 * custom_tracks folder. music_custom_step(), inside the flow wrapper
 * below, fires it under the track pick's gate, but a custom file has
 * no BGM table id of its own, so the pick rides a carrier: the game's
 * own PlayBGM is called for SET 01A (table id 0x3C) with the kernel's
 * one-shot host redirect armed at the file in this latch. The stream
 * open inside that call is served the user's file; the game's
 * bookkeeping lands on the carrier, which is the honest price of the
 * ride and exactly what HOW MUSIC WORKS in the menu discloses.
 *
 * State: 0 nothing, 1 latched (a newer pick simply replaces the leaf,
 * as with the track latch), 2 fired and sounding. State 2 clears when
 * the [BGM] watcher publishes a different id than the carrier after
 * the fire (the publish count noted at fire time keeps the watcher's
 * pre-fire value from clearing it early). One shot per pick: the
 * consumer claims the latch by compare-exchange before it fires. */
static char s_menu_custom_leaf[96];
static volatile int s_menu_custom_state;
static volatile uint32_t s_menu_custom_seq;

extern void xbox_custom_track_arm(const char *abs_host_path);
extern void xbox_custom_track_disarm(void);
extern void xbox_custom_track_map(const char *abs_host_path);
extern void xbox_custom_track_unmap(void);
extern int  xbox_custom_track_mapped(void);
extern int  xbox_music_mix_override(void);
extern void xbox_music_mix_select(int set);
extern void xbox_now_playing_notify_id(uint32_t id);
extern int  xbox_now_playing_id_replaced(uint32_t id);

/* The Switch card folder the three paths below hang off: the
 * build's SWITCH_BASE when the Switch build defines it (the
 * JSRF_SWITCH_BASE knob in port/CMakeLists.txt), the release
 * folder otherwise. At the default the strings are the ones that
 * were always here. */
#if defined(__SWITCH__) && defined(SWITCH_BASE)
#define RECOMP_SWITCH_BASE SWITCH_BASE
#elif defined(__SWITCH__)
#define RECOMP_SWITCH_BASE "sdmc:/switch/jsrf-encore"
#endif

/* The custom_tracks folder, for the menu's scan (nv2a_dk_menu.c) and
 * the fires below: on the Switch the one beside the game on the card,
 * as always; elsewhere JSRF_CUSTOM_TRACKS when set, else the folder the
 * settings file sits in (JSRF_SETTINGS_FILE: on Android the app's own
 * folder, getExternalFilesDir, where the launcher makes custom_tracks
 * and its README), else custom_tracks beside the working directory.
 * No trailing slash. Worked out once; the environment is the
 * launcher's, set before the engine starts. */
const char *recomp_custom_tracks_dir(void)
{
#if defined(__SWITCH__)
    return RECOMP_SWITCH_BASE "/custom_tracks";
#else
    /* The menu's scan and the game thread's fires can both be first to
     * ask: one writes the path, the other waits the moment that takes
     * (0 nobody yet, 1 being written, 2 ready). */
    static char dir[512];
    static volatile int state;
    int expected = 0;
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) == 2)
        return dir;
    if (__atomic_compare_exchange_n(&state, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        const char *e = getenv("JSRF_CUSTOM_TRACKS"), *f = getenv("JSRF_SETTINGS_FILE");
        const char *slash = f ? strrchr(f, '/') : NULL;
        if (e && *e)
            snprintf(dir, sizeof dir, "%s", e);
        else if (slash)
            snprintf(dir, sizeof dir, "%.*s/custom_tracks", (int)(slash - f), f);
        else
            snprintf(dir, sizeof dir, "custom_tracks");
        __atomic_store_n(&state, 2, __ATOMIC_RELEASE);
    } else {
        while (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != 2) { }
    }
    return dir;
#endif
}

/* The ADD GRAFFITI import folder and its ledger, in the same shape
 * as recomp_custom_tracks_dir above: on the Switch the card folder;
 * elsewhere JSRF_GRAFFITI_IMPORT when set, else the settings file's
 * folder (on Android the app's own folder, where the launcher's
 * picker writes) under mods/graffiti-import. The ledger sits beside
 * the settings file (on the Switch, in the game's card folder): it
 * is the importer's own record, one line per imported container,
 * and it must survive the player tidying the import folder. */
const char *recomp_graffiti_import_dir(void)
{
#if defined(__SWITCH__)
    return RECOMP_SWITCH_BASE "/mods/graffiti-import";
#else
    static char dir[512];
    static volatile int state;
    int expected = 0;
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) == 2)
        return dir;
    if (__atomic_compare_exchange_n(&state, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        const char *e = getenv("JSRF_GRAFFITI_IMPORT"), *f = getenv("JSRF_SETTINGS_FILE");
        const char *slash = f ? strrchr(f, '/') : NULL;
        if (e && *e)
            snprintf(dir, sizeof dir, "%s", e);
        else if (slash)
            snprintf(dir, sizeof dir, "%.*s/mods/graffiti-import", (int)(slash - f), f);
        else
            snprintf(dir, sizeof dir, "mods/graffiti-import");
        __atomic_store_n(&state, 2, __ATOMIC_RELEASE);
    } else {
        while (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != 2) { }
    }
    return dir;
#endif
}

static const char *grfi_ledger_path(void)
{
#if defined(__SWITCH__)
    return RECOMP_SWITCH_BASE "/graffiti_ledger.txt";
#else
    static char dir[512];
    static volatile int state;
    int expected = 0;
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) == 2)
        return dir;
    if (__atomic_compare_exchange_n(&state, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        const char *e = getenv("JSRF_GRAFFITI_LEDGER"), *f = getenv("JSRF_SETTINGS_FILE");
        const char *slash = f ? strrchr(f, '/') : NULL;
        if (e && *e)
            snprintf(dir, sizeof dir, "%s", e);
        else if (slash)
            snprintf(dir, sizeof dir, "%.*s/graffiti_ledger.txt", (int)(slash - f), f);
        else
            snprintf(dir, sizeof dir, "graffiti_ledger.txt");
        __atomic_store_n(&state, 2, __ATOMIC_RELEASE);
    } else {
        while (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != 2) { }
    }
    return dir;
#endif
}

void recomp_custom_track_request(const char *leaf)
{
    if (!leaf) return;
    snprintf(s_menu_custom_leaf, sizeof s_menu_custom_leaf, "%s", leaf);
    __atomic_store_n(&s_menu_custom_state, 1, __ATOMIC_RELEASE);
}

int recomp_custom_track_state(void)
{
    int st = __atomic_load_n(&s_menu_custom_state, __ATOMIC_ACQUIRE);
    if (st == 2) {
        uint32_t now = recomp_music_now_id();
        if (now != 0xFFFFFFFFu && now != 0x3Cu
         && recomp_music_now_seq()
                != __atomic_load_n(&s_menu_custom_seq, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&s_menu_custom_state, 0, __ATOMIC_RELEASE);
            xbox_custom_track_unmap();
            st = 0;
        }
    }
    return st;
}

const char *recomp_custom_track_name(void)
{
    return __atomic_load_n(&s_menu_custom_state, __ATOMIC_ACQUIRE)
        ? s_menu_custom_leaf : NULL;
}

extern int  xbox_custom_track_on_carrier(char *out, size_t n);
extern void xbox_custom_track_label(const char *path, char *artist, size_t an, char *title, size_t tn);
extern void xbox_now_playing_notify_custom(const char *path);

/* The name a custom track shows, as one line: "Title - Artist", the
 * title alone, or the file name when nothing names it. What the Deck's
 * tape reads, so the menu and the tape always say the same. */
void recomp_custom_track_label(const char *leaf, char *out, size_t n)
{
    char path[640], artist[96], title[192];
    if (!out || !n) return;
    out[0] = 0;
    if (!leaf || !*leaf) return;
    snprintf(path, sizeof path, "%s/%s", recomp_custom_tracks_dir(), leaf);
    xbox_custom_track_label(path, artist, sizeof artist, title, sizeof title);
    if (artist[0]) snprintf(out, n, "%s - %s", title, artist);
    else snprintf(out, n, "%s", title);
}

/* The custom track sounding now, whoever started it (a pick or an
 * area's assignment): 1 and its file name while the carrier is the
 * game's current id and was last given a custom file. */
int recomp_custom_track_playing(char *leaf, size_t n)
{
    char path[640];
    const char *slash;
    if (leaf && n) leaf[0] = 0;
    if (recomp_music_now_id() != 0x3Cu) return 0;
    if (!xbox_custom_track_on_carrier(path, sizeof path)) return 0;
    slash = strrchr(path, '/');
    if (leaf && n) snprintf(leaf, n, "%s", slash ? slash + 1 : path);
    return 1;
}

/* A custom track was given a new name on the device. When it is the one
 * playing, the tape takes the new name now instead of at its next start. */
void recomp_custom_track_renamed(const char *leaf)
{
    char now[96], path[640];
    if (!leaf || !recomp_custom_track_playing(now, sizeof now) || strcmp(now, leaf)) return;
    snprintf(path, sizeof path, "%s/%s", recomp_custom_tracks_dir(), leaf);
    xbox_now_playing_notify_custom(path);
}


/* ---- REMOVE CUSTOM TRACK ------------------------------------------
 * The Music page's row picks a track from the scan's list and,
 * after its confirm, calls recomp_track_remove_request(leaf); the
 * request is taken here, in the flow wrapper beside the custom
 * pick it can refuse, never on the menu's own thread. The gate is
 * read there, on the flow thread, where the state it reads is
 * written; the sequence itself (verify, verified backup, dry run,
 * delete) runs on a worker thread, so a removal's filesystem work
 * never stalls play (Review 3: the first version ran the whole
 * sequence -- and a whole-folder backup -- on the game thread).
 * The pure sequence is trkrm_remove_track in track_remove.h;
 * below is its host side. The delete is two host remove() calls
 * on full paths computed from the one leaf -- never a guest
 * delete API: the custom_tracks folder is the player's own, on
 * the host side of every path the kernel knows about. */
#include <pthread.h>      /* the removal sequence's worker thread */

#include "track_remove.h"
#include "track_remove_fs.h"
#include "backup_prune.h"   /* row 1020: the removal backups are pruned */

/* Free space kept for the game's own save after a removal's backup. */
#define TRKRM_SAVE_RESERVE (4ull << 20)

struct trkrm_wiring {
    const char *dir;        /* recomp_custom_tracks_dir() */
    const char *leaf;       /* the requested leaf */
    char dest[1200];        /* the backup folder, once made */
    long adx_size;          /* the verified sizes, for the backup's */
    long txt_size;          /* free-space check (-1: no name file) */
    int gate_ok;            /* the gate, read on the flow thread */
};

/* The gate: the one pick that cannot go is the one in use. A
 * latched pick would fire a file that is no longer there, and the
 * playing one is the carrier's current stream. Anything else is
 * fair game -- an area's assignment keeps its own fallback (the
 * game's music) for as long as the file is gone. */
static int trkrm_gate_wiring(void *vctx)
{
    struct trkrm_wiring *w = (struct trkrm_wiring *)vctx;
    const char *picked = recomp_custom_track_state() != 0
                       ? recomp_custom_track_name() : NULL;
    char sounding[128];
    /* Also the custom track the carrier is sounding now, whoever
     * started it (a District Soundtracks assignment included): its
     * stream holds the file open, and on the Switch an open file
     * will not delete. */
    if (!recomp_custom_track_playing(sounding, sizeof sounding))
        sounding[0] = 0;
    return trkrm_gate_decide(w->leaf, picked,
                             sounding[0] ? sounding : NULL);
}

/* The sequence runs on the worker thread with the gate already
 * read on the flow thread; this is that verdict, carried in. */
static int trkrm_gate_precomputed(void *vctx)
{
    struct trkrm_wiring *w = (struct trkrm_wiring *)vctx;
    return w->gate_ok;
}

static int trkrm_verify_wiring(void *vctx, const char *adx_path,
                               const char *txt_path,
                               long *adx_size, long *txt_size)
{
    struct trkrm_wiring *w = (struct trkrm_wiring *)vctx;
    if (!trkrm_find_exact(w->dir, w->leaf)) return 0;
    if (!trkrm_stat_entry(adx_path, adx_size)) return 0;
    /* txt_path NULL: the name is Studio's titles.txt, which is
     * never this track's name file (track_remove.h's guard). */
    if (!txt_path || !trkrm_stat_entry(txt_path, txt_size))
        *txt_size = -1;
    w->adx_size = *adx_size;
    w->txt_size = *txt_size;
    return 1;
}

/* The backup: the track's own files only -- the track file and
 * its name file -- into save-backups/<stamp>-removetrack under
 * the store's parent (the app's files folder on Android, where
 * S2's and S3's backups live; the game's card folder on the
 * Switch). The stamp is UTC, like save_backup.h's. Review 3:
 * the whole-store copy this replaces could run to hundreds of
 * MB; what is backed up now is exactly what is about to be
 * deleted, and the free space for it is checked before the
 * first byte is copied. */
static int trkrm_backup_wiring(void *vctx)
{
    struct trkrm_wiring *w = (struct trkrm_wiring *)vctx;
    const char *slash = strrchr(w->dir, '/');
    char stamp[32];
    char name_leaf[128];
    const char *name_for_backup = NULL;
    time_t now = time(NULL);
    struct tm tmv;
    int tries;
    if (!slash || slash == w->dir) return 0;
    if (trkrm_name_leaf(w->leaf, name_leaf, sizeof name_leaf) &&
        w->txt_size >= 0 && !trkrm_studio_name(name_leaf))
        name_for_backup = name_leaf;
    {
        /* The copy's size is the two files' verified sizes plus
         * the manifest's slack, plus a reserve: the game's save
         * writer deletes JSRFDATA.SAV before it writes it again,
         * so a backup that only just fits could leave the storage
         * full at the moment the save needs it. 4 MB is far more
         * than the save and its backups take. The check is on the
         * store's parent, the folder the backup lands under. */
        char parent[1200];
        unsigned long long need =
            (unsigned long long)(w->adx_size > 0 ? w->adx_size : 0) +
            (unsigned long long)(w->txt_size > 0 ? w->txt_size : 0) +
            8192 + TRKRM_SAVE_RESERVE;
        snprintf(parent, sizeof parent, "%.*s",
                 (int)(slash - w->dir), w->dir);
        if (!trkrm_space_enough(parent, need)) {
            fprintf(stderr, "[TRACK] remove: backup: the storage "
                            "holding %s has not got %llu free bytes "
                            "for the backup; nothing was deleted\n",
                    parent, need);
            return 0;
        }
    }
#if defined(_WIN32)
    if (gmtime_s(&tmv, &now) != 0) return 0;
#else
    if (!gmtime_r(&now, &tmv)) return 0;
#endif
    if (strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv) == 0)
        return 0;
    w->dest[0] = 0;
    for (tries = 0; tries < 10; tries++) {
        if (tries == 0)
            snprintf(w->dest, sizeof w->dest,
                     "%.*s/save-backups/%s-removetrack",
                     (int)(slash - w->dir), w->dir, stamp);
        else
            snprintf(w->dest, sizeof w->dest,
                     "%.*s/save-backups/%s-removetrack-%d",
                     (int)(slash - w->dir), w->dir, stamp, tries + 1);
        if (!trkrm_path_exists(w->dest)) break;
        w->dest[0] = 0;
    }
    if (!w->dest[0]) return 0;
    if (!trkrm_backup_track(w->dir, w->leaf, name_for_backup,
                            w->dest)) return 0;
    fprintf(stderr, "[TRACK] remove: backup: %s%s%s copied to %s "
                    "and verified\n", w->leaf,
            name_for_backup ? " and " : "",
            name_for_backup ? name_for_backup : "", w->dest);
    /* Row 1020: the -removetrack family keeps its newest 10. The
     * folder just written is protected from its own prune: with
     * the clock behind the older stamps it would sort oldest and
     * be pruned by the pass it triggered (Review 3). */
    {
        char sbroot[1200];
        char pruned[16][BKPR_NAME_MAX];
        const char *base = strrchr(w->dest, '/');
        int np, i, total;
        snprintf(sbroot, sizeof sbroot, "%.*s/save-backups",
                 (int)(slash - w->dir), w->dir);
        np = bkpr_prune(sbroot, "-removetrack", 10, pruned, 16,
                        base ? base + 1 : NULL, &total);
        for (i = 0; i < np; i++)
            fprintf(stderr, "[TRACK] remove: backup pruning: %s is "
                            "out (the newest 10 -removetrack backups "
                            "stay)\n", pruned[i]);
        if (total > np)
            fprintf(stderr, "[TRACK] remove: backup pruning: and %d more\n",
                    total - np);
    }
    return 1;
}

static int trkrm_remove_wiring(void *vctx, const char *host_path)
{
    /* The gate again, at the delete itself: the backup runs on the
     * worker and can take seconds for a large track, and the track
     * may have been picked or started playing meanwhile. A refusal
     * here is a delete that would not go, so the track stays listed
     * with its backup made, and the log says why. */
    struct trkrm_wiring *w = (struct trkrm_wiring *)vctx;
    size_t hl = host_path ? strlen(host_path) : 0;
    size_t ll = (w && w->leaf) ? strlen(w->leaf) : 0;
    int is_track = ll && hl >= ll && strcmp(host_path + hl - ll, w->leaf) == 0;
    if (is_track && !trkrm_gate_wiring(w)) {
        fprintf(stderr, "[TRACK] remove: %s started playing during "
                        "the backup; it was not deleted\n", w->leaf);
        return 0;
    }
    return remove(host_path) == 0;
}

static int trkrm_exists_wiring(void *vctx, const char *host_path)
{
    (void)vctx;
    return trkrm_path_exists(host_path);
}

static void trkrm_log_wiring(void *vctx, const char *line)
{
    (void)vctx;
    fprintf(stderr, "%s\n", line);
}

static char s_trkrm_leaf[96];
static volatile int s_trkrm_pending;
static volatile int s_trkrm_busy;
static char s_trkrm_job_leaf[96];
static int s_trkrm_job_gate_ok;

void recomp_track_remove_request(const char *leaf);
void recomp_track_remove_request(const char *leaf)
{
    if (!leaf || !*leaf) return;
    snprintf(s_trkrm_leaf, sizeof s_trkrm_leaf, "%s", leaf);
    __atomic_store_n(&s_trkrm_pending, 1, __ATOMIC_RELEASE);
}

/* The sequence itself, on the worker thread: everything it does
 * after the gate is host filesystem work (verify, the backup
 * copy, the deletes), and none of it may stall the game thread
 * (Review 3). */
static void *trkrm_job_main(void *unused)
{
    struct trkrm_wiring w;
    struct trkrm_ops ops;
    int rc;
    (void)unused;
    w.dir = recomp_custom_tracks_dir();
    w.leaf = s_trkrm_job_leaf;
    w.dest[0] = 0;
    w.adx_size = -1;
    w.txt_size = -1;
    w.gate_ok = s_trkrm_job_gate_ok;
    memset(&ops, 0, sizeof ops);
    ops.gate = trkrm_gate_precomputed;
    ops.verify_target = trkrm_verify_wiring;
    ops.backup = trkrm_backup_wiring;
    ops.remove_file = trkrm_remove_wiring;
    ops.exists = trkrm_exists_wiring;
    ops.log = trkrm_log_wiring;
    ops.ctx = &w;
    rc = trkrm_remove_track(&ops, w.dir, w.leaf);
    if (rc < 0)
        fprintf(stderr, "[TRACK] remove: %s is the track picked "
                        "or playing now; nothing was removed\n", w.leaf);
    __atomic_store_n(&s_trkrm_busy, 0, __ATOMIC_RELEASE);
    return NULL;
}

static void track_remove_check(void)
{
    struct trkrm_wiring probe;
    if (__atomic_load_n(&s_trkrm_busy, __ATOMIC_ACQUIRE))
        return;                     /* a removal is already running */
    if (!__atomic_exchange_n(&s_trkrm_pending, 0, __ATOMIC_ACQ_REL))
        return;
    /* The gate is read here, on the flow thread, where the state
     * it reads is written. A refusal is the whole run; a pass
     * hands the sequence to the worker thread. */
    memset(&probe, 0, sizeof probe);
    probe.leaf = s_trkrm_leaf;
    if (!trkrm_gate_wiring(&probe)) {
        fprintf(stderr, "[TRACK] remove: %s is the track picked "
                        "or playing now; nothing was removed\n",
                s_trkrm_leaf);
        return;
    }
    snprintf(s_trkrm_job_leaf, sizeof s_trkrm_job_leaf, "%s",
             s_trkrm_leaf);
    s_trkrm_job_gate_ok = 1;
    __atomic_store_n(&s_trkrm_busy, 1, __ATOMIC_RELEASE);
    {
        pthread_t th;
        if (pthread_create(&th, NULL, trkrm_job_main, NULL) == 0) {
            pthread_detach(th);
            return;
        }
    }
    /* No thread could be had: run the sequence here rather than
     * lose the removal (the pre-Review-3 behaviour, kept only as
     * the fallback). trkrm_job_main clears the busy flag. */
    trkrm_job_main(NULL);
}

/* ---- per-area soundtrack assignments: the District Soundtracks rows --
 *
 * The Music page's District Soundtracks editor keeps one assignment
 * per free-skate area (the missions of jsrf_maps.h, the same list the
 * map jumps offer): DEFAULT (the game's own music), a BGM table id
 * (a licensed song, a standalone, or one of the DJ sets -- the table
 * is one namespace), or a custom track leaf riding the SET 01A
 * carrier like a manual custom pick. The owner's semantics, in his
 * words: the assignment is "something set as the first thing to play
 * when entering an area -- whether it be a set, or a specific track".
 *
 * The durable store is the settings file itself: one line per area,
 * district_music_<MISSION>=T<id> or =C<leaf>, written by the menu
 * through the same file_set helper every other setting uses. The
 * engine reads the file once, lazily (district_load, on the first
 * flow frame -- no menu open required), and the menu's later commits
 * arrive through recomp_district_music_set. The engine never writes
 * the file.
 *
 * The fire lives in music_district_step, inside the flow wrapper
 * beside the two pick consumers, under their settle gate. It cannot
 * precede the game's own entry request: PlayBGM, PlayStream and the
 * stage dispatcher have no entry hooks (see bgm_watch's header), so,
 * exactly like the menu's own picks, the assignment replaces the
 * area's entry music at the first in-play moment -- and the step
 * first waits for the entry request to land (the [BGM] watcher's
 * publish that follows the mission change), so nothing the game
 * starts a beat later can talk over it. Precedence, argued at the
 * consumer: a manual pick outranks an assignment, and an assignment
 * protects its own stream from the DJ-mix override the way the
 * manual picks reconcile it. */
#define DISTRICT_MAX 40
#define DISTRICT_KIND_NONE   0
#define DISTRICT_KIND_TRACK  1   /* a BGM table id: song, standalone or set */
#define DISTRICT_KIND_CUSTOM 2   /* a leaf in custom_tracks, on the carrier */

typedef struct {
    uint32_t mission;
    int kind;
    uint32_t id;
    char leaf[96];
} DistrictAssign;

static DistrictAssign s_district[DISTRICT_MAX];
static volatile unsigned s_district_version;   /* bumped after every write */
static volatile int s_district_loaded;

/* The menu (renderer thread) writes entries; the flow thread reads.
 * Writers fill the entry's fields and bump the version last; readers
 * snapshot the version, copy out, and retry if it moved, so a torn
 * leaf string can never reach the fire path (which re-validates the
 * file regardless). Returns the kind (DISTRICT_KIND_NONE = DEFAULT). */
int recomp_district_music_get(uint32_t mission, uint32_t *id_out,
                              char *leaf_out, size_t leaf_n)
{
    int i, k;
    unsigned v0, v1;
    for (;;) {
        v0 = __atomic_load_n(&s_district_version, __ATOMIC_ACQUIRE);
        k = DISTRICT_KIND_NONE;
        if (id_out) *id_out = 0;
        if (leaf_out && leaf_n) leaf_out[0] = 0;
        for (i = 0; i < DISTRICT_MAX; i++) {
            if (s_district[i].mission == mission
             && s_district[i].kind != DISTRICT_KIND_NONE) {
                k = s_district[i].kind;
                if (id_out) *id_out = s_district[i].id;
                if (leaf_out && leaf_n)
                    snprintf(leaf_out, leaf_n, "%s", s_district[i].leaf);
                break;
            }
        }
        v1 = __atomic_load_n(&s_district_version, __ATOMIC_ACQUIRE);
        if (v0 == v1) return k;
    }
}

void recomp_district_music_set(uint32_t mission, int kind, uint32_t id,
                               const char *leaf)
{
    int i, slot = -1, free_slot = -1;
    if (!mission) return;
    if (kind != DISTRICT_KIND_TRACK && kind != DISTRICT_KIND_CUSTOM)
        kind = DISTRICT_KIND_NONE;
    for (i = 0; i < DISTRICT_MAX; i++) {
        if (s_district[i].mission == mission) { slot = i; break; }
        if (free_slot < 0 && s_district[i].kind == DISTRICT_KIND_NONE)
            free_slot = i;
    }
    if (slot < 0) slot = free_slot;
    if (slot < 0) return;   /* 40 missions is far past the map list */
    s_district[slot].mission = mission;
    s_district[slot].id = kind == DISTRICT_KIND_TRACK ? id : 0;
    snprintf(s_district[slot].leaf, sizeof s_district[slot].leaf, "%s",
             kind == DISTRICT_KIND_CUSTOM && leaf ? leaf : "");
    s_district[slot].kind = kind;
    __atomic_add_fetch(&s_district_version, 1u, __ATOMIC_RELEASE);
}

static void district_load(void)
{
    const char *sf;
    FILE *f;
    char line[512];
    int n = 0;
    if (__atomic_load_n(&s_district_loaded, __ATOMIC_ACQUIRE)) return;
    __atomic_store_n(&s_district_loaded, 1, __ATOMIC_RELEASE);
    sf = getenv("JSRF_SETTINGS_FILE");
    if (!sf || !*sf || !(f = fopen(sf, "r"))) return;
    while (fgets(line, sizeof line, f)) {
        unsigned mission;
        char tag, rest[160];
        if (sscanf(line, "district_music_%8x=%c%159[^\n]",
                   &mission, &tag, rest) == 3 && mission) {
            if (tag == 'T') {
                recomp_district_music_set(mission, DISTRICT_KIND_TRACK,
                    (uint32_t)strtoul(rest, NULL, 10), NULL);
                n++;
            } else if (tag == 'C' && rest[0]) {
                recomp_district_music_set(mission, DISTRICT_KIND_CUSTOM,
                                          0, rest);
                n++;
            }
        }
    }
    fclose(f);
    if (n)
        fprintf(stderr, "[DISTRICT] loaded %d area assignment(s) from the settings file\n", n);
}

/* The mix index naming the same file as a set id, for the 14 a/b sets
 * the kernel's override formula covers; mirrors the menu's
 * track_mix_for_id -- the two must agree, and both mirror
 * kernel_file.c's formula. -1: the id's stream leaf can never match
 * the override's s_set_NN[ab].adx pattern (songs, standalones, the
 * single-file sets), so an active mix cannot rewrite its open. */
static int district_mix_for_id(uint32_t id)
{
    switch (id) {
    case 0x3C: return 1;  case 0x3D: return 2;  case 0x3E: return 3;
    case 0x3F: return 4;  case 0x40: return 5;  case 0x4B: return 6;
    case 0x41: return 9;  case 0x42: return 10; case 0x45: return 13;
    case 0x46: return 14; case 0x47: return 15; case 0x48: return 16;
    case 0x49: return 17; case 0x4A: return 18;
    default:   return -1;
    }
}

/* The menu's scan is the wall that keeps a bad file from the game's
 * disc-error screen, but an assignment outlives any one scan -- the
 * file can be deleted or swapped between sessions -- so the fire
 * re-checks the leaf against the same rules (the constants of the
 * menu's custom_adx_header_valid) before arming the redirect. A leaf
 * that fails is not fired: the area keeps the game's music, which is
 * the DEFAULT fallback, and DISTRICT STATUS in the menu names the
 * gap. 0: do not fire this leaf.
 *
 * Correction (validator-crew-driven): this check mirrors the
 * validator's documented-correct offsets -- encoding at byte 4 and
 * version at byte 18. The surviving Build K patch carried the same
 * buggy offsets as the shipped validator (byte 2 for encoding,
 * byte 6 for version; byte 2 is the copyright offset and byte 6 is
 * the sample bit depth) and was never fixed in the candidate; the
 * two offsets are corrected here, acceptance values unchanged. */
static int district_custom_leaf_ok(const char *leaf)
{
    char path[320];
    unsigned char hdr[32];
    FILE *f;
    size_t rd;
    long total;
    uint32_t rate, samples;
    snprintf(path, sizeof path, "%s/%s", recomp_custom_tracks_dir(), leaf);
    f = fopen(path, "rb");
    if (!f) return 0;
    rd = fread(hdr, 1, sizeof hdr, f);
    total = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    fclose(f);
    if (total < 64 || rd < 32) return 0;
    if (hdr[0] != 0x80 || hdr[1] != 0x00) return 0;         /* signature */
    if (hdr[4] != 0x03 && hdr[4] != 0x04) return 0;         /* encoding */
    if (hdr[18] != 3 && hdr[18] != 4) return 0;             /* version */
    if (hdr[7] < 1 || hdr[7] > 2) return 0;                 /* channels */
    rate = ((uint32_t)hdr[8] << 24) | ((uint32_t)hdr[9] << 16)
         | ((uint32_t)hdr[10] << 8) | (uint32_t)hdr[11];
    samples = ((uint32_t)hdr[12] << 24) | ((uint32_t)hdr[13] << 16)
            | ((uint32_t)hdr[14] << 8) | (uint32_t)hdr[15];
    if (rate < 8000u || rate > 96000u) return 0;
    if (samples == 0) return 0;
    return 1;
}

/* ---- now playing: the banner's state -------------------------------
 * kernel_file.c resolves the artist and title of a track the player
 * chose (a custom file served through the carrier, the DJ mix's
 * stream, a district assignment's fire) and hands them here; the
 * menu's front-end polls it to run the banner. The state lives in
 * this file -- not in the kernel's -- because the executable's link
 * order puts libxbox_kernel.a before libxbox_nv2a_dk.a: a poll
 * defined there is invisible to the menu object that calls it,
 * while this file's objects are always linked. The toggle is the
 * settings file's now_playing key (the Music page's NOW PLAYING row
 * writes it and pushes the live value through
 * xbox_now_playing_enable); the seed read is lazy, on first use,
 * the way district_load reads the same file. Default ON. */
static char s_np_artist[96];
static char s_np_title[192];
static volatile unsigned s_np_seq;
static char s_np_last_artist[96];
static char s_np_last_title[192];
static long s_np_last_s;
static volatile int s_np_enabled = -1;   /* -1: not seeded yet */

static int np_enabled(void)
{
    int v = __atomic_load_n(&s_np_enabled, __ATOMIC_ACQUIRE);
    const char *sf;
    FILE *f;
    char line[256];
    if (v >= 0) return v;
    v = 1;
    sf = getenv("JSRF_SETTINGS_FILE");
    if (sf && *sf && (f = fopen(sf, "r")) != NULL) {
        while (fgets(line, sizeof line, f))
            if (!strncmp(line, "now_playing=", 12)) {
                v = atoi(line + 12) != 0;
                break;
            }
        fclose(f);
    }
    __atomic_store_n(&s_np_enabled, v, __ATOMIC_RELEASE);
    return v;
}

void xbox_now_playing_enable(int on)
{
    __atomic_store_n(&s_np_enabled, on ? 1 : 0, __ATOMIC_RELEASE);
}

void recomp_now_playing_publish(const char *artist, const char *title)
{
    long now;
    if (!title || !*title) return;      /* kept with NOW PLAYING off too: the flip phone asks (below) */
    if (!artist) artist = "";
    now = (long)time(NULL);
    if (!strcmp(s_np_last_artist, artist) &&
        !strcmp(s_np_last_title, title) && now - s_np_last_s < 20)
        return;   /* the same track again inside 20 s is not news */
    snprintf(s_np_artist, sizeof s_np_artist, "%s", artist);
    snprintf(s_np_title, sizeof s_np_title, "%s", title);
    snprintf(s_np_last_artist, sizeof s_np_last_artist, "%s", artist);
    snprintf(s_np_last_title, sizeof s_np_last_title, "%s", title);
    s_np_last_s = now;
    __atomic_add_fetch(&s_np_seq, 1u, __ATOMIC_RELEASE);
    if (*artist) fprintf(stderr, "[NP] %s - %s\n", artist, title);
    else fprintf(stderr, "[NP] %s\n", title);
}

/* The front-end's poll: 1 and the current artist and title when a
 * banner is live (the artist empty for a custom file, which has
 * none), with the publish sequence in *seq_out so the front-end
 * can tell a new track from the one already scrolling. */
int xbox_now_playing_poll(char *artist, size_t an,
                          char *title, size_t tn, unsigned *seq_out)
{
    unsigned s = __atomic_load_n(&s_np_seq, __ATOMIC_ACQUIRE);
    if (seq_out) *seq_out = s;
    if (!s || !np_enabled()) return 0;
    if (artist && an) snprintf(artist, an, "%s", s_np_artist);
    if (title && tn) snprintf(title, tn, "%s", s_np_title);
    return 1;
}

/* The song that sounds, whatever NOW PLAYING and the HUD style are set to:
 * the flip phone's tape, which has a setting of its own. 0 until one has. */
unsigned xbox_now_playing_last(char *title, size_t tn)
{
    const unsigned s = __atomic_load_n(&s_np_seq, __ATOMIC_ACQUIRE);
    if (s && title && tn) snprintf(title, tn, "%s", s_np_title);
    return s;
}

/* ---- area names: the Deck location strip's stage -------------------
 * The flow step below keeps s_hud_area_stage current -- the stage
 * being played, or -1 outside play -- and xbox_hud_area names it for
 * the Deck HUD's location strip. (The area entry banner that once
 * published through here was removed Dec 21, 2026, on the owner's word;
 * its area_names setting, publish word and poll went with it, and
 * nothing else read them.) */

/* Called from the flow step every frame the flow object is live.
 * Stage 10 also loads behind the title, which is why the title
 * mission leaves the strip blank instead of naming the stage
 * behind it. */
/* The Encore phone (src/nv2a_dk/dk_phone.c) opens in play and nowhere else:
 * the same gate as a map jump's, a second into an in-play state and not the
 * title's. Stamped every flow update, so a load or a stop lets it go; the
 * lists and the cutscenes are asked for in xbox_phone_in_play, below. */
static uint32_t s_phone_play_ms;
__attribute__((weak)) int dk_menu_phone_on(void);
int dk_menu_page_pause(void);           /* weak, with the full screens */
int dk_menu_page_brief(void);
__attribute__((weak)) int dk_menu_phone_on(void) { return 0; }
static void phone_goal_step(uint32_t mission, double now);
static void phone_gate_step(uint32_t flow, uint32_t mission, double since, double now)
{
    const uint32_t state = *(uint32_t *)((uint8_t *)g_xbox_mem_offset + flow + 0x5Cu);
    const int ok = (state == 15u || state == 31u) && mission != 0x5Au && now - since >= 1.0;
    __atomic_store_n(&s_phone_play_ms, ok ? (uint32_t)(jsrf_now() * 1000.0) | 1u : 0u, __ATOMIC_RELEASE);
}

static void area_stage_step(uint32_t flow)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t state = *(uint32_t *)(m + flow + 0x5Cu);
    uint32_t mission = *(uint32_t *)(m + flow + 0x58u);
    if (mission == 0x5Au) { hud_area_leave(); return; }
    if (state != 15u && state != 31u) { hud_area_leave(); return; }
    __atomic_store_n(&s_hud_area_stage, s_stage, __ATOMIC_RELEASE);
}

/* The Deck HUD's location: 1 and the area's name in capitals while play
 * runs in a named area. Its setting is the menu's SHOW LOCATION row. */
int xbox_hud_area(char *out, size_t n)
{
    const int st = __atomic_load_n(&s_hud_area_stage, __ATOMIC_ACQUIRE);
    const char *nm = st >= 0 ? area_display_name(st) : NULL;
    size_t i;
    if (!nm || !out || !n) return 0;
    for (i = 0; nm[i] && i + 1 < n; i++)
        out[i] = nm[i] >= 'a' && nm[i] <= 'z' ? (char)(nm[i] - 32) : nm[i];
    out[i] = 0;
    return 1;
}

int recomp_cheat_infinite_cans_state(void)
{
    return __atomic_load_n(&s_menu_infinite_cans, __ATOMIC_ACQUIRE);
}

void recomp_cheat_infinite_cans_toggle(void)
{
    int on = !recomp_cheat_infinite_cans_state();
    __atomic_store_n(&s_menu_infinite_cans, on, __ATOMIC_RELEASE);
    fprintf(stderr, "[CHEAT] infinite spray cans %s\n", on ? "on" : "off");
}

static volatile int s_menu_refill_cans;

#include "cheats.h"   /* Cheats batch 1: the pure gates (port/cheats.h) */
#include "save_protect.h"   /* item 17: arm save protection where a jump happens */

/* Top the spray cans up to 10 once, on the next frame the character
 * struct is live (consumed in test_hooks_step, beside the infinite
 * cheat's own top-up). */
void recomp_cheat_refill_cans(void)
{
    __atomic_store_n(&s_menu_refill_cans, 1, __ATOMIC_RELEASE);
}

int recomp_cheat_teleport_ready(void)
{
    return __atomic_load_n(&s_menu_player_seen, __ATOMIC_ACQUIRE);
}

int recomp_cheat_teleport_position(float xyz[3])
{
    int i;
    if (!xyz || !recomp_cheat_teleport_ready()) return 0;
    for (i = 0; i < 3; i++) {
        uint32_t bits = __atomic_load_n(&s_menu_player_xyz[i], __ATOMIC_ACQUIRE);
        memcpy(&xyz[i], &bits, sizeof bits);
    }
    return 1;
}

void recomp_cheat_teleport_request(float x, float y, float z)
{
    const float xyz[3] = { x, y, z };
    int i;
    if (!isfinite(x) || !isfinite(y) || !isfinite(z)) return;
    for (i = 0; i < 3; i++) {
        uint32_t bits;
        memcpy(&bits, &xyz[i], sizeof bits);
        __atomic_store_n(&s_menu_teleport_xyz[i], bits, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&s_menu_teleport_pending, 1, __ATOMIC_RELEASE);
}

/* ---- Cheats batch 1 (CHEATS-BATCH1-SPEC-2026-12-21.md) -----------------
 * The state the Cheats page drives. The decisions are the pure pieces
 * in port/cheats.h; what lives here is state, latches, and the wraps
 * and consumers further down. Everything is off by default, and the
 * stage unlock with its save latch is session-only by construction:
 * no settings key anywhere reads this state. */

/* No damage (spec section 1): while on, the wrap on the game's one
 * damage subtractor zeroes the amount argument. */
static volatile int s_cheat_no_damage;
int recomp_cheat_no_damage_state(void)
{
    return __atomic_load_n(&s_cheat_no_damage, __ATOMIC_ACQUIRE);
}
void recomp_cheat_no_damage_toggle(void)
{
    int on = !recomp_cheat_no_damage_state();
    __atomic_store_n(&s_cheat_no_damage, on, __ATOMIC_RELEASE);
    fprintf(stderr, "[CHEAT] no damage %s\n", on ? "on" : "off");
}

/* Stage select unlock (spec section 2): the reader wrap forces the
 * type-3 answer while this is on. Arming it the first time also arms
 * the save latch, which then blocks saving until a save load replaces
 * the progress bits or the session ends; turning the unlock back off
 * does not clear the latch. */
static volatile int s_cheat_stage_unlock;
static cheats_save_latch s_cheat_latch;
int recomp_cheat_stage_unlock_state(void)
{
    return __atomic_load_n(&s_cheat_stage_unlock, __ATOMIC_ACQUIRE);
}
void recomp_cheat_stage_unlock_toggle(void)
{
    int on = !recomp_cheat_stage_unlock_state();
    __atomic_store_n(&s_cheat_stage_unlock, on, __ATOMIC_RELEASE);
    if (on) {
        cheats_latch_arm(&s_cheat_latch);
        fprintf(stderr, "[CHEAT] stage unlock on; saving is blocked until a save is loaded\n");
    } else
        fprintf(stderr, "[CHEAT] stage unlock off (the save block stays until a save is loaded)\n");
}
int recomp_cheat_save_blocked(void)
{
    return cheats_latch_blocked(&s_cheat_latch);
}
static void cheats_latch_clear_on_load(void)
{
    if (cheats_latch_blocked(&s_cheat_latch)) {
        cheats_latch_on_load(&s_cheat_latch);
        fprintf(stderr, "[CHEAT] a save was loaded: the stage-unlock save block is cleared\n");
    }
}

/* Quick restart to title (spec section 3c): the menu confirm latches
 * the request; the flow step applies it away from the title by
 * storing 1 to game value 0x19B (cheats_restart_step, with the HUD
 * pieces below). */
static volatile int s_cheat_restart;
void recomp_cheat_restart_request(void)
{
    __atomic_store_n(&s_cheat_restart, 1, __ATOMIC_RELEASE);
    fprintf(stderr, "[CHEAT] restart to title requested\n");
}

/* Full health / full cans (spec section 3a): latched by the buttons,
 * consumed by the health catch where a session is already resolved
 * (cheats_buttons_step, with the HUD pieces below). */
static volatile int s_cheat_btn_health, s_cheat_btn_cans;
void recomp_cheat_full_health(void)
{
    __atomic_store_n(&s_cheat_btn_health, 1, __ATOMIC_RELEASE);
}
void recomp_cheat_full_cans(void)
{
    __atomic_store_n(&s_cheat_btn_cans, 1, __ATOMIC_RELEASE);
}

/* Position states (spec section 3d): the teleport step publishes the
 * player's yaw and the stage key (object 9's +0x104C, recorded by the
 * tag-summary wrap below) beside the position, and consumes a
 * latched restore. The camera needs no snapshot of its own: every
 * camera mode handler derives its eye and target from the player's
 * current position and angles each frame, so a moved player
 * re-anchors it -- the same reason the teleport above works. */
static volatile uint32_t s_obj9;            /* object 9, from its summary fill */

/* JSRF_OBJ9_WATCH (row 1066's proof diagnostic): when set, the
 * s_obj9 stores are logged, the take-aways that overlap object 9
 * are logged by obj9_watch_note (the kernel's memory paths call it
 * beside ach_player_free_hook, weakly), and the first stage-key
 * read the readable guard refuses is logged. A phone run with it
 * set names the path that took the object's tail page -- decommit
 * or protect -- and whether a summary fill re-points s_obj9
 * between swaps. Off by default; logging only. */
static int obj9_watch_on(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_OBJ9_WATCH") ? 1 : 0;
    return on;
}

void obj9_watch_note(const char *kind, uint32_t base, uint32_t size);
void obj9_watch_note(const char *kind, uint32_t base, uint32_t size)
{
    uint32_t obj9;
    if (!obj9_watch_on() || !size) return;
    obj9 = __atomic_load_n(&s_obj9, __ATOMIC_ACQUIRE);
    if (!obj9) return;
    /* The guarded span is the stage key's word: [obj9, obj9 +
     * 0x1050) -- the same span teleport_step's readable check
     * covers (review 3: one constant, not two). */
    if (base < obj9 + 0x1050u && obj9 < base + size)
        fprintf(stderr, "[OBJ9WATCH] %s takes [0x%08X, +0x%X): it overlaps "
                "object 9 at 0x%08X (the stage key's page is 0x%08X)\n",
                kind, base, size, obj9, (obj9 + 0x104Cu) & ~0xFFFu);
}

static volatile uint32_t s_menu_stage_key;
static volatile int s_menu_stage_key_ok;

/* Review 3 (dbf16aa): forget the cached stage key and the object
 * it was read from. Called at a stage change (stage_note, above --
 * hence the forward declaration there) and when a skater swap
 * completes (port/skater_swap.c, weakly): object 9 dies with the
 * old stage and with the old skater, and a key read from it must
 * not outlive either. Not static: the swap calls it across files. */
void stage_key_forget(void)
{
    __atomic_store_n(&s_obj9, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s_menu_stage_key_ok, 0, __ATOMIC_RELEASE);
}
static volatile uint32_t s_menu_player_yaw; /* the +0xCC0 word, as bits */
static volatile int s_cheat_pos_restore;
static float s_cheat_pos_xyz[3];
static int32_t s_cheat_pos_yaw;
int recomp_cheat_player_pose(float xyz[3], int32_t *yaw, uint32_t *stage)
{
    int i;
    if (!xyz || !yaw || !stage) return 0;
    if (!recomp_cheat_teleport_ready()) return 0;
    if (!__atomic_load_n(&s_menu_stage_key_ok, __ATOMIC_ACQUIRE)) return 0;
    for (i = 0; i < 3; i++) {
        uint32_t bits = __atomic_load_n(&s_menu_player_xyz[i], __ATOMIC_ACQUIRE);
        memcpy(&xyz[i], &bits, sizeof bits);
    }
    *yaw = (int32_t)__atomic_load_n(&s_menu_player_yaw, __ATOMIC_ACQUIRE);
    *stage = __atomic_load_n(&s_menu_stage_key, __ATOMIC_ACQUIRE);
    return 1;
}
void recomp_cheat_position_restore(float x, float y, float z, int32_t yaw)
{
    if (!isfinite(x) || !isfinite(y) || !isfinite(z)) return;
    s_cheat_pos_xyz[0] = x; s_cheat_pos_xyz[1] = y; s_cheat_pos_xyz[2] = z;
    s_cheat_pos_yaw = yaw;
    __atomic_store_n(&s_cheat_pos_restore, 1, __ATOMIC_RELEASE);
}

static void teleport_step(float *chw)
{
    static int state = -1; static double t; static float x, y, z;
    int i;
    if (state < 0) {
        const char *s = getenv("JSRF_TELEPORT");
        state = (s && sscanf(s, "%lf:%f,%f,%f", &t, &x, &y, &z) == 4) ? 1 : 0;
    }
    if (state == 1 && pad_now() >= t) {
        state = 2;
        fprintf(stderr, "[TELEPORT] t=%.1f (%.1f %.1f %.1f) -> (%.1f %.1f %.1f)\n", pad_now(),
                chw[0xCA4 / 4], chw[0xCA8 / 4], chw[0xCAC / 4], x, y, z);
        chw[0xCA4 / 4] = x; chw[0xCA8 / 4] = y; chw[0xCAC / 4] = z;
    }
    if (__atomic_exchange_n(&s_menu_teleport_pending, 0, __ATOMIC_ACQ_REL)) {
        float xyz[3];
        for (i = 0; i < 3; i++) {
            uint32_t bits = __atomic_load_n(&s_menu_teleport_xyz[i], __ATOMIC_RELAXED);
            memcpy(&xyz[i], &bits, sizeof bits);
        }
        fprintf(stderr, "[TELEPORT] menu request (%.1f %.1f %.1f) -> (%.1f %.1f %.1f)\n",
                chw[0xCA4 / 4], chw[0xCA8 / 4], chw[0xCAC / 4], xyz[0], xyz[1], xyz[2]);
        chw[0xCA4 / 4] = xyz[0]; chw[0xCA8 / 4] = xyz[1]; chw[0xCAC / 4] = xyz[2];
    }
    for (i = 0; i < 3; i++) {
        uint32_t bits;
        memcpy(&bits, &chw[0xCA4 / 4 + i], sizeof bits);
        __atomic_store_n(&s_menu_player_xyz[i], bits, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&s_menu_player_seen, 1, __ATOMIC_RELEASE);
    /* Cheats batch 1: publish the yaw and the stage key beside the
     * position, and consume a latched position restore. The restore
     * writes the saved position and yaw and zeroes the two velocity
     * floats the stat getter exposes (indices 3 and 2: +0xCD4 and
     * +0xCD8), so a slot saved mid-fall does not keep its fall speed.
     * No camera state is touched: the camera re-derives from the
     * player every frame. */
    {
        uint32_t *cw = (uint32_t *)chw;
        uint32_t obj9 = __atomic_load_n(&s_obj9, __ATOMIC_ACQUIRE);
        __atomic_store_n(&s_menu_player_yaw, cw[0xCC0 / 4], __ATOMIC_RELAXED);
        /* Row 1066: the readable guard, not the span check. Object 9
         * straddles two pages and the stage key sits in the second;
         * a skater swap's teardown decommits that page while s_obj9
         * still points at the object, and the span check alone let
         * this read fault on the first camera update after the
         * second swap. On a dead page the key simply is not
         * refreshed -- the position slot degrades instead of
         * crashing, the shape the achievements readers settled in
         * row 1039. Review 3 adds the other half: on a dead page
         * the cached key is marked not-fresh (below), so no reader
         * can act on the stale stage it names. */
        if (obj9 && xbox_guest_readable(obj9, 0x104Cu + 4u)) {
            __atomic_store_n(&s_menu_stage_key, MEM32(obj9 + 0x104Cu), __ATOMIC_RELAXED);
            __atomic_store_n(&s_menu_stage_key_ok, 1, __ATOMIC_RELEASE);
        } else {
            /* Review 3 (dbf16aa): the key is marked not-fresh, not
             * merely left stale. Without this a saved-position slot
             * stayed usable on the dead object's stage key until
             * the next successful read -- across a stage load or a
             * swap, where the stale key names the WRONG stage. */
            __atomic_store_n(&s_menu_stage_key_ok, 0, __ATOMIC_RELEASE);
            if (obj9 && obj9_watch_on()) {
                static int said;
                if (!said) {
                    said = 1;
                    fprintf(stderr, "[OBJ9WATCH] stage key not refreshed: object 9 "
                            "at 0x%08X is no longer readable\n", obj9);
                }
            }
        }
        if (__atomic_exchange_n(&s_cheat_pos_restore, 0, __ATOMIC_ACQ_REL)) {
            chw[0xCA4 / 4] = s_cheat_pos_xyz[0];
            chw[0xCA8 / 4] = s_cheat_pos_xyz[1];
            chw[0xCAC / 4] = s_cheat_pos_xyz[2];
            cw[0xCC0 / 4] = (uint32_t)s_cheat_pos_yaw;
            chw[0xCD4 / 4] = 0.0f;
            chw[0xCD8 / 4] = 0.0f;
            fprintf(stderr, "[CHEAT] position restored (%.1f %.1f %.1f), yaw %d, velocity zeroed\n",
                    s_cheat_pos_xyz[0], s_cheat_pos_xyz[1], s_cheat_pos_xyz[2],
                    (int)s_cheat_pos_yaw);
        }
    }
}
/* JSRF_CANS="t:n" -- once, at time t, give the player n spray cans
 * (char +0xFA0; sub_0007FC90 checks it against the boost cost, sub_0007FC60
 * takes the cost away). Test-only: the boost dash needs ten.
 * Every frame (always, not only with these switches): log the boost timer
 * (char +0xE60, set from the character's parameters when B starts a boost,
 * sub_0009C6A5) starting and ending, with how long it lasted, and count the
 * frames spent boosting for the profile's per-second line (nv2a_gl.c). With
 * JSRF_BOOST_DUMP="shots,every,frames", capture a burst of frames and a
 * per-pass log when the first boost starts. */
extern void nv2a_gl_dump_burst(int shots, int every);
extern void nv2a_gl_trace_frames(int n);
extern uint32_t nv2a_gl_flips(void);
static unsigned s_boost_frames;
unsigned xbox_boost_frames(void);
unsigned xbox_boost_frames(void) { return s_boost_frames; }
/* How many boosts have begun, for the true-wide boost window: the
 * renderer arms a boost's first frame from this count (dk_ws_43.h). */
static unsigned s_boost_starts;
unsigned xbox_boost_starts(void);
unsigned xbox_boost_starts(void) { return s_boost_starts; }
static void test_hooks_step(uint8_t *ch)
{
    static int cans_state = -1; static double cans_t; static int cans_n;
    static int dump_state = -1; static int d_shots, d_every, d_frames;
    static uint32_t last_timer; static int boosts;
    static double t0; static uint32_t flip0;
    uint32_t *cw = (uint32_t *)ch;
    uint32_t timer;
    if (cans_state < 0) {
        const char *s = getenv("JSRF_CANS");
        cans_state = (s && sscanf(s, "%lf:%d", &cans_t, &cans_n) == 2) ? 1 : 0;
        s = getenv("JSRF_BOOST_DUMP");
        dump_state = (s && sscanf(s, "%d,%d,%d", &d_shots, &d_every, &d_frames) == 3) ? 1 : 0;
    }
    if (cans_state == 1 && pad_now() >= cans_t) {
        cans_state = 2;
        fprintf(stderr, "[CANS] t=%.1f cans %d -> %d\n", pad_now(), (int)cw[0xFA0 / 4], cans_n);
        cw[0xFA0 / 4] = (uint32_t)cans_n;
    }
    if (recomp_cheat_infinite_cans_state() && cw[0xFA0 / 4] < 10u)
        cw[0xFA0 / 4] = 10u;
    if (__atomic_exchange_n(&s_menu_refill_cans, 0, __ATOMIC_ACQ_REL) && cw[0xFA0 / 4] < 10u) {
        cw[0xFA0 / 4] = 10u;
        fprintf(stderr, "[CHEAT] spray cans refilled to 10\n");
    }
    timer = cw[0xE60 / 4];
    if (timer) s_boost_frames++;
    if (timer != last_timer && (timer == 0 || last_timer == 0)) {
        if (timer) { boosts++; s_boost_starts++; t0 = pad_now(); flip0 = nv2a_gl_flips(); }
        if (timer)
            fprintf(stderr, "[BOOST] t=%.2f flip %u boost %d starts: timer %u cans %d\n",
                    pad_now(), nv2a_gl_flips(), boosts, timer, (int)cw[0xFA0 / 4]);
        else
            fprintf(stderr, "[BOOST] t=%.2f flip %u boost %d ends: %.2f s, %u flips, cans %d\n",
                    pad_now(), nv2a_gl_flips(), boosts, pad_now() - t0,
                    nv2a_gl_flips() - flip0, (int)cw[0xFA0 / 4]);
        if (timer && dump_state == 1) {
            dump_state = 2;
            nv2a_gl_dump_burst(d_shots, d_every);
            nv2a_gl_trace_frames(d_frames);
        }
    }
    last_timer = timer;
}
/* ---- missions -------------------------------------------------------------
 * sub_00030490 / sub_00030690 queue the load of mission file .bin / .dat for
 * the id in their one argument: high 16 bits and low 16 bits, two decimal
 * digits each (0x00010001 is mssn0101, the tutorial; 0x00010060 is mssn0196,
 * what follows it). Every request is logged once per id.
 * JSRF_MISSION="101:196@20" (test only): from 20 s on, a request for 0101 is
 * turned into one for 0196 -- straight to the end of the tutorial. Up to four
 * pairs, comma-separated, share the time: "0x10001:0x200FA,0x10064:0x200FA@45"
 * sends New Game's tutorial and Load Game's garage alike to 99th Street. */
static uint32_t s_mission_mgr;   /* the object whose vtable requests missions */

/* Review 3 (row 1093): the manager dies with the stage that loaded
 * its .bin, and mission_at_step makes a virtual call through it
 * (JSRF_MISSION_AT, test only). stage_note clears it on a stage
 * change -- the review's clear-in-stage_note option; no vtable
 * word is recorded anywhere to check it against. */
static void mission_mgr_forget(void) { s_mission_mgr = 0; }
static volatile int s_menu_mission_redirect;

int recomp_mission_redirect_state(void)
{
    return __atomic_load_n(&s_menu_mission_redirect, __ATOMIC_ACQUIRE);
}

void recomp_mission_redirect_toggle(void)
{
    int on = !recomp_mission_redirect_state();
    __atomic_store_n(&s_menu_mission_redirect, on, __ATOMIC_RELEASE);
    fprintf(stderr, "[MISSION] menu redirect %s\n", on ? "on" : "off");
}

static void mission_hook(const char *what)
{
    static int init; static uint32_t from[4], to[4]; static double after; static int npairs;
    ach_load_begin();   /* Achievements: the load window opens -- no player re-point until a new player is seen (row 1039) */
    soul_live_load_begin();   /* the soul tracker drops its cached challenge: its mission is being torn down */
    static uint32_t said[32]; static int nsaid;
    uint32_t *arg = (uint32_t *)((uint8_t *)g_xbox_mem_offset + g_esp + 4);
    uint32_t id = *arg; int i, seen = 0;
    if (!init) {
        const char *e = getenv("JSRF_MISSION"); unsigned a, b; double t = 0;
        const char *at = e ? strchr(e, '@') : NULL;
        init = 1;
        /* An id is (chapter << 16) | number and the file is named after
         * the number modulo 100: 0x000100C4 (196) loads mssn0196, the scene
         * after the tutorial, and 0x00010064 (100) mssn0100, the garage.
         * "101:196" therefore meant 0x00010060, the right files under the
         * wrong number, and the game hung on "Now Loading". Values of
         * 0x10000 and up are taken as ids: JSRF_MISSION="0x10001:0x100C4". */
        if (at) t = atof(at + 1);
        while (e && npairs < 4 && sscanf(e, "%i:%i", (int *)&a, (int *)&b) == 2) {
            from[npairs] = a >= 0x10000u ? a : ((a / 100) << 16) | (a % 100);
            to[npairs]   = b >= 0x10000u ? b : ((b / 100) << 16) | (b % 100);
            npairs++;
            e = strchr(e, ',');
            if (!e || (at && e > at)) break;
            e++;
        }
        after = t;
    }
    for (i = 0; i < nsaid; i++) if (said[i] == (id ^ (what[0] << 24))) seen = 1;
    if (!seen && nsaid < 32) {
        const uint32_t *sp = (const uint32_t *)((uint8_t *)g_xbox_mem_offset + g_esp);
        int k, shown = 0;
        said[nsaid++] = id ^ (what[0] << 24);
        fprintf(stderr, "[MISSION] t=%.1f %s request mssn%02u%02u (id %08X) mgr %08X from",
                pad_now(), what, id >> 16, id & 0xFFFF, id, g_ecx);
        for (k = 0; k < 64 && shown < 8; k++)
            if (sp[k] > 0x11000u && sp[k] < 0x138000u) { fprintf(stderr, " %08X", sp[k]); shown++; }
        fprintf(stderr, "\n");
    }
    if (what[0] == '.' && what[1] == 'b') s_mission_mgr = g_ecx;
    for (i = 0; i < npairs; i++)
        if (id == from[i] && pad_now() >= after) {
            fprintf(stderr, "[MISSION] t=%.1f %s: redirecting mssn%02u%02u -> mssn%02u%02u\n",
                    pad_now(), what, from[i] >> 16, from[i] & 0xFFFF, to[i] >> 16, to[i] & 0xFFFF);
            *arg = to[i];
            xbox_save_protect_arm("JSRF_MISSION redirect");   /* item 17 */
            break;
        }
    if (recomp_mission_redirect_state() && (id == 0x00010001u || id == 0x00010064u)) {
        /* Exact 99th Street free-skate id from the upstream selector. */
        const uint32_t target = 0x0009009Bu;
        fprintf(stderr, "[MISSION] menu redirect: %08X -> %08X (99th Street)\n", id, target);
        *arg = target;
        xbox_save_protect_arm("menu mission redirect");   /* item 17 */
    }
}
/* ---- sub_00046FD0: fill in one storage device's record for the save menu
 * (slot 8 is the hard disk: +0 present, +4 ?, +8 room for a save, +0xC the
 * existing save's info, 0 = none). [SAVE] says what the menu is told. */
extern void sub_00046FD0_gen(void);
void sub_00046FD0(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t slot = *(uint32_t *)(m + g_esp + 4), rec = *(uint32_t *)(m + g_esp + 8);
    sub_00046FD0_gen();
    if (slot == 8 && rec) {
        static int n;
        if (n++ < 24)
            fprintf(stderr, "[SAVE] t=%.1f hard disk record %08X: present %u, %u, room %u, save %d, %04X\n",
                    pad_now(), rec, *(uint32_t *)(m + rec), *(uint32_t *)(m + rec + 4),
                    *(uint32_t *)(m + rec + 8), (int)*(uint32_t *)(m + rec + 0xC),
                    *(uint16_t *)(m + rec + 0x10));
    }
}
/* ---- the save menu (test only) ------------------------------------------
 *
 * sub_000681C0(mode, records) opens it: mode 0 saves, 1 loads; records is an
 * optional copy of the nine storage-device records (sub_00047080). The menu
 * object's state machine is sub_00067E90: +0x98 state, +0xA4 mode, +0xA8 the
 * active column (0 device, 1 slot, 2 confirm), +0x33C a table whose +8/+0x18/
 * +0x28 are each column's selection, +0x340 the device items (32 bytes, +8
 * enabled; item 0 is the hard disk), +0x5CC the hard disk's record, +0x678
 * the save buffer, +0x6B8 1 for a new save.
 *
 * JSRF_OPEN_SAVE=t opens it (save mode) at t seconds, from the camera update,
 * so a test can reach it without playing to the garage. [SAVEMENU] logs every
 * change of what the menu is doing. */
static uint32_t guest_call_cdecl(void (*fn)(void), uint32_t ra, int nargs, const uint32_t *args)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t sv[8], ret;
    int top = g_fp_top, i;
    sv[0] = g_eax; sv[1] = g_ecx; sv[2] = g_edx; sv[3] = g_ebx;
    sv[4] = g_esp; sv[5] = g_ebp; sv[6] = g_esi; sv[7] = g_edi;
    for (i = nargs - 1; i >= 0; i--) { g_esp -= 4; *(uint32_t *)(m + g_esp) = args[i]; }
    g_esp -= 4; *(uint32_t *)(m + g_esp) = ra;
    fn();
    ret = g_eax;
    g_eax = sv[0]; g_ecx = sv[1]; g_edx = sv[2]; g_ebx = sv[3];
    g_esp = sv[4]; g_ebp = sv[5]; g_esi = sv[6]; g_edi = sv[7];
    g_fp_top = top;
    return ret;
}
extern void sub_000681C0(void);
extern void sub_00030490(void);
static void mission_at_step(void)
{
    static int state = -1; static double t; static uint32_t id;
    if (state < 0) {
        const char *e = getenv("JSRF_MISSION_AT"); int v = 0;
        state = (e && sscanf(e, "%lf:%i", &t, &v) == 2) ? 1 : 0; id = (uint32_t)v;
    }
    if (state != 1 || pad_now() < t || !s_mission_mgr) return;
    state = 2;
    fprintf(stderr, "[MISSION] t=%.1f asking mgr %08X for mission %08X\n", pad_now(), s_mission_mgr, id);
    { uint32_t sv_ecx = g_ecx; uint32_t a[1]; a[0] = id;
      g_ecx = s_mission_mgr;
      { uint32_t r = guest_call_cdecl(sub_00030490, 0x00030490u, 1, a);
        g_ecx = sv_ecx;
        fprintf(stderr, "[MISSION] request returned %u\n", r); } }
}
/* JSRF_OPEN_SAVE="t[:mode]" (test only): open the save menu at t seconds;
 * mode 1 opens it to LOAD, which is how a test gets a player's saved
 * progress into a run that started with New Game. */
/* Video > Widescreen toggled in play: the title sets its camera once, at
 * startup, so the projection and the culling planes are recomputed here --
 * the same two calls SetCamera makes, on the device it made them on -- the
 * frame after the switch changes. */
static uint32_t s_cam_dev;      /* the device the camera was last set on */
static int s_wide_applied = -1; /* the mode it was set for */
extern int nv2a_widescreen(void);
extern int nv2a_wide_scene(void);
extern void nv2a_set_wide_scene(int on);
extern void sub_00153A90(void);
extern void sub_00153EC0(void);
static void ws_widen_culling(uint32_t cam);
static void wide_reapply_step(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t sv_eax, sv_ecx, sv_edx;
    /* JSRF_WIDE_AT=<t> (test only): flip the mode at time t, as the menu would. */
    { static int st = -1; static double t;
      if (st < 0) { const char *e = getenv("JSRF_WIDE_AT");
                    st = (e && sscanf(e, "%lf", &t) == 1) ? 1 : 0; }
      if (st == 1 && pad_now() >= t) {
          extern void nv2a_set_widescreen(int on);
          st = 2;
          nv2a_set_widescreen(!nv2a_widescreen());
          fprintf(stderr, "[WIDE] t=%.1f JSRF_WIDE_AT: widescreen %s\n", pad_now(),
                  nv2a_widescreen() ? "on" : "off");
      } }
    if (!s_cam_dev || s_wide_applied < 0 || s_wide_applied == nv2a_wide_scene()) return;
    /* Only on the device the camera was set on, and only while it is still
     * one: the graphics device class, vtable 0x1E0F00. The readable
     * guard, not the span check (row 1066's sibling): a cached device
     * whose pages a teardown took away must read as gone, not fault
     * on the vtable word. */
    if (!xbox_guest_readable(s_cam_dev, 0x60u)
     || *(uint32_t *)(m + s_cam_dev) != 0x001E0F00u) { s_cam_dev = 0; return; }
    sv_eax = g_eax; sv_ecx = g_ecx; sv_edx = g_edx;
    g_esp -= 4; *(uint32_t *)(m + g_esp) = 0;   /* each callee's ret pops it */
    g_ecx = s_cam_dev;
    sub_00153A90();
    g_esp -= 4; *(uint32_t *)(m + g_esp) = 0;
    g_ecx = s_cam_dev;
    sub_00153EC0();
    ws_widen_culling(s_cam_dev);   /* true wide: re-widen after the scene flip */
    g_eax = sv_eax; g_ecx = sv_ecx; g_edx = sv_edx;
    fprintf(stderr, "[WIDE] t=%.1f camera re-set for %s\n", pad_now(),
            nv2a_wide_scene() ? "16:9" : "4:3");
}

/* JSRF_FIND_PROJ=<t> (test only): at time t, scan guest RAM for projection
 * matrices -- [a 0 0 0; 0 b 0 0; 0 0 c d; 0 0 e f] with b/a = 4/3 -- in
 * both the row-major and the transposed layout, to find where the title
 * keeps the one it draws the world with. */
static void find_proj_step(void)
{
    static int state = -1; static double t;
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t a, n = 0;
    if (state < 0) {
        const char *e = getenv("JSRF_FIND_PROJ");
        state = (e && sscanf(e, "%lf", &t) == 1) ? 1 : 0;
    }
    if (state != 1 || pad_now() < t) return;
    state = 2;
    for (a = 0x10000; a + 64 <= (64u << 20) && n < 64; a += 4) {
        const float *f = (const float *)(m + a);
        float x = f[0], y;
        if (!(x > 0.2f && x < 8.0f)) continue;
        /* row-major: m00 at 0, m11 at 5 */
        y = f[5];
        if (y > 0.0f && fabsf(y / x - 4.0f / 3.0f) < 2e-3f
            && f[1] == 0 && f[2] == 0 && f[3] == 0 && f[4] == 0 && f[6] == 0 && f[7] == 0
            && f[8] == 0 && f[9] == 0 && f[12] == 0 && f[13] == 0) {
            fprintf(stderr, "[PROJ] t=%.1f %08X: %.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f\n",
                    pad_now(), a, f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7],
                    f[8], f[9], f[10], f[11], f[12], f[13], f[14], f[15]);
            n++;
        }
    }
    fprintf(stderr, "[PROJ] t=%.1f scan done, %u found\n", pad_now(), n);
}

static void save_menu_open_step(void)
{
    static int state = -1; static double t; static int mode;
    if (state < 0) {
        const char *e = getenv("JSRF_OPEN_SAVE");
        state = e ? 1 : 0; t = e ? atof(e) : 0;
        mode = (e && strchr(e, ':')) ? atoi(strchr(e, ':') + 1) : 0;
    }
    if (state != 1 || pad_now() < t) return;
    state = 2;
    { uint32_t a[2]; a[0] = (uint32_t)mode; a[1] = 0;
      fprintf(stderr, "[SAVEMENU] t=%.1f opening the save menu (mode %d)\n", pad_now(), mode);
      guest_call_cdecl(sub_000681C0, 0x0007D25Au, 2, a); }
}
extern void sub_00067E90_gen(void);
void sub_00067E90(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t o = g_ecx;
    static uint32_t last[16]; static int n;
    sub_00067E90_gen();
    if (xbox_guest_span(o, 0x6C0u) && n < 400) {
        uint32_t tab = *(uint32_t *)(m + o + 0x33C), items = *(uint32_t *)(m + o + 0x340);
        uint32_t v[16] = {0};
        v[0] = *(uint32_t *)(m + o + 0x98); v[1] = *(uint32_t *)(m + o + 0xA4);
        v[2] = *(uint32_t *)(m + o + 0xA8);
        if (xbox_guest_span(tab, 0x2Cu)) { v[3] = *(uint32_t *)(m + tab + 8); v[4] = *(uint32_t *)(m + tab + 0x18);
                                        v[5] = *(uint32_t *)(m + tab + 0x28); }
        if (xbox_guest_span(items, 0xCu)) v[6] = *(uint32_t *)(m + items + 8);
        v[7] = *(uint32_t *)(m + o + 0x5D4); v[8] = *(uint32_t *)(m + o + 0x5D8);
        v[9] = *(uint32_t *)(m + o + 0x678); v[10] = *(uint32_t *)(m + o + 0x6B8);
        v[11] = *(uint32_t *)(m + 0x251EE8); v[12] = *(uint32_t *)(m + 0x251F20);
        v[13] = *(uint32_t *)(m + 0x251E1C + (*(uint32_t *)(m + 0x251F20) & 3) * 0x40);
        v[14] = *(uint32_t *)(m + o + 0x334);
        if (memcmp(v, last, sizeof v)) {
            memcpy(last, v, sizeof v); n++;
            fprintf(stderr, "[SAVEMENU] t=%.1f obj %08X state %u mode %u col %u sel %d/%d/%d hdd-item-on %u "
                    "room %u save %d buf %08X new %u | pressed %08X port %u portflag %08X ready %u\n",
                    pad_now(), o, v[0], v[1], v[2], (int)v[3], (int)v[4], (int)v[5], v[6], v[7], (int)v[8],
                    v[9], v[10], v[11], v[12], v[13], v[14]);
        }
    }
}

/* ---- which of the game's list menus is up (for the phone's d-pad) --------
 *
 * Android's on-screen stick becomes d-pad steps while one of the game's
 * own list menus is open (port/menu_dpad.h has the decision and the step
 * machine; port/android/jsrf_android.c does the stepping). The host side
 * of the detection lives here, because here is where the menus already
 * are: every handler below runs once a frame while its menu is up, so
 * each stamps the time, and the input side asks whether the stamp is
 * fresh. The set is the one this file already trusts -- the MENU_NAV_WRAP
 * handlers (the menus that read both inputs), the pause family's frame
 * start sub_00077730 (the pause/garage menus, the music menu and the
 * map), and the Hold43 select screens (character select, VS setup,
 * graffiti select) -- plus the title, whose per-frame handler
 * (sub_0007DBD0) is a seeded function and cannot be wrapped: the flow
 * step below stamps while the flow's mission is the title's (0x5A, the
 * mission the scene gate already treats as "the title and its menu").
 *
 * Not in the set, deliberately: gameplay (nothing stamps), and the
 * graffiti editor -- the select screen is in, the drawing screen is not
 * a wrapped or held function in this file, so the editor keeps the
 * stick, its own cursor and all. Its colour/size picks cannot be told
 * apart from the drawing desk-side, so the whole editor stays
 * unswitched rather than half. One limit rides with sub_00077730: the
 * pause family's map page shares its frame start with the list pages,
 * so on the map the stick steps too. */
#include "menu_dpad.h"

static double s_list_menu_stamp = -1e9;
static void list_menu_stamp(void) { s_list_menu_stamp = pad_now(); }

/* The Android input side's question, through a weak hook there: 1 while
 * a stamped menu is still fresh. */
int xbox_guest_list_menu_open(void)
{
    return pad_now() - s_list_menu_stamp < MENU_DPAD_WINDOW_S;
}

/* ---- list menus and the keyboard -----------------------------------------
 *
 * The game's list menus move their cursor on either input: a new d-pad
 * press moves once (and the menu returns for that frame), and on a later
 * frame a stick that has just crossed its threshold moves once more. On a
 * pad those are two different hands. On the keyboard W/A/S/D drive the
 * d-pad and the left stick together -- the skater only reads the stick, the
 * menus mostly the d-pad -- so every tap moved the cursor twice. In a
 * two-item YES/NO that is no move at all: the save prompt sat on NO, A went
 * back a column, and the game could not be saved from the keyboard.
 *
 * While a d-pad direction is held, these menus now see the stick centred:
 * the d-pad has already said where to go. Input structs: 0x251DE0 + 0x40 *
 * port, and the active port's copy at 0x251EE0; +4 held buttons (d-pad
 * 0xF000), +0x14/+0x18 stick X/Y. The skater reads angle and magnitude
 * (+0x34/+0x38), which are left alone. Only the menus that read both inputs
 * are wrapped; RECOMP_MENU_STICK_BOTH=1 turns it off. */
static void menu_stick_mute(uint32_t saved[5][2], int *mask)
{
    static int off = -1;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    int i;
    *mask = 0;
    if (off < 0) off = encore_env_get("RECOMP_MENU_STICK_BOTH") ? 1 : 0;
    if (off) return;
    for (i = 0; i < 5; i++) {
        uint32_t b = 0x00251DE0u + 0x40u * (uint32_t)i;
        if (*(uint32_t *)(m + b + 4) & 0xF000u) {
            saved[i][0] = *(uint32_t *)(m + b + 0x14); saved[i][1] = *(uint32_t *)(m + b + 0x18);
            *(uint32_t *)(m + b + 0x14) = 0; *(uint32_t *)(m + b + 0x18) = 0;
            *mask |= 1 << i;
        }
    }
}
static void menu_stick_restore(uint32_t saved[5][2], int mask)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    int i;
    for (i = 0; i < 5; i++)
        if (mask & (1 << i)) {
            uint32_t b = 0x00251DE0u + 0x40u * (uint32_t)i;
            *(uint32_t *)(m + b + 0x14) = saved[i][0]; *(uint32_t *)(m + b + 0x18) = saved[i][1];
        }
}
#define MENU_NAV_WRAP(va) \
    extern void sub_##va##_gen(void); \
    void sub_##va(void) { uint32_t sv[5][2]; int mk; list_menu_stamp(); \
                          menu_stick_mute(sv, &mk); \
                          sub_##va##_gen(); menu_stick_restore(sv, mk); }
/* One per line as well as inside the macro: the pipeline's manual_scan finds
 * wrapped functions by these declarations, and emits each body as sub_X_gen
 * only if it sees one. */
extern void sub_00069040_gen(void);
extern void sub_000689A0_gen(void);
extern void sub_00077000_gen(void);
extern void sub_00079740_gen(void);
extern void sub_0007A170_gen(void);
extern void sub_0011B680_gen(void);
extern void sub_000F9C40_gen(void);
extern void sub_000FA070_gen(void);
extern void sub_00074460_gen(void);
extern void sub_0007DAE0_gen(void);
MENU_NAV_WRAP(00069040)   /* save/load menu, active port */
MENU_NAV_WRAP(000689A0)   /* save/load menu, every port */
MENU_NAV_WRAP(00077000)
MENU_NAV_WRAP(00079740)
MENU_NAV_WRAP(0007A170)
MENU_NAV_WRAP(0011B680)
MENU_NAV_WRAP(000F9C40)
MENU_NAV_WRAP(000FA070)
MENU_NAV_WRAP(00074460)
MENU_NAV_WRAP(0007DAE0)

/* ---- sub_00051FC0: the game flow's per-frame step (test only) -------------
 *
 * The flow object runs the mission sequence: +0x58 the mission id, +0x5C a
 * state indexing the step table at 0x1F9888 (0 asks for the mission file,
 * 1 waits for it, and so on). [FLOW] logs every state change;
 * JSRF_FLOW_GOTO="t:id" sets the id and state 0 at t seconds -- how a test
 * gets to a later mission without playing the ones before it. */
/* JSRF_MSCRIPT_DUMP=<mission id> (test only): when that mission's flow first
 * reaches state 14 (its setup commands) and again at the first state 15
 * after a state 19 (an event ended and set its flags), list the setup commands ([mission+0x174], count
 * +0x178) and the per-frame triggers (+0x17C, count +0x180): 0x54 bytes each,
 * a condition list at +0 (count +4) of story-flag tests, flags to set at +8
 * (+0xC), the op at +0x10 and its parameters after. Each condition is shown
 * with whether it holds now (flags object 0x1EFFB0: bank = c & 7, bit =
 * (c >> 3) & 0xFFFF, wanted value = bit 19). */
static int mscript_cond(uint32_t c)
{
    static const uint32_t bank_off[4] = { 0x6A14, 0x18, 0x58, 0x98 };
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t bank = c & 7, bit = (c >> 3) & 0xFFFF, want = (c >> 19) & 1, w;
    if (bank > 3 || bit >= 0x200) return -1;
    w = *(uint32_t *)(m + 0x001EFFB0u + bank_off[bank] + (bit >> 5) * 4);
    return ((w >> (bit & 31)) & 1) == want;
}
static void mscript_list(const char *what, uint32_t base, uint32_t n)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t i, k;
    if (n > 400 || !xbox_guest_span(base, n * 0x54u)) return;
    for (i = 0; i < n; i++) {
        const uint32_t *c = (const uint32_t *)(m + base + i * 0x54u);
        int all = 1;
        fprintf(stderr, "[MSCRIPT] %s #%u op %3u |", what, i, c[4]);
        for (k = 5; k < 21; k++) fprintf(stderr, " %X", c[k]);
        fprintf(stderr, " | if");
        if (c[1] <= 16 && xbox_guest_span(c[0], 4 * c[1]))
            for (k = 0; k < c[1]; k++) {
                uint32_t cv = *(uint32_t *)(m + c[0] + 4 * k);
                int r = mscript_cond(cv);
                if (r != 1) all = 0;
                fprintf(stderr, " %u:%03X=%u(%s)", cv & 7, (cv >> 3) & 0xFFFF, (cv >> 19) & 1, r == 1 ? "y" : r == 0 ? "n" : "?");
            }
        fprintf(stderr, " -> %s | set", all ? "TRUE" : "false");
        if (c[3] <= 16 && xbox_guest_span(c[2], 4 * c[3]))
            for (k = 0; k < c[3]; k++) {
                uint32_t cv = *(uint32_t *)(m + c[2] + 4 * k);
                fprintf(stderr, " %u:%03X=%u", cv & 7, (cv >> 3) & 0xFFFF, (cv >> 19) & 1);
            }
        fprintf(stderr, "\n");
    }
}
static void mscript_dump(uint32_t flow, uint32_t state)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t ms = *(uint32_t *)(m + flow + 0x1040), b;
    if (!xbox_guest_span(ms, 0x200u)) return;
    fprintf(stderr, "[MSCRIPT] ---- t=%.1f mission %08X state %u: %u setup commands (pc %u), %u triggers ----\n",
            pad_now(), *(uint32_t *)(m + flow + 0x58), state, *(uint32_t *)(m + ms + 0x178),
            *(uint32_t *)(m + flow + 0x2B0), *(uint32_t *)(m + ms + 0x180));
    for (b = 0; b < 4; b++) {
        static const uint32_t bank_off[4] = { 0x6A14, 0x18, 0x58, 0x98 };
        const uint32_t *w = (const uint32_t *)(m + 0x001EFFB0u + bank_off[b]);
        int k;
        fprintf(stderr, "[MSCRIPT] flags bank %u:", b);
        for (k = 0; k < 16; k++) fprintf(stderr, " %08X", w[k]);
        fprintf(stderr, "\n");
    }
    mscript_list("setup", *(uint32_t *)(m + ms + 0x174), *(uint32_t *)(m + ms + 0x178));
    mscript_list("trig", *(uint32_t *)(m + ms + 0x17C), *(uint32_t *)(m + ms + 0x180));
    fflush(stderr);
}
extern void nv2a_set_wide_scene(int on);
extern int nv2a_ws_hold43_on(void);
extern int nv2a_ws_culling_on(void);
extern int nv2a_ws_true_wide(void);
#if !defined(JSRF_DEKO3D)
/* True wide (the deko3d squeeze) is deko3d only. Every other renderer
 * keeps its own widescreen: the GL renderer widens through the shared
 * projection, culling and SetTransform hooks below (restored for
 * non-deko3d at those sites) and anchors its HUD itself in nv2a_gl.c,
 * so the deko3d guest machinery here must be an exact pass-through,
 * never a second move. All four gates off gives that:
 *  - true_wide 0: ws_widen_culling returns at its first test, and
 *    ws_hold_on is false, so no hold window is ever stamped (the scene
 *    gate then writes the same value it always wrote, and s_ws_held
 *    stays 0);
 *  - hud_on 0: ws_hud_on short-circuits false, so every HUD scope runs
 *    its generated body directly;
 *  - hold43 0 and split 0: no hold, and no split window to honour.
 * The letterbox edge scope is not gated by these (its keys are
 * default-on), so ws_edge_on and ws_letterbox_on are pinned off and
 * on respectively for non-deko3d below. With no scope ever entered,
 * ws_depth stays 0 and both sprite queue wrappers run their generated
 * bodies untouched. JSRF_DEKO3D is defined by port/CMakeLists.txt
 * only for the deko3d Switch target. */
int nv2a_ws_true_wide(void) { return 0; }
int nv2a_ws_hud_on(void) { return 0; }
int nv2a_ws_hold43_on(void) { return 0; }
int nv2a_ws_culling_on(void) { return 0; }
int nv2a_ws_split(void) { return 0; }
void nv2a_ws_note_split(void) {}
#endif
/* What the flow last said about widescreen (-1 nothing yet: the boot logos,
 * widened, see jsrf_wide_boot). */
static int s_wide_scene_said = -1;
/* Hold43: a 4:3 screen (character select, VS/graffiti setup) holds
 * the scene at 4:3 while it runs. The hold sites stamp a 50 ms window
 * (Miggas's value); the scene gate honours it, so the gate/hold run order
 * within a frame does not matter. s_ws_held tracks whether a hold episode
 * is in progress, for the transition logs. */
static double s_ws_hold_until = 0.0;
static int s_ws_held = 0;
/* The 4:3 screen census (JSRF_WS43_LOG, see ws43_census): the flow's
 * state and mission as the flow wrapper last saw them, and when the menu
 * frame (sub_00077730) last ran. */
static uint32_t s_ws43_flow_state = 0xFFFFFFFFu, s_ws43_flow_mission = 0xFFFFFFFFu;
static double s_ws43_menu_at = -1.0;
static int ws43_log_on(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_WS43_LOG") ? 1 : 0;
    return on;
}
static int wide_log_on(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_WIDE_LOG") ? 1 : 0;
    return on;
}
/* The boot logos (SEGA, Smilebit, Dolby) are widened like the game: each is
 * an overlay on a cleared screen, so the logo keeps its shape and its
 * background fills the 16:9 screen, where kept 4:3 it sat between black bars.
 * JSRF_WIDE_BOOT=0 keeps them 4:3. */
static void ws_scene_write(int on)
{
    nv2a_set_wide_scene(on ? 1 : 0);
}
__attribute__((constructor)) static void jsrf_wide_boot(void)
{
    const char *v = getenv("JSRF_WIDE_BOOT");
    ws_scene_write(v && v[0] == '0' ? 0 : 1);
}
/* ---- the track consumer: fire a latched pick through PlayBGM ------------
 *
 * Called from the flow wrapper with the map jump's own bookkeeping.
 * The gate is the map jump's, re-read fresh so a map jump that fired
 * earlier in the same wrapper call (state now 93) defers the pick
 * until the new area has settled into an in-play state: flow state
 * 15 or 31, not the title mission (0x5A), and the state at least a
 * second old. A pick that has not fired stays latched.
 *
 * The call shape is the game's own. sub_00116F50's only caller in the
 * whole game is the stage dispatcher (sub_00117350), and on its
 * PlayBGM path it always passes (id, 0, 1): a2 == 0 starts the new
 * channel at state 1 / full gain, a3 == 1 arms the old channel's
 * fade-out instead of a hard stop (sub_00116F50 body, the branches at
 * 00116FBE/00116FED and 00117019). The garage's picks take the same
 * path -- they arrive as stage requests through the same dispatcher.
 * If the pick is already the current id the dispatcher itself would
 * bail (it compares against sndmgr+0x9C before calling), so the
 * consumer does the same and says so instead of restarting it
 * (music_pick_plays: not when a custom track or a mix plays under that
 * id, and the queued id at +0xB8 only while a stream waits with it). */
#include "music_back.h"
extern void sub_00116F50(void);
/* Review 4: set when a pick or an area assignment fired a game track in
 * this flow step, so the hand-back (later in the same step) never talks
 * over it. Cleared at the head of each step's music block. */
static int s_flow_music_fired;
/* And when either fire site started a custom track: the hand-back is
 * armed for that one, so it has no reason to stand down, but the entry
 * guard (below) has. */
static int s_flow_custom_fired;

static void music_track_step(uint32_t flow, double state_at, double now)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t want = __atomic_load_n(&s_menu_track_request, __ATOMIC_ACQUIRE);
    uint32_t state, mission, id, sm = s_bgm_sndmgr;
    uint32_t id9c = 0xFFFFFFFFu, idb8 = 0xFFFFFFFFu;
    int staged = 0;
    if (!want) return;
    state = *(uint32_t *)(m + flow + 0x5Cu);
    mission = *(uint32_t *)(m + flow + 0x58u);
    if ((state != 15u && state != 31u) || mission == 0x5Au || now - state_at < 1.0)
        return;
    if (!__atomic_compare_exchange_n(&s_menu_track_request, &want, 0u, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;   /* a newer pick landed in between; it fires next step */
    id = want - 1u;
    if (xbox_guest_readable(sm, 0x120u)) {   /* readable, not just in span (review 3, row 1093) */
        id9c = *(uint32_t *)(m + sm + 0x9Cu);
        idb8 = *(uint32_t *)(m + sm + 0xB8u);
        staged = *(uint32_t *)(m + sm + 0x7Cu + 4u * ((*(uint32_t *)(m + sm + 0x78u) ^ 1u) & 1u)) == 2u;
    }
    if (music_pick_plays(id, id9c, xbox_now_playing_id_replaced(id), idb8, staged)) {
        fprintf(stderr, "[TRACK] t=%.2f pick id %u is already current (id9c %08X idb8 %08X); not fired\n",
                now, id, id9c, idb8);
        return;
    }
    { uint32_t a[3]; a[0] = id; a[1] = 0; a[2] = 1;
      fprintf(stderr, "[TRACK] t=%.2f tid %u esp %08X: PlayBGM(%u, 0, 1) -- flow state %u mission %08X, was id9c %08X idb8 %08X\n",
              now, (unsigned)GetCurrentThreadId(), g_esp, id, state, mission, id9c, idb8);
      xbox_custom_track_unmap();
      { uint32_t r = guest_call_cdecl(sub_00116F50, 0x00116F50u, 3, a);
        s_flow_music_fired = 1;
        fprintf(stderr, "[TRACK] PlayBGM(%u) returned %08X; watch for the [BGM] line and its [ADXOPEN]\n",
                id, r);
        xbox_now_playing_notify_id(id); } }
}

/* ---- the song before, and the same again (music_back.h) ------------
 *
 * Called before the two pick consumers, so what plays is what the last
 * frame left. It lists the songs as they come, and takes the phone's Down
 * under the picks' gate; a Down out of play is dropped, not kept for the
 * next area. With a pick still on its way it waits for that one.
 *
 * PlayBGM has no "already playing" check of its own (sub_00116F50 opens
 * the file on the other channel and fades the old one; the check is the
 * dispatcher's and music_track_step's), so the same id again is the song
 * from its start. A custom track goes through its own latch, which has
 * always fired a second pick over a first under the one id. A set opens
 * with the mix it was heard with, and the DJ MIX row's own choice is put
 * back after: the open is over when PlayBGM returns. */
static struct music_back s_music_back = { .next = { .id = MUSIC_BACK_NONE } };
static void music_back_step(uint32_t flow, double state_at, double now)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    const uint32_t state = *(uint32_t *)(m + flow + 0x5Cu), mission = *(uint32_t *)(m + flow + 0x58u), sm = s_bgm_sndmgr;
    const int busy = recomp_music_track_pending() >= 0 || __atomic_load_n(&s_menu_custom_state, __ATOMIC_ACQUIRE) == 1;
    const struct music_song *s;
    struct music_song is = { 0xFFFFFFFFu, 0, "" };
    char path[640];
    int want, mix, with;
    if ((state != 15u && state != 31u) || mission == 0x5Au || now - state_at < 1.0 || !xbox_guest_readable(sm, 0x120u)) {
        __atomic_store_n(&s_music_back_request, 0, __ATOMIC_RELEASE);
        return;
    }
    is.id = *(uint32_t *)(m + sm + 0x9Cu);
    if (is.id == 0x3Cu && xbox_custom_track_on_carrier(path, sizeof path)) {
        const char *slash = strrchr(path, '/');
        snprintf(is.leaf, sizeof is.leaf, "%.95s", slash ? slash + 1 : path);
    } else if (is.id != 0xFFFFFFFFu && xbox_now_playing_id_replaced(is.id)) {
        is.mix = xbox_music_mix_override();
        if (is.mix <= 0) is.mix = -1;       /* the row was cleared since: still a stand-in, no new song */
    }
    music_back_hear(&s_music_back, &is, now);
    if (busy || s_music_back.next.id != MUSIC_BACK_NONE) return;       /* one that only just came on is listed first */
    want = __atomic_exchange_n(&s_music_back_request, 0, __ATOMIC_ACQ_REL);
    if (!want) return;
    do s = music_back_take(&s_music_back, want == 2, is.id);
    while (s && s->leaf[0] && !district_custom_leaf_ok(s->leaf) && want == 2 && s_music_back.n > 1);  /* a file gone since: the one before that */
    if (!s || (s->leaf[0] && !district_custom_leaf_ok(s->leaf))) {
        fprintf(stderr, "[BACK] t=%.2f no song to start (id %08X, %d heard)\n", now, is.id, s_music_back.n);
        return;
    }
    fprintf(stderr, "[BACK] t=%.2f %s: id %u%s%s mix %d, was id %08X, %d heard\n", now, want == 2 ? "the song before" : "from the start",
            s->id, s->leaf[0] ? " " : "", s->leaf, s->mix, is.id, s_music_back.n);
    if (s->leaf[0]) {
        if (xbox_music_mix_override() > 0) xbox_music_mix_select(0);     /* as any custom pick does */
        recomp_custom_track_request(s->leaf);                             /* fires below, in this same step */
        return;
    }
    mix = xbox_music_mix_override();
    with = s->mix > 0 ? s->mix : 0;
    if (mix != with) xbox_music_mix_select(with);
    xbox_custom_track_unmap();   /* a song of the game's, SET 01A too: its own file */
    { uint32_t a[3]; a[0] = s->id; a[1] = 0; a[2] = 1;
      fprintf(stderr, "[BACK] PlayBGM(%u) returned %08X\n", s->id, guest_call_cdecl(sub_00116F50, 0x00116F50u, 3, a)); }
    if (mix != with) xbox_music_mix_select(mix);
    s_flow_music_fired = 1;
    xbox_now_playing_notify_id(s->id);
}
/* ---- the custom hand-back: the area's music returns at the end -----
 *
 * Armed by both custom fire sites below (a menu pick in
 * music_custom_step, a district assignment in music_district_step)
 * with the id the game had current just before the fire. The pure
 * machine is custom_handback.h; this is its host side: capture the
 * resume target, read the sound manager's fields into the facts
 * each flow step, and carry out the one re-fire.
 *
 * The resume target, by site:
 *  - a pick: what the game had current when the pick fired -- the
 *    [BGM] watcher's last published id, or the manager's own fields
 *    when the watcher has published nothing yet. If that is the
 *    carrier itself and the carrier stream is a custom file (an
 *    earlier custom still sounding), the live arm's target is
 *    inherited, so chained customs hand back to what played before
 *    all of them; if the carrier stream is the game's own file, the
 *    game's SET 01A is the honest target, re-fired unarmed.
 *  - an assignment: the game's own entry id for the area, which the
 *    district consumer captured from the watcher before deciding --
 *    what the area would be playing had the assignment not fired.
 *    Without one (the game made no entry request), the pick's rule.
 *
 * The re-fire is a plain PlayBGM(resume, 0, 1) through the same
 * guest call the track consumer uses, never with the redirect
 * armed: the stream that opens is the game's own file.
 *
 * The machine also watches the jingle episode (custom_handback.h
 * has the whole account): this side reads the jingle player's
 * busy field and the two channels' gains and fades into the
 * facts each step, answers a stranded theft with the same
 * re-fire the natural end gets, and answers a duck whose restore
 * never landed by writing the restore's own fade (target and
 * rate verbatim) on the carrier's channel. */
static struct custom_handback s_handback;
static char s_handback_leaf[96];
static const char *s_handback_kind;

static const char *handback_drop_name(int drop)
{
    switch (drop) {
    case CUSTOM_HANDBACK_DROP_GAME_CHANGED:  return "the game changed the music itself";
    case CUSTOM_HANDBACK_DROP_MISSION:       return "the mission moved on";
    case CUSTOM_HANDBACK_DROP_CARRIER_TAKEN: return "the carrier is the game's own again";
    case CUSTOM_HANDBACK_DROP_GAME_STOPPED:  return "the game stopped the music";
    case CUSTOM_HANDBACK_DROP_NEVER_CURRENT: return "the fire never landed";
    case CUSTOM_HANDBACK_DROP_NO_TARGET:     return "nothing was playing before it";
    case CUSTOM_HANDBACK_DROP_EPISODE_LOST:  return "the jingle's outcome never settled";
    default:                                 return "no reason recorded";
    }
}

static uint32_t handback_resume_candidate(void)
{
    uint32_t id = recomp_music_now_id();
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    if (id != 0xFFFFFFFFu) return id;
    if (s_bgm_sndmgr && xbox_guest_span(s_bgm_sndmgr, 0x120u)) {
        uint32_t a = *(uint32_t *)(m + s_bgm_sndmgr + 0x9Cu);
        uint32_t b = *(uint32_t *)(m + s_bgm_sndmgr + 0xB8u);
        if (a != 0xFFFFFFFFu) return a;
        if (b != 0xFFFFFFFFu) return b;
    }
    return 0xFFFFFFFFu;
}

static void handback_arm(const char *kind, const char *leaf,
                         uint32_t mission, uint32_t forced_id,
                         int forced_valid, double now)
{
    uint32_t resume;
    int valid;
    if (forced_valid) {
        resume = forced_id;
        valid = resume != 0xFFFFFFFFu;
    } else {
        resume = handback_resume_candidate();
        valid = resume != 0xFFFFFFFFu;
        if (valid && resume == CUSTOM_HANDBACK_CARRIER && s_handback.active
         && s_handback.resume_valid) {
            char path[640];
            if (xbox_custom_track_on_carrier(path, sizeof path))
                resume = s_handback.resume_id;   /* chained: keep the first target */
        }
    }
    custom_handback_arm(&s_handback, resume, valid,
                        recomp_music_now_seq(), mission, now);
    snprintf(s_handback_leaf, sizeof s_handback_leaf, "%s", leaf ? leaf : "");
    s_handback_kind = kind;
    if (valid)
        fprintf(stderr, "[HANDBACK] t=%.2f %s '%s': if it does not loop, id %u comes back when it ends\n",
                now, kind, s_handback_leaf, resume);
    else
        fprintf(stderr, "[HANDBACK] t=%.2f %s '%s': nothing was playing before it; its end keeps the silence\n",
                now, kind, s_handback_leaf);
}

/* The auto-draw's menu export, weak like the bumper's button: a
 * build without the menu commits nothing, and the hand-back then
 * runs exactly as it always has. */
__attribute__((weak)) extern int dk_ui_music_shuffle_autodraw(
    const char *finished_leaf, char *drew, size_t drew_sz,
    char *scope, size_t scope_sz);

/* A custom that ended on its own draws the next track first
 * (Dec 26): the menu's shuffle draw over the SHUFFLE
 * POOL, avoiding the file that just finished. Returns 1 when a
 * pick was committed; the pick plays next through the latch,
 * and a custom pick re-arms this machine when it fires, so
 * chained customs keep drawing with no extra machinery here. */
static int handback_autodraw(double now)
{
    char drew[160], scope[32];
    if (!dk_ui_music_shuffle_autodraw) return 0;
    if (!dk_ui_music_shuffle_autodraw(s_handback_leaf, drew, sizeof drew,
                                       scope, sizeof scope))
        return 0;
    fprintf(stderr, "[AUTODRAW] t=%.2f %s '%s' ended on its own; drew %s (shuffle pool: %s) -- it plays next\n",
            now, s_handback_kind, s_handback_leaf, drew, scope);
    return 1;
}

static void music_handback_step(uint32_t flow, double state_at, double now)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    struct custom_handback_facts f;
    uint32_t state, mission, sm = s_bgm_sndmgr, fire_id = 0;
    int act;
    if (!s_handback.active) return;
    if (s_flow_music_fired) {
        /* A pick or an assignment fired a game track in this same step:
         * the player's choice wins, so the hand-back stands down. */
        custom_handback_drop(&s_handback, CUSTOM_HANDBACK_DROP_GAME_CHANGED);
        xbox_custom_track_unmap();
        fprintf(stderr, "[HANDBACK] t=%.2f '%s': a pick fired this step; the hand-back stands down\n",
                now, s_handback_leaf);
        return;
    }
    state = *(uint32_t *)(m + flow + 0x5Cu);
    mission = *(uint32_t *)(m + flow + 0x58u);
    if ((state != 15u && state != 31u) || mission == 0x5Au || now - state_at < 1.0)
        return;
    if (!sm || !xbox_guest_span(sm, 0x120u)) return;
    memset(&f, 0, sizeof f);
    f.now_id = recomp_music_now_id();
    f.now_seq = recomp_music_now_seq();
    f.id9c = *(uint32_t *)(m + sm + 0x9Cu);
    f.idb8 = *(uint32_t *)(m + sm + 0xB8u);
    f.cur_ch = (int)*(uint32_t *)(m + sm + 0x78u);
    f.adx0 = f.adx1 = -1;
    { uint32_t h = *(uint32_t *)(m + sm + 0x68u);
      if (h && xbox_guest_span(h, 2u)) f.adx0 = *(int8_t *)(m + h + 1); }
    { uint32_t h = *(uint32_t *)(m + sm + 0x6Cu);
      if (h && xbox_guest_span(h, 2u)) f.adx1 = *(int8_t *)(m + h + 1); }
    { char path[640]; f.on_carrier = xbox_custom_track_on_carrier(path, sizeof path); }
    /* The jingle episode's facts: +0xCC is the jingle player's own
     * busy field, and the gains and fades are the two BGM channels'
     * (the duck and the restore both live there). */
    f.jingle_busy = *(uint32_t *)(m + sm + 0xCCu) != 0;
    f.gain0 = *(const float *)(m + sm + 0x8Cu);
    f.gain1 = *(const float *)(m + sm + 0x90u);
    f.fade0_on = *(uint32_t *)(m + sm + 0xF0u) != 0;
    f.fade1_on = *(uint32_t *)(m + sm + 0xF4u) != 0;
    f.fade0_to = *(const float *)(m + sm + 0xE0u);
    f.fade1_to = *(const float *)(m + sm + 0xE4u);
    f.mission = mission;
    f.now = now;
    act = custom_handback_step(&s_handback, &f, &fire_id);
    if (act == CUSTOM_HANDBACK_ACT_FIRE || act == CUSTOM_HANDBACK_ACT_DROP)
        xbox_custom_track_unmap();   /* the custom is over; its map goes with it */
    if (act == CUSTOM_HANDBACK_ACT_FIRE) {
        /* A natural end: the auto-draw answers first, and the
         * resume id stands down when it commits. It commits
         * nothing only in a build with no menu; the hand-back
         * below then runs exactly as it always has. */
        if (custom_handback_natural_end(act, s_handback.drop)
            && handback_autodraw(now)) {
            /* the draw answered; nothing more this step */
        } else {
            uint32_t a[3]; a[0] = fire_id; a[1] = 0; a[2] = 1;
            fprintf(stderr, "[HANDBACK] t=%.2f %s '%s' ended; PlayBGM(%u, 0, 1) -- the area's music returns\n",
                    now, s_handback_kind, s_handback_leaf, fire_id);
            { uint32_t r = guest_call_cdecl(sub_00116F50, 0x00116F50u, 3, a);
              fprintf(stderr, "[HANDBACK] PlayBGM(%u) returned %08X\n", fire_id, r);
              xbox_now_playing_notify_id(fire_id); }
        }
    } else if (act == CUSTOM_HANDBACK_ACT_GAIN) {
        /* The jingle ducked the carrier's channel and the game's
         * own restore (the frame update's +0x110 latch, fed by the
         * +0xCC clear) never landed: set the fade it would have
         * set, its target and its rate verbatim, on the carrier's
         * channel. The stream itself never stopped; only its gain
         * was taken. */
        int ch = s_handback.carrier_ch >= 0 ? s_handback.carrier_ch
                 : (int)*(uint32_t *)(m + sm + 0x78u);
        if (ch == 0 || ch == 1) {
            uint32_t o = 4u * (uint32_t)ch;
            *(uint32_t *)(m + sm + 0xE0u + o) = 0x3F800000u;   /* fade target: full */
            *(uint32_t *)(m + sm + 0xD0u + o) = 0x3D088889u;   /* the restore's own rate */
            *(uint32_t *)(m + sm + 0xF0u + o) = 1u;            /* the fade runs */
            fprintf(stderr, "[HANDBACK] t=%.2f %s '%s': the jingle took channel %d's gain and never gave it back; the fade back up is set\n",
                    now, s_handback_kind, s_handback_leaf, ch);
        }
    } else if (act == CUSTOM_HANDBACK_ACT_DROP) {
        /* The no-target drop is the other natural end: the draw
         * answers over the silence. Every other drop is the game
         * taking its music back, and the line below stands. */
        if (!(custom_handback_natural_end(act, s_handback.drop)
              && handback_autodraw(now)))
            fprintf(stderr, "[HANDBACK] t=%.2f %s '%s': no hand-back (%s)\n",
                    now, s_handback_kind, s_handback_leaf,
                    handback_drop_name(s_handback.drop));
    }
}
/* ---- the cutscene watcher: the music a cutscene stopped returns --------
 *
 * Issue #80's first item: a cutscene stops the music through the
 * game's own stop path, and when the scene ends back into the
 * same area nothing re-fires what was playing -- the channel
 * sits silent until the game's next own music change. The
 * machine is cutscene_music.h; this is its host side: remember
 * what is sounding while in play, watch a cutscene over it, and
 * carry out the one re-fire when the scene ends into a silence
 * that lasts the grace. A plain pick re-fires through PlayBGM
 * with the mix it played with, as the song-before step fires
 * one; a custom pick goes through the custom latch, which fires
 * it in the next flow step and arms the hand-back afresh. The
 * two machines never fire over each other: the hand-back fires
 * only on a natural end (PLAYEND), which a cutscene's forced
 * stop never reaches, and its stand-down on that stop stands. */
int xbox_cutscene_live(void);
static struct cutscene_music s_cutscene_music;
static char s_cutscene_leaf[96];   /* the remembered pick's leaf, when it is a custom file */

static const char *cutscene_music_drop_name(int drop)
{
    switch (drop) {
    case CUTSCENE_MUSIC_DROP_GAME_RESUMED: return "the game resumed on its own";
    case CUTSCENE_MUSIC_DROP_MISSION:      return "the mission moved on";
    case CUTSCENE_MUSIC_DROP_LATE:         return "play did not come back in time";
    case CUTSCENE_MUSIC_DROP_PICK_FIRED:   return "a pick fired in the same step";
    default:                               return "no reason recorded";
    }
}

static void music_cutscene_step(uint32_t flow, double state_at, double now)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    struct cutscene_music_facts f;
    uint32_t state, mission, sm = s_bgm_sndmgr, fire_id = 0;
    enum cutscene_music_action act;
    if (s_flow_music_fired && s_cutscene_music.watching) {
        /* A pick or an assignment fired a game track in this same
         * step: the player's choice wins, so the watcher stands
         * down, as the hand-back does. */
        cutscene_music_drop(&s_cutscene_music, CUTSCENE_MUSIC_DROP_PICK_FIRED);
        fprintf(stderr, "[CUTMUSIC] t=%.2f: a pick fired this step; the watcher stands down\n", now);
        return;
    }
    state = *(uint32_t *)(m + flow + 0x5Cu);
    mission = *(uint32_t *)(m + flow + 0x58u);
    memset(&f, 0, sizeof f);
    f.scene_live = xbox_cutscene_live();
    f.in_play = (state == 15u || state == 31u) && mission != 0x5Au && now - state_at >= 1.0;
    f.id9c = 0xFFFFFFFFu;
    f.adx0 = f.adx1 = -1;
    if (sm && xbox_guest_span(sm, 0x120u)) {
        f.id9c = *(uint32_t *)(m + sm + 0x9Cu);
        { uint32_t h = *(uint32_t *)(m + sm + 0x68u);
          if (h && xbox_guest_span(h, 2u)) f.adx0 = *(int8_t *)(m + h + 1); }
        { uint32_t h = *(uint32_t *)(m + sm + 0x6Cu);
          if (h && xbox_guest_span(h, 2u)) f.adx1 = *(int8_t *)(m + h + 1); }
    }
    if (f.id9c != 0xFFFFFFFFu) {
        if (f.id9c == CUSTOM_HANDBACK_CARRIER) {
            char path[640];
            if (xbox_custom_track_on_carrier(path, sizeof path)) {
                const char *slash = strrchr(path, '/');
                f.cur_custom = 1;
                snprintf(s_cutscene_leaf, sizeof s_cutscene_leaf, "%.95s",
                         slash ? slash + 1 : path);
            }
        }
        if (!f.cur_custom && xbox_now_playing_id_replaced(f.id9c))
            f.cur_mix = xbox_music_mix_override();
    }
    f.mission = mission;
    f.now = now;
    act = cutscene_music_step(&s_cutscene_music, &f, &fire_id);
    if (act == CUTSCENE_MUSIC_ACT_FIRE) {
        if (s_cutscene_music.pick_custom) {
            fprintf(stderr, "[CUTMUSIC] t=%.2f the cutscene took '%s'; it starts again\n",
                    now, s_cutscene_leaf);
            if (xbox_music_mix_override() > 0) xbox_music_mix_select(0);   /* as any custom pick does */
            recomp_custom_track_request(s_cutscene_leaf);                    /* fires in the next flow step */
        } else {
            int mix = xbox_music_mix_override();
            int with = s_cutscene_music.pick_mix > 0 ? s_cutscene_music.pick_mix : 0;
            if (mix != with) xbox_music_mix_select(with);
            xbox_custom_track_unmap();
            { uint32_t a[3]; a[0] = fire_id; a[1] = 0; a[2] = 1;
              fprintf(stderr, "[CUTMUSIC] t=%.2f the cutscene took id %u; PlayBGM(%u, 0, 1) brings it back\n",
                      now, fire_id, fire_id);
              { uint32_t r = guest_call_cdecl(sub_00116F50, 0x00116F50u, 3, a);
                fprintf(stderr, "[CUTMUSIC] PlayBGM(%u) returned %08X\n", fire_id, r); } }
            if (mix != with) xbox_music_mix_select(mix);
            s_flow_music_fired = 1;
            xbox_now_playing_notify_id(fire_id);
        }
    } else if (act == CUTSCENE_MUSIC_ACT_DROP) {
        fprintf(stderr, "[CUTMUSIC] t=%.2f no return (%s)\n",
                now, cutscene_music_drop_name(s_cutscene_music.drop));
    }
}
/* ---- the custom-track consumer: fire a latched pick on its carrier ---
 *
 * The same gate as the track consumer, read the same way. The fire is
 * PlayBGM(0x3C, 0, 1) -- SET 01A, the proven call shape -- with the
 * kernel's one-shot redirect armed at the latched file just for the
 * duration of the call: the stream opens synchronously inside
 * PlayBGM, so the arm is spent (or disarmed on return, if the open
 * never came) by the time the call returns, and no later natural open
 * of SET 01A can be caught by it. Unlike the track consumer there is
 * deliberately no already-current bail: if the area is already
 * playing SET 01A, whether PlayBGM re-opens the stream is the game's
 * own business, and the pick must not be silently dropped before the
 * question is asked. A failed open (the file deleted between pick and
 * fire) is the dead-mix shape: the log says so, the channel stays on
 * whatever it had, and the arm is gone either way. */
static void music_custom_step(uint32_t flow, double state_at, double now)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t state, mission, sm = s_bgm_sndmgr;
    uint32_t id9c = 0xFFFFFFFFu, idb8 = 0xFFFFFFFFu;
    int expected = 1;
    char abs[320];
    if (__atomic_load_n(&s_menu_custom_state, __ATOMIC_ACQUIRE) != 1)
        return;
    state = *(uint32_t *)(m + flow + 0x5Cu);
    mission = *(uint32_t *)(m + flow + 0x58u);
    if ((state != 15u && state != 31u) || mission == 0x5Au || now - state_at < 1.0)
        return;
    if (!__atomic_compare_exchange_n(&s_menu_custom_state, &expected, 2, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;   /* a newer pick landed in between; it fires next step */
    if (xbox_guest_readable(sm, 0x120u)) {   /* readable, not just in span (review 3, row 1093) */
        id9c = *(uint32_t *)(m + sm + 0x9Cu);
        idb8 = *(uint32_t *)(m + sm + 0xB8u);
    }
    __atomic_store_n(&s_menu_custom_seq, recomp_music_now_seq(), __ATOMIC_RELEASE);
    snprintf(abs, sizeof abs, "%s/%s", recomp_custom_tracks_dir(), s_menu_custom_leaf);
    xbox_custom_track_arm(abs);
    { uint32_t a[3]; a[0] = 0x3Cu; a[1] = 0; a[2] = 1;
      fprintf(stderr, "[CUSTOM] t=%.2f tid %u esp %08X: PlayBGM(60, 0, 1) -- carrier SET 01A for '%s'; flow state %u mission %08X, was id9c %08X idb8 %08X\n",
              now, (unsigned)GetCurrentThreadId(), g_esp, s_menu_custom_leaf,
              state, mission, id9c, idb8);
      { uint32_t r = guest_call_cdecl(sub_00116F50, 0x00116F50u, 3, a);
        xbox_custom_track_disarm();
        fprintf(stderr, "[CUSTOM] PlayBGM(60) returned %08X; '%s' plays as SET 01A (the hand-back watches for its end)\n",
                r, s_menu_custom_leaf); } }
    xbox_custom_track_map(abs);
    s_flow_custom_fired = 1;
    handback_arm("pick", s_menu_custom_leaf, mission, 0, 0, now);
}
/* ---- the shuffle reseed: the game's own rand, from the clock --------
 *
 * Item 39, second half. The game's rand is one LCG over the state
 * word at 0x251F28 (shuffle_seed.h has the step and the stage
 * dispatcher's pick model), seeded the same every boot, so the
 * first shuffled song after load is always the same. Once per area
 * entry -- the mission change the district consumer below keys on
 * -- write a clock-mixed state in, so each area's shuffle starts
 * from a new place. The write is unconditional past the span
 * check: the word is the game's own state, and a fresh value is
 * always a legal one. */
static void shuffle_reseed_step(uint32_t flow)
{
    static struct shuffle_reseed s_rs;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t mission = *(uint32_t *)(m + flow + 0x58u);
    struct timespec ts;
    uint32_t seed;
    if (!shuffle_reseed_check(&s_rs, mission)) return;
    {
        /* RECOMP_SHUFFLE_RESEED=0 leaves the game's own rand alone, so a
         * test or a repro can run the same way twice (review 4). */
        const char *e = encore_env_get("RECOMP_SHUFFLE_RESEED");
        if (e && e[0] == '0') return;
    }
    if (!xbox_guest_span(SHUFFLE_RAND_STATE_ADDR, 4u)) return;
    clock_gettime(CLOCK_REALTIME, &ts);
    seed = shuffle_seed_from_clock((uint32_t)ts.tv_sec,
                                   (uint32_t)(ts.tv_nsec / 1000));
    *(uint32_t *)(m + SHUFFLE_RAND_STATE_ADDR) = seed;
    fprintf(stderr, "[SHUFFLE] t=%.2f mission %08X: the game's rand reseeded from the clock (state %u)\n",
            pad_now(), mission, seed);
}

/* ---- Black and White in play: shuffle, HUD hide (item 39) ---------
 *
 * The game never reads analog buttons 4 (Black) and 5 (White);
 * Encore's pad bridges feed them from the host pad's shoulders,
 * which is why the master list names them L and R. Levels arrive
 * through the pad seam (s_pad_bw, from sub_001C3E14); the decision
 * is music_buttons.h's pure machine, gated the way the music
 * consumers are -- in-play state 15 or 31, not the title mission,
 * the state a second old -- with the Encore menu shut on top, so
 * a press in the menu is the menu's. Black runs the menu's
 * shuffle through its export (the pool draw RANDOM TRACK makes,
 * re-drawn while it names the track already playing; weak, so
 * a build without the menu simply has no button). White flips
 * the HUD-hide flag the catches and the overlay read. */
static volatile int s_hud_hidden;
int recomp_hud_hidden(void)
{
    return __atomic_load_n(&s_hud_hidden, __ATOMIC_ACQUIRE);
}
#if defined(JSRF_NO_MENU_LIB)
/* A build with no menu library (port/CMakeLists.txt): the menu is never open. */
static int xbox_MenuIsOpen(void) { return 0; }
#else
extern int xbox_MenuIsOpen(void);
#endif
__attribute__((weak)) extern void dk_ui_music_shuffle_button(void);
static void music_pad_step(uint32_t flow, double state_at, double now)
{
    static struct music_btn_state s_btn;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t state = *(uint32_t *)(m + flow + 0x5Cu);
    uint32_t mission = *(uint32_t *)(m + flow + 0x58u);
    int bw = __atomic_load_n(&s_pad_bw, __ATOMIC_ACQUIRE);
    int gate = (state == 15u || state == 31u) && mission != 0x5Au
            && now - state_at >= 1.0 && !xbox_MenuIsOpen();
    struct music_btn_pulse p =
        music_btn_step(&s_btn, bw & 1, (bw >> 1) & 1, gate);
    if (p.shuffle) {
        if (dk_ui_music_shuffle_button) {
            dk_ui_music_shuffle_button();
            fprintf(stderr, "[MUSICBTN] t=%.2f Black: shuffle, a fresh draw from the pool through the menu's latch\n",
                    now);
        } else {
            fprintf(stderr, "[MUSICBTN] t=%.2f Black: pressed, but this build has no menu to draw a track\n",
                    now);
        }
    }
    if (p.hide) {
        int on = !recomp_hud_hidden();
        __atomic_store_n(&s_hud_hidden, on, __ATOMIC_RELEASE);
        fprintf(stderr, "[MUSICBTN] t=%.2f White: HUD %s\n",
                now, on ? "hidden" : "shown again");
    }
}

/* ---- the district consumer: an area's assignment, on entry ----------
 *
 * Called from the flow wrapper after the two pick consumers, under
 * their gate (in-play state 15 or 31, not the title mission, the
 * state at least a second old). One decision per entry: the statics
 * below remember the mission last seen; a change opens a new entry,
 * and the decision -- fire, defer to a manual pick, or stand down --
 * is taken once for it.
 *
 * What "entry" means here, precisely: the game's own area music
 * starts as a stage request through the dispatcher during the load,
 * and there is no hook on that call (bgm_watch's header), so the
 * first observable is its landing in the sound manager -- a [BGM]
 * publish after the mission change. The step waits for that publish
 * (three seconds of in-play time at the outside: an area whose entry
 * re-requests the id already current makes the dispatcher bail
 * before calling, so no publish ever comes) and then fires through
 * the game's own PlayBGM, crossfading over the entry music within
 * the settle second -- the same "next in-play moment" semantics the
 * menu's picks already ship with. An area that makes no music call
 * on entry and has nothing playing publishes nothing and, past the
 * valve, fires over silence; no such area is in the free-skate list.
 *
 * Precedence:
 *  - A manual pick outranks an assignment. One latched when the
 *    decision comes fires through its own consumer instead; a
 *    custom pick already sounding from this entry stays; and if
 *    the sound manager's current id is neither the game's entry id
 *    nor the assignment's own, a manual fire got there first.
 *  - The DJ mix is a file-level override under every stream open:
 *    it would rewrite the carrier's open (and an assigned set's)
 *    to the mix's own file. Where it would rewrite the fire's
 *    stream, the fire clears it to USE AREA MIX first -- the
 *    manual picks' reconciliation -- and says so in the log. Where
 *    the assigned id's leaf can never match the override's
 *    pattern, the mix is left alone.
 *  - In-area changes the game makes after the fire are untouched:
 *    the fire is one PlayBGM, like any pick.
 */
static void music_district_step(uint32_t flow, double state_at, double now)
{
    static uint32_t s_seen_mission;
    static uint32_t s_entry_seq;
    static uint32_t s_entry_id;
    static int s_entry_id_valid, s_done = 1;
    static double s_change_at;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t state, mission, id = 0;
    char leaf[96];
    int kind;
    district_load();
    state = *(uint32_t *)(m + flow + 0x5Cu);
    mission = *(uint32_t *)(m + flow + 0x58u);
    if (mission != s_seen_mission) {
        s_seen_mission = mission;
        s_entry_seq = recomp_music_now_seq();
        s_entry_id_valid = 0;
        s_change_at = now;
        s_done = recomp_district_music_get(mission, NULL, NULL, 0)
                 == DISTRICT_KIND_NONE;
    }
    if (s_done) return;
    if ((state != 15u && state != 31u) || mission == 0x5Au
     || now - state_at < 1.0)
        return;
    /* The game's entry request, when it lands, is the first publish
     * after the mission change; note its id before deciding. */
    if (!s_entry_id_valid && recomp_music_now_seq() != s_entry_seq) {
        uint32_t nid = recomp_music_now_id();
        if (nid != 0xFFFFFFFFu) {
            s_entry_id = nid;
            s_entry_id_valid = 1;
        }
    }
    if (!s_entry_id_valid && now - s_change_at < 3.0)
        return;   /* give the game's entry request its moment first */
    kind = recomp_district_music_get(mission, &id, leaf, sizeof leaf);
    if (kind == DISTRICT_KIND_NONE) { s_done = 1; return; }
    /* A manual pick outranks the assignment (see the header). */
    if (recomp_music_track_pending() >= 0
     || __atomic_load_n(&s_menu_custom_state, __ATOMIC_ACQUIRE) == 1
     || (__atomic_load_n(&s_menu_custom_state, __ATOMIC_ACQUIRE) == 2
         && __atomic_load_n(&s_menu_custom_seq, __ATOMIC_ACQUIRE) + 1
                >= s_entry_seq)) {
        fprintf(stderr, "[DISTRICT] t=%.2f mission %08X: a manual pick outranks the assignment; not fired\n",
                now, mission);
        s_done = 1;
        return;
    }
    if (s_entry_id_valid) {
        uint32_t now_id = recomp_music_now_id();
        uint32_t ours = kind == DISTRICT_KIND_TRACK ? id : 0x3Cu;
        if (now_id != 0xFFFFFFFFu && now_id != s_entry_id
         && now_id != ours) {
            fprintf(stderr, "[DISTRICT] t=%.2f mission %08X: the music already moved on (id %u); assignment not fired\n",
                    now, mission, now_id);
            s_done = 1;
            return;
        }
    }
    s_done = 1;   /* one decision per entry, whatever it is */
    if (s_entry_id_valid) music_back_forget(&s_music_back, s_entry_id, s_change_at);
    if (kind == DISTRICT_KIND_TRACK) {
        uint32_t sm = s_bgm_sndmgr;
        uint32_t id9c = 0xFFFFFFFFu, idb8 = 0xFFFFFFFFu;
        int mix = xbox_music_mix_override(), fm;
        if (xbox_guest_readable(sm, 0x120u)) {
            id9c = *(uint32_t *)(m + sm + 0x9Cu);
            idb8 = *(uint32_t *)(m + sm + 0xB8u);
        }
        if (id9c == id || idb8 == id) {
            fprintf(stderr, "[DISTRICT] t=%.2f mission %08X: assigned track id %u is already current; not fired\n",
                    now, mission, id);
            return;
        }
        fm = district_mix_for_id(id);
        if (mix > 0 && fm >= 0 && fm != mix) {
            xbox_music_mix_select(0);
            fprintf(stderr, "[DISTRICT] file override -> USE AREA MIX (it would have rewritten the assigned set's stream)\n");
        }
        xbox_custom_track_unmap();
        { uint32_t a[3]; a[0] = id; a[1] = 0; a[2] = 1;
          fprintf(stderr, "[DISTRICT] t=%.2f tid %u esp %08X: PlayBGM(%u, 0, 1) -- area assignment, mission %08X; was id9c %08X idb8 %08X\n",
                  now, (unsigned)GetCurrentThreadId(), g_esp, id, mission,
                  id9c, idb8);
          { uint32_t r = guest_call_cdecl(sub_00116F50, 0x00116F50u, 3, a);
            s_flow_music_fired = 1;
            fprintf(stderr, "[DISTRICT] PlayBGM(%u) returned %08X\n", id, r);
            xbox_now_playing_notify_id(id); } }
    } else {   /* DISTRICT_KIND_CUSTOM */
        char abs[320];
        if (!district_custom_leaf_ok(leaf)) {
            fprintf(stderr, "[DISTRICT] t=%.2f mission %08X: assigned file '%s' is missing or not valid ADX; the game's music stands\n",
                    now, mission, leaf);
            return;
        }
        if (xbox_music_mix_override() > 0) {
            xbox_music_mix_select(0);
            fprintf(stderr, "[DISTRICT] file override -> USE AREA MIX (a mix rewrites the carrier stream)\n");
        }
        snprintf(abs, sizeof abs, "%s/%s", recomp_custom_tracks_dir(), leaf);
        xbox_custom_track_arm(abs);
        { uint32_t a[3]; a[0] = 0x3Cu; a[1] = 0; a[2] = 1;
          fprintf(stderr, "[DISTRICT] t=%.2f tid %u esp %08X: PlayBGM(60, 0, 1) -- carrier SET 01A for assigned '%s', mission %08X\n",
                  now, (unsigned)GetCurrentThreadId(), g_esp, leaf, mission);
          { uint32_t r = guest_call_cdecl(sub_00116F50, 0x00116F50u, 3, a);
            xbox_custom_track_disarm();
            fprintf(stderr, "[DISTRICT] PlayBGM(60) returned %08X; '%s' plays as SET 01A (the hand-back watches for its end)\n",
                    r, leaf); } }
        xbox_custom_track_map(abs);
        s_flow_custom_fired = 1;
        handback_arm("district", leaf, mission, s_entry_id, s_entry_id_valid, now);
    }
}
/* ---- the entry guard: a stranded entry request is re-fired --------
 *
 * The game's entry music fires through its dispatcher during the load,
 * while every Encore music machine is gated off; on a mission change
 * the hand-back stands down by design and fires nothing. When a custom
 * was live at the change (a pick sounding, or the hand-back watching
 * one), a missed or stranded entry start is silence until a manual
 * pick -- the Garage to Rokkaku-dai Heights report. This step is the
 * net under that transition, and only that one: an entry with no
 * custom in play is the game's own business.
 *
 * One decision per entry, once play has settled and at least three
 * seconds after the mission changed (the load counts). The first [BGM]
 * publish after the change names the entry's id; with none, the id the
 * manager still holds does: an area that asks for the id already
 * current gets no new start from the game, and a custom's id is SET
 * 01A's. If neither ADX channel is sounding then, that id is fired once
 * more through PlayBGM. It stands down when:
 *  - there was no publish and no id is held: no honest target, since
 *    another area's song would be a new bug, and the log line is the
 *    evidence;
 *  - a pick or an assignment fired in this same step: its stream is
 *    still opening, and it is the player's choice;
 *  - the manager already holds a different id: something newer than the
 *    entry was asked for.
 * While a cutscene is live nothing is decided: a scene can stop the
 * music on purpose, and the wait starts over when it ends.
 *
 * What it can't see: a stream that plays at no volume reads as
 * sounding, so a song that lost its gain on the way in stays quiet. */
static void music_entry_guard_step(uint32_t flow, double state_at, double now)
{
    static uint32_t s_seen_mission, s_seq0, s_entry_id;
    static double s_change_at;
    static int s_done = 1, s_entry_id_valid;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t state, mission, id9c, sm = s_bgm_sndmgr;
    int adx0 = -1, adx1 = -1;
    state = *(uint32_t *)(m + flow + 0x5Cu);
    mission = *(uint32_t *)(m + flow + 0x58u);
    if (mission != s_seen_mission) {
        s_seen_mission = mission;
        s_change_at = now;
        s_seq0 = recomp_music_now_seq();
        s_entry_id_valid = 0;
        s_done = __atomic_load_n(&s_menu_custom_state, __ATOMIC_ACQUIRE) != 2
              && !s_handback.active;
        if (!s_done)
            fprintf(stderr, "[ENTRYGUARD] t=%.2f mission %08X: a custom was live at the change; watching the entry\n",
                    now, mission);
    }
    if (s_done) return;
    if ((state != 15u && state != 31u) || mission == 0x5Au || now - state_at < 1.0)
        return;
    if (!s_entry_id_valid && recomp_music_now_seq() != s_seq0) {
        uint32_t nid = recomp_music_now_id();
        if (nid != 0xFFFFFFFFu) {
            s_entry_id = nid;
            s_entry_id_valid = 1;
        }
    }
    if (xbox_cutscene_live()) { s_change_at = now; return; }
    if (now - s_change_at < 3.0) return;
    s_done = 1;   /* one decision per entry, whatever it is */
    if (s_flow_music_fired || s_flow_custom_fired) return;
    if (!sm || !xbox_guest_readable(sm, 0x120u)) return;
    id9c = *(uint32_t *)(m + sm + 0x9Cu);
    { uint32_t h = *(uint32_t *)(m + sm + 0x68u);
      if (h && xbox_guest_span(h, 2u)) adx0 = *(int8_t *)(m + h + 1); }
    { uint32_t h = *(uint32_t *)(m + sm + 0x6Cu);
      if (h && xbox_guest_span(h, 2u)) adx1 = *(int8_t *)(m + h + 1); }
    if (custom_handback_sounding(adx0) || custom_handback_sounding(adx1))
        return;   /* the entry landed and plays: nothing to guard */
    if (!s_entry_id_valid && id9c == 0xFFFFFFFFu) {
        fprintf(stderr, "[ENTRYGUARD] t=%.2f mission %08X: no entry publish and nothing sounding after a custom transition; no honest target to re-fire -- standing down, and this line is the evidence\n",
                now, mission);
        return;
    }
    if (!s_entry_id_valid) s_entry_id = id9c;
    if (id9c != 0xFFFFFFFFu && id9c != s_entry_id) {
        fprintf(stderr, "[ENTRYGUARD] t=%.2f mission %08X: entry id %u, but id %u is current now; standing down\n",
                now, mission, s_entry_id, id9c);
        return;
    }
    /* The carrier as the entry's id needs nothing of its own: a map that
     * still stands serves the custom, and without one the area's own
     * SET 01A is what it asked for. */
    { uint32_t a[3]; a[0] = s_entry_id; a[1] = 0; a[2] = 1;
      fprintf(stderr, "[ENTRYGUARD] t=%.2f mission %08X: entry id %u (id9c %08X) but nothing is sounding; PlayBGM(%u, 0, 1) -- the stranded request re-fired\n",
              now, mission, s_entry_id, id9c, s_entry_id);
      { uint32_t r = guest_call_cdecl(sub_00116F50, 0x00116F50u, 3, a);
        fprintf(stderr, "[ENTRYGUARD] PlayBGM(%u) returned %08X\n", s_entry_id, r);
        if (s_entry_id != CUSTOM_HANDBACK_CARRIER || !xbox_custom_track_mapped())
            xbox_now_playing_notify_id(s_entry_id); } }
}
static void cheats_restart_step(uint32_t flow, uint32_t mission);   /* Cheats batch 1, below */
/* The flow's current mission is the title's (0x5A): the deko3d
 * culling gate below reads it. wide_menus_on is defined with the
 * widescreen menus' wrappers, far below; the flow gate and the
 * culling gate both read it. */
static int s_wm_title_mission;
static int wide_menus_on(void);
/* Side culling at rebuild frequency: the WIDE CULLING setting, or --
 * on deko3d, under widescreen menus -- the title's mission, whose
 * attract city is drawn wide and can drop pieces at the sides with
 * culling off. The shared camera-set path below reads the same gate:
 * there the setting alone decides, as before. */
static int wm_culling_on(void)
{
    if (nv2a_ws_culling_on())
        return 1;
#if defined(JSRF_DEKO3D)
    return wide_menus_on() && s_wm_title_mission;
#else
    return 0;
#endif
}
extern void sub_00051FC0_gen(void);
extern void sub_00078CC0(void);
extern void sub_0003E930(void);
/* A change from the phone (skater_swap_to): every wall as it stands goes
 * into the save's copy first, as the pause screen's opening has it. */
void skater_swap_keep_walls(void)
{
    const uint32_t was = g_ecx;
    g_ecx = 0x002314B0u;
    guest_call_cdecl(sub_0003E930, 0x0005BC00u, 0, NULL);
    g_ecx = was;
}
/* CHANGE GRAFFITI's per-frame step: defined with the feature's
 * section, below; called from this wrap beside the track picks. */
static void grfi_change_step(uint32_t flow, double now, int pad_down);
/* The live soul indicator's per-frame step: defined with its
 * section, below; called from this wrap beside the area stage. */
static void soul_live_flow_step(const uint8_t *m, uint32_t flow, double now);
void sub_00051FC0(void)
{
    static int init = -1, log_on; static double t; static uint32_t id, last_state = 0xFFFFFFFFu;
    static uint32_t map_want, map_flow, map_state = 0xFFFFFFFFu;
    static double map_state_at;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t flow = g_ecx;
    if (init < 0) {
        const char *e = getenv("JSRF_FLOW_GOTO"); int v = 0;
        init = (e && sscanf(e, "%lf:%i", &t, &v) == 2) ? 1 : 0; id = (uint32_t)v;
        log_on = (init || getenv("JSRF_FLOW_LOG")) ? 1 : 0;
    }
    if (xbox_guest_span(flow, 0x1100u)) {
        uint32_t flow_state = *(uint32_t *)(m + flow + 0x5Cu);
        uint32_t flow_mission = *(uint32_t *)(m + flow + 0x58u);
        if (flow_mission == 0x5Au) { list_menu_stamp();   /* the title and its menu */
            xbox_save_protect_disarm(); }   /* item 17: protection ends at the next normal title load (Review 3) */
        uint32_t picked = __atomic_exchange_n(&s_menu_map_request, 0, __ATOMIC_ACQ_REL);
        double now = pad_now();
        skater_swap_step(m, flow, now, s_pad_down);
        flow_state = *(uint32_t *)(m + flow + 0x5Cu);   /* the step may have moved it on */
        ach_load_flow_step(flow_state, now);   /* Achievements: the load window ends back in play (review 3) */
        __atomic_store_n(&s_menu_map_available, 1, __ATOMIC_RELEASE);
        if (picked) map_want = picked;
        if (flow != map_flow || flow_state != map_state) {
            map_flow = flow;
            map_state = flow_state;
            map_state_at = now;
        }
        /* Match upstream's safe handoff: wait a second after entering an
         * in-play/post-title state, then let state 93 load the chosen map. */
        if (map_want && (flow_state == 15u || flow_state == 31u)
         && flow_mission != 0x5Au && now - map_state_at >= 1.0) {
            fprintf(stderr, "[MAP] t=%.1f flow %08X: free skate %08X -> %08X via state 93\n",
                    now, flow, flow_mission, map_want);
            *(uint32_t *)(m + flow + 0x4Cu) = map_want >> 16;
            *(uint32_t *)(m + flow + 0x54u) = map_want & 0xFFFFu;
            *(uint32_t *)(m + flow + 0x5Cu) = 93u;
            xbox_save_protect_arm("map jump");   /* item 17: the jump just happened */
            map_want = 0;
        }
        /* A latched Music > Tracks pick, under the same gate (its own
         * fresh state read inside keeps a same-call map jump ahead of
         * it: the pick then fires once the new area settles). */
        s_flow_music_fired = 0;
        s_flow_custom_fired = 0;
        /* The phone's Down: the song again, or the one before. */
        music_back_step(flow, map_state_at, now);
        music_track_step(flow, map_state_at, now);
        /* A latched custom-track pick, under the same gate. */
        music_custom_step(flow, map_state_at, now);
        /* A confirmed REMOVE CUSTOM TRACK, on this thread like the
         * pick it can refuse (the latched or playing one). */
        track_remove_check();
        /* A confirmed CHANGE GRAFFITI, on this thread like the
         * picks above: it lands at its safe moment, or lapses.
         * (Defined with the feature's section, below.) */
        grfi_change_step(flow, now, s_pad_down);
        /* An area's soundtrack assignment, on entry, under the same
         * gate -- after the picks, whose precedence it checks. */
        music_district_step(flow, map_state_at, now);
        /* The custom hand-back: a non-looping custom that ended
         * gives the area its own music back. */
        music_handback_step(flow, map_state_at, now);
        /* The cutscene watcher: a scene that stopped the music
         * gives the pick back when it ends into silence. */
        music_cutscene_step(flow, map_state_at, now);
        /* The entry guard: a custom live at the mission change must
         * not strand the new area's entry music in silence. */
        music_entry_guard_step(flow, map_state_at, now);
        /* The game's shuffle, reseeded from the clock on entry. */
        shuffle_reseed_step(flow);
        /* Black and White in play: shuffle, HUD hide (item 39). */
        music_pad_step(flow, map_state_at, now);
        /* The Deck location strip's stage, from the same in-play gate. */
        area_stage_step(flow);
        /* The live soul indicator: the mission's challenge, read
         * at its setup and sampled while it runs. */
        soul_live_flow_step(m, flow, now);
        phone_gate_step(flow, flow_mission, map_state_at, now);
        phone_goal_step(flow_mission, now);
        phone_map_step(m, flow, (dk_menu_phone_on() || dk_menu_page_pause() || dk_menu_page_brief()) && __atomic_load_n(&s_phone_play_ms, __ATOMIC_ACQUIRE), now);
        /* A latched restart-to-title request (Cheats batch 1). */
        cheats_restart_step(flow, flow_mission);
        /* JSRF_GMVAR_SET="t:idx=val[,idx=val...]" (test only): write game
         * manager variables (+0x7868 + 4*idx) once, at t seconds. */
        { static int gs = -1; static double gt; static char spec[256];
          if (gs < 0) {
              const char *e = getenv("JSRF_GMVAR_SET"); const char *c;
              gs = 0;
              if (e && (c = strchr(e, ':')) != NULL) { gt = atof(e); snprintf(spec, sizeof spec, "%s", c + 1); gs = 1; }
          }
          if (gs == 1 && pad_now() >= gt) {
              uint32_t gm = *(uint32_t *)(m + 0x0022FCE0u);
              char *p = spec;
              gs = 2;
              while (xbox_guest_span(gm, 0x7868u + 4u * 0x800u) && p && *p) {
                  char *end; uint32_t idx = (uint32_t)strtoul(p, &end, 0), val;
                  if (*end != '=') break;
                  val = (uint32_t)strtoul(end + 1, &end, 0);
                  if (idx < 0x800) {
                      fprintf(stderr, "[GMVAR] t=%.1f var %03X: %08X -> %08X\n", pad_now(), idx,
                              *(uint32_t *)(m + gm + 0x7868u + 4u * idx), val);
                      *(uint32_t *)(m + gm + 0x7868u + 4u * idx) = val;
                  }
                  p = (*end == ',') ? end + 1 : NULL;
              }
              xbox_save_protect_arm("JSRF_GMVAR_SET");   /* item 17 */
          } }
        if (init == 1 && pad_now() >= t) {
            /* The way a mission ends: +0x4C/+0x54 the next chapter and
             * number, state 93 creates the next flow (task 0xA, 0x4E9B0)
             * and hands over to it once it has loaded. */
            init = 2;
            fprintf(stderr, "[FLOW] t=%.1f flow %08X: state %u mission %08X -> next %u/%u via state 93\n",
                    pad_now(), flow, *(uint32_t *)(m + flow + 0x5C), *(uint32_t *)(m + flow + 0x58),
                    id >> 16, id & 0xFFFF);
            *(uint32_t *)(m + flow + 0x4C) = id >> 16;
            *(uint32_t *)(m + flow + 0x54) = id & 0xFFFF;
            *(uint32_t *)(m + flow + 0x5C) = 93;
            xbox_save_protect_arm("JSRF_FLOW_GOTO");   /* item 17 */
        }
        { static int ms_init = -1; static uint32_t ms_id; static uint32_t ms_done;
          uint32_t st = *(uint32_t *)(m + flow + 0x5C);
          if (ms_init < 0) { const char *e = getenv("JSRF_MSCRIPT_DUMP"); ms_init = e ? 1 : 0; ms_id = e ? (uint32_t)strtoul(e, NULL, 0) : 0; }
          /* at 14 before the setup runs, and at the first 15 after a 19 --
           * once the event's own flags have been set */
          if (ms_init && *(uint32_t *)(m + flow + 0x58) == ms_id) {
              if (st == 19) ms_done |= 2;
              if ((st == 14 && !(ms_done & 1)) || (st == 15 && (ms_done & 6) == 2)) {
                  ms_done |= st == 14 ? 1 : 4;
                  mscript_dump(flow, st);
              }
          } }
        /* Widescreen by scene: the title (mission 0x5A, the opening, the
         * attract demo and its menu) stays 4:3, pillarboxed -- its opening
         * is a composition drawn for a 4:3 screen: widened, its bars and its
         * giant logo come apart (some are overlays and are squeezed, some
         * are not, and black stripes open between them), and its overlays
         * park things just past the 4:3 edges. JSRF_WIDE_TITLE=1 widens it
         * anyway, to look. Every mission after it is widened. A flow
         * handing over to the next one (states 93/94) has no say. */
        { uint32_t mi = *(uint32_t *)(m + flow + 0x58), st = *(uint32_t *)(m + flow + 0x5C);
          if (st != 93 && st != 94) {
              static int title_wide = -1;
              int want;
              if (title_wide < 0) {
                  const char *e = getenv("JSRF_WIDE_TITLE");
                  title_wide = e ? (e[0] == '0' ? 0 : 1) : 2;   /* 2: unset */
              }
              s_wm_title_mission = (mi == 0x5Au);
              /* Widescreen menus: the title's mission is a wide scene
               * too -- its bars are marked across and its press-start
               * pack is laid out (port/widescreen_menus.h) -- unless
               * JSRF_WIDE_TITLE=0 keeps the title 4:3. */
#if defined(JSRF_DEKO3D)
              want = (mi != 0x5Au) || title_wide == 1
                  || (title_wide != 0 && wide_menus_on());
              /* Hold43: a hold site stamps a 50 ms window; while it is
               * fresh the screen stays 4:3 whatever the mission says.
               * The write below is unconditional: the gate as written
               * only wrote on want-change, so a hold site's scene-0
               * write would otherwise stick after the menu ended. */
              if (pad_now() < s_ws_hold_until)
                  want = 0;
              if (want != s_wide_scene_said) {
                  s_wide_scene_said = want;
                  if (wide_log_on())
                      fprintf(stderr, "[WIDE] t=%.1f mission %08X: %s\n", pad_now(), mi,
                              want ? "widened" : "kept 4:3 (pillarboxed)");
              }
              ws_scene_write(want);
              if (want && s_ws_held) {
                  s_ws_held = 0;
                  fprintf(stderr, "[WS] widescreen again\n");
              }
#else
              want = (mi != 0x5Au) || title_wide == 1
                  || (title_wide != 0 && wide_menus_on());
              if (want != s_wide_scene_said) {
                  s_wide_scene_said = want;
                  nv2a_set_wide_scene(want);
                  if (wide_log_on())
                      fprintf(stderr, "[WIDE] t=%.1f mission %08X: %s\n", pad_now(), mi,
                              want ? "widened" : "kept 4:3 (pillarboxed)");
              }
#endif
          } }
        if (ws43_log_on()) {
            uint32_t st = *(uint32_t *)(m + flow + 0x5C), mi = *(uint32_t *)(m + flow + 0x58);
            if (st != s_ws43_flow_state || mi != s_ws43_flow_mission)
                fprintf(stderr, "[WS43] t=%.2f flow state %u mission %08X\n", pad_now(), st, mi);
            s_ws43_flow_state = st;
            s_ws43_flow_mission = mi;
        }
        if (log_on && *(uint32_t *)(m + flow + 0x5C) != last_state) {
            last_state = *(uint32_t *)(m + flow + 0x5C);
            fprintf(stderr, "[FLOW] t=%.1f state %u mission %08X\n", pad_now(), last_state,
                    *(uint32_t *)(m + flow + 0x58));
        }
        /* Cheats batch 1, item 3 Stage 0 census (S3 section 4.1):
         * JSRF_FLOW_CENSUS=1 samples the title mission's state and
         * its delay counter (+0xFC0) on every state change and every
         * quarter second, so a boot's warning state and its timer can
         * be named from the log alone. Log-only; nothing is written. */
        { static int fc_on = -1; static uint32_t fc_state = 0xFFFFFFFFu; static double fc_at;
          if (fc_on < 0) fc_on = getenv("JSRF_FLOW_CENSUS") ? 1 : 0;
          if (fc_on && *(uint32_t *)(m + flow + 0x58) == 0x5Au) {
              uint32_t st = *(uint32_t *)(m + flow + 0x5C);
              double tn = pad_now();
              if (st != fc_state || tn - fc_at >= 0.25) {
                  fprintf(stderr, "[FLOWCENSUS] t=%.2f state %u timer %u (0x%X)\n",
                          tn, st, *(uint32_t *)(m + flow + 0xFC0u),
                          *(uint32_t *)(m + flow + 0xFC0u));
                  fc_state = st; fc_at = tn;
              }
          } }
    }
    ach_probe_tick();   /* Achievements probe: read-only, off unless RECOMP_ACH_PROBE=1 */
    ach_runtime_tick(); /* Achievements runtime: inert unless RECOMP_ACHIEVEMENTS=1 */
    sub_00051FC0_gen();
    { uint32_t menu = skater_swap_after(m, flow), was = g_ecx;
      if (menu) {
          g_ecx = menu;   /* the pause screen's own "select" */
          guest_call_cdecl(sub_00078CC0, 0x00079740u, 0, NULL);
          g_ecx = was;
      } }
}

/* ---- Hold43: 4:3 screens ----------------------------------------------------
 * Character select, VS setup and graffiti select hold the
 * scene at 4:3 while they run: a per-frame scene-state write plus a 50 ms
 * window the scene gate honours. The title stays pillarboxed via the
 * existing scene gate -- no new code there. */
static int ws_hold_on(void)
{
    /* Env latch + squeeze mode only, deliberately NOT the live wide scene:
     * the second menu frame would see scene 0 and flicker. */
    return nv2a_ws_hold43_on() && nv2a_ws_true_wide();
}

static int wide_menus_on(void);

static void ws_hold43(const char *site)
{
    /* Widescreen menus: with RECOMP_WIDE_MENUS on the hold stands down --
     * the menus are laid out or filled for the wide screen instead of
     * held at 4:3. PR #53's band is what makes this safe on deko3d: its
     * 128 and 512 render targets count as boost only while a boost is
     * live, so the character select's preview isn't squeezed twice. */
    if (wide_menus_on())
        return;
    if (!ws_hold_on())
        return;
    s_ws_hold_until = pad_now() + 0.05;
    ws_scene_write(0);
    if (!s_ws_held) {
        s_ws_held = 1;
        fprintf(stderr, "[WS] 4:3 screen: shown 4:3 (site %s)\n", site);
    }
}

#define WS_HOLD43(name) \
    extern void name##_gen(void); \
    void name(void) \
    { \
        list_menu_stamp(); \
        ws_hold43(#name); \
        name##_gen(); \
    }
/* One per line as well as inside the macro: the pipeline's manual_scan finds
 * wrapped functions by these declarations, and emits each body as sub_X_gen
 * only if it sees one. */
extern void sub_00077730_gen(void);
extern void sub_0011AC50_gen(void);
extern void sub_0007D100_gen(void);
extern void sub_0007CFE0_gen(void);
/* Menu frame start is NOT a hold site: sub_00077730 runs every frame
 * of the pause/garage menus, the music menu and the map, and holding it
 * at 4:3 pillarboxed the picture whenever the menu opened (the bar in
 * the Nov 30 hands-on session, Hold43 episode 2). The forwarding
 * wrapper stays: the generated body is emitted as sub_00077730_gen
 * because the extern declaration above is present, and the dispatch
 * table calls sub_00077730, so a plain wrapper is what keeps the symbol
 * contract under SKIP_RECOMP=1. A full regen would let this wrapper go
 * away. */
/* RECOMP_WS_HOLD_MENU=1 makes it one again, for a flight that grades the
 * map and pause menu at 4:3 against the session that turned it down; off by
 * default, and only under true wide like every hold. */
static int ws_hold_menu_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("RECOMP_WS_HOLD_MENU"); on = e && e[0] == '1'; }
    return on;
}
void sub_00077730(void)
{
    list_menu_stamp();
    if (ws43_log_on()) {
        double now = pad_now();
        if (s_ws43_menu_at < 0.0 || now - s_ws43_menu_at > 0.5)
            fprintf(stderr, "[WS43] t=%.2f menu frame (sub_00077730) running, flow state %u mission %08X\n",
                    now, s_ws43_flow_state, s_ws43_flow_mission);
        s_ws43_menu_at = now;
    }
    if (ws_hold_menu_on())
        ws_hold43("sub_00077730");
    sub_00077730_gen();
}

/* Character select is a hold site AND a plain menu
 * (port/widescreen_menus.h): the stamp and the hold stay (the hold
 * stands down under RECOMP_WIDE_MENUS, in ws_hold43 above), and its
 * frames are filled like the other plain menus'. */
void sub_0011AC50(void)
{
    int began;
    list_menu_stamp();
    ws_hold43("sub_0011AC50");
    began = widescreen_menus_fill((const uint8_t *)g_xbox_mem_offset,
                                  WIDE_PLAIN_CHARACTERS, g_ecx, 0,
                                  wide_menus_on() && nv2a_wide_scene());
    sub_0011AC50_gen();
    widescreen_menus_fill_end(began);
}
WS_HOLD43(sub_0007D100)   /* VS setup */
WS_HOLD43(sub_0007CFE0)   /* graffiti select */

/* ---- The graffiti counter's marker: the ReadMisc wrap -------------------
 * FileManager::ReadMisc (0x2F7F0, thiscall: this, file, misc) builds
 * the Misc file's models. Its caller frees the file image as soon as
 * it returns (the state machine at 0x3010F calls it and then releases
 * the buffer), so the marker models -- Misc items 6 to 10, one per tag
 * size -- can only be read inside the call, after the generated
 * original has run: its RelocateModels has then made every node and
 * mesh pointer an absolute guest address. The wrap resets the kit's
 * copies at its head (hk_marker_reset: a Misc load replaces them, and
 * Misc is global, never reloaded per area), calls the original, then
 * walks the file's section 3 and hands each item's node tree to
 * hk_marker_load_guest, which copies the shape into host memory.
 * Nothing is read from the guest after this returns, so the freed
 * pages cannot bite later. Checked before adding: nothing else wraps
 * 0x2F7F0 -- no plain sub_0002F7F0 anywhere, and recomp_lookup_manual
 * has no hook for it. */
extern void sub_0002F7F0_gen(void);

/* The kit links only where the menu composite does (Android, Switch,
 * a GL build with the Encore menu: port/CMakeLists.txt beside
 * ach_card.c). A plain desktop build, the Mac one included, has no
 * dk_hudkit.c, so the two entry points are weak there and the wrap
 * reads nothing when they are absent. */
#if defined(__GNUC__) || defined(__clang__)
#pragma weak hk_marker_reset
#pragma weak hk_marker_load_guest
#pragma weak hk_marker_load_picture
#define MISC_MARKER_KIT (hk_marker_reset && hk_marker_load_guest)
#define MISC_MARKER_PICTURE (MISC_MARKER_KIT && hk_marker_load_picture)
#else
#define MISC_MARKER_KIT 1
#define MISC_MARKER_PICTURE 1
#endif

/* The kit's read callback: the span check plus the page-readable
 * bitmap, then the copy out of guest RAM. */
static int misc_marker_read(void *ctx, uint32_t addr, void *dst, uint32_t n)
{
    (void)ctx;
    if (!xbox_guest_readable(addr, n))
        return 1;
    memcpy(dst, (const uint8_t *)g_xbox_mem_offset + addr, n);
    return 0;
}

static uint32_t misc_marker_u32(uint32_t addr, int *ok)
{
    uint32_t v = 0;
    if (misc_marker_read(NULL, addr, &v, 4))
        *ok = 0;
    return v;
}

/* One line per item on what the marker draws with besides its
 * triangles: the 0.2.34 log showed every item is two nodes and ten
 * triangles, too few to be a ring with a letter, so the letter is most
 * likely in a picture on a flat card (drawMode 5 draws per-part
 * materials, billboard mode 6 among them). Counts and texture keys only,
 * never pixels. Layout (matched decompilation): MiscFiles.sectionCopies
 * at +0x3C, models at +0x84 (one Progress per item; its drawKind at
 * +0x14, drawMode at +0x10, partTextures at +0x60 -- the copy of the
 * item's section 2 entry: a count, then texture keys); a node's
 * texture list at +0x04 and count at +0x6C, its parts at +0x70 and
 * count at +0x74; a mesh's flags at +0x08 and vertex count at +0x04. */
static void misc_marker_pictures(uint32_t misc, const uint32_t roots[5])
{
    int j;
    if (!misc)
        return;
    for (j = 6; j <= 10; j++) {
        int ok = 1, k, n;
        uint32_t prog = misc_marker_u32(misc + 0x84 + (uint32_t)j * 4, &ok);
        uint32_t copy = misc_marker_u32(misc + 0x3C + (uint32_t)j * 4, &ok);
        uint32_t mode = 0, kind = 0, ptex = 0, cnt = 0, keys[4] = { 0, 0, 0, 0 };
        uint32_t node = roots[j - 6];
        char nodes_txt[160];
        size_t at = 0;
        if (!ok)
            continue;
        if (prog) {
            mode = misc_marker_u32(prog + 0x10, &ok);
            kind = misc_marker_u32(prog + 0x14, &ok);
            ptex = misc_marker_u32(prog + 0x60, &ok);
        }
        if (copy) {
            int okc = 1;
            cnt = misc_marker_u32(copy, &okc);
            for (k = 0; okc && k < 4 && (uint32_t)k < cnt; k++)
                keys[k] = misc_marker_u32(copy + 4 + (uint32_t)k * 4, &okc);
        }
        nodes_txt[0] = 0;
        /* the item's nodes in array order (the tree is two nodes) */
        for (n = 0; node && n < 4; n++) {
            int okn = 1;
            uint32_t nd = node + (uint32_t)n * 0x80, mesh, texn, parts, mflags = 0, mverts = 0;
            mesh = misc_marker_u32(nd, &okn);
            texn = misc_marker_u32(nd + 0x6C, &okn);
            parts = misc_marker_u32(nd + 0x74, &okn);
            if (!okn)
                break;
            if (mesh) {
                mflags = misc_marker_u32(mesh + 0x08, &okn);
                mverts = misc_marker_u32(mesh + 0x04, &okn);
            }
            at += (size_t)snprintf(nodes_txt + at, sizeof nodes_txt - at,
                                   "%s[mesh %s, %u verts, flags %08X, %u textures, %u parts]",
                                   n ? " " : "", mesh ? "yes" : "no", mverts, mflags, texn, parts);
            if (at >= sizeof nodes_txt)
                break;
            if (!misc_marker_u32(nd + 0x64, &okn) && !misc_marker_u32(nd + 0x60, &okn) && n >= 1)
                break;   /* the last node of the array the tree reaches */
        }
        fprintf(stderr, "[MARKER] item %d pictures: drawMode %u, drawKind %u, part list %s, %u keys (%08X %08X %08X %08X); nodes %s\n",
                j, mode, kind, ptex ? "yes" : "no", cnt, keys[0], keys[1], keys[2], keys[3], nodes_txt);
    }
}

/* The texture record for key among the Misc file's own textures: its
 * top-level sections 0 and 1 hold texture records (ReadMisc hands each
 * to CTextureSlots::ParseTexture, matched decompilation 0x2F7F0), each
 * entry's data offset at +0x00 and next offset at +0x04 counted from its
 * section's base, size at +0x08. 0 when the file does not hold it. */
static uint32_t misc_texture_record(uint32_t file, uint32_t key)
{
    int ok = 1, idx;
    uint32_t count = misc_marker_u32(file + 4, &ok), entry = file + 0x10;
    for (idx = 0; ok && idx < 2 && (uint32_t)idx < count; idx++) {
        uint32_t off = misc_marker_u32(entry, &ok), size = misc_marker_u32(entry + 8, &ok);
        if (ok && size) {
            uint32_t sec = file + off, n = misc_marker_u32(sec + 4, &ok), e = sec + 0x10, j;
            for (j = 0; ok && j < n && j < 16; j++) {
                int oke = 1;
                uint32_t eoff = misc_marker_u32(e, &oke), esize = misc_marker_u32(e + 8, &oke), next;
                if (oke && esize && misc_marker_u32(sec + eoff, &oke) == key && oke)
                    return sec + eoff;
                next = misc_marker_u32(e + 4, &oke);
                if (!oke || !next)
                    break;
                e = sec + next;
            }
        }
        {
            uint32_t next = misc_marker_u32(entry + 4, &ok);
            if (!ok || !next)
                break;
            entry = file + next;
        }
    }
    return 0;
}

/* An item whose model is not the ring (0.2.35: two boxes carrying the
 * marker as a picture) is read from its part textures instead: the
 * item's section 2 copy (MiscFiles +0x3C) is a count, then texture keys;
 * the first key whose record makes a usable mask fills the item. */
static int misc_marker_picture(uint32_t file, uint32_t misc, int j)
{
    int ok = 1, k;
    uint32_t copy = misc_marker_u32(misc + 0x3C + (uint32_t)j * 4, &ok), cnt;
    if (!ok || !copy)
        return 0;
    cnt = misc_marker_u32(copy, &ok);
    for (k = 0; ok && k < 4 && (uint32_t)k < cnt; k++) {
        uint32_t key = misc_marker_u32(copy + 4 + (uint32_t)k * 4, &ok), rec;
        if (!ok)
            break;
        rec = misc_texture_record(file, key);
        if (!rec) {
            fprintf(stderr, "[MARKER] item %d picture %08X: no record for it in the Misc file\n", j, key);
            continue;
        }
        if (hk_marker_load_picture(misc_marker_read, NULL, rec, j, NULL))
            return 1;
    }
    return 0;
}

static void misc_marker_load(uint32_t file, uint32_t misc)
{
    int ok = 1, idx, j;
    uint32_t count = misc_marker_u32(file + 4, &ok);
    uint32_t entry = file + 0x10, sec = 0, scount = 0;
    uint32_t roots[5];
    memset(roots, 0, sizeof roots);

    /* The file's top-level section table heads the file (count at
     * +0x04, first entry at +0x10); entries hold their data offset at
     * +0x00, chain by their +0x04 next offset from the table's base,
     * and carry their size at +0x08 -- ReadMisc's own walk of it.
     * Section 3 is the models. */
    for (idx = 0; ok && idx < 16 && (uint32_t)idx < count; idx++) {
        uint32_t next;
        if (idx == 3) {
            if (misc_marker_u32(entry + 8, &ok))
                sec = file + misc_marker_u32(entry, &ok);
            break;
        }
        next = misc_marker_u32(entry + 4, &ok);
        if (!ok || !next)
            break;
        entry = file + next;
    }
    if (!ok)
        sec = 0;
    if (sec) {
        uint32_t p = sec + 0x10;
        scount = misc_marker_u32(sec + 4, &ok);
        if (!ok)
            sec = 0;
        /* One pass over the section's own chain, keeping items 6..10:
         * an item's node tree heads its data block, at +0x10. */
        for (j = 0; sec && j <= 10 && (uint32_t)j < scount; j++) {
            uint32_t next;
            if (j >= 6) {
                int okj = 1;
                uint32_t size = misc_marker_u32(p + 8, &okj);
                uint32_t off = misc_marker_u32(p, &okj);
                if (okj && size)
                    roots[j - 6] = sec + off + 0x10;
            }
            if (j == 10)
                break;
            next = misc_marker_u32(p + 4, &ok);
            if (!ok || !next)
                break;   /* the chain ends: later items are absent */
            p = sec + next;
        }
    }
    /* Every item gets its call, present or not, so the kit logs its
     * one [MARKER] line per item for this Misc load. */
    for (j = 6; j <= 10; j++)
        if (!hk_marker_load_guest(misc_marker_read, NULL, roots[j - 6], j, NULL)
            && misc && MISC_MARKER_PICTURE)
            misc_marker_picture(file, misc, j);
    misc_marker_pictures(misc, roots);
}

void sub_0002F7F0(void)
{
    uint32_t file = GARG(1);   /* ReadMisc(this, file, misc) */
    uint32_t misc = GARG(2);
    if (!MISC_MARKER_KIT) {    /* no Deck kit in this build */
        sub_0002F7F0_gen();
        return;
    }
    hk_marker_reset();
    sub_0002F7F0_gen();
    if (file)
        misc_marker_load(file, misc);
}

/* ---- D4: BRIGHTNESS and the captured game ramp --------------------
 * The row's value and the ramp the gamma wrap below captures, for
 * the renderers' post passes (port/brightness.h has the maths).
 * The brightness is kept in hundredths so it crosses threads as
 * one atomic int; RECOMP_BRIGHTNESS seeds it, the saved brightness
 * under it, and the row pushes it. */
static uint8_t  s_game_ramp[768];           /* red, green, blue tables */
static volatile int s_game_ramp_ident = 1;  /* identity until a ramp says otherwise */
static volatile unsigned s_game_ramp_ver;   /* bumps when a different ramp lands */
static int s_game_ramp_said;                /* the one-time non-identity log */
static volatile int s_brightness_centi = -1; /* -1 = unpushed */

void encore_brightness_set(float b)
{
    int c = (int)(b * 100.0f + (b >= 0.0f ? 0.5f : -0.5f));
    if (c < 70) c = 70;
    if (c > 150) c = 150;
    __atomic_store_n(&s_brightness_centi, c, __ATOMIC_RELEASE);
}

float encore_brightness_value(void)
{
    int c = __atomic_load_n(&s_brightness_centi, __ATOMIC_ACQUIRE);
    if (c < 0) {
        const char *e = getenv("RECOMP_BRIGHTNESS");
        if (e) {
            float b = (float)atof(e);
            if (b < 0.70f) b = 0.70f;
            if (b > 1.50f) b = 1.50f;
            c = (int)(b * 100.0f + 0.5f);
        } else {
            /* The saved brightness, on first use: a restart acts
             * on the file before the menu has ever opened (the
             * default is the same 1.00 the variable's absence
             * always meant). */
            c = lazy_cfg_int(NULL, "brightness", 100);
            if (c < 70) c = 70;
            if (c > 150) c = 150;
        }
        __atomic_store_n(&s_brightness_centi, c, __ATOMIC_RELEASE);
    }
    return c / 100.0f;
}

int encore_game_ramp_identity(void)
{ return __atomic_load_n(&s_game_ramp_ident, __ATOMIC_ACQUIRE); }

unsigned encore_game_ramp_version(void)
{ return __atomic_load_n(&s_game_ramp_ver, __ATOMIC_ACQUIRE); }

void encore_game_ramp_copy(uint8_t out[768]) { memcpy(out, s_game_ramp, 768); }

/* ---- sub_0018E584: D3D's DAC gamma-ramp upload (CMiniport, runs in the
 * vblank DPC via sub_00193D10 when a SetGammaRamp is pending): writes the
 * 256-entry red, green and blue tables (768 bytes at the argument) to the
 * VGA DAC ports 0x6813C8/9 -- which on the console the display applies at
 * scan-out. JSRF_GAMMA_LOG=1: log each ramp (identity or not, samples). */
extern void sub_0018E584_gen(void);
void sub_0018E584(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_GAMMA_LOG") ? 1 : 0;
    if (on) {
        uint8_t *m = (uint8_t *)g_xbox_mem_offset;
        uint32_t p = GARG(1);
        if (xbox_guest_span(p, 0x300u)) {
            const uint8_t *r = m + p;
            int i, c, ident = 1;
            for (c = 0; c < 3; c++) for (i = 0; i < 256; i++) if (r[c * 256 + i] != i) ident = 0;
            fprintf(stderr, "[GAMMA] t=%.2f ramp at %08X from %08X: %s |", pad_now(), p, GARG(0), ident ? "identity" : "NOT identity");
            for (c = 0; c < 3; c++) {
                static const int at[] = { 0, 16, 32, 64, 96, 128, 160, 192, 224, 255 };
                fprintf(stderr, " %c:", "RGB"[c]);
                for (i = 0; i < 10; i++) fprintf(stderr, " %u", r[c * 256 + at[i]]);
            }
            fprintf(stderr, "\n");
            fflush(stderr);
        }
    }
    {   /* D4: capture the ramp for the renderers, logged or not: a
         * different table bumps the version, and the first one that
         * is not the identity is said once -- it should be identity
         * in normal play, so a real one is worth a line. */
        uint8_t *m = (uint8_t *)g_xbox_mem_offset;
        uint32_t p = GARG(1);
        if (xbox_guest_span(p, 0x300u)) {
            const uint8_t *r = m + p;
            if (memcmp(r, s_game_ramp, 0x300) != 0) {
                int ident = brightness_ramp_is_identity(r);
                memcpy(s_game_ramp, r, 0x300);
                __atomic_store_n(&s_game_ramp_ident, ident, __ATOMIC_RELEASE);
                __atomic_add_fetch(&s_game_ramp_ver, 1u, __ATOMIC_ACQ_REL);
                if (!ident && !s_game_ramp_said) {
                    s_game_ramp_said = 1;
                    fprintf(stderr, "[GAMMA] non-identity ramp captured; the post pass applies it (D4)\n");
                    fflush(stderr);
                }
            }
        }
    }
    sub_0018E584_gen();
}

/* ---- sub_00118650: the file path builder (D3) -------------------------
 *
 * The builder (decomp func_00118650) sprintf's "%s%s" -- the string
 * its prefix pointer at 0x00224FE0 names, then entry `index` of a
 * table of 57 names per set -- into the buffer at 0x002589F8 and
 * returns that buffer. The player loaders hand it the sound bank
 * id from the player sound map (0x001EE6B8), entry 7 (YoyoB:
 * NT 3000) holding 0x13, Yoyo's own bank: NT 3000 speaks with
 * Yoyo's voice, and the shared bank is freed when NT 3000 leaves
 * after the chapter 7 garage, silencing Yoyo.
 *
 * D3 gives NT 3000 the bank his disc already carries: pv_yoyob.dat
 * in Media/Sounds/SE, under the free bank id 57. The bank record
 * table at 0x00224ED8 has 57 entries, so id 57's record pointer is
 * the first word of the fallback table at 0x00224FBC -- a bank
 * built with id 57 reads the fallback records and no table grows.
 * (Checked against the decomp before shipping: the only readers of
 * the sound map are the two player loaders, both feeding this
 * builder and the bank loader; the only readers of the record
 * table are the bank constructor and the play path, both of which
 * take the fallback for an out-of-range id the same way; and the
 * name table's only reader is this builder, which the wrap covers.
 * No other per-bank array sized 57 is read with the id.)
 *
 * Two halves, one live flag:
 *  - voice_fix_boot_check (called from the sound manager's update
 *    below, once the game has settled) writes 57 into entry 7 --
 *    but only with the row on AND pv_yoyob.dat really on the disc,
 *    resolved through the file layer's own path translation. No
 *    file: one log line, the map left alone, the flag stays down.
 *  - The wrap: id 57 with the flag up is built here, the same
 *    "%s%s" join into the same buffer, the name pv_yoyob.dat.
 *    Every other call -- and every call with the flag down -- goes
 *    to the generated body untouched, so the stock game is exact.
 */
static volatile int s_voice_fix_row = -1;   /* the row's value; -1 = unpushed */
static volatile int s_voice_fix_live;       /* the boot check's verdict */
static volatile int s_voice_fix_logged;     /* the first routed call has logged its path */

void encore_voice_fix_set_enabled(int on)
{ __atomic_store_n(&s_voice_fix_row, on ? 1 : 0, __ATOMIC_RELEASE); }

int encore_voice_fix_enabled(void)
{
    int v = __atomic_load_n(&s_voice_fix_row, __ATOMIC_ACQUIRE);
    if (v < 0) {
        /* The variable, else the saved voice_fix, else ON -- on
         * first use, so a saved OFF acts from this start, not
         * from the first menu open. */
        v = lazy_cfg_int("RECOMP_VOICE_FIX", "voice_fix", 1) != 0;
        __atomic_store_n(&s_voice_fix_row, v, __ATOMIC_RELEASE);
    }
    return v;
}

/* Is pv_yoyob.dat on the disc? Through xbox_translate_path, the
 * file layer's own translation (src/kernel/kernel_path.c), then a
 * plain host open. The host path is wide on Windows, bytes else. */
#if defined(_WIN32)
extern int xbox_translate_path(const char *, wchar_t *, unsigned int);
#else
extern int xbox_translate_path(const char *, char *, unsigned int);
extern int xbox_mods_lookup(const char *host_path, char *out, size_t out_n);
#endif
static int voice_fix_file_present(void)
{
#if defined(_WIN32)
    wchar_t host[1024];
    FILE *f;
    if (!xbox_translate_path(VOICE_FIX_GUEST_PATH, host, 1024)) return 0;
    f = _wfopen(host, L"rb");
#else
    char host[1024];
    FILE *f;
    if (!xbox_translate_path(VOICE_FIX_GUEST_PATH, host, 1024)) return 0;
    f = fopen(host, "rb");
#endif
    if (!f) return 0;
    fclose(f);
    return 1;
}

/* Part of a file for the phone (phone_tags.h), by the same road. */
uint8_t *phone_file_part(const char *guest_path, size_t at, size_t len, size_t *n)
{
    uint8_t *b = NULL;
    long end;
    FILE *f;
#if defined(_WIN32)
    wchar_t host[1024];
    if (!xbox_translate_path(guest_path, host, 1024)) return NULL;
    f = _wfopen(host, L"rb");
#else
    char host[1024], pack[1024];
    if (!xbox_translate_path(guest_path, host, 1024)) return NULL;
    /* A pack in the mods folder stands in for a game file here too, as it
     * does when the game opens it (kernel_mods.c). */
    f = fopen(xbox_mods_lookup(host, pack, sizeof pack) ? pack : host, "rb");
#endif
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (end = ftell(f)) > 0 && (size_t)end > at && fseek(f, (long)at, SEEK_SET) == 0) {
        if (len > (size_t)end - at) len = (size_t)end - at;
        b = (uint8_t *)malloc(len);
        if (b && (*n = fread(b, 1, len, f)) != len) { free(b); b = NULL; }
    }
    fclose(f);
    return b;
}

/* A file of the disc for the phone's map (phone_map.h), whole. */
uint8_t *phone_map_file(const char *guest_path, size_t *n)
{
    const size_t most = 32u << 20;
    uint8_t *b = phone_file_part(guest_path, 0, most, n);
    if (b && *n == most) { free(b); b = NULL; }     /* no map of the game's is near it */
    return b;
}

/* Once, a few seconds in (the point the graffiti boot check proved
 * the game answers): the write itself. With the row off the check
 * stays armed, so turning the row on starts the fix from the next
 * start of a character load -- the map is read when a player loads,
 * not per frame. */
static void voice_fix_boot_check(void)
{
    static int done;
    if (done) return;
    if (!encore_voice_fix_enabled()) return;    /* stays armed */
    if (s_game_frames < 180) return;
    done = 1;
    if (!voice_fix_file_present()) {
        fprintf(stderr, "[VOICEFIX] pv_yoyob.dat is not in Media/Sounds/SE "
                        "on this disc; NT 3000 keeps Yoyo's bank and the "
                        "sound map is left alone\n");
        return;
    }
    if (!xbox_guest_span(VOICE_FIX_ENTRY_VA, 4u)) return;
    *(uint32_t *)((uint8_t *)g_xbox_mem_offset + VOICE_FIX_ENTRY_VA) = VOICE_FIX_NEW_ID;
    __atomic_store_n(&s_voice_fix_live, 1, __ATOMIC_RELEASE);
    fprintf(stderr, "[VOICEFIX] NT 3000 speaks with his own bank "
                    "(pv_yoyob.dat, bank 57)\n");
}

extern void sub_00118650_gen(void);
void sub_00118650(void)
{
    if (voice_fix_route((int)GARG(1),
                        __atomic_load_n(&s_voice_fix_live, __ATOMIC_ACQUIRE))) {
        uint8_t *m = (uint8_t *)g_xbox_mem_offset;
        uint32_t prefix_va = MEM32(VOICE_FIX_PREFIX_PTR_VA);
        const char *prefix = (prefix_va && xbox_guest_span(prefix_va, 1u))
                             ? (const char *)(m + prefix_va) : "";
        voice_fix_join((char *)(m + VOICE_FIX_PATH_BUF_VA), 0x100,
                       prefix, VOICE_FIX_FILE);
        /* The first routed call names the path it built, once
         * (Review 2): the join is the one artefact a log can check
         * the routing against. */
        if (!__atomic_exchange_n(&s_voice_fix_logged, 1, __ATOMIC_ACQ_REL))
            fprintf(stderr, "[VOICEFIX] built %s\n",
                    (const char *)(m + VOICE_FIX_PATH_BUF_VA));
        g_eax = VOICE_FIX_PATH_BUF_VA;
        g_esp += 4;   /* ret: pop the return address (cdecl: the caller cleans the argument) */
        return;
    }
    sub_00118650_gen();
}

/* ---- sub_001678F0: the input device's SetProperty (D2) ---------------
 *
 * The game's input setup (sub_001638D0) sets the axis dead zone by
 * calling this, slot 6 of the device wrapper, with the property
 * passed as the value 5 and a 0x14-byte block: size 0x14, header
 * size 0x10, object 0, how 0 (by device, every axis), and the value
 * 2500 -- 25% of the 10000 scale. The poll (sub_00167180) then
 * zeroes each axis separately below 2500 * 32767 / 10000 counts: a
 * square dead zone a quarter of the stick's travel deep.
 *
 * D2 does the dead zone on the host instead, round and rescaled
 * (port/stick_feel.h, in the pad bridge), so the property the game
 * is handed is 0 -- no guest dead zone at all. ORIGINAL STICK
 * hands it the stock 2500 again and turns the host shaping off, so
 * the game plays exactly as it always did. Any other property, and
 * any block that is not the dead zone's shape, passes untouched.
 * (encore_stick_original is declared by stick_feel.h, above.) */
extern void sub_001678F0_gen(void);
void sub_001678F0(void)
{
    if (GARG(1) == 5u) {                    /* the dead zone property */
        uint32_t hdr = GARG(2);
        if (xbox_guest_span(hdr, 0x14u)) {
            uint32_t *f = (uint32_t *)((uint8_t *)g_xbox_mem_offset + hdr);
            if (f[0] == 0x14u && f[1] == 0x10u)
                f[4] = (uint32_t)stick_guest_deadzone(
                    encore_stick_original ? encore_stick_original() : 0);
        }
    }
    sub_001678F0_gen();
}

/* ---- the player spawner (test only) --------------------------------------
 *
 * Task 0x1CD5C8's update (sub_000A8370) makes the players: for each of 32
 * slots it reads the game manager's variables (+0x7868 + 4*idx) -- 0x6D+i
 * the spawn request, 0x2D+i, 0x8D+i, 0xAD+i, 0xCD+i -- and the object table
 * (+0x98 + 4*idx) entry 0x0C+i; with a request and no object it builds a
 * player manager (sub_000A6980, vtable 0x1CD570, which builds the player,
 * vtable 0x1CCFF8), then clears 0x6D+i and 0x8D+i. JSRF_PLAYER_LOG=1 logs
 * those (and 0x0D+i, the slot's character: -1 and op 72 makes no player;
 * 0x14D+i) for the first four slots whenever one changes, and every player
 * manager made or destroyed -- to see whether a stage that comes up
 * without a player was never asked for one or lost it. */
static int player_log_on(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_PLAYER_LOG") ? 1 : 0;
    return on;
}
/* The game manager's variable store, sub_000127C0(idx, value) -- with
 * JSRF_PLAYER_LOG, name whoever writes a spawn request (0x6D..0x70). */
static void split_stack_sync(void);
extern void sub_000127C0_gen(void);
void sub_000127C0(void)
{
    if (player_log_on()) {
        uint32_t idx = GARG(1);
        if (idx >= 0x6D && idx <= 0x70) {
            uint8_t *m = (uint8_t *)g_xbox_mem_offset;
            const uint32_t *sp = (const uint32_t *)(m + g_esp);
            int i, n = 0;
            fprintf(stderr, "[PLAYER] t=%.2f set var %03X = %08X from %08X; stack:", pad_now(), idx, GARG(2), GARG(0));
            for (i = 3; i < 160 && n < 10; i++)
                if (sp[i] > 0x11000 && sp[i] < 0x18CB40) { fprintf(stderr, " %08X", sp[i]); n++; }
            fprintf(stderr, "\n");
        }
    }
    sub_000127C0_gen();
    split_stack_sync();
}
extern void sub_000A8370_gen(void);
void sub_000A8370(void)
{
    if (player_log_on()) {
        static uint32_t last[4][7]; static int init;
        uint8_t *m = (uint8_t *)g_xbox_mem_offset;
        uint32_t gm = *(uint32_t *)(m + 0x0022FCE0u), i, k;
        static const uint32_t var[6] = { 0x6D, 0x2D, 0x0D, 0xAD, 0x14D, 0x0B };
        if (!init) { init = 1; memset(last, 0xFF, sizeof last); }
        if (xbox_guest_span(gm, 0x8000u))
            for (i = 0; i < 4; i++) {
                uint32_t now[7];
                for (k = 0; k < 6; k++) now[k] = *(uint32_t *)(m + gm + 0x7868u + 4u * (var[k] + (k < 5 ? i : 0)));
                now[6] = *(uint32_t *)(m + gm + 0x98u + 4u * (0x0Cu + i));
                if (memcmp(now, last[i], sizeof now)) {
                    fprintf(stderr, "[PLAYER] t=%.2f slot %u: req(6D) %08X 2D %08X char(0D) %08X AD %08X 14D %08X | obj(0C) %08X | var0B %08X\n",
                            pad_now(), i, now[0], now[1], now[2], now[3], now[4], now[6], now[5]);
                    memcpy(last[i], now, sizeof now);
                }
            }
    }
    sub_000A8370_gen();
}
extern void sub_000A6980_gen(void);
void sub_000A6980(void)
{
    if (player_log_on())
        fprintf(stderr, "[PLAYER] t=%.2f create manager %08X (args %08X %08X %08X %08X) from %08X\n",
                pad_now(), g_ecx, GARG(1), GARG(2), GARG(3), GARG(4), GARG(0));
    sub_000A6980_gen();
}
extern void sub_000A6110_gen(void);
void sub_000A6110(void)
{
    if (player_log_on())
        fprintf(stderr, "[PLAYER] t=%.2f destroy manager %08X from %08X\n", pad_now(), g_ecx, GARG(0));
    sub_000A6110_gen();
}

/* ---- [BGM]: watch the sound manager's BGM bookkeeping --------------------
 *
 * Why a watcher, when the natural shape is a wrapper apiece on
 * sub_00116F50 (PlayBGM), sub_00116AB0 (PlayStream) and sub_00117350
 * (the stage dispatcher)? Those three have no _gen twins in the
 * generated code and no entry hooks -- tools/recomp/manual_scan.py
 * only renames a function when recomp_manual.c already wrapped it at
 * generation time, and none of the three was -- and their callers
 * reach them by direct RECOMP_ABI_CALL, which never consults
 * recomp_lookup_manual. A plain-name definition here would
 * duplicate-link against the generated body, and regenerating the
 * tree for three log lines is not a trade worth making. What can be
 * observed without touching them is everything they write:
 *
 *   +0x9C  the current BGM id -- written by PlayBGM's flip path and
 *          by the dispatcher's direct-PlayStream path (which also
 *          stamps the channel state and gain itself);
 *   +0xB8  the id again, written by PlayBGM's fast path (the other
 *          channel already in state 2), which does NOT touch +0x9C;
 *   +0xA8[channel]  the a2 PlayBGM stored for the channel it started
 *          (and the a3 it stored for the channel it stopped) -- the
 *          fast path is the one that stores them;
 *   +0x78 / +0x7C[channel] / +0x100  the current channel, the two
 *          channel states, the old channel's fade-out arm.
 *
 * So this rides the one sound-manager function that is already
 * wrapped -- its per-frame update, sub_00116E30, whose g_ecx IS the
 * sound manager -- and logs whenever +0x9C or +0xB8 moves, with the
 * full field set and the host thread id of the update's context.
 * Paired with the kernel's [ADXOPEN] (the path each start actually
 * opened, ground truth) that settles what a natural BGM change
 * passes and does, per id class, without a single new wrapper. */
static void bgm_watch(uint32_t o)
{
    static uint32_t last9c, lastb8, seen;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t id9c, idb8;
    if (!xbox_guest_span(o, 0x120u)) return;
    s_bgm_sndmgr = o;
    id9c = *(uint32_t *)(m + o + 0x9Cu);
    idb8 = *(uint32_t *)(m + o + 0xB8u);
    if (o != seen) {
        seen = o; last9c = id9c; lastb8 = idb8;
        fprintf(stderr, "[BGM] watch on sndmgr %08X: id9c %08X idb8 %08X ch %u states %u/%u (tid %u)\n",
                o, id9c, idb8, *(uint32_t *)(m + o + 0x78u),
                *(uint32_t *)(m + o + 0x7Cu), *(uint32_t *)(m + o + 0x80u),
                (unsigned)GetCurrentThreadId());
        if (id9c != 0xFFFFFFFFu) bgm_now_publish(id9c);
        else if (idb8 != 0xFFFFFFFFu) bgm_now_publish(idb8);
        return;
    }
    if (id9c == last9c && idb8 == lastb8) return;
    fprintf(stderr, "[BGM] t=%.2f frame %u tid %u esp %08X: id9c %08X -> %08X, idb8 %08X -> %08X; ch %u states %u/%u a8 %08X/%08X fade %u\n",
            pad_now(), s_game_frames, (unsigned)GetCurrentThreadId(), g_esp,
            last9c, id9c, lastb8, idb8,
            *(uint32_t *)(m + o + 0x78u),
            *(uint32_t *)(m + o + 0x7Cu), *(uint32_t *)(m + o + 0x80u),
            *(uint32_t *)(m + o + 0xA8u), *(uint32_t *)(m + o + 0xACu),
            *(uint32_t *)(m + o + 0x100u));
    if (id9c != last9c && id9c != 0xFFFFFFFFu) bgm_now_publish(id9c);
    if (idb8 != lastb8 && idb8 != 0xFFFFFFFFu) bgm_now_publish(idb8);
    last9c = id9c; lastb8 = idb8;
}

/* ---- W2: publish what the guest itself makes current ---------------
 *
 * The [BGM] observer above keeps the port's own consumers honest;
 * this is the player-facing half. The owner's report (Dec 20,
 * Android): the track already playing when the game starts never
 * got a now-playing publish, because all three publish triggers
 * hang on Encore's own music features (the carrier take, the DJ
 * takeover, the fabricated PlayBGM consumers) and the game's native
 * starts -- the title confirm, stage entry -- are none of those.
 * The decomp oracle (DECOMP-ORACLE-FIRST-SONG-2026-12-20.md)
 * settled the seam: every start path that records a current track
 * writes object 5's +0x9C, so a per-frame watch on that field
 * catches them all, including the cross-fade commit
 * (func_001166E0(0) copying +0xB8 -> +0x9C), the game's own
 * audible-current point. The state machine is port/npw_watch.h;
 * the terms are row 422's: publish only through
 * xbox_now_playing_notify_id (the k_np_ids gate and the publish
 * sink's own gating and 20 s dedup apply, as for every other
 * trigger), a 2-frame debounce, -1 never published, the baseline
 * at locate never manufactured into a publish. The queued id at
 * +0xB8 is deliberately not watched: a queue can stall forever or
 * be replaced, and publishing it would announce tracks that never
 * become current. Residue, named in the record: a stale commit
 * can copy a queued id over a newer direct start -- the watch
 * reports the game's current there, it does not correct it.
 *
 * The [NPW] lines W1 graded with stay available under
 * RECOMP_NPW_LOG=1 (the watch itself is product code and runs
 * regardless): the W1 locate / re-arm / transition lines, plus a
 * line for each publish the watch issues. */
#include "npw_watch.h"

static int npw_log_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("RECOMP_NPW_LOG"); on = e && *e == '1'; }
    return on;
}

static void npw_publish_cb(uint32_t id, void *ctx)
{
    (void)ctx;
    xbox_now_playing_notify_id(id);
    /* Achievements runtime: inert unless on. A custom track or another
     * mix on this id's stream is not this song heard. */
    if (!xbox_now_playing_id_replaced(id)) ach_runtime_song((int)id);
}

static NpwWatch s_npw;

static void npw_watch(uint32_t o)
{
    static uint32_t log_obj, log_raw;
    static int log_have;
    uint32_t raw;
    int32_t id9c;
    int published;
    if (!xbox_guest_span(o, 0x120u)) return;   /* locate failed: inert */
    raw = *(uint32_t *)((uint8_t *)g_xbox_mem_offset + o + 0x9Cu);
    id9c = (int32_t)raw;
    if (npw_log_on()) {
        if (!log_have || o != log_obj) {
            fprintf(stderr, "[NPW] %s sndmgr %08X baseline id9c %d frame %u\n",
                    log_have ? "re-arm" : "locate", o, id9c, s_game_frames);
            log_have = 1; log_obj = o; log_raw = raw;
        } else if (raw != log_raw) {
            fprintf(stderr, "[NPW] frame %u id9c %d -> %d\n",
                    s_game_frames, (int32_t)log_raw, id9c);
            log_raw = raw;
        }
    }
    published = npw_watch_frame(&s_npw, o, id9c, npw_publish_cb, NULL);
    if (published && npw_log_on())
        fprintf(stderr, "[NPW] publish id %d frame %u\n", id9c, s_game_frames);
}

/* ---- sub_00117060: the BGM family's other start ---------------------
 *
 * Ids 10-19 never reach +0x9C: func_00117350 routes them here, and
 * this function starts the file by name on the channel-1 handle
 * without recording a current track anywhere (the W1 live run's
 * bgm (15, 0) blind spot). So the watch above cannot see this
 * family and the publish rides a wrap on the start itself: the
 * argument values are read at entry ([esp] is the return address,
 * [esp+4] the id the router passed), the generated body runs, and
 * the leg in npw_watch.h publishes through the same notify_id
 * gate -- but only when the call's shape is exactly the one the
 * matched router produces (return 0x00117387, id in 10-19). Any
 * other shape disables the leg with one log line rather than
 * publishing a garbage id: this function's decomp unit is the
 * nonmatching one (fuzzy 95.6), the one source for the family
 * that is not byte-matched, so the seam defends itself. The
 * game's own table resolves only ids 10 (clear) and 11 (g_over)
 * to a file; 12-19 start nothing and the gate publishes nothing
 * for them. */
static NpwLeg s_npw_leg;
extern void sub_00117060_gen(void);
void sub_00117060(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t retaddr = *(uint32_t *)(m + g_esp);
    uint32_t track = *(uint32_t *)(m + g_esp + 4u);
    int r;
    sub_00117060_gen();
    r = npw_leg_after(&s_npw_leg, retaddr, track, npw_publish_cb, NULL);
    if (r < 0)
        fprintf(stderr, "[NPW] leg: unexpected call shape (return %08X, id %u); the 10-19 leg is inert from here\n",
                retaddr, track);
    else if (r > 0 && npw_log_on())
        fprintf(stderr, "[NPW] publish id %u frame %u (leg)\n", track, s_game_frames);
}

/* ---- ADD GRAFFITI: the engine importer --------------------------------
 *
 * The route is CUSTOM-GRAFFITI-ROUTE-2026-12-20.md (rows 433/443 of
 * the Sudo-Claude Handoffs sheet): pictures arrive as EGT1 containers
 * in mods/graffiti-import/ (written by the phone's ADD GRAFFITI, or
 * by Encore Studio on the PC); the importer turns each into a real
 * graffiti save with the game's own machinery -- the save is created
 * by the game's own XCreateSaveGame path (func_00146FA7), the file
 * is laid out exactly as the game's writer (func_0012CCB0) lays it
 * out, and all seven signatures are computed by the game's own
 * signature trio, so both the spray path's reader (func_0002D570,
 * which verifies signatures 0 and 4) and the editor's loader
 * (func_0012D6C0, which verifies all seven) accept it. A ledger on
 * the returned save path stops a container being imported twice;
 * saves the player removes are left alone (their ledger lines stay,
 * so a removed tag is not silently resurrected).
 *
 * When it runs: once at boot (from the sound manager's update below,
 * a few seconds in, the point the step-1 spike proved the save
 * system is up), and at the entry of the graffiti list's two start
 * functions -- func_0012F2B0 (the scene starts) and func_0012F1D0
 * with mode 8 (the list reloads) -- the row 443 safety nets, so a
 * tag added while the game runs is in the list the next time the
 * list opens, with no relaunch. It never runs inside the list's
 * worker (func_0012F220). The pure parts -- the container, the
 * layout, the ledger, the SHA-256 -- are port/graffiti_import.h and
 * host-tested; the block sizes are read from the game's own tables
 * (data_002285B8) at runtime, never baked in.
 *
 * RECOMP_GRFI_IMPORT=0 turns the importer off. [GRFI] lines keep
 * counts only, never a file's name (the [CUSTOM] rule).
 */
#include "graffiti_import.h"
#include "grfi_remove_fs.h"   /* S3: REMOVE IMPORTED TAG's verified backup */
int xbox_delete_path(const char *xbox_path);   /* kernel_file.c */
int xbox_host_path(const char *xbox_path, char *out, size_t cap);
#if !defined(_WIN32)
#include <dirent.h>
#include <strings.h>   /* strcasecmp: the tag folder listing */
#include <sys/stat.h>
#else
#include <direct.h>
#endif

extern void sub_0002D480(void);   /* writes GRAFFITInnn for a slot */
#pragma weak sub_0002D480
extern void sub_00146FA7(void);   /* the save create/open (XCreateSaveGame path) */
#pragma weak sub_00146FA7
extern void sub_001455A3(void);   /* CreateFile */
#pragma weak sub_001455A3
extern void sub_00146078(void);   /* WriteFile */
#pragma weak sub_00146078
extern void sub_00145585(void);   /* CloseHandle */
#pragma weak sub_00145585
extern void sub_00145D84(void);   /* DeleteFile */
#pragma weak sub_00145D84
extern void sub_00146C44(void);   /* XCalculateSignatureBegin */
#pragma weak sub_00146C44
extern void sub_00146BCD(void);   /* XCalculateSignatureUpdate */
#pragma weak sub_00146BCD
extern void sub_00146BE7(void);   /* XCalculateSignatureEnd */
#pragma weak sub_00146BE7
extern void sub_0004A8F0(void);   /* the game's operator new (__cdecl) */
#pragma weak sub_0004A8F0
extern void sub_0004A900(void);   /* the game's operator delete (__cdecl) */
#pragma weak sub_0004A900

#define GRFI_TITLE_VA 0x00230D9Cu  /* data_00230D9C: the title buffer */
#define GRFI_SIZES_VA 0x002285B8u  /* data_002285B8: writer block sizes */
#define GRFI_NAME_VA  0x001EE530u  /* data_001EE530: the save file name ptr */

static int grfi_enabled(void)
{
    /* Read on every call, never cached: the overlay's GRAFFITI page
     * row flips the setting live (setenv), and the next import run
     * must see it. Either name with a leading '0' turns the importer
     * off -- RECOMP_GRFI_IMPORT is the original engine name,
     * RECOMP_GRAFFITI_IMPORT the one options.txt and the menu use.
     * Both are honoured from options.txt (the Android launcher
     * passes raw RECOMP_ lines through before the engine starts). */
    const char *a = encore_env_get("RECOMP_GRFI_IMPORT");
    const char *b = encore_env_get("RECOMP_GRAFFITI_IMPORT");
    if (a && a[0] == '0') return 0;
    if (b && b[0] == '0') return 0;
    return 1;
}

static int grfi_guest_ready(void)
{
    return sub_0002D480 && sub_00146FA7 && sub_001455A3 &&
           sub_00146078 && sub_00145585 && sub_00145D84 && sub_00146C44 &&
           sub_00146BCD && sub_00146BE7 && sub_0004A8F0 && sub_0004A900;
}

/* The two buffers the importer allocates are kept for the process:
 * a 1 KB scratch and one staging buffer the size of the largest
 * save block, both bounded, both reused by every run -- the game's
 * heap holds far larger for far longer. Their acquire/release
 * contract (the cap, the refusal, the failure frees) is
 * grfi_buffers_acquire in graffiti_import.h, host-tested; the ops
 * below are its guest side.
 *
 * operator new is __cdecl (decomp func_0004A8F0, ??2@YAPAXI@Z): the
 * size is read from the guest stack, never from ECX. The first
 * version of grfi_guest_new set ECX and pushed only a return
 * address, so the callee consumed a stale stack dword as the size
 * -- on the owner's phone a heap pointer, 0x010E3D30 -- and the
 * ~17 MB block it returned leaked on every boot that tried an
 * import, until the graffiti section died loading tex_eng.dat.
 * guest_call_cdecl is the tree's proven path for this shape; it is
 * what every other call in this section already uses. */
static struct grfi_buffers s_grfi_bufs;
static char s_grfi_folder[64];     /* the last created save's folder */
#define GRFI_OFF_ROOT   0x000u     /* "U:\" */
#define GRFI_OFF_PATH   0x010u     /* the save path, then path + file name */
#define GRFI_OFF_SIGOUT 0x1E0u     /* one 0x14 signature record */
#define GRFI_OFF_WRITTEN 0x200u    /* WriteFile's count out-param */

static uint32_t grfi_guest_new(uint32_t size)
{
    uint32_t a[1];
    if (!sub_0004A8F0) return 0;
    a[0] = size;
    return guest_call_cdecl(sub_0004A8F0, 0x0004A8F0u, 1, a);
}

static void grfi_guest_delete(uint32_t ptr)
{
    uint32_t a[1];
    if (!ptr || !sub_0004A900) return;
    a[0] = ptr;
    guest_call_cdecl(sub_0004A900, 0x0004A900u, 1, a);
}

static uint32_t grfi_ops_alloc(void *ctx, uint32_t size)
{
    (void)ctx;
    return grfi_guest_new(size);
}

static void grfi_ops_release(void *ctx, uint32_t ptr)
{
    (void)ctx;
    grfi_guest_delete(ptr);
}

static void grfi_ops_log(void *ctx, const char *line)
{
    (void)ctx;
    fprintf(stderr, "%s\n", line);
}

static const struct grfi_alloc_ops grfi_guest_ops = {
    grfi_ops_alloc, grfi_ops_release, grfi_ops_log, NULL
};

static int grfi_buffers_up(uint32_t need_stage)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    int had_scratch = s_grfi_bufs.scratch != 0;
    if (!grfi_buffers_acquire(&grfi_guest_ops, need_stage, &s_grfi_bufs))
        return 0;
    if (!had_scratch)
        memcpy(m + s_grfi_bufs.scratch + GRFI_OFF_ROOT, "U:\\", 4);
    return 1;
}

static void grfi_title(int slot)
{
    uint32_t a[1];
    a[0] = (uint32_t)slot;
    guest_call_cdecl(sub_0002D480, 0x0002D480u, 1, a);
}

/* 1 when the slot's save exists. The path out-param lands in the
 * scratch path field either way. */
static int grfi_save_probe(int slot, uint32_t disp)
{
    uint32_t a[6];
    grfi_title(slot);
    a[0] = s_grfi_bufs.scratch + GRFI_OFF_ROOT;
    a[1] = GRFI_TITLE_VA;
    a[2] = disp;
    a[3] = 0;
    a[4] = s_grfi_bufs.scratch + GRFI_OFF_PATH;
    a[5] = 0x104;
    return guest_call_cdecl(sub_00146FA7, 0x00146FA7u, 6, a) == 0;
}

/* The folder component of the path the create returned, for the
 * ledger (the XDK hashed form, e.g. 85BE4CFBC301). */
static void grfi_folder_of_path(char *out, size_t cap)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    char path[0x108];
    size_t i, n = 0, start = 0, end;
    for (i = 0; i < 0x104; i++) {
        uint8_t ch = m[s_grfi_bufs.scratch + GRFI_OFF_PATH + i];
        if (!ch) break;
        path[n++] = (char)ch;
    }
    path[n] = 0;
    for (i = 0; i < n; i++)
        if (path[i] == '\\') { start = i + 1; break; }
    end = start;
    while (end < n && path[end] != '\\') end++;
    if (end - start >= cap) end = start + cap - 1;
    memcpy(out, path + start, end - start);
    out[end - start] = 0;
}

/* Append the game's own save file name to the scratch path, the
 * strcat the game's writer and reader both do. */
static void grfi_path_append_name(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t name_va = MEM32(GRFI_NAME_VA);
    size_t at = 0, i;
    if (!xbox_guest_span(name_va, 16u)) return;
    while (at < 0x104 && m[s_grfi_bufs.scratch + GRFI_OFF_PATH + at]) at++;
    for (i = 0; i < 24 && at < 0x1C0; i++) {
        uint8_t ch = MEM8(name_va + (uint32_t)i);
        m[s_grfi_bufs.scratch + GRFI_OFF_PATH + at++] = ch;
        if (!ch) break;
    }
}

static int grfi_sign_block(const uint8_t *data, uint32_t len, uint8_t out20[0x14])
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t a[1], b[3], c[2], ctx;
    a[0] = 0;
    ctx = guest_call_cdecl(sub_00146C44, 0x00146C44u, 1, a);
    if (!ctx) return 0;
    memcpy(m + s_grfi_bufs.staging, data, len);
    b[0] = ctx; b[1] = s_grfi_bufs.staging; b[2] = len;
    guest_call_cdecl(sub_00146BCD, 0x00146BCDu, 3, b);
    c[0] = ctx; c[1] = s_grfi_bufs.scratch + GRFI_OFF_SIGOUT;
    guest_call_cdecl(sub_00146BE7, 0x00146BE7u, 2, c);
    memcpy(out20, m + s_grfi_bufs.scratch + GRFI_OFF_SIGOUT, 0x14);
    return 1;
}

static int grfi_write_all(uint32_t handle, const uint8_t *data, uint32_t len)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    while (len) {
        uint32_t chunk = len > s_grfi_bufs.staging_len ? s_grfi_bufs.staging_len : len;
        uint32_t a[5];
        memcpy(m + s_grfi_bufs.staging, data, chunk);
        a[0] = handle; a[1] = s_grfi_bufs.staging; a[2] = chunk;
        a[3] = s_grfi_bufs.scratch + GRFI_OFF_WRITTEN; a[4] = 0;
        if (!guest_call_cdecl(sub_00146078, 0x00146078u, 5, a)) return 0;
        if (MEM32(s_grfi_bufs.scratch + GRFI_OFF_WRITTEN) != chunk) return 0;
        data += chunk;
        len -= chunk;
    }
    return 1;
}

/* Import one parsed container into a free slot. Returns the slot,
 * or -1 (any partial save is removed again). On success the created
 * save's folder is in s_grfi_folder, for the ledger. */
static int grfi_import_one(const grfi_egt1 *egt, const grfi_block_sizes *sizes,
                           const uint8_t *used)
{
    static const char *stage_names[] = { "create", "open", "sign", "write" };
    const grfi_block_sizes *s = &sizes[egt->kind];
    uint32_t total = grfi_file_size(s);
    uint8_t *img = NULL;
    uint32_t *argb = NULL;
    uint16_t *canvas = NULL;
    uint32_t soff[7], slen[7];
    uint32_t handle;
    int slot = -1, stage = 0, i;
    for (i = 0; i < GRFI_SLOTS; i++)
        if (!used[i]) { slot = i; break; }
    if (slot < 0) return -1;

    img = (uint8_t *)malloc(total);
    argb = (uint32_t *)malloc((size_t)grfi_canvas_w[egt->kind] * grfi_canvas_h[egt->kind] * 4u);
    canvas = (uint16_t *)malloc((size_t)grfi_canvas_w[egt->kind] * grfi_canvas_h[egt->kind] * 2u);
    if (!img || !argb || !canvas) goto fail;
    grfi_dxt3_decode(egt->payload, grfi_canvas_w[egt->kind], grfi_canvas_h[egt->kind], argb);
    grfi_argb_to_canvas565(argb, (uint32_t)grfi_canvas_w[egt->kind] * grfi_canvas_h[egt->kind], canvas);
    if (!grfi_build_save(img, total, egt->kind, slot, s, canvas,
                         egt->payload, egt->payload_len, soff, slen))
        goto fail;

    if (!grfi_save_probe(slot, 1)) goto fail;      /* CREATE_NEW */
    grfi_folder_of_path(s_grfi_folder, sizeof s_grfi_folder);
    stage = 1;
    grfi_path_append_name();
    {
        uint32_t a[7];
        a[0] = s_grfi_bufs.scratch + GRFI_OFF_PATH;
        a[1] = 0x40000000u; a[2] = 2; a[3] = 0; a[4] = 4; a[5] = 0x80; a[6] = 0;
        handle = guest_call_cdecl(sub_001455A3, 0x001455A3u, 7, a);
    }
    if ((int32_t)handle < 0) goto fail;
    stage = 2;
    {
        grfi_offsets o;
        int ok = 1;
        grfi_offsets_of(s, &o);
        for (i = 0; i < 7 && ok; i++)
            ok = grfi_sign_block(img + soff[i], slen[i], img + o.sig + (size_t)i * 0x14);
        if (!ok) {
            uint32_t a[1];
            a[0] = handle;
            guest_call_cdecl(sub_00145585, 0x00145585u, 1, a);
            goto fail;
        }
    }
    stage = 3;
    if (!grfi_write_all(handle, img, total)) {
        uint32_t a[1];
        a[0] = handle;
        guest_call_cdecl(sub_00145585, 0x00145585u, 1, a);
        goto fail;
    }
    {
        uint32_t a[1];
        a[0] = handle;
        guest_call_cdecl(sub_00145585, 0x00145585u, 1, a);
    }
    free(img); free(argb); free(canvas);
    return slot;
fail:
    fprintf(stderr, "[GRFI] import failed at %s; removing the partial save\n",
            stage_names[stage]);
    if (stage >= 1) {
        char *path = (char *)g_xbox_mem_offset + s_grfi_bufs.scratch + GRFI_OFF_PATH;
        path[0x1CF] = 0;
        grfi_partial_remove(path, xbox_delete_path);
    }
    free(img); free(argb); free(canvas);
    return -1;
}

/* ---- the preview repair pass (0.2.20, completed 0.2.21) ----
 * Saves imported before the seven-part fix preview as a bare wall.
 * At boot import time, under the same gates as an import run, each
 * ledger-listed save gets the header's repair: B rebuilt from the
 * save's own C block where it is empty, the layer and pen records
 * normalised where they still carry the old builder's shapes, and
 * every digest re-signed with the game's own signature trio
 * (grfi_sign_block), the original kept as a .grfibak copy until
 * the repaired file passes the full seven-digest check.
 * The kernel layer says where a save lives: the game links U:\ to a
 * folder of its own at boot (UDATA beside the game's files), which is
 * not where U:\ goes without that link. A save that cannot be read is
 * skipped quietly (rc -2); a real failure keeps its backup copy and
 * says so. */
static int grfi_repair_sign(void *ctx, const uint8_t *data, uint32_t len,
                            uint8_t out[0x14])
{
    (void)ctx;
    return grfi_sign_block(data, len, out);
}

static void grfi_repair_log(void *ctx, const char *line)
{
    (void)ctx;
    fprintf(stderr, "%s\n", line);
}

static void grfi_repair_pass(const grfi_block_sizes *sizes)
{
    static const struct grfi_sign_ops ops = {
        grfi_repair_sign, grfi_repair_log, NULL
    };
    static grfi_ledger_entry entries[GRFI_SLOTS];
    int n, i, repaired = 0, failed = 0;
    n = grfi_ledger_read(grfi_ledger_path(), entries, GRFI_SLOTS);
    for (i = 0; i < n; i++) {
        char guest[96], path[768];
        int rc;
        if (!entries[i].folder[0]) continue;
        snprintf(guest, sizeof guest, "U:\\%s\\save.dat", entries[i].folder);
        if (!xbox_host_path(guest, path, sizeof path)) continue;
        rc = grfi_repair_save_file(path, sizes, &ops);
        if (rc > 0) {
            repaired++;
            fprintf(stderr, "[GRFI] preview repair: slot %d repaired its preview records\n",
                    entries[i].slot);
        } else if (rc == -1) {
            failed++;
            fprintf(stderr, "[GRFI] preview repair: slot %d failed; the original save.dat copy was kept\n",
                    entries[i].slot);
        }
    }
    if (repaired || failed)
        fprintf(stderr, "[GRFI] preview repair run: %d repaired, %d failed\n",
                repaired, failed);
}

static int grfi_name_cmp(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

static volatile int s_grfi_running;

/* After a container is imported (or found already imported, or
 * refused as invalid), move it out of the import folder into its
 * done/ subfolder: the file is kept, and a later run early-outs on
 * an empty folder instead of re-probing all 280 slots for
 * containers the ledger already knows. Best effort: a failed move
 * changes nothing (the ledger still guards the import). */
static void grfi_move_done(const char *dir, const char *path, const char *name)
{
    char sub[600], dst[840];
    snprintf(sub, sizeof sub, "%s/done", dir);
#if defined(_WIN32)
    _mkdir(sub);
#else
    mkdir(sub, 0777);
#endif
    snprintf(dst, sizeof dst, "%s/%s", sub, name);
    rename(path, dst);
}

static int grfi_import_run(void)
{
    char names[256][256];
    int count = 0, i;
    int completed = 1;
    const char *dir;
    if (!grfi_enabled()) return 0;
    if (__atomic_exchange_n(&s_grfi_running, 1, __ATOMIC_ACQ_REL)) return 0;
    dir = recomp_graffiti_import_dir();
#if defined(_WIN32)
    {
        char pat[560];
        WIN32_FIND_DATAA fd;
        HANDLE h;
        snprintf(pat, sizeof pat, "%s\\*.egt", dir);
        h = FindFirstFileA(pat, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (count < 256)
                    snprintf(names[count++], 256, "%s", fd.cFileName);
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
    }
#else
    {
        DIR *d = opendir(dir);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                size_t n = strlen(de->d_name);
                if (n > 4 && (strcmp(de->d_name + n - 4, ".egt") == 0 ||
                              strcmp(de->d_name + n - 4, ".EGT") == 0) &&
                    count < 256)
                    snprintf(names[count++], 256, "%s", de->d_name);
            }
            closedir(d);
        }
    }
#endif
    if ((count || grfi_ledger_count(grfi_ledger_path())) && grfi_guest_ready()) {
        grfi_block_sizes sizes[GRFI_KIND_COUNT];
        uint32_t maxblock = 0;
        int tables_ok = 1;
        uint8_t *m = (uint8_t *)g_xbox_mem_offset;
        for (i = 0; i < GRFI_KIND_COUNT && tables_ok; i++) {
            uint32_t base = GRFI_SIZES_VA + 16u * (uint32_t)i;
            sizes[i].a = MEM32(base);
            sizes[i].b = MEM32(base + 4);
            sizes[i].c = MEM32(base + 8);
            sizes[i].pixels = MEM32(base + 12);
            if (!sizes[i].a || !sizes[i].b || !sizes[i].c ||
                sizes[i].pixels < grfi_dxt3_size(i) ||
                sizes[i].c < (uint32_t)grfi_canvas_w[i] * grfi_canvas_h[i] * 2u ||
                grfi_file_size(&sizes[i]) > 4u * 1024 * 1024)
                tables_ok = 0;
            if (sizes[i].a > maxblock) maxblock = sizes[i].a;
            if (sizes[i].b > maxblock) maxblock = sizes[i].b;
            if (sizes[i].c > maxblock) maxblock = sizes[i].c;
            if (sizes[i].pixels > maxblock) maxblock = sizes[i].pixels;
        }
        if (!tables_ok) {
            static int said;
            if (!said) {
                said = 1;
                fprintf(stderr, "[GRFI] import off: the game's size tables did not read back sane\n");
            }
        } else if (grfi_buffers_up(maxblock)) {
            grfi_repair_pass(sizes);
            uint8_t used[GRFI_SLOTS];
            int existing = 0, imported = 0, dup = 0, invalid = 0, leftout = 0, failed = 0;
            const char *ledger = grfi_ledger_path();
            for (i = 0; i < GRFI_SLOTS; i++) {
                used[i] = grfi_save_probe(i, 3) ? 1 : 0;   /* OPEN_EXISTING */
                existing += used[i];
            }
            qsort(names, (size_t)count, 256, grfi_name_cmp);
            for (i = 0; i < count; i++) {
                char path[768];
                FILE *f;
                long len;
                uint8_t *buf;
                grfi_egt1 egt;
                uint8_t digest[32];
                char hex[65];
                int slot = -1;
                snprintf(path, sizeof path, "%s/%s", dir, names[i]);
                f = fopen(path, "rb");
                if (!f) { invalid++; continue; }
                fseek(f, 0, SEEK_END);
                len = ftell(f);
                fseek(f, 0, SEEK_SET);
                if (len <= 0 || len > 300000) { fclose(f); invalid++; continue; }
                buf = (uint8_t *)malloc((size_t)len);
                if (!buf || fread(buf, 1, (size_t)len, f) != (size_t)len) {
                    fclose(f); free(buf); invalid++; continue;
                }
                fclose(f);
                if (grfi_egt1_parse(buf, (size_t)len, &egt) != GRFI_OK) {
                    grfi_move_done(dir, path, names[i]);
                    free(buf); invalid++; continue;
                }
                grfi_sha256(egt.payload, egt.payload_len, digest);
                grfi_hex32(digest, hex);
                if (grfi_ledger_contains(ledger, hex)) {
                    grfi_move_done(dir, path, names[i]);
                    free(buf); dup++; continue;
                }
                if (grfi_room(existing, GRFI_SLOTS) <= 0) {
                    free(buf); leftout++; continue;
                }
                slot = grfi_import_one(&egt, sizes, used);
                if (slot >= 0) {
                    used[slot] = 1;
                    existing++;
                    imported++;
                    grfi_ledger_add(ledger, hex, slot, s_grfi_folder);
                    grfi_move_done(dir, path, names[i]);
                } else {
                    failed++;
                }
                free(buf);
            }
            if (imported || dup || invalid || leftout || failed)
                fprintf(stderr, "[GRFI] import run: %d imported, %d already in, "
                        "%d not valid, %d left out (slots full), %d failed; "
                        "%d of %d slots used\n",
                        imported, dup, invalid, leftout, failed,
                        existing, GRFI_SLOTS);
        } else {
            static int said_skip;
            if (!said_skip) {
                said_skip = 1;
                fprintf(stderr, "[GRFI] import skipped this time: the game's allocator was not ready for the import buffers\n");
            }
            completed = 0;
        }
    }
    __atomic_store_n(&s_grfi_running, 0, __ATOMIC_RELEASE);
    return completed;
}

/* Once at boot, a few seconds in: the point the step-1 spike proved
 * the save system answers. Called from the sound manager's update. */
/* The boot import, retried until a run completes: a run that
 * could not get its guest buffers yet (the allocator is not ready
 * that early -- seen on PC, where the frame-180 run skips and a
 * later one works) is tried again every 300 frames, at most three
 * tries; a third failure stops the boot import for the session
 * with one log line (the 0.2.17/0.2.18 shape retried forever).
 * A completed run (imported, nothing to import, or the size
 * tables refused) ends it. While the kill switch is off the check
 * stays armed, so turning GRAFFITI IMPORT on in the overlay
 * imports without a restart; turning it off and on again also
 * re-arms a stopped boot import. Nothing here runs at any
 * menu's entry. */
static void grfi_boot_check(void)
{
    static int done;
    static int next_try;
    static int tries;
    static int stopped;
    if (!grfi_enabled()) {
        tries = 0;
        if (stopped) { stopped = 0; done = 0; }
        return;
    }
    if (done || s_game_frames < 180) return;
    if (s_game_frames < next_try) return;
    next_try = s_game_frames + 300;
    if (grfi_import_run()) { done = 1; return; }
    if (++tries >= 3) {
        stopped = 1;
        done = 1;
        fprintf(stderr, "[GRFI] boot import: three tries without a "
                        "completed run; stopping for this session "
                        "(turn GRAFFITI IMPORT off and on to try again)\n");
    }
}

/* ---- scan watchdog (row 552 check 4) ----
 * sub_0012F2B0 stamps the scan start below; if game value 0x1C8 is
 * still 0 ten seconds later, one [GRFI] line says where things
 * stand: the last slot the scan's per-slot check (func_0012DC50)
 * entered, how long ago, how many checks this scan has made, and
 * whether the importer is inside a run. The check runs on the
 * sound manager's thread beside the boot check; it only reads
 * guest memory and our own stamps. The DC50 wrap is a stamp and
 * a call-through, nothing else. */
static double s_grfi_scan_t0 = -1.0;
static int s_grfi_scan_said;
static volatile int s_grfi_last_slot = -1;
static double s_grfi_last_slot_t;
static volatile unsigned s_grfi_dc50_hits;
static unsigned s_grfi_dc50_base;

static int grfi_log_on(void)
{
    static int on = -1;
    if (on < 0) on = getenv("RECOMP_GRFI_LOG") ? 1 : 0;
    return on;
}

extern void sub_0012DC50_gen(void);
#pragma weak sub_0012DC50_gen
void sub_0012DC50(void)
{
    uint32_t idx = xbox_guest_span(g_esp, 16u) ? MEM32(g_esp + 12u) : 0xFFFFFFFFu;
    if (idx < (uint32_t)GRFI_SLOTS) s_grfi_last_slot = (int)idx;
    s_grfi_last_slot_t = pad_now();
    __sync_add_and_fetch(&s_grfi_dc50_hits, 1);
    if (sub_0012DC50_gen) sub_0012DC50_gen();
}

static void grfi_watchdog(void)
{
    uint32_t game, val;
    if (s_grfi_scan_t0 < 0) return;
    game = MEM32(0x0022FCE0u);
    if (!game || !xbox_guest_span(game, 0x8000u)) return;
    val = MEM32(game + 0x7868u + 0x1C8u * 4u);
    if (val) {
        if (grfi_log_on())
            fprintf(stderr, "[GRFI] scan finished in %.2f s (%u slot checks)\n",
                    pad_now() - s_grfi_scan_t0, s_grfi_dc50_hits - s_grfi_dc50_base);
        s_grfi_scan_t0 = -1.0;
        return;
    }
    if (!s_grfi_scan_said && pad_now() - s_grfi_scan_t0 > 10.0) {
        s_grfi_scan_said = 1;
        if (s_grfi_last_slot < 0)
            fprintf(stderr,
                "[GRFI] scan watchdog: value 0x1C8 still 0, %.1f s after the scan started; "
                "no slot check yet (%u checks); importer %s\n",
                pad_now() - s_grfi_scan_t0, s_grfi_dc50_hits - s_grfi_dc50_base,
                s_grfi_running ? "inside an import run" : "idle");
        else
            fprintf(stderr,
                "[GRFI] scan watchdog: value 0x1C8 still 0, %.1f s after the scan started; "
                "last slot check %d, %.1f s ago (%u checks); importer %s\n",
                pad_now() - s_grfi_scan_t0, s_grfi_last_slot,
                pad_now() - s_grfi_last_slot_t, s_grfi_dc50_hits - s_grfi_dc50_base,
                s_grfi_running ? "inside an import run" : "idle");
    }
}

/* ---- REMOVE IMPORTED TAG (S3, row 968) ------------------------------
 * The overlay's GRAFFITI page picks a tag from the ledger and, after
 * its confirm, calls recomp_grfi_remove_request with the tag's
 * ledger hash (Review 3: the hash, not the row index -- a list that
 * changes between the menu and the engine must never remove the
 * wrong tag); the request is taken here, on the sound manager's
 * guest thread beside the boot import, never on the menu's own
 * thread. The pure sequence (gate, verify, backup, in-use clearing,
 * dry run, delete, ledger last) is grfi_remove_tag in
 * graffiti_import.h; below is its guest and host side.
 *
 * The delete is NOT the game's XDeleteSaveGame (0.2.22's route, and
 * the one whose folder walk escaped): it is grfi_partial_remove --
 * the importer's own proven cleanup -- naming save.dat, then
 * SaveMeta.xbx, then SaveImage.xbx, then the folder, each in full
 * through the kernel delete, which fix B confines to the save
 * folders and logs. The backup is grfi_remove_fs.h's verified copy
 * of the whole UDATA title folder into save-backups/<stamp>-remove.
 *
 * The slot accessors are member functions of the object at
 * data_001EFFB0, this in ECX: guest_call_cdecl preserves ECX, so
 * setting it before the call is the mission_at_step shape. */
extern void sub_0003A820(void);   /* slot value (row, column, page) */
#pragma weak sub_0003A820
extern void sub_0003A870(void);   /* slot custom flag (row, column, page) */
#pragma weak sub_0003A870
extern void sub_0003A7F0(void);   /* set slot value (row, column, value, page) */
#pragma weak sub_0003A7F0
extern void sub_0003A840(void);   /* set custom flag (row, column, value, page) */
#pragma weak sub_0003A840

#define GRFI_SLOTOBJ_VA 0x001EFFB0u  /* data_001EFFB0: the slot-table object */
#define GRFI_STOCK_VA   0x001EE470u  /* data_001EE470: stock slot, [row][column] */
#define GRFI_SCREEN_IDX 0x1DE2u      /* game value: the graffiti screen object */

static uint32_t grfi_slot_call(void (*fn)(void), uint32_t va, int nargs,
                               const uint32_t *args)
{
    uint32_t sv = g_ecx, r;
    g_ecx = GRFI_SLOTOBJ_VA;
    r = guest_call_cdecl(fn, va, nargs, args);
    g_ecx = sv;
    return r;
}

static int grfi_slot_custom_guest(void *ctx, int page, int row, int column)
{
    uint32_t a[3];
    (void)ctx;
    a[0] = (uint32_t)row; a[1] = (uint32_t)column; a[2] = (uint32_t)page;
    return (int)grfi_slot_call(sub_0003A870, 0x0003A870u, 3, a);
}

static int grfi_slot_value_guest(void *ctx, int page, int row, int column)
{
    uint32_t a[3];
    (void)ctx;
    a[0] = (uint32_t)row; a[1] = (uint32_t)column; a[2] = (uint32_t)page;
    return (int)grfi_slot_call(sub_0003A820, 0x0003A820u, 3, a);
}

static void grfi_slot_restore_guest(void *ctx, int page, int row, int column,
                                    int stock)
{
    uint32_t a[4];
    (void)ctx;
    a[0] = (uint32_t)row; a[1] = (uint32_t)column;
    a[2] = (uint32_t)stock; a[3] = (uint32_t)page;
    grfi_slot_call(sub_0003A7F0, 0x0003A7F0u, 4, a);
}

static void grfi_slot_clear_guest(void *ctx, int page, int row, int column)
{
    uint32_t a[4];
    (void)ctx;
    a[0] = (uint32_t)row; a[1] = (uint32_t)column;
    a[2] = 0; a[3] = (uint32_t)page;
    grfi_slot_call(sub_0003A840, 0x0003A840u, 4, a);
}

/* The row's master switch (options key grfi_remove, RECOMP_GRFI_REMOVE
 * in the environment): default OFF in this build, resolved on use the
 * lazy way, so the engine refuses even a request the menu should
 * never have sent. */
static int grfi_remove_enabled(void)
{
    return lazy_cfg_int("RECOMP_GRFI_REMOVE", "grfi_remove", 0) != 0;
}

static int grfi_remove_gate_guest(void *ctx)
{
    uint32_t game;
    (void)ctx;
    if (!grfi_remove_enabled()) return 0;
    if (!grfi_enabled() || !grfi_guest_ready()) return 0;
    if (!sub_0003A820 || !sub_0003A870 || !sub_0003A7F0 || !sub_0003A840)
        return 0;
    if (s_grfi_running) return 0;       /* the builder/importer is inside */
    if (s_grfi_scan_t0 >= 0) return 0;   /* a list scan is in flight:
                                          * value 0x1C8 not settled */
    game = MEM32(0x0022FCE0u);
    /* The span must cover the read below: the screen-object index
     * sits at +0x7868 + 0x1DE2*4 = +0xEFF0, past the 0x8000 the
     * first version checked, so the gate read memory it had never
     * proven readable (Review 3). */
    if (!game || !xbox_guest_span(game,
                                  0x7868u + GRFI_SCREEN_IDX * 4u + 4u))
        return 0;
    if (MEM32(game + 0x7868u + GRFI_SCREEN_IDX * 4u)) return 0;
    return 1;
}

static int grfi_verify_target_guest(void *ctx, const char *folder,
                                    const char *want_name)
{
    char xp[160], hp[1024], name[64];
    uint8_t buf[512];
    size_t len = 0;
    (void)ctx;
    snprintf(xp, sizeof xp, "U:\\%s\\SaveMeta.xbx", folder);
    if (!xbox_host_path(xp, hp, sizeof hp)) return 0;
    if (!grfir_read_file(hp, buf, sizeof buf, &len)) return 0;
    if (!grfi_savemeta_name(buf, len, name, sizeof name)) return 0;
    return strcmp(name, want_name) == 0;
}

static int grfi_backup_guest(void *ctx, const char *folder)
{
    char xp[160], hp[1024], root[1024], dest[1200], stamp[32];
    const char *f = getenv("JSRF_SETTINGS_FILE");
    const char *slash = f ? strrchr(f, '/') : NULL;
    time_t now = time(NULL);
    struct tm tmv;
    size_t hl, fl;
    int tries;
    (void)ctx;
    if (!slash) return 0;
    snprintf(xp, sizeof xp, "U:\\%s", folder);
    if (!xbox_host_path(xp, hp, sizeof hp)) return 0;
    /* The title folder is the save folder's parent on the host. */
    hl = strlen(hp);
    fl = strlen(folder);
    if (hl <= fl + 1 || strcmp(hp + hl - fl, folder) != 0) return 0;
    snprintf(root, sizeof root, "%.*s", (int)(hl - fl - 1), hp);
#if defined(_WIN32)
    if (gmtime_s(&tmv, &now) != 0) return 0;
#else
    if (!gmtime_r(&now, &tmv)) return 0;
#endif
    if (strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv) == 0)
        return 0;
    dest[0] = 0;
    for (tries = 0; tries < 10; tries++) {
        if (tries == 0)
            snprintf(dest, sizeof dest, "%.*s/save-backups/%s-remove",
                     (int)(slash - f), f, stamp);
        else
            snprintf(dest, sizeof dest,
                     "%.*s/save-backups/%s-remove-%d",
                     (int)(slash - f), f, stamp, tries + 1);
        if (!grfir_path_exists(dest)) break;
        dest[0] = 0;
    }
    if (!dest[0]) return 0;
    if (!grfir_backup_tree(root, grfi_ledger_path(), dest, folder))
        return 0;
    /* Row 1020: the -remove family keeps its newest 10. The
     * folder just written is protected from its own prune, as
     * in the track wiring (Review 3). */
    {
        char sbroot[1200];
        char pruned[16][BKPR_NAME_MAX];
        const char *base = strrchr(dest, '/');
        int np, i, total;
        snprintf(sbroot, sizeof sbroot, "%.*s/save-backups",
                 (int)(slash - f), f);
        np = bkpr_prune(sbroot, "-remove", 10, pruned, 16,
                        base ? base + 1 : NULL, &total);
        for (i = 0; i < np; i++)
            fprintf(stderr, "[GRFI] remove: backup pruning: %s is "
                            "out (the newest 10 -remove backups "
                            "stay)\n", pruned[i]);
        if (total > np)
            fprintf(stderr, "[GRFI] remove: backup pruning: and %d more\n",
                    total - np);
    }
    return 1;
}

static long grfi_file_size_guest(void *ctx, const char *xbox_path)
{
    char hp[1024];
    long sz;
    (void)ctx;
    if (!xbox_host_path(xbox_path, hp, sizeof hp)) return -1;
    if (!grfir_file_size(hp, &sz)) return -1;
    return sz;
}

static int grfi_delete_save_guest(void *ctx, const char *folder)
{
    char xp[160], hp[1024];
    (void)ctx;
    snprintf(xp, sizeof xp, "U:\\%s\\", folder);
    grfi_partial_remove(xp, xbox_delete_path);
    /* Prove it on the host: the folder and every file it held are
     * gone. Not a count of the deletes (Review 3): the first shape
     * demanded exactly three, and a real save's third file,
     * SaveImage.xbx, was not one of the three the shape named --
     * so it stayed, the folder would not go, the count never
     * matched, and every retry refused the same way. A file that
     * was never there is not a failure; anything still there is. */
    {
        static const char *const names[4] = {
            "save.dat", "SaveMeta.xbx", "SaveImage.xbx", NULL
        };
        int i;
        for (i = 0; names[i]; i++) {
            snprintf(xp, sizeof xp, "U:\\%s\\%s", folder, names[i]);
            if (xbox_host_path(xp, hp, sizeof hp) &&
                grfir_path_exists(hp))
                return 0;
        }
    }
    snprintf(xp, sizeof xp, "U:\\%s", folder);
    if (xbox_host_path(xp, hp, sizeof hp) && grfir_path_exists(hp))
        return 0;
    return 1;
}

/* Entries in the tag's folder other than the save's three files;
 * -1 when the folder cannot be listed (and always on Windows, where
 * the removal helpers refuse anyway). */
static int grfi_unknown_files_guest(void *ctx, const char *folder)
{
#if defined(_WIN32)
    (void)ctx; (void)folder;
    return -1;
#else
    char xp[160], hp[1024];
    DIR *d;
    struct dirent *e;
    int extra = 0;
    (void)ctx;
    snprintf(xp, sizeof xp, "U:\\%s", folder);
    if (!xbox_host_path(xp, hp, sizeof hp)) return -1;
    d = opendir(hp);
    if (!d) return -1;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!strcasecmp(e->d_name, "save.dat") ||
            !strcasecmp(e->d_name, "SaveMeta.xbx") ||
            !strcasecmp(e->d_name, "SaveImage.xbx")) continue;
        extra++;
    }
    closedir(d);
    return extra;
#endif
}

static const struct grfi_remove_ops grfi_remove_guest_ops = {
    grfi_remove_gate_guest, grfi_slot_custom_guest, grfi_slot_value_guest,
    grfi_slot_restore_guest, grfi_slot_clear_guest,
    grfi_verify_target_guest, grfi_backup_guest, grfi_file_size_guest,
    grfi_delete_save_guest, grfi_unknown_files_guest, grfi_ops_log, NULL
};

static char s_grfi_remove_hash[65];
static volatile int s_grfi_remove_pending;

void recomp_grfi_remove_request(const char *hash_hex);
void recomp_grfi_remove_request(const char *hash_hex)
{
    if (!hash_hex || strlen(hash_hex) != 64) return;
    snprintf(s_grfi_remove_hash, sizeof s_grfi_remove_hash, "%s",
             hash_hex);
    __atomic_store_n(&s_grfi_remove_pending, 1, __ATOMIC_RELEASE);
}

static void grfi_remove_check(void)
{
    static grfi_ledger_entry entries[GRFI_SLOTS];
    int n, i, idx = -1, r, c, rc;
    int stock[4][5];
    if (!__atomic_exchange_n(&s_grfi_remove_pending, 0, __ATOMIC_ACQ_REL))
        return;
    if (!grfi_remove_enabled()) {
        fprintf(stderr, "[GRFI] remove: the master switch is off; "
                        "nothing was removed\n");
        return;
    }
    /* The entry is found by the hash the menu carried, in a fresh
     * ledger read: the list may have changed since the menu drew
     * it, and the hash still names the tag the player picked. */
    n = grfi_ledger_read(grfi_ledger_path(), entries, GRFI_SLOTS);
    for (i = 0; i < n; i++)
        if (strcmp(entries[i].hash, s_grfi_remove_hash) == 0) {
            idx = i;
            break;
        }
    if (idx < 0) {
        fprintf(stderr, "[GRFI] remove: the imported list changed "
                        "under the menu; nothing was removed\n");
        return;
    }
    for (r = 0; r < 4; r++)
        for (c = 0; c < 5; c++)
            stock[r][c] =
                (int)MEM32(GRFI_STOCK_VA + (uint32_t)(r * 5 + c) * 4u);
    rc = grfi_remove_tag(&grfi_remove_guest_ops, stock, entries[idx].slot,
                         entries[idx].folder,
                         grfi_ledger_path(), entries[idx].hash);
    if (rc < 0)
        fprintf(stderr, "[GRFI] remove: not now -- the game is "
                        "scanning or its graffiti list is open; "
                        "nothing was removed\n");
}

/* The menu's side of the list: how many imported tags there are, and
 * one tag's row text ("GRAFFITI042 - XL" -- the size only when the
 * game's own size tables read back sane and the save on disk matches
 * one of them; otherwise the name alone). The save's size is read
 * through the kernel's own path translation (row 946's follow-up:
 * the old text read a save/UserData path that is not where saves
 * live on this port). */
int recomp_grfi_tag_count(void);
int recomp_grfi_tag_count(void)
{
    return grfi_ledger_count(grfi_ledger_path());
}

/* One tag's ledger hash, for the remove request: the request
 * carries the hash, not the row index, so a list that changes
 * between the menu and the engine can never remove the wrong
 * tag (Review 3). */
int recomp_grfi_tag_hash(int idx, char *buf, size_t n);
int recomp_grfi_tag_hash(int idx, char *buf, size_t n)
{
    static grfi_ledger_entry entries[GRFI_SLOTS];
    int count = grfi_ledger_read(grfi_ledger_path(), entries, GRFI_SLOTS);
    if (idx < 0 || idx >= count || n < 65) return 0;
    snprintf(buf, n, "%s", entries[idx].hash);
    return 1;
}

int recomp_grfi_tag_label(int idx, char *buf, size_t n);
int recomp_grfi_tag_label(int idx, char *buf, size_t n)
{
    static grfi_ledger_entry entries[GRFI_SLOTS];
    int count = grfi_ledger_read(grfi_ledger_path(), entries, GRFI_SLOTS);
    char name[16];
    int kind = -1, i, sane = 1;
    if (idx < 0 || idx >= count) return 0;
    grfi_tag_name(entries[idx].slot, name, sizeof name);
    if (entries[idx].folder[0]) {
        grfi_block_sizes sizes[GRFI_KIND_COUNT];
        for (i = 0; i < GRFI_KIND_COUNT && sane; i++) {
            uint32_t base = GRFI_SIZES_VA + 16u * (uint32_t)i;
            sizes[i].a = MEM32(base);
            sizes[i].b = MEM32(base + 4);
            sizes[i].c = MEM32(base + 8);
            sizes[i].pixels = MEM32(base + 12);
            if (!sizes[i].a || !sizes[i].b || !sizes[i].c ||
                !sizes[i].pixels)
                sane = 0;
        }
        if (sane) {
            char xp[160];
            long sz;
            snprintf(xp, sizeof xp, "U:\\%s\\save.dat",
                     entries[idx].folder);
            sz = grfi_file_size_guest(NULL, xp);
            if (sz >= 0)
                kind = grfi_kind_of_file_size((uint32_t)sz, sizes);
        }
    }
    if (kind >= 0)
        snprintf(buf, n, "%s - %s", name, grfi_kind_label[kind]);
    else
        snprintf(buf, n, "%s", name);
    return 1;
}

/* One ledger tag's picture key (phone_tags.h), for REMOVE IMPORTED
 * TAG's preview in the overlay: the same evidence the label reads --
 * the ledger's folder and slot, the tag's size from its save's own
 * length against the game's size tables -- plus the canvas's place
 * in the save from those same tables. Anything short of the whole
 * chain (no folder, the tables not sane, a length no size owns, a
 * folder name the key cannot hold) is no key, and the list shows
 * no picture for that tag rather than a guess. The reader checks
 * the save's own header again before it decodes anything. */
int recomp_grfi_tag_key(int idx, PhoneTagKey *k);
int recomp_grfi_tag_key(int idx, PhoneTagKey *k)
{
    static grfi_ledger_entry entries[GRFI_SLOTS];
    int count = grfi_ledger_read(grfi_ledger_path(), entries, GRFI_SLOTS);
    grfi_block_sizes sizes[GRFI_KIND_COUNT];
    grfi_offsets o;
    int kind = -1, i, sane = 1;
    char xp[160];
    long sz;
    if (idx < 0 || idx >= count || !entries[idx].folder[0]) return 0;
    if (strlen(entries[idx].folder) >= sizeof k->folder) return 0;
    for (i = 0; i < GRFI_KIND_COUNT && sane; i++) {
        uint32_t base = GRFI_SIZES_VA + 16u * (uint32_t)i;
        sizes[i].a = MEM32(base);
        sizes[i].b = MEM32(base + 4);
        sizes[i].c = MEM32(base + 8);
        sizes[i].pixels = MEM32(base + 12);
        if (!sizes[i].a || !sizes[i].b || !sizes[i].c ||
            !sizes[i].pixels)
            sane = 0;
    }
    if (!sane) return 0;
    snprintf(xp, sizeof xp, "U:\\%s\\save.dat", entries[idx].folder);
    sz = grfi_file_size_guest(NULL, xp);
    if (sz < 0) return 0;
    kind = grfi_kind_of_file_size((uint32_t)sz, sizes);
    if (kind < 0) return 0;
    grfi_offsets_of(&sizes[kind], &o);
    memset(k, 0, sizeof *k);
    k->size = kind;
    k->value = entries[idx].slot;
    k->custom = 1;
    snprintf(k->folder, sizeof k->folder, "%s", entries[idx].folder);
    k->at = o.pixels;
    return 1;
}


/* ---- CHANGE GRAFFITI (row 1080) ----------------------------------
 * The overlay's GRAFFITI page picks a design for one size class
 * and, after its confirm, calls recomp_grfi_change_request(cls,
 * idx); the request is taken here, on the flow thread beside the
 * music steps, never on the menu's own thread. The pure half --
 * the (value, flag) identity model, the list building, the gate
 * table, the request's time box -- is grfi_change.h, host-tested;
 * below is its guest and host side, in S3's shapes throughout:
 * the slot accessors as guest calls with the save object in ECX,
 * the importer's save probe for the saved designs, the ledger
 * for the imported marks.
 *
 * The landing is the stock screen's two accessor writes for
 * (page 0, row 0, the size's column), and then the design itself
 * into the sheet the walls are drawn from (grfi_live.h). The stock
 * exit's object 7 action 25 is left to the game (review 4): it
 * mallocs two 1 MB blocks unchecked and its callers all run it
 * behind the loading screen, and the live sheet is re-read only
 * after the game frees it. The sheet is a texture the game keeps
 * for as long as it is in play and never writes again, so its
 * bytes are simply changed where they are: nothing is allocated,
 * freed or moved, on the thread that would do the freeing. Object
 * 7's busy field (+0x44 on Object_000265A0, the running action at
 * +0x48) stays a gate, so the cells never move under a rebuild that
 * is reading them.
 *
 * The menu's lists come from a snapshot taken on this thread at
 * the menu's ask (the probe walks all 280 slots, as the boot
 * import does): the current cells through the game's own
 * getters, the stock designs through the unlock set at save
 * +0xF8 (the bits func_0003A2B0 tests; the achievements probe
 * reads the same words), each saved design's size from its own
 * header byte 0, read host-side like the repair pass reads
 * headers. No thumbnails: the game's pictures ride action 0x18,
 * which this feature does not touch. */
#include "grfi_change.h"
#include "grfi_random.h"
#include "grfi_live.h"
#include "nv2a_rewritten.h"


#define GRFI_OBJ7_ID     7u          /* the async loader, object 7 */
#define GRFI_OBJ7_BUSY   0x44u       /* Object_000265A0's busy field */
#define GRFI_OBJ7_ACTION 0x48u       /* the running action, if any */
#define GRFI_OBJ7_SHEETS_IN 0x18B0u  /* the tag sheets are loaded */
#define GRFI_OBJ7_SHEETS_VS 0x18B4u  /* ... and are the versus pair */
#define GRFI_SHEET_KEY   0x102u      /* the first sheet's texture key; the second's is next */
#define GRFI_TEXKEYS_VA  (0x00252790u + 0x14u)  /* the keys' 256 buckets: {key, uses, handle, back, next} */
#define GRFI_TEXTAB_VA   0x00264F68u /* handles to D3D textures; how many at +8 */
#define GRFI_CONTIG_BASE 0x80000000u /* XBOX_CONTIG_BASE (kernel.h): where D3D's own memory is seen */

/* Set a cell's source flag (sub_0003A840 with a value: S3's
 * grfi_slot_clear_guest is the flag-0 case). The value write is
 * grfi_slot_restore_guest, whose call is the general one. */
static void grfi_slot_setflag_guest(void *ctx, int page, int row,
                                    int column, int flag)
{
    uint32_t a[4];
    (void)ctx;
    a[0] = (uint32_t)row; a[1] = (uint32_t)column;
    a[2] = (uint32_t)flag; a[3] = (uint32_t)page;
    grfi_slot_call(sub_0003A840, 0x0003A840u, 4, a);
}

/* RANDOM GRAFFITI's settings (Phase 1): the rows' settings,
 * resolved the removal switch's way -- the RECOMP_ variable
 * first, then the settings file; the shipped defaults are OFF
 * and BOTH. The shuffle service below the change's step reads
 * them through these; they are defined here, with the section's
 * helpers, and declared beside the step. */
static int grfi_random_on(void)
{
    return lazy_cfg_int("RECOMP_GRFI_RANDOM", "grfi_random", 0) != 0;
}

static int grfi_random_src(void)
{
    int v = lazy_cfg_int("RECOMP_GRFI_RANDOM_POOL", "grfi_random_pool",
                         GRFI_RANDOM_BOTH);
    return v < 0 || v > 2 ? GRFI_RANDOM_BOTH : v;
}

static uint32_t grfi_obj7_ptr(void)
{
    uint32_t game = MEM32(0x0022FCE0u), o;
    if (!game || !xbox_guest_span(game, 0x8000u)) return 0;
    o = MEM32(game + 0x98u + GRFI_OBJ7_ID * 4u);
    return xbox_guest_span(o, GRFI_OBJ7_ACTION + 4u) ? o : 0;
}

/* 1 when object 7 is idle (nothing running), 0 when busy or
 * not readable -- not readable reads as busy, never as idle. */
static int grfi_obj7_idle(void)
{
    uint32_t o = grfi_obj7_ptr();
    return o && MEM32(o + GRFI_OBJ7_BUSY) == 0;
}

/* JSRF_GRFI_WATCH=1 (test only): the settling diagnostic from
 * the spec -- object 7's action starts and query answers, the
 * JTX sheet writes, spray starts with the cells they sample,
 * and object 7's state while a change is pending. Off by
 * default; the hooks below and in the wraps only log. */
static int grfi_watch_on(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_GRFI_WATCH") ? 1 : 0;
    return on;
}

static volatile int s_grfi_watch_jtx;   /* sheet writes seen */

static void grfi_watch_sheet(int sheet)
{
    __atomic_fetch_add(&s_grfi_watch_jtx, 1, __ATOMIC_RELAXED);
    if (grfi_watch_on())
        fprintf(stderr, "[GRFIW] t=%.2f JTX sheet %d written\n",
                pad_now(), sheet);
}

/* ---- the snapshot the menu's lists are built from --------------- */

typedef struct {
    int ready;
    unsigned gen;                       /* bumped on every publish */
    grfi_pick current[GRFI_CHANGE_CLASSES];
    uint32_t bits[8];                   /* the unlock set, save +0xF8 */
    grfi_change_saved saved[GRFI_SLOTS];
    char folder[GRFI_SLOTS][16];        /* each one's, in the same places */
    int nsaved;
} grfi_change_snap;

static grfi_change_snap s_grfi_change_snap;   /* flow thread: written under s_grfi_change_seq */
/* Review 4: the flow thread publishes the snapshot while the menu
 * thread reads it, so the publish is a sequence lock (odd while
 * writing) and the menu works from its own copy, taken whole. */
static unsigned s_grfi_change_seq;
static grfi_change_snap s_grfi_change_menu;  /* menu thread's copy */
static volatile int s_grfi_change_seed_want;

/* A probed save's size class from its own header byte 0 (the
 * format func_0002D570 validates), read host-side through the
 * kernel's path translation, the repair pass's pattern. -1 when
 * the save or a sane header is not there. */
/* The first bytes of a host file, however long it is. grfir_read_file is a
 * whole-file reader (it refuses a file longer than its buffer), so a 16-byte
 * header read of a real save.dat always failed and CHANGE GRAFFITI listed no
 * saved designs at all (0.2.35-test phone log, Dec 24). */
static int grfi_read_head(const char *path, uint8_t *buf, size_t cap, size_t *len)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f) return 0;
    n = fread(buf, 1, cap, f);
    fclose(f);
    if (len) *len = n;
    return n > 0;
}

static int grfi_saved_kind_guest(const char *folder)
{
    char xp[160], hp[1024];
    uint8_t buf[16];
    size_t len = 0;
    snprintf(xp, sizeof xp, "U:\\%s\\save.dat", folder);
    if (!xbox_host_path(xp, hp, sizeof hp)) return -1;
    if (!grfi_read_head(hp, buf, sizeof buf, &len)) return -1;
    if (len < 1 || buf[0] >= GRFI_KIND_COUNT) return -1;
    return (int)buf[0];
}

/* What the cells hold now, and the unlock set. Caller holds s_grfi_running. */
static void grfi_change_read_now(grfi_change_snap *snap)
{
    int i;
    for (i = 0; i < GRFI_CHANGE_CLASSES; i++) {
        snap->current[i].value = grfi_slot_value_guest(NULL, 0, 0, i);
        snap->current[i].custom = grfi_slot_custom_guest(NULL, 0, 0, i);
    }
    if (xbox_guest_span(GRFI_SLOTOBJ_VA, 0x7100u))
        for (i = 0; i < 8; i++)
            snap->bits[i] = MEM32(GRFI_SLOTOBJ_VA + 0xF8u + (uint32_t)i * 4u);
}

static void grfi_change_publish(grfi_change_snap *snap)
{
    snap->ready = 1;
    snap->gen = s_grfi_change_snap.gen + 1;
    __atomic_fetch_add(&s_grfi_change_seq, 1, __ATOMIC_ACQ_REL);   /* odd: writing */
    __atomic_thread_fence(__ATOMIC_RELEASE);
    memcpy(&s_grfi_change_snap, snap, sizeof *snap);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_fetch_add(&s_grfi_change_seq, 1, __ATOMIC_ACQ_REL);   /* even: done */
}

/* The saved designs, a few slots a step: the 280 file opens in one step
 * would be a stall in play, where the phone asks from. It starts by itself
 * the first time play is reached, since the overlay's menu holds the game
 * and a scan it asks for can't run until it shuts; and again whenever the
 * overlay asks or the game's own graffiti screen has been open. */
#define GRFI_CHANGE_SLOTS_A_STEP 8
static int s_grfi_change_scan_slot = -1;        /* the next one, or -1 for no scan */

static void grfi_change_scan_step(int start, double now)
{
    static grfi_ledger_entry entries[GRFI_SLOTS];
    static unsigned char imported[GRFI_SLOTS];
    static grfi_change_snap snap;
    static double worst, next_look, not_before;
    static int steps;
    double t0;
    int i, n;

    if (start) s_grfi_change_scan_slot = 0;
    if (!grfi_guest_ready() || !sub_0003A820 || !sub_0003A870 || now < not_before) return;
    if (s_grfi_scan_t0 >= 0) return;    /* a list scan is in flight */
    if (s_grfi_change_scan_slot < 0) {
        /* Nothing asked: once a second, whether the cells or the unlocks moved. */
        if (!s_grfi_change_snap.ready || now < next_look) return;
        next_look = now + 1.0;
        if (__atomic_exchange_n(&s_grfi_running, 1, __ATOMIC_ACQ_REL)) return;
        snap = s_grfi_change_snap;      /* this thread's own */
        grfi_change_read_now(&snap);
        __atomic_store_n(&s_grfi_running, 0, __ATOMIC_RELEASE);
        if (memcmp(snap.current, s_grfi_change_snap.current, sizeof snap.current) ||
            memcmp(snap.bits, s_grfi_change_snap.bits, sizeof snap.bits))
            grfi_change_publish(&snap);
        return;
    }
    if (__atomic_exchange_n(&s_grfi_running, 1, __ATOMIC_ACQ_REL))
        return;                          /* the importer holds the buffers: next step */
    t0 = jsrf_now();
    if (s_grfi_change_scan_slot == 0) {
        memset(&snap, 0, sizeof snap);
        memset(imported, 0, sizeof imported);
        worst = 0;
        steps = 0;
        n = grfi_ledger_read(grfi_ledger_path(), entries, GRFI_SLOTS);
        for (i = 0; i < n; i++)
            if (entries[i].slot >= 0 && entries[i].slot < GRFI_SLOTS)
                imported[entries[i].slot] = 1;
    }
    if (s_grfi_bufs.scratch || grfi_buffers_up(1)) {
        for (n = 0; n < GRFI_CHANGE_SLOTS_A_STEP && s_grfi_change_scan_slot < GRFI_SLOTS; n++) {
            const int slot = s_grfi_change_scan_slot++;
            char folder[64];
            int kind;
            if (!grfi_save_probe(slot, 3)) continue;  /* OPEN_EXISTING */
            grfi_folder_of_path(folder, sizeof folder);
            kind = grfi_saved_kind_guest(folder);
            if (kind < 0) continue;   /* no proven class: not offered */
            snap.saved[snap.nsaved].slot = slot;
            snap.saved[snap.nsaved].kind = kind;
            snap.saved[snap.nsaved].imported = imported[slot];
            snprintf(snap.folder[snap.nsaved], sizeof snap.folder[0], "%s",
                     strlen(folder) < sizeof snap.folder[0] ? folder : "");
            snap.nsaved++;
        }
        if (s_grfi_change_scan_slot >= GRFI_SLOTS) {
            grfi_change_read_now(&snap);
            s_grfi_change_scan_slot = -1;
        }
    } else not_before = now + 10;       /* no room for its buffers: not again at once */
    __atomic_store_n(&s_grfi_running, 0, __ATOMIC_RELEASE);
    t0 = jsrf_now() - t0;
    if (t0 > worst) worst = t0;
    steps++;
    if (s_grfi_change_scan_slot < 0) {
        grfi_change_publish(&snap);
        fprintf(stderr, "[GRFI] change: %d saved designs found, in %d steps, the longest %.1f ms\n",
                snap.nsaved, steps, worst * 1000);
    }
}

/* The per-class lists, rebuilt when the snapshot moves. Menu
 * thread only (the labels, the staged pick, the request's
 * resolution); the step below works from the armed pick alone. */
static grfi_pick s_grfi_change_list[GRFI_CHANGE_CLASSES]
                                   [GRFI_CHANGE_PER_CLASS + GRFI_SLOTS];
static int s_grfi_change_list_n[GRFI_CHANGE_CLASSES];
static unsigned s_grfi_change_list_gen;

/* Menu thread: take the newest published snapshot whole into the
 * menu's copy (a retry while a publish is under way). */
static void grfi_change_menu_refresh(void)
{
    static grfi_change_snap tmp;
    int tries;
    for (tries = 0; tries < 8; tries++) {
        unsigned a = __atomic_load_n(&s_grfi_change_seq, __ATOMIC_ACQUIRE), b;
        if (a & 1u) continue;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        memcpy(&tmp, &s_grfi_change_snap, sizeof tmp);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        b = __atomic_load_n(&s_grfi_change_seq, __ATOMIC_ACQUIRE);
        if (a == b) {
            if (tmp.ready && tmp.gen != s_grfi_change_menu.gen)
                memcpy(&s_grfi_change_menu, &tmp, sizeof tmp);
            return;
        }
    }
}

static void grfi_change_lists(void)
{
    int c;
    /* Its first snapshot when there is one; after that only when asked
     * (recomp_grfi_change_seed, _refresh), so a list never moves under a
     * pick: a place in it is what the menu hands over. */
    if (!s_grfi_change_menu.ready) grfi_change_menu_refresh();
    if (s_grfi_change_list_gen == s_grfi_change_menu.gen &&
        s_grfi_change_menu.ready)
        return;
    for (c = 0; c < GRFI_CHANGE_CLASSES; c++)
        s_grfi_change_list_n[c] =
            grfi_change_build_list(c, s_grfi_change_menu.bits,
                                   s_grfi_change_menu.saved,
                                   s_grfi_change_menu.nsaved,
                                   s_grfi_change_list[c],
                                   GRFI_CHANGE_PER_CLASS + GRFI_SLOTS);
    s_grfi_change_list_gen = s_grfi_change_menu.gen;
}

/* The menu's side: ask for a fresh snapshot, and whether the row
 * can offer anything (the step keeps s_grfi_change_ok current:
 * in play, no race or scene, the game's screen shut). */
static volatile int s_grfi_change_ok;

void recomp_grfi_change_seed(void);
void recomp_grfi_change_seed(void)
{
    grfi_change_menu_refresh();
    __atomic_store_n(&s_grfi_change_seed_want, 1, __ATOMIC_RELEASE);
}

/* The newest the flow thread has, without asking for a scan: after a change. */
void recomp_grfi_change_refresh(void);
void recomp_grfi_change_refresh(void) { grfi_change_menu_refresh(); }

/* Whether a change could be made here, lists read or not. */
int recomp_grfi_change_can(void);
int recomp_grfi_change_can(void) { return __atomic_load_n(&s_grfi_change_ok, __ATOMIC_ACQUIRE); }

int recomp_grfi_change_ready(void);
int recomp_grfi_change_ready(void)
{
    grfi_change_lists();
    return s_grfi_change_menu.ready &&
           __atomic_load_n(&s_grfi_change_ok, __ATOMIC_ACQUIRE);
}

int recomp_grfi_change_size_name(int cls, char *buf, size_t n);
int recomp_grfi_change_size_name(int cls, char *buf, size_t n)
{
    if (cls < 0 || cls >= GRFI_CHANGE_CLASSES) return 0;
    snprintf(buf, n, "%s", grfi_kind_label[cls]);
    return 1;
}

int recomp_grfi_change_size_label(int cls, char *buf, size_t n);
int recomp_grfi_change_size_label(int cls, char *buf, size_t n)
{
    char tail[40];
    grfi_change_lists();
    if (cls < 0 || cls >= GRFI_CHANGE_CLASSES || !s_grfi_change_menu.ready)
        return 0;
    grfi_change_pick_tail(s_grfi_change_menu.current[cls], cls,
                          tail, sizeof tail);
    snprintf(buf, n, "%s - %s", grfi_kind_label[cls], tail);
    return 1;
}

int recomp_grfi_change_design_count(int cls);
int recomp_grfi_change_design_count(int cls)
{
    grfi_change_lists();
    if (cls < 0 || cls >= GRFI_CHANGE_CLASSES || !s_grfi_change_menu.ready)
        return 0;
    return s_grfi_change_list_n[cls];
}

int recomp_grfi_change_design_label(int cls, int idx, char *buf, size_t n);
int recomp_grfi_change_design_label(int cls, int idx, char *buf, size_t n)
{
    grfi_change_lists();
    if (cls < 0 || cls >= GRFI_CHANGE_CLASSES || !s_grfi_change_menu.ready)
        return 0;
    if (idx < 0 || idx >= s_grfi_change_list_n[cls]) return 0;
    grfi_change_pick_label(s_grfi_change_list[cls][idx], cls, buf, n);
    return 1;
}

int recomp_grfi_change_design_current(int cls);
int recomp_grfi_change_design_current(int cls)
{
    grfi_change_lists();
    if (cls < 0 || cls >= GRFI_CHANGE_CLASSES || !s_grfi_change_menu.ready)
        return -1;
    return grfi_change_find(s_grfi_change_list[cls],
                            s_grfi_change_list_n[cls],
                            s_grfi_change_menu.current[cls]);
}

/* Where a design has its picture (phone_tags.h), and how long the save it is
 * in must be. 0: a save we can't place it in. */
static int grfi_change_key(const grfi_change_snap *snap, grfi_pick p, int cls, PhoneTagKey *k, uint32_t *whole)
{
    grfi_block_sizes s;
    grfi_offsets o;
    const uint32_t base = GRFI_SIZES_VA + 16u * (uint32_t)cls;
    int i;
    memset(k, 0, sizeof *k);
    *whole = 0;
    k->size = cls;
    k->value = p.value;
    k->custom = p.custom;
    if (!k->custom) return 1;
    for (i = 0; i < snap->nsaved; i++)
        if (snap->saved[i].slot == k->value) break;
    if (i == snap->nsaved || !xbox_guest_span(base, 16u)) return 0;
    memcpy(k->folder, snap->folder[i], sizeof snap->folder[i]);
    s.a = MEM32(base); s.b = MEM32(base + 4); s.c = MEM32(base + 8); s.pixels = MEM32(base + 12);
    if (s.a > (4u << 20) || s.b > (4u << 20) || s.c > (4u << 20) ||
        s.pixels < grfi_dxt3_size(cls) || s.pixels > (4u << 20)) return 0;
    grfi_offsets_of(&s, &o);
    k->at = o.pixels;
    *whole = grfi_file_size(&s);
    return k->folder[0] != 0;
}

/* The same for a design in a size's list, for the phone. 0: no such design. */
int recomp_grfi_change_design_key(int cls, int idx, PhoneTagKey *k);
int recomp_grfi_change_design_key(int cls, int idx, PhoneTagKey *k)
{
    uint32_t whole;
    grfi_change_lists();
    memset(k, 0, sizeof *k);
    if (cls < 0 || cls >= GRFI_CHANGE_CLASSES || !s_grfi_change_menu.ready ||
        idx < 0 || idx >= s_grfi_change_list_n[cls]) return 0;
    return grfi_change_key(&s_grfi_change_menu, s_grfi_change_list[cls][idx], cls, k, &whole);
}

/* ---- the request and its step ------------------------------------ */

static grfi_change_req s_grfi_change_req;   /* flow thread only */
static volatile int s_grfi_change_live;   /* armed, not yet landed */
/* Review 4: the menu thread hands a pick to the flow thread in one
 * word -- bit 31 valid, bit 30 the source flag, bits 27..29 the size,
 * bits 0..15 the value -- and the flow thread arms its own request
 * from it, so the two threads never share the request itself. */
static uint32_t s_grfi_change_post;
static volatile int s_grfi_change_said;

/* The last request's end: 0 none was made, 1 still waiting for its moment,
 * 2 set and on the walls, 3 no safe moment came, 4 the design wasn't there
 * any more, 5 set, and the walls show it once the game next loads. */
int recomp_grfi_change_result(void);
int recomp_grfi_change_result(void) { return __atomic_load_n(&s_grfi_change_said, __ATOMIC_ACQUIRE); }

void recomp_grfi_change_request(int cls, int idx);
void recomp_grfi_change_request(int cls, int idx)
{
    char desc[48];
    grfi_pick p;
    grfi_change_lists();
    if (cls < 0 || cls >= GRFI_CHANGE_CLASSES || !s_grfi_change_menu.ready)
        return;
    if (idx < 0 || idx >= s_grfi_change_list_n[cls]) return;
    p = s_grfi_change_list[cls][idx];
    if (p.value < 0 || p.value > 0xFFFF) return;
    __atomic_store_n(&s_grfi_change_said, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&s_grfi_change_post,
                     0x80000000u | (p.custom ? 0x40000000u : 0u) |
                     ((uint32_t)cls << 27) | (uint32_t)p.value,
                     __ATOMIC_RELEASE);
    grfi_change_pick_describe(p, cls, desc, sizeof desc);
    fprintf(stderr, "[GRFI] change: asked for %s\n", desc);
}

/* The scene the gates read, in skater_swap.c's terms (the game
 * manager's objects, the pad driver, the skater it drives). */
#define GRFIC_FLOW_STATE   0x5Cu
#define GRFIC_FLOW_MISSION 0x58u
#define GRFIC_FLOW_BUSY    0x1038u
#define GRFIC_FLOW_SPAN    0x1070u
#define GRFIC_MISSION_TITLE 0x5Au
#define GRFIC_ST_PLAY      15u
#define GRFIC_OBJ_DRIVER   0x0Cu
#define GRFIC_DRV_CLASS    0x001CD570u
#define GRFIC_DRV_PORT     0x8ACu
#define GRFIC_DRV_MODE     0x8B4u    /* 0: the pad moves the skater */
#define GRFIC_DRV_SKATER   0x8D4u
#define GRFIC_PORT_ACTIVE  0x00251F20u
#define GRFIC_CHR_SPRAY    0xE3Cu    /* the graffiti camera, asked for */
#define GRFIC_VAR_PAUSE_KIND 0x1B3u
#define GRFIC_VAR_COUNTDOWN  0x1B4u
#define GRFIC_PAUSE_FULL   0x80000000u
#define GRFIC_PAUSE_RACE   0x40000000u

static int grfi_change_scene(uint32_t *gm_out, uint32_t *player_out)
{
    uint32_t gm = MEM32(0x0022FCE0u), drv, port, id, player;
    if (!gm || !xbox_guest_span(gm, 0x8000u)) return 0;
    drv = MEM32(gm + 0x98u + GRFIC_OBJ_DRIVER * 4u);
    if (!drv || !xbox_guest_span(drv, GRFIC_DRV_SKATER + 4u)) return 0;
    if (MEM32(drv) != GRFIC_DRV_CLASS || MEM32(drv + GRFIC_DRV_MODE) != 0)
        return 0;
    port = MEM32(drv + GRFIC_DRV_PORT);
    if (port == 4u) port = MEM32(GRFIC_PORT_ACTIVE);
    if (port >= 4u) return 0;
    id = MEM32(drv + GRFIC_DRV_SKATER);
    if (id >= 0x1DF4u) return 0;
    player = MEM32(gm + 0x98u + id * 4u);
    if (!player || !xbox_guest_span(player, 0xFC0u)) return 0;
    *gm_out = gm;
    *player_out = player;
    return 1;
}

/* Re-prove a pick at the landing moment: a stock design still unlocked. One
 * of the player's own was proven by the read that brought its picture. The
 * caller holds s_grfi_running. */
static int grfi_change_revalidate(grfi_pick pick, int cls)
{
    uint32_t bits[8];
    int i;
    if (pick.custom) return 1;
    if (!xbox_guest_span(GRFI_SLOTOBJ_VA, 0x7100u)) return 0;
    for (i = 0; i < 8; i++)
        bits[i] = MEM32(GRFI_SLOTOBJ_VA + 0xF8u + (uint32_t)i * 4u);
    return grfi_change_stock_unlocked(bits, cls, pick.value - cls * GRFI_CHANGE_PER_CLASS);
}

/* ---- the sheets the walls are drawn from -------------------------- */

/* Where a live sheet's bytes are, or 0 and why not. By the game's own road
 * to a texture: its key's bucket, the handle, the D3D texture, its data. */
static uint32_t grfi_live_sheet(int sheet, const char **why)
{
    const uint32_t key = GRFI_SHEET_KEY + (uint32_t)sheet, o = grfi_obj7_ptr();
    uint32_t node, tab, tex, va;
    int n;
    *why = "the game has no graffiti sheets loaded";
    if (!o || !xbox_guest_readable(o, GRFI_OBJ7_SHEETS_VS + 4u) || !MEM32(o + GRFI_OBJ7_SHEETS_IN)) return 0;
    *why = "the sheets loaded are the versus ones";
    if (MEM32(o + GRFI_OBJ7_SHEETS_VS)) return 0;
    *why = "the sheet's texture wasn't found";
    node = MEM32(GRFI_TEXKEYS_VA + (key & 0xFFu) * 4u);
    for (n = 0; ; n++, node = MEM32(node + 0x10u)) {
        if (n == 0x400 || !xbox_guest_readable(node, 0x18u)) return 0;
        if (MEM32(node) == key) break;
    }
    tab = MEM32(GRFI_TEXTAB_VA);
    if (MEM32(node + 8u) >= MEM32(GRFI_TEXTAB_VA + 8u) || MEM32(node + 8u) > 0xFFFFu) return 0;
    tab += MEM32(node + 8u) * 4u;
    if (!xbox_guest_readable(tab, 4u)) return 0;
    tex = MEM32(tab);
    if (!xbox_guest_readable(tex, 0x14u)) return 0;
    *why = "the sheet's texture isn't the kind we know";
    va = GRFI_CONTIG_BASE + (MEM32(tex + 4u) & 0x0FFFFFFFu);
    if (!grfi_sheet_format(MEM32(tex + 0xCu)) || xbox_ContiguousBlockSize(va) < GRFI_SHEET_BYTES) return 0;
    return va;
}

/* The design just read, onto the walls. 1: the next frames show it. */
static int grfi_live_show(int cls)
{
    const uint8_t *canvas = grfi_live_canvas();
    const char *why = "the design wasn't read";
    grfi_place p;
    uint32_t va;
    if (!canvas || !grfi_place_of(cls, &p) || !(va = grfi_live_sheet(p.sheet, &why))) {
        fprintf(stderr, "[GRFI] live: not on the walls yet: %s\n", why);
        return 0;
    }
    va += p.y * GRFI_SHEET_PITCH;
    grfi_place_put(&p, (uint8_t *)g_xbox_mem_offset + va, canvas);
    nv2a_rewritten_post(va, p.h * GRFI_SHEET_PITCH);
    fprintf(stderr, "[GRFI] live: %s put into sheet %d at %08X\n", grfi_kind_label[cls], p.sheet, va);
    return 1;
}

/* RANDOM GRAFFITI's settings and shuffle service (Phase 1): the
 * accessors are defined with the section's helpers above, the
 * service itself below the step; both are declared here so the
 * step can call the service and the service can read them. */
static int grfi_random_on(void);
static int grfi_random_src(void);
static void grfi_random_step(uint32_t flow, double now, int scene_ok,
                             int in_play, const grfi_change_env *env);
static void grfi_change_step(uint32_t flow, double now, int pad_down)
{
    grfi_change_env env;
    uint32_t gm = 0, player = 0, missing;
    int in_play = 0, race = 0, screen_open = 0, scene_ok;
    static uint32_t s_watch_area;
    static int s_watch_spray, s_watch_jtx_at_area;
    static int s_asked;                 /* the waiting pick's design is being read, or was */
    (void)pad_down;

    /* A confirmed pick from the menu: arm the request here. */
    {
        uint32_t w = __atomic_exchange_n(&s_grfi_change_post, 0u, __ATOMIC_ACQ_REL);
        if (w & 0x80000000u) {
            grfi_pick p;
            p.value = (int)(w & 0xFFFFu);
            p.custom = (w & 0x40000000u) ? 1 : 0;
            grfi_change_req_arm(&s_grfi_change_req, (int)((w >> 27) & 7u), p, now);
            s_asked = 0;
            __atomic_store_n(&s_grfi_change_live, 1, __ATOMIC_RELEASE);
        }
    }

    scene_ok = xbox_guest_span(flow, GRFIC_FLOW_SPAN) &&
               grfi_change_scene(&gm, &player);
    if (scene_ok) {
        uint32_t kind = MEM32(gm + 0x7868u + GRFIC_VAR_PAUSE_KIND * 4u);
        in_play = MEM32(flow + GRFIC_FLOW_STATE) == GRFIC_ST_PLAY &&
                  MEM32(flow + GRFIC_FLOW_MISSION) != GRFIC_MISSION_TITLE &&
                  MEM32(flow + GRFIC_FLOW_BUSY) == 0;
        race = !(kind & GRFIC_PAUSE_FULL) || (kind & GRFIC_PAUSE_RACE) ||
               MEM32(gm + 0x7868u + GRFIC_VAR_COUNTDOWN * 4u) != 0;
        screen_open = MEM32(gm + 0x7868u + GRFI_SCREEN_IDX * 4u) != 0;
    }

    memset(&env, 0, sizeof env);
    env.guest_ready = grfi_guest_ready();
    env.accessors_linked = sub_0003A7F0 && sub_0003A840 &&
                           sub_0003A820 && sub_0003A870;
    env.importer_running = s_grfi_running;
    env.removal_pending =
        __atomic_load_n(&s_grfi_remove_pending, __ATOMIC_ACQUIRE) != 0;   /* 0.2.35's hash-named removal */
    env.scan_in_flight = s_grfi_scan_t0 >= 0;
    env.screen_open = screen_open;
    env.in_play = in_play;
    env.race_or_scene = race;
    env.spray_active = scene_ok && MEM32(player + GRFIC_CHR_SPRAY) != 0;
    env.obj7_idle = grfi_obj7_idle();

    /* Out of play the game may read its cache drive: the last change's
     * write there ends first. */
    if (!in_play) grfi_live_settle();

    /* The waiting pick's design, read on a thread of its own. */
    if (__atomic_load_n(&s_grfi_change_live, __ATOMIC_ACQUIRE)) {
        if (!s_asked) {
            const grfi_change_req *r = &s_grfi_change_req;
            PhoneTagKey k;
            uint32_t whole;
            if (!grfi_change_key(&s_grfi_change_snap, r->pick, r->cls, &k, &whole)) {
                k.folder[0] = 0;        /* no such save: the reader says so */
                k.at = 0;
            }
            s_asked = grfi_live_ask(&k, whole);
        }
        env.design_read = s_asked && grfi_live_state() != GRFI_LIVE_BUSY;
    }
    missing = grfi_change_gates_missing(&env);

    {
        static int was_open;
        int start = 0;
        if (screen_open) was_open = 1;
        else if (env.guest_ready && !env.removal_pending) {
            if (__atomic_exchange_n(&s_grfi_change_seed_want, 0, __ATOMIC_ACQ_REL)) start = 1;
            if (was_open || (in_play && !s_grfi_change_snap.ready && s_grfi_change_scan_slot < 0)) start = 1;
            was_open = 0;
            grfi_change_scan_step(start, now);
        }
    }

    /* The row's dimming: the context gates only (the moment
     * gates are the step's own business). */
    __atomic_store_n(&s_grfi_change_ok,
                     env.guest_ready && env.accessors_linked &&
                     in_play && !race && !screen_open,
                     __ATOMIC_RELEASE);

    /* The watch: spray starts, with the cells a spray samples
     * and whether a rebuild has run since the area was entered. */
    if (grfi_watch_on() && scene_ok) {
        uint32_t area = MEM32(flow + GRFIC_FLOW_MISSION);
        int spray = env.spray_active;
        if (area != s_watch_area) {
            s_watch_area = area;
            s_watch_jtx_at_area =
                __atomic_load_n(&s_grfi_watch_jtx, __ATOMIC_RELAXED);
        }
        if (spray && !s_watch_spray && env.accessors_linked &&
            env.guest_ready) {
            char cells[256];
            size_t at = 0;
            int c;
            cells[0] = 0;
            for (c = 0; c < GRFI_CHANGE_CLASSES; c++) {
                grfi_pick cur;
                char tail[40];
                cur.value = grfi_slot_value_guest(NULL, 0, 0, c);
                cur.custom = grfi_slot_custom_guest(NULL, 0, 0, c);
                grfi_change_pick_tail(cur, c, tail, sizeof tail);
                at += (size_t)snprintf(cells + at, sizeof cells - at,
                                       "%s%s=%s", c ? " " : "",
                                       grfi_kind_label[c], tail);
                if (at >= sizeof cells) break;
            }
            fprintf(stderr, "[GRFIW] t=%.2f spray start: cells %s | "
                            "rebuild since area entry: %s\n",
                    now, cells,
                    __atomic_load_n(&s_grfi_watch_jtx,
                                    __ATOMIC_RELAXED) !=
                    s_watch_jtx_at_area ? "yes" : "no");
        }
        s_watch_spray = spray;
    }

    /* The watch: object 7's state while a change is pending. */
    if (grfi_watch_on()) {
        if (__atomic_load_n(&s_grfi_change_live, __ATOMIC_ACQUIRE)) {
            uint32_t o = grfi_obj7_ptr();
            fprintf(stderr, "[GRFIW] t=%.2f pending: obj7 busy %d "
                            "action %u, gates missing %08X\n",
                    now, o ? (int)MEM32(o + GRFI_OBJ7_BUSY) : -1,
                    o ? MEM32(o + GRFI_OBJ7_ACTION) : 0u, missing);
        }
    }

    /* RANDOM GRAFFITI's shuffle (Phase 1), on this thread under
     * the same snapshot and gates: it arms on an area entry and
     * lands its classes around the change, never against it. */
    grfi_random_step(flow, now, scene_ok, in_play, &env);

    if (!__atomic_load_n(&s_grfi_change_live, __ATOMIC_ACQUIRE)) return;

    /* The landing takes the importer's lock for its probe and
     * writes; if the importer holds it, this step simply waits. */
    {
        int held = 0;
        if (missing == 0) {
            if (__atomic_exchange_n(&s_grfi_running, 1, __ATOMIC_ACQ_REL))
                missing |= GRFI_GATE_IMPORTER;
            else
                held = 1;
        }
        {
        int act = grfi_change_req_step(&s_grfi_change_req, now, missing);
        if (act == GRFI_STEP_LAPSE) {
            __atomic_store_n(&s_grfi_change_live, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&s_grfi_change_said, 3, __ATOMIC_RELEASE);
            if (grfi_live_state() != GRFI_LIVE_BUSY) grfi_live_drop();
            fprintf(stderr, "[GRFI] change: no safe moment came: "
                            "not changed (gates missing %03X)\n", missing);
        } else if (act == GRFI_STEP_LAND) {
            grfi_change_req *r = &s_grfi_change_req;
            __atomic_store_n(&s_grfi_change_live, 0, __ATOMIC_RELEASE);
            if (!grfi_live_canvas() || !grfi_change_revalidate(r->pick, r->cls)) {
                __atomic_store_n(&s_grfi_change_said, 4, __ATOMIC_RELEASE);
                fprintf(stderr, "[GRFI] change: the pick is no "
                                "longer there to take (%s); nothing "
                                "was changed\n",
                        grfi_live_canvas() ? "it isn't unlocked" : grfi_live_why());
                grfi_live_drop();
            } else {
                grfi_pick from;
                char from_desc[48], to_tail[48];
                int shown;
                from.value = grfi_slot_value_guest(NULL, 0, 0, r->cls);
                from.custom = grfi_slot_custom_guest(NULL, 0, 0, r->cls);
                grfi_slot_restore_guest(NULL, 0, 0, r->cls, r->pick.value);
                grfi_slot_setflag_guest(NULL, 0, 0, r->cls, r->pick.custom);
                /* Review 4: no rebuild here. Object 7's action 25 mallocs
                 * two 1 MB blocks with no failure check and writes the
                 * tag sheets; every stock caller runs it behind the
                 * loading screen. The game's own loads make the sheets
                 * from these cells; until then the design goes into the
                 * live one, and into its file on the cache drive, which
                 * a return from a Test Run reads again as it is. */
                shown = grfi_live_show(r->cls);
                grfi_live_keep();
                grfi_change_req_landed(r, 1);
                if (s_grfi_change_snap.ready) {
                    static grfi_change_snap snap;
                    snap = s_grfi_change_snap;
                    grfi_change_read_now(&snap);
                    grfi_change_publish(&snap);
                }
                __atomic_store_n(&s_grfi_change_said, shown ? 2 : 5, __ATOMIC_RELEASE);
                grfi_change_pick_describe(from, r->cls,
                                          from_desc, sizeof from_desc);
                grfi_change_pick_tail(r->pick, r->cls,
                                      to_tail, sizeof to_tail);
                fprintf(stderr, "[GRFI] change: %s -> %s; %s\n", from_desc, to_tail,
                        shown ? "on the walls now"
                              : "it shows once the game next rebuilds its graffiti (the next chapter, or loading the save)");
            }
        }
        }
        if (held)
            __atomic_store_n(&s_grfi_running, 0, __ATOMIC_RELEASE);
    }
}


/* ---- RANDOM GRAFFITI, Phase 1: the Slot Shuffle ------------------
 * (RANDOM-GRAFFITI-SPEC-2026-12-26.md section 5; the pure half is
 * grfi_random.h, host-tested.) At each area load, one design is
 * drawn from the player's pool for each size and landed through
 * the change's own road: the cell writes, then the design into
 * the live sheet, under the change's gates and its importer lock.
 * One design per size per area -- every spot of a size shows the
 * area's pick, sprayed spots included, and the picks become the
 * player's, kept when the game saves. The per-spot deal is
 * Phase 2 of the spec and is not this.
 *
 * The service runs inside grfi_change_step, on the flow thread,
 * over the change's snapshot: an area entry arms it, a fresh scan
 * of the saved designs follows (the menu's own seed), the plan
 * is drawn from the snapshot, and the classes land one at a
 * time. A manual CHANGE GRAFFITI always goes first: its ask
 * takes the design reader ahead of this service every step, and
 * the shuffle waits with its hands off the reader until the
 * change retires, then resumes where it stopped. The whole
 * shuffle is bounded by the change's patient limit
 * (GRFI_CHANGE_LIMIT); what has not landed by then is given up,
 * and what already landed stays -- each class's landing is
 * whole, like a change's. */

enum { GRFI_RAND_IDLE, GRFI_RAND_SCAN, GRFI_RAND_LAND, GRFI_RAND_PAUSED };

typedef struct {
    int phase;
    uint32_t area;          /* the mission word this shuffle belongs to */
    int src;                /* the POOL setting, taken at the arm */
    int cls;                /* the class being landed */
    int asked;              /* this class's design read is under way */
    int landed;             /* classes put on the walls so far */
    double deadline;        /* arm + GRFI_CHANGE_LIMIT */
    double checked;         /* the last settings re-read while busy */
    grfi_pick want[GRFI_CHANGE_CLASSES];
    int change[GRFI_CHANGE_CLASSES];
} grfi_rand_state;

static grfi_rand_state s_grfi_rand;
static uint32_t s_grfi_rand_area;   /* the area the last arm belongs to */
static uint32_t s_grfi_rand_lcg;    /* the draw state, across areas */
static int s_grfi_rand_seeded;

/* The rows' settings are read through grfi_random_on and
 * grfi_random_src, defined with the section's helpers above. */

static void grfi_random_seed_once(double now)
{
    if (s_grfi_rand_seeded) return;
    s_grfi_rand_seeded = 1;
    s_grfi_rand_lcg = shuffle_seed_from_clock(
        (uint32_t)now,
        (uint32_t)((now - (double)(uint32_t)now) * 1000000.0));
}

/* Give the shuffle up: its read, if one is out and finished, is
 * dropped (a read still running is the next ask's to drop, the
 * reader's own rule), and nothing more lands for this area. */
static void grfi_random_abandon(const char *why)
{
    if (s_grfi_rand.asked && grfi_live_state() != GRFI_LIVE_BUSY)
        grfi_live_drop();
    s_grfi_rand.asked = 0;
    s_grfi_rand.phase = GRFI_RAND_IDLE;
    fprintf(stderr, "[GRFI] random: given up: %s\n", why);
}

/* The next class that changes, or the end of the shuffle. */
static void grfi_random_advance(void)
{
    grfi_rand_state *r = &s_grfi_rand;
    r->cls++;
    while (r->cls < GRFI_CHANGE_CLASSES && !r->change[r->cls]) r->cls++;
    if (r->cls < GRFI_CHANGE_CLASSES) return;
    if (r->landed > 0) {
        /* The menu's lists read the snapshot: put the new cells
         * in it, the change landing's way. (The once-a-second
         * refresh would catch them anyway.) */
        if (!__atomic_exchange_n(&s_grfi_running, 1, __ATOMIC_ACQ_REL)) {
            static grfi_change_snap snap;
            snap = s_grfi_change_snap;
            grfi_change_read_now(&snap);
            grfi_change_publish(&snap);
            __atomic_store_n(&s_grfi_running, 0, __ATOMIC_RELEASE);
        }
        fprintf(stderr, "[GRFI] random: the area's shuffle is on: "
                        "%d size%s changed\n",
                r->landed, r->landed == 1 ? "" : "s");
    }
    r->phase = GRFI_RAND_IDLE;
}

/* One class's landing, the change's own shape: the design read
 * first, then -- at a moment every gate allows -- the two cell
 * writes and the design into the live sheet and its cache file,
 * under the importer's lock. A class whose design has gone, or
 * whose moment never comes, is skipped whole; nothing is ever
 * half-applied. */
static void grfi_random_land(const grfi_change_env *env)
{
    grfi_rand_state *r = &s_grfi_rand;
    const int c = r->cls;
    if (!r->asked) {
        PhoneTagKey k;
        uint32_t whole;
        if (!grfi_change_key(&s_grfi_change_snap, r->want[c], c,
                             &k, &whole)) {
            fprintf(stderr, "[GRFI] random: %s: the drawn design is "
                            "no longer there to take; skipped\n",
                    grfi_kind_label[c]);
            grfi_random_advance();
            return;
        }
        r->asked = grfi_live_ask(&k, whole);
        if (!r->asked) return;      /* the reader is busy: next step */
    }
    {
        grfi_change_env e2 = *env;
        int st;
        e2.design_read = r->asked &&
                         grfi_live_state() != GRFI_LIVE_BUSY;
        if (grfi_change_gates_missing(&e2)) return;   /* not the moment */
        st = grfi_live_state();
        if (st == GRFI_LIVE_BAD) {
            fprintf(stderr, "[GRFI] random: %s: the design could not "
                            "be read (%s); skipped\n",
                    grfi_kind_label[c], grfi_live_why());
            grfi_live_drop();
            r->asked = 0;
            grfi_random_advance();
            return;
        }
        if (st != GRFI_LIVE_READY) return;
    }
    /* The landing takes the importer's lock, like a change's; if
     * the importer holds it, this step simply waits. */
    if (__atomic_exchange_n(&s_grfi_running, 1, __ATOMIC_ACQ_REL))
        return;
    if (!grfi_live_canvas() || !grfi_change_revalidate(r->want[c], c)) {
        fprintf(stderr, "[GRFI] random: %s: the drawn design is no "
                        "longer there to take; skipped\n",
                grfi_kind_label[c]);
        grfi_live_drop();
    } else {
        grfi_pick from;
        from.value = grfi_slot_value_guest(NULL, 0, 0, c);
        from.custom = grfi_slot_custom_guest(NULL, 0, 0, c);
        if (grfi_random_pick_equal(from, r->want[c])) {
            grfi_live_drop();   /* the cell already holds the draw */
        } else {
            char from_desc[48], to_tail[48];
            int shown;
            grfi_slot_restore_guest(NULL, 0, 0, c, r->want[c].value);
            grfi_slot_setflag_guest(NULL, 0, 0, c, r->want[c].custom);
            shown = grfi_live_show(c);
            grfi_live_keep();
            grfi_change_pick_describe(from, c, from_desc,
                                      sizeof from_desc);
            grfi_change_pick_tail(r->want[c], c, to_tail,
                                  sizeof to_tail);
            fprintf(stderr, "[GRFI] random: %s: %s -> %s; %s\n",
                    grfi_kind_label[c], from_desc, to_tail,
                    shown ? "on the walls now"
                          : "it shows once the game next rebuilds "
                            "its graffiti");
            r->landed++;
        }
    }
    __atomic_store_n(&s_grfi_running, 0, __ATOMIC_RELEASE);
    r->asked = 0;
    grfi_random_advance();
}

static void grfi_random_step(uint32_t flow, double now, int scene_ok,
                             int in_play, const grfi_change_env *env)
{
    grfi_rand_state *r = &s_grfi_rand;
    uint32_t area = scene_ok ? MEM32(flow + GRFIC_FLOW_MISSION) : 0;

    /* The title is a leaving: the next entry into the same area
     * is a new load there, and shuffles again. */
    if (scene_ok && area == GRFIC_MISSION_TITLE) s_grfi_rand_area = 0;

    /* A shuffle still working belongs to its area, to its time
     * box, and to the switch staying on. */
    if (r->phase != GRFI_RAND_IDLE && scene_ok && area &&
        area != r->area)
        grfi_random_abandon("the area changed under it");
    if (r->phase != GRFI_RAND_IDLE && now > r->deadline)
        grfi_random_abandon("no safe moment came");
    if (r->phase != GRFI_RAND_IDLE && now - r->checked >= 1.0) {
        r->checked = now;
        if (!grfi_random_on())
            grfi_random_abandon("switched off");
    }
    if (r->phase == GRFI_RAND_LAND &&
        __atomic_load_n(&s_grfi_change_live, __ATOMIC_ACQUIRE)) {
        /* A manual change takes the reader: the shuffle waits,
         * hands off it, until the change retires. Its own read,
         * if one is out, is the change's ask to drop or wait out;
         * the class is re-asked on resume. */
        r->phase = GRFI_RAND_PAUSED;
        r->asked = 0;
    }
    if (r->phase == GRFI_RAND_PAUSED &&
        !__atomic_load_n(&s_grfi_change_live, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&s_grfi_change_post, __ATOMIC_ACQUIRE))
        r->phase = GRFI_RAND_LAND;

    /* The arm: a new in-play area, the feature on, nothing else
     * landing. An entry seen while a change is live is let go --
     * the player's own pick is not shuffled over. */
    if (r->phase == GRFI_RAND_IDLE && scene_ok && in_play && area &&
        area != GRFIC_MISSION_TITLE && area != s_grfi_rand_area &&
        !__atomic_load_n(&s_grfi_change_live, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&s_grfi_change_post, __ATOMIC_ACQUIRE) &&
        grfi_random_on()) {
        memset(r, 0, sizeof *r);
        r->phase = GRFI_RAND_SCAN;
        r->area = area;
        r->src = grfi_random_src();
        r->deadline = now + GRFI_CHANGE_LIMIT;
        r->checked = now;
        grfi_random_seed_once(now);
        s_grfi_rand_area = area;
        __atomic_store_n(&s_grfi_change_seed_want, 1, __ATOMIC_RELEASE);
        fprintf(stderr, "[GRFI] random: a new area: a shuffle "
                        "is drawn\n");
    }

    if (r->phase == GRFI_RAND_SCAN) {
        static grfi_pick poolbuf[GRFI_RANDOM_POOL_MAX];
        static grfi_pick scratch[GRFI_RANDOM_POOL_MAX];
        int n;
        if (s_grfi_change_scan_slot >= 0 || !s_grfi_change_snap.ready)
            return;                 /* the scan is still walking */
        n = grfi_random_plan(&s_grfi_rand_lcg,
                             s_grfi_change_snap.bits,
                             s_grfi_change_snap.saved,
                             s_grfi_change_snap.nsaved, r->src,
                             s_grfi_change_snap.current,
                             r->want, r->change, poolbuf, scratch);
        if (n <= 0) {
            fprintf(stderr, "[GRFI] random: the draw kept every "
                            "size as it was\n");
            r->phase = GRFI_RAND_IDLE;
            return;
        }
        r->cls = 0;
        while (r->cls < GRFI_CHANGE_CLASSES && !r->change[r->cls])
            r->cls++;
        r->asked = 0;
        r->landed = 0;
        r->phase = GRFI_RAND_LAND;
        fprintf(stderr, "[GRFI] random: %d size%s to change\n",
                n, n == 1 ? "" : "s");
    }
    if (r->phase == GRFI_RAND_LAND)
        grfi_random_land(env);
}


/* The graffiti list's start functions are NOT hooked for import
 * any more (0.2.18): the import runs at boot; the overlay's
 * ADD GRAFFITI button only feeds it pictures for the next start.
 * Nothing of ours sits between the menu and its hard-disk scan. The one wrap left here only stamps
 * the scan watchdog above, then calls the game untouched. */
extern void sub_0012F2B0_gen(void);
#pragma weak sub_0012F2B0_gen
void sub_0012F2B0(void)
{
    s_grfi_scan_t0 = pad_now();
    s_grfi_scan_said = 0;
    s_grfi_dc50_base = s_grfi_dc50_hits;
    if (sub_0012F2B0_gen) sub_0012F2B0_gen();
}


/* ---- sub_00116E30: the sound manager's per-frame update; counts frames.
 *
 * JSRF_VOICE_LOG=1 (test only): the speech slots, frame by frame. The
 * sound manager (task 5) keeps two ADXTs for speech: +0x6C with its state
 * at +0xC4 and +0x70 with +0xC0 (1 loading, 2 ready or playing, 0 done).
 * The talk boxes use +0x70 alone (sub_00117140). An event alternates the
 * two (sub_00117280): it loads the next line paused into one slot while
 * the other plays, and unpauses it when the playing line ends -- the DJ K
 * scene's seventeen lines run back to back that way. The ADXT's status is
 * the byte at +1 (3 playing, 4 decoded, 5 ended), its pause flag +0x72.
 * [VOICE] lines give the time, the game frame and the present count for
 * every change, so a line's real start and end can be set against the
 * frames captured while it plays. */
extern uint32_t nv2a_gl_flips(void);
extern void sub_0013A9A0(void);
static int voice_log_on(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_VOICE_LOG") ? 1 : 0;
    return on;
}
static uint32_t s_sndmgr;   /* the sound manager (task 5), seen by its update */

/* ---- MUSIC, EFFECTS, CHARACTER and NPC VOLUME (port/volume_mixer.h) -------
 *
 * sub_00168850(device, bank, item, low, high), stdcall, sets the volume of a
 * bank's sound; the game calls it as it starts one (0x1191D0) and nowhere
 * else. Item is the sound's number and one; high is the volume, low stays at
 * -10000. sub_0013A980(stream, volume), cdecl, is ADXT_SetOutVol, which the
 * manager's update calls for its four streams every frame. Both keep the
 * number they are given, so it is lowered on the stack before they see it and
 * no other volume is ever set, not even for a moment. */
static volatile int s_mix_level[MIX_LEVELS] = { -1, -1, -1, -1 };   /* -1: not read yet */
static volatile int s_mix_change;       /* counts the changes */
static MixSounds s_mix;                 /* the game's own thread's alone, as all below */
static uint32_t s_mix_device, s_mix_streams;
static int s_mix_done, s_mix_at = -1;

void recomp_mix_set(int level, int percent);
void recomp_mix_set(int level, int percent)
{
    if (level < 0 || level >= MIX_LEVELS) return;
    percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    if (__atomic_exchange_n(&s_mix_level[level], percent, __ATOMIC_ACQ_REL) != percent)
        __atomic_fetch_add(&s_mix_change, 1, __ATOMIC_ACQ_REL);
}
static int mix_percent(int level)
{
    static const char *const key[MIX_LEVELS] = { "vol_music", "vol_effects", "vol_character", "vol_npc" };
    int v = __atomic_load_n(&s_mix_level[level], __ATOMIC_ACQUIRE), unread = -1;
    if (v >= 0) return v;
    /* CHARACTER and NPC took VOICE's place: a file that only has the old
     * key reads as it did until one of the new rows is moved. */
    v = lazy_cfg_int(NULL, key[level], level >= MIX_CHARACTER ? lazy_cfg_int(NULL, "vol_voice", 100) : 100);
    v = v < 0 ? 0 : v > 100 ? 100 : v;
    /* a row moved meanwhile has the last word */
    return __atomic_compare_exchange_n(&s_mix_level[level], &unread, v, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) ? v : unread;
}
extern void sub_00168850_gen(void);
void sub_00168850(void)
{
    const uint32_t bank = GARG(2), sound = GARG(3) - 1;
    const int asked = (int32_t)GARG(5), level = mix_bank_level(bank, sound), percent = mix_percent(level);
    s_mix_device = GARG(1);
    /* While a level is down, each sound's first start is named, so one that is
     * on the wrong level can be found from a log. */
    if (mix_remember(&s_mix, bank, sound, asked) && percent < 100)
        fprintf(stderr, "[MIX] t=%.1f bank %u sound %u: %s at %d%%\n", pad_now(), bank, sound,
                level == MIX_MUSIC ? "music" : level == MIX_CHARACTER ? "character" : level == MIX_NPC ? "npc" : "effects", percent);
    if (percent < 100) GARG(5) = (uint32_t)mix_bank_volume(asked, percent);
    sub_00168850_gen();
}
extern void sub_0013A980_gen(void);
void sub_0013A980(void)
{
    if (s_mix_streams) {
        const uint8_t *mgr = (const uint8_t *)g_xbox_mem_offset + s_mix_streams;
        int i;
        for (i = 0; i < 4; i++)
            if (*(const uint32_t *)(mgr + 0x68 + 4 * i) == GARG(1)) {
                const int percent = mix_percent(mix_stream_level(i, *(const uint32_t *)(mgr + 0xCC) != 0,
                                                                 *(const uint32_t *)(mgr + 0xC4) != 0));
                if (percent < 100) GARG(2) = (uint32_t)mix_stream_volume((int32_t)GARG(2), percent);
                break;
            }
    }
    sub_0013A980_gen();
}
/* After a change: every sound that has been started gets its volume again, a
 * few a frame. One that has ended, or whose bank has gone, takes no harm. */
static void mix_resend(void)
{
    const int change = __atomic_load_n(&s_mix_change, __ATOMIC_ACQUIRE);
    uint32_t bank, sound;
    int n, volume;
    if (change != s_mix_done) { s_mix_done = change; s_mix_at = 0; }
    if (s_mix_at < 0 || !s_mix_device) return;
    for (n = 0; n < 32; n++) {
        if (!mix_next(&s_mix, &s_mix_at, &bank, &sound, &volume)) { s_mix_at = -1; return; }
        { const uint32_t a[5] = { s_mix_device, bank, sound + 1, (uint32_t)-10000, (uint32_t)volume };
          guest_call_cdecl(sub_00168850, 0x00168850u, 5, a); }
    }
}

extern void sub_00116E30_gen(void);
void sub_00116E30(void)
{
    /* two voice slots: +0x6C with its state at +0xC4, +0x70 with +0xC0 */
    static const uint32_t hoff[2] = { 0x6C, 0x70 }, soff[2] = { 0xC4, 0xC0 };
    static uint32_t last[2][4];
    static double next_level[2];
    static int init;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t o = g_ecx;
    int k;
    s_game_frames++;
    s_mix_streams = xbox_guest_readable(o, 0xD0u) ? o : 0;
    sub_00116E30_gen();
    s_mix_streams = 0;
    mix_resend();
    { extern void adx_stress_frame(void) __attribute__((weak));   /* JSRF_ADX_STRESS, port/adx_lock.c */
      if (adx_stress_frame) adx_stress_frame(); }
    bgm_watch(o);
    npw_watch(o);
    grfi_boot_check();
    grfi_watchdog();
    grfi_remove_check();   /* S3: a confirmed REMOVE IMPORTED TAG lands here */
    voice_fix_boot_check();   /* D3: the one boot write, once the game has settled */
    if (!voice_log_on() || !xbox_guest_span(o, 0x200u)) return;
    s_sndmgr = o;
    if (!init) { init = 1; memset(last, 0xFF, sizeof last); }
    for (k = 0; k < 2; k++) {
        uint32_t vs = *(uint32_t *)(m + o + soff[k]);
        uint32_t h = *(uint32_t *)(m + o + hoff[k]);
        uint32_t st, pz, f70;
        if (!xbox_guest_readable(h, 0x100u)) continue;   /* readable, not just span (review 3, row 1093) */
        st = (uint32_t)(int32_t)(int8_t)m[h + 1];
        pz = m[h + 0x72];
        f70 = m[h + 0x70] | (m[h + 0x6C] << 8);
        if (vs != last[k][0] || st != last[k][1] || pz != last[k][2] || f70 != last[k][3]) {
            fprintf(stderr, "[VOICE] t=%.3f frame %u flip %u slot %X: state %u adxt %08X status %d pause %u flags %04X\n",
                    pad_now(), s_game_frames, nv2a_gl_flips(), hoff[k], vs, h, (int)st, pz, f70);
            last[k][0] = vs; last[k][1] = st; last[k][2] = pz; last[k][3] = f70;
        }
        /* how full the decoded-sample buffer is, twice a second while the
         * line is live: rising means the output is not taking samples */
        if ((int)st >= 1 && (int)st <= 4 && pad_now() >= next_level[k]) {
            uint32_t a[2]; a[0] = h; a[1] = 0;
            next_level[k] = pad_now() + 0.5;
            fprintf(stderr, "[VOICE] t=%.3f slot %X obuf %u samples\n", pad_now(), hoff[k],
                    guest_call_cdecl(sub_0013A9A0, 0x00116C5Cu, 2, a));
        }
    }
}

/* ---- speech: sub_00117140 plays a line for the talk boxes, sub_00117280
 * one for an event (arg 1 the slot, arg 2 the line), sub_00116810 stops
 * the voice, sub_0013AA80 is ADXT_Pause. Logged with JSRF_VOICE_LOG=1. */
extern void sub_00117140_gen(void);
void sub_00117140(void)
{
    if (voice_log_on())
        fprintf(stderr, "[VOICE] t=%.3f frame %u flip %u play id %u from %08X\n",
                pad_now(), s_game_frames, nv2a_gl_flips(), GARG(1), GARG(0));
    sub_00117140_gen();
}
extern void sub_00117280_gen(void);
void sub_00117280(void)
{
    if (voice_log_on())
        fprintf(stderr, "[VOICE] t=%.3f frame %u flip %u event play slot %u line %u from %08X\n",
                pad_now(), s_game_frames, nv2a_gl_flips(), GARG(1), GARG(2), GARG(0));
    sub_00117280_gen();
}
extern void sub_00116810_gen(void);
void sub_00116810(void)
{
    if (voice_log_on())
        fprintf(stderr, "[VOICE] t=%.3f frame %u flip %u stop from %08X\n",
                pad_now(), s_game_frames, nv2a_gl_flips(), GARG(0));
    sub_00116810_gen();
}
extern void sub_0013AA80_gen(void);
void sub_0013AA80(void)
{
    /* Review 3 (row 1093): the two manager words are read only
     * while the manager's pages are readable -- it was cached by
     * an update that may belong to a torn-down stage. */
    if (voice_log_on() && s_sndmgr && xbox_guest_readable(s_sndmgr, 0x74u)) {
        uint8_t *m = (uint8_t *)g_xbox_mem_offset;
        uint32_t h = GARG(1);
        if (h == *(uint32_t *)(m + s_sndmgr + 0x6C) || h == *(uint32_t *)(m + s_sndmgr + 0x70))
            fprintf(stderr, "[VOICE] t=%.3f frame %u pause %08X %u from %08X\n",
                    pad_now(), s_game_frames, h, GARG(2), GARG(0));
    }
    /* One of the five calls that change a stream, so it holds the music
     * library's lock like the others (port/adx_lock.c). */
    { extern int adx_call_enter(void)       __attribute__((weak));
      extern void adx_call_leave(int took) __attribute__((weak));
      int took = adx_call_enter ? adx_call_enter() : 0;
      sub_0013AA80_gen();
      if (took) adx_call_leave(took); }
}

/* ---- sub_001912A0: D3D's KickOff -------------------------------------------
 *
 * Hands the push buffer to the GPU: sets the write-combine flush bit
 * (+0x100410, 0x10000), spins until the GPU clears it, then writes the new
 * DMA_PUT. The GPU here is the ack thread in xbox_memory_layout.c, which
 * polled every 200 us, so each kickoff waited out a poll: in the DJ K scene
 * the game thread spent 84% of its time in this spin and the scene ran at
 * 42-56 fps. While KickOff runs the ack thread now polls without sleeping,
 * and it is woken once more for the new DMA_PUT. RECOMP_NV2A_KICK=0 = old. */
extern void xbox_nv2a_kick(void);
extern void xbox_nv2a_hurry(int on);
extern void sub_001912A0_gen(void);

/* RECOMP_KICK_TIME=1 (options.txt kick_time=1): how long the game thread
 * spends inside KickOff, wake-ups and spin included, as a count, a total
 * and the longest one. The renderer's [perf] line already counts kicks;
 * what nobody has measured is what they cost the game thread. Sudo's 99th
 * profile put syscall samples under this path, and taking the guest-lock
 * wait away (#27) bought nothing, so this decides whether a leaner
 * handshake is worth building. Two clock reads a kick when on; nothing
 * when off. */
static int kick_time_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("RECOMP_KICK_TIME"); on = e && atoi(e) ? 1 : 0; }
    return on;
}
static uint64_t s_kick_n, s_kick_ns, s_kick_max_ns;
/* Reads the totals since the last call and starts the next window. Called
 * from the platform's 2 s reporter. */
void recomp_kick_time_take(uint64_t *n, uint64_t *ns, uint64_t *max_ns)
{
    *n = __atomic_exchange_n(&s_kick_n, 0, __ATOMIC_RELAXED);
    *ns = __atomic_exchange_n(&s_kick_ns, 0, __ATOMIC_RELAXED);
    *max_ns = __atomic_exchange_n(&s_kick_max_ns, 0, __ATOMIC_RELAXED);
}
int recomp_kick_time_enabled(void) { return kick_time_on(); }

static uint64_t kick_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* draw_behind (port/draw_behind.c): with the draw on its own thread, a
 * KickOff anywhere else waits until the draw in flight has returned (the
 * render lock), and is counted, because it means LOGIC issues D3D. */
extern int g_draw_behind_mode;
extern int draw_behind_kick_enter(void);
extern void draw_behind_kick_leave(int token);
#ifdef JSRF_HAZARD_BUILD
extern void hazard_trace_kick(void);   /* port/hazard_trace.c */
#endif

void sub_001912A0(void)
{
    uint64_t t0 = 0, dt, max;
    int timed = kick_time_on();
    int db = __atomic_load_n(&g_draw_behind_mode, __ATOMIC_RELAXED)
             ? draw_behind_kick_enter() : 0;
#ifdef JSRF_HAZARD_BUILD
    /* Past the render lock: in mode 2 the draw has finished by here. */
    hazard_trace_kick();
#endif
    if (timed) t0 = kick_now_ns();
    xbox_nv2a_hurry(1);
    sub_001912A0_gen();
    xbox_nv2a_hurry(0);
    xbox_nv2a_kick();
    if (db) draw_behind_kick_leave(db);
    if (!timed) return;
    dt = kick_now_ns() - t0;
    __atomic_add_fetch(&s_kick_n, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&s_kick_ns, dt, __ATOMIC_RELAXED);
    max = __atomic_load_n(&s_kick_max_ns, __ATOMIC_RELAXED);
    while (dt > max && !__atomic_compare_exchange_n(&s_kick_max_ns, &max, dt, 1,
                                                    __ATOMIC_RELAXED, __ATOMIC_RELAXED))
        ;
}

/* ---- sub_00194210: D3D's PGRAPH interrupt handler --------------------------
 *
 * CMiniport::ServiceGrInterrupt, called from the NV2A DPC (0x00194480) when
 * PMC_INTR_0 says PGRAPH. It reads PGRAPH_INTR (+0x400100) and the trap
 * registers (+0x400704 method, +0x400708 parameter, +0x400108 source), writes
 * PGRAPH_INTR back to acknowledge -- write-1-to-clear on the console -- and
 * for a NOP with a parameter calls the software-method dispatcher
 * (sub_00193F70; 5 = KeSetEvent on the push buffer's busy-block event). It
 * returns PGRAPH_INTR as it reads it afterwards, and the DPC loops for as
 * long as that is not zero.
 *
 * The runtime delivers those software methods now (kernel_pgraph_tick in
 * xboxrecomp's kernel_bridge.c), and the register here is memory: the write
 * that would have cleared the bits keeps them, so the DPC would call this
 * again and again. What it read, it acknowledged; that is cleared once it
 * returns, PMC_INTR_0's PGRAPH bit goes with it, the return value is the
 * register as the console would read it then, and the runtime may deliver the
 * next one. The hang this ends: the make-space wait at 0x0019151B, for good. */
int nv2a_title_acks_pgraph(void) { return 1; }
extern void sub_00194210_gen(void);
extern void xbox_nv2a_software_method_done(void);
void sub_00194210(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    volatile uint32_t *intr = (volatile uint32_t *)(m + 0xFD400100u);
    volatile uint32_t *pmc  = (volatile uint32_t *)(m + 0xFD000100u);
    uint32_t seen = *intr;
    sub_00194210_gen();
    *intr &= ~seen;
    /* Atomic: the timer thread sets PMC_INTR_0's bits (the next software
     * method's, a vblank's) while this runs on the game's thread; a plain
     * read-modify-write could wipe a bit set in between, and a software
     * method whose bit is gone is never acknowledged: the make-space wait at
     * 0x0019151B sleeps for good. */
    if (!*intr) __atomic_fetch_and(pmc, ~0x1000u, __ATOMIC_ACQ_REL);
    g_eax = *intr;
    if (seen & 0x00100000u) xbox_nv2a_software_method_done();
}

/* ---- sub_001910E0: how far the GPU is behind the title (test only) ---------
 *
 * D3D's make-space path (0x00191440) inserts NOP(5), kicks, and asks this how
 * much of the push buffer the GPU still has to run before it reaches that
 * point: under 32 KB it spins; 32 KB or more it sleeps until the GPU raises
 * software method 5 -- the branch that froze the game for good while nothing
 * delivered software methods (see sub_00194210 above). Taken only when the
 * GPU thread happens to be far behind, so only now and then.
 *
 * JSRF_TEST_MAKESPACE_WAIT=1 takes it every time: the answer to the call from
 * 0x001914C6 is never below 32 KB. With the software methods delivered the
 * game plays on; with RECOMP_NV2A_SWM=0 it stops at the first make-space --
 * the 3 October freeze, on demand. */
/*
 * With the flush-ack thread on (RECOMP_NV2A_FLUSH_ACK=1, fast_gpu=1 on the
 * Switch) KickOff no longer holds the title until the GPU thread comes
 * round, so the title gets well ahead of it and takes the sleeping branch
 * often -- and on the Switch that sleep never ended: the main thread stayed
 * in KeWaitForSingleObject from 0x0019151B with software method 5 never
 * seen in the stream. Answering under 32 KB keeps it on the spinning
 * branch, which waits for GET -- and GET moves at every pass of the GPU
 * thread. */
extern void sub_001910E0_gen(void);

/* JSRF_FENCE_LOG=1 (test only): what D3D's waits for the GPU compare.
 *
 * sub_00191440 waits for the fence word to reach a number. Short of it, it
 * finds where that fence sits in the ring and asks here how far the GPU
 * still has to read to get there (called from 0x00191489, with the fence's
 * place in edx); under 32 KB it spins on the word, from there it sleeps on
 * a NOP(5). The word is written only when the walk executes the fence's
 * release (nv2a_pb_exec.c), and the walk runs behind the copy of the ring
 * it reads from. If the fences D3D waits on are mostly ones already copied
 * but not yet walked, D3D could be told about them at the copy, not at the
 * walk; this says whether they are, and by how much, once a second:
 *   waits     calls from 0x00191489 (and 0x001914C6, the second look)
 *   told      the distance D3D was told: under 4 KB / 32 KB / more
 *   copied    of the fences waited on, how many lie in the part already
 *             copied but not walked, and how far past the walk on average
 *   lag       fence numbers handed out (dev+0x30) less the fence word
 *   fences    releases executed, and the last one's place
 * and the raw values of the first eight waits, to check the units.
 *
 * Run 26 (the first full run) corrected two assumptions above: the
 * fence pointer reaching here (edx at the sub_001910E0 call) is a
 * device-interior pointer (dev+0x80, dev+0x158), not the fence's
 * place in the ring, so the copied/unplaced split read 100 percent
 * unplaced and says nothing yet; the raw print now dumps the two
 * words at that pointer, to find where the ring place lives. And
 * dev+0x34 holds an Xbox VA in the contiguous window, not a RAM
 * offset (see the val read below). The told distances never
 * depended on either and stand: about a fifth of waits are told
 * 32 KB or more.
 *
 * Run 27 (with the v2 instrument) answered both: the val read as a
 * VA gives sane lag (per-second averages in the tens, not the
 * hundred-thousands), and the dumped words identify the record:
 * word 0 is the fence value waited on, and word 1 is a window VA
 * four bytes before the ring word of that fence's release (a wait's
 * word 1 + 4 is where the walk next reports executing it). The
 * classifier below therefore keys on word 1 + 4, not on the record
 * pointer; the raw print shows the derived place so the next run
 * can check the derivation against the walk's own reports. */
extern volatile uint32_t g_pb_fence_word, g_pb_fence_val, g_pb_fence_at;
extern volatile unsigned long g_pb_fence_n;
extern void xbox_nv2a_copy_state(uint32_t *copied, int *eager);

/* Bytes from b forward to a around the ring (phys 0x1000-0x80000 in JSRF),
 * both taken as physical (the low 28 bits); all ones if either is outside. */
static uint32_t ring_fwd(uint32_t a, uint32_t b)
{
    const uint32_t lo = 0x1000u, hi = 0x80000u;
    a &= 0x0FFFFFFFu; b &= 0x0FFFFFFFu;
    if (a < lo || a > hi || b < lo || b > hi) return 0xFFFFFFFFu;
    return a >= b ? a - b : (hi - b) + (a - lo);
}

static void fence_log(uint32_t from, uint32_t ecx, uint32_t at, uint32_t dist)
{
    static int on = -1;
    static unsigned long waits, second_looks, other, d4k, d32k, dbig, copied,
                         unknown, lag_n, shown, last_fences;
    static uint64_t past_sum, lag_sum;
    static uint32_t dist_max, lag_max;
    static double next, last;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t copy, newest, word, val, walk, dev, place = 0;
    int eager;
    double now;

    if (on < 0) {
        const char *e = encore_env_get("JSRF_FENCE_LOG");
        on = (e && e[0] == '1') ? 1 : 0;
        if (on) fprintf(stderr, "  [FENCE] logging D3D's waits for the GPU once a second (JSRF_FENCE_LOG)\n");
    }
    if (!on) return;
    if (from == 0x001914C6u) { second_looks++; return; }
    if (from != 0x00191489u) { other++; return; }
    dev = *(volatile uint32_t *)(m + 0x0019DCE0u);      /* D3D's device */
    if (dev < 0x1000u || dev >= xbox_guest_ram()) return;

    waits++;
    if (dist < 0x1000u) d4k++; else if (dist < 0x8000u) d32k++; else dbig++;
    if (dist > dist_max) dist_max = dist;

    xbox_nv2a_copy_state(&copy, &eager);
    walk = g_pb_fence_at;
    newest = *(volatile uint32_t *)(m + dev + 0x30u);
    word = *(volatile uint32_t *)(m + dev + 0x34u);
    /* +0x34 is an Xbox VA, not a RAM offset: in practice the contiguous
     * window's (0x80000000-based), which the reservation maps at the same
     * offset, so read it as a VA. The old check (word < 64 MB) rejected
     * every real value and val read 0 all run (run 26: lag ran away to
     * the handed-out count itself). Accept RAM (bound by the run's RAM)
     * and the window's alias (bound by the window's own fixed size: that
     * window is separate storage, not guest RAM). */
    val = (word >= 0x1000u && (word < xbox_guest_ram()
           || (word >= 0x80000000u && word < 0x80000000u + (64u << 20))))
          ? *(volatile uint32_t *)(m + word) : 0;
    {
        /* The fence's place in the ring, from the record's word 1 (see
         * the header): a window VA four bytes before the release's
         * ring word. A word 1 that is not a plausible VA leaves place
         * outside the ring and ring_fwd calls it unplaced, honestly. */
        uint32_t rec1 = (at >= 0x1000u && (uint64_t)at + 8 <= xbox_guest_ram())
                      ? *(volatile uint32_t *)(m + at + 4) : 0;
        uint32_t span, past;
        place = (rec1 & 0x0FFFFFFFu) + 4u;
        span = ring_fwd(copy, walk); past = ring_fwd(place, walk);
        if (span == 0xFFFFFFFFu || past == 0xFFFFFFFFu) unknown++;
        else if (past <= span) { copied++; past_sum += past; }
    }
    lag_sum += newest - val; lag_n++;
    if (newest - val > lag_max) lag_max = newest - val;

    if (shown < 8) {
        shown++;
        fprintf(stderr, "  [FENCE] wait #%lu: fence at 0x%08X, told %u bytes; walk's last fence at 0x%08X "
                "(value %u, word 0x%08X); copied to 0x%08X%s; dev 0x%08X (ecx 0x%08X) +0x30=%u +0x34=0x%08X -> %u; "
                "DMA_PUT=0x%08X DMA_GET=0x%08X; *fence=0x%08X +4=0x%08X; place 0x%08X\n",
                shown, at, dist, walk, g_pb_fence_val, g_pb_fence_word, copy, eager ? " (eager)" : "",
                dev, ecx, newest, word, val,
                *(volatile uint32_t *)(m + 0xFD800040u), *(volatile uint32_t *)(m + 0xFD800044u),
                (at >= 0x1000u && (uint64_t)at + 4 <= xbox_guest_ram()) ? *(volatile uint32_t *)(m + at) : 0,
                (at >= 0x1000u && (uint64_t)at + 8 <= xbox_guest_ram()) ? *(volatile uint32_t *)(m + at + 4) : 0,
                place);
    }
    now = jsrf_now();
    if (now >= next) {
        unsigned long fences = g_pb_fence_n;
        fprintf(stderr, "  [FENCE] %.1f s: %lu waits (%lu second looks, %lu other); told <4 KB %lu, "
                "<32 KB %lu, more %lu (most %u); copied but not walked %lu of %lu (%.0f bytes past the walk), "
                "%lu unplaced; lag %.1f fences (most %u); %lu fences executed, last at 0x%08X\n",
                last ? now - last : 0.0, waits, second_looks, other, d4k, d32k, dbig, dist_max,
                copied, waits, copied ? (double)past_sum / copied : 0.0, unknown,
                lag_n ? (double)lag_sum / lag_n : 0.0, lag_max, fences - last_fences, g_pb_fence_at);
        fflush(stderr);
        last_fences = fences;
        waits = second_looks = other = d4k = d32k = dbig = copied = unknown = lag_n = 0;
        dist_max = lag_max = 0; past_sum = lag_sum = 0;
        last = now; next = now + 1.0;
    }
}
extern void xbox_nv2a_swm_stats(unsigned long *, unsigned long *);
extern int xbox_nv2a_swm_in_flight(void);
void sub_001910E0(void)
{
    static int force = -1, spin = -1, spin_log = -1;
    uint32_t from = GARG(0);
    if (force < 0) {
        const char *e = getenv("JSRF_TEST_MAKESPACE_WAIT");
        force = (e && e[0] == '1') ? 1 : 0;
    }
    if (spin < 0) {
        const char *e = encore_env_get("RECOMP_NV2A_FLUSH_ACK");
        spin = (e && atoi(e) > 0) ? 1 : 0;
    }
    if (spin_log < 0) {
        const char *e = encore_env_get("JSRF_SPIN_LOG");
        spin_log = (e && e[0] == '1') ? 1 : 0;
    }
    uint32_t at_dev = g_ecx, at_fence = g_edx;   /* JSRF_FENCE_LOG */
    sub_001910E0_gen();
    fence_log(from, at_dev, at_fence, g_eax);
    /* JSRF_SPIN_LOG=1 (options.txt, with fast_gpu=1): once a second while
     * the make-space caller keeps asking, say what it is actually told --
     * the real distance before any clamp, the DMA pointers it is supposedly
     * waiting on, and the software-method state. One fast_gpu freeze
     * was seen spinning inside sub_00191440 for 60+ s with
     * DMA_PUT == DMA_GET and the ack thread idle, so one of these
     * values is not what the spin thinks
     * it is. If these lines STOP while the game is frozen, the loop has
     * stopped calling here at all, which is its own answer: the exit it
     * waits on is not the distance. */
    if (spin_log && spin && from == 0x001914C6u) {
        static unsigned long calls, shown_calls;
        static double next;
        double now = jsrf_now();
        calls++;
        if (now >= next) {
            uint8_t *m = (uint8_t *)g_xbox_mem_offset;
            uint32_t put = *(volatile uint32_t *)(m + 0xFD800040u);
            uint32_t get = *(volatile uint32_t *)(m + 0xFD800044u);
            unsigned long raised = 0, dropped = 0;
            xbox_nv2a_swm_stats(&raised, &dropped);
            fprintf(stderr,
                "  [SPIN] make-space poll: %lu calls (+%lu), real distance %u%s, "
                "DMA_PUT=0x%08X DMA_GET=0x%08X%s, swm raised=%lu dropped=%lu in_flight=%d\n",
                calls, calls - shown_calls, g_eax,
                g_eax >= 0x8000u ? " (32 KB or more)" : "",
                put, get, get > put ? " (wrap)" : "",
                raised, dropped, xbox_nv2a_swm_in_flight());
            shown_calls = calls;
            next = now + 1.0;
        }
    }
    if (spin && !force && from == 0x001914C6u) {
        static unsigned long n;
        /* The branch choice for a wrapped ring is always the sleeping
         * branch, whatever the distance (this is the permanent form,
         * not gated on JSRF_SPIN_LOG -- that option now only controls
         * the poll above). The spin loop at 0x001914F0 is a plain
         * unsigned compare of the GPU's position against a target in
         * the same numbering; across a wrap (GET numerically ahead of
         * PUT) that compare can never succeed, because GET is
         * republished as the new, smaller PUT and the title submits
         * nothing more while it waits. The large-distance case came
         * first: the clamp below forced the spin, and the hang
         * followed. With the walk fixed (the ack thread's jump
         * search), the same hang appeared at small distances with no
         * clamp involved: D3D's own small-distance answer takes the
         * spin branch too, and a small distance across a wrap hangs
         * the same way. So: wrapped -> answer sleep-range (leave a
         * large answer alone, raise a small one); linear -> clamp a
         * large answer to spin, as before. */
        {
            uint8_t *m = (uint8_t *)g_xbox_mem_offset;
            uint32_t put = *(volatile uint32_t *)(m + 0xFD800040u);
            uint32_t get = *(volatile uint32_t *)(m + 0xFD800044u);
            if (get > put) {
                if (n++ < 3)
                    fprintf(stderr, "  [NV2A] make-space: GPU %u bytes behind across a wrap "
                            "(GET 0x%08X > PUT 0x%08X), %s the sleeping branch (#%lu)\n",
                            g_eax, get, put,
                            g_eax >= 0x8000u ? "leaving" : "answering sleep-range for",
                            n);
                if (g_eax < 0x8000u) g_eax = 0x8000u;
                return;
            }
        }
        if (g_eax >= 0x8000u) {
            if (n++ < 3)
                fprintf(stderr, "  [NV2A] make-space: GPU %u bytes behind, spinning instead of sleeping (#%lu)\n",
                        g_eax, n);
            g_eax = 0x7FFFu;
            return;
        }
    }
    if (force && from == 0x001914C6u && g_eax < 0x8000u) {
        static unsigned long n;
        if (n++ < 3)
            fprintf(stderr, "  [TEST] make-space: sleeping branch forced (#%lu)\n", n);
        g_eax = 0x8000u;
    }
}

/* ════════════════════════════════════════════════════════════════
 * Patrol reporters — recovery re-implementation, 2026-11-10
 * (jsrf-reporter-package-2026-11-10, file 05): the [SPEED]
 * reporter, FLIPQ counter 2, the serial-cycle C histogram and
 * the [FLIPQ]/[FLIPQ-HIST]/[FLIPQ-STAGE] block, woven into the
 * shipped sub_00013A80 wrap (preserved verbatim below). The
 * [SPEED] format string is RECONSTRUCTED — the original survives
 * nowhere; it is byte-compatible with the patrol analyzer.
 * ════════════════════════════════════════════════════════════════ */
/* ── Declarations (place above the wrap) ──────────────────────────
 * NEW. Self-contained so this file drops in without include
 * surgery. If this TU already includes src/kernel/nv2a_backend.h
 * with 00-header-additions.h.txt applied, delete the two typedefs
 * and keep the externs (identical redeclaration is legal, but
 * one source of truth is better). */
typedef struct {
    uint64_t sw_count;
    double   sw_total_ms, sw_max_ms;
    uint64_t sw_nowait;
    uint64_t fl_count;
    double   fl_mean_ms, fl_p90_ms;
    uint64_t sig_count;
    double   sig_mean_ms, sig_max_ms;
    double   st_rel_wake_ms, st_wake_prod_ms, st_prod_walk_ms,
             st_walk_done_ms, st_done_sig_ms;
    uint64_t st_rel_wake_n, st_wake_prod_n, st_prod_walk_n,
             st_walk_done_n, st_done_sig_n;
} FlipqSnap;

typedef struct {
    double flips_mean, flips_max;
    double ringkb_mean, ringkb_max;
    double backlog_mean, backlog_max;
    double wflips_delta_ms;
} QueueFlipqSnap;

extern int      kernel_flipq_on(void);
extern uint64_t kernel_flipq_now_ns(void);
extern uint64_t kernel_flipq_wait_cum_ns(void);
extern void     kernel_flipq_note_pass_end(uint64_t now_ns);
extern void     kernel_flipq_snap(FlipqSnap *out);
extern void     nv2a_backend_queue_flipq_snap(QueueFlipqSnap *out);
/* The queue (src/kernel/nv2a_backend_queue.c) is built for the Switch's
 * Deko3D backend only; elsewhere its FLIPQ snapshot reads as all zero. */
__attribute__((weak)) void nv2a_backend_queue_flipq_snap(QueueFlipqSnap *out);
__attribute__((weak)) void nv2a_backend_queue_flipq_snap(QueueFlipqSnap *out)
{
    memset(out, 0, sizeof *out);
}
extern void     kernel_vblank_bypass_stats(uint32_t *waits,
                                           uint32_t *bypassed,
                                           double *late_mean,
                                           uint32_t *event_va,
                                           int *gate_off);
extern unsigned long g_vblank_count;   /* kernel_bridge.c; no
                                        * header declares it — NEW */

/* NEW: gate + reporter state */
static int speed_on(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("RECOMP_SPEED_LOG") != NULL;
    return on;
}

static uint64_t fq_pass_n, fq_pass_wall_ns, fq_pass_wait_ns;
static uint64_t fq_chist[121];              /* cumulative, never reset */
static uint64_t fq_last_presented_end_ns;
static unsigned fq_steps_sec;
static unsigned fq_pres_sec[3];
static unsigned long fq_vblanks_last;       /* at the last [SPEED] print */
static unsigned long fq_vblanks_last_pres;  /* at the last presented pass */
static int fq_have_pres_ref;

/* ---- sub_00013930: CActMan::draw, the pass's draw phase ------------------
 * options.txt draw_behind=1/2/3 (RECOMP_DRAW_BEHIND) runs it on a host
 * thread of its own, and with 2 one pass behind the engine; see
 * port/draw_behind.c. 0 (the default) calls the generated body here, as
 * before the wrap. A new wrap: the generated code has to be made again
 * (not SKIP_RECOMP=1 on an older port/recomp/gen) for this to be called.
 *
 * Both weak, so an older generated set still links: it defines
 * sub_00013930 itself (strong, which wins over this one) and no
 * sub_00013930_gen (left null, and never called, because this wrapper is
 * then never called). draw_behind is then inert and [DRAWB] counts no
 * draws, as said above. Without this such a build failed to link on a
 * duplicate sub_00013930 and a missing sub_00013930_gen. The weak
 * attribute sits on separate declarations so that tools/recomp/
 * manual_scan.py still reads the two lines it looks for. */
extern void sub_00013930_gen(void);
void sub_00013930_gen(void) __attribute__((weak));
void sub_00013930(void) __attribute__((weak));
extern void draw_behind_call(void (*gen)(void));
#ifdef JSRF_HAZARD_BUILD
/* port/hazard_trace.c: the draw is EXEC, the engine's work from here to the
 * next draw is MAIN, and each entry is a pass. */
extern int hazard_trace_draw_enter(uint32_t esp);
extern void hazard_trace_draw_leave(int token);
#endif
void sub_00013930(void)
{
#ifdef JSRF_HAZARD_BUILD
    int hz = hazard_trace_draw_enter(g_esp);
#endif
    if (__atomic_load_n(&g_draw_behind_mode, __ATOMIC_RELAXED) == 0)
        sub_00013930_gen();
    else
        draw_behind_call(sub_00013930_gen);
#ifdef JSRF_HAZARD_BUILD
    hazard_trace_draw_leave(hz);
#endif
}

/* ---- sub_00013A80: one pass of the game's main loop (test only log) ------
 * JSRF_FRAME_LOG=1: once a second, how many passes ran, how many of them
 * presented (+0x74 set = no Present this pass) and how many waited a vblank
 * (+0x94), and the vblank counter the game keeps at 0x265174.
 * RECOMP_SPEED_LOG=1: the [SPEED] game-speed line, once a second.
 * RECOMP_FLIPQ_LOG=1: the [FLIPQ] counter block, once a second. */
static void air_burst_tick(void);
extern void sub_00013A80_gen(void);
void sub_00013A80(void)
{
    static int on = -1; static unsigned n, nopres, waitv; static double next; static uint32_t v0;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t o = g_ecx;
    uint32_t w94 = xbox_guest_span(o, 0x98u) ? *(uint32_t *)(m + o + 0x94) : 0;
    int fq = kernel_flipq_on(), son = speed_on();                       /* NEW */
    uint64_t p_t0 = 0, p_cum0 = 0;                                      /* NEW */
    if (on < 0) on = getenv("JSRF_FRAME_LOG") ? 1 : 0;
    air_burst_tick();
    if (fq) {                                                           /* NEW */
        p_cum0 = kernel_flipq_wait_cum_ns();                            /* NEW */
        p_t0 = kernel_flipq_now_ns();                                   /* NEW */
    }                                                                   /* NEW */
    sub_00013A80_gen();
    if (fq || son) {                                                    /* NEW */
        uint64_t p_t1 = kernel_flipq_now_ns();                          /* NEW */
        int presented = (xbox_guest_span(o, 0x98u)                /* NEW */
                         && *(uint32_t *)(m + o + 0x74) == 0);          /* NEW */
        if (fq) {                                                       /* NEW */
            fq_pass_n++;                                                /* NEW */
            fq_pass_wall_ns += p_t1 - p_t0;                             /* NEW */
            fq_pass_wait_ns += kernel_flipq_wait_cum_ns() - p_cum0;     /* NEW */
            kernel_flipq_note_pass_end(p_t1);                           /* NEW */
            if (presented) {                                            /* NEW */
                if (fq_last_presented_end_ns) {                         /* NEW */
                    uint64_t c = p_t1 - fq_last_presented_end_ns;        /* NEW */
                    int bin = (int)(c / 500000ull);                     /* NEW */
                    if (bin > 120) bin = 120;                           /* NEW */
                    fq_chist[bin]++;                                    /* NEW */
                }                                                       /* NEW */
                fq_last_presented_end_ns = p_t1;                        /* NEW */
            }                                                           /* NEW */
        }                                                               /* NEW */
        if (son) {                                                      /* NEW */
            fq_steps_sec++;                                             /* NEW */
            if (presented) {                                            /* NEW */
                unsigned long vc = g_vblank_count;                      /* NEW */
                if (fq_have_pres_ref) {                                 /* NEW */
                    unsigned long d = vc - fq_vblanks_last_pres;        /* NEW */
                    fq_pres_sec[d <= 1 ? 0 : d == 2 ? 1 : 2]++;         /* NEW */
                }                                                       /* NEW */
                fq_vblanks_last_pres = vc;                              /* NEW */
                fq_have_pres_ref = 1;                                   /* NEW */
            }                                                           /* NEW */
        }                                                               /* NEW */
        {                                                               /* NEW */
            static uint64_t next_ns;                                    /* NEW */
            if (p_t1 >= next_ns) {                                      /* NEW */
                double t_s = (double)p_t1 / 1e9;                        /* NEW */
                if (son) {                                              /* NEW */
                    uint32_t bw, bb, be;                                /* NEW */
                    double bl;                                          /* NEW */
                    int bgo;                                            /* NEW */
                    unsigned long vc = g_vblank_count;                  /* NEW */
                    unsigned long dvb = vc - fq_vblanks_last;           /* NEW */
                    kernel_vblank_bypass_stats(&bw, &bb, &bl, &be,      /* NEW */
                                               &bgo);                   /* NEW */
                    fprintf(stderr,                                     /* NEW */
                        "[SPEED] t=%.1f steps/s %u vblanks/s %lu "      /* NEW */
                        "ratio %.4f present-delta %u/%u/%u "            /* NEW */
                        "vbl-waits %u bypass %u%s late-mean %.2f "      /* NEW */
                        "event 0x%08X\n",                               /* NEW */
                        t_s, fq_steps_sec, dvb,                         /* NEW */
                        dvb ? (double)fq_steps_sec / (double)dvb : 0.0, /* NEW */
                        fq_pres_sec[0], fq_pres_sec[1], fq_pres_sec[2], /* NEW */
                        bw, bb, bgo ? " (bypass gate off)" : "",        /* NEW */
                        bl, be);                                        /* NEW */
                    fq_steps_sec = 0;                                   /* NEW */
                    fq_pres_sec[0] = fq_pres_sec[1] = fq_pres_sec[2] = 0; /* NEW */
                    fq_vblanks_last = vc;                               /* NEW */
                }                                                       /* NEW */
                if (fq) {                                               /* NEW */
                    FlipqSnap ks;                                       /* NEW */
                    QueueFlipqSnap qs;                                  /* NEW */
                    double wall, wait, busy;                            /* NEW */
                    int i;                                              /* NEW */
                    kernel_flipq_snap(&ks);                             /* NEW */
                    nv2a_backend_queue_flipq_snap(&qs);                 /* NEW */
                    wall = fq_pass_n                                    /* NEW */
                         ? (double)fq_pass_wall_ns / 1e6 / (double)fq_pass_n : 0.0; /* NEW */
                    wait = fq_pass_n                                    /* NEW */
                         ? (double)fq_pass_wait_ns / 1e6 / (double)fq_pass_n : 0.0; /* NEW */
                    busy = wall - wait;                                 /* NEW */
                    fprintf(stderr,                                     /* NEW */
                        "[FLIPQ] t=%.1f space-wait n=%llu "             /* NEW */
                        "total=%.2fms max=%.2fms nowait=%llu | "        /* NEW */
                        "pass n=%llu wall=%.2fms wait=%.2fms "          /* NEW */
                        "busy=%.2fms | queue flips mean=%.2f "          /* NEW */
                        "max=%.2f ringKB mean=%.2f max=%.2f "           /* NEW */
                        "backlog mean=%.2f max=%.2f "                   /* NEW */
                        "wflips-delta=%.2fms | flip-lat n=%llu "        /* NEW */
                        "mean=%.3fms p90=%.3fms | sig-lat n=%llu "      /* NEW */
                        "mean=%.3fms max=%.2fms\n",                     /* NEW */
                        t_s,                                            /* NEW */
                        (unsigned long long)ks.sw_count, ks.sw_total_ms, /* NEW */
                        ks.sw_max_ms, (unsigned long long)ks.sw_nowait, /* NEW */
                        (unsigned long long)fq_pass_n, wall, wait, busy, /* NEW */
                        qs.flips_mean, qs.flips_max, qs.ringkb_mean,    /* NEW */
                        qs.ringkb_max, qs.backlog_mean, qs.backlog_max, /* NEW */
                        qs.wflips_delta_ms,                             /* NEW */
                        (unsigned long long)ks.fl_count, ks.fl_mean_ms, /* NEW */
                        ks.fl_p90_ms,                                   /* NEW */
                        (unsigned long long)ks.sig_count, ks.sig_mean_ms, /* NEW */
                        ks.sig_max_ms);                                 /* NEW */
                    fq_pass_n = 0;                                      /* NEW */
                    fq_pass_wall_ns = 0;                                /* NEW */
                    fq_pass_wait_ns = 0;                                /* NEW */
                    {                                                   /* NEW */
                        uint64_t tot = 0;                               /* NEW */
                        for (i = 0; i <= 120; i++)                      /* NEW */
                            tot += fq_chist[i];                         /* NEW */
                        if (tot) {                                      /* NEW */
                            fprintf(stderr,                             /* NEW */
                                "[FLIPQ-HIST] t=%.1f C-ms:", t_s);      /* NEW */
                            for (i = 0; i <= 120; i++)                  /* NEW */
                                if (fq_chist[i])                        /* NEW */
                                    fprintf(stderr, " %.1f:%llu",       /* NEW */
                                            i * 0.5,                    /* NEW */
                                            (unsigned long long)fq_chist[i]); /* NEW */
                            fprintf(stderr, "\n");                      /* NEW */
                        }                                               /* NEW */
                    }                                                   /* NEW */
                    fprintf(stderr,                                     /* NEW */
                        "[FLIPQ-STAGE] t=%.1f rel->wake %.3fms(n=%llu) " /* NEW */
                        "wake->prod %.3fms(n=%llu) "                    /* NEW */
                        "prod->walk %.3fms(n=%llu) "                    /* NEW */
                        "walk->done %.3fms(n=%llu) "                    /* NEW */
                        "done->sig %.3fms(n=%llu) "                     /* NEW */
                        "pb-consumed=0 gpu-fence=0 (no host hook)\n",   /* NEW */
                        t_s,                                            /* NEW */
                        ks.st_rel_wake_ms,                              /* NEW */
                        (unsigned long long)ks.st_rel_wake_n,           /* NEW */
                        ks.st_wake_prod_ms,                             /* NEW */
                        (unsigned long long)ks.st_wake_prod_n,          /* NEW */
                        ks.st_prod_walk_ms,                             /* NEW */
                        (unsigned long long)ks.st_prod_walk_n,          /* NEW */
                        ks.st_walk_done_ms,                             /* NEW */
                        (unsigned long long)ks.st_walk_done_n,          /* NEW */
                        ks.st_done_sig_ms,                              /* NEW */
                        (unsigned long long)ks.st_done_sig_n);          /* NEW */
                }                                                       /* NEW */
                next_ns = p_t1 + 1000000000ull;                         /* NEW */
            }                                                           /* NEW */
        }                                                               /* NEW */
    }                                                                   /* NEW */
    if (!on || !xbox_guest_span(o, 0x98u)) return;
    n++;
    if (*(uint32_t *)(m + o + 0x74)) nopres++;
    if (w94) waitv++;
    if (pad_now() >= next) {
        uint32_t v = *(uint32_t *)(m + 0x265174);
        fprintf(stderr, "[FRAMES] t=%.1f passes %u, no-present %u, vblank-wait %u, vblanks %u, sound updates %u\n",
                pad_now(), n, nopres, waitv, v - v0, s_game_frames);
        n = nopres = waitv = 0; v0 = v; next = pad_now() + 1.0;
    }
}

extern void sub_00030490_gen(void);
void sub_00030490(void) { mission_hook(".bin"); sub_00030490_gen(); }
extern void sub_00030690_gen(void);
void sub_00030690(void) { mission_hook(".dat"); sub_00030690_gen(); }

/* ---- the game's resource loads, checked (resource_load.c) -----------------
 * sub_00032C70, the character loader's step, releases a character's .dat and
 * can keep the pointer, which a character unload then releases again: after
 * the step, it is forgotten once its buffer is released. The graffiti cache
 * builder's four functions that release its file buffer keep the pointer
 * too, and its sheets' writes (sub_0002D8D0, sub_0002D950) release it again:
 * after each of the four, it is forgotten once released, and before each
 * write what was forgotten is logged. The hooks are on those functions, not
 * on the builder's step, as the step can give the guest lock up between a
 * release and its end. */
#include "resource_load.h"
extern int xbox_HeapIsFreeSpace(uint32_t xbox_va);   /* released, or never handed out */
extern void sub_00032C70_gen(void);
extern void sub_0002DA70_gen(void);
extern void sub_0002D8D0_gen(void);
extern void sub_0002D950_gen(void);
extern void sub_0002D9D0_gen(void);
void sub_00032C70(void)
{
    uint32_t mgr = g_ecx;
    sub_00032C70_gen();
    resource_load_char_step((uint8_t *)g_xbox_mem_offset, mgr, xbox_HeapIsFreeSpace, pad_now());
}
/* A texture copied into the sheet. */
void sub_0002DA70(void)
{
    uint32_t mgr = g_ecx;
    sub_0002DA70_gen();
    resource_load_graffiti_release((uint8_t *)g_xbox_mem_offset, mgr, xbox_HeapIsFreeSpace);
}
/* Sheet 0 written. */
void sub_0002D8D0(void)
{
    uint32_t mgr = g_ecx;
    resource_load_graffiti_sheet(0, pad_now());
    sub_0002D8D0_gen();
    grfi_watch_sheet(0);
    resource_load_graffiti_release((uint8_t *)g_xbox_mem_offset, mgr, xbox_HeapIsFreeSpace);
}
/* Sheet 1 written. */
void sub_0002D950(void)
{
    uint32_t mgr = g_ecx;
    resource_load_graffiti_sheet(1, pad_now());
    sub_0002D950_gen();
    grfi_watch_sheet(1);
    resource_load_graffiti_release((uint8_t *)g_xbox_mem_offset, mgr, xbox_HeapIsFreeSpace);
}
/* A ready-made sheet copied. */
void sub_0002D9D0(void)
{
    uint32_t mgr = g_ecx;
    sub_0002D9D0_gen();
    resource_load_graffiti_release((uint8_t *)g_xbox_mem_offset, mgr, xbox_HeapIsFreeSpace);
}

/* JSRF_TRACE_AT="t:frames[:shots,every][;t:frames[:shots,every]...]" (test
 * only): at each time t, log every render pass for that many frames and
 * capture a burst of frames -- up to eight of them, in time order, so one
 * run can photograph the title, the menus and the level. */
static void trace_at_step(void)
{
    static int n = -1, cur; static double t[8]; static int frames[8], shots[8], every[8];
    if (n < 0) {
        const char *e = getenv("JSRF_TRACE_AT");
        n = 0;
        while (e && *e && n < 8) {
            shots[n] = 0; every[n] = 1;
            if (sscanf(e, "%lf:%d:%d,%d", &t[n], &frames[n], &shots[n], &every[n]) >= 2) n++;
            e = strchr(e, ';');
            if (e) e++;
        }
    }
    if (cur >= n || pad_now() < t[cur]) return;
    fprintf(stderr, "[TRACE] t=%.1f tracing %d frames, %d shots every %d\n", pad_now(),
            frames[cur], shots[cur], every[cur]);
    nv2a_gl_trace_frames(frames[cur]);
    if (shots[cur] > 0) nv2a_gl_dump_burst(shots[cur], every[cur]);
    cur++;
}
static void auto_step(const float *camf, const float *chf)
{
    static double next_say;
    double now, dx, dz, dist, fx, fz, fl, rx, rz, sx, sy, sl, scale;
    int i, cur = -1;
    if (s_auto_n < 0) auto_load();
    if (s_auto_n <= 0) return;
    now = pad_now();
    for (i = 0; i < s_auto_n; i++)
        if (s_auto[i].state != 2) { if (now >= s_auto[i].t) cur = i; break; }
    if (cur < 0) { s_auto_live = 0; return; }
    dx = s_auto[cur].x - chf[0xCA4 / 4];
    dz = s_auto[cur].z - chf[0xCAC / 4];
    dist = sqrt(dx * dx + dz * dz);
    if (s_auto[cur].state == 0) {
        s_auto[cur].state = 1; s_auto[cur].t_on = now;
        fprintf(stderr, "[AUTO] t=%.1f waypoint %d: heading for (%.0f, %.0f) from (%.1f, %.1f), %.0f units\n",
                now, cur, s_auto[cur].x, s_auto[cur].z, chf[0xCA4 / 4], chf[0xCAC / 4], dist);
    }
    if (dist < 12.0 || now - s_auto[cur].t_on > 40.0) {
        s_auto[cur].state = 2; s_auto_live = 0; s_auto[cur].t_done = now;
        fprintf(stderr, "[AUTO] t=%.1f waypoint %d %s at (%.1f %.1f %.1f)\n", now, cur,
                dist < 12.0 ? "reached" : "GAVE UP", chf[0xCA4 / 4], chf[0xCA8 / 4], chf[0xCAC / 4]);
        return;
    }
    fx = camf[0x5C / 4] - camf[0x44 / 4];
    fz = camf[0x64 / 4] - camf[0x4C / 4];
    fl = sqrt(fx * fx + fz * fz);
    if (!(fl > 1e-3)) { s_auto_live = 0; return; }
    fx /= fl; fz /= fl;
    rx = fz; rz = -fx;                          /* left-handed: right of forward */
    sx = (dx * rx + dz * rz) / dist;
    sy = (dx * fx + dz * fz) / dist;
    sl = sqrt(sx * sx + sy * sy);
    if (!(sl > 1e-6)) { s_auto_live = 0; return; }
    scale = 32767.0 / sl;
    if (dist < 40.0) scale *= (dist < 16.0 ? 0.4 : dist / 40.0);
    s_auto_lx = (int16_t)(sx * scale);
    s_auto_ly = (int16_t)(sy * scale);
    s_auto_live = 1;
    if (now >= next_say) {
        next_say = now + 1.0;
        fprintf(stderr, "[AUTO] t=%.1f at (%.1f %.1f %.1f) -> (%.0f, %.0f) %.0f units, stick (%d, %d)\n",
                now, chf[0xCA4 / 4], chf[0xCA8 / 4], chf[0xCAC / 4], s_auto[cur].x, s_auto[cur].z,
                dist, s_auto_lx, s_auto_ly);
    }
}
/* Host pad state for a port: real pad if attached, else the script. */
static int pad_read(uint32_t port, XBOX_INPUT_STATE *st)
{
    static int inited; static uint32_t packet;
    if (!inited) { inited = 1; xbox_InputInit(); pad_script_load(); if (s_auto_n < 0) auto_load(); }
    { static int polls; if (++polls == 1 || polls == 600)
        fprintf(stderr, "[PAD] title polled the pad (%d times, t=%.1fs)\n",
                polls, pad_now()); }
    memset(st, 0, sizeof *st);
    trace_at_step();
    if (port == 0 && (s_pad_script_n > 0 || s_auto_n > 0)) {
        double now = pad_now();
        for (int i = 0; i < s_pad_script_n; i++)
            if (now >= s_pad_script[i].t && now < s_pad_script[i].t + s_pad_script[i].dur) {
                st->Gamepad.wButtons |= s_pad_script[i].buttons;
                if (s_pad_script[i].has_axis) {
                    if (s_pad_script[i].axis[0]) st->Gamepad.sThumbLX = s_pad_script[i].axis[0];
                    if (s_pad_script[i].axis[1]) st->Gamepad.sThumbLY = s_pad_script[i].axis[1];
                    if (s_pad_script[i].axis[2]) st->Gamepad.sThumbRX = s_pad_script[i].axis[2];
                    if (s_pad_script[i].axis[3]) st->Gamepad.sThumbRY = s_pad_script[i].axis[3];
                }
                for (int k = 0; k < 8; k++) if (s_pad_script[i].analog[k]) st->Gamepad.bAnalogButtons[k] = s_pad_script[i].analog[k];
                /* A scheduled press that is never polled looks exactly like
                 * a press the title ignored, and the two want completely
                 * different fixes. Say which one happened, once per entry. */
                if (!s_pad_script[i].said) {
                    s_pad_script[i].said = 1;
                    fprintf(stderr, "[PAD] %s delivered at %.1fs\n",
                            s_pad_script[i].name, now);
                }
            }
        if (s_auto_live) { st->Gamepad.sThumbLX = s_auto_lx; st->Gamepad.sThumbLY = s_auto_ly; }
        /* JSRF_TALK_AUTO_A=<t> (t > 1): stop at t seconds. The camera mode
         * it keys on is only updated while the follow camera runs, so after
         * a cut to an event it can stay 12 and skip the event's lines. */
        if (s_talk_auto_a < 0) {
            const char *v = getenv("JSRF_TALK_AUTO_A");
            s_talk_auto_a = v != NULL;
            s_talk_auto_a_until = (v && atof(v) > 1.0) ? atof(v) : 1e30;
        }
        if (s_talk_auto_a && now < s_talk_auto_a_until && s_cam_mode_now == 12 && fmod(now, 2.0) < 0.2)
            st->Gamepad.bAnalogButtons[XBOX_BUTTON_A] = 255;
        for (int i = 0; i < s_auto_n && i < 16; i++) {
            double dt = now - s_auto[i].t_done;
            const char *b = s_auto[i].btn;
            if (s_auto[i].state != 2 || !b[0] || dt < 0) continue;
            if (!((dt < 0.3) || (dt >= 1.5 && dt < 1.8) || (dt >= 3.0 && dt < 3.3))) continue;
            if (!strcmp(b, "A")) st->Gamepad.bAnalogButtons[XBOX_BUTTON_A] = 255;
            else if (!strcmp(b, "B")) st->Gamepad.bAnalogButtons[XBOX_BUTTON_B] = 255;
            else if (!strcmp(b, "X")) st->Gamepad.bAnalogButtons[XBOX_BUTTON_X] = 255;
            else if (!strcmp(b, "Y")) st->Gamepad.bAnalogButtons[XBOX_BUTTON_Y] = 255;
            else if (!strcmp(b, "LT")) st->Gamepad.bAnalogButtons[XBOX_BUTTON_LTRIGGER] = 255;
            else if (!strcmp(b, "RT")) st->Gamepad.bAnalogButtons[XBOX_BUTTON_RTRIGGER] = 255;
            else if (!strcmp(b, "START")) st->Gamepad.wButtons |= XBOX_GAMEPAD_START;
            { static int said[16]; int n = dt < 0.3 ? 0 : dt < 1.8 ? 1 : 2;
              if (!(said[i] & (1 << n))) { said[i] |= 1 << n;
                fprintf(stderr, "[AUTO] t=%.1f arrival press %s (%d of 3) for waypoint %d\n", now, b, n + 1, i); } }
        }
        st->dwPacketNumber = ++packet;
        return 1;
    }
    if (xbox_InputGetState(port, st) == 0) return 1;
    return port == 0;   /* port 0 always "present", idle, so the title never waits for a pad */
}
static uint32_t pad_mask(uint32_t type) { return type == XPP_TYPE_GAMEPAD ? 1u : 0u; }
/* Seed a device-type descriptor the way the console has it by the time a
 * title looks: present mask and last-reported mask equal, no change pending.
 * Idempotent -- only the first sight of a descriptor seeds it. */
static uint32_t pad_descriptor_sync(uint32_t type)
{
    static uint32_t seeded[4]; static int nseeded;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t mask = pad_mask(type);
    int i;

    if (!type) return mask;
    for (i = 0; i < nseeded; i++)
        if (seeded[i] == type) return mask;
    if (nseeded < 4) seeded[nseeded++] = type;
    *(uint32_t *)(m + type)     = mask;   /* connected now                 */
    *(uint32_t *)(m + type + 4) = 0;      /* no change pending             */
    *(uint32_t *)(m + type + 8) = mask;   /* ... and already reported once */
    return mask;
}

/* XGetDevices(type) */
void sub_001BD5FF(void)
{
    uint32_t type = GARG(1); uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t mask = pad_descriptor_sync(type);
    if (type) *(uint32_t *)(m + type + 8) = *(uint32_t *)(m + type);
    g_eax = mask; g_esp += 4 + 4;
}
/* XGetDeviceChanges(type, &ins, &rem)
 *
 * Reports what has been plugged in or unplugged since the last call, and
 * returns non-zero when anything has. JSRF's device enumeration
 * (sub_001669A0) treats that non-zero as E_FAIL and gives up -- it wants a
 * settled device list, and on a console it gets one, because the pad was
 * enumerated during XInitDevices long before the title asks.
 *
 * So the pad is modelled as already connected at boot rather than arriving
 * during the first poll: the descriptor's "currently present" and "last
 * reported" masks are seeded together, and this reports no change. Reporting
 * the insertion here instead cost the title its whole input, font and UI
 * init, and the first visible symptom was a 3 GB allocation four subsystems
 * away.
 */
void sub_001BD621(void)
{
    uint32_t type = GARG(1), pins = GARG(2), prem = GARG(3);
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t now = 0, last = 0, ins, rem;

    pad_descriptor_sync(type);
    if (type) { now = *(uint32_t *)(m + type); last = *(uint32_t *)(m + type + 8); }
    ins = now & ~last;
    rem = ~now & last;
    if (pins) *(uint32_t *)(m + pins) = ins;
    if (prem) *(uint32_t *)(m + prem) = rem;
    if (type) { *(uint32_t *)(m + type + 4) = 0; *(uint32_t *)(m + type + 8) = now; }
    g_eax = (ins | rem) ? 1 : 0;
    g_esp += 4 + 12;
}
void sub_001C3BA1(void)
{
    uint32_t type = GARG(1), port = GARG(2);
    g_eax = (pad_mask(type) >> port) & 1 ? (XPP_HANDLE_BASE | port) : 0;
    if (jsrf_dbg_on()) fprintf(stderr, "[PAD] XInputOpen(type=%08X port=%u) = %08X\n", type, port, g_eax);
    g_esp += 4 + 16;
}
/* XInputClose(h) */
void sub_001C3C16(void)
{
    g_esp += 4 + 4;
}
/* XInputGetCapabilities(h, caps) */
void sub_001C3C22(void)
{
    uint32_t h = GARG(1), caps = GARG(2); uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    if ((h & 0xFFFF0000u) != XPP_HANDLE_BASE || !caps) { g_eax = 0x57; g_esp += 12; return; }
    memset(m + caps, 0, 28);
    m[caps + 0] = 1;                                  /* XINPUT_DEVSUBTYPE_GC_GAMEPAD */
    *(uint16_t *)(m + caps + 4) = 0x00FF;             /* In.wButtons: all digital */
    memset(m + caps + 6, 0xFF, 8);                    /* In.bAnalogButtons */
    for (int k = 0; k < 4; k++) *(int16_t *)(m + caps + 14 + 2 * k) = 0x7FFF;
    *(uint16_t *)(m + caps + 22) = 0xFFFF; *(uint16_t *)(m + caps + 24) = 0xFFFF; /* rumble */
    g_eax = 0; g_esp += 4 + 8;
}
/* XInputGetState(h, state) */
static void rcam_note_pad(XBOX_INPUT_STATE *s);   /* the camera on the right stick, below */
/* ---- quick start: hurrying the screens before the title ------------
 * The graffiti warning at start-up waits out a timer the
 * game counts in display interrupts and ignores the pad. With QUICK
 * START on (Controller page, settings key quick_start, off by
 * default), a Start or A press before the first 3D scene makes the
 * vblank clock tick eight times as fast (kernel_bridge.c asks
 * recomp_vblank_hurry each tick), so that timer runs out in a
 * fraction of the time. The hurry ends at the first frame with a
 * scene in it (the renderer calls recomp_boot_scene_seen) or three
 * seconds after the press, whichever comes first, so a screen that
 * follows the warning is never fast-forwarded for long. Once a scene
 * has been seen a press does nothing for the rest of the run.
 * A faster clock alone is not enough: the warning is 600 game frames,
 * and while each of them is still put on the screen, each one waits
 * for the display, so the faster timer is held back to the panel's
 * rate (ReJet measured about 670 refreshes for the 600 frames this
 * way). So the renderer also leaves the hurried frames unshown
 * (recomp_boot_skip_present); the first frame with a scene ends the
 * hurry before it is presented, so it is shown as usual. */
#define BOOT_HURRY_FACTOR 8
#define BOOT_HURRY_MAX_S  3.0
static volatile int s_boot_state;      /* 0 waiting, 1 hurrying, 2 over */
static double s_boot_hurry_at;
static int s_quick_start = -1;
static volatile unsigned s_boot_unshown;   /* frames the renderer left unshown */

static int quick_start_enabled(void)
{
    const char *sf;
    FILE *f;
    char line[256];
    if (s_quick_start >= 0) return s_quick_start;
    s_quick_start = 0;
    sf = getenv("JSRF_SETTINGS_FILE");
    if (sf && *sf && (f = fopen(sf, "r")) != NULL) {
        while (fgets(line, sizeof line, f))
            if (!strncmp(line, "quick_start=", 12)) {
                s_quick_start = atoi(line + 12) != 0;
                break;
            }
        fclose(f);
    }
    return s_quick_start;
}

static void boot_hurry_end(const char *why)
{
    int was = __atomic_exchange_n(&s_boot_state, 2, __ATOMIC_ACQ_REL);
    if (was == 1)
        fprintf(stderr, "[BOOT] t=%.1f hurry ended: %s, %u frames not shown\n", pad_now(), why,
                __atomic_load_n(&s_boot_unshown, __ATOMIC_ACQUIRE));
}

void recomp_boot_scene_seen(void) { boot_hurry_end("first scene"); }

/* 1 while the hurry runs; the time limit is checked here, so whichever
 * of the vblank thread and the renderer asks first ends it. */
static int boot_hurrying(void)
{
    if (__atomic_load_n(&s_boot_state, __ATOMIC_ACQUIRE) != 1) return 0;
    if (pad_now() - s_boot_hurry_at > BOOT_HURRY_MAX_S) {
        boot_hurry_end("time limit");
        return 0;
    }
    return 1;
}

int recomp_vblank_hurry(void)
{
    return boot_hurrying() ? BOOT_HURRY_FACTOR : 1;
}

/* The renderer asks once per game frame, after its pre-scene gate:
 * 1 means record and submit the frame's work but do not present it. */
int recomp_boot_skip_present(void)
{
    if (!boot_hurrying()) return 0;
    __atomic_add_fetch(&s_boot_unshown, 1u, __ATOMIC_ACQ_REL);
    return 1;
}

static void boot_hurry_note_pad(uint32_t port, const XBOX_INPUT_STATE *ps)
{
    /* A button held through boot is not a press. One per port: the game
     * polls every connected pad, and with one shared flag a second pad
     * that is not held cleared it between two polls of the first, so a
     * button held through boot on the first read as a fresh press. */
    static int was_down_port[4] = { 1, 1, 1, 1 };
    int *was = &was_down_port[port & 3u];
    int down;
    if (__atomic_load_n(&s_boot_state, __ATOMIC_ACQUIRE) != 0) return;
    down = (ps->Gamepad.wButtons & XBOX_GAMEPAD_START)
        || ps->Gamepad.bAnalogButtons[0] > 30;
    if (down && !*was && quick_start_enabled()) {
        s_boot_hurry_at = pad_now();
        __atomic_store_n(&s_boot_state, 1, __ATOMIC_RELEASE);
        fprintf(stderr, "[BOOT] t=%.1f hurry: vblank x%d until the first scene\n",
                s_boot_hurry_at, BOOT_HURRY_FACTOR);
    }
    *was = down;
}

static void cskip_note_pad(uint32_t port, const XBOX_INPUT_STATE *s);   /* hold Start to skip, below */
static void garage_note_pad(XBOX_INPUT_STATE *s);                       /* the Garage's list, below */
void sub_001C3E14(void)
{
    uint32_t h = GARG(1), st = GARG(2); uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    XBOX_INPUT_STATE s;
    static uint16_t last_btn; static uint8_t last_a;
    if ((h & 0xFFFF0000u) != XPP_HANDLE_BASE || !st) { g_eax = 0x57; g_esp += 12; return; }
    if (!pad_read(h & 3, &s)) {   /* ERROR_DEVICE_NOT_CONNECTED */
        cskip_note_pad(h & 3, NULL);
        g_eax = 0x48F; g_esp += 12; return;
    }
    if ((h & 3) == 0) rcam_note_pad(&s);
    boot_hurry_note_pad(h & 3, &s);
    cskip_note_pad(h & 3, &s);
    garage_note_pad(&s);
    { int i, down = s.Gamepad.wButtons != 0;
      for (i = 0; i < 8; i++) down |= s.Gamepad.bAnalogButtons[i] > 30;
      s_pad_down = (s_pad_down & ~(1 << (h & 3))) | down << (h & 3); }
    if ((h & 3) == 0)
        __atomic_store_n(&s_pad_bw,
            (s.Gamepad.bAnalogButtons[XBOX_BUTTON_BLACK] > 30)
          | ((s.Gamepad.bAnalogButtons[XBOX_BUTTON_WHITE] > 30) << 1),
            __ATOMIC_RELEASE);
    *(uint32_t *)(m + st) = s.dwPacketNumber;
    *(uint16_t *)(m + st + 4) = s.Gamepad.wButtons;
    memcpy(m + st + 6, s.Gamepad.bAnalogButtons, 8);
    *(int16_t *)(m + st + 14) = s.Gamepad.sThumbLX; *(int16_t *)(m + st + 16) = s.Gamepad.sThumbLY;
    *(int16_t *)(m + st + 18) = s.Gamepad.sThumbRX; *(int16_t *)(m + st + 20) = s.Gamepad.sThumbRY;
    if (jsrf_dbg_on() && (s.Gamepad.wButtons != last_btn || s.Gamepad.bAnalogButtons[0] != last_a)) {
        last_btn = s.Gamepad.wButtons; last_a = s.Gamepad.bAnalogButtons[0];
        fprintf(stderr, "[PAD] state buttons=%04X A=%u B=%u X=%u Y=%u\n", last_btn, last_a,
                s.Gamepad.bAnalogButtons[1], s.Gamepad.bAnalogButtons[2], s.Gamepad.bAnalogButtons[3]);
    }
    g_eax = 0; g_esp += 4 + 8;
}
/* XInputSetState(h, feedback) */
void sub_001C3E85(void)
{
    uint32_t fb = GARG(2); uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    if (fb) {
        uint32_t ev = *(uint32_t *)(m + fb + 4);
        *(uint32_t *)(m + fb) = 0;                    /* Header.dwStatus = ERROR_SUCCESS */
        XBOX_VIBRATION v = { *(uint16_t *)(m + fb + 0x42), *(uint16_t *)(m + fb + 0x44) };
        { static uint32_t last_motors = 0xFFFFFFFFu; uint32_t motors = ((uint32_t)v.wLeftMotorSpeed << 16) | (uint32_t)v.wRightMotorSpeed;
          if (motors != last_motors) { last_motors = motors; fprintf(stderr, "[RUMBLE] left=%u right=%u\n", v.wLeftMotorSpeed, v.wRightMotorSpeed); } }
        xbox_InputSetState(GARG(1) & 3, &v);
        if (ev) { static int once; if (!once++) fprintf(stderr, "[PAD] XInputSetState with hEvent=%08X (not signalled)\n", ev); }
    }
    g_eax = 0; g_esp += 4 + 8;
}
/* XInputPoll(h) */
void sub_001C3EBD(void)
{
    g_eax = 0; g_esp += 4 + 4;
}

/* ---- hold Start to skip a cutscene (port/cutscene_skip.c) ------------------
 *
 * Not in the original game. Its cutscenes (the story scenes, and the
 * fly-over that opens an area) are tasks whose update ends them early on a
 * press of A or Start, but only once the cutscene's seen bit is set, so a
 * first viewing can't be skipped. With this, holding Start for 0.6 s during
 * a cutscene sets that bit and shows the update one Start press: the game's
 * own skip ends it, with its own fade, and the flow goes on as after any
 * skip. A tap does what it always did.
 *
 * The facts and the US addresses come from ReJet (Rossybergg's PC loader for
 * the PAL disc, which has the same skip: its docs/PROGRESS.md, Alpha 9, and
 * SUBSYSTEMS.md, "Cutscenes", with its table of US addresses); the code is
 * this port's own.
 *   sub_00023790  the cutscene task's update: slot 4 (0x1C4BB8) of its class
 *   0x1F347C      the seen bits, 512 (the progress object 0x1EFFB0 + 0x34CC,
 *                 the object the story-flag banks below sit in too)
 *   0x251EE8      the active pad's buttons pressed this frame: Start 0x01,
 *                 A 0x04 (the update tests the two together)
 *   +0x8C         the cutscene's number in the task, on the PAL disc. Not
 *                 confirmed on this disc: ReJet found some of the game's
 *                 structures a word apart on the US one. So it is logged once
 *                 a cutscene, a bit is set only for a number under 512 that
 *                 held still through the hold, and a bit set for a skip the
 *                 game did not take is put back (cutscene_skip.h).
 * The hold comes from the pad as XInputGetState hands it to the game (any
 * pad), not from the game's own words: ReJet gives 0x251EE0 as the held
 * buttons, while this file's menu fix finds the held d-pad at 0x251EE0 + 4
 * (menu_stick_mute), so which word holds Start is open. The first hold in
 * each cutscene logs all four words; a console run settles it.
 *
 * On Android the pad state XInputGetState hands over is the merged host
 * state (src/input/xinput_device.c): a paired controller's Start read fresh
 * from SDL each poll, and the on-screen controls' START pill, which
 * TouchPadView holds in its buttons word for exactly as long as the finger
 * is down (a tap is stretched to 0.1 s there, far short of this hold). Both
 * are levels, not events, so a held Plus reads held at every cutscene
 * update in either scheme; the Encore menu is on Back, which is masked out
 * of the game's state, and Start is never taken from the game.
 *
 * RECOMP_CUTSCENE_SKIP=0 (options.txt; the Controller page's CUTSCENE SKIP
 * row sets it live) turns it off: no prompt, no skip, no log. Absent or 1
 * is on. [CUTSKIP] lines in the log say what it did and saw. */
#include "cutscene_skip.h"

#define CS_UPDATE       0x00023790u  /* the cutscene task's update */
#define CS_SLOT_UPDATE  0x10u        /* its place in the class's table: slot 4 */
#define CS_NUMBER       0x8Cu        /* the cutscene's number in the task (PAL's place) */
#define CS_SEEN         0x001F347Cu  /* the seen bits */
#define CS_SEEN_WORDS   (CSKIP_SEEN_BITS / 32u)
#define CS_PAD          0x00251EE0u  /* the active pad's words; +8 pressed this frame */
#define CS_PAD_PRESSED  (CS_PAD + 8u)
#define CS_BTN_START    0x01u

static uint32_t s_cskip_pads;       /* Start held, a bit per port, as last read */
static int s_cskip_on_flag = -1;    /* -1: not read from the environment yet */
static CskipScene s_cskip[CSKIP_SCENES];
/* For the overlay's thread: the cutscene last updated, in milliseconds of
 * jsrf_now, and its bar in thousandths. */
static struct { uint32_t began_ms, last_ms, fill, flags; } s_cskip_pub;
#define CSKIP_PUB_SHOW 1u
#define CSKIP_PUB_SEEN 2u
static uint32_t s_scene_ms;                      /* when a cutscene last updated, whether or not it can be skipped */
static uint32_t s_cskip_seen[CS_SEEN_WORDS];    /* the seen bits as last looked at */
static int s_cskip_seen_have;
static uint32_t s_cskip_last_number;             /* the number of the cutscene updated last */

static int cskip_on(void)
{
    int on = __atomic_load_n(&s_cskip_on_flag, __ATOMIC_RELAXED);
    if (on < 0) {
        const char *e = encore_env_get("RECOMP_CUTSCENE_SKIP");
        int want = !(e && e[0] == '0'), unread = -1;
        /* Only over "not read": a menu change made meanwhile stands. */
        __atomic_compare_exchange_n(&s_cskip_on_flag, &unread, want, 0,
                                    __ATOMIC_RELAXED, __ATOMIC_RELAXED);
        on = __atomic_load_n(&s_cskip_on_flag, __ATOMIC_RELAXED);
    }
    return on;
}
/* The menu's CUTSCENE SKIP row (src/nv2a_dk/nv2a_dk_menu.c). */
int xbox_cutscene_skip(void) { return cskip_on(); }
void xbox_cutscene_skip_set(int on) { __atomic_store_n(&s_cskip_on_flag, on ? 1 : 0, __ATOMIC_RELAXED); }

static void cskip_note_pad(uint32_t port, const XBOX_INPUT_STATE *s)
{
    uint32_t bit = 1u << (port & 3u);
    if (s && (s->Gamepad.wButtons & XBOX_GAMEPAD_START))
        __atomic_or_fetch(&s_cskip_pads, bit, __ATOMIC_RELAXED);
    else
        __atomic_and_fetch(&s_cskip_pads, ~bit, __ATOMIC_RELAXED);
}

/* The prompt for the overlay (nv2a_dk_menu_imgui.cpp): its strength, 0 to
 * hide it, the bar's fill, and whether the cutscene was seen before (a tap
 * already skips it). Read on the renderer's thread. */
float xbox_cutscene_prompt(float *fill, int *seen)
{
    uint32_t flags = __atomic_load_n(&s_cskip_pub.flags, __ATOMIC_ACQUIRE);
    double now = jsrf_now();
    float f;
    if (!(flags & CSKIP_PUB_SHOW) || !cskip_on()) return 0.0f;
    f = (float)__atomic_load_n(&s_cskip_pub.fill, __ATOMIC_RELAXED) / 1000.0f;
    if (fill) *fill = f;
    if (seen) *seen = (flags & CSKIP_PUB_SEEN) != 0;
    return cskip_alpha(now - __atomic_load_n(&s_cskip_pub.began_ms, __ATOMIC_RELAXED) / 1000.0,
                       now - __atomic_load_n(&s_cskip_pub.last_ms, __ATOMIC_RELAXED) / 1000.0, f, 1);
}

/* 1 while the Encore phone may be up: in play (phone_gate_step), with none of
 * the game's own list menus up and no cutscene running. Any thread. */
/* 1 while a cutscene is live: its task updated within the last
 * 250 ms, the freshness test the phone is fenced with below. Any
 * thread. The settings menu's toggle asks it too (issue #80: a
 * menu opened over a cutscene rendered invisibly, and its pause
 * hold could engage against the scene's updates). */
int xbox_cutscene_live(void)
{
    const uint32_t scene = __atomic_load_n(&s_scene_ms, __ATOMIC_ACQUIRE);
    return scene && (int32_t)((uint32_t)(jsrf_now() * 1000.0) - scene) < 250;
}

int xbox_phone_in_play(void)
{
    const uint32_t at = __atomic_load_n(&s_phone_play_ms, __ATOMIC_ACQUIRE);
    const uint32_t now = (uint32_t)(jsrf_now() * 1000.0);
    if (!at || (int32_t)(now - at) > 250) return 0;
    if (xbox_cutscene_live()) return 0;
    return !xbox_guest_list_menu_open();
}

/* Why not, for the log: 1 not in play, 2 a cutscene, 3 one of the game's list menus; 0 in play. */
int xbox_phone_out_why(void)
{
    if (xbox_phone_in_play()) return 0;
    if (xbox_cutscene_live()) return 2;
    return xbox_guest_list_menu_open() ? 3 : 1;
}

/* The line of the mission you are on, for the Deck's mission line and the
 * phone's standby screen (phone_goal.h). Read on the flow's own thread,
 * four times a second and only where one of the two is switched on, and
 * handed over whole. */
__attribute__((weak)) int dk_menu_hud_mission(void);
__attribute__((weak)) int dk_menu_hud_mission(void) { return 0; }
#include "phone_goal.h"
static uint32_t hud_mem_rd32(void *ctx, uint32_t addr);
static int hud_mem_rd8(void *ctx, uint32_t addr, uint8_t *out);
static int phone_goal_rd32(void *ctx, uint32_t va, uint32_t *out)
{
    if (!xbox_guest_readable(va, 4u)) return 0;
    *out = hud_mem_rd32(ctx, va);
    return 1;
}
static int phone_goal_rd8(void *ctx, uint32_t va, uint8_t *out)
{
    return xbox_guest_readable(va, 1u) && hud_mem_rd8(ctx, va, out);
}
static pthread_mutex_t s_phone_goal_mu = PTHREAD_MUTEX_INITIALIZER;
static MissionLine s_phone_goal;
static int s_phone_goal_play, s_phone_goal_call;
/* The line as the runner has it at the last read, not the one kept after
 * it ends: "" while slot 2 is down. The banner catch's proof that the
 * game's own banner is showing this line (hud_banner_caught). */
static char s_goal_now[sizeof s_phone_goal.line];
static double s_goal_now_at = -1e9;
static const PhoneGoalMem s_phone_goal_mem = { phone_goal_rd32, phone_goal_rd8, NULL };
static void phone_goal_step(uint32_t mission, double now)
{
    static double next;
    static int live;
    char line[sizeof s_phone_goal.line];
    int fresh, play;
    play = (dk_menu_phone_on() || dk_menu_hud_mission()) && __atomic_load_n(&s_phone_play_ms, __ATOMIC_ACQUIRE);
    /* A call's flag every step, not four times a second: four reads, and the
     * corner's strips are out of its box's way on the frame it opens. */
    __atomic_store_n(&s_phone_goal_call, play && phone_goal_call(&s_phone_goal_mem), __ATOMIC_RELEASE);
    if (now >= next || now < next - 1.0) next = now + 0.25; else return;
    line[0] = 0;
    if (play) phone_goal_read(&s_phone_goal_mem, line, sizeof line);
    pthread_mutex_lock(&s_phone_goal_mu);
    fresh = mission_line_step(&s_phone_goal, line, mission, s_stage);
    s_phone_goal_play = play;
    snprintf(s_goal_now, sizeof s_goal_now, "%s", line);
    s_goal_now_at = now;
    pthread_mutex_unlock(&s_phone_goal_mu);
    if (fresh || live != (line[0] != 0)) {
        live = line[0] != 0;
        fprintf(stderr, "[MISSION LINE] t=%.2f mission %u stage %d: \"%s\"%s\n", now, mission, s_stage,
                s_phone_goal.line, live ? ", the game's own is up" : "");
    }
}
/* 1 while a call's box is up, for the pieces it would cover. */
int xbox_hud_call(void);
/* When the text box draw last put up a talk box: any window without the
 * banner's style, DJ K's calls, the police and everyone else (the banner
 * catch says so as it passes). The runner's flag knows only the calls that
 * are a mission's own. */
static uint32_t s_talk_box_ms;
int xbox_hud_call(void)
{
    const uint32_t at = __atomic_load_n(&s_talk_box_ms, __ATOMIC_ACQUIRE);
    if (at && (int32_t)((uint32_t)(jsrf_now() * 1000.0) - at) < 150) return 1;
    return __atomic_load_n(&s_phone_goal_call, __ATOMIC_ACQUIRE);
}
/* The letters of the line the game's own banner has typed, while it types:
 * the corner strip types along with it. 0 once it is whole, or not up. */
static uint32_t s_goal_typed_ms;
static int s_goal_typed;
int xbox_phone_goal_typed(void);
int xbox_phone_goal_typed(void)
{
    const uint32_t at = __atomic_load_n(&s_goal_typed_ms, __ATOMIC_ACQUIRE);
    if (!at || (int32_t)((uint32_t)(jsrf_now() * 1000.0) - at) >= 150) return 0;
    return __atomic_load_n(&s_goal_typed, __ATOMIC_ACQUIRE);
}
/* Counts the lines the centre banner has been given (phone_goal.h): it slaps
 * on when this moves and not when a line it has shown comes back. */
unsigned xbox_phone_goal_serial(void);
unsigned xbox_phone_goal_serial(void)
{
    unsigned n;
    pthread_mutex_lock(&s_phone_goal_mu);
    n = s_phone_goal.serial;
    pthread_mutex_unlock(&s_phone_goal_mu);
    return n;
}
int xbox_phone_goal(char *out, size_t n);
int xbox_phone_goal(char *out, size_t n)
{
    if (!out || !n) return 0;
    pthread_mutex_lock(&s_phone_goal_mu);
    snprintf(out, n, "%s", s_phone_goal_play ? s_phone_goal.line : "");
    pthread_mutex_unlock(&s_phone_goal_mu);
    return out[0] != 0;
}
/* The objective as the runner has it right now, for the banner catch:
 * 1 and the line in out while the last read (four a second) is fresh
 * and slot 2 was up for it. The kept line above outlives the slot on
 * purpose; this one does not, which is what the catch needs. */
static int hud_goal_now(char *out, size_t n, double now)
{
    int ok;
    if (!out || !n) return 0;
    pthread_mutex_lock(&s_phone_goal_mu);
    ok = s_goal_now[0] && now >= s_goal_now_at && now - s_goal_now_at < 0.6;
    if (ok) snprintf(out, n, "%s", s_goal_now);
    pthread_mutex_unlock(&s_phone_goal_mu);
    return ok;
}

/* The pad's D-pad on its way to the game (src/input/xinput_device.c), and
 * the presses on theirs to the phone (dk_phone_imgui.cpp). */
#include "phone_pad.h"
__attribute__((weak)) int dk_phone_is_up(void);
__attribute__((weak)) int dk_phone_is_up(void) { return 0; }
static PhonePad s_phone_pad;
static pthread_mutex_t s_phone_pad_mu = PTHREAD_MUTEX_INITIALIZER;
unsigned xbox_phone_pad_take(unsigned dpad, unsigned rt)
{
    const int have = dk_menu_phone_on() && xbox_phone_in_play(), up = dk_phone_is_up();
    unsigned t;
    pthread_mutex_lock(&s_phone_pad_mu);
    t = phone_pad_take(&s_phone_pad, have, up, dpad, rt, jsrf_now());
    pthread_mutex_unlock(&s_phone_pad_mu);
    return t;
}
int xbox_phone_pad_poll(unsigned *held, unsigned char *press, int cap, int *spray)
{
    int n;
    pthread_mutex_lock(&s_phone_pad_mu);
    n = phone_pad_poll(&s_phone_pad, held, press, cap, spray);
    pthread_mutex_unlock(&s_phone_pad_mu);
    return n;
}

/* Bits of the seen bits that changed since they were last looked at: the
 * game's own end sets the bit of the cutscene it ends, so this is how a
 * console run shows which bit goes with which number (the number of the
 * cutscene updated last, given as number). A save loading changes many at
 * once: that is one line. */
static void cskip_seen_diff(const uint8_t *m, const char *when, uint32_t number)
{
    const uint32_t *w = (const uint32_t *)(m + CS_SEEN);
    uint32_t i, n = 0;
    if (s_cskip_seen_have)
        for (i = 0; i < CS_SEEN_WORDS; i++)
            n += (uint32_t)__builtin_popcount(w[i] ^ s_cskip_seen[i]);
    if (n > 8) {
        fprintf(stderr, "[CUTSKIP] t=%.2f %u seen bits changed %s (a save loaded?)\n", jsrf_now(), n, when);
    } else if (n) {
        for (i = 0; i < CS_SEEN_WORDS; i++) {
            uint32_t d = w[i] ^ s_cskip_seen[i];
            while (d) {
                uint32_t b = (uint32_t)__builtin_ctz(d);
                d &= d - 1u;
                fprintf(stderr, "[CUTSKIP] t=%.2f seen bit %u %s %s (the cutscene updated last: number %u at +0x8C)\n",
                        jsrf_now(), i * 32u + b, (w[i] >> b) & 1u ? "set" : "cleared", when, number);
            }
        }
    }
    memcpy(s_cskip_seen, w, sizeof s_cskip_seen);
    s_cskip_seen_have = 1;
}

/* Before one of the cutscene's updates: the hold, and on the update it
 * completes, the seen bit. 1: show this update a Start press. */
static int cskip_before(uint8_t *m, uint32_t self, uint32_t *number_out)
{
    double now = jsrf_now();
    uint32_t cls, number, word, mask, *seen;
    int held = __atomic_load_n(&s_cskip_pads, __ATOMIC_RELAXED) != 0, fresh, was, feed = 0;
    CskipScene *s;
    *number_out = 0;
    if (!xbox_guest_span(self, CS_NUMBER + 4u)) return 0;
    cls = *(const uint32_t *)(m + self);
    /* Only a task whose own class has this update in slot 4: the layout
     * the number is read from is that class's. */
    if (!xbox_guest_span(cls + CS_SLOT_UPDATE, 4u)
        || *(const uint32_t *)(m + cls + CS_SLOT_UPDATE) != CS_UPDATE) {
        static int said;
        if (!said++)
            fprintf(stderr, "[CUTSKIP] t=%.2f update called for %08X, whose class %08X has not got it in slot 4: left alone\n",
                    now, self, cls);
        return 0;
    }
    number = *(const uint32_t *)(m + self + CS_NUMBER);
    *number_out = number;
    seen = (uint32_t *)(m + CS_SEEN);
    cskip_seen_diff(m, "between cutscene updates", s_cskip_last_number);
    s_cskip_last_number = number;
    s = cskip_scene(s_cskip, self, now, number, held, &fresh);
    if (fresh && xbox_guest_span(self, 0xA0u)) {
        const uint32_t *f = (const uint32_t *)(m + self + 0x80u);
        fprintf(stderr, "[CUTSKIP] t=%.2f cutscene task %08X (class %08X): number %u at +0x8C, seen bit %s%s; "
                "+80..+9C %08X %08X %08X %08X %08X %08X %08X %08X\n",
                now, self, cls, number,
                cskip_seen_bit(number, &word, &mask) ? ((seen[word] & mask) ? "set" : "clear") : "none (past 511)",
                s->hold.latched ? ", Start held from before (let go first)" : "",
                f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]);
    }
    if (held && !(s->logged & CSKIP_LOG_WORDS)) {
        const uint32_t *p = (const uint32_t *)(m + CS_PAD);
        s->logged |= CSKIP_LOG_WORDS;
        fprintf(stderr, "[CUTSKIP] t=%.2f Start held: the pad's words at 0x251EE0 +0 %08X +4 %08X +8 %08X +C %08X "
                "(Start is 0x01 in the held word)\n", now, p[0], p[1], p[2], p[3]);
    }
    if (cskip_put_back(s) && cskip_seen_bit(s->bit_n, &word, &mask)) {
        seen[word] &= ~mask;
        s_cskip_seen[word] = seen[word];
        fprintf(stderr, "[CUTSKIP] t=%.2f the game did not take the skip in %d updates: seen bit %u put back\n",
                now, CSKIP_TAKE_FRAMES, s->bit_n);
    }
    if (cskip_step(&s->hold, held)) {
        if (!cskip_number_ok(&s->number) || !cskip_seen_bit(number, &word, &mask)) {
            fprintf(stderr, "[CUTSKIP] t=%.2f skip refused: the number at +0x8C reads %u (%s)\n", now, number,
                    number >= CSKIP_SEEN_BITS ? "past the seen bits"
                    : s->number.changes > 1 ? "it keeps changing, so it is not the number"
                    : "it changed during the hold");
        } else {
            was = (seen[word] & mask) != 0;
            seen[word] |= mask;
            s_cskip_seen[word] = seen[word];
            cskip_fired(s_cskip, s, number, was);
            feed = 1;
            fprintf(stderr, "[CUTSKIP] t=%.2f skip: Start held %d updates; seen bit %u set (it was %s), "
                    "the update shown a Start press (pressed word %08X)\n",
                    now, CSKIP_HOLD_FRAMES, number, was ? "set already" : "clear",
                    *(const uint32_t *)(m + CS_PAD_PRESSED));
        }
    }
    {
        uint32_t flags = cskip_prompt_show(s) ? CSKIP_PUB_SHOW : 0u;
        if (cskip_seen_bit(number, &word, &mask) && (seen[word] & mask)) flags |= CSKIP_PUB_SEEN;
        __atomic_store_n(&s_cskip_pub.began_ms, (uint32_t)(s->began * 1000.0), __ATOMIC_RELAXED);
        __atomic_store_n(&s_cskip_pub.last_ms, (uint32_t)(now * 1000.0), __ATOMIC_RELAXED);
        __atomic_store_n(&s_cskip_pub.fill, (uint32_t)(cskip_fill(&s->hold) * 1000.0f), __ATOMIC_RELAXED);
        __atomic_store_n(&s_cskip_pub.flags, flags, __ATOMIC_RELEASE);
    }
    return feed;
}

extern void sub_00023790_gen(void);
void sub_00023790(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t self = g_ecx, number = 0, *pressed = (uint32_t *)(m + CS_PAD_PRESSED), had = 0;
    int feed;
    __atomic_store_n(&s_scene_ms, (uint32_t)(jsrf_now() * 1000.0) | 1u, __ATOMIC_RELEASE);
    if (!cskip_on()) {
        /* Off: the game's update alone. What the log knew of the seen
         * bits is dropped, so turning it on again starts afresh. */
        __atomic_store_n(&s_cskip_pub.flags, 0u, __ATOMIC_RELEASE);
        s_cskip_seen_have = 0;
        sub_00023790_gen();
        return;
    }
    feed = cskip_before(m, self, &number);
    if (feed) {
        /* One update sees Start pressed; the bit is taken off again after,
         * unless the pad had pressed it itself, so nothing else that reads
         * the word this frame sees a press that wasn't made. */
        had = *pressed & CS_BTN_START;
        *pressed |= CS_BTN_START;
    }
    sub_00023790_gen();
    if (feed && !had) *pressed &= ~CS_BTN_START;
    cskip_seen_diff(m, "by the cutscene's update", number);
}

/* ---- DirectSound DSP doorbell (sub_001A1769) ----------------------------
 * The XDK's DirectSound sends a command to the APU's GP DSP and then spins:
 *
 *     add  ebx, 0x810
 *     rep  movsb                  ; the command block
 *     mov  dword ptr [ebx], eax   ; ring the doorbell
 *     cmp  dword ptr [ebx], 0
 *     jne  0x1A18D0               ; ... until the DSP clears it
 *
 * Nothing here runs DSP56300 code, so the word never clears and the title's
 * audio thread spins for ever -- and in JSRF that thread is the one the whole
 * engine is created on, so the title never reaches its first frame.
 *
 * The APU can clear it (that is what RECOMP_APU_DSP_ACK does), but the address
 * is a DirectSound heap allocation: it moves whenever the heap layout changes,
 * and hunting for it again with a debugger after every build is not a fix. It
 * is derivable from the object this method is called on, so derive it, and
 * hand it to the APU the first time through.
 *
 *     doorbell = *(*(*(this + 8) + 0x10)) + 0x810
 */
extern void sub_001A1769_gen(void);
extern void mcpx_apu_dsp_ack_add(uint32_t addr);
void sub_001A1769(void)
{
    static uint32_t registered;
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t p = g_ecx;

    if (p) p = *(const uint32_t *)(m + p + 8);
    if (p) p = *(const uint32_t *)(m + p + 0x10);
    if (p) p = *(const uint32_t *)(m + p);
    if (p && p != registered) {
        registered = p;
        mcpx_apu_dsp_ack_add(p + 0x810);
    }
    sub_001A1769_gen();
}

/* ---- unaligned locked operations ---------------------------------------
 *
 * See RECOMP_ATOMIC_ADD32 in recomp_types.h. x86 allows a lock-prefixed
 * read-modify-write at any address; ARM's exclusive-load instructions do not,
 * and raise SIGBUS instead. The guest depends on these being atomic across
 * its threads, so the misaligned case is serialised under a lock rather than
 * quietly becoming non-atomic.
 *
 * Striped by address so that the rare unaligned refcount does not become a
 * contention point for every other one, and memcpy rather than a cast because
 * an unaligned uint32_t lvalue is undefined even where the hardware allows
 * the access.
 */
#include <pthread.h>

#define RECOMP_UNALIGNED_LOCKS 64
static pthread_mutex_t g_unaligned_locks[RECOMP_UNALIGNED_LOCKS] = {
#define M15 PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, \
            PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
    M15 M15 M15 M15 M15 M15 M15 M15
    M15 M15 M15 M15 M15 M15 M15 M15
#undef M15
};

static pthread_mutex_t *unaligned_lock_for(const void *p)
{
    uintptr_t a = (uintptr_t)p >> 2;
    a ^= a >> 11;
    return &g_unaligned_locks[a & (RECOMP_UNALIGNED_LOCKS - 1)];
}

uint32_t recomp_atomic_add32_unaligned(void *p, uint32_t v)
{
    pthread_mutex_t *m = unaligned_lock_for(p);
    uint32_t old, neu;
    pthread_mutex_lock(m);
    memcpy(&old, p, 4);
    neu = old + v;
    memcpy(p, &neu, 4);
    pthread_mutex_unlock(m);
    return old;
}

uint32_t recomp_atomic_cas32_unaligned(void *p, uint32_t cmp, uint32_t val)
{
    pthread_mutex_t *m = unaligned_lock_for(p);
    uint32_t old;
    pthread_mutex_lock(m);
    memcpy(&old, p, 4);
    if (old == cmp) memcpy(p, &val, 4);
    pthread_mutex_unlock(m);
    return old;
}

/* ==========================================================================
 * The skeleton poser, measured and replayed.
 *
 * sub_0005F0F0(obj, model, motion, frame[, mode]) poses a character: it
 * evaluates `motion` at `frame` over the node tree and stores one 4x4 matrix
 * per bone at obj+0x20 (the count is at obj+0x1c). Every rudie drawn in a
 * dialogue close-up goes through here -- sub_00048DB0 calls it via
 * sub_00047970 just before it builds the skinning palette.
 *
 * JSRF_POSE_CENSUS=<flip>  For every call during that frame and the next,
 *     print the arguments and how far each bone's up axis leans from bone
 *     0's. A spine folded backwards is a large number on a low bone.
 *
 * JSRF_SNAP=<flip>[:<k>]   On the k-th call (default 1) during the first frame
 * JSRF_SNAP_DIR=<dir>      at or after <flip>, write guest RAM and the CPU
 *     state to <dir>/snap_in.bin as the call begins and <dir>/snap_out.bin as
 *     it returns. tools/snap_replay.py runs the ORIGINAL x86 from snap_in in
 *     an emulator and compares with snap_out: any byte the two disagree on is
 *     something the recompiled code computed that the Xbox would not have.
 * ========================================================================== */
#include <math.h>
#include <string.h>
extern uint32_t nv2a_gl_flips(void);
extern size_t g_xbox_total_ram;

static void jsrf_snap_write(const char *dir, const char *name, uint32_t va,
                            uint32_t phase, uint32_t flip, uint32_t idx)
{
    char path[1024];
    uint8_t hdr[512];
    uint32_t w[16];
    size_t ram = g_xbox_total_ram ? g_xbox_total_ram : ((size_t)64 << 20);
    const RecompXmm *x[8] = { &g_xmm0, &g_xmm1, &g_xmm2, &g_xmm3,
                              &g_xmm4, &g_xmm5, &g_xmm6, &g_xmm7 };
    FILE *f;
    int i;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[SNAP] cannot write %s\n", path); return; }
    memset(hdr, 0, sizeof hdr);
    memcpy(hdr, "JSRFSNAP", 8);
    w[0] = 1; w[1] = va; w[2] = phase; w[3] = (uint32_t)ram;
    w[4] = g_eax; w[5] = g_ecx; w[6] = g_edx; w[7] = g_ebx;
    w[8] = g_esp; w[9] = g_ebp; w[10] = g_esi; w[11] = g_edi;
    w[12] = g_fs_base; w[13] = (uint32_t)g_fp_top; w[14] = flip; w[15] = idx;
    memcpy(hdr + 8, w, sizeof w);                 /* 8 .. 72   */
    memcpy(hdr + 72, (const void *)g_fp_stack, 64);  /* 72 .. 136 */
    for (i = 0; i < 8; i++) memcpy(hdr + 136 + 16 * i, x[i], 16);  /* .. 264 */
    fwrite(hdr, 1, sizeof hdr, f);
    fflush(f);
    /* Page by page with pwrite: a page the runtime has decommitted cannot be
     * read, and one fwrite of the whole span stops dead at the first such
     * page (the first rudie snapshot came out 37 MB of 64). Unreadable pages
     * are written as zeros and flagged in a bitmap after the RAM image, so
     * the replay can leave them unmapped instead of trusting zeros. */
    {
        int fd = fileno(f);
        static uint8_t zero[4096];
        static uint8_t bitmap[(256u << 20) / 4096 / 8];
        size_t npages = ram / 4096, pg, bad = 0;
        memset(bitmap, 0, sizeof bitmap);
        for (pg = 0; pg < npages; pg++) {
            const uint8_t *src = (const uint8_t *)g_xbox_mem_offset + pg * 4096;
            off_t off = (off_t)sizeof hdr + (off_t)pg * 4096;
            if (pwrite(fd, src, 4096, off) != 4096) {
                (void)pwrite(fd, zero, 4096, off);
                bad++;
            } else if (pg / 8 < sizeof bitmap) {
                bitmap[pg / 8] |= (uint8_t)(1u << (pg & 7));
            }
        }
        (void)pwrite(fd, bitmap, npages / 8, (off_t)sizeof hdr + (off_t)ram);
        if (bad) fprintf(stderr, "[SNAP] %s: %zu unreadable page(s) written as zeros\n", name, bad);
    }
    fclose(f);
}

static void jsrf_pose_census(uint32_t flip, uint32_t idx, uint32_t obj,
                             uint32_t model, uint32_t motion, uint32_t fbits,
                             uint32_t from)
{
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t nb, mats;
    float fr;
    char line[2048];
    int n = 0, i;
    memcpy(&fr, &fbits, 4);
    if (!xbox_guest_span(obj, 0x24u)) return;
    nb = *(const uint32_t *)(m + obj + 0x1c);
    mats = *(const uint32_t *)(m + obj + 0x20);
    fprintf(stderr, "[POSE] flip %u #%u obj=%08X model=%08X motion=%08X frame=%.3f"
            " bones=%u mats=%08X from=%08X", flip, idx, obj, model, motion, fr,
            nb, mats, from);
    if (xbox_guest_span(motion, 0x10u))
        fprintf(stderr, " mhdr=%08X %08X %08X", *(const uint32_t *)(m + motion),
                *(const uint32_t *)(m + motion + 4), *(const uint32_t *)(m + motion + 8));
    fprintf(stderr, "\n");
    if (nb == 0 || nb > 128 || !xbox_guest_span(mats, nb * 64u)) return;
    {
        const float *b0 = (const float *)(m + mats);
        float ux = b0[4], uy = b0[5], uz = b0[6];
        float ul = sqrtf(ux * ux + uy * uy + uz * uz);
        n += snprintf(line + n, sizeof line - n, "[POSE]   lean from bone0 (deg):");
        for (i = 1; i < (int)nb && n < (int)sizeof line - 16; i++) {
            const float *b = (const float *)(m + mats + 64u * (uint32_t)i);
            float vx = b[4], vy = b[5], vz = b[6];
            float vl = sqrtf(vx * vx + vy * vy + vz * vz);
            float c = (ul > 0 && vl > 0) ? (ux * vx + uy * vy + uz * vz) / (ul * vl) : 1.0f;
            if (c > 1) c = 1;
            if (c < -1) c = -1;
            n += snprintf(line + n, sizeof line - n, " %d", (int)lrintf(acosf(c) * 57.29578f));
        }
        fprintf(stderr, "%s\n", line);
        fprintf(stderr, "[POSE]   bone0 at (%.2f %.2f %.2f) up (%.3f %.3f %.3f)"
                " bone1 at (%.2f %.2f %.2f)\n", b0[12], b0[13], b0[14], ux, uy, uz,
                nb > 1 ? b0[16 + 12] : 0.f, nb > 1 ? b0[16 + 13] : 0.f,
                nb > 1 ? b0[16 + 14] : 0.f);
    }
    fflush(stderr);
}

static double jsrf_t0;
__attribute__((constructor)) static void jsrf_t0_init(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    jsrf_t0 = ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* ---- the snapshot trigger, for any wrapped function ------------------------
 *
 * JSRF_SNAP_VA=<va>        which wrapped function to capture (default the
 *                          poser, 0x5F0F0)
 * JSRF_SNAP=<flip>[:<k>]   the k-th matching call at or after that flip, or
 * JSRF_SNAP=@<sec>[:<k>]   ... at or after that many seconds after launch
 * JSRF_SNAP_ARG=<n>=<val>  only calls whose n-th stack argument is <val>
 * JSRF_SNAP_DIR=<dir>      where snap_in.bin / snap_out.bin go            */
static struct {
    int init, have_arg, done;
    uint32_t va, flip, k, argi, argv, seen;
    double sec;
    const char *dir;
} SN;

static double jsrf_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9 - jsrf_t0;
}

static int jsrf_snap_begin(uint32_t va)
{
    uint32_t fl;
    if (!SN.init) {
        const char *v = getenv("JSRF_SNAP_VA"), *s = getenv("JSRF_SNAP");
        const char *a = getenv("JSRF_SNAP_ARG");
        SN.va = v ? (uint32_t)strtoul(v, 0, 0) : 0x0005F0F0u;
        SN.sec = -1; SN.k = 1;
        if (s) {
            char *e;
            if (*s == '@') { SN.sec = strtod(s + 1, &e); SN.flip = 0xFFFFFFFFu; }
            else SN.flip = (uint32_t)strtoul(s, &e, 0);
            if (*e == ':') SN.k = (uint32_t)strtoul(e + 1, 0, 0);
        }
        if (a) {
            char *e;
            SN.argi = (uint32_t)strtoul(a, &e, 0);
            if (*e == '=') { SN.argv = (uint32_t)strtoul(e + 1, 0, 0); SN.have_arg = 1; }
        }
        SN.dir = getenv("JSRF_SNAP_DIR");
        if (!SN.dir) SN.dir = ".";
        SN.init = 1;
    }
    if (SN.done || !SN.flip || va != SN.va) return 0;
    fl = nv2a_gl_flips();
    if (SN.sec >= 0) {
        double now = jsrf_now();
        if (now < SN.sec) return 0;
        SN.flip = fl; SN.sec = -1;
        fprintf(stderr, "[SNAP] armed at flip %u (%.1f s after launch) for sub_%08X call #%u\n",
                fl, now, va, SN.k);
    }
    if (fl < SN.flip) return 0;
    if (SN.have_arg && GARG(SN.argi) != SN.argv) return 0;
    if (++SN.seen != SN.k) return 0;
    fprintf(stderr, "[SNAP] capturing sub_%08X call #%u at flip %u: esp=%08X from=%08X"
            " args %08X %08X %08X %08X %08X\n", va, SN.seen, fl, g_esp, GARG(0),
            GARG(1), GARG(2), GARG(3), GARG(4), GARG(5));
    jsrf_snap_write(SN.dir, "snap_in.bin", va, 0, fl, SN.seen);
    return 1;
}

static void jsrf_snap_end(uint32_t va)
{
    jsrf_snap_write(SN.dir, "snap_out.bin", va, 1, nv2a_gl_flips(), SN.seen);
    SN.done = 1;
    fprintf(stderr, "[SNAP] written: %s/snap_in.bin, snap_out.bin\n", SN.dir);
    fflush(stderr);
}

static void jsrf_cam_counts(void);
/* ---- where the rudies are ---------------------------------------------------
 *
 * JSRF_WHERE=<seconds>: every that many seconds, one line per 20-bone skeleton
 * posed in world space (the pass whose root has an exactly vertical up axis --
 * the other pass is camera space and tilts with the camera), giving its world
 * position. Enough to steer a scripted run towards a character. */
static void jsrf_where(uint32_t fl, uint32_t obj)
{
    static double period = -1, next_at;
    static uint32_t where_flip;
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t nb, mats;
    const float *b0;
    if (period < 0) {
        const char *e = getenv("JSRF_WHERE");
        period = e ? atof(e) : 0;
        next_at = period;
    }
    if (period <= 0) return;
    if (jsrf_now() >= next_at) { where_flip = fl + 1; next_at = jsrf_now() + period; }
    if (fl != where_flip) return;
    if (!xbox_guest_span(obj, 0x24u)) return;
    nb = *(const uint32_t *)(m + obj + 0x1c);
    mats = *(const uint32_t *)(m + obj + 0x20);
    if (nb != 20 || !xbox_guest_span(mats, 64u * 20u)) return;
    b0 = (const float *)(m + mats);
    if (fabsf(b0[5] - 1.0f) > 1e-3f || fabsf(b0[6]) > 1e-3f) return;
    fprintf(stderr, "[WHERE] t=%.1f flip %u obj=%08X at (%.1f %.1f %.1f)\n",
            jsrf_now(), fl, obj, b0[12], b0[13], b0[14]);
}

/* ---- where a skater is posed: JSRF_EVT_LOG=<seconds> ------------------------
 *
 * The character select's preview skaters were drawn into the floor and under
 * the rails they grind. Every that many seconds, for each skeleton posed
 * through sub_00047970 (the usual "pose this skeleton with this motion"):
 * who called sub_00047970 (the return address above its saved ebx), the
 * matrix the skeleton was posed under (the matrix stack's top: translation and
 * up axis -- up exactly vertical means a world-space pass), and the posed
 * bones: bone 0, bone 1, the lowest and the highest bone, in that space. Plus,
 * from sub_00080BD0, each character's own position (+0xCA4). Enough to tell a
 * skater posed low (bones under the matrix origin) from one placed low. */
static double evt_period = -1;
static int evt_on(void)
{
    if (evt_period < 0) {
        const char *e = getenv("JSRF_EVT_LOG");
        evt_period = e ? atof(e) : 0;
    }
    return evt_period > 0;
}
static void jsrf_evt_pose(uint32_t caller, uint32_t obj, uint32_t motion)
{
    static struct { uint32_t obj, caller; double next; } seen[256];
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t nb, mats, top, i, lo = 0, hi = 0;
    const float *mt, *b;
    float ylo = 1e30f, yhi = -1e30f;
    int k, slot = -1;
    double now = jsrf_now();
    if (!xbox_guest_span(obj, 0x24u)) return;
    top = *(const uint32_t *)(m + 0x264C04u);
    top = xbox_guest_span(top, 4) ? *(const uint32_t *)(m + top) : 0;
    mt = xbox_guest_span(top, 64) ? (const float *)(m + top) : NULL;
    /* One line per object and pass kind (world: up exactly vertical). */
    {
        uint32_t kind = (mt && fabsf(mt[5] - 1.0f) < 1e-3f && fabsf(mt[4]) < 1e-3f && fabsf(mt[6]) < 1e-3f) ? 1u : 0u;
        uint32_t key = caller ^ kind;
        for (k = 0; k < 256; k++) {
            if (seen[k].obj == obj && seen[k].caller == key) { slot = k; break; }
            if (!seen[k].obj) { seen[k].obj = obj; seen[k].caller = key; slot = k; break; }
        }
        if (slot < 0) {                    /* full: a new scene's objects -- start over */
            memset(seen, 0, sizeof seen);
            seen[0].obj = obj; seen[0].caller = key; slot = 0;
        }
        if (now < seen[slot].next) return;
        seen[slot].next = now + evt_period;
        nb = *(const uint32_t *)(m + obj + 0x1c);
        mats = *(const uint32_t *)(m + obj + 0x20);
        fprintf(stderr, "[EVT] t=%.2f flip %u obj %08X from %08X %s", now, nv2a_gl_flips(), obj, caller,
                kind ? "world" : "other");
        if (mt) fprintf(stderr, " | matrix at (%.2f %.2f %.2f) up (%.3f %.3f %.3f)",
                        mt[12], mt[13], mt[14], mt[4], mt[5], mt[6]);
        if (xbox_guest_span(motion, 0x10u))
            fprintf(stderr, " | motion %08X root flags %08X", *(const uint32_t *)(m + motion),
                    *(const uint32_t *)(m + motion + 8));
        if (nb == 20 && xbox_guest_span(mats, 64u * 20u)) {
            for (i = 0; i < 20; i++) {
                b = (const float *)(m + mats + 64u * i);
                if (b[13] < ylo) { ylo = b[13]; lo = i; }
                if (b[13] > yhi) { yhi = b[13]; hi = i; }
            }
            b = (const float *)(m + mats);
            fprintf(stderr, " | bone0 (%.2f %.2f %.2f) bone1 (%.2f %.2f %.2f) lowest %u y %.2f highest %u y %.2f",
                    b[12], b[13], b[14], b[16 + 12], b[16 + 13], b[16 + 14], lo, ylo, hi, yhi);
        }
        fprintf(stderr, "\n");
        fflush(stderr);
    }
}
static void jsrf_evt_char(uint32_t self)
{
    static struct { uint32_t obj; double next; } seen[64];
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    const float *p;
    int k, slot = -1;
    double now = jsrf_now();
    if (!xbox_guest_span(self, 0xCB0u)) return;
    for (k = 0; k < 64; k++) {
        if (seen[k].obj == self) { slot = k; break; }
        if (!seen[k].obj) { seen[k].obj = self; slot = k; break; }
    }
    if (slot < 0) { memset(seen, 0, sizeof seen); seen[0].obj = self; slot = 0; }
    if (now < seen[slot].next) return;
    seen[slot].next = now + evt_period;
    p = (const float *)(m + self + 0xCA4u);
    fprintf(stderr, "[EVTCHAR] t=%.2f flip %u char %08X at (%.2f %.2f %.2f)\n", now, nv2a_gl_flips(),
            self, p[0], p[1], p[2]);
    fflush(stderr);
}

/* ---- the poser: census + snapshot ---------------------------------------- */
extern void sub_0005F0F0_gen(void);
void sub_0005F0F0(void)
{
    static int init;
    static uint32_t census_flip, cur_flip = 0xFFFFFFFFu, idx;
    static double census_sec = -1;
    uint32_t fl, from, obj, model, motion, fr;
    int snap;
    if (!init) {
        const char *c = getenv("JSRF_POSE_CENSUS");
        if (c && *c == '@') census_sec = atof(c + 1);
        else census_flip = c ? (uint32_t)strtoul(c, 0, 0) : 0;
        init = 1;
    }
    /* Called through sub_00047970: its caller's return address sits above
     * sub_00047970's saved ebx, at GARG(7). */
    if (evt_on() && GARG(0) == 0x0004798Du) {
        uint32_t caller = GARG(7), o = GARG(1), mo = GARG(3);
        sub_0005F0F0_gen();
        jsrf_evt_pose(caller, o, mo);
        return;
    }
    snap = jsrf_snap_begin(0x0005F0F0u);
    if (!census_flip && census_sec < 0) {
        uint32_t o = GARG(1);
        sub_0005F0F0_gen();
        if (snap) jsrf_snap_end(0x0005F0F0u);
        jsrf_where(nv2a_gl_flips(), o);
        jsrf_cam_counts();
        return;
    }
    fl = nv2a_gl_flips();
    if (census_sec >= 0 && jsrf_now() >= census_sec) {
        census_flip = fl + 1; census_sec = -1;
        fprintf(stderr, "[POSE] census armed for flip %u\n", census_flip);
    }
    if (fl != cur_flip) { cur_flip = fl; idx = 0; }
    idx++;
    from = GARG(0); obj = GARG(1); model = GARG(2); motion = GARG(3); fr = GARG(4);
    sub_0005F0F0_gen();
    if (snap) jsrf_snap_end(0x0005F0F0u);
    if (census_flip && (fl == census_flip || fl == census_flip + 1))
        jsrf_pose_census(fl, idx, obj, model, motion, fr, from);
    jsrf_where(fl, obj);
}

/* ---- the pose sampler: sub_0005E7B0 ----------------------------------------
 *
 * Samples a source motion at a (fractional) frame into a one-key motion --
 * the kind every rudie in a dialogue is posed from. JSRF_SAMPLE_LOG=1 prints
 * each call: the source motion and frame, the floor/ceil the original would
 * take, and the first joints' angles it produced.                         */
static void jsrf_motion_brief(const char *tag, uint32_t mo)
{
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t ch, n, i;
    if (!xbox_guest_span(mo, 8u)) { fprintf(stderr, " %s=%08X", tag, mo); return; }
    ch = *(const uint32_t *)(m + mo + 4);
    n = (*(const uint32_t *)(m + mo) >> 8) & 0xFF;
    fprintf(stderr, " %s=%08X[type %02X nodes %u frames %d]", tag, mo, m[mo],
            n, *(const int16_t *)(m + mo + 2));
    if (!xbox_guest_span(ch, 0x4Cu)) return;
    for (i = 1; i < n && i < 5; i++) {
        uint32_t c = ch + 16u * i, fl = *(const uint32_t *)(m + c);
        uint32_t ap = *(const uint32_t *)(m + c + 8);
        if ((fl & 0x10) && xbox_guest_span(ap, 6u))
            fprintf(stderr, " n%u(%d %d %d)", i, *(const int16_t *)(m + ap),
                    *(const int16_t *)(m + ap + 2), *(const int16_t *)(m + ap + 4));
    }
}


/* ---- where the rudies' folded pose first appears ---------------------------
 * JSRF_FOLD_TRACE=1: in the sampler and the blender, note a destination pose
 * whose joint 1 and joint 3 pitch are both strongly negative (the folded
 * dialogue pose starts n1 x=-6792, n3 x=-10084) where it was not before the
 * call, and print every input with its own joint angles -- the first such
 * line names the computation that produced the fold. */
static int jsrf_node_ang(uint32_t mo, uint32_t node, uint32_t key, int16_t out[3])
{
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t ch, c, fl, ap;
    if (!xbox_guest_span(mo, 8u)) return 0;
    ch = *(const uint32_t *)(m + mo + 4);
    c = ch + 16u * node;
    if (!xbox_guest_span(c, 0xCu)) return 0;
    fl = *(const uint32_t *)(m + c);
    ap = *(const uint32_t *)(m + c + 8);
    if (!(fl & 0x10) || !xbox_guest_span(ap, 6u * key + 6u)) return 0;
    ap += 6u * key;
    out[0] = *(const int16_t *)(m + ap); out[1] = *(const int16_t *)(m + ap + 2);
    out[2] = *(const int16_t *)(m + ap + 4);
    return 1;
}
static int jsrf_is_folded(uint32_t mo)
{
    int16_t a1[3], a3[3];
    if (!jsrf_node_ang(mo, 1, 0, a1) || !jsrf_node_ang(mo, 3, 0, a3)) return 0;
    return a1[0] < -4000 && a3[0] < -8000;
}
static int jsrf_fold_on(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_FOLD_TRACE") ? 1 : 0;
    return on;
}
static void jsrf_fold_report(const char *who, uint32_t dst, const uint32_t *a, int na,
                             int was)
{
    static int shown;
    int i;
    if (shown >= 60) return;
    shown++;
    fprintf(stderr, "[FOLD] %s made dst %08X folded (was %s) at flip %u t=%.2f from=%08X:",
            who, dst, was ? "folded" : "normal", nv2a_gl_flips(), jsrf_now(), a[0]);
    for (i = 1; i < na; i++) fprintf(stderr, " %08X", a[i]);
    fprintf(stderr, "\n");
    for (i = 1; i < na; i++) {
        uint32_t mo = a[i];
        int16_t q[3];
        uint32_t n;
        if (!xbox_guest_span(mo, 4u)) continue;
        if ((*(const uint32_t *)((const uint8_t *)g_xbox_mem_offset + mo) & 0xFF) != 0x11
         && (*(const uint32_t *)((const uint8_t *)g_xbox_mem_offset + mo) & 0xFF) != 0x15) continue;
        fprintf(stderr, "[FOLD]   arg%d", i);
        jsrf_motion_brief("", mo);
        fprintf(stderr, " folded=%d", jsrf_is_folded(mo));
        for (n = 5; n < 8; n++)
            if (jsrf_node_ang(mo, n, 0, q)) fprintf(stderr, " n%u(%d %d %d)", n, q[0], q[1], q[2]);
        fprintf(stderr, "\n");
    }
    fflush(stderr);
}
extern void sub_0005E7B0_gen(void);
void sub_0005E7B0(void)
{
    /* JSRF_SAMPLE_LOG=1 or =@<sec> (from that many seconds on);
     * JSRF_SAMPLE_DST=<lo>:<hi> keeps only samples into that address range. */
    static int on = -1, shown;
    static double from_sec;
    static uint32_t dlo, dhi = 0xFFFFFFFFu;
    uint32_t a[6], i;
    float fr;
    int snap = jsrf_snap_begin(0x0005E7B0u);
    if (on < 0) {
        const char *e = getenv("JSRF_SAMPLE_LOG"), *d = getenv("JSRF_SAMPLE_DST");
        on = e ? 1 : 0;
        from_sec = (e && *e == '@') ? atof(e + 1) : 0;
        if (d) { char *x; dlo = (uint32_t)strtoul(d, &x, 0); if (*x == ':') dhi = (uint32_t)strtoul(x + 1, 0, 0); }
    }
    for (i = 0; i < 6; i++) a[i] = GARG(i);
    { int was = jsrf_fold_on() ? jsrf_is_folded(a[2]) : 0;
      sub_0005E7B0_gen();
      if (jsrf_fold_on() && !was && jsrf_is_folded(a[2]))
          jsrf_fold_report("sample(sub_0005E7B0)", a[2], a, 6, was); }
    if (snap) jsrf_snap_end(0x0005E7B0u);
    if (on && shown < 600 && a[2] >= dlo && a[2] <= dhi
        && (from_sec <= 0 || jsrf_now() >= from_sec)) {
        shown++;
        memcpy(&fr, &a[5], 4);
        fprintf(stderr, "[SAMPLE] flip %u t=%.1f from=%08X a1=%08X a3=%08X frame=%.4f"
                " (floor %.0f ceil %.0f)", nv2a_gl_flips(), jsrf_now(), a[0], a[1],
                a[3], fr, floor(fr), ceil(fr));
        jsrf_motion_brief("src", a[4]);
        jsrf_motion_brief("dst", a[2]);
        fprintf(stderr, "\n");
        fflush(stderr);
    }
}

/* ---- the motion blender: sub_0005EC20(tree, dst, ?, motionA, frameA,
 * motionB, frameB, weight) -------------------------------------------------
 * Writes the pose a rudie is actually drawn with (the store watch on Corn's
 * pose buffer names sub_0005E480, called from here, as its only steady
 * writer). JSRF_BLEND_LOG=@<sec> with JSRF_SAMPLE_DST=<lo>:<hi> prints each
 * call into that range: both motions, both frames, the weight, and the
 * first joints it produced. */
extern void sub_0005EC20_gen(void);
void sub_0005EC20(void)
{
    static int on = -1, shown;
    static double from_sec;
    static uint32_t dlo, dhi = 0xFFFFFFFFu;
    uint32_t a[9], i;
    int snap = jsrf_snap_begin(0x0005EC20u);
    if (on < 0) {
        const char *e = getenv("JSRF_BLEND_LOG"), *d = getenv("JSRF_SAMPLE_DST");
        on = e ? 1 : 0;
        from_sec = (e && *e == '@') ? atof(e + 1) : 0;
        if (d) { char *x; dlo = (uint32_t)strtoul(d, &x, 0); if (*x == ':') dhi = (uint32_t)strtoul(x + 1, 0, 0); }
    }
    for (i = 0; i < 9; i++) a[i] = GARG(i);
    { int was = jsrf_fold_on() ? jsrf_is_folded(a[2]) : 0;
      sub_0005EC20_gen();
      if (jsrf_fold_on() && !was && jsrf_is_folded(a[2]))
          jsrf_fold_report("blend(sub_0005EC20)", a[2], a, 9, was); }
    if (snap) jsrf_snap_end(0x0005EC20u);
    if (on && shown < 400 && a[2] >= dlo && a[2] <= dhi
        && (from_sec <= 0 || jsrf_now() >= from_sec)) {
        float fa, fb, w;
        shown++;
        memcpy(&fa, &a[5], 4); memcpy(&fb, &a[7], 4); memcpy(&w, &a[8], 4);
        fprintf(stderr, "[BLEND] flip %u t=%.1f from=%08X tree=%08X a3=%08X frameA=%.4f"
                " frameB=%.4f w=%.4f", nv2a_gl_flips(), jsrf_now(), a[0], a[1], a[3],
                fa, fb, w);
        jsrf_motion_brief("A", a[4]);
        jsrf_motion_brief("B", a[6]);
        jsrf_motion_brief("dst", a[2]);
        fprintf(stderr, "\n");
        fflush(stderr);
    }
}

/* ---- DirectSound: a voice-done notification for a voice nobody owns ---------
 *
 * sub_001A200D is the APU interrupt handler's per-voice step: it looks the
 * hardware voice up in DirectSound's owner table (dsound+0x2C4, 256 entries)
 * and, if that voice is still on its list, retires it (sub_001A2E2E). It
 * never checks the table entry for NULL -- on the console a notification
 * only ever arrives for a voice that is playing, so the entry is always set.
 *
 * Here one arrives for hardware voice 0 while no DirectSound voice owns it.
 * With a NULL entry the handler reads the "voice" at address 0; the
 * console's page 0 is unmapped and that would fault, ours reads zeros, so
 * the checks pass and sub_001A2E2E retires a voice at address 0. Its list
 * link reads as NULL, CONTAINING_RECORD turns that into 0xFFFFFFB4, and the
 * next load lands at guest 0xFFFFFFBE: "[CRASH] signal 10 ... fault
 * addr=0x3FFFFFFBE in sub_001A2E2E" -- the black screen on New Game (23 Sep,
 * a player's run and 1 of 2 reproductions with those settings).
 *
 * There is nothing to retire when nobody owns the voice, so the notification
 * is dropped. Why the voice processor reports voice 0 at all is an APU
 * emulation question and is logged so it can be followed up. */
extern void sub_001A200D_gen(void);
void sub_001A200D(void)
{
    /* Only a NULL entry is caught. Owners live wherever DirectSound put them
     * -- in practice the contiguous window at 0x80000000 -- so anything that
     * is not page 0 is left to the original code, exactly as before. (The
     * first version of this guard also rejected pointers above 64 MB, which
     * threw away every legitimate notification and stalled the audio thread:
     * 23 Sep, run g2.) The address is computed exactly as the original does,
     * so this read is no riskier than the one it guards. */
    static unsigned drops;
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t hw = GARG(1);
    uint32_t owner = *(const uint32_t *)(m + (uint32_t)(g_ecx + 0x2C4u + hw * 4u));
    if (owner < XBOX_GUEST_LOW) {
        unsigned n = ++drops;
        if (n <= 8 || (n & (n - 1)) == 0) {
            fprintf(stderr, "[DSOUND] voice-done notification for hardware voice %u,"
                    " which no DirectSound voice owns (entry %08X) -- dropped (%u so far)\n",
                    hw, owner, n);
            fflush(stderr);
        }
        g_esp += 8;          /* ret 4: return address and the one argument */
        return;
    }
    sub_001A200D_gen();
}


/* ---- talk events: which one starts, when, and from where --------------------
 *
 * sub_00038460 is the event manager's "start talk event N" (virtual, slot 8
 * of the table at 0x1EC068; thiscall, the event number as its one argument;
 * it records N at +0x1578 and the loader state machine at sub_00038890 then
 * reads TE<N>.bin). JSRF_TALK_LOG=1 prints every call with its return
 * address, so the code that decided to start a talk can be found. Added
 * 23 Sep: Gum's talk (TE002) starts the moment Corn's ends, with Beat still
 * 570 units away from her. */
extern void sub_00038460_gen(void);
void sub_00038460(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_TALK_LOG") != NULL;
    if (on) {
        const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
        uint32_t cur = xbox_guest_span(g_ecx, 0x157Cu)
                     ? *(const uint32_t *)(m + g_ecx + 0x1578u) : 0xFFFFFFFFu;
        fprintf(stderr, "[TALK] t=%.1f flip %u: start talk event %u (was %u) this=%08X"
                " from %08X  stack %08X %08X %08X %08X %08X %08X\n",
                jsrf_now(), nv2a_gl_flips(), GARG(1), cur, g_ecx, GARG(0),
                GARG(2), GARG(3), GARG(4), GARG(5), GARG(6), GARG(8));
        fflush(stderr);
    }
    sub_00038460_gen();
}


/* ---- the event manager's command and query API ------------------------------
 *
 * sub_000256A0(cmd, arg) runs command <cmd> (table 0x1EC068, 33 entries; 8 is
 * "start talk event <arg>") on the event manager, and sub_000256C0(cmd, arg)
 * asks it question <cmd> (table 0x1EC178). The tutorial is plain code calling
 * these -- 52 command and 84 query call sites -- so logging them gives the
 * tutorial's script as it actually runs. JSRF_TALK_LOG=1 prints each
 * (call site, cmd, arg, result) the first time and whenever the result
 * changes: queries are polled every frame. */
static int ev_log_on(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_TALK_LOG") != NULL;
    return on;
}
static int ev_changed(uint32_t from, uint32_t cmd, uint32_t arg, uint32_t res)
{
    static struct { uint32_t from, cmd, arg, res; int used; } t[512];
    uint32_t h = (from * 2654435761u ^ cmd * 40503u ^ arg * 97u) & 511u;
    int i;
    for (i = 0; i < 512; i++) {
        uint32_t k = (h + (uint32_t)i) & 511u;
        if (!t[k].used) {
            t[k].used = 1; t[k].from = from; t[k].cmd = cmd; t[k].arg = arg; t[k].res = res;
            return 1;
        }
        if (t[k].from == from && t[k].cmd == cmd && t[k].arg == arg) {
            if (t[k].res == res) return 0;
            t[k].res = res;
            return 1;
        }
    }
    return 1;
}
extern void sub_000256A0_gen(void);
void sub_000256A0(void)
{
    uint32_t from = GARG(0), cmd = GARG(1), arg = GARG(2);
    sub_000256A0_gen();
    if (cmd == 0x19u && grfi_watch_on())
        fprintf(stderr, "[GRFIW] t=%.2f action 25 start arg %u -> %u from %08X\n",
                jsrf_now(), arg, g_eax, from);
    if (ev_log_on() && ev_changed(from, cmd | 0x80000000u, arg, g_eax)) {
        fprintf(stderr, "[EVCMD] t=%.2f flip %u cmd %u arg %u (0x%X) -> %u from %08X\n",
                jsrf_now(), nv2a_gl_flips(), cmd, arg, arg, g_eax, from);
        fflush(stderr);
    }
}
extern void sub_000256C0_gen(void);
void sub_000256C0(void)
{
    uint32_t from = GARG(0), cmd = GARG(1), arg = GARG(2);
    sub_000256C0_gen();
    if (cmd == 0x19u && grfi_watch_on()) {
        static uint32_t last = 0xFFFFFFFFu;
        if (g_eax != last) {
            last = g_eax;
            fprintf(stderr, "[GRFIW] t=%.2f query 25 arg %u -> %u from %08X\n",
                    jsrf_now(), arg, g_eax, from);
        }
    }
    if (ev_log_on() && ev_changed(from, cmd, arg, g_eax)) {
        fprintf(stderr, "[EVQRY] t=%.2f flip %u query %u arg %u (0x%X) -> %u from %08X\n",
                jsrf_now(), nv2a_gl_flips(), cmd, arg, arg, g_eax, from);
        fflush(stderr);
    }
}


/* ---- the stage script runner ------------------------------------------------
 *
 * sub_0005B3F0 (thiscall) walks the stage's script: header at this+0x1040,
 * entries at header+0x174 (0x54 bytes each), count at header+0x178, current
 * index at this+0x2B0. An entry runs only if its flag conditions hold
 * (entry[0] -> list, entry[1] = count; sub_00039B50 checks one flag), and
 * entry[4] is its opcode; 0x7E..0xEF are "blocking" and handed back to the
 * caller, the rest go to sub_000585E0 (which issues event commands).
 * JSRF_TALK_LOG=1 dumps the whole script once and logs every index change. */
extern void sub_0005B3F0_gen(void);
void sub_0005B3F0(void)
{
    static uint32_t dumped_hdr;
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t self = g_ecx, hdr = 0, before = 0, after;
    int on = ev_log_on() && xbox_guest_span(self, 0x1044u);
    if (on) {
        hdr = *(const uint32_t *)(m + self + 0x1040u);
        before = *(const uint32_t *)(m + self + 0x2B0u);
        if (xbox_guest_span(hdr, 0x17Cu) && hdr != dumped_hdr) {
            uint32_t ents = *(const uint32_t *)(m + hdr + 0x174u);
            uint32_t n = *(const uint32_t *)(m + hdr + 0x178u), i, k;
            dumped_hdr = hdr;
            fprintf(stderr, "[SCRIPT] t=%.2f runner %08X header %08X: %u entries at %08X\n",
                    jsrf_now(), self, hdr, n, ents);
            for (i = 0; i < n && i < 512 && xbox_guest_span(ents, (i + 1) * 0x54u); i++) {
                const uint32_t *e = (const uint32_t *)(m + ents + i * 0x54u);
                char line[512]; int len = 0;
                len += snprintf(line + len, sizeof line - len, "[SCRIPT]   #%-3u op %3u (0x%02X)", i, e[4], e[4]);
                for (k = 0; k < 21; k++)
                    len += snprintf(line + len, sizeof line - len, " %08X", e[k]);
                if (e[1] && e[1] < 16 && xbox_guest_span(e[0], e[1] * 4u)) {
                    len += snprintf(line + len, sizeof line - len, "  conds:");
                    for (k = 0; k < e[1]; k++)
                        len += snprintf(line + len, sizeof line - len, " %08X",
                                        *(const uint32_t *)(m + e[0] + k * 4u));
                }
                fprintf(stderr, "%s\n", line);
            }
            fflush(stderr);
        }
    }
    sub_0005B3F0_gen();
    if (on) {
        after = *(const uint32_t *)(m + self + 0x2B0u);
        if (after != before) {
            fprintf(stderr, "[SCRIPT] t=%.2f flip %u index %u -> %u, returned %d\n",
                    jsrf_now(), nv2a_gl_flips(), before, after, (int32_t)g_eax);
            fflush(stderr);
        }
    }
}


/* ---- story flags and the triggers that read them ------------------------------
 *
 * The flag manager (object at 0x1EFFB0) keeps four banks of 512 bits at
 * +0x6A14, +0x18, +0x58, +0x98. A condition word is bank | index << 3 |
 * value << 19; sub_00039B50 tests one, sub_00039BE0 sets one. The event
 * triggers are entries of 0x54 bytes run every frame by sub_000585E0(list,
 * index): if all of the entry's conditions hold and the event manager is
 * idle, its opcode becomes an event command. JSRF_TALK_LOG=1 logs every flag
 * that changes (with the code that changed it) and every trigger that fires. */
static uint32_t jsrf_flag_word(uint32_t fm, uint32_t cond, uint32_t *addr, uint32_t *bit)
{
    static const uint32_t bank_off[4] = { 0x6A14u, 0x18u, 0x58u, 0x98u };
    uint32_t bank = cond & 7u, idx = (cond >> 3) & 0xFFFFu;
    if (bank > 3 || idx >= 0x200u
        || !xbox_guest_span(fm + bank_off[bank] + (idx >> 5) * 4u, 4)) return 0;
    *addr = fm + bank_off[bank] + (idx >> 5) * 4u;
    *bit = idx & 31u;
    return 1;
}
extern void sub_00039BE0_gen(void);
void sub_00039BE0(void)
{
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t fm = g_ecx, cond = GARG(1), from = GARG(0), a = 0, b = 0, was = 0, now;
    int ok = ev_log_on() && fm >= XBOX_GUEST_LOW && jsrf_flag_word(fm, cond, &a, &b);
    if (ok) was = (*(const uint32_t *)(m + a) >> b) & 1u;
    sub_00039BE0_gen();
    if (ok) {
        now = (*(const uint32_t *)(m + a) >> b) & 1u;
        if (now != was) {
            fprintf(stderr, "[FLAG] t=%.2f flip %u bank %u flag %u := %u (cond %08X) from %08X\n",
                    jsrf_now(), nv2a_gl_flips(), cond & 7u, (cond >> 3) & 0xFFFFu, now, cond, from);
            fflush(stderr);
        }
    }
}
extern void sub_000585E0_gen(void);
void sub_000585E0(void)
{
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t self = g_ecx, list = GARG(1), idx = GARG(2), busy0 = 0, busy1;
    int on = ev_log_on() && xbox_guest_span(self, 0x23Cu);
    if (on) busy0 = *(const uint32_t *)(m + self + 0x238u);
    /* Every entry whose conditions have just become true -- whatever its
     * opcode, not only the ones that issue an event command. */
    if (on && xbox_guest_span(list, (idx + 1) * 0x54u)) {
        static struct { uint32_t list, idx; int held; } seen[1024];
        const uint32_t *e = (const uint32_t *)(m + list + idx * 0x54u);
        uint32_t k, a, b, h, ok = 1;
        for (k = 0; k < e[1] && k < 16; k++) {
            uint32_t c;
            if (!xbox_guest_span(e[0], (k + 1) * 4u)) { ok = 0; break; }
            c = *(const uint32_t *)(m + e[0] + k * 4u);
            if (!jsrf_flag_word(0x1EFFB0u, c, &a, &b)) { ok = 0; break; }
            if (((*(const uint32_t *)(m + a) >> b) & 1u) != ((c >> 19) & 1u)) { ok = 0; break; }
        }
        h = (list * 2654435761u ^ idx * 97u) & 1023u;
        for (k = 0; k < 1024; k++) {
            uint32_t j = (h + k) & 1023u;
            if (!seen[j].list) { seen[j].list = list; seen[j].idx = idx; seen[j].held = 0; h = j; break; }
            if (seen[j].list == list && seen[j].idx == idx) { h = j; break; }
        }
        if (ok && !seen[h].held) {
            char line[640]; int len = 0;
            len += snprintf(line + len, sizeof line - len,
                            "[ENTRY] t=%.2f flip %u list %08X #%u op %u (0x%X) args %08X %08X %08X %08X %08X %08X; conds",
                            jsrf_now(), nv2a_gl_flips(), list, idx, e[4], e[4], e[5], e[6], e[7], e[8], e[9], e[10]);
            for (k = 0; k < e[1] && k < 12; k++) {
                uint32_t c = *(const uint32_t *)(m + e[0] + k * 4u);
                len += snprintf(line + len, sizeof line - len, " [b%u f%u =%u]",
                                c & 7u, (c >> 3) & 0xFFFFu, (c >> 19) & 1u);
            }
            len += snprintf(line + len, sizeof line - len, "; sets");
            for (k = 0; k < e[3] && k < 12 && xbox_guest_span(e[2], (k + 1) * 4u); k++) {
                uint32_t c = *(const uint32_t *)(m + e[2] + k * 4u);
                len += snprintf(line + len, sizeof line - len, " [b%u f%u =%u]",
                                c & 7u, (c >> 3) & 0xFFFFu, (c >> 19) & 1u);
            }
            fprintf(stderr, "%s\n", line);
            fflush(stderr);
        }
        seen[h].held = (int)ok;
    }
    sub_000585E0_gen();
    if (!on) return;
    busy1 = *(const uint32_t *)(m + self + 0x238u);
    if (!busy0 && busy1 && xbox_guest_span(list, (idx + 1) * 0x54u)) {
        const uint32_t *e = (const uint32_t *)(m + list + idx * 0x54u);
        char line[640]; int len = 0; uint32_t k;
        len += snprintf(line + len, sizeof line - len,
                        "[TRIGGER] t=%.2f flip %u list %08X entry #%u op %u (0x%X) arg %u (0x%X) fired; conds",
                        jsrf_now(), nv2a_gl_flips(), list, idx, e[4], e[4], e[5], e[5]);
        for (k = 0; k < e[1] && k < 12 && xbox_guest_span(e[0], (k + 1) * 4u); k++) {
            uint32_t c = *(const uint32_t *)(m + e[0] + k * 4u);
            len += snprintf(line + len, sizeof line - len, " [b%u f%u =%u]",
                            c & 7u, (c >> 3) & 0xFFFFu, (c >> 19) & 1u);
        }
        len += snprintf(line + len, sizeof line - len, "; sets");
        for (k = 0; k < e[3] && k < 12 && xbox_guest_span(e[2], (k + 1) * 4u); k++) {
            uint32_t c = *(const uint32_t *)(m + e[2] + k * 4u);
            len += snprintf(line + len, sizeof line - len, " [b%u f%u =%u]",
                            c & 7u, (c >> 3) & 0xFFFFu, (c >> 19) & 1u);
        }
        fprintf(stderr, "%s\n", line);
        fflush(stderr);
    }
}


/* ---- the player's talk trigger ----------------------------------------------
 *
 * sub_00080BD0 is a character's per-frame update (this = the character; its
 * position is the vec3 at +0xCA4). When +0x308 is set it looks up the talk
 * point +0x2F8 in the event-scene registry (0x20C750) and opens the talk --
 * the "get close to her and pull the Right Trigger" path. JSRF_TALK_LOG=1
 * logs every change of those fields, per character, with the position. */
extern void sub_00080BD0_gen(void);
static void rider_seen(uint32_t self);   /* the rider reader, further down */
void sub_00080BD0(void)
{
    static struct { uint32_t obj, f308, f2f8, f2dc, f2e0; } seen[16];
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t self = g_ecx;
    sub_00080BD0_gen();
    rider_seen(self);
    if (evt_on()) jsrf_evt_char(self);
    if (ev_log_on() && xbox_guest_span(self, 0xCB0u)) {
        uint32_t f308 = *(const uint32_t *)(m + self + 0x308u);
        uint32_t f2f8 = *(const uint32_t *)(m + self + 0x2F8u);
        uint32_t f2dc = *(const uint32_t *)(m + self + 0x2DCu);
        uint32_t f2e0 = *(const uint32_t *)(m + self + 0x2E0u);
        const float *pos = (const float *)(m + self + 0xCA4u);
        int i, slot = -1;
        for (i = 0; i < 16; i++) {
            if (seen[i].obj == self) { slot = i; break; }
            if (!seen[i].obj) { seen[i].obj = self; seen[i].f308 = ~f308; slot = i; break; }
        }
        if (slot >= 0 && (seen[slot].f308 != f308 || seen[slot].f2f8 != f2f8
                          || seen[slot].f2dc != f2dc || seen[slot].f2e0 != f2e0)) {
            fprintf(stderr, "[TALKPT] t=%.2f flip %u char %08X at (%.1f %.1f %.1f): +308=%08X +2F8=%08X +2DC=%08X +2E0=%08X\n",
                    jsrf_now(), nv2a_gl_flips(), self, pos[0], pos[1], pos[2], f308, f2f8, f2dc, f2e0);
            fflush(stderr);
            seen[slot].f308 = f308; seen[slot].f2f8 = f2f8;
            seen[slot].f2dc = f2dc; seen[slot].f2e0 = f2e0;
        }
    }
}


/* ---- who opens a talk ------------------------------------------------------
 * sub_0006D9A0 constructs the talk display (class 0x1CC5D0; args: owner,
 * 0x1DDE, 0x10, talk id, camera shot, scene position, ...). sub_00052780 is
 * the stage script's talk op, which also moves the player to the scene. */
extern void sub_0006D9A0_gen(void);
void sub_0006D9A0(void)
{
    if (ev_log_on()) {
        fprintf(stderr, "[TALKOPEN] t=%.2f flip %u display %08X from %08X args %08X %08X %08X talk=%d shot=%d %08X %08X\n",
                jsrf_now(), nv2a_gl_flips(), g_ecx, GARG(0), GARG(1), GARG(2), GARG(3),
                (int32_t)GARG(4), (int32_t)GARG(5), GARG(6), GARG(7));
        fflush(stderr);
    }
    sub_0006D9A0_gen();
}
extern void sub_00052780_gen(void);
void sub_00052780(void)
{
    if (ev_log_on()) {
        fprintf(stderr, "[TALKOP] t=%.2f flip %u script talk op, this=%08X from %08X\n",
                jsrf_now(), nv2a_gl_flips(), g_ecx, GARG(0));
        fflush(stderr);
    }
    sub_00052780_gen();
}


/* ---- the stage's blocking-entry list ------------------------------------------
 * sub_00057DE0 (thiscall, the event object) scans header+0x18C (count at
 * +0x190, 0x54-byte entries): the first entry whose flag conditions hold and
 * whose op is 0xE2..0xF9 is returned and becomes a mode (0xE7 = open a talk).
 * Only op 0xF6 also asks the player (message 0x1AF). JSRF_TALK_LOG=1 dumps
 * the list and the trigger list (header+0x17C / +0x180) once, and logs every
 * entry this returns. */
static void jsrf_dump_entries(const char *what, uint32_t ents, uint32_t n)
{
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t i, k;
    fprintf(stderr, "[LIST] %s: %u entries at %08X\n", what, n, ents);
    for (i = 0; i < n && i < 256 && xbox_guest_span(ents, (i + 1) * 0x54u); i++) {
        const uint32_t *e = (const uint32_t *)(m + ents + i * 0x54u);
        char line[768]; int len = 0;
        len += snprintf(line + len, sizeof line - len, "[LIST]   %s #%-3u op 0x%02X args %08X %08X %08X %08X %08X %08X; conds",
                        what, i, e[4], e[5], e[6], e[7], e[8], e[9], e[10]);
        for (k = 0; k < e[1] && k < 12 && xbox_guest_span(e[0], (k + 1) * 4u); k++) {
            uint32_t c = *(const uint32_t *)(m + e[0] + k * 4u);
            len += snprintf(line + len, sizeof line - len, " [b%u f%u =%u]", c & 7u, (c >> 3) & 0xFFFFu, (c >> 19) & 1u);
        }
        len += snprintf(line + len, sizeof line - len, "; sets");
        for (k = 0; k < e[3] && k < 12 && xbox_guest_span(e[2], (k + 1) * 4u); k++) {
            uint32_t c = *(const uint32_t *)(m + e[2] + k * 4u);
            len += snprintf(line + len, sizeof line - len, " [b%u f%u =%u]", c & 7u, (c >> 3) & 0xFFFFu, (c >> 19) & 1u);
        }
        fprintf(stderr, "%s\n", line);
    }
    fflush(stderr);
}
extern void sub_00057DE0_gen(void);
void sub_00057DE0(void)
{
    static uint32_t dumped;
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t self = g_ecx, hdr = 0;
    int on = ev_log_on() && xbox_guest_span(self, 0x1044u);
    if (on) {
        hdr = *(const uint32_t *)(m + self + 0x1040u);
        if (xbox_guest_span(hdr, 0x194u) && hdr != dumped) {
            dumped = hdr;
            jsrf_dump_entries("blocking", *(const uint32_t *)(m + hdr + 0x18Cu), *(const uint32_t *)(m + hdr + 0x190u));
            jsrf_dump_entries("trigger", *(const uint32_t *)(m + hdr + 0x17Cu), *(const uint32_t *)(m + hdr + 0x180u));
        }
    }
    sub_00057DE0_gen();
    if (on && (int32_t)g_eax >= 0) {
        uint32_t ents = *(const uint32_t *)(m + hdr + 0x18Cu);
        uint32_t cur = *(const uint32_t *)(m + self + 0xFB8u);
        fprintf(stderr, "[BLOCK] t=%.2f flip %u returned op 0x%02X, entry #%d\n",
                jsrf_now(), nv2a_gl_flips(), g_eax,
                (cur >= ents && ents) ? (int)((cur - ents) / 0x54u) : -1);
        fflush(stderr);
    }
}


/* ---- the zone test ----------------------------------------------------------
 * sub_0004A6F0(point, zone) -> 1 if the point is on the inner side of all six
 * planes of the zone (6 plane points at zone+0x00, 6 normals at zone+0x48):
 * dot(plane_point - point, normal) must not be below 0 (a NaN counts as
 * inside, on the console too). The event-scene registry uses it to decide
 * that a character has walked into a talk zone. JSRF_TALK_LOG=1 logs the
 * first 24 "inside" answers and a few "outside" ones, with the numbers. */
extern void sub_0004A6F0_gen(void);
void sub_0004A6F0(void)
{
    static unsigned n_in, n_out;
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t pt = GARG(1), zone = GARG(2), from = GARG(0);
    sub_0004A6F0_gen();
    /* Only the event-scene registry's calls (sub_0006C6E0), and only once the
     * stage is running: the title's own zone checks would use up the budget. */
    if (ev_log_on() && from >= 0x0006C6E0u && from < 0x0006C840u && jsrf_now() > 60.0
        && xbox_guest_span(pt, 3 * sizeof(float)) && xbox_guest_span(zone, 0x90u)
        && ((g_eax && n_in < 24) || (!g_eax && n_out < 12))) {
        const float *p = (const float *)(m + pt), *z = (const float *)(m + zone);
        char line[640]; int len = 0, i;
        if (g_eax) n_in++; else n_out++;
        len += snprintf(line + len, sizeof line - len,
                        "[ZONE] t=%.2f %s from %08X point %08X (%.1f %.1f %.1f) zone %08X dots",
                        jsrf_now(), g_eax ? "INSIDE" : "outside", from, pt, p[0], p[1], p[2], zone);
        for (i = 0; i < 6; i++) {
            const float *q = z + 3 * i, *nv = z + 18 + 3 * i;
            float d = (q[0] - p[0]) * nv[0] + (q[1] - p[1]) * nv[1] + (q[2] - p[2]) * nv[2];
            len += snprintf(line + len, sizeof line - len, " %.1f", d);
        }
        len += snprintf(line + len, sizeof line - len, "  p0 (%.1f %.1f %.1f) n0 (%.2f %.2f %.2f)",
                        z[0], z[1], z[2], z[18], z[19], z[20]);
        {   /* which registration, which probe */
            uint32_t reg = (from == 0x0006C769u || from == 0x0006C7E2u) ? zone - 0xE0u : zone - 0x50u;
            const uint32_t *r = (const uint32_t *)(m + reg);
            const uint32_t *pr = (const uint32_t *)(m + pt);
            len += snprintf(line + len, sizeof line - len,
                            "  reg %08X id=%u task=%u param=%u type=%u shot=%d | probe idx=%d +24=%u +28=%u +2C=%u +30=%u",
                            reg, r[0x178 / 4], r[0x17C / 4], r[0x184 / 4], r[8 / 4], (int32_t)r[0xC / 4],
                            (int32_t)pr[0xC / 4], pr[0x24 / 4], pr[0x28 / 4], pr[0x2C / 4], pr[0x30 / 4]);
        }
        fprintf(stderr, "%s\n", line);
        fflush(stderr);
    }
}


/* ---- "has character <a> walked into the zone of scene <b>?" --------------------
 * sub_0006C680(a, b), thiscall on the event-scene registry (0x20C750): true
 * if a registration with +0x17C == b has +0x180 == a + 1 (the registry's
 * per-frame update, sub_0006C6E0, sets +0x180 to the index + 1 of a probe it
 * finds inside the scene's zone). Trigger op 0x04 uses it: Gum's lesson
 * waits on (0, 1) -- the player inside scene 1's zone. JSRF_TALK_LOG=1 logs
 * every true answer and the first false ones, with every registration. */
extern void sub_0006C680_gen(void);
void sub_0006C680(void)
{
    static unsigned n_false;
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t self = g_ecx, a = GARG(1), b = GARG(2), from = GARG(0);
    sub_0006C680_gen();
    if (ev_log_on() && xbox_guest_span(self, 8u) && (g_eax || n_false < 4)) {
        uint32_t reg = *(const uint32_t *)(m + self + 4u);
        int k = 0;
        if (!g_eax) n_false++;
        fprintf(stderr, "[INZONE] t=%.2f flip %u (%u, %u) -> %u from %08X; regs:", jsrf_now(),
                nv2a_gl_flips(), a, b, g_eax, from);
        while (xbox_guest_span(reg, 0x190u) && k++ < 16) {
            const uint32_t *r = (const uint32_t *)(m + reg);
            fprintf(stderr, " [%08X id=%u task=%u in=%u]", reg, r[0x178 / 4], r[0x17C / 4], r[0x180 / 4]);
            reg = r[0x18C / 4];
        }
        fprintf(stderr, "\n");
        fflush(stderr);
    }
}


/* ---- graffiti spots ---------------------------------------------------------
 * sub_0003FEC0 is a graffiti spot's per-frame update (ecx = the spot; a
 * switch on +0x60). JSRF_SPOT_LOG=1: each spot the first time it updates --
 * its id (+0x58), state, the player's position then, and the floats of its
 * first 0xC0 bytes, to find where spots are -- and every change of state. */
/* A spot's descriptor: the graffiti manager at 0x2314B0 keeps them in a hash
 * table at +8 (bucket id & 0xFF, chained through +0x104, matched on +0x9C).
 * Its +0xA4 holds 3 bits per part (+0x98 parts): the design sprayed there, 7
 * for none; +0xA8 the same for the design being replaced; +0xA0 is set while
 * some part is still 7. sub_0003F9E0 draws the spot's graffiti mesh (+0x90)
 * from these, the arrows while +0xA0 is set. */
static uint32_t spot_desc(const uint8_t *m, uint32_t id)
{
    uint32_t e = *(const uint32_t *)(m + 0x2314B8u + (id & 0xFFu) * 4u);
    int guard = 0;
    while (xbox_guest_span(e, 0x110u) && guard++ < 256) {
        if (*(const uint32_t *)(m + e + 0x9C) == id) return e;
        e = *(const uint32_t *)(m + e + 0x104);
    }
    return 0;
}
extern void sub_0003FEC0_gen(void);
void sub_0003FEC0(void)
{
    static int on = -1, nseen;
    static uint32_t seen[128], st[128], d4c[128], d50[128];
    static uint32_t da0[128], da4[128], da8[128], de4[128];
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t spot = g_ecx;
    int k = -1, i;
    if (on < 0) on = getenv("JSRF_SPOT_LOG") != NULL;
    if (on && xbox_guest_span(spot, 0x100u)) {
        const uint32_t *w = (const uint32_t *)(m + spot);
        for (i = 0; i < nseen; i++) if (seen[i] == spot) { k = i; break; }
        if (k < 0 && nseen < 128) {
            k = nseen++; seen[k] = spot; st[k] = w[0x60 / 4];
            d4c[k] = w[0x4C / 4]; d50[k] = w[0x50 / 4];
            fprintf(stderr, "[SPOT] t=%.1f new %08X id %08X state %u player (%.1f %.1f %.1f) |",
                    pad_now(), spot, w[0x58 / 4], w[0x60 / 4],
                    s_player_pos[0], s_player_pos[1], s_player_pos[2]);
            for (i = 0; i < 0xC0 / 4; i++) {
                float f; memcpy(&f, &w[i], 4);
                if (w[i] && f == f && fabsf(f) > 1e-3f && fabsf(f) < 1e5f)
                    fprintf(stderr, " %02X=%.2f", i * 4, f);
                else if (w[i])
                    fprintf(stderr, " %02X:%08X", i * 4, w[i]);
            }
            fprintf(stderr, "\n");
            /* +0x54: its 0xB8-byte record (the stride the update walks). */
            { uint32_t rec = w[0x54 / 4];
              if (xbox_guest_span(rec, 0xB8u)) {
                  const uint32_t *r = (const uint32_t *)(m + rec);
                  fprintf(stderr, "[SPOT]   record %08X:", rec);
                  for (i = 0; i < 0xB8 / 4; i++) {
                      float f; memcpy(&f, &r[i], 4);
                      if (r[i] && f == f && fabsf(f) > 1e-3f && fabsf(f) < 1e5f)
                          fprintf(stderr, " %02X=%.2f", i * 4, f);
                      else if (r[i])
                          fprintf(stderr, " %02X:%08X", i * 4, r[i]);
                  }
                  fprintf(stderr, "\n");
              } }
        }
    }
    sub_0003FEC0_gen();
    if (on && k >= 0) {
        const uint32_t *w = (const uint32_t *)(m + spot);
        if (w[0x60 / 4] != st[k] || w[0x4C / 4] != d4c[k] || w[0x50 / 4] != d50[k]) {
            fprintf(stderr, "[SPOT] t=%.1f %08X id %08X state %u -> %u, +4C %08X -> %08X, "
                    "+50 %08X -> %08X, player (%.1f %.1f %.1f)\n",
                    pad_now(), spot, w[0x58 / 4], st[k], w[0x60 / 4], d4c[k], w[0x4C / 4],
                    d50[k], w[0x50 / 4],
                    s_player_pos[0], s_player_pos[1], s_player_pos[2]);
            st[k] = w[0x60 / 4]; d4c[k] = w[0x4C / 4]; d50[k] = w[0x50 / 4];
        }
        { uint32_t de = spot_desc(m, w[0x58 / 4]);
          if (de) {
              const uint32_t *q = (const uint32_t *)(m + de);
              if (q[0xA0 / 4] != da0[k] || q[0xA4 / 4] != da4[k] || q[0xA8 / 4] != da8[k] ||
                  q[0xE4 / 4] != de4[k]) {
                  uint32_t np = q[0x98 / 4], pa = q[0x94 / 4], i2;
                  fprintf(stderr, "[SPOT] t=%.1f desc %08X id %08X parts %u: A0 %u A4 %08X A8 %08X "
                          "B8 %08X BC %08X E4 %u FC %08X | spot +8C %08X +90 %08X | timers",
                          pad_now(), de, w[0x58 / 4], np, q[0xA0 / 4], q[0xA4 / 4], q[0xA8 / 4],
                          q[0xB8 / 4], q[0xBC / 4], q[0xE4 / 4], q[0xFC / 4],
                          w[0x8C / 4], w[0x90 / 4]);
                  for (i2 = 0; i2 < np && i2 < 10 && xbox_guest_span(pa, i2 * 0xB8u + 0xB8u); i2++) {
                      const float *pf = (const float *)(m + pa + i2 * 0xB8u);
                      fprintf(stderr, " %.2f@(%.0f %.0f %.0f)", pf[0x90 / 4], pf[0xA0 / 4], pf[0xA4 / 4], pf[0xA8 / 4]);
                  }
                  fprintf(stderr, "\n");
                  da0[k] = q[0xA0 / 4]; da4[k] = q[0xA4 / 4]; da8[k] = q[0xA8 / 4]; de4[k] = q[0xE4 / 4];
              }
              /* The player's spray state against this spot (sub_0008D280
               * commits a part when the player is inside its six planes --
               * sub_0004A6F0, dot(plane point - P, normal) >= 0 for all six --
               * and the part does not already hold the player's design +0xC9C). */
              uint32_t player_va = __atomic_load_n(&s_player_va, __ATOMIC_ACQUIRE);
              if (player_va && xbox_guest_readable(player_va, ACHP_PLAYER_SPAN)) {   /* row 1039: readable, not just in range (was row 1026 check 3's span check) */
                  const uint32_t *pl = (const uint32_t *)(m + player_va);
                  const float *P = (const float *)(m + player_va + 0xCA4);
                  uint32_t np = q[0x98 / 4], pa = q[0x94 / 4], i2, mask = 0;
                  static uint32_t lastkey[128]; static double lastt[128];
                  float best = 1e9f;
                  for (i2 = 0; i2 < np && i2 < 16 && xbox_guest_span(pa, (i2 + 1) * 0xB8u); i2++) {
                      const float *b = (const float *)(m + pa + i2 * 0xB8u);
                      float worst = 1e9f; int j;
                      for (j = 0; j < 6; j++) {
                          float dx = b[j * 3] - P[0], dy = b[j * 3 + 1] - P[1], dz = b[j * 3 + 2] - P[2];
                          float dd = dx * b[18 + j * 3] + dy * b[18 + j * 3 + 1] + dz * b[18 + j * 3 + 2];
                          if (dd < worst) worst = dd;
                      }
                      if (worst >= 0.0f) mask |= 1u << i2;
                      if (-worst < best) best = -worst;
                  }
                  if (pl[0x2C0 / 4] == w[0x58 / 4] || mask) {
                      uint32_t key = mask ^ (pl[0x438 / 4] << 20) ^ (pl[0x2C0 / 4] << 8) ^ (q[0xA4 / 4] * 31u);
                      double now = pad_now();
                      if (key != lastkey[k] || now - lastt[k] > 2.0) {
                          lastkey[k] = key; lastt[k] = now;
                          fprintf(stderr, "[SPRAY] t=%.2f spot %08X: player at (%.1f %.1f %.1f) +2C0 %08X +438 %u +44C %u "
                                  "+C9C %u +CA0 %u +450 %08X +468 %08X | inside mask %X (nearest miss %.1f) A4 %08X B4 %08X C4 %u\n",
                                  now, w[0x58 / 4], P[0], P[1], P[2], pl[0x2C0 / 4], pl[0x438 / 4], pl[0x44C / 4],
                                  pl[0xC9C / 4], pl[0xCA0 / 4], pl[0x450 / 4], pl[0x468 / 4], mask, best,
                                  q[0xA4 / 4], q[0xB4 / 4], q[0xC4 / 4]);
                      }
                  }
              }
          } }
    }
}


/* ---- widescreen -------------------------------------------------------------
 *
 * The title draws 4:3 and never asks the console whether the TV is 16:9 (its
 * one XGetVideoFlags call, at 0x18AEC6, is about PAL-60). Its camera is the
 * graphics device class at vtable 0x1E0F00:
 *
 *   +0x7C SetCamera(angle, near, far), sub_00153FE0: +0x48 the horizontal
 *         field of view (0x10000 = 360 degrees), +0x54 tan(hfov/2), +0x50
 *         the projection distance in pixels; then
 *   sub_00153A90, the culling frustum: per side plane a slope (tan, at
 *         0x264E84 = -tan and 0x264E8C = +tan) and a sphere-radius factor
 *         (sec = sqrt(1 + tan^2), 0x264E80 / 0x264E88) -- the vertical
 *         planes at 0x264E78.. are separate;
 *   sub_00153EC0, the projection: the static matrix at 0x22E6B8, whose
 *         m00 is a constant 1.0 and whose field of view rides in w (m23 =
 *         tan), copied to 0x264EF8 for the shaders and passed to
 *         D3DDevice_SetTransform(D3DTS_PROJECTION = 1 on Xbox).
 *   +0x6C SetTransform(state, matrix) (sub_00154420): any other matrix the
 *         title sets explicitly.
 *
 * Widescreen (nv2a_widescreen(): RECOMP_WIDESCREEN, or Video > Widescreen)
 * keeps the vertical field of view and widens the horizontal one to 16:9 --
 * or to the screen's own shape where the platform asks for it (the iPhone's
 * "Fill the screen", nv2a_set_wide_aspect): m00 = s = (4/3) / that shape
 * (0.75 at 16:9) for every perspective projection, and the side planes'
 * slope / s so the title culls against what is now on screen. The 640x480
 * frame then holds the wide view squeezed, and the window shows it at its
 * shape; the renderer squeezes the 2D overlays (nv2a_gl.c) so they keep
 * their shape. JSRF_WIDE_LOG=1 logs the projections the title sets. */
extern int nv2a_widescreen(void);
extern float nv2a_wide_squeeze(void);
extern float nv2a_wide_aspect(void);
extern int nv2a_wide_stretch(void);
extern int nv2a_ws_true_wide(void);
static int wide_log(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_WIDE_LOG") ? 1 : 0;
    return on;
}
/* JSRF_WIDE_NOPROJ=1 (test only): leave the 3D projection and culling 4:3,
 * so a widescreen run differs from a 4:3 one only by the 2D squeeze. */
static int wide_proj(void)
{
    static int on = -1;
    if (on < 0) on = getenv("JSRF_WIDE_NOPROJ") ? 0 : 1;
    return on && nv2a_wide_scene();
}
/* True wide is the squeeze only: the projection and SetTransform hooks
 * below are pass-throughs (the renderer squeezes, the guest only widens
 * culling), so a frame never runs two squeezes. wide_proj() still gates
 * the camera-wall test, where the frustum is widened. */

/* The 3D HUD stock pass needs no wrapper work; the forwarding wrapper
 * stays because the generated body is emitted as sub_00079BE0_gen. */
extern void sub_00079BE0_gen(void);
void sub_00079BE0(void)
{
    sub_00079BE0_gen();
}

extern void sub_00153EC0_gen(void);
void sub_00153EC0(void)
{
    float *m00 = (float *)((uint8_t *)g_xbox_mem_offset + 0x22E6B8u);
    if (wide_log()) {
        static uint32_t said;
        if (g_ecx != said && xbox_guest_span(g_ecx, 4)) {
            said = g_ecx;
            fprintf(stderr, "[WIDE] t=%.1f camera device %08X, vtable %08X\n", pad_now(), g_ecx,
                    *(uint32_t *)((uint8_t *)g_xbox_mem_offset + g_ecx));
        }
    }
    s_cam_dev = g_ecx;
    s_wide_applied = nv2a_wide_scene();
#if defined(JSRF_DEKO3D)
    float want = 1.0f;   /* the renderer squeezes; the guest projection stays authored */
#else
    float want = wide_proj() ? nv2a_wide_squeeze() : 1.0f;
#endif
    /* Only over what was there: the title's 1.0, or what this last put. */
    static float put = 0.75f;
    if ((*m00 == 1.0f || *m00 == put) && *m00 != want) {
        if (wide_log())
            fprintf(stderr, "[WIDE] t=%.1f camera projection m00 %.2f -> %.2f\n",
                    pad_now(), *m00, want);
        *m00 = want;
    }
    if (want != 1.0f) put = want;
    sub_00153EC0_gen();
}


#if defined(JSRF_DEKO3D)
/* True-wide culling, at rebuild frequency. The guest rebuilds the one
 * plane block roughly 180 times a second in mission (three
 * configurations), through routes that never pass SetCamera, so widening
 * only after a camera set or a scene flip left steady gameplay culled
 * against 4:3 planes. Widen in place here, right after every rebuild:
 * opt-in only (RECOMP_WS_CULLING=1, default off; when on, no scene,
 * split or HUD gate, as before),
 * side planes only, degenerate rebuilds left alone. Counters are
 * cumulative; one line at most every 10 s. */
static unsigned long s_cull_rebuilds, s_cull_eligible, s_cull_widened,
                     s_cull_degenerate, s_cull_tan_over;
static int s_cull_tans[32];
static int s_cull_ntans;
static void ws_cull_summary(void)
{
    static double last;
    double now = pad_now();
    int i;
    if (now - last < 10.0) return;
    last = now;
    fprintf(stderr, "[WS] t=%.1f culling rebuilds %lu eligible %lu widened %lu degenerate %lu tans",
            now, s_cull_rebuilds, s_cull_eligible, s_cull_widened, s_cull_degenerate);
    for (i = 0; i < s_cull_ntans; i++)
        fprintf(stderr, " %.4f", s_cull_tans[i] / 10000.0);
    if (s_cull_tan_over) fprintf(stderr, " (+%lu more)", s_cull_tan_over);
    fprintf(stderr, "\n");
}
static void ws_cull_widen_in_place(void)
{
    s_cull_rebuilds++;
    if (wm_culling_on() && nv2a_ws_true_wide() && !getenv("JSRF_WIDE_NOPROJ")) {
        float *f = (float *)((uint8_t *)g_xbox_mem_offset + 0x264E78u);
        float tan0 = f[5];
        s_cull_eligible++;
        if (tan0 > 0.0001f && tan0 < 8.0f) {
            int q = (int)(tan0 * 10000.0f + 0.5f), i, seen = 0;
            float t, sec;
            for (i = 0; i < s_cull_ntans; i++) if (s_cull_tans[i] == q) seen = 1;
            if (!seen) {
                if (s_cull_ntans < 32) s_cull_tans[s_cull_ntans++] = q;
                else s_cull_tan_over++;
            }
            t = tan0 * (nv2a_wide_aspect() / (4.0f / 3.0f));
            sec = sqrtf(1.0f + t * t);
            f[2] = sec; f[3] = -t; f[4] = sec; f[5] = t;
            s_cull_widened++;
        } else
            s_cull_degenerate++;
    }
    if ((s_cull_rebuilds & 255ul) == 0) ws_cull_summary();
}
#endif

extern void sub_00153A90_gen(void);
void sub_00153A90(void)
{
    sub_00153A90_gen();
#if defined(JSRF_DEKO3D)
    ws_cull_widen_in_place();
#else
    if (wide_proj()) {
        float *f = (float *)((uint8_t *)g_xbox_mem_offset + 0x264E78u);
        /* f[2] = sec at 0x264E80, f[3] = -tan, f[4] = sec, f[5] = +tan */
        float t = f[5] * (1.0f / nv2a_wide_squeeze());   /* x 4/3 at 16:9 */
        float sec = sqrtf(1.0f + t * t);
        f[2] = sec; f[3] = -t; f[4] = sec; f[5] = t;
        { static float said;
          if (wide_log() && t != said) {
              said = t;
              fprintf(stderr, "[WIDE] t=%.1f culling: side slope %.4f (camera tan %.4f), radius factor %.4f\n",
                      pad_now(), t, t * nv2a_wide_squeeze(), sec);
          } }
    }
#endif
}

extern void sub_00154420_gen(void);
#if defined(JSRF_DEKO3D)
void sub_00154420(void)
{
    sub_00154420_gen();
}
#else
void sub_00154420(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t self = *(uint32_t *)(m + g_esp + 4);
    uint32_t state = *(uint32_t *)(m + g_esp + 8);
    uint32_t mat = *(uint32_t *)(m + g_esp + 12);
    float *mf = NULL, keep[4];
    int i;
    if (state == 1 && wide_proj()) {
        if (mat == 0xFFFFFFFFu && xbox_guest_span(self, 0x68u)) {
            uint32_t top = *(uint32_t *)(m + self + 0x64);
            if (xbox_guest_span(top, 4u))
                mat = *(uint32_t *)(m + top);
        }
        if (xbox_guest_span(mat, 64u)) {
            float *p = (float *)(m + mat);
            /* Perspective: w comes from z (m23) and not from the constant
             * (m33). An orthographic projection is a 2D overlay -- left to
             * the renderer. */
            if (p[11] != 0.0f && p[15] == 0.0f) {
                mf = p;
                for (i = 0; i < 4; i++) { keep[i] = p[i * 4]; p[i * 4] *= nv2a_wide_squeeze(); }
            }
            if (wide_log()) {
                static int n;
                if (n++ < 40)
                    fprintf(stderr, "[WIDE] t=%.1f SetTransform(PROJECTION) %08X: %s m00 %.3f m11 %.3f "
                            "m22 %.3f m23 %.3f m32 %.3f m33 %.3f\n", pad_now(), mat,
                            mf ? "perspective, widened" : "not perspective, left",
                            mf ? keep[0] : p[0], p[5], p[10], p[11], p[14], p[15]);
            }
        }
    }
    sub_00154420_gen();
    if (mf)
        for (i = 0; i < 4; i++) mf[i * 4] = keep[i];
}
#endif

/* ---- true-wide culling ---------------------------------------------------
 * The projection hooks above are pass-throughs, so the culling frustum
 * is widened here instead. It stays widened in split screen, whose
 * picture is held 4:3 by the renderer: extra work clipped by the views. The shape factor is fixed by the screen's shape, (4/3)/aspect,
 * not the sliding per-draw k: the camera is often set up once, on a loading
 * screen held at 4:3, so this deliberately does not wait for the live wide
 * scene. The widening is applied
 * after a fresh rebuild: sub_00153A90 reads the camera (cam+0x48/+0x54) and
 * 0x264ED8/0x264EDC and writes only the plane block 0x264E78..0x264E98 and
 * 0x22E6AC/0x22E6B0, so no input needs saving -- the four side-plane
 * outputs are widened in place and the rebuild is idempotent. */
static void ws_widen_culling(uint32_t cam)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t sv_eax, sv_ecx, sv_edx;
    float *f;
    static int said;
    if (!nv2a_ws_true_wide() || getenv("JSRF_WIDE_NOPROJ"))
        return;
    if (!xbox_guest_span(cam, 0x60u)
     || *(uint32_t *)(m + cam) != 0x001E0F00u)
        return;
    /* Rebuild the planes for this camera (thiscall, g_ecx = cam, pushed 0
     * return slot, as wide_reapply_step does), then widen the side planes
     * in place. */
    sv_eax = g_eax; sv_ecx = g_ecx; sv_edx = g_edx;
    g_esp -= 4; *(uint32_t *)(m + g_esp) = 0;
    g_ecx = cam;
    sub_00153A90();
    g_eax = sv_eax; g_ecx = sv_ecx; g_edx = sv_edx;
    f = (float *)(m + 0x264E78u);
    if (!wm_culling_on()) {
        /* Default off is the control behaviour exactly: no widening at
         * rebuild frequency, and the side planes widened here, at a
         * camera set, as they were before the opt-in existed. */
        float tan0 = f[5];
        float t = tan0 * (nv2a_wide_aspect() / (4.0f / 3.0f));   /* x 4/3 at 16:9 */
        float sec = sqrtf(1.0f + t * t);
        f[2] = sec; f[3] = -t; f[4] = sec; f[5] = t;
        if (said < 4) {
            said++;
            fprintf(stderr, "[WS] culling for %08X: side slope %.4f (camera tan %.4f)\n",
                    cam, t, tan0);
        }
        return;
    }
    /* Opted in: the rebuild wrapper widened the side planes already;
     * widening again here would apply the factor twice. */
    if (said < 4) {
        said++;
        fprintf(stderr, "[WS] culling for %08X: side slope %.4f (widened at rebuild)\n",
                cam, f[5]);
    }
}

/* ---- the 4:3 screen census (JSRF_WS43_LOG=1) -------------------------------
 * The map, the pause menu, the load screen and the Garage's pages are 3D
 * sets built for a 4:3 screen, and true wide widens them like gameplay.
 * Only their callers can tell them apart (ws_callers.h), and no caller
 * address for them is confirmed on the US disc, so nothing here holds a
 * screen: each new chain of return addresses into SetCamera is logged once,
 * with the flow's state and whether the menu frame ran in the last 100 ms.
 * Open each screen once in a session; the chains that only show up there
 * are the hold sites to wire. Off, it costs one cached test per call. */
#include "ws_callers.h"
extern uint32_t g_xbox_code_lo, g_xbox_code_hi;
static int ws43_read(void *ctx, uint32_t va, void *out, uint32_t n)
{
    (void)ctx;
    if (!xbox_guest_span(va, n))
        return 0;
    memcpy(out, (const uint8_t *)g_xbox_mem_offset + va, n);
    return 1;
}
static void ws43_census(uint32_t esp)
{
    static uint32_t seen[64];
    static int nseen, said_full;
    uint32_t chain[6], h;
    int n, i;
    n = wsc_chain(ws43_read, NULL, esp, g_xbox_code_lo, g_xbox_code_hi, 256u, chain, 6);
    h = wsc_chain_hash(chain, n);
    for (i = 0; i < nseen; i++)
        if (seen[i] == h)
            return;
    if (nseen >= 64) {
        if (!said_full) {
            said_full = 1;
            fprintf(stderr, "[WS43] 64 camera chains logged; later ones are not\n");
        }
        return;
    }
    seen[nseen++] = h;
    {
        double now = pad_now();
        int menu = s_ws43_menu_at >= 0.0 && now - s_ws43_menu_at < 0.1;
        char line[160];
        int at = 0;
        for (i = 0; i < n && at < (int)sizeof line - 12; i++)
            at += snprintf(line + at, sizeof line - (size_t)at, " %08X", chain[i]);
        line[at] = 0;
        fprintf(stderr, "[WS43] t=%.2f camera chain #%d flow state %u mission %08X menu %d wide %d:%s\n",
                now, nseen, s_ws43_flow_state, s_ws43_flow_mission, menu, nv2a_wide_scene(),
                n ? line : " (none found)");
    }
}

#include "split_stack.h"
static uint32_t split_stack_camera(uint32_t *angle);   /* two players, stacked */
extern void sub_00153FE0_gen(void);
void sub_00153FE0(void)
{
    uint32_t cam = g_ecx;   /* thiscall: the camera device */
    uint32_t angle = 0, dev = split_stack_camera(&angle);
    if (ws43_log_on() && nv2a_ws_true_wide())
        ws43_census(g_esp);
    sub_00153FE0_gen();
    ws_widen_culling(cam);
    if (dev) MEM32(dev + STACK_DEV_ANGLE) = angle;  /* it asks for this again with the next part */
}

/* ---- widescreen squeeze: HUD scopes -----------------------------------------
 * Port of Miggas's jsrf_widescreen.c HUD machinery to DK, adapted where the
 * two hosts differ:
 *  - No HUD scale (no RECOMP_HUD_SCALE / RECOMP_HUD on DK): hud_mod() and
 *    the ZBiasMark branches are gone; the macro gate is ws_hud_on() alone.
 *  - No generated D3D8_D3DDevice_SetScreenSpaceOffset to call: the +-3
 *    anchors move the screen-space offset by injecting a VP_OFFSET method
 *    into the pushbuffer ring (ws_inject_vp_offset, O1 proof section 5.3),
 *    stream-ordered with the draws it must shift. The injection never
 *    writes the device cache, so the cache always holds the base offset
 *    and enter/leave inject absolute values (base + screen*extra).
 *  - xbox_WidescreenK() is ws_current_k(): the shape factor on a wide
 *    scene, 1.0 on 4:3-held screens and in split screen.
 *  - Split screen (the renderer's 200 ms window) is shown 4:3: no HUD
 *    move, no letterbox widening, identity in the renderer.
 * The F9-gated [SPRITE] diagnostic is NOT ported: there is no F9 on
 * Switch, and porting it needs a different trigger. */
extern int nv2a_ws_hud_on(void);
extern int nv2a_ws_split(void);

static float ws_current_k(void)
{
    if (!nv2a_wide_scene() || nv2a_ws_split())
        return 1.0f;
    return nv2a_wide_squeeze();
}

/* Guest pixels added at each side by the shape shown now. */
static float ws_half_extra(void)
{
    float k = ws_current_k();
    if (!(k > 0.2f && k < 0.9999f))
        return 0.0f;
    return 320.0f / k - 320.0f;   /* split: k is 1, so this is 0 above */
}

static int ws_flag(const char *name)
{
    const char *e = getenv(name);
    return !(e && e[0] == '0');
}

/* The HUD moves to the screen edges only when the env latch and a live
 * wide scene hold, and never in split screen. The renderer's can anchor
 * reads the same latch, so the can never moves alone. */
static int ws_hud_on(void)
{
    static int said;
    int on = nv2a_ws_hud_on() && nv2a_wide_scene() && !nv2a_ws_split();
    if (on && !said) {
        said = 1;
        fprintf(stderr, "[WS] HUD at the screen edges (RECOMP_WS_HUD=0: in the middle)\n");
    }
    return on;
}

/* The 1 px edge extension (anchor 9): independent of widescreen. */
static int ws_edge_on(void)
{
#if !defined(JSRF_DEKO3D)
    return 0;   /* see the non-deko3d gates above: no edge scope */
#else
    static int on = -1;
    if (on < 0)
        on = ws_flag("RECOMP_GL_EDGE");
    return on;
#endif
}

/* The cutscene black bars can be left out (RECOMP_LETTERBOX=0 folds each
 * bar's quad into a point). Default on. */
static int ws_letterbox_on(void)
{
#if !defined(JSRF_DEKO3D)
    return 1;   /* with the edge off, the bars run untouched */
#else
    static int on = -1;
    if (on < 0) {
        on = ws_flag("RECOMP_LETTERBOX");
        if (!on)
            fprintf(stderr, "[WS] cutscene black bars left out (RECOMP_LETTERBOX=0)\n");
    }
    return on;
#endif
}

/* ---- HUD anchors ------------------------------------------------------------
 * -1 left, +1 right: sprite quads moved by the anchor when queued.
 * -3, +3: the function also draws directly; the device screen-space offset
 *         is moved while it runs (sprites it queues are not moved twice).
 *  9: letterbox bars: widened by 1/k about the middle at queue time. */
static const struct { uint32_t addr; int anchor; } ws_hud[] = {
    { 0x001060B0u,  1 },    /* health bar and border */
    { 0x0010D480u,  1 },    /* lower-right gauge and numbers */
    { 0x0010DC60u,  3 },    /* spray can (3D), "x" and count */
    { 0x00109B70u,  3 },    /* boost-ready icon (3D) */
    { 0x000FFFD0u, -1 },    /* trick count and score rows */
    { 0x00101F20u, -3 },    /* trick name */
    { 0x001045D0u, -1 },    /* the trick name's text, sliding in */
    { 0x00102DB0u,  3 },    /* VS race position ("1 ST") */
    { 0x00103AE0u,  3 },    /* VS lap count ("3/3 LAP") */
    { 0x000F7720u,  9 },    /* letterbox bars (cutscenes, dialogue) */
    { 0x000F7990u,  9 },    /* the bars opening and closing */
};

/* Producer tags for the direct-draw scopes (ws_inject_tag below): the
 * tag rides the stream to the renderer, which anchors the tagged draws
 * to the scope's edge itself, because the guest's own transform setup
 * rewrites the viewport offset the scope injected (measured on the
 * spray can; the boost icon was the first). 1 the boost icon (right),
 * 3 the VS lap count (right), 4 the VS race position (right), 5 the
 * trick name (left); 2 is the GL renderer's framed picture, a different
 * rule. dk_ws_43.h's dk_ws_tag_anchor holds the renderer's side. */
static const struct { uint32_t addr; uint32_t tag; } ws_hud_tag_ids[] = {
    { 0x00109B70u, 1 },    /* boost-ready icon */
    { 0x00103AE0u, 3 },    /* VS lap count */
    { 0x00102DB0u, 4 },    /* VS race position */
    { 0x00101F20u, 5 },    /* trick name */
};
static uint32_t ws_hud_tag_for(uint32_t addr)
{
    unsigned k;
    for (k = 0; k < sizeof ws_hud_tag_ids / sizeof ws_hud_tag_ids[0]; ++k)
        if (ws_hud_tag_ids[k].addr == addr)
            return ws_hud_tag_ids[k].tag;
    return 0;
}

typedef struct { int anchor, changed, prev_screen, tagged; float x, y, extra; uint32_t addr; } WsScope;
static RECOMP_TLS WsScope ws_stack[32];
static RECOMP_TLS int ws_depth;
static RECOMP_TLS int ws_screen;    /* anchor the screen offset currently has */

/* Whether a guest range lies whole inside one window the mapping backs:
 * low guest RAM (xbox_guest_span), or the contiguous window the
 * pushbuffer put pointer lives in (ws_inject_words below). The sprite
 * batch buffer's window is not proven, and a low-RAM bound alone could
 * reject every valid quad if the batch is a contiguous allocation, so
 * the queue hooks take either window, never a range crossing out of
 * one. 64-bit end, so a range near the top of the address space cannot
 * wrap back in. On a failure the hooks still run the generated body
 * exactly once and skip only their own move. */
static int ws_mapped_span(uint32_t va, uint32_t bytes)
{
    if (xbox_guest_span(va, bytes))
        return 1;
    return va >= 0x80000000u
        && (uint64_t)va + bytes <= 0x80000000ull + (64ull << 20);
}

/* Enqueue a VP_OFFSET method write (0x0A20 + 4 floats) into the pushbuffer
 * ring from the game thread, exactly as the guest's own SetScreenSpaceOffset
 * does (O1 proof section 5.3). Returns 1 if the 5 words landed, 0 if a
 * guard skipped the injection (write nothing, advance nothing): wrap
 * (ptr + 20 past the ring end) or space (the make-space entry condition
 * fails). Never calls KickOff: the next KickOff covers the injected words
 * in stream order. z/w are 0.0f, not the +0x9F0/+0x9F4 cache slots -- those
 * are other device fields (+0x9F0 is a 4.0f divisor), and the game's
 * viewport offset z/w are 0 in practice. */
extern void sub_001916B0(void);
static unsigned ws_inj_makespace;
static uint32_t ws_inj_last_ptr, ws_inj_last_thr;
static int ws_inject_words(const uint32_t *words, uint32_t count)
{
    uint32_t device, slot, ptr, end, p34, cur;
    device = MEM32(0x19DCE0u);
    if (!xbox_guest_span(device, 0x35Cu))
        return -1;
    /* This title's reservation, as its own VP_OFFSET caller (0x18F9D0)
     * does it: put = [dev+0], threshold = [dev+4]; at or past the
     * threshold, make space (sub_001916B0 returns the new put in eax).
     * The packet is written at put and the advanced put stored back to
     * [dev+0]. (The earlier [dev+0x30] ring end / [dev+0x34] get pointer
     * reading was another layout: [dev+0x30] is a counter here.) */
    if (MEM32(device + 8u) & 0x4u) {
        static int said;
        if (!said) {
            said = 1;
            fprintf(stderr, "[WS] inj: device flag 0x4 set (flags %08X), not injecting\n",
                    MEM32(device + 8u));
        }
        return -2;
    }
    slot = device + 0x00u;
    ptr = MEM32(slot);
    if (ptr >= MEM32(device + 4u)) {
        uint32_t sv_eax = g_eax, sv_ecx = g_ecx, sv_edx = g_edx;
        g_esp -= 4; MEMW32(g_esp, 0u);  /* return slot, popped by the callee */
        g_ecx = device;
        sub_001916B0();
        ptr = g_eax;
        g_eax = sv_eax; g_ecx = sv_ecx; g_edx = sv_edx;
        ws_inj_makespace++;
    }
    /* Bounds in the address space the put pointer actually lives in.
     * The device is low guest RAM, but the pushbuffer is a contiguous
     * allocation: put is a guest VA in the 0x80000000 + 64 MiB window
     * (kernel.h XBOX_CONTIG_BASE/SIZE; KickOff masks it to physical for
     * DMA_PUT and the ack walk ORs the base back, and the make-space
     * path ORs GPU positions with 0x80000000). The MEM macros add the
     * VA unmasked to the mapping, so a low-RAM bound rejects every
     * valid put. Threshold [dev+4] is the ring end less a 512-byte
     * reserve: the guest reservation allows ptr+bytes < threshold+0x200.
     * Reasons: -3 align, -4 window, -5 threshold, -6 space. */
    {
        uint32_t thr = MEM32(device + 4u);
        ws_inj_last_ptr = ptr; ws_inj_last_thr = thr;
        if (ptr & 3u)
            return -3;
        if (ptr < 0x80000000u || (uint64_t)ptr + (uint64_t)count * 4u > 0x80000000ull + (64ull << 20))
            return -4;
        if (thr < 0x80000000u || (uint64_t)thr + 0x200u > 0x80000000ull + (64ull << 20))
            return -5;
        if ((uint64_t)ptr + (uint64_t)count * 4u >= (uint64_t)thr + 0x200u)
            return -6;
    }
    (void)end; (void)p34; (void)cur;
    { uint32_t i; for (i = 0; i < count; i++) MEMW32(ptr + i * 4u, words[i]); }
    MEMW32(slot, ptr + count * 4u);
    return 1;
}
static int ws_inject_vp_offset(float x, float y)
{
    uint32_t w[5]; float f[4];
    w[0] = 0x100A20u;   /* header: method 0x0A20, count 4, increasing */
    f[0] = x; f[1] = y; f[2] = 0.0f; f[3] = 0.0f;
    memcpy(w + 1, f, sizeof f);
    return ws_inject_words(w, 5);
}
/* Producer marker in stream order: NO_OPERATION carrying the widescreen
 * magic, intercepted by the pushbuffer executor before the software-method
 * trap and copied onto every batch until the clearing marker (or the flip).
 * The boost icon is three direct 3D blocks whose guest transform setup
 * rewrites the viewport offset after the scope injection (measured on the
 * spray can, the same direct block: digits off 106.7, can next draw off
 * 0.5), and it is not the can's HUD-sheet quad (near stayed 0 with the icon
 * visible), so no renderer selector can name it. The tag names the producer
 * instead; the renderer anchors only tagged draws. The VS lap count, race
 * position and trick name are the same shape of draw in their own scopes
 * (issue #82), so each takes a tag of its own (ws_hud_tag_ids above). */
static int ws_inject_tag(uint32_t id)
{
    uint32_t w[2];
    w[0] = (1u << 18) | 0x0100u;
    w[1] = 0x57534200u | (id & 0xFFu);
    return ws_inject_words(w, 2);
}

/* Widescreen menus marker in stream order (port/widescreen_menus.h,
 * nv2a_wide.h): NO_OPERATION carrying the menus magic beside the boost
 * tag's, written the same way and intercepted the same way by both
 * executors, which read the whole value. */
int ws_inject_mark(unsigned piece, int side, unsigned flags)
{
    uint32_t w[2];
    w[0] = (1u << 18) | 0x0100u;
    w[1] = nv2a_wide_hud_mark(piece, side, flags);
    return ws_inject_words(w, 2);
}

/* Whether the menus are spread over a wide screen (RECOMP_WIDE_MENUS,
 * 0/1 only -- never 2): read once. The Graphics menu row of the same
 * name writes the same key for the next start. */
static int wide_menus_on(void)
{
    static int on = -1;
    if (on < 0) { const char *v = encore_env_get("RECOMP_WIDE_MENUS");
                  on = v ? atoi(v) != 0 : 0; }
    return on;
}
/* The deko3d renderer reads the same latch: its 4:3 band and its boost-only
 * targets (dk_ws_43.h) come on with the menus, so a change made in the
 * settings waits for the restart in both places. */
int nv2a_ws_menus_on(void);
int nv2a_ws_menus_on(void) { return wide_menus_on(); }

/* The HUD marker: from here to the flip, the HUD is being moved to the
 * edges, so the renderer's 4:3 band must not cut what follows (dk_ws_43.h).
 * Sent at every scope that moves something, not once a frame: the port has
 * no frame boundary of its own on this thread, and a frame without it would
 * cut the edge HUD. Two words a scope. */
static unsigned ws_hud_marks, ws_hud_mark_fail;
static void ws_mark_hud(void)
{
    static int on = -1;
    uint32_t w[2];
    /* Only the band reads it: with true wide off, or the band off (the
     * rule is dk_ws_on_from_env's), nothing is sent. */
    if (on < 0) { const char *v = getenv("RECOMP_WS_CLIP43");
                  on = v && v[0] ? v[0] != '0' : wide_menus_on(); }
    if (!on || !nv2a_ws_true_wide())
        return;
    w[0] = (1u << 18) | 0x0100u;
    w[1] = 0x57534801u;
    if (ws_inject_words(w, 2) > 0) ws_hud_marks++;
    else ws_hud_mark_fail++;
}

/* ---- Widescreen menus: the plain menus' side fill -------------------
 * (port/widescreen_menus.h, ported from spriteice/JSRF-PC at cb69b65,
 * GPL-2.0-or-later; see NOTICE.) The menus that move nothing -- save and
 * load, Roboy's garage menus, the loading screens, VS setup -- get the
 * side fill instead of a layout: each one's draw marks its frame before
 * it draws (widescreen_menus_fill), and the renderer fits the frame's
 * full-screen art into the 4:3 screen in its own shape and carries the
 * column just inside each 4:3 edge out across that side. The mark is
 * the frame's: it has no end, and holds until the frame is shown. */
/* Every wrapper below asks this, not nv2a_wide_scene(): the scene is wide
 * in ordinary play too, so the scene alone would lay the menus out with
 * the setting off. */
static int wm_menus_active(void)
{
    return wide_menus_on() && nv2a_wide_scene();
}

#define WM_FILL_WRAP(va, plain) \
    void sub_##va(void) \
    { \
        int began = widescreen_menus_fill((const uint8_t *)g_xbox_mem_offset, \
                                          plain, g_ecx, 0, wm_menus_active()); \
        sub_##va##_gen(); \
        widescreen_menus_fill_end(began); \
    }
/* One per line as well as inside the macro: the pipeline's manual_scan
 * finds wrapped functions by these declarations, and emits each body as
 * sub_X_gen only if it sees one. */
extern void sub_0011DD10_gen(void);
WM_FILL_WRAP(0011DD10, WIDE_PLAIN_SAVE)          /* save and load */
extern void sub_0011C070_gen(void);
WM_FILL_WRAP(0011C070, WIDE_PLAIN_GARAGE)        /* Roboy's garage menu */
extern void sub_0011FEB0_gen(void);
WM_FILL_WRAP(0011FEB0, WIDE_PLAIN_SYSTEM)        /* the garage's system menu */
extern void sub_0011CF10_gen(void);
WM_FILL_WRAP(0011CF10, WIDE_PLAIN_OPTIONS)       /* the garage's options menu */
extern void sub_0011D740_gen(void);
WM_FILL_WRAP(0011D740, WIDE_PLAIN_PRACTICE)      /* the garage's practice menu */
extern void sub_0011F7D0_gen(void);
WM_FILL_WRAP(0011F7D0, WIDE_PLAIN_MUSIC)         /* the garage's music menu */
extern void sub_0011C750_gen(void);
WM_FILL_WRAP(0011C750, WIDE_PLAIN_TEST_RUN)      /* the garage's test run menu */
extern void sub_0011A490_gen(void);
WM_FILL_WRAP(0011A490, WIDE_PLAIN_COURSE)        /* the test run's course screen */
extern void sub_00066550_gen(void);
WM_FILL_WRAP(00066550, WIDE_PLAIN_LOADING)       /* the loading screen */
extern void sub_00066660_gen(void);
WM_FILL_WRAP(00066660, WIDE_PLAIN_LOADING_HELD)  /* the loading screen held under a message box */
extern void sub_00071100_gen(void);
WM_FILL_WRAP(00071100, WIDE_PLAIN_VS)            /* VS mode's setup screen */

/* sub_00127080: the garage's graffiti menu's draw (class 0x1DA300, slot
 * +0xC; one argument, the pass, ret 4), filled on its pass 9 in its
 * states 4 and 8 only (graffiti select's 3D scene, shown wide, draws in
 * the others). */
extern void sub_00127080_gen(void);
void sub_00127080(void)
{
    int began = widescreen_menus_fill((const uint8_t *)g_xbox_mem_offset,
                                      WIDE_PLAIN_GRAFFITI, g_ecx, GARG(1),
                                      wm_menus_active());
    sub_00127080_gen();
    widescreen_menus_fill_end(began);
}

/* sub_00047690: the models' draw (class 0x1CAA8C, slot +0x14, the model
 * in ecx, two arguments it passes on; it pops them), which every 3D
 * model in the game goes through. While a plain menu draws, its
 * animated models' moving rectangles are found from their animations
 * (widescreen_menus_sliders_begin), and the node functions below mark
 * each sliding node as it is drawn. */
/* A part drawn through this wrapper while another part's wrapper is
 * open -- the pause menu's models' draw is one of the parts' draws --
 * runs as it is: the outer call owns the marks. */
static int s_wm_model_open;
extern void sub_00047690_gen(void);

/* A menu backdrop's two copies (WIDE_MENU_EXTEND): the body once with the
 * LEFT_HALF mark up (the move across the frame), the body once with
 * RIGHT_HALF up (back again), so the two halves land side by side. The
 * first call goes through guest_call_cdecl: it saves and restores the
 * registers, and the body returns with the stack as it found it. If
 * the move is 0 the halves would land on top of each other, and the
 * draw runs once, unmarked. */
static void wm_extend(unsigned piece)
{
    uint32_t args[2];
    int marked = nv2a_wide_half_move(nv2a_wide_squeeze()) > 0.0f
              && widescreen_menus_mark(piece, NV2A_WIDE_HUD_LEFT_HALF);
    if (!marked) { sub_00047690_gen(); return; }
    memcpy(args, (const uint8_t *)g_xbox_mem_offset + g_esp + 4, sizeof args);
    guest_call_cdecl(sub_00047690_gen, 0x00047690u, 2, args);
    widescreen_menus_unmark(piece, marked);
    marked = widescreen_menus_mark(piece, NV2A_WIDE_HUD_RIGHT_HALF);
    sub_00047690_gen();
    widescreen_menus_unmark(piece, marked);
}

extern void sub_00047690_gen(void);
void sub_00047690(void)
{
    const uint8_t *mem = (const uint8_t *)g_xbox_mem_offset;
    unsigned piece;
    int side, marked, sliders;
    if (s_wm_model_open) { sub_00047690_gen(); return; }
    side = widescreen_menus_part(mem, g_ecx, &piece);
    if (side == NV2A_WIDE_HUD_NONE) {
        sliders = widescreen_menus_sliders_begin(mem, xbox_guest_ram(), g_ecx, GARG(1));
        sub_00047690_gen();
        widescreen_menus_sliders_end(sliders);
        return;
    }
    s_wm_model_open = 1;
    if (side == WIDE_MENU_EXTEND)
        wm_extend(piece);
    else {
        marked = widescreen_menus_mark(piece, side);
        sub_00047690_gen();
        widescreen_menus_unmark(piece, marked);
    }
    s_wm_model_open = 0;
}

/* The node functions, one for each way the models' draw can draw a node
 * (the table at 0x1FA1B0, by the model's mode: sub_0005BE50 for 0,
 * sub_0005BD80 for 1, the fixed-function pass, sub_0005BF00 for 3,
 * sub_0005C840 for 4, sub_0005C990 for 5, a vertex program's, and
 * sub_0005CB90 for 6; 2's is empty), all cdecl, ret, with the model at
 * +4 and the node at +8, which the pose's walk calls for each node with
 * a mesh. While a plain menu's animated model draws, a node that its
 * animation slides along x (widescreen_menus_slider), one of the moving
 * rectangles, is drawn between marks of its own: stretched across the
 * whole width, over the filled sides. */
static void wm_node(void (*body)(void), uint32_t via)
{
    unsigned piece = 0;
    int marked = 0;
    if (widescreen_menus_slider(GARG(1), GARG(2), via, &piece) == NV2A_WIDE_HUD_OVER)
        marked = widescreen_menus_mark(piece, NV2A_WIDE_HUD_OVER);
    body();
    widescreen_menus_unmark(piece, marked);
}
#define WM_NODE_WRAP(va) void sub_##va(void) { wm_node(sub_##va##_gen, 0x##va##u); }
extern void sub_0005BE50_gen(void);
WM_NODE_WRAP(0005BE50)
extern void sub_0005BD80_gen(void);
WM_NODE_WRAP(0005BD80)
extern void sub_0005BF00_gen(void);
WM_NODE_WRAP(0005BF00)
extern void sub_0005C840_gen(void);
WM_NODE_WRAP(0005C840)
extern void sub_0005C990_gen(void);
WM_NODE_WRAP(0005C990)
extern void sub_0005CB90_gen(void);
WM_NODE_WRAP(0005CB90)

/* sub_0007DA30: the title's draw (class 0x1CCEF8; one argument, ret 4),
 * by its state (+0x44): the scene is widened from its first frame (the
 * flow's gate, above; JSRF_WIDE_TITLE=0 keeps the title 4:3). Widened,
 * in every state but the city's, the bars it draws go across, between
 * marks (widescreen_menus_title_bars): its opening parks its tall bars
 * just past the 4:3 edges and sweeps them in, so stretched across they
 * come in from the screen's edges; the rest is drawn as it is, and the
 * city, another object's, fills the sides. */
extern void sub_0007DA30_gen(void);
void sub_0007DA30(void)
{
    int bars;
    widescreen_menus_title((const uint8_t *)g_xbox_mem_offset, g_ecx, pad_now());
    bars = widescreen_menus_title_bars((const uint8_t *)g_xbox_mem_offset, g_ecx,
                                       wm_menus_active())
        && widescreen_menus_mark(WIDE_MENU_PIECE_BARS, NV2A_WIDE_HUD_BARS);
    sub_0007DA30_gen();
    widescreen_menus_unmark(WIDE_MENU_PIECE_BARS, bars);
}

/* sub_0007D8B0: the title's state 6 draw (this in ecx, ret), the city
 * with the top-left "please press start", its pack's model 1, which
 * goes to the left edge, and the logo at the bottom right, its pack's
 * model 0, which goes to the right edge (widescreen_menus_part, through
 * the models' draw). */
extern void sub_0007D8B0_gen(void);
void sub_0007D8B0(void)
{
    int began = widescreen_menus_title_press_begin((const uint8_t *)g_xbox_mem_offset,
                                                   g_ecx, wm_menus_active());
    sub_0007D8B0_gen();
    widescreen_menus_title_press_end(began);
}


/* ---- Widescreen menus: the pause family ------------------------------
 * The pause menus are laid out, not filled: while one draws, its parts
 * are found from its own table (widescreen_menus_begin) and each part's
 * draw is marked for the side it goes to, through the models' draw, the
 * signs, the header and the font call below. */

/* The menus' draws: begin before, end after. The pass is each one's
 * first argument. */
#define WM_BEGIN_WRAP(va, kind) \
    void sub_##va(void) \
    { \
        int began = widescreen_menus_begin((const uint8_t *)g_xbox_mem_offset, \
                                           kind, g_ecx, wm_menus_active(), pad_now()); \
        sub_##va##_gen(); \
        widescreen_menus_end(began); \
    }
extern void sub_001129E0_gen(void);
WM_BEGIN_WRAP(001129E0, WIDE_MENU_STREET_PAUSE)   /* the street pause menu */
extern void sub_001133A0_gen(void);
WM_BEGIN_WRAP(001133A0, WIDE_MENU_OTHER_PAUSE)    /* a race's or a mission's pause menu */
extern void sub_00115030_gen(void);
WM_BEGIN_WRAP(00115030, WIDE_MENU_NOTEBOOK)       /* the GG notebook */
extern void sub_00115A40_gen(void);
WM_BEGIN_WRAP(00115A40, WIDE_MENU_CHARACTERS)     /* the character select saving a graffiti opens */
extern void sub_00111320_gen(void);
WM_BEGIN_WRAP(00111320, WIDE_MENU_RACE_PREVIEW)   /* the race preview */

/* The pause menus' 3D maps (modes 0 and 1) and the race preview's
 * course map (mode 2): the whole draw between LINES marks, so the
 * renderer keeps the map off the dark grid at the top and carries its
 * yellow lines out to the wide screen's edges. */
#define WM_MAP_WRAP(va, mode, piece) \
    void sub_##va(void) \
    { \
        int marked = widescreen_menus_map(mode, wm_menus_active()) \
                  && widescreen_menus_mark(piece, NV2A_WIDE_HUD_LINES); \
        sub_##va##_gen(); \
        widescreen_menus_unmark(piece, marked); \
    }
extern void sub_00114A80_gen(void);
WM_MAP_WRAP(00114A80, 0, WIDE_MENU_PIECE_MAP)
extern void sub_001137B0_gen(void);
WM_MAP_WRAP(001137B0, 1, WIDE_MENU_PIECE_MAP)
extern void sub_00112470_gen(void);
WM_MAP_WRAP(00112470, 2, WIDE_MENU_PIECE_COURSE)

/* sub_000FC370: the HUD signs' draw (class 0x1D1B68, this in ecx). The
 * map makes one too, an area's name: the strip at the top left of the
 * street pause menu, which goes to the left edge with that menu's
 * left-hand parts. The banner with an area's name under the arrow as
 * the player nears another area goes there too, the arrow staying
 * where it is. So does the word FLAG under the same arrow in a flag
 * chase, its x (+WIDE_MENU_SIGN_X) moved further left for its draw, to
 * the banner's gap (widescreen_menus_sign_x), and put back after, word
 * for word: only the sign's maker writes it. The result screens'
 * banners go to the right edge. The HUD's own signs stay in the
 * middle, as they were: Encore moves its HUD its own way. */
extern void sub_000FC370_gen(void);
void sub_000FC370(void)
{
    const uint8_t *mem = (const uint8_t *)g_xbox_mem_offset;
    uint32_t sign = g_ecx, x = 0;
    unsigned piece = 0;
    int side = wm_menus_active()
        ? widescreen_menus_sign(mem, xbox_guest_ram(), sign, pad_now(), &piece)
        : NV2A_WIDE_HUD_NONE;
    int marked = side != NV2A_WIDE_HUD_NONE && widescreen_menus_mark(piece, side);
    float move = marked && piece == WIDE_MENU_PIECE_FLAG
               ? widescreen_menus_sign_x(mem, xbox_guest_ram(), sign) : 0.0f;
    if (move != 0.0f) {
        float f;
        memcpy(&x, mem + sign + WIDE_MENU_SIGN_X, sizeof x);
        memcpy(&f, &x, sizeof f);
        f += move;
        memcpy(mem + sign + WIDE_MENU_SIGN_X, &f, sizeof f);
    }
    sub_000FC370_gen();
    if (move != 0.0f) memcpy(mem + sign + WIDE_MENU_SIGN_X, &x, sizeof x);
    widescreen_menus_unmark(piece, marked);
}

/* sub_000F7F00: the draw of a header (class 0x1D0770, this in ecx),
 * which other screens use too. The other pause menu's header, the
 * menu's first child, goes to the left edge with that menu's left-hand
 * parts, and so does the race preview's, the race's name; every other
 * header stays as it is. */
extern void sub_000F7F00_gen(void);
static int hud_pause_ours(void);
void sub_000F7F00(void)
{
    /* the other pause menu's, on a page of Encore's: left out, ret 4 */
    if (hud_pause_ours() && widescreen_menus_child((const uint8_t *)g_xbox_mem_offset, g_ecx, pad_now())) { g_esp += 8; return; }
    int marked = wm_menus_active()
              && widescreen_menus_child((const uint8_t *)g_xbox_mem_offset, g_ecx, pad_now())
              && widescreen_menus_mark(WIDE_MENU_PIECE_CHILD, NV2A_WIDE_HUD_LEFT);
    sub_000F7F00_gen();
    widescreen_menus_unmark(WIDE_MENU_PIECE_CHILD, marked);
}

/* sub_00115F40: the ticker's draw (class 0x1D3770, or the race
 * preview's 0x1D07F8; this in ecx), a line of text that scrolls in
 * from the right along a pause menu's top bar in a mission, or the
 * race preview's, drawn after the menu. Its text runs the whole
 * width, through the font call's override below. */
extern void sub_00115F40_gen(void);
void sub_00115F40(void)
{
    int began = widescreen_menus_ticker_begin((const uint8_t *)g_xbox_mem_offset, g_ecx,
                                              wm_menus_active(), pad_now());
    sub_00115F40_gen();
    widescreen_menus_ticker_end(began);
}

/* sub_0003D5D0: the game's font call (x, y, depth, colour, x scale,
 * y scale, text; cdecl), which queues the text for the font's one draw
 * late in the frame, with every other piece of text. While a piece
 * with text runs, marked, its text goes instead through sub_0003D610,
 * the font's call that takes the same arguments and draws at once,
 * through the font's own batch: so it is drawn between the piece's
 * marks, and moves and is clipped with it, as the piece's digits are.
 * Called in its place, with the stack as the caller left it, it
 * returns to the caller as sub_0003D5D0 would. While a menu draws, its
 * text is drawn at once the same way, between marks of its own for the
 * side its x is on (widescreen_menus_text_side): the float at +4.
 * While the ticker draws, its text is drawn at once across the whole
 * width, its x spread out from the middle (widescreen_menus_ticker_x)
 * and put back after. */
extern void sub_0003D5D0_gen(void);
extern void sub_0003D610(void);
void sub_0003D5D0(void)
{
    uint8_t *arg_x = (uint8_t *)g_xbox_mem_offset + g_esp + 4;
    unsigned piece;
    float x, wide_x;
    int side;
    /* A result screen's choice drawing: its label, between its marks. */
    if (widescreen_menus_result_text()) {
        sub_0003D610();
        return;
    }
    memcpy(&x, arg_x, sizeof x);
    side = widescreen_menus_ticker_x(x, nv2a_wide_squeeze(), &wide_x, &piece);
    if (side != NV2A_WIDE_HUD_NONE) {
        int marked = widescreen_menus_mark(piece, side);
        if (marked) memcpy(arg_x, &wide_x, sizeof wide_x);
        sub_0003D610();
        memcpy(arg_x, &x, sizeof x);    /* sub_0003D610 has returned: x is no longer at +4 */
        widescreen_menus_unmark(piece, marked);
        return;
    }
    {
        float y;
        memcpy(&y, arg_x + 4, sizeof y);
        side = widescreen_menus_text_side(x, y, &piece);
    }
    if (side != NV2A_WIDE_HUD_NONE) {
        int marked = widescreen_menus_mark(piece, side);
        sub_0003D610();
        widescreen_menus_unmark(piece, marked);
        return;
    }
    sub_0003D5D0_gen();
}

/* ---- Widescreen menus: the result screens ----------------------------
 * Their own step, as the plan has them: the choice and the race time,
 * each marked to the right edge under the banner. */

/* A result screen's part's draw (widescreen_menus_result): between
 * marks for the right edge for its draw. */
static void wm_result(int which, void (*gen)(void))
{
    unsigned piece = widescreen_menus_results[which].piece;
    int began = widescreen_menus_result((const uint8_t *)g_xbox_mem_offset, which, g_ecx,
                                        MEM32(g_esp + 4), wm_menus_active());
    int marked = began && widescreen_menus_mark(piece, NV2A_WIDE_HUD_RIGHT);
    gen();
    widescreen_menus_unmark(piece, marked);
    widescreen_menus_result_end(which, began);
}
/* sub_0010F670: the result screen's choice's draw (class 0x1D24F0): the
 * return to title and restart icons, the grey static bar and its label. */
extern void sub_0010F670_gen(void);
void sub_0010F670(void)
{
    wm_result(WIDE_RESULT_CHOICE, sub_0010F670_gen);
}
/* sub_0010EC10: the race time's draw (class 0x1D23F0), the result
 * screen's under the banner (modes 4 and 6) and the race HUD's timer
 * (modes 2 and 3), which isn't moved. The result screen's is marked as
 * the choice is and, for its draw only, its mode's places moved right
 * so its right end comes under the banner's
 * (widescreen_menus_result_time_begin), then put back as they were. */
extern void sub_0010EC10_gen(void);
void sub_0010EC10(void)
{
    uint8_t *mem = (uint8_t *)g_xbox_mem_offset;
    uint32_t self = g_ecx;
    WideTimePlaces places;
    int began = widescreen_menus_result(mem, WIDE_RESULT_TIME, self, MEM32(g_esp + 4),
                                        wm_menus_active());
    int marked = began && widescreen_menus_mark(WIDE_MENU_PIECE_TIME, NV2A_WIDE_HUD_RIGHT);
    int moved = began && widescreen_menus_result_time_begin(mem, self, &places);
    sub_0010EC10_gen();
    widescreen_menus_result_time_end(mem, &places, moved);
    widescreen_menus_unmark(WIDE_MENU_PIECE_TIME, marked);
    widescreen_menus_result_end(WIDE_RESULT_TIME, began);
}

/* Minimal HUD counters: injection success/failure and the spray
 * digits queue shift, one line at most every 10 s while anything
 * changed. A failure also logs its first occurrence at once: a silent
 * +-3 failure would leave a shifted offset with no signal. */
static unsigned ws_inj_ok, ws_inj_bad, ws_spray_queued, ws_spray_moved;
static unsigned ws_tag_sent, ws_tag_fail;
static unsigned ws_inj_reason[7];   /* ? device flag align window threshold space */
static int ws_inj_dirty;
static void ws_inj_fail(int r, int restore)
{
    static int said[7];
    static const char *const names[7] = { "?", "device", "flag", "align", "window", "threshold", "space" };
    int k = (r <= -1 && r >= -6) ? -r : 0;
    ws_inj_bad++;
    ws_inj_reason[k]++;
    ws_inj_dirty = 1;
    if (!said[k]) {
        said[k] = 1;
        fprintf(stderr, "[WS] t=%.2f inj: first %s skipped by guard %s ptr %08X thr %08X\n",
                pad_now(), restore ? "restore" : "injection", names[k],
                ws_inj_last_ptr, ws_inj_last_thr);
    }
}
static void ws_inj_summary(void)
{
    static double last;
    double now = pad_now();
    if (!ws_inj_dirty || now - last < 10.0)
        return;
    last = now;
    ws_inj_dirty = 0;
    fprintf(stderr, "[WS] t=%.1f hud inj ok %u fail %u dev/flag/align/window/thr/space %u/%u/%u/%u/%u/%u spray queued %u moved %u hud tags %u tagfail %u hudmark %u markfail %u makespace %u ptr %08X thr %08X\n",
            now, ws_inj_ok, ws_inj_bad, ws_inj_reason[1], ws_inj_reason[2],
            ws_inj_reason[3], ws_inj_reason[4], ws_inj_reason[5], ws_inj_reason[6],
            ws_spray_queued, ws_spray_moved, ws_tag_sent, ws_tag_fail,
            ws_hud_marks, ws_hud_mark_fail, ws_inj_makespace,
            ws_inj_last_ptr, ws_inj_last_thr);
}

/* Once per HUD function: the move its scope applies, in guest pixels. */
static void ws_log_enter(uint32_t addr, int anchor, float moved)
{
    static uint32_t said[16];
    static int nsaid;
    int i;
    if (moved == 0.0f)
        return;
    for (i = 0; i < nsaid; i++)
        if (said[i] == addr)
            return;
    if (nsaid >= 16)
        return;
    said[nsaid++] = addr;
    fprintf(stderr, "[WS] HUD function %08X anchor %+d moved %+.2f px\n", addr, anchor, moved);
}

static void ws_enter(uint32_t addr)
{
    WsScope *s;
    unsigned k;
    int anchor = 0;
    if (ws_depth >= 32) {
        ws_depth++;
        return;
    }
    s = &ws_stack[ws_depth++];
    for (k = 0; k < sizeof ws_hud / sizeof ws_hud[0]; ++k)
        if (ws_hud[k].addr == addr)
            anchor = ws_hud[k].anchor;
    s->anchor = anchor;
    s->addr = addr;
    s->changed = 0;
    s->tagged = 0;
    s->prev_screen = ws_screen;
    s->x = 0.0f; s->y = 0.0f; s->extra = 0.0f;
    if (anchor == 3 || anchor == -3) {
        uint32_t device = MEM32(0x19DCE0u);
        int screen = anchor / 3;
        float extra = ws_hud_on() ? ws_half_extra() : 0.0f;
        ws_inj_summary();
        if (extra != 0.0f)
            ws_mark_hud();
        { uint32_t tag = ws_hud_tag_for(addr);
          if (tag != 0 && extra != 0.0f) {
              if (ws_inject_tag(tag) > 0) { s->tagged = 1; ws_tag_sent++; }
              else ws_tag_fail++;
              ws_inj_dirty = 1;
          } }
        /* The cache reads below reach past the span the injection
         * checks for this same device, so check their own reach. A
         * failure skips only the offset: the scope is already entered
         * with changed clear, as on an injection failure. */
        if (xbox_guest_span(device, 0x9ECu + sizeof(float)) && screen != ws_screen && extra != 0.0f) {
            /* The injection never writes the device cache, so the cache
             * always holds the base offset; enter injects the absolute
             * base + screen*extra. x is cache - 0.53125 (the game's own
             * SetScreenSpaceOffset writes arg + bias into the cache, so
             * the method-level value is cache - bias); y is cache as-is
             * (grounding item 5). If the bias direction is wrong the
             * shift is off by 0.53 px in x -- below the visual threshold
             * for a 3 px move. */
            float bx = MEMF(device + 0x9E8u) - MEMF(0x19A040u);
            float by = MEMF(device + 0x9ECu);
            float nx = bx + (float)(screen - ws_screen) * extra;
            s->x = bx; s->y = by; s->extra = extra;
            { int r = ws_inject_vp_offset(nx, by);
              if (r > 0) {
                  ws_inj_ok++; ws_inj_dirty = 1;
                  s->changed = 1;
                  ws_screen = screen;
                  ws_log_enter(addr, anchor, (float)(screen - s->prev_screen) * extra);
              } else
                  ws_inj_fail(r, 0); }
        }
    } else if (anchor == 1 || anchor == -1) {
        float extra = ws_hud_on() ? ws_half_extra() : 0.0f;
        if (extra != 0.0f) {
            ws_mark_hud();
            ws_log_enter(addr, anchor, (float)anchor * extra);
        }
    } else if (anchor == 9 && ws_letterbox_on()) {
        /* The bars are widened by 1/k so they reach the edges; cut to
         * the band they would be a 4:3 strip again. */
        float k = ws_current_k();
        if (k > 0.2f && k < 0.9999f)
            ws_mark_hud();
    }
}

static void ws_leave(void)
{
    WsScope *s;
    if (ws_depth <= 0)
        return;
    if (--ws_depth >= 32)
        return;
    s = &ws_stack[ws_depth];
    if (s->tagged && ws_inject_tag(0) <= 0)
        ws_tag_fail++;    /* the flip also clears the tag */
    if (s->changed) {
        /* Restore the outer scope's absolute offset. The restore is a
         * fresh injection; if its guards skip it, the shift persists for
         * the rest of the frame (O1 section 6.1) and ws_screen keeps the
         * shifted value, which still describes the stream. */
        int r = ws_inject_vp_offset(s->x + (float)s->prev_screen * s->extra, s->y);
        if (r > 0) {
            ws_inj_ok++; ws_inj_dirty = 1;
            ws_screen = s->prev_screen;
        } else
            ws_inj_fail(r, 1);
    }
}

#define WS_HUD_SCOPE(name, addr) \
    extern void name##_gen(void); \
    void name(void) \
    { \
        if (!ws_hud_on()) { name##_gen(); return; } \
        ws_enter(addr); \
        name##_gen(); \
        ws_leave(); \
    }
/* One per line as well as inside the macro: the pipeline's manual_scan finds
 * wrapped functions by these declarations, and emits each body as sub_X_gen
 * only if it sees one. */
extern void sub_001060B0_gen(void);
extern void sub_0010D480_gen(void);
extern void sub_0010DC60_gen(void);
extern void sub_00109B70_gen(void);
extern void sub_000FFFD0_gen(void);
extern void sub_00101F20_gen(void);
extern void sub_001045D0_gen(void);
extern void sub_00102DB0_gen(void);
extern void sub_00103AE0_gen(void);
WS_HUD_SCOPE(sub_001060B0, 0x001060B0u)
WS_HUD_SCOPE(sub_0010D480, 0x0010D480u)
WS_HUD_SCOPE(sub_0010DC60, 0x0010DC60u)
WS_HUD_SCOPE(sub_00109B70, 0x00109B70u)
WS_HUD_SCOPE(sub_000FFFD0, 0x000FFFD0u)
WS_HUD_SCOPE(sub_00101F20, 0x00101F20u)
WS_HUD_SCOPE(sub_001045D0, 0x001045D0u)
WS_HUD_SCOPE(sub_00102DB0, 0x00102DB0u)
WS_HUD_SCOPE(sub_00103AE0, 0x00103AE0u)

#define WS_EDGE_SCOPE(name, addr) \
    extern void name##_gen(void); \
    void name(void) \
    { \
        if (!ws_edge_on() && ws_letterbox_on()) { name##_gen(); return; } \
        ws_enter(addr); \
        name##_gen(); \
        ws_leave(); \
    }
extern void sub_000F7720_gen(void);
extern void sub_000F7990_gen(void);
WS_EDGE_SCOPE(sub_000F7720, 0x000F7720u)
WS_EDGE_SCOPE(sub_000F7990, 0x000F7990u)

/* Sprite quad submission (the quad-batch interface): copies one quad of 4
 * vertices, 32 bytes each, x first, to the batch's write pointer at
 * this+0x1C and advances it by 0x80. stdcall, `this` first. */
extern void sub_0015A880_gen(void);
extern void sub_0015A560_gen(void);
static void ws_sprite_queue(void)
{
    uint32_t obj, before, v;
    int anchor;
    float extra;
    if (ws_depth <= 0 || ws_depth > 32) {
        sub_0015A880_gen();
        return;
    }
    anchor = ws_stack[ws_depth - 1].anchor;
    if (anchor != 9 && !ws_hud_on()) {
        sub_0015A880_gen();
        return;
    }
    obj = MEM32(g_esp + 4);
    if (!ws_mapped_span(obj, 0x1C + sizeof(uint32_t))) {
        sub_0015A880_gen();
        return;
    }
    before = MEM32(obj + 0x1C);
    sub_0015A880_gen();
    if (anchor == 9) {                  /* letterbox bars */
        /* Widened by 1/k about the middle while widescreen is on, so they
         * reach the edges even when the renderer squeezes them with the
         * picture. k is 1.0 in 4:3 and on 4:3-held screens. */
        float k = ws_current_k();
        if (!(k > 0.2f && k < 0.9999f)) k = 1.0f;
        if (g_eax != 0 || MEM32(obj + 0x1C) - before != 0x80)
            return;
        if (!ws_mapped_span(before, 0x80))
            return;
        if (!ws_letterbox_on()) {           /* the bars left out */
            for (v = 1; v < 4; ++v) {
                MEMF(before + v * 32u) = MEMF(before);
                MEMF(before + v * 32u + 4u) = MEMF(before + 4u);
            }
            return;
        }
        for (v = 0; v < 4; ++v) {
            uint32_t p = before + v * 32u;
            float x0 = MEMF(p), y = MEMF(p + 4);
            float x = 320.0f + (x0 - 320.0f) / k;
            if (x0 <= 1.0f) x -= 1.0f; else if (x0 >= 639.0f) x += 1.0f;
            if (y <= 1.0f) y -= 1.0f; else if (y >= 479.0f) y += 1.0f;
            MEMF(p) = x;
            MEMF(p + 4) = y;
        }
        return;
    }
    if (anchor == 3 || anchor == -3) {
        /* A quad queued inside a +-3 window is drawn later, outside it,
         * so the window's offset never reaches it. Only the spray
         * window is moved at queue time: its digits are the graded
         * case. Boost, trick name and the VS counters have never been
         * observed queueing, and moving them ungraded could double-move
         * a draw their injection does reach, so they keep the injection
         * alone until their scenes are flown. */
        if (ws_stack[ws_depth - 1].addr != 0x0010DC60u)
            return;
        ws_spray_queued++;
        ws_inj_dirty = 1;
        if (g_eax != 0 || MEM32(obj + 0x1C) - before != 0x80)
            return;
        if (!ws_mapped_span(before, 0x80))
            return;
        extra = ws_hud_on() ? ws_half_extra() : 0.0f;
        for (v = 0; v < 4; ++v)
            MEMF(before + v * 32u) += (float)(anchor / 3) * extra;
        ws_spray_moved++;
        return;
    }
    if (anchor != 1 && anchor != -1)
        return;
    if (g_eax != 0 || MEM32(obj + 0x1C) - before != 0x80)
        return;
    if (!ws_mapped_span(before, 0x80))
        return;
    extra = ws_hud_on() ? ws_half_extra() : 0.0f;
    for (v = 0; v < 4; ++v)
        MEMF(before + v * 32u) += (float)anchor * extra;
}

void sub_0015A880(void)
{
    ws_sprite_queue();
}

/* The quad batch's other way in (vtable +0x18): n quads at once, converted
 * to the batch's own layout. The trick name ("Back Slide") is drawn this
 * way, so the HUD's move to the left edge, made only in sub_0015A880,
 * missed it. Every vertex it wrote is moved as a single quad's would be. */
void sub_0015A560(void)
{
#if !defined(JSRF_DEKO3D)
    sub_0015A560_gen();   /* no scope is ever entered; skip even the stack read */
    return;
#endif
    uint32_t obj = MEM32(g_esp + 4), before, after, v;
    int anchor;
    float dx;
    if (ws_depth <= 0 || ws_depth > 32 || !ws_hud_on()) {
        sub_0015A560_gen();
        return;
    }
    if (!ws_mapped_span(obj, 0x1C + sizeof(uint32_t))) {
        sub_0015A560_gen();
        return;
    }
    anchor = ws_stack[ws_depth - 1].anchor;
    if (anchor == 3 || anchor == -3) {
        /* As in ws_sprite_queue: the spray window only. */
        if (ws_stack[ws_depth - 1].addr != 0x0010DC60u) {
            sub_0015A560_gen();
            return;
        }
        before = MEM32(obj + 0x1C);
        sub_0015A560_gen();
        after = MEM32(obj + 0x1C);
        ws_spray_queued++;
        ws_inj_dirty = 1;
        if (g_eax != 0 || after <= before || ((after - before) & 31u)
         || after - before > 256u * 1024u)
            return;
        if (!ws_mapped_span(before, after - before))
            return;
        dx = (float)(anchor / 3) * ws_half_extra();
        for (v = before; v < after; v += 32u)
            MEMF(v) += dx;
        ws_spray_moved++;
        return;
    }
    if (anchor != 1 && anchor != -1) {
        sub_0015A560_gen();
        return;
    }
    before = MEM32(obj + 0x1C);
    sub_0015A560_gen();
    after = MEM32(obj + 0x1C);
    if (g_eax != 0 || after <= before || ((after - before) & 31u) || after - before > 256u * 1024u)
        return;
    if (!ws_mapped_span(before, after - before))
        return;
    dx = (float)anchor * ws_half_extra();
    for (v = before; v < after; v += 32u)
        MEMF(v) += dx;
}


/* ---- a graffiti mesh's draw ---------------------------------------------------
 * sub_00042EE0 (ecx = the spot's mesh, spot +0x90) draws a sprayed spot: the
 * mesh's texture (+8: count, id) on stages 0-3, c0 = (256, 1, 0, 0.5), and per
 * part pair c12+ the fades (+0xC/+0x10 per part, 8 apart) and c22+ the design
 * offsets (+0x64/+0x68), then [0x1F90C4]->+0x58(dev, [0x1F90C8], +0, +4).
 * JSRF_GRF_LOG=1 prints what it drew with, at most once a second per mesh. */
extern void sub_00042EE0_gen(void);
void sub_00042EE0(void)
{
    static int on = -1;
    static uint32_t seen[32]; static double when[32]; static int nseen;
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t mesh = g_ecx;
    static int skip = -1;
    if (on < 0) on = getenv("JSRF_GRF_LOG") != NULL;
    if (skip < 0) skip = getenv("JSRF_GRF_SKIP") != NULL;
    if (skip) { g_esp += 4; return; }   /* A/B: which NV2A draw is the graffiti
                                         * (the callee's `ret` pops the return address) */
    sub_00042EE0_gen();
    if (!on || !xbox_guest_span(mesh, 0xC0u)) return;
    {
        const uint32_t *w = (const uint32_t *)(m + mesh);
        double now = pad_now();
        int k = -1, i;
        for (i = 0; i < nseen; i++) if (seen[i] == mesh) { k = i; break; }
        if (k < 0) { if (nseen >= 32) return; k = nseen++; seen[k] = mesh; when[k] = -9; }
        if (now - when[k] < 1.0) return;
        when[k] = now;
        fprintf(stderr, "[GRF] t=%.2f mesh %08X: +0 %08X +4 %08X +8 %08X", now, mesh, w[0], w[1], w[2]);
        if (xbox_guest_span(w[2], 16u)) {
            const uint32_t *tl = (const uint32_t *)(m + w[2]);
            fprintf(stderr, " (texlist n=%u id %08X %08X)", tl[0], tl[1], tl[2]);
        }
        for (i = 0; i < 2; i++) {
            uint32_t o = w[i];
            if (xbox_guest_span(o, 0x20u)) {
                const uint32_t *b = (const uint32_t *)(m + o);
                fprintf(stderr, " | +%d-> %08X %08X %08X %08X %08X", i * 4, b[0], b[1], b[2], b[3], b[4]);
            }
        }
        { uint32_t t = *(const uint32_t *)(m + 0x251D54u);
          /* A handle into the title's own table: its SetTexture (0x14FDE0)
           * passes [0x264F68][handle] to D3DDevice_SetTexture when the handle
           * is below [0x264F70]. */
          uint32_t tab = *(const uint32_t *)(m + 0x264F68u), cnt = *(const uint32_t *)(m + 0x264F70u);
          fprintf(stderr, " | stage0 handle %u (table %08X n %u)", t, tab, cnt);
          if (t < cnt && xbox_guest_span(tab, 4u * cnt)) {
              uint32_t tx = *(const uint32_t *)(m + tab + 4u * t);
              fprintf(stderr, " -> D3D tex %08X", tx);
              if (xbox_guest_span(tx, 0x20u)) {
                  const uint32_t *b = (const uint32_t *)(m + tx);
                  fprintf(stderr, " = common %08X data %08X lock %08X format %08X size %08X", b[0], b[1], b[2], b[3], b[4]);
              }
          } }
        { uint32_t r = *(const uint32_t *)(m + 0x251D7Cu);
          if (xbox_guest_span(r, 0x580u))
              fprintf(stderr, " | fx %08X/%08X", *(const uint32_t *)(m + r + 0x544), *(const uint32_t *)(m + r + 0x56C));
          fprintf(stderr, " dev %08X vb? %08X draws %u", *(const uint32_t *)(m + 0x1F90C4u),
                  *(const uint32_t *)(m + 0x1F90C8u), *(const uint32_t *)(m + 0x251D40u));
          { uint32_t d = *(const uint32_t *)(m + 0x251D6Cu), d2 = *(const uint32_t *)(m + 0x1F90C4u);
            if (xbox_guest_span(d, 8u)) {
                uint32_t vt = *(const uint32_t *)(m + d);
                if (xbox_guest_span(vt, 0x150u))
                    fprintf(stderr, " | d3d %08X vt %08X +144 %08X", d, vt, *(const uint32_t *)(m + vt + 0x144));
            }
            if (xbox_guest_span(d2, 8u)) {
                uint32_t vt = *(const uint32_t *)(m + d2);
                if (xbox_guest_span(vt, 0x60u))
                    fprintf(stderr, " | drawer vt %08X +58 %08X", vt, *(const uint32_t *)(m + vt + 0x58));
            } } }
        fprintf(stderr, "\n[GRF]   parts (fadeA fadeB | offA offB):");
        for (i = 0; i < 10; i++) {
            float a, b2, c, d;
            memcpy(&a, m + mesh + 0x10 + i * 8, 4); memcpy(&b2, m + mesh + 0xC + i * 8, 4);
            memcpy(&c, m + mesh + 0x68 + i * 8, 4); memcpy(&d, m + mesh + 0x64 + i * 8, 4);
            fprintf(stderr, " %d:%.2f %.2f|%.2f %.2f", i, a, b2, c, d);
        }
        fprintf(stderr, "\n");
    }
}


/* ---- the camera on the right stick -------------------------------------------
 *
 * Not in the original game. Its camera follows the skater by itself, the L
 * trigger puts it back behind, and the right stick only does one thing: with
 * the skater standing still it switches to a first-person look (camera mode
 * 14). With this, the right stick turns the camera around the skater and
 * tilts it up and down, moving or not. While it does, the game is not shown
 * the right stick, so the first-person look is not there.
 *
 * Let go, one of two things happens (WHEN YOU LET GO on the menu's pages,
 * nv_window_pref_rstick_stays). BACK AS YOU SKATE: nothing swings the view
 * by itself, but the game's camera trails behind the skater, so the turn
 * goes as they move and stays while they stand. STAYS PUT: the view keeps
 * its direction in the world until it is turned again. Either way the L
 * trigger, or a double tap on the phone's screen, puts it behind at once.
 *
 * The camera (object 0x4C, below) keeps an eye from one frame to the next
 * (+0x1E4) in the skating, wall ride and grind modes (3, 4 and 5), and works
 * where it wants to be out from it. There the turn is made to that eye
 * (rcam_kept_pre, below, and port/rcam_turn.h). The other modes place their
 * eye afresh each frame, so there the picture is turned: sub_000A28B0
 * publishes the frame's eye to +0x44 and the point it looks at to +0x5C,
 * which the view is drawn from, the heading from one to the other (+0x228,
 * 0x10000 to a turn: atan2 of x over z) and the distance (+0x230), and the
 * turn goes on what is published, right after: the eye, about the point
 * looked at, and the heading with it -- the skater's controls go by the
 * heading, so "up" on the left stick goes where the camera now looks. What
 * was published is put back before the camera's next update and publication,
 * so that the game's camera moves exactly as it always did. If something
 * else moved the eye in between (an event placing the camera), that is left
 * as it is and the turn dropped.
 *
 * LOOK ONLY, the second way to have it (issue #44, players' feedback): the
 * view turns as above but the skater keeps the way they were going -- "up"
 * on the left stick is still straight ahead of them -- and the right stick
 * only looks around. With the turn on the heading, panning the camera to
 * look at something steered the skater towards it.
 *
 * Not in a conversation (mode 12) or the first-person look (14).
 * nv_window_pref_rstick_camera says which: 0 off (the game's camera), 1 on
 * (the default), 2 look only -- the Mac's Controls menu, the iPhone's
 * and the Android app's settings, and on Windows and Linux F7 (and Controls
 * in the Windows window's menu bar); on the Switch it is the Controller
 * page's TURN THE CAMERA choice in the in-game menu.
 * RECOMP_RSTICK_CAMERA=0, 1 or 2 overrides.
 * The turn goes by the game's frames, a sixtieth of a second each, as its own
 * camera and its first-person look do: by the clock, it came out in uneven
 * steps from one picture to the next whenever the frames were not evenly
 * spaced -- a slow pan judders, a player's report: "like a really bad V-Sync".
 * JSRF_RCAM_CLOCK=1 goes by the clock, as 0.5.8 did.
 * Tests: JSRF_RCAM_LOG=1 logs it ten times a second (=2: at every frame);
 * JSRF_RCAM_FIXED=<degrees> holds a fixed turn of the picture;
 * JSRF_RCAM_PICTURE=1 turns the picture in every mode, to compare;
 * JSRF_RCAM_DUMPCAM=<s> prints the camera object once.
 */
__attribute__((weak)) int nv_window_pref_rstick_camera(void);
__attribute__((weak)) int nv_window_pref_rstick_camera(void) { return 0; }   /* no switch: off */
__attribute__((weak)) int nv_window_pref_rstick_ease(void);
__attribute__((weak)) int nv_window_pref_rstick_ease(void) { return 1; }   /* no switch: back as you skate */
/* WHEN YOU LET GO: 1 STAYS PUT, 0 BACK AS YOU SKATE. The window layers that
 * have the older switch only (the camera comes back when released) answer by
 * it. */
__attribute__((weak)) int nv_window_pref_rstick_stays(void);
__attribute__((weak)) int nv_window_pref_rstick_stays(void) { return !nv_window_pref_rstick_ease(); }
/* CAMERA FEEL: 1 CLOSE, 0 the game's own distance and height. */
__attribute__((weak)) int nv_window_pref_camera_close(void);
__attribute__((weak)) int nv_window_pref_camera_close(void) { return 0; }
/* D2: CAMERA SPEED and the INVERT rows read the pad bridge's runtime
 * (declared by stick_feel.h, above). */
#include "rcam_turn.h"

#define RCAM_DEAD   0.20f      /* of full deflection: a resting stick drifts */
/* The speed: what is past the dead zone, to the power 1.5 -- fine near the
 * middle of the stick, and not next to nothing at a third of the way (the
 * square it was gave a thirtieth of a degree a frame at 30%). */
#define RCAM_CURVE(x) ((x) * sqrtf(fabsf(x)))
#define RCAM_YAW    2.6f       /* radians a second at full deflection, about 150 degrees */
#define RCAM_PITCH  1.4f
#define RCAM_PMAX   0.6f       /* the tilt either way, about 35 degrees */
/* The eye's elevation above the point looked at (the skater's head), kept
 * within: from a little below it, looking up, to well above. */
#define RCAM_EL_MIN -0.30f
#define RCAM_EL_MAX 1.2f
#define RCAM_AIM_TAU 0.3f      /* seconds for a turn to go where the game points the camera itself */

static struct {
    float    rx, ry;           /* the right stick, -1..1, dead zone taken out */
    int      moving;           /* the movement stick is off its dead zone */
    int      lt;               /* the L trigger held */
    float    yaw, pitch;       /* the turn, radians: to the right, and up */
    float    rate;             /* CAMERA SPEED: a share of the turn's own rate */
    float    drag_yaw, drag_pitch;  /* the screen's drags not made yet, radians */
    int      behind;           /* the view straight behind, asked for by a double tap */
    RcamStay stay;             /* STAYS PUT: the direction held */
    uint32_t who;              /* the skater, and how far they moved since the last frame */
    float    at[3], moved;
    uint32_t mode;             /* the camera's mode at its last publication */
    float    close, lift;      /* CLOSE: how much of it is on, and the air lift it goes by */
    double   last;             /* when the turn was last worked out */
    uint32_t last_frame;       /* and at which of the game's frames (s_rcam_frames) */
    double   active_until;     /* the stick is the camera's (not the game's) until then */
    uint32_t cam;              /* the camera it was applied to */
    float    game_eye[3];      /* the eye as the game published it */
    float    our_eye[3];       /* and as this left it */
    int32_t  game_hd, our_hd;  /* the heading, likewise */
    int      applied;
} s_rcam;
/* The camera's updates (sub_000A5070): one a game frame. */
static uint32_t s_rcam_frames;

/* The Android app's look area (TOUCH CAMERA: Swipe): a drag turns the view
 * by distance, not by a held push. The turn since the last call, in
 * radians (right, up); bit 1 of the result says a drag was made, bit 2 that
 * the player asked for the view straight behind (a double tap). A weak
 * definition that says "none", which the app's own replaces. */
__attribute__((weak)) int nv_window_touch_look(float *dyaw, float *dpitch);
__attribute__((weak)) int nv_window_touch_look(float *dyaw, float *dpitch)
{
    (void)dyaw; (void)dpitch;
    return 0;
}

static void rcam_note_pad(XBOX_INPUT_STATE *s)
{
    /* Row 967 fix (4): the camera reads the RAW right stick (the
     * pad bridge notes it before shaping), not the shaped state the
     * game gets -- the dead zone and curve below are the camera's
     * own, and the D2 shaping on top of them double-shaped every
     * turn. With no raw note yet (no pad poll has run), the state's
     * axes are all there is. */
    short raw_x, raw_y;
    float x, y;
    if (encore_stick_raw_right(&raw_x, &raw_y)) {
        x = (float)raw_x / 32767.0f;
        y = (float)raw_y / 32767.0f;
    } else {
        x = (float)s->Gamepad.sThumbRX / 32767.0f;
        y = (float)s->Gamepad.sThumbRY / 32767.0f;
    }
    float mag = sqrtf(x * x + y * y);
    if (mag < RCAM_DEAD) {
        x = y = 0.0f;
    } else {
        float k = ((mag > 1.0f ? 1.0f : mag) - RCAM_DEAD) / (1.0f - RCAM_DEAD) / mag;
        x *= k; y *= k;
    }
    /* D2: the inverts flip what the dead zone above leaves, and the
     * speed scales the turn made of it -- at 100% with neither invert
     * this is exactly the feel the camera has always had. */
    s_rcam.rate = stick_cam_rate(encore_stick_cam_speed ? encore_stick_cam_speed() : 100);
    stick_cam_shape(x, y,
                    encore_stick_cam_invert_x ? encore_stick_cam_invert_x() : 0,
                    encore_stick_cam_invert_y ? encore_stick_cam_invert_y() : 0,
                    &x, &y);
    s_rcam.rx = x;
    s_rcam.ry = y;
    {   /* Whether the skater is being steered, for LOOK ONLY's hold: the
         * same dead zone, no curve -- only whether the movement stick is
         * touched at all. */
        float lx = (float)s->Gamepad.sThumbLX / 32767.0f;
        float ly = (float)s->Gamepad.sThumbLY / 32767.0f;
        s_rcam.moving = (lx * lx + ly * ly) > RCAM_DEAD * RCAM_DEAD;
    }
    s_rcam.lt = s->Gamepad.bAnalogButtons[XBOX_BUTTON_LTRIGGER] > 64;
    /* While the camera is turning with it, the game does not see the stick
     * (its first-person look). Elsewhere -- menus, conversations, events --
     * it gets it as always. */
    if (jsrf_now() < s_rcam.active_until) {
        s->Gamepad.sThumbRX = 0;
        s->Gamepad.sThumbRY = 0;
    }
}

/* 0 off, 1 the camera, 2 look only (see above). A 3 from an older
 * setting or the env override reads as look only. */
static int rcam_mode(void)
{
    static int env = -2;
    int v;
    if (env == -2) {
        const char *e = getenv("RECOMP_RSTICK_CAMERA");
        env = (e && *e) ? (atoi(e) == 2 ? 2 : atoi(e) != 0) : -1;
    }
    if (env >= 0) return env;
    v = nv_window_pref_rstick_camera();
    return v == 2 ? 2 : v > 0;
}

static int rcam_log_on(void)
{
    static int on = -1;
    if (on < 0) { const char *v = getenv("JSRF_RCAM_LOG"); on = v ? (atoi(v) == 2 ? 2 : 1) : 0; }
    return on;
}

/* LOOK ONLY's held heading for camera cam, if one is held (below). */
static int rcam_kept_held(uint32_t cam, int32_t *heading);

/* JSRF_RCAM_FIXED: a fixed turn, radians (below -1e7: none). */
static double rcam_fixed(void)
{
    static double fixed = -1.0e9;
    if (fixed == -1.0e9) {
        const char *f = getenv("JSRF_RCAM_FIXED");
        fixed = f ? atof(f) * 3.14159265358979 / 180.0 : -1.0e8;
    }
    return fixed;
}
/* Whether every mode turns the picture (tests: see above). */
static int rcam_picture_only(void)
{
    static int on = -1;
    if (on < 0) { const char *v = getenv("JSRF_RCAM_PICTURE"); on = (v && *v == '1') || rcam_fixed() > -1.0e7; }
    return on;
}

/* The screen's drags since the last look, added to what is not made yet. A
 * double tap drops them. */
static void rcam_take_drag(void)
{
    float yaw = 0.0f, pitch = 0.0f;
    const int got = nv_window_touch_look(&yaw, &pitch);
    if (got & 2) {
        s_rcam.behind = 1;
        s_rcam.drag_yaw = s_rcam.drag_pitch = 0.0f;
    } else if (got & 1) {
        s_rcam.drag_yaw += yaw;
        s_rcam.drag_pitch += pitch;
    }
}
/* Everything the player had turned, let go. */
static void rcam_let_go(void)
{
    s_rcam.yaw = s_rcam.pitch = 0.0f;
    s_rcam.drag_yaw = s_rcam.drag_pitch = 0.0f;
    s_rcam.behind = 0;
    s_rcam.stay.set = 0;
}
/* This frame's turn and tilt from the stick, dt seconds of it. */
static float rcam_stick_yaw(float dt)   { return RCAM_CURVE(s_rcam.rx) * RCAM_YAW * s_rcam.rate * dt; }
static float rcam_stick_pitch(float dt) { return RCAM_CURVE(s_rcam.ry) * RCAM_PITCH * s_rcam.rate * dt; }
static void rcam_limit_pitch(void)
{
    if (s_rcam.pitch >  RCAM_PMAX) s_rcam.pitch =  RCAM_PMAX;
    if (s_rcam.pitch < -RCAM_PMAX) s_rcam.pitch = -RCAM_PMAX;
    if (fabsf(s_rcam.pitch) < 1e-4f) s_rcam.pitch = 0.0f;
}

/* The camera walls' eye taken off again (camera_walls_guest.h, below). */
static void camwall_take_off(uint8_t *m, uint32_t cam);

/* Before the camera's update and its publication: what it published, back --
 * unless something else moved the eye meanwhile. */
static void rcam_restore(uint8_t *m, uint32_t cam)
{
    float *e;
    int32_t *hd;
    if (!s_rcam.applied) return;
    s_rcam.applied = 0;
    if (cam != s_rcam.cam || !xbox_guest_span(cam, 0x240u)) return;
    e = (float *)(m + cam + 0x44);
    hd = (int32_t *)(m + cam + 0x228);
    if (memcmp(e, s_rcam.our_eye, sizeof s_rcam.our_eye) != 0) {
        if (rcam_log_on())
            fprintf(stderr, "[RCAM] t=%.2f the eye was moved by something else: turn dropped\n", jsrf_now());
        rcam_let_go();
        return;
    }
    memcpy(e, s_rcam.game_eye, sizeof s_rcam.game_eye);
    if (*hd == s_rcam.our_hd) *hd = s_rcam.game_hd;
}

/* Whether this port has moved camera cam's published eye (a turn, a tilt or
 * CAMERA FEEL). */
static int rcam_turned(uint32_t cam)
{
    return s_rcam.applied && s_rcam.cam == cam
        && memcmp(s_rcam.game_eye, s_rcam.our_eye, sizeof s_rcam.our_eye) != 0;
}

/* The modes that work their eye out from the one kept (+0x1E4): skating,
 * wall ride and grind. */
static int rcam_keeps(uint32_t mode) { return mode == 3u || mode == 4u || mode == 5u; }
/* The modes the game points at something itself: an enemy, a graffiti spot.
 * What is turned there goes back when the stick is let go, and nothing is
 * carried in or out. */
static int rcam_aimed(uint32_t mode) { return mode == 9u || mode == 13u; }
/* Whether the turn is made on the kept eye of camera cam, whose skater goes
 * in *who; and whether cam is another player's (below). */
static int rcam_kept(const uint8_t *m, uint32_t cam, uint32_t *who);
static int rcam_other_pad(const uint8_t *m, uint32_t cam);
/* The skater's fields CAMERA FEEL and the trailing go by. */
#define RCAM_CHR_POS      0xCA4u
#define RCAM_CHR_GROUND   0xDFCu      /* the ground's height under the skater */
#define RCAM_AIR_FREE     20.0f       /* how high the game lets them go before the eye rises too */

/* Before the publication: how far camera cam's skater has moved since the
 * last one. */
static void rcam_frame(const uint8_t *m, uint32_t cam)
{
    const float *at;
    uint32_t who;
    if (!xbox_guest_span(cam, 0x240u) || rcam_other_pad(m, cam)) return;
    who = *(const uint32_t *)(m + cam + 0x24u);
    s_rcam.moved = 0.0f;
    if (!xbox_guest_span(who, 0x1000u)) { s_rcam.who = 0; return; }
    at = (const float *)(m + who + RCAM_CHR_POS);
    if (who == s_rcam.who) {
        const float dx = at[0] - s_rcam.at[0], dz = at[2] - s_rcam.at[2];
        s_rcam.moved = sqrtf(dx * dx + dz * dz);
    }
    s_rcam.who = who;
    memcpy(s_rcam.at, at, sizeof s_rcam.at);
}

/* CAMERA FEEL: how much of CLOSE is on in this mode, eased from one mode to
 * the next, at once where the game cuts; and the air lift it goes by. */
static void rcam_close_step(const uint8_t *m, uint32_t mode)
{
    const int on = nv_window_pref_camera_close() && s_rcam.who;
    float lift = 0.0f;
    if (on && mode == 3u) {
        lift = s_rcam.at[1] - (*(const float *)(m + s_rcam.who + RCAM_CHR_GROUND) + RCAM_AIR_FREE);
        if (!(lift > 0.0f)) lift = 0.0f;
    }
    s_rcam.lift += (lift - s_rcam.lift) * 0.2f;     /* as the game's own eye goes */
    if (rcam_keeps(mode) || mode == 6u || mode == 7u || mode == 9u) {
        s_rcam.close += ((on && rcam_keeps(mode) ? 1.0f : 0.0f) - s_rcam.close) * 0.1f;
        if (s_rcam.close < 1e-3f) s_rcam.close = 0.0f;
    } else {
        s_rcam.close = 0.0f;
    }
}

/* Right after the publication: the turn worked out from the stick and the
 * screen's drags, and made, where rcam_kept_pre did not make it. */
static void rcam_apply(uint8_t *m, uint32_t cam)
{
    double now = jsrf_now();
    float dt;
    const uint32_t *c;
    float *e, *t;
    int32_t *hd, held;
    static double next_log, dump_at = -2.0;
    static int by_clock = -1;
    uint32_t mode, frames, who;
    int ok, i, how, kept;
    if (rcam_other_pad(m, cam)) return;     /* the right stick is the first pad's */
    if (by_clock < 0) by_clock = getenv("JSRF_RCAM_CLOCK") ? 1 : 0;
    /* The game's frames since the last turn (one, as a rule), a sixtieth of a
     * second each; up to six, after a pause. */
    frames = s_rcam.last > 0.0 ? s_rcam_frames - s_rcam.last_frame : 0u;
    if (frames > 6u) frames = 6u;
    if (by_clock) {
        dt = s_rcam.last > 0.0 ? (float)(now - s_rcam.last) : 0.0f;
        if (dt > 0.1f) dt = 0.1f;      /* a hitch, or the first frame */
    } else {
        dt = (float)frames * (1.0f / 60.0f);
    }
    s_rcam.last = now;
    s_rcam.last_frame = s_rcam_frames;
    if (!xbox_guest_span(cam, 0x240u)) return;
    c = (const uint32_t *)(m + cam);
    if (dump_at == -2.0) {
        const char *d = getenv("JSRF_RCAM_DUMPCAM");
        dump_at = d ? atof(d) : -1.0;
    }
    if (dump_at >= 0.0 && now >= dump_at) {
        dump_at = -1.0;
        fprintf(stderr, "[RCAM] camera %08X at t=%.2f, as floats:", cam, now);
        for (i = 0; i < 0x240 / 4; i++) {
            if (i % 8 == 0) fprintf(stderr, "\n  +%03X", i * 4);
            fprintf(stderr, " %10.3f", ((const float *)c)[i]);
        }
        fprintf(stderr, "\n");
    }
    mode = c[0x208 / 4];
    how = rcam_mode();
    ok = how > 0 && mode != 12 && mode != 14;
    s_rcam.active_until = ok ? now + 0.25 : 0.0;
    e = (float *)(m + cam + 0x44);
    t = (float *)(m + cam + 0x5C);
    hd = (int32_t *)(m + cam + 0x228);
    /* Taken every frame, so a drag made while the camera is not ours is
     * dropped rather than applied later. */
    rcam_take_drag();
    kept = ok && rcam_kept(m, cam, &who);
    if (!ok) {
        rcam_let_go();
    } else if (kept) {
        s_rcam.yaw = 0.0f;      /* made already; a drag since then waits for the next */
    } else if (rcam_fixed() > -1.0e7) {
        rcam_let_go();
        s_rcam.yaw = (float)rcam_fixed();
    } else if (s_rcam.lt || s_rcam.behind) {
        rcam_let_go();          /* the game puts its camera back behind as well */
    } else {
        const float turn = rcam_stick_yaw(dt) + s_rcam.drag_yaw, tilt = rcam_stick_pitch(dt) + s_rcam.drag_pitch;
        const float dx = e[0] - t[0], dz = e[2] - t[2], across = sqrtf(dx * dx + dz * dz);
        const int aimed = rcam_aimed(mode), stays = nv_window_pref_rstick_stays() && !aimed;
        const float gone = aimed ? across * dt / RCAM_AIM_TAU : s_rcam.moved;
        if (aimed != rcam_aimed(s_rcam.mode)) rcam_let_go();
        s_rcam.drag_yaw = s_rcam.drag_pitch = 0.0f;
        s_rcam.pitch += tilt;
        if (stays) {
            s_rcam.yaw = rcam_stay_step(&s_rcam.stay, turn, (float)*hd * (6.28318531f / 65536.0f));
        } else {
            s_rcam.stay.set = 0;
            s_rcam.yaw = rcam_wrap(s_rcam.yaw + turn);
            if (turn == 0.0f) s_rcam.yaw = rcam_trail(s_rcam.yaw, gone, across);
        }
        if (tilt == 0.0f && !stays) s_rcam.pitch = rcam_trail(s_rcam.pitch, gone, across);
        rcam_limit_pitch();
        if (fabsf(s_rcam.yaw) < 1e-4f) s_rcam.yaw = 0.0f;
    }
    s_rcam.mode = mode;
    rcam_close_step(m, mode);

    if (s_rcam.yaw != 0.0f || (!kept && s_rcam.pitch != 0.0f) || s_rcam.close > 0.0f
     || (kept && how == 2 && rcam_kept_held(cam, &held))) {
        memcpy(s_rcam.game_eye, e, sizeof s_rcam.game_eye);
        s_rcam.game_hd = *hd;
        /* Nearer and lower first, then the eye about the point looked at:
         * turned about the vertical so that the view turns right for a
         * positive yaw, then raised or lowered -- looking up lowers it --
         * within limits that never take it past where the game put it. */
        if (s_rcam.close > 0.0f)
            rcam_close(t, e, s_rcam.at[1], s_rcam.lift, s_rcam.close, RCAM_EL_MIN);
        if (s_rcam.yaw != 0.0f) rcam_turn_about(e, t, s_rcam.yaw);
        if (!kept) rcam_tilt_about(t, e, s_rcam.pitch, RCAM_EL_MIN, RCAM_EL_MAX);
        memcpy(s_rcam.our_eye, e, sizeof s_rcam.our_eye);
        /* The heading turned with it, in the game's range (-0x8000..0x8000,
         * as sub_0004A7A0 gives it) -- or, looking only, left as it is, or
         * held where it was. rcam_restore gives the game its own back
         * before its next update. */
        if (kept) {
            if (how == 2 && rcam_kept_held(cam, &held)) *hd = held;
        } else if (how != 2) {
            *hd = (int32_t)(int16_t)(uint16_t)(s_rcam.game_hd + (int32_t)lrintf(s_rcam.yaw * (65536.0f / 6.28318531f)));
        }
        s_rcam.our_hd = *hd;
        s_rcam.cam = cam;
        s_rcam.applied = 1;
    }
    if (rcam_log_on() == 2) {
        /* Every frame: the step it took, to see that it is even. */
        fprintf(stderr, "[RCAM] t=%.3f flip %u frame %u (+%u) dt %.4f | stick %.2f %.2f | yaw %.3f pitch %.3f\n",
                now, nv2a_gl_flips(), s_rcam_frames, frames, dt, s_rcam.rx, s_rcam.ry,
                s_rcam.yaw * 57.29578f, s_rcam.pitch * 57.29578f);
    } else if (rcam_log_on() && now >= next_log) {
        next_log = now + 0.1;
        fprintf(stderr, "[RCAM] t=%.2f flip %u mode %u on %d how %d | stick %.2f %.2f lt %d | yaw %.1f pitch %.1f | "
                "eye (%.2f %.2f %.2f) game (%.2f %.2f %.2f) tgt (%.2f %.2f %.2f) | hd %d game %d | "
                "player (%.2f %.2f %.2f)\n",
                now, nv2a_gl_flips(), mode, ok, how, s_rcam.rx, s_rcam.ry, s_rcam.lt,
                s_rcam.yaw * 57.29578f, s_rcam.pitch * 57.29578f, e[0], e[1], e[2],
                s_rcam.applied ? s_rcam.game_eye[0] : e[0], s_rcam.applied ? s_rcam.game_eye[1] : e[1],
                s_rcam.applied ? s_rcam.game_eye[2] : e[2], t[0], t[1], t[2],
                (int)*hd, s_rcam.applied ? (int)s_rcam.game_hd : (int)*hd,
                s_player_pos[0], s_player_pos[1], s_player_pos[2]);
    }
}

/* ---- the camera -------------------------------------------------------------
 * Object 0x4C (class 0x1CD518) is the camera; sub_000A5070 its per-frame
 * update. It picks a mode from its target character's state (+0xE58, with
 * overrides from +0xF18, +0xEC8, +0xE38/+0xE3C), switches mode through the
 * table at 0x215534 when that changes (+0x208 holds the current one), runs
 * the mode's update from 0x215570, and returns early while +0x1E0 is set.
 * Eye at +0x44, target at +0x5C. JSRF_CAM_LOG=1 prints every change of the
 * mode inputs and the eye position once a second. */
/* ---- the graffiti camera, off as an option --------------------------------
 * Ported from spriteice's JSRF-PC (9457edf, 4c57901), where it rides the
 * free camera; here it stands alone, behind the menu's GRAFFITI CAMERA
 * row (Controller > Camera) and RECOMP_CAM_GRAFFITI in options.txt.
 *
 * Spraying graffiti asks the camera for mode 13, which frames the spot
 * and snaps back behind the player after; the spray code (sub_0008D280)
 * asks with +0xE3C on the character, and mode 13 wins over every other
 * request (0xA50BB).
 *
 * Enemy target locking is a separate system and is NOT this option:
 * sub_0008B200 keeps the lock at +0xFD4, the target id at +0xFD8 and its
 * position at +0xFDC, and asks for mode 9 at +0xE58 (automatically for
 * some targets, or toggled by the pad). Talking is mode 12. An earlier
 * version of this mask also rewrote a mode-9 request to follow, which
 * is why turning the graffiti camera off appeared to remove target
 * locking (issue #6); the targeting state itself was never masked.
 *
 * With the option off, the update below reads 0 in place of +0xE3C only
 * and puts it back after, so a live target lock stays in mode 9 while a
 * spot is sprayed and no lock means ordinary follow. Only on the camera
 * of the skater the pad moves: a scene's camera stays the game's. */
#define CHR_GRAFFITI_CAM   0xE3Cu      /* the graffiti camera, asked for (sub_0008D280) */
#define CHR_TARGET_LOCK    0xFD4u      /* enemy target lock active (sub_0008B200) */
#define CHR_TARGET_ID      0xFD8u      /* locked target id, -1 for none */
#define CHR_DRIVER         0x024u      /* the player manager that built it (sub_00011BD0) */
#define DRV_CLASS          0x001CD570u /* the player manager's class (sub_000A6980) */
#define DRV_PAD            0x8ACu      /* its pad's port, or DRV_NO_PAD (sub_000A8370) */
#define DRV_CONTROL        0x8B4u      /* what moves its skater (sub_000A76E0) */
#define DRV_NO_PAD         0xFFFFFFFFu
#define DRV_PAD_PLAYS      0u          /* the pad moves it */
#define DRV_PAD_RECORDED   2u          /* the pad moves it, and the run is recorded */

/* Whether the character who is followed by a camera is one the pad
 * moves. Every skater with a pad builds a camera that follows it
 * (sub_00084200), and a scene that follows another skater around (Beat
 * round Dogenzaka Hill, Combo showing his line) is shown through that
 * skater's own. What moves a skater is its player manager's control
 * state: the manager reads the pad in states 0 and 2 only (sub_000A76E0,
 * its table at 0xA8298); 1 plays back a recorded run and 3 to 13 are
 * scripted. The game's own test for the player's skater is the same
 * (sub_0004EBC0). (JSRF-PC's version also logs each camera's answer;
 * this tree's JSRF_CAM_LOG already covers camera diagnosis.) */
static int cam_pad_steered(const uint8_t *m, uint32_t who)
{
    uint32_t drv = 0, ctl = 0, pad = DRV_NO_PAD;
    if (xbox_guest_span(who, 0x1000u))
        drv = *(const uint32_t *)(m + who + CHR_DRIVER);
    if (xbox_guest_span(drv, 0x1000u) && *(const uint32_t *)(m + drv) == DRV_CLASS) {
        pad = *(const uint32_t *)(m + drv + DRV_PAD);
        ctl = *(const uint32_t *)(m + drv + DRV_CONTROL);
        return pad != DRV_NO_PAD && (ctl == DRV_PAD_PLAYS || ctl == DRV_PAD_RECORDED);
    }
    return 0;
}

/* ---- the skater, for the DECK HUD's label ----------------------------------
 *
 * The label can show the skater being played (TAPE LABEL: SKATER). Which
 * one that is comes from the game manager's variable 0x0D, the one the
 * change-skater chain sets (skater_swap_current), read here on the game
 * thread from the skater's own update and published with its time; the
 * overlay only reads the published number (review 3, row 1093). The old
 * hook hunted a word inside the skater object instead (RECOMP_DK_HUD_RIDER
 * and RECOMP_DK_HUD_RIDER_LOG); that object can be freed under the overlay,
 * and the number is now the game's own, so the hunt is gone.
 *
 * The names are port/skater_names.h's table, shared with the flip phone's
 * skater list; an optional options.txt line renames them,
 *     RECOMP_DK_HUD_RIDER_NAMES=NAME0|NAME1|...
 * in the same order (port/hud_skater.h). SIDE B only for a number the
 * table doesn't have, or when no skater is loaded. Nothing here changes what the game does: it only reads. */
static volatile uint32_t s_rider_id;      /* the game's skater number, as last read */
static volatile int s_rider_id_have;
static double s_rider_seen;               /* when it was read */

static void rider_seen(uint32_t self)
{
    uint32_t id;
    (void)self;
    if (!skater_swap_current((const uint8_t *)g_xbox_mem_offset, &id) || !hud_skater_valid(id))
        return;
    __atomic_store_n(&s_rider_id, id, __ATOMIC_RELAXED);
    s_rider_seen = jsrf_now();
    __atomic_store_n(&s_rider_id_have, 1, __ATOMIC_RELEASE);
}

/* The skater's name for the HUD's label, or "" (the label then reads
 * SIDE B). Read once per presented frame by the overlay. */
void xbox_hud_rider(char *out, size_t n)
{
    int have = __atomic_load_n(&s_rider_id_have, __ATOMIC_ACQUIRE);
    uint32_t id = __atomic_load_n(&s_rider_id, __ATOMIC_ACQUIRE);
    hud_skater_label(encore_env_get("RECOMP_DK_HUD_RIDER_NAMES"), skater_name((int)id), have, id,
                     s_rider_seen, jsrf_now(), out, n);
}

/* ---- BOOST: HOLD, and CANS FROM TRICKS -------------------------------------
 *
 * The press goes through the game's own item button (sub_0009C690), so what
 * a boost does at its start is all still done there: the dash at a locked-on
 * point, the slide and the brake let go. That call wants the whole price, so
 * for its length the count reads as the price; afterwards the count is put
 * back and one can taken (port/boost_hold.h has the rules). After that the
 * step below, once a frame from the skater's own camera, keeps the boost
 * running or ends it.
 *
 * Only the skater the first pad moves in a game of one: with a second pad
 * skating every player keeps the game's boost, and so does a run being
 * recorded, since its replay plays the buttons back with the game's rules.
 * A pickup held on the button is the game's as well.
 *
 * Both off by default. What a device run has still to show is the two
 * fields nothing here had read before, the grind's trick count and the
 * camera's blur count: [BOOSTHOLD] lines say what was read. */
#include "boost_hold.h"
#include "air_control.h"
#include "shuffle.h"
#include "combo_slide.h"
__attribute__((weak)) int nv_window_pref_boost_hold(void);
__attribute__((weak)) int nv_window_pref_boost_hold(void) { return 0; }
/* CANS FROM TRICKS: 1 on rails, 2 in the air, 3 both */
__attribute__((weak)) int nv_window_pref_trick_cans(void);
__attribute__((weak)) int nv_window_pref_trick_cans(void) { return 0; }
#define CHR_PARAMS        0x2A0u    /* +0x20: how long its boost runs, in frames */
#define CHR_STATS         0xC90u    /* +0x4C: what its boost costs, in cans */
#define CHR_BOOST_TIMER   0xE60u
#define CHR_CANS          0xFA0u
#define CHR_CANS_CAP      0xFA4u
#define CHR_ITEM          0xFB4u    /* below 0: no pickup held */
#define CHR_GRIND_TRICKS  0x10CCu   /* tricks in this grind; a mission's script can set it back to 0 */
#define CHR_AIR_TRICKS    0x10D0u   /* and in this jump, the same */
#define DRV_BUTTONS       0x8C4u    /* this frame's buttons, as the game maps them */
#define BUTTON_DASH       2u
#define BUTTON_DASH_NEW   0x20000u  /* pressed this frame */
#define CHR_STATE         0xE50u    /* 2 in the air */
#define CAM_BLUR_FRAME    0x1ACu
#define DRV_FIRST_ID      0xCu      /* the four player managers' ids */
#define ACT_MGR           0x22FCE0u /* what holds every object by its id (as for the HUD, below) */
#define ACT_TABLE         0x98u
static BoostHold s_boost_hold;
/* Frames the boost button has been down since it was pressed in the air for
 * AIR DASH; 0 once it is let go. That press is the dash's: it takes
 * no paint and starts no boost of its own. Kept down a third of a second
 * and onto the ground (or a rail) it is holding the button like any other,
 * so with HOLD the boost starts there. CLASSIC, ten cans at once, wants a
 * new press, as the game has it. */
static unsigned s_air_press;

/* The skater HOLD is for (above). */
static int boost_hold_skater(const uint8_t *m, uint32_t who)
{
    uint32_t drv, mgr, i;
    if (!xbox_guest_span(who, CHR_AIR_TRICKS + 4u) || !cam_pad_steered(m, who)) return 0;
    drv = *(const uint32_t *)(m + who + CHR_DRIVER);
    if (*(const uint32_t *)(m + drv + DRV_CONTROL) != DRV_PAD_PLAYS) return 0;
    mgr = *(const uint32_t *)(m + ACT_MGR);
    if (!xbox_guest_span(mgr, ACT_TABLE + 4u * (DRV_FIRST_ID + 4u))) return 0;
    for (i = 0; i < 4; i++) {
        uint32_t other = *(const uint32_t *)(m + mgr + ACT_TABLE + 4u * (DRV_FIRST_ID + i));
        if (other != drv && xbox_guest_span(other, 0x1000u)
            && *(const uint32_t *)(m + other) == DRV_CLASS
            && *(const uint32_t *)(m + other + DRV_PAD) != DRV_NO_PAD)
            return 0;
    }
    return 1;
}

extern void sub_0009C690_gen(void);
static void boost_button(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    const uint32_t who = g_ecx;
    int32_t *cans, had, price = 0, time = 0;
    uint32_t *timer, p;
    if (!nv_window_pref_boost_hold() || !boost_hold_skater(m, who)
        || *(const int32_t *)(m + who + CHR_ITEM) >= 0) {
        sub_0009C690_gen();
        return;
    }
    cans = (int32_t *)(m + who + CHR_CANS);
    timer = (uint32_t *)(m + who + CHR_BOOST_TIMER);
    had = *cans;
    p = *(const uint32_t *)(m + who + CHR_STATS);
    if (xbox_guest_span(p, 0x50u)) price = *(const int32_t *)(m + p + 0x4C);
    if (*timer != 0 || had < 1 || price < 1 || price > 99) {
        sub_0009C690_gen();
        return;
    }
    {
        uint32_t *press = NULL;
        if (s_air_press > AIR_PRESS_HELD && *(const uint32_t *)(m + who + CHR_STATE) != 2u) {
            press = (uint32_t *)(m + *(const uint32_t *)(m + who + CHR_DRIVER) + DRV_BUTTONS);
            if (*press & BUTTON_DASH_NEW) press = NULL;     /* a press of its own */
            else *press |= BUTTON_DASH_NEW;
        }
        *cans = price;
        sub_0009C690_gen();
        if (press) *press &= ~BUTTON_DASH_NEW;
    }
    if (*timer == 0) { *cans = had; return; }       /* no press: nothing began */
    s_air_press = 0;
    *cans = had - (recomp_cheat_infinite_cans_state() ? 0 : 1);
    p = *(const uint32_t *)(m + who + CHR_PARAMS);
    if (xbox_guest_span(p, 0x24u)) time = *(const int32_t *)(m + p + 0x20);
    boost_hold_begin(&s_boost_hold, who, boost_hold_per(price, time));
    *timer = BOOST_HOLD_KEEP;
    {
        static int said;
        if (said < 8) {
            said++;
            fprintf(stderr, "[BOOSTHOLD] starts: price %d time %d, a can every %d frames, cans %d\n",
                    price, time, s_boost_hold.per, *cans);
        }
    }
}

/* Pressed in a slide of SHUFFLE: COMBO, a boost is the slide's
 * (combo_slide_boost, below). */
static int combo_slide_boost_from(const uint8_t *m, uint32_t who);
static void combo_slide_boost(uint8_t *m, uint32_t who, int32_t had);
void sub_0009C690(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    const uint32_t who = g_ecx;
    const int from = combo_slide_boost_from(m, who);
    const int32_t had = from ? *(const int32_t *)(m + who + CHR_CANS) : 0;
    boost_button();
    if (from) combo_slide_boost(m, who, had);
}

/* A can a trick has earned: the game's own can sound (a can lying in the
 * street has its picture as well, but a trick is already a picture), and a
 * count for the Deck HUD to flash its cans on. */
static int32_t air_sound_call(uint32_t va, uint32_t self, int nargs, const uint32_t *args);
static volatile unsigned s_trick_cans;
unsigned xbox_hud_trick_cans(void);
unsigned xbox_hud_trick_cans(void) { return s_trick_cans; }

/* The game's own score for a trick: sub_0009BFE0(kind) on a rail or a pole,
 * sub_0009C130(kind) in the air and over a half pipe, once for each. The
 * cans are paid here and not from the game's counts of them: those are its
 * missions' counters (CHR_GRIND_TRICKS), which a mission can clear at any
 * time, and in Shibuya Terminal no trick was ever seen in them. */
static uint32_t s_cans_of;      /* whose cans were last looked at, and how many: */
static int32_t s_cans_last;     /* what is more than that was picked up */
static void trick_scored(int air, void (*gen)(void))
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    const uint32_t who = g_ecx, kind = xbox_guest_span(g_esp, 8u) ? *(const uint32_t *)(m + g_esp + 4u) : 0;
    static int told;
    int32_t *cans, had, cap;
    gen();
    if (!nv_window_pref_boost_hold() || !boost_trick_pays(nv_window_pref_trick_cans(), air, kind)
        || !boost_hold_skater(m, who)) return;
    cans = (int32_t *)(m + who + CHR_CANS);
    cap = *(const int32_t *)(m + who + CHR_CANS_CAP);
    had = *cans;
    if (boost_trick_can(had, cap)) {
        ++*cans;
        if (s_cans_of == who) s_cans_last++;
        s_trick_cans++;
        air_sound_call(0x000A2350u, who, 0, NULL);
    }
    if (told < 60) {
        told++;
        fprintf(stderr, "[BOOSTHOLD] %s trick, kind %u: cans %d -> %d of %d, the mission's count %u\n",
                air ? "air" : "grind", kind, had, *cans, cap,
                *(const uint32_t *)(m + who + (air ? CHR_AIR_TRICKS : CHR_GRIND_TRICKS)));
    }
}
extern void sub_0009BFE0_gen(void);
void sub_0009BFE0(void) { trick_scored(0, sub_0009BFE0_gen); }
extern void sub_0009C130_gen(void);
void sub_0009C130(void) { trick_scored(1, sub_0009C130_gen); }

static void boost_hold_frame(uint32_t cam, uint32_t who)
{
    static int said;
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    const int on = nv_window_pref_boost_hold();
    int32_t *cans;
    if ((!on && !s_boost_hold.who) || !boost_hold_skater(m, who)) {
        /* another camera's skater, or turned off: a boost under way runs
         * out on what is left of its timer */
        if (!on || s_boost_hold.who == who) s_boost_hold.who = 0;
        if (!on || s_cans_of == who) s_cans_of = 0;
        return;
    }
    cans = (int32_t *)(m + who + CHR_CANS);
    if (s_boost_hold.who) {
        const uint32_t drv = *(const uint32_t *)(m + who + CHR_DRIVER);
        const int held = on && !s_air_press
                         && (*(const uint32_t *)(m + drv + DRV_BUTTONS) & BUTTON_DASH) != 0;
        const unsigned ran = s_boost_hold.frames;
        uint32_t *blur = (uint32_t *)(m + cam + CAM_BLUR_FRAME), was = *blur;
        if (boost_hold_step(&s_boost_hold, who, (uint32_t *)(m + who + CHR_BOOST_TIMER), cans,
                            held, recomp_cheat_infinite_cans_state()))
            *blur = boost_blur_frame(was);
        else if (said < 8) {
            said++;
            fprintf(stderr, "[BOOSTHOLD] ends after %u frames, cans %d, blur count %u, button %d\n",
                    ran, *cans, was, held);
        }
    }
    /* a can picked up, on a line of its own, so a log tells it from a trick's */
    if (s_cans_of == who && *cans > s_cans_last && nv_window_pref_trick_cans()) {
        static int told;
        if (told < 60) {
            told++;
            fprintf(stderr, "[BOOSTHOLD] picked up: cans %d -> %d\n", s_cans_last, *cans);
        }
    }
    s_cans_of = who;
    s_cans_last = *cans;
}

/* ---- AIR STEERING, AIR DASH, BOOST STEERING ----------------------------------
 *
 * The game's own air step (sub_0009A170, once a frame while a skater is in
 * the air) with, for AIR STEERING, a wider turn in the skater's table for the
 * length of the call, and for the dash a look at the boost button after it
 * (port/air_control.h has the rules). The table is shared and is put back
 * at once. BOOST STEERING does the same round the skating step
 * (sub_000A0F10) while a boost runs. For the same skater as BOOST: HOLD, so versus, computer skaters
 * and recorded runs are untouched; half pipes and wall rides have steps of
 * their own. A boost flying at its target is left alone too.
 *
 * In the air the game's item button (sub_0009C690) starts no boost: there it
 * is called without the button, and the press only uses a pickup. So a press
 * is the dash's unless a pickup is held. No faster than a boost, so what stops one stops this, and gates and drops are found by the
 * line from the last place to this one, which a fast skater does not skip.
 *
 * The burst: while the dash is at full speed, and a little on, the game's
 * own boost look and sound. The
 * flames at the skates and the camera's blur are kept up by code that asks
 * whether the boost timer is running, each frame (sub_00094AB0,
 * sub_000A2960), so the timer reads 1 for the length of those two calls and
 * is put back: nothing else sees a boost, no paint goes, and what a boost
 * knocks down is not knocked down. The sound is the boost's own, started by
 * the game's own call and stopped by it (air_burst_tick). */
/* the two steerings in hundredths of the skater's own, 100 for ORIGINAL */
__attribute__((weak)) int nv_window_pref_air_steer(void);
__attribute__((weak)) int nv_window_pref_air_steer(void) { return 100; }
__attribute__((weak)) int nv_window_pref_boost_steer(void);
__attribute__((weak)) int nv_window_pref_boost_steer(void) { return 100; }
__attribute__((weak)) int nv_window_pref_air_dash(void);
__attribute__((weak)) int nv_window_pref_air_dash(void) { return 0; }
#define CHR_AIR_FRAMES    0xAACu
#define CHR_AIR_PHASE     0xAA0u    /* 2 once falling */
#define CHR_YAW           0xCC0u
#define CHR_SPEED         0xCD4u
#define CHR_RISE          0xCDCu    /* up or down a frame */
#define CHR_BOOST_TARGET  0xE64u
#define CHR_INVINCIBLE    0x1168u
#define CHR_RAM           0x1170u
#define CHR_TIRED         0x1174u
#define CHR_AIR_SPAN      0x1178u
#define STATS_MOVE(inv)   (0xA8u + ((inv) ? 0x98u : 0u))
#define MOVE_BOOST_SPEED  0x04u
#define MOVE_SKATE_SPEED  0x08u
#define MOVE_BOOST_TURN   0x64u     /* the turn a boost has left at its full speed */
#define MOVE_AIR_BAND     0x7Cu
#define MOVE_AIR_TURN     0x80u
#define DRV_STICK_ANGLE   0x8BCu
#define DRV_STICK_PUSH    0x8C0u
#define BUTTON_JUMP_NEW   0x10000u
/* The press that dashes: the boost button. "| BUTTON_JUMP_NEW" would make it
 * either; jump alone was tried first, and one pressed early for a landing
 * spends it. */
#define AIR_DASH_PRESS    BUTTON_DASH_NEW
#define CHR_POSITION      0xCA4u
#define ACT_PARENT        0x24u     /* what an object belongs to, as CAM_FOLLOWS below */
static AirDash s_air_dash;
static uint32_t s_air_who, s_air_frames;
static int s_air_item;              /* a pickup was held at the last look */
static unsigned s_air_burst;        /* passes of the game's loop the burst has left */
static int32_t s_air_sound = -1;    /* the game's handle of its sound */

static int32_t air_sound_call(uint32_t va, uint32_t self, int nargs, const uint32_t *args)
{
    const uint32_t ecx = g_ecx;
    recomp_func_t f = recomp_lookup(va);
    int32_t r;
    if (!f) return -1;
    g_ecx = self;
    r = (int32_t)guest_call_cdecl(f, va, nargs, args);
    g_ecx = ecx;
    return r;
}
/* The game's handle names the sound, not which of its copies plays, so this
 * one is stopped before a real boost starts its own. */
static void air_burst_sound_off(void)
{
    uint32_t a = (uint32_t)s_air_sound;
    if (s_air_sound < 0) return;
    s_air_sound = -1;
    air_sound_call(0x001186D0u, 0, 1, &a);          /* StopSound(handle) */
}
static void air_burst_begin(uint32_t who, int boosting)
{
    air_burst_sound_off();
    s_air_burst = AIR_DASH_FULL + AIR_BURST_AFTER;
    if (!boosting) s_air_sound = air_sound_call(0x000A21C0u, who, 0, NULL);     /* the boost's own start of its sound */
    if (s_air_sound == 0) s_air_sound = -1;         /* no sound manager */
}
/* Once a pass of the game's loop, whatever it is showing, so nothing is left
 * running by a scene or a new area that begins during a dash. */
static void air_burst_tick(void)
{
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    if (!s_air_burst && s_air_sound < 0) return;
    if (s_air_burst) s_air_burst--;
    if (!s_air_burst || !xbox_guest_span(s_air_who, CHR_AIR_SPAN)
        || *(const uint32_t *)(m + s_air_who + CHR_BOOST_TIMER) != 0)
        air_burst_sound_off();
}
static int air_burst_on(uint32_t who) { return s_air_burst != 0 && who == s_air_who; }
/* fn with the boost timer reading 1 while who's burst is on */
static void air_burst_seen(uint32_t who, void (*fn)(void))
{
    uint32_t *timer;
    if (!air_burst_on(who) || !xbox_guest_span(who, CHR_AIR_SPAN)
        || *(timer = (uint32_t *)((uint8_t *)g_xbox_mem_offset + who + CHR_BOOST_TIMER)) != 0) {
        fn();
        return;
    }
    *timer = 1;
    fn();
    *timer = 0;
}
/* The skater's own effects, once a frame. */
extern void sub_00094AB0_gen(void);
void sub_00094AB0(void)
{
    const uint32_t fx = g_ecx;
    air_burst_seen(s_air_burst && xbox_guest_span(fx, 0xECu)
                   ? *(const uint32_t *)((const uint8_t *)g_xbox_mem_offset + fx + ACT_PARENT) : 0,
                   sub_00094AB0_gen);
}

extern void sub_0009A170_gen(void);
void sub_0009A170(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    const uint32_t who = g_ecx;
    const int steer = nv_window_pref_air_steer(), dash = nv_window_pref_air_dash();
    uint32_t drv, stats, mv, frames;
    int32_t *turn, was;
    if ((steer == 100 && !dash) || !xbox_guest_span(who, CHR_AIR_SPAN) || !boost_hold_skater(m, who)
        || (*(const uint32_t *)(m + who + CHR_BOOST_TIMER) != 0
            && *(const int32_t *)(m + who + CHR_BOOST_TARGET) != -1)
        || *(const int32_t *)(m + who + CHR_RAM) > 0 || *(const int32_t *)(m + who + CHR_TIRED) > 0) {
        s_air_dash.left = 0;
        sub_0009A170_gen();
        return;
    }
    const int item = s_air_item || *(const int32_t *)(m + who + CHR_ITEM) >= 0;
    stats = *(const uint32_t *)(m + who + CHR_STATS);
    if (!xbox_guest_span(stats, 0x1D8u)) { sub_0009A170_gen(); return; }
    mv = stats + STATS_MOVE(*(const uint32_t *)(m + who + CHR_INVINCIBLE) != 0);
    turn = (int32_t *)(m + mv + MOVE_AIR_TURN);
    was = *turn;
    *turn = air_steer_step(was, *(const int32_t *)(m + mv + MOVE_AIR_BAND),
                           s_air_dash.left > 0 ? AIR_DASH_STEER(steer) : steer);
    sub_0009A170_gen();
    *turn = was;
    if (!dash) return;

    /* a jump off something sets the frame count back, so that counts as
     * touching it even when no frame was seen on it (air_dash_frame) */
    frames = *(const uint32_t *)(m + who + CHR_AIR_FRAMES);
    if (who != s_air_who || frames < s_air_frames) air_dash_ready(&s_air_dash);
    s_air_who = who;
    s_air_frames = frames;
    if (*(const uint32_t *)(m + who + CHR_STATE) != 2u) return;     /* the step itself ended the jump */
    drv = *(const uint32_t *)(m + who + CHR_DRIVER);
    {
        float *speed = (float *)(m + who + CHR_SPEED);
        const uint32_t press = frames > 1 ? *(const uint32_t *)(m + drv + DRV_BUTTONS) & AIR_DASH_PRESS : 0;
        if ((press & BUTTON_DASH_NEW) && !item) s_air_press = 1;
        if (!s_air_dash.spent && press && !(item && (press & BUTTON_DASH_NEW))) {
            uint32_t *yaw = (uint32_t *)(m + who + CHR_YAW);
            float *rise = (float *)(m + who + CHR_RISE);
            uint32_t to = *yaw, going = *speed < 0 ? *yaw + 0x8000u : *yaw;
            if (*(const float *)(m + drv + DRV_STICK_PUSH) > 0.5f) to = *(const uint32_t *)(m + drv + DRV_STICK_ANGLE);
            else to = going;
            air_dash_begin(&s_air_dash, *speed, (int16_t)(uint16_t)(to - going),
                           *(const float *)(m + mv + MOVE_SKATE_SPEED), *(const float *)(m + mv + MOVE_BOOST_SPEED));
            *yaw = to & 0xFFFFu;
            *speed = s_air_dash.set;
            /* a fall starts over from here; a rise goes on as it was */
            if (*(const uint32_t *)(m + who + CHR_AIR_PHASE) == 2u && *rise < 0) *rise = 0;
            air_burst_begin(who, *(const uint32_t *)(m + who + CHR_BOOST_TIMER) != 0);
            {
                static int said;
                if (said < 12) {
                    said++;
                    fprintf(stderr, "[AIRDASH] frame %u: way %u -> %u, speed %.2f then %.2f, sound %d\n",
                            frames, going & 0xFFFFu, to & 0xFFFFu, s_air_dash.set, s_air_dash.base, s_air_sound);
                }
            }
        } else if (s_air_dash.left > 0) {
            *speed = air_dash_step(&s_air_dash, *speed, (*(const uint32_t *)(m + drv + DRV_BUTTONS) & (AIR_DASH_PRESS >> 16)) != 0);
            if (s_air_dash.left == AIR_DASH_EASE && s_air_burst < AIR_BURST_AFTER) s_air_burst = AIR_BURST_AFTER;
        }
        if (s_air_sound >= 0) {
            uint32_t a[2] = { (uint32_t)s_air_sound, who + CHR_POSITION };
            air_sound_call(0x00118BD0u, 0, 2, a);   /* SetSoundPosition3D(handle, where) */
        }
    }
}


/* ---- SHUFFLE: ENHANCED --------------------------------------------------
 *
 * The slide inside the ground mover (port/shuffle.h has the rules, and
 * SHUFFLE-MOVE-CENSUS-2026-12-26.md the census behind them). ORIGINAL,
 * the default, is the game's own shuffle and none of this runs. ENHANCED
 * is for the same skater as BOOST: HOLD (boost_hold_skater), so versus,
 * computer skaters and recorded runs keep the game's shuffle untouched.
 *
 * The mover wrapper watches the slide flag across the game's own pass:
 * an entry gets the SPEED row on what the entry wrote, a pass with
 * the slide live runs with the STEERING row on the game's own turn
 * rate, swapped in for the pass and put back after it, and the lean's
 * movement across the pass is rebuilt at the LEAN row's step (the
 * charge constant is the game's shared one and is only read, never
 * swapped; port/shuffle.h has why). Nothing else is touched: no entry
 * is made here, no combo is held, no boost is converted. The
 * auto-start, the hold, the refills and the conversion were cut on
 * Dec 27, 2026 (see port/shuffle.h). */
__attribute__((weak)) int nv_window_pref_shuffle_mode(void);
__attribute__((weak)) int nv_window_pref_shuffle_mode(void) { return 0; }
__attribute__((weak)) int nv_window_pref_shuffle_steer(void);
__attribute__((weak)) int nv_window_pref_shuffle_steer(void) { return 100; }
__attribute__((weak)) int nv_window_pref_shuffle_speed(void);
__attribute__((weak)) int nv_window_pref_shuffle_speed(void) { return 100; }
__attribute__((weak)) int nv_window_pref_shuffle_lean(void);
__attribute__((weak)) int nv_window_pref_shuffle_lean(void) { return 100; }

#define CHR_SLIDE_FLAG     0xE74u   /* the slide itself, inside the mover */
#define CHR_SLIDE_DECEL    0x12Cu   /* the bleed the entry sets, a float */
#define CHR_LEAN           0x130u   /* the slide's lean, a float */
#define PARAM_SLIDE_LOSS   0x1Cu    /* the flat speed an entry costs */

/* 0 ORIGINAL, 1 ENHANCED, 2 COMBO, which has the SPEED row the same way */
static int shuffle_enhanced(void) { return nv_window_pref_shuffle_mode() == 1; }
static int shuffle_combo(void) { return nv_window_pref_shuffle_mode() == 2; }

/* The pass after an entry (the flag rose inside it): the SPEED row on
 * what the entry wrote. */
static void shuffle_mover_after(uint8_t *m, uint32_t who, uint32_t flag0)
{
    float *speed, *decel;
    uint32_t params;
    const int spd = nv_window_pref_shuffle_speed();
    if (!*(const uint32_t *)(m + who + CHR_SLIDE_FLAG) || flag0) return;
    speed = (float *)(m + who + CHR_SPEED);
    decel = (float *)(m + who + CHR_SLIDE_DECEL);
    params = *(const uint32_t *)(m + who + CHR_PARAMS);
    if (spd != 100 && xbox_guest_span(params, 0x20u))
        shuffle_scale_entry(speed, decel,
                            *(const float *)(m + params + PARAM_SLIDE_LOSS), spd);
    {
        static int said;
        if (said < 8) {
            said++;
            fprintf(stderr, "[SHUFFLE] slide: speed %.2f, bleed %.4f a frame, steering %d%%, speed row %d%%, lean row %d%%\n",
                    *speed, *decel, nv_window_pref_shuffle_steer(), spd,
                    nv_window_pref_shuffle_lean());
        }
    }
}

/* A pass that began with the slide live: the LEAN row on the lean's
 * movement across it (port/shuffle.h has the rule). The lean standing
 * before the pass is the caller's; the step is read out of the game's
 * own data, never written. A slide that ended inside the pass keeps
 * the game's value: the field is the game's again until the next
 * entry zeroes it. */
static void shuffle_lean_after(uint8_t *m, uint32_t who, uint32_t flag0, float lean0)
{
    const int pct = nv_window_pref_shuffle_lean();
    float *lean;
    if (!flag0 || pct == 100) return;
    if (!*(const uint32_t *)(m + who + CHR_SLIDE_FLAG)) return;
    if (!xbox_guest_span(SHUFFLE_LEAN_STEP_ADDR, 4u)) return;
    lean = (float *)(m + who + CHR_LEAN);
    *lean = shuffle_lean_moved(lean0, *lean,
                               *(const float *)(m + SHUFFLE_LEAN_STEP_ADDR), pct);
}

/* ---- SHUFFLE: COMBO -------------------------------------------------------
 *
 * port/combo_slide.h has the rules. For the same skater as ENHANCED and
 * BOOST: HOLD (boost_hold_skater). Five of the game's functions are looked
 * at, and each still runs as it is:
 *  - sub_000A0610, onto the ground: whether this is a landing a combo can
 *    live through, and whether the button was tapped for it;
 *  - sub_0009C350, the combo's end: not run, once, inside such a landing;
 *  - sub_0009B190, a jump: a landing still waiting for its slide has waited
 *    too long, so the combo ends before the jump. The game's fall off an edge
 *    is the same function with a kind of its own, and ends nothing;
 *  - sub_0009C690, the boost button, which puts the slide away itself;
 *  - sub_000A0F10, the skating step, where everything is settled.
 * The one call made of the game's is that same sub_0009C350, where the
 * combo's end was held back or the slide that kept it is over. The entry of
 * a slide is never made here: its pressed bit is shown for one step.
 *
 * Off the skating step nothing is held: whatever else the skater does, the
 * way back to the ground is sub_000A0610, which starts this over. */
#define CHR_RAIL_BONUS     0x1B8u   /* the point rail's bonus, on every trick until the combo ends */
#define CHR_STICK_FREE     0x134u   /* the stick was let go in this slide */
#define CHR_TAG_OUTLINE    0x464u   /* a tag being sprayed, followed by the heading */
#define CHR_SPRAY_LONG     0xA54u   /* the graffiti camera has the heading */
#define CHR_UPDATE         0xC94u   /* counts the skater's updates */
#define CHR_COMBO_COUNT    0x1050u  /* the tricks in the combo */
#define CHR_SLOPE          0x1120u  /* up is positive */
#define MOVE_MOST_SPEED    0x10u
#define MOVE_DOWN_FROM     0x2Cu    /* the slope a downhill starts at */
#define MOVE_TURN_BASE     0x5Cu
#define MOVE_TURN_SPREAD   0x60u
#define JUMP_OFF_AN_EDGE   5u       /* sub_0009B190's kind when the ground has gone from under the skater */
#define BUTTON_SHUFFLE     0x20u
#define BUTTON_SHUFFLE_NEW 0x200000u
static ComboSlide s_combo;
static uint32_t s_combo_landing;    /* whose landing is running, for its one combo end */
static int s_combo_held;            /* and whether that end was held back */
static uint32_t s_combo_tap_who, s_combo_tap_at;    /* the last tap, and its update */
static int s_combo_tap;

/* The last things that happened, for a freeze's report: kept whole, so what
 * came just before is always there. Read from another thread as it lies. */
enum { COMBO_EV_LAND, COMBO_EV_SLIDE, COMBO_EV_ROLL, COMBO_EV_END, COMBO_EV_NONE };
static const char *const k_combo_what[] = { "a landing held its combo", "a slide started", "a slide went on after an edge",
                                            "the slide's hold on the combo ended", "the combo ended, no slide came" };
static struct { uint32_t at; int what, count; float speed; int left; } s_combo_log[64];
static volatile unsigned s_combo_logged;
static void combo_note(const uint8_t *m, uint32_t who, int what)
{
    const unsigned n = s_combo_logged;
    s_combo_log[n % 64].at = *(const uint32_t *)(m + who + CHR_UPDATE);
    s_combo_log[n % 64].what = what;
    s_combo_log[n % 64].count = *(const int32_t *)(m + who + CHR_COMBO_COUNT);
    s_combo_log[n % 64].speed = *(const float *)(m + who + CHR_SPEED);
    s_combo_log[n % 64].left = s_combo.left;
    __atomic_store_n(&s_combo_logged, n + 1, __ATOMIC_RELEASE);
    /* in every build, so a log of a run with COMBO on shows what each landing
     * came to, whether or not anything froze */
    if (n < 300)
        fprintf(stderr, "[COMBO] t=%.2f update %u: %s, %d tricks, speed %.2f, %d steps left, last tap %d updates ago\n",
                jsrf_now(), s_combo_log[n % 64].at, k_combo_what[what], s_combo_log[n % 64].count,
                s_combo_log[n % 64].speed, s_combo.left,
                s_combo_tap_who == who ? (int)(s_combo_log[n % 64].at - s_combo_tap_at) : -1);
}
void combo_slide_frozen_lines(void);
void combo_slide_frozen_lines(void)
{
    const unsigned n = __atomic_load_n(&s_combo_logged, __ATOMIC_ACQUIRE);
    unsigned i;
    if (!n) return;
    fprintf(stderr, "  [FROZEN] SHUFFLE: COMBO, %u events, the last ones (update, tricks, speed, steps left):\n", n);
    for (i = n > 12 ? n - 12 : 0; i < n; i++)
        fprintf(stderr, "  [FROZEN]   %u: %s, %d, %.2f, %d\n", s_combo_log[i % 64].at,
                k_combo_what[s_combo_log[i % 64].what], s_combo_log[i % 64].count,
                s_combo_log[i % 64].speed, s_combo_log[i % 64].left);
}

/* The combo's end, by the game's own call, and only if there is a combo. */
extern void sub_0009C350_gen(void);
static void combo_bank(const uint8_t *m, uint32_t who, int what)
{
    const uint32_t ecx = g_ecx;
    if (*(const int32_t *)(m + who + CHR_COMBO_COUNT) <= 0) return;
    combo_note(m, who, what);
    g_ecx = who;
    guest_call_cdecl(sub_0009C350_gen, 0x0009C350u, 0, NULL);
    g_ecx = ecx;
}
void sub_0009C350(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    const uint32_t who = g_ecx;
    if (who && who == s_combo_landing) {
        s_combo_landing = 0;        /* this one, no other */
        if (*(const int32_t *)(m + who + CHR_COMBO_COUNT) > 0) {
            *(uint32_t *)(m + who + CHR_RAIL_BONUS) = 0;    /* that ends with its rail, as it does */
            s_combo_held = 1;
            g_esp += 4;     /* ret: pop the return address, as the call not run would */
            return;
        }
    }
    sub_0009C350_gen();
}

/* Readable, not just in range: an area being left gives its skater's pages
 * back while the camera still follows them. */
static int combo_skater(const uint8_t *m, uint32_t who)
{
    return shuffle_combo() && xbox_guest_readable(who, 0x1178u)
        && xbox_guest_readable(*(const uint32_t *)(m + who + CHR_DRIVER), DRV_BUTTONS + 4u) && boost_hold_skater(m, who);
}
static uint32_t *combo_buttons(uint8_t *m, uint32_t who)
{
    return (uint32_t *)(m + *(const uint32_t *)(m + who + CHR_DRIVER) + DRV_BUTTONS);
}

/* What is left of a slide's hold on the combo, 1 to 0, for the Deck HUD's
 * combo tape; 0 off the ground (but for an edge the slide goes on after),
 * with nothing to hold, or with no slide. */
static volatile float s_combo_meter;
float xbox_hud_combo_hold(void);
float xbox_hud_combo_hold(void) { return shuffle_combo() ? s_combo_meter : 0; }

/* Once a frame from the camera: the tape's length, and the tap, which is
 * there for one update, and in the air nothing of the game's asks for it. */
static void combo_slide_frame(const uint8_t *m, uint32_t who)
{
    const int ours = combo_skater(m, who);
    const int32_t count = ours ? *(const int32_t *)(m + who + CHR_COMBO_COUNT) : 0;
    const uint32_t state = ours ? *(const uint32_t *)(m + who + CHR_STATE) : 0;
    s_combo_meter = count > 0 && s_combo.who == who
                    && (state <= 1u
                        || ((state == 2u || state == 5u) && combo_rolled(&s_combo, who, *(const uint32_t *)(m + who + CHR_UPDATE), count)))
                    ? combo_slide_meter(&s_combo) : 0;
    if (!ours
        || !(*(const uint32_t *)(m + *(const uint32_t *)(m + who + CHR_DRIVER) + DRV_BUTTONS) & BUTTON_SHUFFLE_NEW)) return;
    s_combo_tap = 1;
    s_combo_tap_who = who;
    s_combo_tap_at = *(const uint32_t *)(m + who + CHR_UPDATE);
}

extern void sub_000A0610_gen(void);
void sub_000A0610(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    const uint32_t who = g_ecx;
    ComboSlide was = s_combo;
    if (s_combo.who == who) memset(&s_combo, 0, sizeof s_combo);
    if (!combo_skater(m, who) || !xbox_guest_span(g_esp, 8u)
        || !combo_landing(*(const uint32_t *)(m + who + CHR_STATE), *(const uint32_t *)(m + g_esp + 4u))) {
        sub_000A0610_gen();
        return;
    }
    {
        const uint32_t now = *(const uint32_t *)(m + who + CHR_UPDATE), b = *combo_buttons(m, who);
        const int want = (b & (BUTTON_SHUFFLE | BUTTON_SHUFFLE_NEW)) != 0
                         || (s_combo_tap_who == who && combo_press_fresh(s_combo_tap, s_combo_tap_at, now));
        const int rolled = combo_rolled(&was, who, now, *(const int32_t *)(m + who + CHR_COMBO_COUNT));
        s_combo_tap = 0;
        s_combo_held = 0;
        s_combo_landing = who;
        sub_000A0610_gen();
        s_combo_landing = 0;
        if ((!want && !s_combo_held) || *(const uint32_t *)(m + who + CHR_STATE) != 1u) return;
        if (rolled) {
            s_combo = was;
            combo_slide_rolled(&s_combo, now, want);
            return;
        }
        memset(&s_combo, 0, sizeof s_combo);
        s_combo.who = who;
        s_combo.next = now + 1u;
        s_combo.grace = COMBO_GRACE;
        s_combo.want = want;
        s_combo.count = *(const int32_t *)(m + who + CHR_COMBO_COUNT);
        combo_note(m, who, COMBO_EV_LAND);
    }
}

extern void sub_0009B190_gen(void);
void sub_0009B190(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    const uint32_t who = g_ecx;
    if (who && s_combo.who == who && xbox_guest_span(who, 0x1178u) && xbox_guest_span(g_esp, 8u)
        && *(const uint32_t *)(m + g_esp + 4u) != JUMP_OFF_AN_EDGE) {
        /* on the ground, waiting for a slide that was not one going on */
        const int waited = s_combo.grace > 0 && !s_combo.roll && *(const uint32_t *)(m + who + CHR_STATE) <= 1u;
        memset(&s_combo, 0, sizeof s_combo);
        if (waited) combo_bank(m, who, COMBO_EV_NONE);
    }
    sub_0009B190_gen();
}

/* The boost button in a slide: the game takes the paint, starts a boost and
 * puts the slide away. Not with a pickup held, which the button then uses,
 * and a boost at a target is left alone. The rest is the next step's. */
static int combo_slide_boost_from(const uint8_t *m, uint32_t who)
{
    return who && s_combo.who == who && s_combo.live && combo_skater(m, who)
        && *(const uint32_t *)(m + who + CHR_SLIDE_FLAG) != 0
        && *(const uint32_t *)(m + who + CHR_BOOST_TIMER) == 0
        && *(const int32_t *)(m + who + CHR_ITEM) < 0;
}
static void combo_slide_boost(uint8_t *m, uint32_t who, int32_t had)
{
    const uint32_t stats = *(const uint32_t *)(m + who + CHR_STATS);
    int32_t *cans = (int32_t *)(m + who + CHR_CANS);
    if (*(const uint32_t *)(m + who + CHR_SLIDE_FLAG) != 0 || *(const uint32_t *)(m + who + CHR_BOOST_TIMER) == 0
        || *(const int32_t *)(m + who + CHR_BOOST_TARGET) != -1 || !xbox_guest_span(stats, 0x1D8u)) return;
    s_combo.boost = combo_boost_pay(cans, *(const int32_t *)(m + stats + 0x4Cu), had - *cans,
                                    recomp_cheat_infinite_cans_state());
}

typedef struct {
    uint32_t *buttons, was;     /* the pad's word, put back after the step */
    uint32_t slid, yaw;
    float speed, lean;
} ComboStep;

static int combo_slide_before(uint8_t *m, uint32_t who, ComboStep *st)
{
    const uint32_t now = xbox_guest_span(who, 0x1178u) ? *(const uint32_t *)(m + who + CHR_UPDATE) : 0;
    if (!combo_skater(m, who)) {
        if (who && s_combo.who == who) {        /* turned off, or a second player, in the middle of it */
            memset(&s_combo, 0, sizeof s_combo);
            if (now) combo_bank(m, who, COMBO_EV_END);
        }
        return 0;
    }
    if (s_combo.who == who && s_combo.next != now) {    /* not the update after the last one: over */
        memset(&s_combo, 0, sizeof s_combo);
        combo_bank(m, who, COMBO_EV_END);
    }
    st->buttons = combo_buttons(m, who);
    st->was = *st->buttons;
    st->slid = *(const uint32_t *)(m + who + CHR_SLIDE_FLAG);
    if (s_combo.who == who) {
        if (!st->slid && s_combo.live && s_combo.boost > 0
            && *(const uint32_t *)(m + who + CHR_BOOST_TIMER) != 0) {
            const float top = *(const float *)(m + *(const uint32_t *)(m + who + CHR_STATS)
                + STATS_MOVE(*(const uint32_t *)(m + who + CHR_INVINCIBLE) != 0) + MOVE_BOOST_SPEED);
            float *speed = (float *)(m + who + CHR_SPEED);
            if (top > *speed) *speed += (top - *speed) * s_combo.boost;
            *st->buttons |= BUTTON_SHUFFLE_NEW;
        } else if (!st->slid && s_combo.grace > 0 && (s_combo.want || (st->was & BUTTON_SHUFFLE)))
            *st->buttons |= BUTTON_SHUFFLE_NEW;
        else if (st->slid && s_combo.live) {
            if (s_combo.age < COMBO_TAP_GUARD) *st->buttons &= ~BUTTON_SHUFFLE_NEW;
            *(uint32_t *)(m + who + CHR_STICK_FREE) = 0;    /* else pushing on again ends it */
        }
    }
    st->yaw = *(const uint32_t *)(m + who + CHR_YAW);
    st->speed = *(const float *)(m + who + CHR_SPEED);
    st->lean = *(const float *)(m + who + CHR_LEAN);
    return 1;
}

static void combo_slide_after(uint8_t *m, uint32_t who, const ComboStep *st)
{
    const uint32_t now = *(const uint32_t *)(m + who + CHR_UPDATE);
    const uint32_t drv = *(const uint32_t *)(m + who + CHR_DRIVER), stats = *(const uint32_t *)(m + who + CHR_STATS);
    const uint32_t mv = stats + STATS_MOVE(*(const uint32_t *)(m + who + CHR_INVINCIBLE) != 0);
    float *speed = (float *)(m + who + CHR_SPEED);
    *st->buttons = st->was;
    if (*(const uint32_t *)(m + who + CHR_SLIDE_FLAG) != 0 && !st->slid) {
        const int on = s_combo.who == who && s_combo.roll;
        float *bleed = (float *)(m + who + CHR_SLIDE_DECEL);
        s_combo.who = who;
        s_combo.next = now + 1u;
        s_combo.count = *(const int32_t *)(m + who + CHR_COMBO_COUNT);
        if (on) {           /* no speed lost to the edge */
            *speed = st->speed;
            *bleed = s_combo.bleed;
            combo_slide_resume(&s_combo);
        } else
            combo_slide_begin(&s_combo, *speed, nv_window_pref_shuffle_speed());
        s_combo.bleed = *bleed;
        combo_note(m, who, on ? COMBO_EV_ROLL : COMBO_EV_SLIDE);
        return;
    }
    if (s_combo.who != who) return;
    s_combo.next = now + 1u;
    s_combo.count = *(const int32_t *)(m + who + CHR_COMBO_COUNT);
    if (*(const uint32_t *)(m + who + CHR_SLIDE_FLAG) == 0) {
        if (s_combo.live || --s_combo.grace <= 0) {
            const int what = s_combo.live ? COMBO_EV_END : COMBO_EV_NONE;
            memset(&s_combo, 0, sizeof s_combo);
            combo_bank(m, who, what);
        }
        return;
    }
    if (!s_combo.live || !xbox_guest_span(stats, 0x1D8u)) return;
    s_combo.age++;
    if (*(const int32_t *)(m + who + CHR_SLOPE) < -*(const int32_t *)(m + mv + MOVE_DOWN_FROM)) {
        if (*speed < st->speed) *speed = st->speed;
    } else if (s_combo.left > 0 && --s_combo.left == 0)
        combo_bank(m, who, COMBO_EV_END);       /* the slide goes on, with nothing to hold */
    if (*(const float *)(m + drv + DRV_STICK_PUSH) > 0 && !*(const uint32_t *)(m + who + CHR_TAG_OUTLINE)
        && !*(const uint32_t *)(m + who + CHR_SPRAY_LONG)
        && *(const int32_t *)(m + who + CHR_RAM) <= 0 && *(const int32_t *)(m + who + CHR_TIRED) <= 0) {
        const uint32_t to = *(const uint32_t *)(m + drv + DRV_STICK_ANGLE);
        *(uint32_t *)(m + who + CHR_YAW) = combo_turn(st->yaw, to,
            combo_turn_step(st->speed, *(const float *)(m + mv + MOVE_MOST_SPEED),
                            *(const float *)(m + mv + MOVE_TURN_BASE), *(const float *)(m + mv + MOVE_TURN_SPREAD),
                            nv_window_pref_shuffle_steer()));
        *(float *)(m + who + CHR_LEAN) = combo_lean(st->lean, st->yaw, to);
    }
}

/* One frame of skating. The table is the skater's, so the turn is put back
 * at once. */
extern void sub_000A0F10_gen(void);
static void skate_step(void);
void sub_000A0F10(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    const uint32_t who = g_ecx;
    ComboStep st;
    if (!combo_slide_before(m, who, &st)) { skate_step(); return; }
    skate_step();
    combo_slide_after(m, who, &st);
}
static void skate_step(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    const uint32_t who = g_ecx;
    const int pct = nv_window_pref_boost_steer();
    uint32_t stats;
    /* SHUFFLE: ENHANCED watches the slide across the game's own pass, and
     * COMBO has the SPEED row of it. */
    const int enh = shuffle_enhanced();
    const int shf = (enh || shuffle_combo()) && xbox_guest_span(who, 0x1178u) && boost_hold_skater(m, who);
    const uint32_t flag0 = shf ? *(const uint32_t *)(m + who + CHR_SLIDE_FLAG) : 0;
    const float lean0 = (shf && enh && flag0) ? *(const float *)(m + who + CHR_LEAN) : 0;
    /* SHUFFLE STEERING, on the rate itself: with a slide live, the pass
     * runs with the game's turn rate (the constant its two slide turns
     * read, port/shuffle.h) scaled by the row, and the constant is put
     * back after the pass, bit for bit -- the swap the boost turn below
     * makes on its table field, made on the slide's rate instead. The
     * entry pass is not swapped: the game's turns run ahead of its
     * entries, on a lean the entry is about to zero. */
    const int steer = (shf && enh && flag0) ? nv_window_pref_shuffle_steer() : 100;
    uint32_t rate_was = 0;
    const int rate_set = steer != 100 && xbox_guest_span(SHUFFLE_TURN_RATE_ADDR, 4u);
    if (rate_set) {
        float rate;
        rate_was = *(const uint32_t *)(m + SHUFFLE_TURN_RATE_ADDR);
        memcpy(&rate, &rate_was, 4);
        rate = shuffle_turn_rate(rate, steer);
        memcpy(m + SHUFFLE_TURN_RATE_ADDR, &rate, 4);
    }
    if (pct != 100 && boost_hold_skater(m, who) && *(const uint32_t *)(m + who + CHR_BOOST_TIMER) != 0
        && xbox_guest_span(stats = *(const uint32_t *)(m + who + CHR_STATS), 0x1D8u)) {
        float *turn = (float *)(m + stats + STATS_MOVE(*(const uint32_t *)(m + who + CHR_INVINCIBLE) != 0) + MOVE_BOOST_TURN);
        const float was = *turn;
        if (was > 0 && was < 1) {
            *turn = was * (float)pct / 100.0f;
            sub_000A0F10_gen();
            *turn = was;
            if (rate_set) *(uint32_t *)(m + SHUFFLE_TURN_RATE_ADDR) = rate_was;
            if (shf) shuffle_mover_after(m, who, flag0);
            if (shf && enh) shuffle_lean_after(m, who, flag0, lean0);
            return;
        }
    }
    sub_000A0F10_gen();
    if (rate_set) *(uint32_t *)(m + SHUFFLE_TURN_RATE_ADDR) = rate_was;
    if (shf) shuffle_mover_after(m, who, flag0);
    if (shf && enh) shuffle_lean_after(m, who, flag0, lean0);
}

/* Once a frame from the camera, whatever the skater is doing: on anything
 * but air the dash comes back. */
static void air_dash_frame(uint32_t who)
{
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t drv;
    if (who != s_air_who) return;
    if (*(const uint32_t *)(m + who + CHR_STATE) != 2u) air_dash_ready(&s_air_dash);
    s_air_item = *(const int32_t *)(m + who + CHR_ITEM) >= 0;
    if (!s_air_press) return;
    drv = *(const uint32_t *)(m + who + CHR_DRIVER);
    if (!nv_window_pref_air_dash() || !boost_hold_skater(m, who)
        || !(*(const uint32_t *)(m + drv + DRV_BUTTONS) & BUTTON_DASH)) s_air_press = 0;
    else if (s_air_press < 0xFFFFu) s_air_press++;
}

/* The menu's GRAFFITI CAMERA row and RECOMP_CAM_GRAFFITI: absent or 1
 * is the game's own behaviour. Read every call: the menu sets it live
 * (setenv), so a toggle applies from the next camera update. */
static int cam_graffiti_on(void)
{
    const char *e = encore_env_get("RECOMP_CAM_GRAFFITI");
    return !(e && e[0] == '0');
}

static void split_stack_sync(void);
extern void sub_000A5070_gen(void);
void sub_000A5070(void)
{
    static int on = -1;
    static uint32_t last[12];
    static double next;
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    uint32_t cam = g_ecx;
    if (on < 0) on = getenv("JSRF_CAM_LOG") != NULL;
    s_rcam_frames++;
    split_stack_sync();
    camwall_take_off((uint8_t *)(uintptr_t)m, cam);
    rcam_restore((uint8_t *)(uintptr_t)m, cam);     /* the game's own eye, for its update */
    /* The graffiti spot camera only, masked for this call when the
     * option is off: +0xE3C read as 0. Mode 9 (target lock) is left
     * alone. */
    uint32_t *gcam = NULL;
    uint32_t sprayed = 0;
    if (!cam_graffiti_on() && xbox_guest_span(cam, 0x240u)) {
        uint32_t who = ((const uint32_t *)(m + cam))[0x24 / 4];
        if (xbox_guest_span(who, 0x1000u) && cam_pad_steered(m, who)) {
            gcam = (uint32_t *)(uintptr_t)(m + who + CHR_GRAFFITI_CAM);
            sprayed = *gcam;
            *gcam = 0;
        }
    }
    sub_000A5070_gen();
    if (gcam) *gcam = sprayed;
    if (xbox_guest_span(cam, 0x240u))
        s_cam_mode_now = ((const uint32_t *)(m + cam))[0x208 / 4];
    {
      if (xbox_guest_span(cam, 0x240u)) {
          uint32_t who = ((const uint32_t *)(m + cam))[0x24 / 4];
          if (xbox_guest_span(who, 0x1000u))
              test_hooks_step((uint8_t *)(uintptr_t)(m + who));
      } }
    if (xbox_guest_span(cam, 0x240u)) {
        uint32_t who = ((const uint32_t *)(m + cam))[0x24 / 4];
        if (xbox_guest_span(who, 0x1000u)) {
            const float *chf = (const float *)(m + who);
            s_player_pos[0] = chf[0xCA4 / 4]; s_player_pos[1] = chf[0xCA8 / 4];
            s_player_pos[2] = chf[0xCAC / 4];
            ach_player_set(who);    /* not a plain store: refused while a load is in progress (row 1026 check 1) */
        }
    }
    if (xbox_guest_span(cam, 0x240u))
        boost_hold_frame(cam, ((const uint32_t *)(m + cam))[0x24 / 4]);
    if (xbox_guest_span(cam, 0x240u) && xbox_guest_span(((const uint32_t *)(m + cam))[0x24 / 4], 0x1000u))
        air_dash_frame(((const uint32_t *)(m + cam))[0x24 / 4]);
    if (xbox_guest_span(cam, 0x240u) && shuffle_combo())
        combo_slide_frame(m, ((const uint32_t *)(m + cam))[0x24 / 4]);
    save_menu_open_step();
    mission_at_step();
    find_proj_step();
    wide_reapply_step();
    if (xbox_guest_span(cam, 0x240u)) {
        uint32_t who = ((const uint32_t *)(m + cam))[0x24 / 4];
        if (xbox_guest_span(who, 0x1000u)) {
            /* The teleport no longer needs an autopilot to be set as well:
             * it was only ever called from inside that branch. */
            teleport_step((float *)(uintptr_t)(m + who));
            if (s_auto_n != 0)
                auto_step((const float *)(m + cam), (const float *)(m + who));
        }
    }
    if (!on || !xbox_guest_span(cam, 0x240u)) return;
    {
        const uint32_t *c = (const uint32_t *)(m + cam);
        const float *cf = (const float *)(m + cam);
        uint32_t tgt = c[0x24 / 4];          /* sub_00011BD0: the character it follows */
        uint32_t now[12];
        int i, changed = 0;
        now[0] = c[0x208 / 4]; now[1] = c[0x1E0 / 4]; now[2] = c[0x40 / 4];
        now[3] = c[0x98 / 4];  now[4] = c[0x1DC / 4];
        now[5] = now[6] = now[7] = now[8] = now[9] = now[10] = 0; now[11] = 0xFFFFFFFFu;
        if (xbox_guest_span(tgt, 0x1000u)) {
            const uint32_t *t = (const uint32_t *)(m + tgt);
            now[5] = t[0xE58 / 4]; now[6] = t[0xF18 / 4]; now[7] = t[0xEC8 / 4];
            now[8] = t[0xE38 / 4]; now[9] = t[0xE3C / 4];
            now[10] = t[CHR_TARGET_LOCK / 4]; now[11] = t[CHR_TARGET_ID / 4];
        }
        for (i = 0; i < 12; i++) if (now[i] != last[i]) changed = 1;
        if (changed || jsrf_now() >= next) {
            next = jsrf_now() + 1.0;
            fprintf(stderr, "[CAM] t=%.2f flip %u cam %08X mode=%u +1E0=%u +40=%08X +98=%u +1DC=%u | char %08X E58=%u F18=%u EC8=%u E38=%u E3C=%u FD4=%u FD8=%d | eye (%.1f %.1f %.1f) tgt (%.1f %.1f %.1f)%s\n",
                    jsrf_now(), nv2a_gl_flips(), cam, now[0], now[1], now[2], now[3], now[4],
                    tgt, now[5], now[6], now[7], now[8], now[9], now[10], (int32_t)now[11],
                    cf[0x44 / 4], cf[0x48 / 4], cf[0x4C / 4], cf[0x5C / 4], cf[0x60 / 4], cf[0x64 / 4],
                    changed ? "  <- changed" : "");
            fflush(stderr);
            memcpy(last, now, sizeof last);
        }
    }
}

/* ---- the camera's view kept out of walls (port/camera_walls.c) ------------
 * From spriteice's JSRF-PC (41f7a74, on 1be5158 / cba4717 / 4d82f70), which
 * works on the game's own camera; making the test once, on the published
 * eye, so that it covers the right stick's turn as well, is Miggas's way
 * (JSRF-Recomp, v312z).
 *
 * The game keeps its eye out of walls with one line, from what the camera
 * looks at to the eye, and only starts to when its smoothed eye's own move
 * crosses a surface (sub_000A5B60, 0xA5F88). Three things get past that:
 *  - the picture starts at the near plane, ahead of the eye and as wide as
 *    the projection, so a wall beside the eye cuts into it while the line
 *    stays clear, and more so the wider the screen;
 *  - a surface that comes between as the player moves leaves the eye
 *    behind it;
 *  - the right stick's turn (rcam_apply) moves the eye after the test.
 * So once the eye is final, turn and all, camwall_eye tests the rectangle
 * the picture starts at with the game's own line test, and moves the eye
 * across, or else in, until nothing cuts it. Only the drawn eye moves: the
 * game's comes back before the camera next runs (camwall_take_off), so its
 * smoothing, its following and the heading the skater steers by stay its
 * own.
 *
 * Only in modes 3, 4, 5 and 9. The line test sees the triangles the camera
 * asked for that frame, a box of 38 units round its target, and the update
 * asks only in those and 13 (sub_000A59B0, from the table at 0x215570). 13
 * is the graffiti camera: it looks at a spot on a wall, so a view kept off
 * that wall would come in to first person. Each camera keeps its own state,
 * for split screen.
 *
 * Off unless RECOMP_CAM_WALLS=1 (options.txt, or the menu's row, live).
 * RECOMP_CAM_WALLS_LOG=1 logs once a second what it did, how many lines it
 * asked and how long they took. */
#include "camera_walls.h"
#include "camera_walls_guest.h"

#define CAM_FOLLOWS        0x024u      /* the character it follows (sub_00011BD0) */
#define CAM_MODE           0x208u      /* the mode it is in */
#define CAM_EYE            0x20Cu      /* the working eye: the smoothed one, lifted */
#define CAM_TARGET         0x218u      /* the working target */
#define CHR_CAM_BEHIND     0xE5Cu      /* the camera back behind it, asked for */
#define DEV_CLASS          0x001E0F00u /* the graphics device the camera is set on (s_cam_dev) */
#define DEV_NEAR           0x40u       /* its near plane: where the view starts, ahead of the eye */
#define DEV_TAN_HALF       0x54u       /* tan of half its view's width (SetCamera, sub_00153FE0) */
#define VIEW_TALL          0.75        /* the frame's height over the width that angle spans */

static int s_cam_walls = -1;            /* -1: not read from the environment yet */
static uint32_t s_cam_walls_turn;       /* counts the menu's changes, so on again starts afresh */
static int cam_walls_on(void)
{
    int on = __atomic_load_n(&s_cam_walls, __ATOMIC_RELAXED);
    if (on < 0) {
        /* TURNS KEPT OUT OF WALLS (RECOMP_RCAM_WALLTEST) was a row of its
         * own until 0.7.0; a file that still has it on means this. */
        const char *e = getenv("RECOMP_CAM_WALLS"), *old = getenv("RECOMP_RCAM_WALLTEST");
        int want = (e && e[0] == '1') || (old && old[0] == '1'), unread = -1;
        /* Only over "not read": a menu change made meanwhile stands. */
        __atomic_compare_exchange_n(&s_cam_walls, &unread, want, 0,
                                    __ATOMIC_RELAXED, __ATOMIC_RELAXED);
        on = __atomic_load_n(&s_cam_walls, __ATOMIC_RELAXED);
    }
    return on;
}
int xbox_cam_walls(void) { return cam_walls_on(); }
void xbox_cam_walls_set(int on)
{
    __atomic_store_n(&s_cam_walls, on ? 1 : 0, __ATOMIC_RELAXED);
    __atomic_fetch_add(&s_cam_walls_turn, 1u, __ATOMIC_RELAXED);
}

static int cam_walls_mode(uint32_t mode)
{
    return mode == 3u || mode == 4u || mode == 5u || mode == 9u;
}

static void cam_walls_log(uint32_t cam, uint32_t mode, int turned, const struct camwall_did *did,
                          unsigned lines, double took)
{
    static const char *const by_text[] = {           /* camera_walls.h's CAMWALL_ */
        "clear, or easing back", "in, for the eye's line", "in, for a corner of the view",
        "no room for the corners", "across, for a corner of the view", "as near as it goes" };
    static double next, most_took;
    static unsigned most_lines;
    if (took > most_took) most_took = took;
    if (lines > most_lines) most_lines = lines;
    if (pad_now() < next) return;
    next = pad_now() + 1.0;
    fprintf(stderr, "[CAMWALL] t=%.2f camera %08X mode %u%s: eye at %.0f%%, %.2f across, %s | "
                    "most in a frame since the last line: %u lines, %.0f us\n",
            pad_now(), cam, mode, turned ? " turned" : "", did->share * 100, did->across,
            by_text[did->by], most_lines, most_took * 1e6);
    most_took = 0;
    most_lines = 0;
}

/* The camera just published: its eye kept out of walls. turned: the right
 * stick has turned it since the game's own test, so its line counts whatever
 * it meets. behind: the game put the camera back behind the player. */
static void cam_walls_apply(uint8_t *m, uint32_t cam, int turned, int behind)
{
    static int log = -1;
    struct camwall *w;
    struct camwall_did did;
    uint32_t mode;
    double half = 0, ahead = 0, squeeze, t0;
    unsigned lines;
    if (!cam_walls_on() || !xbox_guest_span(cam, 0x240u)) return;
    mode = *(const uint32_t *)(m + cam + CAM_MODE);
    /* One key for all four modes, whose eye runs on from one to the next, so
     * getting on a rail beside a wall does not jump the view; any other mode
     * starts it afresh. */
    w = camwall_for(cam, cam_walls_mode(mode) ? 2u * s_cam_walls_turn + 1u : 0u);
    if (!cam_walls_mode(mode)) return;
    if (behind) camwall_reset(w);
    /* The device, as the widescreen re-set checks it. Not set yet, the
     * view's size is not known, and only the eye's line is tested. */
    if (xbox_guest_span(s_cam_dev, DEV_TAN_HALF + sizeof(float))
     && *(const uint32_t *)(m + s_cam_dev) == DEV_CLASS) {
        half = *(const float *)(m + s_cam_dev + DEV_TAN_HALF);
        ahead = *(const float *)(m + s_cam_dev + DEV_NEAR);
    }
    squeeze = wide_proj() ? nv2a_wide_squeeze() : 1.0;
    if (log < 0) { const char *e = getenv("RECOMP_CAM_WALLS_LOG"); log = e && e[0] == '1'; }
    t0 = log ? jsrf_now() : 0;
    lines = camwall_put_on(m, cam, w, turned, ahead, ahead * half / squeeze,
                           ahead * half * VIEW_TALL, &did);
    if (log) cam_walls_log(cam, mode, turned, &did, lines, jsrf_now() - t0);
}
/* ---- the right-stick camera made on the game's own camera -----------------
 * In the modes that work their eye out from one they keep (rcam_keeps;
 * port/rcam_turn.h):
 *  - before the post step (sub_000A6100, which jumps to sub_000A5B60) the
 *    right stick and the screen's drags turn the smoothed eye the camera
 *    keeps between frames (+0x1E4) round the skater (+0xCA4). sub_000A5B60
 *    works this frame's eye (+0x20C) out from it with its own line test (the
 *    follow camera's walls, above), so the turned eye is wall-tested like
 *    any other. Nothing here eases the turn back: skating, the game keeps
 *    the eye 33 to 38 units off on the line it was on, so it trails in
 *    behind as they move and stays while they stand; on a wall or a rail it
 *    also turns it slowly behind them. With STAYS PUT the eye is put back
 *    in the direction held, every frame;
 *  - after the post step the tilt goes on this frame's eye only (nothing
 *    in the follow modes reads +0x20C back), tested with the same line
 *    test from the target and brought in to what it meets, or left off for
 *    the frame where that leaves no room;
 *  - the heading the skater steers by (+0x228) is published by the game
 *    from the turned camera, so turning steers where it looks with nothing
 *    more. LOOK ONLY holds the published heading through rcam_restore and
 *    rcam_apply while a turn is made with the movement stick held
 *    (rcam_hold_step), until the view has come back to it.
 * A turn made of the picture in another mode is carried over to the kept
 * eye when one of these begins, so landing on a rail does not jump the view.
 * Only the camera of a skater the pad moves (cam_pad_steered, as for the
 * graffiti camera), and not one moved by another player's pad: the right
 * stick is the first pad's. What is not yet seen on a device, and the log is
 * for: that +0x1E4 keeps a turn from one frame to the next (the first turn
 * logs the kept eye's distance and height from the skater; the per-frame log
 * shows whether it stays turned), and that the line test run again from here
 * is as safe as it is for the camera walls. Turning the kept eye before mode
 * 3's post step is ReJet's idea (see NOTICE); the code, the other modes, the
 * tilt test and the hold are this port's own.
 * JSRF_RCAM_LOG=1 logs it ten times a second ([RCAMKEPT]). */
#define CAM_KEPT_EYE      0x1E4u      /* the smoothed eye sub_000A5B60 works the frame's eye out from */
#define CAM_HEADING       0x228u      /* the heading the skater steers by */
#define CHR_POS           0xCA4u      /* the skater's position */
#define RCAM_TILT_MARGIN  0.5         /* world units the tilted eye stops short of what it meets */
#define RCAM_TILT_LEAST   2.0         /* and never nearer the target than this */

static RcamHold s_rw_hold;
static uint32_t s_rw_hold_cam;     /* the camera the hold is for */
static double s_rw_next_log;

/* A turn's end, in the game's units: the view this close to the heading held
 * has come back to it. */
#define RCAM_HELD_BACK    0x400

/* Which pad moves the skater camera cam follows: 1 to 3 is another
 * player's. */
static int rcam_other_pad(const uint8_t *m, uint32_t cam)
{
    uint32_t w, pad;
    if (!xbox_guest_span(cam, 0x240u)) return 0;
    w = *(const uint32_t *)(m + cam + CAM_FOLLOWS);
    if (!xbox_guest_span(w, 0x1000u) || !cam_pad_steered(m, w)) return 0;
    pad = *(const uint32_t *)(m + *(const uint32_t *)(m + w + CHR_DRIVER) + DRV_PAD);
    return pad >= 1u && pad <= 3u;
}
static int rcam_kept(const uint8_t *m, uint32_t cam, uint32_t *who)
{
    uint32_t w;
    if (rcam_picture_only() || !xbox_guest_span(cam, 0x240u)) return 0;
    if (!rcam_keeps(*(const uint32_t *)(m + cam + CAM_MODE))) return 0;
    w = *(const uint32_t *)(m + cam + CAM_FOLLOWS);
    if (!xbox_guest_span(w, 0x1000u) || !cam_pad_steered(m, w) || rcam_other_pad(m, cam)) return 0;
    *who = w;
    return 1;
}

/* The game's line test from a to b, as camera_walls makes it, with the
 * registers the caller's code may still read put back after. */
static double rcam_line_open(uint32_t cam, const float a[3], const float b[3])
{
    const uint32_t sv_eax = g_eax, sv_ecx = g_ecx, sv_edx = g_edx;
    double da[3], db[3], open;
    int k;
    for (k = 0; k < 3; k++) { da[k] = a[k]; db[k] = b[k]; }
    g_esp -= CAM_WALL_LOCALS + CAM_WALL_ENDS;
    open = camwall_game_line(cam, g_esp, da, db);
    g_esp += CAM_WALL_LOCALS + CAM_WALL_ENDS;
    g_eax = sv_eax; g_ecx = sv_ecx; g_edx = sv_edx;
    return open;
}

static int rcam_kept_held(uint32_t cam, int32_t *heading)
{
    if (!s_rw_hold.holding || cam != s_rw_hold_cam) return 0;
    *heading = s_rw_hold.heading;
    return 1;
}

/* Before the post step: the turn, on the eye the camera keeps. 1 when it
 * asked the game to put the camera straight behind. */
static int rcam_kept_pre(uint8_t *m, uint32_t cam)
{
    const float dt = 1.0f / 60.0f;      /* one post step a game frame, per camera */
    static uint32_t said_cam;
    uint32_t who;
    int how;
    float turn, by, *kept;
    const float *at;
    if ((how = rcam_mode()) <= 0 || !rcam_kept(m, cam, &who)) {
        /* Off, or out of these modes: a hold made there ends, so a target
         * lock or a scene steers by its own heading. */
        if (cam == s_rw_hold_cam) s_rw_hold.holding = 0;
        return 0;
    }
    rcam_take_drag();
    if (rcam_aimed(s_rcam.mode)) {      /* what was turned there stays there */
        s_rcam.yaw = s_rcam.pitch = 0.0f;
        s_rcam.stay.set = 0;
    }
    if (s_rcam.lt || s_rcam.behind) {
        /* The L trigger asks the game by itself; the double tap asks as it
         * does, and the post step answers. */
        const int ask = s_rcam.behind && !s_rcam.lt;
        if (ask) *(uint32_t *)(m + who + CHR_CAM_BEHIND) = 1u;
        rcam_let_go();
        s_rw_hold.holding = 0;
        return ask;
    }
    turn = rcam_stick_yaw(dt) + s_rcam.drag_yaw;
    s_rcam.drag_yaw = 0.0f;
    kept = (float *)(m + cam + CAM_KEPT_EYE);
    at = (const float *)(m + who + CHR_POS);
    if (nv_window_pref_rstick_stays()) {
        by = rcam_stay_step(&s_rcam.stay, turn, rcam_heading(kept, at));
    } else {
        s_rcam.stay.set = 0;
        by = turn + s_rcam.yaw;         /* and what another mode's picture was turned by */
    }
    s_rcam.yaw = 0.0f;
    if (by != 0.0f) {
        /* A kept eye that is not off to the side of the skater at a
         * follow camera's sort of distance is not one to turn: it stays
         * as the game left it, and the log says where it was. */
        const float dx = kept[0] - at[0], dy = kept[1] - at[1], dz = kept[2] - at[2];
        const float across = sqrtf(dx * dx + dz * dz), d = sqrtf(dx * dx + dy * dy + dz * dz);
        if (!(across > 1.0f && d < 500.0f)) {
            static int said;
            if (!said++)
                fprintf(stderr, "[RCAMKEPT] t=%.2f camera %08X: the kept eye at +0x1E4 (%.1f %.1f %.1f) is %.1f from the skater: not turned\n",
                        jsrf_now(), cam, kept[0], kept[1], kept[2], d);
            s_rcam.stay.set = 0;
            return 0;
        }
        if (cam != said_cam) {
            said_cam = cam;
            fprintf(stderr, "[RCAMKEPT] t=%.2f turning camera %08X (skater %08X) on the game's own camera: "
                    "its kept eye at +0x1E4 is %.1f from the skater, %.1f above\n",
                    jsrf_now(), cam, who, d, dy);
        }
    }
    if (how == 2) {
        const int32_t hd = *(const int32_t *)(m + cam + CAM_HEADING);
        const int was = s_rw_hold.holding, off = (int16_t)(uint16_t)(hd - s_rw_hold.heading);
        if (was && turn == 0.0f && !s_rcam.stay.set && off > -RCAM_HELD_BACK && off < RCAM_HELD_BACK)
            s_rw_hold.holding = 0;      /* the view is back behind the way they go */
        s_rw_hold_cam = cam;
        if (rcam_hold_step(&s_rw_hold, turn != 0.0f, s_rcam.moving, 0, hd) && !was) {
            static int said;
            if (!said++)
                fprintf(stderr, "[RCAMKEPT] t=%.2f LOOK ONLY: heading held at %d while the left stick stays held\n",
                        jsrf_now(), s_rw_hold.heading);
        }
    } else {
        s_rw_hold.holding = 0;
    }
    if (by != 0.0f)
        rcam_turn_about(kept, at, by);
    return 0;
}

/* After it: the tilt on the frame's eye, kept out of walls. */
static void rcam_kept_post(uint8_t *m, uint32_t cam)
{
    const float dt = 1.0f / 60.0f;
    uint32_t who;
    float *eye, tilted[3], pitch, tilt;
    const float *tgt;
    double open = 1.0;
    int fits = 1;
    if (rcam_mode() <= 0 || !rcam_kept(m, cam, &who)) return;
    eye = (float *)(m + cam + CAM_EYE);
    tgt = (const float *)(m + cam + CAM_TARGET);
    tilt = rcam_stick_pitch(dt) + s_rcam.drag_pitch;
    s_rcam.drag_pitch = 0.0f;
    if (s_rcam.lt) {
        s_rcam.pitch = 0.0f;
    } else if (tilt != 0.0f) {
        s_rcam.pitch += tilt;
    } else if (!nv_window_pref_rstick_stays()) {
        /* The game's camera knows nothing of the tilt, so it trails off
         * here, at the pace the turn does. */
        const float dx = eye[0] - tgt[0], dz = eye[2] - tgt[2];
        s_rcam.pitch = rcam_trail(s_rcam.pitch, s_rcam.moved, sqrtf(dx * dx + dz * dz));
    }
    rcam_limit_pitch();
    pitch = s_rcam.pitch;
    if (pitch != 0.0f) {
        memcpy(tilted, eye, sizeof tilted);
        rcam_tilt_about(tgt, tilted, pitch, RCAM_EL_MIN, RCAM_EL_MAX);
        open = rcam_line_open(cam, tgt, tilted);
        fits = rcam_pull_in(tgt, tilted, open, RCAM_TILT_MARGIN, RCAM_TILT_LEAST);
        if (fits) memcpy(eye, tilted, sizeof tilted);
    }
    if (rcam_log_on() && jsrf_now() >= s_rw_next_log) {
        const float *kept = (const float *)(m + cam + CAM_KEPT_EYE), *at = (const float *)(m + who + CHR_POS);
        s_rw_next_log = jsrf_now() + 0.1;
        fprintf(stderr, "[RCAMKEPT] t=%.2f camera %08X mode %u | stick %.2f %.2f lt %d moving %d | pitch %.1f open %.2f%s | stays %d at %.1f | "
                "kept eye (%.2f %.2f %.2f) skater (%.2f %.2f %.2f) eye (%.2f %.2f %.2f) | heading %d held %d at %d\n",
                jsrf_now(), cam, *(const uint32_t *)(m + cam + CAM_MODE), s_rcam.rx, s_rcam.ry, s_rcam.lt, s_rcam.moving,
                pitch * 57.29578f, open, fits ? "" : " (no room: untilted)", s_rcam.stay.set, s_rcam.stay.at * 57.29578f,
                kept[0], kept[1], kept[2], at[0], at[1], at[2],
                eye[0], eye[1], eye[2], (int)*(const int32_t *)(m + cam + CAM_HEADING),
                s_rw_hold.holding, s_rw_hold.heading);
    }
}

/* ---- D8: FIELD OF VIEW --------------------------------------------------
 * No row since 0.7.0: by our reading it does not do what it says as
 * built, so it waits for a rebuild, and a saved fov= is left in the
 * file and not read. RECOMP_FOV still sets it, for that work
 * (port/fov_scale.h has the maths). The
 * scaling itself is done on the camera device the camera was last
 * set on (s_cam_dev), at this hook, which already sees the published
 * eye: after the game publishes, the device's angle (+0x48) and its
 * tan (+0x54) are replaced by the chosen field of view's, so the
 * projection build and the culling build draw and cull the wider
 * (or narrower) view; before the game next runs, what it had is put
 * back, the published eye's own discipline (camwall_take_off), so
 * its camera work -- and anything else that reads the device -- sees
 * its own stock values, and the preset constants at 0x2153AC and
 * 0x2153D4 are never written at all. At 75 nothing is put on: the
 * stock projection, bit for bit. Put on before cam_walls_apply, so
 * the view kept out of walls is tested at the width actually drawn.
 * Whether the lock-on and graffiti cameras frame correctly at 90 is
 * a hardware check, owed while the console is down. */
#define DEV_FOV_ANGLE      0x48u       /* the field of view itself, 0x10000 to a turn (SetCamera) */

static volatile int s_fov_deg = -1;   /* -1 = unpushed */

void encore_fov_set(int deg)
{
    __atomic_store_n(&s_fov_deg, jsrf_fov_clamp(deg), __ATOMIC_RELEASE);
}

int encore_fov_value(void)
{
    int d = __atomic_load_n(&s_fov_deg, __ATOMIC_ACQUIRE);
    if (d < 0) {
        d = jsrf_fov_clamp(getenv("RECOMP_FOV") ? atoi(getenv("RECOMP_FOV")) : FOV_STOCK);
        __atomic_store_n(&s_fov_deg, d, __ATOMIC_RELEASE);
    }
    return d;
}

static struct {
    uint32_t dev;
    int on;
    float game_tan, our_tan;
    uint32_t game_angle, our_angle;
} s_fov_put;

/* Review 3 (row 1093): a stage change forgets a put-on FOV. The
 * device it scaled dies with the old stage, and fov_take_off runs
 * at the next camera update: it would otherwise write the game's
 * own values back into whatever now sits at the address. */
static void fov_forget(void)
{
    s_fov_put.on = 0;
}

/* The game's own angle and tan back on the device, unless something
 * else has changed them since they were scaled. */
static void fov_take_off(uint8_t *m)
{
    float *tanp;
    uint32_t *angp;
    if (!s_fov_put.on) return;
    s_fov_put.on = 0;
    /* Review 3 (row 1093): the swapfix pattern -- the device word
     * and both fields are touched only while the pages are
     * actually readable and the word still names the graphics
     * device. A span check alone let this write the game's values
     * back into a torn-down (or reused) device after a stage
     * change. The span covers the angle word too (0x48 + 4 <
     * 0x54 + 4). */
    if (!xbox_guest_readable(s_fov_put.dev, DEV_TAN_HALF + sizeof(float))
     || *(const uint32_t *)(m + s_fov_put.dev) != DEV_CLASS) return;
    tanp = (float *)(m + s_fov_put.dev + DEV_TAN_HALF);
    angp = (uint32_t *)(m + s_fov_put.dev + DEV_FOV_ANGLE);
    if (*tanp == s_fov_put.our_tan) *tanp = s_fov_put.game_tan;
    if (*angp == s_fov_put.our_angle) *angp = s_fov_put.game_angle;
}

/* The chosen field of view onto the device the camera was last set
 * on, if that is the device it looks like. */
static void fov_put_on(uint8_t *m)
{
    int deg = encore_fov_value();
    float *tanp;
    uint32_t *angp;
    if (deg == FOV_STOCK) return;
    if (!xbox_guest_readable(s_cam_dev, DEV_TAN_HALF + sizeof(float))
     || *(const uint32_t *)(m + s_cam_dev) != DEV_CLASS) return;
    tanp = (float *)(m + s_cam_dev + DEV_TAN_HALF);
    angp = (uint32_t *)(m + s_cam_dev + DEV_FOV_ANGLE);
    s_fov_put.dev = s_cam_dev;
    s_fov_put.game_tan = *tanp;
    s_fov_put.game_angle = *angp;
    *tanp = jsrf_fov_scaled_tan(*tanp, deg);
    *angp = jsrf_fov_scaled_angle(*angp, deg);
    s_fov_put.our_tan = *tanp;
    s_fov_put.our_angle = *angp;
    s_fov_put.on = 1;
}

/* The follow camera's post step, with the right stick's turn before it and
 * its tilt after. */
static int s_rcam_put_behind;   /* a double tap has the camera straight behind this frame */
extern void sub_000A6100_gen(void);
void sub_000A6100(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t cam = g_ecx;
    if (rcam_kept_pre(m, cam)) s_rcam_put_behind = 1;
    sub_000A6100_gen();
    rcam_kept_post(m, cam);
}

/* ---- camera call counters (JSRF_CAM_LOG=1): which camera methods and mode
 * handlers actually run, printed every two seconds from the poser. */
static unsigned long jsrf_camcnt[18];
static const uint32_t jsrf_camva[18] = { 0x000A28B0u, 0x000A2960u, 0x000A3A70u, 0x000A3BD0u, 0x000A3D10u, 0x000A59B0u, 0x000A58B0u, 0x000A58C0u, 0x000A58E0u, 0x000A3E50u, 0x000A4100u, 0x000A5A00u, 0x000A5A70u, 0x000A5AC0u, 0x000A5AF0u, 0x000A4890u, 0x000A4D80u, 0x000A4C30u };
extern void sub_000A28B0_gen(void);
/* The camera's publication (see the camera on the right stick, above): what
 * was turned put back first, the turn made again after. */
void sub_000A28B0(void)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t cam = g_ecx, who = 0, asked = 0;
    jsrf_camcnt[0]++;
    camwall_take_off(m, cam);       /* last put on, first taken off */
    fov_take_off(m);
    rcam_restore(m, cam);
    rcam_frame(m, cam);
    s_rcam_put_behind = 0;
    if (xbox_guest_span(cam, 0x240u)) {
        who = *(uint32_t *)(m + cam + CAM_FOLLOWS);
        if (xbox_guest_span(who, 0x1000u)) asked = *(uint32_t *)(m + who + CHR_CAM_BEHIND);
    }
    sub_000A28B0_gen();
    fov_put_on(m);                  /* D8: the projection at the chosen field of view */
    rcam_apply(m, cam);
    cam_walls_apply(m, cam, rcam_turned(cam),
                    s_rcam_put_behind || (asked && !*(uint32_t *)(m + who + CHR_CAM_BEHIND)));
}
static void split_stack_view(int in);
extern void sub_000A2960_gen(void);
void sub_000A2960(void)
{
    const uint32_t cam = g_ecx;
    jsrf_camcnt[1]++;
    split_stack_view(1);
    /* AIR DASH: the boost's blur for its burst */
    air_burst_seen(s_air_burst && xbox_guest_span(cam, 0x240u)
                   ? *(const uint32_t *)((const uint8_t *)g_xbox_mem_offset + cam + CAM_FOLLOWS) : 0,
                   sub_000A2960_gen);
    split_stack_view(0);
}
extern void sub_000A3A70_gen(void);
void sub_000A3A70(void) { jsrf_camcnt[2]++; sub_000A3A70_gen(); }
extern void sub_000A3BD0_gen(void);
void sub_000A3BD0(void) { jsrf_camcnt[3]++; sub_000A3BD0_gen(); }
extern void sub_000A3D10_gen(void);
void sub_000A3D10(void) { jsrf_camcnt[4]++; sub_000A3D10_gen(); }
extern void sub_000A59B0_gen(void);
void sub_000A59B0(void) { jsrf_camcnt[5]++; sub_000A59B0_gen(); }
extern void sub_000A58B0_gen(void);
void sub_000A58B0(void) { jsrf_camcnt[6]++; sub_000A58B0_gen(); }
extern void sub_000A58C0_gen(void);
void sub_000A58C0(void) { jsrf_camcnt[7]++; sub_000A58C0_gen(); }
extern void sub_000A58E0_gen(void);
void sub_000A58E0(void) { jsrf_camcnt[8]++; sub_000A58E0_gen(); }
extern void sub_000A3E50_gen(void);
void sub_000A3E50(void) { jsrf_camcnt[9]++; sub_000A3E50_gen(); }
extern void sub_000A4100_gen(void);
void sub_000A4100(void) { jsrf_camcnt[10]++; sub_000A4100_gen(); }
extern void sub_000A5A00_gen(void);
void sub_000A5A00(void) { jsrf_camcnt[11]++; sub_000A5A00_gen(); }
extern void sub_000A5A70_gen(void);
void sub_000A5A70(void) { jsrf_camcnt[12]++; sub_000A5A70_gen(); }
extern void sub_000A5AC0_gen(void);
void sub_000A5AC0(void) { jsrf_camcnt[13]++; sub_000A5AC0_gen(); }
extern void sub_000A5AF0_gen(void);
void sub_000A5AF0(void) { jsrf_camcnt[14]++; sub_000A5AF0_gen(); }
extern void sub_000A4890_gen(void);
void sub_000A4890(void) { jsrf_camcnt[15]++; sub_000A4890_gen(); }
extern void sub_000A4D80_gen(void);
void sub_000A4D80(void) { jsrf_camcnt[16]++; sub_000A4D80_gen(); }
extern void sub_000A4C30_gen(void);
void sub_000A4C30(void) { jsrf_camcnt[17]++; sub_000A4C30_gen(); }
static void jsrf_cam_counts(void)
{
    static int on = -1; static double next;
    int i; char line[1024]; int len = 0;
    if (on < 0) on = getenv("JSRF_CAM_LOG") != NULL;
    if (!on || jsrf_now() < next) return;
    next = jsrf_now() + 2.0;
    len += snprintf(line + len, sizeof line - len, "[CAMCNT] t=%.1f", jsrf_now());
    for (i = 0; i < (int)(sizeof jsrf_camcnt / sizeof jsrf_camcnt[0]); i++)
        if (jsrf_camcnt[i])
            len += snprintf(line + len, sizeof line - len, " %05X:%lu", jsrf_camva[i], jsrf_camcnt[i]);
    fprintf(stderr, "%s\n", line); fflush(stderr);
}

/* ---- The brake sparks: sub_0014C410 with the console's rsqrtss -----------
 *
 * Braking (the stick forward, then back) throws red sparks and smoke from the
 * skates. Here, as in xemu, they came out only now and then, and stayed at a
 * fixed spot instead of following the skates; on the console and in
 * Cxbx-Reloaded they come every time. Miggas found why, in JSRF-Recomp
 * (https://github.com/Miggas/JSRF-Recomp, its v125-v127): the console's
 * Pentium III answers rsqrtss with a 12-bit approximation, and the lifter --
 * like xemu -- computes 1/sqrt(x) exactly. One site needs the console's value:
 * the rsqrtss in sub_0014C410, which normalises the vector at edx into ecx
 * (x, y, z each times 1/sqrt(x^2 + y^2 + z^2)). Approximating the other sites
 * as well broke geometry and shading in his tests, so only this one is.
 *
 * The body below is the generated one, statement for statement, but for that
 * instruction, which gives the Pentium III's result bit for bit on any host
 * (sse_p3.h, his table). RECOMP_SSE_P3=0: the exact value, as before.
 * (Ported from upstream JetSetRadioFuture-Unleashed 68032c2, v0.6.3. This
 * tree's generated code spells the registers bare -- eax/xmm0 and friends
 * are #defines in recomp_types.h, active only in generated files -- so the
 * body below uses the g_ globals those defines name: same registers, same
 * statements.)
 */
#include "sse_p3.h"
extern void sub_0014C410_gen(void);
static int sse_p3_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RECOMP_SSE_P3");
        on = !(e && *e == '0');
        fprintf(stderr, "[SSE] the brake sparks' vector normalise (sub_0014C410): %s\n",
                on ? "the console's rsqrtss" : "exact 1/sqrt (RECOMP_SSE_P3=0)");
    }
    return on;
}
static float rsqrtss_p3(float x)
{
    uint32_t u;
    memcpy(&u, &x, 4);
    u = p3_rsq_bits(u);
    memcpy(&x, &u, 4);
    return x;
}
void sub_0014C410(void)
{
    if (!sse_p3_on()) { sub_0014C410_gen(); return; }
    g_xmm0 = XMM_SCALAR(MEMF(g_edx));                                        /* movss */
    g_xmm1 = XMM_SCALAR(MEMF(g_edx + 4));                                    /* movss */
    g_xmm2 = XMM_SCALAR(MEMF(g_edx + 8));                                    /* movss */
    g_xmm4.f[0] = g_xmm0.f[0];                                               /* movss */
    g_xmm0.f[0] = g_xmm0.f[0] * g_xmm0.f[0];                                   /* mulss */
    g_xmm5.f[0] = g_xmm1.f[0];                                               /* movss */
    g_xmm1.f[0] = g_xmm1.f[0] * g_xmm1.f[0];                                   /* mulss */
    g_xmm6.f[0] = g_xmm2.f[0];                                               /* movss */
    g_xmm2.f[0] = g_xmm2.f[0] * g_xmm2.f[0];                                   /* mulss */
    g_xmm0.f[0] = g_xmm0.f[0] + g_xmm1.f[0];                                   /* addss */
    g_xmm0.f[0] = g_xmm0.f[0] + g_xmm2.f[0];                                   /* addss */
    g_xmm0.f[0] = rsqrtss_p3(g_xmm0.f[0]);                                   /* rsqrtss */
    g_xmm4.f[0] = g_xmm4.f[0] * g_xmm0.f[0];                                   /* mulss */
    g_xmm5.f[0] = g_xmm5.f[0] * g_xmm0.f[0];                                   /* mulss */
    g_xmm6.f[0] = g_xmm6.f[0] * g_xmm0.f[0];                                   /* mulss */
    MEMWF(g_ecx, g_xmm4.f[0]);                                               /* movss */
    MEMWF(g_ecx + 4, g_xmm5.f[0]);                                           /* movss */
    MEMWF(g_ecx + 8, g_xmm6.f[0]);                                           /* movss */
    g_esp += 4; return;                                                    /* ret */
}


/* ---- The HUD styles: NTSC interface -----------------------------------
 * PR #19's kit and menu, with the interface shape the hudlog2 flight
 * proved instead of node-local fields: four producers (health, gauge,
 * spray, boost icon), each a one-argument thiscall caught through the
 * manual lookup; state read on the game thread from the character
 * object reached through the producer node's player identity and the
 * session/manager lookup. The interoperability constants are built
 * in below, like the widescreen producer table and the cheat and
 * camera fields, so DECK (the default) works out of
 * the box with no local configuration. Only the proven pieces are
 * redrawn (health, cans and cap, gauge, boosting and ready); the
 * rest of the HUD stays the game's own, never faked. Only the
 * proven draw pass is ever skipped (other passes call through,
 * preserving their node writes); a hidden piece, a failed lookup,
 * or more than one player identity in the freshness window calls
 * through too (split = Classic, after at most the frame that first
 * shows the second identity). The snapshot crosses to the renderer
 * through a sequence lock.
 *
 * The scoring pieces ride the same seam. The score itself is read
 * from the character field the trick scoring functions credit (the
 * guest score node is silent in free skate, so there is nothing to
 * skip; its mission behaviour is unflown, and the plate's visibility
 * follows the core's freshness instead). The combo trio's node draw
 * and the trick-name/count node's draw are caught the same way: the
 * session's base, multiplier and accumulated fields read at the trio
 * draw, the node's own +0x114 fade published with them (never
 * +0x11C, which is only an ease-in). The combo's total is not read there
 * but added up trick by trick, at the setter's combo case (CASE=2), which
 * the game's trick scorers call once each (hud_streak.h). The trick count is
 * consumed in a wrapper on the four-case setter at its count case
 * (CASE=1), from the session field the hub writes just before the
 * setter runs; it is never sampled from the count node, which the
 * pause map reuses for the soul total. The guest trio draw is
 * skipped only in Deck while visible; the guest count draw only in
 * Deck while the consumed count is what the host is showing.
 *
 * The numbers shown come from the game's own stat getter wherever it
 * can be called: the function the game's popups read their values
 * through, called here on the player's session the way they call it.
 * A field offset found by hand can be wrong on this disc (the score
 * plate read +0xFA8 and stayed silent); the getter answers with what
 * the game itself would show, so the score, the combo's points,
 * multiplier and running total, the trick count and the held item are
 * the getter's. The hand-found fields stay as a cross-check: with
 * RECOMP_DK_HUD_LOG=1 all seventeen stats are logged beside them
 * whenever one changes, and each finished combo's two candidate totals
 * (the running total, and accumulated + base x multiplier) are graded
 * against what the score actually gained.
 *
 * Deck also draws its own of some of the game's popups, caught at their
 * draw the same way: the graffiti soul's "GET No. N" (with the 3D title
 * the game shows beside it). A popup's own fields are read only where the
 * game's own count agrees with them (port/hud_rules.h decides), so an
 * offset that is wrong on this disc leaves the game's popup drawing. */
#include "hud_rules.h"
#include "hud_talk.h"
#include "hud_box.h"
#include "hud_page.h"
#include "hud_split.h"
#include "soul_live.h"              /* the live soul indicator's reading and state */
#include "hud_skip.h"
#include "hud_streak.h"
#include "hud_name.h"
enum { HUD_HEALTH, HUD_GAUGE, HUD_SPRAY, HUD_BOOST, HUD_PIECES };
enum { LK_FLOOR, LK_END, LK_MGR, LK_MGR_NEED, LK_TABLE, LK_ID_MAX,
       LK_SES_NEED, LK_SES_CID, LK_SES_BITS, LK_HOLD_NEED, LK_HOLD_CHR,
       LK_CHR_NEED, LK_DRAW_PASS, LK_BOOST_COST, LK_N };
enum { FL_HP, FL_HPMAX, FL_CANS, FL_CAP, FL_READY, FL_TIMER, FL_GAUGE,
       FL_GAUGEMAX, FL_SCORE, FL_N };
/* The built-in interface for the one program this port accepts (the
 * standalone NTSC disc, see xbe_check.c), in the same spirit as the
 * widescreen producer table and the cheat and camera fields above:
 * interoperability constants in the port's own code, no game code,
 * art or text. Per piece: producer address, node id offset,
 * visibility mask. The lookup: pointer floor, memory end, manager
 * address, manager need, table offset, id limit, session need,
 * session character-id, session bits, holder need, holder
 * character, character need, draw pass, boost cost in cans. The
 * fields: health, health max, cans, cap, ready raw, boost timer,
 * gauge, gauge max, score. There is no options.txt override: the old
 * local interface keys are ignored, so a stale or malformed local
 * config cannot break the HUD, and Remade works out of the box.
 * xbox_hud_known still proves the whole shape before any of it is
 * followed, so a bad edit here fails closed to Classic. */
static const uint32_t k_hud_prod[HUD_PIECES][3] = {
    [HUD_HEALTH] = { 0x1060B0u, 0x2B4u, 0x80000000u },
    [HUD_GAUGE] = { 0x10D480u, 0x1D8u, 0x2000000u },
    [HUD_SPRAY] = { 0x10DC60u, 0x100u, 0x4000000u },
    [HUD_BOOST] = { 0x109B70u, 0xB4u, 0x8000000u },
};
static const uint32_t k_hud_lookup[LK_N] = {
    [LK_FLOOR] = 0x10000u,
    [LK_END] = 0x4000000u,
    [LK_MGR] = 0x22FCE0u,
    [LK_MGR_NEED] = 0x7868u,
    [LK_TABLE] = 0x98u,
    [LK_ID_MAX] = 0x1DF4u,
    [LK_SES_NEED] = 0x16E0u,
    [LK_SES_CID] = 0x16B8u,
    [LK_SES_BITS] = 0x16ACu,
    [LK_HOLD_NEED] = 0x28u,
    [LK_HOLD_CHR] = 0x24u,
    [LK_CHR_NEED] = 0xFE0u,
    [LK_DRAW_PASS] = 0x0u,
    [LK_BOOST_COST] = 0xAu,
};
static const uint32_t k_hud_fields[FL_N] = {
    [FL_HP] = 0xF98u,
    [FL_HPMAX] = 0xF9Cu,
    [FL_CANS] = 0xFA0u,
    [FL_CAP] = 0xFA4u,
    [FL_READY] = 0xFB4u,
    [FL_TIMER] = 0xE60u,
    [FL_GAUGE] = 0xCD4u,
    [FL_GAUGEMAX] = 0xCD8u,
    [FL_SCORE] = 0xFA8u,
};
/* The scoring pieces: the trio node's draw and the trick-name/count
 * node's draw (producer address, node id offset, visibility mask, in
 * the core table's shape), and the session/node offsets they and the
 * setter wrapper read: the session's count, base, multiplier and
 * accumulated fields, the session slots the setter stores the two
 * nodes in, and the nodes' fade/alpha fields. Validated separately
 * in xbox_hud_known, so a bad edit here disables only the scoring
 * pieces, never the proven core. */
enum { SC_TRIO, SC_COUNT, SC_PIECES };
static const uint32_t k_hud_sprod[SC_PIECES][3] = {
    [SC_TRIO]  = { 0xFFFD0u, 0x120u, 0x100u },
    [SC_COUNT] = { 0x101F20u, 0x138u, 0x20000000u },
};
enum { SO_COUNT, SO_BASE, SO_MULT, SO_ACCUM, SO_TRIO_SLOT, SO_COUNT_SLOT,
       SO_TRIO_FADE, SO_COUNT_ALPHA, SO_N };
static const uint32_t k_hud_soff[SO_N] = {
    [SO_COUNT] = 0x16C4u, [SO_BASE] = 0x16CCu, [SO_MULT] = 0x16D0u,
    [SO_ACCUM] = 0x16D4u, [SO_TRIO_SLOT] = 0x9Cu, [SO_COUNT_SLOT] = 0x98u,
    [SO_TRIO_FADE] = 0x114u, [SO_COUNT_ALPHA] = 0x134u,
};
/* The trick name's label node (T3, design section 3.3a): its draw's
 * producer address, the language object's address (the game's own
 * language getter returns that object's first field verbatim, so
 * the field is the index the draw resolves with), and the node's
 * offsets: its parent, the string id and table kind its constructor
 * copied from the owner, and the alpha and slide its lifetime rides
 * on. The parent is the owner session itself -- the constructor's
 * owner argument becomes the Node parent, and the generated draw
 * loads it from node +0x24 before anything else -- so this node's
 * identity is its parent equalling the session the core resolved,
 * with no manager hop and no slot word. Its visibility mask is the
 * session bit the draw itself tests first. Validated in
 * xbox_hud_known on its own, like the scoring pieces. */
#define HUD_NAME_VA   0x001045D0u
#define HUD_NAME_LANG 0x001FC724u
enum { NO_PARENT, NO_ID, NO_KIND, NO_FADE, NO_SLIDE, NO_N };
static const uint32_t k_hud_noff[NO_N] = {
    [NO_PARENT] = 0x24u, [NO_ID] = 0x44u, [NO_KIND] = 0x4Cu,
    [NO_FADE] = 0x60u, [NO_SLIDE] = 0x64u,
};
#define HUD_NAME_MASK 0x10000000u
#define HUD_NAME_NEED 0x68u     /* the slide word, and its end */
#define HUD_NAME_CAP  64u       /* the snapshot's bounded copy, NUL in */
static uint32_t s_hud_noff[NO_N];
static int s_name_any = -1;     /* -1 unread, else 0/1 */
/* The game's stat getter: a thiscall on the player's session with the
 * stat's number as its one stack argument, the value back in eax (2
 * and 3 come back as floats on the x87 stack). The numbers are the ones
 * ReJet's HUD notes (Rossybergg) name on the PAL disc: they are
 * arguments to the same code here, so they carry over; the address is
 * this disc's own. 7 and 0x10 are not named yet. */
#define HUD_STAT_FN 0x001084E0u
#define CHEATS_STAT_SET_FN 0x00108640u   /* the getter's setter twin (Cheats batch 1) */
enum { ST_HPMAX, ST_HP, ST_F2, ST_F3, ST_CAP, ST_CANS, ST_SCORE, ST_7,
       ST_PLACE, ST_LAP, ST_TRICKS, ST_SOUL, ST_ITEM, ST_CPOINTS, ST_CMULT,
       ST_CTOTAL, ST_16, ST_N };
static recomp_func_t s_stat_fn;     /* resolved by xbox_hud_known, or 0 */
static recomp_func_t s_stat_set_fn; /* the setter twin (Cheats batch 1), or 0 */

/* The graffiti registry's two counts (US 0x3E760 the stage's spots,
 * 0x3E7A0(0) the ones done), methods on the registry object itself at
 * 0x2314B0. Resolved the same way, in xbox_hud_known. */
#define HUD_TAGS_TOTAL_FN 0x0003E760u
#define HUD_TAGS_DONE_FN  0x0003E7A0u
#define HUD_TAGS_REG      0x002314B0u
static recomp_func_t s_tags_total_fn, s_tags_done_fn;
/* The popups and titles Deck draws its own of: producer addresses only,
 * since none is read through a player id of its own (in single player
 * each takes the session the core resolved), and the node offsets read
 * from them. The addresses are this disc's, matched from the PAL disc by
 * ReJet's disc map; the offsets are the PAL disc's and still to be named
 * here by a logged session. Validated separately in xbox_hud_known. */
enum { PX_SOUL, PX_CALL, PX_TAGS, PX_TIMER, PX_PLACE, PX_LAP, PX_BANNER,
       PX_COUNT, PX_WORD, PX_NAMED, PX_TALK, PX_FACE,
       PX_SCORES, PX_ASK, PX_AGAIN, PX_MSG, PX_RUN, PX_JET,
       PX_LOAD, PX_PAUSE, PX_PAUSE2, PX_MAP, PX_CITY, PX_BOOK, PX_SKATERS, PX_BRIEF, PX_COURSE,
       PX_GARAGE, PX_BEST = PX_GARAGE + GARAGE_PAGES, PX_LINE, PX_LINE2, PX_RADIO, PX_PIECES };
static const uint32_t k_hud_pprod[PX_PIECES] = {
    [PX_SOUL] = 0x104AB0u,      /* the graffiti soul's "GET No. N" */
    [PX_CALL] = 0xFB380u,       /* a mission's spoken call */
    [PX_TAGS] = 0x1040B0u,      /* "5/16": a tag done (or the police sprayed) */
    [PX_TIMER] = 0x10EC10u,     /* the race (or mission) timer */
    [PX_PLACE] = 0x102DB0u,     /* the race place */
    [PX_LAP] = 0x103AE0u,       /* the race lap, "LAP 2/3" */
    [PX_BANNER] = 0xF8130u,     /* the text box's draw: every window, the mission's among them */
    [PX_COUNT] = 0x10E750u,     /* a race's countdown, and a lesson's GO and OK */
    [PX_WORD] = 0xFD3E0u,       /* a sign's words: FINISH, YOU WIN, TIME UP, FINAL LAP... */
    [PX_NAMED] = 0xFD190u,      /* a sign's names: areas and missions, and 1ST to 4TH */
    [PX_TALK] = 0xFDCD0u,       /* a bubble: a call's, or a character's speech */
    [PX_FACE] = 0xFFA80u,       /* the portrait under a call's */
    [PX_SCORES] = 0x10CA60u,    /* each side's count in a match */
    [PX_ASK] = 0xF9AE0u,        /* a yes or no question */
    [PX_AGAIN] = 0x10F670u,     /* try again or leave, after a lost mission */
    [PX_MSG] = 0x6EC80u,        /* the message box: saving, loading, a lost controller */
    [PX_RUN] = 0x115F40u,       /* a line of words running by: the map's, and the pause page's */
    [PX_JET] = 0x10A750u,       /* Jet Technique's score */
    [PX_LOAD] = 0x66550u,       /* Now Loading */
    [PX_PAUSE] = 0x1129E0u,     /* the street's pause: its rows, */
    [PX_PAUSE2] = 0x1133A0u,    /* a mission's or a race's, */
    [PX_MAP] = 0x114A80u,       /* and the area's map beside them, */
    [PX_CITY] = 0x1137B0u,      /* or the whole city's; */
    [PX_BOOK] = 0x115030u,      /* the GG notebook, */
    [PX_SKATERS] = 0x115A40u,   /* and the skaters to change to */
    [PX_BRIEF] = 0x111320u,     /* a mission's briefing, */
    [PX_COURSE] = 0x112470u,    /* and its map */
    [PX_GARAGE + GARAGE_MAIN] = 0x11C070u,      /* the Garage's menu, */
    [PX_GARAGE + GARAGE_SYSTEM] = 0x11FEB0u,    /* and its pages: saving or settings, */
    [PX_GARAGE + GARAGE_SETTINGS] = 0x11CF10u,
    [PX_GARAGE + GARAGE_LESSONS] = 0x11D740u,
    [PX_GARAGE + GARAGE_SONGS] = 0x11F7D0u,
    [PX_GARAGE + GARAGE_RUNS] = 0x11C750u,      /* the test runs, */
    [PX_GARAGE + GARAGE_STAGES] = 0x11A490u,    /* one's stages, */
    [PX_BEST] = 0x11EDE0u,                      /* and a row of a stage's best five */
    [PX_LINE] = 0x10BF90u,      /* how far each has got: in a race, */
    [PX_LINE2] = 0x10B430u,     /* and with a flag or the ball */
    [PX_RADIO] = 0xFA580u,      /* a spoken call once the story is over: a line along the bottom */
};
/* The item slot's fields too (the core's boost-icon piece, the same
 * node): the item it holds, the icon shown, the icon its spin is on, its
 * state and its fade. */
enum { PO_SOUL_NO, PO_SOUL_STATE, PO_SOUL_FADE, PO_ITEM_HELD, PO_ITEM_ICON,
       PO_ITEM_SPIN, PO_ITEM_STATE, PO_ITEM_FADE, PO_TAGS_DONE, PO_TAGS_TOTAL,
       PO_TAGS_FADE, PO_TIMER_FLAGS, PO_TIMER_SECS, PO_TIMER_MODE, PO_PLACE,
       PO_LAP, PO_LAPS, PO_BANNER_STYLE, PO_BANNER_STATE, PO_N };
static const uint32_t k_hud_poff[PO_N] = {
    [PO_SOUL_NO] = 0x11Cu, [PO_SOUL_STATE] = 0x128u, [PO_SOUL_FADE] = 0x130u,
    [PO_ITEM_HELD] = 0x74u, [PO_ITEM_ICON] = 0x7Cu, [PO_ITEM_SPIN] = 0x80u,
    [PO_ITEM_STATE] = 0x8Cu, [PO_ITEM_FADE] = 0x94u,
    [PO_TAGS_DONE] = 0x48u, [PO_TAGS_TOTAL] = 0x4Cu, [PO_TAGS_FADE] = 0x134u,
    [PO_TIMER_FLAGS] = 0x48u, [PO_TIMER_SECS] = 0x84u, [PO_TIMER_MODE] = 0x160u,
    [PO_PLACE] = 0x48u, [PO_LAP] = 0x48u, [PO_LAPS] = 0x50u,
    [PO_BANNER_STYLE] = 0x48u, [PO_BANNER_STATE] = 0x170u,
};
/* Which popup's node each field is read from (PX_PIECES: the item slot's,
 * read from the core's boost node), so each node is checked once for the
 * furthest field it reads. */
static const uint8_t k_hud_ppiece[PO_N] = {
    [PO_SOUL_NO] = PX_SOUL, [PO_SOUL_STATE] = PX_SOUL, [PO_SOUL_FADE] = PX_SOUL,
    [PO_ITEM_HELD] = PX_PIECES, [PO_ITEM_ICON] = PX_PIECES, [PO_ITEM_SPIN] = PX_PIECES,
    [PO_ITEM_STATE] = PX_PIECES, [PO_ITEM_FADE] = PX_PIECES,
    [PO_TAGS_DONE] = PX_TAGS, [PO_TAGS_TOTAL] = PX_TAGS, [PO_TAGS_FADE] = PX_TAGS,
    [PO_TIMER_FLAGS] = PX_TIMER, [PO_TIMER_SECS] = PX_TIMER, [PO_TIMER_MODE] = PX_TIMER,
    [PO_PLACE] = PX_PLACE, [PO_LAP] = PX_LAP, [PO_LAPS] = PX_LAP,
    [PO_BANNER_STYLE] = PX_BANNER, [PO_BANNER_STATE] = PX_BANNER,
};
#define HUD_SOUL_BIT 0x100000u      /* session bit, off through the pickup's camera spin */
static uint32_t s_px_va[PX_PIECES], s_hud_poff[PO_N];
static uint32_t s_px_need[PX_PIECES];   /* bytes of a popup's node its reads reach */
static int s_px_any = -1;           /* -1 unread, else 0/1 */
static uint32_t s_sc_va[SC_PIECES], s_sc_idoff[SC_PIECES];
static uint32_t s_sc_mask[SC_PIECES], s_hud_soff[SO_N];
static int s_sc_any = -1;           /* -1 unread, else 0/1 */
static uint32_t s_hud_va[HUD_PIECES], s_hud_idoff[HUD_PIECES];
static uint32_t s_hud_mask[HUD_PIECES], s_hud_lk[LK_N], s_hud_fl[FL_N];
static int s_hud_any = -1;          /* -1 unread, -2 reading, else pieces */
static int s_hud_style = -1;
static struct {
    double seen[HUD_PIECES], multi_until;
    int visible[HUD_PIECES], valid;
    int32_t hp, hpmax, cans, cap;
    float gauge, gaugemax;
    int boosting, ready;
    int32_t score;
    int item_ok;                    /* item is the getter's, read this frame */
    int32_t item;
    int pickup, pickup_spin;        /* the pickup ours draws in the slot's place, -1 none */
    float pickup_fade;
    double pickup_seen;
} s_snap;
static uint32_t s_snap_seq;
/* The scoring snapshot, published by the trio/count catches and the
 * setter wrapper on the game thread and read by the renderer through
 * its own sequence lock: the trio's session values and fade, and the
 * trick count with the times it was consumed and the count node was
 * last seen drawing. */
static struct {
    double seen, multi_until, tricks_seen, count_seen;
    int visible, valid, tricks_valid, case_valid;
    int32_t base, mult, accum;
    float fade;
    uint32_t tricks, tricks_case;   /* shown; consumed at the setter's count case */
    unsigned long case_seq;         /* count cases seen: the game's own end of each combo */
    struct hud_combo combo;         /* the combo itself, trick by trick (hud_streak.h) */
} s_trio;
static uint32_t s_trio_seq;
static unsigned long s_cnt_trio_skip, s_cnt_count_skip;
/* The trick name's snapshot, published by the name catch on the game
 * thread and read by the renderer through its own sequence lock: the
 * resolved name in its bounded host copy, with the node's own fade
 * and slide, so the host's lettering rides the node's lifetime and
 * timing, never a timer of its own. The text lives nowhere else. */
static struct {
    double seen;
    int valid, visible;
    float fade, slide;
    uint32_t node;
    char text[HUD_NAME_CAP];
} s_name;
static uint32_t s_name_seq;
static unsigned long s_cnt_name_skip;
static unsigned long s_cnt_skip[HUD_PIECES], s_cnt_through, s_cnt_other;
static const char *s_hud_reason = "none";

int xbox_hud_style(void)
{
    int v = __atomic_load_n(&s_hud_style, __ATOMIC_ACQUIRE);
    if (v < 0) {
        const char *e = encore_env_get("RECOMP_DK_HUD");
        /* Two styles only: an explicit 0 is CLASSIC; absent, 3, the
         * old 1 and 2, and anything malformed are all DECK. */
        v = e && !strcmp(e, "0") ? 0 : 3;
        __atomic_store_n(&s_hud_style, v, __ATOMIC_RELEASE);
    }
    return v;
}
void xbox_hud_set_style(int style)
{ __atomic_store_n(&s_hud_style, style == 0 ? 0 : 3, __ATOMIC_RELEASE); }

/* Whether the redrawn HUD can draw (nv2a_dk_menu_imgui.cpp). A weak "no"
 * for builds without that front end: defined, not only declared, because the
 * Mac's linker refuses a weak symbol nothing defines. */
__attribute__((weak)) int dk_imgui_overlay_ready(void);
__attribute__((weak)) int dk_imgui_overlay_ready(void) { return 0; }

/* The style to leave the game's own HUD out for: the player's pick, but
 * Classic while the redrawn HUD cannot draw. Every catch asks this, or a
 * piece is left out with nothing in its place. */
static int hud_skip_style(void)
{
    return dk_imgui_overlay_ready() ? xbox_hud_style() : 0;
}

static void hud_talk_button_find(void);
/* A 4-byte field at off lies inside an object checked with need. */
static int hud_field_ok(uint32_t off, uint32_t need)
{ return need >= 4u && off <= need - 4u; }

int xbox_hud_known(void)
{
    int v = __atomic_load_n(&s_hud_any, __ATOMIC_ACQUIRE), exp = -1, i, ok;
    if (v >= 0) return v;
    if (!__atomic_compare_exchange_n(&s_hud_any, &exp, -2, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        while ((v = __atomic_load_n(&s_hud_any, __ATOMIC_ACQUIRE)) < 0) ;
        return v;
    }
    memcpy(s_hud_lk, k_hud_lookup, sizeof s_hud_lk);
    memcpy(s_hud_fl, k_hud_fields, sizeof s_hud_fl);
    ok = 1;
    for (i = 0; ok && i < HUD_PIECES; i++) {
        s_hud_va[i] = k_hud_prod[i][0]; s_hud_idoff[i] = k_hud_prod[i][1];
        s_hud_mask[i] = k_hud_prod[i][2];
        if (!s_hud_va[i] || !s_hud_idoff[i] || !s_hud_mask[i]) ok = 0;
    }
    if (ok && (!s_hud_lk[LK_MGR] || !s_hud_lk[LK_END] || !s_hud_lk[LK_ID_MAX]))
        ok = 0;
    /* The built-in shapes must hold together before any of them is
     * followed: every field read inside the need its object is checked
     * with, the manager's whole id table inside its need, and no id
     * offset whose +4 wraps. A shape that fails this is invalid and
     * the HUD stays Classic. (Stack audit item
     * 4: the needs alone never proved the offsets.) */
    if (ok) {
        uint32_t *k = s_hud_lk;
        ok = (uint64_t)k[LK_TABLE] + (uint64_t)k[LK_ID_MAX] * 4u <= k[LK_MGR_NEED]
          && hud_field_ok(k[LK_SES_CID], k[LK_SES_NEED])
          && hud_field_ok(k[LK_SES_BITS], k[LK_SES_NEED])
          && hud_field_ok(k[LK_HOLD_CHR], k[LK_HOLD_NEED]);
        for (i = 0; ok && i < FL_N; i++)
            ok = hud_field_ok(s_hud_fl[i], k[LK_CHR_NEED]);
        for (i = 0; ok && i < HUD_PIECES; i++)
            ok = s_hud_idoff[i] <= 0xFFFFFFFBu;
    }
    /* The scoring interface is validated on its own: the session
     * offsets must lie inside the session need and the node offsets
     * must be sane; a failure disables only the scoring pieces. */
    {
        int sok = 1, j;
        memcpy(s_hud_soff, k_hud_soff, sizeof s_hud_soff);
        for (j = 0; j < SC_PIECES; j++) {
            s_sc_va[j] = k_hud_sprod[j][0]; s_sc_idoff[j] = k_hud_sprod[j][1];
            s_sc_mask[j] = k_hud_sprod[j][2];
            if (!s_sc_va[j] || !s_sc_idoff[j] || !s_sc_mask[j]) sok = 0;
            if (s_sc_idoff[j] > 0xFFFFFFFBu) sok = 0;
        }
        for (j = 0; sok && j < SO_N; j++) {
            if (j == SO_TRIO_FADE || j == SO_COUNT_ALPHA) {
                if (!s_hud_soff[j] || s_hud_soff[j] > 0xFFFFFFFBu) sok = 0;
            } else if (!hud_field_ok(s_hud_soff[j], s_hud_lk[LK_SES_NEED]))
                sok = 0;
        }
        __atomic_store_n(&s_sc_any, sok ? 1 : 0, __ATOMIC_RELEASE);
        fprintf(stderr, "[HUD] scoring interface %s\n",
                sok ? "configured" : "invalid, scoring pieces off");
    }
    /* The trick name's interface on its own: every field it reads
     * inside the node's checked need; a failure leaves the game's
     * name drawing, and nothing else. */
    {
        int nok = 1, j;
        memcpy(s_hud_noff, k_hud_noff, sizeof s_hud_noff);
        for (j = 0; j < NO_N; j++)
            if (!s_hud_noff[j] || s_hud_noff[j] + 4u > HUD_NAME_NEED) nok = 0;
        __atomic_store_n(&s_name_any, nok ? 1 : 0, __ATOMIC_RELEASE);
        fprintf(stderr, "[HUD] name interface %s\n",
                nok ? "configured" : "invalid, the game's name stays");
    }
    /* The popups' table on its own too: a bad entry turns off only the
     * popups Deck draws its own of. */
    {
        int pok = 1, j;
        memcpy(s_px_va, k_hud_pprod, sizeof s_px_va);
        memcpy(s_hud_poff, k_hud_poff, sizeof s_hud_poff);
        for (j = 0; j < PX_PIECES; j++)
            if (!s_px_va[j]) pok = 0;
        for (j = 0; j < PO_N; j++)
            if (!s_hud_poff[j] || s_hud_poff[j] > 0xFFCu) pok = 0;
        /* The slot's fields lie below its player id, whose read in the
         * core catch already proved that much of the node is there. */
        for (j = PO_ITEM_HELD; j <= PO_ITEM_FADE; j++)
            if (s_hud_poff[j] > s_hud_idoff[HUD_BOOST]) pok = 0;
        /* Each popup's node is checked once for the furthest field it
         * reads, whatever order the table lists them in. */
        memset(s_px_need, 0, sizeof s_px_need);
        for (j = 0; j < PO_N; j++) {
            int pc = k_hud_ppiece[j];
            if (pc < PX_PIECES && s_hud_poff[j] + 4u > s_px_need[pc])
                s_px_need[pc] = s_hud_poff[j] + 4u;
        }
        s_px_need[PX_COUNT] = HUD_COUNT_NEED;               /* their fields are named in hud_rules.h */
        s_px_need[PX_WORD] = s_px_need[PX_NAMED] = HUD_SIGN_NEED;
        s_px_need[PX_TALK] = TALK_NEED;                     /* and in hud_talk.h */
        s_px_need[PX_FACE] = TALK_FACE_NEED;
        s_px_need[PX_SCORES] = SCORE_NEED;                  /* and in hud_box.h */
        s_px_need[PX_ASK] = ASK_NEED;
        s_px_need[PX_AGAIN] = AGAIN_NEED;
        s_px_need[PX_MSG] = MSG_NEED;
        s_px_need[PX_CALL] = SPOKEN_NEED;                   /* and in hud_talk.h */
        s_px_need[PX_RUN] = RUN_LINE_NEED;
        s_px_need[PX_RADIO] = RADIO_NEED;
        s_px_need[PX_JET] = 4u;
        s_px_need[PX_LOAD] = LOAD_NEED;                     /* and in hud_page.h */
        s_px_need[PX_PAUSE] = s_px_need[PX_PAUSE2] = s_px_need[PX_MAP] = s_px_need[PX_CITY] = s_px_need[PX_SKATERS] = 4u;
        s_px_need[PX_BOOK] = BOOK_NEED;
        s_px_need[PX_BRIEF] = BRIEF_NEED;
        s_px_need[PX_COURSE] = BRIEF_MAP_NEED;
        for (j = 0; j < GARAGE_PAGES; j++) s_px_need[PX_GARAGE + j] = GARAGE_PAGE_NEED;
        s_px_need[PX_BEST] = BEST_NEED;
        s_px_need[PX_LINE] = LINE_RACE_NEED;                /* and in hud_split.h */
        s_px_need[PX_LINE2] = LINE_BALL_NEED;
        if (pok) hud_talk_button_find();
        __atomic_store_n(&s_px_any, pok ? 1 : 0, __ATOMIC_RELEASE);
        fprintf(stderr, "[HUD] popup interface %s\n",
                pok ? "configured" : "invalid, popups stay the game's");
    }
    /* Only a function this build translated can be called; without it
     * every piece reads its hand-found fields, as before the getter. */
    s_stat_fn = recomp_lookup(HUD_STAT_FN);
    fprintf(stderr, "[HUD] stat getter %08X %s\n", HUD_STAT_FN,
            s_stat_fn ? "found: the numbers shown are the game's own"
                      : "not in this build: hand-found fields only");
    s_stat_set_fn = recomp_lookup(CHEATS_STAT_SET_FN);
    fprintf(stderr, "[CHEAT] stat setter %08X %s\n", CHEATS_STAT_SET_FN,
            s_stat_set_fn ? "found: the refill buttons write through the game"
                          : "not in this build: the refill buttons stay inert");
    s_tags_total_fn = recomp_lookup(HUD_TAGS_TOTAL_FN);
    s_tags_done_fn = recomp_lookup(HUD_TAGS_DONE_FN);
    fprintf(stderr, "[HUD] tags getters %08X %08X %s\n", HUD_TAGS_TOTAL_FN,
            HUD_TAGS_DONE_FN,
            s_tags_total_fn && s_tags_done_fn
                ? "found: LEFT is read from the registry every frame"
                : "not in this build: the tags counter keeps its feeds");
    v = ok ? HUD_PIECES : 0;
    fprintf(stderr, "[HUD] built-in lookup %s pieces %d\n",
            ok ? "configured" : "invalid, Classic", v);
    __atomic_store_n(&s_hud_any, v, __ATOMIC_RELEASE);
    return v;
}

/* The built-in floor/end, intersected with the run's actual guest
 * RAM (xbox_guest_span): the window can narrow, never widen past
 * RAM or below the guest low. */
static int hud_ptr_ok(uint32_t a, uint32_t need)
{
    return a >= s_hud_lk[LK_FLOOR] && (uint64_t)a + need < s_hud_lk[LK_END]
        && xbox_guest_span(a, need);
}

static void hud_through(int piece)
{
    recomp_func_t f = recomp_lookup(s_hud_va[piece]);
    s_cnt_through++;
    if (f) f(); else g_esp += 8;
}
static void hud_seq_begin(void)
{ __atomic_add_fetch(&s_snap_seq, 1u, __ATOMIC_ACQ_REL); }
static void hud_seq_end(void)
{ __atomic_add_fetch(&s_snap_seq, 1u, __ATOMIC_RELEASE); }

static int hud_logging(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("RECOMP_DK_HUD_LOG"); on = e && *e == '1'; }
    return on;
}

/* One call of the stat getter on session ses. It runs inside a catch,
 * ahead of the draw it stands in for (or of the walker's next step when
 * the draw is left out), so every register it could touch, the stack
 * pointer and the x87 top are put back afterwards: what runs next starts
 * from exactly the state the game handed over. The argument goes below
 * the stack pointer the catch was entered with, where the game's own
 * call would put it; the return slot is only popped, never returned
 * through. A float stat is the one value the call leaves on the x87
 * stack, and *fl gets it. */
static int32_t hud_stat_call(uint32_t ses, uint32_t id, float *fl)
{
    uint32_t sv[8];
    int top = g_fp_top;
    int32_t r;
    sv[0] = g_eax; sv[1] = g_ecx; sv[2] = g_edx; sv[3] = g_ebx;
    sv[4] = g_esp; sv[5] = g_ebp; sv[6] = g_esi; sv[7] = g_edi;
    g_esp -= 4; MEMW32(g_esp, id);
    g_esp -= 4; MEMW32(g_esp, HUD_STAT_FN);
    g_ecx = ses;
    s_stat_fn();
    r = (int32_t)g_eax;
    if (fl)
        *fl = ((g_fp_top - top) & 7) == 7 ? (float)g_fp_stack[g_fp_top & 7] : 0.0f;
    g_eax = sv[0]; g_ecx = sv[1]; g_edx = sv[2]; g_ebx = sv[3];
    g_esp = sv[4]; g_ebp = sv[5]; g_esi = sv[6]; g_edi = sv[7];
    g_fp_top = top;
    return r;
}

/* The stat setter (func_00108640), the getter's twin: same session,
 * two stack arguments -- index at +4, value at +8, the callee pops
 * both (ret 8), which a real call site in the generated code proves.
 * Same register discipline as the getter call above. Cheats batch 1
 * uses it for the refill buttons; the HUD itself never writes. */
static void hud_stat_set_call(uint32_t ses, uint32_t index, int32_t value)
{
    uint32_t sv[8];
    int top = g_fp_top;
    sv[0] = g_eax; sv[1] = g_ecx; sv[2] = g_edx; sv[3] = g_ebx;
    sv[4] = g_esp; sv[5] = g_ebp; sv[6] = g_esi; sv[7] = g_edi;
    g_esp -= 4; MEMW32(g_esp, (uint32_t)value);
    g_esp -= 4; MEMW32(g_esp, index);
    g_esp -= 4; MEMW32(g_esp, CHEATS_STAT_SET_FN);
    g_ecx = ses;
    s_stat_set_fn();
    g_eax = sv[0]; g_ecx = sv[1]; g_edx = sv[2]; g_ebx = sv[3];
    g_esp = sv[4]; g_ebp = sv[5]; g_esi = sv[6]; g_edi = sv[7];
    g_fp_top = top;
}

/* The refill buttons' consumer (Cheats batch 1, spec section 3a):
 * runs in the health catch, where the session is already resolved
 * and span-checked. Each latched button is the game's own setter fed
 * from the matching cap getter (port/cheats.h has the index pairs):
 * current := cap, so the refill respects whatever the run's cap is. */
static void cheats_buttons_step(uint32_t ses)
{
    int which;
    if (!s_stat_fn || !s_stat_set_fn) return;
    for (which = 0; which < 2; which++) {
        volatile int *latch = which == CHEATS_BTN_HEALTH ? &s_cheat_btn_health
                                                         : &s_cheat_btn_cans;
        int si, gi;
        int32_t cap;
        if (!__atomic_load_n(latch, __ATOMIC_ACQUIRE)) continue;
        __atomic_store_n(latch, 0, __ATOMIC_RELEASE);
        if (!cheats_button_indices(which, &si, &gi)) continue;
        cap = hud_stat_call(ses, (uint32_t)gi, NULL);
        hud_stat_set_call(ses, (uint32_t)si, cap);
        fprintf(stderr, "[CHEAT] %s refilled to its cap %d\n",
                which == CHEATS_BTN_HEALTH ? "health" : "spray cans", (int)cap);
    }
}

/* The restart's apply half (spec section 3c): called from the flow
 * wrap, on the game thread, at the same safe point as the map jump.
 * Game value 0x19B lives in the manager's store at +0x7868 + 4*idx;
 * the game's own value setter (func_000127C0) is that one store, and
 * the JSRF_GMVAR_SET hook in the flow wrap writes the store the same
 * way. The request holds while the flow is at the title mission:
 * there is nothing to restart from there, and the value is cleared
 * at stage entry anyway. */
static void cheats_restart_step(uint32_t flow, uint32_t mission)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t gm;
    (void)flow;
    if (!__atomic_load_n(&s_cheat_restart, __ATOMIC_ACQUIRE)) return;
    if (!cheats_restart_apply(1, mission)) return;
    gm = *(uint32_t *)(m + 0x0022FCE0u);
    if (!xbox_guest_span(gm, 0x7868u + 4u * (CHEATS_RESTART_VALUE + 1u))) return;
    __atomic_store_n(&s_cheat_restart, 0, __ATOMIC_RELEASE);
    *(uint32_t *)(m + gm + 0x7868u + 4u * CHEATS_RESTART_VALUE) = 1;
    fprintf(stderr, "[CHEAT] restart to title: game value 0x19B set at the flow step\n");
}

/* ---- sub_00050690: CharPreviewView's draw -- its frame at 21:9 -------
 * Pass 0x14 draws the rider's render-target texture as one flat quad, the
 * character select's top-right picture. The GL renderer leaves any flat
 * draw of a rendered surface unsqueezed, for the boost blur's sake, so the
 * picture spilled out of its squeezed frame. The blur samples the same
 * texture, so the pass has to say which draw it is, and it says so in the
 * push buffer: this function only queues the quad, and the GPU's thread
 * draws it after the function has returned. On deko3d the screen was
 * held at 4:3 (Hold43) and needed no marker; with widescreen menus on
 * the hold stands down, so it is tagged there too -- ws_squeeze_set
 * already leaves a tagged 512 paste squeezed. */
#define WS_TAG_FRAMED 2u     /* nv2a_gl.c has the same number */
extern void sub_00050690_gen(void);
#pragma weak sub_00050690_gen
void sub_00050690(void)
{
    int tagged = 0;
    if (!sub_00050690_gen) { g_esp += 4 + 4; return; }
    if (nv2a_wide_scene() && xbox_guest_span(g_esp, 8u) && MEM32(g_esp + 4u) == 0x14u
#if defined(JSRF_DEKO3D)
        && wide_menus_on()      /* off, the Switch's screen is as it was */
#endif
       )
        tagged = ws_inject_tag(WS_TAG_FRAMED) > 0;
    sub_00050690_gen();
    if (tagged) ws_inject_tag(0);
}

/* ---- sub_00092FF0: the damage subtractor -- the no-damage gate --------
 * The writer census over the GENERATED bodies (re-run for this batch,
 * both trees) names this the game's only health subtractor: of the
 * nine writes to +0xF98, the constructor's init, the scripted
 * stage-entry set, the pickup heal and the setter are not damage;
 * this function's subtract and its clamp at zero are. While the
 * toggle is on, the amount argument is zeroed before the original
 * runs; kind, mode and flag pass through untouched, so the hit
 * reactions, hit marks and invulnerability timers the call also
 * drives run exactly as stock. */
extern void sub_00092FF0_gen(void);
#pragma weak sub_00092FF0_gen
void sub_00092FF0(void)
{
    if (!sub_00092FF0_gen) { g_esp += 4 + 16; return; }
    if (recomp_cheat_no_damage_state() && xbox_guest_span(g_esp, 8u)) {
        int32_t amount = (int32_t)MEM32(g_esp + 4u);
        int32_t eff = cheats_gate_amount(1, amount);
        if (eff != amount) {
            static unsigned long n;
            MEMW32(g_esp + 4u, (uint32_t)eff);
            fprintf(stderr, "[CHEAT] no-damage gate: amount %d -> 0 (gated call %lu)\n",
                    (int)amount, ++n);
        }
    }
    sub_00092FF0_gen();
}

/* ---- sub_00039DB0: the progress reader -- the stage-unlock gate -------
 * A pure reader: (type, index) in, the stored bit out in eax. While
 * the session unlock is on, a type-3 read (the stage-progress set)
 * comes back set. The stored bits are never written: the reader's
 * own answer is only overridden on the way out. */
extern void sub_00039DB0_gen(void);
#pragma weak sub_00039DB0_gen
void sub_00039DB0(void)
{
    uint32_t type = xbox_guest_span(g_esp, 8u) ? MEM32(g_esp + 4u) : 0xFFFFFFFFu;
    if (!sub_00039DB0_gen) { g_esp += 4 + 8; return; }
    sub_00039DB0_gen();
    if (cheats_unlock_forced(recomp_cheat_stage_unlock_state(), (int)type))
        g_eax = 1;
}

/* ---- sub_000678B0: the save screen's write -- the save-block gate -----
 * The one call that puts a save on the card: it hands JSRFDATA.SAV to
 * the storage layer, and its only caller is the save screen's state
 * machine, which plays the game's own failure prompt when this
 * returns 0. While the stage-unlock latch is armed the write is
 * refused with that same 0 and nothing reaches disk. Saving is the
 * only thing gated; loading is never touched, and no entry route
 * bypasses this call. */
extern void sub_000678B0_gen(void);
#pragma weak sub_000678B0_gen
void sub_000678B0(void)
{
    if (recomp_cheat_save_blocked()) {
        static unsigned long n;
        fprintf(stderr, "[CHEAT] save refused: the stage-unlock save block is latched (refusal %lu)\n",
                ++n);
        g_eax = 0; g_esp += 4; return;
    }
    if (sub_000678B0_gen) sub_000678B0_gen();
}

/* ---- sub_000681C0: the save/load screen opens -- observe only ---------
 * Blocking the open itself would strand the player (the garage menu
 * hides before it spawns the screen) and would block loading, which
 * the latch must never do; the write gate above is the enforcement.
 * This wrap only notes the open while the latch is armed. */
extern void sub_000681C0_gen(void);
#pragma weak sub_000681C0_gen
void sub_000681C0(void)
{
    if (recomp_cheat_save_blocked())
        fprintf(stderr, "[CHEAT] save/load screen opened while the save block is latched; saves will be refused\n");
    if (sub_000681C0_gen) sub_000681C0_gen();
    else g_esp += 4;
}

/* ---- sub_0003A920: a save load applies -- the latch clears ------------
 * The progress object's load-apply: it writes a parsed save across
 * the object and returns 0 when it applied. A load replaces the
 * progress bits wholesale, so nothing played under the unlock
 * survives to be saved afterwards: the latch clears here. */
extern void sub_0003A920_gen(void);
#pragma weak sub_0003A920_gen
void sub_0003A920(void)
{
    if (!sub_0003A920_gen) { g_esp += 8; return; }   /* ret 4: one stack arg */
    sub_0003A920_gen();
    if ((int32_t)g_eax == 0) cheats_latch_clear_on_load();
}

/* The latest stats, read in the health catch (the core's anchor piece,
 * which runs once a frame while the HUD is walked). The game thread's
 * own; the overlay sees only what s_snap publishes. */
static struct { int32_t v[ST_N]; float f2, f3; int ok; } s_stat;

/* The session the health catch resolved, and when: what a popup with no
 * player id of its own is read against (game thread only). */
static struct { uint32_t ses; double at; } s_core;

/* The popups' snapshot, published by their catches on the game thread
 * and read by the renderer through its own sequence lock. */
static struct {
    double soul_seen;
    uint32_t soul_no, soul_state, soul_fade;
    int soul_ok;
    int tags_known;
    int32_t tags_done, tags_total, tags_left;
    double tags_pulse_at;
    double timer_seen, place_seen, lap_seen;
    int timer_ok, place_ok, lap_ok;
    float timer_s;
    int32_t place, lap, laps;
} s_px;
static uint32_t s_px_seq;
static unsigned long s_cnt_soul_skip, s_cnt_tags_skip;

/* The area's tag count as the game's own summary last gave it, for the
 * stage it was given in (game thread only; s_px publishes it). */
static struct { int stage, known; int32_t total, done; } s_tags = { -2, 0, 0, 0 };

/* B6: the remaining counter's machine, its completion stamp, and
 * whether its frame read has run (once it has, it owns the overlay's
 * tags fields and hud_tags_publish leaves them to it). */
static hud_left s_left = { -2, -1, 0, 0, 0, 0, 0, 0, 0 };
static hud_left_stamp s_left_stamp;
static int s_left_ran;

static void hud_tags_publish(void)
{
    if (s_left_ran) return;
    __atomic_add_fetch(&s_px_seq, 1u, __ATOMIC_ACQ_REL);
    s_px.tags_known = s_tags.known;
    s_px.tags_total = s_tags.total;
    s_px.tags_done = s_tags.done;
    __atomic_add_fetch(&s_px_seq, 1u, __ATOMIC_RELEASE);
}

/* A new stage ends the last area's count: the next one comes with the
 * next area's own summary, so a stale count never carries over. */
static void hud_tags_stage_check(double now)
{
    int st = xbox_current_stage();
    if (st == s_tags.stage) return;
    s_tags.stage = st;
    s_tags.known = 0;
    s_tags.total = s_tags.done = 0;
    hud_tags_publish();
    if (hud_logging())
        fprintf(stderr, "[HUDTAGS] t=%.2f stage %d: the area's count starts again\n", now, st);
}

/* One of the registry's two counts, called the way the game calls it:
 * the registry object itself in ecx, the argument (for the done count)
 * on the stack, the function's own address in the return slot, and
 * every register, the stack pointer and the x87 top put back
 * afterwards -- the register discipline of hud_stat_call. The safety
 * of calling them at all: both bodies are pure counting loops over
 * the registry's list (they write nothing, in the matched decomp and
 * in this build's generated code alike), the game calls them on this
 * same object from its own summary fill, and this call runs on the
 * game thread inside the health catch, where the game's own code is
 * the only other thing that touches the list and is not running. A
 * registry not yet loaded reads as an empty list, which is a count of
 * zero, not a bad call. */
static int32_t hud_tags_getter_call(recomp_func_t fn, uint32_t fnaddr, int has_arg, uint32_t arg)
{
    uint32_t sv[8];
    int top = g_fp_top;
    int32_t r;
    sv[0] = g_eax; sv[1] = g_ecx; sv[2] = g_edx; sv[3] = g_ebx;
    sv[4] = g_esp; sv[5] = g_ebp; sv[6] = g_esi; sv[7] = g_edi;
    if (has_arg) { g_esp -= 4; MEMW32(g_esp, arg); }
    g_esp -= 4; MEMW32(g_esp, fnaddr);
    g_ecx = HUD_TAGS_REG;
    fn();
    r = (int32_t)g_eax;
    g_eax = sv[0]; g_ecx = sv[1]; g_edx = sv[2]; g_ebx = sv[3];
    g_esp = sv[4]; g_ebp = sv[5]; g_esi = sv[6]; g_edi = sv[7];
    g_fp_top = top;
    return r;
}

/* What the frame read decided, for the overlay: the shown pair, what
 * is left, under the popups' own sequence lock. The kick's instant
 * (tags_pulse_at) is the wrap's to write, not this one's. */
static void hud_left_publish(void)
{
    __atomic_add_fetch(&s_px_seq, 1u, __ATOMIC_ACQ_REL);
    s_px.tags_known = s_left.show;
    s_px.tags_total = s_left.show ? s_left.total : 0;
    s_px.tags_done = s_left.show ? s_left.done : 0;
    s_px.tags_left = hud_left_value(&s_left);
    __atomic_add_fetch(&s_px_seq, 1u, __ATOMIC_RELEASE);
}

/* Every frame the HUD core walks (the health catch, game thread): the
 * area's pair from the game's own registry counts, fed to the
 * remaining counter's machine. This is the counter's number from B6
 * on; the summary and popup feeds below stay as the stage's backstop
 * for the popup catch's own area test, and publish to the overlay
 * only until this read has run. */
static void hud_left_frame_read(double now)
{
    static int32_t l_total = -9, l_done = -9;
    static int l_show = -1;
    int32_t total, done;
    int st = xbox_current_stage(), ev;
    if (!s_tags_total_fn || !s_tags_done_fn) return;
    total = hud_tags_getter_call(s_tags_total_fn, HUD_TAGS_TOTAL_FN, 0, 0);
    done = hud_tags_getter_call(s_tags_done_fn, HUD_TAGS_DONE_FN, 1, 0);
    s_left_ran = 1;
    ev = hud_left_frame(&s_left, st, total, done);
    if ((ev & HUD_LEFT_LOG_BAD) && hud_logging())
        fprintf(stderr, "[HUDLEFT] t=%.2f stage %d: a count that cannot be one "
                "(%d done of %d); the counter hides\n", now, st, (int)done, (int)total);
    hud_left_publish();
    if (hud_logging() && (total != l_total || done != l_done || s_left.show != l_show)) {
        l_total = total; l_done = done; l_show = s_left.show;
        fprintf(stderr, "[HUDLEFT] t=%.2f stage %d: %d in the stage, %d done, "
                "%d left (%s)\n", now, st, (int)total, (int)done,
                (int)hud_left_value(&s_left), s_left.show ? "shown" : "held");
    }
}

/* Which candidate for a finished combo's total the game credited (HUD
 * log only): when the combo ends both candidates and the score are
 * noted, and the score's next change says which one it gained. */
static struct {
    int running, pending;
    int32_t score0, score_end, run, calc;
    double at;
} s_grade;

static void hud_grade_score(int32_t score, double now)
{
    int32_t d;
    if (!s_grade.pending) return;
    if (score == s_grade.score_end) {
        if (now - s_grade.at > 4.0) {
            s_grade.pending = 0;
            fprintf(stderr, "[HUDCOMBO] t=%.2f no score change within 4 s of the combo's end\n", now);
        }
        return;
    }
    s_grade.pending = 0;
    d = score - s_grade.score_end;
    fprintf(stderr, "[HUDCOMBO] t=%.2f score %+d after the combo: running total %d %s, "
            "accumulated + points x multiplier %d %s\n", now, d,
            s_grade.run, d == s_grade.run ? "MATCH" : "no",
            s_grade.calc, d == s_grade.calc ? "MATCH" : "no");
}

/* Called from the trio catch with what it read. A combo starts when the
 * trio shows and ends when its fade first drops below 1. */
static void hud_grade_combo(int visible, float fade, int32_t run, int32_t calc, double now)
{
    if (visible && !s_grade.running && fade >= 1.0f) {
        s_grade.running = 1;
        s_grade.score0 = s_stat.v[ST_SCORE];
    } else if (s_grade.running && (!visible || fade < 1.0f)) {
        s_grade.running = 0;
        s_grade.pending = 1;
        s_grade.at = now;
        s_grade.run = run;
        s_grade.calc = calc;
        s_grade.score_end = s_stat.v[ST_SCORE];
        fprintf(stderr, "[HUDCOMBO] t=%.2f combo end: running total %d, accumulated + "
                "points x multiplier %d, score %d (%+d since it began)\n", now, run, calc,
                s_grade.score_end, s_grade.score_end - s_grade.score0);
    }
}

/* The skater's own trick count, the combo so far, or -1 where it can't be
 * read: from the player window by the same way the core finds its skater. */
static int32_t hud_combo_count(uint32_t ses)
{
    uint32_t mgr = 0, cid, holder = 0, chr = 0;
    if (!hud_ptr_ok(ses, s_hud_lk[LK_SES_NEED])) return -1;
    cid = MEM32(ses + s_hud_lk[LK_SES_CID]);
    if (hud_ptr_ok(s_hud_lk[LK_MGR], 4u)) mgr = MEM32(s_hud_lk[LK_MGR]);
    if (!hud_ptr_ok(mgr, s_hud_lk[LK_MGR_NEED])) return -1;
    if ((int32_t)cid >= 0 && cid < s_hud_lk[LK_ID_MAX])
        holder = MEM32(mgr + cid * 4u + s_hud_lk[LK_TABLE]);
    if (hud_ptr_ok(holder, s_hud_lk[LK_HOLD_NEED])) chr = MEM32(holder + s_hud_lk[LK_HOLD_CHR]);
    return hud_ptr_ok(chr, CHR_COMBO_COUNT + 4u) ? (int32_t)MEM32(chr + CHR_COMBO_COUNT) : -1;
}

/* One line for each combo, in every build, so a phone log can be held
 * against the game's own count and score. The score is the last frame's, so
 * graffiti done in the combo is in it too. */
static int32_t s_combo_score0;
static void hud_combo_line(const char *how, double now)
{
    fprintf(stderr, "[HUDCOMBO] t=%.2f %s, tricks %d, total %d", now, how, s_trio.combo.tricks, s_trio.combo.total);
    if (s_stat.ok) fprintf(stderr, ", the score rose %d", s_stat.v[ST_SCORE] - s_combo_score0);
    fputc('\n', stderr);
}

/* Once a frame, and where the combo window draws: is the combo still on? */
static void hud_combo_poll(uint32_t ses, double now)
{
    int32_t count;
    int over;
    if (!s_trio.combo.running || ses != s_trio.combo.who) return;
    count = hud_combo_count(ses);
    if (count < 0) return;
    __atomic_add_fetch(&s_trio_seq, 1u, __ATOMIC_ACQ_REL);
    over = hud_combo_seen(&s_trio.combo, ses, count, now);
    __atomic_add_fetch(&s_trio_seq, 1u, __ATOMIC_RELEASE);
    if (over) hud_combo_line("the game started the combo over (a missed trick, or a new area)", now);
}

/* A trick, from the one call each of the game's trick scorers makes to the
 * HUD (sub_001077D0). Only the local player's. */
static void hud_combo_scored(uint32_t ses, double now)
{
    const int32_t points = (int32_t)MEM32(ses + s_hud_soff[SO_BASE]), mult = (int32_t)MEM32(ses + s_hud_soff[SO_MULT]);
    const int32_t before = hud_combo_count(ses);
    if (s_core.ses && now - s_core.at <= 0.5 && ses != s_core.ses) return;
    if (s_trio.combo.running && before == 0) hud_combo_poll(ses, now);      /* missed and begun again inside a frame */
    __atomic_add_fetch(&s_trio_seq, 1u, __ATOMIC_ACQ_REL);
    if (hud_combo_trick(&s_trio.combo, ses, before, points, mult, now)) s_combo_score0 = s_stat.v[ST_SCORE];
    s_trio.base = points;
    s_trio.mult = mult;
    s_trio.accum = (int32_t)MEM32(ses + s_hud_soff[SO_ACCUM]);
    __atomic_add_fetch(&s_trio_seq, 1u, __ATOMIC_RELEASE);
}

/* All seventeen stats beside the hand-found fields, one line whenever an
 * integer stat changes (2 and 3 are floats that may move every frame, so
 * they ride along without triggering a line). At most ten lines a
 * second; the rest are counted, not dropped silently. */
static void hud_stats_log(uint32_t ses, uint32_t chr, double now)
{
    static int32_t last[ST_N];
    static int primed, lines;
    static double window;
    static unsigned long quiet;
    const int32_t *v = s_stat.v;
    int32_t sf[5] = { 0, 0, 0, 0, 0 };
    int id, changed = !primed;
    for (id = 0; id < ST_N; id++)
        if (id != ST_F2 && id != ST_F3 && v[id] != last[id]) changed = 1;
    if (!changed) return;
    memcpy(last, v, sizeof last);
    primed = 1;
    if (now - window >= 1.0) {
        if (quiet)
            fprintf(stderr, "[HUDSTAT] t=%.2f %lu more changes in the last second not logged\n",
                    now, quiet);
        window = now; lines = 0; quiet = 0;
    }
    if (++lines > 10) { quiet++; return; }
    /* The session's count..accumulated run (+0x16C4..+0x16D4), only
     * where the scoring offsets passed their check against the need
     * the session was read with. */
    if (__atomic_load_n(&s_sc_any, __ATOMIC_ACQUIRE) > 0
        && hud_field_ok(s_hud_soff[SO_COUNT] + 16u, s_hud_lk[LK_SES_NEED]))
        for (id = 0; id < 5; id++)
            sf[id] = (int32_t)MEM32(ses + s_hud_soff[SO_COUNT] + 4u * (uint32_t)id);
    fprintf(stderr, "[HUDSTAT] t=%.2f ses %08X hpmax %d hp %d f2 %.3f f3 %.3f cap %d cans %d "
            "score %d s7 %d place %d lap %d tricks %d soul %d item %d points %d mult %d "
            "total %d s16 %d | chr+%X %d chr+%X %d ses+%X.. %d %d %d %d %d\n",
            now, ses, v[ST_HPMAX], v[ST_HP], s_stat.f2, s_stat.f3, v[ST_CAP],
            v[ST_CANS], v[ST_SCORE], v[ST_7], v[ST_PLACE], v[ST_LAP], v[ST_TRICKS], v[ST_SOUL],
            v[ST_ITEM], v[ST_CPOINTS], v[ST_CMULT], v[ST_CTOTAL], v[ST_16],
            s_hud_fl[FL_SCORE], (int32_t)MEM32(chr + s_hud_fl[FL_SCORE]),
            s_hud_fl[FL_READY], (int32_t)MEM32(chr + s_hud_fl[FL_READY]),
            s_hud_soff[SO_COUNT], sf[0], sf[1], sf[2], sf[3], sf[4]);
}

/* Whether the boost icon's node, which is the game's item slot, shows
 * nothing Deck draws in its place (hud_item_slot_idle). Its fields are
 * read only once the popup offsets passed their check; without them the
 * item stat alone decides. Under the HUD log, a [HUDITEM] line whenever
 * the slot's fields, the item or the decision change. */
static int hud_slot_idle(uint32_t node, uint32_t chr, double now, int would_skip)
{
    static uint32_t l_held, l_icon, l_spin, l_state;
    static int32_t l_item = -9;
    static int l_idle = -1, l_skip = -1;
    int32_t item = s_stat.v[ST_ITEM], icon = -1;
    int known = s_stat.ok && hud_item_plausible(item), idle;
    uint32_t held = 0, spin = 0, state = 0, fade = 0;
    if (__atomic_load_n(&s_px_any, __ATOMIC_ACQUIRE) > 0) {
        held = MEM32(node + s_hud_poff[PO_ITEM_HELD]);
        icon = (int32_t)MEM32(node + s_hud_poff[PO_ITEM_ICON]);
        spin = MEM32(node + s_hud_poff[PO_ITEM_SPIN]);
        state = MEM32(node + s_hud_poff[PO_ITEM_STATE]);
        fade = MEM32(node + s_hud_poff[PO_ITEM_FADE]);
    }
    idle = hud_item_slot_idle(state, icon, known, item);
    if (hud_logging() && (held != l_held || (uint32_t)icon != l_icon || spin != l_spin
                          || state != l_state || item != l_item || idle != l_idle
                          || would_skip != l_skip)) {
        l_held = held; l_icon = (uint32_t)icon; l_spin = spin; l_state = state;
        l_item = item; l_idle = idle; l_skip = would_skip;
        fprintf(stderr, "[HUDITEM] t=%.2f node %08X held %d icon %d spin %d state %u fade raw "
                "%08X | stat 0xC %d (known %d) cans %d chr+%X %d | idle %d, left out %d\n",
                now, node, (int32_t)held, icon, (int32_t)spin, state, fade, item, known,
                (int32_t)MEM32(chr + s_hud_fl[FL_CANS]), s_hud_fl[FL_READY],
                (int32_t)MEM32(chr + s_hud_fl[FL_READY]), idle, would_skip && idle);
    }
    return idle;
}

/* The pickup in the slot, put on Deck's own tape: 1 when it was, and the
 * game's slot is left out. The fade is the slot's own. */
static int hud_slot_pickup(uint32_t node, double now)
{
    uint32_t state;
    int32_t item = s_stat.v[ST_ITEM];
    int p;
    float fade;
    if (__atomic_load_n(&s_px_any, __ATOMIC_ACQUIRE) <= 0 || recomp_hud_hidden()) return 0;
    state = MEM32(node + s_hud_poff[PO_ITEM_STATE]);
    p = hud_item_pickup(state, (int32_t)MEM32(node + s_hud_poff[PO_ITEM_HELD]),
                        (int32_t)MEM32(node + s_hud_poff[PO_ITEM_ICON]),
                        (int32_t)MEM32(node + s_hud_poff[PO_ITEM_SPIN]),
                        s_stat.ok && hud_item_plausible(item), item);
    if (p < 0) return 0;
    fade = MEMF(node + s_hud_poff[PO_ITEM_FADE]);
    if (!hud_unit(fade)) return 0;
    hud_seq_begin();
    s_snap.pickup = p;
    s_snap.pickup_spin = state == HUD_ITEM_SPIN;
    s_snap.pickup_fade = state == HUD_ITEM_SPIN ? 1.0f : fade;
    s_snap.pickup_seen = now;
    hud_seq_end();
    return 1;
}

/* The health catch's read: the score and the held item, or under the
 * HUD log all seventeen. ses and chr have passed the core's lookup. */
static void hud_stats_read(uint32_t ses, uint32_t chr, double now)
{
    int id;
    if (!s_stat_fn) { s_stat.ok = 0; return; }
    if (hud_logging()) {
        for (id = 0; id < ST_N; id++)
            s_stat.v[id] = hud_stat_call(ses, (uint32_t)id, id == ST_F2 ? &s_stat.f2
                                                         : id == ST_F3 ? &s_stat.f3 : NULL);
        hud_stats_log(ses, chr, now);
        hud_grade_score(s_stat.v[ST_SCORE], now);
    } else {
        s_stat.v[ST_SCORE] = hud_stat_call(ses, ST_SCORE, NULL);
        s_stat.v[ST_ITEM] = hud_stat_call(ses, ST_ITEM, NULL);
    }
    cheats_buttons_step(ses);   /* Cheats batch 1: the refill buttons */
    s_stat.ok = 1;
}

/* ---- Split screen, stacked ------------------------------------------------
 * The SPLIT SCREEN LAYOUT row: two players one above the other, where the game
 * has them side by side (port/split_stack.h has what changes and why). Two
 * players' rows of the game's tables are swapped when the row is changed, all
 * of them or none; from then on a camera set for a stacked part gets the width
 * that suits it. One, three and four players never come near any of it. */
extern void nv2a_ws_note_split(void);
__attribute__((weak)) int dk_menu_split_stacked(void);
__attribute__((weak)) int dk_menu_split_stacked(void) { return 0; }
static int s_stack;                 /* the tables are ours: 1, the game's: 0 */
static int s_stack_no;              /* they aren't what we know: left alone */
static int s_stack_view;            /* a player's part is being drawn, */
static uint32_t s_stack_dev;        /* and into a boost's square picture on this device */

static int split_stacked(void) { return __atomic_load_n(&s_stack, __ATOMIC_ACQUIRE); }
/* Two players share the screen, and it is stacked. */
static int split_stack_two(void)
{
    uint32_t mgr;
    if (!split_stacked() || !xbox_guest_span(0x22FCE0u, 4u)) return 0;
    mgr = MEM32(0x22FCE0u);
    return xbox_guest_span(mgr, 0x7868u + SPLIT_CAMERAS + 4u) && MEM32(mgr + 0x7868u + SPLIT_CAMERAS) == 2u;
}

/* The tables as the row has it. They are looked at, not remembered: a new run
 * of the game starts from its own again. */
static void split_stack_sync(void)
{
    const int want = dk_menu_split_stacked() != 0;
    int i, k, now, held = 0;
    if (s_stack_no || !xbox_guest_span(k_stack_row[0].va, 4u * STACK_WORDS)) return;
    now = MEM32(k_stack_row[0].va + 8u) == 640u;
    if (now != want) {
        for (i = 0; i < STACK_ROWS; i++) {
            uint32_t at[STACK_WORDS];
            for (k = 0; k < k_stack_row[i].n; k++) at[k] = MEM32(k_stack_row[i].va + 4u * (uint32_t)k);
            held += stack_row_is(&k_stack_row[i], at) != !want;
        }
        if (held) {
            s_stack_no = 1;
            fprintf(stderr, "[SPLIT] the game's layout for two isn't the one we know in %d of %d places: left as it is\n", held, (int)STACK_ROWS);
        } else {
            for (i = 0; i < STACK_ROWS; i++)
                for (k = 0; k < k_stack_row[i].n; k++)
                    MEM32(k_stack_row[i].va + 4u * (uint32_t)k) =
                        stack_word(&k_stack_row[i], want ? k_stack_row[i].stack : k_stack_row[i].side, k);
            now = want;
            fprintf(stderr, "[SPLIT] two players %s\n", want ? "stacked" : "side by side");
        }
    }
    __atomic_store_n(&s_stack, now, __ATOMIC_RELEASE);
}

static int split_stack_device(uint32_t a)
{
    return !(a & 3u) && xbox_guest_span(a, STACK_DEV_PIXEL + 4u) && MEM32(a) == STACK_DEV_VT;
}
/* A boost's picture is done with: pixels are square again. */
static void split_stack_square(void)
{
    if (s_stack_dev && split_stack_device(s_stack_dev))
        MEMF(s_stack_dev + STACK_DEV_PIXEL) = 1.0f;
    s_stack_dev = 0;
}

/* The camera is being set (its arguments are on the stack: the device, the
 * angle and the depths). For a stacked part the angle becomes ours; the
 * device's own word for it is given back after, by the caller, since the next
 * part sets the camera from that. Returns the device then, with the angle. */
static uint32_t split_stack_camera(uint32_t *angle)
{
    uint32_t dev, at, x, y, w, h;
    if (!split_stacked() || !xbox_guest_span(g_esp, 20u)) return 0;
    at = g_esp + 8u;
    dev = MEM32(g_esp + 4u);
    if (!split_stack_device(dev)) { dev = g_ecx; at = g_esp + 4u; }
    if (!split_stack_device(dev)) return 0;
    split_stack_square();
    x = MEM32(STACK_VIEW_VA); y = MEM32(STACK_VIEW_VA + 4u); w = MEM32(STACK_VIEW_VA + 8u); h = MEM32(STACK_VIEW_VA + 12u);
    if (!split_stack_two()) return 0;
    *angle = MEM32(at);
    if (stack_part(x, y, w, h)) nv2a_ws_note_split();   /* no 320-wide part for the renderer to know it by */
    else if (s_stack_view && stack_square(x, y, w, h) && !stack_flat(*angle) && MEMF(dev + STACK_DEV_PIXEL) == 1.0f) {
        s_stack_dev = dev;
        MEMF(dev + STACK_DEV_PIXEL) = stack_pixel(w, h);
    } else return 0;
    MEM32(at) = stack_angle(*angle);
    return dev;
}
/* A player's part starts (or has been) drawn. */
static void split_stack_view(int in)
{
    s_stack_view = in;
    if (!in) split_stack_square();
}

/* A marker over somebody, where it belongs in a stacked part. */
static void split_stack_marker(int i)
{
    const uint32_t node = g_ecx, at = node + k_stack_marker[i].add;
    const recomp_func_t draw = recomp_lookup(k_stack_marker[i].va);
    float x, y;
    uint32_t who;
    if (!split_stack_two() || !xbox_guest_span(node, 0x98u) || (who = MEM32(node + k_stack_marker[i].who)) > 1u
        || MEMF(at) != STACK_ADD_X || MEMF(at + 4u) != STACK_ADD_Y) { draw(); return; }
    stack_marker((int)who, &x, &y);
    MEMF(at) = x; MEMF(at + 4u) = y;
    draw();
    if (MEMF(at) == x && MEMF(at + 4u) == y) { MEMF(at) = STACK_ADD_X; MEMF(at + 4u) = STACK_ADD_Y; }
}
static void split_stack_marker_0(void) { split_stack_marker(0); }
static void split_stack_marker_1(void) { split_stack_marker(1); }
static void split_stack_marker_2(void) { split_stack_marker(2); }
static recomp_func_t split_stack_hook(uint32_t va)
{
    static const recomp_func_t f[STACK_MARKERS] = { split_stack_marker_0, split_stack_marker_1, split_stack_marker_2 };
    int i;
    if (split_stacked())
        for (i = 0; i < STACK_MARKERS; i++)
            if (va == k_stack_marker[i].va) return recomp_lookup(va) ? f[i] : (recomp_func_t)0;
    return (recomp_func_t)0;
}

/* ---- Split screen --------------------------------------------------------
 * Two to four players: each one's boost, cans, score, pickup, place and lap go
 * on the one cassette they share, and how far each has got on the line through
 * it (port/hud_split.h). A piece is taken only once its window, its camera and
 * its part of the screen are found, and what it holds reads as what it is;
 * everything else, and every other piece of the HUD, is the game's as before.
 * On a row of the menu, SPLIT SCREEN HUD, and with the Deck. */
__attribute__((weak)) int dk_menu_split_hud(void);
__attribute__((weak)) int dk_menu_split_hud(void) { return 0; }
__attribute__((weak)) int dk_menu_phone_hud_off(void);

static void hud_px_through(int piece);
enum { SPLIT_BOOST, SPLIT_CANS, SPLIT_ITEM, SPLIT_SCORE, SPLIT_PLACE, SPLIT_LAP, SPLIT_PIECES };
static struct {
    double seen[SPLIT_SIDES][SPLIT_PIECES], line_seen, any_seen, aside;
    int n, who[SPLIT_SIDES];
    int32_t hp[SPLIT_SIDES], hpmax[SPLIT_SIDES], cans[SPLIT_SIDES], cap[SPLIT_SIDES], score[SPLIT_SIDES];
    int pickup[SPLIT_SIDES], spin[SPLIT_SIDES], nth[SPLIT_SIDES], lap[SPLIT_SIDES], laps[SPLIT_SIDES];
    float fade[SPLIT_SIDES], at[SPLIT_SIDES], ball;
    uint32_t kind[SPLIT_SIDES];
} s_split;
static uint32_t s_split_seq;
static unsigned long s_cnt_split_skip;

/* How many share the screen, 0 with one. */
static int hud_split_players(void)
{
    uint32_t mgr = hud_ptr_ok(s_hud_lk[LK_MGR], 4u) ? MEM32(s_hud_lk[LK_MGR]) : 0;
    const uint32_t at = s_hud_lk[LK_MGR_NEED] + SPLIT_CAMERAS;
    return hud_ptr_ok(mgr, at + 4u) ? split_count(MEM32(mgr + at)) : 0;
}

static int hud_split_ours(void)
{
    return hud_skip_style() != 0 && !recomp_hud_hidden() && !dk_menu_phone_hud_off() && dk_menu_split_hud();
}

/* The window numbered id, with its skater and its part of the screen, or 0. */
static uint32_t hud_split_window(uint32_t id, int n, uint32_t *bits, uint32_t *chr, int *side)
{
    const uint32_t mgr = MEM32(s_hud_lk[LK_MGR]);       /* checked with the players */
    uint32_t ses, cid, cam, view;
    if (id >= s_hud_lk[LK_ID_MAX]) return 0;
    ses = MEM32(mgr + id * 4u + s_hud_lk[LK_TABLE]);
    if (!hud_ptr_ok(ses, s_hud_lk[LK_SES_NEED])) return 0;
    cid = MEM32(ses + s_hud_lk[LK_SES_CID]);
    if (cid >= s_hud_lk[LK_ID_MAX]) return 0;
    cam = MEM32(mgr + cid * 4u + s_hud_lk[LK_TABLE]);
    if (!hud_ptr_ok(cam, SPLIT_CAMERA_VIEW + 4u)) return 0;
    *chr = MEM32(cam + s_hud_lk[LK_HOLD_CHR]);
    view = MEM32(cam + SPLIT_CAMERA_VIEW);
    if (!hud_ptr_ok(*chr, s_hud_lk[LK_CHR_NEED]) || view >= (uint32_t)n) return 0;
    *bits = MEM32(ses + s_hud_lk[LK_SES_BITS]);
    *side = (int)view;
    return ses;
}

static void hud_split_begin(void) { __atomic_add_fetch(&s_split_seq, 1u, __ATOMIC_ACQ_REL); }
static void hud_split_end(int n, int i, int what, uint32_t chr, double now)
{
    const uint32_t who = MEM32(chr + SPLIT_CHR_WHO);
    s_split.n = n;
    s_split.who[i] = hud_skater_valid(who) ? (int)who : -1;
    s_split.seen[i][what] = s_split.any_seen = now;
    __atomic_add_fetch(&s_split_seq, 1u, __ATOMIC_RELEASE);
}

/* One of the core's four pieces with the screen shared: 1 when it has been
 * dealt with, whoever drew it, and 0 with one player. The game's speed is left
 * where it is, if it has one there. */
static int hud_split_piece(int piece, uint32_t node, uint32_t id, double now)
{
    static int l_n = -1;
    const int n = hud_split_players();
    uint32_t bits = 0, chr = 0, ses;
    int i = 0, take = 0;
    if (n != l_n && hud_logging())
        fprintf(stderr, "[HUDSPLIT] t=%.2f %d share the screen, %lu left out so far\n", now, n, s_cnt_split_skip);
    l_n = n;
    if (!n) return 0;
    hud_seq_begin(); s_snap.multi_until = now + 0.5; hud_seq_end();
    s_hud_reason = "multi";
    if (piece != HUD_GAUGE && hud_split_ours() && (ses = hud_split_window(id, n, &bits, &chr, &i)) != 0
        && (bits & s_hud_mask[piece]) != 0) {
        if (piece == HUD_HEALTH) {
            const int32_t hp = (int32_t)MEM32(chr + s_hud_fl[FL_HP]), most = (int32_t)MEM32(chr + s_hud_fl[FL_HPMAX]);
            if ((take = most > 0) != 0) {
                hud_split_begin();
                s_split.hp[i] = hp; s_split.hpmax[i] = most;
                hud_split_end(n, i, SPLIT_BOOST, chr, now);
            }
        } else if (piece == HUD_SPRAY) {
            const int32_t cans = (int32_t)MEM32(chr + s_hud_fl[FL_CANS]), cap = (int32_t)MEM32(chr + s_hud_fl[FL_CAP]);
            if ((take = cans >= 0 && cans <= 999 && cap > 0) != 0) {
                hud_split_begin();
                s_split.cans[i] = cans; s_split.cap[i] = cap;
                hud_split_end(n, i, SPLIT_CANS, chr, now);
            }
        } else if (s_stat_fn && __atomic_load_n(&s_px_any, __ATOMIC_ACQUIRE) > 0) {
            /* the slot: empty, or with a pickup that is known (hud_rules.h) */
            const int32_t item = hud_stat_call(ses, ST_ITEM, NULL), icon = (int32_t)MEM32(node + s_hud_poff[PO_ITEM_ICON]);
            const int known = hud_item_plausible(item);
            const uint32_t state = MEM32(node + s_hud_poff[PO_ITEM_STATE]);
            const float fade = MEMF(node + s_hud_poff[PO_ITEM_FADE]);
            const int p = hud_item_pickup(state, (int32_t)MEM32(node + s_hud_poff[PO_ITEM_HELD]), icon,
                                          (int32_t)MEM32(node + s_hud_poff[PO_ITEM_SPIN]), known, item);
            take = hud_item_slot_idle(state, icon, known, item);
            if (!take && p >= 0 && hud_unit(fade)) {
                take = 1;
                hud_split_begin();
                s_split.pickup[i] = p;
                s_split.spin[i] = state == HUD_ITEM_SPIN;
                s_split.fade[i] = state == HUD_ITEM_SPIN ? 1.0f : fade;
                hud_split_end(n, i, SPLIT_ITEM, chr, now);
            }
        }
    }
    if (take) { s_cnt_split_skip++; g_esp += 8; }       /* ret 4 */
    else hud_through(piece);
    return 1;
}

/* A score, a place or a lap with the screen shared, the same way: each knows
 * its own window, and is what the window's own count says. */
static int hud_split_side(int piece)
{
    const uint32_t node = g_ecx, own = piece == PX_JET ? SPLIT_SCORE_OWNER : piece == PX_PLACE ? SPLIT_PLACE_OWNER : SPLIT_LAP_OWNER;
    const uint32_t bit = piece == PX_JET ? SPLIT_SCORE_BIT : piece == PX_PLACE ? SPLIT_PLACE_BIT : SPLIT_LAP_BIT;
    const double now = jsrf_now();
    const int n = hud_split_players();
    uint32_t bits = 0, chr = 0, ses;
    int i = 0, take = 0;
    if (!n) return 0;
    if (hud_split_ours() && s_stat_fn && hud_ptr_ok(g_esp, 8u) && MEM32(g_esp + 4u) == s_hud_lk[LK_DRAW_PASS]
        && hud_ptr_ok(node, own + 4u) && (ses = hud_split_window(MEM32(node + own), n, &bits, &chr, &i)) != 0 && (bits & bit)) {
        const int32_t v = hud_stat_call(ses, piece == PX_JET ? ST_SCORE : piece == PX_PLACE ? ST_PLACE : ST_LAP, NULL);
        const int32_t at = piece == PX_JET ? v : (int32_t)MEM32(node + s_hud_poff[piece == PX_PLACE ? PO_PLACE : PO_LAP]);
        const int32_t laps = piece == PX_LAP ? (int32_t)MEM32(node + s_hud_poff[PO_LAPS]) : 0;
        take = piece == PX_JET ? v >= 0 : piece == PX_PLACE ? at <= SPLIT_SIDES && hud_place_ok(at, 1, v) : hud_lap_ok(at, laps, 1, v);
        if (take) {
            hud_split_begin();
            if (piece == PX_JET) s_split.score[i] = v;
            else if (piece == PX_PLACE) s_split.nth[i] = at;
            else { s_split.lap[i] = at; s_split.laps[i] = laps; }
            hud_split_end(n, i, piece == PX_JET ? SPLIT_SCORE : piece == PX_PLACE ? SPLIT_PLACE : SPLIT_LAP, chr, now);
        }
    }
    if (take) { s_cnt_split_skip++; g_esp += 8; }       /* ret 4 */
    else hud_px_through(piece);
    return 1;
}

/* Words across the whole screen: with three or four, or two stacked, the
 * cassette is right where they come, so it stands aside for them. */
static void hud_split_words(void)
{
    if (!hud_split_players()) return;
    hud_split_begin();
    s_split.aside = jsrf_now();
    __atomic_add_fetch(&s_split_seq, 1u, __ATOMIC_RELEASE);
}

/* How far each has got. The game's line runs where the cassette is, so the
 * cassette has it; with one player, and with no cassette up, it is the game's. */
static void hud_line_caught(int piece)
{
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    uint32_t kind[SPLIT_SIDES], phase;
    float at[SPLIT_SIDES], ball = -1;
    int i;
    if (!hud_split_players() || !hud_split_ours() || now - s_split.any_seen > 0.25
        || !hud_ptr_ok(g_esp, 8u) || MEM32(g_esp + 4u) != s_hud_lk[LK_DRAW_PASS] || !hud_ptr_ok(node, s_px_need[piece])) {
        hud_px_through(piece);
        return;
    }
    for (i = 0; i < SPLIT_SIDES; i++) {
        const uint32_t m = node + LINE_BALL_FIRST + LINE_BALL_SIZE * (uint32_t)i;
        kind[i] = MEM32(piece == PX_LINE2 ? m + LINE_BALL_KIND : node + LINE_RACE_KIND + 4u * (uint32_t)i);
        at[i] = MEMF(piece == PX_LINE2 ? m + LINE_BALL_AT : node + LINE_RACE_AT + 4u * (uint32_t)i);
    }
    phase = MEM32(node + (piece == PX_LINE2 ? LINE_BALL_PHASE : LINE_RACE_PHASE));
    if (piece == PX_LINE2) ball = MEMF(node + LINE_BALL_WITH);
    if (!split_line_ok(phase, kind, at)) { hud_px_through(piece); return; }
    hud_split_begin();
    memcpy(s_split.kind, kind, sizeof kind);
    memcpy(s_split.at, at, sizeof at);
    s_split.ball = ball >= 0 && ball <= 1 ? ball : -1;
    s_split.line_seen = now;
    __atomic_add_fetch(&s_split_seq, 1u, __ATOMIC_RELEASE);
    s_cnt_split_skip++;
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_line(void)  { hud_line_caught(PX_LINE); }
static void hud_hook_line2(void) { hud_line_caught(PX_LINE2); }

/* The overlay's view of it: 0 when there is nothing to draw. */
int xbox_hud_read_split(HudSplit *out)
{
    const double now = jsrf_now();
    typeof(s_split) sp;
    int i, k, tries;
    memset(&sp, 0, sizeof sp);
    memset(out, 0, sizeof *out);
    for (tries = 0; tries < 1000; tries++) {
        const uint32_t a = __atomic_load_n(&s_split_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        sp = s_split;
        if (__atomic_load_n(&s_split_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    if (tries == 1000 || !sp.n || now - sp.any_seen >= 0.1) return 0;
    out->stacked = sp.n == 2 && split_stacked();
    if ((sp.n > 2 || out->stacked) && sp.aside > 0 && now - sp.aside < 0.1) { memset(out, 0, sizeof *out); return 0; }
    out->n = sp.n;
    for (i = 0; i < sp.n; i++) {
        HudSplitSide *s = &out->side[i];
        int up[SPLIT_PIECES];
        for (k = 0; k < SPLIT_PIECES; k++) up[k] = sp.seen[i][k] > 0 && now - sp.seen[i][k] < 0.1;
        s->boost = up[SPLIT_BOOST]; s->cans = up[SPLIT_CANS]; s->item = up[SPLIT_ITEM];
        s->score = up[SPLIT_SCORE]; s->place = up[SPLIT_PLACE]; s->lap = up[SPLIT_LAP];
        s->who = sp.who[i];
        s->health = sp.hpmax[i] > 0 ? (float)sp.hp[i] / (float)sp.hpmax[i] : 0;
        s->health = s->health > 0 ? s->health < 1 ? s->health : 1 : 0;
        s->can = sp.cans[i]; s->can_most = sp.cap[i];
        s->points = (uint32_t)sp.score[i];
        s->pickup = sp.pickup[i]; s->pickup_spin = sp.spin[i]; s->pickup_fade = sp.fade[i];
        s->nth = sp.nth[i]; s->lap_now = sp.lap[i]; s->laps = sp.laps[i];
    }
    out->line = sp.line_seen > 0 && now - sp.line_seen < 0.1;
    for (i = 0; i < SPLIT_SIDES; i++) { out->kind[i] = (int)sp.kind[i]; out->at[i] = sp.at[i]; }
    out->ball = sp.ball;
    return 1;
}
/* A side's skater for its label: as the Deck's own, or "" when it isn't known. */
void xbox_hud_split_name(int who, char *out, size_t n)
{
    hud_skater_label(encore_env_get("RECOMP_DK_HUD_RIDER_NAMES"), skater_name(who), who >= 0, (uint32_t)who, 0, 0, out, n);
}

static void hud_caught(int piece)
{
    static int id_valid;
    static uint32_t latched;
    static double id_seen, multi_until, last_log;
    uint32_t node = g_ecx, arg, id, mgr = 0, ses = 0, chr = 0, bits = 0;
    double now = jsrf_now();
    int visible, skip, logging = hud_logging();
    if (!hud_ptr_ok(g_esp, 8u)) { s_hud_reason = "stack"; hud_through(piece); return; }
    arg = MEM32(g_esp + 4u);
    if (arg != s_hud_lk[LK_DRAW_PASS]) {   /* depth/no-op: never skipped */
        s_cnt_other++; s_hud_reason = "otherpass"; hud_through(piece); return;
    }
    if (!hud_ptr_ok(node, s_hud_idoff[piece] + 4u)) {
        s_hud_reason = "lookup"; hud_through(piece); return;
    }
    id = MEM32(node + s_hud_idoff[piece]);
    if (hud_split_piece(piece, node, id, now)) return;
    if (id_valid && id != latched && (now - id_seen < 0.25 || now < multi_until))
        multi_until = now + 0.5;
    if (now < multi_until) {
        hud_seq_begin(); s_snap.multi_until = multi_until; hud_seq_end();
        s_hud_reason = "multi"; hud_through(piece); return;
    }
    latched = id; id_valid = 1; id_seen = now;
    if (hud_ptr_ok(s_hud_lk[LK_MGR], 4u)) mgr = MEM32(s_hud_lk[LK_MGR]);
    if (!hud_ptr_ok(mgr, s_hud_lk[LK_MGR_NEED])) mgr = 0;
    if (mgr && (int32_t)id >= 0 && id < s_hud_lk[LK_ID_MAX])
        ses = MEM32(mgr + id * 4u + s_hud_lk[LK_TABLE]);
    if (hud_ptr_ok(ses, s_hud_lk[LK_SES_NEED])) {
        uint32_t cid = MEM32(ses + s_hud_lk[LK_SES_CID]), holder = 0;
        bits = MEM32(ses + s_hud_lk[LK_SES_BITS]);
        if (mgr && (int32_t)cid >= 0 && cid < s_hud_lk[LK_ID_MAX])
            holder = MEM32(mgr + cid * 4u + s_hud_lk[LK_TABLE]);
        if (hud_ptr_ok(holder, s_hud_lk[LK_HOLD_NEED]))
            chr = MEM32(holder + s_hud_lk[LK_HOLD_CHR]);
        if (!hud_ptr_ok(chr, s_hud_lk[LK_CHR_NEED])) chr = 0;
    } else ses = 0;
    if (!chr) { s_hud_reason = "lookup"; hud_through(piece); return; }
    visible = (bits & s_hud_mask[piece]) != 0;
    /* Before the snapshot opens, not inside it: the getter is guest code,
     * and the overlay's reader would spin on an open sequence meanwhile. */
    if (piece == HUD_HEALTH) {
        hud_stats_read(ses, chr, now);
        s_core.ses = ses;
        s_core.at = now;
        hud_combo_poll(ses, now);
        hud_tags_stage_check(now);
        hud_left_frame_read(now);
    } else if (piece == HUD_BOOST && s_stat_fn) {
        /* the slot's own frame: its item fresh, for its own decision */
        s_stat.v[ST_ITEM] = hud_stat_call(ses, ST_ITEM, NULL);
        s_stat.ok = 1;
    }
    hud_seq_begin();
    s_snap.hp = (int32_t)MEM32(chr + s_hud_fl[FL_HP]);
    s_snap.hpmax = (int32_t)MEM32(chr + s_hud_fl[FL_HPMAX]);
    s_snap.cans = (int32_t)MEM32(chr + s_hud_fl[FL_CANS]);
    s_snap.cap = (int32_t)MEM32(chr + s_hud_fl[FL_CAP]);
    s_snap.gauge = MEMF(chr + s_hud_fl[FL_GAUGE]);
    s_snap.gaugemax = MEMF(chr + s_hud_fl[FL_GAUGEMAX]);
    s_snap.boosting = MEM32(chr + s_hud_fl[FL_TIMER]) != 0 || air_burst_on(chr);
    /* Ready by the item stat, not by +0xFB4 != -1: that reads as ready
     * for any pickup held, if it is the item (the HUD log has both). */
    s_snap.item_ok = s_stat.ok && hud_item_plausible(s_stat.v[ST_ITEM]);
    s_snap.item = s_stat.v[ST_ITEM];
    s_snap.ready = hud_boost_ready(s_snap.item_ok, s_snap.item, s_snap.cans,
                                   (int32_t)s_hud_lk[LK_BOOST_COST]);
    s_snap.score = s_stat.ok ? s_stat.v[ST_SCORE] : (int32_t)MEM32(chr + s_hud_fl[FL_SCORE]);
    s_snap.seen[piece] = now; s_snap.visible[piece] = visible;
    s_snap.valid = 1;
    hud_seq_end();
    if (logging && now - last_log >= 1.0) {
        last_log = now;
        fprintf(stderr, "[HUD] t=%.2f style %d hp %d/%d cans %d/%d "
                "gauge %.3f/%.3f boosting %d ready %d visible %d%d%d%d "
                "skipped %lu/%lu/%lu/%lu through %lu otherpass %lu "
                "fallback %s score %d trio %d x%d %d total %d fade %.2f "
                "tvis %d tricks %u (case %u) cskip %lu/%lu nskip %lu getter %d item %d\n",
                now, xbox_hud_style(), s_snap.hp,
                s_snap.hpmax, s_snap.cans, s_snap.cap, s_snap.gauge,
                s_snap.gaugemax, s_snap.boosting, s_snap.ready,
                s_snap.visible[0], s_snap.visible[1], s_snap.visible[2],
                s_snap.visible[3], s_cnt_skip[0], s_cnt_skip[1],
                s_cnt_skip[2], s_cnt_skip[3], s_cnt_through, s_cnt_other,
                s_hud_reason, s_snap.score, s_trio.base, s_trio.mult,
                s_trio.accum, s_trio.combo.total, s_trio.fade, s_trio.visible,
                s_trio.tricks, s_trio.tricks_case, s_cnt_trio_skip, s_cnt_count_skip,
                s_cnt_name_skip, s_stat.ok, s_snap.item);
    }
    skip = hud_piece_skip(xbox_hud_style(), visible, hud_skip_style() != 0);
    /* The boost icon has no piece of its own in the kit: it goes only
     * while the redrawn meter it belongs to is fresh and visible. */
    if (skip && piece == HUD_BOOST
        && !(s_snap.visible[HUD_GAUGE] && now - s_snap.seen[HUD_GAUGE] < 0.1))
        skip = 0;
    /* The same node is the game's item slot. A pickup held or spinning in
     * goes on Deck's own tape (hud_slot_pickup); one that can't be told
     * for sure keeps the game's slot (the bit alone once had Deck leave
     * out every pickup, in practice races and Flag among them). */
    if (piece == HUD_BOOST && !hud_slot_idle(node, chr, now, skip)
        && !(skip && hud_slot_pickup(node, now)))
        skip = 0;
    /* HUD hide (item 39): while White has the HUD off, a visible
     * piece is left out whichever the style -- the host draws
     * nothing in its place. */
    if (!skip && visible && recomp_hud_hidden()) skip = 1;
    if (!visible) s_hud_reason = "hidden";
    else if (skip) s_hud_reason = "none";
    if (skip) { s_cnt_skip[piece]++; g_esp += 8; return; }  /* ret 4 */
    hud_through(piece);
}
static void hud_hook_health(void) { hud_caught(HUD_HEALTH); }
static void hud_hook_gauge(void)  { hud_caught(HUD_GAUGE); }
static void hud_hook_spray(void)  { hud_caught(HUD_SPRAY); }
static void hud_hook_boost(void)  { hud_caught(HUD_BOOST); }
static void hud_hook_trio(void);
static void hud_hook_count(void);
static void hud_hook_soul(void);
static void hud_hook_name(void);   /* T3: the trick name's draw (0x1045D0) */
static void hud_hook_call(void);
static void hud_hook_run(void);
static void hud_hook_jet(void);
static void hud_hook_line(void);
static void hud_hook_line2(void);
static void hud_hook_load(void);
static void hud_hook_pause(void);
static void hud_hook_pause2(void);
static void hud_hook_map(void);
static void hud_hook_city(void);
static void hud_hook_book(void);
static void hud_hook_skaters(void);
static int page_ours(int k, double now);
static void hud_hook_brief(void);
static void hud_hook_course(void);
static const recomp_func_t k_garage_hook[GARAGE_PAGES + 1];
static void hud_hook_tags(void);
static void hud_hook_timer(void);
static void hud_hook_place(void);
static void hud_hook_lap(void);
static void hud_hook_banner(void);
static void hud_hook_count_word(void);
static void hud_hook_word(void);
static void hud_hook_named(void);
static recomp_func_t hud_watch_hook(uint32_t va);

#define HUD_CODE_LO 0xF8000u
#define HUD_CODE_HI 0x110000u
#define PAGE_CODE_LO 0x111000u
#define PAGE_CODE_HI 0x120000u
#define LOAD_CODE_LO 0x66000u
#define LOAD_CODE_HI 0x6F000u
static uint32_t s_talk_button_va;       /* the talk boxes' button's draw, 0 not known */
static void hud_hook_talk(void);
static void hud_hook_radio(void);
static void hud_hook_face(void);
static void hud_hook_talk_button(void);
static void hud_hook_scores(void);
static void hud_hook_ask(void);
static void hud_hook_again(void);
static void hud_hook_message(void);
static recomp_func_t hud_producer_hook(uint32_t va)
{
    if (__atomic_load_n(&s_hud_any, __ATOMIC_ACQUIRE) < 0) xbox_hud_known();
    if (__atomic_load_n(&s_hud_any, __ATOMIC_ACQUIRE) <= 0)
        return (recomp_func_t)0;
    if (hud_logging()) {
        recomp_func_t w = hud_watch_hook(va);
        if (w) return w;
    }
    /* The HUD's draws lie in one run of the game's code, the pause page's in
     * another and the loading screen's and the messages' in a third; most calls
     * that come through here are in none of them: a test for each. */
    if (va - HUD_CODE_LO >= HUD_CODE_HI - HUD_CODE_LO) {
        if ((va - PAGE_CODE_LO < PAGE_CODE_HI - PAGE_CODE_LO || va - LOAD_CODE_LO < LOAD_CODE_HI - LOAD_CODE_LO)
            && __atomic_load_n(&s_px_any, __ATOMIC_ACQUIRE) > 0) {
            if (va == s_px_va[PX_MSG])    return hud_hook_message;
            if (va == s_px_va[PX_RUN])    return hud_hook_run;
            if (va == s_px_va[PX_LOAD])   return hud_hook_load;
            if (va == s_px_va[PX_PAUSE])  return hud_hook_pause;
            if (va == s_px_va[PX_PAUSE2]) return hud_hook_pause2;
            if (va == s_px_va[PX_MAP])    return hud_hook_map;
            if (va == s_px_va[PX_CITY])   return hud_hook_city;
            if (va == s_px_va[PX_BOOK])   return hud_hook_book;
            if (va == s_px_va[PX_SKATERS]) return hud_hook_skaters;
            if (va == s_px_va[PX_BRIEF])  return hud_hook_brief;
            if (va == s_px_va[PX_COURSE]) return hud_hook_course;
            if (va >= PAGE_CODE_LO)
                for (int i = 0; i <= GARAGE_PAGES; i++) if (va == s_px_va[PX_GARAGE + i]) return k_garage_hook[i];
        }
        return va == s_talk_button_va ? hud_hook_talk_button : (recomp_func_t)0;
    }
    if (va == s_talk_button_va) return hud_hook_talk_button;
    { const recomp_func_t stack = split_stack_hook(va); if (stack) return stack; }
    if (va == s_hud_va[HUD_HEALTH]) return hud_hook_health;
    if (va == s_hud_va[HUD_GAUGE])  return hud_hook_gauge;
    if (va == s_hud_va[HUD_SPRAY])  return hud_hook_spray;
    if (va == s_hud_va[HUD_BOOST])  return hud_hook_boost;
    if (__atomic_load_n(&s_sc_any, __ATOMIC_ACQUIRE) > 0) {
        if (va == s_sc_va[SC_TRIO])  return hud_hook_trio;
        if (va == s_sc_va[SC_COUNT]) return hud_hook_count;
    }
    /* T3: the trick name's catch, on its own validated interface.
     * (T1 registered its census catch here ahead of the core; the
     * production catch below carries the census line under the
     * census flag, so the instrument's lines survive the move.) */
    if (__atomic_load_n(&s_name_any, __ATOMIC_ACQUIRE) > 0) {
        if (va == HUD_NAME_VA) return hud_hook_name;
    }
    if (__atomic_load_n(&s_px_any, __ATOMIC_ACQUIRE) > 0) {
        if (va == s_px_va[PX_SOUL])  return hud_hook_soul;
        if (va == s_px_va[PX_CALL])  return hud_hook_call;
        if (va == s_px_va[PX_RADIO]) return hud_hook_radio;
        if (va == s_px_va[PX_TAGS])  return hud_hook_tags;
        if (va == s_px_va[PX_TIMER]) return hud_hook_timer;
        if (va == s_px_va[PX_PLACE]) return hud_hook_place;
        if (va == s_px_va[PX_LAP])   return hud_hook_lap;
        if (va == s_px_va[PX_BANNER]) return hud_hook_banner;
        if (va == s_px_va[PX_COUNT]) return hud_hook_count_word;
        if (va == s_px_va[PX_WORD])  return hud_hook_word;
        if (va == s_px_va[PX_NAMED]) return hud_hook_named;
        if (va == s_px_va[PX_TALK])  return hud_hook_talk;
        if (va == s_px_va[PX_FACE])  return hud_hook_face;
        if (va == s_px_va[PX_SCORES]) return hud_hook_scores;
        if (va == s_px_va[PX_ASK])   return hud_hook_ask;
        if (va == s_px_va[PX_AGAIN]) return hud_hook_again;
        if (va == s_px_va[PX_JET])   return hud_hook_jet;
        if (va == s_px_va[PX_LINE])  return hud_hook_line;
        if (va == s_px_va[PX_LINE2]) return hud_hook_line2;
    }
    return (recomp_func_t)0;
}

/* The overlay's view: a piece shows only while its producer ran the
 * draw pass in the last 0.1 s with its visibility bit set, one player
 * only. Pause/cutscene/map drop out by freshness or the bit. */
void xbox_hud_read(int *show, float *health, int *cans, int *cap,
                   float *speed, int *boosting)
{
    double now = jsrf_now();
    int i, tries;
    typeof(s_snap) sn;
    memset(&sn, 0, sizeof sn);
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        sn = s_snap;
        if (__atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    for (i = 0; i < 3; i++) show[i] = 0;
    if (sn.valid && now >= sn.multi_until) {
        show[0] = sn.visible[HUD_HEALTH] && now - sn.seen[HUD_HEALTH] < 0.1;
        show[1] = sn.visible[HUD_SPRAY]  && now - sn.seen[HUD_SPRAY]  < 0.1;
        show[2] = sn.visible[HUD_GAUGE]  && now - sn.seen[HUD_GAUGE]  < 0.1;
    }
    *health = sn.hpmax > 0 ? (float)sn.hp / (float)sn.hpmax : 1.0f;
    if (!(*health > 0)) *health = 0;
    if (*health > 1) *health = 1;
    *cans = sn.cans < 0 ? 0 : sn.cans;
    *cap = sn.cap < 0 ? 0 : sn.cap;
    /* The gauge runs past its stated maximum while a boost runs
     * (hudlog2), so the ratio is held to 0..1. */
    *speed = sn.gaugemax > 0 ? sn.gauge / sn.gaugemax : 0;
    if (!(*speed > 0)) *speed = 0;
    if (*speed > 1) *speed = 1;
    *boosting = show[2] && sn.boosting;
}

/* ---- The scoring catches and the setter wrapper ------------------------
 * The trio and count catches share the core's lookup shape: the
 * node's player id through the manager to the session, every read
 * bounds-checked, a failed shape called through. Only the proven
 * draw pass (argument 0, the core's LK_DRAW_PASS) is ever caught;
 * other passes call through, preserving their node writes. */


/* ---- B1 census instrument (JSRF_HUD_CENSUS builds only) ---------------
 * Build order B1 of the score-display replacement design: prove, per
 * draw pass of the trio and count catches, what a call-through writes.
 * Armed at catch entry (node snapshot + submission counters), the
 * session window is snapshotted once the catch resolves it, and the
 * diff is emitted inside the call-through funnel or at a skip site:
 * one [HUDC] line per caught call. Logging only: with the flag off
 * nothing here exists; with it on, the catches behave exactly as
 * before apart from the logging. Emission rides hud_logging()
 * (RECOMP_DK_HUD_LOG=1). The diff spans catch entry to the draw's
 * return, so on the proven pass it also covers the catch's own
 * getter calls; the non-draw passes run no getter, so their diffs
 * isolate the draw itself (the B2 grading reads those first).
 * dk_ui_draws() counts 2D draws recorded by the DK UI; the kick
 * counter is the executor's, so its delta attributes loosely when
 * work is in flight (no DMA put accessor is exported). */
#ifdef JSRF_HUD_CENSUS
#include "hud_census.h"
#define HUDC_NODE_LEN 0x120u
#define HUDC_SES_OFF  0x16C4u
#define HUDC_SES_LEN  0x30u   /* +0x16C4..+0x16F4: through the +0x16F0 word */
#define HUDC_MAX_OFFS 32u

struct hud_census {
    int armed;
    uint32_t node, ses, arg, id;
    unsigned draws0, kicks0;
    unsigned long calls;
    uint8_t node_snap[HUDC_NODE_LEN];
    uint8_t ses_snap[HUDC_SES_LEN];
};
static struct hud_census s_hudc[SC_PIECES];

extern unsigned dk_ui_draws(void);       /* src/nv2a_dk/nv2a_dk_ui.h */
extern uint32_t nv2a_kick_count(void);   /* src/kernel/xbox_memory_layout.c */

static void hudc_snap(uint8_t *dst, uint32_t va, uint32_t len)
{
    uint32_t i;
    for (i = 0; i < len; i++) dst[i] = MEM8(va + i);
}

static void hud_census_arm(int piece, uint32_t node, uint32_t arg)
{
    struct hud_census *c = &s_hudc[piece];
    c->armed = 0;
    c->ses = 0;
    if (!hud_logging()) return;
    if (!hud_ptr_ok(node, HUDC_NODE_LEN)) return;
    hudc_snap(c->node_snap, node, HUDC_NODE_LEN);
    c->node = node;
    c->arg = arg;
    { uint32_t idoff = piece == SC_TRIO ? 0x120u : 0x138u;
      c->id = hud_ptr_ok(node + idoff, 4u) ? MEM32(node + idoff) : 0u; }
    c->draws0 = dk_ui_draws();
    c->kicks0 = nv2a_kick_count();
    c->armed = 1;
}

static void hud_census_ses(int piece, uint32_t ses)
{
    struct hud_census *c = &s_hudc[piece];
    if (!c->armed || c->ses) return;
    if (!hud_ptr_ok(ses + HUDC_SES_OFF, HUDC_SES_LEN)) return;
    hudc_snap(c->ses_snap, ses + HUDC_SES_OFF, HUDC_SES_LEN);
    c->ses = ses;
}

static void hudc_offs(char *buf, size_t cap, const uint32_t *offs,
                      unsigned total)
{
    size_t used = 0;
    unsigned i, shown = total < HUDC_MAX_OFFS ? total : HUDC_MAX_OFFS;
    buf[0] = 0;
    for (i = 0; i < shown; i++) {
        int w = snprintf(buf + used, cap - used, "%s+%X",
                         i ? "," : "", offs[i]);
        if (w < 0 || (size_t)w >= cap - used) return;
        used += (size_t)w;
    }
    if (total > shown)
        snprintf(buf + used, cap - used, ",+%u", total - shown);
}

static void hud_census_emit(int piece, const char *how)
{
    struct hud_census *c = &s_hudc[piece];
    uint8_t now8[HUDC_NODE_LEN];
    uint32_t offs[HUDC_MAX_OFFS];
    char obuf[256], sbuf[256];
    unsigned nd, ns = 0;
    if (!c->armed) return;
    c->armed = 0;
    c->calls++;
    hudc_snap(now8, c->node, HUDC_NODE_LEN);
    nd = hud_census_diff(c->node_snap, now8, HUDC_NODE_LEN,
                         offs, HUDC_MAX_OFFS);
    hudc_offs(obuf, sizeof obuf, offs, nd);
    if (c->ses) {
        uint8_t snow[HUDC_SES_LEN];
        hudc_snap(snow, c->ses + HUDC_SES_OFF, HUDC_SES_LEN);
        ns = hud_census_diff(c->ses_snap, snow, HUDC_SES_LEN,
                             offs, HUDC_MAX_OFFS);
        hudc_offs(sbuf, sizeof sbuf, offs, ns);
    } else {
        snprintf(sbuf, sizeof sbuf, "n/a");
    }
    fprintf(stderr,
            "[HUDC] %s pass %u %s call %lu draws %u kicks %u "
            "node %08X ndiff %u [%s] ses %08X sdiff %u [%s] id %u\n",
            piece == SC_TRIO ? "trio" : "count", c->arg, how, c->calls,
            dk_ui_draws() - c->draws0, nv2a_kick_count() - c->kicks0,
            c->node, nd, obuf, c->ses, ns, sbuf, c->id);
}

/* Row 431: the soul catch gets a per-frame census line of its own, so
 * a run can catch the failure ReJet logs as an open bug on their side:
 * the game's soul text showing beside the replacement display. One
 * line per caught call that reaches a disposition, naming the node's
 * identifying fields and whether we skipped or called through. The
 * esp-guard exit in hud_soul_caught stays unlogged: with the stack
 * unreadable the call is not a real frame. read=0 marks the
 * pass/pointer early exit, where the node's fields were never read. */
static void hud_census_soul(uint32_t node, uint32_t arg, int read,
                            uint32_t no, uint32_t state, uint32_t fade,
                            uint32_t ses, int32_t found, int ok,
                            const char *how)
{
    static unsigned long calls;
    if (!hud_logging()) return;
    calls++;
    if (read)
        fprintf(stderr,
                "[HUDC] soul pass %u %s call %lu node %08X no %u state %u "
                "fade %08X ses %08X found %d ok %d style %d\n",
                arg, how, calls, node, no, state, fade, ses, found, ok,
                xbox_hud_style());
    else
        fprintf(stderr,
                "[HUDC] soul pass %u %s call %lu node %08X noread\n",
                arg, how, calls, node);
}
/* ---- T1: the trick-name census (design section 3.3a, step T1) --------
 * Logging only at the label node's draw (0x1045D0), the trick name's
 * text. (As built for T1 the catch always called through; the
 * production T3 catch below now carries this line under the census
 * flag, ahead of its own disposition, so a census build still sees
 * every call exactly as T1 did.)
 * Per call: the node's string id (+0x44) and table kind (+0x4C), the
 * slide (+0x64) and alpha (+0x60) fields its lifetime rides on, the
 * language the game's own getter returns, the length of the string
 * those resolve to in the game's own tables, and a glyph verdict
 * against the Deck kit's set. The string is resolved here read-only,
 * exactly as the draw resolves it (the per-language pointer table
 * for the kind, indexed as hud_census.h's routing says), and its
 * text is never printed -- length and verdict only. Emission rides
 * hud_logging() (RECOMP_DK_HUD_LOG=1), like the rest of the family. */

/* The game's language getter (0x43700), called the way the draw
 * calls it: thiscall on the object at 0x1FC724, one stack dword
 * (the draw's own 1.0f), the register discipline of hud_stat_call.
 * Returns the language index, or -1 if the call could not be made. */
extern void sub_00043700(void);
static int32_t hud_census_lang(void)
{
    static recomp_func_t fn;
    uint32_t sv[8];
    int32_t r;
    if (!fn) fn = recomp_lookup(0x00043700u);
    if (!fn) return -1;
    sv[0] = g_eax; sv[1] = g_ecx; sv[2] = g_edx; sv[3] = g_ebx;
    sv[4] = g_esp; sv[5] = g_ebp; sv[6] = g_esi; sv[7] = g_edi;
    g_esp -= 4; MEMW32(g_esp, 0x3F800000u);
    g_esp -= 4; MEMW32(g_esp, 0x00043700u);
    g_ecx = 0x1FC724u;
    fn();
    r = (int32_t)g_eax;
    g_eax = sv[0]; g_ecx = sv[1]; g_edx = sv[2]; g_ebx = sv[3];
    g_esp = sv[4]; g_ebp = sv[5]; g_esi = sv[6]; g_edi = sv[7];
    return r;
}

/* Resolve (kind, id, lang) to the game's string, read-only and
 * bounded at every step: 1 = resolved, every byte in the kit's
 * glyph set; -1 = resolved with a byte outside it (*bad_out holds
 * the first); 0 = could not resolve within bounds. */
static int hud_census_name_resolve(int32_t kind, uint32_t id, int32_t lang,
                                   unsigned *len_out, unsigned *bad_out)
{
    uint32_t base = hud_census_name_base(kind);
    uint32_t index = hud_census_name_index(kind, id);
    uint32_t arr, str;
    unsigned len;
    int bad = -1;
    *len_out = 0; *bad_out = 0;
    if (lang < 0 || lang > 15 || index > 0x10000u) return 0;
    if (!hud_ptr_ok(base + (uint32_t)lang * 4u, 4u)) return 0;
    arr = MEM32(base + (uint32_t)lang * 4u);
    if (!hud_ptr_ok(arr + index * 4u, 4u)) return 0;
    str = MEM32(arr + index * 4u);
    for (len = 0; len < 128u; len++) {
        uint8_t ch;
        if (!hud_ptr_ok(str + len, 1u)) return 0;
        ch = MEM8(str + len);
        if (!ch) break;
        if (bad < 0 && !hud_census_glyph_ok(ch)) bad = ch;
    }
    if (len >= 128u) return 0;   /* no NUL within bounds */
    *len_out = len;
    if (bad >= 0) { *bad_out = (unsigned)bad; return -1; }
    return 1;
}

static void hud_census_name(uint32_t node, uint32_t arg)
{
    static unsigned long calls;
    uint32_t id;
    int32_t kind, lang;
    float slide, fade;
    unsigned len = 0, bad = 0;
    int v;
    char verdict[24];
    if (!hud_logging()) return;
    calls++;
    if (!hud_ptr_ok(node, 0x68u)) {
        fprintf(stderr, "[HUDC] name pass %u through call %lu "
                "node %08X noread\n", arg, calls, node);
        return;
    }
    id = MEM32(node + 0x44u);
    kind = (int32_t)MEM32(node + 0x4Cu);
    fade = MEMF(node + 0x60u);
    slide = MEMF(node + 0x64u);
    lang = hud_census_lang();
    v = hud_census_name_resolve(kind, id, lang, &len, &bad);
    if (v == 1) snprintf(verdict, sizeof verdict, "ok");
    else if (v == -1) snprintf(verdict, sizeof verdict, "bad %02X", bad);
    else snprintf(verdict, sizeof verdict, "unres");
    fprintf(stderr, "[HUDC] name pass %u through call %lu node %08X "
            "id %u kind %d slide %.3f fade %.3f lang %d len %u glyph %s\n",
            arg, calls, node, id, kind, (double)slide, (double)fade,
            lang, len, verdict);
}

#else
#define hud_census_arm(piece, node, arg) ((void)0)
#define hud_census_ses(piece, ses)       ((void)0)
#define hud_census_emit(piece, how)      ((void)0)
#define hud_census_soul(node, arg, read, no, state, fade, ses, found, ok, how) ((void)0)
#endif /* JSRF_HUD_CENSUS */

static void hud_sc_through(int piece)
{
    recomp_func_t f = recomp_lookup(s_sc_va[piece]);
    s_cnt_through++;
    if (f) f(); else g_esp += 8;
    hud_census_emit(piece, "through");
}

/* The manager/session lookup for a scoring node: the session the
 * node's player id resolves to, with its visibility bits, or 0. */
static uint32_t hud_sc_session(uint32_t node, uint32_t idoff, uint32_t *bits)
{
    uint32_t mgr = 0, ses = 0, id;
    if (!hud_ptr_ok(node, idoff + 4u)) return 0;
    id = MEM32(node + idoff);
    if (hud_ptr_ok(s_hud_lk[LK_MGR], 4u)) mgr = MEM32(s_hud_lk[LK_MGR]);
    if (!hud_ptr_ok(mgr, s_hud_lk[LK_MGR_NEED])) mgr = 0;
    if (mgr && (int32_t)id >= 0 && id < s_hud_lk[LK_ID_MAX])
        ses = MEM32(mgr + id * 4u + s_hud_lk[LK_TABLE]);
    if (!hud_ptr_ok(ses, s_hud_lk[LK_SES_NEED])) return 0;
    *bits = MEM32(ses + s_hud_lk[LK_SES_BITS]);
    return ses;
}

/* Guest-memory word reader for the pure slot resolution in
 * hud_skip.h: a word counts only inside the proven guest span. */
static uint32_t hud_mem_rd32(void *ctx, uint32_t addr)
{
    (void)ctx;
    return hud_ptr_ok(addr, 4u) ? MEM32(addr) : 0u;
}

/* The byte reader the name resolver (hud_name.h) scans with: a byte
 * counts only inside the proven guest span. */
static int hud_mem_rd8(void *ctx, uint32_t addr, uint8_t *out)
{
    (void)ctx;
    if (!hud_ptr_ok(addr, 1u)) return 0;
    *out = MEM8(addr);
    return 1;
}

/* The node a session slot names: the slot word is the node's
 * object ID, not its pointer, so resolve it through the manager
 * table with its bounds guard (hud_skip.h). 0 -- which matches no
 * node -- on any failure, so both HUD catches fail closed. */
static uint32_t hud_sc_slot_node(uint32_t ses, uint32_t slot_off)
{
    uint32_t mgr = 0;
    if (!hud_ptr_ok(ses, slot_off + 4u)) return 0;
    if (hud_ptr_ok(s_hud_lk[LK_MGR], 4u)) mgr = MEM32(s_hud_lk[LK_MGR]);
    if (!hud_ptr_ok(mgr, s_hud_lk[LK_MGR_NEED])) return 0;
    return hud_slot_resolve(hud_mem_rd32, NULL,
                            mgr + s_hud_lk[LK_TABLE],
                            MEM32(ses + slot_off), s_hud_lk[LK_ID_MAX]);
}

/* ---- T3: the trick name (design section 3.3a) -----------------------
 * The label node's draw (0x1045D0), caught like the trio and count.
 * The node holds only its string id and table kind, copied by its
 * constructor from the owner; the string itself lives in the game's
 * per-language tables and is resolved at draw time, exactly as the
 * draw resolves it (hud_name.h), into the snapshot's bounded copy --
 * it is stored nowhere else, and never printed. Identity is the
 * node's parent: the constructor's owner argument becomes the Node
 * parent (the word the generated draw loads first, node +0x24), and
 * the parent is the owner session itself, so the node is the local
 * player's when its parent is the session the HUD core resolved
 * (s_core, fresh within half a second, the core's own freshness).
 * Any doubt -- a parent that is not the core's session, a string
 * that does not resolve whole in the kit's glyphs, the Japanese
 * language -- calls through and the game draws its own name. The
 * draw body stores nothing to the node (its decomp body and this
 * build's generated body alike only read it and call the text
 * system), so there is no first-call condition here, the trio's
 * census byte having no counterpart: a proven call skips from the
 * life's first call. Only the proven draw pass is caught, as with
 * the trio; the draw's argument is not read by its body, and the
 * census saw pass 0 only. */

static void hud_name_through(void)
{
    recomp_func_t f = recomp_lookup(HUD_NAME_VA);
    /* The guest is drawing a name this frame, so a snapshot a
     * skipped call published ends here: ours must not sit beside
     * the game's. A node that skips re-publishes on its next call;
     * a fallback node's whole life is the guest's. */
    if (s_name.valid) {
        __atomic_add_fetch(&s_name_seq, 1u, __ATOMIC_ACQ_REL);
        s_name.valid = 0;
        __atomic_add_fetch(&s_name_seq, 1u, __ATOMIC_RELEASE);
    }
    if (f) f(); else g_esp += 8;
}

static void hud_name_caught(void)
{
    uint32_t node = g_ecx, arg, parent, bits = 0, id;
    int32_t kind, lang;
    float fade, slide;
    double now = jsrf_now();
    uint32_t core_ses;
    int identity_ok, verdict, visible, skip;
    unsigned len = 0, bad = 0;
    char buf[HUD_NAME_CAP];
    if (!hud_ptr_ok(g_esp, 8u)) { hud_name_through(); return; }
    arg = MEM32(g_esp + 4u);
#ifdef JSRF_HUD_CENSUS
    hud_census_name(node, arg);
#endif
    if (arg != s_hud_lk[LK_DRAW_PASS]) { hud_name_through(); return; }
    if (!hud_ptr_ok(node, HUD_NAME_NEED)) { hud_name_through(); return; }
    parent = MEM32(node + s_hud_noff[NO_PARENT]);
    if (!hud_ptr_ok(parent, s_hud_lk[LK_SES_NEED])) {
        hud_name_through(); return;
    }
    bits = MEM32(parent + s_hud_lk[LK_SES_BITS]);
    id = MEM32(node + s_hud_noff[NO_ID]);
    kind = (int32_t)MEM32(node + s_hud_noff[NO_KIND]);
    fade = MEMF(node + s_hud_noff[NO_FADE]);
    slide = MEMF(node + s_hud_noff[NO_SLIDE]);
    core_ses = (s_core.ses && now - s_core.at <= 0.5) ? s_core.ses : 0;
    identity_ok = hud_name_identity(parent, core_ses);
    /* The language is the field the game's own getter returns
     * verbatim (its decomp unit is a bare `return value;` on the
     * object at 0x1FC724), read directly: the same index the draw
     * resolves with, without a guest call inside the catch. The
     * census's call and this read return the same word. */
    lang = hud_ptr_ok(HUD_NAME_LANG, 4u)
         ? (int32_t)MEM32(HUD_NAME_LANG) : -1;
    verdict = identity_ok
        ? hud_name_resolve(hud_mem_rd32, hud_mem_rd8, NULL, kind, id,
                           lang, buf, sizeof buf, &len, &bad)
        : HUD_NAME_FAIL;
    visible = hud_name_visible(bits, fade);
    skip = hud_name_skip(hud_skip_style(), identity_ok, verdict);
    if (hud_logging())
        fprintf(stderr, "[HUD] name node %08X id %u kind %d lang %d "
                "verdict %d len %u bad %02X identity %d visible %d "
                "fade %.3f slide %.3f -> %s\n",
                node, id, kind, lang, verdict, len, bad, identity_ok,
                visible, (double)fade, (double)slide,
                skip ? "skip" : "through");
    if (!skip && identity_ok && visible && recomp_hud_hidden()) {
        /* HUD hide (item 39): the name goes too, and nothing is
         * published -- the overlay is holding its side back too. */
        s_cnt_name_skip++;
        g_esp += 8; return;   /* ret 4 */
    }
    if (skip) {
        __atomic_add_fetch(&s_name_seq, 1u, __ATOMIC_ACQ_REL);
        s_name.seen = now;
        s_name.valid = 1;
        s_name.visible = visible;
        s_name.fade = fade;
        s_name.slide = slide;
        s_name.node = node;
        memcpy(s_name.text, buf, len + 1u);
        __atomic_add_fetch(&s_name_seq, 1u, __ATOMIC_RELEASE);
        s_cnt_name_skip++;
        g_esp += 8; return;   /* ret 4 */
    }
    hud_name_through();
}
static void hud_hook_name(void) { hud_name_caught(); }

static void hud_trio_caught(void)
{
    static int id_valid;
    static uint32_t latched;
    static double id_seen, multi_until;
    static struct hud_life life;
    uint32_t node = g_ecx, arg, ses, bits = 0, id, core_ses, slot_node;
    int identity_ok = 0;
    unsigned long life_call = 0;
    double now = jsrf_now();
    float fade;
    int visible;
    int32_t base, mult, accum, calc;
    if (!hud_ptr_ok(g_esp, 8u)) { hud_sc_through(SC_TRIO); return; }
    arg = MEM32(g_esp + 4u);
    hud_census_arm(SC_TRIO, node, arg);
    if (arg != s_hud_lk[LK_DRAW_PASS]) {   /* depth/no-op: never skipped */
        hud_sc_through(SC_TRIO); return;
    }
    ses = hud_sc_session(node, s_sc_idoff[SC_TRIO], &bits);
    hud_census_ses(SC_TRIO, ses);
    if (!ses) { hud_sc_through(SC_TRIO); return; }
    /* The trio node is the one the session's trio slot names; any
     * other node this draw serves calls through. The slot word is
     * the node's object ID, not its pointer (the Dec 21 graded
     * run: 0x119D on every call -- compared against the node
     * pointer it could never equal, every call exited here, and
     * the identity gate below never engaged), so resolve it
     * through the manager table and compare the resolved
     * pointer. */
    slot_node = hud_sc_slot_node(ses, s_hud_soff[SO_TRIO_SLOT]);
    if (slot_node != node) {
        hud_sc_through(SC_TRIO); return;
    }
    id = MEM32(node + s_sc_idoff[SC_TRIO]);
    if (id_valid && id != latched && (now - id_seen < 0.25 || now < multi_until)) {
        multi_until = now + 0.5;
        if (hud_logging())
            fprintf(stderr, "[HUD] t=%.2f trio: an identity change inside "
                    "the guard window (multi_until %.2f) -- since B3 this is "
                    "a log line only, never a gate\n", now, multi_until);
    }
    latched = id; id_valid = 1; id_seen = now;
    /* B3 (row 421 changes 1-2, census ruling Dec 21): the skip gate is
     * identity, not timing and not visibility. The node is the trio-slot
     * node of its own session (checked above); it is the local player's
     * only when that session is the one the HUD core resolved (s_core,
     * fresh within half a second, the core's own freshness). The first
     * call of the node's life still goes through -- the census found
     * one unexplained byte write at node +0x29 on call 1 only -- and
     * skipping starts at call 2 (hud_skip.h). multi_until is published
     * to the snapshot below, where it keeps its old host-side meaning
     * for the renderer's own hide; it gates nothing here any more. */
    core_ses = (s_core.ses && now - s_core.at <= 0.5) ? s_core.ses : 0;
    identity_ok = hud_trio_identity(ses, core_ses, slot_node, node);
    if (identity_ok)
        life_call = hud_life_call(&life, node, now, 0.25);
    if (!hud_ptr_ok(node, s_hud_soff[SO_TRIO_FADE] + 4u)) {
        hud_sc_through(SC_TRIO); return;
    }
    fade = MEMF(node + s_hud_soff[SO_TRIO_FADE]);
    visible = (bits & s_sc_mask[SC_TRIO]) != 0 && fade > 0.0f;
    base = (int32_t)MEM32(ses + s_hud_soff[SO_BASE]);
    mult = (int32_t)MEM32(ses + s_hud_soff[SO_MULT]);
    accum = (int32_t)MEM32(ses + s_hud_soff[SO_ACCUM]);
    if (s_stat_fn) {
        /* The getter's own points, multiplier and running total, read
         * before the sequence opens (it is guest code). */
        base = hud_stat_call(ses, ST_CPOINTS, NULL);
        mult = hud_stat_call(ses, ST_CMULT, NULL);
        accum = hud_stat_call(ses, ST_CTOTAL, NULL);
    }
    /* The trick scorers (0x9BFE0, 0x9C130, 0x9C240) hand the window the
     * points, the multiplier and the rail's score as it stood before this
     * trick, and add the trick only afterwards, so the running total alone
     * always lacks the last one. The HUD log grades both against what the
     * score gains. */
    calc = accum + base * mult;
    if (hud_logging()) hud_grade_combo(visible, fade, accum, calc, now);
    /* The headline is the combo's own total, added up trick by trick as the
     * game scores them (hud_streak.h). This window's number is not it: the
     * game starts that over on every rail (CPlayer::ResetComboLevel 0x9BB10,
     * from PlayerGrindView) and while a grind is slow. */
    hud_combo_poll(ses, now);
    __atomic_add_fetch(&s_trio_seq, 1u, __ATOMIC_ACQ_REL);
    s_trio.base = base;
    s_trio.mult = mult;
    s_trio.accum = accum;
    s_trio.fade = fade;
    s_trio.multi_until = multi_until;
    s_trio.visible = visible;
    s_trio.seen = now;
    s_trio.valid = 1;
    __atomic_add_fetch(&s_trio_seq, 1u, __ATOMIC_RELEASE);
    /* The skip is independent of visibility (row 421 change 2): on
     * every call the identity gate proves, from the life's second call
     * on, the guest draw is left out, visible or not -- a frame where
     * the guest would draw and the host would not is exactly the
     * duplication the replacement exists to remove. Only the host
     * draw gates on visible, through the snapshot the reader reads. */
    if (hud_trio_skip(hud_skip_style(), identity_ok, life_call)
        || hud_trio_hide(recomp_hud_hidden(), identity_ok, life_call)) {
        s_cnt_trio_skip++;
        hud_census_emit(SC_TRIO, "skip");
        g_esp += 8; return;   /* ret 4 */
    }
    hud_sc_through(SC_TRIO);
}
static void hud_hook_trio(void) { hud_trio_caught(); }

static void hud_count_caught(void)
{
    uint32_t node = g_ecx, arg, ses, bits = 0, core_ses, slot_node;
    double now = jsrf_now();
    float alpha;
    int visible = 0, identity_ok = 0;
    if (!hud_ptr_ok(g_esp, 8u)) { hud_sc_through(SC_COUNT); return; }
    arg = MEM32(g_esp + 4u);
    hud_census_arm(SC_COUNT, node, arg);
    if (!hud_count_pixel_pass(arg)) {   /* depth/no-op: never skipped */
        hud_sc_through(SC_COUNT); return;
    }
    ses = hud_sc_session(node, s_sc_idoff[SC_COUNT], &bits);
    hud_census_ses(SC_COUNT, ses);
    if (!ses) { hud_sc_through(SC_COUNT); return; }
    /* The count node is the one the session's count slot names;
     * any other node this draw serves calls through. The slot
     * word is the node's object ID, not its pointer (the Dec 21
     * graded run: 0x116A on every call -- the same dead
     * comparison as the trio's), so resolve it through the
     * manager table and compare the resolved pointer. */
    slot_node = hud_sc_slot_node(ses, s_hud_soff[SO_COUNT_SLOT]);
    if (slot_node != node) {
        hud_sc_through(SC_COUNT); return;
    }
    /* B5 (row 421 change 4; the B2b store read and the runR census
     * are the two agreeing proofs): the skip gate is identity, on
     * the trio's B3 terms -- the node's session is the one the HUD
     * core resolved as the local player (s_core, fresh within half
     * a second, the core's own freshness) and the node is that
     * session's count-slot node; any zero or mismatch fails closed.
     * In pause the core is stale, the identity fails, and the guest
     * count -- which the pause map reuses for the soul total --
     * draws as the game's own. The old timing windows (multi_until)
     * and the health snapshot's freshness gate nothing here any
     * more; identity replaced them, as it did for the trio. */
    core_ses = (s_core.ses && now - s_core.at <= 0.5) ? s_core.ses : 0;
    identity_ok = hud_count_identity(ses, core_ses, slot_node, node);
    /* The harvest rides the draw pass, as it always has: on the
     * pixel passes the walker was never observed to send (3/5/8)
     * the skip decision below still applies, but nothing is read
     * or published that was not read on the draw pass before. */
    if (arg == s_hud_lk[LK_DRAW_PASS]) {
        if (!hud_ptr_ok(node, s_hud_soff[SO_COUNT_ALPHA] + 4u)) {
            hud_sc_through(SC_COUNT); return;
        }
        alpha = MEMF(node + s_hud_soff[SO_COUNT_ALPHA]);
        visible = (bits & s_sc_mask[SC_COUNT]) != 0 && alpha > 0.0f;
    }
    if (visible) {
        /* The count the node itself was given: the getter's tricks in
         * the last combo, from the session, not the node (whose number
         * the pause map reuses); without the getter, the count the
         * setter consumed. */
        int32_t t = s_stat_fn ? hud_stat_call(ses, ST_TRICKS, NULL) : 0;
        __atomic_add_fetch(&s_trio_seq, 1u, __ATOMIC_ACQ_REL);
        s_trio.count_seen = now;
        if (s_stat_fn) {
            s_trio.tricks = t < 0 ? 0u : (uint32_t)t;
            s_trio.tricks_valid = 1;
        } else if (s_trio.case_valid) {
            s_trio.tricks = s_trio.tricks_case;
            s_trio.tricks_valid = 1;
        }
        __atomic_add_fetch(&s_trio_seq, 1u, __ATOMIC_RELEASE);
    }
    /* The guest count is left out only while the host is showing a
     * proven count in its place (section 2d): Deck, identity
     * proven, and a count consumed at the setter's count case or
     * read through the getter (s_trio.tricks_valid). Where no
     * count has been proven, the guest count still draws and the
     * host shows none -- the stated, honest exception. Visibility
     * is not an input (row 421 change 2): only the host draw gates
     * on visible, through the snapshot the reader reads. And there
     * is no first-call condition: the B2b store read found no
     * first-call store in this draw body, so call 1 of a life
     * skips like any other call -- the deliberate contrast with
     * the trio, whose call-1-through answers the census's +0x29
     * byte write, a write this node does not have. */
    if (hud_count_skip(hud_skip_style(), identity_ok, s_trio.tricks_valid)
        || hud_count_hide(recomp_hud_hidden(), identity_ok)) {
        s_cnt_count_skip++;
        hud_census_emit(SC_COUNT, "skip");
        g_esp += 8; return;   /* ret 4 */
    }
    hud_sc_through(SC_COUNT);
}
static void hud_hook_count(void) { hud_count_caught(); }

/* The four-case setter, wrapped: the generated body always runs
 * (the build renames it sub_001077D0_gen for the declaration below).
 * The hub writes the session's count field from the character's
 * trick counter just before it calls the setter with its count case
 * (CASE=1), so the finished combo's trick count is consumed here, at
 * the setter's entry -- never sampled from the count node, which the
 * pause map reuses to display the soul total. */
extern void sub_001077D0_gen(void);
void sub_001077D0(void)
{
    if (__atomic_load_n(&s_hud_any, __ATOMIC_ACQUIRE) < 0) xbox_hud_known();
    /* Under the HUD log, each case's next stack word whenever it
     * changes for that case, so one session can name the cases not yet
     * named (the count is 1): per case, so a setter that cycles through
     * its cases every frame logs only what moves. */
    if (hud_logging() && hud_ptr_ok(g_esp, 12u)) {
        static uint32_t last_arg[4];
        static unsigned char seen[4];
        static int other;
        uint32_t c = MEM32(g_esp + 4u), a = MEM32(g_esp + 8u);
        if (c < 4u ? (!seen[c] || last_arg[c] != a) : other < 16) {
            if (c < 4u) { seen[c] = 1; last_arg[c] = a; } else other++;
            fprintf(stderr, "[HUD] t=%.2f setter case %u next word %08X ses %08X\n",
                    jsrf_now(), c, a, g_ecx);
        }
    }
    if (__atomic_load_n(&s_sc_any, __ATOMIC_ACQUIRE) > 0
        && hud_ptr_ok(g_esp, 8u) && MEM32(g_esp + 4u) == 1u) {
        uint32_t ses = g_ecx;
        if (hud_ptr_ok(ses, s_hud_lk[LK_SES_NEED])) {
            int ended;
            __atomic_add_fetch(&s_trio_seq, 1u, __ATOMIC_ACQ_REL);
            s_trio.tricks_case = MEM32(ses + s_hud_soff[SO_COUNT]);
            s_trio.tricks_seen = jsrf_now();
            s_trio.case_valid = 1;
            /* The count case is the game's own end of a combo (EndCombo,
             * 0x9C350, its only caller). */
            s_trio.case_seq++;
            ended = s_trio.combo.running && ses == s_trio.combo.who;
            hud_combo_end(&s_trio.combo, ses, s_trio.tricks_seen);
            /* The getter's count is the one shown when there is one
             * (the count catch); this stays its cross-check. */
            if (!s_stat_fn) {
                s_trio.tricks = s_trio.tricks_case;
                s_trio.tricks_valid = 1;
            }
            __atomic_add_fetch(&s_trio_seq, 1u, __ATOMIC_RELEASE);
            if (ended) hud_combo_line("combo ended by the game", s_trio.tricks_seen);
        }
    }
    /* The combo window's case (2): a trick, with its points and multiplier
     * already in the session, before the game adds it to anything. */
    if (__atomic_load_n(&s_sc_any, __ATOMIC_ACQUIRE) > 0
        && hud_ptr_ok(g_esp, 8u) && MEM32(g_esp + 4u) == 2u && hud_ptr_ok(g_ecx, s_hud_lk[LK_SES_NEED]))
        hud_combo_scored(g_ecx, jsrf_now());
    sub_001077D0_gen();
}

/* The overlay's view of the scoring pieces: the combo's own total as the
 * score headline for as long as the game has the combo, held a moment when
 * it ends, and nothing between combos (the banked overall score is never
 * displayed by the replacement), the combo rows on the same gate, and the
 * trick count while the guest count node is itself drawing and the core is
 * live. A second player identity in either window hides all of it, as with
 * the core. */
void xbox_hud_read_score(int *show_score, uint32_t *score,
                         int *show_combo, uint32_t *base, uint32_t *mult,
                         uint32_t *accum, uint32_t *total, float *fade,
                         int *finished, int *show_tricks, uint32_t *tricks)
{
    double now = jsrf_now();
    int tries, core_live;
    typeof(s_snap) sn;
    typeof(s_trio) tr;
    memset(&sn, 0, sizeof sn);
    memset(&tr, 0, sizeof tr);
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        sn = s_snap;
        if (__atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_trio_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        tr = s_trio;
        if (__atomic_load_n(&s_trio_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    *show_score = 0; *score = 0;
    *show_combo = 0; *base = 0; *mult = 0; *accum = 0; *total = 0;
    *fade = 0; *finished = 0;
    *show_tricks = 0; *tricks = 0;
    core_live = sn.valid && now >= sn.multi_until
        && sn.visible[HUD_HEALTH] && now - sn.seen[HUD_HEALTH] < 0.1;
    if (now >= tr.multi_until && now >= sn.multi_until) {
        /* The combo outlives the window that shows it: a long grind has no
         * trick in it for longer than that stays. Without the window, only
         * while the rest of the HUD is up, so not in a pause. */
        const int up = tr.valid && tr.visible && now - tr.seen < 0.1;
        const int combo = !tr.combo.who || (!up && !core_live) ? HUD_COMBO_NONE
            : hud_combo_shows(tr.combo.running, tr.combo.tricks, now - tr.combo.ended, up, tr.fade, fade);
        if (combo != HUD_COMBO_NONE) {
            *show_combo = *show_score = 1;
            *score = *total = (uint32_t)tr.combo.total;
            *base = tr.base < 0 ? 0u : (uint32_t)tr.base;
            *mult = tr.mult < 0 ? 0u : (uint32_t)tr.mult;
            *accum = tr.accum < 0 ? 0u : (uint32_t)tr.accum;
            *finished = combo == HUD_COMBO_ENDED;
        } else
            *fade = 0;
        /* The game's count is the last combo's, up for two seconds after it:
         * not beside a new one's tape. */
        if (core_live && tr.tricks_valid && now - tr.count_seen < 0.1 && !tr.combo.running) {
            *show_tricks = 1;
            *tricks = tr.tricks;
        }
    }
}

/* The overlay's view of the trick name: the resolved name while the
 * name catch is skipping for it -- fresh within a tenth of a second,
 * the family's freshness -- with the node's own fade and slide, so
 * the host's lettering comes in and leaves on the node's timing.
 * The text is the bounded copy the catch resolved from the game's
 * own tables at draw time; it is stored nowhere else. */
void xbox_hud_read_name(int *show, char *buf, size_t cap,
                        float *fade, float *slide)
{
    double now = jsrf_now();
    int tries;
    typeof(s_name) nm;
    memset(&nm, 0, sizeof nm);
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_name_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        nm = s_name;
        if (__atomic_load_n(&s_name_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    *show = 0; *fade = 0; *slide = 0;
    if (cap) buf[0] = 0;
    if (nm.valid && nm.visible && now - nm.seen < 0.1) {
        size_t n = strlen(nm.text);
        *show = 1;
        *fade = nm.fade;
        *slide = nm.slide;
        if (cap) {
            if (n >= cap) n = cap - 1;
            memcpy(buf, nm.text, n);
            buf[n] = 0;
        }
    }
}

/* ---- The popups: the graffiti soul -------------------------------------
 * Caught at their draw like the rest, with no player id of their own:
 * each is taken only in single player, against the session the core
 * resolved within the last half second, so the popup in hand can only
 * be that player's. */

static void hud_px_through(int piece)
{
    recomp_func_t f = recomp_lookup(s_px_va[piece]);
    s_cnt_through++;
    if (f) f(); else g_esp += 8;
}

static void hud_race_words(const char *what, uint32_t node, uint32_t from, int n, double now);
static uint32_t hud_core_session(double now, uint32_t *bits)
{
    uint32_t ses = s_core.ses;
    if (!ses || now - s_core.at > 0.5 || now < s_snap.multi_until) return 0;
    if (!hud_ptr_ok(ses, s_hud_lk[LK_SES_NEED])) return 0;
    if (bits) *bits = MEM32(ses + s_hud_lk[LK_SES_BITS]);
    return ses;
}

/* The soul popup's raw fields under the HUD log: a line whenever what
 * decides the takeover changes (and once a second while it lives, with
 * the fade as it stands), and the words around the read offsets once per
 * new node, so one session names the offsets on this disc. */
static void hud_soul_log(uint32_t node, uint32_t no, uint32_t state, uint32_t fade,
                         int32_t found, uint32_t bits, int ok, double now)
{
    static uint32_t l_node, l_no, l_state, l_bit;
    static int32_t l_found = -9;
    static int l_ok = -1;
    static double l_at;
    uint32_t bit = (bits & HUD_SOUL_BIT) != 0;
    if (node != l_node && hud_ptr_ok(node, 0x140u)) {
        int k;
        fprintf(stderr, "[HUDSOUL] t=%.2f new node %08X, words +0x100..+0x13C:", now, node);
        for (k = 0; k < 16; k++)
            fprintf(stderr, " %08X", MEM32(node + 0x100u + 4u * (uint32_t)k));
        fprintf(stderr, "\n");
    }
    if (node == l_node && no == l_no && state == l_state && found == l_found && ok == l_ok
        && bit == l_bit && now - l_at < 1.0)
        return;
    l_node = node; l_no = no; l_state = state; l_found = found; l_ok = ok; l_bit = bit;
    l_at = now;
    fprintf(stderr, "[HUDSOUL] t=%.2f node %08X no %u state %u fade raw %08X (alpha %.2f) "
            "stat 0xB %d (+1 = %d) flag %u confirmed %d style %d skipped %lu\n",
            now, node, no, state, fade, hud_soul_alpha(fade), found, found + 1, bit, ok,
            xbox_hud_style(), s_cnt_soul_skip);
}

static void hud_soul_caught(void)
{
    static uint32_t held_node, held_no, shown_node;
    static HudSoulSaid said;
    uint32_t node = g_ecx, arg, no, state, fade, ses, bits = 0;
    double now = jsrf_now();
    int32_t found = -1;
    int ok, ours;
    if (!hud_ptr_ok(g_esp, 8u)) { hud_px_through(PX_SOUL); return; }
    arg = MEM32(g_esp + 4u);
    if (arg != s_hud_lk[LK_DRAW_PASS]          /* depth/no-op: never skipped */
        || !hud_ptr_ok(node, s_px_need[PX_SOUL])) {
        hud_census_soul(node, arg, 0, 0, 0, 0, 0, -1, 0, "through");
        hud_px_through(PX_SOUL); return;
    }
    no = MEM32(node + s_hud_poff[PO_SOUL_NO]);
    state = MEM32(node + s_hud_poff[PO_SOUL_STATE]);
    fade = MEM32(node + s_hud_poff[PO_SOUL_FADE]);
    ses = hud_core_session(now, &bits);
    if (ses && s_stat_fn) found = hud_stat_call(ses, ST_SOUL, NULL);
    ok = hud_soul_confirmed(no, state, found);
    /* Once confirmed, a popup stays ours for the rest of its life even if
     * the core goes unseen meanwhile, so ours and the game's never take
     * turns mid-popup. A second player ends it. */
    if (ok) {
        held_node = node; held_no = no;
    } else if (node == held_node && no == held_no && state <= HUD_SOUL_DONE
               && now >= s_snap.multi_until) {
        ok = 1;
    }
    if (state >= HUD_SOUL_DONE) held_node = 0;
    /* Two pickups close together leave two popups drawing: the newest
     * confirmed one is what ours shows, and an older one (whose number
     * the count has moved past) never overwrites it while it shows. */
    if (ok || node == shown_node
        || !hud_soul_shown(s_px.soul_ok, s_px.soul_state, now - s_px.soul_seen)) {
        shown_node = node;
        __atomic_add_fetch(&s_px_seq, 1u, __ATOMIC_ACQ_REL);
        s_px.soul_seen = now;
        s_px.soul_no = no;
        s_px.soul_state = state;
        s_px.soul_fade = fade;
        s_px.soul_ok = ok;
        __atomic_add_fetch(&s_px_seq, 1u, __ATOMIC_RELEASE);
    }
    if (hud_logging()) hud_soul_log(node, no, state, fade, found, bits, ok, now);
    ours = (hud_skip_style() != 0 || recomp_hud_hidden()) && ok && state < HUD_SOUL_DONE;
    /* Always on: one line for each soul caught, so a log says whose notice
     * it got and why without the HUD log. */
    if (hud_soul_say(&said, node, no, state, ours, now))
        fprintf(stderr, "[SOUL] t=%.1f No. %u caught: %s%s (state %u, the game's count %d + 1, "
                "style %d)\n", now, no,
                !ours ? "the game's own notice, " : recomp_hud_hidden() ? "no notice, " : "Encore's popup",
                !ours ? hud_soul_why(no, state, found, hud_skip_style() != 0 || recomp_hud_hidden(),
                                     now >= s_snap.multi_until)
                      : recomp_hud_hidden() ? "the HUD is hidden" : "",
                state, found, xbox_hud_style());
    if (ours) {
        s_cnt_soul_skip++;
        hud_census_soul(node, arg, 1, no, state, fade, ses, found, ok, "skip");
        g_esp += 8; return;   /* ret 4 */
    }
    hud_census_soul(node, arg, 1, no, state, fade, ses, found, ok, "through");
    hud_px_through(PX_SOUL);
}
static void hud_hook_soul(void) { hud_soul_caught(); }

/* ---- The live graffiti soul indicator ----------------------------------
 * While a soul challenge is under way and on track, the soul's badge
 * shows on the HUD; on failing it turns red (port/soul_live.h, whose
 * reading and state are the host-tested half). The flow step above is
 * the only caller: it reads the mission's challenge once, at the
 * mission's setup (state 14, its script in memory), samples it each
 * frame while the flow lives, and drops it as the flow hands over.
 * The published view is three floats behind atomics, read by the
 * overlay (xbox_hud_read_soul_live) on the renderer's thread.
 * The row is GRAPHICS > SOUL INDICATOR, off by default: the settings
 * file's soul_indicator key, read lazily like the other D rows. */
static SoulLiveChallenge s_soul_live_ch;
static SoulLiveShow s_soul_live_show;
static uint32_t s_soul_live_setup_flow;
static uint32_t s_soul_live_bits[3];    /* alpha, red, scale, as float bits */
static volatile int s_soul_live_vis;

static int soul_live_enabled(void)
{
    return lazy_cfg_int("RECOMP_SOUL_INDICATOR", "soul_indicator", 0) != 0;
}

static void soul_live_publish(double now)
{
    float alpha = 0.0f, red = 0.0f, scale = 1.0f;
    int vis = soul_live_quad(&s_soul_live_show, now, &alpha, &red, &scale);
    uint32_t bits[3];
    memcpy(&bits[0], &alpha, 4);
    memcpy(&bits[1], &red, 4);
    memcpy(&bits[2], &scale, 4);
    for (int i = 0; i < 3; i++)
        __atomic_store_n(&s_soul_live_bits[i], bits[i], __ATOMIC_RELEASE);
    __atomic_store_n(&s_soul_live_vis, vis, __ATOMIC_RELEASE);
}

/* A mission file load begins (mission_hook, beside ach_load_begin):
 * the cached challenge belongs to the mission being torn down, and
 * its pages may be decommitted under the sampler before the new
 * mission's setup reads a fresh one. Drop it here, at the load's
 * begin, not only at the flow's own handover states (93/94) -- the
 * Rokkaku exit crash sampled a stale course challenge through the
 * whole exit load because nothing cleared it at the load itself. */
void soul_live_load_begin(void)
{
    if (s_soul_live_ch.kind != SOUL_LIVE_NONE || s_soul_live_vis) {
        s_soul_live_ch.kind = SOUL_LIVE_NONE;
        soul_live_reset(&s_soul_live_show);
        soul_live_publish(jsrf_now());
    }
    s_soul_live_setup_flow = 0;
}

static void soul_live_flow_step(const uint8_t *m, uint32_t flow, double now)
{
    static const char *const said[] = {
        [SOUL_LIVE_SHOWN] = "under way and on track",
        [SOUL_LIVE_FAILED] = "failed: red, then out",
        [SOUL_LIVE_DONE] = "the soul awarded, out",
        [SOUL_LIVE_ENDED] = "the challenge ended, out",
    };
    SoulLiveSample s;
    uint32_t state;
    int event;
    soul_live_set_readable_hook(xbox_guest_readable);
    if (!soul_live_enabled()) {
        if (s_soul_live_ch.kind != SOUL_LIVE_NONE || s_soul_live_vis) {
            s_soul_live_ch.kind = SOUL_LIVE_NONE;
            soul_live_reset(&s_soul_live_show);
            soul_live_publish(now);
        }
        s_soul_live_setup_flow = 0;
        return;
    }
    state = *(const uint32_t *)(m + flow + SOUL_LIVE_FLOW_STATE);
    if (state == SOUL_LIVE_STATE_SETUP) {
        if (flow != s_soul_live_setup_flow) {
            s_soul_live_setup_flow = flow;
            soul_live_read(m, xbox_guest_ram(), flow, &s_soul_live_ch);
            soul_live_reset(&s_soul_live_show);
            if (s_soul_live_ch.kind != SOUL_LIVE_NONE)
                fprintf(stderr, "[SOUL] live: mission %04X has a %s challenge (trigger %u)\n",
                        s_soul_live_ch.mission & 0xFFFFu,
                        s_soul_live_ch.kind == SOUL_LIVE_COURSE ? "course" : "sheets",
                        s_soul_live_ch.trigger);
        }
        return;
    }
    if (flow == s_soul_live_setup_flow) s_soul_live_setup_flow = 0;
    if (s_soul_live_ch.kind != SOUL_LIVE_NONE && flow == s_soul_live_ch.flow
     && (state == SOUL_LIVE_STATE_NEXT || state == SOUL_LIVE_STATE_HANDOVER)) {
        s_soul_live_ch.kind = SOUL_LIVE_NONE;
        soul_live_reset(&s_soul_live_show);
    }
    if (!soul_live_sample(m, xbox_guest_ram(), &s_soul_live_ch, &s)) {
        soul_live_reset(&s_soul_live_show);
        soul_live_publish(now);
        return;
    }
    event = soul_live_step(&s_soul_live_show, s_soul_live_ch.kind, &s, now);
    if (event == SOUL_LIVE_PULSED)
        fprintf(stderr, "[SOUL] live: a pulse, %d of %u sheets\n", s.progress,
                s_soul_live_ch.nsheets);
    else if (event != SOUL_LIVE_SAME)
        fprintf(stderr, "[SOUL] live: %s\n", said[event]);
    soul_live_publish(now);
}

/* The overlay's view of the live indicator: the badge shows while a
 * challenge is on track, red as it fails. */
void xbox_hud_read_soul_live(int *show, float *red, float *alpha, float *scale)
{
    uint32_t bits[3];
    for (int i = 0; i < 3; i++)
        bits[i] = __atomic_load_n(&s_soul_live_bits[i], __ATOMIC_ACQUIRE);
    *show = __atomic_load_n(&s_soul_live_vis, __ATOMIC_ACQUIRE);
    memcpy(red, &bits[1], 4);
    memcpy(alpha, &bits[0], 4);
    memcpy(scale, &bits[2], 4);
}

/* The overlay's view of the soul popup: ours shows by hud_soul_shown,
 * one player only, and fades out with the game's own fade. */
void xbox_hud_read_soul(int *show, int *number, float *out)
{
    double now = jsrf_now();
    int tries;
    typeof(s_snap) sn;
    typeof(s_px) px;
    memset(&sn, 0, sizeof sn);
    memset(&px, 0, sizeof px);
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        sn = s_snap;
        if (__atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_px_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        px = s_px;
        if (__atomic_load_n(&s_px_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    *show = sn.valid && now >= sn.multi_until
         && hud_soul_shown(px.soul_ok, px.soul_state, now - px.soul_seen);
    *number = (int)px.soul_no;
    *out = *show ? hud_soul_out(px.soul_state, px.soul_fade) : 0.0f;
}

/* The overlay's view of the item: the stat as the core last read it,
 * while the core is fresh, one player only, and only a value the stat
 * can hold. known 0 leaves the kit to count cans for BOOST!. */
void xbox_hud_read_item(int *known, int *item)
{
    double now = jsrf_now();
    int tries;
    typeof(s_snap) sn;
    memset(&sn, 0, sizeof sn);
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        sn = s_snap;
        if (__atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    *known = sn.valid && sn.item_ok && now >= sn.multi_until
          && now - sn.seen[HUD_HEALTH] < 0.25;
    *item = *known ? sn.item : -1;
    /* BOOST: HOLD starts from a single can, where the game's own stat
     * waits for the whole price: BOOST! is up whenever there is paint. */
    if (*known && sn.item == -1 && sn.cans > 0 && nv_window_pref_boost_hold())
        *item = 0;
}

/* ---- The popups: the area's tags -----------------------------------------
 * The tags popup ("5/16") counts other things sprayed too (the police in
 * a fight, with a total of their own), so its numbers are taken as the
 * area's only when its total is the area's. That total comes from the
 * game's own tag summary (US 0x4D460), wrapped below: when a tag is done
 * the game fills the summary's buffer (tags in the stage, then tags
 * done) and spawns the popup from it. The summary itself is still
 * never called by us -- the object it runs on is not named on this
 * disc, and a call on a guessed object could take the game down.
 * What B6 calls instead is the pair the summary itself is filled
 * from, the registry's two counts: their object is the registry at
 * 0x2314B0, named on the disc, and both bodies only read. They are
 * read every frame in the health catch (hud_left_frame_read), and
 * they are the counter's number now; the summary's feed below stays
 * as the popup catch's own area test. */

/* The summary's buffer, once the game's own call has filled it. Under
 * the HUD log, a [HUDTAGS] line whenever what it gave changes, with the
 * object it ran on, whether that is the object of the stage before, and
 * how far the call moved the stack (8: one argument popped by the
 * callee). */
static void hud_tags_summary(uint32_t self, uint32_t buf, uint32_t popped)
{
    static uint32_t l_self, stage_self, prev_self;
    static int32_t l_total = -9, l_done = -9;
    static int self_stage = -2;
    static unsigned long calls;
    double now = jsrf_now();
    int32_t total, done;
    int ok;
    calls++;
    if (__atomic_load_n(&s_px_any, __ATOMIC_ACQUIRE) <= 0 || !buf || !hud_ptr_ok(buf, 8u))
        return;
    hud_tags_stage_check(now);
    if (self_stage != s_tags.stage) {
        prev_self = stage_self;
        stage_self = self;
        self_stage = s_tags.stage;
    }
    total = (int32_t)MEM32(buf);
    done = (int32_t)MEM32(buf + 4u);
    ok = hud_tags_plausible(total, done);
    if (ok) {
        s_tags.known = 1;
        s_tags.total = total;
        s_tags.done = done;
        hud_tags_publish();
    }
    if (hud_logging() && (self != l_self || total != l_total || done != l_done)) {
        l_self = self; l_total = total; l_done = done;
        fprintf(stderr, "[HUDTAGS] t=%.2f summary on %08X (%s) buf %08X: %d in the stage, %d "
                "done%s, stage %d, stack +%u, call %lu\n", now, self,
                !prev_self ? "first stage seen" : self == prev_self ? "same object as the stage before"
                                                : "not the stage before's object",
                buf, total, done, ok ? "" : " (not a tag count, ignored)", s_tags.stage,
                popped, calls);
    }
}

/* The tag summary, wrapped (port/CMakeLists.txt renames the generated
 * body for the declaration below). Its one stack argument is the buffer
 * it fills; the generated body always runs, untouched. Weak, so a build
 * whose generated code has no function at this address still links
 * (nothing would call this wrapper then). */
extern void sub_0004D460_gen(void);
#pragma weak sub_0004D460_gen
void sub_0004D460(void)
{
    uint32_t self = g_ecx, buf = 0, sp = g_esp;
    if (!sub_0004D460_gen) { g_esp += 4; return; }
    /* Object 9 itself, kept for the position slots' stage key
     * (Cheats batch 1): its +0x104C is the key the game's own garage
     * constructor snapshots per stage. */
    __atomic_store_n(&s_obj9, self, __ATOMIC_RELEASE);
    if (obj9_watch_on())
        fprintf(stderr, "[OBJ9WATCH] s_obj9 = 0x%08X (a summary fill)\n", self);
    if (__atomic_load_n(&s_hud_any, __ATOMIC_ACQUIRE) < 0) xbox_hud_known();
    if (hud_ptr_ok(g_esp, 8u)) buf = MEM32(g_esp + 4u);
    sub_0004D460_gen();
    hud_tags_summary(self, buf, g_esp - sp);
}

static int hud_count_ours(int32_t done, int32_t total, uint32_t fade, double now);
static void hud_tags_caught(void)
{
    static int32_t l_done = -9, l_total = -9;
    static int l_tag = -1, l_player = -1;
    /* The life of the popup node being drawn: a new one starts when
     * the node changes or after a silence. Whose popup it is is
     * decided once per life, by the completion stamp. */
    static struct { uint32_t node; double at; unsigned long frame; int player; } life;
    uint32_t node = g_ecx, arg;
    double now = jsrf_now();
    int32_t done, total;
    int tag, player;
    if (!hud_ptr_ok(g_esp, 8u)) { hud_px_through(PX_TAGS); return; }
    arg = MEM32(g_esp + 4u);
    if (arg != s_hud_lk[LK_DRAW_PASS]          /* depth/no-op: never skipped */
        || !hud_ptr_ok(node, s_px_need[PX_TAGS])) {
        hud_px_through(PX_TAGS); return;
    }
    done = (int32_t)MEM32(node + s_hud_poff[PO_TAGS_DONE]);
    total = (int32_t)MEM32(node + s_hud_poff[PO_TAGS_TOTAL]);
    hud_tags_stage_check(now);
    tag = hud_tags_is_area(done, total, s_tags.known, s_tags.total, s_tags.done)
       && hud_core_session(now, NULL) != 0;
    if (tag && done != s_tags.done) {
        s_tags.done = done;
        hud_tags_publish();
    }
    if (node != life.node || now - life.at > 0.35) {
        life.node = node;
        life.frame = s_left.frame;
        life.player = 0;
    }
    life.at = now;
    if (tag && !life.player)
        life.player = hud_left_popup_is_player(&s_left_stamp, done, total,
                                               life.frame, s_left.frame);
    player = life.player;
    if (hud_logging() && (done != l_done || total != l_total || tag != l_tag
                          || player != l_player)) {
        l_done = done; l_total = total; l_tag = tag; l_player = player;
        fprintf(stderr, "[HUDTAGS] t=%.2f popup %08X: %d/%d fade raw %08X | area %d/%d (%s) "
                "-> %s%s, left out %lu\n", now, node, done, total,
                MEM32(node + s_hud_poff[PO_TAGS_FADE]), s_tags.done, s_tags.total,
                s_tags.known ? "known" : "unknown", tag ? "the area's tags" : "not the area's",
                tag ? (player ? ", the player's completion" : ", not the player's") : "",
                s_cnt_tags_skip);
    }
    /* In Deck the counter shows the same numbers, so the game's popup
     * goes -- but only the player's own completion popup (B6): the
     * stamp the completion wrap left names it. */
    if ((hud_skip_style() != 0 || recomp_hud_hidden()) && tag && player) {
        s_cnt_tags_skip++;
        g_esp += 8; return;   /* ret 4 */
    }
    /* Any other of them, in Deck, on a tape of its own. */
    if (hud_count_ours(done, total, MEM32(node + s_hud_poff[PO_TAGS_FADE]), now)) {
        g_esp += 8; return;   /* ret 4 */
    }
    hud_px_through(PX_TAGS);
}
static void hud_hook_tags(void) { hud_tags_caught(); }

/* A tag completed, seen at the game's own completion call
 * (US 0x106D90, wrapped below). Kind 0 is the player's graffiti-region
 * update finishing a spot -- its only caller on this disc is
 * func_0008D280, the player's own region update, and inside the call
 * the game gates it the same way: the id must be one of the popup
 * owners (0x115E..0x1162) and the owner's 0x8000 flag set, or no popup
 * is built. Kind 1 is the partner's count (func_000C1E60) and never
 * reaches here. What the event leaves behind is only the stamp the
 * popup catch reads and, when the counter may kick, the kick's
 * instant -- never the number: LEFT is the frame read's alone, so a
 * missed or extra fire here cannot make it wrong. The pair stamped
 * is the registry's own, read back after the call with the same
 * getter calls the frame read makes: it is the pair the game just
 * published into the popup (its summary fill reads the same two). */
static void hud_left_completion(uint32_t id)
{
    uint32_t mgr = 0, obj = 0;
    int32_t total, done;
    if (id < 0x115Eu || id > 0x1162u) return;
    if (hud_ptr_ok(s_hud_lk[LK_MGR], 4u)) mgr = MEM32(s_hud_lk[LK_MGR]);
    if (!hud_ptr_ok(mgr, s_hud_lk[LK_MGR_NEED])) return;
    obj = MEM32(mgr + id * 4u + s_hud_lk[LK_TABLE]);
    if (!hud_ptr_ok(obj, 0x16B0u)) return;
    if (!(MEM32(obj + 0x16ACu) & 0x8000u)) return;   /* the game builds no popup */
    if (!s_tags_total_fn || !s_tags_done_fn) return;
    total = hud_tags_getter_call(s_tags_total_fn, HUD_TAGS_TOTAL_FN, 0, 0);
    done = hud_tags_getter_call(s_tags_done_fn, HUD_TAGS_DONE_FN, 1, 0);
    if (!hud_tags_plausible(total, done)) return;
    s_left_stamp.valid = 1;
    s_left_stamp.consumed = 0;
    s_left_stamp.done = done;
    s_left_stamp.total = total;
    s_left_stamp.frame = s_left.frame;
    if (hud_left_kick(&s_left)) {
        __atomic_add_fetch(&s_px_seq, 1u, __ATOMIC_ACQ_REL);
        s_px.tags_pulse_at = jsrf_now();
        __atomic_add_fetch(&s_px_seq, 1u, __ATOMIC_RELEASE);
    }
    if (hud_logging())
        fprintf(stderr, "[HUDLEFT] t=%.2f a tag done (owner %04X): %d of %d, %d left%s\n",
                jsrf_now(), id, (int)done, (int)total, (int)(total - done),
                hud_left_kick(&s_left) ? "; the counter kicks" : "");
}

/* The completion call, wrapped (port/CMakeLists.txt renames the
 * generated body for the declaration below). Two stack arguments
 * (the id, the kind), cdecl -- the caller cleans them, so a build
 * without the generated body has nothing to pop here. The generated
 * body always runs, untouched; the observation happens after it, so
 * nothing the game does with the call can be changed by it. Weak,
 * like the summary's wrap, so a build whose generated code has no
 * function at this address still links. */
extern void sub_00106D90_gen(void);
#pragma weak sub_00106D90_gen
void sub_00106D90(void)
{
    uint32_t id = 0, kind = 0;
    int have = hud_ptr_ok(g_esp, 12u);
    if (have) { id = MEM32(g_esp + 4u); kind = MEM32(g_esp + 8u); }
    if (!sub_00106D90_gen) return;
    sub_00106D90_gen();
    if (have && kind == 0) hud_left_completion(id);
    if (have && kind == 0) ach_probe_spot(id);   /* Achievements probe: log only */
    if (have && kind == 0) ach_runtime_spot((int)id);   /* Achievements runtime: inert unless on */
}

/* The player's graffiti-region update, wrapped for the Achievements
 * probe only: the generated body runs untouched; afterwards the probe
 * logs the spray team/colour words and the import ledger's view of
 * them (ach_probe_spray). Weak, like the completion wrap above, so a
 * build whose generated code has no function at this address still
 * links. */
extern void sub_0008D280_gen(void);
#pragma weak sub_0008D280_gen
void sub_0008D280(void)
{
    uint32_t player = g_ecx;
    if (!sub_0008D280_gen) return;
    sub_0008D280_gen();
    ach_probe_spray(player);
}

/* The overlay's view of the area's tags: the count while the core is
 * live (in play, one player), once this stage's summary gave one. */
void xbox_hud_read_tags(int *show, int *done, int *total, int *left, float *pulse)
{
    double now = jsrf_now();
    int tries;
    typeof(s_snap) sn;
    typeof(s_px) px;
    memset(&sn, 0, sizeof sn);
    memset(&px, 0, sizeof px);
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        sn = s_snap;
        if (__atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_px_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        px = s_px;
        if (__atomic_load_n(&s_px_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    *show = px.tags_known && sn.valid && now >= sn.multi_until
         && sn.visible[HUD_HEALTH] && now - sn.seen[HUD_HEALTH] < 0.1;
    *done = px.tags_done;
    *total = px.tags_total;
    *left = px.tags_left;
    *pulse = px.tags_pulse_at > 0.0 ? (float)(now - px.tags_pulse_at) : -1.0f;
}

/* ---- The race: timer, place and lap ---------------------------------------
 * Caught at their draws like the popups. The timer needs no player of its
 * own: its flags say whether it shows, and it is taken in every mode it
 * runs in (a race, a timed mission, a test run), and only while what it
 * holds could be a time. The place and
 * lap nodes are taken only where the stat getter's own count for the
 * player the core resolved agrees with them (single player), so an offset
 * that is wrong on this disc leaves the game's pieces drawing, and only while
 * the game's window shows that piece. Deck draws place and lap as one block,
 * so with a lap up either node is left out only while both are taken; a race
 * without one has its place alone (hud_place_take). */

static unsigned long s_cnt_timer_skip, s_cnt_place_skip, s_cnt_lap_skip;

/* The words around a node's read offsets, once per new node under the HUD
 * log, so one logged race names the offsets on this disc. */
static void hud_race_words(const char *what, uint32_t node, uint32_t from, int n, double now)
{
    int k;
    if (!hud_ptr_ok(node, from + 4u * (uint32_t)n)) return;
    fprintf(stderr, "[HUDRACE] t=%.2f %s node %08X, words +0x%X..:", now, what, node, from);
    for (k = 0; k < n; k++)
        fprintf(stderr, " %08X", MEM32(node + from + 4u * (uint32_t)k));
    fprintf(stderr, "\n");
}

/* The popup snapshot's race fields, written on the game thread. */
static void hud_race_publish(int piece, int ok, double now, float secs,
                             int32_t a, int32_t b)
{
    __atomic_add_fetch(&s_px_seq, 1u, __ATOMIC_ACQ_REL);
    if (piece == PX_TIMER) {
        s_px.timer_ok = ok; s_px.timer_s = secs; s_px.timer_seen = now;
    } else if (piece == PX_PLACE) {
        s_px.place_ok = ok; s_px.place = a; s_px.place_seen = now;
    } else {
        s_px.lap_ok = ok; s_px.lap = a; s_px.laps = b; s_px.lap_seen = now;
    }
    __atomic_add_fetch(&s_px_seq, 1u, __ATOMIC_RELEASE);
}

/* The draw pass and the node's reach, as every popup catch checks them;
 * 0 when the game's draw has already been called through. */
static int hud_race_entry(int piece, uint32_t node)
{
    if (!hud_ptr_ok(g_esp, 8u) || MEM32(g_esp + 4u) != s_hud_lk[LK_DRAW_PASS]
        || !hud_ptr_ok(node, s_px_need[piece])) {
        hud_px_through(piece);
        return 0;
    }
    return 1;
}

static void hud_timer_caught(void)
{
    static uint32_t l_node, l_flags, l_mode;
    static int l_ok = -1;
    static double l_at;
    uint32_t node = g_ecx, flags, mode;
    double now = jsrf_now();
    float secs;
    int ok;
    if (!hud_race_entry(PX_TIMER, node)) return;
    flags = MEM32(node + s_hud_poff[PO_TIMER_FLAGS]);
    secs = MEMF(node + s_hud_poff[PO_TIMER_SECS]);
    mode = MEM32(node + s_hud_poff[PO_TIMER_MODE]);
    ok = hud_timer_mode_ok(mode) && hud_timer_ok(secs, flags) && now >= s_snap.multi_until;
    hud_race_publish(PX_TIMER, ok, now, secs, 0, 0);
    if (hud_logging()) {
        if (node != l_node) {
            hud_race_words("timer", node, 0x40u, 20, now);
            hud_race_words("timer", node, 0x150u, 8, now);
        }
        if (node != l_node || flags != l_flags || mode != l_mode || ok != l_ok || now - l_at >= 1.0) {
            l_node = node; l_flags = flags; l_mode = mode; l_ok = ok; l_at = now;
            fprintf(stderr, "[HUDRACE] t=%.2f timer %08X flags %08X (hidden %d) secs %.3f mode %u "
                    "-> %s, left out %lu\n", now, node, flags, (flags & HUD_TIMER_HIDDEN) != 0,
                    secs, mode, ok ? "taken" : "the game's", s_cnt_timer_skip);
        }
    }
    if ((hud_skip_style() != 0 || recomp_hud_hidden()) && ok) {
        s_cnt_timer_skip++;
        g_esp += 8; return;   /* ret 4 */
    }
    hud_px_through(PX_TIMER);
}
static void hud_hook_timer(void) { hud_timer_caught(); }

/* The stat getter's count stat for the core's player, or *known 0. */
static int32_t hud_race_stat(uint32_t id, double now, int *known)
{
    uint32_t ses = hud_core_session(now, NULL);
    *known = ses && s_stat_fn;
    return *known ? hud_stat_call(ses, id, NULL) : -1;
}

/* Whether the window of the core's player shows a piece: with its bit off the
 * node's draw runs and draws nothing. */
static int hud_race_shown(uint32_t bit, double now)
{
    uint32_t bits = 0;
    return hud_core_session(now, &bits) != 0 && (bits & bit) != 0;
}

static void hud_place_caught(void)
{
    static uint32_t l_node;
    static int32_t l_place = -9, l_stat = -9;
    static int l_ok = -1, l_take = -1;
    uint32_t node = g_ecx;
    double now = jsrf_now();
    int32_t place, stat;
    int known, ok, take;
    if (hud_split_side(PX_PLACE) || !hud_race_entry(PX_PLACE, node)) return;
    place = (int32_t)MEM32(node + s_hud_poff[PO_PLACE]);
    stat = hud_race_stat(ST_PLACE, now, &known);
    ok = hud_place_ok(place, known, stat) && hud_race_shown(SPLIT_PLACE_BIT, now);
    hud_race_publish(PX_PLACE, ok, now, 0, place, 0);
    take = hud_place_take(ok, s_px.lap_ok, now - s_px.lap_seen);
    if (hud_logging()) {
        if (node != l_node) hud_race_words("place", node, 0x40u, 8, now);
        if (node != l_node || place != l_place || stat != l_stat || ok != l_ok || take != l_take) {
            l_node = node; l_place = place; l_stat = stat; l_ok = ok; l_take = take;
            fprintf(stderr, "[HUDRACE] t=%.2f place %08X +0x%X %d | stat 8 %d (known %d, %s) "
                    "-> %s, left out %lu\n", now, node, s_hud_poff[PO_PLACE], place, stat, known,
                    place == stat ? "same" : place == stat + 1 ? "+1" : "no match",
                    take ? "taken" : ok ? "agrees, lap not taken" : "the game's", s_cnt_place_skip);
        }
    }
    if ((hud_skip_style() != 0 && take) || (recomp_hud_hidden() && ok)) {
        s_cnt_place_skip++;
        g_esp += 8; return;   /* ret 4 */
    }
    hud_px_through(PX_PLACE);
}
static void hud_hook_place(void) { hud_place_caught(); }

static void hud_lap_caught(void)
{
    static uint32_t l_node;
    static int32_t l_lap = -9, l_laps = -9, l_stat = -9;
    static int l_ok = -1, l_take = -1;
    uint32_t node = g_ecx;
    double now = jsrf_now();
    int32_t lap, laps, stat;
    int known, ok, take;
    if (hud_split_side(PX_LAP) || !hud_race_entry(PX_LAP, node)) return;
    if (hud_core_session(now, NULL) && !hud_race_shown(SPLIT_LAP_BIT, now)) { hud_px_through(PX_LAP); return; }   /* there, and not shown */
    lap = (int32_t)MEM32(node + s_hud_poff[PO_LAP]);
    laps = (int32_t)MEM32(node + s_hud_poff[PO_LAPS]);
    stat = hud_race_stat(ST_LAP, now, &known);
    ok = hud_lap_ok(lap, laps, known, stat);
    hud_race_publish(PX_LAP, ok, now, 0, lap, laps);
    take = ok && s_px.place_ok && now - s_px.place_seen < 0.25;
    if (hud_logging()) {
        if (node != l_node) hud_race_words("lap", node, 0x40u, 8, now);
        if (node != l_node || lap != l_lap || laps != l_laps || stat != l_stat || ok != l_ok
            || take != l_take) {
            l_node = node; l_lap = lap; l_laps = laps; l_stat = stat; l_ok = ok; l_take = take;
            fprintf(stderr, "[HUDRACE] t=%.2f lap %08X +0x%X %d +0x%X %d | stat 9 %d (known %d, %s) "
                    "-> %s, left out %lu\n", now, node, s_hud_poff[PO_LAP], lap,
                    s_hud_poff[PO_LAPS], laps, stat, known,
                    lap == stat ? "same" : lap == stat + 1 ? "+1" : "no match",
                    take ? "taken" : ok ? "agrees, place not taken" : "the game's", s_cnt_lap_skip);
        }
    }
    if ((hud_skip_style() != 0 && take) || (recomp_hud_hidden() && ok)) {
        s_cnt_lap_skip++;
        g_esp += 8; return;   /* ret 4 */
    }
    hud_px_through(PX_LAP);
}
static void hud_hook_lap(void) { hud_lap_caught(); }

/* The overlay's view of a pickup in the slot. */
void xbox_hud_read_pickup(int *show, int *pickup, int *spin, float *fade)
{
    double now = jsrf_now();
    int tries;
    typeof(s_snap) sn;
    memset(&sn, 0, sizeof sn);
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        sn = s_snap;
        if (__atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    *show = sn.pickup_seen > 0 && now - sn.pickup_seen < 0.1 && now >= sn.multi_until;
    *pickup = sn.pickup; *spin = sn.pickup_spin; *fade = sn.pickup_fade;
}

/* ---- The countdown, and the words at the end ------------------------------
 * Taken in Deck, one player, English (the words are pictures the game holds
 * by language), and only while what the node holds could be one (hud_rules.h).
 * Ours goes by the node's own strengths, so it keeps the game's beat. With
 * the HUD hidden (White) they stay the game's, as they always have. */
static struct {
    double count_seen, word_seen[2];
    int count, word[2];             /* [0] the words' own method, [1] the names': the places */
    float bright[4], grow[4], in[2];
} s_hud_say;
static uint32_t s_hud_say_seq;
static unsigned long s_cnt_count_word_skip, s_cnt_sign_skip;

/* The phone's own HUD row off: nothing of ours is drawn, so the words that
 * start and end a race stay the game's. */
__attribute__((weak)) int dk_menu_phone_hud_off(void);
__attribute__((weak)) int dk_menu_phone_hud_off(void) { return 0; }

static int hud_say_ours(double now)
{
    return hud_skip_style() != 0 && !recomp_hud_hidden() && !dk_menu_phone_hud_off()
        && now >= s_snap.multi_until
        && MEM32(PHONE_GOAL_LANG) == 1u;
}

static void hud_count_word_caught(void)
{
    static uint32_t l_node, l_at, l_state;
    static int l_take = -1;
    uint32_t node = g_ecx, arg, kind, at, state;
    float bright[4], grow[4];
    double now = jsrf_now();
    int i, take;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, s_px_need[PX_COUNT])
        || ((arg = MEM32(g_esp + 4u)) != s_hud_lk[LK_DRAW_PASS] && arg != HUD_COUNT_PASS2)) {
        hud_px_through(PX_COUNT);
        return;
    }
    if (MEM32(node + HUD_COUNT_STATE) < 5u) hud_split_words();
    kind = MEM32(node + HUD_COUNT_KIND);
    at = MEM32(node + HUD_COUNT_AT);
    state = MEM32(node + HUD_COUNT_STATE);
    for (i = 0; i < 4; i++) {
        bright[i] = MEMF(node + HUD_COUNT_BRIGHT + 4u * (uint32_t)i);
        grow[i] = MEMF(node + HUD_COUNT_GROW + 4u * (uint32_t)i);
    }
    take = hud_count_ok(kind, at, state, bright, grow) && hud_say_ours(now);
    if (hud_logging() && (node != l_node || at != l_at || state != l_state || take != l_take)) {
        if (node != l_node) hud_race_words("countdown", node, 0x40u, 29, now);
        l_node = node; l_at = at; l_state = state; l_take = take;
        fprintf(stderr, "[HUDCOUNT] t=%.2f node %08X pass %u kind %u at %u state %u bright %.2f %.2f %.2f %.2f "
                "grow %.2f %.2f %.2f %.2f -> %s, left out %lu\n", now, node, arg, kind, at, state,
                bright[0], bright[1], bright[2], bright[3], grow[0], grow[1], grow[2], grow[3],
                take ? "taken" : "the game's", s_cnt_count_word_skip);
    }
    if (!take) { hud_px_through(PX_COUNT); return; }
    __atomic_add_fetch(&s_hud_say_seq, 1u, __ATOMIC_ACQ_REL);
    if (kind) {                                 /* a lesson's word: shown as the others are */
        s_hud_say.word[0] = kind == 1u ? HUD_WORD_GO : HUD_WORD_OK;
        s_hud_say.in[0] = bright[0];
        s_hud_say.word_seen[0] = now;
    } else {
        s_hud_say.count = 1;
        memcpy(s_hud_say.bright, bright, sizeof bright);
        memcpy(s_hud_say.grow, grow, sizeof grow);
        s_hud_say.count_seen = now;
    }
    __atomic_add_fetch(&s_hud_say_seq, 1u, __ATOMIC_RELEASE);
    s_cnt_count_word_skip++;
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_count_word(void) { hud_count_word_caught(); }

/* A sign's draw method, called with the sign in ecx and nothing on the stack
 * but the way back. */
static void hud_sign_caught(int piece)
{
    static uint32_t l_node, l_kind;
    static int l_take = -1;
    const int named = piece == PX_NAMED;
    uint32_t node = g_ecx, kind;
    float in, bar;
    double now = jsrf_now();
    recomp_func_t f;
    int word, take;
    if (named && (page_ours(PAGE_PAUSE, now) || page_ours(PAGE_BOOK, now) || page_ours(PAGE_BRIEF, now))) { g_esp += 4; return; }    /* the area's name, on a page of ours: ours has it */
    if (hud_ptr_ok(g_esp, 4u) && hud_ptr_ok(node, s_px_need[piece])) {
        kind = MEM32(node + HUD_SIGN_KIND);
        in = MEMF(node + HUD_SIGN_IN);
        bar = MEMF(node + HUD_SIGN_BAR);
        if (!(MEM32(node + SPLIT_SIGN_FLAGS) & SPLIT_SIGN_OWN)) hud_split_words();
        word = hud_sign_word(named, kind);
        take = word && hud_unit(in) && hud_unit(bar) && hud_say_ours(now);
        if (hud_logging() && (node != l_node || kind != l_kind || take != l_take)) {
            l_node = node; l_kind = kind; l_take = take;
            fprintf(stderr, "[HUDSIGN] t=%.2f node %08X method %08X says %u (word %d) in %.2f bar %.2f "
                    "-> %s, left out %lu\n", now, node, s_px_va[piece], kind, word, in, bar,
                    take ? "taken" : "the game's", s_cnt_sign_skip);
        }
        if (take) {
            __atomic_add_fetch(&s_hud_say_seq, 1u, __ATOMIC_ACQ_REL);
            s_hud_say.word[named] = word;
            s_hud_say.in[named] = in;
            s_hud_say.word_seen[named] = now;
            __atomic_add_fetch(&s_hud_say_seq, 1u, __ATOMIC_RELEASE);
            s_cnt_sign_skip++;
            g_esp += 4; return;                 /* ret: no argument to pop */
        }
    }
    f = recomp_lookup(s_px_va[piece]);
    s_cnt_through++;
    if (f) f(); else g_esp += 4;
}
static void hud_hook_word(void)  { hud_sign_caught(PX_WORD); }
static void hud_hook_named(void) { hud_sign_caught(PX_NAMED); }

/* The overlay's view: the countdown, and one word, the place winning when a
 * race's end has both up. */
void xbox_hud_read_say(int *show_count, float bright[4], float grow[4], int *word, float *in)
{
    double now = jsrf_now();
    int tries, i;
    typeof(s_hud_say) v;
    memset(&v, 0, sizeof v);
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_hud_say_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        v = s_hud_say;
        if (__atomic_load_n(&s_hud_say_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    *show_count = v.count && now - v.count_seen < 0.1;
    memcpy(bright, v.bright, sizeof v.bright);
    memcpy(grow, v.grow, sizeof v.grow);
    *word = 0; *in = 0;
    for (i = 1; i >= 0 && !*word; i--)
        if (v.word[i] && now - v.word_seen[i] < 0.1) { *word = v.word[i]; *in = v.in[i]; }
}

/* ---- The pieces still to be redrawn, under the HUD log --------------------
 * RECOMP_DK_HUD_LOG=1 writes down each of these as the game draws it: the
 * words of its node when it is new, and a line when the one that says what it
 * is or where it stands changes. It is how their fields get their names on
 * this disc before anything is drawn in their place. Off, not one of these
 * addresses is so much as compared. */
static const struct { uint32_t va; const char *what; uint16_t from, n, on; } k_hud_watch[] = {
    { 0x0FA580u, "a match's call",                       0x74u, 20u, 0x7Cu },
    { 0x100D80u, "a marker (1 the talk icon)",           0x40u, 16u, 0x60u },
};
enum { HUD_WATCHES = sizeof k_hud_watch / sizeof k_hud_watch[0] };
static void hud_watched(int i)
{
    static struct { uint32_t node, on; unsigned lines; } l[HUD_WATCHES];
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    if (l[i].lines < 400u && hud_ptr_ok(node, k_hud_watch[i].on + 4u)) {
        const uint32_t on = MEM32(node + k_hud_watch[i].on);
        if (node != l[i].node) {
            hud_race_words(k_hud_watch[i].what, node, k_hud_watch[i].from, k_hud_watch[i].n, now);
            l[i].lines++;
        }
        if (node != l[i].node || on != l[i].on) {
            l[i].node = node; l[i].on = on; l[i].lines++;
            fprintf(stderr, "[HUDWATCH] t=%.2f %s node %08X +0x%X %08X\n", now, k_hud_watch[i].what, node,
                    k_hud_watch[i].on, on);
        }
    }
    { const recomp_func_t stack = split_stack_hook(k_hud_watch[i].va);
      (stack ? stack : recomp_lookup(k_hud_watch[i].va))(); }   /* there: hud_watch_hook looked */
}
#define HUD_WATCHED(i) static void hud_watched_##i(void) { hud_watched(i); }
HUD_WATCHED(0) HUD_WATCHED(1)
static recomp_func_t hud_watch_hook(uint32_t va)
{
    static const recomp_func_t f[HUD_WATCHES] = { hud_watched_0, hud_watched_1 };
    int i;
    for (i = 0; i < HUD_WATCHES; i++)
        if (va == k_hud_watch[i].va) return recomp_lookup(va) ? f[i] : (recomp_func_t)0;
    return (recomp_func_t)0;
}

/* ---- Calls, speech bubbles and notices -----------------------------------
 * A call (DJ K's, a skater's) and a character's speech bubble are one class
 * of node, the bubble, drawn by 0xFDCD0, with the caller's portrait, the
 * window typing the words and the button to press as nodes under it. A notice
 * ("BEAT" has joined you!) is a banner-styled window that isn't the mission's
 * line (hud_banner_caught). Deck draws all three itself (dk_hudkit.c).
 *
 * The bubble's draw comes first, so that is where a box is read and decided
 * on, and the nodes under it follow. The game keeps everything but the
 * pictures: the typing, the timing, what waits for a button and what comes
 * next. Left to it whole are a talk with a question in it, words in no Latin
 * letters, and all that hud_say_ours leaves it. A box
 * keeps to what was decided for it, so neither ever shows for a moment as it
 * comes or goes. (port/hud_talk.h has the rules and says where they are from.) */
#define TALK_BUTTON_VT 0x001D0770u      /* the button's class */
static struct {
    double seen;
    int shown, button;                  /* letters typed so far; it waits for the button */
    uint32_t who;                       /* a call's picture */
    int n;
    char text[TALK_TEXT];
    uint8_t marked[TALK_TEXT];
} s_talk[TALK_KINDS];
static uint32_t s_talk_seq;
static struct { uint32_t node; int taken, told; double at, since; } s_talk_was[4];   /* told: the log has why it's the game's */
static uint32_t s_talk_now;             /* the bubble taken last, */
static double s_talk_now_at = -1e9;     /* and when: the nodes under it go with it */
static double s_talk_now_since;         /* when the box being read came up */
static uint32_t s_notice_parent;        /* what holds the notice taken last, and its button */
static double s_notice_at = -1e9;
static unsigned long s_cnt_talk_skip;
static uint8_t s_face_px[TALK_FACE_SIDE * TALK_FACE_SIDE * 4];
static uint32_t s_face_seq, s_face_who = ~0u;
static int s_face_have, s_face_tries;

/* The entry for a box: the one it had a moment ago, or the oldest, fresh. */
static int talk_slot(uint32_t node, double now)
{
    int i, k = 0;
    for (i = 0; i < 4; i++) {
        if (s_talk_was[i].node == node && now >= s_talk_was[i].at && now - s_talk_was[i].at < 0.1) return i;
        if (s_talk_was[i].at < s_talk_was[k].at) k = i;
    }
    s_talk_was[k].node = node;
    s_talk_was[k].taken = -1;
    s_talk_was[k].told = 0;
    s_talk_was[k].since = now;
    return k;
}

static int talk_draw_is(uint32_t node, uint32_t va)
{
    const uint32_t vt = MEM32(node);
    return hud_ptr_ok(vt, 16u) && MEM32(vt + 12u) == va;
}

/* Page i's words (talk_text). raw is room for the page as it is. */
static int talk_page(uint32_t pages, uint32_t i, uint8_t raw[TALK_PAGE_KIND + 1], char *text, uint8_t *marked,
                     size_t cap, int *odd)
{
    uint32_t k;
    for (k = 0; k < TALK_PAGE_KIND; k++)
        if (!(raw[k] = MEM8(pages + i * TALK_PAGE_SIZE + k))) break;
    raw[k] = 0;
    return talk_text(raw, text, marked, cap, odd);
}

/* What the overlay is to show of one. by: the node it was read from. */
static uint32_t s_talk_by[TALK_KINDS];
static void talk_publish(int kind, uint32_t by, uint32_t who, const char *text, const uint8_t *marked, int n,
                         int shown, int button, double now)
{
    /* two calls at once (DJ K still up as the police come on): the newer has the
     * cassette, as the game draws it over the older */
    if (kind == TALK_CALL) {
        static double since;
        const double mine = s_talk_now_since;
        if (s_talk_by[kind] != by && now - s_talk[kind].seen < 0.1 && mine < since) return;
        since = mine;
    }
    s_talk_by[kind] = by;
    __atomic_add_fetch(&s_talk_seq, 1u, __ATOMIC_ACQ_REL);
    s_talk[kind].seen = now;
    s_talk[kind].shown = shown;
    s_talk[kind].button = button;
    s_talk[kind].who = who;
    s_talk[kind].n = n;
    memcpy(s_talk[kind].text, text, (size_t)n);
    s_talk[kind].text[n] = 0;
    memcpy(s_talk[kind].marked, marked, (size_t)n);
    __atomic_add_fetch(&s_talk_seq, 1u, __ATOMIC_RELEASE);
}

/* What a window says, for one of ours: 1 taken, 0 the game's, -1 can't be told
 * yet. before is the last answer for it (2 taken with no words there yet), and
 * a 0 stands until the box is gone:
 * a talk with one page the Deck can't show is the game's from its first. */
static const char *s_talk_why = "";      /* the last box not taken, and what was in the way */
static int s_talk_why_page, s_talk_why_odd;
static int talk_no(const char *why, int page, int odd) { s_talk_why = why; s_talk_why_page = page; s_talk_why_odd = odd; return 0; }
/* One line a box for the log, which has no other word of it: never what it says. */
static void talk_tell(int k, const char *what, uint32_t node, uint32_t who, double now)
{
    if (s_talk_was[k].told || s_talk_was[k].taken > 0) return;
    /* one not known yet has half a second to come up */
    if (s_talk_was[k].taken < 0 && !(now - s_talk_was[k].since > 0.5)) return;
    s_talk_was[k].told = 1;
    fprintf(stderr, "[HUDTALK] t=%.2f %s %08X, picture %d, is the game's: %s (page %d, %04X)\n", now, what, node, (int)who,
            s_talk_was[k].taken < 0 && !*s_talk_why ? "its words never came up" : s_talk_why, s_talk_why_page, s_talk_why_odd);
}

static int talk_words(uint32_t words, int kind, uint32_t who, int button, int before, double now)
{
    uint8_t raw[TALK_PAGE_KIND + 1];
    char text[TALK_TEXT];
    uint8_t marked[TALK_TEXT];
    uint32_t pages, count, page, state, i;
    int asks = 0, n, shown, odd = 0, step;
    if (before == 0) return 0;
    if (!hud_ptr_ok(words, TALK_WORDS_NEED)) return talk_no("its window can't be read", 0, 0);
    pages = MEM32(words + TALK_PAGES);
    count = MEM32(words + TALK_COUNT);
    page = MEM32(words + TALK_PAGE);
    state = MEM32(words + TALK_STATE);
    if (!count || count > TALK_PAGES_MAX || page >= count || !hud_ptr_ok(pages, count * TALK_PAGE_SIZE))
        return before;                          /* being made, or gone already */
    for (i = 0; i < count; i++)
        asks |= MEM32(pages + i * TALK_PAGE_SIZE + TALK_PAGE_KIND) == 1u;
    if (before != 1 && !asks)                   /* every page, once: but for those with no words of their own */
        for (i = 0; i < count; i++)
            if (MEM32(pages + i * TALK_PAGE_SIZE + TALK_PAGE_KIND) != TALK_PAGE_WHOSE
                && talk_page(pages, i, raw, text, NULL, sizeof text, &odd) < 0)
                return talk_no(odd ? "a letter the Deck has none for" : "a page too long", (int)i + 1, odd);
    step = talk_step(state, asks, before);
    if (step != TALK_READ) return step == TALK_KEEP ? 1 : talk_no("it asks something", (int)page + 1, (int)state);
    if (MEM32(pages + page * TALK_PAGE_SIZE + TALK_PAGE_KIND) == TALK_PAGE_WHOSE) return 1;
    n = talk_page(pages, page, raw, text, marked, sizeof text, &odd);
    if (n < 0) return talk_no("a letter the Deck has none for", (int)page + 1, odd);
    if (!n) return 1;
    /* waiting to start, the last page's letters are still in the window */
    shown = 0;
    if (state != 1u) {
        for (i = 0; i < TALK_PAGE_KIND; i++)
            if (!(raw[i] = MEM8(words + TALK_TYPED + i))) break;
        raw[i] = 0;
        shown = state >= 3u ? n : talk_text(raw, NULL, NULL, sizeof text, NULL);
        if (shown < 0) shown = 0;
        if (shown > n) shown = n;
    }
    if (hud_logging() && strcmp(s_talk[kind].text, text))
        fprintf(stderr, "[HUDTALK] t=%.2f %s, picture %u, page %u of %u: \"%s\"\n", now,
                kind == TALK_CALL ? "a call" : kind == TALK_BUBBLE ? "a speech bubble" : "a notice", who,
                page + 1, count, text);
    talk_publish(kind, words, who, text, marked, n, shown,
                 button || (state == 4u && MEM32(words + TALK_PRESS) != 0), now);
    return 1;
}

/* A box of the kind, by its node, which holds the words' window and a call's
 * portrait: as talk_words. */
static int talk_box(uint32_t node, uint32_t kind, double now, int before)
{
    uint32_t k, words = 0, face = 0;
    int i;
    for (k = MEM32(node + TALK_FIRST), i = 0; i < 16 && hud_ptr_ok(k, TALK_FACE_NEED + 4u); k = MEM32(k + TALK_NEXT), i++) {
        if (talk_draw_is(k, s_px_va[PX_FACE])) face = k;
        else if (talk_draw_is(k, s_px_va[PX_BANNER]) && !(MEM32(k + s_hud_poff[PO_BANNER_STYLE]) & HUD_BANNER_STYLE)) words = k;
    }
    /* the bubble is there a few frames before its words and after them */
    if (!words) return before >= 0 ? before : kind == 1u || face ? 2 : -1;
    if (kind == 0 && !face) return before > 0 ? 1 : -1;
    return talk_words(words, kind ? TALK_BUBBLE : TALK_CALL, face ? MEM32(face + TALK_FACE) : 0,
                      MEM32(node + TALK_BUTTON) != 0, before, now);
}

/* A call or a speech bubble, by its node. */
static int talk_bubble(uint32_t node, double now, int before)
{
    uint32_t kind;
    if (!hud_ptr_ok(node, TALK_NEED)) return talk_no("its box can't be read", 0, 0);
    if ((kind = MEM32(node + TALK_KIND)) > 1u) return before == 0 ? 0 : talk_no("a kind with no box", 0, (int)kind);
    /* not decided, only not now: with the HUD back it is ours again */
    if (!hud_say_ours(now)) { talk_no("the HUD is off, shared or not in English", 0, 0); return -1; }
    return talk_box(node, kind, now, before);
}

static void hud_talk_caught(void)
{
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    int k, was;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, TALK_NEED)) { hud_px_through(PX_TALK); return; }
    k = talk_slot(node, now);
    was = s_talk_was[k].taken;
    s_talk_now_since = s_talk_was[k].since;
    s_talk_why = "";
    s_talk_was[k].taken = talk_bubble(node, now, was);
    s_talk_was[k].at = now;
    if (MEM32(node + TALK_KIND) <= 1u)
        talk_tell(k, MEM32(node + TALK_KIND) ? "a speech bubble" : "a call", node, MEM32(node + TALK_SPEAKER), now);
    if (hud_logging() && was != s_talk_was[k].taken)
        fprintf(stderr, "[HUDTALK] t=%.2f box %08X kind %u is %s\n", now, node, MEM32(node + TALK_KIND),
                s_talk_was[k].taken > 0 ? "Encore's" : s_talk_was[k].taken ? "not known yet" : "the game's");
    if (s_talk_was[k].taken <= 0) { hud_px_through(PX_TALK); return; }
    s_talk_now = node;
    s_talk_now_at = now;
    s_cnt_talk_skip++;
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_talk(void) { hud_talk_caught(); }

/* Whether node is under the bubble that was just taken. */
static int talk_under(uint32_t node, double now)
{
    return s_talk_now && now >= s_talk_now_at && now - s_talk_now_at < 0.1
        && hud_ptr_ok(node, TALK_FIRST + 4u) && MEM32(node + TALK_PARENT) == s_talk_now;
}

/* Run the portrait's own draw once for what it says of the picture, with
 * nothing of it to see (talk_tex_scan), and take a copy for the overlay. The
 * signs beside the face are left out of it, as its own test for none does. */
static void talk_face_read(uint32_t node, uint32_t who, double now)
{
    static uint32_t w[4096];
    static uint8_t px[sizeof s_face_px];
    const uint32_t dev = MEM32(0x0019DCE0u);
    uint32_t a = 0, z, n = 0, i, va = 0, sign;
    const char *why = NULL;
    TalkTex t;
    TalkTexInfo f;
    memset(&t, 0, sizeof t);
    memset(&f, 0, sizeof f);
    if (hud_ptr_ok(dev, 0x35Cu) && !(MEM32(dev + 8u) & 4u)) a = MEM32(dev);     /* 4: a list being recorded */
    sign = MEM32(node + TALK_FACE_SIGN);
    MEMW32(node + TALK_FACE_SIGN, 0);
    hud_px_through(PX_FACE);
    MEMW32(node + TALK_FACE_SIGN, sign);
    z = a ? MEM32(dev) : 0;
    if (z > a && !((a | z) & 3u) && z - a <= sizeof w && ws_mapped_span(a, z - a)) n = (z - a) / 4u;
    for (i = 0; i < n; i++) w[i] = MEM32(a + 4u * i);
    if (!n || !talk_tex_scan(w, n, &t)) why = "its commands could not be read";
    else {
        for (i = 0; i < n; i++) MEMW32(a + 4u * i, w[i]);
        if (!t.found) why = "no texture in its commands";
        else if (!talk_tex_info(&t, &f)) why = "a kind of texture not read here";
        else {
            const uint32_t arena = xbox_ContiguousAllocatedBytes();
            uint32_t pal = 0;
            va = t.offset < arena ? 0x80000000u + t.offset : t.offset;
            if (f.code == 0x0B) {
                pal = t.palette & ~63u;
                pal = pal < arena ? 0x80000000u + pal : pal;
                if ((t.palette >> 2 & 3u) || !ws_mapped_span(pal, 1024u)) why = "its colours could not be read";
            }
            if (!why && !ws_mapped_span(va, f.bytes)) why = "its texels could not be read";
            if (!why) talk_tex_read((const uint8_t *)XBOX_PTR(va), &t, &f, (const uint8_t *)XBOX_PTR(pal), px);
        }
    }
    if (!why) {
        __atomic_add_fetch(&s_face_seq, 1u, __ATOMIC_ACQ_REL);
        memcpy(s_face_px, px, sizeof s_face_px);
        s_face_who = who;
        s_face_have = 1;
        __atomic_add_fetch(&s_face_seq, 1u, __ATOMIC_RELEASE);
    }
    if (!why || s_face_tries >= 5)
        fprintf(stderr, "[HUDTALK] t=%.2f picture %u: %ux%u, format %02X at %08X, %u words sent%s%s\n", now, who,
                f.w, f.h, f.code, va, n, why ? " -> no picture shown: " : "", why ? why : "");
}

/* The portrait: left out with its bubble. A caller's first draw is run for
 * their picture, up to five times, should it take the game a moment to have
 * it there; without it the call shows a reel in its place. */
static void hud_face_caught(void)
{
    static uint32_t trying = ~0u;
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    uint32_t who;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, TALK_FACE_NEED) || !talk_under(node, now)) {
        hud_px_through(PX_FACE);
        return;
    }
    who = MEM32(node + TALK_FACE);
    if (who != trying) { trying = who; s_face_tries = 0; }
    if ((!s_face_have || s_face_who != who) && s_face_tries < 5) {
        s_face_tries++;
        talk_face_read(node, who, now);
        return;
    }
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_face(void) { hud_face_caught(); }

/* The button to press, a class of its own: left out under a bubble of ours,
 * or beside a notice. Its draw's address is read from its class. */
static void hud_talk_button_caught(void)
{
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    recomp_func_t f;
    if (hud_ptr_ok(g_esp, 8u) && hud_ptr_ok(node, TALK_FACE_NEED) && MEM32(node) == TALK_BUTTON_VT
        && (talk_under(node, now) || page_ours(PAGE_PAUSE, now) || page_ours(PAGE_BRIEF, now)  /* or the head of a mission's pause or briefing, the same class */
            || (now >= s_notice_at && now - s_notice_at < 0.1 && s_notice_parent
                && MEM32(node + TALK_PARENT) == s_notice_parent))) {
        g_esp += 8;                             /* ret 4 */
        return;
    }
    f = recomp_lookup(s_talk_button_va);
    if (f) f(); else g_esp += 8;
}
static void hud_hook_talk_button(void) { hud_talk_button_caught(); }
static void hud_talk_button_find(void)
{
    const uint32_t va = hud_ptr_ok(TALK_BUTTON_VT, 16u) ? MEM32(TALK_BUTTON_VT + 12u) : 0;
    s_talk_button_va = va && recomp_lookup(va) ? va : 0;
    fprintf(stderr, "[HUD] a talk's button is drawn by %08X%s\n", va,
            s_talk_button_va ? "" : ": not in this build, so it stays the game's");
}

/* A window of the text box's draw that goes with one of ours: a bubble's
 * words, or the caption of the name under a notice. */
static int talk_window(uint32_t node, uint32_t style, double now)
{
    char typed[10];
    int i;
    if (style & HUD_BANNER_STYLE) return 0;
    if (talk_under(node, now)) return 1;
    if (now < s_notice_at || now - s_notice_at > 0.6) return 0;
    for (i = 0; i < 9; i++) typed[i] = (char)MEM8(node + TALK_TYPED + (uint32_t)i);
    typed[9] = 0;
    return talk_caption(typed);
}

/* A banner that isn't the mission's line, in a state it draws in: 1 ours. */
static int talk_notice(uint32_t node, double now)
{
    int k, was;
    if (!hud_say_ours(now)) return 0;
    k = talk_slot(node, now);
    was = s_talk_was[k].taken;
    s_talk_was[k].taken = talk_words(node, TALK_NOTICE, 0, 0, was, now);
    s_talk_was[k].at = now;
    if (s_talk_was[k].taken > 0) {
        s_notice_parent = MEM32(node + TALK_PARENT);
        s_notice_at = now;
        s_cnt_talk_skip++;
    }
    return s_talk_was[k].taken > 0;
}

/* ---- A mission's spoken call ----------------------------------------------
 * What DJ K says in a mission or a race, like the box that comes up when you
 * fall in the water: a class of its own (0xFB380) over the other calls', with
 * a row of a table where they have their kind. Under it are the same window
 * of words and the same portrait, so it is read and left out as they are, and
 * the nodes under it follow it (talk_under). One with a sound and no words has
 * nothing to show and is let through.
 *
 * It was once left out by mistake beside a graffiti soul, and a call nobody
 * hears is worse than one in the game's own box, so it is taken only with its
 * words read, and it is the game's whole otherwise. (Batch 4 looked for a line
 * of words running by in place of the text at SPOKEN_TEXT_AT, and so never
 * took one: read against Jet2Decomp's CTextBoxTransmission on Dec 31, 2026.) */
static void hud_call_caught(void)
{
    static uint32_t l_node, l_state;
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    uint32_t state;
    int k, was, up;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, SPOKEN_NEED)) { hud_px_through(PX_CALL); return; }
    state = MEM32(node + SPOKEN_STATE);
    up = state >= SPOKEN_UP && state <= SPOKEN_UP_LAST && MEM32(node + SPOKEN_TEXT_AT);
    k = talk_slot(node, now);
    was = s_talk_was[k].taken;
    s_talk_now_since = s_talk_was[k].since;
    s_talk_why = "";
    if (!hud_say_ours(now)) { talk_no("the HUD is off, shared or not in English", 0, 0); s_talk_was[k].taken = -1; }
    else if (was >= 0 || up) s_talk_was[k].taken = talk_box(node, 0, now, was);
    s_talk_was[k].at = now;
    if (up) talk_tell(k, "a spoken call", node, TALK_DJ, now);
    else s_talk_was[k].since = now;             /* its voice is still loading */
    if (up)                                     /* whoever's it is, the corner is taken */
        __atomic_store_n(&s_talk_box_ms, (uint32_t)(now * 1000.0) | 1u, __ATOMIC_RELEASE);
    if (hud_logging() && (node != l_node || state != l_state || was != s_talk_was[k].taken)) {
        if (node != l_node) hud_race_words("mission call", node, 0x7Cu, 24, now);
        l_node = node; l_state = state;
        fprintf(stderr, "[HUDTALK] t=%.2f spoken call %08X row %u state %u is %s\n", now, node, MEM32(node + TALK_KIND), state,
                s_talk_was[k].taken > 0 ? "Encore's" : s_talk_was[k].taken ? "not known yet" : "the game's");
    }
    if (s_talk_was[k].taken <= 0) { hud_px_through(PX_CALL); return; }
    s_talk_now = node;
    s_talk_now_at = now;
    s_cnt_talk_skip++;
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_call(void) { hud_call_caught(); }

/* The same call once the story is over: the game runs its words along the
 * bottom, two or three times, with no window of words or portrait under it.
 * On ours it is a call like any other, typed at a talk's pace by our own
 * clock. (Jet2Decomp's CScrollingTransmission, Jan 1, 2027.) */
static uint32_t box_words(uint32_t at, uint8_t *out, uint32_t cap);
static void hud_radio_caught(void)
{
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    uint32_t words, state;
    uint8_t raw[TALK_TEXT], marked[TALK_TEXT];
    char text[TALK_TEXT];
    int k, n = 0, odd = 0, shown;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, RADIO_NEED)) { hud_px_through(PX_RADIO); return; }
    words = MEM32(node + RADIO_TEXT_AT);
    state = MEM32(node + SPOKEN_STATE);
    k = talk_slot(node, now);
    s_talk_was[k].at = now;
    if (!words) { s_talk_was[k].since = now; hud_px_through(PX_RADIO); return; }   /* only a sound */
    __atomic_store_n(&s_talk_box_ms, (uint32_t)(now * 1000.0) | 1u, __ATOMIC_RELEASE);
    if (state < SPOKEN_UP || state > SPOKEN_UP_LAST) s_talk_was[k].since = now;     /* not speaking yet, or on to another */
    s_talk_now_since = s_talk_was[k].since;
    if (!hud_say_ours(now)) { talk_no("the HUD is off, shared or not in English", 0, 0); s_talk_was[k].taken = -1; }
    else if (!box_words(words, raw, sizeof raw) || (n = talk_text(raw, text, marked, sizeof text, &odd)) < 0)
        s_talk_was[k].taken = talk_no("its words can't be read", 1, odd);
    else {
        s_talk_was[k].taken = 1;
        shown = (int)((now - s_talk_was[k].since) * RADIO_PACE);
        if (n && s_talk_was[k].since < now) talk_publish(TALK_CALL, node, TALK_DJ, text, marked, n, shown < n ? shown : n, 0, now);
        s_cnt_talk_skip++;
        g_esp += 8;                             /* ret 4 */
        return;
    }
    talk_tell(k, "a radio call", node, TALK_DJ, now);
    hud_px_through(PX_RADIO);
}
static void hud_hook_radio(void) { hud_radio_caught(); }

/* A line of words running by: left out only with the pause page or a briefing, whose line of what to do is the same draw. */
static void pause_line(uint32_t words);
static void hud_run_caught(void)
{
    const double now = jsrf_now();
    if (hud_ptr_ok(g_esp, 8u) && hud_ptr_ok(g_ecx, RUN_LINE_NEED) && page_ours(PAGE_PAUSE, now)) {
        pause_line(MEM32(g_ecx + RUN_LINE_WORDS));
        g_esp += 8;                             /* ret 4 */
        return;
    }
    if (hud_ptr_ok(g_esp, 8u) && page_ours(PAGE_BRIEF, now)) { g_esp += 8; return; }    /* a briefing's: ours has it whole */
    hud_px_through(PX_RUN);
}
static void hud_hook_run(void) { hud_run_caught(); }

/* ---- The other counts, and Jet Technique's score -------------------------- */
static struct { double seen, jet_seen; int done, total; float in; uint32_t jet; } s_count;
static uint32_t s_count_seq;

/* A count that isn't the player's own tags (the police sprayed, a partner's):
 * 1 when the Deck shows it on tape. fade is the popup's own, as it lies in the
 * node. At nothing the game's draw has its turn: it shows as little. */
static int hud_count_ours(int32_t done, int32_t total, uint32_t fade, double now)
{
    float in;
    memcpy(&in, &fade, sizeof in);
    if (!count_ok(done, total) || !fade || !hud_say_ours(now)) return 0;
    __atomic_add_fetch(&s_count_seq, 1u, __ATOMIC_ACQ_REL);
    s_count.seen = now;
    s_count.done = done;
    s_count.total = total;
    s_count.in = count_in(in);
    __atomic_add_fetch(&s_count_seq, 1u, __ATOMIC_RELEASE);
    return 1;
}

/* Jet Technique's own score, the one mode that keeps one on show: the
 * player's score by the game's getter, large where a combo's total goes.
 * Without the getter it is the game's. */
static void hud_jet_caught(void)
{
    static uint32_t l_node, l_score = ~0u;
    static int l_take = -1;
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    int known = 0, take;
    int32_t score = -1;
    if (hud_split_side(PX_JET) || !hud_race_entry(PX_JET, node)) return;
    if (hud_say_ours(now)) score = hud_race_stat(ST_SCORE, now, &known);
    take = known && score >= 0;
    if (hud_logging() && (node != l_node || take != l_take || ((uint32_t)score != l_score && now - s_count.jet_seen > 1))) {
        if (node != l_node) hud_race_words("Jet Technique's score", node, 0x40u, 16, now);
        l_node = node; l_take = take; l_score = (uint32_t)score;
        fprintf(stderr, "[HUDRACE] t=%.2f Jet Technique's score %08X, stat 6 %d -> %s\n", now, node, score,
                take ? "taken" : "the game's");
    }
    if (!take) { hud_px_through(PX_JET); return; }
    __atomic_add_fetch(&s_count_seq, 1u, __ATOMIC_ACQ_REL);
    s_count.jet_seen = now;
    s_count.jet = (uint32_t)score;
    __atomic_add_fetch(&s_count_seq, 1u, __ATOMIC_RELEASE);
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_jet(void) { hud_jet_caught(); }

/* The overlay's view: 1 while such a count is up; and Jet Technique's score. */
static typeof(s_count) count_now(void)
{
    typeof(s_count) v;
    int tries;
    memset(&v, 0, sizeof v);
    for (tries = 0; tries < 1000; tries++) {
        const uint32_t a = __atomic_load_n(&s_count_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        v = s_count;
        if (__atomic_load_n(&s_count_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    return v;
}
int xbox_hud_read_count(int *done, int *total, float *in)
{
    const typeof(s_count) v = count_now();
    *done = v.done; *total = v.total; *in = v.in;
    return v.seen > 0 && jsrf_now() - v.seen < 0.1;
}
int xbox_hud_read_jet(uint32_t *score)
{
    const typeof(s_count) v = count_now();
    if (!(v.jet_seen > 0 && jsrf_now() - v.jet_seen < 0.1)) return 0;     /* and *score as it was */
    *score = v.jet;
    return 1;
}

/* The overlay's view of one of the three: 1 while it is up. */
int xbox_hud_read_talk(int kind, char *text, unsigned char *marked, size_t cap, int *shown, int *button,
                       const char **who)
{
    const double now = jsrf_now();
    typeof(s_talk[0]) v;
    int tries;
    memset(&v, 0, sizeof v);
    for (tries = 0; tries < 1000; tries++) {
        const uint32_t a = __atomic_load_n(&s_talk_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        v = s_talk[kind];
        if (__atomic_load_n(&s_talk_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    if (!v.n || !(now - v.seen < 0.1) || (size_t)v.n >= cap) return 0;
    memcpy(text, v.text, (size_t)v.n + 1);
    memcpy(marked, v.marked, (size_t)v.n);
    *shown = v.shown;
    *button = v.button;
    *who = talk_who(v.who);
    return 1;
}

/* The picture of who is calling, TALK_FACE_SIDE square, R G B A: 0 while there
 * is none, else a number that changes with it. Copied to out only when it is
 * another than have. */
unsigned xbox_hud_talk_face(unsigned char *out, unsigned have)
{
    int tries;
    for (tries = 0; tries < 1000; tries++) {
        const uint32_t a = __atomic_load_n(&s_face_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        if (!s_face_have || s_face_who != s_talk[TALK_CALL].who) return 0;
        if (a == have) return a;
        memcpy(out, s_face_px, sizeof s_face_px);
        if (__atomic_load_n(&s_face_seq, __ATOMIC_ACQUIRE) == a) return a;
    }
    return 0;
}

/* ---- Score boxes, questions, Retry and messages --------------------------
 * A match's score boxes, the yes or no question, the choice after a lost
 * mission and the message box, each one object with a draw of its own, taken
 * in Deck where the countdown is (hud_say_ours). port/hud_box.h has their
 * fields, and why one stays the game's.
 *
 * The last three wait for an answer, so leaving one out has a test more
 * (box_hold): the overlay must have been able to draw at the last present,
 * and go on to draw it. What is picked is read from the game at each of its
 * draws and is only ever shown: the game reads its own. */
static struct {
    double seen;
    int n, middle;
    struct { int32_t face, count; uint32_t whose, team; } side[SCORE_SIDES];
} s_scores;
enum { BOX_ASK, BOX_MSG, BOX_PAGE, BOX_KINDS = BOX_PAGE + PAGE_KINDS };     /* from BOX_PAGE on, full screens (below) */
static struct { double seen; int what, pick, port, hold; } s_box[BOX_KINDS];
static uint32_t s_box_seq;              /* of s_scores and s_box */
static BoxHold s_box_hold[3];           /* a question's, Retry's, a message's */
static int s_box_can;                   /* the overlay's word at the last present */
static unsigned s_box_drawn[BOX_KINDS]; /* and how many of each it has drawn */
static unsigned long s_cnt_box_skip;

static unsigned s_box_shown;            /* pictures the overlay has been asked over */
static double s_box_games = -1e9;       /* the game's own box was drawn last: no full screen of ours goes over it */

void xbox_hud_box_beat(int can_draw)
{
    __atomic_store_n(&s_box_can, can_draw, __ATOMIC_RELEASE);
    __atomic_add_fetch(&s_box_shown, 1u, __ATOMIC_ACQ_REL);
}
void xbox_hud_box_drawn(int kind) { __atomic_add_fetch(&s_box_drawn[kind], 1u, __ATOMIC_ACQ_REL); }

static void hud_scores_caught(void)
{
    static uint32_t l_node;
    static int l_n = -1;
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    ScoreSide side[SCORE_SIDES];
    uint32_t place, i;
    int n = 0;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, SCORE_NEED)) { hud_px_through(PX_SCORES); return; }
    for (i = 0; i < SCORE_SIDES; i++) {
        const uint32_t e = node + SCORE_FIRST + i * SCORE_SIZE;
        side[i].box = MEM32(e + SCORE_BOX);
        side[i].head = MEM32(e + SCORE_HEAD);
        side[i].face = (int32_t)MEM32(e + SCORE_FACE);
        side[i].count = (int32_t)MEM32(e + SCORE_COUNT);
        side[i].whose = MEM32(e + SCORE_WHOSE);
        side[i].team = MEM32(e + SCORE_TEAM);
    }
    place = MEM32(node + SCORE_PLACE);
    if (hud_say_ours(now)) n = score_sides(side, place, MEM32(node + SCORE_STATE));
    if (hud_logging() && (node != l_node || n != l_n)) {
        l_node = node; l_n = n;
        fprintf(stderr, "[HUDBOX] t=%.2f scores %08X pass %u place %u state %u -> %s", now, node, MEM32(g_esp + 4u),
                place, MEM32(node + SCORE_STATE), n ? "taken:" : "the game's:");
        for (i = 0; i < SCORE_SIDES; i++)
            fprintf(stderr, " [%d: %d, whose %u team %u]", side[i].face, side[i].count, side[i].whose, side[i].team);
        fprintf(stderr, "\n");
    }
    if (!n && !s_scores.n) { hud_px_through(PX_SCORES); return; }
    __atomic_add_fetch(&s_box_seq, 1u, __ATOMIC_ACQ_REL);
    s_scores.n = 0;
    for (i = 0; i < SCORE_SIDES; i++)
        if (side[i].box && side[i].head && side[i].whose) {
            const int k = s_scores.n++;
            s_scores.side[k].face = side[i].face;
            s_scores.side[k].count = side[i].count;
            s_scores.side[k].whose = side[i].whose;
            s_scores.side[k].team = side[i].team;
        }
    s_scores.middle = place == 1u || place == 2u;
    s_scores.seen = now;
    if (!n) s_scores.n = 0;                     /* the game's from here: never the two of them at once */
    __atomic_add_fetch(&s_box_seq, 1u, __ATOMIC_RELEASE);
    if (!n) { hud_px_through(PX_SCORES); return; }
    s_cnt_box_skip++;
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_scores(void) { hud_scores_caught(); }

/* The words at va, as they are: how many bytes, 0 for none that can be read
 * or that fill out. */
static uint32_t box_words(uint32_t va, uint8_t *out, uint32_t cap)
{
    uint32_t n;
    out[0] = 0;
    for (n = 0; n < cap - 1; n++) {
        if (!hud_ptr_ok(va + n, 1u)) break;
        if (!(out[n] = MEM8(va + n))) return n;
    }
    out[0] = 0;
    return 0;
}

/* One draw of a box that waits: what it is and what is picked (0 the first,
 * 1 the second), what 0 or pick -1 for one not known. */
static void box_caught(int piece, int hold, int kind, int what, int pick, int port, double now)
{
    static int l_what[3] = { -1, -1, -1 }, l_take[3] = { -1, -1, -1 }, l_pick[3];
    const uint32_t node = g_ecx;
    BoxHold *h = &s_box_hold[hold];
    int take = 0;
    if (what && pick >= 0 && hud_say_ours(now))
        take = box_hold(h, node, __atomic_load_n(&s_box_can, __ATOMIC_ACQUIRE),
                        __atomic_load_n(&s_box_drawn[kind], __ATOMIC_ACQUIRE), now);
    if ((hud_logging() || (h->node == node && h->refused && l_take[hold]))
        && (what != l_what[hold] || take != l_take[hold] || pick != l_pick[hold])) {
        l_what[hold] = what; l_take[hold] = take; l_pick[hold] = pick;
        fprintf(stderr, "[HUDBOX] t=%.2f %s %08X is %d, on %d, port %d -> %s\n", now,
                piece == PX_ASK ? "question" : piece == PX_AGAIN ? "retry" : "message", node, what, pick, port,
                take ? "taken" : h->refused ? "GIVEN BACK: Encore's was never drawn" : "the game's");
    }
    if (!take) {
        if (s_box[kind].what && s_box[kind].hold == hold) {     /* never the two of them at once */
            __atomic_add_fetch(&s_box_seq, 1u, __ATOMIC_ACQ_REL);
            s_box[kind].what = 0;
            __atomic_add_fetch(&s_box_seq, 1u, __ATOMIC_RELEASE);
        }
        s_box_games = now;
        hud_px_through(piece);
        return;
    }
    __atomic_add_fetch(&s_box_seq, 1u, __ATOMIC_ACQ_REL);
    s_box[kind].hold = hold;
    s_box[kind].what = what;
    s_box[kind].pick = pick;
    s_box[kind].port = port;
    s_box[kind].seen = now;
    __atomic_add_fetch(&s_box_seq, 1u, __ATOMIC_RELEASE);
    s_cnt_box_skip++;
    g_esp += 8;                                 /* ret 4 */
}

static int box_pass_ok(void)
{
    const uint32_t pass = MEM32(g_esp + 4u);
    return pass == s_hud_lk[LK_DRAW_PASS] || pass == BOX_PASS2;
}

static void hud_ask_caught(void)
{
    const uint32_t node = g_ecx;
    uint8_t raw[64];
    char words[64];
    uint32_t at;
    int what = 0, pick = -1;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, ASK_NEED) || !box_pass_ok()) { hud_px_through(PX_ASK); return; }
    if (box_words(MEM32(node + ASK_WORDS), raw, sizeof raw) && talk_text(raw, words, NULL, sizeof words, NULL) > 0)
        what = ask_which(words);
    at = MEM32(node + ASK_ANSWER);
    if (hud_ptr_ok(at, 4u)) pick = ask_answer(MEM32(at));
    box_caught(PX_ASK, 0, BOX_ASK, what, pick, 0, jsrf_now());
}
static void hud_hook_ask(void) { hud_ask_caught(); }

static void hud_again_caught(void)
{
    const uint32_t node = g_ecx;
    uint32_t asker;
    int pick = -1;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, AGAIN_NEED) || !box_pass_ok()) { hud_px_through(PX_AGAIN); return; }
    asker = MEM32(node + AGAIN_ASKER);
    if (hud_ptr_ok(asker, AGAIN_ASKER_NEED)) pick = again_answer(MEM32(asker + AGAIN_CHOICE));
    box_caught(PX_AGAIN, 1, BOX_ASK, again_which(MEM32(node + AGAIN_MISSION)), pick, 0, jsrf_now());
}
static void hud_hook_again(void) { hud_again_caught(); }

/* Which message the box has up: it is the game's own line for it, letter for
 * letter, out of the game's own table. */
static int message_which(uint32_t node)
{
    static uint8_t says[512], line[512];
    uint32_t table, i;
    if ((MEM32(node + MSG_STYLE) & MSG_ENDS) || !box_words(MEM32(node + MSG_WORDS), says, sizeof says)) return MSG_NONE;
    if (!hud_ptr_ok(MSG_TABLE + 4u, 4u)) return MSG_NONE;
    table = MEM32(MSG_TABLE + 4u);              /* English's: hud_say_ours takes no other */
    if (!hud_ptr_ok(table, 4u * 15u)) return MSG_NONE;
    for (i = 0; i < MSG_KNOWN; i++)
        if (box_words(MEM32(table + 4u * k_msg_known[i].at), line, sizeof line) && !strcmp((char *)says, (char *)line))
            return k_msg_known[i].is;
    if (box_words(MEM32(table + 4u * MSG_LOST_AT), line, sizeof line) && msg_made_from((char *)says, (char *)line))
        return strstr((char *)says, "START") ? MSG_LOST_START : MSG_LOST;
    return MSG_NONE;
}

static void hud_message_caught(void)
{
    const uint32_t node = g_ecx;
    uint32_t port;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, MSG_NEED) || MEM32(g_esp + 4u) != MSG_PASS) {
        hud_px_through(PX_MSG);
        return;
    }
    port = MEM32(node + MSG_PORT);
    box_caught(PX_MSG, 2, BOX_MSG, message_which(node), 0, port < 4u ? (int)port + 1 : 0, jsrf_now());
}
static void hud_hook_message(void) { hud_message_caught(); }

/* The overlay's view of the score boxes: how many sides, 0 when they are not
 * up. */
int xbox_hud_read_scores(int *middle, const char *name[SCORE_SIDES], int count[SCORE_SIDES], int colour[SCORE_SIDES])
{
    const double now = jsrf_now();
    typeof(s_scores) v;
    int i, tries;
    memset(&v, 0, sizeof v);
    for (tries = 0; tries < 1000; tries++) {
        const uint32_t a = __atomic_load_n(&s_box_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        v = s_scores;
        if (__atomic_load_n(&s_box_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    if (!v.n || !(now - v.seen < 0.1)) return 0;
    *middle = v.middle;
    for (i = 0; i < v.n; i++) {
        name[i] = score_name(v.side[i].face);
        count[i] = v.side[i].count;
        colour[i] = score_colour(v.side[i].whose, v.side[i].team);
    }
    return v.n;
}

/* And of a box that waits, by BOX_: what it is, 0 when there is none. */
int xbox_hud_read_box(int kind, int *pick, int *port, int *waits)
{
    const double now = jsrf_now();
    typeof(s_box[0]) v;
    int tries;
    memset(&v, 0, sizeof v);
    for (tries = 0; tries < 1000; tries++) {
        const uint32_t a = __atomic_load_n(&s_box_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        v = s_box[kind];
        if (__atomic_load_n(&s_box_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    if (!v.what || !(now - v.seen < 0.1)) return 0;
    *pick = v.pick;
    *port = v.port;
    *waits = kind == BOX_MSG && msg_waits(v.what);
    return v.what;
}

/* ---- The game's own mission banner --------------------------------------
 * The text box draw (0xF8130) puts up every window the game shows. The
 * mission's window is the banner-styled one (the style word at +0x48),
 * and the draw itself draws only while the box's state (+0x170) is
 * 2..7 -- outside that it returns having drawn nothing, so the catch
 * gates on the same range and calls the rest through. What it draws is
 * the text typed so far, in the box at +0x54.
 *
 * In Deck the corner strip carries the objective (and Encore's own
 * centre banner, where that is switched on),
 * so the game's own draw of it stands down (the owner's word, Dec 26,
 * 2026: replace, not cover up) -- the draw only, and only while the box
 * is provably showing the objective the mission reader published from
 * the runner's slot 2: the typed text, cleaned, is the start of that
 * line (hud_rules.h decides), or before there are letters enough to
 * tell, or while the same window closes after the runner has let its
 * line go: the game's never shows for a frame at either end. The reader, the strip, the banner's
 * trigger and the phone's goal all read the runner's fields, never this
 * draw, so standing it down touches nothing they read. A talk box, a
 * different banner, a line that does not match, split screen, Classic:
 * the game's draw, untouched. */
#define HUD_BANNER_TEXT_OFF 0x54u   /* the typed-so-far line, inside the box */
#define HUD_BANNER_TEXT_MAX 160u    /* bytes of it the catch reads; +0x54+160
                                     * stays inside the need the state field
                                     * already sets (0x174) */
static unsigned long s_cnt_banner_skip;
static void hud_banner_caught(void)
{
    static uint32_t l_node, l_style, l_state;
    static int l_obj = -1, l_ours = -1;
    uint32_t node = g_ecx, style, state;
    double now = jsrf_now();
    char goal[sizeof s_phone_goal.line], typed[HUD_BANNER_TEXT_MAX + 1];
    /* The window last known to have the objective, by its node, text and time. */
    static uint32_t held_node;
    static char held[HUD_BANNER_TEXT_MAX + 1];
    static double held_at = -1e9;
    size_t tn = 0;
    int obj = 0, ours, notice = 0;              /* obj: -1 not known yet (hud_banner_shows) */
    typed[0] = 0;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, s_px_need[PX_BANNER])) {
        hud_px_through(PX_BANNER);
        return;
    }
    style = MEM32(node + s_hud_poff[PO_BANNER_STYLE]);
    state = MEM32(node + s_hud_poff[PO_BANNER_STATE]);
    if (talk_window(node, style, now)) {        /* one of ours has it (above) */
        if (talk_under(node, now) && hud_talk_box(state))
            __atomic_store_n(&s_talk_box_ms, (uint32_t)(now * 1000.0) | 1u, __ATOMIC_RELEASE);
        g_esp += 8; return;
    }
    if ((style & HUD_BANNER_STYLE) && state >= 2u && state <= 7u) {
        while (tn < HUD_BANNER_TEXT_MAX) {
            uint8_t c = MEM8(node + HUD_BANNER_TEXT_OFF + (uint32_t)tn);
            if (!c) break;
            typed[tn++] = (char)c;
        }
        typed[tn] = 0;                          /* a longer line: its start is proof enough */
        /* The line is read four times a second, so a banner just put up can
         * be ahead of it, and the game's showed for a moment before ours.
         * The runner's words are here to be read; do it now. */
        if (!hud_goal_now(goal, sizeof goal, now) || (obj = hud_banner_shows(goal, typed, state)) != 1) {
            if (!phone_goal_read(&s_phone_goal_mem, goal, sizeof goal)) goal[0] = 0;
            obj = hud_banner_shows(goal, typed, state);
        }
        if (obj != 1 && node == held_node && now >= held_at && now - held_at < 0.25 && hud_banner_same(held, typed)) {
            obj = 1;
            goal[0] = 0;                        /* the strip has it whole already */
        }
        if (obj == 1) {
            held_node = node;
            held_at = now;
            memcpy(held, typed, tn + 1u);
        }
    }
    if (!(style & HUD_BANNER_STYLE) && hud_talk_box(state))
        __atomic_store_n(&s_talk_box_ms, (uint32_t)(now * 1000.0) | 1u, __ATOMIC_RELEASE);
    if (obj == 1) {
        char clean[sizeof goal];
        const int n = hud_banner_clean(clean, sizeof clean, typed) ? (int)strlen(clean) : 0;
        __atomic_store_n(&s_goal_typed, n < (int)strlen(goal) ? n : 0, __ATOMIC_RELEASE);
        __atomic_store_n(&s_goal_typed_ms, (uint32_t)(now * 1000.0) | 1u, __ATOMIC_RELEASE);
    }
    /* With MISSION LINE off nothing of ours carries the objective, so the
     * game's banner is the only one and stays. */
    ours = hud_banner_skip((hud_skip_style() != 0 && dk_menu_hud_mission()) || recomp_hud_hidden(),
                           style, state, obj != 0)
        && now >= s_snap.multi_until;
    if (!ours && obj <= 0 && (style & HUD_BANNER_STYLE) && state >= 2u && state <= 7u
        && (obj == 0 || talk_named(typed))) {   /* a notice, or a name's first letters */
        ours = notice = talk_notice(node, now);
    }
    if (hud_logging() && (node != l_node || style != l_style || state != l_state
                          || obj != l_obj || ours != l_ours)) {
        l_node = node; l_style = style; l_state = state; l_obj = obj; l_ours = ours;
        fprintf(stderr, "[HUDBANNER] t=%.2f node %08X style %08X state %u typed \"%s\" -> %s, left out %lu\n",
                now, node, style, state, typed,
                notice ? "a notice, Encore's" : ours ? obj < 0 ? "held back, nothing to tell it by yet" : "stood down, Encore carries the line" : "the game's own draw",
                s_cnt_banner_skip);
    }
    if (ours) {
        s_cnt_banner_skip++;
        g_esp += 8; return;   /* ret 4 */
    }
    hud_px_through(PX_BANNER);
}
/* ---- Full screens --------------------------------------------------------
 * Now Loading, a mission's briefing and the pages of the pause screen, on
 * three rows of the menu (LOADING SCREEN, MISSION BRIEFING, PAUSE SCREEN) that
 * give the game's own back. A full screen
 * of ours covers all there is, so it is taken only while the overlay can draw
 * it and goes on to (box_hold), never over a box of the game's own, and never
 * with something on it that couldn't be read. port/hud_page.h has their fields.
 *
 * The pause page is four of the game's draws: its rows, the area's map or the
 * city's, the area's name and the line of what to do. The rows' draw is where
 * the page is read and decided on; the others go by it. Its map stays the
 * game's own, with its ground, its souls and its turning (the owner's word,
 * Jan 1, 2027): ours is a wall with openings for them. The notebook and the
 * skaters are a draw each, with the pause page away. */
__attribute__((weak)) int dk_menu_page_loading(void);
__attribute__((weak)) int dk_menu_page_loading(void) { return 0; }
__attribute__((weak)) int dk_menu_page_pause(void);
__attribute__((weak)) int dk_menu_page_pause(void) { return 0; }
__attribute__((weak)) int dk_menu_page_brief(void);
__attribute__((weak)) int dk_menu_page_brief(void) { return 0; }
__attribute__((weak)) int dk_menu_page_garage(void);
__attribute__((weak)) int dk_menu_page_garage(void) { return 0; }

static struct { double at; unsigned shown; } s_page[PAGE_KINDS];        /* the last draw taken of each */
static struct {
    int n, pick, city, both, here, turns, counts;
    uint8_t id[PAUSE_SHOWN], on[PAUSE_SHOWN];
    char line[TALK_TEXT];
} s_pause;
static struct { int n, area; uint8_t done[BOOK_LINES]; char text[BOOK_LINES][BOOK_TEXT]; } s_book;
static struct { int pick; int8_t who[SKATER_SLOTS]; uint8_t on[SKATER_SLOTS]; } s_rack;
static struct {
    int kind, press, ways, things;
    char line[TALK_TEXT];
    float way[BRIEF_WAY_MAX][3], at[BRIEF_THING_MAX][3];
    uint8_t what[BRIEF_THING_MAX];
} s_brief;
static struct {
    int page, n, pick, rumble, plays, run;
    float vol[2];                               /* the settings': the music and the effects, 0 to 1 */
    char text[GARAGE_LIST_MAX][GARAGE_TEXT], line[GARAGE_TEXT], more[GARAGE_TEXT];
    uint8_t on[GARAGE_LIST_MAX], done[GARAGE_LIST_MAX];
    char best[BEST_ROWS][GARAGE_TEXT];
} s_garage;
static uint32_t s_page_seq;
static BoxHold s_page_hold[PAGE_KINDS];

/* What all of them ask, whatever is on them. */
static int page_may(double now) { return hud_say_ours(now) && !(now >= s_box_games && now - s_box_games < 0.2); }
static int page_hold(int k, uint32_t node, double now)
{
    static const char *const what[PAGE_KINDS] = { "loading", "pause", "notebook", "skater", "briefing", "garage" };
    static int refused[PAGE_KINDS];
    BoxHold *h = &s_page_hold[k];
    const int take = box_hold(h, node, __atomic_load_n(&s_box_can, __ATOMIC_ACQUIRE),
                              __atomic_load_n(&s_box_drawn[BOX_PAGE + k], __ATOMIC_ACQUIRE), now);
    if (h->refused && !refused[k])
        fprintf(stderr, "[HUDPAGE] t=%.2f the %s page GIVEN BACK: Encore's was never drawn\n", now, what[k]);
    refused[k] = h->refused;
    return take;
}
/* A page is taken with what is on it, or given to the game: never the two of
 * them at once. */
static void page_take(int k, void *to, const void *from, size_t n, double now)
{
    __atomic_add_fetch(&s_page_seq, 1u, __ATOMIC_ACQ_REL);
    s_page[k].at = now;
    s_page[k].shown = __atomic_load_n(&s_box_shown, __ATOMIC_ACQUIRE);
    if (n) memcpy(to, from, n);
    __atomic_add_fetch(&s_page_seq, 1u, __ATOMIC_RELEASE);
}
static void page_drop(int k)
{
    if (!s_page[k].at) return;
    __atomic_add_fetch(&s_page_seq, 1u, __ATOMIC_ACQ_REL);
    s_page[k].at = 0;
    __atomic_add_fetch(&s_page_seq, 1u, __ATOMIC_RELEASE);
}
/* Whether the page on the screen is ours, for what goes with it. */
static int page_ours(int k, double now)
{
    return s_page[k].at > 0 && page_up(s_page[k].at, s_page[k].shown, now, __atomic_load_n(&s_box_shown, __ATOMIC_ACQUIRE));
}
/* The same from the overlay's side, with a copy of what is on it. */
static int page_read(int k, void *to, const void *from, size_t n)
{
    typeof(s_page[0]) v;
    int tries;
    memset(&v, 0, sizeof v);
    for (tries = 0; tries < 1000; tries++) {
        const uint32_t a = __atomic_load_n(&s_page_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        v = s_page[k];
        if (n) memcpy(to, from, n);
        if (__atomic_load_n(&s_page_seq, __ATOMIC_ACQUIRE) == a)
            return v.at > 0 && page_up(v.at, v.shown, jsrf_now(), __atomic_load_n(&s_box_shown, __ATOMIC_ACQUIRE));
    }
    return 0;
}

static void hud_load_caught(void)
{
    static int l_take = -1;
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    uint32_t up, flags;
    int take;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, LOAD_NEED)) { hud_px_through(PX_LOAD); return; }
    up = MEM32(node + LOAD_UP);
    flags = MEM32(node + LOAD_FLAGS);
    take = up == 1u && !(flags & LOAD_BLACK) && dk_menu_page_loading() && page_may(now) && page_hold(PAGE_LOAD, node, now);
    if (hud_logging() && take != l_take)
        fprintf(stderr, "[HUDPAGE] t=%.2f loading %08X pass %u up %u flags %X -> %s\n", now, node, MEM32(g_esp + 4u), up, flags,
                take ? "taken" : "the game's");
    l_take = take;
    if (!take) { page_drop(PAGE_LOAD); hud_px_through(PX_LOAD); return; }
    page_take(PAGE_LOAD, NULL, NULL, 0, now);
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_load(void) { hud_load_caught(); }

/* One of the game's objects by its number, 0 when there is none. */
static uint32_t page_object(uint32_t number, uint32_t need)
{
    const uint32_t all = hud_ptr_ok(OBJECT_HOLDER, 4u) ? MEM32(OBJECT_HOLDER) : 0;
    uint32_t at;
    if (!hud_ptr_ok(all, OBJECT_TABLE + number * 4u + 4u)) return 0;
    at = MEM32(all + OBJECT_TABLE + number * 4u);
    return hud_ptr_ok(at, need) ? at : 0;
}
static uint32_t pause_object(void) { return page_object(PAUSE_OBJECT, PAUSE_NEED); }

/* The page as it stands: how many rows, 0 when it isn't one of ours. */
static int pause_read(int mission, typeof(s_pause) *p)
{
    const uint32_t map = pause_object();
    uint32_t lists, rows, count, i;
    PhoneMapArea a;
    int n, k;
    if (!map) return 0;
    lists = MEM32(map + PAUSE_LISTS);
    rows = MEM32(map + PAUSE_ROWS);
    if (!hud_ptr_ok(lists, PAUSE_PICK + 4u)) return 0;
    count = MEM32(lists + PAUSE_COUNT);
    if (!count || count > PAUSE_ROWS_MAX || !hud_ptr_ok(rows, count * PAUSE_ROW)) return 0;
    n = pause_rows(mission, p->id);
    for (k = 0; k < n; k++) {
        for (i = 0; i < count && MEM32(rows + i * PAUSE_ROW) != p->id[k]; i++) {}
        if (i == count) return 0;               /* a row that isn't there: not a page known here */
        p->on[k] = MEM32(rows + i * PAUSE_ROW + PAUSE_ROW_ON) != 0;
    }
    p->pick = (int)MEM32(lists + PAUSE_PICK);
    if (p->pick < 0 || p->pick >= n) return 0;
    p->city = MEM32(map + PAUSE_CITY) != 0;
    p->both = MEM32(map + PAUSE_BOTH) != 0;
    p->here = phone_map_area(MEM32(map + PAUSE_STAGE), &a) ? (int)a.row : -1;
    p->turns = pause_turns(p->city, p->here);
    p->counts = !mission && !p->city;           /* the game's own, at the foot of the street's page */
    return p->n = n;
}

static void hud_pause_caught(int piece)
{
    static int l_take = -1;
    static double l_at;
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    typeof(s_pause) p;
    int take;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, PAUSE_DRAW_NEED) || !box_pass_ok()) { hud_px_through(piece); return; }
    if (now - l_at > 0.5) s_pause.line[0] = 0;  /* another pause: its line is yet to come */
    l_at = now;
    memset(&p, 0, sizeof p);
    take = dk_menu_page_pause() && page_may(now) && pause_read(piece == PX_PAUSE2, &p) != 0 && page_hold(PAGE_PAUSE, node, now);
    if (hud_logging() && take != l_take)
        fprintf(stderr, "[HUDPAGE] t=%.2f pause %08X, a %s, %d rows on %d, %s %d -> %s\n", now, node,
                piece == PX_PAUSE2 ? "mission's" : "street's", p.n, p.pick, p.city ? "the city from" : "area", p.here, take ? "taken" : "the game's");
    l_take = take;
    if (!take) { page_drop(PAGE_PAUSE); hud_px_through(piece); return; }
    memcpy(p.line, s_pause.line, sizeof p.line);
    page_take(PAGE_PAUSE, &s_pause, &p, sizeof p, now);
    {                                           /* its ground, its soul and its counts are the page's too: the rest stays out */
        uint32_t was[PAUSE_PICS];
        const uint8_t *out = k_pause_out[piece == PX_PAUSE2];
        int i;
        for (i = 0; i < PAUSE_PICS && out[i]; i++) { was[i] = MEM32(node + out[i]); MEM32(node + out[i]) = 0; }
        hud_px_through(piece);
        for (i = 0; i < PAUSE_PICS && out[i]; i++) MEM32(node + out[i]) = was[i];
    }
}
static void hud_hook_pause(void) { hud_pause_caught(PX_PAUSE); }
static void hud_hook_pause2(void) { hud_pause_caught(PX_PAUSE2); }

/* The line of what to do, whole: the game runs it by a piece at a time. 1 when
 * the Deck's letters have all of it. */
static int page_line(uint32_t words, char out[TALK_TEXT])
{
    uint8_t raw[RUN_LINE_TEXT];
    char line[RUN_LINE_TEXT];
    int n;
    if (!box_words(words, raw, sizeof raw) || (n = talk_text(raw, line, NULL, sizeof line, NULL)) <= 0) return 0;
    if (n >= TALK_TEXT) {                       /* cut at a word */
        for (n = TALK_TEXT - 4; n && line[n] != ' '; n--) {}
        memcpy(line + n, "...", 4);
    }
    memcpy(out, line, strlen(line) + 1);
    return 1;
}
static void pause_line(uint32_t words)
{
    char line[TALK_TEXT];
    if (!page_line(words, line) || !strcmp(line, s_pause.line)) return;
    __atomic_add_fetch(&s_page_seq, 1u, __ATOMIC_ACQ_REL);
    memcpy(s_pause.line, line, strlen(line) + 1);
    __atomic_add_fetch(&s_page_seq, 1u, __ATOMIC_RELEASE);
}

/* The area's map or the city's, the game's own on our page as on its own, with
 * what is on it and the way the stick has turned it: only its place is ours
 * (hud_page.h), for the length of the draw. */
static void hud_map_caught(int piece)
{
    static double l_at[2] = { -1e9, -1e9 };
    static unsigned l_shown[2];                 /* the picture it first came on, */
    static int l_first[2], l_put[2] = { -1, -1 };       /* and what was guessed there */
    const int k = piece == PX_CITY;
    const double now = jsrf_now();
    const unsigned shown = __atomic_load_n(&s_box_shown, __ATOMIC_ACQUIRE);
    const uint32_t node = g_ecx, at = node + (k ? PAUSE_CITY_AT : PAUSE_MAP_AT);
    uint32_t was[3];
    float to[3];
    int ours, i, put;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, PAUSE_MAP_NEED)) { hud_px_through(piece); return; }
    ours = page_ours(PAGE_PAUSE, now);
    /* it may be drawn before the rows, on the page's first picture: then it
     * goes by whether the page looks like being ours */
    if (now - l_at[k] > 0.3) {
        typeof(s_pause) p;
        l_shown[k] = shown;
        l_first[k] = dk_menu_page_pause() && page_may(now) && __atomic_load_n(&s_box_can, __ATOMIC_ACQUIRE)
            && (pause_read(0, &p) || pause_read(1, &p));
    }
    l_at[k] = now;
    if (!ours && l_first[k] && shown == l_shown[k]) ours = 1;
    if (!ours) { hud_px_through(piece); return; }
    for (i = 0; i < 3; i++) { was[i] = MEM32(at + 4u * i); to[i] = MEMF(at + 4u * i); }
    put = pause_map_put(to, MEMF(node + (k ? PAUSE_CITY_EYE : PAUSE_MAP_EYE) + 8u), wm_menus_active() ? 480.0f * nv2a_wide_aspect() : 640.0f);
    if (hud_logging() && put != l_put[k])
        fprintf(stderr, "[HUDPAGE] t=%.2f the %s map %08X at %.2f %.2f %.2f -> %s %.2f %.2f %.2f\n", now, k ? "city's" : "area's", node,
                MEMF(at), MEMF(at + 4u), MEMF(at + 8u), put ? "moved to" : "LEFT where it is,", to[0], to[1], to[2]);
    l_put[k] = put;
    if (put) for (i = 0; i < 3; i++) MEMF(at + 4u * i) = to[i];
    hud_px_through(piece);
    for (i = 0; i < 3; i++) MEM32(at + 4u * i) = was[i];
}
static void hud_hook_map(void) { hud_map_caught(PX_MAP); }
static void hud_hook_city(void) { hud_map_caught(PX_CITY); }
static int hud_pause_ours(void) { return page_ours(PAGE_PAUSE, jsrf_now()); }

/* The notebook's page: an area's challenges, in the game's own words. */
static int book_read(uint32_t node, typeof(s_book) *b)
{
    const uint32_t area = MEM32(node + BOOK_AREA), flags = MEM32(node + BOOK_FLAGS);
    uint32_t table, i;
    if (area >= BOOK_AREAS || !hud_ptr_ok(BOOK_TEXTS + BOOK_ENGLISH, 4u)) return 0;
    table = MEM32(BOOK_TEXTS + BOOK_ENGLISH);
    if (!hud_ptr_ok(table, BOOK_AREAS * BOOK_LINES * 4u)) return 0;
    b->area = (int)area;
    for (i = 0; i < (flags & BOOK_ALL ? BOOK_LINES : 1u); i++) {
        uint8_t raw[BOOK_TEXT];
        const uint32_t words = MEM32(table + 4u * (BOOK_LINES * area + i));
        int n;
        if (hud_ptr_ok(words, 1u) && !MEM8(words)) continue;        /* none here */
        if (!box_words(words, raw, sizeof raw) || (n = book_text(raw, b->text[b->n], BOOK_TEXT)) < 0) return 0;
        if (!n) continue;
        b->done[b->n++] = (uint8_t)book_done(flags, (int)i);
    }
    return 1;
}
static void hud_book_caught(void)
{
    static int l_take = -1, l_area = -1;
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    typeof(s_book) b;
    int take;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, BOOK_NEED) || !box_pass_ok()) { hud_px_through(PX_BOOK); return; }
    memset(&b, 0, sizeof b);
    take = dk_menu_page_pause() && page_may(now) && book_read(node, &b) && page_hold(PAGE_BOOK, node, now);
    if (hud_logging() && (take != l_take || b.area != l_area))
        fprintf(stderr, "[HUDPAGE] t=%.2f notebook %08X, area %u flags %08X, %d lines -> %s\n", now, node, MEM32(node + BOOK_AREA),
                MEM32(node + BOOK_FLAGS), b.n, take ? "taken" : "the game's");
    l_take = take;
    l_area = b.area;
    if (!take) { page_drop(PAGE_BOOK); hud_px_through(PX_BOOK); return; }
    page_take(PAGE_BOOK, &s_book, &b, sizeof b, now);
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_book(void) { hud_book_caught(); }

/* The skaters: who is in each slot, by the number of their picture. */
static int rack_read(typeof(s_rack) *k)
{
    const uint32_t map = pause_object();
    uint32_t lists, rows, i;
    if (!map) return 0;
    lists = MEM32(map + PAUSE_LISTS);
    rows = MEM32(map + SKATER_ROWS);
    if (!hud_ptr_ok(lists, SKATER_PICK + 4u) || !hud_ptr_ok(rows, SKATER_SLOTS * PAUSE_ROW)) return 0;
    k->pick = (int)MEM32(lists + SKATER_PICK);
    if (k->pick < 0 || k->pick >= SKATER_SLOTS) return 0;
    for (i = 0; i < SKATER_SLOTS; i++) {
        const uint32_t row = rows + i * PAUSE_ROW, who = MEM32(row);
        k->on[i] = MEM32(row + PAUSE_ROW_ON) ? 1 : MEM32(row + SKATER_NOW) ? 2 : 0;
        if (who >= SKATER_SLOTS) return 0;
        k->who[i] = (int8_t)who;
        if (k->on[i] && !score_name((int32_t)who)[0]) return 0;
    }
    return k->on[k->pick] != 0;
}
static void hud_skaters_caught(void)
{
    static int l_take = -1;
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    typeof(s_rack) k;
    int take;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, 4u) || !box_pass_ok()) { hud_px_through(PX_SKATERS); return; }
    memset(&k, 0, sizeof k);
    take = dk_menu_page_pause() && page_may(now) && rack_read(&k) && page_hold(PAGE_SKATERS, node, now);
    if (hud_logging() && take != l_take)
        fprintf(stderr, "[HUDPAGE] t=%.2f skaters %08X, on slot %d -> %s\n", now, node, k.pick, take ? "taken" : "the game's");
    l_take = take;
    if (!take) { page_drop(PAGE_SKATERS); hud_px_through(PX_SKATERS); return; }
    page_take(PAGE_SKATERS, &s_rack, &k, sizeof k, now);
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_skaters(void) { hud_skaters_caught(); }

/* A mission's briefing. The window says of what kind the mission is, what to
 * do and what is on the map; the map, an object of its own, has the way
 * round. The area's picture may still be being read, as the area has only
 * just come: then the course is painted when it's there. */
static uint32_t s_brief_way, s_brief_way_n;     /* the way's points, by the map's last draw */
static double s_brief_way_at;
static int brief_read(uint32_t node, typeof(s_brief) *b, double now)
{
    const uint8_t *m = (const uint8_t *)g_xbox_mem_offset;
    const uint32_t say = MEM32(node + BRIEF_MISSION);
    uint32_t n, list, words, i;
    int k;
    if (!hud_ptr_ok(say, MISSION_NEED)) return 0;
    b->kind = (int)MEM32(say + MISSION_KIND);
    if (b->kind < 0 || b->kind >= MISSION_KINDS) return 0;
    b->press = MEM32(node + BRIEF_STATE) <= BRIEF_WAITS;
    words = MEM32(say + MISSION_LINE);
    if (words && !page_line(words, b->line)) return 0;
    phone_map_want(m, MEM32(node + BRIEF_FILE) << 16 | (MEM32(node + BRIEF_MODEL) & 0xFFFFu), now);
    if (phone_map_state() == PHONE_MAP_NONE) return 0;          /* no map of it to be had */
    n = MEM32(say + MISSION_THINGS);
    list = MEM32(say + MISSION_LIST);
    if (n > 256u || (n && !hud_ptr_ok(list, n * MISSION_THING))) return 0;
    for (i = 0; i < n && b->things < BRIEF_THING_MAX; i++) {
        const uint32_t at = list + i * MISSION_THING, what = MEM32(at);
        for (k = 0; k < 3; k++) b->at[b->things][k] = MEMF(at + 4u + 4u * k);
        if (what > 0x22u || !(fabsf(b->at[b->things][0]) < 1e6f && fabsf(b->at[b->things][1]) < 1e6f && fabsf(b->at[b->things][2]) < 1e6f)) continue;
        b->what[b->things++] = (uint8_t)what;
    }
    b->things += phone_map_brief(m, (uint32_t)b->kind, b->what + b->things, b->at + b->things, BRIEF_THING_MAX - b->things);
    if (now - s_brief_way_at < 0.5)
        for (i = 0; i < s_brief_way_n; i++, b->ways++)
            for (k = 0; k < 3; k++) {
                b->way[i][k] = MEMF(s_brief_way + 12u * i + 4u * k);
                if (!(fabsf(b->way[i][k]) < 1e6f)) { b->ways = 0; return 1; }
            }
    return 1;
}
static void hud_brief_caught(void)
{
    static int l_take = -1;
    static uint32_t l_node;
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    static typeof(s_brief) b;                   /* this thread's own */
    int take;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, BRIEF_NEED) || !box_pass_ok()) { hud_px_through(PX_BRIEF); return; }
    memset(&b, 0, sizeof b);
    take = dk_menu_page_brief() && page_may(now) && MEM32(node + BRIEF_STATE) <= BRIEF_LEAVES && brief_read(node, &b, now)
        && page_hold(PAGE_BRIEF, node, now);
    if (hud_logging() && (take != l_take || node != l_node))
        fprintf(stderr, "[HUDPAGE] t=%.2f briefing %08X, kind %d, state %u, area %X/%X map %d, %d things, a way of %d -> %s\n", now, node,
                b.kind, MEM32(node + BRIEF_STATE), MEM32(node + BRIEF_FILE), MEM32(node + BRIEF_MODEL), phone_map_state(), b.things, b.ways,
                take ? "taken" : "the game's");
    l_take = take;
    l_node = node;
    if (!take) { page_drop(PAGE_BRIEF); hud_px_through(PX_BRIEF); return; }
    page_take(PAGE_BRIEF, &s_brief, &b, sizeof b, now);
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_brief(void) { hud_brief_caught(); }
/* Its map: noted for the way round, and left out under a page of ours. What it
 * sets up for the camera is its own alone, and done again at its next draw. */
static void hud_course_caught(void)
{
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, BRIEF_MAP_NEED)) { hud_px_through(PX_COURSE); return; }
    if (now - s_brief_way_at > 0.1 || !s_brief_way_n) {
        const uint32_t n = MEM32(node + BRIEF_WAY_N), at = MEM32(node + BRIEF_WAY);
        const int ok = MEM32(node + BRIEF_HAS_WAY) && n >= 2u && n <= BRIEF_WAY_MAX && hud_ptr_ok(at, 12u * n);
        s_brief_way = ok ? at : 0;
        s_brief_way_n = ok ? n : 0;
    }
    s_brief_way_at = now;
    if (!(box_pass_ok() || MEM32(g_esp + 4u) == MSG_PASS) || !page_ours(PAGE_BRIEF, now)) { hud_px_through(PX_COURSE); return; }
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_course(void) { hud_course_caught(); }

/* The Garage's menu and its pages. Each is a list in the menu's object and a
 * draw of its own, which keeps the pick; the words are the game's, but for the
 * few that it has as pictures. Where they are lists of what you have found,
 * only that is on ours, as on the game's. */
static struct { int run; char best[BEST_ROWS][GARAGE_TEXT]; } s_best;    /* a stage's best five, by their own last draws, */
static double s_best_at[BEST_ROWS];
static uint32_t s_best_stage = ~0u;             /* and the stage they are of */

/* A line of a table's, as the Deck has it. */
static int garage_words(uint32_t table, uint32_t i, char out[GARAGE_TEXT])
{
    uint8_t raw[GARAGE_TEXT + 32];
    out[0] = 0;
    return hud_ptr_ok(table, 4u * i + 4u) && box_words(MEM32(table + 4u * i), raw, sizeof raw) && talk_text(raw, out, NULL, GARAGE_TEXT, NULL) > 0;
}
static uint32_t garage_table(uint32_t five) { return hud_ptr_ok(five, 8u) ? MEM32(five + 4u) : 0; }   /* the English of five languages' */

static int garage_read(int page, uint32_t node, typeof(s_garage) *g, double now)
{
    static const char *const own[][6] = { { "SYSTEM", "SKATERS", "PRACTICE", "GRAFFITI", "MUSIC", "TEST RUN" }, { "SAVE GAME", "SETTINGS" }, { "RUMBLE", "MUSIC", "EFFECTS" } };
    const uint32_t menu = page_object(GARAGE_OBJECT, GARAGE_NEED);
    const int run = page == GARAGE_STAGES ? (int)MEM32(node + GARAGE_RUN) : 0;
    const int pick = (int)MEM32(node + (page == GARAGE_STAGES ? GARAGE_STAGE : GARAGE_PICK));
    uint32_t list, table = 0, stage = ~0u;
    int count, k, i;
    if (!menu || run < 0 || run > 3) return 0;
    k = garage_list(page, run, &count);
    if (pick < 0 || pick >= count) return 0;
    list = MEM32(menu + GARAGE_ITEMS + 4u * k);
    /* the game makes none for the two of the system page, which can always be picked */
    if (page != GARAGE_SYSTEM && !hud_ptr_ok(list, GARAGE_ITEM * count)) return 0;
    table = page == GARAGE_LESSONS ? garage_table(GARAGE_LEARNS) : page == GARAGE_SONGS ? GARAGE_TITLES : page == GARAGE_RUNS ? garage_table(GARAGE_TESTS)
          : page == GARAGE_STAGES ? garage_table(GARAGE_PLACES) : 0;
    g->page = page;
    g->run = run;
    g->pick = g->plays = -1;
    for (i = 0; i < count; i++) {
        const uint32_t at = list + GARAGE_ITEM * i;
        const int on = page == GARAGE_SYSTEM || MEM32(at + GARAGE_ON) != 0;
        uint32_t what = i;
        if (!on && (page == GARAGE_LESSONS || page == GARAGE_STAGES)) { if (i == pick) return 0; continue; }
        if (page == GARAGE_STAGES && (what = MEM32(at + GARAGE_ID)) >= GARAGE_PLACE_N) return 0;
        if (page <= GARAGE_SETTINGS) snprintf(g->text[g->n], GARAGE_TEXT, "%s", own[page][i]);
        else if (!garage_words(table, what, g->text[g->n])) return 0;
        g->on[g->n] = (uint8_t)on;
        g->done[g->n] = page == GARAGE_LESSONS && MEM32(at + GARAGE_VALUE) == 1u;
        if (i == pick) { g->pick = g->n; stage = what; }
        if (page == GARAGE_SONGS && MEM32(node + GARAGE_PLAYS) == (uint32_t)i) g->plays = g->n;
        g->n++;
    }
    if (g->pick < 0) return 0;
    if (page == GARAGE_MAIN && !garage_words(garage_table(GARAGE_HINTS), pick, g->line)) return 0;
    if (page == GARAGE_SYSTEM && !garage_words(garage_table(GARAGE_SAVES), pick, g->line)) return 0;
    if (page == GARAGE_SONGS) {
        if (g->plays < 0 || !garage_words(GARAGE_CREDITS, pick, g->line)) return 0;
        snprintf(g->more, sizeof g->more, "%s", g->text[g->plays]);
    }
    if (page == GARAGE_STAGES) {
        if (!garage_words(garage_table(GARAGE_TESTS), (uint32_t)run, g->line)) return 0;
        for (i = 0; i < BEST_ROWS; i++)
            if (stage == s_best_stage && s_best.run == run && now - s_best_at[i] < 0.3) memcpy(g->best[i], s_best.best[i], GARAGE_TEXT);
    }
    if (page == GARAGE_SETTINGS) {
        g->rumble = MEM32(node + GARAGE_VALUES) != 0;
        for (i = 0; i < 2; i++) {
            g->vol[i] = MEMF(node + GARAGE_VALUES + 4u + 4u * i);
            if (!(g->vol[i] >= -0.01f && g->vol[i] <= 1.01f)) return 0;
        }
    }
    return 1;
}
static void hud_garage_caught(int page)
{
    static int l_take = -1, l_page = -1;
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    static typeof(s_garage) g;                  /* this thread's own */
    int take;
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, GARAGE_PAGE_NEED) || !box_pass_ok()) { hud_px_through(PX_GARAGE + page); return; }
    memset(&g, 0, sizeof g);
    take = dk_menu_page_garage() && page_may(now) && garage_read(page, node, &g, now) && page_hold(PAGE_GARAGE, node, now);
    if (hud_logging() && (take != l_take || page != l_page))
        fprintf(stderr, "[HUDPAGE] t=%.2f garage page %d %08X, %d lines on %d -> %s\n", now, page, node, g.n, g.pick, take ? "taken" : "the game's");
    l_take = take;
    l_page = page;
    if (!take) { page_drop(PAGE_GARAGE); hud_px_through(PX_GARAGE + page); return; }
    page_take(PAGE_GARAGE, &s_garage, &g, sizeof g, now);
    g_esp += 8;                                 /* ret 4 */
}
static void hud_hook_garage(void)   { hud_garage_caught(GARAGE_MAIN); }
static void hud_hook_system(void)   { hud_garage_caught(GARAGE_SYSTEM); }
static void hud_hook_settings(void) { hud_garage_caught(GARAGE_SETTINGS); }
static void hud_hook_lessons(void)  { hud_garage_caught(GARAGE_LESSONS); }
static void hud_hook_songs(void)    { hud_garage_caught(GARAGE_SONGS); }
static void hud_hook_runs(void)     { hud_garage_caught(GARAGE_RUNS); }
static void hud_hook_stages(void)   { hud_garage_caught(GARAGE_STAGES); }

/* A row of a stage's best five: noted at each draw, and drawn on our page. */
static void hud_hook_best(void)
{
    const uint32_t node = g_ecx;
    const double now = jsrf_now();
    if (!hud_ptr_ok(g_esp, 8u) || !hud_ptr_ok(node, BEST_NEED) || !(box_pass_ok() || MEM32(g_esp + 4u) == MSG_PASS)) { hud_px_through(PX_BEST); return; }
    {
        const uint32_t i = MEM32(node + BEST_ROW), run = MEM32(node + BEST_RUN), rank = MEM32(node + (run == 1u ? BEST_POINT_RANK : BEST_TIME_RANK));
        char who[GARAGE_TEXT], what[24], how[GARAGE_TEXT];
        if (i < BEST_ROWS && run < 4u && MEM32(node + BEST_WHO) < GARAGE_WHO_N && garage_words(garage_table(GARAGE_WHO), MEM32(node + BEST_WHO), who)) {
            if (run == 1u) snprintf(what, sizeof what, "%u", MEM32(node + BEST_POINTS) % 10000000u);
            else snprintf(what, sizeof what, "%02u:%02u.%02u", MEM32(node + BEST_MIN) % 100u, MEM32(node + BEST_SEC) % 60u, MEM32(node + BEST_HUND) % 100u);
            if (rank >= GARAGE_RANK_N || !garage_words(garage_table(GARAGE_RANKS), rank, how)) how[0] = 0;
            snprintf(s_best.best[i], GARAGE_TEXT, "%.20s|%s|%.12s", who, what, how);
            if (s_best_stage != MEM32(node + BEST_STAGE) || s_best.run != (int)run) memset(s_best_at, 0, sizeof s_best_at);
            s_best_stage = MEM32(node + BEST_STAGE);
            s_best.run = (int)run;
            s_best_at[i] = now;
        }
    }
    if (!page_ours(PAGE_GARAGE, now)) { hud_px_through(PX_BEST); return; }
    g_esp += 8;                                 /* ret 4 */
}
static const recomp_func_t k_garage_hook[GARAGE_PAGES + 1] = { hud_hook_garage, hud_hook_system, hud_hook_settings, hud_hook_lessons, hud_hook_songs,
    hud_hook_runs, hud_hook_stages, hud_hook_best };

/* What a pad says to the game: while our list is up in place of a row of the
 * game's, up and down move along it as left and right do. */
static void garage_note_pad(XBOX_INPUT_STATE *s)
{
    if (page_ours(PAGE_GARAGE, jsrf_now()) && garage_in_row(s_garage.page))
        garage_turn(&s->Gamepad.wButtons, &s->Gamepad.sThumbLX, &s->Gamepad.sThumbLY);
}

/* The overlay's view: 1 while the loading screen is Encore's. */
int xbox_hud_read_loading(void) { return page_read(PAGE_LOAD, NULL, NULL, 0); }
/* The pause page: how many rows, which each is and whether it can be picked,
 * the line; then which map is on it (1 the city's), whether there is another
 * to change to, whether the stick turns this one, and whether the game's own
 * counts are at the foot. 0 when none. */
int xbox_hud_read_pause(unsigned char id[PAUSE_SHOWN], unsigned char on[PAUSE_SHOWN], int *pick, char *line, size_t cap, int more[4])
{
    typeof(s_pause) p;
    if (!page_read(PAGE_PAUSE, &p, &s_pause, sizeof p)) return 0;
    memcpy(id, p.id, sizeof p.id);
    memcpy(on, p.on, sizeof p.on);
    *pick = p.pick;
    snprintf(line, cap, "%s", p.line);
    more[0] = p.city; more[1] = p.both; more[2] = p.turns; more[3] = p.counts;
    return p.n;
}
/* The notebook: 1 while it's up, with how many lines, each and whether it is
 * done, and the area they are of. */
int xbox_hud_read_book(char text[BOOK_LINES][BOOK_TEXT], unsigned char done[BOOK_LINES], int *lines, int *area)
{
    typeof(s_book) b;
    if (!page_read(PAGE_BOOK, &b, &s_book, sizeof b)) return 0;
    memcpy(text, b.text, sizeof b.text);
    memcpy(done, b.done, sizeof b.done);
    *lines = b.n;
    *area = b.area;
    return 1;
}
/* The skaters: 1 while they're up, with each slot's name, "" for one not met,
 * whether it can be picked (2: it is you), whose picture it has, and the pick. */
int xbox_hud_read_skaters(const char *name[SKATER_SLOTS], unsigned char on[SKATER_SLOTS], signed char face[SKATER_SLOTS], int *pick)
{
    typeof(s_rack) k;
    int i;
    if (!page_read(PAGE_SKATERS, &k, &s_rack, sizeof k)) return 0;
    for (i = 0; i < SKATER_SLOTS; i++) name[i] = k.on[i] ? score_name(k.who[i]) : "";
    memcpy(on, k.on, sizeof k.on);
    memcpy(face, k.who, sizeof k.who);
    *pick = k.pick;
    return 1;
}

/* The briefing: 1 while it's up, with the kind of mission, whether it waits
 * for a press, the line of what to do, the way round in the map model's units,
 * and what is on the map (0 to 0x22 as the game counts them) in the world's. */
int xbox_hud_read_brief(int *kind, int *press, char *line, size_t cap, int *ways, float way[BRIEF_WAY_MAX][3],
                        int *things, unsigned char what[BRIEF_THING_MAX], float at[BRIEF_THING_MAX][3])
{
    static typeof(s_brief) b;                   /* the overlay's own */
    if (!page_read(PAGE_BRIEF, &b, &s_brief, sizeof b)) return 0;
    *kind = b.kind; *press = b.press; *ways = b.ways; *things = b.things;
    snprintf(line, cap, "%s", b.line);
    memcpy(way, b.way, sizeof b.way);
    memcpy(what, b.what, sizeof b.what);
    memcpy(at, b.at, sizeof b.at);
    return 1;
}

/* The Garage: 0 when it isn't up, else 1 and what is on it. page is GARAGE_,
 * at[] how many lines, the pick, the one that plays (-1 none), rumble. */
int xbox_hud_read_garage(int *page, int at[4], float vol[2], char text[GARAGE_LIST_MAX][GARAGE_TEXT], unsigned char on[GARAGE_LIST_MAX],
                         unsigned char done[GARAGE_LIST_MAX], char line[GARAGE_TEXT], char more[GARAGE_TEXT], char best[BEST_ROWS][GARAGE_TEXT])
{
    static typeof(s_garage) g;                  /* the overlay's own */
    if (!page_read(PAGE_GARAGE, &g, &s_garage, sizeof g)) return 0;
    *page = g.page;
    at[0] = g.n; at[1] = g.pick; at[2] = g.plays; at[3] = g.rumble;
    memcpy(vol, g.vol, sizeof g.vol);
    memcpy(text, g.text, sizeof g.text);
    memcpy(on, g.on, sizeof g.on);
    memcpy(done, g.done, sizeof g.done);
    memcpy(line, g.line, sizeof g.line);
    memcpy(more, g.more, sizeof g.more);
    memcpy(best, g.best, sizeof g.best);
    return 1;
}
int xbox_hud_garage_up(void) { return page_read(PAGE_GARAGE, NULL, NULL, 0); }

int xbox_hud_brief_up(void) { return page_read(PAGE_BRIEF, NULL, NULL, 0); }

static void hud_hook_banner(void) { hud_banner_caught(); }

/* The overlay's view of the race: the timer while its node drew in the
 * last 0.1 s and was taken, and the place and lap only while both were. */
void xbox_hud_read_race(int *show_timer, float *timer_s, int *show_race,
                        int *place, int *lap, int *laps)
{
    double now = jsrf_now();
    int tries;
    typeof(s_snap) sn;
    typeof(s_px) px;
    memset(&sn, 0, sizeof sn);
    memset(&px, 0, sizeof px);
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        sn = s_snap;
        if (__atomic_load_n(&s_snap_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    for (tries = 0; tries < 1000; tries++) {
        uint32_t a = __atomic_load_n(&s_px_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        px = s_px;
        if (__atomic_load_n(&s_px_seq, __ATOMIC_ACQUIRE) == a) break;
    }
    *show_timer = px.timer_ok && now - px.timer_seen < 0.1 && now >= sn.multi_until;
    *timer_s = px.timer_s;
    *show_race = px.place_seen > 0 && hud_place_take(px.place_ok, px.lap_ok, now - px.lap_seen)
              && now - px.place_seen < 0.1 && now >= sn.multi_until;
    *place = px.place;
    *lap = px.lap;
    *laps = px.lap_ok && now - px.lap_seen < 0.25 ? px.laps : 0;        /* 0: a race without them */
}

/* ---- Achievements stage 1 probe: guest wiring (logging only) ------ */
#include "ach_probe.c"

/* ---- Achievements stage 3: guest runtime (reader, gate, banners) -- */
#include "ach_runtime.c"
