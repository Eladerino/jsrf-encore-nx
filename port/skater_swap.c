/* Change skater from anywhere in the streets (skater_swap.h). */
#include <stdio.h>
#include <string.h>
#include "skater_swap.h"
#include "xbox_memory_layout.h"

/* recomp_manual.c: forget the menu stage key and the object 9 it
 * was read from (review 3, dbf16aa). Weak, so the host tests that
 * link this file on its own are unaffected. */
extern void stage_key_forget(void) __attribute__((weak));

/* The game keeps the walls' state in the save as its pause screen opens, and
 * reads it back as the area starts again (sub_0003E930 on the tag manager).
 * recomp_manual.c calls it; weak for the host tests. */
extern void skater_swap_keep_walls(void) __attribute__((weak));

/* The game manager: its objects by id, then its numbered variables. */
#define GM_PTR            0x0022FCE0u
#define GM_OBJECTS        0x98u
#define GM_OBJECT_COUNT   0x1DF4u
#define GM_VARS           0x7868u
#define OBJ_DRIVER        0x0Cu      /* player one's pad-to-skater manager */
#define OBJ_PAUSE         0x1167u
#define VAR_SKATER        0x0Du
#define VAR_CHOSEN        0x1ACu     /* the skater a pick on the change page names */
#define VAR_SPOT          0x198u     /* the change spot stood on, or -1 */
#define VAR_PAUSE_KIND    0x1B3u
#define VAR_COUNTDOWN     0x1B4u
#define PAUSE_FULL        0x80000000u
#define PAUSE_RACE        0x40000000u
#define PAUSE_AT_SPOT     1u         /* adds Change Player and Save */

/* The mission object. */
#define FLOW_SPAN         0x1070u
#define FLOW_MISSION      0x58u
#define FLOW_STATE        0x5Cu
#define FLOW_BUSY         0x1038u
#define FLOW_PAD          0x103Cu
#define FLOW_BIN          0x1040u
#define MISSION_TITLE     0x5Au
#define ST_PLAY           15u
#define ST_OPEN_PAUSE     109u
#define ST_PAUSED         110u
#define ST_CHANGE_FIRST   111u       /* a skater was picked */
#define ST_CHANGE_LAST    118u

/* The mission's data: flags, and the places a skater can start from. */
#define BIN_FLAGS         0x08u
#define BIN_CAN_PAUSE     0x38000000u
#define BIN_PLACES        0x3Cu
#define BIN_PLACE_COUNT   0x40u
#define PLACE_SIZE        0x2Cu
#define PLACE_START       0u         /* appear here */
#define PLACE_START_RIDE  2u         /* appear here and ride to its end point */
#define PLACE_POS         0x08u
#define PLACE_ANGLES      0x14u

/* Tags. A change spot has a second volume, the one the skater stands in. */
#define TAG_LIST          (0x002314B0u + 0x808u)
#define TAG_SPAN          0x110u
#define TAG_INDEX         0xBCu
#define TAG_IS_SPOT       0xE4u
#define TAG_STAND_VOLUME  0xF8u
#define TAG_NEXT          0x10Cu

#define DRV_CLASS         0x001CD570u
#define DRV_PORT          0x8ACu
#define DRV_MODE          0x8B4u     /* 0: the pad moves the skater */
#define DRV_SKATER        0x8D4u
#define PORT_ANY          4u
#define PORT_ACTIVE       0x00251F20u
#define PORT_HANDLE(p)    (0x00251DE8u + 0x40u * (p) + 0x34u)

#define CHR_POS           0xCA4u
#define CHR_ANGLE_Y       0xCC0u
#define CHR_MOVE          0xE50u
#define CHR_GROUND_OBJECT 0xA8Cu
#define MOVE_SKATE        1u
#define MOVE_HANDPLANT    7u
#define MOVE_CLIMB        12u

#define SAVE_SKATERS      (0x001EFFB0u + 0x14u)
#define SAVE_BACK_MISSION (0x001EFFB0u + 0x08u)
#define SAVE_BACK_PLACE   (0x001EFFB0u + 0x0Cu)
#define FLOW_NUMBER       0x50u      /* the mission's number in its chapter: CMission::idDigits34,
                                      * what the pause screen's opening saves (0x5BB90); +0x54 is the
                                      * NEXT mission's number and can name another area */

#define PAUSE_CLASS       0x001CCD18u
#define PAUSE_CURSORS     0xA0u
#define PAUSE_PAGE0       0xA4u
#define PAUSE_MODE        0x454u
#define PAUSE_PAGE        0x458u
#define ITEM_SIZE         0x20u
#define ITEM_ENABLED      0x08u

enum { IDLE, OPENING, PAUSED, CHANGING };

static volatile int s_asked;            /* 0 none, 1 the screen, 2 + n skater n */
static volatile uint32_t s_have;
static volatile int s_me = -1;
static volatile int s_ready;

static struct {
    int state;
    double until;                        /* a request waits until then; 0: none */
    int want;                            /* and what it was for, as in s_asked */
    uint32_t flow, flow_state;           /* as last seen, and since when */
    double since;
    int stood;                           /* pos and angle hold solid ground */
    uint8_t pos[12];
    uint32_t angle;
    uint32_t from, mission, spot;        /* the change under way */
    uint32_t prev_spot, prev_kind;
    int forced;                          /* not at a real spot: undo what was set */
    int have_lent;
    uint8_t own[PLACE_SIZE], lent[PLACE_SIZE];
} S;

static uint32_t rd(const uint8_t *m, uint32_t at) { uint32_t v; memcpy(&v, m + at, 4); return v; }
static void wr(uint8_t *m, uint32_t at, uint32_t v) { memcpy(m + at, &v, 4); }

static uint32_t manager(const uint8_t *m)
{
    uint32_t gm = rd(m, GM_PTR);
    return xbox_guest_span(gm, GM_VARS + 4u * 0x800u) ? gm : 0;
}
static uint32_t var(uint32_t gm, uint32_t i) { return gm + GM_VARS + 4u * i; }
static uint32_t object(const uint8_t *m, uint32_t gm, uint32_t id, uint32_t span)
{
    uint32_t p = id < GM_OBJECT_COUNT ? rd(m, gm + GM_OBJECTS + 4u * id) : 0;
    return xbox_guest_span(p, span) ? p : 0;
}

int skater_swap_current(const uint8_t *mem, uint32_t *id)
{
    uint32_t gm;
    if (!mem || !id || !(gm = manager(mem))) return 0;
    *id = rd(mem, var(gm, VAR_SKATER));
    return 1;
}

static uint32_t mission_bin(const uint8_t *m, uint32_t flow)
{
    uint32_t bin = rd(m, flow + FLOW_BIN);
    return xbox_guest_span(bin, 0x200u) ? bin : 0;
}
/* The record of start place i, or 0. */
static uint32_t place(const uint8_t *m, uint32_t bin, uint32_t i)
{
    uint32_t list = rd(m, bin + BIN_PLACES), n = rd(m, bin + BIN_PLACE_COUNT);
    if (n > 0x1000u || i >= n || list <= bin || !xbox_guest_span(list, n * PLACE_SIZE)) return 0;
    return list + i * PLACE_SIZE;
}
static int place_is_start(const uint8_t *m, uint32_t rec)
{
    return rec && (rd(m, rec) == PLACE_START || rd(m, rec) == PLACE_START_RIDE);
}

/* The number of an area's change spot. An area with none is one the game
 * never lets a skater change in, and stays that way. */
static uint32_t find_spot(const uint8_t *m, uint32_t bin)
{
    uint32_t t = rd(m, TAG_LIST), best = 0xFFFFFFFFu, i;
    int guard;
    for (guard = 0; guard < 1024 && xbox_guest_span(t, TAG_SPAN); guard++, t = rd(m, t + TAG_NEXT)) {
        if (!rd(m, t + TAG_IS_SPOT) || !rd(m, t + TAG_STAND_VOLUME)) continue;
        i = rd(m, t + TAG_INDEX);
        if (i < best && place_is_start(m, place(m, bin, i))) best = i;
    }
    return best;
}

typedef struct { uint32_t gm, bin, port, skater; } Scene;

static int scene_read(const uint8_t *m, uint32_t flow, Scene *s)
{
    uint32_t drv;
    s->gm = manager(m);
    s->bin = mission_bin(m, flow);
    if (!s->gm || !s->bin) return 0;
    drv = object(m, s->gm, OBJ_DRIVER, DRV_SKATER + 4u);
    if (!drv || rd(m, drv) != DRV_CLASS || rd(m, drv + DRV_MODE) != 0) return 0;
    s->port = rd(m, drv + DRV_PORT);
    if (s->port == PORT_ANY) s->port = rd(m, PORT_ACTIVE);
    s->skater = object(m, s->gm, rd(m, drv + DRV_SKATER), 0xFC0u);
    return s->port < 4u && s->skater;
}

/* The game's own conditions for START to open the full pause screen, and
 * ours: no race or test run, on their feet, and someone to change to. */
static int allowed(const uint8_t *m, uint32_t flow, const Scene *s)
{
    uint32_t kind = rd(m, var(s->gm, VAR_PAUSE_KIND));
    uint32_t move = rd(m, s->skater + CHR_MOVE), me = rd(m, var(s->gm, VAR_SKATER));
    if (rd(m, flow + FLOW_MISSION) == MISSION_TITLE || rd(m, flow + FLOW_BUSY)) return 0;
    if (!(rd(m, s->bin + BIN_FLAGS) & BIN_CAN_PAUSE)) return 0;
    if (!(kind & PAUSE_FULL) || (kind & PAUSE_RACE) || rd(m, var(s->gm, VAR_COUNTDOWN))) return 0;
    if (rd(m, s->gm + GM_OBJECTS + 4u * OBJ_PAUSE)) return 0;
    if (!rd(m, PORT_HANDLE(s->port))) return 0;      /* the pad is unplugged */
    if (move < MOVE_SKATE || (move > MOVE_HANDPLANT && move != MOVE_CLIMB)) return 0;
    return me < 32u && (rd(m, SAVE_SKATERS) & ~(1u << me)) != 0;
}

static void note_ground(const uint8_t *m, const Scene *s)
{
    uint32_t on = rd(m, s->skater + CHR_GROUND_OBJECT);
    if (rd(m, s->skater + CHR_MOVE) != MOVE_SKATE) return;
    if (on != 0 && on != 0xFFFFFFFFu) return;        /* a car or a lift: gone after the reload */
    memcpy(S.pos, m + s->skater + CHR_POS, sizeof S.pos);
    S.angle = rd(m, s->skater + CHR_ANGLE_Y);
    S.stood = 1;
}

/* Put the borrowed place into the change spot's record. Only ever over the
 * record's own bytes: the new mission may have read its data afresh, and
 * anything else there is not the record. */
static void lend(uint8_t *m, uint32_t flow)
{
    uint32_t bin = mission_bin(m, flow), rec = bin ? place(m, bin, S.spot) : 0;
    if (S.have_lent && rec && !memcmp(m + rec, S.own, PLACE_SIZE)) memcpy(m + rec, S.lent, PLACE_SIZE);
}
static void take_back(uint8_t *m, uint32_t flow)
{
    uint32_t bin = mission_bin(m, flow), rec = bin ? place(m, bin, S.spot) : 0;
    if (S.have_lent && rec && !memcmp(m + rec, S.lent, PLACE_SIZE)) memcpy(m + rec, S.own, PLACE_SIZE);
    S.have_lent = 0;
}

/* Pick the place to come back to: theirs, in the change spot's own record. */
static int borrow(uint8_t *m, uint32_t flow, const Scene *s)
{
    uint32_t kind = rd(m, var(s->gm, VAR_PAUSE_KIND)), rec;
    S.from = flow;
    S.mission = rd(m, flow + FLOW_MISSION);
    S.prev_kind = kind;
    S.prev_spot = rd(m, var(s->gm, VAR_SPOT));
    S.have_lent = 0;
    S.forced = !((kind & PAUSE_AT_SPOT) && place_is_start(m, place(m, s->bin, S.prev_spot)));
    S.spot = S.forced ? find_spot(m, s->bin) : S.prev_spot;
    if (S.spot == 0xFFFFFFFFu) return 0;
    rec = place(m, s->bin, S.spot);
    if (S.forced && S.stood) {
        memcpy(S.own, m + rec, PLACE_SIZE);
        memcpy(S.lent, S.own, PLACE_SIZE);
        wr(S.lent, 0, PLACE_START);
        memcpy(S.lent + PLACE_POS, S.pos, sizeof S.pos);
        wr(S.lent, PLACE_ANGLES, 0);
        wr(S.lent, PLACE_ANGLES + 4u, S.angle);
        wr(S.lent, PLACE_ANGLES + 8u, 0);
        S.have_lent = 1;
    }
    return 1;
}
static const char *back_to(void)
{ return !S.forced ? " (standing on it)" : S.stood ? ", back to where they stood" : ", back to the spot"; }

static void open_screen(uint8_t *m, uint32_t flow, const Scene *s, double now)
{
    if (!borrow(m, flow, s)) return;
    wr(m, var(s->gm, VAR_PAUSE_KIND), S.prev_kind | PAUSE_AT_SPOT);
    wr(m, var(s->gm, VAR_SPOT), S.spot);
    wr(m, flow + FLOW_PAD, s->port);
    wr(m, flow + FLOW_STATE, ST_OPEN_PAUSE);
    S.state = OPENING;
    fprintf(stderr, "[SKATER] t=%.1f mission %08X: Change Player asked for, by spot %u%s\n", now, S.mission,
            S.spot, back_to());
}

/* What the pause screen's opening keeps for the way back (sub_0005BB90) and
 * what a pick on its page says (sub_00078CC0), then the chain's first state. */
static void change_to(uint8_t *m, uint32_t flow, const Scene *s, uint32_t id, double now)
{
    uint32_t me = rd(m, var(s->gm, VAR_SKATER));
    if (id >= 24u || id == me || !(rd(m, SAVE_SKATERS) >> id & 1u)) return;
    if (!borrow(m, flow, s)) return;
    wr(m, var(s->gm, VAR_SPOT), S.spot);
    wr(m, flow + FLOW_PAD, s->port);
    wr(m, SAVE_BACK_MISSION, rd(m, flow + FLOW_NUMBER));
    wr(m, SAVE_BACK_PLACE, S.spot);
    if (skater_swap_keep_walls) skater_swap_keep_walls();
    wr(m, var(s->gm, VAR_CHOSEN), id);
    wr(m, flow + FLOW_STATE, ST_CHANGE_FIRST);
    S.state = CHANGING;
    lend(m, flow);
    fprintf(stderr, "[SKATER] t=%.1f mission %08X: skater %u to %u, with no screen, by spot %u%s\n", now, S.mission,
            me, id, S.spot, back_to());
}

/* Nothing was picked: the game's word for "not at a change spot" again. */
static void undo(uint8_t *m)
{
    uint32_t gm = manager(m);
    S.state = IDLE;
    S.have_lent = 0;
    if (!S.forced || !gm) return;
    wr(m, var(gm, VAR_SPOT), S.prev_spot);
    if (!(S.prev_kind & PAUSE_AT_SPOT))
        wr(m, var(gm, VAR_PAUSE_KIND), rd(m, var(gm, VAR_PAUSE_KIND)) & ~PAUSE_AT_SPOT);
}

static void follow_change(uint8_t *m, uint32_t flow, uint32_t st, double now)
{
    Scene s;
    if (rd(m, flow + FLOW_MISSION) != S.mission) {
        /* Somewhere else altogether: the old data may be gone, so leave it. */
        S.state = IDLE;
        S.have_lent = 0;
        return;
    }
    if (flow == S.from || st < ST_PLAY) { lend(m, flow); return; }
    /* The skater is made while the mission starts, from a copy of the
     * record, so once one is on its feet the record is done with. */
    if (st != ST_PLAY || !scene_read(m, flow, &s)) return;
    take_back(m, flow);
    if (S.forced && !(rd(m, var(s.gm, VAR_PAUSE_KIND)) & PAUSE_AT_SPOT))
        wr(m, var(s.gm, VAR_SPOT), 0xFFFFFFFFu);
    S.state = IDLE;
    /* Review 3 (dbf16aa): the old skater's object 9 is torn down
     * by this swap; the stage key read from it must not outlive
     * it. */
    if (stage_key_forget) stage_key_forget();
    fprintf(stderr, "[SKATER] t=%.1f skater %u in play\n", now, rd(m, var(s.gm, VAR_SKATER)));
}

int skater_swap_ready(void) { return __atomic_load_n(&s_ready, __ATOMIC_ACQUIRE); }

void skater_swap_request(void)
{
    /* The step stops while the game's pause screen is up: a press there
     * would otherwise be kept until it closes. */
    if (skater_swap_ready()) __atomic_store_n(&s_asked, 1, __ATOMIC_RELEASE);
}

void skater_swap_to(int id)
{
    if (id >= 0 && id < 24 && skater_swap_ready()) __atomic_store_n(&s_asked, 2 + id, __ATOMIC_RELEASE);
}

uint32_t skater_swap_have(void) { return __atomic_load_n(&s_have, __ATOMIC_ACQUIRE); }
int skater_swap_me(void) { return __atomic_load_n(&s_me, __ATOMIC_ACQUIRE); }

uint32_t skater_swap_object(const uint8_t *m, uint32_t flow)
{
    Scene s;
    return xbox_guest_span(flow, FLOW_SPAN) && scene_read(m, flow, &s) ? s.skater : 0;
}

static int changing_state(uint32_t st) { return st >= ST_CHANGE_FIRST && st <= ST_CHANGE_LAST; }

void skater_swap_step(uint8_t *m, uint32_t flow, double now, int pad_down)
{
    Scene s;
    uint32_t st;
    int ok = 0, asked = __atomic_exchange_n(&s_asked, 0, __ATOMIC_ACQ_REL);
    if (asked) { S.want = asked; S.until = now + SKATER_SWAP_WAIT; }
    if (!xbox_guest_span(flow, FLOW_SPAN)) return;
    st = rd(m, flow + FLOW_STATE);
    if (flow != S.flow || st != S.flow_state) {
        if (flow != S.flow) S.stood = 0;
        S.flow = flow;
        S.flow_state = st;
        S.since = now;
    }
    if (S.state == OPENING || S.state == PAUSED) {
        if (flow == S.from && changing_state(st)) S.state = CHANGING;
        else if (flow == S.from && (st == ST_OPEN_PAUSE || st == ST_PAUSED)) return;
        else undo(m);
    }
    if (S.state == CHANGING) { S.until = 0; follow_change(m, flow, st, now); return; }

    if (st == ST_PLAY && scene_read(m, flow, &s)) {
        uint32_t me = rd(m, var(s.gm, VAR_SKATER));
        note_ground(m, &s);
        __atomic_store_n(&s_have, rd(m, SAVE_SKATERS) & 0xFFFFFFu, __ATOMIC_RELEASE);
        __atomic_store_n(&s_me, me < 24u ? (int)me : -1, __ATOMIC_RELEASE);
        ok = now - S.since >= 1.0 && allowed(m, flow, &s) && find_spot(m, s.bin) != 0xFFFFFFFFu;
    }
    __atomic_store_n(&s_ready, ok, __ATOMIC_RELEASE);
    if (S.until == 0) return;
    if (now > S.until) {
        S.until = 0;
        fprintf(stderr, "[SKATER] t=%.1f no safe moment came: not opened\n", now);
    } else if (ok && !pad_down) {
        S.until = 0;
        if (S.want >= 2) change_to(m, flow, &s, (uint32_t)S.want - 2u, now);
        else open_screen(m, flow, &s, now);
    }
}

uint32_t skater_swap_after(uint8_t *m, uint32_t flow)
{
    uint32_t gm, p, cur, items, st;
    if (!xbox_guest_span(flow, FLOW_SPAN)) return 0;
    st = rd(m, flow + FLOW_STATE);
    /* While the game's pause screen or a scene is up this update may not run
     * again until it closes, so the menu's row has to dim now. */
    if (st != ST_PLAY) __atomic_store_n(&s_ready, 0, __ATOMIC_RELEASE);
    if (S.state == PAUSED && flow == S.from && changing_state(st)) {
        S.state = CHANGING;
        lend(m, flow);
    }
    if (S.state != OPENING || flow != S.from) return 0;
    if (st != ST_PAUSED) { undo(m); return 0; }
    S.state = PAUSED;
    gm = manager(m);
    p = gm ? object(m, gm, OBJ_PAUSE, 0x45Cu) : 0;
    if (!p || rd(m, p) != PAUSE_CLASS || rd(m, p + PAUSE_MODE) != 1u || rd(m, p + PAUSE_PAGE) != 0) return 0;
    cur = rd(m, p + PAUSE_CURSORS);
    items = rd(m, p + PAUSE_PAGE0);
    if (!xbox_guest_span(cur, 0x10u) || !xbox_guest_span(items, 4u * ITEM_SIZE)) return 0;
    /* The game saves at its change spots only, and this is not one. */
    if (S.forced) wr(m, items + ITEM_SIZE + ITEM_ENABLED, 0);
    if (!rd(m, items + ITEM_ENABLED)) return 0;
    wr(m, cur + 8u, 0);
    return p;
}
