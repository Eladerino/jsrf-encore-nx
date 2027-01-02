/* draw_cost.h on its own: which frames count, where, and the turns. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "draw_cost.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL: " __VA_ARGS__); printf("\n"); } \
                              else { printf("ok: " __VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    DcAccount a;
    DcFrame f;
    unsigned i, old = 0, ring = 0, changes = 0, wrong = 0;
    int was = 0, w;
    char *text = NULL;
    size_t len = 0;
    FILE *out;

    CHECK(dc_bin(0) == 0 && dc_bin(299) == 0 && dc_bin(300) == 1 && dc_bin(599) == 1
          && dc_bin(600) == 2 && dc_bin(899) == 2 && dc_bin(900) == 3 && dc_bin(5000) == 3,
          "frames are kept apart at 300, 600 and 900 draws");

    memset(&a, 0, sizeof a);
    for (i = 0; i < 1200; i++) { w = dc_next(&a, 2); if (w != was) changes++; was = w; if (w) ring++; else old++; }
    CHECK(changes == 10 && old >= 590 && old <= 610, "ab: %u and %u frames, %u changes", old, ring, changes);
    for (i = 0; i < 300; i++) if (dc_next(&a, 1) != DC_RING) break;
    CHECK(i == 300, "1: always the ring");
    for (i = 0; i < 300; i++) if (dc_next(&a, 0) != DC_OLD) break;
    CHECK(i == 300, "0: never");

    /* Two full turns of 1,200-draw frames, 30 ms apart the old way and 20 by
     * the ring; the graphics chip 7 ms in both. */
    memset(&a, 0, sizeof a);
    memset(&f, 0, sizeof f);
    f.draws = 1200; f.small = 560; f.swap = 1.0;
    for (i = 0; i < DC_TURN * 4; i++) {
        int where;
        f.apart = a.way ? 20.0 : 30.0;
        f.drawing = a.way ? 12.0 : 22.0;
        f.sent = a.way ? 0.5 : 10.5;
        where = dc_frame(&a, &f);
        if ((where < 0) != (a.turn < DC_SETTLE)) wrong++;
        dc_gpu(&a, where, 7.0);
        dc_next(&a, 2);
    }
    CHECK(a.sum[3][0].n && a.sum[3][0].apart / (double)a.sum[3][0].n == 30.0
          && a.sum[3][1].n && a.sum[3][1].apart / (double)a.sum[3][1].n == 20.0,
          "neither way's frames land in the other's sums");
    CHECK(!wrong && a.sum[3][0].n < DC_TURN * 2, "the first frames after a change are left out");
    { unsigned long n = a.sum[3][a.way].n;
      a.turn = 50;
      f.apart = 900.0; CHECK(dc_frame(&a, &f) < 0, "a load is not a frame");
      f.apart = 0.0;   CHECK(dc_frame(&a, &f) < 0, "nor is the first one");
      CHECK(a.sum[3][a.way].n == n, "and neither is counted");
      CHECK(a.sum[3][a.way].slow == 1, "but the load is noted");
      f.apart = 1600.0;
      for (i = 0; i < 20; i++) (void)dc_frame(&a, &f); }
    dc_gpu(&a, -1, 5.0); dc_gpu(&a, 99, 5.0);

    out = open_memstream(&text, &len);
    dc_report(&a, out);
    fclose(out);
    printf("%s", text);
    CHECK(strstr(text, "900 and more draws, one at a time") && strstr(text, "900 and more draws, ring")
          && strstr(text, "30.0 ms apart, 1200 draws (560 small) | drawing 22.0 ms (10.50 of it sending the small ones)")
          && strstr(text, "graphics chip 7.0 ms") && !strstr(text, "under 300"),
          "the lines say so, and only for what was seen");
    CHECK(strstr(text, "21 frames took over 250 ms each, left out of the sums") != NULL,
          "a fault that makes every frame a second and a half long is not passed over in silence");
    free(text);
    printf("%s (%d failed)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
