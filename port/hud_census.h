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

#endif /* JSRF_HUD_CENSUS_H */
