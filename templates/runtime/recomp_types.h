/**
 * Xbox Static Recompilation - Runtime Type Definitions
 *
 * Type definitions and helper macros used by mechanically translated
 * x86 -> C code. Each original x86 function is translated to a C
 * function that uses these types and macros.
 *
 * This is a reusable template for ANY Xbox game. Game-specific
 * customization should go in separate headers.
 *
 * Memory model:
 *   Xbox data sections are mapped to their original VAs via
 *   CreateFileMapping + MapViewOfFileEx (see xbox_memory.h).
 *   Recompiled code accesses globals via pointer casts, e.g.:
 *     *(uint32_t*)0x003B2360
 *
 * Register model:
 *   Volatile registers (eax, ecx, edx, esp) are global variables,
 *   matching real x86 behavior where these registers are shared
 *   across all code. This enables correct argument passing via the
 *   simulated stack and return value communication via eax.
 *
 *   Callee-saved registers (ebx, esi, edi) are also global because
 *   callers pass implicit parameters through them (e.g. 'this' via
 *   esi in thiscall). The callee-save contract is enforced by
 *   PUSH32/POP32 instructions in the generated code, not by C local
 *   variable scoping.
 *
 *   ebp is NOT global - it stays local in each function because many
 *   FPO (Frame Pointer Omission) functions use it as scratch without
 *   save/restore. For SEH functions, g_seh_ebp bridges the gap.
 *
 * Calling convention:
 *   All translated functions are void(void). Arguments are passed
 *   on the simulated Xbox stack (via push instructions before call).
 *   Return values are communicated through g_eax.
 *   The call instruction pushes the real guest return address (the VA of
 *   the instruction after the call); ret discards it with esp += 4.
 *   The value is never used to transfer control -- control flow is C
 *   call/return -- but it must be correct because guest code reads it
 *   (__SEH_prolog's scope table, _alloca probes, "mov eax, [esp]").
 */

#ifndef RECOMP_TYPES_H
#define RECOMP_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
/* math.h is load-bearing, and its absence was invisible.
 *
 * The lifter emits sqrt() and fabs() for fsqrt/fabs -- 146 of them in one of
 * Halo's nine chunks alone -- and now sin/cos/tan/atan2/log2/exp2/fmod for the
 * x87 transcendentals. With no declaration in scope, C89 implicit declaration
 * makes every one of them return `int`: the caller reads EAX instead of XMM0 and
 * gets garbage, then converts that garbage to double. Vector normalisation is
 * 1/sqrt(x), so this corrupts every matrix the title builds.
 *
 * Nothing reported it because generated code is compiled with /w (see the game
 * CMakeLists) -- MSVC's C4013 was emitted and discarded. Same failure as the
 * missing stdlib.h in kernel_bridge.c, in a hotter path. */
#include <math.h>
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
#include <xmmintrin.h>
#include <emmintrin.h>
#endif

/* MSVC's __forceinline -> gcc/clang equivalent on POSIX. */
#if !defined(_MSC_VER) && !defined(__forceinline)
#define __forceinline inline __attribute__((always_inline))
#endif

/* Guest debug output: INT 2D, the Xbox kernel debug trap.
 *
 * eax selects the service, ecx carries its argument. Service 1 prints the
 * ANSI_STRING ecx points at -- what OutputDebugStringA compiles to. The int3
 * that always follows is the slide byte the kernel steps over, so the lifter
 * emits nothing for it; lifting it to __debugbreak() terminated the process
 * with STATUS_BREAKPOINT the first time a title tried to print. */
void recomp_debug_service(uint32_t service, uint32_t arg_va);

/* MSVC's __debugbreak() intrinsic -> gcc/clang equivalent.
 * The auto-generated code emits __debugbreak for x86 INT 3 instructions.
 * !defined(__debugbreak) is not enough on its own: MinGW declares __debugbreak
 * as a function, not a macro, so that test passes and the macro is defined
 * anyway. Any windows.h reaching this TU afterwards then fails to declare it.
 * Excluding _WIN32 outright leaves the SDK's own int3 intrinsic in place. */
#if !defined(_MSC_VER) && !defined(_WIN32) && !defined(__debugbreak)
#define __debugbreak() __builtin_trap()
#endif

/* ================================================================
 * Memory offset
 * ================================================================ */

/**
 * Memory offset from Xbox VA to actual mapped address.
 * When Xbox memory is mapped at the original address (0x00010000),
 * this is 0 and the MEM macros are simple identity casts.
 * When mapped elsewhere, this adjusts all memory accesses.
 *
 * Set once during memory initialization, then read-only.
 */
/* Fast guest memory: see "Fast guest memory" below. */
#if defined(__SWITCH__) && defined(__aarch64__) && defined(__GNUC__) \
    && !defined(__clang__) && defined(__BITINT_MAXWIDTH__) \
    && __BITINT_MAXWIDTH__ >= 64 && !defined(RECOMP_NO_FAST_MEM)
#define RECOMP_FAST_MEM 1
#endif
#ifdef RECOMP_FAST_MEM
extern ptrdiff_t g_xbox_mem_offset __attribute__((visibility("hidden")));
#else
extern ptrdiff_t g_xbox_mem_offset;
#endif

/* Bounds of the title's executable sections, filled in by
 * xbox_MemoryLayoutInit from the XBE's own section table. Zero means "not
 * loaded yet", which RECOMP_ICALL_IS_CODE treats as allow.
 *
 * These replace a hardcoded 0x00400000 cutoff that was only ever right for one
 * title -- see the comment where they are defined in xbox_memory_layout.c. */
/* --force-return: read once at startup, so the check at each forced ret is a
 * load rather than a getenv. Zero unless RECOMP_FORCE_RETURN is set, which is
 * what lets a build carrying forced functions behave normally by default. */
extern int g_force_return;

extern uint32_t g_xbox_code_lo;
extern uint32_t g_xbox_code_hi;

/* Is this indirect-call target plausibly code?
 *
 * Synthetic kernel thunks live at 0xFE0000xx and are dispatched by
 * recomp_lookup_kernel, so they are always allowed. Everything else has to lie
 * inside an executable section of the loaded title. A target that fails this is
 * a garbage pointer that reached a call site, and calling it would be worse
 * than dropping it. */
#define RECOMP_ICALL_IS_CODE(_va) \
    ((_va) >= 0xFE000000u || g_xbox_code_hi == 0u || \
     ((_va) >= g_xbox_code_lo && (_va) < g_xbox_code_hi))

/* ================================================================
 * Global registers
 * ================================================================ */

/**
 * Volatile x86 registers (caller-saved):
 *   eax - return values, general accumulator
 *   ecx - 'this' pointer for thiscall, loop counter
 *   edx - high dword of multiply/divide, general
 *   esp - stack pointer (initialized to top of Xbox stack)
 *
 * Callee-saved x86 registers (also global):
 *   ebx, esi, edi - global because callers pass implicit parameters
 *   through them. The callee-save contract is enforced by generated
 *   PUSH32/POP32 instructions.
 *
 * NOT global: ebp - stays local in each function because FPO
 * functions use it as scratch. For SEH, g_seh_ebp bridges the gap.
 */
/* Per-thread register state.
 *
 * These started as plain globals, which works exactly as long as one thread
 * runs recompiled code. Halo is the first title to create real workers (its
 * cache/file loader), and the runtime papered over that by running every worker
 * synchronously inside PsCreateSystemThreadEx -- so a worker that blocks
 * waiting for work never returns and startup deadlocks.
 *
 * On hardware each thread has its own register set, so model it that way.
 * Thread-local costs an indirection per access; a deadlock costs the title. */
#if defined(_MSC_VER)
#  define RECOMP_TLS __declspec(thread)
#elif defined(__GNUC__) || defined(__clang__)
#  define RECOMP_TLS __thread
#else
#  define RECOMP_TLS _Thread_local
#endif

#if defined(RECOMP_REGS_BLOCK) && !defined(JSRF_GUEST_REGS_IN_CPU)
/* Part of the register file as one thread-local block (Android; see
 * src/kernel/recomp_regs_block.h for the why, the measured count, and
 * why the registers-in-locals set -- eax..edi, esp, fp_stack, fp_top,
 * declared just below as before -- is not in it). The block's struct
 * holds the XMM/MMX unions, which this header only defines further
 * down -- so in this mode they are defined here, under their usual
 * guards, and the sections below skip their own copies. The text is
 * the same as at the SSE/MMX sections; keep them in step. */
#ifndef RECOMP_XMM_DEFINED
#define RECOMP_XMM_DEFINED
#if (defined(__GNUC__) || defined(__clang__)) && !defined(RECOMP_XMM_NO_VECTOR)
#define RECOMP_XMM_VECTOR 1
typedef float recomp_v4sf __attribute__((vector_size(16)));
typedef uint32_t recomp_v4su __attribute__((vector_size(16)));
typedef int32_t recomp_v4si __attribute__((vector_size(16)));
#else
#define RECOMP_XMM_VECTOR 0
#endif
typedef union RecompXmm {
    float    f[4];
    double   d[2];
    uint32_t u[4];
    int32_t  i[4];
    uint64_t q[2];
#if RECOMP_XMM_VECTOR
    recomp_v4sf vf;
    recomp_v4su vu;
#endif
} RecompXmm;
#endif
#ifndef RECOMP_MMX_DEFINED
#define RECOMP_MMX_DEFINED
typedef union RecompMmx {
    int8_t   b[8];
    uint8_t  ub[8];
    int16_t  w[4];
    uint16_t uw[4];
    int32_t  d[2];
    uint32_t ud[2];
    uint64_t q;
} RecompMmx;
#endif
#include "recomp_regs_block.h"
#endif

#if defined(JSRF_GUEST_REGS_IN_CPU)
/* FIX2 (spike): the pinned integer registers are global register
 * variables (recomp_guest_regs.h, force-included ahead of this
 * header); they have no TLS storage and must not be redeclared
 * here. g_fp_top is pinned too (w27); only the unpinned x87
 * stack below stays a thread-local declaration. */
#else
extern RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
extern RECOMP_TLS uint32_t g_ebx, g_esi, g_edi;
#endif

/* x87 stack. Per-thread for the same reason the integer registers are:
 * arguments are passed in st(0)/st(1) across call boundaries. */
extern RECOMP_TLS double g_fp_stack[8];
#if !defined(JSRF_GUEST_REGS_IN_CPU)
extern RECOMP_TLS int g_fp_top;
#endif

/* ================================================================
 * Support for skeammer's guest-code passes (used with his permission)
 *
 * The passes in regen/ (jsrf_reg_locals.py, jsrf_fp_locals.py and
 * friends, skeammer's work) rewrite lifted functions to keep the guest
 * registers in C locals. They key on the small vocabulary below: an
 * entry anchor, leaf load/store helpers for the registers they
 * localise, an x87 input barrier, and two marker macros. The helper
 * bodies use the g_<reg> names only, so the `#define eax g_eax`-style
 * register aliases further down this header cannot rewrite a token
 * inside them.
 * ================================================================ */

/* Entry anchor for jsrf_reg_locals.py: its --entry-only form
 * (jsrf_preempt.py) inserts `RECOMP_PREEMPT();` as the first statement
 * of every lifted function, and the pass rewrites only functions that
 * carry the line. This runtime has no GIL for the anchor to check --
 * RECOMP_BACK_EDGE is the real yield -- so the anchor is deliberately
 * empty. */
#define RECOMP_PREEMPT() ((void)0)

/* Leaf load/store helpers: what the passes load the locals from and
 * spill them back through, so a spill/reload is one access rather than
 * a call. Design: skeammer's.
 *
 * FIX1 RESPELL (spike only, 2026-11-09; Cold Fear pattern): the helpers
 * name the thread-locals directly on every platform. The Switch /
 * aarch64 branch used to reach each register through a byte offset
 * from &g_eax (eax 0, ecx 4, edx 8, ebx 12, esi 16, edi 20, esp 24,
 * fp_top 28, fp_stack 32), a second, pointer spelling of the same
 * storage. An unconverted caller names g_esp directly, and at -O3 GCC
 * treated the two spellings as non-aliasing and moved a by-name load
 * across an inlined pointer-path spill (BISECT-DESK: the PUSH32 load
 * in sub_00194ADD executing before the inlined writer's esp spill).
 * Cold Fear's toolkit defines these accessors by name only
 * (RECOMP_LEAF_REG: return g_<r>; / g_<r> = v;), with no pointer path
 * anywhere in generated code, and ships that shape at -O3. The
 * register block in src/kernel/xbox_memory_layout.c lays the
 * thread-locals out at exactly the offsets above (checked by
 * recomp_fast_tls_selfcheck), so naming each register is the same
 * access, with one spelling. esp is included: these are the
 * full-function helpers. Cold Fear excludes esp only from its
 * leaf-only localisation (interrupt delivery pushes through the
 * global there); its full _localize_registers localises esp through
 * these same by-name accessors, as jsrf_reg_locals.py does. */
static inline uint32_t recomp_leaf_ld_eax(void) { return g_eax; }
static inline void recomp_leaf_st_eax(uint32_t v) { g_eax = v; }
static inline uint32_t recomp_leaf_ld_ecx(void) { return g_ecx; }
static inline void recomp_leaf_st_ecx(uint32_t v) { g_ecx = v; }
static inline uint32_t recomp_leaf_ld_edx(void) { return g_edx; }
static inline void recomp_leaf_st_edx(uint32_t v) { g_edx = v; }
static inline uint32_t recomp_leaf_ld_ebx(void) { return g_ebx; }
static inline void recomp_leaf_st_ebx(uint32_t v) { g_ebx = v; }
static inline uint32_t recomp_leaf_ld_esi(void) { return g_esi; }
static inline void recomp_leaf_st_esi(uint32_t v) { g_esi = v; }
static inline uint32_t recomp_leaf_ld_edi(void) { return g_edi; }
static inline void recomp_leaf_st_edi(uint32_t v) { g_edi = v; }
static inline uint32_t recomp_leaf_ld_esp(void) { return g_esp; }
static inline void recomp_leaf_st_esp(uint32_t v) { g_esp = v; }
static inline double *recomp_fp_base(void) { return g_fp_stack; }
static inline int recomp_fp_top_ld(void) { return g_fp_top; }
static inline void recomp_fp_top_st(int v) { g_fp_top = v; }

/* Every value the fp_locals pass pushes onto its local x87 stack goes
 * through here: an empty-asm barrier the compiler cannot see through.
 * Without it GCC folds an fld/fstp pair into a plain copy, and a
 * signalling NaN comes back un-quieted where the x87 would have
 * quieted it on the load -- skeammer's difftest caught exactly that,
 * and no flag stops the fold (-fsignaling-nans included), so the
 * barrier is the fix. On other compilers the value passes through
 * unchanged. */
static inline double recomp_x87_in(double v) {
#if defined(__GNUC__) || defined(__clang__)
#  if defined(__aarch64__)
    __asm__ volatile ("" : "+w" (v));
#  elif defined(__x86_64__) || defined(__i386__)
    __asm__ volatile ("" : "+x" (v));
#  else
    __asm__ volatile ("" ::: "memory");
#  endif
#endif
    return v;
}

/* Marker only: jsrf_reg_locals.py's --apply guard checks that this
 * string (and recomp_leaf_ld_) exists in the header before it will
 * rewrite anything. In skeammer's runtime his icall macro calls it on
 * the fail path to resynchronise the locals. Here it is deliberately
 * empty and nothing calls it: the RECOMP_ICALL* fail paths store
 * through the recomp_leaf_st_* helpers instead (see the note at
 * RECOMP_ICALL), which lands the write in the global register file
 * directly. A spill-wrap alone could not do that job -- the pass's
 * trailing RELOAD reloads the locals from the globals, discarding
 * any fail-path store that only reached the locals. */
#define RECOMP_ICALL_FAIL_SYNC() ((void)0)

/**
 * SEH frame pointer bridge.
 *
 * __SEH_prolog sets up ebp for the caller, but since ebp is a local
 * variable in each function, the caller can't see the prolog's change.
 * The prolog writes g_seh_ebp, and the caller reads it after the call.
 * Similarly, __SEH_epilog reads g_seh_ebp at entry and writes it at exit.
 */
/* Linear base of the fs segment: where the fake TIB lives. Generated code
 * adds this to every fs-relative address, so page zero stays unmapped and a
 * null dereference faults instead of hitting the TIB. Must match
 * XBOX_FS_BASE in src/kernel/xbox_memory_layout.h.
 *
 * Per-thread, because a TIB is. fs:[0] is the SEH chain head and fs:[4]
 * reaches the CRT's per-thread data, so a single shared base makes every
 * guest thread the same thread as far as the CRT is concerned. */
#if !defined(RECOMP_REGS_BLOCK)
extern RECOMP_TLS uint32_t g_fs_base;
#endif
#define XBOX_FS_BASE g_fs_base

#if !defined(RECOMP_REGS_BLOCK)
extern RECOMP_TLS uint32_t g_seh_ebp;
#endif

/* ---- non-local jumps (setjmp / longjmp) --------------------------------
 *
 * A recompiled function is a real C function, so restoring the guest esp is
 * only half of a longjmp: the abandoned frames are still on the native stack,
 * and control returns into them once the resume point finishes. Pairing each
 * guest jmp_buf with a native one -- taken at the setjmp call site, the only
 * place a native setjmp is valid -- makes the guest jump a native jump, so the
 * frames actually unwind.
 *
 * recomp_setjmp_slot() returns the native buffer for a guest jmp_buf address,
 * allocating one on first use. recomp_guest_longjmp() restores the guest
 * registers the CRT's longjmp would and jumps; it returns 0, without jumping,
 * for a buffer that has no native counterpart, leaving the caller to fall back
 * to the guest's own longjmp.
 */
/* Atomic read-modify-write, for the lock-prefixed instructions.
 *
 * "lock xadd" and "lock cmpxchg" are what InterlockedIncrement and
 * InterlockedCompareExchange compile to, so they carry a title's reference
 * counts and its lock-free lists. They used to lift to a TODO comment, which
 * meant a refcount that never moved and a compare-and-swap that never swapped
 * -- harmless while every guest thread ran synchronously, and not once the
 * runtime began spawning real ones.
 *
 * Genuinely atomic, not merely correct in isolation: the guest's own threads
 * now run on real host threads, so a read-modify-write that races is exactly
 * the bug these instructions exist to prevent.
 */
/* Alignment: x86 permits a lock-prefixed operation on any address, and ARM
 * does not. The exclusive-load instructions clang lowers __sync_* to fault
 * with SIGBUS on a misaligned pointer, and JSRF does exactly that -- a locked
 * read-modify-write two bytes into a dword -- within the first two hundred
 * draws of the native arm64 build. Since the guest genuinely relies on these
 * being atomic across its threads, the unaligned case takes a lock rather
 * than giving up atomicity; a striped array so that the common aligned path
 * and two unrelated unaligned addresses do not serialise against each other.
 */
uint32_t recomp_atomic_add32_unaligned(void *p, uint32_t v);
uint32_t recomp_atomic_cas32_unaligned(void *p, uint32_t cmp, uint32_t val);

#if defined(_MSC_VER)
#include <intrin.h>
#define RECOMP_ATOMIC_ADD32(p, v) \
    (((uintptr_t)(p) & 3u) \
     ? recomp_atomic_add32_unaligned((void *)(p), (uint32_t)(v)) \
     : (uint32_t)_InterlockedExchangeAdd((volatile long *)(p), (long)(v)))
#define RECOMP_ATOMIC_CAS32(p, cmp, val) \
    (((uintptr_t)(p) & 3u) \
     ? recomp_atomic_cas32_unaligned((void *)(p), (uint32_t)(cmp), (uint32_t)(val)) \
     : (uint32_t)_InterlockedCompareExchange((volatile long *)(p), \
                                             (long)(val), (long)(cmp)))
#else
#define RECOMP_ATOMIC_ADD32(p, v) \
    (((uintptr_t)(p) & 3u) \
     ? recomp_atomic_add32_unaligned((void *)(p), (uint32_t)(v)) \
     : (uint32_t)__sync_fetch_and_add((volatile uint32_t *)(p), (uint32_t)(v)))
#define RECOMP_ATOMIC_CAS32(p, cmp, val) \
    (((uintptr_t)(p) & 3u) \
     ? recomp_atomic_cas32_unaligned((void *)(p), (uint32_t)(cmp), (uint32_t)(val)) \
     : (uint32_t)__sync_val_compare_and_swap((volatile uint32_t *)(p), \
                                             (uint32_t)(cmp), (uint32_t)(val)))
#endif

#include <setjmp.h>
jmp_buf *recomp_setjmp_slot(uint32_t buf_va);
int recomp_guest_longjmp(uint32_t buf_va, uint32_t value);
#if !defined(RECOMP_REGS_BLOCK)
extern RECOMP_TLS uint32_t g_ebp;
#endif

/* EFLAGS.DF, and the signed step the string instructions take because of it.
 *
 * `cld`/`std` used to lift to a comment and every string instruction stepped
 * forwards regardless. That is right almost everywhere -- DF is 0 by ABI and
 * the compiler restores it -- but MSVC's strrchr is `std; repne scasb` from
 * the terminator backwards, so it scanned forwards off the end of the string
 * and returned a pointer into whatever followed. The Xbox Dashboard uses it to
 * split "y:\default.xip" into a mount path; with strrchr wrong the archive
 * registered itself under its own full filename, no resource in it could ever
 * be found by name, and the dashboard rebooted rather than showing a UI.
 * memmove's overlapping case is the same instruction and the same bug.
 */
#if !defined(RECOMP_REGS_BLOCK)
extern RECOMP_TLS int g_df;
extern RECOMP_TLS uint32_t g_eflags; /* EFLAGS image: pushfd, popfd */
#endif
#define RECOMP_DF_STEP(n) (g_df ? -(int32_t)(n) : (int32_t)(n))

/* EFLAGS as pushfd and popfd see it.
 *
 * The arithmetic flags are lazy: a jcc rebuilds them from the instruction
 * that set them, and the lifter writes them into g_eflags only right before
 * a pushfd (publish_flags in lifter.py), so code without one pays nothing.
 * The rest of the word lives in g_eflags too: popfd loads it, masked to the
 * bits a P3 lets ring 0 write (CF PF AF ZF SF TF IF DF OF IOPL NT AC ID),
 * with bit 1 always set. The ID bit (21) round-trips, which is how code
 * learns the CPU has cpuid; a jcc right after popfd reads its flags from
 * here.
 *
 * recomp_pushfd builds the pushed word from g_eflags, with DF from g_df,
 * which std/cld keep. cli and sti do not update IF (they have no lift that
 * touches it), so a pushfd after them reports the IF of the last popfd image:
 * set, unless the guest popped it clear. */
#define RECOMP_EFL_WRITABLE 0x00247FD5u
static inline uint32_t recomp_pushfd(void) {
    return (g_eflags & ~0x400u) | 0x2u | (g_df ? 0x400u : 0u);
}
static inline void recomp_popfd(uint32_t v) {
    g_eflags = (v & RECOMP_EFL_WRITABLE) | 0x2u;
    g_df = (int)((v >> 10) & 1u);
}

/* cpuid: out[0..3] = eax, ebx, ecx, edx for leaf `leaf` (subleaf unused).
 * The runtime answers as the Xbox's Coppermine-class Pentium III. */
void xbox_Cpuid(uint32_t leaf, uint32_t subleaf, uint32_t out[4]);

/* x87 control and status. Thread-local for the same reason the x87 stack
   above is: one guest routine can lift to several C functions, so a compare
   and the FNSTSW that reads it can land in different bodies, and the control
   word has to survive a call. (g_fp_stack/g_fp_top are declared above.) */
#if !defined(RECOMP_REGS_BLOCK)
extern RECOMP_TLS uint16_t g_fp_control_word;
extern RECOMP_TLS int g_fp_cmp;
extern RECOMP_TLS uint16_t g_fp_cc;
#endif
/* SSE control and status (MXCSR), reset value 0x1F80: every exception
 * masked, rounding to nearest. Like the x87 control word it is guest state
 * that STMXCSR stores and LDMXCSR loads; the host's MXCSR is never changed.
 * The rounding-control bits (13-14) steer CVTSS2SI/CVTSD2SI. The exception
 * flags (bits 0-5) are not modelled and read as clear, as the x87 status
 * word's exception byte is not. */
#if !defined(RECOMP_REGS_BLOCK)
extern RECOMP_TLS uint32_t g_mxcsr;
#endif
/* x87 precision control (control word bits 8-9). The stack is double-backed,
 * which matches PC=53 and is close enough for PC=64, but PC=24 -- what the
 * Xbox runs with -- rounds every arithmetic result to float. A title that
 * compares a freshly computed value against the same value stored as a float
 * relies on that: Burnout 3's sorted draw list re-inserts a node by walking
 * while `v > next` / `v < prev`, and with v left at double precision it sits
 * between its own stored copy and a neighbour and walks back and forth
 * forever, which froze every race at the start line.
 *
 * PC narrows the significand only; the exponent keeps the register's range.
 * So a plain (float) cast is right only inside float's range -- outside it,
 * it would turn a large intermediate into inf (and inf*0 into NaN) or flush a
 * tiny one to 0, where the x87 carries on. Those go the long way. */
static inline double recomp_fp_round24(double x) {
    double ax = fabs(x);
    int e;
    if ((ax <= 3.4028234663852886e38 && ax >= 1.1754943508222875e-38) || ax == 0.0
        || x != x || ax == INFINITY)
        return (double)(float)x;
    x = frexp(x, &e);                      /* |x| in [0.5, 1): float-exact range */
    return ldexp((double)(float)x, e);
}
#define RECOMP_FP_PC(x) ((g_fp_control_word & 0x300u) ? (double)(x) : recomp_fp_round24(x))
#define RECOMP_FCMP_CC(c) ((uint16_t)((c)==2 ? 0x4500u : (c)<0 ? 0x0100u : (c)>0 ? 0u : 0x4000u))
/* Values in the existing double-backed stack are all representable as normal
 * x87 extended values, including binary64 subnormals. Empty stack tags and
 * unsupported extended encodings are not represented by this stack model. */
static inline uint16_t recomp_fxam(double value) {
    return (uint16_t)((signbit(value) ? 0x0200u : 0u) |
        (isnan(value) ? 0x0100u : isinf(value) ? 0x0500u :
         value == 0.0 ? 0x4000u : 0x0400u));
}

/* Result of an x87 compare, in the shape the status word wants:
 *   -1 less, 0 equal, 1 greater, 2 unordered (either operand is NaN).
 * The unordered case is not a curiosity: `fucompp` of a value with itself
 * followed by `test ah, 0x44; jp` is how this era's CRT asks "is this a NaN",
 * and collapsing it to "equal" answers no every time. */
#define RECOMP_FCMP(a, b)     (((a) != (a) || (b) != (b)) ? 2 : (a) < (b) ? -1 : (a) > (b) ? 1 : 0)
/* x87 rounding to an integral value under the guest RC bits (control word
 * bits 10-11: 0 nearest-even, 1 down, 2 up, 3 toward zero). FRNDINT rounds
 * this way, and so does FIST before its store; neither may follow the HOST's
 * rounding mode, which the guest's fldcw never reaches. MSVC's CRT floor() and
 * ceil() are `fldcw RC=down/up` (via _ctrlfp) around _frnd, a bare frndint,
 * so a frndint lifted as rint() made both of them round to nearest.
 * NaN, the infinities and values already integral come back unchanged, and a
 * zero result keeps the operand's sign, as FRNDINT's does. */
static inline double recomp_frndint(double value, uint16_t control) {
    double rounded;
    if (!isfinite(value)) return value;
    switch((control>>10)&3) {
    case 1: rounded=floor(value); break;
    case 2: rounded=ceil(value); break;
    case 3: rounded=trunc(value); break;
    default: {
        double lo=floor(value), fraction=value-lo;
        rounded=lo;
        if(fraction>0.5 || (fraction==0.5 && fmod(lo,2.0)!=0.0)) rounded=lo+1.0;
        break;
    }
    }
    return rounded == 0.0 ? copysign(0.0, value) : rounded;
}
/* x87 integer stores use the guest RC bits, independently of host rounding.
 * Masked invalid conversions store the signed integer-indefinite value. */
static inline int64_t recomp_fist(double value, uint16_t control, unsigned bits) {
    double rounded = recomp_frndint(value, control);
    double limit=ldexp(1.0,(int)bits-1);
    if(!isfinite(rounded) || rounded < -limit || rounded >= limit)
        return bits==64?INT64_MIN:-(INT64_C(1)<<(bits-1));
    return (int64_t)rounded;
}

/* fld/fstp tbyte: 64-bit significand with an explicit integer bit, 15-bit
 * exponent biased by 16383, sign on top. The stack is double, so a load
 * rounds to 53 bits and a store is exact. */
static inline double recomp_f80_load(uint64_t mant, uint16_t se) {
    int e = se & 0x7fff;
    double v = e == 0x7fff ? ((mant << 1) ? NAN : INFINITY)
                           : ldexp((double)mant, e - 16383 - 63);
    return (se & 0x8000u) ? -v : v;
}
static inline uint16_t recomp_f80_store(double v, uint64_t *mant) {
    union { double d; uint64_t u; } bits;
    uint16_t sign = signbit(v) ? 0x8000u : 0u;
    int e;
    bits.d = v;
    if (v != v) { *mant = 0x8000000000000000ull | (bits.u << 11); return sign | 0x7fffu; }
    if (isinf(v)) { *mant = 0x8000000000000000ull; return sign | 0x7fffu; }
    if (v == 0.0) { *mant = 0; return sign; }
    v = frexp(fabs(v), &e);
    *mant = (uint64_t)(int64_t)ldexp(v, 63) << 1;
    return (uint16_t)(sign | (e + 16382));
}

/* Trig range failure leaves both value and stack depth unchanged. */
static inline int recomp_fp_trig_in_range(double value) {
    if (isfinite(value) && fabs(value) >= 0x1p63) {
        g_fp_cc |= 0x0400u;
        return 0;
    }
    g_fp_cc &= (uint16_t)~0x0400u;
    return 1;
}

/* x87 FSIN, FCOS, FSINCOS and FPTAN values, for an operand that
 * recomp_fp_trig_in_range has let through.
 *
 * The x87 reduces the operand modulo pi/4 with a 66-bit pi,
 * 0xC90FDAA22168C234C * 2^-66, not the true pi libm reduces with. The
 * reduced argument is off by k * (pi - pi66) / 4 for k eighth-turns removed,
 * so the hardware returns f(x * (1 + D)), D = (pi - pi66) / pi66, where libm
 * returns f(x). At x = 1e10 the two cosines differ in the 11th digit, and the
 * x87's fsin(pi) is 1.2246063538223773e-16, not 1.2246467991473532e-16. A
 * title that runs sin() on an accumulated, never-wrapped angle drifts from
 * libm that way on a Pentium III, so the recompiled one has to drift too.
 *
 * 1 + D rounds to 1, so the shift is applied as a correction to libm's s and
 * c by angle addition, in the versine form (v = 1 - cos e = 2 sin^2(e/2)):
 * the correction stays small next to s and the sum rounds once, which keeps a
 * result near a zero of the function accurate. Below |e| = 2^-26 (|x| under
 * about 1.16e13) sin e is e and v is below half an ulp, so that costs no
 * libm call beyond the other one of the pair. tests/x87_trig/model.py derives
 * the vectors and the error budget (a third of the conformance tolerance).
 * tan = sin/cos loses relative accuracy as cos(x * (1 + D)) nears 0, as the
 * hardware's own tan does there; the budget sweep leaves out |cos| < 1e-2.
 *
 * For |x| <= pi/4 the hardware does no reduction and libm's value is
 * returned as it is. No precision-control rounding: PC only narrows FADD,
 * FSUB, FMUL, FDIV and FSQRT, and the transcendentals always deliver 64 bits.
 * Inf and NaN give NaN (invalid is masked), as libm's do. */
#define RECOMP_X87_PI66_D 1.2874146789751208e-21 /* 0x1.8518e2da2e893p-70 */
static inline int recomp_x87_reduces(double x) {
    return isfinite(x) && fabs(x) > 0.78539816339744830962;
}
static inline void recomp_x87_sincos_pi66(double x, double *s, double *c) {
    double e = x * RECOMP_X87_PI66_D, se, v, sx = sin(x), cx = cos(x);
    if (fabs(e) < 1.4901161193847656e-08) { /* 2^-26 */
        se = e; v = 0.0;
    } else {
        double h = sin(0.5 * e);
        se = sin(e); v = 2.0 * h * h;
    }
    *s = sx + (cx * se - sx * v);
    *c = cx - (sx * se + cx * v);
}
static inline double recomp_x87_sin(double x) {
    double s, c;
    if (!recomp_x87_reduces(x)) return sin(x);
    recomp_x87_sincos_pi66(x, &s, &c);
    return s;
}
static inline double recomp_x87_cos(double x) {
    double s, c;
    if (!recomp_x87_reduces(x)) return cos(x);
    recomp_x87_sincos_pi66(x, &s, &c);
    return c;
}
/* Returns the sine; *c is the cosine FSINCOS then pushes. */
static inline double recomp_x87_sincos(double x, double *c) {
    double s;
    if (!recomp_x87_reduces(x)) { *c = cos(x); return sin(x); }
    recomp_x87_sincos_pi66(x, &s, c);
    return s;
}
static inline double recomp_x87_tan(double x) {
    double s, c;
    if (!recomp_x87_reduces(x)) return tan(x);
    recomp_x87_sincos_pi66(x, &s, &c);
    return s / c;
}

static inline double recomp_fscale(double value, double scale) {
    if (isnan(value) || isnan(scale)) return value + scale;
    if (scale == INFINITY)
        return value == 0.0 ? NAN : copysign(INFINITY, value);
    if (scale == -INFINITY)
        return isinf(value) ? NAN : copysign(0.0, value);
    /* Finite exponents beyond this clamp already overflow/underflow double.
     * Avoid an undefined float-to-int cast for the much larger x87 inputs. */
    return scalbn(value, scale > 4096 ? 4096 : scale < -4096 ? -4096 : (int)scale);
}

static inline double recomp_fprem(double a, double b, int nearest) {
    int quotient = 0, ea = 0, eb = 0;
    unsigned q;
    double result;
    if (isfinite(a) && isfinite(b) && a != 0.0 && b != 0.0) {
        frexp(a, &ea); frexp(b, &eb);
        if (ea - eb >= 64) {
            /* Intel permits 32..63 bits of quotient per partial reduction.
             * Keep C2 set; the guest repeats until a complete reduction. */
            g_fp_cc |= 0x0400u;
            return fmod(a, scalbn(b, ea - eb - 32));
        }
    }
    result = remquo(a, b, &quotient);
    /* remquo's quotient is round-to-nearest; FPREM chops. Step back one in
     * magnitude, on the low bits remquo returns, before reading C0/C3/C1. */
    q = (unsigned)(quotient < 0 ? -quotient : quotient);
    if (!nearest && result != 0.0 && isfinite(result) && signbit(result) != signbit(a)) {
        result += copysign(fabs(b), a);
        q -= 1u;
    }
    /* C0/C3/C1 contain quotient bits 2/1/0; C2 says complete. */
    g_fp_cc = (uint16_t)(((q & 4u) << 6) | ((q & 2u) << 13) | ((q & 1u) << 9));
    return result;
}

/* CVTSS2SI/CVTSD2SI (and the truncating CVTT forms) to a 32-bit integer.
 * The non-truncating forms round under MXCSR.RC (bits 13-14), which uses the
 * x87 RC encoding, so recomp_frndint does the rounding. A C cast would always
 * truncate, and is undefined out of range; the hardware answers NaN, the
 * infinities and out-of-range values with the integer indefinite. */
static inline int32_t recomp_cvt_si32(double value, uint32_t mxcsr, int truncate) {
    double rounded = truncate ? (isfinite(value) ? trunc(value) : value)
                              : recomp_frndint(value, (uint16_t)(((mxcsr >> 13) & 3u) << 10));
    if (!(rounded >= -2147483648.0 && rounded <= 2147483647.0))
        return (int32_t)0x80000000u;
    return (int32_t)rounded;
}

/* ================================================================
 * ICALL trace ring buffer (for debugging indirect calls)
 * ================================================================ */

/** Size of the ring buffer (must be power of 2). */
#define ICALL_TRACE_SIZE 16

/** Ring buffer of recent indirect call target VAs. */
extern volatile uint32_t g_icall_trace[ICALL_TRACE_SIZE];

/** Current write index into the ring buffer. */
extern volatile uint32_t g_icall_trace_idx;

/** Total count of indirect calls executed. */
extern volatile uint64_t g_icall_count;

/**
 * Called when an indirect call target cannot be resolved.
 * Implement this in your game-specific code to log diagnostics.
 * The va parameter is the Xbox VA that failed to resolve.
 */
void recomp_icall_fail_log(uint32_t va);

/* Report an indirect call whose target is not code (a null or wild
 * function pointer). Rate-limited per address by the implementation,
 * because these usually arrive inside a loop -- which is exactly why
 * they must be reported: silently skipping one turns a diagnosable null
 * vtable call into an unexplained hang. */
void recomp_icall_not_code_log(uint32_t va);

/* Indirect-branch target feedback. The ring buffer above is crash forensics --
 * 16 entries, overwritten constantly. This is a durable, deduplicated record of
 * every target the title ever reached, for feeding back into the next codegen
 * run (tools/recomp/icall_feedback.py).
 *
 * The header is pulled in only when the feature is on, so a default build needs
 * neither the file nor src/kernel on its include path. Disabled,
 * RECOMP_ICALL_OBSERVE discards its arguments without expanding them, so the
 * RECOMP_ICALL_SEEN_* constants need not exist either. */
#ifdef RECOMP_ICALL_FEEDBACK
#include "recomp_icall_feedback.h"
#else
#define RECOMP_ICALL_OBSERVE(va, flags) ((void)0)
#define RECOMP_ICALL_OBSERVE_SITE(site, va) ((void)0)
#endif

/**
 * Function entry trace, emitted only for addresses passed to
 * tools.recomp --trace-functions. Bring-up is largely "which of these
 * init calls does it not come back from", and answering that by
 * overriding a function loses the body you were trying to observe.
 */
/* The guest's time source.
 *
 * Xbox's QueryPerformanceCounter is a bare rdtsc and its
 * QueryPerformanceFrequency returns the CPU clock as a constant, so the guest
 * divides this by 733,333,333 to get seconds. Returning the host TSC would
 * make that division wrong by the ratio of the two clocks; the runtime scales
 * to the console's rate instead. */
uint64_t xbox_ReadTimeStampCounter(void);

/* x86 port I/O (`in`/`out`). width is 1, 2 or 4 bytes. The runtime models
 * the ports titles are known to read (the field pin at 0x80C0) and logs the
 * first access to any other. */
uint32_t xbox_PortIn(uint32_t port, int width);
void     xbox_PortOut(uint32_t port, uint32_t value, int width);

void recomp_trace_enter(const char *name, uint32_t va);
void recomp_trace_exit(const char *name, uint32_t va);
void recomp_trace_esp(const char *name, const char *tag);

/*
 * The cost of a hook that is switched off.
 *
 * These three sit on every recompiled function -- one at entry, one at exit,
 * one after every call -- and they used to be unconditional calls into
 * another translation unit. A recompiled title makes tens of millions of
 * function calls a second, so "a call that returns immediately" is not free
 * at all: it is a call, an argument setup, a thread-local lookup inside
 * (which on Darwin is another call), a weak-symbol hook that cannot be
 * inlined or elided, and two static-local checks, on every one of them. The
 * profile put three quarters of a frame in "the recompiled guest itself",
 * and a good part of that was this.
 *
 * Gated here instead, where the compiler can see the gate: the common case is
 * a load, a test and a not-taken branch. The slow paths are unchanged and
 * still say everything they said before, they simply are not entered.
 *
 * g_recomp_tick is deliberately a plain global rather than thread-local. It
 * decides only how often a thread offers to give up its time slice, so a lost
 * increment moves a slice boundary by a few microseconds and nothing else --
 * and a thread-local would cost more than the thing being counted.
 */
/* Portable "this branch is the rare one". MSVC has no __builtin_expect, and
 * this header is meant to compile there too. */
#if defined(__GNUC__) || defined(__clang__)
#  define RECOMP_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#  define RECOMP_UNLIKELY(x) (x)
#endif

extern unsigned g_recomp_tick;
extern int      g_recomp_hooks;
extern int      g_recomp_fpcheck;
void recomp_slice_check(void);
void recomp_fp_enter(uint32_t va);
void recomp_fp_exit(uint32_t va);

#define RECOMP_TRACE_ENTER(name, va) do { \
    if (RECOMP_UNLIKELY((++g_recomp_tick & 0xFFu) == 0u)) \
        recomp_slice_check(); \
    if (RECOMP_UNLIKELY(g_recomp_fpcheck != 0)) recomp_fp_enter((va)); \
    if (RECOMP_UNLIKELY(g_recomp_hooks != 0)) \
        recomp_trace_enter((name), (va)); \
} while (0)
#define RECOMP_TRACE_EXIT(name, va) do { \
    if (RECOMP_UNLIKELY(g_recomp_fpcheck != 0)) recomp_fp_exit((va)); \
    if (RECOMP_UNLIKELY(g_recomp_hooks != 0)) \
        recomp_trace_exit((name), (va)); \
} while (0)
#define RECOMP_TRACE_ESP(name, tag) do { \
    if (RECOMP_UNLIKELY(g_recomp_hooks != 0)) \
        recomp_trace_esp((name), (tag)); \
} while (0)


/* ================================================================
 * Memory access helpers
 * ================================================================ */

/**
 * Translate an Xbox VA to an actual pointer.
 * Mask to 32-bit first: Xbox addresses are 32-bit and arithmetic
 * in the recompiled code can overflow. Without the mask, a 64-bit
 * uintptr_t cast preserves the overflow bits, landing us 4GB+ past
 * our mapping and causing access violations.
 */
#define XBOX_PTR(addr) ((uintptr_t)(uint32_t)(addr) + g_xbox_mem_offset)

/* ---- Memory-mapped device registers ---------------------------------
 *
 * The lifted code reads and writes guest memory through the macros below.
 * A device register is guest memory too, as far as the title is concerned,
 * but a load or store there has to reach the device model (the APU's voice
 * processor, say), not a byte in a mapping. Fault-based trapping is one way
 * to do that; it is host-specific and needs an instruction decoder. This is
 * the other: one range check on every access, and a slow path that calls
 * recomp_mmio_read / recomp_mmio_write for the device window. Reads go
 * through a pointer to a thread-local scratch so the macros stay
 * expressions; writes are emitted by the lifter as MEMWxx(addr, value).
 */
#ifndef RECOMP_MMIO_LO
#define RECOMP_MMIO_LO 0xFE800000u     /* MCPX APU ... */
#define RECOMP_MMIO_HI 0xFEE00000u     /* ... the AC'97 controller and the
                                        * two USB host controllers, which
                                        * begin exactly at the old bound */
#endif
uint32_t recomp_mmio_read(uint32_t addr, unsigned size);
void recomp_mmio_write(uint32_t addr, uint32_t val, unsigned size);

#if defined(__GNUC__)
#define RECOMP_MMIO_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define RECOMP_MMIO_UNLIKELY(x) (x)
#endif
#define RECOMP_IS_MMIO(a) RECOMP_MMIO_UNLIKELY(((uint32_t)(a) - RECOMP_MMIO_LO) < (RECOMP_MMIO_HI - RECOMP_MMIO_LO))

/* ---- Fast guest memory (AArch64 with GCC's _BitInt; on by default on the
 * Switch, RECOMP_NO_FAST_MEM to turn off) ----------------------------------
 *
 * The guest registers are thread-local uint32_t variables, and a guest store
 * was a store through a volatile uint32_t pointer. As far as the compiler
 * knows, that pointer may point at g_eax, so after every guest store it
 * reloaded every register it was holding, and after every access it reloaded
 * g_xbox_mem_offset through the GOT: the device-register branch calls out,
 * and a call may change anything. A lifted function ran as if every x86
 * register lived in memory. Three changes, none to what the code does:
 *
 *  - stores go through unsigned _BitInt pointers, a type no register has, so
 *    type-based aliasing knows a guest store leaves the registers alone.
 *    Only the store is retyped: what a load gives back is still a plain
 *    uint32_t, so no arithmetic in the generated code changes. Every guest
 *    access stays volatile, which keeps them in program order among
 *    themselves whatever their types;
 *  - the device-register path calls a stub (kernel_mmio.c) that saves every
 *    register the C calling convention would let the callee change, and the
 *    inline asm that calls it tells the compiler only x0/x1/x16/x17/x30 and
 *    the flags change. The asm is volatile, which GCC never moves across
 *    another volatile access; device handlers touch only device state;
 *  - the host address is computed before the device check, so consecutive
 *    accesses share one load of g_xbox_mem_offset, which is declared hidden
 *    (it is defined in the same executable) to skip the GOT.
 *
 * Measured on a lifted-style sample: guest registers stay in host registers
 * across guest stores, and 15 loads became 5. */
/* (RECOMP_FAST_MEM is decided beside g_xbox_mem_offset, above.) */

#ifdef RECOMP_FAST_MEM
typedef unsigned _BitInt(8)  recomp_st8_t;
typedef unsigned _BitInt(16) recomp_st16_t;
typedef unsigned _BitInt(32) recomp_st32_t;
typedef unsigned _BitInt(64) recomp_st64_t;
#define RECOMP_STUB_CLOBBERS "x16", "x17", "x30", "cc"
static inline uint32_t recomp_mmio_read_fast(uint32_t a, unsigned size) {
    register uint64_t x0 __asm__("x0") = a;
    register uint64_t x1 __asm__("x1") = size;
    __asm__ volatile("bl recomp_mmio_read_preserving"
                     : "+r"(x0), "+r"(x1) : : RECOMP_STUB_CLOBBERS);
    return (uint32_t)x0;
}
static inline void recomp_mmio_write_fast(uint32_t a, uint32_t v, unsigned size) {
    register uint64_t x0 __asm__("x0") = a;
    register uint64_t x1 __asm__("x1") = v;
    register uint64_t x2 __asm__("x2") = size;
    __asm__ volatile("bl recomp_mmio_write_preserving"
                     : "+r"(x0), "+r"(x1) : "r"(x2) : RECOMP_STUB_CLOBBERS);
}
#define RECOMP_HOST(T, a) ((T *)((uintptr_t)(uint32_t)(a) + g_xbox_mem_offset))

static inline volatile uint8_t *recomp_p8(uint32_t a) {
    static RECOMP_TLS uint8_t scr;
    volatile uint8_t *p = RECOMP_HOST(volatile uint8_t, a);
    if (RECOMP_IS_MMIO(a)) { scr = (uint8_t)recomp_mmio_read_fast(a, 1); return &scr; }
    return p;
}
static inline volatile uint16_t *recomp_p16(uint32_t a) {
    static RECOMP_TLS uint16_t scr;
    volatile uint16_t *p = RECOMP_HOST(volatile uint16_t, a);
    if (RECOMP_IS_MMIO(a)) { scr = (uint16_t)recomp_mmio_read_fast(a, 2); return &scr; }
    return p;
}
static inline volatile uint32_t *recomp_p32(uint32_t a) {
    static RECOMP_TLS uint32_t scr;
    volatile uint32_t *p = RECOMP_HOST(volatile uint32_t, a);
    if (RECOMP_IS_MMIO(a)) { scr = recomp_mmio_read_fast(a, 4); return &scr; }
    return p;
}
static inline volatile uint64_t *recomp_p64(uint32_t a) {
    static RECOMP_TLS uint64_t scr;
    volatile uint64_t *p = RECOMP_HOST(volatile uint64_t, a);
    if (RECOMP_IS_MMIO(a)) {
        scr = (uint64_t)recomp_mmio_read_fast(a, 4)
            | ((uint64_t)recomp_mmio_read_fast(a + 4, 4) << 32);
        return &scr;
    }
    return p;
}
/* ---- Plain guest loads (RECOMP_PLAIN_LOADS, generated code only, opt-in:
 * JSRF_GEN_OPT=-DRECOMP_PLAIN_LOADS) ------------------------------------------
 *
 * Every guest read above is volatile, so the compiler performs each one, in
 * program order, even when the same word was read two lines earlier and
 * nothing has stored since. With this on, MEM8/16/32 and SMEM8/16/32/64 read
 * through plain pointers instead, so a repeated read can be reused and reads
 * can be scheduled freely. What keeps the code doing the same thing:
 *
 *  - a read goes through a union of the four store types (recomp_st8_t ..
 *    recomp_st64_t), so type-based aliasing sees it as possibly reading what
 *    any guest store wrote, of any width: a byte store then a dword read of
 *    the same word stays in that order, and a read after a store is done
 *    again. No register has those types, so the guest registers still stay
 *    in host registers across reads. Every guest store in generated code
 *    goes through those types (MEMWxx, RECOMP_STORE32, the float and vector
 *    stores) or through memcpy/memset/atomics, which alias everything;
 *  - stores stay volatile, so every store is still performed, in order;
 *  - the value read is converted to the plain integer type at once, so the
 *    arithmetic is exactly what it was. The macros are no longer assignable;
 *    the lifter's string instructions store through MEMWxx for that;
 *  - RECOMP_BACK_EDGE, on every loop's back edge, tells the compiler guest
 *    memory may have changed (an asm that writes all 4 GB of it, not a full
 *    memory clobber, so the registers are left alone): a loop that waits on
 *    a word another thread writes reads it again on every pass. Calls the
 *    compiler cannot see into already do the same.
 *
 * Guest threads take turns under the guest lock, and every hand-over is a
 * call, so the words a reused read could miss are the ones host threads
 * write (the GPU's write-backs, the APU's), and those are waited on in
 * loops. */
#if defined(RECOMP_PLAIN_LOADS) || defined(RECOMP_VALUE_LOADS)
/* RECOMP_VALUE_LOADS alone: the same value-returning reads, still volatile
 * (no reuse, no reordering) -- the half of this with nothing to get wrong,
 * to tell the two halves' gains apart. */
#if defined(RECOMP_PLAIN_LOADS)
#define RECOMP_LDQ
#else
#define RECOMP_LDQ volatile
#endif
union __attribute__((packed)) recomp_gm {
    recomp_st8_t b; recomp_st16_t h; recomp_st32_t w; recomp_st64_t d;
};
/* Values, not pointers: with no scratch to read back, two reads of the same
 * address take the same branch and the second is the first's value. */
static inline uint8_t recomp_ld8(uint32_t a) {
    if (RECOMP_IS_MMIO(a)) return (uint8_t)recomp_mmio_read_fast(a, 1);
    return (uint8_t)RECOMP_HOST(const RECOMP_LDQ union recomp_gm, a)->b;
}
static inline uint16_t recomp_ld16(uint32_t a) {
    if (RECOMP_IS_MMIO(a)) return (uint16_t)recomp_mmio_read_fast(a, 2);
    return (uint16_t)RECOMP_HOST(const RECOMP_LDQ union recomp_gm, a)->h;
}
static inline uint32_t recomp_ld32(uint32_t a) {
    if (RECOMP_IS_MMIO(a)) return recomp_mmio_read_fast(a, 4);
    return (uint32_t)RECOMP_HOST(const RECOMP_LDQ union recomp_gm, a)->w;
}
static inline uint64_t recomp_ld64(uint32_t a) {
    if (RECOMP_IS_MMIO(a))
        return (uint64_t)recomp_mmio_read_fast(a, 4)
             | ((uint64_t)recomp_mmio_read_fast(a + 4, 4) << 32);
    return (uint64_t)RECOMP_HOST(const RECOMP_LDQ union recomp_gm, a)->d;
}
#define RECOMP_LD8(a)  recomp_ld8((uint32_t)(a))
#define RECOMP_LD16(a) recomp_ld16((uint32_t)(a))
#define RECOMP_LD32(a) recomp_ld32((uint32_t)(a))
#define RECOMP_LD64(a) recomp_ld64((uint32_t)(a))
/* Guest memory may have changed: all 4 GB of it, from the compiler's view. */
#define RECOMP_GUEST_MEM_CHANGED() \
    __asm__ volatile("" : "+m"(*(char (*)[0x100000000ull])(uintptr_t)g_xbox_mem_offset))
#endif

/* A store through what recomp_p32 returned, as `MEM32(a) = v` is, but typed
 * so it cannot be taken for a register write. */
#define RECOMP_STORE32(a, v) \
    (*(volatile recomp_st32_t *)recomp_p32((uint32_t)(a)) = (uint32_t)(v))
#else
#define RECOMP_STORE32(a, v) (MEM32(a) = (uint32_t)(v))

static inline volatile uint8_t *recomp_p8(uint32_t a) {
    static RECOMP_TLS uint8_t scr;
    if (RECOMP_IS_MMIO(a)) { scr = (uint8_t)recomp_mmio_read(a, 1); return &scr; }
    return (volatile uint8_t *)XBOX_PTR(a);
}
static inline volatile uint16_t *recomp_p16(uint32_t a) {
    static RECOMP_TLS uint16_t scr;
    if (RECOMP_IS_MMIO(a)) { scr = (uint16_t)recomp_mmio_read(a, 2); return &scr; }
    return (volatile uint16_t *)XBOX_PTR(a);
}
static inline volatile uint32_t *recomp_p32(uint32_t a) {
    static RECOMP_TLS uint32_t scr;
    if (RECOMP_IS_MMIO(a)) { scr = recomp_mmio_read(a, 4); return &scr; }
    return (volatile uint32_t *)XBOX_PTR(a);
}
static inline volatile uint64_t *recomp_p64(uint32_t a) {
    static RECOMP_TLS uint64_t scr;
    if (RECOMP_IS_MMIO(a)) {
        scr = (uint64_t)recomp_mmio_read(a, 4) | ((uint64_t)recomp_mmio_read(a + 4, 4) << 32);
        return &scr;
    }
    return (volatile uint64_t *)XBOX_PTR(a);
}
#endif /* RECOMP_FAST_MEM */
/* ---- store watch -----------------------------------------------------
 *
 * Which recompiled function writes a given piece of guest memory.
 *
 * Grep cannot answer that for anything reached through a computed address,
 * and a skeleton's matrices always are -- base plus sixty-four times the bone.
 * So every guest store below passes through one unsigned compare against a
 * window that is empty unless RECOMP_WATCH names one. A store that lands in
 * it calls an out-of-line hook, whose return address points into the very
 * recompiled function that did the storing; the hook records it and `atos`
 * turns it into a name offline.
 *
 * Off, it costs a load, a subtract and a branch that is never taken. */
/* Compiled in only when asked for (-DRECOMP_STORE_WATCH): even off it is a
 * compare and a branch on every guest store, and a shipped build has no
 * use for it. */
#ifdef RECOMP_STORE_WATCH
extern uint32_t g_recomp_watch_lo, g_recomp_watch_span;
extern uint32_t g_recomp_watch2_lo, g_recomp_watch2_span;
void recomp_watch_hit(uint32_t a, uint32_t n);
#define RECOMP_WATCH(a, n) do { \
    if (RECOMP_MMIO_UNLIKELY((uint32_t)(a) - g_recomp_watch_lo < g_recomp_watch_span) \
     || RECOMP_MMIO_UNLIKELY((uint32_t)(a) - g_recomp_watch2_lo < g_recomp_watch2_span)) \
        recomp_watch_hit((uint32_t)(a), (n)); } while (0)

/* Block copies. `rep movsd` lifts to memcpy on host pointers, which never
 * touches the store helpers above -- and a matrix upload is exactly a block
 * copy. Route the generated code's memcpy through the same window. */
static inline void *recomp_memcpy_watched(void *d, const void *s, size_t n) {
    if (RECOMP_MMIO_UNLIKELY(g_recomp_watch_span | g_recomp_watch2_span)) {
        uint32_t ga = (uint32_t)((const uint8_t *)d - (const uint8_t *)XBOX_PTR(0));
        uint32_t k;
        for (k = 0; k < (uint32_t)n; k += 4)
            if ((uint32_t)(ga + k) - g_recomp_watch_lo < g_recomp_watch_span
             || (uint32_t)(ga + k) - g_recomp_watch2_lo < g_recomp_watch2_span) {
                recomp_watch_hit(ga + k, (uint32_t)n); break;
            }
    }
    return memcpy(d, s, n);
}
#else
#define RECOMP_WATCH(a, n) ((void)0)
#endif

#ifdef RECOMP_FAST_MEM
static inline void recomp_w8(uint32_t a, uint8_t v) {
    volatile recomp_st8_t *p = RECOMP_HOST(volatile recomp_st8_t, a);
    RECOMP_WATCH(a, 1);
    if (RECOMP_IS_MMIO(a)) recomp_mmio_write_fast(a, v, 1); else *p = v;
}
static inline void recomp_w16(uint32_t a, uint16_t v) {
    volatile recomp_st16_t *p = RECOMP_HOST(volatile recomp_st16_t, a);
    RECOMP_WATCH(a, 2);
    if (RECOMP_IS_MMIO(a)) recomp_mmio_write_fast(a, v, 2); else *p = v;
}
static inline void recomp_w32(uint32_t a, uint32_t v) {
    volatile recomp_st32_t *p = RECOMP_HOST(volatile recomp_st32_t, a);
    RECOMP_WATCH(a, 4);
    if (RECOMP_IS_MMIO(a)) recomp_mmio_write_fast(a, v, 4); else *p = v;
}
static inline void recomp_wf(uint32_t a, float v) {
    uint32_t b; memcpy(&b, &v, 4);
    recomp_w32(a, b);
}
static inline void recomp_wd(uint32_t a, double v) {
    volatile recomp_st64_t *p = RECOMP_HOST(volatile recomp_st64_t, a);
    uint64_t b; memcpy(&b, &v, 8);
    RECOMP_WATCH(a, 8);
    if (RECOMP_IS_MMIO(a)) { recomp_mmio_write_fast(a, (uint32_t)b, 4); recomp_mmio_write_fast(a + 4, (uint32_t)(b >> 32), 4); }
    else *p = b;
}
static inline void recomp_w64(uint32_t a, uint64_t b) {
    volatile recomp_st64_t *p = RECOMP_HOST(volatile recomp_st64_t, a);
    RECOMP_WATCH(a, 8);
    if (RECOMP_IS_MMIO(a)) { recomp_mmio_write_fast(a, (uint32_t)b, 4); recomp_mmio_write_fast(a + 4, (uint32_t)(b >> 32), 4); }
    else *p = b;
}
#else
static inline void recomp_w8(uint32_t a, uint8_t v) {
    RECOMP_WATCH(a, 1);
    if (RECOMP_IS_MMIO(a)) recomp_mmio_write(a, v, 1); else *(volatile uint8_t *)XBOX_PTR(a) = v;
}
static inline void recomp_w16(uint32_t a, uint16_t v) {
    RECOMP_WATCH(a, 2);
    if (RECOMP_IS_MMIO(a)) recomp_mmio_write(a, v, 2); else *(volatile uint16_t *)XBOX_PTR(a) = v;
}
static inline void recomp_w32(uint32_t a, uint32_t v) {
    RECOMP_WATCH(a, 4);
    if (RECOMP_IS_MMIO(a)) recomp_mmio_write(a, v, 4); else *(volatile uint32_t *)XBOX_PTR(a) = v;
}
static inline void recomp_wf(uint32_t a, float v) {
    RECOMP_WATCH(a, 4);
    if (RECOMP_IS_MMIO(a)) { uint32_t b; memcpy(&b, &v, 4); recomp_mmio_write(a, b, 4); }
    else *(volatile float *)XBOX_PTR(a) = v;
}
static inline void recomp_wd(uint32_t a, double v) {
    RECOMP_WATCH(a, 8);
    if (RECOMP_IS_MMIO(a)) { uint64_t b; memcpy(&b, &v, 8); recomp_mmio_write(a, (uint32_t)b, 4); recomp_mmio_write(a + 4, (uint32_t)(b >> 32), 4); }
    else *(volatile double *)XBOX_PTR(a) = v;
}
static inline void recomp_w64(uint32_t a, uint64_t v) {
    RECOMP_WATCH(a, 8);
    if (RECOMP_IS_MMIO(a)) { recomp_mmio_write(a, (uint32_t)v, 4); recomp_mmio_write(a + 4, (uint32_t)(v >> 32), 4); }
    else *(volatile uint64_t *)XBOX_PTR(a) = v;
}
#endif /* RECOMP_FAST_MEM */

/** Read N bytes at a flat Xbox memory address (assignable for RAM only). */
#if defined(RECOMP_FAST_MEM) && (defined(RECOMP_PLAIN_LOADS) || defined(RECOMP_VALUE_LOADS))
#define MEM8(addr)   RECOMP_LD8(addr)
#define MEM16(addr)  RECOMP_LD16(addr)
#define MEM32(addr)  RECOMP_LD32(addr)
#else
#define MEM8(addr)   (*recomp_p8((uint32_t)(addr)))
#define MEM16(addr)  (*recomp_p16((uint32_t)(addr)))
#define MEM32(addr)  (*recomp_p32((uint32_t)(addr)))
#endif

/** Write N bytes: the form the lifter emits for every store. */
#define MEMW8(addr, v)   recomp_w8((uint32_t)(addr), (uint8_t)(v))
#define MEMW16(addr, v)  recomp_w16((uint32_t)(addr), (uint16_t)(v))
#define MEMW32(addr, v)  recomp_w32((uint32_t)(addr), (uint32_t)(v))
#define MEMWF(addr, v)   recomp_wf((uint32_t)(addr), (float)(v))
#define MEMWD(addr, v)   recomp_wd((uint32_t)(addr), (double)(v))
#define MEMW64(addr, v)  recomp_w64((uint32_t)(addr), (uint64_t)(v))

/** Signed memory reads. */
#if defined(RECOMP_FAST_MEM) && (defined(RECOMP_PLAIN_LOADS) || defined(RECOMP_VALUE_LOADS))
#define SMEM8(addr)  ((int8_t)RECOMP_LD8(addr))
#define SMEM16(addr) ((int16_t)RECOMP_LD16(addr))
#define SMEM32(addr) ((int32_t)RECOMP_LD32(addr))
#define SMEM64(addr) ((int64_t)RECOMP_LD64(addr))
#else
#define SMEM8(addr)  (*(volatile int8_t   *)recomp_p8((uint32_t)(addr)))
#define SMEM16(addr) (*(volatile int16_t  *)recomp_p16((uint32_t)(addr)))
#define SMEM32(addr) (*(volatile int32_t  *)recomp_p32((uint32_t)(addr)))
#define SMEM64(addr) (*(volatile int64_t  *)recomp_p64((uint32_t)(addr)))
#endif

/** Float/double memory access. */
#define MEMF(addr)   (*(volatile float    *)recomp_p32((uint32_t)(addr)))
#define MEMD(addr)   (*(volatile double   *)recomp_p64((uint32_t)(addr)))

/* ---- hazard trace (-DRECOMP_HAZARD_TRACE, generated code only) ----------
 *
 * Which guest words the draw phase and the rest of the pass share, for
 * draw_behind=2 (port/hazard_trace.c says what is recorded and how to read
 * it). Every guest load and store above gets a hook here, without touching
 * the accessors themselves: each macro the lifter emits is defined again
 * over a wrapper that calls the hook first and then the accessor unchanged.
 * Reads and stores have to be told apart, and recomp_p32 serves both
 * (MEM32 reads through it, RECOMP_STORE32 stores through it), so the hooks
 * go on the macros, not inside recomp_p32.
 *
 * The wrappers are always_inline so that the hook's return address lands
 * in the lifted function itself, which is how the tracer names who
 * touched a word; a wrapper left out of line would name itself. Each one
 * tests one thread-local first, so with the tracer idle the cost is a load
 * and a branch never taken. The hook is an ordinary call on that branch,
 * though, and the compiler has to keep guest state where a call could see
 * it around it, so a hazard build is slower than a normal one even idle:
 * never one to time.
 *
 * Wrappers are defined before the macros are replaced, so their bodies
 * still expand to the original accessors (RECOMP_STORE32 below is the
 * plain store, not a hooked MEM32 read). Device registers are filtered in
 * the hook, so the MMIO path is never recorded. */
#ifdef RECOMP_HAZARD_TRACE
#if !defined(__GNUC__)
#error "RECOMP_HAZARD_TRACE needs GCC or Clang (__builtin_return_address, always_inline)"
#endif
extern RECOMP_TLS int g_recomp_hz_phase;   /* 0: this thread records nothing */
void recomp_hz_rd(uint32_t a, uint32_t n);
void recomp_hz_wr(uint32_t a, uint32_t n);
/* A host pointer into guest memory (the lifter's memcpy/memset and the
 * locked operations take XBOX_PTR): how 0 read, 1 write, 2 read then write. */
void recomp_hz_host(const volatile void *p, size_t n, int how);
#define RECOMP_HZ_RD(a, n) do { if (RECOMP_MMIO_UNLIKELY(g_recomp_hz_phase)) \
    recomp_hz_rd((uint32_t)(a), (n)); } while (0)
#define RECOMP_HZ_WR(a, n) do { if (RECOMP_MMIO_UNLIKELY(g_recomp_hz_phase)) \
    recomp_hz_wr((uint32_t)(a), (n)); } while (0)
#define RECOMP_HZ_HOST(p, n, how) do { if (RECOMP_MMIO_UNLIKELY(g_recomp_hz_phase)) \
    recomp_hz_host((p), (n), (how)); } while (0)
/* XMM_MEM and the other helpers below that make several accesses are
 * always_inline in a hazard build, for the same reason. */
#define RECOMP_HZ_INLINE __forceinline

static __forceinline volatile uint8_t *recomp_hz_p8(uint32_t a)
{ RECOMP_HZ_RD(a, 1); return recomp_p8(a); }
static __forceinline volatile uint16_t *recomp_hz_p16(uint32_t a)
{ RECOMP_HZ_RD(a, 2); return recomp_p16(a); }
static __forceinline volatile uint32_t *recomp_hz_p32(uint32_t a)
{ RECOMP_HZ_RD(a, 4); return recomp_p32(a); }
static __forceinline volatile uint64_t *recomp_hz_p64(uint32_t a)
{ RECOMP_HZ_RD(a, 8); return recomp_p64(a); }
#if defined(RECOMP_FAST_MEM) && (defined(RECOMP_PLAIN_LOADS) || defined(RECOMP_VALUE_LOADS))
static __forceinline uint8_t recomp_hz_ld8(uint32_t a)
{ RECOMP_HZ_RD(a, 1); return recomp_ld8(a); }
static __forceinline uint16_t recomp_hz_ld16(uint32_t a)
{ RECOMP_HZ_RD(a, 2); return recomp_ld16(a); }
static __forceinline uint32_t recomp_hz_ld32(uint32_t a)
{ RECOMP_HZ_RD(a, 4); return recomp_ld32(a); }
static __forceinline uint64_t recomp_hz_ld64(uint32_t a)
{ RECOMP_HZ_RD(a, 8); return recomp_ld64(a); }
#endif
static __forceinline void recomp_hz_w8(uint32_t a, uint8_t v)
{ RECOMP_HZ_WR(a, 1); recomp_w8(a, v); }
static __forceinline void recomp_hz_w16(uint32_t a, uint16_t v)
{ RECOMP_HZ_WR(a, 2); recomp_w16(a, v); }
static __forceinline void recomp_hz_w32(uint32_t a, uint32_t v)
{ RECOMP_HZ_WR(a, 4); recomp_w32(a, v); }
static __forceinline void recomp_hz_wf(uint32_t a, float v)
{ RECOMP_HZ_WR(a, 4); recomp_wf(a, v); }
static __forceinline void recomp_hz_wd(uint32_t a, double v)
{ RECOMP_HZ_WR(a, 8); recomp_wd(a, v); }
static __forceinline void recomp_hz_w64(uint32_t a, uint64_t v)
{ RECOMP_HZ_WR(a, 8); recomp_w64(a, v); }
/* PUSH32 and the XMM stores go through RECOMP_STORE32, which in the plain
 * spelling is `MEM32(a) = v`: it is a store, and must not be recorded as
 * the read the hooked MEM32 below would make it. */
static __forceinline uint32_t recomp_hz_store32(uint32_t a, uint32_t v)
{ RECOMP_HZ_WR(a, 4); return (uint32_t)(RECOMP_STORE32(a, v)); }
/* lock xadd / lock cmpxchg: a read and a write of the same word. The
 * lifter passes XBOX_PTR, an integer, and so do these. */
static __forceinline uint32_t recomp_hz_atomic_add32(uintptr_t p, uint32_t v)
{ RECOMP_HZ_HOST((const void *)p, 4, 2); return RECOMP_ATOMIC_ADD32(p, v); }
static __forceinline uint32_t recomp_hz_atomic_cas32(uintptr_t p, uint32_t cmp, uint32_t val)
{ RECOMP_HZ_HOST((const void *)p, 4, 2); return RECOMP_ATOMIC_CAS32(p, cmp, val); }
/* rep movs / rep stos lift to memcpy/memset on XBOX_PTR (see the macros at
 * the end of this file); a host pointer outside guest memory is ignored by
 * the hook. With RECOMP_STORE_WATCH as well, its window still sees the copy. */
static __forceinline void *recomp_hz_memcpy(void *d, const void *s, size_t n)
{
    RECOMP_HZ_HOST(s, n, 0); RECOMP_HZ_HOST(d, n, 1);
#ifdef RECOMP_STORE_WATCH
    return recomp_memcpy_watched(d, s, n);
#else
    return memcpy(d, s, n);
#endif
}
static __forceinline void *recomp_hz_memmove(void *d, const void *s, size_t n)
{ RECOMP_HZ_HOST(s, n, 0); RECOMP_HZ_HOST(d, n, 1); return memmove(d, s, n); }
static __forceinline void *recomp_hz_memset(void *d, int c, size_t n)
{ RECOMP_HZ_HOST(d, n, 1); return memset(d, c, n); }

#undef MEM8
#undef MEM16
#undef MEM32
#undef SMEM8
#undef SMEM16
#undef SMEM32
#undef SMEM64
#if defined(RECOMP_FAST_MEM) && (defined(RECOMP_PLAIN_LOADS) || defined(RECOMP_VALUE_LOADS))
#define MEM8(addr)   recomp_hz_ld8((uint32_t)(addr))
#define MEM16(addr)  recomp_hz_ld16((uint32_t)(addr))
#define MEM32(addr)  recomp_hz_ld32((uint32_t)(addr))
#define SMEM8(addr)  ((int8_t)recomp_hz_ld8((uint32_t)(addr)))
#define SMEM16(addr) ((int16_t)recomp_hz_ld16((uint32_t)(addr)))
#define SMEM32(addr) ((int32_t)recomp_hz_ld32((uint32_t)(addr)))
#define SMEM64(addr) ((int64_t)recomp_hz_ld64((uint32_t)(addr)))
#else
#define MEM8(addr)   (*recomp_hz_p8((uint32_t)(addr)))
#define MEM16(addr)  (*recomp_hz_p16((uint32_t)(addr)))
#define MEM32(addr)  (*recomp_hz_p32((uint32_t)(addr)))
#define SMEM8(addr)  (*(volatile int8_t   *)recomp_hz_p8((uint32_t)(addr)))
#define SMEM16(addr) (*(volatile int16_t  *)recomp_hz_p16((uint32_t)(addr)))
#define SMEM32(addr) (*(volatile int32_t  *)recomp_hz_p32((uint32_t)(addr)))
#define SMEM64(addr) (*(volatile int64_t  *)recomp_hz_p64((uint32_t)(addr)))
#endif
#undef MEMF
#undef MEMD
#define MEMF(addr)   (*(volatile float    *)recomp_hz_p32((uint32_t)(addr)))
#define MEMD(addr)   (*(volatile double   *)recomp_hz_p64((uint32_t)(addr)))
#undef MEMW8
#undef MEMW16
#undef MEMW32
#undef MEMWF
#undef MEMWD
#undef MEMW64
#define MEMW8(addr, v)   recomp_hz_w8((uint32_t)(addr), (uint8_t)(v))
#define MEMW16(addr, v)  recomp_hz_w16((uint32_t)(addr), (uint16_t)(v))
#define MEMW32(addr, v)  recomp_hz_w32((uint32_t)(addr), (uint32_t)(v))
#define MEMWF(addr, v)   recomp_hz_wf((uint32_t)(addr), (float)(v))
#define MEMWD(addr, v)   recomp_hz_wd((uint32_t)(addr), (double)(v))
#define MEMW64(addr, v)  recomp_hz_w64((uint32_t)(addr), (uint64_t)(v))
#undef RECOMP_STORE32
#define RECOMP_STORE32(a, v) recomp_hz_store32((uint32_t)(a), (uint32_t)(v))
#undef RECOMP_ATOMIC_ADD32
#undef RECOMP_ATOMIC_CAS32
#define RECOMP_ATOMIC_ADD32(p, v) recomp_hz_atomic_add32((uintptr_t)(p), (uint32_t)(v))
#define RECOMP_ATOMIC_CAS32(p, cmp, val) \
    recomp_hz_atomic_cas32((uintptr_t)(p), (uint32_t)(cmp), (uint32_t)(val))
#else
/* The same text as before the tracer existed: `static inline`. */
#define RECOMP_HZ_INLINE inline
#endif /* RECOMP_HAZARD_TRACE */

/* ================================================================
 * SSE / XMM register state
 *
 * XMM is 128 bits of architectural state, not a scalar float. Modelling
 * it as a `float` made movaps/movups transfer 4 of 16 bytes and silently
 * drop the upper three lanes, and left the packed arithmetic with no
 * representation at all.
 *
 * The registers are global for the same reason the volatile GPRs are:
 * one guest routine can lift to several C functions, so a value produced
 * in one body and read in the next has to outlive the body that wrote it.
 * A function-local declaration would also shadow these, and the local
 * starts zeroed -- a returned float would silently read as 0.0.
 *
 * The helpers are lane-wise C rather than host intrinsics: the guest
 * semantics stay explicit (MINPS returning src on unordered, CMPNEQPS
 * being the unordered form) and the header stays portable.
 * ================================================================ */

#ifndef RECOMP_XMM_DEFINED
#define RECOMP_XMM_DEFINED
/* RECOMP_XMM_VECTOR: with GCC or Clang the union also holds the four
 * lanes as one vector (skeammer's form, from his
 * xbox_memory_layout.h), so an SSE value stays in one SIMD register
 * instead of being lane-wise bit-inserted, and the packed helpers
 * below become single vector ops. Both definitions of the union agree
 * on size 16 and alignment 16. -DRECOMP_XMM_NO_VECTOR gives the plain
 * union. */
#if (defined(__GNUC__) || defined(__clang__)) && !defined(RECOMP_XMM_NO_VECTOR)
#define RECOMP_XMM_VECTOR 1
typedef float recomp_v4sf __attribute__((vector_size(16)));
typedef uint32_t recomp_v4su __attribute__((vector_size(16)));
typedef int32_t recomp_v4si __attribute__((vector_size(16)));
#else
#define RECOMP_XMM_VECTOR 0
#endif
typedef union RecompXmm {
    float    f[4];
    double   d[2];
    uint32_t u[4];
    int32_t  i[4];
    uint64_t q[2];
#if RECOMP_XMM_VECTOR
    recomp_v4sf vf;
    recomp_v4su vu;
#endif
} RecompXmm;
#endif

#if !defined(RECOMP_REGS_BLOCK)
extern RECOMP_TLS RecompXmm g_xmm0, g_xmm1, g_xmm2, g_xmm3;
extern RECOMP_TLS RecompXmm g_xmm4, g_xmm5, g_xmm6, g_xmm7;
#endif

/* -- construction -- */

static inline RecompXmm XMM_ZERO(void) {
    RecompXmm r; r.q[0] = 0; r.q[1] = 0; return r;
}

/** movss from memory: lane 0 set, upper lanes zeroed. */
static inline RecompXmm XMM_SCALAR(float v) {
    RecompXmm r = XMM_ZERO(); r.f[0] = v; return r;
}

/** movsd from memory: low double set, high double zeroed. */
static inline RecompXmm XMM_SCALAR_DOUBLE(double v) {
    RecompXmm r = XMM_ZERO(); r.d[0] = v; return r;
}

/** movd: 32 raw bits into lane 0, upper lanes zeroed. */
static inline RecompXmm XMM_SCALAR_BITS(uint32_t bits) {
    RecompXmm r = XMM_ZERO(); r.u[0] = bits; return r;
}

/* -- guest memory --
 * Addresses are guest VAs, so they go through MEM32 like every other
 * access. Done lane-wise, which is also unaligned-safe for movups. */

static RECOMP_HZ_INLINE RecompXmm XMM_MEM(uint32_t addr) {
    RecompXmm r;
    r.u[0] = MEM32(addr);      r.u[1] = MEM32(addr + 4);
    r.u[2] = MEM32(addr + 8);  r.u[3] = MEM32(addr + 12);
    return r;
}

static RECOMP_HZ_INLINE void XMM_STORE(uint32_t addr, RecompXmm v) {
    RECOMP_WATCH(addr, 16);
    RECOMP_STORE32(addr, v.u[0]);     RECOMP_STORE32(addr + 4, v.u[1]);
    RECOMP_STORE32(addr + 8, v.u[2]); RECOMP_STORE32(addr + 12, v.u[3]);
}

/* movlps/movhps move 8 bytes into or out of one half, leaving the
 * other half alone. */
#define XMM_LOAD_LOW(dst, addr)   recomp_xmm_load_half(&(dst), (addr), 0)
#define XMM_LOAD_HIGH(dst, addr)  recomp_xmm_load_half(&(dst), (addr), 1)
#define XMM_STORE_LOW(addr, src)  recomp_xmm_store_half((addr), (src), 0)
#define XMM_STORE_HIGH(addr, src) recomp_xmm_store_half((addr), (src), 1)

static RECOMP_HZ_INLINE void recomp_xmm_load_half(RecompXmm *dst, uint32_t addr,
                                        int high) {
    dst->u[high * 2]     = MEM32(addr);
    dst->u[high * 2 + 1] = MEM32(addr + 4);
}

static RECOMP_HZ_INLINE void recomp_xmm_store_half(uint32_t addr, RecompXmm src,
                                         int high) {
    RECOMP_WATCH(addr, 8);
    RECOMP_STORE32(addr, src.u[high * 2]);
    RECOMP_STORE32(addr + 4, src.u[high * 2 + 1]);
}

/** movlhps: dst high = src low. */
static inline RecompXmm XMM_MOVE_LOW_TO_HIGH(RecompXmm a, RecompXmm b) {
    RecompXmm r; r.q[0] = a.q[0]; r.q[1] = b.q[0]; return r;
}

/** movhlps: dst low = src high. */
static inline RecompXmm XMM_MOVE_HIGH_TO_LOW(RecompXmm a, RecompXmm b) {
    RecompXmm r; r.q[0] = b.q[1]; r.q[1] = a.q[1]; return r;
}

/* -- packed arithmetic -- */

#define RECOMP_XMM_LANEWISE(name, expr)                                   \
    static inline RecompXmm name(RecompXmm a, RecompXmm b) {              \
        RecompXmm r; int i;                                               \
        for (i = 0; i < 4; ++i) { (void)a; (void)b; r.f[i] = (expr); }    \
        return r;                                                         \
    }

/* With RECOMP_XMM_VECTOR the packed helpers are one vector op each
 * (skeammer's form); the lane-wise definitions below them are the same
 * semantics spelt out per lane, and are what a build without the
 * vector union gets. Exactly one definition of each helper exists in
 * either mode. The bit-exact equivalence of the two forms is what
 * regen/xmm_vector/ (skeammer's) checks. */
#if RECOMP_XMM_VECTOR
static inline RecompXmm XMM_ADD(RecompXmm a, RecompXmm b) { RecompXmm r; r.vf = a.vf + b.vf; return r; }
static inline RecompXmm XMM_SUB(RecompXmm a, RecompXmm b) { RecompXmm r; r.vf = a.vf - b.vf; return r; }
static inline RecompXmm XMM_MUL(RecompXmm a, RecompXmm b) { RecompXmm r; r.vf = a.vf * b.vf; return r; }
static inline RecompXmm XMM_DIV(RecompXmm a, RecompXmm b) { RecompXmm r; r.vf = a.vf / b.vf; return r; }
/* MINPS/MAXPS return the second operand when the lanes are unordered or
 * equal -- that is the hardware's tie-break, not a C fmin/fmax. The
 * mask select keeps the same tie-break bit-for-bit: the mask is all-ones
 * exactly when the lane-wise form picks a, and the select copies the
 * chosen operand's bits unchanged. */
static inline RecompXmm XMM_MIN(RecompXmm a, RecompXmm b) { RecompXmm r; recomp_v4su m = (recomp_v4su)(a.vf < b.vf); r.vu = (a.vu & m) | (b.vu & ~m); return r; }
static inline RecompXmm XMM_MAX(RecompXmm a, RecompXmm b) { RecompXmm r; recomp_v4su m = (recomp_v4su)(a.vf > b.vf); r.vu = (a.vu & m) | (b.vu & ~m); return r; }
#else
RECOMP_XMM_LANEWISE(XMM_ADD, a.f[i] + b.f[i])
RECOMP_XMM_LANEWISE(XMM_SUB, a.f[i] - b.f[i])
RECOMP_XMM_LANEWISE(XMM_MUL, a.f[i] * b.f[i])
RECOMP_XMM_LANEWISE(XMM_DIV, a.f[i] / b.f[i])
/* MINPS/MAXPS return the second operand when the lanes are unordered or
 * equal -- that is the hardware's tie-break, not a C fmin/fmax. */
RECOMP_XMM_LANEWISE(XMM_MIN, (a.f[i] < b.f[i]) ? a.f[i] : b.f[i])
RECOMP_XMM_LANEWISE(XMM_MAX, (a.f[i] > b.f[i]) ? a.f[i] : b.f[i])
#endif

#define RECOMP_XMM_BITWISE(name, expr)                                    \
    static inline RecompXmm name(RecompXmm a, RecompXmm b) {              \
        RecompXmm r; int i;                                               \
        for (i = 0; i < 4; ++i) { (void)a; (void)b; r.u[i] = (expr); }    \
        return r;                                                         \
    }

#if RECOMP_XMM_VECTOR
static inline RecompXmm XMM_AND(RecompXmm a, RecompXmm b) { RecompXmm r; r.vu = a.vu & b.vu; return r; }
static inline RecompXmm XMM_OR(RecompXmm a, RecompXmm b) { RecompXmm r; r.vu = a.vu | b.vu; return r; }
static inline RecompXmm XMM_XOR(RecompXmm a, RecompXmm b) { RecompXmm r; r.vu = a.vu ^ b.vu; return r; }
/* ANDNPS is ~dst & src, not dst & ~src. */
static inline RecompXmm XMM_ANDN(RecompXmm a, RecompXmm b) { RecompXmm r; r.vu = (~a.vu) & b.vu; return r; }

/* Compares produce an all-ones or all-zero mask per lane. EQ/LT/LE are
 * the ordered forms (false when either lane is NaN); NEQ is the
 * unordered form, so it is true when a lane is NaN. A vector compare
 * yields exactly that mask per lane, cast to the unsigned view. */
static inline RecompXmm XMM_CMP_EQ(RecompXmm a, RecompXmm b) { RecompXmm r; r.vu = (recomp_v4su)(a.vf == b.vf); return r; }
static inline RecompXmm XMM_CMP_LT(RecompXmm a, RecompXmm b) { RecompXmm r; r.vu = (recomp_v4su)(a.vf < b.vf); return r; }
static inline RecompXmm XMM_CMP_LE(RecompXmm a, RecompXmm b) { RecompXmm r; r.vu = (recomp_v4su)(a.vf <= b.vf); return r; }
static inline RecompXmm XMM_CMP_NEQ(RecompXmm a, RecompXmm b) { RecompXmm r; r.vu = (recomp_v4su)(a.vf != b.vf); return r; }
#else
RECOMP_XMM_BITWISE(XMM_AND,  a.u[i] & b.u[i])
RECOMP_XMM_BITWISE(XMM_OR,   a.u[i] | b.u[i])
RECOMP_XMM_BITWISE(XMM_XOR,  a.u[i] ^ b.u[i])
/* ANDNPS is ~dst & src, not dst & ~src. */
RECOMP_XMM_BITWISE(XMM_ANDN, (~a.u[i]) & b.u[i])

/* Compares produce an all-ones or all-zero mask per lane. EQ/LT/LE are
 * the ordered forms (false when either lane is NaN); NEQ is the
 * unordered form, so it is true when a lane is NaN. */
RECOMP_XMM_BITWISE(XMM_CMP_EQ,  (a.f[i] == b.f[i]) ? 0xFFFFFFFFu : 0u)
RECOMP_XMM_BITWISE(XMM_CMP_LT,  (a.f[i] <  b.f[i]) ? 0xFFFFFFFFu : 0u)
RECOMP_XMM_BITWISE(XMM_CMP_LE,  (a.f[i] <= b.f[i]) ? 0xFFFFFFFFu : 0u)
RECOMP_XMM_BITWISE(XMM_CMP_NEQ, (a.f[i] == b.f[i]) ? 0u : 0xFFFFFFFFu)
#endif

/* The full SSE compare predicate set, by CMPPS/CMPSS immediate:
 * 0 EQ, 1 LT, 2 LE, 3 UNORD, 4 NEQ, 5 NLT, 6 NLE, 7 ORD. The N forms are
 * the negations, so they are true when either side is NaN. */
static inline int recomp_cmp_pred(float a, float b, int p) {
    switch (p & 7) {
    case 0:  return a == b;
    case 1:  return a < b;
    case 2:  return a <= b;
    case 3:  return a != a || b != b;
    case 4:  return !(a == b);
    case 5:  return !(a < b);
    case 6:  return !(a <= b);
    default: return !(a != a || b != b);
    }
}
static inline RecompXmm XMM_CMP_PRED(RecompXmm a, RecompXmm b, int p) {
    RecompXmm r; int i;
    for (i = 0; i < 4; ++i)
        r.u[i] = recomp_cmp_pred(a.f[i], b.f[i], p) ? 0xFFFFFFFFu : 0u;
    return r;
}
/* Packed unary ops; the first argument is unused, as for the binary forms. */
RECOMP_XMM_LANEWISE(XMM_SQRT,  sqrtf(b.f[i]))
/* These instructions deliberately approximate and treat denormals as zero.
 * Exact division changes Newton refinement and zero-mask idioms. */
static inline float recomp_rcpss(float x) {
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
    return _mm_cvtss_f32(_mm_rcp_ss(_mm_set_ss(x)));
#else
    return 1.0f / (fpclassify(x) == FP_SUBNORMAL ? copysignf(0.0f, x) : x);
#endif
}
static inline float recomp_rsqrtss(float x) {
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
    return _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(x)));
#else
    return 1.0f / sqrtf(fpclassify(x) == FP_SUBNORMAL ? copysignf(0.0f, x) : x);
#endif
}
RECOMP_XMM_LANEWISE(XMM_RSQRT, recomp_rsqrtss(b.f[i]))
RECOMP_XMM_LANEWISE(XMM_RCP, recomp_rcpss(b.f[i]))

/** movmskps: the four lane sign bits, packed into the low nibble. */
static inline uint32_t XMM_MOVEMASK(RecompXmm a) {
    return ((a.u[0] >> 31) & 1u) | (((a.u[1] >> 31) & 1u) << 1)
         | (((a.u[2] >> 31) & 1u) << 2) | (((a.u[3] >> 31) & 1u) << 3);
}

#if RECOMP_XMM_VECTOR
/** shufps: lanes 0-1 selected out of `a`, lanes 2-3 out of `b`. The
 * index vector is built from the immediate at run time -- b's lanes
 * offset by 4 in the joined vector -- so a runtime immediate works
 * exactly as a constant one does. */
#if defined(__clang__)
/* Clang has no __builtin_shuffle (GCC's, which takes a run-time index
 * vector): shufps picks its lanes one by one, and the unpacks, whose
 * lanes are fixed, use Clang's __builtin_shufflevector. Same results. */
static inline RecompXmm XMM_SHUFFLE(RecompXmm a, RecompXmm b, uint32_t imm) {
    RecompXmm r;
    r.u[0] = a.u[(imm >> 0) & 3u];
    r.u[1] = a.u[(imm >> 2) & 3u];
    r.u[2] = b.u[(imm >> 4) & 3u];
    r.u[3] = b.u[(imm >> 6) & 3u];
    return r;
}

/** unpcklps / unpckhps: interleave the low or high halves. */
static inline RecompXmm XMM_UNPACK_LOW(RecompXmm a, RecompXmm b) {
    RecompXmm r;
    r.vu = __builtin_shufflevector(a.vu, b.vu, 0, 4, 1, 5);
    return r;
}

static inline RecompXmm XMM_UNPACK_HIGH(RecompXmm a, RecompXmm b) {
    RecompXmm r;
    r.vu = __builtin_shufflevector(a.vu, b.vu, 2, 6, 3, 7);
    return r;
}
#else
static inline RecompXmm XMM_SHUFFLE(RecompXmm a, RecompXmm b, uint32_t imm) {
    RecompXmm r;
    recomp_v4su idx = { (imm >> 0) & 3u, (imm >> 2) & 3u,
                        4u + ((imm >> 4) & 3u), 4u + ((imm >> 6) & 3u) };
    r.vu = __builtin_shuffle(a.vu, b.vu, idx);
    return r;
}

/** unpcklps / unpckhps: interleave the low or high halves. */
static inline RecompXmm XMM_UNPACK_LOW(RecompXmm a, RecompXmm b) {
    RecompXmm r;
    r.vu = __builtin_shuffle(a.vu, b.vu, (recomp_v4su){ 0, 4, 1, 5 });
    return r;
}

static inline RecompXmm XMM_UNPACK_HIGH(RecompXmm a, RecompXmm b) {
    RecompXmm r;
    r.vu = __builtin_shuffle(a.vu, b.vu, (recomp_v4su){ 2, 6, 3, 7 });
    return r;
}
#endif /* __clang__ */
#else
/** shufps: lanes 0-1 selected out of `a`, lanes 2-3 out of `b`. */
static inline RecompXmm XMM_SHUFFLE(RecompXmm a, RecompXmm b, uint32_t imm) {
    RecompXmm r;
    r.u[0] = a.u[(imm >> 0) & 3u]; r.u[1] = a.u[(imm >> 2) & 3u];
    r.u[2] = b.u[(imm >> 4) & 3u]; r.u[3] = b.u[(imm >> 6) & 3u];
    return r;
}

/** unpcklps / unpckhps: interleave the low or high halves. */
static inline RecompXmm XMM_UNPACK_LOW(RecompXmm a, RecompXmm b) {
    RecompXmm r;
    r.u[0] = a.u[0]; r.u[1] = b.u[0]; r.u[2] = a.u[1]; r.u[3] = b.u[1];
    return r;
}

static inline RecompXmm XMM_UNPACK_HIGH(RecompXmm a, RecompXmm b) {
    RecompXmm r;
    r.u[0] = a.u[2]; r.u[1] = b.u[2]; r.u[2] = a.u[3]; r.u[3] = b.u[3];
    return r;
}
#endif

/* ================================================================
 * Flag computation helpers
 *
 * These macros compute x86 flags for conditional branches.
 * Used by the lifter's pattern-matching output:
 *   cmp a, b; jcc target  ->  if (COND(a, b)) goto target;
 * ================================================================ */

/* Unsigned comparison conditions (from CMP a, b -> a - b) */
#define CMP_EQ(a, b)  ((uint32_t)(a) == (uint32_t)(b))
#define CMP_NE(a, b)  ((uint32_t)(a) != (uint32_t)(b))
#define CMP_B(a, b)   ((uint32_t)(a) <  (uint32_t)(b))   /* below (CF=1) */
#define CMP_AE(a, b)  ((uint32_t)(a) >= (uint32_t)(b))   /* above or equal */
#define CMP_BE(a, b)  ((uint32_t)(a) <= (uint32_t)(b))   /* below or equal */
#define CMP_A(a, b)   ((uint32_t)(a) >  (uint32_t)(b))   /* above */

/* Signed comparison conditions */
/* x86 evaluates the signed conditions at the operand width, not at 32 bits.
   The generated code passes LO8/HI8/LO16 sub-register reads straight in, and
   those zero-extend, so recover the width and sign-extend before comparing. */
#define RECOMP_FLAG_WIDTH(a, b) (sizeof(a) < sizeof(b) ? sizeof(a) : sizeof(b))
#define RECOMP_SIGNED(value, width) \
    ((width) == 1u ? (int32_t)(int8_t)(uint8_t)(uint32_t)(value) \
     : (width) == 2u ? (int32_t)(int16_t)(uint16_t)(uint32_t)(value) \
     : (int32_t)(uint32_t)(value))
#define CMP_L(a, b)   (RECOMP_SIGNED(a, RECOMP_FLAG_WIDTH(a, b)) <  \
                       RECOMP_SIGNED(b, RECOMP_FLAG_WIDTH(a, b)))  /* less */
#define CMP_GE(a, b)  (RECOMP_SIGNED(a, RECOMP_FLAG_WIDTH(a, b)) >= \
                       RECOMP_SIGNED(b, RECOMP_FLAG_WIDTH(a, b)))  /* >= */
#define CMP_LE(a, b)  (RECOMP_SIGNED(a, RECOMP_FLAG_WIDTH(a, b)) <= \
                       RECOMP_SIGNED(b, RECOMP_FLAG_WIDTH(a, b)))  /* <= */
#define CMP_G(a, b)   (RECOMP_SIGNED(a, RECOMP_FLAG_WIDTH(a, b)) >  \
                       RECOMP_SIGNED(b, RECOMP_FLAG_WIDTH(a, b)))  /* > */

/* TEST-based conditions (AND without storing result) */
#define TEST_Z(a, b)  (((uint32_t)(a) & (uint32_t)(b)) == 0)  /* ZF=1 */
#define TEST_NZ(a, b) (((uint32_t)(a) & (uint32_t)(b)) != 0)  /* ZF=0 */
#define TEST_S(a, b)  (RECOMP_SIGNED((uint32_t)(a) & (uint32_t)(b), \
                                     RECOMP_FLAG_WIDTH(a, b)) < 0)  /* SF=1 */

/* ================================================================
 * Arithmetic with carry/overflow detection
 * ================================================================ */

/** Add with carry flag. Returns result, sets *cf. */
static inline uint32_t ADD32_CF(uint32_t a, uint32_t b, int *cf) {
    uint32_t r = a + b;
    *cf = (r < a);
    return r;
}

/** Sub with carry (borrow) flag. Returns result, sets *cf. */
static inline uint32_t SUB32_CF(uint32_t a, uint32_t b, int *cf) {
    *cf = (a < b);
    return a - b;
}

/* ================================================================
 * Rotation / shift helpers
 * ================================================================ */

/* x86 masks the rotate count to 5 bits, and THEN the rotate is modulo the
 * operand's own width -- so `rol al, 16` is a rotate by zero and `rol ax, 31`
 * is a rotate by 15. A narrow rotate performed at 32 bits is not a rotate at
 * all: the bits that should wrap around at bit 7 or 15 land above the operand
 * and are discarded by the store, which turns `ror al, 2` on 0x01 into 0x00
 * where x86 gives 0x40.
 *
 * The zero case is separated out because `val >> (32 - 0)` is a shift of a
 * uint32_t by 32, which is undefined behaviour -- it happened to survive
 * because x86 masks shift counts to 5 bits and gives back `val`, but the
 * compiler is under no obligation to agree, least of all at -O2. */
static inline uint32_t ROL32(uint32_t val, int n) {
    n &= 31;
    return n ? ((val << n) | (val >> (32 - n))) : val;
}

static inline uint32_t ROR32(uint32_t val, int n) {
    n &= 31;
    return n ? ((val >> n) | (val << (32 - n))) : val;
}

/* rcl/rcr: rotate through the carry flag.
 *
 * The carry is a bit sitting one place above the operand's top bit, so the
 * rotation is over width+1 bits. That is also why a count is reduced modulo
 * width+1 for the 8- and 16-bit forms rather than modulo the width: a byte
 * rotates through nine positions, not eight. The 32-bit form takes the count
 * masked to five bits and no further, which is already inside 33.
 *
 * `cf` carries in and out.
 */
static inline uint32_t RC_ROT(uint32_t val, unsigned n, int *cf,
                              unsigned width, int left) {
    unsigned mod = width + 1u;
    uint64_t mask = (width >= 32u) ? 0xFFFFFFFFull
                                   : ((((uint64_t)1 << width) - 1u));
    uint64_t x = (((uint64_t)(*cf & 1)) << width) | ((uint64_t)val & mask);

    n &= 31u;
    if (width < 32u)
        n %= mod;
    if (n) {
        uint64_t full = (((uint64_t)1 << mod) - 1u);
        x = left ? ((x << n) | (x >> (mod - n)))
                 : ((x >> n) | (x << (mod - n)));
        x &= full;
    }
    *cf = (int)((x >> width) & 1);
    return (uint32_t)(x & mask);
}

static inline uint8_t ROL8(uint8_t val, int n) {
    n = (n & 31) % 8;
    return n ? (uint8_t)((val << n) | (val >> (8 - n))) : val;
}

static inline uint8_t ROR8(uint8_t val, int n) {
    n = (n & 31) % 8;
    return n ? (uint8_t)((val >> n) | (val << (8 - n))) : val;
}

static inline uint16_t ROL16(uint16_t val, int n) {
    n = (n & 31) % 16;
    return n ? (uint16_t)((val << n) | (val >> (16 - n))) : val;
}

static inline uint16_t ROR16(uint16_t val, int n) {
    n = (n & 31) % 16;
    return n ? (uint16_t)((val >> n) | (val << (16 - n))) : val;
}

/* ================================================================
 * Sign/zero extension
 * ================================================================ */

#define ZX8(v)   ((uint32_t)(uint8_t)(v))
#define ZX16(v)  ((uint32_t)(uint16_t)(v))
#define SX8(v)   ((uint32_t)(int32_t)(int8_t)(v))
#define SX16(v)  ((uint32_t)(int32_t)(int16_t)(v))

/* ================================================================
 * Byte/word register access
 *
 * These macros extract or set partial registers, matching x86
 * behavior where writing AL doesn't affect bits 8-31 of EAX.
 * ================================================================ */

/** Extract low byte (al, bl, cl, dl). */
#define LO8(r)  ((uint8_t)((r) & 0xFF))
/** Extract high byte of low word (ah, bh, ch, dh). */
#define HI8(r)  ((uint8_t)(((r) >> 8) & 0xFF))
/** Extract low word (ax, bx, cx, dx). */
#define LO16(r) ((uint16_t)((r) & 0xFFFF))

/** Set low byte, preserving upper 24 bits. */
#define SET_LO8(r, v)  ((r) = ((r) & 0xFFFFFF00u) | ((uint32_t)(uint8_t)(v)))
/** Set high byte of low word, preserving other bits. */
#define SET_HI8(r, v)  ((r) = ((r) & 0xFFFF00FFu) | (((uint32_t)(uint8_t)(v)) << 8))
/** Set low word, preserving upper 16 bits. */
#define SET_LO16(r, v) ((r) = ((r) & 0xFFFF0000u) | ((uint32_t)(uint16_t)(v)))

/* ================================================================
 * Stack simulation
 *
 * For push/pop heavy prologues in the generated code.
 * ================================================================ */

/**
 * Push a 32-bit value onto the simulated stack.
 * Evaluates val BEFORE decrementing sp, matching x86 semantics
 * where push [esp+N] reads the operand before adjusting ESP.
 */
#define PUSH32(sp, val) do { \
    uint32_t _pv = (uint32_t)(val); \
    (sp) -= 4; \
    RECOMP_STORE32(sp, _pv); \
} while(0)

/**
 * x86 parity flag: 1 when the low byte of the result has an EVEN number of set
 * bits (that is what PF means). Used by the x87 float-compare idiom
 * `fnstsw ax; test ah, mask; jp/jnp`, which is how all pre-SSE code branches on
 * a float comparison. Without a real parity here the branch was hardcoded and
 * every such comparison went one fixed direction.
 */
static inline int recomp_parity8(uint32_t x) {
    x &= 0xFFu; x ^= x >> 4; x ^= x >> 2; x ^= x >> 1;
    return (int)(~x & 1u);   /* 1 = even parity (PF set) */
}
#define RECOMP_PARITY8(x) recomp_parity8((uint32_t)(x))

/**
 * Pop a 32-bit value from the simulated stack.
 * Writes dst AFTER incrementing sp: for `pop esp` (dst == sp) x86 leaves ESP
 * equal to the popped value, not popped value + 4 (Intel SDM, POP). The old
 * read-then-increment order left every lifted `pop esp` 4 bytes high, so the
 * round-to-int idiom `push esp; push eax; ...; pop eax; pop esp` drifted the
 * stack and later pops read the wrong slots.
 */
#define POP32(sp, dst) do { \
    uint32_t _pv = MEM32(sp); \
    (sp) += 4; \
    (dst) = _pv; \
} while(0)

/* ================================================================
 * Byte swap (for endian conversion if needed)
 *
 * Xbox is little-endian like x86, so these are rarely needed,
 * but some games use bswap for network byte order or data parsing.
 * ================================================================ */

static inline uint32_t BSWAP32(uint32_t v) {
    return ((v >> 24) & 0xFF) | ((v >> 8) & 0xFF00) |
           ((v << 8) & 0xFF0000) | ((v << 24) & 0xFF000000u);
}

static inline uint16_t BSWAP16(uint16_t v) {
    return (uint16_t)((v >> 8) | (v << 8));
}

/* ================================================================
 * Indirect call dispatch
 *
 * The dispatch system resolves Xbox virtual addresses to native
 * function pointers at runtime. Three lookup sources are checked:
 *   1. Manual overrides (hand-written reimplementations)
 *   2. Generated dispatch table (auto-recompiled functions)
 *   3. Kernel thunk bridge (Xbox kernel function replacements)
 * ================================================================ */

/**
 * Generic function pointer type for all recompiled functions.
 * All translated functions are void(void) - arguments and return
 * values are passed through global registers and the simulated stack.
 */
#ifndef RECOMP_DISPATCH_H  /* avoid conflict with recomp_dispatch.h */
typedef void (*recomp_func_t)(void);

/**
 * Look up a recompiled function by its Xbox VA.
 * Returns NULL if the VA is not in the generated dispatch table.
 */
recomp_func_t recomp_lookup(uint32_t xbox_va);

/**
 * Build the flat, directly-indexed dispatch table.
 *
 * Turns recomp_lookup from a binary search over every translated function into
 * a bounds check and one indexed load -- the C form of Microsoft's
 * `jmp [table + guest_eip*8]`. Call it once at startup, before any recompiled
 * code runs.
 *
 * Entirely optional: if it is never called, or returns 0 because the allocation
 * failed, recomp_lookup keeps using the binary search and everything still
 * works. Costs 8 bytes per byte of guest code span (see
 * recomp_dispatch_flat_bytes), allocated with calloc so the untouched middle
 * stays uncommitted.
 *
 * Returns 1 if the flat table is in use, 0 if the search is.
 */
int recomp_dispatch_init(void);

/** Bytes held by the flat table, or 0 if it was never built. */
size_t recomp_dispatch_flat_bytes(void);

/**
 * Look up a kernel thunk function by its synthetic VA.
 * Kernel thunks live at 0xFE000000+ (synthetic addresses assigned
 * during kernel bridge initialization).
 * Returns NULL if the VA is not a kernel thunk.
 */
recomp_func_t recomp_lookup_kernel(uint32_t xbox_va);

/**
 * Look up a manually overridden function by its Xbox VA.
 * Manual overrides take priority over generated code.
 * Returns NULL if no manual override exists for this VA.
 */
recomp_func_t recomp_lookup_manual(uint32_t xbox_va);
#endif

/**
 * RECOMP_ABI_CALL - call a resolved target, optionally checking the ABI.
 *
 * ebx, esi and edi are callee-saved on x86, and the recompiler keeps them in
 * globals rather than on the host's stack. So a lifted function that never
 * reaches its own epilogue -- the usual cause is a decode that lost sync on
 * embedded data -- does not merely lose its own state, it silently corrupts
 * every caller's.
 *
 * That failure is invisible at the crash site: the caller carries on with a
 * wrong loop cursor and simply does less work. Half-Life 2's C++ static
 * initialiser walks 5,305 constructors with esi as the cursor and edi as the
 * limit; a single callee returning with those changed ended the walk early and
 * left Source with no registered interfaces, with no error anywhere.
 *
 * Build with -DRECOMP_ABI_CHECK to have every indirect call verify them and
 * name the first offenders. esp is deliberately not checked: the convention
 * decides whether the callee pops arguments, so there is no single correct
 * value -- but there is one invariant that holds under every convention:
 * the callee at least pops its own return address, so esp must come back
 * at least 4 higher than it went in. Coming back lower means the epilogue
 * never ran, which is the failure this exists to catch.
 *
 * Covers direct calls as well as indirect: tools/recomp emits every direct
 * call through this macro, which expands to a plain call when the flag is
 * off. That matters because CRT and static-initialiser paths -- where these
 * clobbers actually bite -- are almost entirely direct calls.
 * Generated code emits a direct call as a plain C call to the symbol, with no
 * macro to hook, so a direct callee that clobbers these registers is invisible
 * here. That matters more than it sounds -- CRT and static-initialiser paths
 * are almost entirely direct calls, so this found nothing at all on Half-Life
 * 2's static init, where the clobber demonstrably exists. It is the right tool
 * for vtable-dispatch-heavy code and the wrong one for early boot.
 */
#ifdef RECOMP_ABI_CHECK
void recomp_abi_violation_log(uint32_t va, uint32_t ebx0, uint32_t esi0,
                              uint32_t edi0, uint32_t esp0);
/* Runtime-switched as well as build-switched, and off unless RECOMP_ABI_CHECK
 * is set in the environment. Reading and comparing four registers around
 * every call in the title is a fine price for finding one clobbered callee
 * and a poor one for the other several hundred million calls that will never
 * clobber anything. */
extern int g_recomp_abi_check;
extern int g_recomp_abi_restore;
extern uint64_t g_recomp_abi_repairs;

/* Calls whose whole job is to move the frame, and which must never be
 * "repaired".
 *
 * RECOMP_ABI_RESTORE puts ebx/esi/edi back when a callee returns having
 * changed them, on the assumption that a changed callee-saved register means
 * the lifter dropped a push/pop pair. For __SEH_epilog that assumption is
 * exactly backwards: its entire purpose is to POP edi, esi and ebx off the
 * frame its matching __SEH_prolog pushed them onto, restoring the values its
 * CALLER's caller is entitled to see. The lifted code does this correctly.
 * The repair then overwrote all three with the values the function body was
 * using a moment earlier -- 44,987 times in one 60-second run of JSRF -- and
 * those leaked out through the next indirect call (RECOMP_ICALL does no ABI
 * check, so nothing upstream repaired them a second time). That is the
 * intermittent crash: a memset reached with edi = 0xFFFFFFFF, faulting on a
 * guest address of 0x74000000 in __bzero.
 *
 * It survived the obvious test because __SEH_epilog also returns with esp far
 * ABOVE where it started -- it unwinds a whole frame -- and a big positive
 * esp delta looks nothing like the longjmp the existing guard was written to
 * exclude.
 *
 * These are addresses in one title's copy of the MSVC CRT, so they are named
 * here rather than derived: the lifter finds the same two by pattern (see
 * tools.recomp --seh-prolog/--seh-epilog) and a mismatch between the two is
 * worth noticing loudly rather than silently agreeing.
 *
 *   0x0017D1F8  __SEH_prolog    pushes ebx/esi/edi FOR the caller, allocates
 *                               locals; returns with esp below entry, so the
 *                               existing esp guard already excluded it.
 *   0x0017D231  __SEH_epilog    pops them back; the bug above.
 *   0x0017CAB0  _alloca/chkstk  xchg esp, eax -- moves the stack by design.
 *
 * The test is on a compile-time constant at every generated call site, so it
 * folds away entirely; nothing is added to the hot path.
 */
#define RECOMP_ABI_FRAME_HELPER(va) \
    ((va) == 0x0017D1F8u || (va) == 0x0017D231u || (va) == 0x0017CAB0u)
#define RECOMP_ABI_CALL(va, fn) do { \
    if (RECOMP_UNLIKELY(g_recomp_abi_check != 0) && !RECOMP_ABI_FRAME_HELPER(va)) { \
        uint32_t _ab = g_ebx, _as = g_esi, _ad = g_edi, _ap = g_esp; \
        (fn)(); \
        if (g_ebx != _ab || g_esi != _as || g_edi != _ad || g_esp < _ap + 4) { \
            recomp_abi_violation_log((va), _ab, _as, _ad, _ap); \
            /* Repaired only when the stack invariant held. A callee that \
             * came back with esp BELOW where it started did not return at \
             * all in the ordinary sense -- that is what a longjmp through \
             * this frame looks like -- and a longjmp is entitled to change \
             * these three registers, because restoring them is the whole \
             * point of the setjmp it is returning to. */ \
            if (g_recomp_abi_restore && g_esp >= _ap + 4) { \
                g_ebx = _ab; g_esi = _as; g_edi = _ad; \
                g_recomp_abi_repairs++; \
            } \
        } \
    } else { \
        (fn)(); \
    } \
} while(0)
#elif defined(RECOMP_CALL_PROFILE)
/* Opt-in profiling: every direct call reports its target to the project, which
 * keeps the counts (a project defines recomp_call_profile_hit). Diffing the counts
 * of two situations shows which functions one of them runs and the other does not. */
void recomp_call_profile_hit(uint32_t va);
#define RECOMP_ABI_CALL(va, fn) do { recomp_call_profile_hit(va); (fn)(); } while(0)
#else
#define RECOMP_ABI_CALL(va, fn) (fn)()
#endif

/* A guarded arm of an indirect call. When a recorded run saw a call site
 * reach only a few translated functions, the lifter compares the target
 * against each and calls the match directly (RECOMP_ABI_CALL), falling back
 * to RECOMP_ICALL_SAFE_AT for anything else -- so an unseen target is slow,
 * never wrong. Under RECOMP_ICALL_FEEDBACK the arms are counted, so a run
 * can say how often the guards held; otherwise they cost nothing. */
#ifdef RECOMP_ICALL_FEEDBACK
extern volatile uint64_t g_icall_guard_hits;
extern volatile uint64_t g_icall_guard_misses;
#define RECOMP_ICALL_GUARD_HIT()  ((void)g_icall_guard_hits++)
#define RECOMP_ICALL_GUARD_MISS() ((void)g_icall_guard_misses++)
#else
#define RECOMP_ICALL_GUARD_HIT()  ((void)0)
#define RECOMP_ICALL_GUARD_MISS() ((void)0)
#endif

/* Every loop back edge in code lifted with --back-edge-yield (tools.recomp;
 * off by default, so a title lifted without it has none): the guest CPU's
 * quantum check. A guest thread that has waited its quantum for the CPU
 * (RECOMP_GUEST_LOCK) sets the flag, and the holder hands over at its next
 * back edge, as the console's timer tick preempted it wherever it was; a
 * kernel call checks the quantum too, but a frame of lifted code can go
 * without one. With the lock off the flag is never set: one relaxed atomic
 * load and a branch not taken per back edge.
 *
 * While somebody is queueing, the 1-in-256 tick is taken here rather than
 * inside the callee, on the same counter RECOMP_TRACE_ENTER uses: a back
 * edge that is not due then costs two loads, an increment and a branch
 * instead of a call into another translation unit, and the calls that do
 * happen land at the same cadence as when the callee counted for itself.
 * Inside an interrupt, DPC or synchronize routine the callee is reached on
 * every back edge instead, because completing the vblank acknowledgement
 * there is what ends the DPC's lock-held spin; the callback depth is kept
 * as a counter the kernel bridge maintains alongside its thread-local, so
 * this macro can see it without a call. */
#if defined(_MSC_VER)
#include <intrin.h>
#define RECOMP_LOAD_RELAXED32(p) \
    ((int32_t)__iso_volatile_load32((const volatile __int32 *)(p)))
#else
#define RECOMP_LOAD_RELAXED32(p) __atomic_load_n((p), __ATOMIC_RELAXED)
#endif
extern int32_t g_xbox_guest_cpu_preempt;
extern int32_t g_xbox_guest_callback_depth;
void xbox_GuestCpuPreempt(uint32_t va);
#if defined(RECOMP_FAST_MEM) && defined(RECOMP_PLAIN_LOADS)
#define RECOMP_BACK_EDGE_MEM() RECOMP_GUEST_MEM_CHANGED()
#else
#define RECOMP_BACK_EDGE_MEM() ((void)0)
#endif
/* F1 (Claude's repo review, verified 2026-11-06 in
 * CLAUDE-REVIEW-VERIFY.md): in a translation unit rewritten by
 * jsrf_reg_locals.py -- which defines RECOMP_REG_LOCALS before this
 * header is included, per the pass's own file note -- a converted
 * function keeps the guest registers in C locals between the pass's
 * spill points. The taken branch below is a re-entry point the pass
 * does not wrap: xbox_GuestCpuPreempt can deliver an interrupt on
 * this thread, delivery builds the ISR frame from the thread-local
 * register block (g_esp above all) and runs guest code that reads
 * and writes that block, so the block must hold the current
 * registers before the call and the locals must re-import whatever
 * delivery left in it after. Publish and import therefore bracket
 * the call, on the taken branch only: the untaken path costs exactly
 * what it costs without this fix. Both go through the leaf helpers
 * and name every register the pass localises; a register the
 * function did not localise still names the thread-local itself
 * here, so its publish is an identity store and its import an
 * identity load, and an unconverted function in a rewritten file is
 * likewise unaffected. The x87 stack lives in memory under this
 * pass (only its top index is a local), so the top is all the FP
 * state there is to publish. In every other translation unit both
 * macros are empty and RECOMP_BACK_EDGE is unchanged. */
#if defined(RECOMP_REG_LOCALS)
#define RECOMP_RL_PUBLISH() \
    do { recomp_leaf_st_eax(g_eax); recomp_leaf_st_ecx(g_ecx); \
         recomp_leaf_st_edx(g_edx); recomp_leaf_st_ebx(g_ebx); \
         recomp_leaf_st_esi(g_esi); recomp_leaf_st_edi(g_edi); \
         recomp_leaf_st_esp(g_esp); recomp_fp_top_st(g_fp_top); } while (0)
#define RECOMP_RL_IMPORT() \
    do { g_eax = recomp_leaf_ld_eax(); g_ecx = recomp_leaf_ld_ecx(); \
         g_edx = recomp_leaf_ld_edx(); g_ebx = recomp_leaf_ld_ebx(); \
         g_esi = recomp_leaf_ld_esi(); g_edi = recomp_leaf_ld_edi(); \
         g_esp = recomp_leaf_ld_esp(); g_fp_top = recomp_fp_top_ld(); } while (0)
#else
#define RECOMP_RL_PUBLISH() ((void)0)
#define RECOMP_RL_IMPORT() ((void)0)
#endif
#define RECOMP_BACK_EDGE(va) \
    do { RECOMP_BACK_EDGE_MEM(); \
         if (RECOMP_LOAD_RELAXED32(&g_xbox_guest_cpu_preempt)) { \
             if (RECOMP_LOAD_RELAXED32(&g_xbox_guest_callback_depth) > 0 \
                 || RECOMP_UNLIKELY((++g_recomp_tick & 0xFFu) == 0u)) { \
                 RECOMP_RL_PUBLISH(); \
                 xbox_GuestCpuPreempt(va); \
                 RECOMP_RL_IMPORT(); \
             } \
         } } while (0)

/* Copy-loop front door (skeammer's jsrf_copy_loops.py): the lifted MMX
 * block-copy loop yields at its back edge on every turn, so a copy the
 * front door takes as one memcpy still owes the guest one such yield,
 * not one per turn. ENTER is the constant 1 -- take the fast path
 * whenever the pass emitted the door; the emitted code does its own
 * overlap check in C before the memcpy, so there is nothing left for
 * ENTER to test. DONE performs that single tick: xbox_GuestCpuPreempt
 * only stores its `va` argument as the watchdog's latest-back-edge
 * sample (kernel_bridge.c) and never compares it, so 0 -- no loop's
 * address -- is the honest value for a copy that has no back edge. */
#define RECOMP_BLOCK_COPY_ENTER(turns) (1)
#define RECOMP_BLOCK_COPY_DONE(turns) RECOMP_BACK_EDGE(0)

/* Per-site indirect-call cache (design: skeammer's). Each
 * RECOMP_ICALL_SAFE* expansion owns one static word: the high half is
 * the guest VA it last resolved, the low half the resolved function's
 * offset from &recomp_icall_resolve, so a hit is one atomic load, one
 * compare and the call itself. Only generated-table results are ever
 * stored in the word (see recomp_icall_resolve in recomp_manual.c):
 * manual hooks and kernel thunks can change per call, so the resolver
 * re-runs those lookups every time and never caches them. The helper
 * is a do-block like the macros it serves, so a `break;` later in a
 * SAFE macro still targets that macro's own block, unchanged. With
 * the cache off (feedback builds, RECOMP_NO_ICALL_CACHE, or a
 * non-GNU compiler) the helper is the original three-lookup chain;
 * the site word is still declared and read, so neither form warns
 * about it. */
#if defined(__GNUC__) && !defined(RECOMP_ICALL_FEEDBACK) && !defined(RECOMP_NO_ICALL_CACHE)
extern void (*recomp_icall_resolve(uint32_t xbox_va, uint64_t *site))(void);
#define RECOMP_ICALL_RESOLVE(_va, _fn) do { \
    static uint64_t _icall_site; \
    uint64_t _w = __atomic_load_n(&_icall_site, __ATOMIC_RELAXED); \
    if (_w != 0 && (uint32_t)(_w >> 32) == (uint32_t)(_va)) \
        _fn = (recomp_func_t)(uintptr_t)((intptr_t)(uintptr_t)&recomp_icall_resolve + (int32_t)(uint32_t)_w); \
    else \
        _fn = recomp_icall_resolve((_va), &_icall_site); \
} while (0)
#else
#define RECOMP_ICALL_RESOLVE(_va, _fn) do { \
    static uint64_t _icall_site; \
    { uint64_t _w = _icall_site; (void)_w; } \
    _fn = recomp_lookup_manual(_va); \
    if (!_fn) _fn = recomp_lookup(_va); \
    if (!_fn) _fn = recomp_lookup_kernel(_va); \
} while (0)
#endif

/* The RECOMP_ICALL* failure paths below store through the
 * recomp_leaf_st_* helpers, never to g_esp/eax directly. Inside a
 * jsrf_reg_locals.py-converted function the locals shadow g_esp/g_eax
 * by name, and the pass wraps each icall statement in
 * { RECOMP_RL_SPILL <call> RECOMP_RL_RELOAD }: the reload reloads every
 * local from the globals, so a direct store on a failure path -- where
 * no callee ran on the globals -- lands in the locals and is silently
 * discarded, leaving esp low by 4 + argument bytes and eax unzeroed
 * after a skipped call (measured: 74 functions diverging on exactly
 * this in the difftest census). The helpers write the global register
 * file itself, so the trailing reload imports the failure values; in
 * unconverted code each helper is the plain global store it replaces,
 * so the macros behave exactly as before there. The success paths are
 * unchanged: the callee runs on the globals either way, which is what
 * the spill before the call sets up. */
/**
 * RECOMP_ICALL - Indirect call through the dispatch table.
 *
 * Looks up the Xbox VA and calls the translated function.
 * Falls back to kernel bridge for kernel thunk synthetic VAs.
 * The caller must PUSH32 the guest return address before this macro.
 * If not found, pops it back off to keep the stack balanced.
 *
 * RECOMP_ICALL_IS_CODE skips garbage VAs that come from uninitialized vtable
 * pointers. Kernel thunks at 0xFE000000+ are never blocked.
 *
 * Nothing to customize: the range comes from g_xbox_code_lo/g_xbox_code_hi,
 * which the memory layout fills in from the sections it actually mapped. This
 * used to say "change the VA range check to match your game's code range",
 * left over from a hardcoded 0x00400000 cutoff that was only ever right for
 * one title. Editing this header per project is no longer a thing.
 */
#define RECOMP_ICALL(xbox_va) do { \
    uint32_t _va = (uint32_t)(xbox_va); \
    g_icall_trace[g_icall_trace_idx & (ICALL_TRACE_SIZE-1)] = _va; \
    g_icall_trace_idx++; \
    g_icall_count++; \
    /* Skip garbage VAs outside code section + kernel thunk range */ \
    if (!RECOMP_ICALL_IS_CODE(_va)) { \
        recomp_icall_not_code_log(_va); \
        recomp_leaf_st_esp(recomp_leaf_ld_esp() + 4); recomp_leaf_st_eax(0); break; \
    } \
    recomp_func_t _fn = recomp_lookup_manual(_va); \
    if (!_fn) _fn = recomp_lookup(_va); \
    if (!_fn) _fn = recomp_lookup_kernel(_va); \
    if (g_icall_verbose) { uint32_t _e0 = g_esp, _ra = MEM32(g_esp); \
        if (_fn) { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_RESOLVED); RECOMP_ABI_CALL(_va, _fn); } \
        else { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_UNRESOLVED); recomp_icall_fail_log(_va); recomp_leaf_st_esp(saved_esp); recomp_leaf_st_eax(0); } \
        recomp_icallv_record(_va, _e0, g_esp, eax, _ra); break; } \
    if (_fn) { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_RESOLVED); \
               RECOMP_ABI_CALL(_va, _fn); } \
    else { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_UNRESOLVED); \
           recomp_icall_fail_log(_va); recomp_leaf_st_esp(recomp_leaf_ld_esp() + 4); recomp_leaf_st_eax(0); } \
} while(0)

/**
 * RECOMP_ICALL_SAFE - Stack-safe indirect call.
 *
 * On lookup failure the call is skipped, and esp has to end up where the
 * callee would have left it. saved_esp is esp before the arguments were
 * pushed: right for a callee that pops its own (stdcall, thiscall with
 * arguments), wrong for a cdecl one, whose caller pops them with the `add
 * esp, N` after the call -- restoring saved_esp there made that add pop N
 * bytes that were no longer pushed, and every skipped call left the stack N
 * bytes high. recomp_icall_skip_esp() reads the caller's next instruction
 * to tell the two apart.
 */
extern int g_icall_verbose;
void recomp_icallv_record(uint32_t va, uint32_t esp0, uint32_t esp1, uint32_t eax, uint32_t ra);

/* Where esp goes when RECOMP_ICALL_SAFE skips a call it cannot resolve.
 *
 * The call pushed its arguments and then the return address: g_esp points at
 * the return address, saved_esp is esp before the arguments. A callee that
 * pops its own (stdcall, thiscall with arguments) would have left esp at
 * saved_esp. A cdecl one leaves them to the caller, which pops them with the
 * instruction it returns to, `add esp, N` (83 C4 ib / 81 C4 id): there esp
 * has to come back just past the return address, the arguments still pushed.
 *
 * Restoring saved_esp in both cases left every skipped cdecl call's stack
 * high by the size of its arguments. In JSRF the tanks' sound callback in
 * Chuo Street (0x000EDB00) was missing from the build and is called through
 * a `push, push, call, add esp 8` wrapper: each call left 8 bytes, and when
 * the third tank was tagged a tank routine came back 16 bytes off and the
 * game went on to "run out of memory" and read 0xFFFFFFDA.
 *
 * Here rather than in the runtime so that any runtime builds with it; only
 * the failure path calls it. */
#if defined(_MSC_VER)
static __declspec(noinline) uint32_t recomp_icall_skip_esp(uint32_t saved_esp)
#else
static __attribute__((noinline, unused)) uint32_t recomp_icall_skip_esp(uint32_t saved_esp)
#endif
{
    uint32_t ra, args, pops = 0;
    if (saved_esp < g_esp + 4)
        return saved_esp;
    args = saved_esp - (g_esp + 4);
    ra = MEM32(g_esp);
    if (args == 0 || args > 0x400 || !g_xbox_code_hi ||
        ra < g_xbox_code_lo || ra + 6 > g_xbox_code_hi)
        return saved_esp;
    if (MEM8(ra) == 0x83 && MEM8(ra + 1) == 0xC4 && MEM8(ra + 2) < 0x80)
        pops = MEM8(ra + 2);
    else if (MEM8(ra) == 0x81 && MEM8(ra + 1) == 0xC4)
        pops = MEM32(ra + 2);
    return pops >= args ? g_esp + 4 : saved_esp;
}
#define RECOMP_ICALL_SAFE(xbox_va, saved_esp) do { \
    uint32_t _va = (uint32_t)(xbox_va); \
    g_icall_trace[g_icall_trace_idx & (ICALL_TRACE_SIZE-1)] = _va; \
    g_icall_trace_idx++; \
    g_icall_count++; \
    if (!RECOMP_ICALL_IS_CODE(_va)) { \
        recomp_icall_not_code_log(_va); \
        recomp_leaf_st_esp(recomp_icall_skip_esp(saved_esp)); recomp_leaf_st_eax(0); break; \
    } \
    recomp_func_t _fn; RECOMP_ICALL_RESOLVE(_va, _fn); \
    if (g_icall_verbose) { uint32_t _e0 = g_esp, _ra = MEM32(g_esp); \
        if (_fn) { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_RESOLVED); RECOMP_ABI_CALL(_va, _fn); } \
        else { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_UNRESOLVED); recomp_icall_fail_log(_va); recomp_leaf_st_esp(recomp_icall_skip_esp(saved_esp)); recomp_leaf_st_eax(0); } \
        recomp_icallv_record(_va, _e0, g_esp, eax, _ra); break; } \
    if (_fn) { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_RESOLVED); \
               RECOMP_ABI_CALL(_va, _fn); } \
    else { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_UNRESOLVED); \
           recomp_icall_fail_log(_va); recomp_leaf_st_esp(recomp_icall_skip_esp(saved_esp)); recomp_leaf_st_eax(0); } \
} while(0)

/* Caller cleanup: a failed call pops only its return address. */
#define RECOMP_ICALL_SAFE_CC(xbox_va, saved_esp) do { \
    (void)(saved_esp); \
    uint32_t _va = (uint32_t)(xbox_va); \
    g_icall_trace[g_icall_trace_idx & (ICALL_TRACE_SIZE-1)] = _va; \
    g_icall_trace_idx++; \
    g_icall_count++; \
    if (!RECOMP_ICALL_IS_CODE(_va)) { \
        recomp_icall_not_code_log(_va); \
        recomp_leaf_st_esp(recomp_leaf_ld_esp() + 4); recomp_leaf_st_eax(0); break; \
    } \
    recomp_func_t _fn; RECOMP_ICALL_RESOLVE(_va, _fn); \
    if (_fn) { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_RESOLVED); \
               RECOMP_ABI_CALL(_va, _fn); } \
    else { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_UNRESOLVED); \
           recomp_icall_fail_log(_va); recomp_leaf_st_esp(recomp_leaf_ld_esp() + 4); recomp_leaf_st_eax(0); } \
} while(0)

/**
 * RECOMP_ICALL_SAFE_AT - RECOMP_ICALL_SAFE that also names the call SITE.
 *
 * `site` is the guest address of the `call` instruction. Under
 * RECOMP_ICALL_FEEDBACK the runtime records which targets each site reaches
 * (icall_sites.dump), which is what lets the lifter guard a site with direct
 * calls on the next generation. Everything else is RECOMP_ICALL_SAFE.
 */
#define RECOMP_ICALL_SAFE_AT(xbox_va, saved_esp, site) do { \
    uint32_t _va = (uint32_t)(xbox_va); \
    g_icall_trace[g_icall_trace_idx & (ICALL_TRACE_SIZE-1)] = _va; \
    g_icall_trace_idx++; \
    g_icall_count++; \
    if (!RECOMP_ICALL_IS_CODE(_va)) { \
        recomp_icall_not_code_log(_va); \
        recomp_leaf_st_esp(saved_esp); recomp_leaf_st_eax(0); break; \
    } \
    RECOMP_ICALL_OBSERVE_SITE((site), _va); \
    recomp_func_t _fn; RECOMP_ICALL_RESOLVE(_va, _fn); \
    if (_fn) { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_RESOLVED); \
               RECOMP_ABI_CALL(_va, _fn); } \
    else { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_UNRESOLVED); \
           recomp_icall_fail_log(_va); recomp_leaf_st_esp(saved_esp); recomp_leaf_st_eax(0); } \
} while(0)

/* Caller cleanup: a failed call pops only its return address. */
#define RECOMP_ICALL_SAFE_AT_CC(xbox_va, saved_esp, site) do { \
    (void)(saved_esp); \
    uint32_t _va = (uint32_t)(xbox_va); \
    g_icall_trace[g_icall_trace_idx & (ICALL_TRACE_SIZE-1)] = _va; \
    g_icall_trace_idx++; \
    g_icall_count++; \
    if (!RECOMP_ICALL_IS_CODE(_va)) { \
        recomp_icall_not_code_log(_va); \
        recomp_leaf_st_esp(recomp_leaf_ld_esp() + 4); recomp_leaf_st_eax(0); break; \
    } \
    RECOMP_ICALL_OBSERVE_SITE((site), _va); \
    recomp_func_t _fn; RECOMP_ICALL_RESOLVE(_va, _fn); \
    if (_fn) { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_RESOLVED); \
               RECOMP_ABI_CALL(_va, _fn); } \
    else { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_UNRESOLVED); \
           recomp_icall_fail_log(_va); recomp_leaf_st_esp(recomp_leaf_ld_esp() + 4); recomp_leaf_st_eax(0); } \
} while(0)

/**
 * RECOMP_ITAIL - Indirect tail call (jmp through function pointer).
 *
 * No return address is pushed - reuses the current frame's return addr.
 * Used for tail-call optimization where the original code uses
 * jmp [reg] instead of call [reg].
 */
#define RECOMP_ITAIL(xbox_va) do { \
    uint32_t _va = (uint32_t)(xbox_va); \
    recomp_func_t _fn = recomp_lookup_manual(_va); \
    if (!_fn) _fn = recomp_lookup(_va); \
    if (!_fn) _fn = recomp_lookup_kernel(_va); \
    if (_fn) { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_RESOLVED); \
               RECOMP_ABI_CALL(_va, _fn); } \
    else { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_UNRESOLVED); \
           recomp_icall_fail_log(_va); recomp_leaf_st_esp(recomp_leaf_ld_esp() + 4); recomp_leaf_st_eax(0); } \
} while(0)

/* ================================================================
 * Register name aliases for generated code
 *
 * Map x86 volatile register names to global variables.
 * These #defines allow the generated code to use natural register
 * names (eax, ecx, edx, esp) which the preprocessor maps to the
 * corresponding globals (g_eax, g_ecx, g_edx, g_esp).
 *
 * Only active when RECOMP_GENERATED_CODE is defined (in generated
 * .c files) to avoid polluting hand-written code.
 * ================================================================ */

#ifdef RECOMP_GENERATED_CODE
#define eax g_eax
#define ecx g_ecx
#define edx g_edx
#define esp g_esp
#define ebx g_ebx
#define esi g_esi
#define edi g_edi

/* ================================================================
 * MMX register file
 *
 * The Xbox is a Pentium III and every XDK codec leans on MMX: the WMV
 * decoder's IDCT and motion compensation are almost nothing else. Modelled the
 * same way as RecompXmm -- a union of lane views over one 64-bit register --
 * because that is what the instructions are: the same bits read as bytes,
 * words or dwords.
 *
 * mm0..mm7 alias the x87 stack on real hardware. Nothing here does, and
 * nothing needs to: a title that interleaves the two calls emms between, and
 * emms is a no-op for us. Modelling the aliasing would mean giving up the
 * separate x87 model that the FPU work depends on, to reproduce a hazard the
 * hardware exists to let software avoid.
 * ================================================================ */

#ifndef RECOMP_MMX_DEFINED
#define RECOMP_MMX_DEFINED
typedef union RecompMmx {
    int8_t   b[8];
    uint8_t  ub[8];
    int16_t  w[4];
    uint16_t uw[4];
    int32_t  d[2];
    uint32_t ud[2];
    uint64_t q;
} RecompMmx;
#endif

#if !defined(RECOMP_REGS_BLOCK)
extern RECOMP_TLS RecompMmx g_mm0, g_mm1, g_mm2, g_mm3;
extern RECOMP_TLS RecompMmx g_mm4, g_mm5, g_mm6, g_mm7;
#endif

static inline RecompMmx MMX_ZERO(void) { RecompMmx r; r.q = 0; return r; }

/* CVTPS2PI follows MXCSR; CVTTPS2PI truncates regardless of its rounding mode.
 * Use SSE scalar conversions to avoid touching the host x87/MMX register file.
 * Non-x86 hosts use their floating-point environment for rounding instead. */
static inline int32_t MMX_CVT_F2I(float v, int truncate)
{
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
    return truncate ? _mm_cvttss_si32(_mm_set_ss(v))
                    : _mm_cvtss_si32(_mm_set_ss(v));
#else
    double rounded = truncate ? trunc((double)v) : nearbyint((double)v);
    if (!(rounded >= -2147483648.0 && rounded <= 2147483647.0))
        return (int32_t)0x80000000u;       /* integer indefinite */
    return (int32_t)rounded;
#endif
}

static inline RecompMmx MMX_FROM_PS(float lo, float hi, int truncate)
{
    RecompMmx r;
    r.d[0] = MMX_CVT_F2I(lo, truncate);
    r.d[1] = MMX_CVT_F2I(hi, truncate);
    return r;
}

static inline int32_t recomp_sse_d2i(double v, int truncate) {
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
    return truncate ? _mm_cvttsd_si32(_mm_set_sd(v))
                    : _mm_cvtsd_si32(_mm_set_sd(v));
#else
    double rounded = truncate ? trunc(v) : nearbyint(v);
    return rounded >= -2147483648.0 && rounded < 2147483648.0
        ? (int32_t)rounded : INT32_MIN;
#endif
}
static inline RecompXmm XMM_CVT_PS2DQ(RecompXmm v, int truncate) {
    RecompXmm r; int i;
    for (i = 0; i < 4; ++i) r.i[i] = MMX_CVT_F2I(v.f[i], truncate);
    return r;
}

/** cvtpi2ps: two signed dwords in, two singles out, into the LOW half of the
 * destination -- lanes 2 and 3 keep whatever they held. That detail is the
 * whole instruction: code that builds a float4 from two of these relies on
 * the first one surviving the second. */
static inline RecompXmm XMM_FROM_PI(RecompXmm dst, RecompMmx src)
{
    dst.f[0] = (float)src.d[0];
    dst.f[1] = (float)src.d[1];
    return dst;
}

static RECOMP_HZ_INLINE RecompMmx MMX_MEM(uint32_t addr) {
    RecompMmx r;
#ifdef RECOMP_HAZARD_TRACE
    RECOMP_HZ_RD(addr, 8);   /* a memcpy on XBOX_PTR: no accessor to hook */
#endif
    memcpy(&r, (const void *)XBOX_PTR(addr), 8);
    return r;
}

static RECOMP_HZ_INLINE void MMX_STORE(uint32_t addr, RecompMmx v) {
    RECOMP_WATCH(addr, 8);
#ifdef RECOMP_HAZARD_TRACE
    RECOMP_HZ_WR(addr, 8);
#endif
    memcpy((void *)XBOX_PTR(addr), &v, 8);
}

static inline RecompMmx MMX_FROM32(uint32_t v) {
    RecompMmx r; r.q = 0; r.ud[0] = v; return r;
}

/* -- saturation helpers ---------------------------------------- */
static inline int16_t recomp_sat_i16(int32_t v) {
    return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}
static inline int8_t recomp_sat_i8(int32_t v) {
    return (int8_t)(v > 127 ? 127 : (v < -128 ? -128 : v));
}
static inline uint8_t recomp_sat_u8(int32_t v) {
    return (uint8_t)(v > 255 ? 255 : (v < 0 ? 0 : v));
}

static inline uint16_t recomp_sat_u16(int32_t v) {
    return (uint16_t)(v > 65535 ? 65535 : (v < 0 ? 0 : v));
}

/* -- integer arithmetic, lane-wise, wrapping -------------------- */
#define RECOMP_MMX_BINOP(NAME, LANES, FIELD, EXPR)                      \
    static inline RecompMmx NAME(RecompMmx a, RecompMmx b) {            \
        RecompMmx r; int i;                                             \
        for (i = 0; i < (LANES); i++) { (void)b; r.FIELD[i] = (EXPR); } \
        return r;                                                       \
    }

RECOMP_MMX_BINOP(MMX_PADDB, 8, b, (int8_t)((uint8_t)a.b[i] + (uint8_t)b.b[i]))
RECOMP_MMX_BINOP(MMX_PADDW, 4, w, (int16_t)((uint16_t)a.w[i] + (uint16_t)b.w[i]))
RECOMP_MMX_BINOP(MMX_PADDD, 2, d, (int32_t)((uint32_t)a.d[i] + (uint32_t)b.d[i]))
RECOMP_MMX_BINOP(MMX_PSUBB, 8, b, (int8_t)((uint8_t)a.b[i] - (uint8_t)b.b[i]))
RECOMP_MMX_BINOP(MMX_PSUBW, 4, w, (int16_t)((uint16_t)a.w[i] - (uint16_t)b.w[i]))
RECOMP_MMX_BINOP(MMX_PSUBD, 2, d, (int32_t)((uint32_t)a.d[i] - (uint32_t)b.d[i]))
RECOMP_MMX_BINOP(MMX_PADDSB, 8, b, recomp_sat_i8((int32_t)a.b[i] + b.b[i]))
RECOMP_MMX_BINOP(MMX_PADDSW, 4, w, recomp_sat_i16((int32_t)a.w[i] + b.w[i]))
RECOMP_MMX_BINOP(MMX_PSUBSB, 8, b, recomp_sat_i8((int32_t)a.b[i] - b.b[i]))
RECOMP_MMX_BINOP(MMX_PSUBSW, 4, w, recomp_sat_i16((int32_t)a.w[i] - b.w[i]))
RECOMP_MMX_BINOP(MMX_PADDUSB, 8, ub,
                 recomp_sat_u8((int32_t)a.ub[i] + b.ub[i]))
RECOMP_MMX_BINOP(MMX_PSUBUSB, 8, ub,
                 recomp_sat_u8((int32_t)a.ub[i] - b.ub[i]))
RECOMP_MMX_BINOP(MMX_PADDUSW, 4, uw,
                 recomp_sat_u16((int32_t)a.uw[i] + b.uw[i]))
RECOMP_MMX_BINOP(MMX_PSUBUSW, 4, uw,
                 recomp_sat_u16((int32_t)a.uw[i] - b.uw[i]))
RECOMP_MMX_BINOP(MMX_PMULLW, 4, w, (int16_t)((int32_t)a.w[i] * b.w[i]))
RECOMP_MMX_BINOP(MMX_PMULHW, 4, w, (int16_t)(((int32_t)a.w[i] * b.w[i]) >> 16))
RECOMP_MMX_BINOP(MMX_PAVGB, 8, ub, (uint8_t)(((int32_t)a.ub[i] + b.ub[i] + 1) >> 1))
RECOMP_MMX_BINOP(MMX_PAVGW, 4, uw, (uint16_t)(((int32_t)a.uw[i] + b.uw[i] + 1) >> 1))
RECOMP_MMX_BINOP(MMX_PMINSW, 4, w, (a.w[i] < b.w[i] ? a.w[i] : b.w[i]))
RECOMP_MMX_BINOP(MMX_PMAXSW, 4, w, (a.w[i] > b.w[i] ? a.w[i] : b.w[i]))
RECOMP_MMX_BINOP(MMX_PCMPEQB, 8, b, (int8_t)(a.b[i] == b.b[i] ? -1 : 0))
RECOMP_MMX_BINOP(MMX_PCMPEQW, 4, w, (int16_t)(a.w[i] == b.w[i] ? -1 : 0))
RECOMP_MMX_BINOP(MMX_PCMPEQD, 2, d, (int32_t)(a.d[i] == b.d[i] ? -1 : 0))
RECOMP_MMX_BINOP(MMX_PCMPGTB, 8, b, (int8_t)(a.b[i] > b.b[i] ? -1 : 0))
RECOMP_MMX_BINOP(MMX_PCMPGTW, 4, w, (int16_t)(a.w[i] > b.w[i] ? -1 : 0))
RECOMP_MMX_BINOP(MMX_PCMPGTD, 2, d, (int32_t)(a.d[i] > b.d[i] ? -1 : 0))

/* pmaddwd: multiply signed words, add adjacent pairs into dwords. */
static inline RecompMmx MMX_PMADDWD(RecompMmx a, RecompMmx b) {
    RecompMmx r;
    r.d[0] = (int32_t)a.w[0] * b.w[0] + (int32_t)a.w[1] * b.w[1];
    r.d[1] = (int32_t)a.w[2] * b.w[2] + (int32_t)a.w[3] * b.w[3];
    return r;
}

/* -- bitwise ---------------------------------------------------- */
static inline RecompMmx MMX_PAND(RecompMmx a, RecompMmx b)  { RecompMmx r; r.q = a.q & b.q; return r; }
static inline RecompMmx MMX_PANDN(RecompMmx a, RecompMmx b) { RecompMmx r; r.q = ~a.q & b.q; return r; }
static inline RecompMmx MMX_POR(RecompMmx a, RecompMmx b)   { RecompMmx r; r.q = a.q | b.q; return r; }
static inline RecompMmx MMX_PXOR(RecompMmx a, RecompMmx b)  { RecompMmx r; r.q = a.q ^ b.q; return r; }

/* -- shifts -----------------------------------------------------
 * A count at or past the lane width gives zero for the logical shifts and a
 * full sign fill for the arithmetic ones. The count is the whole 64-bit
 * register, not one lane, and it is unsigned -- a negative-looking count is a
 * huge one, which saturates the same way.
 */
#define RECOMP_MMX_SHIFT(NAME, LANES, FIELD, WIDTH, OP)                 \
    static inline RecompMmx NAME(RecompMmx a, uint64_t cnt) {           \
        RecompMmx r; int i;                                             \
        for (i = 0; i < (LANES); i++)                                   \
            r.FIELD[i] = (cnt >= (WIDTH)) ? 0 : (OP);                   \
        return r;                                                       \
    }
RECOMP_MMX_SHIFT(MMX_PSLLW, 4, uw, 16, (uint16_t)(a.uw[i] << cnt))
RECOMP_MMX_SHIFT(MMX_PSRLW, 4, uw, 16, (uint16_t)(a.uw[i] >> cnt))
RECOMP_MMX_SHIFT(MMX_PSLLD, 2, ud, 32, (uint32_t)(a.ud[i] << cnt))
RECOMP_MMX_SHIFT(MMX_PSRLD, 2, ud, 32, (uint32_t)(a.ud[i] >> cnt))

static inline RecompMmx MMX_PSLLQ(RecompMmx a, uint64_t cnt) {
    RecompMmx r; r.q = (cnt >= 64) ? 0 : (a.q << cnt); return r;
}
static inline RecompMmx MMX_PSRLQ(RecompMmx a, uint64_t cnt) {
    RecompMmx r; r.q = (cnt >= 64) ? 0 : (a.q >> cnt); return r;
}
static inline RecompMmx MMX_PSRAW(RecompMmx a, uint64_t cnt) {
    RecompMmx r; int i; uint64_t c = (cnt >= 16) ? 15 : cnt;
    for (i = 0; i < 4; i++) r.w[i] = (int16_t)(a.w[i] >> c);
    return r;
}
static inline RecompMmx MMX_PSRAD(RecompMmx a, uint64_t cnt) {
    RecompMmx r; int i; uint64_t c = (cnt >= 32) ? 31 : cnt;
    for (i = 0; i < 2; i++) r.d[i] = (int32_t)(a.d[i] >> c);
    return r;
}

/* -- unpack / pack ---------------------------------------------- */
static inline RecompMmx MMX_PUNPCKLBW(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 4; i++) { r.ub[i*2] = a.ub[i]; r.ub[i*2+1] = b.ub[i]; }
    return r;
}
static inline RecompMmx MMX_PUNPCKHBW(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 4; i++) { r.ub[i*2] = a.ub[i+4]; r.ub[i*2+1] = b.ub[i+4]; }
    return r;
}
static inline RecompMmx MMX_PUNPCKLWD(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 2; i++) { r.uw[i*2] = a.uw[i]; r.uw[i*2+1] = b.uw[i]; }
    return r;
}
static inline RecompMmx MMX_PUNPCKHWD(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 2; i++) { r.uw[i*2] = a.uw[i+2]; r.uw[i*2+1] = b.uw[i+2]; }
    return r;
}
static inline RecompMmx MMX_PUNPCKLDQ(RecompMmx a, RecompMmx b) {
    RecompMmx r; r.ud[0] = a.ud[0]; r.ud[1] = b.ud[0]; return r;
}
static inline RecompMmx MMX_PUNPCKHDQ(RecompMmx a, RecompMmx b) {
    RecompMmx r; r.ud[0] = a.ud[1]; r.ud[1] = b.ud[1]; return r;
}
static inline RecompMmx MMX_PACKSSWB(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 4; i++) r.b[i]     = recomp_sat_i8(a.w[i]);
    for (i = 0; i < 4; i++) r.b[i + 4] = recomp_sat_i8(b.w[i]);
    return r;
}
static inline RecompMmx MMX_PACKUSWB(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 4; i++) r.ub[i]     = recomp_sat_u8(a.w[i]);
    for (i = 0; i < 4; i++) r.ub[i + 4] = recomp_sat_u8(b.w[i]);
    return r;
}
static inline RecompMmx MMX_PACKSSDW(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 2; i++) r.w[i]     = recomp_sat_i16(a.d[i]);
    for (i = 0; i < 2; i++) r.w[i + 2] = recomp_sat_i16(b.d[i]);
    return r;
}

/* -- word insert / extract / shuffle ----------------------------- */
static inline RecompMmx MMX_PSHUFW(RecompMmx a, uint32_t imm) {
    RecompMmx r; int i;
    for (i = 0; i < 4; i++) r.uw[i] = a.uw[(imm >> (i * 2)) & 3];
    return r;
}
static inline RecompMmx MMX_PINSRW(RecompMmx a, uint32_t v, uint32_t imm) {
    RecompMmx r = a; r.uw[imm & 3] = (uint16_t)v; return r;
}
static inline uint32_t MMX_PEXTRW(RecompMmx a, uint32_t imm) {
    return (uint32_t)a.uw[imm & 3];
}
static inline uint32_t MMX_PMOVMSKB(RecompMmx a) {
    uint32_t m = 0; int i;
    for (i = 0; i < 8; i++) if (a.ub[i] & 0x80) m |= (1u << i);
    return m;
}
static inline RecompMmx MMX_PSADBW(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i; uint32_t s = 0;
    for (i = 0; i < 8; i++)
        s += (uint32_t)(a.ub[i] > b.ub[i] ? a.ub[i] - b.ub[i] : b.ub[i] - a.ub[i]);
    r.q = 0; r.uw[0] = (uint16_t)s;
    return r;
}

#define xmm0 g_xmm0
#define xmm1 g_xmm1
#define xmm2 g_xmm2
#define xmm3 g_xmm3
#define xmm4 g_xmm4
#define xmm5 g_xmm5
#define xmm6 g_xmm6
#define xmm7 g_xmm7
#define mm0 g_mm0
#define mm1 g_mm1
#define mm2 g_mm2
#define mm3 g_mm3
#define mm4 g_mm4
#define mm5 g_mm5
#define mm6 g_mm6
#define mm7 g_mm7
/* ebp is NOT global - it's local in each function.
 * For __SEH_prolog/epilog, use g_seh_ebp to bridge. */
#endif

/* ================================================================
 * Forward declarations for translated functions
 *
 * These are generated by the recompiler and included per-file.
 * The recomp_funcs.h header (generated) declares all translated
 * function prototypes.
 * ================================================================ */

/* An instruction the lifter has no translation for.
 *
 * The lifter used to emit a bare "TODO: mnemonic" C comment at such a site,
 * and a comment is a no-op: the instruction vanished, the guest carried
 * on, and nothing at runtime could say the site had been reached. Wreckless
 * died inside RtlAllocateHeap because `bsf` was a comment; Half-Life 2 painted
 * its intro red because `cvtpi2ps` was. Each was found by working backwards
 * from a subsystem failure that had nothing to do with the cause.
 *
 * Now the site calls this, with the instruction text and its guest address.
 * The instruction is STILL a no-op -- this changes no behaviour -- but the run
 * says which untranslated sites it reached, how often, and with what register
 * state, and with RECOMP_UNIMPL_TRAP=1 it stops at the first one. The lifter
 * keeps the comment beside the call so `grep TODO:` over a gen tree still
 * enumerates every site whether or not it is ever reached. */
void recomp_unimpl(const char *text, uint32_t va);
#define RECOMP_UNIMPL(_text, _va) recomp_unimpl((_text), (_va))

#endif /* RECOMP_TYPES_H */

/* Generated code only: see recomp_memcpy_watched. */
#if defined(RECOMP_STORE_WATCH) && !defined(RECOMP_NO_MEMCPY_WATCH) \
    && !defined(RECOMP_HAZARD_TRACE)
#define memcpy(d, s, n) recomp_memcpy_watched((d), (s), (n))
#endif
/* The hazard trace's block copies (recomp_hz_memcpy, which also feeds the
 * store watch when both are on). Generated code only: the runtime's own
 * copies are not the guest's. A call spelt (memcpy)(...) is not seen. */
#if defined(RECOMP_HAZARD_TRACE) && defined(RECOMP_GENERATED_CODE)
#define memcpy(d, s, n) recomp_hz_memcpy((d), (s), (n))
#define memmove(d, s, n) recomp_hz_memmove((d), (s), (n))
#define memset(d, c, n) recomp_hz_memset((d), (c), (n))
#endif
