/* The street pause menu and its map drawn once in a wide scene (run.py). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nv2a_wide.h"
#include "widescreen_menus.h"

static uint8_t s_mem[0x400000];
uintptr_t g_xbox_mem_offset;
uint32_t g_eax, g_ecx, g_edx, g_ebx, g_esp, g_ebp, g_esi, g_edi;
int g_fp_top;
#define MEM32(a) (*(uint32_t *)((uint8_t *)g_xbox_mem_offset + (a)))
#define GARG(n)  MEM32(g_esp + 4u * (n))

static int s_marks;
static int ws_inject_words(const uint32_t *w, int n) { (void)w; (void)n; s_marks++; return 1; }
int      nv2a_wide_scene(void) { return 1; }
float    nv2a_wide_squeeze(void) { return 0.75f; }
double   pad_now(void) { return 1.0; }
uint32_t xbox_guest_ram(void) { return sizeof s_mem; }

#include "wrappers.h"

#define MENU  0x20000u
#define MODEL 0x30000u
void sub_00047690_gen(void) {}
void sub_00114A80_gen(void) {}
/* The menu's draw draws one of its parts, the model at +0x80. */
void sub_001129E0_gen(void) { g_ecx = MODEL; sub_00047690(); }

int main(void)
{
    g_xbox_mem_offset = (uintptr_t)s_mem;
    g_esp = 0x200000u;
    MEM32(MENU) = 0x001D2A00u;
    MEM32(MENU + 0x80u) = MODEL;
    g_ecx = MENU; sub_001129E0();
    g_ecx = MENU; sub_00114A80();
    printf("marks %d\n", s_marks);
    return 0;
}
