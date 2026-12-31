/* A still of the Remade HUD, drawn by the same kit the game uses
 * (src/nv2a_dk/dk_hudkit.c), so the style can be judged without a console.
 * The backdrop is flat stand-in shapes (sky, blocks of city, a road), not
 * a game capture: no game material goes into these images.
 *
 *   cc -O2 -Isrc/nv2a_dk -o hud_mockup tools/switch/hud_mockup.c \
 *      src/nv2a_dk/dk_hudkit.c -lm
 *   ./hud_mockup out.ppm [scene] [width height]
 *
 * Scenes: play (default: a combo running, a boost ready), boost (boosting,
 * low health just after a hit, few cans, every tag done), race (position,
 * laps and timer, a graffiti soul found), wired (only what the port
 * catches today), specimen (the lettering and icons large). refined-<scene>
 * and deck-<scene> draw the same scenes in the Refined and Deck styles; the
 * Deck scenes name a made-up rider (a long name in boost, to test the
 * label's fit, and none in wired, to show the SIDE B fallback).
 * Writes a binary PPM; any image tool turns it into a PNG.
 *
 *   ./hud_mockup frame%03d.ppm deck-clip [width height]
 *
 * deck-clip writes nine seconds of the Deck style at 30 frames a second,
 * one PPM a frame, through a made-up run that shows each of its motions:
 * the reels turning with speed, a hit's jolt, a lamp flashing as it fills
 * and BOOST! popping in, a heal spraying on, a boost, then a big hit and
 * the low health pulse. ffmpeg -framerate 30 -i frame%03d.ppm makes it a
 * clip.
 *
 *   ./hud_mockup out.ppm deck-test<n>-<tenths of a second> [width height]
 *
 * One moment of a test view (dk_hud_test.h) over the race or play scene. */
#include "dk_hudkit.h"
#include "dk_hud_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 3x3 samples a pixel by default: enough to judge the edges' look. The
 * console draws the HUD with one sample a pixel (no MSAA on the present
 * pass), so HUD_MOCKUP_SS=1 shows the edges as the game will. */
static int SS = 3;

static int W, H;
static uint8_t *img;    /* W*SS x H*SS, RGB */

static void put(int x, int y, uint32_t c)
{
    uint8_t *p = img + ((size_t)y * W * SS + x) * 3;
    unsigned a = c >> 24, r = c & 255, g = (c >> 8) & 255, b = (c >> 16) & 255;
    p[0] = (uint8_t)((r * a + p[0] * (255 - a)) / 255);
    p[1] = (uint8_t)((g * a + p[1] * (255 - a)) / 255);
    p[2] = (uint8_t)((b * a + p[2] * (255 - a)) / 255);
}

static float edge(float ax, float ay, float bx, float by, float px, float py)
{
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

/* Colour is interpolated by the barycentric weights, as the GPU does. */
static void raster(const HkVert *v)
{
    float x0 = v[0].x * SS, y0 = v[0].y * SS, x1 = v[1].x * SS, y1 = v[1].y * SS;
    float x2 = v[2].x * SS, y2 = v[2].y * SS;
    float area = edge(x0, y0, x1, y1, x2, y2);
    int minx, maxx, miny, maxy, x, y, ch;
    if (fabsf(area) < 1e-6f)
        return;
    minx = (int)floorf(fminf(x0, fminf(x1, x2))); maxx = (int)ceilf(fmaxf(x0, fmaxf(x1, x2)));
    miny = (int)floorf(fminf(y0, fminf(y1, y2))); maxy = (int)ceilf(fmaxf(y0, fmaxf(y1, y2)));
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx > W * SS - 1) maxx = W * SS - 1;
    if (maxy > H * SS - 1) maxy = H * SS - 1;
    for (y = miny; y <= maxy; y++)
        for (x = minx; x <= maxx; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = edge(x1, y1, x2, y2, px, py) / area;
            float w1 = edge(x2, y2, x0, y0, px, py) / area;
            float w2 = edge(x0, y0, x1, y1, px, py) / area;
            uint32_t c = 0;
            if (w0 < 0 || w1 < 0 || w2 < 0)
                continue;
            for (ch = 0; ch < 4; ch++) {
                float f = w0 * ((v[0].col >> (8 * ch)) & 255) + w1 * ((v[1].col >> (8 * ch)) & 255)
                        + w2 * ((v[2].col >> (8 * ch)) & 255);
                c |= (uint32_t)(f + 0.5f) << (8 * ch);
            }
            put(x, y, c);
        }
}

static void fill_rect(int x0, int y0, int x1, int y1, uint32_t c)
{
    int x, y;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W * SS) x1 = W * SS;
    if (y1 > H * SS) y1 = H * SS;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++)
            put(x, y, c);
}

/* A cel-shaded stand-in city: a teal sky, two rows of flat-lit blocks with
 * a lit face and a shaded face, windows as bands, then a road. Busy and
 * bright enough to show how the HUD holds up against a real scene. */
static void backdrop(int dark)
{
    int x, y, i;
    const int WS = W * SS, HS = H * SS;
    srand(11);
    for (y = 0; y < HS; y++) {
        float t = (float)y / HS;
        uint8_t r = (uint8_t)(255 * (dark ? 0.10f + 0.10f * t : 0.42f + 0.10f * t));
        uint8_t g = (uint8_t)(255 * (dark ? 0.20f + 0.12f * t : 0.66f - 0.04f * t));
        uint8_t b = (uint8_t)(255 * (dark ? 0.22f + 0.05f * t : 0.62f - 0.18f * t));
        for (x = 0; x < WS; x++) {
            uint8_t *p = img + ((size_t)y * WS + x) * 3;
            p[0] = r; p[1] = g; p[2] = b;
        }
    }
    for (i = 0; i < 56; i++) {
        int far = i < 30, bw = (rand() % 150 + 70) * WS / 1920;
        int bx = rand() % WS - bw / 2, bh = (rand() % (far ? 460 : 340) + 140) * HS / 1080;
        int top = (int)(HS * (far ? 0.66f : 0.78f)) - bh, side = bw / 4, wy;
        uint32_t lit = far ? (dark ? 0xFF4A5A3Au : 0xFF6E9C8Au) : (dark ? 0xFF2E3E2Au : 0xFF4E7C5Cu);
        uint32_t shade = far ? (dark ? 0xFF2E3A26u : 0xFF4E7262u) : (dark ? 0xFF1C2818u : 0xFF33563Cu);
        uint32_t win = dark ? 0xC060D8F0u : 0x9030483Cu;
        fill_rect(bx, top, bx + bw - side, HS, lit);
        fill_rect(bx + bw - side, top, bx + bw, HS, shade);
        fill_rect(bx - 2 * SS, top - 2 * SS, bx + bw + 2 * SS, top, 0xFF18201Au);
        for (wy = top + 12 * SS; wy < HS; wy += 26 * SS * H / 1080)
            fill_rect(bx + 8 * SS, wy, bx + bw - side - 8 * SS, wy + 7 * SS * H / 1080, win);
    }
    fill_rect(0, (int)(HS * 0.80f), WS, HS, dark ? 0xFF3A4436u : 0xFF5A6E64u);
    for (x = -WS / 2; x < WS; x += WS / 10)
        fill_rect(x + (int)(HS * 0.10f), (int)(HS * 0.80f), x + (int)(HS * 0.10f) + 4 * SS, HS,
                  0xFF404A42u);
}

static void state_for(HkState *s, const char *scene)
{
    memset(s, 0, sizeof *s);
    s->group = ',';
    s->show_health = 1; s->health = 0.70f; s->health_trail = 0.70f;
    s->show_cans = 1;   s->cans = 23; s->cans_cap = 30;
    s->show_speed = 1;  s->speed = 0.6f;
    s->show_score = 1;  s->score = 118520;
    s->show_combo = 1;  s->combo_base = 150; s->combo_mult = 4; s->combo_accum = 1250; s->combo_total = 1850; s->combo_fade = 1.0f; s->show_tricks = 1; s->tricks = 7;
    s->show_tags = 1;   s->tags_done = 5; s->tags_total = 16;
    s->show_area = 1;   strcpy(s->area, "CANAL YARD");          /* made up */
    s->show_mission = 1; strcpy(s->mission, "TAG ALL FIVE WALLS BY THE CANAL!");
    strcpy(s->rider, "NOVA");     /* made up, not one of the game's riders */
    if (!strcmp(scene, "boost")) {
        s->health = 0.18f; s->health_trail = 0.36f;
        s->cans = 6;
        s->speed = 1.0f; s->boosting = 1;
        s->show_combo = 0; s->score = 220040;
        s->tags_done = 16;
        strcpy(s->area, "99TH STREET");
        strcpy(s->rider, "MAGNOLIA REX");
    } else if (!strcmp(scene, "race")) {
        s->show_race = 1; s->race_pos = 2; s->lap = 2; s->laps = 3;
        s->show_timer = 1; s->timer_s = 165.40f;
        s->show_tags = 0; s->show_area = 0; s->show_mission = 0;
        s->cans = 30;
        s->show_soul = 1; s->soul_no = 34;
    } else if (!strcmp(scene, "wired")) {
        /* What the port catches today (health, cans with their cap, speed);
         * everything else stays the game's own until a logging run proves
         * its values. */
        s->show_score = s->show_combo = s->show_tags = s->show_area = s->show_mission = 0;
        s->rider[0] = 0;          /* the port can't read the rider yet */
    }
}

/* The made-up run for deck-clip, second by second. */
static void clip_state(HkState *s, float t)
{
    state_for(s, "wired");
    strcpy(s->rider, "NOVA");
    s->cans_cap = 30;
    s->speed = t < 1.5f ? 0.25f + 0.4f * t / 1.5f : 0.65f;
    s->health = 0.72f;
    s->cans = 6;
    if (t >= 1.5f) s->health = 0.48f;                 /* a hit */
    if (t >= 2.5f) s->cans = 10;                      /* the first lamp fills: BOOST! */
    if (t >= 3.0f) s->cans = 14;
    if (t >= 3.6f) s->cans = 20;                      /* the second lamp */
    if (t >= 4.6f) s->health = 0.88f;                 /* a heal */
    if (t >= 5.6f && t < 7.2f) {                      /* a boost runs */
        s->boosting = 1;
        s->speed = 1.0f;
        s->cans = 10;
    } else if (t >= 7.2f) {
        s->cans = 10;
        s->speed = 0.55f;
    }
    if (t >= 6.6f) s->health = 0.17f;                 /* a big hit: low health */
}

static void write_ppm(const char *path);

static unsigned clip_fx;   /* HK_FX_ bits for a preview clip */
static int clip_kind;      /* 0 the full run, 1 the speed-and-boost run */

/* The speed-and-boost run: speed climbs from a standstill to full over
 * three seconds, then a boost runs for three. */
static void fx_state(HkState *s, float t)
{
    state_for(s, "wired");
    strcpy(s->rider, "NOVA");
    s->cans_cap = 30; s->cans = 20; s->health = 0.8f;
    s->speed = t < 3.0f ? t / 3.0f : 1.0f;
    if (t >= 3.4f) { s->boosting = 1; s->cans = 10; }
}

static int deck_clip(const char *pattern)
{
    static HkVert verts[HK_MAX_VERTS];
    HkDeckAnim an;
    float trail = 1.0f, hold = 0;
    const float dt = 1.0f / 30;
    int f, worst = 0;
    memset(&an, 0, sizeof an);
    const int frames = clip_kind ? 195 : 270;
    for (f = 0; f < frames; f++) {
        HkBuf b = { verts, 0, HK_MAX_VERTS, 0 };
        HkState s;
        char path[512];
        int i;
        if (clip_kind) fx_state(&s, f * dt); else clip_state(&s, f * dt);
        s.deck_fx = clip_fx;
        /* the overlay's health trail, as in game */
        if (s.health >= trail) {
            trail = s.health;
            hold = 0.35f;
        } else if ((hold -= dt) < 0) {
            trail -= dt / 0.6f;
            if (trail < s.health) trail = s.health;
        }
        s.health_trail = trail;
        hk_deck_step(&an, &s, dt);
        s.anim = &an;
        backdrop(0);
        hk_draw_deck(&b, &s, (float)W, (float)H);
        for (i = 0; i + 2 < b.n; i += 3)
            raster(&b.v[i]);
        if (b.dropped > worst) worst = b.dropped;
        snprintf(path, sizeof path, pattern, f);
        write_ppm(path);
    }
    fprintf(stderr, "%d frames, %d dropped at worst\n", frames, worst);
    return 0;
}

static void write_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    int x, y;
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            unsigned acc[3] = { 0, 0, 0 };
            int sx, sy, c;
            for (sy = 0; sy < SS; sy++)
                for (sx = 0; sx < SS; sx++)
                    for (c = 0; c < 3; c++)
                        acc[c] += img[((size_t)(y * SS + sy) * W * SS + x * SS + sx) * 3 + c];
            for (c = 0; c < 3; c++)
                fputc((int)(acc[c] / (SS * SS)), f);
        }
    fclose(f);
}

int main(int argc, char **argv)
{
    static HkVert verts[8 * HK_MAX_VERTS];     /* the specimen sheet is big */
    HkBuf b = { verts, 0, HK_MAX_VERTS, 0 };
    HkState s;
    const char *scene = argc > 2 ? argv[2] : "play";
    int i;
    if (argc < 2) {
        fprintf(stderr, "usage: %s out.ppm [play|boost|race|wired|specimen|refined[-boost|-race|-wired]|deck[-boost|-race|-wired]|deck-clip] [width height]\n", argv[0]);
        return 2;
    }
    if (getenv("HUD_MOCKUP_SS")) {
        SS = atoi(getenv("HUD_MOCKUP_SS"));
        if (SS < 1 || SS > 8) SS = 3;
    }
    W = argc > 4 ? atoi(argv[3]) : 1920;
    H = argc > 4 ? atoi(argv[4]) : 1080;
    img = (uint8_t *)malloc((size_t)W * SS * H * SS * 3);
    if (!img)
        return 1;
    if (!strncmp(scene, "deck-fx", 7)) {
        /* deck-fx<bits>: the speed-and-boost run with HK_FX_ bits on
         * (deck-fx0 is today's look) */
        int r;
        clip_kind = 1;
        clip_fx = (unsigned)atoi(scene + 7);
        r = deck_clip(argv[1]);
        free(img);
        return r;
    }
    if (!strncmp(scene, "deck-test", 9)) {
        const int n = atoi(scene + 9);
        const char *dash = strchr(scene + 9, '-');
        const float until = dash ? (float)atoi(dash + 1) / 10 : 1;
        HkDeckAnim an;
        float t;
        memset(&an, 0, sizeof an);
        for (t = 0; ; t += 1.0f / 60) {
            state_for(&s, n <= 2 || n == 7 ? "race" : "play");
            s.show_soul = s.show_mission = 0;
            hk_test_state(&s, n, t);
            hk_deck_step(&an, &s, 1.0f / 60);
            if (t >= until) break;
        }
        s.anim = &an;
        backdrop(0);
        hk_draw_deck(&b, &s, (float)W, (float)H);
        {
            HkFace face;
            const int n0 = b.n;
            b.cap = 8 * HK_MAX_VERTS;
            hk_draw_talk(&b, &s, (float)W, (float)H, &face);
            fprintf(stderr, "talk: %d verts\n", b.n - n0);
            {
                int asked, said, sc = hk_draw_scores(&b, &s, (float)W, (float)H), bx = hk_draw_box(&b, &s, (float)W, (float)H, &asked, &said);
                fprintf(stderr, "scores: %d verts, box: %d\n", sc, bx);
            }
        }
        {
            HkPause pg;
            HkRect map;
            const int page = hk_test_page(&pg, n, until);
            if (page) b.n = 0;
            if (page == 1) hk_draw_loading(&b, until, (float)W, (float)H);
            if (page == 2) {
                hk_draw_pause(&b, &pg, (float)W, (float)H, &map);
                hk_draw_pause_map(&b, &pg, (float)W, (float)H, &map);
            }
            if (page == 3) {
                HkBook bk;
                hk_test_book(&bk, until);
                hk_draw_book(&b, &bk, (float)W, (float)H);
            }
            if (page == 4) {
                HkRack rk;
                hk_test_rack(&rk, until);
                hk_draw_skaters(&b, &rk, (float)W, (float)H, &map);
                hk_draw_skater_name(&b, &rk, (float)W, (float)H);
            }
            if (page == 5) {
                HkBrief bf;
                hk_test_brief(&bf, until);
                hk_draw_brief(&b, (float)W, (float)H, &map);
                hk_draw_brief_course(&b, &bf, (float)W, (float)H, &map);
                hk_draw_brief_words(&b, &bf, (float)W, (float)H);
            }
            if (page == 6) {
                HkGarage ga;
                hk_test_garage(&ga, (int)until % HK_GARAGE_PAGES, until - (float)(int)until);
                hk_draw_garage(&b, &ga, (float)W, (float)H);
                hk_draw_garage_list(&b, &ga, (float)W, (float)H);
            }
        }
        if (n == HK_TESTS) {
            HkSplit sp;
            b.n = 0;
            hk_test_split(&sp, until);
            hk_draw_split(&b, &sp, (float)W, (float)H);
        }
        for (i = 0; i + 2 < b.n; i += 3)
            raster(&b.v[i]);
        fprintf(stderr, "test %d at %.1f s, %d triangles, %d dropped\n", n, until, b.n / 3, b.dropped);
        write_ppm(argv[1]);
        free(img);
        return 0;
    }
    if (!strcmp(scene, "deck-banner")) {
        /* The centre mission banner (Dec 26, 2026): the play scene's
         * mission line is up from the first frame, so the banner slaps
         * on at once. Two stills are written next to the output path:
         * <out>-slap.ppm a few frames in, <out>-settled.ppm in the hold. */
        static HkVert bverts[HK_MAX_VERTS];
        HkDeckAnim an;
        float t = 0;
        int shot;
        memset(&an, 0, sizeof an);
        for (shot = 0; shot < 2; shot++) {
            const float until = shot ? 1.30f : 0.145f;   /* the slap still: a frame past the stick */
            HkBuf bb = { bverts, 0, HK_MAX_VERTS, 0 };
            HkState bs;
            char path[512], *dot;
            while (t < until) {
                state_for(&bs, "play");
                hk_deck_step(&an, &bs, 1.0f / 60);
                t += 1.0f / 60;
            }
            state_for(&bs, "play");
            bs.anim = &an;
            backdrop(0);
            hk_draw_deck(&bb, &bs, (float)W, (float)H);
            for (i = 0; i + 2 < bb.n; i += 3)
                raster(&bb.v[i]);
            snprintf(path, sizeof path, "%s", argv[1]);
            dot = strstr(path, ".ppm");
            if (dot) *dot = 0;
            strncat(path, shot ? "-settled.ppm" : "-slap.ppm", sizeof path - strlen(path) - 1);
            write_ppm(path);
            fprintf(stderr, "banner %s at age %.2f, %d triangles, %d dropped\n",
                    shot ? "settled" : "slap", an.banner_age, bb.n / 3, bb.dropped);
        }
        free(img);
        return 0;
    }
    if (!strcmp(scene, "deck-clip")) {
        int r;
        clip_fx = HK_FX_RAMP | HK_FX_HOTTIP | HK_FX_STREAKS | HK_FX_GLOW;  /* as in game */
        r = deck_clip(argv[1]);
        free(img);
        return r;
    }
    if (!strcmp(scene, "tape-sheet")) {
        /* The masking tape on every piece that takes it (Dec 24, 2026):
         * the mission line over the area name bottom left, the frame
         * counter top left, a menu section head, and BACK and START. */
        const float u = (float)H / 480.0f;
        backdrop(0);
        state_for(&s, "play");
        s.show_score = s.show_combo = s.show_tricks = s.show_name = 0;
        s.show_area = 0;
        hk_draw_deck(&b, &s, (float)W, (float)H);
        hk_tape_label(&b, "TAG THREE WALLS BY THE CANAL!", 19 * u, H - 64 * u, 9 * u, u, 37, -0.02f, 1);
        hk_tape_label(&b, "CANAL YARD", 19 * u, H - 38 * u, 9 * u, u, 31, -0.03f, 0);
        hk_tape_label(&b, "60 FPS", 8 * u, 6 * u, 7 * u, u, 77, 0, 0);
        hk_tape_label(&b, "FRAME", W * 0.42f, H * 0.38f, 11 * u, u, 41, 0, 0);
        hk_tape_label(&b, "BACK", W * 0.40f, H * 0.52f, 9 * u, u, 43, -0.02f, 0);
        hk_tape_label(&b, "START", W * 0.52f, H * 0.52f, 9 * u, u, 45, 0.02f, 0);
    } else if (!strcmp(scene, "specimen")) {
        b.cap = 8 * HK_MAX_VERTS;
        backdrop(1);
        hk_draw_specimen(&b, (float)W, (float)H);
    } else if (!strncmp(scene, "refined", 7)) {
        /* refined, refined-boost, refined-race, refined-wired: the same
         * scenes in the Refined style. */
        const char *base = scene[7] == '-' ? scene + 8 : "play";
        backdrop(!strcmp(base, "race"));
        state_for(&s, base);
        hk_draw_refined(&b, &s, (float)W, (float)H);
    } else if (!strncmp(scene, "deck", 4)) {
        const char *base = scene[4] == '-' ? scene + 5 : "play";
        backdrop(!strcmp(base, "race"));
        state_for(&s, base);
        /* HUD_MOCKUP_TAPE: a song name on the tape in place of the rider */
        if (getenv("HUD_MOCKUP_TAPE"))
            snprintf(s.tape, sizeof s.tape, "%s", getenv("HUD_MOCKUP_TAPE"));
        hk_draw_deck(&b, &s, (float)W, (float)H);
    } else {
        backdrop(!strcmp(scene, "race"));
        state_for(&s, scene);
        hk_draw(&b, &s, (float)W, (float)H);
    }
    for (i = 0; i + 2 < b.n; i += 3)
        raster(&b.v[i]);
    fprintf(stderr, "%d triangles, %d dropped\n", b.n / 3, b.dropped);

    write_ppm(argv[1]);
    free(img);
    return 0;
}
