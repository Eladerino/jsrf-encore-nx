/* Split screen's catches on made-up guest memory: see run.py. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_rules.h"
#include "hud_split.h"
#include "skater_names.h"
#include "hud_skater.h"

static uint8_t ram[0x40000];
static uint32_t *g32(uint32_t a) { return (uint32_t *)(void *)(ram + a); }
#define MEM32(a) (*g32(a))
#define MEMF(a) (*(float *)(void *)(ram + (a)))

typedef void (*recomp_func_t)(void);
enum { HUD_HEALTH, HUD_GAUGE, HUD_SPRAY, HUD_BOOST, HUD_PIECES };
enum { LK_MGR, LK_MGR_NEED, LK_TABLE, LK_ID_MAX, LK_SES_NEED, LK_SES_CID, LK_SES_BITS, LK_HOLD_CHR, LK_CHR_NEED, LK_DRAW_PASS, LK_N };
static const uint32_t s_hud_lk[LK_N] = { 0x1000u, 0x7868u, 0x98u, 0x1DF4u, 0x16E0u, 0x16B8u, 0x16ACu, 0x24u, 0xFE0u, 0u };
enum { FL_HP, FL_HPMAX, FL_CANS, FL_CAP, FL_N };
static const uint32_t s_hud_fl[FL_N] = { 0xF98u, 0xF9Cu, 0xFA0u, 0xFA4u };
static const uint32_t s_hud_mask[HUD_PIECES] = { 0x80000000u, 0x2000000u, 0x4000000u, 0x8000000u };
enum { PO_ITEM_HELD, PO_ITEM_ICON, PO_ITEM_SPIN, PO_ITEM_STATE, PO_ITEM_FADE, PO_PLACE, PO_LAP, PO_LAPS, PO_N };
static const uint32_t s_hud_poff[PO_N] = { 0x74u, 0x7Cu, 0x80u, 0x8Cu, 0x94u, 0x48u, 0x48u, 0x50u };
enum { PX_JET, PX_PLACE, PX_LAP, PX_LINE, PX_LINE2, PX_PIECES };
static const uint32_t s_px_need[PX_PIECES] = { 4u, 0x4Cu, 0x54u, LINE_RACE_NEED, LINE_BALL_NEED };
enum { ST_SCORE = 6, ST_PLACE = 8, ST_LAP = 9, ST_ITEM = 12 };
static uint32_t g_esp, g_ecx;
static int s_px_any = 1;
static struct { double multi_until; } s_snap;
static const char *s_hud_reason;
static double t_now = 100;
static int style = 3, hidden, phone_off, row = 1, ran;
static double jsrf_now(void) { return t_now; }
static int hud_skip_style(void) { return style; }
static int recomp_hud_hidden(void) { return hidden; }
static int hud_logging(void) { return 0; }
static void hud_seq_begin(void) {}
static void hud_seq_end(void) {}
static int hud_ptr_ok(uint32_t a, uint32_t need) { return a >= 0x1000u && a + need < sizeof ram; }
static void hud_through(int piece) { (void)piece; ran++; g_esp += 8; }
static const char *encore_env_get(const char *k) { (void)k; return NULL; }
/* the counts a window gives, by window: score, place, lap, item */
enum { MGR = 0x2000, WIN = 0x10000, CAM = 0x1A000, CHR = 0x20000, NODE = 0x30000, STACK = 0x3F000 };
static int32_t count[4][16];
static void stat_fn(void) {}
static recomp_func_t s_stat_fn = stat_fn;
static int32_t hud_stat_call(uint32_t ses, uint32_t id, float *f) { (void)f; return count[(ses - WIN) / 0x1800][id]; }

static int stacked;
static int split_stacked(void) { return stacked; }

#include "split.h"
static void hud_px_through(int piece) { (void)piece; ran++; g_esp += 8; }
int dk_menu_phone_hud_off(void) { return phone_off; }
int dk_menu_split_hud(void) { return row; }
int xbox_hud_read_split(HudSplit *out);
void xbox_hud_split_name(int who, char *out, size_t n);

static int bad;
#define CHECK(x) do { if (!(x)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

/* n players; window i, numbered 40 + i, belongs to the part seat[i]. */
static const int seat[4] = { 2, 0, 3, 1 };
static void players(int n)
{
    int i;
    memset(ram, 0, sizeof ram);
    memset(count, 0, sizeof count);
    memset(&s_split, 0, sizeof s_split);
    MEM32(0x1000) = MGR;
    MEM32(MGR + 0x7868 + 48) = (uint32_t)n;
    for (i = 0; i < n; i++) {
        const uint32_t w = WIN + 0x1800u * (uint32_t)i, c = CAM + 0x200u * (uint32_t)i, p = CHR + 0x1000u * (uint32_t)i;
        MEM32(MGR + 0x98 + 4 * (40 + i)) = w;
        MEM32(MGR + 0x98 + 4 * (60 + i)) = c;
        MEM32(w + 0x16B8) = 60 + (uint32_t)i;
        MEM32(w + 0x16AC) = 0xFFFFFFFFu;
        MEM32(c + 0x24) = p;
        MEM32(c + 0x98) = n == 4 ? (uint32_t)seat[i] : (uint32_t)(n - 1 - i);
        MEM32(p + 0xF98) = 100 + 20 * (uint32_t)i; MEM32(p + 0xF9C) = 200;
        MEM32(p + 0xFA0) = 7 + (uint32_t)i; MEM32(p + 0xFA4) = 30;
        MEM32(p + 0xFBC) = (uint32_t)i;
        count[i][ST_SCORE] = 1000 * (i + 1); count[i][ST_PLACE] = i + 1; count[i][ST_LAP] = 1; count[i][ST_ITEM] = -1;
    }
}
/* One of the core's pieces of window i: 1 left out, 0 the game's. */
static int core(int piece, int i)
{
    const int was = ran;
    g_esp = STACK;
    CHECK(hud_split_piece(piece, NODE, 40 + (uint32_t)i, t_now) == 1);
    CHECK(g_esp == STACK + 8);
    return ran == was;
}
static int side(int piece, int i, uint32_t v, uint32_t laps, uint32_t pass)
{
    const int was = ran;
    memset(ram + NODE, 0, 0x200);
    MEM32(NODE + 0x48) = v; MEM32(NODE + 0x50) = laps;
    MEM32(NODE + (piece == PX_JET ? 0x178 : piece == PX_PLACE ? 0x12C : 0x1F0)) = 40 + (uint32_t)i;
    g_esp = STACK; MEM32(STACK + 4) = pass; g_ecx = NODE;
    CHECK(hud_split_side(piece) == 1);
    CHECK(g_esp == STACK + 8);
    return ran == was;
}
static int line(int piece, float first, uint32_t phase, uint32_t pass)
{
    const int was = ran, ball = piece == PX_LINE2;
    int i;
    memset(ram + NODE, 0, 0x200);
    for (i = 0; i < 4; i++) {
        const uint32_t m = NODE + (ball ? 0x44u + 0x28u * (uint32_t)i : 4u * (uint32_t)i);
        MEM32(m + (ball ? 0x14 : 0xBC)) = i < 3 ? (uint32_t)i + 1 : 0;
        MEMF(m + (ball ? 0x24 : 0x84)) = i < 3 ? first + 0.1f * (float)i : -9;
    }
    MEM32(NODE + (ball ? 0xF8 : 0x108)) = phase;
    if (ball) MEMF(NODE + 0x11C) = -1;
    g_esp = STACK; MEM32(STACK + 4) = pass; g_ecx = NODE;
    if (ball) hud_hook_line2(); else hud_hook_line();
    CHECK(g_esp == STACK + 8);
    return ran == was;
}

int main(void)
{
    HudSplit v;
    char name[16];
    int i, n, p;
    /* one player: not ours to deal with, and nothing said */
    players(1);
    CHECK(!hud_split_piece(HUD_HEALTH, NODE, 40, t_now) && !s_snap.multi_until && !xbox_hud_read_split(&v));
    g_ecx = NODE; CHECK(!hud_split_side(PX_JET) && !hud_split_side(PX_PLACE) && !hud_split_side(PX_LAP));
    CHECK(!line(PX_LINE, 0.2f, 2, 0));
    MEM32(MGR + 0x7868 + 48) = 5; CHECK(!hud_split_piece(HUD_HEALTH, NODE, 40, t_now));
    MEM32(MGR + 0x7868 + 48) = 0; CHECK(!hud_split_piece(HUD_HEALTH, NODE, 40, t_now));
    MEM32(0x1000) = 0; CHECK(!hud_split_piece(HUD_HEALTH, NODE, 40, t_now));
    MEM32(0x1000) = 0x3F000; CHECK(!hud_split_piece(HUD_HEALTH, NODE, 40, t_now));
    /* everybody's, each in the part of the screen the window's camera has */
    for (n = 2; n <= 4; n++) {
        players(n);
        t_now += 10;
        for (i = 0; i < n; i++) {
            CHECK(core(HUD_HEALTH, i) && core(HUD_SPRAY, i) && !core(HUD_GAUGE, i));
            CHECK(side(PX_JET, i, 0, 0, 0) && side(PX_PLACE, i, (uint32_t)i + 1, 0, 0) && side(PX_LAP, i, 2, 3, 0));
        }
        CHECK(s_snap.multi_until > t_now);
        CHECK(xbox_hud_read_split(&v) && v.n == n && !v.line);
        for (i = 0; i < n; i++) {
            const HudSplitSide *s = &v.side[n == 4 ? seat[i] : n - 1 - i];
            CHECK(s->boost && s->cans && s->score && s->place && s->lap && !s->item && s->who == i);
            CHECK(fabsf(s->health - (100 + 20 * i) / 200.0f) < 1e-5f && s->can == 7 + i && s->can_most == 30);
            CHECK(s->points == 1000u * (unsigned)(i + 1) && s->nth == i + 1 && s->lap_now == 2 && s->laps == 3);
        }
        for (; i < 4; i++) CHECK(!v.side[i].boost && !v.side[i].cans);
        /* and gone a moment after the game stops drawing them */
        t_now += 0.09; CHECK(xbox_hud_read_split(&v)); t_now += 0.02; CHECK(!xbox_hud_read_split(&v));
    }
    /* anything that turns it off turns all of it off */
    players(2);
    for (i = 0; i < 5; i++) {
        row = i != 0; style = i == 1 ? 0 : 3; hidden = i == 2; phone_off = i == 3;
        CHECK(core(HUD_HEALTH, 0) == (i == 4) && core(HUD_SPRAY, 1) == (i == 4) && side(PX_JET, 0, 0, 0, 0) == (i == 4));
        CHECK(xbox_hud_read_split(&v) == (i == 4) && line(PX_LINE, 0.2f, 2, 0) == (i == 4));
    }
    /* a piece the window hides, or whose player isn't found, is the game's alone */
    MEM32(WIN + 0x16AC) = 0x7FFFFFFFu; CHECK(!core(HUD_HEALTH, 0) && core(HUD_SPRAY, 0) && core(HUD_HEALTH, 1));
    MEM32(WIN + 0x16AC) = ~0x40000000u; CHECK(!side(PX_JET, 0, 0, 0, 0) && side(PX_PLACE, 0, 1, 0, 0));
    MEM32(WIN + 0x16AC) = ~0x810000u; CHECK(side(PX_JET, 0, 0, 0, 0) && !side(PX_PLACE, 0, 1, 0, 0) && !side(PX_LAP, 0, 1, 3, 0));
    MEM32(WIN + 0x16AC) = ~0u;
    CHECK(!core(HUD_HEALTH, 9) && !core(HUD_HEALTH, 0x1DF4));
    MEM32(CAM + 0x98) = 2; CHECK(!core(HUD_HEALTH, 0) && !side(PX_JET, 0, 0, 0, 0)); MEM32(CAM + 0x98) = 1;
    MEM32(CAM + 0x24) = 4; CHECK(!core(HUD_SPRAY, 0)); MEM32(CAM + 0x24) = CHR;
    MEM32(WIN + 0x16B8) = 0x9999; CHECK(!core(HUD_SPRAY, 0)); MEM32(WIN + 0x16B8) = 60;
    MEM32(CHR + 0xF9C) = 0; CHECK(!core(HUD_HEALTH, 0)); MEM32(CHR + 0xF9C) = 200;
    MEM32(CHR + 0xFA0) = ~0u; CHECK(!core(HUD_SPRAY, 0)); MEM32(CHR + 0xFA0) = 7;
    /* the counts must be what the window's own say */
    CHECK(!side(PX_PLACE, 0, 3, 0, 0) && !side(PX_PLACE, 0, 0, 0, 0) && !side(PX_LAP, 0, 4, 3, 0) && !side(PX_LAP, 0, 1, 0, 0));
    count[0][ST_SCORE] = -1; CHECK(!side(PX_JET, 0, 0, 0, 0)); count[0][ST_SCORE] = 5;
    CHECK(!side(PX_JET, 0, 0, 0, 4));                      /* another pass of the draw */
    s_stat_fn = 0; CHECK(!side(PX_JET, 0, 0, 0, 0) && !core(HUD_BOOST, 0)); s_stat_fn = stat_fn;
    /* the slot: empty goes, a pickup known goes on the tape, anything else stays the game's */
    memset(ram + NODE, 0, 0x100);
    MEM32(NODE + 0x74) = MEM32(NODE + 0x7C) = MEM32(NODE + 0x80) = ~0u; MEM32(NODE + 0x8C) = 2; MEMF(NODE + 0x94) = 1;
    CHECK(core(HUD_BOOST, 0) && xbox_hud_read_split(&v) && !v.side[1].item);
    MEM32(NODE + 0x74) = MEM32(NODE + 0x7C) = 4; count[0][ST_ITEM] = 4; MEMF(NODE + 0x94) = 0.5f;
    CHECK(core(HUD_BOOST, 0) && xbox_hud_read_split(&v) && v.side[1].item && v.side[1].pickup == 4 && v.side[1].pickup_fade == 0.5f && !v.side[0].item);
    MEM32(NODE + 0x8C) = 8; MEM32(NODE + 0x80) = 7;
    CHECK(core(HUD_BOOST, 0) && xbox_hud_read_split(&v) && v.side[1].pickup == 7 && v.side[1].pickup_spin && v.side[1].pickup_fade == 1);
    MEM32(NODE + 0x8C) = 2; MEM32(NODE + 0x7C) = 1; count[0][ST_ITEM] = 1; CHECK(!core(HUD_BOOST, 0));
    MEM32(NODE + 0x7C) = 4; count[0][ST_ITEM] = 4; MEMF(NODE + 0x94) = 77; CHECK(!core(HUD_BOOST, 0));
    s_px_any = 0; CHECK(!core(HUD_BOOST, 0)); s_px_any = 1;
    /* the names */
    xbox_hud_split_name(0, name, sizeof name); CHECK(name[0]);
    xbox_hud_split_name(-1, name, sizeof name); CHECK(!name[0]);
    MEM32(CHR + 0xFBC) = 0x12345; CHECK(core(HUD_SPRAY, 0) && xbox_hud_read_split(&v) && v.side[1].who == -1);
    /* how far each has got: with the cassette up, under way, and everybody on it */
    for (p = PX_LINE; p <= PX_LINE2; p++) {
        t_now += 10;
        CHECK(!line(p, 0.2f, 2, 0));
        CHECK(core(HUD_SPRAY, 0) && line(p, 0.2f, 2, 0) && xbox_hud_read_split(&v) && v.line);
        CHECK(v.kind[0] == 1 && v.kind[2] == 3 && !v.kind[3] && fabsf(v.at[2] - 0.4f) < 1e-5f && v.ball < 0);
        CHECK(!line(p, 0.2f, 1, 0) && !line(p, 0.2f, 2, 4) && !line(p, 0.95f, 2, 0) && !line(p, -0.1f, 2, 0) && !line(p, NAN, 2, 0));
        CHECK(line(p, 0.83f, 2, 0) && xbox_hud_read_split(&v) && v.at[2] == 1);
    }
    /* words across the screen: two have the cassette at the bottom, three it steps aside */
    hud_split_words(); CHECK(xbox_hud_read_split(&v) && !v.stacked);
    stacked = 1; CHECK(!xbox_hud_read_split(&v) && !v.stacked); t_now += 0.11;      /* stacked, it is in the middle too */
    CHECK(core(HUD_SPRAY, 0) && xbox_hud_read_split(&v) && v.stacked);
    players(3); CHECK(core(HUD_SPRAY, 0) && xbox_hud_read_split(&v) && !v.stacked); stacked = 0;
    players(3); CHECK(core(HUD_SPRAY, 0) && xbox_hud_read_split(&v));
    hud_split_words(); CHECK(!xbox_hud_read_split(&v));
    t_now += 0.11; CHECK(core(HUD_SPRAY, 0) && xbox_hud_read_split(&v));
    players(1); s_split.aside = 0; hud_split_words(); CHECK(!s_split.aside);
    if (!bad) printf("hud_split: all hold\n");
    return bad != 0;
}
