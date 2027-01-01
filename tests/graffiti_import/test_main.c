/* tests/graffiti_import -- host tests for port/graffiti_import.h.
 *
 * Everything here is synthetic: the payloads are byte patterns and
 * hand-built DXT3 blocks, never game data. Covers the SHA-256, the
 * EGT1 container (build, parse, every refusal), the save layout
 * (offsets, header, signature ranges, the layer ids and the pen
 * record, the zero tail on M), the DXT3 decode into the editor's
 * canvas, the preview repair (in memory and on disk, including
 * the old builder's shapes end to end), the full-reader validator
 * the repair is held to, the slot-cap helper and the ledger.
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
    CHECK(o.records == o.pixels + s.pixels && o.pen == o.records + 0x2D0);
    CHECK(o.pen + 0x10 == 921468u);

    total = grfi_build_save(img, sizeof img, 2, 137, &s, NULL,
                            payload, sizeof payload, soff, slen);
    CHECK(total == 921468u);
    /* the header: kind, the slot byte, JSRF */
    CHECK(img[0] == 2 && img[1] == 137);
    CHECK(memcmp(img + 4, "JSRF", 4) == 0);
    CHECK(img[2] == 0 && img[3] == 0 && img[8] == 0 && img[15] == 0);
    /* the pen record: {0, 0, 0, 3} -- not a copy of the header,
     * which is what this builder wrote there up to 0.2.20 */
    {
        uint32_t pen[4];
        memcpy(pen, img + o.pen, sizeof pen);
        CHECK(pen[0] == 0 && pen[1] == 0 && pen[2] == 0 && pen[3] == 3);
        CHECK(memcmp(img + o.pen, img, 16) != 0);
    }
    /* the layer record: fifteen parts, every id -1, the rest zero */
    {
        int p;
        for (p = 0; p < 15; p++) {
            uint32_t id;
            memcpy(&id, img + o.records + (size_t)p * 0x30u, 4);
            CHECK(id == 0xFFFFFFFFu);
            CHECK(img[o.records + (size_t)p * 0x30u + 4] == 0);
            CHECK(img[o.records + (size_t)p * 0x30u + 0x2F] == 0);
        }
    }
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
    CHECK(soff[6] == o.pen && slen[6] == 0x10);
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

static uint32_t b_word(const uint8_t *img, const grfi_offsets *o, uint32_t idx)
{
    uint32_t w;
    memcpy(&w, img + o->b + idx * 4u, 4);
    return w;
}

static void test_preview_b(void)
{
    /* the game's own table sizes, both kinds */
    grfi_block_sizes sm = { 3072, 524288, 262144, 131072 };
    grfi_block_sizes ss = { 2048, 65536, 32768, 16384 };
    static uint8_t img[921468 + 16];
    static uint16_t canvas[384 * 256];
    static uint16_t canvas_s[128 * 128];
    grfi_offsets o;
    uint32_t soff[7], slen[7];
    size_t i;
    for (i = 0; i < 384u * 256u; i++) canvas[i] = 0xFFFF;      /* white */
    canvas[0] = 0xF800;                                        /* red */
    canvas[1] = GRFI_TRANSPARENT_KEY;                          /* the key */
    canvas[384] = 0x07E0;                                      /* green, row 1 */
    CHECK(grfi_build_save(img, sizeof img, 2, 5, &sm, canvas,
                          NULL, 0, soff, slen) == 921468u);
    grfi_offsets_of(&sm, &o);
    /* the game's own expansion: full red is 0xF8, not 0xFF */
    CHECK(b_word(img, &o, 0) == 0xFFF80000u);
    /* the key colour: all zero -- B is the paint surface, which
     * the game clears to 0, not the tiles path's coloured key */
    CHECK(b_word(img, &o, 1) == 0u);
    CHECK(b_word(img, &o, 383) == 0xFFF8FCF8u);                /* white */
    /* row 1 sits at the 512 stride, not at the 384 canvas width */
    CHECK(b_word(img, &o, 512) == 0xFF00FC00u);                /* green */
    CHECK(b_word(img, &o, 384) == 0);   /* the stride gap stays zero */
    CHECK(b_word(img, &o, 400) == 0);
    /* C still holds the canvas itself */
    CHECK(memcmp(img + o.c, canvas, sizeof canvas) == 0);
    /* S: stride equals the canvas width, the fill is linear there */
    for (i = 0; i < 128u * 128u; i++) canvas_s[i] = 0xFFFF;
    canvas_s[129] = 0xF800;
    CHECK(grfi_build_save(img, sizeof img, 1, 5, &ss, canvas_s,
                          NULL, 0, soff, slen) == grfi_file_size(&ss));
    grfi_offsets_of(&ss, &o);
    CHECK(b_word(img, &o, 129) == 0xFFF80000u);
    CHECK(b_word(img, &o, 130) == 0xFFF8FCF8u);
    /* a NULL canvas leaves B zero, as before */
    CHECK(grfi_build_save(img, sizeof img, 2, 5, &sm, NULL,
                          NULL, 0, soff, slen) == 921468u);
    grfi_offsets_of(&sm, &o);
    CHECK(b_word(img, &o, 0) == 0 && b_word(img, &o, 512) == 0);
    /* a kind that is none of the five, and a B block with no room for the
     * picture: no save, where there was one without its preview */
    CHECK(grfi_build_save(img, sizeof img, 5, 9, &sm, canvas, NULL, 0, soff, slen) == 0);
    CHECK(grfi_build_save(img, sizeof img, -1, 9, &sm, canvas, NULL, 0, soff, slen) == 0);
    {
        grfi_block_sizes low = sm;
        low.b = (512u * (grfi_canvas_h[2] - 1u) + grfi_canvas_w[2]) * 4u - 4u;
        CHECK(grfi_build_save(img, sizeof img, 2, 9, &low, canvas, NULL, 0, soff, slen) == 0);
    }
}

static void test_repair_core(void)
{
    grfi_block_sizes sm = { 3072, 524288, 262144, 131072 };
    static uint8_t img[921468 + 16];
    static uint8_t before[524288];
    static uint16_t canvas[384 * 256];
    grfi_offsets o;
    uint32_t soff[7], slen[7];
    size_t i;
    for (i = 0; i < 384u * 256u; i++)
        canvas[i] = (i % 5 == 0) ? GRFI_TRANSPARENT_KEY : (uint16_t)(i * 37 + 11);
    CHECK(grfi_build_save(img, sizeof img, 2, 9, &sm, canvas,
                          NULL, 0, soff, slen) == 921468u);
    grfi_offsets_of(&sm, &o);
    memcpy(before, img + o.b, sm.b);
    memset(img + o.b, 0, sm.b);            /* the pre-0.2.20 shape */
    CHECK(grfi_repair_save_in_image(img, 921468, &sm) == 1);
    CHECK(memcmp(img + o.b, before, sm.b) == 0);   /* B rebuilt from C */
    CHECK(grfi_repair_save_in_image(img, 921468, &sm) == 0);
    /* the 0.2.20 shapes: a zeroed layer and the header copy as pen */
    memset(img + o.records, 0, GRFI_RECORDS_BYTES);
    memcpy(img + o.pen, img + o.header, GRFI_HEADER_BYTES);
    CHECK(grfi_repair_save_in_image(img, 921468, &sm) == 1);
    {
        uint32_t id, pen[4];
        memcpy(&id, img + o.records, 4);
        CHECK(id == 0xFFFFFFFFu);
        memcpy(pen, img + o.pen, sizeof pen);
        CHECK(pen[0] == 0 && pen[1] == 0 && pen[2] == 0 && pen[3] == 3);
        CHECK(memcmp(img + o.b, before, sm.b) == 0);   /* B untouched */
    }
    CHECK(grfi_repair_save_in_image(img, 921468, &sm) == 0);
    /* a layer with anything in it is the editor's: left alone */
    img[o.records + 3u * 0x30u] = 5;
    CHECK(grfi_repair_save_in_image(img, 921468, &sm) == 0);
    CHECK(img[o.records + 3u * 0x30u] == 5);
    img[o.records + 3u * 0x30u] = 0;
    img[4] = 'X';                          /* not a JSRF save */
    memset(img + o.b, 0, sm.b);
    CHECK(grfi_repair_save_in_image(img, 921468, &sm) == -1);
    img[4] = 'J';
    CHECK(grfi_repair_save_in_image(img, 100, &sm) == -1);
}

/* A stand-in for the game's signature: the first 20 bytes of the
 * header's own SHA-256, with an optional failure on the Nth call. */
struct mock_sign { int calls; int fail_on; };
static int mock_sign(void *ctx, const uint8_t *data, uint32_t len,
                     uint8_t out[0x14])
{
    struct mock_sign *m = (struct mock_sign *)ctx;
    uint8_t d[32];
    m->calls++;
    if (m->fail_on && m->calls == m->fail_on) return 0;
    grfi_sha256(data, len, d);
    memcpy(out, d, 0x14);
    return 1;
}

static int file_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static void sign_all_mock(uint8_t *img, const grfi_block_sizes *s,
                          struct mock_sign *m)
{
    grfi_offsets o;
    uint32_t soff[7], slen[7];
    int i;
    grfi_offsets_of(s, &o);
    soff[0] = o.header;  slen[0] = 0x10;
    soff[1] = o.a;       slen[1] = s->a;
    soff[2] = o.c;       slen[2] = s->c;
    soff[3] = o.b;       slen[3] = s->b;
    soff[4] = o.pixels;  slen[4] = s->pixels;
    soff[5] = o.records; slen[5] = 0x2D0;
    soff[6] = o.pen;     slen[6] = 0x10;
    for (i = 0; i < 7; i++) {
        uint8_t d[0x14];
        CHECK(mock_sign(m, img + soff[i], slen[i], d) == 1);
        memcpy(img + o.sig + (size_t)i * 0x14, d, 0x14);
    }
}

static void test_repair_file(void)
{
    static const grfi_block_sizes all[GRFI_KIND_COUNT] = {
        { 2048, 65536, 32768, 16384 }, { 2048, 65536, 32768, 16384 },
        { 3072, 524288, 262144, 131072 }, { 4096, 524288, 262144, 131072 },
        { 8192, 1048576, 524288, 262144 }
    };
    const char *root = getenv("GRFI_TEST_ROOT");
    char path[512], bak[560], tmp[560];
    static uint8_t img[200000];
    static uint8_t orig[200000];
    static uint16_t canvas[128 * 128];
    grfi_offsets o;
    uint32_t soff[7], slen[7];
    uint32_t total;
    struct mock_sign m = { 0, 0 };
    struct grfi_sign_ops ops = { mock_sign, NULL, &m };
    size_t i;
    CHECK(root != NULL);
    snprintf(path, sizeof path, "%s/repair.dat", root);
    snprintf(bak, sizeof bak, "%s.grfibak", path);
    snprintf(tmp, sizeof tmp, "%s.grfitmp", path);
    for (i = 0; i < 128u * 128u; i++) canvas[i] = (uint16_t)(0x8000 + i);
    canvas[3] = GRFI_TRANSPARENT_KEY;
    total = grfi_build_save(img, sizeof img, 1, 4, &all[1], canvas,
                            NULL, 0, soff, slen);
    CHECK(total == grfi_file_size(&all[1]));
    grfi_offsets_of(&all[1], &o);
    memset(img + o.b, 0, all[1].b);        /* the pre-0.2.20 shape */
    sign_all_mock(img, &all[1], &m);
    memcpy(orig, img, total);
    CHECK(grfi_write_whole(path, img, total) == 1);

    /* the honest pass: repaired, verified, backup removed */
    m.calls = 0; m.fail_on = 0;
    CHECK(grfi_repair_save_file(path, all, &ops) == 1);
    CHECK(!file_exists(bak) && !file_exists(tmp));
    {
        uint8_t *back = NULL;
        size_t blen = 0;
        CHECK(grfi_read_whole(path, &back, &blen) == 1 && blen == total);
        CHECK(memcmp(back + o.b, orig + o.b, all[1].b) != 0); /* B changed */
        CHECK(b_word(back, &o, 0) == grfi_565_to_bgra(canvas[0]));
        CHECK(b_word(back, &o, 3) == 0u);   /* the key lands as zero */
        /* everything but B and its one record is byte-identical */
        CHECK(memcmp(back, orig, o.sig + 3u * 0x14u) == 0);
        CHECK(memcmp(back + o.sig + 4u * 0x14u, orig + o.sig + 4u * 0x14u,
                     o.b - (o.sig + 4u * 0x14u)) == 0);
        CHECK(memcmp(back + o.pixels, orig + o.pixels,
                     total - o.pixels) == 0);
        free(back);
    }
    /* a second pass finds nothing to do */
    CHECK(grfi_repair_save_file(path, all, &ops) == 0);
    CHECK(!file_exists(bak));

    /* the failing pass: the signer dies on the preview's verify
     * call (calls 1..7 re-sign the seven parts into their records;
     * calls 8..14 verify them over the written file, so call 11 is
     * the preview's) -- the original file must stand untouched and
     * the backup stays */
    CHECK(grfi_write_whole(path, orig, total) == 1);
    m.calls = 0; m.fail_on = 11;
    CHECK(grfi_repair_save_file(path, all, &ops) == -1);
    CHECK(file_exists(bak) && !file_exists(tmp));
    {
        uint8_t *back = NULL;
        size_t blen = 0;
        CHECK(grfi_read_whole(path, &back, &blen) == 1 && blen == total);
        CHECK(memcmp(back, orig, total) == 0);
        free(back);
        back = NULL;
        CHECK(grfi_read_whole(bak, &back, &blen) == 1 && blen == total);
        CHECK(memcmp(back, orig, total) == 0);   /* the kept copy */
        free(back);
    }
    remove(bak);

    /* the whole 0.2.20 story in one file: B zero, the layer zero,
     * the header copy as pen, and only digests 0, 3 and 4 signed.
     * The full-reader validator refuses it on the four unsigned
     * digests and on the layer and pen bits; the repair pass then
     * brings it to a save the validator accepts whole. */
    total = grfi_build_save(img, sizeof img, 1, 4, &all[1], canvas,
                            NULL, 0, soff, slen);
    CHECK(total == grfi_file_size(&all[1]));
    memset(img + o.b, 0, all[1].b);
    memset(img + o.records, 0, GRFI_RECORDS_BYTES);
    memcpy(img + o.pen, img + o.header, GRFI_HEADER_BYTES);
    sign_all_mock(img, &all[1], &m);
    memset(img + o.sig + 1u * 0x14u, 0, 0x14);   /* parts 1, 2, 5, 6 */
    memset(img + o.sig + 2u * 0x14u, 0, 0x14);   /* were never signed */
    memset(img + o.sig + 5u * 0x14u, 0, 0x14);
    memset(img + o.sig + 6u * 0x14u, 0, 0x14);
    {
        uint32_t f = grfi_validate_save(img, total, all, &ops);
        CHECK(f != 0);
        CHECK((f & (GRFI_V_DIGEST0 << 1)) != 0);
        CHECK((f & (GRFI_V_DIGEST0 << 2)) != 0);
        CHECK((f & (GRFI_V_DIGEST0 << 5)) != 0);
        CHECK((f & (GRFI_V_DIGEST0 << 6)) != 0);
        CHECK((f & GRFI_V_LAYER) != 0 && (f & GRFI_V_PEN) != 0);
        CHECK((f & (GRFI_V_DIGEST0 << 0)) == 0);   /* 0, 3, 4 signed */
        CHECK((f & (GRFI_V_DIGEST0 << 3)) == 0);
        CHECK((f & (GRFI_V_DIGEST0 << 4)) == 0);
    }
    CHECK(grfi_write_whole(path, img, total) == 1);
    m.calls = 0; m.fail_on = 0;
    CHECK(grfi_repair_save_file(path, all, &ops) == 1);
    CHECK(!file_exists(bak) && !file_exists(tmp));
    {
        uint8_t *back = NULL;
        size_t blen = 0;
        CHECK(grfi_read_whole(path, &back, &blen) == 1 && blen == total);
        CHECK(grfi_validate_save(back, blen, all, &ops) == 0);
        free(back);
    }
    /* a save 0.2.20 already repaired: B filled, its see-through words
     * still the key's grey. The visible words must not move. */
    total = grfi_build_save(img, sizeof img, 1, 4, &all[1], canvas,
                            NULL, 0, soff, slen);
    memcpy(orig, img, total);
    {
        uint32_t grey = grfi_565_to_bgra(GRFI_TRANSPARENT_KEY), n, keys = 0;
        for (n = 0; n < 128u * 128u; n++)
            if (canvas[n] == GRFI_TRANSPARENT_KEY) {
                memcpy(img + o.b + n * 4u, &grey, 4);
                keys++;
            }
        CHECK(keys > 0 && grey != 0 && (grey >> 24) == 0);
    }
    sign_all_mock(img, &all[1], &m);
    CHECK(grfi_validate_save(img, total, all, &ops) == GRFI_V_BALPHA);
    CHECK(grfi_repair_save_in_image(img, total, &all[1]) == 1);
    CHECK(memcmp(img + o.b, orig + o.b, all[1].b) == 0);
    CHECK(grfi_repair_save_in_image(img, total, &all[1]) == 0);
    /* a missing file is its own answer, and makes no backup */
    CHECK(grfi_repair_save_file("/nonexistent-dir-xyz/save.dat", all, &ops) == -2);
}

static void test_validate(void)
{
    static const grfi_block_sizes all[GRFI_KIND_COUNT] = {
        { 2048, 65536, 32768, 16384 }, { 2048, 65536, 32768, 16384 },
        { 3072, 524288, 262144, 131072 }, { 4096, 524288, 262144, 131072 },
        { 8192, 1048576, 524288, 262144 }
    };
    static uint8_t img[921468 + 16];
    static uint16_t canvas[384 * 256];
    grfi_offsets o;
    uint32_t soff[7], slen[7];
    uint32_t total, f;
    struct mock_sign m = { 0, 0 };
    struct grfi_sign_ops ops = { mock_sign, NULL, &m };
    size_t i;
    for (i = 0; i < 384u * 256u; i++)
        canvas[i] = (i % 7 == 0) ? GRFI_TRANSPARENT_KEY
                                 : (uint16_t)(i * 13 + 5);
    total = grfi_build_save(img, sizeof img, 2, 42, &all[2], canvas,
                            NULL, 0, soff, slen);
    CHECK(total == 921468u);
    grfi_offsets_of(&all[2], &o);
    sign_all_mock(img, &all[2], &m);
    /* a fresh import passes the full reader whole */
    CHECK(grfi_validate_save(img, total, all, &ops) == 0);
    /* a wrong size is refused before anything else is read */
    CHECK((grfi_validate_save(img, total - 4, all, &ops) & GRFI_V_SIZE) != 0);
    /* a broken magic is named */
    img[4] = 'X';
    f = grfi_validate_save(img, total, all, &ops);
    CHECK((f & GRFI_V_MAGIC) != 0);
    img[4] = 'J';
    /* one stale digest is named, by its part alone */
    img[o.sig + 2u * 0x14u] ^= 0xFF;
    f = grfi_validate_save(img, total, all, &ops);
    CHECK(f == (GRFI_V_DIGEST0 << 2));
    img[o.sig + 2u * 0x14u] ^= 0xFF;
    /* a half-alpha word in B is not the paint surface's */
    {
        uint32_t w = 0x80102030u;
        memcpy(img + o.b, &w, 4);
        f = grfi_validate_save(img, total, all, &ops);
        CHECK((f & GRFI_V_BALPHA) != 0);
    }
    /* a word in M's stride gap is named too */
    {
        uint32_t w = 0xFF102030u;
        memcpy(img + o.b + 384u * 4u, &w, 4);
        f = grfi_validate_save(img, total, all, &ops);
        CHECK((f & GRFI_V_BGAP) != 0);
    }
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

    /* read-back and removal (the repair pass and the remove
     * option both walk the ledger this way) */
    {
        grfi_ledger_entry e[4];
        CHECK(grfi_ledger_read(path, e, 4) == 2);
        CHECK(strcmp(e[0].hash, h1) == 0 && e[0].slot == 3);
        CHECK(strcmp(e[0].folder, "ABCDEF012345") == 0);
        CHECK(strcmp(e[1].hash, h2) == 0 && e[1].slot == 279);
        CHECK(grfi_ledger_remove(path, h1) == 1);
        CHECK(grfi_ledger_count(path) == 1);
        CHECK(!grfi_ledger_contains(path, h1));
        CHECK(grfi_ledger_contains(path, h2));
        CHECK(grfi_ledger_remove(path, h1) == 1);   /* already gone */
        CHECK(grfi_ledger_read(path, e, 4) == 1);
        CHECK(strcmp(e[0].hash, h2) == 0);
    }

    /* Review 3 (row 1114): a hand-edited ledger whose last line
     * has no final newline must not glue the next added entry onto
     * it (both entries would be lost). */
    {
        char path2[512];
        FILE *f;
        grfi_ledger_entry e[4];
        snprintf(path2, sizeof path2, "%s/ledger2.txt", root);
        f = fopen(path2, "wb");
        CHECK(f != NULL);
        fprintf(f, "%s 3 ABCDEF012345", h1);   /* no trailing newline */
        fclose(f);
        CHECK(grfi_ledger_add(path2, h2, 279, "012345ABCDEF") == 1);
        CHECK(grfi_ledger_count(path2) == 2);
        CHECK(grfi_ledger_read(path2, e, 4) == 2);
        CHECK(strcmp(e[0].hash, h1) == 0 && e[0].slot == 3);
        CHECK(strcmp(e[1].hash, h2) == 0 && e[1].slot == 279);
    }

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
    test_preview_b();
    test_repair_core();
    test_repair_file();
    test_validate();
    test_ledger_and_cap();
    if (failures) {
        fprintf(stderr, "graffiti_import: %d failure(s)\n", failures);
        return 1;
    }
    printf("graffiti_import: all checks passed\n");
    return 0;
}
