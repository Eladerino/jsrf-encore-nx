/* The song steps of port/recomp_manual.c, cut out as they stand, with a
 * stand-in for the game's sound manager: PlayBGM as the decompiled source has
 * it (no check of its own, the file opened inside the call), the kernel's
 * custom track and DJ mix redirects, and the frame's own watch. What a Down
 * plays is told by the file the stream was given. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "custom_handback.h"
#include "cutscene_music.h"

static int fails;
#define CHECK(x) do { if (!(x)) { fails++; printf("line %d: %s (heard \"%s\", %d plays)\n", __LINE__, #x, heard, plays); } } while (0)

static uint8_t mem[0x3000];
static uintptr_t g_xbox_mem_offset;
static uint32_t g_esp;
#define FLOW 0x1000u
#define SM   0x2000u
#define W(a) (*(uint32_t *)(mem + (a)))
static int xbox_guest_span(uint32_t a, uint32_t n) { return a && a + n <= sizeof mem; }
static int xbox_guest_readable(uint32_t a, uint32_t n) { return xbox_guest_span(a, n); }
static uint32_t GetCurrentThreadId(void) { return 1; }

static int mix, armed, plays, on_custom;
static char arm[640], heard[64], carrier[640];
static uint32_t replaced;                               /* one id at a time is enough here */
void xbox_custom_track_arm(const char *p) { snprintf(arm, sizeof arm, "%s", p); armed = 1; }
void xbox_custom_track_disarm(void) { armed = 0; }
static int mapped; static char map[640];                /* the standing map (kernel_file.c): the arm answers first */
void xbox_custom_track_map(const char *p) { snprintf(map, sizeof map, "%s", p); mapped = 1; }
void xbox_custom_track_unmap(void) { mapped = 0; }
int  xbox_custom_track_mapped(void) { return mapped; }
int  xbox_music_mix_override(void) { return mix; }
void xbox_music_mix_select(int s) { mix = s; }
void xbox_now_playing_notify_id(uint32_t id) { (void)id; }
void xbox_now_playing_notify_custom(const char *p) { (void)p; }
void xbox_custom_track_label(const char *p, char *a, size_t an, char *t, size_t tn) { (void)p; if (an) a[0] = 0; if (tn) t[0] = 0; }
static int scene;
int  xbox_cutscene_live(void) { return scene; }
int  xbox_now_playing_id_replaced(uint32_t id) { return id == replaced || (id == 0x3C && on_custom); }
int  xbox_custom_track_on_carrier(char *o, size_t n) { if (on_custom) snprintf(o, n, "%s", carrier); return on_custom; }

static uint32_t guest_call_cdecl(void (*fn)(void), uint32_t ra, int n, const uint32_t *a);
#include "requests.inc"
#include "district.inc"
#include "steps.inc"
#include "entry.inc"

void sub_00116F50(void) { }
static uint32_t guest_call_cdecl(void (*fn)(void), uint32_t ra, int n, const uint32_t *a)
{
    const uint32_t next = W(SM + 0x78) ^ 1, id = a[0];
    const int own = district_mix_for_id(id);
    (void)fn; (void)n;
    if (ra != 0x00116F50u || a[1] || a[2] != 1) fails++;
    plays++;
    if (mix > 0 && own >= 0) { snprintf(heard, sizeof heard, "mix %d", mix); replaced = mix == own ? 0xFFFFFFFFu : id; if (id == 0x3C) on_custom = 0; }
    else if (armed && id == 0x3C) { armed = 0; on_custom = 1; snprintf(carrier, sizeof carrier, "%s", arm); snprintf(heard, sizeof heard, "%s", strrchr(arm, '/') + 1); }
    else if (mapped && id == 0x3C) { on_custom = 1; snprintf(carrier, sizeof carrier, "%s", map); snprintf(heard, sizeof heard, "%s", strrchr(map, '/') + 1); }
    else { snprintf(heard, sizeof heard, "%u", id); if (id == replaced) replaced = 0xFFFFFFFFu; if (id == 0x3C) on_custom = 0; }
    W(SM + 0x78) = next; W(SM + 0x7C + 4 * next) = 1; W(SM + 0x9C) = id;
    return 1;
}

static double now;
static uint32_t last;
static int guarding;                                    /* the entry guard runs in its own part below: the rest has no ADX handles for it to read */
static void frame(int n)
{
    while (n-- > 0) {
        const uint32_t flow = FLOW;
        const double map_state_at = 0;
        now += 1 / 60.;
#include "order.inc"
        music_district_step(flow, map_state_at, now);
        music_handback_step(flow, map_state_at, now);
        if (guarding) music_entry_guard_step(flow, map_state_at, now);
        if (W(SM + 0x9C) != last) { last = W(SM + 0x9C); if (last != 0xFFFFFFFFu) bgm_now_publish(last); }
    }
}
static void game(uint32_t id) { const uint32_t a[3] = { id, 0, 1 }; guest_call_cdecl(sub_00116F50, 0x00116F50u, 3, a); plays--; }     /* its own start of a song */
static void area(uint32_t mission, uint32_t id) { W(FLOW + 0x58) = mission; game(id); frame(30); plays = 0; heard[0] = 0; }
static int is(const char *s) { const int r = !strcmp(heard, s) && plays == 1; if (r) { plays = 0; heard[0] = 0; } return r; }
static void again(void) { recomp_music_restart_request(); frame(2); }
static void before(void) { recomp_music_back_request(); frame(2); }
static void pick(uint32_t id, int with) { recomp_music_track_request(id); mix = with; frame(5); }      /* as the menu's track_set */
static void custom(const char *leaf) { recomp_custom_track_request(leaf); mix = 0; frame(5); }
static void adx(const char *leaf)
{
    static const unsigned char h[80] = { 0x80, 0, 0, 0, 3, 0, 4, 2, 0, 0, 0xBB, 0x80, 0, 1, 0, 0, 0, 0, 4 };
    char p[400]; FILE *f;
    snprintf(p, sizeof p, "%s/%s", getenv("JSRF_CUSTOM_TRACKS"), leaf);
    f = fopen(p, "wb"); if (!f || fwrite(h, 1, sizeof h, f) != sizeof h) exit(3);
    fclose(f);
}
static void fresh(void)
{
    memset(mem, 0, sizeof mem); g_xbox_mem_offset = (uintptr_t)mem;
    W(FLOW + 0x5C) = 15; W(SM + 0x9C) = W(SM + 0x18) = 0xFFFFFFFFu; last = replaced = 0xFFFFFFFFu; s_bgm_sndmgr = SM;
    s_music_back.n = 0; s_music_back.next.id = MUSIC_BACK_NONE; s_music_back_request = 0; s_handback.active = 0; s_menu_custom_state = 0;
    mix = armed = mapped = on_custom = plays = 0; now += 100; heard[0] = 0;
}

int main(void)
{
    char gone[400];
    adx("one.adx"); adx("two.adx"); adx("gone.adx");
    /* an area's own set, with nothing before it: both Downs start it again */
    fresh(); again(); CHECK(!plays); before(); CHECK(!plays);
    area(0x10000, 0x3C); again(); CHECK(is("60")); before(); CHECK(is("60")); before(); CHECK(is("60"));
    /* picks, and back through them to the area's own */
    pick(0x26, 0); CHECK(is("38")); pick(0x21, 0); CHECK(is("33")); again(); CHECK(is("33")); again(); CHECK(is("33"));
    before(); CHECK(is("38")); again(); CHECK(is("38")); before(); CHECK(is("60")); before(); CHECK(is("60"));
    /* the game changes the song itself: that one counts too */
    game(0x24); frame(5); heard[0] = 0; again(); CHECK(is("36")); before(); CHECK(is("60"));
    /* a DJ mix in the area's place: from its start, and back to it after a song, with the row left as the player has it */
    fresh(); mix = 5; area(0x10000, 0x3C); again(); CHECK(is("mix 5") && mix == 5);
    pick(0x26, 0); CHECK(is("38") && !mix); again(); CHECK(is("38")); before(); CHECK(is("mix 5") && !mix);
    mix = 9; frame(5); again(); CHECK(is("mix 5") && mix == 9);         /* the row moved on: that is for the next stream */
    /* the player's own tracks, one after another under the one id */
    fresh(); area(0x10000, 0x3C); custom("one.adx"); CHECK(is("one.adx")); again(); CHECK(is("one.adx"));
    custom("two.adx"); CHECK(is("two.adx")); again(); CHECK(is("two.adx")); before(); CHECK(is("one.adx")); before(); CHECK(is("60"));
    before(); CHECK(is("60") && !on_custom);
    /* one that ended gives the area its music back, a restarted one too, and going back drops that */
    custom("one.adx"); CHECK(is("one.adx")); again(); CHECK(is("one.adx") && s_handback.active && s_handback.resume_id == 0x3C);
    pick(0x26, 0); CHECK(is("38")); before(); CHECK(is("one.adx") && s_handback.active); before(); CHECK(is("60") && !s_handback.active);
    /* a file gone since is passed over */
    fresh(); area(0x10000, 0x3C); custom("gone.adx"); CHECK(is("gone.adx")); pick(0x26, 0); CHECK(is("38"));
    snprintf(gone, sizeof gone, "%s/gone.adx", getenv("JSRF_CUSTOM_TRACKS")); unlink(gone);
    before(); CHECK(is("60"));
    /* a soundtrack of the area's own: it starts over, and what came before it is the song before, not the set heard for an instant */
    fresh(); area(0x10000, 0x3C); pick(0x26, 0); CHECK(is("38"));
    recomp_district_music_set(0x20000, DISTRICT_KIND_TRACK, 0x2A, NULL);
    recomp_district_music_set(0x30000, DISTRICT_KIND_CUSTOM, 0, "two.adx");
    W(FLOW + 0x58) = 0x20000; game(0x3E); frame(90); CHECK(is("42")); again(); CHECK(is("42")); before(); CHECK(is("38"));
    frame(300); CHECK(!plays);                                          /* and the area does not take it back */
    W(FLOW + 0x58) = 0x30000; game(0x40); frame(90); CHECK(is("two.adx")); again(); CHECK(is("two.adx")); before(); CHECK(is("38"));
    /* the DJ talks, or play is over: nothing, and nothing kept for later */
    fresh(); area(0x10000, 0x3C); game(0x14); frame(5); again(); CHECK(!plays); game(0x3C); frame(5); CHECK(!plays);
    W(FLOW + 0x5C) = 93; again(); W(FLOW + 0x5C) = 15; frame(90); CHECK(!plays);
    W(FLOW + 0x58) = 0x5A; again(); W(FLOW + 0x58) = 0x10000; frame(90); CHECK(!plays);
    /* Up and Down in one frame: the new one comes on, then from its start */
    recomp_music_track_request(0x26); recomp_music_restart_request(); frame(1); CHECK(is("38")); frame(2); CHECK(is("38"));
    /* the picks: the one playing is let be; TITLE, and SET 01A over a track of the player's own, are not */
    pick(0x26, 0); CHECK(!plays); pick(0x3A, 0); CHECK(is("58")); pick(0, 0); CHECK(is("0"));
    custom("one.adx"); CHECK(is("one.adx")); pick(0x3C, 1); CHECK(is("mix 1") && !on_custom);
    /* the entry guard: a custom was playing when the area changed */
    guarding = 1;
    recomp_district_music_set(0x20000, DISTRICT_KIND_NONE, 0, NULL);
    recomp_district_music_set(0x30000, DISTRICT_KIND_NONE, 0, NULL);
#define ADX0 0x2800u
#define ADX1 0x2810u
#define ENTER(to, id) do { fresh(); W(SM + 0x68) = ADX0; W(SM + 0x6C) = ADX1; mem[ADX0 + 1] = mem[ADX1 + 1] = 3; \
        area(0x10000, 0x1E); custom("one.adx"); CHECK(is("one.adx")); frame(60); \
        W(FLOW + 0x58) = (to); game(id); plays = 0; heard[0] = 0; } while (0)
#define SILENT() (mem[ADX0 + 1] = mem[ADX1 + 1] = 0)
    ENTER(0x20000, 0x3E); frame(400); CHECK(!plays);                    /* it sounds: nothing to do */
    ENTER(0x20000, 0x3E); SILENT(); frame(100); CHECK(!plays); frame(200); CHECK(is("62")); frame(400); CHECK(!plays);   /* stranded: once, and not at once */
    ENTER(0x20000, 0x3C); SILENT(); frame(300); CHECK(is("60") && !on_custom);  /* SET 01A is the area's own: that, not the custom, and not silence */
    ENTER(0x20000, 0x3E); SILENT(); scene = 1; frame(600); CHECK(!plays); scene = 0; frame(100); CHECK(!plays); frame(200); CHECK(is("62"));   /* not over a cutscene */
    ENTER(0x20000, 0x3E); SILENT(); frame(5); W(SM + 0x9C) = 0x24; frame(300); CHECK(!plays);   /* something newer was asked for */
    ENTER(0x20000, 0x3E); SILENT(); W(FLOW + 0x5C) = 14; frame(300); recomp_music_track_request(0x26); W(FLOW + 0x5C) = 15; frame(300);
    CHECK(is("38"));                                                    /* a pick made during the load is let be */
    ENTER(0x20000, 0x3E); SILENT(); W(FLOW + 0x5C) = 14; frame(300); recomp_custom_track_request("two.adx"); W(FLOW + 0x5C) = 15; frame(300);
    CHECK(is("two.adx"));
    /* from one area with a song of its own to the next: a custom over a custom, and the guard leaves it alone */
    recomp_district_music_set(0x20000, DISTRICT_KIND_CUSTOM, 0, "one.adx");
    recomp_district_music_set(0x30000, DISTRICT_KIND_CUSTOM, 0, "two.adx");
    fresh(); W(SM + 0x68) = ADX0; W(SM + 0x6C) = ADX1; mem[ADX0 + 1] = mem[ADX1 + 1] = 3;
    W(FLOW + 0x58) = 0x10000; game(0x1E); frame(5); W(FLOW + 0x58) = 0x20000; game(0x3E); plays = 0; frame(90); CHECK(is("one.adx")); frame(300); CHECK(!plays);
    W(FLOW + 0x58) = 0x30000; W(FLOW + 0x5C) = 14; game(0x40); plays = 0; SILENT(); frame(300); W(FLOW + 0x5C) = 15; frame(300);
    CHECK(is("two.adx"));
    printf("music_back, the steps: %s\n", fails ? "FAILED" : "pass");
    return fails != 0;
}
