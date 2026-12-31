/* Run with: python tests/music_buttons/run.py
 *
 * The Black/White in-play buttons (port/music_buttons.h) without
 * the game: a press is the step the level rises, holding does not
 * repeat, the gate (in play, Encore menu shut) blocks firing but
 * not level tracking -- so a button held across the gate opening
 * is not a press -- and the two buttons decide independently.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "music_buttons.h"

static void fail(const char *what)
{
    fprintf(stderr, "FAIL %s\n", what);
    exit(1);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    if (!strcmp(name, "edge")) {
        struct music_btn_state s = { 0, 0 };
        struct music_btn_pulse p;
        p = music_btn_step(&s, 0, 0, 1);
        if (p.shuffle || p.hide) fail("idle step fires");
        p = music_btn_step(&s, 1, 0, 1);
        if (!p.shuffle || p.hide) fail("black rise does not fire shuffle");
        p = music_btn_step(&s, 0, 1, 1);
        if (p.shuffle || !p.hide) fail("white rise does not fire hide");
        printf("edge: a press fires once, on the rise\n");
    } else if (!strcmp(name, "hold")) {
        struct music_btn_state s = { 0, 0 };
        int i, fires = 0;
        for (i = 0; i < 10; i++)
            fires += music_btn_step(&s, 1, 1, 1).shuffle;
        if (fires != 1) fail("a held button repeats");
        printf("hold: holding does not repeat\n");
    } else if (!strcmp(name, "gate")) {
        struct music_btn_state s = { 0, 0 };
        struct music_btn_pulse p;
        p = music_btn_step(&s, 1, 0, 0);
        if (p.shuffle) fail("shut gate fires");
        p = music_btn_step(&s, 1, 0, 1);   /* still held as it opens */
        if (p.shuffle) fail("held across the opening counts as a press");
        p = music_btn_step(&s, 0, 0, 1);
        p = music_btn_step(&s, 1, 0, 1);   /* a real press now */
        if (!p.shuffle) fail("press after the gate opened does not fire");
        printf("gate: shut gate, no fire; held across, no press\n");
    } else if (!strcmp(name, "both")) {
        struct music_btn_state s = { 0, 0 };
        struct music_btn_pulse p = music_btn_step(&s, 1, 1, 1);
        if (!p.shuffle || !p.hide) fail("both together do not both fire");
        p = music_btn_step(&s, 1, 0, 1);   /* black held, white released */
        if (p.shuffle || p.hide) fail("held black refires");
        p = music_btn_step(&s, 0, 1, 1);   /* white presses alone */
        if (p.shuffle || !p.hide) fail("white alone does not fire hide");
        printf("both: the two buttons decide independently\n");
    } else {
        fprintf(stderr, "unknown case %s\n", name);
        return 1;
    }
    return 0;
}
