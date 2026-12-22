/* T2: the trick name's resolver (SCORE-DISPLAY-REPLACEMENT-DESIGN-
 * 2026-12-20, section 3.3a, build step T2). Pure logic, no guest
 * state: given a label node's string id and table kind and the
 * current language, resolve the name from the game's own string
 * tables exactly as the node's draw (0x1045D0) resolves it -- the
 * per-language pointer table for the kind (hud_census.h's routing,
 * shared with the T1 census so there is one definition), indexed
 * the same way, the string read byte by byte through injected
 * readers, bounded at every step. The text is never stored in the
 * repo, the sheet or the tests: it is resolved live into the
 * caller's bounded buffer and drawn from there, and the host tests
 * below this header drive it with synthetic strings only.
 *
 * The verdicts are the design's fallback terms, made testable:
 * OK -- resolved whole, every byte in the Deck kit's glyph set;
 * GLYPH -- resolved, but a byte falls outside the kit's set (the
 * first such byte is reported), so the game draws its own name;
 * JAPANESE -- the language is the game's Japanese (index 0, the
 * one language the draw itself treats apart, at 0.8 text scale):
 * the game draws; FAIL -- could not resolve within bounds (bad
 * table shape, no NUL inside the scan bound, an empty string, a
 * name that does not fit the buffer whole): the game draws. A
 * truncated name is a wrong name, so a name that does not fit is
 * a FAIL, never a cut. The copy folds small letters up: the kit
 * carries capitals only, and its glyph check folds the same way. */
#ifndef JSRF_HUD_NAME_H
#define JSRF_HUD_NAME_H

#include <stddef.h>
#include <stdint.h>
#include "hud_census.h"

enum {
    HUD_NAME_OK = 1,
    HUD_NAME_FAIL = 0,
    HUD_NAME_GLYPH = -1,
    HUD_NAME_JAPANESE = -2
};

/* The game's language count the census bounded its reads by, and
 * the scan bound on one name: the census's own numbers. */
#define HUD_NAME_LANG_MAX 15
#define HUD_NAME_SCAN_MAX 128u
#define HUD_NAME_INDEX_MAX 0x10000u

/* Injected guest reads. rd32 returns the word at addr, or 0 where
 * the address is not readable (0 is never a valid table or string
 * pointer here, so a failed read and a null entry agree). rd8
 * returns 1 and *out, or 0 where the byte is not readable. */
typedef uint32_t (*hud_name_rd32_fn)(void *ctx, uint32_t addr);
typedef int (*hud_name_rd8_fn)(void *ctx, uint32_t addr, uint8_t *out);

/* Resolve (kind, id, lang) to a name in out[0..cap), NUL included
 * in cap. On OK, out holds the name folded to capitals and
 * *len_out its length; on GLYPH the copy is still made and
 * *bad_out holds the first byte outside the kit's set. Any other
 * verdict leaves out untouched. len_out / bad_out may be NULL. */
static inline int hud_name_resolve(hud_name_rd32_fn rd32,
                                   hud_name_rd8_fn rd8, void *ctx,
                                   int32_t kind, uint32_t id, int32_t lang,
                                   char *out, size_t cap,
                                   unsigned *len_out, unsigned *bad_out)
{
    uint32_t base, index, arr, str;
    unsigned len, i;
    int bad = -1;
    if (len_out) *len_out = 0;
    if (bad_out) *bad_out = 0;
    if (!rd32 || !rd8 || !out || !cap) return HUD_NAME_FAIL;
    if (lang == 0) return HUD_NAME_JAPANESE;
    if (lang < 0 || lang > HUD_NAME_LANG_MAX) return HUD_NAME_FAIL;
    base = hud_census_name_base(kind);
    index = hud_census_name_index(kind, id);
    if (index > HUD_NAME_INDEX_MAX) return HUD_NAME_FAIL;
    arr = rd32(ctx, base + (uint32_t)lang * 4u);
    if (!arr) return HUD_NAME_FAIL;
    str = rd32(ctx, arr + index * 4u);
    if (!str) return HUD_NAME_FAIL;
    for (len = 0; len < HUD_NAME_SCAN_MAX; len++) {
        uint8_t ch;
        if (!rd8(ctx, str + len, &ch)) return HUD_NAME_FAIL;
        if (!ch) break;
        if (bad < 0 && !hud_census_glyph_ok(ch)) bad = ch;
    }
    if (len >= HUD_NAME_SCAN_MAX) return HUD_NAME_FAIL;  /* no NUL in bounds */
    if (!len) return HUD_NAME_FAIL;                     /* nothing to show */
    if ((size_t)len >= cap) return HUD_NAME_FAIL;       /* whole, or the game's */
    for (i = 0; i < len; i++) {
        uint8_t ch = 0;
        if (!rd8(ctx, str + i, &ch)) return HUD_NAME_FAIL;
        out[i] = (char)(ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch);
    }
    out[len] = 0;
    if (len_out) *len_out = len;
    if (bad >= 0) {
        if (bad_out) *bad_out = (unsigned)bad;
        return HUD_NAME_GLYPH;
    }
    return HUD_NAME_OK;
}

/* Identity for the label node: its parent is the owner session
 * itself (the constructor's owner argument becomes the Node
 * parent), so the node is the local player's when its parent is
 * the session the HUD core resolved as the local player. Any zero
 * or mismatch fails closed. */
static inline int hud_name_identity(uint32_t parent, uint32_t core_ses)
{
    return parent != 0 && core_ses != 0 && parent == core_ses;
}

/* The host draw's visibility, in the guest draw's own terms: the
 * parent's session bit the draw tests before anything else, and
 * an alpha that is not nothing. (The skip does not gate on this --
 * row 421 change 2, as with the trio: only the host draw does.) */
static inline int hud_name_visible(uint32_t ses_bits, float fade)
{
    return (ses_bits & 0x10000000u) != 0 && fade > 0.0f;
}

/* The T3 skip: Deck only, identity proven, and a name resolved
 * whole in the kit's glyphs. Anything else -- Classic, another
 * player's node, a fallback verdict -- leaves the guest draw in
 * place and the host silent. */
static inline int hud_name_skip(int style, int identity_ok, int verdict)
{
    return style != 0 && identity_ok && verdict == HUD_NAME_OK;
}

#endif /* JSRF_HUD_NAME_H */
