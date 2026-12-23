/**
 * Part of the guest register file as ONE thread-local block
 * (RECOMP_REGS_BLOCK, Android).
 *
 * The register model in recomp_types.h declares every guest register
 * as its own thread-local variable. On Android each of those variables
 * is a separate TLS symbol, and AArch64 code reaches a TLS symbol
 * through a TLS descriptor call -- one call per register access.
 * Counted on the 0.2.29 engine objects (R_AARCH64_TLSDESC_ADR_PAGE21
 * relocations): 61,830 descriptor call sites against the register
 * names, several per generated function, on the hottest path the game
 * has. (The DirectSound scratch `scr` accounts for ~218,000 more sites
 * and is deliberately NOT part of this -- a cold path, and a separate
 * question.)
 *
 * The registers below live in a single struct, one thread-local
 * object. The compiler resolves the block's descriptor once and
 * reaches every field at a fixed offset from it, so consecutive
 * accesses share the resolution. Every g_* name in the block is a
 * macro onto its field, so generated and hand code alike keep
 * spelling the registers exactly as they do today. Their 16,399
 * descriptor sites (0.2.29 count) collapse to roughly one resolution
 * per function that touches them.
 *
 * Why only these registers: the generated code's registers-in-locals
 * pass (tools/recomp) keeps eax, ecx, edx, ebx, esi, edi, esp and the
 * x87 stack/top in FUNCTION LOCALS NAMED AFTER THE GLOBALS --
 * `uint32_t g_eax = recomp_leaf_ld_eax(), ...` at the top of ~99% of
 * generated functions, `double *const g_fp_stack = recomp_fp_base()`
 * for the x87 pair. Inside those functions the g_* spelling is the
 * local; outside them it is the global, and C scoping does the
 * dispatch. A macro cannot take part in that dispatch -- it would
 * rewrite the locals' declarations themselves -- so those nine names
 * stay per-variable thread-locals until the generated code's locals
 * scheme changes. The nine are the leaf helpers' set: eax, ecx, edx,
 * ebx, esi, edi, esp, fp_stack, fp_top. Everything the generated code
 * only ever names as a global -- ebp, the SEH bridge, fs base, the
 * flags and x87/SSE control state, and all of XMM/MMX -- is here.
 *
 * The mechanism -- hot registers grouped in one thread-local block
 * behind their existing names -- follows the shape JuMatt's Unleashed
 * 0.6.11 took for the same measured problem; the implementation here
 * is Encore's own, fitted to this tree (his generated code has no
 * locals pass, so his block could take the GPRs too). The Switch is
 * not touched by any of this: it answers the same cost with its
 * asm-laid block and the pinned-register build
 * (xbox_memory_layout.c), and this header is only included when
 * RECOMP_REGS_BLOCK is defined, which the build only does for Android.
 *
 * Requires: <stdint.h>, RECOMP_TLS and the RecompXmm / RecompMmx
 * unions already defined by the including header (recomp_types.h or
 * xbox_memory_layout.h, both of which define the unions under the
 * RECOMP_XMM_DEFINED / RECOMP_MMX_DEFINED guards).
 */

#ifndef RECOMP_REGS_BLOCK_H
#define RECOMP_REGS_BLOCK_H

#include <stddef.h>   /* offsetof */
#include <stdint.h>

#ifndef RECOMP_XMM_DEFINED
#error "recomp_regs_block.h needs RecompXmm defined first (recomp_types.h or xbox_memory_layout.h)"
#endif
#ifndef RECOMP_MMX_DEFINED
#error "recomp_regs_block.h needs RecompMmx defined first (recomp_types.h or xbox_memory_layout.h)"
#endif

/* The SIMD fields are spelled xmm_0 / mm_0, not xmm0 / mm0: in a
 * generated TU recomp_types.h defines xmm0 as a macro for g_xmm0, so a
 * field named xmm0 would make g_xmm0 expand to g_recomp_regs.g_xmm0 --
 * a member that does not exist (Review 2, finding 1). No field name in
 * this struct is a macro anywhere in the tree. */
struct RecompRegs {
    RecompXmm xmm_0, xmm_1, xmm_2, xmm_3, xmm_4, xmm_5, xmm_6, xmm_7;
    uint32_t ebp;
    uint32_t seh_ebp;
    uint32_t fs_base;
    uint32_t eflags;
    uint32_t mxcsr;
    int      df;
    int      fp_cmp;
    uint16_t fp_control_word;
    uint16_t fp_cc;
    RecompMmx mm_0, mm_1, mm_2, mm_3, mm_4, mm_5, mm_6, mm_7;
} __attribute__((aligned(64)));

extern RECOMP_TLS struct RecompRegs g_recomp_regs;

/* The unions' own promises, checked against the block's use of them. */
_Static_assert(sizeof(RecompXmm) == 16, "RecompXmm must stay 16 bytes");
_Static_assert(sizeof(RecompMmx) == 8, "RecompMmx must stay 8 bytes");
_Static_assert(offsetof(struct RecompRegs, xmm_0) % 16 == 0,
               "xmm fields must stay 16-aligned inside the block");

#define g_ebp   g_recomp_regs.ebp
#define g_seh_ebp g_recomp_regs.seh_ebp
#define g_fs_base g_recomp_regs.fs_base
#define g_eflags g_recomp_regs.eflags
#define g_mxcsr g_recomp_regs.mxcsr
#define g_df    g_recomp_regs.df
#define g_fp_cmp g_recomp_regs.fp_cmp
#define g_fp_control_word g_recomp_regs.fp_control_word
#define g_fp_cc g_recomp_regs.fp_cc
#define g_xmm0  g_recomp_regs.xmm_0
#define g_xmm1  g_recomp_regs.xmm_1
#define g_xmm2  g_recomp_regs.xmm_2
#define g_xmm3  g_recomp_regs.xmm_3
#define g_xmm4  g_recomp_regs.xmm_4
#define g_xmm5  g_recomp_regs.xmm_5
#define g_xmm6  g_recomp_regs.xmm_6
#define g_xmm7  g_recomp_regs.xmm_7
#define g_mm0   g_recomp_regs.mm_0
#define g_mm1   g_recomp_regs.mm_1
#define g_mm2   g_recomp_regs.mm_2
#define g_mm3   g_recomp_regs.mm_3
#define g_mm4   g_recomp_regs.mm_4
#define g_mm5   g_recomp_regs.mm_5
#define g_mm6   g_recomp_regs.mm_6
#define g_mm7   g_recomp_regs.mm_7

#endif /* RECOMP_REGS_BLOCK_H */
