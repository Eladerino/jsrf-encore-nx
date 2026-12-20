/* Run with: python tests/deck_tape/run.py
 *
 * The Deck HUD's tape label without the game: dk_hudkit.c as it is,
 * included whole so its static ticker can be driven by hand. Checks that a
 * name that fits is shown as it is, that a long one holds on its start and
 * then moves a letter at a time, wraps back round, never draws wider than
 * the label, and that a full deck still draws with a track in place of the
 * rider.
 */
#include "../../src/nv2a_dk/dk_hudkit.c"
#include <stdlib.h>

static void fail(const char *what)
{
    fprintf(stderr, "FAIL %s\n", what);
    exit(1);
}

int main(void)
{
    const float size = 10.0f, maxw = 80.0f;
    const char *longname = "Hideki Naganuma - Fly Like A Butterfly";
    char out[128];
    size_t s0, s1, s2;
    float t;

    /* short: as it is, upper case, at any time */
    for (t = 0; t < 30; t += 0.7f) {
        if (tape_window("Birthday Cake", 500.0f, size, t, out, sizeof out) != 0) fail("short moved");
        if (strcmp(out, "BIRTHDAY CAKE")) fail("short text");
    }
    /* accents fold to their letters; other non-ASCII bytes drop */
    tape_window("Beyonc\xC3\xA9 \xE2\x80\x93 \xC3\x9C" "ber", 500.0f, size, 0, out, sizeof out);
    if (strcmp(out, "BEYONCE  UBER")) { fprintf(stderr, "got [%s]\n", out); fail("fold"); }
    /* long: holds on the start, then moves forward one letter at a time */
    s0 = tape_window(longname, maxw, size, 0.2f, out, sizeof out);
    if (s0 != 0 || strncmp(out, "HIDEKI", 6)) fail("long hold");
    s1 = tape_window(longname, maxw, size, TAPE_HOLD + 0.5f / TAPE_RATE, out, sizeof out);
    s2 = tape_window(longname, maxw, size, TAPE_HOLD + 1.5f / TAPE_RATE, out, sizeof out);
    if (s1 != 0 || s2 != 1 || out[0] != 'I') fail("long step");
    /* every window stays inside the label and is never empty */
    for (t = 0; t < 60; t += 0.05f) {
        tape_window(longname, maxw, size, t, out, sizeof out);
        if (!out[0]) fail("empty window");
        if (text_width(out, size) > maxw) fail("window too wide");
    }
    /* one full pass later it is back at the start */
    {
        const float period = TAPE_HOLD + (float)(strlen(longname) + strlen(k_tape_gap)) / TAPE_RATE;
        if (tape_window(longname, maxw, size, period + 0.1f, out, sizeof out) != 0) fail("wrap");
    }
    /* a full deck draws with the track and with no track (rider fallback) */
    {
        static HkVert v[200000];
        HkBuf b = { v, 0, (int)(sizeof v / sizeof v[0]), 0 };
        HkState st;
        HkDeckAnim an;
        int with, without;
        memset(&st, 0, sizeof st);
        memset(&an, 0, sizeof an);
        an.clock = 3.0f;
        an.hit_age = an.boost_age = 99.0f;
        st.show_health = st.show_cans = 1;
        st.anim = &an;
        snprintf(st.tape, sizeof st.tape, "%s", longname);
        with = hk_draw_deck(&b, &st, 1280, 720);
        b.n = 0;
        st.tape[0] = 0;
        without = hk_draw_deck(&b, &st, 1280, 720);
        if (with <= 0 || without <= 0 || b.dropped) fail("deck draw");
        printf("deck verts: track %d, side b %d\n", with, without);
    }
    printf("deck_tape: ok\n");
    return 0;
}
