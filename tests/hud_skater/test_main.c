/* Run with: python tests/hud_skater/run.py
 *
 * The DECK tape label's skater (port/hud_skater.h) without the game. The
 * override names here are made up; the default names are port/skater_names.h.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_skater.h"
#include "skater_names.h"

static const char *NAMES = "nova|Kite | BLAZE|moss";

static void want(const char *what, int got_ok, const char *got, int ok, const char *s)
{
    if (got_ok != ok || strcmp(got, s)) {
        fprintf(stderr, "FAIL %s: got %d \"%s\" want %d \"%s\"\n", what, got_ok, got, ok, s);
        exit(1);
    }
}

int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    char out[24];
    int r;
    if (!strcmp(c, "change")) {
        /* the change-skater chain sets the number: the label follows it */
        r = hud_skater_label(NAMES, NULL, 1, 0, 10.0, 10.1, out, sizeof out); want("first skater", r, out, 1, "NOVA");
        r = hud_skater_label(NAMES, NULL, 1, 2, 20.0, 20.2, out, sizeof out); want("after a change", r, out, 1, "BLAZE");
        r = hud_skater_label(NAMES, NULL, 1, 1, 30.0, 30.0, out, sizeof out); want("spaces trimmed", r, out, 1, "KITE");
        puts("change: the label follows the skater number");
    } else if (!strcmp(c, "load")) {
        /* while an area loads, nothing skates: the reading goes stale */
        r = hud_skater_label(NAMES, NULL, 1, 3, 40.0, 40.4, out, sizeof out); want("fresh", r, out, 1, "MOSS");
        r = hud_skater_label(NAMES, NULL, 1, 3, 40.0, 41.0, out, sizeof out); want("stale during a load", r, out, 0, "");
        puts("load: a stale reading shows SIDE B");
    } else if (!strcmp(c, "garage")) {
        /* the Garage has a skater too: the same variable, the same label */
        r = hud_skater_label(NAMES, NULL, 1, 1, 50.0, 50.0, out, sizeof out); want("garage", r, out, 1, "KITE");
        puts("garage: a skater in the Garage is named the same way");
    } else if (!strcmp(c, "none")) {
        /* no skater yet, a sentinel, a number past the names, no names */
        r = hud_skater_label(NAMES, NULL, 0, 0, 0.0, 0.0, out, sizeof out);        want("nothing published", r, out, 0, "");
        r = hud_skater_label(NAMES, NULL, 1, 0xFFFFFFFFu, 1.0, 1.0, out, sizeof out); want("sentinel", r, out, 0, "");
        r = hud_skater_label(NAMES, NULL, 1, 9, 1.0, 1.0, out, sizeof out);          want("past the names", r, out, 0, "");
        r = hud_skater_label("", NULL, 1, 0, 1.0, 1.0, out, sizeof out);             want("no names line", r, out, 0, "");
        r = hud_skater_label(NULL, NULL, 1, 0, 1.0, 1.0, out, sizeof out);           want("names unset", r, out, 0, "");
        r = hud_skater_label("a||c", NULL, 1, 1, 1.0, 1.0, out, sizeof out);         want("empty name", r, out, 0, "");
        puts("none: no skater or no name shows SIDE B");
    } else if (!strcmp(c, "table")) {
        /* no override line: the shared table names the skater */
        r = hud_skater_label(NULL, skater_name(0), 1, 0, 1.0, 1.0, out, sizeof out);
        if (r != 1 || !out[0]) { fprintf(stderr, "FAIL table: nothing for 0\n"); return 1; }
        r = hud_skater_label("", skater_name(5), 1, 5, 1.0, 1.0, out, sizeof out);
        if (r != 1 || !out[0]) { fprintf(stderr, "FAIL table: empty line falls back\n"); return 1; }
        r = hud_skater_label(NULL, skater_name(40), 1, 40, 1.0, 1.0, out, sizeof out); want("past the table", r, out, 0, "");
        r = hud_skater_label(NULL, skater_name(3), 0, 3, 1.0, 1.0, out, sizeof out);   want("no skater loaded", r, out, 0, "");
        puts("table: the shared names are the default");
    } else if (!strcmp(c, "override")) {
        /* a name in the options line wins over the table */
        r = hud_skater_label(NAMES, skater_name(2), 1, 2, 1.0, 1.0, out, sizeof out); want("override wins", r, out, 1, "BLAZE");
        r = hud_skater_label("x|y", skater_name(5), 1, 5, 1.0, 1.0, out, sizeof out);
        if (r != 1 || !strcmp(out, "")) { fprintf(stderr, "FAIL override: short line falls back\n"); return 1; }
        puts("override: an options name wins, the table fills the rest");
    } else if (!strcmp(c, "everyone")) {
        /* every table name is set and fits the label's 24-byte buffer whole */
        int i;
        for (i = 0; i < SKATERS; i++) {
            char b[24];
            size_t len = strlen(skater_name(i));
            if (!len || len + 1 > sizeof b) { fprintf(stderr, "FAIL everyone: name %d is %u long\n", i, (unsigned)len); return 1; }
            r = hud_skater_label(NULL, skater_name(i), 1, (uint32_t)i, 1.0, 1.0, b, sizeof b);
            if (r != 1 || strlen(b) != len) { fprintf(stderr, "FAIL everyone: name %d cut\n", i); return 1; }
        }
        puts("everyone: all 24 names fit the label whole");
    } else if (!strcmp(c, "fit")) {
        /* a long name is cut to the label's buffer, never past it */
        char small[6];
        r = hud_skater_name("ABCDEFGHIJ", 0, small, sizeof small); want("cut to fit", r, small, 1, "ABCDE");
        puts("fit: a long name stays inside the buffer");
    } else {
        fprintf(stderr, "unknown case %s\n", c);
        return 2;
    }
    return 0;
}
