/* The Deck keeps clear of the flip phone (dk_hudkit.c): each piece drawn on
 * its own, in each picture shape, with the phone at places all across. */
#include "dk_hudkit.h"
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("line %d (%.0fx%.0f, place %d): %s\n", __LINE__, W, H, at, #x); } } while (0)

static HkVert v[HK_MAX_VERTS];
static float W, H, lo, hi;
static int at;

/* Draws it; lo and hi are its ends across. Returns its vertices. */
static int draw(const HkState *s)
{
    HkBuf b = { v, 0, HK_MAX_VERTS, 0 };
    int i;
    hk_draw_deck(&b, s, W, H);
    lo = 1e9f; hi = -1e9f;
    for (i = 0; i < b.n; i++) { if (v[i].x < lo) lo = v[i].x; if (v[i].x > hi) hi = v[i].x; }
    return b.n;
}

int main(void)
{
    static const float size[][2] = { { 1920, 1080 }, { 1280, 720 }, { 1440, 1080 }, { 2520, 1080 }, { 2340, 1003 } };
    unsigned k;
    int piece;
    for (k = 0; k < sizeof size / sizeof size[0]; k++) {
        W = size[k][0]; H = size[k][1];
        for (at = -1; at < 4; at++) {
            /* where dk_phone_imgui.cpp stands it with no touch controls up; -1 is shut */
            const float p = (float)((int)H / 330), half = .107f * H, u = H / 480;
            const float axis = at == 0 ? 99 * p : at == 1 ? W / 2 - half - 96 * p : at == 2 ? W / 2 + half + 86 * p : W - 99 * p;
            for (piece = 0; piece < 5; piece++) {
                HkState s;
                float tags, speed, l0, h0;
                int n, bare;
                memset(&s, 0, sizeof s);
                s.group = ','; s.tags_pulse = -1; s.tags_done = 5; s.tags_total = 16; s.speed = .5f;
                if (piece == 0) s.show_tags = 1;
                if (piece == 1) s.show_speed = 1;
                if (piece == 2) { s.show_area = 1; strcpy(s.area, "SHIBUYA TERMINAL"); }
                if (piece == 3) { s.show_mission = 1; strcpy(s.mission, "FIND COMBO BY THE BUS STATION AND FOLLOW THEM OVER THE ROOFS"); }
                if (piece == 4) { s.show_health = s.show_cans = 1; s.health = s.health_trail = 1; }
                bare = draw(&s); l0 = lo; h0 = hi;
                CHECK(bare > 0);
                if (at >= 0) { s.phone_x0 = axis - 86 * p; s.phone_x1 = axis + 96 * p; }
                hk_deck_aside(&s, W, H, &tags, &speed);
                CHECK(tags >= 0 && speed >= 0);
                if (at < 0) CHECK(tags == 0 && speed == 0);
                s.tags_aside = tags; s.speed_aside = speed;
                n = draw(&s);
                if (piece >= 2) {
                    /* the labels are whole or not there; the Deck itself never moves */
                    const int hit = at >= 0 && piece < 4 && l0 < s.phone_x0 + 182 * p && h0 > s.phone_x0;
                    if (piece == 4 || !hit) CHECK(n == bare && lo == l0 && hi == h0);
                    else CHECK(n == 0 || (h0 - s.phone_x0 < 4 * u));       /* the tape's torn end may touch */
                    if (at == 0 && piece < 4) CHECK(n == 0);
                    if (at == 3 && piece < 4) CHECK(n == bare);
                } else {
                    const float to = piece ? speed : tags;
                    CHECK(n == bare && lo > l0 - to - 1 && lo < l0 - to + 1);
                    if (to > 0) CHECK(hi <= s.phone_x0 + 1 && lo > W / 2 - 6 * u);
                    if (at >= 0 && at < 2) CHECK(to == 0);
                    /* wide enough: at the right both stand beside it */
                    if (at == 3 && W * 9 >= H * 16) CHECK(to > 0);
                }
            }
        }
    }
    printf("hud_phone: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
