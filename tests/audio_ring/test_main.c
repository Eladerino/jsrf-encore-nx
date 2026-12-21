/* Run with: python tests/audio_ring/run.py
 *
 * src/apu/apu_sdl.c as it is (the audio output on Switch, Android and
 * Linux), with its fake sink: a thread that pulls the ring on a timer the way
 * the device does. The test is the producer, and it runs ahead of the sink
 * on purpose, so the ring keeps filling and xa2_submit_samples keeps
 * dropping the oldest frames.
 *
 * The ring's read index belongs to two threads then: the sink moves it past
 * what it played, the producer past what it dropped. Neither may move it
 * back, or the ring reads as holding more than it can, and neither may
 * touch frames the other is copying: under ThreadSanitizer (run.py builds
 * with it where it can) that was a data race between the sink's copy and
 * the producer writing over frames it had just dropped. Here: the level
 * never goes past the ring's size.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "apu_xaudio2.h"

#define RING 8192

int main(void)
{
    int16_t chunk[64 * 2];
    uint32_t counter = 0;
    int i, max_level = 0, bad = 0;
    struct timespec t0, now;

    setenv("RECOMP_APU_FAKE_SINK", "1", 1);
    if (!xa2_init()) { printf("FAIL: no fake sink\n"); return 1; }
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        int level;
        for (i = 0; i < 64; i++) {
            chunk[2 * i] = chunk[2 * i + 1] = (int16_t)(counter++ & 0x7FFF);
        }
        xa2_submit_samples(chunk, 64);
        level = xa2_ring_level();
        if (level > max_level) max_level = level;
        if (level > RING) bad++;
        clock_gettime(CLOCK_MONOTONIC, &now);
        if ((now.tv_sec - t0.tv_sec) * 1000 + (now.tv_nsec - t0.tv_nsec) / 1000000 > 1500)
            break;
    }
    printf("%s: the ring held at most %d frames of %d (%d readings past it), "
           "%u frames made\n", bad ? "FAIL" : "ok", max_level, RING, bad, counter);
    return bad ? 1 : 0;
}
