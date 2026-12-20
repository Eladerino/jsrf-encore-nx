/* What the draw distance section of port/recomp_manual.c needs from the
 * engine, standing in for it in hooks_main.c's build (run.py puts this
 * first, then that section as the file has it, then hooks_main.c): guest
 * memory, the two registers the wrapper reads, the span check, the frame
 * counter, the clock and the stage. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GUEST_RAM 0x00210000u           /* past the scenery object's 0x100 bytes */
static uint8_t g_ram[GUEST_RAM];
static ptrdiff_t g_xbox_mem_offset;
static uint32_t g_ecx, g_esp;
#define MEM32(a) (*(uint32_t *)((uint8_t *)g_xbox_mem_offset + (uint32_t)(a)))

static int xbox_guest_span(uint32_t va, uint32_t bytes)
{
    return va >= 0x10000u && va <= GUEST_RAM && bytes <= GUEST_RAM - va;
}

static uint32_t g_flips = 1;
static uint32_t nv2a_gl_flips(void) { return g_flips; }
static double pad_now(void) { return (double)g_flips / 60.0; }
static int g_stage = 12;
static int xbox_current_stage(void) { return g_stage; }
