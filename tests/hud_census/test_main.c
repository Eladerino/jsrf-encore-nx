/* Run with: python tests/hud_census/run.py
 *
 * The B1 census byte-diff core (port/hud_census.h) without the
 * game: identical ranges diff empty, a single changed byte lists
 * its offset, changes at both range edges are found, the node
 * (0x120) and session-window (0x30) shapes the catches snapshot
 * behave, and a diff count past the output capacity still
 * reports the true total while filling only the capacity. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_census.h"

static void fail(const char *what)
{
    fprintf(stderr, "FAIL %s\n", what);
    exit(1);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    uint32_t offs[8];
    unsigned n;

    if (!strcmp(name, "identical")) {
        uint8_t a[0x120], b[0x120];
        memset(a, 0x5A, sizeof a); memcpy(b, a, sizeof b);
        n = hud_census_diff(a, b, sizeof a, offs, 8);
        if (n != 0) fail("identical: count");
        printf("identical: 0 diffs over 0x120\n");
    } else if (!strcmp(name, "single")) {
        uint8_t a[0x120], b[0x120];
        memset(a, 0, sizeof a); memcpy(b, a, sizeof b);
        b[0x10] = 0xFF;   /* the depth word a write-only pass sets */
        n = hud_census_diff(a, b, sizeof a, offs, 8);
        if (n != 1 || offs[0] != 0x10) fail("single: offset");
        printf("single: 1 diff at 0x10\n");
    } else if (!strcmp(name, "edges")) {
        uint8_t a[0x30], b[0x30];
        memset(a, 0, sizeof a); memcpy(b, a, sizeof b);
        b[0] = 1; b[0x2F] = 2;   /* first and last byte of the window */
        n = hud_census_diff(a, b, sizeof a, offs, 8);
        if (n != 2 || offs[0] != 0 || offs[1] != 0x2F) fail("edges: offsets");
        printf("edges: 2 diffs at 0x00 and 0x2F\n");
    } else if (!strcmp(name, "overflow")) {
        uint8_t a[16], b[16];
        memset(a, 0, sizeof a); memset(b, 0xFF, sizeof b);
        n = hud_census_diff(a, b, sizeof a, offs, 8);
        if (n != 16) fail("overflow: total");
        if (offs[0] != 0 || offs[7] != 7) fail("overflow: fill");
        n = hud_census_diff(a, b, sizeof a, NULL, 0);
        if (n != 16) fail("overflow: null out");
        printf("overflow: total 16 with cap 8, null out ok\n");
    } else if (!strcmp(name, "scratch")) {
        /* The B2 expectation for a pixel pass: diffs confined to
         * the draw-local scratch +0xA0..+0x104 of the node. */
        uint8_t a[0x120], b[0x120];
        memset(a, 0, sizeof a); memcpy(b, a, sizeof b);
        b[0xA0] = 1; b[0xC4] = 2; b[0x104] = 3;
        n = hud_census_diff(a, b, sizeof a, offs, 8);
        if (n != 3 || offs[0] != 0xA0 || offs[1] != 0xC4 || offs[2] != 0x104)
            fail("scratch: offsets");
        printf("scratch: 3 diffs in +0xA0..+0x104\n");
    } else if (!strcmp(name, "glyph")) {
        /* T1: the Deck kit's set -- capitals, digits and its
         * punctuation; small letters fold up; anything else,
         * accented or symbolic, is outside the set. */
        if (!hud_census_glyph_ok('A') || !hud_census_glyph_ok('Z')
            || !hud_census_glyph_ok('0') || !hud_census_glyph_ok('9')
            || !hud_census_glyph_ok('a') || !hud_census_glyph_ok('z')
            || !hud_census_glyph_ok('%') || !hud_census_glyph_ok('.')
            || !hud_census_glyph_ok('-') || !hud_census_glyph_ok('/')
            || !hud_census_glyph_ok(':') || !hud_census_glyph_ok('(')
            || !hud_census_glyph_ok(')') || !hud_census_glyph_ok(' ')
            || !hud_census_glyph_ok(',') || !hud_census_glyph_ok('\''))
            fail("glyph: inside set");
        if (hud_census_glyph_ok('!') || hud_census_glyph_ok('?')
            || hud_census_glyph_ok('_') || hud_census_glyph_ok(0x80)
            || hud_census_glyph_ok(0xE9))
            fail("glyph: outside set");
        printf("glyph: kit set folds and rejects as expected\n");
    } else if (!strcmp(name, "nameindex")) {
        /* T1: the draw's own table routing -- kind 3 and negative
         * kinds index their tables by id alone, each with its own
         * base; other kinds share the main table at kind*0x17+id. */
        if (hud_census_name_base(3) != 0x21D5A4u) fail("nameindex: kind 3 base");
        if (hud_census_name_base(-1) != 0x21CFCCu) fail("nameindex: negative base");
        if (hud_census_name_base(0) != 0x21D554u) fail("nameindex: kind 0 base");
        if (hud_census_name_base(5) != 0x21D554u) fail("nameindex: kind 5 base");
        if (hud_census_name_index(3, 7) != 7u) fail("nameindex: kind 3 index");
        if (hud_census_name_index(-2, 9) != 9u) fail("nameindex: negative index");
        if (hud_census_name_index(0, 4) != 4u) fail("nameindex: kind 0 index");
        if (hud_census_name_index(2, 4) != 2u * 0x17u + 4u) fail("nameindex: kind 2 index");
        printf("nameindex: table routing matches the draw\n");
    } else {
        fprintf(stderr, "unknown case %s\n", name);
        return 2;
    }
    return 0;
}
