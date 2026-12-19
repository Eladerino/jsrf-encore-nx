/* tests/hazard_trace's stand-in for the generated code.
 *
 * Compiled as a generated file is: RECOMP_GENERATED_CODE, the real
 * templates/runtime/recomp_types.h, and -DRECOMP_HAZARD_TRACE, so every
 * access below goes through the same accessor macros the lifter emits.
 * plan.h (written by run.py) names the words; run.py holds the list of
 * hazards these functions plant, and checks hazards.txt against it.
 *
 * sub_00013930_gen is the draw (EXEC). logic_a, logic_b and
 * logic_after_kick are the engine's work after it (MAIN). Every access the
 * draw makes either sets up one planted hazard or must stay out of the
 * report: its own scratch word, the stack, the TIB, device registers. */
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
#include "plan.h"

void sub_001912A0(void);       /* the KickOff wrapper, from recomp_manual.c */
void test_callback(int on);    /* test_main.c: as if an interrupt were running */
extern int g_test_big_pass;    /* test_main.c: the pass whose draw floods the table */

#define NOI __attribute__((noinline))

/* D3D's KickOff: the GPU's registers only, which are never recorded. */
NOI void sub_001912A0_gen(void)
{
    MEMW32(NV2A_PUT, MEM32(NV2A_PUT) + 4u);
}

NOI void sub_00013930_gen(void)
{
    uint32_t arg = MEM32(esp + 4), seh, x;
    RecompXmm v;
    RecompMmx mm;
    PUSH32(esp, ebx); PUSH32(esp, esi);
    MEMW32(esp - 0x20, arg);                  /* a local, on the stack */
    seh = MEM32(XBOX_FS_BASE);                /* an SEH prolog, in the TIB */
    MEMW32(XBOX_FS_BASE, esp - 0x20);
    x = MEM32(W_A) + MEM32(W_D) + MEM32(W_F) + MEM32(W_K);
    MEMW32(W_B, x + arg);
    MEMW32(W_C, arg); x += MEM32(W_C);        /* its own scratch: written, then read */
    MEMW32(W_C2, arg); x += MEM32(W_C2);
    MEMW32(W_E, arg);
    v.u[0] = x; v.u[1] = arg; v.u[2] = 3u; v.u[3] = 4u;
    XMM_STORE(W_X, v);
    v = XMM_MEM(W_U);
    XMM_STORE_LOW(W_L, v);
    MEMWD(W_Q, 1.5 * arg);
    mm.q = arg; MMX_STORE(W_M, mm);
    mm = MMX_MEM(W_N);
    memcpy((void *)XBOX_PTR(W_T), (const void *)XBOX_PTR(W_S), 32);
    memset((void *)XBOX_PTR(W_Z), 0, 16);
    (void)RECOMP_ATOMIC_ADD32(XBOX_PTR(W_R), 1u);
    MEMW32(W_G, 1u); MEMW32(W_G + 4, 2u);
    MEMW8(W_H + 1, (uint8_t)arg);
    MEMW32(MMIO_A, arg); x += MEM32(MMIO_A + 4);   /* device window */
    sub_001912A0();                           /* the draw's own KickOff */
    if (g_test_big_pass >= 0 && arg == (uint32_t)g_test_big_pass + 1u)
        memset((void *)XBOX_PTR(BIG_VA), 0, BIG_BYTES);   /* more words than the table */
    MEMW32(XBOX_FS_BASE, seh);
    POP32(esp, esi); POP32(esp, ebx);
    eax = x + mm.ud[0] + v.u[0];
    esp += 8;                                 /* ret 4 */
}

NOI void logic_a(uint32_t i)
{
    uint32_t x;
    MEMW32(W_A, i);                           /* the draw read it: kind 0 */
    x = MEM32(W_B);                           /* the draw wrote it: kind 1 */
    x += MEM32(W_D);                          /* both only read it: nothing */
    MEMW32(W_C2, x);                          /* both write it: kind 2 */
    MEMW32(W_E, x); x += MEM32(W_E);          /* kind 2, and no kind 1 after its own write */
    MEMW32(W_K, MEM32(W_K) + 1u);             /* read-modify-write: kind 0 only */
    /* The draw's stack and TIB, which mode 2 gives it copies of. */
    MEMW32(E_VA + 4, x); x += MEM32(E_VA - 0x28);
    MEMW32(XBOX_FS_BASE, x);
    /* Device registers: the window, and the GPU's. */
    x += MEM32(MMIO_A); MEMW32(MMIO_A + 4, x);
    MEMW32(NV2A_PUT + 4, x);
    /* An interrupt arriving now: not part of either side. */
    test_callback(1);
    MEMW32(W_A, x); x += MEM32(W_B);
    test_callback(0);
    eax = x;
}

NOI void logic_b(uint32_t i)
{
    RecompXmm v = XMM_ZERO();
    uint32_t x = i;
    float f;
    MEMW32(W_A, x);                           /* kind 0 again, from another function */
    f = MEMF(W_X + 8);                        /* one lane of the draw's vector store */
    x += f != 0.0f;
    MEMW32(W_U + 4, x);                       /* one lane of the draw's vector load */
    XMM_LOAD_HIGH(v, W_L);                    /* both words of its movlps */
    x += (uint32_t)SMEM64(W_Q);               /* both words of its double */
    x += MEM8(W_M + 5);                       /* the second word of its movq */
    MEMW16(W_N + 2, x);                       /* the first word of its movq read */
    MEMW32(W_S + 8, x);                       /* its memcpy's source */
    x += MEM32(W_T + 16);                     /* its memcpy's destination */
    x += MEM32(W_Z + 12);                     /* its memset */
    x += MEM32(W_R);                          /* its locked add */
    x += MEM32(W_G + 2);                      /* unaligned, across both its words */
    x += MEM16(W_H + 2);                      /* the word its byte store was in */
    xmm1 = v;
    eax = x;
}

NOI void logic_after_kick(uint32_t i)
{
    sub_001912A0();               /* in mode 2 this waits for the draw */
    MEMW32(W_F, i);               /* kind 0, but never open */
}

/* Run on a host thread of its own: never recorded. */
NOI void other_thread_touch(uint32_t i)
{
    MEMW32(W_A, i);
    eax = MEM32(W_B);
}
