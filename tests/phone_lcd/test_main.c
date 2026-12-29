/* Draws the approved screens with the phone's own code and writes them raw,
 * one after another, for run.py to compare; then feeds the drawing odd text. */
#include "dk_phone_lcd.h"
#include <stdio.h>
#include <string.h>
#include "../phone_map/stage.h"

static PhLcd s;
static void put(FILE *f) { fwrite(s.px, 1, sizeof s.px, f); }

/* A design of our own in the game's layout: a moon in an outline, on nothing. Its size. */
static size_t made_up(uint8_t *b, int size)
{
    static const int wide[PH_SIZES] = { 128, 128, 384, 512, 1024 };
    const size_t n = ph_tag_bytes(size);
    const int w = wide[size], h = (int)n / w, r = h * 2 / 5, cx = w / 2, cy = h / 2;
    int bx, by, i;
    for (by = 0; by < h; by += 4) for (bx = 0; bx < w; bx += 4, b += 16) {
        const unsigned c0 = size & 1 ? 0x2FEAu : 0xFEA7u, c1 = 0x18C5u;      /* green or yellow, and ink */
        memset(b, 0, 16);
        b[8] = (uint8_t)c0; b[9] = (uint8_t)(c0 >> 8); b[10] = (uint8_t)c1; b[11] = (uint8_t)(c1 >> 8);
        for (i = 0; i < 16; i++) {
            const int x = bx + i % 4 - cx, y = by + i / 4 - cy, d = x * x + y * y, u = x - r / 2, v = y + r / 4;
            if (d > r * r) continue;
            b[i / 2] |= (uint8_t)(i & 1 ? 0xF0 : 0x0F);
            if (d > r * r * 4 / 5 || u * u + v * v < r * r * 3 / 5) b[12 + i / 4] |= (uint8_t)(1 << (i % 4 * 2));
        }
    }
    return n;
}

int main(int argc, char **argv)
{
    static const char *const sub[6] = { "Shibuya Terminal", "Fly Like a Butterfly", "5 sizes set", "Swap skaters", "Tape deck", "Sound, phone" };
    const char *track = "FLY LIKE A BUTTERFLY";
    FILE *f = argc > 1 ? fopen(argv[1], "wb") : NULL;
    PhOuter o;
    int i;
    if (!f) return 2;
    {
        PhStandby a = { .clock = "21:47", .dow = "THU", .day = "24", .area = "SHIBUYA TERMINAL",
                        .goal = "Collect 10 Spray Cans!", .track = track, .reel = 1.3f, .prog = .35f, .scroll = 7 };
        ph_lcd_standby(&s, &a); put(f);
        a.keys.right = 1; ph_lcd_standby(&s, &a); put(f);
        a.keys.right = 0; a.tags = "5/16"; ph_lcd_standby(&s, &a); put(f);   /* the area's spots, at the right of its row */
    }
    ph_lcd_bars(&s); put(f);
    ph_lcd_flash(&s); put(f);
    ph_lcd_dark(&s); put(f);
    for (i = 0; i < 6; i++) {
        PhMenu a = { .clock = "21:47", .sel = i, .tick = 3 + i * 7, .grow = 1 };
        memcpy(a.sub, sub, sizeof sub);
        ph_lcd_menu(&s, &a); put(f);
    }
    {
        PhMenu a = { .clock = "21:47", .sel = 1, .tick = 3, .grow = .35 };
        memcpy(a.sub, sub, sizeof sub);
        ph_lcd_menu(&s, &a); put(f);
        a.grow = .8; ph_lcd_menu(&s, &a); put(f);
        a.grow = 1; a.flash = 1; a.keys.right = 1; ph_lcd_menu(&s, &a); put(f);
    }
    {
        PhList a = { .title = "MUSIC", .clock = "21:47", .right = "PLAY", .rows = 6, .sel = 0, .grow = 1, .tape = 1,
                     .row = { "NEXT TRACK", "RANDOM TRACK", "SHUFFLE", "PLAY A TRACK", "CUSTOM TRACKS", "DISTRICTS" },
                     .val = { "", "", "BOTH", ">", ">", ">" }, .track = track, .reel = .4f, .prog = .35f, .scroll = 10 };
        ph_lcd_list(&s, &a); put(f);
        a.sel = 4; a.right = "OPEN"; a.keys.left = 1; ph_lcd_list(&s, &a); put(f);
    }
    {
        PhList a = { .title = "SETUP", .clock = "21:47", .right = "CHANGE", .rows = 6, .sel = 3, .grow = 1,
                     .row = { "VOLUME", "MUTE", "MENU MUSIC", "KEY SOUNDS", "OPACITY", "FULL MENU" },
                     .val = { "80", "OFF", "ON", "ON", "100", ">" }, .foot = { "Encore 0.2.33" }, .feet = 1 };
        ph_lcd_list(&s, &a); put(f);
    }
    {
        PhLcd a, b;
        PhMenu m = { .clock = "21:47", .sel = 1, .tick = 0, .grow = 1 };
        PhList l = { .title = "MUSIC", .clock = "21:47", .right = "PLAY", .rows = 6, .sel = 0, .grow = 1, .tape = 1,
                     .row = { "NEXT TRACK", "RANDOM TRACK", "SHUFFLE", "PLAY A TRACK", "CUSTOM TRACKS", "DISTRICTS" },
                     .val = { "", "", "BOTH", ">", ">", ">" }, .track = track, .prog = .35 };
        memcpy(m.sub, sub, sizeof sub);
        ph_lcd_menu(&a, &m); ph_lcd_list(&b, &l);
        for (i = 0; i < 4; i++) { ph_lcd_push(&s, &a, &b, i, 0); put(f); }
        for (i = 0; i < 4; i++) { ph_lcd_push(&s, &b, &a, i, 1); put(f); }
    }
    {   /* GRAFFITI with made-up designs: the sizes, then one size's, its own begun and not, being read, and one set */
        static uint8_t dxt[1024 * 256];
        PhTag *tag[PH_SIZES];
        PhSizes z = { .clock = "21:47", .right = "DESIGNS", .sel = 2, .grow = 1, .size = { "SS", "S", "M", "L", "XL" },
                      .name = { "No. 4", "No. 12", "No. 26", "MINE", "No. 21" } };
        PhDesigns l = { .title = "SIZE M", .clock = "21:47", .count = "29 of 34", .right = "SET", .rows = 5, .sel = 3, .now = 0, .mine = 3, .grow = 1,
                        .more_up = 1, .more_down = 1, .row = { "No. 26", "No. 27", "No. 28", "GRAFFITI042", "GRAFFITI043" } };
        for (i = 0; i < PH_SIZES; i++) { size_t n = made_up(dxt, i); z.tag[i] = tag[i] = ph_tag_make(dxt, n, i); if (!tag[i]) return 5; }
        ph_lcd_sizes(&s, &z); put(f);
        l.tag = tag[2]; ph_lcd_designs(&s, &l); put(f);
        l.mine = -1; l.sel = 1; l.more_up = 0; l.tag = NULL; l.none = "Loading"; l.right = ""; ph_lcd_designs(&s, &l); put(f);
        z.say = "Save and reload to see it"; z.name[2] = "MINE"; z.tag[4] = NULL; z.keys.right = 1; ph_lcd_sizes(&s, &z); put(f);
        for (i = 0; i < PH_SIZES; i++) { l.tag = tag[i]; l.flash = i & 1; l.sel = i; l.mine = i; ph_lcd_designs(&s, &l); }
        for (i = 0; i < PH_SIZES; i++) ph_tag_free(tag[i]);
    }
    {   /* The map, of a made-up area: the page both ways and unread, then the home screen */
        static const PhMapCam cam = { { 0, 0, -18.4f }, { -1.22f, -.8f, 12.461f }, { -68.714f, 0, 0 } };
        static PhMarks k;
        Buf dat, bin;
        PhMap *map;
        PhMapPage a = { .clock = "21:47", .area = "SHIBUYA TERMINAL", .right = "CLOSER", .marks = &k };
        PhStandby h = { .clock = "21:47", .dow = "THU", .day = "24", .area = "SHIBUYA TERMINAL", .goal = "Collect 10 Spray Cans!",
                        .track = track, .print = 1, .marks = &k };
        PhList l = { .title = "SKATER", .clock = "21:47", .right = "CHANGE", .rows = 8, .sel = 2, .grow = 1, .feet = 1, .more_down = 1,
                     .foot = { "The area starts again." }, .row = { "Beat", "Gum", "Corn", "Combo", "Rhyth", "Yoyo", "Garam", "Jazz" }, .val = { "NOW" } };
        stage(&dat, &bin);
        map = ph_map_make(dat.p, dat.n, bin.p, bin.n, 2, &cam, NULL);
        free(dat.p); free(bin.p);
        if (!map) return 4;
        k.here = 1; k.you[0] = -300; k.you[2] = 200; k.yaw = 2.6f;
        for (i = 0; i < 20; i++) { k.spot[i][0] = (float)(i % 5) * 350 - 900; k.spot[i][2] = (float)(i / 5) * 300 - 400; }
        k.spots = 20; k.souls = 2; k.soul[0][0] = 500; k.soul[1][0] = -800; k.soul[1][2] = 600;
        k.names = 3; k.name[0] = 2; k.name[1] = 10; k.name[2] = 22;
        k.name_at[0][0] = -250; k.name_at[0][2] = 520; k.name_at[1][0] = -560; k.name_at[1][2] = -90; k.name_at[2][0] = 40; k.name_at[2][2] = -200;
        ph_lcd_map(&s, &a); put(f);
        a.map = map; ph_lcd_map(&s, &a); put(f);
        a.close = 1; a.right = "WHOLE"; ph_lcd_map(&s, &a); put(f);
        ph_lcd_standby(&s, &h); put(f);
        h.map = map; ph_lcd_standby(&s, &h); put(f);
        h.goal = ""; ph_lcd_standby(&s, &h); put(f);
        h.goal = "Collect 10 Spray Cans!"; h.hint = 1; ph_lcd_standby(&s, &h); put(f);
        h.zoom = -1; h.down = 1; h.dim = 2; ph_lcd_standby(&s, &h); put(f);
        h.zoom = 1; h.down = 0; h.up = 1; h.dim = 1; ph_lcd_standby(&s, &h); put(f);
        h.print = 0; h.hint = 2; h.dim = 0; h.up = 0; ph_lcd_standby(&s, &h); put(f);
        h.down = 1; ph_lcd_standby(&s, &h); put(f);
        h.print = 1; h.hint = 1; h.goal = "";
        ph_lcd_list(&s, &l); put(f);
        /* marks from nowhere */
        for (i = 0; i < 96; i++) { k.spot[i][0] = (float)i * 1e4f - 5e5f; k.spot[i][1] = (float)(i % 7) * 1e5f; k.spot[i][2] = 9e5f - (float)i * 2e4f; }
        k.names = PH_MAP_NAMES; for (i = 0; i < k.names; i++) { k.name[i] = i * 3 - 5; k.name_at[i][0] = (i & 1 ? 1e6f : -1e6f) / (float)(1 << i); }
        k.spots = 96; k.souls = 32; k.you[1] = 9e5f;
        ph_lcd_map(&s, &a); a.close = 0; ph_lcd_map(&s, &a); ph_lcd_standby(&s, &h);
        ph_map_free(map);
    }
    {   /* the watch: up for a new song, a long name and a short one, and on PLACE's page beside the phone */
        PhPlacePage a = { .clock = "21:47", .at = .2f };
        ph_lcd_peek(&s, "21:47", track, 0); put(f);
        ph_lcd_peek(&s, "21:47", track, 90); put(f);
        ph_lcd_peek(&s, "9:05", "SIDE B", 90); put(f);
        ph_lcd_place(&s, &a); put(f);
        a.shell = 1; ph_lcd_place(&s, &a); put(f);
        a.shell = 2; ph_lcd_place(&s, &a); put(f);
        for (i = 0; i < 500; i++) ph_lcd_peek(&s, "21:47", i & 1 ? "" : "A NAME THAT GOES ON AND ON AND ON WELL PAST THE EDGE OF THE SCREEN AND THEN SOME", i * 7);
    }
    ph_lcd_outer(&o, "21:47", track, 0, 0); fwrite(o.px, 1, sizeof o.px, f);
    ph_lcd_outer(&o, "21:47", track, 37, 1); fwrite(o.px, 1, sizeof o.px, f);
    ph_lcd_outer(&o, "21:48", "FUTURE", 0, 0); fwrite(o.px, 1, sizeof o.px, f);
    fclose(f);

    /* Names from files can hold anything. */
    {
        static const char *const odd[] = { "", " ", "\xC3", "\xE3\x83", "\xFF\xFE\x80", "Beyonc\xC3\xA9 \xE2\x80\x93 D\xC3\xA9j\xC3\xA0 Vu",
            "\xE3\x82\xB8\xE3\x82\xA7\xE3\x83\x83\xE3\x83\x88", "%s%n%d", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW" };
        char a[64], b[64];
        for (i = 0; i < (int)(sizeof odd / sizeof odd[0]); i++) {
            int k;
            ph_text(a, sizeof a, odd[i], 0);
            ph_text(b, sizeof b, odd[i], 1);
            for (k = 0; k < 400; k += 7) {
                PhStandby q = { .clock = "9:05", .dow = "SAT", .day = "1", .area = b, .goal = a, .track = b, .scroll = k * 3, .frames = k * 5 };
                ph_lcd_standby(&s, &q);
                PhList l = { .title = "TRACKS", .clock = "9:05", .rows = PH_ROWS, .sel = 8, .grow = 1, .frames = k, .more_up = 1, .more_down = 1 };
                int r;
                for (r = 0; r < PH_ROWS; r++) { l.row[r] = a; l.val[r] = r & 1 ? "ON" : ""; }
                ph_lcd_list(&s, &l);
                ph_lcd_outer(&o, "9:05", b, k * 3, 1);
                {
                    PhSizes z = { .clock = "9:05", .right = "", .say = k & 1 ? a : "", .sel = 4, .grow = 1, .size = { "SS", "S", "M", "L", "XL" },
                                  .name = { a, a, a, a, a } };
                    PhDesigns q = { .title = "SIZE XL", .clock = "9:05", .count = "303 of 308", .right = "", .say = k & 1 ? a : "", .rows = 5, .sel = 4, .now = 4,
                                    .mine = k % 5, .grow = 1, .frames = k, .none = a, .row = { a, a, a, a, a } };
                    ph_lcd_sizes(&s, &z);
                    ph_lcd_designs(&s, &q);
                }
            }
        }
        ph_text(a, sizeof a, odd[5], 0);
        ph_text(b, sizeof b, odd[5], 1);
        printf("text: %s | %s\n", a, b);
        if (strcmp(a, "Beyonce - Deja Vu") || strcmp(b, "BEYONCE - DEJA VU")) return 3;
    }
    return 0;
}
