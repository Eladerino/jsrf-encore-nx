/* The menu core's side of the Encore phone (the end of nv2a_dk_menu.c):
 * its SETUP and HUD rows change the menu's own settings, and COVER and
 * CHARM are still there after a restart. */
#include "dk_phone.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What the core asks of the game when these rows are used. */
const char *recomp_version(void) { return "0.0.0-test"; }
int recomp_music_volume(void) { return 100; }
uint32_t recomp_music_now_id(void) { return 0xFFFFFFFFu; }

static int g_style;                             /* 0 is the game's classic HUD */
int xbox_hud_style(void) { return g_style; }
int dk_ui_fps_state(void) { return 0; }

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static int file_has(const char *line)
{
    char b[512];
    int n = 0;
    FILE *f = fopen(getenv("JSRF_SETTINGS_FILE"), "r");
    if (!f) return 0;
    while (fgets(b, sizeof b, f)) { b[strcspn(b, "\r\n")] = 0; n += !strcmp(b, line); }
    fclose(f);
    return n;
}

int main(int argc, char **argv)
{
    const PhHost *h = dk_menu_phone_host();
    int i;
    CHECK(!strcmp(h->version, "0.0.0-test"));
    if (argc > 1 && !strcmp(argv[1], "again")) {        /* a restart: what was picked is still picked */
        CHECK(dk_menu_phone_on() == 1 && dk_menu_phone_cover() == PH_COVER_SPRAY && dk_menu_phone_charm() == PH_CHARM_NONE && dk_menu_phone_shell() == PH_SHELL_WATCH);
        CHECK(!strcmp(h->sw_text(PH_SW_COVER), "SPRAY") && !strcmp(h->sw_text(PH_SW_CHARM), "NONE"));
        CHECK(!dk_menu_phone_sounds() && !strcmp(h->sw_text(PH_SW_SHUFFLE), "BOTH"));
        CHECK(dk_menu_phone_home() == 1 && !strcmp(h->sw_text(PH_SW_HOME), "MAP"));
        CHECK(dk_menu_phone_place(0) == .625f && dk_menu_phone_place(1) == 1);
        CHECK(!dk_menu_phone_hud_off());                /* that row is for the session */
        h->sw_next(PH_SW_HUD); CHECK(dk_menu_phone_hud_off() == 1);   /* with the phone on, the row works */
        h->sw_next(PH_SW_HUD); CHECK(dk_menu_phone_hud_off() == 0);
    } else if (argc > 1 && !strcmp(argv[1], "odd")) {   /* numbers from no version of ours */
        CHECK(dk_menu_phone_cover() == PH_COVER_PEARL && dk_menu_phone_charm() == PH_CHARM_CASSETTE && dk_menu_phone_shell() == PH_SHELL_PHONE);
        CHECK(!strcmp(h->sw_text(PH_SW_SHUFFLE), "GAME ONLY") && !dk_menu_phone_home());
        CHECK(dk_menu_phone_place(0) == -1 && dk_menu_phone_place(1) == -1);
    } else {
        /* KEY SOUNDS on, SHUFFLE on the game's own; both turn over and are kept. */
        CHECK(dk_menu_phone_sounds() == 1 && !strcmp(h->sw_text(PH_SW_SOUNDS), "ON") && !strcmp(h->sw_text(PH_SW_SHUFFLE), "GAME ONLY"));
        h->sw_next(PH_SW_SOUNDS); h->sw_next(PH_SW_SHUFFLE); CHECK(!strcmp(h->sw_text(PH_SW_SHUFFLE), "CUSTOM ONLY"));
        h->sw_next(PH_SW_SHUFFLE); CHECK(!strcmp(h->sw_text(PH_SW_SHUFFLE), "BOTH"));
        CHECK(dk_menu_phone_sounds() == 0 && file_has("phone_sounds=0") == 1 && file_has("shuffle_pool=2") == 1);
        /* PLACE: never moved until it is; then one place for each way of holding on, written down when asked. */
        CHECK(dk_menu_phone_place(0) == -1 && dk_menu_phone_place(1) == -1);
        dk_menu_phone_place_keep(); CHECK(!file_has("phone_place=-1"));
        dk_menu_phone_place_set(0, .625f); dk_menu_phone_place_set(1, 7);
        CHECK(dk_menu_phone_place(0) == .625f && dk_menu_phone_place(1) == 1 && !file_has("phone_place=625"));
        dk_menu_phone_place_keep(); CHECK(file_has("phone_place=625") == 1 && file_has("phone_place_touch=1000") == 1 && file_has("volume=3") == 1);
        /* HOME is the tape until it is picked otherwise. */
        CHECK(!dk_menu_phone_home() && !strcmp(h->sw_text(PH_SW_HOME), "TAPE"));
        h->sw_next(PH_SW_HOME); CHECK(dk_menu_phone_home() == 1 && file_has("phone_home=1") == 1);
        h->sw_next(PH_SW_HOME); CHECK(!dk_menu_phone_home()); h->sw_next(PH_SW_HOME);
        /* A fresh install: off, PEARL, CASSETTE. */
        CHECK(dk_menu_phone_on() == 0 && dk_menu_phone_cover() == PH_COVER_PEARL && dk_menu_phone_charm() == PH_CHARM_CASSETTE);
        for (i = 0; i < PH_COVERS; i++) { CHECK(dk_menu_phone_cover() == i); h->sw_next(PH_SW_COVER); }
        CHECK(dk_menu_phone_cover() == 0);
        for (i = 0; i < PH_CHARMS; i++) { CHECK(dk_menu_phone_charm() == i); h->sw_next(PH_SW_CHARM); }
        CHECK(dk_menu_phone_charm() == 0);
        for (i = 0; i < 2; i++) h->sw_next(PH_SW_COVER);
        for (i = 0; i < 4; i++) h->sw_next(PH_SW_CHARM);
        CHECK(file_has("phone_cover=2") == 1 && file_has("phone_charm=4") == 1 && file_has("volume=3") == 1);
        /* SHELL: the phone, the watch, the radio box, and round again. */
        CHECK(dk_menu_phone_shell() == PH_SHELL_PHONE && !strcmp(h->sw_text(PH_SW_SHELL), "PHONE"));
        h->sw_next(PH_SW_SHELL); CHECK(dk_menu_phone_shell() == PH_SHELL_WATCH && !strcmp(h->sw_text(PH_SW_SHELL), "WATCH"));
        h->sw_next(PH_SW_SHELL); CHECK(dk_menu_phone_shell() == PH_SHELL_RADIO && !strcmp(h->sw_text(PH_SW_SHELL), "RADIO BOX"));
        h->sw_next(PH_SW_SHELL); CHECK(dk_menu_phone_shell() == PH_SHELL_PHONE); h->sw_next(PH_SW_SHELL); CHECK(file_has("phone_shell=1") == 1);
        /* With FLIP PHONE off, its HUD row hides nothing: the row has no
         * way back once the phone is off. */
        h->sw_next(PH_SW_HUD); CHECK(dk_menu_phone_hud_off() == 0);
        h->sw_next(PH_SW_HUD);
        CHECK(h->tracks() > 20 && h->track(0)[0] && !h->track(-1)[0] && !h->track(h->tracks())[0]);
        CHECK(h->track_now() < 0);
        /* The classic HUD: the Deck's own rows go, everything else on the phone stays. */
        CHECK(!h->sw_text(PH_SW_HUD) && !h->sw_text(PH_SW_TAPE) && !h->sw_text(PH_SW_LOCATION));
        CHECK(h->sw_text(PH_SW_FPS) && h->sw_text(PH_SW_VOLUME) && h->sw_text(PH_SW_COVER) && h->track_next && h->own && h->areas);
        g_style = 3; CHECK(h->sw_text(PH_SW_HUD) && h->sw_text(PH_SW_TAPE) && h->sw_text(PH_SW_LOCATION));
        CHECK(!h->own_name(99999)[0] && !h->choice(-1)[0]);
    }
    printf("phone_menu %s: %d checks, %d failed\n", argc > 1 ? argv[1] : "fresh", checks, fails);
    return fails != 0;
}
