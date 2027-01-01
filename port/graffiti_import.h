/* graffiti_import.h -- ADD GRAFFITI: the EGT1 container, the graffiti
 * save.dat layout, a DXT3 decoder and the import ledger.
 *
 * The route is settled in CUSTOM-GRAFFITI-ROUTE-2026-12-20.md (the
 * Sudo-Claude Handoffs sheet, rows 433 and 443): a picture becomes one
 * EGT1 container in mods/graffiti-import/; the engine importer turns
 * each container into a real graffiti save with the game's own save
 * and signature machinery, and a ledger on the returned save path
 * stops a container being imported twice.
 *
 * Everything in this header is pure and host-tested
 * (tests/graffiti_import): the container parser, the save image
 * builder, the DXT3 (BC2) decoder the builder uses to fill the
 * editor's canvas block, the SHA-256 the container carries, and the
 * ledger. The guest-thread wiring -- the directory scan, the slot
 * probes, the game's own create/write/sign calls -- lives in
 * recomp_manual.c, which reads the block sizes from the game's own
 * tables at runtime; nothing size-like is baked in here beyond the
 * five canvases, which are the format's own constants (docs/mods.md).
 *
 * The container format (also written into docs/mods.md; Encore Studio
 * writes the same bytes from the PC side):
 *
 *   0   4   "EGT1"
 *   4   2   version, little-endian, 1
 *   6   1   size class: 0 SS, 1 S, 2 M, 3 L, 4 XL
 *   7   1   reserved, 0
 *   8   2   canvas width, little-endian
 *   10  2   canvas height, little-endian
 *   12  1   name length N (0..64), then N bytes of UTF-8 name
 *   ..  4   payload length P, little-endian
 *   ..  P   the payload: the canvas as DXT3 (BC2), row-major blocks
 *   ..  32  SHA-256 of the payload
 *
 * The canvas for a class is fixed: SS and S are 128x128, M is
 * 384x256, L is 512x256, XL is 1024x256, so P is fixed per class.
 * The name is the tag's display name as the maker chose it; the game
 * names saves GRAFFITInnn itself, so the importer only keeps the
 * name for the record, never for the save.
 */
#ifndef GRAFFITI_IMPORT_H
#define GRAFFITI_IMPORT_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "safe_write.h"   /* D6 rework: the ledger's safe writes and .bak reads */

/* ---- the five sizes ------------------------------------------------ */

#define GRFI_KIND_COUNT 5
#define GRFI_SLOTS 280 /* the game's own cap: two loops of i < 0x118 */

static const uint16_t grfi_canvas_w[GRFI_KIND_COUNT] = { 128, 128, 384, 512, 1024 };
static const uint16_t grfi_canvas_h[GRFI_KIND_COUNT] = { 128, 128, 256, 256, 256 };

static uint32_t grfi_dxt3_size(int kind)
{
    if (kind < 0 || kind >= GRFI_KIND_COUNT) return 0;
    return (uint32_t)(grfi_canvas_w[kind] / 4) * (grfi_canvas_h[kind] / 4) * 16u;
}

/* Slots left under the cap, never negative. */
static int grfi_room(int existing, int cap)
{
    return existing >= cap ? 0 : cap - existing;
}

/* ---- SHA-256 (FIPS 180-4) -------------------------------------------
 * Written for this feature: the container carries a SHA-256 of its
 * payload, and the ledger keys on it. */

typedef struct {
    uint32_t h[8];
    uint64_t total;
    uint8_t buf[64];
    size_t buflen;
} grfi_sha256_ctx;

static const uint32_t grfi_sha_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

#define GRFI_ROTR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void grfi_sha_block(grfi_sha256_ctx *c, const uint8_t *p)
{
    uint32_t w[64];
    int i;
    for (i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[4 * i] << 24) | ((uint32_t)p[4 * i + 1] << 16) |
               ((uint32_t)p[4 * i + 2] << 8) | (uint32_t)p[4 * i + 3];
    for (i = 16; i < 64; i++) {
        uint32_t s0 = GRFI_ROTR(w[i - 15], 7) ^ GRFI_ROTR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = GRFI_ROTR(w[i - 2], 17) ^ GRFI_ROTR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    {
        uint32_t a = c->h[0], b = c->h[1], d = c->h[3], e = c->h[4],
                 f = c->h[5], g = c->h[6], h = c->h[7], cc = c->h[2];
        for (i = 0; i < 64; i++) {
            uint32_t S1 = GRFI_ROTR(e, 6) ^ GRFI_ROTR(e, 11) ^ GRFI_ROTR(e, 25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = h + S1 + ch + grfi_sha_k[i] + w[i];
            uint32_t S0 = GRFI_ROTR(a, 2) ^ GRFI_ROTR(a, 13) ^ GRFI_ROTR(a, 22);
            uint32_t mj = (a & b) ^ (a & cc) ^ (b & cc);
            uint32_t t2 = S0 + mj;
            h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
        }
        c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
        c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
    }
}

static void grfi_sha256_init(grfi_sha256_ctx *c)
{
    static const uint32_t h0[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    memcpy(c->h, h0, sizeof h0);
    c->total = 0;
    c->buflen = 0;
}

static void grfi_sha256_update(grfi_sha256_ctx *c, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    c->total += len;
    while (len) {
        size_t take = 64 - c->buflen;
        if (take > len) take = len;
        memcpy(c->buf + c->buflen, p, take);
        c->buflen += take;
        p += take;
        len -= take;
        if (c->buflen == 64) {
            grfi_sha_block(c, c->buf);
            c->buflen = 0;
        }
    }
}

static void grfi_sha256_final(grfi_sha256_ctx *c, uint8_t out[32])
{
    uint64_t bits = c->total * 8;
    uint8_t pad = 0x80, zero = 0;
    int i;
    grfi_sha256_update(c, &pad, 1);
    while (c->buflen != 56) grfi_sha256_update(c, &zero, 1);
    {
        uint8_t lb[8];
        for (i = 0; i < 8; i++) lb[i] = (uint8_t)(bits >> (56 - 8 * i));
        /* feed the length without counting it in c->total's meaning;
           update() bumps total, which no longer matters */
        grfi_sha256_update(c, lb, 8);
    }
    for (i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t)(c->h[i] >> 24);
        out[4 * i + 1] = (uint8_t)(c->h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(c->h[i] >> 8);
        out[4 * i + 3] = (uint8_t)(c->h[i]);
    }
}

static void grfi_sha256(const void *data, size_t len, uint8_t out[32])
{
    grfi_sha256_ctx c;
    grfi_sha256_init(&c);
    grfi_sha256_update(&c, data, len);
    grfi_sha256_final(&c, out);
}

static void grfi_hex32(const uint8_t digest[32], char out[65])
{
    static const char hexd[] = "0123456789abcdef";
    int i;
    for (i = 0; i < 32; i++) {
        out[2 * i] = hexd[digest[i] >> 4];
        out[2 * i + 1] = hexd[digest[i] & 15];
    }
    out[64] = 0;
}

#undef GRFI_ROTR

/* ---- the EGT1 container --------------------------------------------- */

#define GRFI_EGT1_VERSION 1
#define GRFI_NAME_MAX 64

enum {
    GRFI_OK = 0,
    GRFI_E_SHORT,   /* the buffer ends before the format says it should */
    GRFI_E_MAGIC,   /* not an EGT1 container */
    GRFI_E_VERSION, /* a version this build does not read */
    GRFI_E_KIND,    /* a size class outside 0..4 */
    GRFI_E_CANVAS,  /* canvas fields that are not the class's canvas */
    GRFI_E_PAYLEN,  /* a payload length that is not the class's DXT3 size */
    GRFI_E_SHA      /* the payload does not match its SHA-256 */
};

typedef struct {
    int kind;
    uint16_t width, height;
    char name[GRFI_NAME_MAX + 1];
    const uint8_t *payload; /* into the parsed buffer */
    uint32_t payload_len;
} grfi_egt1;

/* Validate a whole container. On GRFI_OK, *out describes it; the
 * payload pointer borrows the input buffer. */
static int grfi_egt1_parse(const uint8_t *buf, size_t len, grfi_egt1 *out)
{
    size_t at;
    unsigned nlen;
    uint32_t plen;
    uint8_t digest[32];
    if (!buf || len < 13) return GRFI_E_SHORT;
    if (memcmp(buf, "EGT1", 4) != 0) return GRFI_E_MAGIC;
    if (((unsigned)buf[4] | ((unsigned)buf[5] << 8)) != GRFI_EGT1_VERSION)
        return GRFI_E_VERSION;
    if (buf[6] >= GRFI_KIND_COUNT) return GRFI_E_KIND;
    out->kind = buf[6];
    out->width = (uint16_t)(buf[8] | (buf[9] << 8));
    out->height = (uint16_t)(buf[10] | (buf[11] << 8));
    if (out->width != grfi_canvas_w[out->kind] ||
        out->height != grfi_canvas_h[out->kind])
        return GRFI_E_CANVAS;
    nlen = buf[12];
    if (nlen > GRFI_NAME_MAX) return GRFI_E_SHORT;
    at = 13 + nlen;
    if (len < at + 4) return GRFI_E_SHORT;
    memcpy(out->name, buf + 13, nlen);
    out->name[nlen] = 0;
    plen = (uint32_t)buf[at] | ((uint32_t)buf[at + 1] << 8) |
           ((uint32_t)buf[at + 2] << 16) | ((uint32_t)buf[at + 3] << 24);
    if (plen != grfi_dxt3_size(out->kind)) return GRFI_E_PAYLEN;
    at += 4;
    if (len < at + plen + 32) return GRFI_E_SHORT;
    if (len != at + plen + 32) return GRFI_E_SHORT; /* no trailing bytes */
    grfi_sha256(buf + at, plen, digest);
    if (memcmp(digest, buf + at + plen, 32) != 0) return GRFI_E_SHA;
    out->payload = buf + at;
    out->payload_len = plen;
    return GRFI_OK;
}

/* Write a container. Returns the total length, or 0 when the payload
 * is not the class's DXT3 size or the output is too small. The name
 * is truncated to GRFI_NAME_MAX bytes (on a byte boundary the caller
 * already guarantees; makers pass short names). */
static size_t grfi_egt1_build(uint8_t *out, size_t cap, int kind,
                              const char *name, const uint8_t *payload,
                              uint32_t payload_len)
{
    size_t nlen, total, at;
    uint8_t digest[32];
    if (kind < 0 || kind >= GRFI_KIND_COUNT) return 0;
    if (payload_len != grfi_dxt3_size(kind)) return 0;
    nlen = name ? strlen(name) : 0;
    if (nlen > GRFI_NAME_MAX) nlen = GRFI_NAME_MAX;
    total = 13 + nlen + 4 + payload_len + 32;
    if (!out || cap < total) return 0;
    memcpy(out, "EGT1", 4);
    out[4] = GRFI_EGT1_VERSION & 0xFF;
    out[5] = (GRFI_EGT1_VERSION >> 8) & 0xFF;
    out[6] = (uint8_t)kind;
    out[7] = 0;
    out[8] = (uint8_t)(grfi_canvas_w[kind] & 0xFF);
    out[9] = (uint8_t)(grfi_canvas_w[kind] >> 8);
    out[10] = (uint8_t)(grfi_canvas_h[kind] & 0xFF);
    out[11] = (uint8_t)(grfi_canvas_h[kind] >> 8);
    out[12] = (uint8_t)nlen;
    if (nlen) memcpy(out + 13, name, nlen);
    at = 13 + nlen;
    out[at] = (uint8_t)(payload_len & 0xFF);
    out[at + 1] = (uint8_t)((payload_len >> 8) & 0xFF);
    out[at + 2] = (uint8_t)((payload_len >> 16) & 0xFF);
    out[at + 3] = (uint8_t)((payload_len >> 24) & 0xFF);
    memcpy(out + at + 4, payload, payload_len);
    grfi_sha256(payload, payload_len, digest);
    memcpy(out + at + 4 + payload_len, digest, 32);
    return total;
}

/* ---- DXT3 (BC2) decode ----------------------------------------------
 * The importer needs the picture back as pixels to fill the editor's
 * RGB565 canvas block (the block the editor reload reads), and the
 * EGT1 payload is the only picture data the container carries. The
 * decode is the standard one: explicit 4-bit alpha, two RGB565
 * endpoints, four colours in 565 space expanded to 8 bits. */

static void grfi_expand565(uint16_t c, uint8_t rgb[3])
{
    unsigned r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    rgb[0] = (uint8_t)((r << 3) | (r >> 2));
    rgb[1] = (uint8_t)((g << 2) | (g >> 4));
    rgb[2] = (uint8_t)((b << 3) | (b >> 2));
}

/* argb_out receives w*h pixels, 0xAARRGGBB each. w and h are
 * multiples of 4 (every canvas is). */
static void grfi_dxt3_decode(const uint8_t *src, uint32_t w, uint32_t h,
                             uint32_t *argb_out)
{
    uint32_t bx, by, x, y;
    for (by = 0; by < h / 4; by++) {
        for (bx = 0; bx < w / 4; bx++) {
            const uint8_t *blk = src + ((size_t)by * (w / 4) + bx) * 16;
            uint16_t c0 = (uint16_t)(blk[8] | (blk[9] << 8));
            uint16_t c1 = (uint16_t)(blk[10] | (blk[11] << 8));
            uint8_t pal[4][3];
            uint32_t bits = (uint32_t)blk[12] | ((uint32_t)blk[13] << 8) |
                            ((uint32_t)blk[14] << 16) | ((uint32_t)blk[15] << 24);
            int i;
            grfi_expand565(c0, pal[0]);
            grfi_expand565(c1, pal[1]);
            for (i = 0; i < 3; i++) {
                pal[2][i] = (uint8_t)((2 * pal[0][i] + pal[1][i]) / 3);
                pal[3][i] = (uint8_t)((pal[0][i] + 2 * pal[1][i]) / 3);
            }
            for (y = 0; y < 4; y++) {
                for (x = 0; x < 4; x++) {
                    unsigned pi = y * 4 + x;
                    unsigned abyte = blk[y * 2 + (x / 2)];
                    unsigned anib = (x & 1) ? (abyte >> 4) : (abyte & 15);
                    unsigned a = anib * 17;
                    unsigned ci = (bits >> (2 * pi)) & 3;
                    argb_out[(by * 4 + y) * w + bx * 4 + x] =
                        ((uint32_t)a << 24) | ((uint32_t)pal[ci][0] << 16) |
                        ((uint32_t)pal[ci][1] << 8) | (uint32_t)pal[ci][2];
                }
            }
        }
    }
}

/* The editor's canvas key: pixels under half alpha are the
 * transparent colour, exactly as the game's own converter treats
 * them (the canvas is RGB565 and 0xC618 is its transparent key). */
#define GRFI_TRANSPARENT_KEY 0xC618u

/* The game's own RGB565 -> BGRA expansion (func_0012DFC0): the key
 * colour gets alpha 0, everything else alpha 0xFF, and the channels
 * are shifted up, not bit-replicated -- red is (px >> 8) & 0xF8,
 * green (px >> 3) & 0xFC, blue (px << 3) & 0xFF, so full red lands
 * at 0xF8, not 0xFF. The word is 0xAARRGGBB, the byte order the
 * preview texture is filled with. The preview fill uses this for
 * visible pixels only; the key becomes 0 there instead
 * (grfi_fill_preview_b). */
static uint32_t grfi_565_to_bgra(uint16_t px)
{
    uint32_t a = (px == GRFI_TRANSPARENT_KEY) ? 0u : 0xFFu;
    uint32_t r = ((uint32_t)px >> 8) & 0xF8u;
    uint32_t g = ((uint32_t)px >> 3) & 0xFCu;
    uint32_t b = ((uint32_t)px << 3) & 0xFFu;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

/* The preview layout (data_0022855C), one entry per kind: the
 * picture's columns and rows are the canvas's, placed in the B
 * block at this stride, in words. M is the case that matters: its
 * canvas is 384 wide inside a 512 stride, so the fill goes by
 * rows, never as one linear copy. B's size in the game's table is
 * exactly stride * rows * 4 for every kind. */
static const uint16_t grfi_preview_stride[GRFI_KIND_COUNT] = {
    128, 128, 512, 512, 1024
};

/* Fill a B block from a canvas, by rows at the layout stride.
 * Words outside the picture's columns stay as they are. Returns 1
 * when the block is large enough for the layout, 0 otherwise. */
static int grfi_fill_preview_b(uint8_t *b, uint32_t b_bytes, int kind,
                               const uint16_t *canvas565)
{
    uint32_t stride, cols, rows, r, c;
    if (!b || !canvas565 || kind < 0 || kind >= GRFI_KIND_COUNT) return 0;
    stride = grfi_preview_stride[kind];
    cols = grfi_canvas_w[kind];
    rows = grfi_canvas_h[kind];
    if (b_bytes < (stride * (rows - 1) + cols) * 4u) return 0;
    for (r = 0; r < rows; r++)
        for (c = 0; c < cols; c++) {
            uint16_t px = canvas565[r * cols + c];
            /* The key lands as all zero, not as the expansion's
             * colour under an alpha of 0: B is the editor's paint
             * surface, which is cleared to 0x00000000, so a real
             * save's unpainted pixels are 0 (decomps.md A.2/A.3).
             * The expansion's coloured key belongs to the tiles
             * path (func_0012DFC0), not to B's source. */
            uint32_t word = px == GRFI_TRANSPARENT_KEY ? 0u
                            : grfi_565_to_bgra(px);
            memcpy(b + (stride * r + c) * 4u, &word, 4);
        }
    return 1;
}

static void grfi_argb_to_canvas565(const uint32_t *argb, uint32_t count,
                                   uint16_t *out)
{
    uint32_t i;
    for (i = 0; i < count; i++) {
        uint32_t px = argb[i];
        unsigned a = px >> 24;
        unsigned r, g, b;
        if (a < 128) {
            out[i] = GRFI_TRANSPARENT_KEY;
            continue;
        }
        r = (px >> 16) & 0xFF;
        g = (px >> 8) & 0xFF;
        b = px & 0xFF;
        out[i] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    }
}

/* ---- the save.dat layout --------------------------------------------
 * What the game's writer (func_0012CCB0) puts in a graffiti save,
 * byte for byte: a 0x10 header, seven 0x14 signature records, then
 * the palette block A, the 565 canvas block C, the preview block B,
 * the tiles (the payload's block), the 0x2D0 layer record and the
 * 0x10 pen record. The game's size table lists its columns as
 * {palette, B, canvas, tiles}; the file's order is palette, canvas,
 * B, tiles -- B sits after the canvas in the file whatever the
 * table's column order says (Handoffs row 797, decomps.md A.1).
 * The block sizes {a, b, c, pixels} come from the game's own
 * tables (data_002285B8 / data_001EE538, identical); the importer
 * reads them from guest memory, so only the fixed parts live here. */

typedef struct {
    uint32_t a, b, c, pixels;
} grfi_block_sizes;

#define GRFI_HEADER_BYTES 0x10u
#define GRFI_SIG_BYTES (7u * 0x14u)
#define GRFI_RECORDS_BYTES 0x2D0u

static uint32_t grfi_file_size(const grfi_block_sizes *s)
{
    return GRFI_HEADER_BYTES + GRFI_SIG_BYTES + s->a + s->c + s->b +
           s->pixels + GRFI_RECORDS_BYTES + GRFI_HEADER_BYTES;
}

typedef struct {
    uint32_t header, sig, a, c, b, pixels, records, pen;
} grfi_offsets;

static void grfi_offsets_of(const grfi_block_sizes *s, grfi_offsets *o)
{
    o->header = 0;
    o->sig = GRFI_HEADER_BYTES;
    o->a = o->sig + GRFI_SIG_BYTES;
    o->c = o->a + s->a;
    o->b = o->c + s->c;
    o->pixels = o->b + s->b;
    o->records = o->pixels + s->pixels;
    o->pen = o->records + GRFI_RECORDS_BYTES;
}

/* The save header, as the editor builds it (func_0012E240): the
 * kind, the global slot index (page * 0x1c + slot in page, which is
 * just the slot), "JSRF", the rest zero. */
static void grfi_save_header(uint8_t hdr[16], int kind, int slot)
{
    memset(hdr, 0, 16);
    hdr[0] = (uint8_t)(kind & 7);
    hdr[1] = (uint8_t)slot;
    memcpy(hdr + 4, "JSRF", 4);
}

/* Build the whole save image in host memory. The payload (the
 * container's DXT3) goes at the head of the pixels block; the rest of
 * the block is zero (for M the game's table size is larger than the
 * canvas's DXT3 -- the game's own writer leaves the tail as whatever
 * its buffer held, and zero is the honest fill). canvas565, when not
 * NULL, fills the C block up to the canvas's pixel count, and fills
 * the B block with the picture expanded to BGRA at the preview
 * layout's stride (grfi_fill_preview_b): B is what the garage list's
 * preview and the editor's texture read (func_0012EDC0), and leaving
 * it zero -- as this builder did up to 0.2.19 -- shows a bare wall
 * there while the spray, which reads only the pixels block, is
 * perfect. The rest of C and all of A are zero: those blocks carry
 * the editor's working state and an imported tag has none. The
 * layer and pen records are NOT zero, though: the layer's fifteen
 * stamp parts each carry id -1 (zero would read as fifteen copies
 * of part 0, which the preview composite draws over the picture),
 * and the pen record is {0, 0, 0, 3} (the size indexes the part
 * tables; the header copy this builder wrote there up to 0.2.20
 * put "JSRF" in angleY and 0 in the size). Those two faults, over
 * a correct B, are what kept the preview blank on 0.2.20
 * (decomps.md A.3).
 *
 * sig_off/sig_len receive the seven ranges to sign, in the writer's
 * order: header, A, C, B, pixels, records, pen. The signature records
 * themselves (at o.sig) are left zero here; the caller writes each
 * digest into its record as it computes it, LAST, over the finished
 * image, in that file order.
 *
 * Returns the file size, or 0 when the output is too small, the kind is
 * none of the five, the payload is larger than the pixels block, or the
 * B block is too small for the picture it should have: a save without its
 * preview is not made. */
static uint32_t grfi_build_save(uint8_t *out, size_t cap, int kind, int slot,
                                const grfi_block_sizes *s,
                                const uint16_t *canvas565,
                                const uint8_t *payload, uint32_t payload_len,
                                uint32_t sig_off[7], uint32_t sig_len[7])
{
    grfi_offsets o;
    uint32_t total = grfi_file_size(s);
    int i;
    if (!out || cap < total || kind < 0 || kind >= GRFI_KIND_COUNT) return 0;
    if (payload_len > s->pixels) return 0;
    memset(out, 0, total);
    grfi_offsets_of(s, &o);
    grfi_save_header(out + o.header, kind, slot);
    if (canvas565) {
        uint32_t count = (uint32_t)grfi_canvas_w[kind] * grfi_canvas_h[kind];
        if (count * 2u > s->c) count = s->c / 2u;
        memcpy(out + o.c, canvas565, count * 2u);
        if (!grfi_fill_preview_b(out + o.b, s->b, kind, canvas565)) return 0;
    }
    if (payload_len) memcpy(out + o.pixels, payload, payload_len);
    /* The layer record: fifteen stamp parts of 0x30, every id -1 --
     * an import has no stamps. The rest of each part stays zero
     * from the memset. */
    for (i = 0; i < 15; i++) {
        uint32_t minus_one = 0xFFFFFFFFu;
        memcpy(out + o.records + (size_t)i * 0x30u, &minus_one, 4);
    }
    /* The pen record: {angleX, angleY, angleZ, size} = {0, 0, 0, 3};
     * only the size needs writing over the memset's zeros. */
    {
        uint32_t pen_size = 3;
        memcpy(out + o.pen + 12, &pen_size, 4);
    }
    sig_off[0] = o.header;  sig_len[0] = GRFI_HEADER_BYTES;
    sig_off[1] = o.a;       sig_len[1] = s->a;
    sig_off[2] = o.c;       sig_len[2] = s->c;
    sig_off[3] = o.b;       sig_len[3] = s->b;
    sig_off[4] = o.pixels;  sig_len[4] = s->pixels;
    sig_off[5] = o.records; sig_len[5] = GRFI_RECORDS_BYTES;
    sig_off[6] = o.pen;     sig_len[6] = GRFI_HEADER_BYTES;
    return total;
}

/* ---- the preview repair pass ------------------------------------------
 * Saves imported before the seven-part fix carry one or more of
 * its faults: a zero B block (pre-0.2.20 imports: the spray was
 * perfect and the garage preview a bare wall), a B whose see-through
 * words still carry the key's grey (0.2.20's own fill), a layer record of
 * fifteen part-0 ids, and a pen record that is a copy of the
 * header. The repair derives B from the save's own C block --
 * which the importer wrote truthfully, linearly at the canvas's
 * width -- with the same conversion and stride placement as a
 * fresh import, and normalises the layer and pen records to the
 * values a fresh import writes. It only ever touches the exact
 * shapes the old builder produced: a layer with anything in it,
 * or a pen that is not the header copy, belongs to the game's
 * editor and is left exactly as it is -- and the pass only walks
 * ledger-listed saves, which are imports by construction. All
 * seven digests are then recomputed, last, in file order, because
 * an old import can carry records that are zero or stale for the
 * parts the old passes never re-signed; the game's signature
 * itself is the caller's machinery (grfi_sign_ops), because the
 * digest is the game's XCalculateSignature, not a hash this
 * header owns. */

struct grfi_sign_ops {
    int (*sign)(void *ctx, const uint8_t *data, uint32_t len,
                uint8_t out[0x14]);   /* 1 = the digest is in out */
    void (*log)(void *ctx, const char *line);   /* may be NULL */
    void *ctx;
};

/* Repair one save image in memory: fix each of the old builders'
 * fault shapes that is present, and no other byte. Returns 1
 * when anything changed, 0 when no repair was needed (no fault
 * shape present -- an editor save, or one already repaired), -1
 * when the image is not a graffiti save of the sizes given. */
static int grfi_repair_save_in_image(uint8_t *img, size_t len,
                                     const grfi_block_sizes *s)
{
    grfi_offsets o;
    uint32_t i;
    int kind, changed = 0;
    if (!img || !s || len != grfi_file_size(s)) return -1;
    kind = img[0] & 7;
    if (kind >= GRFI_KIND_COUNT) return -1;
    if (memcmp(img + 4, "JSRF", 4) != 0) return -1;
    grfi_offsets_of(s, &o);
    /* B all zero -- a pre-0.2.20 import: rebuild it from C, which
     * the importer wrote truthfully (canvas-width rows, linear). */
    {
        int b_zero = 1;
        for (i = 0; i < s->b; i++)
            if (img[o.b + i]) { b_zero = 0; break; }
        if (b_zero) {
            uint32_t count = (uint32_t)grfi_canvas_w[kind] *
                             grfi_canvas_h[kind];
            const uint16_t *canvas = (const uint16_t *)(img + o.c);
            if (count * 2u > s->c) return -1;
            if (!grfi_fill_preview_b(img + o.b, s->b, kind, canvas))
                return -1;
            changed = 1;
        } else {
            /* 0.2.20 filled B but left the key's grey under alpha 0,
             * which filtering can pull into the picture's edge. C says
             * which pixels are the key; a real save's are already 0. */
            const uint32_t grey = grfi_565_to_bgra(GRFI_TRANSPARENT_KEY);
            const uint32_t stride = grfi_preview_stride[kind];
            const uint32_t cols = grfi_canvas_w[kind];
            const uint32_t rows = grfi_canvas_h[kind];
            uint32_t r, c;
            if (cols * rows * 2u > s->c || stride * rows * 4u > s->b)
                return -1;
            for (r = 0; r < rows; r++)
                for (c = 0; c < cols; c++) {
                    uint8_t *at = img + o.b + ((size_t)stride * r + c) * 4u;
                    uint32_t word;
                    uint16_t px;
                    memcpy(&word, at, 4);
                    memcpy(&px, img + o.c + ((size_t)cols * r + c) * 2u, 2);
                    if (word != grey || px != GRFI_TRANSPARENT_KEY) continue;
                    memset(at, 0, 4);
                    changed = 1;
                }
        }
    }
    /* The layer record all zero -- every import the old builder
     * wrote: fifteen parts with id 0. Give the parts the import's
     * own id, -1. A layer with anything in it is not this shape. */
    {
        int layer_zero = 1;
        for (i = 0; i < GRFI_RECORDS_BYTES; i++)
            if (img[o.records + i]) { layer_zero = 0; break; }
        if (layer_zero) {
            for (i = 0; i < 15; i++) {
                uint32_t minus_one = 0xFFFFFFFFu;
                memcpy(img + o.records + (size_t)i * 0x30u,
                       &minus_one, 4);
            }
            changed = 1;
        }
    }
    /* The pen record still the old builder's copy of the header:
     * write the pen an import carries, {0, 0, 0, 3}. Any other
     * pen is not this shape. */
    if (memcmp(img + o.pen, img + o.header, GRFI_HEADER_BYTES) == 0) {
        uint32_t pen_size = 3;
        memset(img + o.pen, 0, GRFI_HEADER_BYTES);
        memcpy(img + o.pen + 12, &pen_size, 4);
        changed = 1;
    }
    return changed;
}

static int grfi_read_whole(const char *path, uint8_t **out, size_t *len)
{
    FILE *f = fopen(path, "rb");
    long n;
    uint8_t *buf;
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    n = ftell(f);
    if (n <= 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    buf = (uint8_t *)malloc((size_t)n);
    if (!buf) { fclose(f); return 0; }
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        fclose(f);
        return 0;
    }
    fclose(f);
    *out = buf;
    *len = (size_t)n;
    return 1;
}

static int grfi_write_whole(const char *path, const uint8_t *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    if (len && fwrite(data, 1, len, f) != len) { fclose(f); return 0; }
    /* D6 rework: flushed and synced before the close, so a repaired
     * save or its backup copy is on the device, not only in a buffer. */
    if (!safe_flush_file(f)) { fclose(f); return 0; }
    return fclose(f) == 0;
}

/* Repair one save file on disk, keeping the player safe at every
 * step: a copy of the original is written to "<path>.grfibak"
 * before anything else happens and is kept until the repaired
 * image has passed the game's own signature check -- every one of
 * the seven digests recomputed over the written file's blocks and
 * compared with its records, which is what the game's loaders do.
 * The repaired image is written to "<path>.grfitmp" and renamed
 * over the original only after that check passes, so the file at
 * path is never a half-repaired save. On success the backup copy
 * is removed. Returns 1 repaired, 0 no repair needed, -1 failed
 * (the original is untouched and the backup, if one was made,
 * stays), -2 the file could not be read at all. */
static int grfi_repair_save_file(const char *path,
                                 const grfi_block_sizes sizes[GRFI_KIND_COUNT],
                                 const struct grfi_sign_ops *ops)
{
    char bak[1024], tmp[1024];
    uint8_t *img = NULL, *chk = NULL;
    size_t len = 0, chk_len = 0;
    grfi_offsets o;
    const grfi_block_sizes *s;
    uint8_t digest[0x14];
    int kind, rc, i;
    if (!path || !sizes || !ops || !ops->sign) return -1;
    if (snprintf(bak, sizeof bak, "%s.grfibak", path) >= (int)sizeof bak ||
        snprintf(tmp, sizeof tmp, "%s.grfitmp", path) >= (int)sizeof tmp)
        return -1;
    if (!grfi_read_whole(path, &img, &len)) return -2;
    kind = img[0] & 7;
    if (kind >= GRFI_KIND_COUNT) { free(img); return -1; }
    s = &sizes[kind];
    if (!grfi_write_whole(bak, img, len)) { free(img); return -1; }
    rc = grfi_repair_save_in_image(img, len, s);
    if (rc <= 0) {          /* 0: nothing to do; -1: not a save we know */
        remove(bak);
        free(img);
        return rc;
    }
    grfi_offsets_of(s, &o);
    /* Every digest is recomputed, last, in file order (row 797):
     * the full reader checks all seven, and an old import can
     * carry records that are zero or stale for parts the old
     * passes never re-signed. The part names are the reader's:
     * header, palette, canvas, preview, tiles, layer, pen. */
    {
        static const char *names[7] = {
            "header", "palette", "canvas", "preview",
            "tiles", "layer", "pen"
        };
        uint32_t soff[7], slen[7];
        soff[0] = o.header;  slen[0] = GRFI_HEADER_BYTES;
        soff[1] = o.a;       slen[1] = s->a;
        soff[2] = o.c;       slen[2] = s->c;
        soff[3] = o.b;       slen[3] = s->b;
        soff[4] = o.pixels;  slen[4] = s->pixels;
        soff[5] = o.records; slen[5] = GRFI_RECORDS_BYTES;
        soff[6] = o.pen;     slen[6] = GRFI_HEADER_BYTES;
        for (i = 0; i < 7; i++) {
            char line[96];
            if (!ops->sign(ops->ctx, img + soff[i], slen[i], digest)) {
                free(img);
                return -1;
            }
            memcpy(img + o.sig + (size_t)i * 0x14u, digest, 0x14);
            if (ops->log) {
                snprintf(line, sizeof line,
                         "[GRFI] repair: re-signed %s (part %d of 7)",
                         names[i], i + 1);
                ops->log(ops->ctx, line);
            }
        }
    }
    if (!grfi_write_whole(tmp, img, len)) { free(img); return -1; }
    free(img);
    img = NULL;
    if (!grfi_read_whole(tmp, &chk, &chk_len) || chk_len != len) {
        remove(tmp);
        free(chk);
        return -1;
    }
    {
        uint32_t soff[7], slen[7];
        grfi_offsets oo;
        grfi_offsets_of(s, &oo);
        soff[0] = oo.header;  slen[0] = GRFI_HEADER_BYTES;
        soff[1] = oo.a;       slen[1] = s->a;
        soff[2] = oo.c;       slen[2] = s->c;
        soff[3] = oo.b;       slen[3] = s->b;
        soff[4] = oo.pixels;  slen[4] = s->pixels;
        soff[5] = oo.records; slen[5] = GRFI_RECORDS_BYTES;
        soff[6] = oo.pen;     slen[6] = GRFI_HEADER_BYTES;
        for (i = 0; i < 7; i++) {
            if (!ops->sign(ops->ctx, chk + soff[i], slen[i], digest) ||
                memcmp(digest, chk + oo.sig + (size_t)i * 0x14u, 0x14) != 0) {
                remove(tmp);
                free(chk);
                return -1;
            }
        }
    }
    free(chk);
    if (rename(tmp, path) != 0) { remove(tmp); return -1; }
    remove(bak);   /* the repaired save passed the game's own check */
    return 1;
}

/* ---- the full-reader validator ----------------------------------------
 * What the game's full save reader (func_0012D6C0) checks before a
 * graffiti save is used -- the exact file size for the header's
 * kind, the JSRF magic, and all seven digests -- plus the content
 * the garage preview's composite needs beyond the reader's own
 * checks (decomps.md A.3): the layer's fifteen ids all -1, the pen
 * {0, 0, 0, 3}, B's picture words solid (alpha 0xFF) or all zero, as
 * the paint surface is cleared, and its stride gaps zero. Returns a bitmask of
 * GRFI_V_* faults; 0 is a save the reader accepts and the preview
 * can draw. The host suite holds the old builder's shapes against
 * it: a save signed only in parts 0, 3 and 4 fails on the other
 * four digests, and the fully-signed 0.2.20 shape fails on the
 * layer and pen bits. */

#define GRFI_V_SIZE   0x001u
#define GRFI_V_MAGIC  0x002u
#define GRFI_V_DIGEST0 0x004u   /* bits 2..8: digests 0..6 */
#define GRFI_V_LAYER  0x200u
#define GRFI_V_PEN    0x400u
#define GRFI_V_BALPHA 0x800u
#define GRFI_V_BGAP   0x1000u

static uint32_t grfi_validate_save(const uint8_t *img, size_t len,
                                   const grfi_block_sizes sizes[GRFI_KIND_COUNT],
                                   const struct grfi_sign_ops *ops)
{
    grfi_offsets o;
    const grfi_block_sizes *s;
    uint32_t faults = 0;
    int kind, i;
    if (!img || !sizes || !ops || !ops->sign) return GRFI_V_SIZE;
    if (len < GRFI_HEADER_BYTES) return GRFI_V_SIZE;
    kind = img[0] & 7;
    if (kind >= GRFI_KIND_COUNT) return GRFI_V_SIZE | GRFI_V_MAGIC;
    s = &sizes[kind];
    if (len != grfi_file_size(s)) return GRFI_V_SIZE;
    if (memcmp(img + 4, "JSRF", 4) != 0) faults |= GRFI_V_MAGIC;
    grfi_offsets_of(s, &o);
    {
        uint32_t soff[7], slen[7];
        uint8_t digest[0x14];
        soff[0] = o.header;  slen[0] = GRFI_HEADER_BYTES;
        soff[1] = o.a;       slen[1] = s->a;
        soff[2] = o.c;       slen[2] = s->c;
        soff[3] = o.b;       slen[3] = s->b;
        soff[4] = o.pixels;  slen[4] = s->pixels;
        soff[5] = o.records; slen[5] = GRFI_RECORDS_BYTES;
        soff[6] = o.pen;     slen[6] = GRFI_HEADER_BYTES;
        for (i = 0; i < 7; i++) {
            if (!ops->sign(ops->ctx, img + soff[i], slen[i], digest) ||
                memcmp(digest, img + o.sig + (size_t)i * 0x14u, 0x14) != 0)
                faults |= GRFI_V_DIGEST0 << i;
        }
    }
    for (i = 0; i < 15; i++) {
        uint32_t id;
        memcpy(&id, img + o.records + (size_t)i * 0x30u, 4);
        if (id != 0xFFFFFFFFu) { faults |= GRFI_V_LAYER; break; }
    }
    {
        uint32_t pen[4];
        memcpy(pen, img + o.pen, sizeof pen);
        if (pen[0] || pen[1] || pen[2] || pen[3] != 3u)
            faults |= GRFI_V_PEN;
    }
    {
        uint32_t stride = grfi_preview_stride[kind];
        uint32_t cols = grfi_canvas_w[kind], rows = grfi_canvas_h[kind];
        uint32_t r, c;
        if (s->b < stride * rows * 4u) {
            faults |= GRFI_V_SIZE;
        } else {
            for (r = 0; r < rows; r++)
                for (c = 0; c < stride; c++) {
                    uint32_t w;
                    memcpy(&w, img + o.b + ((size_t)stride * r + c) * 4u, 4);
                    if (c < cols) {
                        uint32_t a = w >> 24;
                        if (a != 0xFFu && w) faults |= GRFI_V_BALPHA;
                    } else if (w) {
                        faults |= GRFI_V_BGAP;
                    }
                }
        }
    }
    return faults;
}

/* ---- the ledger -------------------------------------------------------
 * One line per imported container: "<sha256 hex> <slot> <folder>".
 * The folder is the one the game's create returned (the XDK hashed
 * form), which is what makes the entry a record of a real save. */

static int grfi_ledger_find(const char *path, const char *hash_hex,
                            int *count_out)
{
    FILE *f;
    char line[256];
    int found = 0, count = 0;
    if (count_out) *count_out = 0;
    if (!path) return 0;
    f = safe_fopen_read_text(path);   /* D6 rework: a lost ledger reads its .bak */
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        char hex[65];
        if (sscanf(line, "%64s", hex) == 1 && strlen(hex) == 64) {
            count++;
            if (hash_hex && strcmp(hex, hash_hex) == 0) found = 1;
        }
    }
    fclose(f);
    if (count_out) *count_out = count;
    return found;
}

static int grfi_ledger_contains(const char *path, const char *hash_hex)
{
    return grfi_ledger_find(path, hash_hex, NULL);
}

static int grfi_ledger_count(const char *path)
{
    int n = 0;
    grfi_ledger_find(path, NULL, &n);
    return n;
}

/* Append one entry. Returns 1 when the line is in the file
 * afterwards (including when it was already there), 0 on any write
 * failure. */
static int grfi_ledger_add(const char *path, const char *hash_hex, int slot,
                           const char *folder)
{
    /* D6 rework: the ledger is rewritten whole through
     * safe_write_bytes (the old append could leave a torn last line
     * if power went mid-append): the existing bytes are read through
     * the .bak-aware reader, the new line is appended in memory, and
     * the whole file lands atomically with the old one kept as .bak. */
    FILE *f;
    char *buf = NULL;
    size_t len = 0, cap = 0;
    char line[256];
    int ll;
    if (!path || !hash_hex) return 0;
    if (grfi_ledger_contains(path, hash_hex)) return 1;
    f = safe_fopen_read_text(path);
    if (f) {
        char chunk[1024];
        size_t nr;
        while ((nr = fread(chunk, 1, sizeof chunk, f)) > 0) {
            if (len + nr + 1 > cap) {
                size_t ncap = (len + nr + 1) * 2 + 256;
                char *nb = (char *)realloc(buf, ncap);
                if (!nb) { free(buf); fclose(f); return 0; }
                buf = nb;
                cap = ncap;
            }
            memcpy(buf + len, chunk, nr);
            len += nr;
        }
        if (ferror(f)) { free(buf); fclose(f); return 0; }   /* a read that failed partway must not be rebuilt over (Review 3) */
        fclose(f);
    }
    else if (safe_store_unreadable(path)) return 0;   /* there but unreadable: keep it as it stands (Review 3) */
    ll = snprintf(line, sizeof line, "%s %d %s\n", hash_hex, slot,
                  folder ? folder : "");
    if (ll < 0 || (size_t)ll >= sizeof line) { free(buf); return 0; }
    if (!safe_buf_append_line(&buf, &len, &cap, line, (size_t)ll)) { free(buf); return 0; }
    if (!safe_write_bytes(path, buf ? buf : "", len)) { free(buf); return 0; }
    free(buf);
    return grfi_ledger_contains(path, hash_hex);
}

typedef struct {
    char hash[65];
    int slot;
    char folder[64];
} grfi_ledger_entry;

/* Read every entry, in file order. Returns the number stored in
 * out (at most max), 0 when the ledger is missing or unreadable. */
static int grfi_ledger_read(const char *path, grfi_ledger_entry *out, int max)
{
    FILE *f;
    char line[256];
    int n = 0;
    if (!path || !out || max <= 0) return 0;
    f = safe_fopen_read_text(path);   /* D6 rework: .bak fallback, as above */
    if (!f) return 0;
    while (n < max && fgets(line, sizeof line, f)) {
        char hex[65], folder[64];
        int slot;
        folder[0] = 0;
        if (sscanf(line, "%64s %d %63s", hex, &slot, folder) >= 2 &&
            strlen(hex) == 64) {
            memcpy(out[n].hash, hex, 65);
            out[n].slot = slot;
            memcpy(out[n].folder, folder, strlen(folder) + 1);
            n++;
        }
    }
    fclose(f);
    return n;
}

/* Drop one entry by hash: the file is rewritten without it,
 * whole, through safe_write_bytes (D6 rework: temp + flush + .bak
 * + rename, so a failure or crash mid-rewrite leaves the ledger as
 * it was). Returns 1 when the entry is gone afterwards (including
 * when it was never there), 0 on failure. */
static int grfi_ledger_remove(const char *path, const char *hash_hex)
{
    FILE *f;
    char line[256];
    char *buf = NULL;
    size_t len = 0, cap = 0;
    int ok;
    if (!path || !hash_hex) return 0;
    if (!grfi_ledger_contains(path, hash_hex)) return 1;
    f = safe_fopen_read_text(path);
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        char hex[65];
        size_t pl;
        if (sscanf(line, "%64s", hex) == 1 && strcmp(hex, hash_hex) == 0)
            continue;
        pl = strlen(line);
        if (len + pl + 1 > cap) {
            size_t ncap = (len + pl + 1) * 2 + 256;
            char *nb = (char *)realloc(buf, ncap);
            if (!nb) { free(buf); fclose(f); return 0; }
            buf = nb;
            cap = ncap;
        }
        memcpy(buf + len, line, pl);
        len += pl;
    }
    fclose(f);
    ok = safe_write_bytes(path, buf ? buf : "", len);
    free(buf);
    if (!ok) return 0;
    return !grfi_ledger_contains(path, hash_hex);
}

/* ---- the guest buffer contract --------------------------------------
 * The wiring's two guest buffers (a 1 KB scratch and one staging
 * buffer) are acquired through this contract, and the contract is
 * the fix for the 0.2.17/0.2.18 boot freeze (Handoffs rows 662/663):
 * the first wiring asked the game's operator new for a heap ADDRESS
 * as the size (17,710,384 bytes = 0x010E3D30 on the owner's phone),
 * kept the block, and the graffiti section later died unable to
 * find 7,855,104 bytes for tex_eng.dat. So:
 *
 *   - the staging request is the computed need -- the largest block
 *     in the game's own writer table, read at runtime -- never a
 *     pointer or anything derived from one;
 *   - any size over the cap is refused BEFORE the allocator is
 *     called, and the refusal is logged. The cap is 2 MiB: four
 *     times the largest block in that table (0x80000), and a guest
 *     heap address is at least 0x01000000, eight times the cap, so
 *     no pointer can ever be a legal request;
 *   - every allocation is freed on every return path: refusals call
 *     nothing, a failed staging allocation frees a scratch taken by
 *     the same call, growth frees the block it replaces, and the
 *     release frees both exactly once;
 *   - every request is named in a [GRFI] log line with its size.
 *
 * The buffers themselves are standing state in the wiring (bounded,
 * reused by every run); acquire is idempotent against them, which
 * the suite covers alongside the failure paths. */

#define GRFI_SCRATCH_BYTES 0x400u
#define GRFI_ALLOC_CAP     0x200000u

struct grfi_alloc_ops {
    uint32_t (*alloc)(void *ctx, uint32_t size);   /* 0 = failed */
    void     (*release)(void *ctx, uint32_t ptr);
    void     (*log)(void *ctx, const char *line);  /* one [GRFI] line */
    void *ctx;
};

struct grfi_buffers {
    uint32_t scratch;      /* GRFI_SCRATCH_BYTES once up */
    uint32_t staging;      /* the staging block */
    uint32_t staging_len;  /* its size */
};

static int grfi_buffers_acquire(const struct grfi_alloc_ops *ops,
                                uint32_t need_stage,
                                struct grfi_buffers *b)
{
    char line[128];
    int fresh_scratch = 0;

    if (need_stage == 0 || need_stage > GRFI_ALLOC_CAP) {
        snprintf(line, sizeof line,
                 "[GRFI] import refused: staging size %u over the cap %u",
                 need_stage, GRFI_ALLOC_CAP);
        ops->log(ops->ctx, line);
        return 0;
    }
    if (!b->scratch) {
        snprintf(line, sizeof line, "[GRFI] alloc %u bytes (scratch)",
                 GRFI_SCRATCH_BYTES);
        ops->log(ops->ctx, line);
        b->scratch = ops->alloc(ops->ctx, GRFI_SCRATCH_BYTES);
        if (!b->scratch) {
            ops->log(ops->ctx, "[GRFI] import skipped: scratch alloc failed");
            return 0;
        }
        fresh_scratch = 1;
    }
    if (need_stage > b->staging_len) {
        uint32_t p;
        snprintf(line, sizeof line, "[GRFI] alloc %u bytes (staging)",
                 need_stage);
        ops->log(ops->ctx, line);
        p = ops->alloc(ops->ctx, need_stage);
        if (!p) {
            snprintf(line, sizeof line,
                     "[GRFI] import skipped: staging alloc of %u bytes failed",
                     need_stage);
            ops->log(ops->ctx, line);
            if (fresh_scratch) {   /* second failed: free the first */
                ops->release(ops->ctx, b->scratch);
                b->scratch = 0;
            }
            return 0;
        }
        if (b->staging) ops->release(ops->ctx, b->staging);  /* growth */
        b->staging = p;
        b->staging_len = need_stage;
    }
    return 1;
}

static void grfi_buffers_release(const struct grfi_alloc_ops *ops,
                                 struct grfi_buffers *b)
{
    if (b->staging) {
        ops->release(ops->ctx, b->staging);
        b->staging = 0;
        b->staging_len = 0;
    }
    if (b->scratch) {
        ops->release(ops->ctx, b->scratch);
        b->scratch = 0;
    }
}

/* Take a half-made save away again. path is the save's folder as the create
 * returned it ("U:\85BE4CFBC301\"), with or without the file name after it.
 * Its three files go, then the folder, each named in full through del.
 * The third file matters (Review 3): a save folder holds save.dat,
 * SaveMeta.xbx and SaveImage.xbx, and a delete that left SaveImage.xbx
 * behind left the folder undeletable and every retry refused.
 *
 * Not the game's own XDeleteSaveGame: that walks the folder and opens each
 * entry by bare name against the folder's handle, which the kernel layer does
 * not follow, so the names land in the game's folder and the player's game
 * files are what goes. Anything that is not one folder on U: is refused.
 * Returns how many of the four went. */
static int grfi_partial_remove(const char *path, int (*del)(const char *xbox_path))
{
    char folder[96], full[128];
    const char *f, *end;
    size_t n;
    int gone = 0;
    if (!path || strncmp(path, "U:\\", 3) != 0) return 0;
    f = path + 3;
    end = strchr(f, '\\');
    n = end ? (size_t)(end - f) : strlen(f);
    if (!end || n == 0 || n >= sizeof folder || f[0] == '.') return 0;
    memcpy(folder, f, n);
    folder[n] = 0;
    snprintf(full, sizeof full, "U:\\%s\\save.dat", folder);
    gone += del(full) != 0;
    snprintf(full, sizeof full, "U:\\%s\\SaveMeta.xbx", folder);
    gone += del(full) != 0;
    snprintf(full, sizeof full, "U:\\%s\\SaveImage.xbx", folder);
    gone += del(full) != 0;
    snprintf(full, sizeof full, "U:\\%s", folder);
    gone += del(full) != 0;
    return gone;
}

/* ---- removing an imported tag (REMOVE IMPORTED TAG, the S3 redo) -----
 * The game itself has no delete for graffiti saves (checked against
 * the matched decomp: XDeleteSaveGame's only caller is the save
 * writer cleaning up its own failed write), so the overlay offers
 * the removal. The first wired version (0.2.22) deleted through
 * XDeleteSaveGame anyway; its folder walk escaped through dot
 * handles, took game files, and the next boot's re-register cleanup
 * took the player's saves (Handoffs row 968 is the post-mortem and
 * the plan this redo follows). So, in order:
 *
 *   1. the gate: only while the tag builder/importer is idle, no
 *      list scan is in flight and the graffiti screen is not live
 *      (the wiring reads all three), and the row's master switch
 *      is on;
 *   2. verify: the folder comes from the ledger entry, and the
 *      Name= value inside that folder's SaveMeta.xbx must match
 *      the tag's GRAFFITInnn (the game's own title for the slot,
 *      below) -- a mismatch refuses, before anything is copied
 *      or deleted;
 *   3. backup first: the whole UDATA title folder is copied into
 *      save-backups/<stamp>-remove and every copied file verified
 *      against its source; a failed or unverifiable copy refuses
 *      the removal outright;
 *   4. in-use clearing: the character-slot grids the texture-cache
 *      builder (func_0002DBE0) walks -- 2 pages x 4 rows x 5
 *      columns -- where a cell is custom (func_0003A870) and holds
 *      this save (func_0003A820), restore the stock slot
 *      (data_001EE470[row][column], through func_0003A7F0) and clear
 *      the custom flag (func_0003A840) -- the exact sequence
 *      func_0002DBE0 runs when a custom save fails to load;
 *   5. a dry-run log line naming the full paths and their sizes,
 *      before anything is deleted;
 *   6. the delete itself, in grfi_partial_remove's shape: each path
 *      in full through the kernel delete (which fix B confines to
 *      the save folders and logs, one [FILE] line per path) --
 *      U:\<folder>\save.dat, U:\<folder>\SaveMeta.xbx,
 *      U:\<folder>\SaveImage.xbx, then U:\<folder>. Never
 *      XDeleteSaveGame, never a bare name against a folder handle;
 *   7. the ledger entry drops LAST, and only when the delete
 *      landed: any failed step leaves the entry in place, so a
 *      half-removed tag stays listed and can be retried. The
 *      clearing in step 4 is idempotent, so a retry is safe.
 *
 * The sequence here is pure and host-tested behind an ops table,
 * like the buffer contract above; the wiring supplies the guest
 * and host sides. The done/ copy of the container is never
 * touched: the importer scans only the import folder itself, so
 * the leftover file cannot re-import on its own. */

static const char *const grfi_kind_label[GRFI_KIND_COUNT] = {
    "SS", "S", "M", "L", "XL"
};

/* The game's own save title for a slot: func_0002D480 writes
 * "GRAFFITI" and the three digits of slot + 1. */
static void grfi_tag_name(int slot, char *buf, size_t n)
{
    snprintf(buf, n, "GRAFFITI%03d", slot + 1);
}

/* Which size class a save.dat of this many bytes is, by the
 * writer's own block sizes; -1 when it matches none. */
static int grfi_kind_of_file_size(uint32_t file_size,
                                  const grfi_block_sizes *sizes)
{
    int k;
    for (k = 0; k < GRFI_KIND_COUNT; k++)
        if (grfi_file_size(&sizes[k]) == file_size) return k;
    return -1;
}

/* A ledger folder is one path component and nothing else: no
 * separators, no colon, not a dot handle, not leading-dot. The
 * 0.2.22 walk escaped through exactly those, so they are refused
 * here, before any path is built from the name. */
static int grfi_remove_folder_ok(const char *folder)
{
    size_t i, n;
    if (!folder) return 0;
    n = strlen(folder);
    if (n == 0 || n >= 64) return 0;
    if (folder[0] == '.') return 0;
    for (i = 0; i < n; i++) {
        char c = folder[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_'))
            return 0;
    }
    if (strcmp(folder, ".") == 0 || strcmp(folder, "..") == 0) return 0;
    return 1;
}

/* The name a SaveMeta.xbx carries. The file is a key file: the
 * game's writer stores the title on a "Name=" line -- a real
 * SaveMeta.xbx is FF FE BOM and UTF-16LE text whose first line
 * reads "Name=GRAFFITI001". The name is that line's value. The
 * first shipped verify compared the whole first line against the
 * bare title, so it refused every real tag (Review 3). A file
 * with no Name= line -- a bare name on the first line, the shape
 * the earliest saves and the fixtures use -- still reads as that
 * name. The bytes are read two ways: plain, or UTF-16LE
 * (printable ASCII with a zero high byte, with or without its
 * BOM) decoded down; decoding stops at the first character that
 * is not text, and whatever name was decoded must still match
 * the expected title exactly before anything is deleted.
 * Trailing blanks are trimmed. Returns 1 and writes a
 * NUL-terminated name when one was found, else 0. */
static int grfi_savemeta_name(const uint8_t *data, size_t len,
                              char *out, size_t cap)
{
    char text[1024];
    size_t i = 0, n = 0, m = 0;
    int utf16 = 0;
    const char *p, *pick = NULL;
    size_t pick_len = 0;
    if (!data || !out || cap < 2) return 0;
    if (len >= 2 && data[0] == 0xFF && data[1] == 0xFE) {
        utf16 = 1;
        i = 2;
    } else if (len >= 4 && data[1] == 0 && data[3] == 0 &&
               data[0] >= 0x20 && data[0] < 0x7F &&
               data[2] >= 0x20 && data[2] < 0x7F) {
        utf16 = 1;
    }
    for (;;) {
        uint32_t ch;
        if (utf16) {
            if (i + 2 > len) break;
            ch = (uint32_t)data[i] | ((uint32_t)data[i + 1] << 8);
            i += 2;
        } else {
            if (i >= len) break;
            ch = data[i++];
        }
        if (ch == 0) break;
        if (ch != '\r' && ch != '\n' && (ch < 0x20 || ch >= 0x7F))
            break;              /* not text: the text part is over */
        if (n + 1 < sizeof text) text[n++] = (char)ch;
    }
    text[n] = 0;
    /* Line by line: the first line is the fallback; a Name= line
     * anywhere wins over it. */
    p = text;
    while (*p) {
        const char *eol = p;
        size_t ll;
        while (*eol && *eol != '\r' && *eol != '\n') eol++;
        ll = (size_t)(eol - p);
        if (!pick) { pick = p; pick_len = ll; }
        if (ll > 5 && strncmp(p, "Name=", 5) == 0) {
            pick = p + 5;
            pick_len = ll - 5;
            break;
        }
        p = eol;
        while (*p == '\r' || *p == '\n') p++;
    }
    if (!pick) return 0;
    while (pick_len > 0 && pick[pick_len - 1] == ' ') pick_len--;
    if (pick_len == 0 || pick_len + 1 >= cap || pick_len + 1 >= 128)
        return 0;
    for (m = 0; m < pick_len; m++) out[m] = pick[m];
    out[m] = 0;
    return 1;
}

struct grfi_remove_ops {
    int  (*gate)(void *ctx);          /* 1 = safe to run now */
    int  (*slot_custom)(void *ctx, int page, int row, int column);
    int  (*slot_value)(void *ctx, int page, int row, int column);
    void (*slot_restore)(void *ctx, int page, int row, int column,
                         int stock);
    void (*slot_clear)(void *ctx, int page, int row, int column);
    /* The Name= value inside folder's SaveMeta.xbx is want_name. */
    int  (*verify_target)(void *ctx, const char *folder,
                          const char *want_name);
    /* folder (and the whole title folder around it) copied into
     * save-backups/<stamp>-remove and verified. 1 = safe to go. */
    int  (*backup)(void *ctx, const char *folder);
    /* Size of one full Xbox path in bytes, -1 when absent. */
    long (*file_size)(void *ctx, const char *xbox_path);
    /* The full-path deletes; 1 = the folder and every file it
     * held are gone afterwards (the wiring checks by existence,
     * not by a delete count: a file that was never there is not
     * a failure). */
    int  (*delete_save)(void *ctx, const char *folder);
    /* How many entries folder holds besides save.dat, SaveMeta.xbx
     * and SaveImage.xbx; -1 when it cannot be listed. Anything but
     * 0 refuses the removal before a byte is touched: the delete
     * only knows those three, so an extra file would stop the
     * folder going after the save was already deleted, leaving
     * half a tag. */
    int  (*unknown_files)(void *ctx, const char *folder);
    void (*log)(void *ctx, const char *line);   /* one [GRFI] line */
    void *ctx;
};

/* Remove one imported tag: slot is the tag's ledger slot, folder
 * its ledger folder, hash_hex its ledger key, stock the game's
 * stock slot table (data_001EE470, [row][column]). Returns 1 when
 * the tag is out (save deleted, ledger entry dropped), 0 when a
 * check or step failed (nothing was deleted; the ledger entry is
 * kept, so the tag stays listed and the removal can be retried),
 * and -1 when the gate refused and nothing ran at all. */
static int grfi_remove_tag(const struct grfi_remove_ops *ops,
                           const int stock[4][5], int slot,
                           const char *folder,
                           const char *ledger_path, const char *hash_hex)
{
    int page, row, column, cleared = 0;
    char line[640], want[16], p_dat[160], p_meta[160], p_img[160],
         p_dir[160];
    long s_dat, s_meta, s_img;

    if (!ops->gate(ops->ctx)) return -1;
    grfi_tag_name(slot, want, sizeof want);
    if (!grfi_remove_folder_ok(folder)) {
        snprintf(line, sizeof line,
                 "[GRFI] remove: %s refused: the ledger folder "
                 "\"%s\" is not one plain folder name",
                 want, folder ? folder : "(null)");
        ops->log(ops->ctx, line);
        return 0;
    }
    if (!ops->verify_target(ops->ctx, folder, want)) {
        snprintf(line, sizeof line,
                 "[GRFI] remove: %s refused: the SaveMeta name in "
                 "%s does not match; nothing was deleted",
                 want, folder);
        ops->log(ops->ctx, line);
        return 0;
    }
    {
        int extra = ops->unknown_files(ops->ctx, folder);
        if (extra != 0) {
            if (extra < 0)
                snprintf(line, sizeof line,
                         "[GRFI] remove: %s refused: the folder %s "
                         "could not be listed; nothing was deleted",
                         want, folder);
            else
                snprintf(line, sizeof line,
                         "[GRFI] remove: %s refused: the folder %s "
                         "holds %d file(s) besides the save's own; "
                         "nothing was deleted",
                         want, folder, extra);
            ops->log(ops->ctx, line);
            return 0;
        }
    }
    if (!ops->backup(ops->ctx, folder)) {
        snprintf(line, sizeof line,
                 "[GRFI] remove: %s refused: the backup copy into "
                 "save-backups failed or would not verify; "
                 "nothing was deleted", want);
        ops->log(ops->ctx, line);
        return 0;
    }
    snprintf(p_dat, sizeof p_dat, "U:\\%s\\save.dat", folder);
    snprintf(p_meta, sizeof p_meta, "U:\\%s\\SaveMeta.xbx", folder);
    snprintf(p_img, sizeof p_img, "U:\\%s\\SaveImage.xbx", folder);
    snprintf(p_dir, sizeof p_dir, "U:\\%s", folder);
    s_dat = ops->file_size(ops->ctx, p_dat);
    s_meta = ops->file_size(ops->ctx, p_meta);
    s_img = ops->file_size(ops->ctx, p_img);
    if (s_dat < 0 || s_meta < 0) {
        snprintf(line, sizeof line,
                 "[GRFI] remove: %s refused at the dry run: %s is "
                 "not there to delete; nothing was deleted",
                 want, s_dat < 0 ? p_dat : p_meta);
        ops->log(ops->ctx, line);
        return 0;
    }
    /* The slots go back to stock only once the dry run has found
     * the save there to delete, so a refusal changes nothing. */
    for (page = 0; page < 2; page++)
        for (row = 0; row < 4; row++)
            for (column = 0; column < 5; column++) {
                if (!ops->slot_custom(ops->ctx, page, row, column))
                    continue;
                if (ops->slot_value(ops->ctx, page, row, column) !=
                    slot)
                    continue;
                ops->slot_restore(ops->ctx, page, row, column,
                                  stock[row][column]);
                ops->slot_clear(ops->ctx, page, row, column);
                cleared++;
            }
    if (s_img >= 0)
        snprintf(line, sizeof line,
                 "[GRFI] remove: dry run: %s (%ld bytes), %s (%ld "
                 "bytes), %s (%ld bytes), %s (the folder) -- "
                 "deleting now",
                 p_dat, s_dat, p_meta, s_meta, p_img, s_img, p_dir);
    else
        snprintf(line, sizeof line,
                 "[GRFI] remove: dry run: %s (%ld bytes), %s (%ld "
                 "bytes), %s (the folder) -- deleting now",
                 p_dat, s_dat, p_meta, s_meta, p_dir);
    ops->log(ops->ctx, line);
    if (!ops->delete_save(ops->ctx, folder)) {
        long a_dat = ops->file_size(ops->ctx, p_dat);
        long a_meta = ops->file_size(ops->ctx, p_meta);
        snprintf(line, sizeof line,
                 "[GRFI] remove: %s would not fully delete; the "
                 "tag stays in the list", want);
        ops->log(ops->ctx, line);
        /* Row 1020: the state the failed delete left, so a retry
         * (or a person reading the log) can see what is still to
         * go: each file still there or gone, the slots already
         * restored, the ledger entry kept. */
        snprintf(line, sizeof line,
                 "[GRFI] remove: %s after the failed delete: %s "
                 "%s, %s %s; %d slot(s) were restored to stock "
                 "and the ledger entry is kept",
                 want, p_dat,
                 a_dat >= 0 ? "is still there" : "is gone",
                 p_meta,
                 a_meta >= 0 ? "is still there" : "is gone",
                 cleared);
        ops->log(ops->ctx, line);
        return 0;
    }
    if (!grfi_ledger_remove(ledger_path, hash_hex)) {
        snprintf(line, sizeof line,
                 "[GRFI] remove: %s deleted but its ledger entry "
                 "would not drop; it stays listed", want);
        ops->log(ops->ctx, line);
        return 0;
    }
    snprintf(line, sizeof line,
             "[GRFI] remove: %s removed (%d slot(s) restored to "
             "stock); its save is in save-backups", want, cleared);
    ops->log(ops->ctx, line);
    return 1;
}


#endif /* GRAFFITI_IMPORT_H */
