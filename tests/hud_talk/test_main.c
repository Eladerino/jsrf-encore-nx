/* port/hud_talk.h's rules: see run.py. */
#include <stdio.h>
#include <stdlib.h>
#include "hud_talk.h"

static int bad;
#define CHECK(x) do { if (!(x)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static int says(const char *raw, const char *want, const char *marks)
{
    char out[TALK_TEXT];
    uint8_t m[TALK_TEXT];
    int odd, i, n = talk_text((const uint8_t *)raw, out, m, sizeof out, &odd);
    if (n != (int)strlen(want) || strcmp(out, want)) { printf("  got %d \"%s\"\n", n, out); return 0; }
    for (i = 0; marks && i < n; i++) if ((marks[i] == '^') != (m[i] != 0)) { printf("  mark %d\n", i); return 0; }
    return talk_text((const uint8_t *)raw, NULL, NULL, TALK_TEXT, NULL) == n;
}
static int refused(const char *raw, int why)
{
    char out[TALK_TEXT];
    int odd = 0;
    return talk_text((const uint8_t *)raw, out, NULL, sizeof out, &odd) == -1 && odd == why;
}

static void words(void)
{
    char raw[600], out[TALK_TEXT];
    int i, last = 0, n;
    const char *page = "Take the $c2back stairs$c1, then$ngrind!", *typed = "$x40Take the $c2back$n$x120stairs$c1, then$ngrind!";
    CHECK(says("Hello there", "HELLO THERE", NULL));
    CHECK(says("$x120$y40  Hello$nthere  $n", "HELLO THERE", NULL));
    CHECK(says(page, "TAKE THE BACK STAIRS, THEN GRIND!", "         ^^^^^^^^^^^             "));
    CHECK(says("Wait\x81\x63 what\x81\x48", "WAIT... WHAT?", NULL));
    CHECK(says("$f3$m10Slow$h2 words$e", "SLOW WORDS", NULL));
    CHECK(says("", "", NULL)); CHECK(says("$x10$n", "", NULL));
    /* typed a byte at a time, wrapped by the game where the page has a space:
     * never more than the page, never fewer than a moment ago, never refused */
    for (i = 0; i <= (int)strlen(typed); i++) {
        memcpy(raw, typed, (size_t)i); raw[i] = 0;
        n = talk_text((uint8_t *)raw, NULL, NULL, TALK_TEXT, NULL);
        CHECK(n >= last && n <= 33);
        last = n;
    }
    CHECK(last == 33);
    CHECK(says("Wait\x81", "WAIT", NULL)); CHECK(says("Wait$", "WAIT", NULL));
    /* the game's own: accents, Japanese, a mark that may be a button's picture */
    CHECK(refused("Caf\xE9", 0xE9)); CHECK(refused("\x82\xA0", 0x82)); CHECK(refused("\x81\x9A", 0x819A));
    CHECK(refused("Press $b1", 0x2400 | 'b')); CHECK(refused("a_b", '_'));
    /* as long as a page gets, and longer than there is room for */
    memset(raw, 'A', sizeof raw); raw[250] = 0;
    CHECK(talk_text((uint8_t *)raw, out, NULL, sizeof out, NULL) == 250);
    raw[250] = 'A'; raw[400] = 0;
    CHECK(talk_text((uint8_t *)raw, out, NULL, sizeof out, NULL) == -1);
}

static void rules(void)
{
    char name[20];
    const char *rest;
    CHECK(talk_step(2, 0, -1) == TALK_READ && talk_step(1, 0, 1) == TALK_READ && talk_step(4, 0, 0) == TALK_READ);
    CHECK(talk_step(2, 1, 1) == TALK_GAMES && talk_step(6, 0, 1) == TALK_GAMES);
    CHECK(talk_step(7, 0, 1) == TALK_KEEP && talk_step(5, 0, 1) == TALK_KEEP && talk_step(7, 0, 0) == TALK_GAMES);
    CHECK(talk_joined("\"NOVA\" HAS JOINED YOU!", name, sizeof name, &rest) && !strcmp(name, "NOVA") && !strcmp(rest, "HAS JOINED YOU!"));
    CHECK(!talk_joined("NOVA HAS JOINED YOU!", name, sizeof name, &rest) && *rest == 'N');
    CHECK(!talk_joined("\"NOVA", name, sizeof name, &rest)); CHECK(!talk_joined("\"\" X", name, sizeof name, &rest));
    CHECK(!strcmp(talk_who(19), "DJ PROFESSOR K") && !*talk_who(23) && !*talk_who(43) && !*talk_who(~0u) && !strcmp(talk_who(42), "GOLDEN RHINOS"));
    CHECK(talk_caption("$x320$n$x120") && !talk_caption("$x320$n") && !talk_caption(""));
}

#define H(method, count) ((uint32_t)(count) << 18 | (method))
static void scan(void)
{
    uint32_t w[] = { H(0x1B40, 2), 0x111, 0x222,  H(0x1B00, 2), 0x345000, 0x06610C2A, H(0x1B10, 1), 0x01000000,
                     H(0x17FC, 1), 6, 0x40000000u | H(0x1818, 5), 1, 2, 3, 4, 5, H(0x1810, 1), 0x03000000, H(0x17FC, 1), 0 }, was[20];
    const uint32_t n = sizeof w / sizeof w[0];
    TalkTex t;
    uint32_t i, j;
    memcpy(was, w, sizeof w);
    /* cut short anywhere inside a command: refused, and nothing changed */
    for (i = 1; i < n; i++) {
        const int whole = i == 3 || i == 6 || i == 8 || i == 10 || i == 16 || i == 18;
        CHECK(talk_tex_scan(w, i, &t) == whole);
        if (!whole) CHECK(!memcmp(w, was, sizeof w));
        memcpy(w, was, sizeof w);
    }
    CHECK(talk_tex_scan(w, n, &t) && t.found && t.offset == 0x345000 && t.format == 0x06610C2A && t.pitch == 0x100);
    /* the state is all there still; what draws is nothing, and as long */
    CHECK(!memcmp(w, was, 10 * 4) && w[10] == (0x40000000u | H(0x100, 5)) && w[16] == (0x40000000u | H(0x100, 1)));
    for (j = 11; j < 16; j++) CHECK(w[j] == 0);
    CHECK(w[17] == 0 && w[18] == was[18] && w[19] == 0);
    w[3] = 0x80000002u; CHECK(!talk_tex_scan(w, n, &t));
    {   /* the face, then the signs beside it with a sheet of their own: the face's it is */
        uint32_t two[] = { H(0x1B00, 2), 0x345000, 0x06610C2A, H(0x17FC, 1), 6, H(0x1810, 1), 0x03000000, H(0x17FC, 1), 0,
                           H(0x1B00, 2), 0xCA6000, 0x09910E2A, H(0x1B10, 1), 0x02000000, H(0x17FC, 1), 6, H(0x1810, 1), 0x03000000, H(0x17FC, 1), 0 };
        /* something drawn before there is any texture doesn't settle it */
        uint32_t late[] = { H(0x17FC, 1), 6, H(0x17FC, 1), 0, H(0x1B00, 2), 0x345000, 0x06610C2A, H(0x17FC, 1), 6, H(0x17FC, 1), 0 };
        CHECK(talk_tex_scan(two, sizeof two / sizeof two[0], &t) && t.found && t.offset == 0x345000 && t.format == 0x06610C2A && !t.pitch);
        CHECK(two[5] == (0x40000000u | H(0x100, 1)) && two[16] == (0x40000000u | H(0x100, 1)) && two[10] == 0xCA6000);
        CHECK(talk_tex_scan(late, sizeof late / sizeof late[0], &t) && t.found && t.offset == 0x345000);
    }
    CHECK(talk_tex_scan(was, 3, &t) && !t.found);
}

/* A picture of four flat quarters in every kind: red, green, blue, white. */
static void picture(void)
{
    static const uint8_t code[] = { 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x0B, 0x0C, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x1C, 0x1D, 0x1E };
    static const uint8_t rgb[4][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 255, 255 } };
    static uint8_t out[TALK_FACE_SIDE * TALK_FACE_SIDE * 4];
    uint8_t pal[1024];
    size_t c;
    memset(pal, 0, sizeof pal);
    for (c = 0; c < 4; c++) { pal[4 * c] = rgb[c][2]; pal[4 * c + 1] = rgb[c][1]; pal[4 * c + 2] = rgb[c][0]; pal[4 * c + 3] = 255; }
    for (c = 0; c < sizeof code; c++) {
        const uint32_t W = 64, H_ = 128;
        TalkTex t = { 0, 2u << 4 | (uint32_t)code[c] << 8 | 6u << 20 | 7u << 24, W << 16 | H_, 256, 0, 1 };
        TalkTexInfo f;
        uint8_t *d;
        uint32_t x, y, q;
        CHECK(talk_tex_info(&t, &f) && f.w == W && f.h == H_);
        d = calloc(1, f.bytes);         /* no more than it says: a read past it stops the test */
        for (y = 0; y < H_; y++)
            for (x = 0; x < W; x++) {
                const uint8_t *p = rgb[q = (y >= H_ / 2) * 2 + (x >= W / 2)];
                uint32_t v;
                if (f.dxt) {
                    uint8_t *b = d + (y / 4 * (W / 4) + x / 4) * (f.dxt == 1 ? 8 : 16);
                    if (f.dxt > 1) { memset(b, 255, 8); if (f.dxt == 5) { b[0] = 255; b[1] = 0; memset(b + 2, 0, 6); } b += 8; }
                    v = (uint32_t)(p[0] >> 3) << 11 | (uint32_t)(p[1] >> 2) << 5 | p[2] >> 3;
                    b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8);
                    continue;
                }
                {
                    uint8_t *b = d + (f.linear ? y * 256 + x * (uint32_t)f.bpp : talk_swizzle(x, y, W, H_) * (uint32_t)f.bpp);
                    if (f.bpp == 1) { *b = (uint8_t)q; continue; }
                    if (f.bpp == 4) { b[0] = p[2]; b[1] = p[1]; b[2] = p[0]; b[3] = 255; continue; }
                    v = code[c] == 0x05 || code[c] == 0x11 ? (uint32_t)(p[0] >> 3) << 11 | (uint32_t)(p[1] >> 2) << 5 | p[2] >> 3
                      : code[c] == 0x04 || code[c] == 0x1D ? 0xF000u | (uint32_t)(p[0] >> 4) << 8 | (uint32_t)(p[1] >> 4) << 4 | p[2] >> 4
                      : 0x8000u | (uint32_t)(p[0] >> 3) << 10 | (uint32_t)(p[1] >> 3) << 5 | p[2] >> 3;
                    b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8);
                }
            }
        talk_tex_read(d, &t, &f, pal, out);
        for (y = 4; y < TALK_FACE_SIDE; y += 8)
            for (x = 4; x < TALK_FACE_SIDE; x += 8) {
                const uint8_t *p = out + 4 * (y * TALK_FACE_SIDE + x), *want = rgb[(y >= 48) * 2 + (x >= 48)];
                if (p[0] != want[0] || p[1] != want[1] || p[2] != want[2] || p[3] != 255) {
                    printf("FAIL format %02X at %u,%u: %d %d %d %d\n", code[c], x, y, p[0], p[1], p[2], p[3]);
                    bad++; y = x = 999;
                }
            }
        free(d);
    }
    {   /* kinds not read, and sizes not a portrait's */
        TalkTex t = { 0, 2u << 4 | 0x24u << 8 | 6u << 20 | 6u << 24, 0, 0, 0, 1 };
        TalkTexInfo f;
        CHECK(!talk_tex_info(&t, &f));
        t.format = 2u << 4 | 0x0Cu << 8 | 11u << 20 | 6u << 24; CHECK(!talk_tex_info(&t, &f));
        t.format = 3u << 4 | 0x0Cu << 8 | 6u << 20 | 6u << 24; CHECK(!talk_tex_info(&t, &f));
        t.format = 2u << 4 | 0x12u << 8; t.rect = 64u << 16 | 64; t.pitch = 100; CHECK(!talk_tex_info(&t, &f));
    }
}

/* Whatever the length and wherever its spaces are: no letter lost, none twice,
 * no part longer than there is room for. */
static void parts(void)
{
    static char t[700];
    int n, seed, i;
    for (seed = 1; seed < 40; seed++)
        for (n = 1; n < 640; n += 37) {
            unsigned r = (unsigned)seed * 7919u + (unsigned)n;
            int a, z, end = 0, shown, seen = 0;
            double at;
            for (i = 0; i < n; i++) { r = r * 1103515245u + 12345u; t[i] = seed > 1 && i && i < n - 1 && t[i - 1] != ' ' && (r >> 16) % (unsigned)seed == 0 ? ' ' : (r >> 20) % 9 ? 'A' : '.'; }
            t[n] = 0;
            for (at = 0; at < 90; at += 0.05) {
                shown = talk_part(t, n, at, &a, &z);
                if (a != seen) {
                    for (i = end; i < a; i++) CHECK(t[i] == ' ');
                    CHECK(a >= end && a > seen);
                }
                seen = a; end = z;
                if (z - a > TALK_PART || z <= a || shown < 0 || shown > z - a) { bad++; printf("FAIL part %d..%d of %d\n", a, z, n); return; }
            }
            CHECK(end == n && shown == z - a);
        }
}

int main(void)
{
    parts(); words(); rules(); scan(); picture();
    if (bad) return 1;
    printf("hud_talk: the words, the rules, the scan and 16 kinds of picture all hold\n");
    return 0;
}
