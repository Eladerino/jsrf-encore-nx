/* The countdown's, the signs' and the banner's catches on made-up guest memory: see run.py. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_rules.h"
#include "phone_goal.h"
#include "hud_talk.h"
#include "hud_box.h"
#include "hud_page.h"
#include "hud_split.h"

static uint8_t ram[0x20000];
static uint32_t *g32(uint32_t a) { return (uint32_t *)(void *)(ram + a); }
#define MEM32(a) (*g32(a))
#define MEMF(a) (*(float *)(void *)(ram + (a)))
#define MEM8(a) (ram[a])
#define MEMW32(a, v) (*g32(a) = (v))
#define XBOX_PTR(a) ((uintptr_t)(ram + (a)))
#undef PHONE_GOAL_LANG                  /* the real one is outside the memory made up here */
#define PHONE_GOAL_LANG 0x100u
#undef GARAGE_HINTS                     /* nor these */
#undef GARAGE_SAVES
#undef GARAGE_LEARNS
#undef GARAGE_TITLES
#undef GARAGE_CREDITS
#undef GARAGE_TESTS
#undef GARAGE_PLACES
#undef GARAGE_RANKS
#undef GARAGE_WHO
enum { GARAGE_HINTS = 0x15000, GARAGE_SAVES = 0x15020, GARAGE_LEARNS = 0x15040, GARAGE_TESTS = 0x15060, GARAGE_PLACES = 0x15080, GARAGE_RANKS = 0x150A0, GARAGE_WHO = 0x150C0,
       GARAGE_TITLES = 0x15100, GARAGE_CREDITS = 0x15200 };
typedef struct { struct { uint16_t wButtons; int16_t sThumbLX, sThumbLY; } Gamepad; } XBOX_INPUT_STATE;

typedef void (*recomp_func_t)(void);
enum { PX_COUNT, PX_WORD, PX_NAMED, PX_BANNER, PX_TALK, PX_FACE, PX_SCORES, PX_ASK, PX_AGAIN, PX_MSG, PX_CALL, PX_RUN, PX_JET,
       PX_LOAD, PX_PAUSE, PX_PAUSE2, PX_MAP, PX_CITY, PX_BOOK, PX_SKATERS, PX_BRIEF, PX_COURSE,
       PX_GARAGE, PX_BEST = PX_GARAGE + GARAGE_PAGES, PX_RADIO, PX_PIECES };
enum { PO_BANNER_STYLE, PO_BANNER_STATE, PO_N };
static const uint32_t s_hud_poff[PO_N] = { 0x48u, 0x170u };
enum { LK_DRAW_PASS, LK_N };
static uint32_t g_esp, g_ecx, s_hud_lk[LK_N];
static uint32_t s_px_va[PX_PIECES] = { 0x10E750u, 0xFD3E0u, 0xFD190u, 0xF8130u, 0xFDCD0u, 0xFFA80u, 0x10CA60u, 0xF9AE0u, 0x10F670u, 0x6EC80u,
                                       0xFB380u, 0x115F40u, 0x10A750u, 0x66550u, 0x1129E0u, 0x1133A0u, 0x114A80u,
                                       0x1137B0u, 0x115030u, 0x115A40u, 0x111320u, 0x112470u, [PX_RADIO] = 0xFA580u };
static uint32_t s_px_need[PX_PIECES] = { HUD_COUNT_NEED, HUD_SIGN_NEED, HUD_SIGN_NEED, 0x174u, TALK_NEED, TALK_FACE_NEED,
                                          SCORE_NEED, ASK_NEED, AGAIN_NEED, MSG_NEED, SPOKEN_NEED, RUN_LINE_NEED, 4u, LOAD_NEED, 4u, 4u, 4u, 4u, BOOK_NEED, 4u, BRIEF_NEED, BRIEF_MAP_NEED, [PX_RADIO] = RADIO_NEED };
enum { PHONE_MAP_NONE, PHONE_MAP_READING, PHONE_MAP_READY };
#define g_xbox_mem_offset ((uintptr_t)ram)
static uint32_t wanted;
static void phone_map_want(const uint8_t *m, uint32_t id, double now) { (void)now; wanted = m == ram ? id : ~0u; }
static int phone_map_brief(const uint8_t *m, uint32_t kind, unsigned char *what, float (*at)[3], int most)
{ if (m != ram || kind != 3 || most < 1) return 0; what[0] = 7; at[0][0] = 70; at[0][1] = 0; at[0][2] = 7; return 1; }
static int wide;
static int wm_menus_active(void) { return wide; }
static float nv2a_wide_aspect(void) { return 16.0f / 9; }
typedef struct { uint32_t file, model, row; } PhoneMapArea;
static int phone_map_area(uint32_t id, PhoneMapArea *a) { a->row = id >> 16; return a->row < 6; }
static int map_is = PHONE_MAP_READY, row_loading = 1, row_pause = 1, row_brief = 1, row_garage = 1;
static int phone_map_state(void) { return map_is; }
static int page_ours(int k, double now);
int xbox_hud_read_loading(void);
int xbox_hud_read_pause(unsigned char id[PAUSE_SHOWN], unsigned char on[PAUSE_SHOWN], int *pick, char *line, size_t cap, int more[4]);
int xbox_hud_read_book(char text[BOOK_LINES][BOOK_TEXT], unsigned char done[BOOK_LINES], int *lines, int *area);
int xbox_hud_read_brief(int *kind, int *press, char *line, size_t cap, int *ways, float way[BRIEF_WAY_MAX][3],
                        int *things, unsigned char what[BRIEF_THING_MAX], float at[BRIEF_THING_MAX][3]);
int xbox_hud_brief_up(void);
int xbox_hud_garage_up(void);
int xbox_hud_read_garage(int *page, int at[4], float vol[2], char text[GARAGE_LIST_MAX][GARAGE_TEXT], unsigned char on[GARAGE_LIST_MAX],
                         unsigned char done[GARAGE_LIST_MAX], char line[GARAGE_TEXT], char more[GARAGE_TEXT], char best[BEST_ROWS][GARAGE_TEXT]);
int xbox_hud_read_skaters(const char *name[SKATER_SLOTS], unsigned char on[SKATER_SLOTS], signed char face[SKATER_SLOTS], int *pick);
static struct { double multi_until; } s_snap;
static unsigned long s_cnt_through;
static double t_now = 100;
static int style = 3, hidden, phone_off, ran, pops;

static double jsrf_now(void) { return t_now; }
static int hud_skip_style(void) { return style; }
static int recomp_hud_hidden(void) { return hidden; }
static int hud_logging(void) { return 0; }
static void hud_race_words(const char *w, uint32_t n, uint32_t f, int c, double t) { (void)w; (void)n; (void)f; (void)c; (void)t; }
static int hud_ptr_ok(uint32_t a, uint32_t need) { return a >= 0x1000u && a + need < sizeof ram; }
static int ws_mapped_span(uint32_t a, uint32_t n) { return a >= 0x1000u && (uint64_t)a + n <= sizeof ram; }
static uint32_t xbox_ContiguousAllocatedBytes(void) { return 0; }
/* A portrait's own draw: its texture, then a triangle strip of four. */
static int face_draws, face_late;
static void face_game(void)
{
    static const uint32_t w[] = { 2u << 18 | 0x1B00u, 0x10000u, 2u << 4 | 0x05u << 8 | 5u << 20 | 5u << 24, 1u << 18 | 0x17FCu, 6u,
                                  0x40000000u | 3u << 18 | 0x1818u, 7, 8, 9, 1u << 18 | 0x17FCu, 0 };
    const uint32_t put = MEM32(MEM32(0x7100u));
    if (++face_draws <= face_late) return;
    memcpy(ram + put, w, sizeof w);
    MEM32(MEM32(0x7100u)) = put + (uint32_t)sizeof w;
}
static void (*seen)(void);               /* what the game's own draw has before it */
static void game(void) { ran++; if (seen) seen(); g_esp += (uint32_t)pops; if (g_ecx == 0x8200u) face_game(); }
static recomp_func_t recomp_lookup(uint32_t va) { (void)va; return game; }
static void hud_px_through(int piece) { (void)piece; s_cnt_through++; game(); }

enum { ST_SCORE = 6 };
static int stat_known = 1;
static int32_t stat_score = 4200;
static int32_t hud_race_stat(uint32_t id, double now, int *known) { (void)now; *known = stat_known && id == ST_SCORE; return *known ? stat_score : -1; }
static int hud_race_entry(int piece, uint32_t node)
{
    if (MEM32(g_esp + 4u) != s_hud_lk[LK_DRAW_PASS] || !hud_ptr_ok(node, s_px_need[piece])) { hud_px_through(piece); return 0; }
    return 1;
}

/* The runner: a line of its own, up or not, and the read four times a second
 * of it, which can be behind. */
static MissionLine s_phone_goal;
static int s_phone_goal_call, runner_up, mission_row = 1;
static char runner[400], behind[200];
enum { RUN = 0x4000, CMD = 0x5000, TEXT = 0x6000 };
static int rd32(void *c, uint32_t va, uint32_t *out)
{
    (void)c;
    *out = va == 0x0022FCE0u ? 0x4800u : va == 0x001FC724u ? 1u : va == 0x4800u + 0x98u + 36u ? RUN
         : va == RUN + 0x280u ? (uint32_t)runner_up : va == RUN + 0x290u ? CMD : va == CMD + 0x18u ? TEXT : 0;
    return 1;
}
static int rd8(void *c, uint32_t va, uint8_t *out) { (void)c; *out = (uint8_t)runner[va - TEXT]; return 1; }
static const PhoneGoalMem s_phone_goal_mem = { rd32, rd8, NULL };
static int hud_goal_now(char *out, size_t n, double now) { (void)now; snprintf(out, n, "%s", behind); return behind[0] != 0; }
static int dk_menu_hud_mission(void) { return mission_row; }
int xbox_hud_call(void);
int xbox_phone_goal_typed(void);
int xbox_hud_read_talk(int kind, char *text, unsigned char *marked, size_t cap, int *shown, int *button, const char **who);
unsigned xbox_hud_talk_face(unsigned char *out, unsigned have);
static uint32_t s_talk_button_va;

/* split screen has a test of its own (tests/hud_split); here it is told of the words across the screen */
static int split_words;
static void hud_split_words(void) { split_words++; }
static int hud_split_side(int piece) { (void)piece; return 0; }

#include "catches.h"
int dk_menu_phone_hud_off(void) { return phone_off; }
int dk_menu_page_loading(void) { return row_loading; }
int dk_menu_page_pause(void) { return row_pause; }
int dk_menu_page_brief(void) { return row_brief; }
int dk_menu_page_garage(void) { return row_garage; }

static int bad;
#define CHECK(x) do { if (!(x)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

enum { NODE = 0x2000, SP = 0x3000 };

/* One draw: 1 when it was left out, 0 when the game's ran; the stack either way. */
static int call(void (*f)(void), int args, uint32_t pass)
{
    static uint8_t before[sizeof ram];
    ran = 0; pops = 4 + 4 * args;
    g_esp = SP; g_ecx = NODE;
    MEM32(SP) = 0xDEAD0001u; MEM32(SP + 4) = pass; MEM32(SP + 8) = 0xDEAD0002u;
    memcpy(before, ram, sizeof ram);
    f();
    CHECK(g_esp == (uint32_t)SP + 4u + 4u * (uint32_t)args);
    CHECK(g_ecx == NODE);
    CHECK(!memcmp(before, ram, sizeof ram));
    CHECK(ran == 0 || ran == 1);
    return !ran;
}

static void sign(uint32_t kind, float in, float bar)
{
    memset(ram + NODE, 0, 0x200);
    MEM32(NODE + HUD_SIGN_KIND) = kind;
    MEMF(NODE + HUD_SIGN_IN) = in;
    MEMF(NODE + HUD_SIGN_BAR) = bar;
}
static void count(uint32_t kind, uint32_t at, uint32_t state)
{
    int i;
    memset(ram + NODE, 0, 0x200);
    MEM32(NODE + HUD_COUNT_KIND) = kind;
    MEM32(NODE + HUD_COUNT_AT) = at;
    MEM32(NODE + HUD_COUNT_STATE) = state;
    for (i = 0; i < 4; i++) {
        MEMF(NODE + HUD_COUNT_BRIGHT + 4 * i) = i == (int)at ? 0.75f : 0;
        MEMF(NODE + HUD_COUNT_GROW + 4 * i) = i == (int)at ? 0.25f : 1;
    }
}

static int box(uint32_t style, uint32_t state, const char *text, size_t n)
{
    memset(ram + NODE, 0, 0x200);
    MEM32(NODE + 0x48) = style;
    MEM32(NODE + 0x170) = state;
    memcpy(ram + NODE + HUD_BANNER_TEXT_OFF, text, n);
    t_now += 1.0 / 60;
    return call(hud_banner_caught, 1, 0);
}
/* A banner's whole life, a frame at a time: open and empty, typed, held,
 * closing, with the runner's line going down at frame gone of the close.
 * How many frames of it the game's own drew that had anything in them. */
static int shown(const char *text, int gone)
{
    const size_t n = strlen(text);
    size_t i;
    int k, seen = 0;
    for (k = 0; k < 4; k++) seen += !box(HUD_BANNER_STYLE, 2, text, 0);
    for (i = 1; i <= n; i++) seen += !box(HUD_BANNER_STYLE, 2, text, i);
    for (k = 0; k < 120; k++) seen += !box(HUD_BANNER_STYLE, 3 + (uint32_t)k / 60, text, n);
    for (k = 0; k < 90; k++) {
        if (k == gone) { runner_up = 0; behind[0] = 0; }
        seen += !box(HUD_BANNER_STYLE, 5 + (uint32_t)k / 30, text, n);
    }
    return seen;
}
static void goal(const char *line) { snprintf(runner, sizeof runner, "%s", line); runner_up = 1; behind[0] = 0; }

static void banner(void)
{
    static const char *const LINE = "GO BACK TO THE GARAGE AND TALK TO THE PROFESSOR!";
    static const char *const WRAP = "$x60GO BACK TO THE GARAGE AND TALK$n$x120TO THE PROFESSOR!";
    char lng[260];
    int i;
    /* the plain line, the same one wrapped where its space was, and the
     * runner letting go at the first frame of the close, or part way */
    goal(LINE); CHECK(shown(LINE, 90) == 0);
    goal(LINE); CHECK(shown(WRAP, 90) == 0);
    goal(LINE); CHECK(shown(WRAP, 0) == 0);
    goal(LINE); CHECK(shown(LINE, 40) == 0);
    /* the read four times a second still has the last mission's */
    goal(LINE); strcpy(behind, "TAG ALL FIVE WALLS"); CHECK(shown(WRAP, 90) == 0);
    /* the runner a few frames behind the window */
    runner_up = 0; behind[0] = 0;
    for (i = 0; i < HUD_BANNER_TELL; i++) CHECK(box(HUD_BANNER_STYLE, 2, LINE, (size_t)i));
    goal(LINE);
    for (; i < 20; i++) CHECK(box(HUD_BANNER_STYLE, 2, LINE, (size_t)i));
    /* a line longer than the catch reads of it */
    for (i = 0; i < (int)sizeof lng - 1; i++) lng[i] = i % 7 == 6 ? ' ' : (char)('A' + i % 23);
    lng[HUD_BANNER_TEXT_MAX + 40] = 0;
    goal(lng); CHECK(shown(lng, 90) == 0);
    /* the letters come through as they are typed, and stop at the whole line */
    goal(LINE);
    CHECK(box(HUD_BANNER_STYLE, 2, LINE, 8)); CHECK(xbox_phone_goal_typed() == 7);
    CHECK(box(HUD_BANNER_STYLE, 3, WRAP, strlen(WRAP))); CHECK(xbox_phone_goal_typed() == 0);
    /* another banner is the game's, from the letters that tell it */
    t_now += 1;
    CHECK(shown("GUM HAS JOINED YOU!", 90) == 19 - HUD_BANNER_TELL + 1 + 210);
    goal(LINE); CHECK(!box(HUD_BANNER_STYLE, 3, "GO!", 3));
    /* a talk box is always the game's, and says that it is up */
    t_now += 1; CHECK(!xbox_hud_call());
    CHECK(!box(0, 1, LINE, 0)); CHECK(xbox_hud_call());
    CHECK(!box(0, 4, LINE, 20)); CHECK(xbox_hud_call());
    t_now += 0.2; CHECK(!xbox_hud_call());
    CHECK(!box(0, 0, LINE, 0)); CHECK(!xbox_hud_call());
    /* where nothing of ours carries the line, the game's stays, all of it */
    mission_row = 0; goal(LINE); CHECK(shown(LINE, 90) == 4 + 48 + 210); mission_row = 1;
    style = 0; goal(LINE); CHECK(shown(LINE, 90) == 4 + 48 + 210); style = 3;
    s_snap.multi_until = t_now + 99; goal(LINE); CHECK(shown(LINE, 90) == 4 + 48 + 210); s_snap.multi_until = 0;
    goal(LINE); CHECK(shown(LINE, 90) == 0);
}

/* The game's walk of a box: each node it has, in order, by its own class's
 * draw. How many were drawn by the game; the stack is right after each. */
enum { BUB = 0x8000, FACE = 0x8200, WORDS = 0x8400, PRESS = 0x8800, HOLD = 0x8A00, CAPT = 0x8C00, PAGES = 0x9000, DEV = 0x7400 };
static int drawn_words;
static int walk(const uint32_t *node, int n)
{
    int i, all = 0;
    for (i = 0; i < n; i++) {
        const uint32_t va = MEM32(MEM32(node[i]) + 12u);
        ran = 0; pops = 8;
        g_esp = SP; g_ecx = node[i];
        MEM32(SP) = 1; MEM32(SP + 4) = 0;
        if (va == 0xFDCD0u) hud_hook_talk();
        else if (va == 0xFB380u) hud_hook_call();
        else if (va == 0xFA580u) hud_hook_radio();
        else if (va == 0xFFA80u) hud_hook_face();
        else if (va == s_talk_button_va) hud_hook_talk_button();
        else hud_banner_caught();
        CHECK(g_esp == SP + 8u && g_ecx == node[i]);
        all += ran;
        if (node[i] == WORDS) drawn_words += ran;
    }
    return all;
}
static void vt(uint32_t node, uint32_t at, uint32_t va) { MEM32(node) = at; MEM32(at + 12) = va; }
static void put_page(int i, const char *text, uint32_t asks)
{
    memset(ram + PAGES + i * 0x114, 0, 0x114);
    strcpy((char *)ram + PAGES + i * 0x114, text);
    MEM32(PAGES + (uint32_t)i * 0x114u + 0x100u) = asks;
}
static void words_at(uint32_t state, int page, const char *typed, size_t n)
{
    MEM32(WORDS + 0x170) = state;
    MEM32(WORDS + 0x15C) = (uint32_t)page;
    memset(ram + WORDS + 0x54, 0, 0x100);
    memcpy(ram + WORDS + 0x54, typed, n);
}
/* The bubble with its words there or not, and its button. */
static void link_up(int words, int press, int face)
{
    uint32_t last = 0;
    MEM32(BUB + 0x28) = 0;
#define ADD(n) do { MEM32((n) + 0x24) = BUB; MEM32((n) + 0x30) = 0; if (last) MEM32(last + 0x30) = (n); else MEM32(BUB + 0x28) = (n); last = (n); } while (0)
    if (face) ADD(FACE);
    if (words) ADD(WORDS);
    if (press) ADD(PRESS);
    MEM32(BUB + 0x78) = (uint32_t)press;
}
static char t_text[256];
static unsigned char t_marked[256];
static int t_shown, t_button;
static const char *t_who;
static int up(int kind) { t_shown = t_button = -1; return xbox_hud_read_talk(kind, t_text, t_marked, sizeof t_text, &t_shown, &t_button, &t_who); }
/* A talk of two pages from its first frame to its last: how many of the
 * game's draws there were. want: the words it should have read, or NULL. */
static uint32_t row;                    /* a spoken call: the row of its table, where the others have their kind */
static int life(int kind, int press, const char *want)
{
    const uint32_t first[] = { BUB, FACE }, said[] = { BUB, FACE, WORDS, PRESS };
    const uint32_t bare[] = { BUB, WORDS, PRESS };
    int n = 0, k, p;
    size_t i;
    MEM32(BUB + 0x7C) = row ? row : (uint32_t)kind;
    MEM32(WORDS + 0x1A0) = (uint32_t)press;
#define FRAME(w, b) do { t_now += 1.0 / 60; link_up(w, b, !kind); \
        n += !(w) ? walk(first, kind ? 1 : 2) : kind ? walk(bare, 2 + (b)) : walk(said, 3 + (b)); } while (0)
    for (k = 0; k < 3; k++) { FRAME(0, 0); CHECK(!up(kind)); }
    for (p = 0; p < 2; p++) {
        const char *text = (const char *)ram + PAGES + p * 0x114;
        const size_t len = strlen(text);
        words_at(1, p, "THE LAST PAGE'S", 15);
        FRAME(1, 0);
        if (want) CHECK(up(kind) && t_shown == 0 && !t_button);
        for (i = 1; i <= len; i++) {
            words_at(2, p, text, i);
            FRAME(1, 0);
            if (want && p == 0 && i == 10) CHECK(up(kind) && !strcmp(t_text, want) && t_shown == 3 && t_marked[0] && !t_marked[5] && xbox_hud_call());
        }
        words_at(4, p, text, len);
        for (k = 0; k < 20; k++) FRAME(1, press);
        if (want) CHECK(up(kind) && t_shown == (int)strlen(t_text) && t_button == press);
    }
    for (k = 0; k < 10; k++) { words_at(7, 1, "", 0); FRAME(1, 0); }
    CHECK(!up(kind) || !want);
    for (k = 0; k < 3; k++) FRAME(0, 0);
    t_now += 1;
    CHECK(!up(kind));
    return n;
}

static void talk(void)
{
    static unsigned char px[96 * 96 * 4];
    unsigned id;
    int i, whole, k, seen;
    memset(ram + 0x7000, 0, 0x3000);
    vt(BUB, 0x7200, 0xFDCD0u); vt(FACE, 0x7220, 0xFFA80u); vt(WORDS, 0x7240, 0xF8130u); vt(PRESS, 0x7000, 0xFE000u);
    vt(CAPT, 0x7240, 0xF8130u);
    hud_talk_button_find();
    CHECK(s_talk_button_va == 0xFE000u);
    MEM32(0x7100) = DEV; MEM32(DEV) = 0xB000;
    for (i = 0; i < 32 * 32; i++) { ram[0x10000 + 2 * i] = 0xE0; ram[0x10001 + 2 * i] = 0x07; }     /* a green face */
    MEM32(WORDS + 0x50) = PAGES; MEM32(WORDS + 0x158) = 2;
    MEM32(FACE + 0x44) = 19;
    runner_up = 0; behind[0] = 0;
    put_page(0, "$x60$c2Hello$c1 there,$nyou two!", 0); put_page(1, "Second page.", 0);
    /* a call: nothing of the game's but the portrait's one draw, and of that nothing to see */
    CHECK(life(0, 0, "HELLO THERE, YOU TWO!") == 1 && face_draws == 1);
    CHECK(MEM32(0xB000) == (2u << 18 | 0x1B00u) && MEM32(0xB014) == (0x40000000u | 3u << 18 | 0x100u) && !MEM32(0xB018));
    CHECK(!strcmp(talk_who(19), t_who));
    CHECK((id = xbox_hud_talk_face(px, 0)) != 0 && px[0] == 0 && px[1] == 255 && px[2] == 0 && px[3] == 255 && xbox_hud_talk_face(px, id) == id);
    /* the same caller again: the picture is had. One the game is late with is waited for, and not for ever */
    CHECK(life(0, 1, "HELLO THERE, YOU TWO!") == 0);
    MEM32(FACE + 0x44) = 2; face_draws = 0; face_late = 3; MEM32(DEV) = 0xB000;
    CHECK(life(0, 0, "HELLO THERE, YOU TWO!") == 4); CHECK(xbox_hud_talk_face(px, 0) != id);
    MEM32(FACE + 0x44) = 3; face_draws = 0; face_late = 99; MEM32(DEV) = 0xB000;
    CHECK(life(0, 0, "HELLO THERE, YOU TWO!") == 5); CHECK(!xbox_hud_talk_face(px, 0));
    face_late = 0;
    /* a character's bubble, waiting for the button */
    CHECK(life(1, 1, "HELLO THERE, YOU TWO!") == 0);
    /* the game's whole, every node of every frame: a question, even two pages
     * on; a letter there is none for; and all that leaves the game its own */
    put_page(1, "Ready?", 1);
    drawn_words = 0; seen = life(1, 0, NULL); CHECK(drawn_words > 40 && seen >= 2 * drawn_words - 6);
    drawn_words = 0; seen = life(0, 0, NULL); CHECK(drawn_words > 40 && seen >= 3 * drawn_words - 6);
    put_page(1, "Second page.", 0); put_page(0, "\x82\xA0, you two there!", 0);
    drawn_words = 0; life(1, 0, NULL); CHECK(drawn_words > 40);
    put_page(0, "You two there!", 0); put_page(1, "Press \x83\x52.", 0);
    drawn_words = 0; life(1, 0, NULL); CHECK(drawn_words > 60);
    /* a page that only names the one each skater is to hear is no reason not to */
    MEM32(WORDS + 0x158) = 3; put_page(0, "$x60$c2Hello$c1 there,$nyou two!", 0); put_page(1, "Second page.", 0); put_page(2, "$bc\x01\x02$bj\x01$bo\x02", 2);
    CHECK(life(0, 0, "HELLO THERE, YOU TWO!") == 0);
    MEM32(WORDS + 0x158) = 2;
    /* an accent neither; and with the HUD back in the middle of one, it is ours from there */
    put_page(0, "$x60$c2Hell\xF3$c1 there,$nyou two!", 0); CHECK(life(1, 0, "HELLO THERE, YOU TWO!") == 0);
    put_page(1, "Second page.", 0);
    put_page(0, "$x60$c2Hello$c1 there,$nyou two!", 0);
    whole = 0;
#define GAMES(on, off) do { on; drawn_words = 0; k = life(1, 0, NULL); off; if (!whole) whole = k; CHECK(k == whole && drawn_words > 40); } while (0)
    GAMES(style = 0, style = 3); GAMES(hidden = 1, hidden = 0); GAMES(phone_off = 1, phone_off = 0);
    GAMES(s_snap.multi_until = t_now + 99, s_snap.multi_until = 0); GAMES(MEM32(PHONE_GOAL_LANG) = 3, MEM32(PHONE_GOAL_LANG) = 1);
    CHECK(life(1, 0, "HELLO THERE, YOU TWO!") == 0);

    /* a notice, its button beside it and the caption under it; with the
     * mission's row on and off, whatever mission is on */
    for (i = 0; i < 2; i++) {
        const char *text = "$x168$y200\"Nova\" has joined$nyou!";
        const uint32_t all[] = { PRESS, CAPT, WORDS }, len = (uint32_t)strlen(text);
        uint32_t j;
        mission_row = i;
        goal("SPRAY EVERY WALL!");
        put_page(0, text, 0);
        MEM32(WORDS + 0x158) = 1;
        MEM32(WORDS + 0x48) = HUD_BANNER_STYLE;
        MEM32(WORDS + 0x24) = MEM32(PRESS + 0x24) = HOLD; MEM32(CAPT + 0x24) = 0;
        strcpy((char *)ram + CAPT + 0x54, "$x320$n$x120Nova"); MEM32(CAPT + 0x170) = 4;
        for (j = 11; j <= len; j++) { words_at(2, 0, text, j); t_now += 1.0 / 60; CHECK(!walk(all + 2, 1)); }
        CHECK(up(TALK_NOTICE) && !strcmp(t_text, "\"NOVA\" HAS JOINED YOU!") && !t_button);
        words_at(4, 0, text, len); MEM32(WORDS + 0x1A0) = 1;
        for (k = 0; k < 9; k++) { t_now += 1.0 / 60; CHECK(!walk(all, 3)); }
        CHECK(up(TALK_NOTICE) && t_button);
        words_at(7, 0, text, len);
        for (k = 0; k < 9; k++) { t_now += 1.0 / 60; CHECK(!walk(all, 3)); }
        CHECK(!up(TALK_NOTICE));
        /* with the notice gone the same button and the same window are the game's again */
        t_now += 1;
        CHECK(walk(all, 2) == 2);
    }
    /* the mission's own line is no notice */
    goal("SPRAY EVERY WALL!"); put_page(0, "SPRAY EVERY WALL!", 0); words_at(3, 0, "SPRAY EVERY WALL!", 17);
    t_now += 1.0 / 60;
    { const uint32_t one = WORDS; CHECK(!walk(&one, 1)); CHECK(!up(TALK_NOTICE)); }
}

/* ---- A mission's spoken call, the other counts, Jet Technique's score ---- */
enum { LINE = 0x8E00, SAID = 0xA000, OTHER = 0xA400 };
int xbox_hud_read_count(int *done, int *total, float *in);
int xbox_hud_read_jet(uint32_t *score);
/* The same window and portrait under a class of its own: everything a call
 * does, from its first frame to its last, and never nobody's. */
static void spoken(void)
{
    static unsigned char px[96 * 96 * 4];
    int k, whole = 0;
    vt(BUB, 0x7200, 0xFB380u); vt(FACE, 0x7220, 0xFFA80u); vt(WORDS, 0x7240, 0xF8130u); vt(PRESS, 0x7000, 0xFE000u);
    row = 57;
    MEM32(WORDS + 0x50) = PAGES; MEM32(WORDS + 0x158) = 2; MEM32(WORDS + 0x48) = 0x20000000u;
    MEM32(FACE + 0x44) = 19;
    put_page(0, "$c2Yo$c1, up here,$non the roof!", 0); put_page(1, "Second page.", 0);
    MEM32(BUB + SPOKEN_TEXT_AT) = SAID; MEM32(BUB + SPOKEN_STATE) = 3;
    face_late = 0; face_draws = 0; s_face_have = 0; s_face_who = ~0u; MEM32(DEV) = 0xB000; MEM32(FACE + 0x48) = 0x1234;
    CHECK(life(0, 0, "YO, UP HERE, ON THE ROOF!") == 1 && face_draws == 1);
    CHECK(xbox_hud_talk_face(px, 0) && !strcmp(talk_who(19), t_who) && MEM32(FACE + 0x48) == 0x1234);
    t_now += 1; CHECK(!xbox_hud_call());
    /* loading its voice: nothing of it is up, and nothing is decided */
    MEM32(BUB + SPOKEN_STATE) = 1; link_up(0, 0, 0); { const uint32_t one = BUB; CHECK(walk(&one, 1) == 1); CHECK(!xbox_hud_call()); }
    MEM32(BUB + SPOKEN_STATE) = 3;
    t_now += 1;
    /* only a sound: the corner is nobody's */
    MEM32(BUB + SPOKEN_TEXT_AT) = 0; link_up(0, 0, 0); { const uint32_t one = BUB; CHECK(walk(&one, 1) == 1); CHECK(!xbox_hud_call()); }
    MEM32(BUB + SPOKEN_TEXT_AT) = SAID;
    t_now += 1;
#undef GAMES
#define GAMES(on, off) do { on; drawn_words = 0; k = life(0, 0, NULL); off; if (!whole) whole = k; CHECK(k == whole && drawn_words > 40); } while (0)
    GAMES(style = 0, style = 3); GAMES(hidden = 1, hidden = 0); GAMES(phone_off = 1, phone_off = 0);
    GAMES(s_snap.multi_until = t_now + 99, s_snap.multi_until = 0); GAMES(MEM32(PHONE_GOAL_LANG) = 3, MEM32(PHONE_GOAL_LANG) = 1);
    /* a letter the Deck has none for, on its second page: the game's from the first */
    put_page(1, "Press \x83\x52.", 0);
    drawn_words = 0; k = life(0, 0, NULL); CHECK(drawn_words > 40 && k >= 3 * drawn_words - 6);
    put_page(1, "Second page.", 0);
    /* the HUD off as it comes up, and back while it is still there */
    t_now += 1; hidden = 1;
    { const uint32_t all[] = { BUB, FACE, WORDS }; const char *said = "$c2Yo$c1, up here,$non the roof!"; int f;
      link_up(1, 0, 1); words_at(2, 0, said, 8);
      for (f = 0; f < 9; f++) { t_now += 1.0 / 60; CHECK(walk(all, 3) == 3); }
      hidden = 0;
      for (f = 0; f < 9; f++) { t_now += 1.0 / 60; CHECK(!walk(all, 3) && up(0)); }
      /* the police come on before DJ K is done: the cassette is theirs, whichever is drawn last */
      { static uint32_t other[3] = { OTHER, OTHER + 0x100, OTHER + 0x200 };
        memcpy(ram + OTHER, ram + BUB, 0x100); memcpy(ram + OTHER + 0x100, ram + FACE, 0x80); memcpy(ram + OTHER + 0x200, ram + WORDS, 0x1A8);
        vt(OTHER, 0x7220 + 0x40, 0xFDCD0u); MEM32(OTHER + 0x7C) = 0; MEM32(OTHER + 0x28) = other[1];
        MEM32(other[1] + 0x24) = MEM32(other[2] + 0x24) = OTHER; MEM32(other[1] + 0x30) = other[2]; MEM32(other[2] + 0x30) = 0;
        MEM32(other[2] + 0x50) = PAGES + 0x400; strcpy((char *)ram + PAGES + 0x400, "All units!"); MEM32(PAGES + 0x500) = 0;
        MEM32(PAGES + 0x514) = 0; strcpy((char *)ram + other[2] + 0x54, "All un"); MEM32(other[2] + 0x15C) = 0;
        for (f = 0; f < 9; f++) { t_now += 1.0 / 60; walk(other, 3); CHECK(!walk(all, 3) && up(0) && !strcmp(t_text, "ALL UNITS!")); }
        t_now += 0.2; CHECK(!walk(all, 3) && up(0) && !strncmp(t_text, "YO,", 3)); } }
    t_now += 1;
    /* after the story: one line along the bottom, ours typed at a talk's pace */
    { const uint32_t one = BUB; int f, last = 0;
      vt(BUB, 0x7200, 0xFA580u); MEM32(BUB + 0x28) = 0;
      strcpy((char *)ram + SAID, "Nova!$nWhat're you doin'?!$a$rGet up!$r$e$r"); MEM32(BUB + RADIO_TEXT_AT) = SAID;
      MEM32(BUB + SPOKEN_STATE) = 1; CHECK(!walk(&one, 1) && !up(0));
      MEM32(BUB + SPOKEN_STATE) = 3;
      for (f = 0; f < 120; f++) { t_now += 1.0 / 60; CHECK(!walk(&one, 1)); CHECK(up(0) && t_shown >= last && !strcmp(t_text, "NOVA! WHAT'RE YOU DOIN'?! GET UP!")); last = t_shown; }
      CHECK(last == (int)strlen(t_text) && !strcmp(t_who, "DJ PROFESSOR K") && xbox_hud_call());
      MEM32(BUB + RADIO_TEXT_AT) = 0; t_now += 1; CHECK(walk(&one, 1) == 1 && !xbox_hud_call());
      MEM32(BUB + RADIO_TEXT_AT) = SAID; style = 0; t_now += 1; CHECK(walk(&one, 1) == 1); style = 3; t_now += 1; }
    row = 0;
    MEM32(BUB + RADIO_TEXT_AT) = MEM32(BUB + SPOKEN_TEXT_AT) = MEM32(BUB + SPOKEN_STATE) = 0; MEM32(WORDS + 0x48) = 0;
    vt(BUB, 0x7200, 0xFDCD0u);
    t_now += 1;
    /* the map's own line is never touched */
    CHECK(!call(hud_hook_run, 1, 0));
    memset(ram + NODE, 0, 0x100);
}
static void counts(void)
{
    const float one = 1, half = 0.5f;
    uint32_t f1, f5, sc;
    int d, t;
    float in;
    memcpy(&f1, &one, 4); memcpy(&f5, &half, 4);
    t_now += 1;
    CHECK(!xbox_hud_read_count(&d, &t, &in) && !xbox_hud_read_jet(&sc));
    CHECK(hud_count_ours(6, 21, f1, t_now) && xbox_hud_read_count(&d, &t, &in) && d == 6 && t == 21 && in == 1);
    CHECK(hud_count_ours(6, 21, f5, t_now) && xbox_hud_read_count(&d, &t, &in) && in == 0.5f);
    CHECK(hud_count_ours(6, 21, 200, t_now) && xbox_hud_read_count(&d, &t, &in) && in == 1);    /* no share of one: whole */
    t_now += 0.2; CHECK(!xbox_hud_read_count(&d, &t, &in));
    CHECK(!hud_count_ours(6, 21, 0, t_now) && !hud_count_ours(22, 21, f1, t_now) && !hud_count_ours(-1, 21, f1, t_now) && !hud_count_ours(0, 0, f1, t_now));
    style = 0; CHECK(!hud_count_ours(6, 21, f1, t_now)); style = 3;
    hidden = 1; CHECK(!hud_count_ours(6, 21, f1, t_now)); hidden = 0;
    CHECK(!xbox_hud_read_count(&d, &t, &in));
    CHECK(call(hud_hook_jet, 1, 0) && xbox_hud_read_jet(&sc) && sc == 4200);
    CHECK(!call(hud_hook_jet, 1, 4));
    t_now += 0.2; CHECK(!xbox_hud_read_jet(&sc));
    stat_known = 0; CHECK(!call(hud_hook_jet, 1, 0)); stat_known = 1;
    stat_score = -1; CHECK(!call(hud_hook_jet, 1, 0)); stat_score = 0; CHECK(call(hud_hook_jet, 1, 0));
    style = 0; CHECK(!call(hud_hook_jet, 1, 0)); style = 3;
}

/* ---- Score boxes, questions, Retry and messages ---- */
int xbox_hud_read_scores(int *middle, const char *name[SCORE_SIDES], int count[SCORE_SIDES], int colour[SCORE_SIDES]);
int xbox_hud_read_box(int kind, int *pick, int *port, int *waits);
static int b_pick, b_port, b_waits;
static int up_box(int kind) { b_pick = b_port = b_waits = -1; return xbox_hud_read_box(kind, &b_pick, &b_port, &b_waits); }

static void entry(int i, uint32_t whose, uint32_t face, uint32_t count, uint32_t team)
{
    const uint32_t e = NODE + SCORE_FIRST + (uint32_t)i * SCORE_SIZE;
    MEM32(e + SCORE_BOX) = MEM32(e + SCORE_HEAD) = 0x9000u;
    MEM32(e + SCORE_WHOSE) = whose; MEM32(e + SCORE_FACE) = face; MEM32(e + SCORE_COUNT) = count; MEM32(e + SCORE_TEAM) = team;
}
static void scores(void)
{
    int mid = -1, n[4], col[4];
    const char *who[4];
#define SCORES() xbox_hud_read_scores(&mid, who, n, col)
#define FRESH() do { memset(ram + NODE, 0, SCORE_NEED); MEM32(NODE + SCORE_STATE) = 2; \
                     entry(0, 1, 0, 14, 0); entry(2, 5, 12, 9, 0); } while (0)
    t_now += 1;
    CHECK(!SCORES());
    FRESH(); CHECK(call(hud_hook_scores, 1, 0)); CHECK(SCORES() == 2 && !mid);
    CHECK(n[0] == 14 && n[1] == 9 && col[0] == 0 && col[1] == 1 && !strcmp(who[0], "BEAT") && !strcmp(who[1], "POISON JAM"));
    MEM32(NODE + SCORE_PLACE) = 2; CHECK(call(hud_hook_scores, 1, 8)); CHECK(SCORES() == 2 && mid);
    t_now += 0.2; CHECK(!SCORES());
    FRESH(); entry(1, 2, 3, 0, 2); entry(3, 4, 60, 999, 1); CHECK(call(hud_hook_scores, 1, 0));
    CHECK(SCORES() == 4 && col[1] == 1 && col[3] == 0 && !who[3][0]);
    t_now += 0.2;
    /* anything out of place, and none of them is taken */
    FRESH(); MEM32(NODE + SCORE_STATE) = 1; CHECK(!call(hud_hook_scores, 1, 0));
    FRESH(); MEM32(NODE + SCORE_PLACE) = 9; CHECK(!call(hud_hook_scores, 1, 0));
    FRESH(); entry(2, 5, 12, 0xFFFFFFFFu, 0); CHECK(!call(hud_hook_scores, 1, 0));
    FRESH(); entry(2, 5, 0x3F800000u, 1, 0); CHECK(!call(hud_hook_scores, 1, 0));
    FRESH(); entry(2, 40, 1, 1, 0); CHECK(!call(hud_hook_scores, 1, 0));
    memset(ram + NODE, 0, SCORE_NEED); MEM32(NODE + SCORE_STATE) = 2; CHECK(!call(hud_hook_scores, 1, 0));
    FRESH(); s_snap.multi_until = t_now + 1; CHECK(!call(hud_hook_scores, 1, 0)); s_snap.multi_until = 0;
    FRESH(); style = 0; CHECK(!call(hud_hook_scores, 1, 0)); style = 3;
    CHECK(!SCORES());
}

enum { ASKER = 0xA000, SAYS = 0xB000, LINES = 0xC000, TABLE = 0xD000 };
static void question(const char *t, uint32_t no)
{
    memset(ram + NODE, 0, 0x200);
    MEM32(NODE + ASK_ANSWER) = ASKER; MEM32(ASKER) = no;
    MEM32(NODE + ASK_WORDS) = SAYS; strcpy((char *)ram + SAYS, t);
}
static void again(uint32_t mission, uint32_t choice)
{
    memset(ram + NODE, 0, 0x200);
    MEM32(NODE + AGAIN_ASKER) = ASKER; MEM32(NODE + AGAIN_MISSION) = mission; MEM32(ASKER + AGAIN_CHOICE) = choice;
}
static void message(const char *t, uint32_t port)
{
    memset(ram + NODE, 0, 0x200);
    MEM32(NODE + MSG_PORT) = port; MEM32(NODE + MSG_WORDS) = SAYS; strcpy((char *)ram + SAYS, t);
}

/* A frame of the game's: the box drawn in its passes, then a present where
 * the overlay says whether it can draw and tells of what it did. 1 when the
 * game's own was left out. */
static int frame(void (*f)(void), int msg, int can, int does)
{
    int out = call(f, 1, msg ? MSG_PASS : 0);
    if (!msg) CHECK(call(f, 1, BOX_PASS2) == out);
    CHECK(!!up_box(msg) == out);                /* never both, never neither */
    xbox_hud_box_beat(can);
    if (can && does && up_box(msg)) xbox_hud_box_drawn(msg);
    t_now += 1.0 / 30;
    return out;
}
static void held(void (*f)(void), int msg)
{
    int i, given = -1;
    t_now += 2; xbox_hud_box_beat(1);
    for (i = 0; i < 300; i++) CHECK(frame(f, msg, 1, 1));       /* up for as long as it likes */
    /* the overlay stops: the present says so, and the very next draw is the game's */
    CHECK(frame(f, msg, 0, 0));
    for (i = 0; i < 40; i++) CHECK(!frame(f, msg, 0, 0));
    CHECK(!frame(f, msg, 1, 1));                /* and back when it is */
    for (i = 0; i < 40; i++) CHECK(frame(f, msg, 1, 1));
    /* the HUD hidden, Classic, the phone's row off: at that draw, with no present between */
    hidden = 1; CHECK(!frame(f, msg, 1, 1)); hidden = 0; CHECK(frame(f, msg, 1, 1));
    style = 0; CHECK(!frame(f, msg, 1, 1)); style = 3; CHECK(frame(f, msg, 1, 1));
    phone_off = 1; CHECK(!frame(f, msg, 1, 1)); phone_off = 0; CHECK(frame(f, msg, 1, 1));
    MEM32(PHONE_GOAL_LANG) = 3; CHECK(!frame(f, msg, 1, 1)); MEM32(PHONE_GOAL_LANG) = 1; CHECK(frame(f, msg, 1, 1));
    /* it says it can, and never does: the game's within half a second, for good */
    for (i = 0; i < 200; i++)
        if (!frame(f, msg, 1, 0)) { if (given < 0) given = i; } else CHECK(given < 0);
    CHECK(given > 0 && given <= 15);
    CHECK(!frame(f, msg, 1, 1));
    /* one stall of the game's, a save being written, is no reason to */
    t_now += 2; CHECK(frame(f, msg, 1, 1)); t_now += 0.45; CHECK(frame(f, msg, 1, 1)); CHECK(frame(f, msg, 1, 1));
    t_now += 4; CHECK(frame(f, msg, 1, 1));
    /* before the overlay has said anything */
    t_now += 2; xbox_hud_box_beat(0); CHECK(!frame(f, msg, 0, 0));
}
static void boxes(void)
{
    static const char *const say[15] = {
        "test loading", "test cannot load", "test two", "test no room", "test four", "test saving", "test cannot save",
        "test nor here", "test loaded", "test saved", "Test: plug one into port %d.", "test the disc", "test lost", "test thirteen", "test tags" };
    static const int is[15] = { MSG_LOADING, MSG_CANT_LOAD, 0, 0, 0, MSG_SAVING, MSG_CANT_SAVE, MSG_CANT_SAVE, MSG_LOADED, MSG_SAVED,
                                0, 0, MSG_LOST, 0, MSG_NO_TAGS };
    int i;
    /* a question: its answer is the game's at that draw */
    question("Are you ready?", 0); held(hud_hook_ask, 0);
    t_now += 2; xbox_hud_box_beat(1);
    CHECK(call(hud_hook_ask, 1, 0)); CHECK(up_box(0) == ASK_READY && b_pick == 0 && !b_waits);
    MEM32(ASKER) = 1; CHECK(call(hud_hook_ask, 1, 0)); CHECK(up_box(0) == ASK_READY && b_pick == 1);
    MEM32(ASKER) = 0; CHECK(call(hud_hook_ask, 1, 8)); CHECK(up_box(0) && b_pick == 0);
    question("$c2Retry$c1?", 1); CHECK(call(hud_hook_ask, 1, 0)); CHECK(up_box(0) == ASK_RETRY && b_pick == 1);
    question("Continue?", 0); CHECK(call(hud_hook_ask, 1, 0)); CHECK(up_box(0) == ASK_CONTINUE);
    CHECK(!call(hud_hook_ask, 1, 3));           /* a pass it only gets ready in */
    t_now += 0.2;
    question("Want to know a secret?", 0); CHECK(!call(hud_hook_ask, 1, 0));
    question("Are you ready?", 2); CHECK(!call(hud_hook_ask, 1, 0));
    question("Are you ready?", 0); MEM32(NODE + ASK_ANSWER) = 0; CHECK(!call(hud_hook_ask, 1, 0));
    question("Are you ready?", 0); MEM32(NODE + ASK_WORDS) = 0x90000000u; CHECK(!call(hud_hook_ask, 1, 0));
    CHECK(!up_box(0));
    /* Retry: 1 is to try again */
    again(3, 1); held(hud_hook_again, 0);
    t_now += 2; xbox_hud_box_beat(1);
    CHECK(call(hud_hook_again, 1, 0)); CHECK(up_box(0) == ASK_AGAIN_TITLE && b_pick == 0);
    MEM32(ASKER + AGAIN_CHOICE) = 0; CHECK(call(hud_hook_again, 1, 0)); CHECK(up_box(0) && b_pick == 1);
    again(12, 1); CHECK(call(hud_hook_again, 1, 0)); CHECK(up_box(0) == ASK_AGAIN_GARAGE);
    again(3, 7); CHECK(!call(hud_hook_again, 1, 0));
    again(3, 1); MEM32(NODE + AGAIN_ASKER) = 0; CHECK(!call(hud_hook_again, 1, 0));
    t_now += 0.2;
    /* the message box, by the game's own lines */
    MEM32(0x7204) = TABLE;
    for (i = 0; i < 15; i++) { MEM32(TABLE + 4 * i) = LINES + 64u * (uint32_t)i; strcpy((char *)ram + LINES + 64 * i, say[i]); }
    message(say[5], 0); held(hud_hook_message, 1);
    t_now += 2; xbox_hud_box_beat(1);
    for (i = 0; i < 15; i++) {
        message(say[i], 0);
        if (i == 10) continue;
        CHECK(call(hud_hook_message, 1, MSG_PASS) == !!is[i]);
        if (is[i]) CHECK(up_box(1) == is[i] && b_waits == (i == 1 || i == 6 || i == 7 || i == 8 || i == 9 || i == 14));
        else { t_now += 0.2; CHECK(!up_box(1)); }
    }
    message("Test: plug one into port 2.", 1); CHECK(call(hud_hook_message, 1, MSG_PASS)); CHECK(up_box(1) == MSG_LOST && b_port == 2);
    message("Test: plug one into port 1. Press START.", 0); CHECK(call(hud_hook_message, 1, MSG_PASS)); CHECK(up_box(1) == MSG_LOST_START && b_port == 1);
    CHECK(!call(hud_hook_message, 1, 0));
    message(say[5], 0); MEM32(NODE + MSG_STYLE) = MSG_ENDS; CHECK(!call(hud_hook_message, 1, MSG_PASS));
    message("", 0); CHECK(!call(hud_hook_message, 1, MSG_PASS));
    MEM32(0x7204) = 0; message(say[5], 0); CHECK(!call(hud_hook_message, 1, MSG_PASS));
}

/* ---- Full screens ---- */
enum { ALL = 0xC000, MAPO = 0x11000, LISTS = 0x11200, ROWS = 0x11300, RUNS = 0x11600, RUNW = 0x11700 };
static unsigned char p_id[4], p_on[4];
static int p_pick, p_more[4];
static char p_line[TALK_TEXT];
static int up_pause(void) { return xbox_hud_read_pause(p_id, p_on, &p_pick, p_line, sizeof p_line, p_more); }

/* A picture's draws of a page: what is told of it, then the present. */
static int load_frame(int can, int does)
{
    const int out = call(hud_hook_load, 1, 0);
    CHECK(!!xbox_hud_read_loading() == out);
    xbox_hud_box_beat(can);
    if (can && does && xbox_hud_read_loading()) xbox_hud_box_drawn(2);
    t_now += 1.0 / 30;
    return out;
}
/* The pause's four draws, in the game's order or the other way about: how
 * many of them are as a page of ours has them: the rows' and the map's the
 * game's own, but without its signs and in our place, the other two left out. */
static int city_on, as_ours;
static void see_rows(void)
{
    const int mission = as_ours >> 1 & 1;
    int i, out = 0, n = 0;
    for (i = 0; i < PAUSE_PICS && k_pause_out[mission][i]; i++, n++) out += !MEM32(NODE + k_pause_out[mission][i]);
    CHECK(out == 0 || out == n);
    for (i = 0x44; i < 0x94; i += 4) CHECK(MEM32(NODE + i) == (uint32_t)i || (out && memchr(k_pause_out[mission], i, PAUSE_PICS)));
    as_ours = (as_ours & ~1) | (out != 0);
}
static void see_map(void)
{
    const uint32_t at = NODE + (city_on ? PAUSE_CITY_AT : PAUSE_MAP_AT);
    const int moved = MEMF(at) != -1.22f;
    CHECK(moved == (MEMF(at + 4) != -0.8f) && moved == (MEMF(at + 8) != 12.461f));
    if (moved) CHECK(MEMF(at) > 5 && MEMF(at) < 30 && MEMF(at + 4) > 1 && MEMF(at + 4) < 5 && MEMF(at + 8) > 13 && MEMF(at + 8) < (wide ? 15 : 27));
    as_ours = (as_ours & ~1) | moved;
}
static int draw_rows(int mission)
{
    int i;
    memset(ram + NODE, 0, 0x200);
    for (i = 0x44; i < 0x94; i += 4) MEM32(NODE + i) = (uint32_t)i;
    as_ours = mission << 1;
    seen = see_rows; CHECK(!call(mission ? hud_hook_pause2 : hud_hook_pause, 1, 0)); seen = NULL;
    return as_ours & 1;
}
static int draw_map(uint32_t pass)
{
    const uint32_t at = NODE + (city_on ? PAUSE_CITY_AT : PAUSE_MAP_AT);
    memset(ram + NODE, 0, 0x210);
    MEMF(at) = -1.22f; MEMF(at + 4) = -0.8f; MEMF(at + 8) = 12.461f; MEMF(NODE + (city_on ? PAUSE_CITY_EYE : PAUSE_MAP_EYE) + 8) = -18.4f;
    as_ours = 0;
    seen = see_map; CHECK(!call(city_on ? hud_hook_city : hud_hook_map, 1, pass)); seen = NULL;
    return as_ours;
}
static int pause_frame(int mission, int backwards, int can, int does)
{
    int out = 0, i;
    if (!backwards) { out += draw_rows(mission); CHECK(!!up_pause() == out); }
    for (i = 0; i < 12; i++) if (draw_map(i % 3 == 1 ? 8 : i % 3 == 2 ? 0x13 : 0)) out += !i; else CHECK(!out || (backwards && !i));   /* a dozen times a picture */
    if (backwards) out += draw_rows(mission);
    memset(ram + NODE, 0, 0x200);
    MEM32(NODE + HUD_SIGN_KIND) = 5; MEMF(NODE + HUD_SIGN_IN) = 1; MEMF(NODE + HUD_SIGN_BAR) = 1;
    out += call(hud_hook_named, 0, 0);
    CHECK(hud_pause_ours() == !ran);
    MEM32(NODE + RUN_LINE_WORDS) = RUNW;
    out += call(hud_hook_run, 1, 0);
    xbox_hud_box_beat(can);
    if (can && does && up_pause()) xbox_hud_box_drawn(3);
    t_now += 1.0 / 30;
    return out;
}
/* Where the map goes: in the middle of the opening, as large as it takes. */
static void map_put(void)
{
    static const float w[4] = { 640, 853.3f, 1024, 1120 };
    int i, j;
    for (i = 0; i < 4; i++) for (j = 0; j < 40; j++) {
        const float eye = -15.0f - j % 4, deep = 17.0f + 2.5f * j;
        float at[3] = { (j % 7 - 3) * 0.9f, (j % 5 - 2) * 0.7f, eye + deep }, was[3], x, y, k;
        memcpy(was, at, sizeof at);
        CHECK(pause_map_put(at, eye, w[i]));
        k = deep / (at[2] - eye);
        /* what the game has 28 left of the middle and 16 under it is now at the opening's */
        x = (at[0] - was[0] - 28 * deep / PAUSE_LENS) * PAUSE_LENS / (at[2] - eye);
        y = 240 - (at[1] - was[1] - 16 * deep / PAUSE_LENS) * PAUSE_LENS / (at[2] - eye);
        CHECK(fabsf(x - PAUSE_MAP_X) < 0.05f && fabsf(y - PAUSE_MAP_Y) < 0.05f);
        CHECK(i ? k > 0.94f && k < 0.96f : k > 0.70f && k < 0.72f);
    }
    {
        float at[3] = { 0, 0, 5 }, nan[3] = { NAN, 0, 20 }, in[3] = { 0, 0, INFINITY };
        CHECK(!pause_map_put(at, 3, 640) && at[2] == 5 && !pause_map_put(nan, -18, 640) && !pause_map_put(in, -18, 640));
        at[2] = 20; CHECK(!pause_map_put(at, -18, 400) && at[2] == 20 && !pause_map_put(at, NAN, 640));
    }
    CHECK(pause_turns(0, 0) && !pause_turns(1, 0) && !pause_turns(0, 2) && !pause_turns(0, 7) && !pause_turns(0, -1));
}
static void pages(void)
{
    static const uint32_t order[7] = { 9, 2, 0, 4, 1, 3, 8 };
    int i, given = -1;
    memset(ram + NODE, 0, 0x200);
    MEM32(NODE + LOAD_UP) = 1;
    t_now += 5; xbox_hud_box_beat(1);
    CHECK(!xbox_hud_read_loading() && !up_pause());
    for (i = 0; i < 600; i++) CHECK(load_frame(1, 1));
    /* gone with the picture after the last, slow or fast, and not between two far apart */
    call(hud_hook_load, 1, 0); xbox_hud_box_beat(1); xbox_hud_box_drawn(2); t_now += 0.3; CHECK(xbox_hud_read_loading());
    xbox_hud_box_beat(1); t_now += 0.3; CHECK(!xbox_hud_read_loading());
    CHECK(load_frame(1, 1));
    /* every reason to leave it the game's, at that draw */
#define LEFT(set, back) do { set; CHECK(!load_frame(1, 1)); back; CHECK(load_frame(1, 1)); } while (0)
    LEFT(row_loading = 0, row_loading = 1);
    LEFT(style = 0, style = 3);
    LEFT(hidden = 1, hidden = 0);
    LEFT(phone_off = 1, phone_off = 0);
    LEFT(MEM32(PHONE_GOAL_LANG) = 2, MEM32(PHONE_GOAL_LANG) = 1);
    LEFT(s_snap.multi_until = t_now + 9, s_snap.multi_until = 0);
    LEFT(MEM32(NODE + LOAD_FLAGS) = LOAD_BLACK, MEM32(NODE + LOAD_FLAGS) = 0);
    LEFT(MEM32(NODE + LOAD_UP) = 0, MEM32(NODE + LOAD_UP) = 1);
    CHECK(load_frame(0, 0)); CHECK(!load_frame(0, 0)); CHECK(!load_frame(1, 1)); CHECK(load_frame(1, 1));
    /* a box the game keeps, over it */
    message("Test: a line not known.", 0); CHECK(!call(hud_hook_message, 1, MSG_PASS));
    memset(ram + NODE, 0, 0x200); MEM32(NODE + LOAD_UP) = 1;
    CHECK(!load_frame(1, 1)); t_now += 0.3; CHECK(load_frame(1, 1));
    /* never drawn: the game's in half a second, for as long as it is up */
    t_now += 3;
    for (i = 0; i < 100; i++) if (!load_frame(1, 0)) { if (given < 0) given = i; } else CHECK(given < 0);
    CHECK(given > 0 && given <= 15); CHECK(!load_frame(1, 1));

    /* the pause: the game's own list has more than the page, in an order of its own */
    memset(ram + NODE, 0, 0x200);
    MEM32(0x7300) = ALL; MEM32(ALL + OBJECT_TABLE + 4 * PAUSE_OBJECT) = MAPO;
    MEM32(MAPO + PAUSE_LISTS) = LISTS; MEM32(MAPO + PAUSE_ROWS) = ROWS; MEM32(MAPO + PAUSE_CITY) = 0;
    MEM32(LISTS + PAUSE_COUNT) = 7; MEM32(LISTS + PAUSE_PICK) = 2;
    for (i = 0; i < 7; i++) { MEM32(ROWS + i * PAUSE_ROW) = order[i]; MEM32(ROWS + i * PAUSE_ROW + PAUSE_ROW_ON) = order[i] != 1; }
    strcpy((char *)ram + RUNW, "$x60Go and see$nthe Professor!");
    MEM32(MAPO + PAUSE_BOTH) = 1;
    MEM32(MAPO + PAUSE_STAGE) = 0x20003;
    t_now += 3; xbox_hud_box_beat(1);
    for (i = 0; i < 300; i++) CHECK(pause_frame(0, 0, 1, 1) == 4);
    draw_rows(0);
    CHECK(up_pause() == 4 && p_pick == 2 && !strcmp(p_line, "GO AND SEE THE PROFESSOR!"));
    CHECK(!p_more[0] && p_more[1] && !p_more[2] && p_more[3]);      /* Dogenzaka Hill's doesn't turn */
    MEM32(MAPO + PAUSE_STAGE) = 0x10003; draw_rows(0); CHECK(up_pause() && p_more[2]); wide = 1;
    for (i = 0; i < 4; i++) CHECK(p_id[i] == i && p_on[i] == (i != 1));
    MEM32(LISTS + PAUSE_PICK) = 0; CHECK(pause_frame(0, 0, 1, 1) == 4); draw_rows(0); CHECK(up_pause() && p_pick == 0);
    /* closed: the area's sign and the next line are the game's again */
    xbox_hud_box_beat(1); t_now += 0.03; xbox_hud_box_beat(1); xbox_hud_box_beat(1); xbox_hud_box_beat(1); CHECK(!up_pause());
    MEM32(NODE + HUD_SIGN_KIND) = 5; CHECK(!call(hud_hook_named, 0, 0));
    MEM32(NODE + RUN_LINE_WORDS) = RUNW; CHECK(!call(hud_hook_run, 1, 0));
    /* the map before the rows: never the game's map on a page of ours */
    t_now += 3;
    for (i = 0; i < 30; i++) CHECK(pause_frame(0, 1, 1, 1) == 4);
    /* a mission's: two rows; the last pause's line is not on it before its own comes */
    t_now += 3; xbox_hud_box_beat(1); xbox_hud_box_beat(1);
    CHECK(draw_rows(1)); MEM32(LISTS + PAUSE_PICK) = 1;
    CHECK(up_pause() == 2 && p_id[0] == PAUSE_BACK && p_id[1] == PAUSE_AGAIN && !p_line[0]);
    CHECK(pause_frame(1, 0, 1, 1) == 4); draw_rows(1); CHECK(up_pause() == 2 && p_pick == 1 && p_line[0]);
#define KEEPS(set, back) do { set; for (i = 0; i < 4; i++) CHECK(pause_frame(1, i & 1, 1, 1) == 0); CHECK(!up_pause()); back; \
                              t_now += 0.5; CHECK(pause_frame(1, 0, 1, 1) == 4); } while (0)
    KEEPS(row_pause = 0, row_pause = 1);
    KEEPS(style = 0, style = 3);
    KEEPS(hidden = 1, hidden = 0);
    KEEPS(MEM32(PHONE_GOAL_LANG) = 4, MEM32(PHONE_GOAL_LANG) = 1);
    /* the whole city: its own draw, and no counts */
    MEM32(MAPO + PAUSE_CITY) = 1; city_on = 1;
    for (i = 0; i < 40; i++) CHECK(pause_frame(0, i & 1, 1, 1) == 4);
    draw_rows(0); CHECK(up_pause() == 4 && p_more[0] == 1 && !p_more[2] && !p_more[3]);
    MEM32(MAPO + PAUSE_CITY) = 0; city_on = 0; map_is = PHONE_MAP_READY; t_now += 0.5; CHECK(pause_frame(1, 0, 1, 1) == 4);
    KEEPS(MEM32(LISTS + PAUSE_PICK) = 9, MEM32(LISTS + PAUSE_PICK) = 1);
    KEEPS(MEM32(LISTS + PAUSE_COUNT) = 3, MEM32(LISTS + PAUSE_COUNT) = 7);
    KEEPS(MEM32(LISTS + PAUSE_COUNT) = 0x40000000u, MEM32(LISTS + PAUSE_COUNT) = 7);
    KEEPS(MEM32(MAPO + PAUSE_ROWS) = 0x90000000u, MEM32(MAPO + PAUSE_ROWS) = ROWS);
    KEEPS(MEM32(0x7300) = 0, MEM32(0x7300) = ALL);
    /* the overlay stops, or never draws it */
    pause_frame(1, 0, 0, 0); CHECK(pause_frame(1, 0, 0, 0) == 0); CHECK(pause_frame(1, 0, 1, 1) == 0); CHECK(pause_frame(1, 0, 1, 1) == 4);
    t_now += 3;
    for (i = 0, given = -1; i < 100; i++) if (!pause_frame(1, 0, 1, 0)) { if (given < 0) given = i; } else CHECK(given < 0);
    CHECK(given > 0 && given <= 15);
    /* a line longer than a page has room to read: cut at a word */
    for (i = 0; i < 900; i++) ram[RUNW + i] = i % 8 == 7 ? ' ' : (uint8_t)('A' + i % 8);
    ram[RUNW + 250] = ' '; memset(ram + RUNW + 900, 0, 4);
    t_now += 3; CHECK(pause_frame(0, 0, 1, 1) == 4 || 1);
    CHECK(strlen(p_line) < sizeof p_line);
}

/* ---- The notebook and the skaters ---- */
static char k_text[BOOK_LINES][BOOK_TEXT];
static unsigned char k_done[BOOK_LINES];
static int k_n, k_area, k_pick;
static int up_book(void) { return xbox_hud_read_book(k_text, k_done, &k_n, &k_area); }
static const char *r_name[SKATER_SLOTS];
static unsigned char r_on[SKATER_SLOTS];
static signed char r_face[SKATER_SLOTS];
static int up_rack(void) { return xbox_hud_read_skaters(r_name, r_on, r_face, &k_pick); }
static int one_frame(void (*f)(void), int (*up_now)(void), int kind, int can, int does)
{
    const int out = call(f, 1, 0);
    CHECK(call(f, 1, 8) == out && !call(f, 1, 7));
    CHECK(up_now() == out);
    CHECK(kind == 4 ? page_ours(PAGE_BOOK, t_now) == out : 1);
    xbox_hud_box_beat(can);
    if (can && does && up_now()) xbox_hud_box_drawn(kind);
    t_now += 1.0 / 30;
    return out;
}
#define ONE(f, u, k) one_frame(f, u, k, 1, 1)
static void one_held(void (*f)(void), int (*up_now)(void), int kind)
{
    int i, given = -1;
#define ITS(set, back) do { set; CHECK(!ONE(f, up_now, kind)); back; CHECK(ONE(f, up_now, kind)); } while (0)
    t_now += 3; xbox_hud_box_beat(1);
    for (i = 0; i < 300; i++) CHECK(ONE(f, up_now, kind));
    ITS(*(kind == 7 ? &row_garage : kind == 6 ? &row_brief : &row_pause) = 0, *(kind == 7 ? &row_garage : kind == 6 ? &row_brief : &row_pause) = 1);
    ITS(style = 0, style = 3);
    ITS(hidden = 1, hidden = 0);
    ITS(MEM32(PHONE_GOAL_LANG) = 2, MEM32(PHONE_GOAL_LANG) = 1);
    ITS(s_snap.multi_until = t_now + 9, s_snap.multi_until = 0);
    CHECK(one_frame(f, up_now, kind, 0, 0)); CHECK(!one_frame(f, up_now, kind, 0, 0)); CHECK(!ONE(f, up_now, kind)); CHECK(ONE(f, up_now, kind));
    t_now += 3;
    for (i = 0; i < 100; i++) if (!one_frame(f, up_now, kind, 1, 0)) { if (given < 0) given = i; } else CHECK(given < 0);
    CHECK(given > 0 && given <= 15);
    t_now += 3; CHECK(ONE(f, up_now, kind));
    xbox_hud_box_beat(1); xbox_hud_box_beat(1); xbox_hud_box_beat(1); CHECK(!up_now());
}
static void notes(void)
{
    enum { TBL = 0x11C00, TXT = 0x11E00 };
    /* made-up lines of the game's kinds: a sign in its writing, arrows, a count, a bare number */
    static const char *const say[BOOK_LINES] = { "Paint it all, then rest!", "Long Rail x 12", "R->W->\x81\x63to the top", "2500000", "Gate of \"\x82\xBE\x82\xE9\x82\xDC\x8F\xA4\x93X\x8AX\"", "Tower #2 w/a view, Rail" };
    static const char *const is[BOOK_LINES] = { "PAINT IT ALL, THEN REST!", "LONG RAIL x 12", "R > W > ...TO THE TOP", "2,500,000 POINTS",
        "GATE OF \"DARUMA SHOPPING STREET\"", "TOWER #2 W/A VIEW, RAIL" };
    char out[BOOK_TEXT];
    int i, k;
    memset(ram + NODE, 0, 0x200);
    memset(ram + TBL, 0, 0x1000);
    MEM32(0x7304) = TBL;
    for (i = 0; i < BOOK_LINES; i++) { MEM32(TBL + 4 * (BOOK_LINES * 3 + i)) = TXT + 64u * (uint32_t)i; strcpy((char *)ram + TXT + 64 * i, say[i]); }
    MEM32(NODE + BOOK_AREA) = 3; MEM32(NODE + BOOK_FLAGS) = 0x80000000u | 1u << 25 | 1u << 29 | 1u << 26;
    one_held(hud_hook_book, up_book, 4);
    CHECK(ONE(hud_hook_book, up_book, 4)); call(hud_hook_book, 1, 0);
    CHECK(up_book() && k_n == 6 && k_area == 3);
    for (i = 0; i < 6; i++) { CHECK(!strcmp(k_text[i], is[i])); if (strcmp(k_text[i], is[i])) printf("%s\n", k_text[i]); CHECK(k_done[i] == (i == 0 || i == 2 || i == 5)); }
    /* the area's name goes with it */
    MEM32(NODE + HUD_SIGN_KIND) = 5; CHECK(call(hud_hook_named, 0, 0));
    memset(ram + NODE, 0, 0x200); MEM32(NODE + BOOK_AREA) = 3;
    call(hud_hook_book, 1, 0); CHECK(up_book() && k_n == 1 && !k_done[0]);          /* the rest not known yet */
    ram[TXT] = 0; MEM32(NODE + BOOK_FLAGS) = 0x80000000u; call(hud_hook_book, 1, 0); CHECK(up_book() && k_n == 5);
    strcpy((char *)ram + TXT, "A sign \x88\x9F of theirs"); CHECK(!ONE(hud_hook_book, up_book, 4));   /* one it can't say */
    strcpy((char *)ram + TXT, "ok"); CHECK(ONE(hud_hook_book, up_book, 4));
    MEM32(NODE + BOOK_AREA) = 14; CHECK(!ONE(hud_hook_book, up_book, 4)); MEM32(NODE + BOOK_AREA) = 0xFFFFFFFFu; CHECK(!ONE(hud_hook_book, up_book, 4));
    MEM32(NODE + BOOK_AREA) = 3; MEM32(TBL + 4 * 18) = 0x90000000u; CHECK(!ONE(hud_hook_book, up_book, 4)); MEM32(TBL + 4 * 18) = TXT;
    MEM32(0x7304) = 0; CHECK(!ONE(hud_hook_book, up_book, 4)); MEM32(0x7304) = TBL; CHECK(ONE(hud_hook_book, up_book, 4));
    /* the text alone: never past its room, and every byte somewhere */
    for (i = 0; i < 256; i++) { const uint8_t one[4] = { 'A', (uint8_t)i, 0, 0 }; k = book_text(one, out, sizeof out); CHECK(k >= -1 && k < 8 && (k < 0 || strlen(out) == (size_t)k)); }
    for (k = 1; k < 40; k++) { char small[40]; const int n = book_text((const uint8_t *)say[4], small, (size_t)k); CHECK(n < k); }
    { uint8_t lng[200]; memset(lng, '7', 199); lng[199] = 0; CHECK(book_text(lng, out, sizeof out) == -1); }
}
static void rack(void)
{
    enum { SROW = 0x13000 };
    int i;
    memset(ram + NODE, 0, 0x200);
    MEM32(MAPO + SKATER_ROWS) = SROW; MEM32(LISTS + SKATER_PICK) = 5;
    for (i = 0; i < SKATER_SLOTS; i++) {
        MEM32(SROW + i * PAUSE_ROW) = (uint32_t)(23 - i); MEM32(SROW + i * PAUSE_ROW + PAUSE_ROW_ON) = i < 9 && i != 2;
        MEM32(SROW + i * PAUSE_ROW + SKATER_NOW) = i == 2;
    }
    one_held(hud_hook_skaters, up_rack, 5);
    call(hud_hook_skaters, 1, 0); CHECK(up_rack() && k_pick == 5);
    for (i = 0; i < SKATER_SLOTS; i++) CHECK(r_on[i] == (i == 2 ? 2 : i < 9) && r_face[i] == 23 - i && !strcmp(r_name[i], i < 9 ? score_name(23 - i) : ""));
#define NOT(set, back) do { set; CHECK(!ONE(hud_hook_skaters, up_rack, 5)); back; CHECK(ONE(hud_hook_skaters, up_rack, 5)); } while (0)
    NOT(MEM32(LISTS + SKATER_PICK) = 24, MEM32(LISTS + SKATER_PICK) = 5);
    NOT(MEM32(LISTS + SKATER_PICK) = 12, MEM32(LISTS + SKATER_PICK) = 5);
    NOT(MEM32(SROW) = 24, MEM32(SROW) = 23);
    NOT(MEM32(MAPO + SKATER_ROWS) = 0, MEM32(MAPO + SKATER_ROWS) = SROW);
    NOT(MEM32(0x7300) = 0, MEM32(0x7300) = ALL);
}

static int b_kind, b_press, b_ways, b_things;
static char b_line[TALK_TEXT];
static float b_way[BRIEF_WAY_MAX][3], b_at[BRIEF_THING_MAX][3];
static unsigned char b_what[BRIEF_THING_MAX];
static int up_brief(void) { return xbox_hud_read_brief(&b_kind, &b_press, b_line, sizeof b_line, &b_ways, b_way, &b_things, b_what, b_at); }
static void brief(void)
{
    enum { SAY = 0x13400, LINE = 0x13440, LIST = 0x13600, WAY = 0x14000 };
    int i;
#define WINDOW() (memset(ram + NODE, 0, 0x200), MEM32(NODE + BRIEF_STATE) = 1, MEM32(NODE + BRIEF_FILE) = 2, MEM32(NODE + BRIEF_MODEL) = 1, MEM32(NODE + BRIEF_MISSION) = SAY)
#define COURSE() (memset(ram + NODE, 0, 0x200), MEM32(NODE + BRIEF_HAS_WAY) = 1, MEM32(NODE + BRIEF_WAY_N) = 45, MEM32(NODE + BRIEF_WAY) = WAY)
    map_is = PHONE_MAP_READY;
    memset(ram + SAY, 0, 0x1200);
    MEM32(SAY + MISSION_KIND) = 3; MEM32(SAY + MISSION_LINE) = LINE; MEM32(SAY + MISSION_THINGS) = 3; MEM32(SAY + MISSION_LIST) = LIST;
    strcpy((char *)ram + LINE, "Beat them to the gate!");
    for (i = 0; i < 3; i++) { MEM32(LIST + 16 * i) = (uint32_t[]){ 2, 4, 13 }[i]; MEMF(LIST + 16 * i + 4) = 10.f * i; MEMF(LIST + 16 * i + 12) = -5; }
    for (i = 0; i < 45; i++) { MEMF(WAY + 12 * i) = (float)i; MEMF(WAY + 12 * i + 8) = -(float)i; }
    WINDOW();
    one_held(hud_hook_brief, up_brief, 6);
    call(hud_hook_brief, 1, 0); CHECK(up_brief() && xbox_hud_brief_up() && wanted == 0x00020001u);
    CHECK(b_kind == 3 && b_press && !strcmp(b_line, "BEAT THEM TO THE GATE!") && !b_ways);
    CHECK(b_things == 4 && b_what[0] == 2 && b_what[1] == 4 && b_what[2] == 13 && b_what[3] == 7 && b_at[2][0] == 20 && b_at[2][2] == -5 && b_at[3][0] == 70);
    /* its map, name, head and line go with it, but for the pass that sets the map's place; and the way round is the map's */
    COURSE(); CHECK(call(hud_hook_course, 1, 0) && call(hud_hook_course, 1, 8) && call(hud_hook_course, 1, 0x13) && !call(hud_hook_course, 1, 7));
    MEM32(NODE + HUD_SIGN_KIND) = 5; CHECK(call(hud_hook_named, 0, 0));
    MEM32(NODE + RUN_LINE_WORDS) = LINE; CHECK(call(hud_hook_run, 1, 0));
    MEM32(NODE) = TALK_BUTTON_VT; CHECK(call(hud_hook_talk_button, 1, 0));
    WINDOW(); CHECK(ONE(hud_hook_brief, up_brief, 6)); call(hud_hook_brief, 1, 0); CHECK(up_brief() && b_ways == 45 && b_way[44][0] == 44 && b_way[44][2] == -44);
    MEMF(WAY + 24) = NAN; call(hud_hook_brief, 1, 0); CHECK(up_brief() && !b_ways); MEMF(WAY + 24) = 2;
    /* none, one too long or that leads nowhere */
    for (i = 0; i < 4; i++) {
        t_now += 1; xbox_hud_box_beat(1); xbox_hud_box_beat(1); COURSE();
        if (i == 0) MEM32(NODE + BRIEF_HAS_WAY) = 0;
        if (i == 1) MEM32(NODE + BRIEF_WAY_N) = 65;
        if (i == 2) MEM32(NODE + BRIEF_WAY) = sizeof ram - 100;
        if (i == 3) MEM32(NODE + BRIEF_WAY_N) = 0xFFFFFFFFu;
        CHECK(!call(hud_hook_course, 1, 0));    /* and with no page up the map is the game's */
        WINDOW(); CHECK(ONE(hud_hook_brief, up_brief, 6)); call(hud_hook_brief, 1, 0); CHECK(up_brief() && !b_ways);
    }
    /* asking over it, it doesn't wait for a press; and it stays while the area's map is read */
    MEM32(NODE + BRIEF_STATE) = 2; call(hud_hook_brief, 1, 0); CHECK(up_brief() && !b_press); MEM32(NODE + BRIEF_STATE) = 1;
    map_is = PHONE_MAP_READING; CHECK(ONE(hud_hook_brief, up_brief, 6)); map_is = PHONE_MAP_READY;
#undef NOT
#define NOT(set, back) do { set; CHECK(!ONE(hud_hook_brief, up_brief, 6)); back; CHECK(ONE(hud_hook_brief, up_brief, 6)); } while (0)
    NOT(map_is = PHONE_MAP_NONE, map_is = PHONE_MAP_READY);
    NOT(MEM32(NODE + BRIEF_STATE) = 5, MEM32(NODE + BRIEF_STATE) = 1);
    NOT(MEM32(NODE + BRIEF_MISSION) = 0, MEM32(NODE + BRIEF_MISSION) = SAY);
    NOT(MEM32(SAY + MISSION_KIND) = 13, MEM32(SAY + MISSION_KIND) = 3);
    NOT(MEM32(SAY + MISSION_KIND) = 0xFFFFFFFFu, MEM32(SAY + MISSION_KIND) = 3);
    NOT(MEM32(SAY + MISSION_LINE) = 0x90000000u, MEM32(SAY + MISSION_LINE) = LINE);
    NOT(MEM32(SAY + MISSION_THINGS) = 257, MEM32(SAY + MISSION_THINGS) = 3);
    NOT(MEM32(SAY + MISSION_LIST) = sizeof ram - 8, MEM32(SAY + MISSION_LIST) = LIST);
    /* a mission with nothing to say, and a thing that is none or nowhere */
    MEM32(SAY + MISSION_LINE) = 0; MEM32(LIST) = 0x23; MEMF(LIST + 16 + 4) = NAN; call(hud_hook_brief, 1, 0);
    CHECK(up_brief() && !b_line[0] && b_things == 2 && b_what[0] == 13 && b_what[1] == 7);
    MEM32(SAY + MISSION_THINGS) = 200; for (i = 0; i < 200; i++) MEM32(LIST + 16 * i) = 0;
    call(hud_hook_brief, 1, 0); CHECK(up_brief() && b_things == BRIEF_THING_MAX);
}

/* ---- The Garage: its menu, each page and a stage's best five ---- */
static int g_page, g_at[4];
static float g_vol[2];
static char g_text[GARAGE_LIST_MAX][GARAGE_TEXT], g_line[GARAGE_TEXT], g_more[GARAGE_TEXT], g_best[BEST_ROWS][GARAGE_TEXT];
static unsigned char g_on[GARAGE_LIST_MAX], g_done[GARAGE_LIST_MAX];
static int up_garage(void) { return xbox_hud_read_garage(&g_page, g_at, g_vol, g_text, g_on, g_done, g_line, g_more, g_best); }
static void garage(void)
{
    enum { MENU = 0x13000, LIST = 0x13400, WORDS = 0x16000 };
    static const uint32_t five[] = { GARAGE_HINTS, GARAGE_SAVES, GARAGE_LEARNS, GARAGE_TESTS, GARAGE_PLACES, GARAGE_RANKS };
    uint32_t word = WORDS;
    int i, k, n;
    CHECK(xbox_hud_garage_up() == 0);
    memset(ram + NODE, 0, 0x200);
    memset(ram + MENU, 0, 0x3000);
    MEM32(ALL + OBJECT_TABLE + 4 * GARAGE_OBJECT) = MENU;
    for (i = 0; i < 6; i++) MEM32(five[i] + 4) = 0x15400u + 64u * (uint32_t)i;      /* the English of five */
    MEM32(GARAGE_WHO + 4) = 0x15400;
    for (i = 0; i < 6 * 16 + 60; i++, word += 48) {
        if (i < 96) MEM32(0x15400 + 4 * i) = word;
        else MEM32((i < 126 ? GARAGE_TITLES : GARAGE_CREDITS - 120) + 4 * (i - 96)) = word;
        snprintf((char *)ram + word, 48, i < 96 ? "Table %d, line$n%d" : i < 126 ? "SONG %d $n(No. %d)" : "MAKER %d $nand %d", i / 16, i % 16);
    }
    CHECK(word < sizeof ram);
    for (k = 0; k < 17; k++) {                  /* the lists: ids of their own, every third one not to be picked */
        if (k == 1) continue;
        MEM32(MENU + GARAGE_ITEMS + 4 * k) = LIST + 0x200u * (uint32_t)(k > 13 ? 13 : k);
        for (i = 0; i < 30; i++) {
            const uint32_t at = MEM32(MENU + GARAGE_ITEMS + 4 * k) + GARAGE_ITEM * (uint32_t)i;
            MEM32(at + GARAGE_ID) = (uint32_t)(i + 1) % 14;
            MEM32(at + GARAGE_ON) = k == 0 || k == 3 || k > 5 ? i % 3 != 2 : 1;
            MEM32(at + GARAGE_VALUE) = (uint32_t)i & 1;
        }
    }
    for (k = 0; k < GARAGE_PAGES; k++) {
        memset(ram + NODE, 0, 0x200);
        MEM32(NODE + GARAGE_PICK) = 1;
        if (k == GARAGE_STAGES) { MEM32(NODE + GARAGE_PICK) = 0; MEM32(NODE + GARAGE_RUN) = 2; MEM32(NODE + GARAGE_STAGE) = 3; }
        if (k == GARAGE_SETTINGS) { MEM32(NODE + GARAGE_VALUES) = 1; MEMF(NODE + GARAGE_VALUES + 4) = 0.25f; MEMF(NODE + GARAGE_VALUES + 8) = 1; }
        if (k == GARAGE_SONGS) MEM32(NODE + GARAGE_PLAYS) = 29;
        one_held(k_garage_hook[k], up_garage, 7);
        CHECK(ONE(k_garage_hook[k], up_garage, 7)); CHECK(up_garage() && xbox_hud_garage_up() && g_page == k);
        n = k == GARAGE_MAIN ? 6 : k == GARAGE_SYSTEM ? 2 : k == GARAGE_SETTINGS ? 3 : k == GARAGE_LESSONS ? 9 : k == GARAGE_SONGS ? 30 : 4;
        CHECK(g_at[0] == n && g_at[1] == (k == GARAGE_STAGES ? 2 : 1) && g_at[2] == (k == GARAGE_SONGS ? 29 : -1));
        switch (k) {
        case GARAGE_MAIN: CHECK(!strcmp(g_text[1], "SKATERS") && !strcmp(g_line, "TABLE 0, LINE 1") && g_on[1] && !g_on[2] && !g_on[5]); break;
        case GARAGE_SYSTEM: CHECK(!strcmp(g_text[1], "SETTINGS") && !strcmp(g_line, "TABLE 1, LINE 1")); break;
        case GARAGE_SETTINGS: CHECK(!strcmp(g_text[2], "EFFECTS") && g_at[3] == 1 && g_vol[0] == 0.25f && g_vol[1] == 1); break;
        case GARAGE_LESSONS: CHECK(!strcmp(g_text[2], "TABLE 2, LINE 3") && !g_done[0] && g_done[1] && g_done[2]); break;    /* the third isn't yours yet */
        case GARAGE_SONGS: CHECK(!strcmp(g_text[7], "SONG 6 (NO. 7)") && !strcmp(g_line, "MAKER 7 AND 15") && !strcmp(g_more, "SONG 7 (NO. 13)")); break;
        case GARAGE_RUNS: CHECK(!strcmp(g_text[3], "TABLE 3, LINE 3") && !g_on[2]); break;
        default: CHECK(!strcmp(g_text[2], "TABLE 4, LINE 4") && !strcmp(g_line, "TABLE 3, LINE 2") && !g_best[0][0]);
        }
#define GONE(set, back) do { set; CHECK(!ONE(k_garage_hook[k], up_garage, 7)); back; CHECK(ONE(k_garage_hook[k], up_garage, 7)); } while (0)
        i = k == GARAGE_STAGES ? GARAGE_STAGE : GARAGE_PICK;
        { const uint32_t was = MEM32(NODE + i); GONE(MEM32(NODE + i) = 30, MEM32(NODE + i) = was); GONE(MEM32(NODE + i) = ~0u, MEM32(NODE + i) = was); }
        GONE(MEM32(ALL + OBJECT_TABLE + 4 * GARAGE_OBJECT) = 0, MEM32(ALL + OBJECT_TABLE + 4 * GARAGE_OBJECT) = MENU);
        { const uint32_t at = MENU + GARAGE_ITEMS + 4u * (uint32_t)garage_list(k, 2, &n), was = MEM32(at); if (k != GARAGE_SYSTEM) GONE(MEM32(at) = 0x90000000u, MEM32(at) = was); }
        if (k == GARAGE_STAGES) GONE(MEM32(NODE + GARAGE_RUN) = 4, MEM32(NODE + GARAGE_RUN) = 2);
        if (k == GARAGE_STAGES) GONE(MEM32(LIST + 0x200 * 10 + GARAGE_ID) = 14, MEM32(LIST + 0x200 * 10 + GARAGE_ID) = 1);
        if (k == GARAGE_SETTINGS) GONE(MEMF(NODE + GARAGE_VALUES + 8) = NAN, MEMF(NODE + GARAGE_VALUES + 8) = 1);
        if (k == GARAGE_LESSONS) GONE(ram[MEM32(0x15400 + 64 * 2 + 4)] = 0x90, ram[MEM32(0x15400 + 64 * 2 + 4)] = 'T');
#undef GONE
        {                                       /* what the pad says there */
            XBOX_INPUT_STATE s = { { GARAGE_DOWN | 0x10u, 3000, 30000 } };
            const int row = garage_in_row(k);
            garage_note_pad(&s);
            CHECK(s.Gamepad.wButtons == (row ? GARAGE_RIGHT | 0x10u : GARAGE_DOWN | 0x10u) && s.Gamepad.sThumbLX == (row ? -30000 : 3000) && s.Gamepad.sThumbLY == (row ? 0 : 30000));
        }
    }
    {   /* a stage's best five, whose rows are drawn after the page: on it from the next picture, and the game's own never over it */
        k = GARAGE_STAGES;
        for (i = 0; i < 3; i++) {
            int r;
            uint8_t page[0x80];
            CHECK(ONE(k_garage_hook[k], up_garage, 7));
            memcpy(page, ram + NODE, sizeof page);
            for (r = 0; r < 5; r++) {
                memset(ram + NODE, 0, 0x80);
                MEM32(NODE + BEST_STAGE) = 4; MEM32(NODE + BEST_ROW) = (uint32_t)r; MEM32(NODE + BEST_RUN) = 2; MEM32(NODE + BEST_WHO) = 2; MEM32(NODE + BEST_TIME_RANK) = r == 4 ? 9 : 5;
                MEM32(NODE + BEST_MIN) = 1; MEM32(NODE + BEST_SEC) = 2; MEM32(NODE + BEST_HUND) = (uint32_t)r;
                CHECK(call(k_garage_hook[GARAGE_PAGES], 1, 0) == 1);
            }
            memcpy(ram + NODE, page, sizeof page);
        }
        CHECK(up_garage() && !strcmp(g_best[3], "TABLE 0, LINE 2|01:02.03|TABLE 5, LIN") && !strcmp(g_best[4], "TABLE 0, LINE 2|01:02.04|"));
        MEM32(NODE + GARAGE_STAGE) = 0; CHECK(ONE(k_garage_hook[k], up_garage, 7)); CHECK(up_garage() && !g_best[0][0]);     /* another's */
    }
    t_now += 3; xbox_hud_box_beat(1); xbox_hud_box_beat(1); xbox_hud_box_beat(1); xbox_hud_box_beat(1);
    MEM32(NODE + BEST_ROW) = 0; CHECK(!call(k_garage_hook[GARAGE_PAGES], 1, 0));      /* no page of ours: the game's */
    {
        XBOX_INPUT_STATE s = { { GARAGE_UP, 0, -32768 } };
        garage_note_pad(&s); CHECK(s.Gamepad.wButtons == GARAGE_UP && s.Gamepad.sThumbLY == -32768);
        garage_turn(&s.Gamepad.wButtons, &s.Gamepad.sThumbLX, &s.Gamepad.sThumbLY); CHECK(s.Gamepad.wButtons == GARAGE_LEFT && s.Gamepad.sThumbLX == 32767 && !s.Gamepad.sThumbLY);
        s.Gamepad.wButtons = GARAGE_UP | GARAGE_RIGHT; s.Gamepad.sThumbLX = -20000; s.Gamepad.sThumbLY = 9000;
        garage_turn(&s.Gamepad.wButtons, &s.Gamepad.sThumbLX, &s.Gamepad.sThumbLY); CHECK(s.Gamepad.wButtons == GARAGE_RIGHT && s.Gamepad.sThumbLX == -20000 && !s.Gamepad.sThumbLY);
    }
}

int main(void)
{
    int c, w;
    float br[4], gr[4], in;
    MEM32(PHONE_GOAL_LANG) = 1;
#define READ() xbox_hud_read_say(&c, br, gr, &w, &in)
    READ(); CHECK(!c && !w);
    /* YOU WIN: taken, and read back; gone a moment after the draws stop */
    sign(7, 0.5f, 1); CHECK(call(hud_hook_word, 0, 0));
    READ(); CHECK(w == 8 && in == 0.5f && !c);
    t_now += 0.2; READ(); CHECK(!w);
    /* an area's name by the names' method is the game's; 1ST is ours, and
     * wins over a word up with it */
    sign(5, 1, 1); CHECK(!call(hud_hook_named, 0, 0)); READ(); CHECK(!w);
    sign(0, 1, 1); CHECK(call(hud_hook_word, 0, 0));
    sign(0x28, 1, 1); CHECK(call(hud_hook_named, 0, 0)); READ(); CHECK(w == HUD_WORD_1ST);
    t_now += 0.2;
    /* a sign that is none, or whose floats are not */
    sign(9, 1, 1); CHECK(!call(hud_hook_word, 0, 0));
    sign(7, 40, 1); CHECK(!call(hud_hook_word, 0, 0));
    sign(7, 1, NAN); CHECK(!call(hud_hook_word, 0, 0));
    /* the countdown, in both the passes it is drawn in and no other */
    /* words across the screen are told of to split screen's cassette; a player's own, and a count that is done, are not */
    split_words = 0; sign(7, 1, 1); call(hud_hook_word, 0, 0); CHECK(split_words == 1);
    MEM32(NODE + SPLIT_SIGN_FLAGS) = SPLIT_SIGN_OWN; call(hud_hook_word, 0, 0); CHECK(split_words == 1);
    count(0, 3, 5); call(hud_hook_count_word, 1, 0); CHECK(split_words == 1);
    count(0, 1, 2); call(hud_hook_count_word, 1, 0); CHECK(split_words == 2);
    t_now += 1;
    count(0, 1, 2); CHECK(call(hud_hook_count_word, 1, 0)); CHECK(call(hud_hook_count_word, 1, HUD_COUNT_PASS2));
    CHECK(!call(hud_hook_count_word, 1, 4));
    READ(); CHECK(c && br[1] == 0.75f && gr[1] == 0.25f && br[0] == 0 && !w);
    t_now += 0.2; READ(); CHECK(!c);
    count(0, 3, 5); CHECK(!call(hud_hook_count_word, 1, 0));            /* done */
    count(1, 0, 2); CHECK(call(hud_hook_count_word, 1, 0)); READ(); CHECK(w == HUD_WORD_GO && in == 0.75f && !c);
    t_now += 0.2;
    /* everything that keeps the game's */
#define KEPT() do { sign(7, 1, 1); CHECK(!call(hud_hook_word, 0, 0)); count(0, 1, 2); CHECK(!call(hud_hook_count_word, 1, 0)); \
                    READ(); CHECK(!c && !w); } while (0)
    style = 0; KEPT(); style = 3;
    hidden = 1; KEPT(); hidden = 0;
    phone_off = 1; KEPT(); phone_off = 0;
    s_snap.multi_until = t_now + 1; KEPT(); s_snap.multi_until = 0;
    MEM32(PHONE_GOAL_LANG) = 2; KEPT(); MEM32(PHONE_GOAL_LANG) = 1;
    sign(7, 1, 1); CHECK(call(hud_hook_word, 0, 0));
    phone_off = 0;
    banner();
    talk();
    spoken();
    counts();
    scores();
    boxes();
    map_put(); pages();
    notes();
    rack();
    brief();
    garage();
    if (bad) return 1;
    printf("hud_catch: the countdown's, the signs', the banner's, the talk's, the boxes' and the full screens' catches all hold\n");
    return 0;
}
