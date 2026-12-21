/* B1 census: the byte-diff core of the scoring-draw census
 * instrument (SCORE-DISPLAY-REPLACEMENT-DESIGN-2026-12-20, build
 * order B1). Pure logic, no guest state: given two snapshots of
 * the same range, list the offsets that differ. The catches in
 * recomp_manual.c take the snapshots through the guest accessors
 * and print what this returns; tests/hud_census drives the header
 * without the game. */
#ifndef JSRF_HUD_CENSUS_H
#define JSRF_HUD_CENSUS_H

#include <stddef.h>
#include <stdint.h>

/* Fill out[] (capacity cap) with the offsets in [0, len) where a
 * and b differ, in ascending order. Returns the TOTAL number of
 * differing bytes, which may exceed cap; out[] then holds the
 * first cap offsets. out may be NULL when cap is 0. */
static inline unsigned hud_census_diff(const uint8_t *a, const uint8_t *b,
                                       size_t len, uint32_t *out,
                                       unsigned cap)
{
    unsigned n = 0;
    size_t i;
    for (i = 0; i < len; i++) {
        if (a[i] != b[i]) {
            if (n < cap && out) out[n] = (uint32_t)i;
            n++;
        }
    }
    return n;
}

/* T1 (design section 3.3a): the trick name's table routing and the
 * Deck kit's glyph coverage, as pure logic for host tests. The label
 * node's draw resolves its string from one of three per-language
 * pointer tables, chosen by the node's table kind: kind 3 uses its
 * own table, a negative kind another, and any other kind the main
 * table at kind * 0x17 + id. */
static inline uint32_t hud_census_name_base(int32_t kind)
{
    if (kind == 3) return 0x21D5A4u;
    if (kind < 0)  return 0x21CFCCu;
    return 0x21D554u;
}

static inline uint32_t hud_census_name_index(int32_t kind, uint32_t id)
{
    if (kind == 3 || kind < 0) return id;
    return (uint32_t)(kind * 0x17) + id;
}

/* The Deck kit's glyph set (src/nv2a_dk/dk_font.h, s_font_chars):
 * capitals, digits, and %. - / : ( ) space , ' -- the kit carries
 * capitals only, so small letters fold up before the check. */
static inline int hud_census_glyph_ok(uint8_t ch)
{
    if (ch >= 'a' && ch <= 'z') ch = (uint8_t)(ch - 'a' + 'A');
    if (ch >= 'A' && ch <= 'Z') return 1;
    if (ch >= '0' && ch <= '9') return 1;
    return ch == '%' || ch == '.' || ch == '-' || ch == '/' ||
           ch == ':' || ch == '(' || ch == ')' || ch == ' ' ||
           ch == ',' || ch == '\'';
}

#endif /* JSRF_HUD_CENSUS_H */
