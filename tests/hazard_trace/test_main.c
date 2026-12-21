/* The runtime around tests/hazard_trace's stand-in generated code.
 *
 * Built by run.py with the real port/hazard_trace.c, the real
 * port/draw_behind.c, the two wrappers cut from port/recomp_manual.c
 * (sub_00013930, the draw, and sub_001912A0, KickOff), all with
 * JSRF_HAZARD_BUILD, and gen.c, which goes through the real
 * templates/runtime/recomp_types.h with -DRECOMP_HAZARD_TRACE.
 *
 * Guest memory is a 4 GB reservation with RAM at the bottom and one page of
 * the NV2A's register space mapped, as the runtime maps them, so a host
 * pointer outside guest memory and a device address both look as they do
 * in the game. The engine holds a stand-in guest lock as the game's does.
 * Each pass: the draw through the wrapper (gen.c's sub_00013930_gen), then
 * the engine's own work (gen.c's logic_*), with an interrupt's accesses and
 * another host thread's in the middle of it. One more draw after the last
 * pass makes the tracer write hazards.txt; run.py reads it. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "xbox_memory_layout.h"
#include "platform/win32_compat.h"
#include "plan.h"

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
size_t g_xbox_total_ram = RAM;
int g_test_big_pass = -1;

#define MEM32(va) (*(volatile uint32_t *)((uint8_t *)(uintptr_t)g_xbox_mem_offset + (uint32_t)(va)))

static uint32_t s_heap_next = 0x01C00000u;
uint32_t xbox_HeapAlloc(uint32_t size, uint32_t alignment)
{
    uint32_t a = (s_heap_next + alignment - 1) & ~(alignment - 1);
    s_heap_next = a + size;
    return s_heap_next <= RAM ? a : 0;
}

/* ---- kernel_bridge.c's side ---- */
static pthread_mutex_t s_gil = PTHREAD_MUTEX_INITIALIZER;
static __thread int t_holds, t_exempt, t_cb;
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
int xbox_guest_cs_held_here(void) { return 0; }
void xbox_guest_exempt_kernel_take(unsigned long *raises, unsigned long *total,
                                   unsigned *ord, unsigned long *n, int k)
{
    int i;
    *raises = 0; *total = 0;
    for (i = 0; i < k; i++) { ord[i] = 0; n[i] = 0; }
}
/* The engine is the main guest thread: no stack slice of its own. */
uint32_t xbox_current_thread_stack_top(void) { return 0; }
int xbox_guest_in_callback_here(void) { return t_cb; }
void test_callback(int on) { t_cb = on; }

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
    return (HANDLE)(uintptr_t)1;
}

/* ---- the device window and the rest recomp_types.h calls out to ---- */
static unsigned long s_mmio;
uint32_t recomp_mmio_read(uint32_t addr, unsigned size) { (void)addr; (void)size; s_mmio++; return 0; }
void recomp_mmio_write(uint32_t addr, uint32_t val, unsigned size)
{ (void)addr; (void)val; (void)size; s_mmio++; }
uint32_t recomp_atomic_add32_unaligned(void *p, uint32_t v)
{ uint32_t o; memcpy(&o, p, 4); v += o; memcpy(p, &v, 4); return o; }
uint32_t recomp_atomic_cas32_unaligned(void *p, uint32_t cmp, uint32_t val)
{ uint32_t o; memcpy(&o, p, 4); if (o == cmp) memcpy(p, &val, 4); return o; }
void xbox_nv2a_hurry(int on) { (void)on; }
void xbox_nv2a_kick(void) { }

/* ---- gen.c and the wrappers ---- */
void sub_00013930(void);
void logic_a(uint32_t i);
void logic_b(uint32_t i);
void logic_after_kick(uint32_t i);
void other_thread_touch(uint32_t i);

static void *other_main(void *v)
{
    other_thread_touch((uint32_t)(uintptr_t)v);
    return NULL;
}

static void setup_pass(int i)
{
    g_esp = E_VA;
    MEM32(E_VA) = 0x00013AB5u;              /* return address */
    MEM32(E_VA + 4) = (uint32_t)i + 1u;      /* the argument */
    g_ebp = g_seh_ebp = E_VA + 0x38u;
    g_ebx = 0xB0000000u + (uint32_t)i; g_esi = 0x51000000u + (uint32_t)i;
    g_fp_top = 5;
}

int main(int argc, char **argv)
{
    int passes = argc > 1 ? atoi(argv[1]) : 300, i;
    uint8_t *m = mmap(NULL, 1ull << 32, PROT_NONE,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (m == MAP_FAILED || mprotect(m, RAM, PROT_READ | PROT_WRITE)
        || mprotect(m + NV2A_PAGE, 0x1000, PROT_READ | PROT_WRITE)) {
        perror("guest memory");
        return 2;
    }
    if (argc > 2) g_test_big_pass = atoi(argv[2]);
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)m;
    MEM32(0x1000u + 0x18u) = 0x1000u;        /* TIB self */
    MEM32(0x1000u) = E_VA + 0x80u;           /* an SEH head on the stack */

    xbox_guest_lock_acquire();
    for (i = 0; i < passes; i++) {
        pthread_t other;
        setup_pass(i);
        sub_00013930();
        /* MAIN: the rest of this pass and the next one's logic. */
        logic_a((uint32_t)i);
        pthread_create(&other, NULL, other_main, (void *)(uintptr_t)i);
        pthread_join(other, NULL);
        logic_b((uint32_t)i);
        logic_after_kick((uint32_t)i);
    }
    /* The draw that starts pass passes + 1 writes the report. */
    setup_pass(passes);
    sub_00013930();
    xbox_guest_lock_release();
    printf("  %d passes and one more draw; %lu device-window calls\n", passes, s_mmio);
    return 0;
}
