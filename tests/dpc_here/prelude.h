/* What the cuts read from the rest of kernel_bridge.c, as stand-ins. */
#include "kernel.h"
#include "xbox_memory_layout.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Guest memory: a small flat array, addressed from 0. */
static uint8_t g_mem[0x10000];
#define BRIDGE_MEM32(addr) (*(volatile uint32_t *)(g_mem + (uint32_t)(addr)))
uint32_t g_eax, g_ecx, g_edx, g_ebx, g_esi, g_edi, g_esp, g_seh_ebp;
int g_fp_top, g_fp_cmp;
uint16_t g_fp_cc;
double g_fp_stack[8];
RecompXmm g_xmm0, g_xmm1, g_xmm2, g_xmm3, g_xmm4, g_xmm5, g_xmm6, g_xmm7;
RecompMmx g_mm0, g_mm1, g_mm2, g_mm3, g_mm4, g_mm5, g_mm6, g_mm7;
#define STACK_ARG(n) ((uint32_t)BRIDGE_MEM32(g_esp + (n) * 4))
int32_t g_xbox_guest_callback_depth;

/* IRQL: one per stand-in thread, swapped by the cases. */
static KIRQL g_irql;
KIRQL xbox_KeCurrentIrql(void) { return g_irql; }
KIRQL __fastcall xbox_KfRaiseIrql(KIRQL n) { KIRQL o = g_irql; g_irql = n; return o; }
VOID __fastcall xbox_KfLowerIrql(KIRQL n) { g_irql = n; }

/* The guest lock: counted, so a case can see the drains take it. */
static int g_lock_takes, g_lock_held;
void xbox_guest_lock_acquire(void) { g_lock_takes++; g_lock_held++; }
void xbox_guest_lock_release(void) { g_lock_held--; }

/* The dispatch table holds one routine, the fake voice service. */
typedef void (*recomp_func_t)(void);
static void fake_voice_dpc(void);
static recomp_func_t recomp_lookup(uint32_t va)
{ return va == 0x001A23CDu ? fake_voice_dpc : (recomp_func_t)0; }
static recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return 0; }
