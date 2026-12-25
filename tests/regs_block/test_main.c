/* Host test for RECOMP_REGS_BLOCK (51b6be92, Review 2 finding 4):
 * the block mode gets a suite of its own, because the Android-only
 * define means no other suite ever builds this shape.
 *
 * Links the real block definition out of xbox_memory_layout.c
 * (gc-sections drop the rest of that file) and a generated-style TU
 * (gen_style.c). Checks:
 *   - the reset values on the main thread;
 *   - that the generated TU's writes -- alias forms and the direct
 *     g_xmm0 / g_mm0 spellings -- land in the same block;
 *   - that a new pthread sees the reset values, untouched by the
 *     main thread's changes, and its own writes stay its own. */
#include <stdio.h>
#include <string.h>
#include <pthread.h>

#include "xbox_memory_layout.h"

static int failures;
static int checks;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); \
    } \
} while (0)

void regs_block_gen_write(void);

static void check_resets(void)
{
    CHECK(g_fs_base == XBOX_TIB_MAIN);
    CHECK(g_eflags == 0x00000202u);
    CHECK(g_fp_control_word == 0x037Fu);
    CHECK(g_fp_cc == 0x4000u);
    CHECK(g_mxcsr == 0x1F80u);
    CHECK(g_ebp == 0 && g_seh_ebp == 0 && g_df == 0 && g_fp_cmp == 0);
    for (int i = 0; i < 2; i++) {
        CHECK(g_recomp_regs.xmm_0.q[i] == 0);
        CHECK(g_recomp_regs.xmm_7.q[i] == 0);
    }
    CHECK(g_recomp_regs.mm_0.q == 0 && g_recomp_regs.mm_7.q == 0);
}

static void *child_main(void *arg)
{
    (void)arg;
    check_resets();              /* the TLS init image, not main's copy */
    g_ebp = 0xC0FFEEu;
    g_eflags = 0x9999u;
    return NULL;
}

int main(void)
{
    check_resets();

    regs_block_gen_write();
    CHECK(g_recomp_regs.xmm_0.u[0] == 0xA5000001u);   /* g_xmm0 direct */
    CHECK(g_recomp_regs.mm_0.ud[0] == 0xB5000001u);    /* g_mm0 direct */
    CHECK(g_recomp_regs.xmm_1.u[0] == 0xA5000002u);   /* xmm1 alias */
    CHECK(g_recomp_regs.mm_1.ud[0] == 0xB5000002u);    /* mm1 alias */
    CHECK(g_ebp == 0xE5000003u);
    CHECK(g_eflags == 0x00000ED7u);
    CHECK(g_df == -1);
    CHECK(g_fs_base == 0xF5000004u);

    pthread_t th;
    CHECK(pthread_create(&th, NULL, child_main, NULL) == 0);
    CHECK(pthread_join(th, NULL) == 0);
    /* The child's writes stayed the child's. */
    CHECK(g_ebp == 0xE5000003u);
    CHECK(g_eflags == 0x00000ED7u);

    if (failures) {
        printf("regs_block: %d of %d checks FAILED\n", failures, checks);
        return 1;
    }
    printf("regs_block: all %d checks passed\n", checks);
    return 0;
}
