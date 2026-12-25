/* A generated-style TU for the regs_block suite: RECOMP_GENERATED_CODE,
 * so recomp_types.h hands it the lifter's spellings (xmm0 is a macro
 * for g_xmm0, and so on). It writes the registers three ways:
 *
 *   - the direct g_ spellings the vendored simd-locals pass emits
 *     (tools/regen/jsrf_simd_locals.py: "RecompXmm x_xmm0 = g_xmm0;"),
 *     which is the shape that stopped compiling when the block's SIMD
 *     fields were named xmm0/mm0 (Review 2, finding 1);
 *   - the alias forms the lifter itself emits (xmm1, mm1);
 *   - the plain globals (g_ebp, g_eflags, g_df, g_fs_base).
 *
 * The suite's main checks every write landed in the one block. */
#define RECOMP_GENERATED_CODE 1
#include "recomp_types.h"

void regs_block_gen_write(void)
{
    /* simd-locals shape: direct g_ spellings, out and back. */
    RecompXmm x_xmm0 = g_xmm0;
    RecompMmx x_mm0 = g_mm0;
    x_xmm0.u[0] = 0xA5000001u;
    x_mm0.ud[0] = 0xB5000001u;
    g_xmm0 = x_xmm0;
    g_mm0 = x_mm0;

    /* The lifter's own alias forms. */
    xmm1.u[0] = 0xA5000002u;
    mm1.ud[0] = 0xB5000002u;

    /* The plain globals. */
    g_ebp = 0xE5000003u;
    g_eflags = 0x00000ED7u;
    g_df = -1;
    g_fs_base = 0xF5000004u;
}
