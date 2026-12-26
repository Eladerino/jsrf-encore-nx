/* Settings presets (the DISPLAY page's PRESETS rows): a small set of
 * one-tap bundles over EXISTING settings, applied through the rows'
 * own setters, so a preset change lives, persists and resets exactly
 * like the same changes made by hand. Encore's own set, in the shape
 * spriteice/JSRF-PC's presets suggested (credit: spriteice for the
 * shape; the bundles and values are Encore's, tuned to what these
 * settings actually do here).
 *
 * The table is the whole design. A preset writes exactly its row of
 * the table, in setting order, and nothing else:
 *
 *   setting        PERFORMANCE  BALANCED  QUALITY
 *   render scale   1X           AUTO      MAX
 *   anisotropy     2X           4X        16X
 *   post AA        off          on        on
 *   sharpen        off          LOW       MED
 *   precise depth  off          off       on (RESTART)
 *   fast_gpu       on           on        on
 *   auto GPU budget 11 MS       14 MS     20 MS
 *
 * fast_gpu is on in all three: it is a pacing mechanism, not a quality
 * trade, and no preset here is a compatibility mode. Precise depth is
 * QUALITY's alone: it doubles the depth memory, which is a quality
 * spend, not a speed one. The auto-scale budget only bites while
 * RENDER SCALE is AUTO (BALANCED); it is still written by the other
 * two, so switching back to AUTO finds the preset's budget, not a
 * leftover.
 *
 * The values below are abstract (a scale is PSET_SCALE_*, the budget
 * is an index into the row's own choices); the menu's glue turns them
 * into each platform's setter arguments. Pure data plus one apply
 * walk, so a test can record exactly what a preset writes
 * (tests/menu_pages). There is no preset RESET row: RESET ALL
 * SETTINGS on the FILE page already does that job, and a second one
 * would only disagree with it. */
#ifndef JSRF_SETTINGS_PRESETS_H
#define JSRF_SETTINGS_PRESETS_H

#ifdef __cplusplus
extern "C" {
#endif

enum { PRESET_PERFORMANCE, PRESET_BALANCED, PRESET_QUALITY, PRESET_COUNT };

static const char *const k_preset_names[PRESET_COUNT] = {
    "PERFORMANCE", "BALANCED", "QUALITY",
};

/* The settings a preset bundles, in the order it writes them. */
enum {
    PSET_SCALE,        /* abstract: PSET_SCALE_* below */
    PSET_ANISO,        /* index into OFF, 2X, 4X, 8X, 16X */
    PSET_POST_AA,      /* 0 off, 1 on */
    PSET_SHARPEN,      /* index into OFF, LOW, MED, HIGH */
    PSET_PRECISE_DEPTH,/* 0 off, 1 on; applies from the next start */
    PSET_FAST_GPU,     /* 0 off, 1 on; applies from the next start */
    PSET_GPU_BUDGET,   /* index into 8, 11, 14, 17, 20 MS */
    PSET_COUNT
};

/* Abstract render scales; each platform's glue maps them to its own
 * row (the Switch's dynamic scale has AUTO and MAX, Android's GL
 * scale is a plain multiple, where AUTO reads as its 2X default and
 * MAX as 4X). */
enum { PSET_SCALE_AUTO, PSET_SCALE_1X, PSET_SCALE_2X, PSET_SCALE_4X, PSET_SCALE_MAX };

static const int k_preset_table[PRESET_COUNT][PSET_COUNT] = {
    /* SCALE          ANISO  AA  SHARP  PDEPTH  FASTGPU  BUDGET */
    { PSET_SCALE_1X,   1,     0,  0,     0,      1,       1 },  /* PERFORMANCE */
    { PSET_SCALE_AUTO, 2,     1,  1,     0,      1,       2 },  /* BALANCED */
    { PSET_SCALE_MAX,  4,     1,  2,     1,      1,       4 },  /* QUALITY */
};

/* One setting written by a preset, handed to the caller's glue. */
typedef void (*PresetSetFn)(void *ctx, int setting, int value);

/* Apply a preset: fn is called once per setting, in PSET_* order,
 * with the table's value. Returns how many settings were written
 * (PSET_COUNT), or -1 for a preset outside the table, which writes
 * nothing. */
static inline int preset_apply(int preset, PresetSetFn fn, void *ctx)
{
    int i;
    if (preset < 0 || preset >= PRESET_COUNT || !fn) return -1;
    for (i = 0; i < PSET_COUNT; i++)
        fn(ctx, i, k_preset_table[preset][i]);
    return PSET_COUNT;
}

#ifdef __cplusplus
}
#endif

#endif /* JSRF_SETTINGS_PRESETS_H */
