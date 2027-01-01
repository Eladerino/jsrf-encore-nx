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
    /* the cut is the one that measuring every start of it finds, in both spacings */
    {
        static const char *const cut[] = { "PAPER LANTERN (LONG WAY HOME MIX)", "1111.,:!'1111OOOXX//", "WWWWWWWWWWWW", "A" };
        const float was = s_track;
        float z, most;
        size_t i, k;
        for (s_track = 0; s_track < 1; s_track += 0.9f)
            for (i = 0; i < sizeof cut / sizeof cut[0]; i++)
                for (z = 3; z < 40; z += 1.3f)
                    for (most = -3; most < 260; most += 7.1f) {
                        char part[64] = "";
                        for (k = 0; cut[i][k]; k++) {
                            part[k] = cut[i][k]; part[k + 1] = 0;
                            if (text_width(part, z) > most) break;
                        }
                        if (text_fit(cut[i], z, most) != k) fail("text_fit");
                    }
        s_track = was;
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
    /* the mission's line: one strip, two, and a line cut to fit, never past
     * half the picture, with the whole rest of the HUD up and none dropped */
    {
        static HkVert v[HK_MAX_VERTS];
        static const char *const line[] = {
            "TAG ALL FIVE WALLS!",
            "FIND COMBO BY THE BUS STATION, THEN FOLLOW HIM OVER THE ROOFTOPS TO THE OLD TERMINAL",
            "FIND COMBO BY THE BUS STATION, THEN FOLLOW HIM OVER THE ROOFTOPS TO THE OLD TERMINAL AND DOWN INTO THE SEWER BEFORE THE POLICE GET THERE AND SHUT THE GATE",
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
            " ", "" };
        int k, i, last = 0;
        for (k = 0; k < 6; k++) {
            HkBuf b = { v, 0, HK_MAX_VERTS, 0 };
            HkState st;
            float right = 0, top = 720;
            memset(&st, 0, sizeof st);
            st.show_area = 1; snprintf(st.area, sizeof st.area, "ROKKAKU EXPO STADIUM");
            snprintf(st.mission, sizeof st.mission, "%s", line[k]);
            st.show_mission = 1;
            deck_mission(&b, &st, 1280, 720, 1.5f);
            for (i = 0; i < b.n; i++) {
                if (v[i].x > right) right = v[i].x;
                if (v[i].y < top) top = v[i].y;
            }
            if (k < 3 && (b.n <= last || right > 720 || top < 580)) fail("mission line size");
            if (k == 5 && b.n) fail("an empty line draws");
            last = b.n;
            st.show_health = st.show_cans = st.show_speed = st.show_score = st.show_combo = 1;
            st.show_tricks = st.show_name = st.show_tags = st.show_soul = 1;
            st.boosting = 1; st.speed = st.health = 1; st.cans = st.cans_cap = 30; st.boost_hold = k & 1;
            st.score = 123456789; st.combo_base = st.combo_accum = 9999999; st.combo_mult = 99; st.combo_fade = 1;
            st.tricks = 999; st.name_fade = st.name_slide = 1; st.tags_done = 38; st.tags_total = 40; st.soul_no = 99;
            st.deck_fx = HK_FX_RAMP | HK_FX_HOTTIP | HK_FX_STREAKS | HK_FX_GLOW; st.group = ',';
            snprintf(st.name, sizeof st.name, "BACKSIDE ROYALE GRIND TRICK X"); snprintf(st.rider, sizeof st.rider, "MAGNOLIA REX");
            b.n = 0;
            hk_draw_deck(&b, &st, 1280, 720);
            if (k < 3) printf("full deck, mission line %d: %d verts\n", k, b.n);
            if (b.dropped) fail("a full deck drops pieces");
            /* and in motion, with a trick's can just in: the count flashes, once */
            { HkDeckAnim an; int still, on, later;
              memset(&an, 0, sizeof an); st.anim = &an;
              st.trick_cans = 7; hk_deck_step(&an, &st, 0.016f); hk_deck_step(&an, &st, 0.016f);
              b.n = 0; hk_draw_deck(&b, &st, 1280, 720); still = b.n;
              st.trick_cans = 8; hk_deck_step(&an, &st, 0.016f);
              b.n = 0; hk_draw_deck(&b, &st, 1280, 720); on = b.n;
              for (i = 0; i < 40; i++) hk_deck_step(&an, &st, 0.016f);
              b.n = 0; hk_draw_deck(&b, &st, 1280, 720); later = b.n;
              if (k < 3) printf("  moving %d, a can %d, after %d\n", still, on, later);
              if (on <= still || on - still > 2000 || an.can_age < 0.6f) fail("a trick's can does not flash the count");
              if (b.dropped) fail("a moving deck drops pieces"); }
        }
    }
    printf("deck_tape: ok\n");
    return 0;
}
