/* The countdown's, the signs' and the banner's catches on made-up guest memory: see run.py. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_rules.h"
#include "phone_goal.h"

static uint8_t ram[0x20000];
static uint32_t *g32(uint32_t a) { return (uint32_t *)(void *)(ram + a); }
#define MEM32(a) (*g32(a))
#define MEMF(a) (*(float *)(void *)(ram + (a)))
#define MEM8(a) (ram[a])
#undef PHONE_GOAL_LANG                  /* the real one is outside the memory made up here */
#define PHONE_GOAL_LANG 0x100u

typedef void (*recomp_func_t)(void);
enum { PX_COUNT, PX_WORD, PX_NAMED, PX_BANNER, PX_PIECES };
enum { PO_BANNER_STYLE, PO_BANNER_STATE, PO_N };
static const uint32_t s_hud_poff[PO_N] = { 0x48u, 0x170u };
enum { LK_DRAW_PASS, LK_N };
static uint32_t g_esp, g_ecx, s_hud_lk[LK_N];
static uint32_t s_px_va[PX_PIECES] = { 0x10E750u, 0xFD3E0u, 0xFD190u, 0xF8130u };
static uint32_t s_px_need[PX_PIECES] = { HUD_COUNT_NEED, HUD_SIGN_NEED, HUD_SIGN_NEED, 0x174u };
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
static void game(void) { ran++; g_esp += (uint32_t)pops; }
static recomp_func_t recomp_lookup(uint32_t va) { (void)va; return game; }
static void hud_px_through(int piece) { (void)piece; s_cnt_through++; game(); }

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

#include "catches.h"
int dk_menu_phone_hud_off(void) { return phone_off; }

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
    if (bad) return 1;
    printf("hud_catch: the countdown's, the signs' and the banner's catches all hold\n");
    return 0;
}
