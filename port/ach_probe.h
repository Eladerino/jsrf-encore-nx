/* ach_probe.h -- Achievements stage 1 PROBE: the pure pieces.
 *
 * Logging-only instrumentation for the Mixtape achievements build
 * (ACHIEVEMENTS-LIST-AND-BUILD.md, build note step 1). Everything in
 * this header is pure and host-tested (tests/ach_probe): offsets,
 * popcounts over the save flag banks, the designs-owned layout, the
 * Test Run score grids, the blank/swapped-save score and the player
 * counter delta rule. The guest-side wiring (reads, [ACHP] logging,
 * the two wraps' hooks) lives in ach_probe.c, which recomp_manual.c
 * includes at its end, the way camera_walls_guest.h is included.
 *
 * The probe is OFF unless RECOMP_ACH_PROBE=1 (options.txt reaches
 * this code as an environment variable, as with the other RECOMP_
 * keys). It never writes guest memory and changes no behaviour.
 *
 * Addresses and layouts are the build note's (US disc), cross-checked
 * at desk level against the matched decompilation units named in
 * ACH-PROBE-VERDICTS-2026-12-22.md. Two desk corrections are baked
 * in and flagged where they apply:
 *   - +0x6FF8 is NOT a "custom tag picked" byte: the decomp shows
 *     grid_6ff8[2][4][5] (func_0003A7F0/A820/A840/A870), a Test Run
 *     results grid reset by func_0003B3C0. The probe logs the raw
 *     grid and the byte, never as a tag flag.
 *   - The Test Run entries at +0x2A9C are 8-byte records
 *     (func_0003A690: entries_2a9c[16][4][5] of {int value; u8
 *     bytes[3]}), with parallel int grids at +0x6A58, +0x6F58
 *     (defaults, from the table at 0x1EFE68) and +0x6FF8. Which of
 *     these carries the rank is a live-probe question, so the probe
 *     counts 5s in all of them.
 */
#ifndef ACH_PROBE_H
#define ACH_PROBE_H

#include <stdint.h>
#include <stddef.h>

/* ---- guest addresses and save-block offsets (build note) ---------- */

#define ACHP_SAVE_VA        0x001EFFB0u  /* data_001EFFB0: save/flag object */
#define ACHP_OFF_CHAPTER    0x04u        /* chapter (save +0x00) */
#define ACHP_OFF_PLAYFRAMES 0x10u        /* play time in frames (save +0x0C) */
#define ACHP_OFF_BANK1      0x18u        /* flag bank 1 (512 bits) */
#define ACHP_OFF_BANK2      0x58u        /* flag bank 2 (512 bits) */
#define ACHP_OFF_BANK3      0x98u        /* flag bank 3 (512 bits): the
                                          * "special flags" of the build
                                          * note (bits_98, func_00039B50) */
#define ACHP_OFF_BANK0      0x6A14u      /* flag bank 0 (512 bits) */
#define ACHP_OFF_DESIGNS    0xF8u        /* designs owned, 256 bits
                                          * (bits_f8, func_00039E80) */
#define ACHP_OFF_TESTRUN    0x2A9Cu      /* entries_2a9c[16][4][5] */
#define ACHP_OFF_TR_VALUES  0x6A58u      /* values_6a58[16][4][5] */
#define ACHP_OFF_TR_GRID_LO 0x6F58u      /* grid_6f58[2][4][5] */
#define ACHP_OFF_TR_GRID_HI 0x6FF8u      /* grid_6ff8[2][4][5] -- NOT a
                                          * custom-tag byte (see above) */
#define ACHP_SAVE_SPAN      0x7100u      /* through grid_6ff8's end */

/* Flag indices inside bank 3 (the ranges the probe reports). */
#define ACHP_TAPES_FIRST    0u           /* Mystery Tapes: 0..12 */
#define ACHP_TAPES_COUNT    13u
#define ACHP_CHAL_FIRST     0xC0u        /* street challenges (probe):
                                          * 0xC0..0x100 inclusive = 65 */
#define ACHP_CHAL_COUNT     65u
#define ACHP_TUT_FIRST      0x1A0u       /* tutorials (probe): 0x1A0..0x1AC,
                                          * paired unlocks at 0x180..0x18C
                                          * (func_00075490) */
#define ACHP_TUT_COUNT      13u
#define ACHP_TUT_UNLOCK     0x180u

/* Designs: index = group * 28 + item (func_0003A2B0), five size
 * groups of 28 = 140 used of the 256 bits at +0xF8. */
#define ACHP_DESIGN_GROUPS  5u
#define ACHP_DESIGN_PER     28u
#define ACHP_DESIGN_USED    140u
#define ACHP_DESIGN_BITS    256u

/* Test Run: 16 stages x 4 kinds x 5 slots. */
#define ACHP_TR_STAGES      16u
#define ACHP_TR_KINDS       4u
#define ACHP_TR_SLOTS       5u
#define ACHP_TR_COUNT       (ACHP_TR_STAGES * ACHP_TR_KINDS * ACHP_TR_SLOTS)
#define ACHP_TR_ENTRY_SIZE  8u           /* { int value; u8 bytes[3]; pad } */

/* Player object counters (build note; the object must span 0x10B8
 * for these, where Encore's HUD check LK_CHR_NEED is 0xFE0 today --
 * the probe does its own span check and never widens the HUD's). */
#define ACHP_PLAYER_SPAN    0x10B8u
#define ACHP_P_STATE        0xE50u
#define ACHP_P_SKATER       0xFBCu
#define ACHP_P_COMBO        0x1050u
#define ACHP_P_GRIND        0x1060u
#define ACHP_P_WALLRIDES    0x1074u
#define ACHP_P_POLE         0x107Cu
#define ACHP_P_PIPEAIRS     0x10A8u
#define ACHP_P_HANDPLANTS   0x10B0u
#define ACHP_P_TEAM         0xC9Cu       /* spray team/design word */
#define ACHP_P_COLOUR       0xCA0u       /* spray colour word */

/* Game manager variable 459 (0x1CB): the credits/runtime mark.
 * Game object at 0x22FCE0; vars at +0x7868 + 4*idx (the GMVAR site). */
#define ACHP_GM_PTR         0x0022FCE0u
#define ACHP_GM_VARS        0x7868u
#define ACHP_GM_CREDITS     459u

/* ---- pure helpers -------------------------------------------------- */

static inline unsigned achp_popcount32(uint32_t w)
{
    w -= (w >> 1) & 0x55555555u;
    w = (w & 0x33333333u) + ((w >> 2) & 0x33333333u);
    w = (w + (w >> 4)) & 0x0F0F0F0Fu;
    return (w * 0x01010101u) >> 24;
}

/* Set bits of bank words (512 bits = 16 words) in [first, first+count). */
static inline unsigned achp_range_popcount(const uint32_t *words,
                                           unsigned first, unsigned count)
{
    unsigned n = 0, i;
    for (i = 0; i < count; i++) {
        unsigned idx = first + i;
        if (idx >= 512u) break;
        n += (words[idx >> 5] >> (idx & 31u)) & 1u;
    }
    return n;
}

static inline unsigned achp_bank_popcount(const uint32_t *words)
{
    unsigned n = 0, i;
    for (i = 0; i < 16u; i++) n += achp_popcount32(words[i]);
    return n;
}

/* Designs owned at +0xF8: total over the 140 used bits, and per
 * size group (group g covers bits g*28 .. g*28+27). */
static inline unsigned achp_designs_total(const uint32_t *words)
{
    return achp_range_popcount(words, 0, ACHP_DESIGN_USED);
}

static inline unsigned achp_designs_group(const uint32_t *words, unsigned group)
{
    if (group >= ACHP_DESIGN_GROUPS) return 0;
    return achp_range_popcount(words, group * ACHP_DESIGN_PER, ACHP_DESIGN_PER);
}

/* One Test Run entry as the probe reads it. */
typedef struct {
    int32_t value;
    uint8_t bytes[3];
} achp_tr_entry;

/* Count, over the 320 entries: entries whose value is 5, entries
 * with any of the 3 bytes equal to 5, and the maximum value. Which
 * representation carries JET (rank 5) is what the live probe settles;
 * the default table never holds a 5 in any of them (build note). */
static inline void achp_tr_stats(const achp_tr_entry *e, unsigned n,
                                 unsigned *value5, unsigned *byte5,
                                 int32_t *max_value)
{
    unsigned v5 = 0, b5 = 0, i;
    int32_t mx = 0;
    for (i = 0; i < n; i++) {
        if (e[i].value == 5) v5++;
        if (e[i].bytes[0] == 5 || e[i].bytes[1] == 5 || e[i].bytes[2] == 5) b5++;
        if (i == 0 || e[i].value > mx) mx = e[i].value;
    }
    if (value5) *value5 = v5;
    if (byte5) *byte5 = b5;
    if (max_value) *max_value = mx;
}

static inline void achp_grid_stats(const int32_t *v, unsigned n,
                                   unsigned *count5, int32_t *max_value)
{
    unsigned c5 = 0, i;
    int32_t mx = 0;
    for (i = 0; i < n; i++) {
        if (v[i] == 5) c5++;
        if (i == 0 || v[i] > mx) mx = v[i];
    }
    if (count5) *count5 = c5;
    if (max_value) *max_value = mx;
}

/* The blank/swapped-save score: how many of the watched save fields
 * read as their fresh/zero state. The game swaps the save block for
 * a blank one during Test Runs and tutorials (func_0003B420 /
 * func_0003B640 / func_0003B790: save at +4, 0x3508 bytes, backup at
 * +0x350C), so a fully blank read is the swapped block, never a real
 * save reset. Score == fields means blank. The probe treats a blank
 * block as SWAPPED and never as data. */
typedef struct {
    uint32_t chapter;
    uint32_t play_frames;
    uint32_t bank_words[4][16];
    uint32_t design_words[8];
    uint32_t tr_value5, tr_byte5;
    int32_t  tr_max;
} achp_save_view;

#define ACHP_BLANK_FIELDS 7u
static inline unsigned achp_blank_score(const achp_save_view *v)
{
    unsigned s = 0, b, i;
    int banks_zero = 1, designs_zero = 1;
    for (b = 0; b < 4u; b++)
        for (i = 0; i < 16u; i++)
            if (v->bank_words[b][i]) banks_zero = 0;
    for (i = 0; i < 8u; i++)
        if (v->design_words[i]) designs_zero = 0;
    if (v->chapter == 0) s++;
    if (v->play_frames == 0) s++;
    if (banks_zero) s++;
    if (designs_zero) s++;
    if (v->tr_value5 == 0) s++;
    if (v->tr_byte5 == 0) s++;
    if (v->tr_max == 0) s++;
    return s;
}

static inline int achp_save_blank(const achp_save_view *v)
{
    return achp_blank_score(v) == ACHP_BLANK_FIELDS;
}

/* Player counter delta rule (build note: the game clears the
 * counters itself, func_0007FDA0): a rise is progress, a drop is a
 * reset and credits nothing. Returns the credited rise. */
static inline uint32_t achp_counter_delta(uint32_t before, uint32_t after)
{
    return after >= before ? after - before : 0;
}

#endif /* ACH_PROBE_H */
