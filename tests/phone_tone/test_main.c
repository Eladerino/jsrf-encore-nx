/* The Encore phone's sounds (port/phone_tone.h). With a folder, writes each
 * one there as raw 48 kHz stereo s16, to listen to. */
#include "phone_tone.h"
#include "dk_phone.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The phone asks by its own names for them: one order. */
_Static_assert((int)PH_TONE_MOVE == PHONE_TONE_MOVE && (int)PH_TONE_IN == PHONE_TONE_IN && (int)PH_TONE_BACK == PHONE_TONE_BACK &&
               (int)PH_TONE_NO == PHONE_TONE_NO && (int)PH_TONE_OPEN == PHONE_TONE_OPEN && (int)PH_TONE_SHUT == PHONE_TONE_SHUT &&
               (int)PH_TONE_SNAP == PHONE_TONE_SNAP && (int)PH_TONE_SONG == PHONE_TONE_SONG, "dk_phone.h and phone_tone.h");

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)
#define N 48000
static int16_t b[N][2], c[N][2];
static int peak(int from, int to) { int i, p = 0; for (i = from; i < to; i++) if (abs(b[i][0]) > p) p = abs(b[i][0]); return p; }

int main(int argc, char **argv)
{
    static PhoneTone p;
    int i, k, step;
    for (i = 0; i < N; i++) b[i][0] = b[i][1] = (int16_t)(i * 7);
    memcpy(c, b, sizeof b);
    phone_tone_mix(&p, b[0], N); CHECK(!memcmp(b, c, sizeof b) && phone_tone_idle(&p));     /* silent, it touches nothing */
    for (k = 0; k < PHONE_TONES; k++) {
        memset(b, 0, sizeof b); memset(&p, 0, sizeof p);
        phone_tone_ask(&p, k); CHECK(!phone_tone_idle(&p));
        phone_tone_mix(&p, b[0], N);
        CHECK(phone_tone_idle(&p));                                 /* it ends */
        CHECK(peak(0, N) > 300 && peak(0, N) < 3300);               /* heard, and at most a tenth of full */
        CHECK(peak(N / 2, N) == 0 && b[0][0] == 0);
        for (i = 0; i < N; i++) if (b[i][0] != b[i][1]) break;
        CHECK(i == N);
        /* in pieces of any size it is the same sound */
        memset(c, 0, sizeof c); memset(&p, 0, sizeof p); phone_tone_ask(&p, k);
        for (i = 0, step = 1; i < N; i += step, step = step * 5 % 251 + 1) phone_tone_mix(&p, c[i], i + step > N ? N - i : step);
        CHECK(!memcmp(b, c, sizeof b));
        if (argc > 1) {
            char n[600]; FILE *f;
            snprintf(n, sizeof n, "%s/%d.raw", argv[1], k);
            if ((f = fopen(n, "wb"))) { fwrite(b, 4, N, f); fclose(f); }
        }
    }
    /* Over loud music it is held at the ends, never wrapped. */
    for (i = 0; i < N; i++) b[i][0] = b[i][1] = i & 1 ? 32767 : -32768;
    memset(&p, 0, sizeof p); for (k = 0; k < PHONE_TONES; k++) phone_tone_ask(&p, k);
    phone_tone_mix(&p, b[0], N);
    for (i = 0; i < N; i++) if (abs(b[i][0] - (i & 1 ? 32767 : -32768)) > 12000) break;
    CHECK(i == N && phone_tone_idle(&p));
    /* Nobody taking them: the ring fills and the rest are dropped. */
    memset(&p, 0, sizeof p); for (i = 0; i < 100; i++) phone_tone_ask(&p, PHONE_TONE_MOVE);
    CHECK(p.w - p.r == PHONE_TONE_RING);
    phone_tone_ask(&p, -1); phone_tone_ask(&p, PHONE_TONES);
    CHECK(p.w - p.r == PHONE_TONE_RING);
    printf("phone_tone: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
