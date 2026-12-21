/* tests/graffiti_import -- host tests for port/graffiti_import.h.
 *
 * Everything here is synthetic: the payloads are byte patterns and
 * hand-built DXT3 blocks, never game data. Covers the SHA-256, the
 * EGT1 container (build, parse, every refusal), the save layout
 * (offsets, header, signature ranges, the zero tail on M), the DXT3
 * decode into the editor's canvas, the slot-cap helper and the
 * ledger.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graffiti_import.h"

static int failures;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while (0)

static void hex_of(const uint8_t *digest, char out[65])
{
    grfi_hex32(digest, out);
}

static void test_sha256(void)
{
    uint8_t d[32];
    char hex[65];
    grfi_sha256("", 0, d);
    hex_of(d, hex);
    CHECK(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);
    grfi_sha256("abc", 3, d);
    hex_of(d, hex);
    CHECK(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);
    /* the 56-byte padding edge and chunked updates agreeing */
    {
        char buf[200];
        grfi_sha256_ctx c;
        uint8_t d2[32];
        int i;
        for (i = 0; i < 200; i++) buf[i] = (char)('a' + (i % 26));
        grfi_sha256(buf, sizeof buf, d);
        grfi_sha256_init(&c);
        grfi_sha256_update(&c, buf, 55);
        grfi_sha256_update(&c, buf + 55, 1);
        grfi_sha256_update(&c, buf + 56, 144);
        grfi_sha256_final(&c, d2);
        CHECK(memcmp(d, d2, 32) == 0);
    }
    /* a long stream: 1000000 x 'a' */
    {
        grfi_sha256_ctx c;
        char chunk[1000];
        int i;
        memset(chunk, 'a', sizeof chunk);
        grfi_sha256_init(&c);
        for (i = 0; i < 1000; i++) grfi_sha256_update(&c, chunk, sizeof chunk);
        grfi_sha256_final(&c, d);
        hex_of(d, hex);
        CHECK(strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0);
    }
}

static void test_egt1(void)
{
    static uint8_t payload[98304]; /* M */
    static uint8_t file[98304 + 128];
    grfi_egt1 out;
    size_t n;
    size_t i;
    for (i = 0; i < sizeof payload; i++) payload[i] = (uint8_t)(i * 31 + 7);

    n = grfi_egt1_build(file, sizeof file, 2, "Test Tag", payload, sizeof payload);
    CHECK(n == 13 + 8 + 4 + sizeof payload + 32);
    CHECK(grfi_egt1_parse(file, n, &out) == GRFI_OK);
    CHECK(out.kind == 2 && out.width == 384 && out.height == 256);
    CHECK(strcmp(out.name, "Test Tag") == 0);
    CHECK(out.payload_len == sizeof payload);
    CHECK(memcmp(out.payload, payload, sizeof payload) == 0);

    /* every refusal */
    file[0] = 'X';
    CHECK(grfi_egt1_parse(file, n, &out) == GRFI_E_MAGIC);
    file[0] = 'E';
    file[4] = 2;
    CHECK(grfi_egt1_parse(file, n, &out) == GRFI_E_VERSION);
    file[4] = 1;
    file[6] = 5;
    CHECK(grfi_egt1_parse(file, n, &out) == GRFI_E_KIND);
    file[6] = 2;
    file[9] = 0; /* the width becomes 128: S's canvas on an M container */
    CHECK(grfi_egt1_parse(file, n, &out) == GRFI_E_CANVAS);
    file[9] = (384 >> 8) & 0xFF;
    CHECK(grfi_egt1_parse(file, n - 1, &out) == GRFI_E_SHORT);
    CHECK(grfi_egt1_parse(file, n + 1, &out) == GRFI_E_SHORT); /* trailing byte */
    file[13 + 8 + 4 + 100] ^= 0xFF; /* a payload byte: the hash notices */
    CHECK(grfi_egt1_parse(file, n, &out) == GRFI_E_SHA);
    file[13 + 8 + 4 + 100] ^= 0xFF;
    CHECK(grfi_egt1_parse(file, n, &out) == GRFI_OK);
    /* a build with the wrong payload size refuses */
    CHECK(grfi_egt1_build(file, sizeof file, 2, "x", payload, 100) == 0);
    CHECK(grfi_egt1_build(file, sizeof file, 5, "x", payload, sizeof payload) == 0);
    /* an empty name is fine */
    n = grfi_egt1_build(file, sizeof file, 0, "", payload, 16384);
    CHECK(n == 13 + 0 + 4 + 16384 + 32);
    CHECK(grfi_egt1_parse(file, n, &out) == GRFI_OK);
    CHECK(out.kind == 0 && out.name[0] == 0);
}

static void test_layout(void)
{
    /* the game's own M sizes, from its tables */
    grfi_block_sizes s = { 3072, 524288, 262144, 131072 };
    static uint8_t img[921468 + 16];
    static uint8_t payload[98304];
    grfi_offsets o;
    uint32_t soff[7], slen[7];
    uint32_t total;
    size_t i;
    for (i = 0; i < sizeof payload; i++) payload[i] = (uint8_t)(i * 17 + 3);

    CHECK(grfi_file_size(&s) == 921468u);
    grfi_offsets_of(&s, &o);
    CHECK(o.header == 0 && o.sig == 0x10 && o.a == 0x10 + 0x8C);
    CHECK(o.c == o.a + s.a && o.b == o.c + s.c && o.pixels == o.b + s.b);
    CHECK(o.records == o.pixels + s.pixels && o.tag == o.records + 0x2D0);
    CHECK(o.tag + 0x10 == 921468u);

    total = grfi_build_save(img, sizeof img, 2, 137, &s, NULL,
                            payload, sizeof payload, soff, slen);
    CHECK(total == 921468u);
    /* the header: kind, the slot byte, JSRF */
    CHECK(img[0] == 2 && img[1] == 137);
    CHECK(memcmp(img + 4, "JSRF", 4) == 0);
    CHECK(img[2] == 0 && img[3] == 0 && img[8] == 0 && img[15] == 0);
    /* the tag is a copy of the header */
    CHECK(memcmp(img + o.tag, img, 16) == 0);
    /* the payload sits at the head of the pixels block, zero after */
    CHECK(memcmp(img + o.pixels, payload, sizeof payload) == 0);
    CHECK(img[o.pixels + sizeof payload] == 0);
    CHECK(img[o.pixels + s.pixels - 1] == 0);
    /* the signature ranges, in the writer's order */
    CHECK(soff[0] == o.header && slen[0] == 0x10);
    CHECK(soff[1] == o.a && slen[1] == s.a);
    CHECK(soff[2] == o.c && slen[2] == s.c);
    CHECK(soff[3] == o.b && slen[3] == s.b);
    CHECK(soff[4] == o.pixels && slen[4] == s.pixels);
    CHECK(soff[5] == o.records && slen[5] == 0x2D0);
    CHECK(soff[6] == o.tag && slen[6] == 0x10);
    /* A, B and the records are zero */
    CHECK(img[o.a] == 0 && img[o.a + s.a - 1] == 0);
    CHECK(img[o.b + 12345] == 0 && img[o.records + 100] == 0);
    /* a payload bigger than the block refuses */
    CHECK(grfi_build_save(img, sizeof img, 2, 0, &s, NULL,
                          payload, s.pixels + 1, soff, slen) == 0);
    /* a small output refuses */
    CHECK(grfi_build_save(img, 100, 2, 0, &s, NULL,
                          payload, sizeof payload, soff, slen) == 0);
}

static void test_canvas(void)
{
    /* one DXT3 block, solid red, fully opaque */
    uint8_t blk[16];
    uint32_t argb[16];
    uint16_t canvas[16];
    int i;
    memset(blk, 0xFF, 8);            /* alpha nibbles all 15 */
    blk[8] = 0x00; blk[9] = 0xF8;     /* c0 = 0xF800 */
    blk[10] = 0x00; blk[11] = 0xF8;   /* c1 = 0xF800 */
    blk[12] = blk[13] = blk[14] = blk[15] = 0; /* every pixel index 0 */
    grfi_dxt3_decode(blk, 4, 4, argb);
    for (i = 0; i < 16; i++) CHECK(argb[i] == 0xFFFF0000u);
    grfi_argb_to_canvas565(argb, 16, canvas);
    for (i = 0; i < 16; i++) CHECK(canvas[i] == 0xF800);

    /* fully transparent: the canvas key, whatever the colours say */
    memset(blk, 0x00, 8);
    grfi_dxt3_decode(blk, 4, 4, argb);
    for (i = 0; i < 16; i++) CHECK((argb[i] >> 24) == 0);
    grfi_argb_to_canvas565(argb, 16, canvas);
    for (i = 0; i < 16; i++) CHECK(canvas[i] == GRFI_TRANSPARENT_KEY);

    /* the four-colour ramp: white, black, 170 grey, 85 grey */
    memset(blk, 0xFF, 8);
    blk[8] = 0xFF; blk[9] = 0xFF;     /* c0 = white */
    blk[10] = 0x00; blk[11] = 0x00;   /* c1 = black */
    /* pixel indices 0,1,2,3 in the first four slots: bits 0b11100100 */
    blk[12] = 0xE4; blk[13] = blk[14] = blk[15] = 0;
    grfi_dxt3_decode(blk, 4, 4, argb);
    CHECK(argb[0] == 0xFFFFFFFFu);
    CHECK(argb[1] == 0xFF000000u);
    CHECK(argb[2] == 0xFFAAAAAAu);
    CHECK(argb[3] == 0xFF555555u);
    /* half alpha (nibble 8) decodes to 136 and stays opaque-side */
    blk[0] = 0x88;
    grfi_dxt3_decode(blk, 4, 4, argb);
    CHECK((argb[0] >> 24) == 136);
    grfi_argb_to_canvas565(argb, 16, canvas);
    CHECK(canvas[0] != GRFI_TRANSPARENT_KEY);
    /* alpha 7 (119) is under half: the key */
    blk[0] = 0x77;
    grfi_dxt3_decode(blk, 4, 4, argb);
    grfi_argb_to_canvas565(argb, 16, canvas);
    CHECK(canvas[0] == GRFI_TRANSPARENT_KEY);
}

static void test_ledger_and_cap(void)
{
    const char *root = getenv("GRFI_TEST_ROOT");
    char path[512];
    uint8_t d[32];
    char h1[65], h2[65];
    CHECK(root != NULL);
    snprintf(path, sizeof path, "%s/ledger.txt", root);
    grfi_sha256("one", 3, d);
    grfi_hex32(d, h1);
    grfi_sha256("two", 3, d);
    grfi_hex32(d, h2);

    CHECK(grfi_ledger_count(path) == 0);
    CHECK(!grfi_ledger_contains(path, h1));
    CHECK(grfi_ledger_add(path, h1, 3, "ABCDEF012345") == 1);
    CHECK(grfi_ledger_contains(path, h1));
    CHECK(grfi_ledger_count(path) == 1);
    CHECK(grfi_ledger_add(path, h1, 3, "ABCDEF012345") == 1); /* again: no dup */
    CHECK(grfi_ledger_count(path) == 1);
    CHECK(grfi_ledger_add(path, h2, 279, "012345ABCDEF") == 1);
    CHECK(grfi_ledger_count(path) == 2);
    CHECK(!grfi_ledger_contains(path, "0000000000000000000000000000000000000000000000000000000000000000"));

    CHECK(grfi_room(0, GRFI_SLOTS) == 280);
    CHECK(grfi_room(279, GRFI_SLOTS) == 1);
    CHECK(grfi_room(280, GRFI_SLOTS) == 0);
    CHECK(grfi_room(300, GRFI_SLOTS) == 0);

    CHECK(grfi_dxt3_size(0) == 16384 && grfi_dxt3_size(1) == 16384);
    CHECK(grfi_dxt3_size(2) == 98304 && grfi_dxt3_size(3) == 131072);
    CHECK(grfi_dxt3_size(4) == 262144);
    CHECK(grfi_dxt3_size(5) == 0 && grfi_dxt3_size(-1) == 0);
}

int main(void)
{
    test_sha256();
    test_egt1();
    test_layout();
    test_canvas();
    test_ledger_and_cap();
    if (failures) {
        fprintf(stderr, "graffiti_import: %d failure(s)\n", failures);
        return 1;
    }
    printf("graffiti_import: all checks passed\n");
    return 0;
}
