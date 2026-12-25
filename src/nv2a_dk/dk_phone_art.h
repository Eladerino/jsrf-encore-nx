/* dk_phone_art.h -- the Encore phone's art packs (the .eph files in phone/), read.
 *
 * Little endian. Header: "EPH1", u16 scale, u16 count, then count records of
 *   char name[12]; i16 x, y; u16 w, h; u32 off, len;
 * x, y are output pixels from the hinge axis to the picture's top left.
 * Each picture is a QOI-coded chunk stream (qoiformat.org ops, no QOI header,
 * no end marker), straight alpha RGBA. No allocation, no library. */
#ifndef DK_PHONE_ART_H
#define DK_PHONE_ART_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>

typedef struct { char name[13]; int x, y, w, h; const uint8_t *data; uint32_t len; } PhonePic;

static inline uint32_t phone_rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline int phone_rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static inline int phone_rds16(const uint8_t *p) { int v = phone_rd16(p); return v > 32767 ? v - 65536 : v; }

/* The number of pictures, or 0 if this is not a sound pack. */
static inline int phone_pack_count(const uint8_t *pack, size_t size, int *scale)
{
    if (size < 8 || memcmp(pack, "EPH1", 4)) return 0;
    int n = phone_rd16(pack + 6);
    if (size < 8 + (size_t)n * 28) return 0;
    if (scale) *scale = phone_rd16(pack + 4);
    return n;
}

static inline int phone_pack_get(const uint8_t *pack, size_t size, int i, PhonePic *o)
{
    int n = phone_pack_count(pack, size, 0);
    if (i < 0 || i >= n) return 0;
    const uint8_t *r = pack + 8 + (size_t)i * 28;
    memcpy(o->name, r, 12); o->name[12] = 0;
    o->x = phone_rds16(r + 12); o->y = phone_rds16(r + 14);
    o->w = phone_rd16(r + 16);  o->h = phone_rd16(r + 18);
    uint32_t off = phone_rd32(r + 20); o->len = phone_rd32(r + 24);
    if (off > size || o->len > size - off || o->w < 1 || o->h < 1 || o->w > 2048 || o->h > 2048) return 0;
    o->data = pack + off;
    return 1;
}

/* Decode p into dst (RGBA, stride in bytes, at least p->h rows of p->w*4).
 * Returns 1 only if every pixel was read; never reads or writes outside. */
static inline int phone_pic_decode(const PhonePic *p, uint8_t *dst, size_t stride)
{
    uint8_t idx[64][4], c[4] = {0, 0, 0, 255};
    const uint8_t *s = p->data, *e = s + p->len;
    int run = 0;
    memset(idx, 0, sizeof idx);
    for (int y = 0; y < p->h; y++) {
        uint8_t *d = dst + (size_t)y * stride;
        for (int x = 0; x < p->w; x++, d += 4) {
            if (run) run--;
            else {
                if (s >= e) return 0;
                int b = *s++;
                if (b == 0xFE)      { if (e - s < 3) return 0; c[0] = s[0]; c[1] = s[1]; c[2] = s[2]; s += 3; }
                else if (b == 0xFF) { if (e - s < 4) return 0; memcpy(c, s, 4); s += 4; }
                else if (b < 0x40)  memcpy(c, idx[b], 4);
                else if (b < 0x80)  { c[0] += (b >> 4 & 3) - 2; c[1] += (b >> 2 & 3) - 2; c[2] += (b & 3) - 2; }
                else if (b < 0xC0)  {
                    if (s >= e) return 0;
                    int b2 = *s++, g = (b & 63) - 32;
                    c[0] += g - 8 + (b2 >> 4); c[1] += g; c[2] += g - 8 + (b2 & 15);
                }
                else run = b & 63;
                memcpy(idx[(c[0] * 3 + c[1] * 5 + c[2] * 7 + c[3] * 11) & 63], c, 4);
            }
            memcpy(d, c, 4);
        }
    }
    return 1;
}
#endif
