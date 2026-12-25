/* Host tests for the achievements guest wiring's player-pointer
 * lifetime (rows 1014, 1026, 1039): the real ach_probe.c +
 * ach_runtime.c, included the way recomp_manual.c includes them,
 * over a fake guest space whose player pages can be unmapped
 * mid-test to simulate a stage teardown, with the real
 * xbox_memory_layout.h checks (span, and the page-readable bitmap
 * the kernel paths feed). Proves:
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
 *   - row 1039 (b) (was row 1026 check 1): while a mission load is
 *     in progress the camera wrap's re-point (ach_player_set)
 *     refuses the address dropped at load begin while its pages
 *     are still gone, for as many frames as the load takes -- no
 *     flow step closes the window; a new player (a different
 *     address, or the same address committed again) is accepted
 *     and closes it;
 *   - row 1039 (a) (was row 1026 check 2): a kernel free whose
 *     range overlaps the player object (ach_player_free_hook,
 *     watching the whole ACHP_PLAYER_SPAN) drops the pointer --
 *     including a free of only the second page, the case that
 *     still faulted under the first-page watch -- and frees that
 *     only touch its edges do not;
 *   - row 1039 (c): a protect to PAGE_NOACCESS over the player's
 *     second page drops the pointer through the hook, and even
 *     with the pointer forced back the readers refuse, because
 *     the span is not readable; a readable protect sets the pages
 *     back and the ticks read again;
 *   - the bitmap's own edges: a page the span only touches counts,
 *     a page past the object does not.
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
#include "xbox_memory_layout.h"   /* the real span + page-readable bitmap */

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
/* The layout header's storage, over the fake RAM: the run's RAM
 * size, and the page-taken bitmap (zero-filled: no page taken away
 * yet, as in the real build). The sim helpers below keep the
 * bitmap in step with the fake pages, the way the real kernel
 * paths feed it. */
size_t g_xbox_total_ram = FAKE_RAM;
uint8_t g_xbox_page_taken[XBOX_GUEST_MAX_PAGES / 8u];
static unsigned s_game_frames;   /* ach_runtime.c's log lines read it */
static char s_ledger_path[512];
static const char *grfi_ledger_path(void) { return s_ledger_path; }

#include "ach_probe.c"
#include "ach_runtime.c"

/* ---- the fake kernel ------------------------------------------------
 * What the real memory paths do to a range: the pages change access
 * (mprotect, whole pages inside the range for a take-away, the
 * range rounded out for a grant -- the test's ranges are
 * page-aligned, so the two agree), the bitmap is told, and the free
 * hook is told. The kernel's real order is clear-before-take-away
 * (review 3); the sim's pages are only ever touched by the test
 * itself, so the order is invisible here and the three are simply
 * kept in step. */
static void sim_decommit(uint32_t va, uint32_t len)
{
    uintptr_t lo = (va + 0xFFFu) & ~(uintptr_t)0xFFFu;
    uintptr_t hi = (va + len) & ~(uintptr_t)0xFFFu;
    if (hi > lo) mprotect(s_fake + lo, hi - lo, PROT_NONE);
    xbox_guest_pages_mark(va, len, 0);
    ach_player_free_hook(va, len);
}
static void sim_protect_noaccess(uint32_t va, uint32_t len)
{
    /* xbox_MmSetAddressProtect to PAGE_NOACCESS, as it now runs:
     * the protect, the bitmap, the hook. */
    mprotect(s_fake + (va & ~0xFFFu), (len + 0xFFFu) & ~0xFFFu, PROT_NONE);
    xbox_guest_pages_mark(va, len, 0);
    ach_player_free_hook(va, len);
}
static void sim_commit(uint32_t va, uint32_t len)
{
    mprotect(s_fake + (va & ~0xFFFu), (len + 0xFFFu) & ~0xFFFu,
             PROT_READ | PROT_WRITE);
    xbox_guest_pages_mark(va, len, 1);
}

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
    sim_decommit(PLAYER_A, 0x2000);   /* the old stage's pages go away */
    CHECK(xbox_guest_readable(PLAYER_A, ACHP_PLAYER_SPAN) == 0);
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

    /* 5: row 1039 (b) -- a mission load begins (mission_hook's
     * ach_load_begin, stage_note's ach_player_invalidate) and the
     * camera wrap, still running with the old stage's camera, tries
     * to re-point the player it just lost. The store is the address
     * dropped at load begin and its pages are still gone (step 2's
     * decommit), so ach_player_set refuses it -- and keeps refusing
     * it across 120 frames of Now Loading, because no flow step
     * closes the window. A new player ends it. */
    ach_player_set(PLAYER_A);            /* flag down: the store lands */
    CHECK(s_player_va == PLAYER_A);
    CHECK(ach_load_in_progress() == 0);
    ach_load_begin();
    CHECK(ach_load_in_progress() != 0);
    ach_player_invalidate();
    CHECK(s_player_va == 0);
    ach_player_set(PLAYER_A);            /* the stale camera's store */
    CHECK(s_player_va == 0);             /* refused: still no player */
    CHECK(ach_load_in_progress() != 0);  /* and the window is open */
    capture_reset();
    for (i = 0; i < 120; i++) tick_pair();
    CHECK(strstr(capture_read(), "[ACHP] player") == NULL);
    ach_player_set(PLAYER_A);            /* the stale camera, later */
    CHECK(s_player_va == 0);             /* still refused */
    CHECK(ach_load_in_progress() != 0);
    put32(PLAYER_B + ACHP_P_SKATER, 11); /* the new stage's character:
                                          * the probe logs on a change,
                                          * and B still reads skater 9
                                          * from steps 3-4 */
    ach_player_set(PLAYER_B);            /* a NEW player: accepted */
    CHECK(s_player_va == PLAYER_B);
    CHECK(ach_load_in_progress() == 0);  /* and the window closes */
    capture_reset();
    for (i = 0; i < 60; i++) tick_pair();
    CHECK(strstr(capture_read(), "skater 11") != NULL);

    /* 5b: the allocator hands the new stage's player the OLD
     * address. While its pages are gone the stale store is still
     * refused; once the address is committed again, the same store
     * is the new player standing there, and it lands. */
    ach_load_begin();                    /* the current player is B */
    CHECK(ach_load_in_progress() != 0);
    ach_player_invalidate();
    CHECK(s_player_va == 0);
    sim_decommit(PLAYER_B, 0x2000);      /* B's pages go with the stage */
    ach_player_set(PLAYER_B);            /* stale camera, same address */
    CHECK(s_player_va == 0);             /* refused while they are gone */
    sim_commit(PLAYER_B, 0x2000);        /* the address is used again */
    put32(PLAYER_B + ACHP_P_SKATER, 13); /* a new player stands there */
    ach_player_set(PLAYER_B);            /* the new stage's camera, early */
    CHECK(s_player_va == 0);             /* review 3: the old address waits for play */
    CHECK(ach_load_in_progress() != 0);
    ach_load_flow_step(93u, 200.0);      /* the flow leaves play for the load */
    CHECK(ach_load_in_progress() != 0);
    ach_load_flow_step(15u, 203.0);      /* and comes back: the window ends */
    CHECK(ach_load_in_progress() == 0);
    ach_player_set(PLAYER_B);            /* the new stage's camera */
    CHECK(s_player_va == PLAYER_B);      /* accepted */
    CHECK(ach_load_in_progress() == 0);
    capture_reset();
    for (i = 0; i < 60; i++) tick_pair();
    CHECK(strstr(capture_read(), "skater 13") != NULL);

    /* 5c: review 3 (e9efe83 #1) -- the double load begin, the
     * review's own reproduction. mission_hook calls ach_load_begin
     * for both halves of a mission load (.bin, then .dat), and
     * stage_note's invalidate lands between them: the second begin
     * used to re-read the pointer as 0 and overwrite the remembered
     * dropped player with it, so the stale camera's store of the
     * old player was accepted and closed the window. */
    ach_player_set(PLAYER_A);            /* the store lands (no window) */
    CHECK(s_player_va == PLAYER_A);
    ach_load_begin();
    CHECK(ach_load_in_progress() != 0);
    ach_player_invalidate();             /* stage_note, between the halves */
    CHECK(s_player_va == 0);
    ach_load_begin();                    /* the .dat half: must not forget A */
    CHECK(ach_load_in_progress() != 0);
    sim_decommit(PLAYER_A, 0x2000);      /* A's pages go (already gone) */
    ach_player_set(PLAYER_A);            /* the stale camera's store */
    CHECK(s_player_va == 0);             /* refused: A is still the dropped one */
    CHECK(ach_load_in_progress() != 0);  /* and the window is still open */
    ach_player_set(PLAYER_B);            /* a new player ends it */
    CHECK(s_player_va == PLAYER_B);
    CHECK(ach_load_in_progress() == 0);

    /* 5d: review 3 (e9efe83 #2) -- Brandon's 0.2.34 map jumps. One
     * frame after load begin the camera re-stores the old player while
     * its pages are still mapped. That store used to pass the page
     * check and close the window; now it is refused until the flow has
     * left play and come back. */
    ach_load_begin();                    /* the current player is B */
    CHECK(ach_load_in_progress() != 0);
    ach_load_flow_step(15u, 300.0);      /* still in play the step after */
    CHECK(xbox_guest_readable(PLAYER_B, ACHP_PLAYER_SPAN) == 1);
    ach_player_set(PLAYER_B);            /* the stale camera, pages mapped */
    CHECK(ach_load_in_progress() != 0);  /* refused: the window stays open */
    ach_load_flow_step(93u, 300.1);
    ach_load_flow_step(15u, 302.0);
    CHECK(ach_load_in_progress() == 0);

    /* 5e: a load the flow never leaves play for: the window closes
     * after the grace in play, so achievements do not stop silently. */
    ach_player_set(PLAYER_B);
    ach_load_begin();
    ach_load_flow_step(15u, 400.0);
    ach_load_flow_step(15u, 405.0);
    CHECK(ach_load_in_progress() != 0);
    ach_load_flow_step(15u, 410.5);
    CHECK(ach_load_in_progress() == 0);
    ach_load_flow_step(15u, 411.0);      /* a step with no window: nothing */
    CHECK(ach_load_in_progress() == 0);

    /* 6: row 1039 (a) -- a free overlapping the player object
     * drops the pointer (what the kernel paths call); a free that
     * ends exactly where the object starts, or starts exactly
     * where it ends (PLAYER_B + ACHP_PLAYER_SPAN), leaves it
     * alone; a zero size unmaps nothing and drops nothing. */
    ach_player_free_hook(PLAYER_B + ACHP_PLAYER_SPAN, 0x1000u);   /* starts at the end */
    CHECK(s_player_va == PLAYER_B);
    ach_player_free_hook(PLAYER_B - 0x1000u, 0x1000u);   /* ends at the start */
    CHECK(s_player_va == PLAYER_B);
    ach_player_free_hook(PLAYER_B + 0x800u, 0x1000u);    /* overlaps the object */
    CHECK(s_player_va == 0);
    ach_player_set(PLAYER_B);
    CHECK(s_player_va == PLAYER_B);
    ach_player_free_hook(PLAYER_B - 0x800u, 0x1000u);    /* overlaps from below */
    CHECK(s_player_va == 0);
    ach_player_set(PLAYER_B);
    CHECK(s_player_va == PLAYER_B);
    ach_player_free_hook(PLAYER_B, 0);                   /* a zero size */
    CHECK(s_player_va == PLAYER_B);

    /* 7: row 1039 (a), the review's reproduction -- only the
     * player's SECOND page is freed. The first-page watch
     * ([va, va + 0x1000)) left the pointer standing, and the tick
     * died on the grind read at +0x1060 in the unmapped page. The
     * whole-span watch drops it. */
    CHECK(mprotect(s_fake + PLAYER_B + 0x1000, 0x1000, PROT_NONE) == 0);
    ach_player_free_hook(PLAYER_B + 0x1000u, 0x1000u);
    CHECK(s_player_va == 0);
    capture_reset();
    for (i = 0; i < 60; i++) tick_pair();   /* the old watch died here */
    CHECK(strstr(capture_read(), "[ACHP] player") == NULL);
    CHECK(mprotect(s_fake + PLAYER_B, 0x2000, PROT_READ | PROT_WRITE) == 0);
    ach_player_set(PLAYER_B);
    CHECK(s_player_va == PLAYER_B);

    /* 8: row 1039 (c) -- a protect to PAGE_NOACCESS over the
     * player's second page, run the way xbox_MmSetAddressProtect
     * now runs it (protect, bitmap, hook). The hook drops the
     * pointer; and with the pointer forced back -- a drop somehow
     * missed -- the readers still refuse, because the span is not
     * readable. A readable protect sets the pages back. */
    sim_protect_noaccess(PLAYER_B + 0x1000u, 0x1000u);
    CHECK(s_player_va == 0);
    s_player_va = PLAYER_B;              /* a drop somehow missed */
    capture_reset();
    for (i = 0; i < 60; i++) tick_pair();   /* no read, no fault */
    CHECK(strstr(capture_read(), "[ACHP] player") == NULL);
    CHECK(xbox_guest_readable(PLAYER_B, ACHP_PLAYER_SPAN) == 0);
    sim_commit(PLAYER_B + 0x1000u, 0x1000u);
    CHECK(xbox_guest_readable(PLAYER_B, ACHP_PLAYER_SPAN) == 1);
    put32(PLAYER_B + ACHP_P_SKATER, 17);
    capture_reset();
    for (i = 0; i < 60; i++) tick_pair();
    CHECK(strstr(capture_read(), "skater 17") != NULL);

    /* 9: the bitmap's own edges. A clear of the page the span only
     * touches (its last bytes live in the second page) closes the
     * span; a clear of a page past the object does not. */
    CHECK(xbox_guest_readable(PLAYER_B, ACHP_PLAYER_SPAN) == 1);
    xbox_guest_pages_mark(PLAYER_B + ACHP_PLAYER_SPAN, 0x1000u, 0);
    CHECK(xbox_guest_readable(PLAYER_B, ACHP_PLAYER_SPAN) == 0);
    xbox_guest_pages_mark(PLAYER_B + ACHP_PLAYER_SPAN, 0x1000u, 1);
    CHECK(xbox_guest_readable(PLAYER_B, ACHP_PLAYER_SPAN) == 1);
    xbox_guest_pages_mark(PLAYER_B + 0x2000u, 0x1000u, 0);
    CHECK(xbox_guest_readable(PLAYER_B, ACHP_PLAYER_SPAN) == 1);
    xbox_guest_pages_mark(PLAYER_B + 0x2000u, 0x1000u, 1);
    CHECK(xbox_guest_readable(0, 4) == 0);
    CHECK(xbox_guest_readable(PLAYER_B, 0) == 1);

    if (fails) { fprintf(stderr, "ach_tick: %d failures\n", fails); return 1; }
    printf("ach_tick: all checks passed\n");
    return 0;
}
