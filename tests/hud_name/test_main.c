/* Run with: python tests/hud_name/run.py
 *
 * The trick name's resolver and the T3 skip decisions
 * (port/hud_name.h) without the game: a synthetic guest memory
 * behind the injected readers, holding synthetic string tables in
 * the game's own layout (a per-language pointer table per kind,
 * indexed as the draw indexes it) and made-up strings only -- no
 * game text is ever written here.
 *
 * resolve: a name resolves whole from the main table. routing:
 * kind 3 and a negative kind use their own tables, and the main
 * table's kind stride (kind x 0x17 + id) separates kinds sharing
 * an id. lang: the same id in two languages resolves to each
 * language's own string. japanese: language 0 falls back whatever
 * the string holds. glyph: a byte outside the kit's set falls
 * back, naming the byte. bounds: every broken shape -- no table,
 * no entry, no NUL in the scan bound, a name that does not fit
 * whole, an empty string, a language or index out of range, no
 * readers -- fails closed. fold: small letters fold up into the
 * kit's capitals. identity: the node's parent is the core's
 * session, or it is not the local player's. matrix: the skip
 * needs Deck, identity and a whole-glyph resolution together.
 * visible: the guest draw's own two gates. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_name.h"

static void fail(const char *what)
{
    fprintf(stderr, "FAIL %s\n", what);
    exit(1);
}

/* A synthetic guest space, 0x1F0000..0x220000, holding the three
 * per-language table bases (0x21CFCC, 0x21D554, 0x21D5A4) as the
 * game lays them out. Each (table, language) pair gets an index
 * array at 0x200000 + (table * 16 + language) * 0x400; strings
 * live in 0x100-byte slots from 0x210000. */
#define FAKE_BASE 0x1F0000u
#define FAKE_SIZE 0x30000u
static uint8_t s_mem[FAKE_SIZE];

static int in_fake(uint32_t addr, uint32_t n)
{
    return addr >= FAKE_BASE && (uint64_t)addr + n <= (uint64_t)FAKE_BASE + FAKE_SIZE;
}

static uint32_t rd32(void *ctx, uint32_t addr)
{
    const uint8_t *p;
    (void)ctx;
    if (!in_fake(addr, 4u)) return 0;
    p = s_mem + (addr - FAKE_BASE);
    return (uint32_t)p[0] | (uint32_t)p[1] << 8
         | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int rd8(void *ctx, uint32_t addr, uint8_t *out)
{
    (void)ctx;
    if (!in_fake(addr, 1u)) return 0;
    *out = s_mem[addr - FAKE_BASE];
    return 1;
}

static void put32(uint32_t addr, uint32_t v)
{
    uint8_t *p = s_mem + (addr - FAKE_BASE);
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void put_bytes(uint32_t addr, const void *src, size_t n)
{
    memcpy(s_mem + (addr - FAKE_BASE), src, n);
}

static int base_idx(int32_t kind)
{
    return kind == 3 ? 2 : kind < 0 ? 0 : 1;
}

static uint32_t base_of(int32_t kind)
{
    return kind == 3 ? 0x21D5A4u : kind < 0 ? 0x21CFCCu : 0x21D554u;
}

static uint32_t arr_of(int32_t kind, int32_t lang)
{
    return 0x200000u + (uint32_t)(base_idx(kind) * 16 + lang) * 0x400u;
}

static uint32_t slot_of(int n) { return 0x210000u + (uint32_t)n * 0x100u; }

/* Lay one entry: (kind, lang, id) -> the bytes at slot n. */
static void entry(int32_t kind, int32_t lang, uint32_t id,
                  const void *bytes, size_t n, int slot)
{
    uint32_t base = base_of(kind), arr = arr_of(kind, lang);
    uint32_t index = kind == 3 || kind < 0 ? id : (uint32_t)kind * 0x17u + id;
    put32(base + (uint32_t)lang * 4u, arr);
    put32(arr + index * 4u, slot_of(slot));
    put_bytes(slot_of(slot), bytes, n);
}

static void entry_str(int32_t kind, int32_t lang, uint32_t id,
                      const char *s, int slot)
{
    entry(kind, lang, id, s, strlen(s) + 1, slot);
}

static int resolve(int32_t kind, uint32_t id, int32_t lang,
                   char *out, size_t cap, unsigned *len, unsigned *bad)
{
    return hud_name_resolve(rd32, rd8, NULL, kind, id, lang,
                            out, cap, len, bad);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    char buf[64];
    unsigned len, bad;
    int v;

    if (!strcmp(name, "resolve")) {
        entry_str(0, 1, 20, "MADE UP TRICK", 0);
        v = resolve(0, 20, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_OK) fail("resolve: verdict");
        if (len != 13 || strcmp(buf, "MADE UP TRICK")) fail("resolve: text");
        printf("resolve: a name resolves whole from the main table\n");
    } else if (!strcmp(name, "routing")) {
        entry_str(3, 1, 7, "KIND THREE", 1);
        entry_str(-1, 1, 9, "MINUS KIND", 2);
        entry_str(2, 1, 5, "KIND TWO FIVE", 3);
        entry_str(0, 1, 5, "KIND ZERO FIVE", 4);
        v = resolve(3, 7, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_OK || strcmp(buf, "KIND THREE")) fail("routing: kind 3");
        v = resolve(-1, 9, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_OK || strcmp(buf, "MINUS KIND")) fail("routing: kind -1");
        v = resolve(2, 5, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_OK || strcmp(buf, "KIND TWO FIVE")) fail("routing: kind 2 stride");
        v = resolve(0, 5, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_OK || strcmp(buf, "KIND ZERO FIVE")) fail("routing: kind 0 slot");
        printf("routing: each kind its own table, the main table strided\n");
    } else if (!strcmp(name, "lang")) {
        entry_str(0, 1, 3, "FIRST NAME", 5);
        entry_str(0, 2, 3, "SECOND NAME", 6);
        v = resolve(0, 3, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_OK || strcmp(buf, "FIRST NAME")) fail("lang: first");
        v = resolve(0, 3, 2, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_OK || strcmp(buf, "SECOND NAME")) fail("lang: second");
        printf("lang: the language picks its own string\n");
    } else if (!strcmp(name, "japanese")) {
        entry_str(0, 0, 20, "PERFECTLY CLEAN", 7);
        v = resolve(0, 20, 0, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_JAPANESE) fail("japanese: verdict");
        printf("japanese: language 0 falls back, string unread\n");
    } else if (!strcmp(name, "glyph")) {
        static const uint8_t accented[] = { 'T','R','I','C','K',' ',0xC9,0 };
        static const uint8_t bang[] = { 'W','O','W','!',0 };
        entry(0, 1, 11, accented, sizeof accented, 8);
        entry(0, 1, 12, bang, sizeof bang, 9);
        v = resolve(0, 11, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_GLYPH || bad != 0xC9u) fail("glyph: accented byte");
        v = resolve(0, 12, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_GLYPH || bad != (unsigned)'!') fail("glyph: bang");
        printf("glyph: a byte outside the kit falls back, named\n");
    } else if (!strcmp(name, "bounds")) {
        char small[8];
        static uint8_t nonul[128];
        memset(nonul, 'A', sizeof nonul);
        /* no table for this language at all */
        v = resolve(0, 1, 5, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_FAIL) fail("bounds: no table");
        /* a table whose entry was never laid */
        put32(base_of(0) + 1u * 4u, arr_of(0, 1));
        v = resolve(0, 1, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_FAIL) fail("bounds: no entry");
        /* no NUL inside the scan bound */
        entry(0, 1, 30, nonul, sizeof nonul, 10);
        v = resolve(0, 30, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_FAIL) fail("bounds: no NUL");
        /* a name that does not fit whole is not cut */
        entry_str(0, 1, 20, "MADE UP TRICK", 0);
        v = resolve(0, 20, 1, small, sizeof small, &len, &bad);
        if (v != HUD_NAME_FAIL) fail("bounds: small buffer");
        v = resolve(0, 20, 1, buf, 14, &len, &bad);
        if (v != HUD_NAME_OK) fail("bounds: exact fit refused");
        /* an empty string shows nothing */
        entry_str(0, 1, 31, "", 11);
        v = resolve(0, 31, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_FAIL) fail("bounds: empty");
        /* language and index out of range */
        if (resolve(0, 20, 16, buf, sizeof buf, &len, &bad) != HUD_NAME_FAIL)
            fail("bounds: lang 16");
        if (resolve(0, 20, -1, buf, sizeof buf, &len, &bad) != HUD_NAME_FAIL)
            fail("bounds: lang -1");
        if (resolve(0x10000, 0, 1, buf, sizeof buf, &len, &bad) != HUD_NAME_FAIL)
            fail("bounds: index");
        /* no readers at all */
        if (hud_name_resolve(NULL, NULL, NULL, 0, 20, 1,
                             buf, sizeof buf, &len, &bad) != HUD_NAME_FAIL)
            fail("bounds: no readers");
        printf("bounds: every broken shape fails closed\n");
    } else if (!strcmp(name, "fold")) {
        entry_str(0, 1, 21, "quiet grind", 12);
        v = resolve(0, 21, 1, buf, sizeof buf, &len, &bad);
        if (v != HUD_NAME_OK || strcmp(buf, "QUIET GRIND")) fail("fold: case");
        printf("fold: small letters fold up into the kit's capitals\n");
    } else if (!strcmp(name, "identity")) {
        if (!hud_name_identity(0x2000u, 0x2000u)) fail("identity: local match");
        if (hud_name_identity(0x3000u, 0x2000u)) fail("identity: other session");
        if (hud_name_identity(0u, 0x2000u)) fail("identity: no parent");
        if (hud_name_identity(0x2000u, 0u)) fail("identity: core unresolved");
        if (hud_name_identity(0u, 0u)) fail("identity: neither");
        printf("identity: the parent is the core's session, or not\n");
    } else if (!strcmp(name, "matrix")) {
        if (!hud_name_skip(3, 1, HUD_NAME_OK)) fail("matrix: deck identity ok");
        if (hud_name_skip(0, 1, HUD_NAME_OK)) fail("matrix: classic");
        if (hud_name_skip(3, 0, HUD_NAME_OK)) fail("matrix: no identity");
        if (hud_name_skip(3, 1, HUD_NAME_GLYPH)) fail("matrix: glyph");
        if (hud_name_skip(3, 1, HUD_NAME_FAIL)) fail("matrix: unresolved");
        if (hud_name_skip(3, 1, HUD_NAME_JAPANESE)) fail("matrix: japanese");
        printf("matrix: deck and identity and whole-glyph only\n");
    } else if (!strcmp(name, "visible")) {
        if (!hud_name_visible(0x10000000u, 0.5f)) fail("visible: bit and fade");
        if (hud_name_visible(0u, 0.5f)) fail("visible: bit clear");
        if (hud_name_visible(0x10000000u, 0.0f)) fail("visible: alpha nothing");
        if (hud_name_visible(0x0FFFFFFFu, 1.0f)) fail("visible: other bits");
        printf("visible: the draw's own bit and alpha\n");
    } else {
        return 2;
    }
    return 0;
}
