/* Host tests for the achievements guest wiring's player-pointer
 * lifetime (row 1014): the real ach_probe.c + ach_runtime.c,
 * included the way recomp_manual.c includes them, over a fake
 * guest space whose player pages can be unmapped mid-test to
 * simulate a stage teardown. Proves:
 *   - with s_player_va pointing at a live player, the ticks read it;
 *   - ach_player_invalidate() -- what stage_note calls when a stage
 *     load begins -- zeroes the pointer, and the ticks then read
 *     nothing: they survive the player pages being unmapped, which
 *     the span range check alone cannot prevent (it still passes
 *     on the dead pointer; that is the diagnosis's whole point);
 *   - re-pointing the pointer (the camera wrap's job when play
 *     resumes in the new stage) makes the ticks read again;
 *   - the probe's spot read takes the same guard: invalidated, it
 *     logs the no-skater sentinel instead of the player's pages;
 *   - row 1026 check 1: while a mission load is in progress the
 *     camera wrap's re-point (ach_player_set) refuses to store, so
 *     a stale camera cannot resurrect the pointer mid-load; the
 *     first flow step (ach_load_step) re-opens the gate;
 *   - row 1026 check 2: a kernel free whose range overlaps the
 *     player page (ach_player_free_hook) drops the pointer, and
 *     frees that only touch its edges do not.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <sys/mman.h>
#include <unistd.h>

#include "ach_probe.h"
#include "achievements.h"
#include "graffiti_import.h"   /* grfi_ledger_entry, GRFI_SLOTS, grfi_ledger_read */

/* ---- the recomp_manual.c surroundings the wiring expects -------- */
typedef void (*recomp_func_t)(void);

#define FAKE_RAM 0x800000u
static uint8_t *s_fake;
ptrdiff_t g_xbox_mem_offset;
static uint32_t s_player_va;
static volatile int s_hud_area_stage = -1;
static volatile int s_cheat_no_damage, s_cheat_stage_unlock,
    s_cheat_btn_health, s_cheat_btn_cans;
static recomp_func_t s_tags_total_fn, s_tags_done_fn;
#define HUD_TAGS_TOTAL_FN 0x0003E760u
#define HUD_TAGS_DONE_FN  0x0003E7A0u
static int32_t hud_tags_getter_call(recomp_func_t fn, uint32_t fnaddr,
                                    int has_arg, uint32_t arg)
{ (void)fn; (void)fnaddr; (void)has_arg; (void)arg; return -1; }
uint32_t g_eax, g_ecx, g_edx, g_ebx, g_esp, g_ebp, g_esi, g_edi;
int g_fp_top;
#define MEMW32(va, v) (*(uint32_t *)((uint8_t *)g_xbox_mem_offset + (va)) = (uint32_t)(v))
static recomp_func_t recomp_lookup(uint32_t fnaddr) { (void)fnaddr; return NULL; }
static double s_now = 1000.0;
static double jsrf_now(void) { return s_now; }
/* The real check (xbox_memory_layout.h) is a pure range test against
 * the RAM extent: it cannot see unmapped pages. Mirrored as such. */
static int xbox_guest_span(uint32_t va, uint32_t bytes)
{
    return va >= 0x10000u && va <= FAKE_RAM && bytes <= FAKE_RAM - va;
}
static char s_ledger_path[512];
static const char *grfi_ledger_path(void) { return s_ledger_path; }

#include "ach_probe.c"
#include "ach_runtime.c"

/* ---- the test ---------------------------------------------------- */

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

#define PLAYER_A 0x380000u   /* page-aligned inside the fake space */
#define PLAYER_B 0x400000u

static char s_cap_path[512];
static char s_cap[65536];

static void put32(uint32_t va, uint32_t v) { *(uint32_t *)(s_fake + va) = v; }
static void putf(uint32_t va, float f) { memcpy(s_fake + va, &f, 4); }

static void capture_reset(void)
{
    fflush(stderr);
    freopen(s_cap_path, "w", stderr);
}
static const char *capture_read(void)
{
    FILE *f;
    size_t n;
    fflush(stderr);
    f = fopen(s_cap_path, "r");
    n = f ? fread(s_cap, 1, sizeof s_cap - 1, f) : 0;
    if (f) fclose(f);
    s_cap[n] = 0;
    return s_cap;
}

/* One frame of the real loop (recomp_manual.c calls both ticks). */
static void tick_pair(void)
{
    ach_probe_tick();
    ach_runtime_tick();
    s_now += 0.05;
}

int main(void)
{
    char dir[] = "/tmp/achtickXXXXXX";
    int i;

    setenv("RECOMP_ACH_PROBE", "1", 1);
    setenv("RECOMP_ACHIEVEMENTS", "1", 1);
    CHECK(mkdtemp(dir) != NULL);
    snprintf(s_ledger_path, sizeof s_ledger_path, "%s/ledger.txt", dir);
    snprintf(s_cap_path, sizeof s_cap_path, "%s/stderr.txt", dir);

    s_fake = mmap(NULL, FAKE_RAM, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(s_fake != MAP_FAILED);
    if (s_fake == MAP_FAILED) return 1;
    g_xbox_mem_offset = (ptrdiff_t)s_fake;

    /* the game manager pointer the credits read follows (vars zero) */
    put32(ACHP_GM_PTR, 0x300000u);
    /* two player objects: skater ids and grind seconds as the game
     * keeps them (the counters read as float seconds) */
    put32(PLAYER_A + ACHP_P_SKATER, 7);
    putf(PLAYER_A + ACHP_P_GRIND, 12.5f);
    put32(PLAYER_A + ACHP_P_COMBO, 1);
    put32(PLAYER_B + ACHP_P_SKATER, 9);
    putf(PLAYER_B + ACHP_P_GRIND, 3.25f);

    capture_reset();

    /* 1: the spawn hook's state -- a live player, read by the ticks */
    s_player_va = PLAYER_A;
    for (i = 0; i < 60; i++) tick_pair();
    CHECK(strstr(capture_read(), "skater 7") != NULL);

    /* 2: a stage load begins -- the hook stage_note calls -- and the
     * old stage's pages go away. The range check still passes on the
     * dead pointer; only the invalidation keeps the ticks off it. */
    ach_player_invalidate();
    CHECK(s_player_va == 0);
    CHECK(xbox_guest_span(PLAYER_A, ACHP_PLAYER_SPAN) == 1);
    CHECK(mprotect(s_fake + PLAYER_A, 0x2000, PROT_NONE) == 0);
    capture_reset();
    for (i = 0; i < 120; i++) tick_pair();   /* any read of A faults here */
    CHECK(strstr(capture_read(), "[ACHP] player") == NULL);

    /* 3: play resumes in the new stage; the camera wrap re-points */
    s_player_va = PLAYER_B;
    capture_reset();
    for (i = 0; i < 60; i++) tick_pair();
    CHECK(strstr(capture_read(), "skater 9") != NULL);

    /* 4: the probe's spot read (ach_probe.c) on the same guard */
    capture_reset();
    ach_probe_spot(0x115Eu);
    CHECK(strstr(capture_read(), "skater 9") != NULL);
    ach_player_invalidate();
    capture_reset();
    ach_probe_spot(0x115Eu);
    CHECK(strstr(capture_read(), "skater 4294967295") != NULL);

    /* 5: row 1026 check 1 -- a mission load begins (mission_hook's
     * ach_load_begin, stage_note's ach_player_invalidate) and the
     * camera wrap, still running with the old stage's camera, tries
     * to re-point the player it just lost: ach_player_set refuses
     * while the load flag is up, so the ticks stay off player A's
     * pages -- still PROT_NONE from step 2, so a read would fault.
     * The first flow step of the new stage drops the flag and the
     * new stage's player can be pointed at again. */
    ach_player_set(PLAYER_A);            /* flag down: the store lands */
    CHECK(s_player_va == PLAYER_A);
    CHECK(ach_load_in_progress() == 0);
    ach_load_begin();
    CHECK(ach_load_in_progress() != 0);
    ach_player_invalidate();
    CHECK(s_player_va == 0);
    ach_player_set(PLAYER_A);            /* the stale camera's store */
    CHECK(s_player_va == 0);             /* refused: still no player */
    capture_reset();
    for (i = 0; i < 120; i++) tick_pair();
    CHECK(strstr(capture_read(), "[ACHP] player") == NULL);
    ach_load_step();                     /* first flow step, new stage */
    CHECK(ach_load_in_progress() == 0);
    put32(PLAYER_B + ACHP_P_SKATER, 11); /* the new stage's character:
                                          * the probe logs on a change,
                                          * and B still reads skater 9
                                          * from steps 3-4 */
    ach_player_set(PLAYER_B);
    CHECK(s_player_va == PLAYER_B);
    capture_reset();
    for (i = 0; i < 60; i++) tick_pair();
    CHECK(strstr(capture_read(), "skater 11") != NULL);

    /* 6: row 1026 check 2 -- a free overlapping the player's page
     * drops the pointer (what the kernel free paths call); frees
     * that end exactly where the page starts, or start exactly
     * where it ends, leave it alone. */
    ach_player_free_hook(PLAYER_B + 0x1000u, 0x1000u);   /* starts at the end */
    CHECK(s_player_va == PLAYER_B);
    ach_player_free_hook(PLAYER_B - 0x1000u, 0x1000u);   /* ends at the start */
    CHECK(s_player_va == PLAYER_B);
    ach_player_free_hook(PLAYER_B + 0x800u, 0x1000u);    /* overlaps the page */
    CHECK(s_player_va == 0);
    ach_player_set(PLAYER_B);
    CHECK(s_player_va == PLAYER_B);
    ach_player_free_hook(PLAYER_B - 0x800u, 0x1000u);    /* overlaps from below */
    CHECK(s_player_va == 0);

    if (fails) { fprintf(stderr, "ach_tick: %d failures\n", fails); return 1; }
    printf("ach_tick: all checks passed\n");
    return 0;
}
