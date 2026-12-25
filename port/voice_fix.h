/* voice_fix.h -- D3: Yoyo and NT 3000 voices.
 *
 * The pure routing and joining lives here so it can be checked on a
 * computer (tests/voice_fix); the runtime state -- the row's value
 * the menu pushes -- and the guest work (the boot write and the
 * path-builder wrap) live in port/recomp_manual.c.
 *
 * The terms (Handoffs row 851, D3):
 *  - The player sound map at 0x001EE6B8 holds, per character, the
 *    sound bank id that character speaks with. Entry 7 (YoyoB:
 *    NT 3000) at 0x001EE6D4 holds 0x13, the same bank as Yoyo, so
 *    NT 3000 speaks with Yoyo's voice -- and the shared bank is
 *    freed when NT 3000 leaves after the chapter 7 garage, which
 *    silences Yoyo for the rest of the game.
 *  - Every disc carries NT 3000's own bank file, pv_yoyob.dat, in
 *    Media/Sounds/SE, unused. Bank id 57 (0x39) is free: the bank
 *    record table at 0x00224ED8 has 57 entries (ids 0..56) and id
 *    57 lands exactly on the fallback table at 0x00224FBC, so a
 *    bank built with id 57 reads the fallback records, and no
 *    table needs growing. The file-name table behind the path
 *    builder has 57 names per set, which the wrap below covers.
 *  - So: at boot, write 57 to 0x001EE6D4, and wrap the path
 *    builder (sub_00118650) so id 57 returns the SE directory
 *    joined with "pv_yoyob.dat" in the game's own path buffer --
 *    the same "%s%s" join the original does (its prefix pointer at
 *    0x00224FE0, its buffer at 0x002589F8). Every other id calls
 *    through untouched.
 *  - If the disc has no pv_yoyob.dat, the boot check logs once and
 *    leaves the map alone, and the wrap calls through for every
 *    id: the game plays exactly as it always did.
 */
#ifndef JSRF_VOICE_FIX_H
#define JSRF_VOICE_FIX_H

#include <stddef.h>
#include <stdio.h>

/* The map, the new id, and the file (guest addresses). */
#define VOICE_FIX_MAP_VA        0x001EE6B8u   /* the player sound map */
#define VOICE_FIX_ENTRY_VA      0x001EE6D4u   /* entry 7: YoyoB (NT 3000) */
#define VOICE_FIX_ENTRY_INDEX   7
#define VOICE_FIX_STOCK_ID      0x13          /* Yoyo's bank, shared today */
#define VOICE_FIX_NEW_ID        57            /* 0x39: the free bank id */
#define VOICE_FIX_FILE          "pv_yoyob.dat"
#define VOICE_FIX_GUEST_PATH    "D:\\Media\\Sounds\\SE\\pv_yoyob.dat"
#define VOICE_FIX_PREFIX_PTR_VA 0x00224FE0u   /* the builder's prefix pointer */
#define VOICE_FIX_PATH_BUF_VA   0x002589F8u   /* the builder's return buffer */

/* The wrap's one question: does this call build NT 3000's own bank
 * path (id 57, fix live), or does it call through to the original?
 * The fix is live only when the row is on AND the boot check found
 * pv_yoyob.dat on the disc and wrote the map. */
static inline int voice_fix_route(int id, int live)
{
    return live && id == VOICE_FIX_NEW_ID;
}

/* The boot write's one question: write the new id into the map, or
 * leave the map exactly as the disc has it? Only when the row is
 * on and the file is really there. */
static inline int voice_fix_should_write(int enabled, int file_present)
{
    return enabled && file_present;
}

/* The original's join (sub_00118650: sprintf(buf, "%s%s", prefix,
 * name)), bounded to the buffer the caller hands over. Returns the
 * joined string's length, as snprintf does. */
static inline int voice_fix_join(char *out, size_t cap,
                                 const char *prefix, const char *name)
{
    if (!out || cap == 0) return 0;
    if (!prefix) prefix = "";
    if (!name) name = "";
    return snprintf(out, cap, "%s%s", prefix, name);
}

/* ---- the runtime (port/recomp_manual.c) ------------------------- */
#ifdef __cplusplus
extern "C" {
#endif
/* The row's live value, pushed by its setter (and sampled at every
 * menu open). Before any push: on, unless RECOMP_VOICE_FIX says
 * otherwise. encore_voice_fix_enabled() is the row's value alone;
 * the wrap and the boot write also need the file, which only the
 * boot check knows -- it keeps its own live flag beside them. */
void encore_voice_fix_set_enabled(int on);
int  encore_voice_fix_enabled(void);
#ifdef __cplusplus
}
#endif

#endif /* JSRF_VOICE_FIX_H */
