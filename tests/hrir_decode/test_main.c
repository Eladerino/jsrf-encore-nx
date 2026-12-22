/* tests/hrir_decode -- D9's HRIR tap decode (port/hrir_decode.h),
 * driven without the game.
 *
 * Every one of the 256 byte values is checked against the format
 * computed here from the spec, independently of the header: sign
 * bit 7, exponent bits 4-6, mantissa bits 0-3, magnitude
 * (e ? (16+m) << (e-1) : m) / 2048. Spot values pin the shape,
 * including where the old plain-signed decode disagreed most.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "hrir_decode.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    printf("  FAIL: %s (line %d)\n", #cond, __LINE__); fails++; } } while (0)

/* The spec, restated: nothing here calls the header's helpers. */
static float expect(unsigned b)
{
    unsigned sign = (b >> 7) & 1u;
    unsigned e = (b >> 4) & 7u;
    unsigned m = b & 15u;
    double mag = e ? (double)((16u + m) << (e - 1u)) : (double)m;
    double v = mag / 2048.0;
    return (float)(sign ? -v : v);
}

static void case_all(void)
{
    int b;
    for (b = 0; b < 256; b++) {
        float got = hrir_decode((uint8_t)b);
        float want = expect((unsigned)b);
        if (fabsf(got - want) > 1e-6f) {
            printf("  FAIL: byte %02X got %.6f want %.6f\n", b, got, want);
            fails++;
        }
        /* The sign bit alone flips the sign; magnitude is the
         * low seven bits' alone. */
        if (b < 128)
            CHECK(hrir_decode((uint8_t)(b | 0x80)) == -got || got == 0.0f);
    }
    printf("all: every one of the 256 bytes matches the format\n");
}

static void case_spots(void)
{
    CHECK(hrir_decode(0x00) == 0.0f);
    CHECK(hrir_decode(0x08) == 8.0f / 2048.0f);          /* e=0: the mantissa alone */
    CHECK(hrir_decode(0x10) == 16.0f / 2048.0f);         /* e=1, m=0 */
    CHECK(hrir_decode(0x7F) == 1984.0f / 2048.0f);       /* e=7, m=15: the largest tap */
    CHECK(hrir_decode(0xFF) == -1984.0f / 2048.0f);
    CHECK(hrir_decode(0x81) == -1.0f / 2048.0f);
    /* Where the old decode (the byte as a signed value over 128)
     * disagreed most: byte 0x40 is a small tap, not half scale. */
    CHECK(hrir_decode(0x40) == 128.0f / 2048.0f);
    CHECK(hrir_decode(0x40) != 64.0f / 128.0f);
    printf("spots: zero, subnormals, the largest tap, the old decode's worst byte\n");
}

int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "all")) case_all();
    else if (!strcmp(c, "spots")) case_spots();
    else { printf("unknown case '%s'\n", c); return 2; }
    if (fails) { printf("%s: %d FAILURES\n", c, fails); return 1; }
    return 0;
}
