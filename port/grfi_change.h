/* Change graffiti from anywhere (grfi_change.h).
 *
 * The pure half of CHANGE GRAFFITI (Handoffs row 1080; the spec is
 * CHANGE-GRAFFITI-ANYWHERE-SPEC-2026-12-24.md in the lane record).
 * The wiring in recomp_manual.c supplies the guest side through the
 * same shapes S3 (REMOVE IMPORTED TAG) ships: the slot accessors as
 * guest calls with the save object in ECX, the importer's save
 * probe, the ledger. Everything here is host-tested
 * (tests/grfi_change).
 *
 * There is no single "current graffiti" in the game: the equip
 * state is two parallel grids on the save object (data_001EFFB0),
 * int[2][4][5] each -- a design index at +0x6F58 and a source flag
 * at +0x6FF8 -- indexed [page][row][column], the columns being the
 * five size classes SS, S, M, L, XL. The player's own cells are
 * page 0, row 0: the same five cells the game's own graffiti
 * screen writes on exit (func_00125100). A pick is the pair
 * (value, flag): flag 0 names a stock design by its global index
 * (group * 28 + item, group being the size class; func_0003A2B0
 * tests bit group * 28 + item of the unlock set at save +0xF8),
 * flag 1 names a saved design by its slot (the builder loads the
 * GRAFFITI<slot+1> save instead). The game makes its tag sheets
 * from the cells only as it loads (object 7 action 25, behind the
 * loading screen), which is not a thing to start in play (review 4),
 * so the wiring writes the cell and then puts the design into the
 * live sheet itself (grfi_live.h): the walls show it at once.
 * The grids are the save object's own memory, so the change is kept
 * when the game next saves, like a change made on its own screen.
 * The rebuild_owed helpers below are no longer used by the wiring.
 */
#ifndef JSRF_GRFI_CHANGE_H
#define JSRF_GRFI_CHANGE_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "graffiti_import.h"   /* grfi_tag_name, grfi_kind_label,
                                * GRFI_KIND_COUNT, GRFI_SLOTS */

/* One equip cell's content: a design index and its source flag. */
typedef struct { int value; int custom; } grfi_pick;

#define GRFI_CHANGE_CLASSES   GRFI_KIND_COUNT   /* the five sizes */
#define GRFI_CHANGE_PER_CLASS 28                /* stock per class */

/* The unlock set's own test (func_0003A2B0): bit cls * 28 + item
 * of the 256 bits at save +0xF8. */
static int grfi_change_stock_unlocked(const uint32_t bits[8],
                                      int cls, int item)
{
    unsigned idx;
    if (cls < 0 || cls >= GRFI_CHANGE_CLASSES ||
        item < 0 || item >= GRFI_CHANGE_PER_CLASS)
        return 0;
    idx = (unsigned)(cls * GRFI_CHANGE_PER_CLASS + item);
    return (bits[idx >> 5] >> (idx & 31u)) & 1u;
}

/* A stock design's global index: the value a flag-0 cell holds. */
static int grfi_change_stock_value(int cls, int item)
{
    return cls * GRFI_CHANGE_PER_CLASS + item;
}

/* One saved design the probe found, as the list needs it: its
 * slot, the size class its own header byte declares, and whether
 * the importer ledger knows it (an imported tag). */
typedef struct { int slot; int kind; int imported; } grfi_change_saved;

/* Build one size class's pick list, in the game's own order:
 * the class's unlocked stock designs by item, then its saved
 * designs by slot. Returns the count stored in out (at most max). */
static int grfi_change_build_list(int cls, const uint32_t bits[8],
                                  const grfi_change_saved *saved,
                                  int nsaved, grfi_pick *out, int max)
{
    int n = 0, i;
    if (cls < 0 || cls >= GRFI_CHANGE_CLASSES || !out || max <= 0)
        return 0;
    for (i = 0; i < GRFI_CHANGE_PER_CLASS; i++) {
        if (!grfi_change_stock_unlocked(bits, cls, i)) continue;
        if (n < max) {
            out[n].value = grfi_change_stock_value(cls, i);
            out[n].custom = 0;
        }
        n++;
    }
    /* By slot, whatever order the probe results arrived in:
     * scan the slot space and take each slot's entry as it
     * comes up. */
    {
        int slot;
        for (slot = 0; slot < GRFI_SLOTS; slot++) {
            for (i = 0; i < nsaved; i++) {
                if (!saved || saved[i].slot != slot ||
                    saved[i].kind != cls)
                    continue;
                if (n < max) {
                    out[n].value = slot;
                    out[n].custom = 1;
                }
                n++;
                break;
            }
        }
    }
    return n < max ? n : max;
}

/* A pick's place in a built list, or -1. Identity is the pair:
 * a stock index and a slot number can coincide numerically and
 * are different designs. */
static int grfi_change_find(const grfi_pick *list, int n, grfi_pick pick)
{
    int i;
    for (i = 0; i < n; i++)
        if (list[i].value == pick.value && list[i].custom == pick.custom)
            return i;
    return -1;
}

/* A pick's short name, as the lists show it: a stock design by
 * its number within its size ("No. 12" -- the game's own grid
 * position, item + 1), a saved design by its save name. */
static void grfi_change_pick_label(grfi_pick p, int cls,
                                   char *buf, size_t n)
{
    if (p.custom) {
        grfi_tag_name(p.value, buf, n);
    } else {
        snprintf(buf, n, "No. %d",
                 p.value - cls * GRFI_CHANGE_PER_CLASS + 1);
    }
}

/* A pick's description without its size: "stock No. 12" for a
 * stock design, "GRAFFITI042 (saved 41)" for a saved one. */
static void grfi_change_pick_tail(grfi_pick p, int cls,
                                  char *buf, size_t n)
{
    char name[24];
    grfi_change_pick_label(p, cls, name, sizeof name);
    if (p.custom)
        snprintf(buf, n, "%s (saved %d)", name, p.value);
    else
        snprintf(buf, n, "stock %s", name);
}

/* A pick's full description, for the log line the spec names
 * ("S stock No. 12 -> GRAFFITI042 (saved 41)"): the size class,
 * then the design. */
static void grfi_change_pick_describe(grfi_pick p, int cls,
                                      char *buf, size_t n)
{
    char tail[40];
    grfi_change_pick_tail(p, cls, tail, sizeof tail);
    snprintf(buf, n, "%s %s", grfi_kind_label[cls], tail);
}

/* The two grids, as a dummy save object for the host tests (the
 * wiring reads and writes the real ones through the game's own
 * accessors; the model here is what those calls mean). */
typedef struct { int value[2][4][5]; int custom[2][4][5]; } grfi_change_grids;

/* Land a pick: the player's cell for its size only -- page 0,
 * row 0, the column of the size class. Nothing else in either
 * grid is touched: rows 1..3 are preset-owned (the rebuild's own
 * refill handles them, as on the stock screen's exit) and page 1
 * is the versus side. */
static void grfi_change_apply(grfi_change_grids *g, int cls, grfi_pick p)
{
    if (!g || cls < 0 || cls >= GRFI_CHANGE_CLASSES) return;
    g->value[0][0][cls] = p.value;
    g->custom[0][0][cls] = p.custom;
}

/* ---- the safe-moment gates --------------------------------------
 * The step lands a confirmed change only when every gate holds,
 * in one step: the two accessor writes and the rebuild start are
 * never split across moments. The gates are the spec's: S3's
 * standing gates (guest ready, the accessors linked, importer and
 * removal not running, no list scan in flight, the game's own
 * graffiti screen not open), the play context (in play, not a
 * race, Test Run or scene), and the moment itself (no spray
 * sequence active, so a wall half done keeps one design; object 7
 * idle, so no load reads the cells or the sheets under the write;
 * the design read from the drive). Nothing here moves the skater or
 * runs the game's code beyond the accessors, so a rail, a jump or a
 * button held is no reason to wait. */
enum {
    GRFI_GATE_GUEST     = 1u << 0,   /* guest ready */
    GRFI_GATE_ACCESSORS = 1u << 1,   /* the four accessors linked */
    GRFI_GATE_IMPORTER  = 1u << 2,   /* importer / repair running */
    GRFI_GATE_REMOVAL   = 1u << 3,   /* a removal is latched */
    GRFI_GATE_SCAN      = 1u << 4,   /* a list scan is in flight */
    GRFI_GATE_SCREEN    = 1u << 5,   /* the graffiti screen is open */
    GRFI_GATE_INPLAY    = 1u << 6,   /* not in play (title, menus) */
    GRFI_GATE_RACE      = 1u << 7,   /* a race, Test Run or scene */
    GRFI_GATE_SPRAY     = 1u << 8,   /* a spray sequence is active */
    GRFI_GATE_OBJ7      = 1u << 9,   /* object 7 is busy */
    GRFI_GATE_READ      = 1u << 10   /* the design is still being read */
};

typedef struct {
    int guest_ready;
    int accessors_linked;
    int importer_running;
    int removal_pending;
    int scan_in_flight;
    int screen_open;
    int in_play;
    int race_or_scene;
    int spray_active;
    int obj7_idle;
    int design_read;
} grfi_change_env;

/* The bitmask of gates NOT holding (0 = the moment is safe). */
static uint32_t grfi_change_gates_missing(const grfi_change_env *e)
{
    uint32_t m = 0;
    if (!e) return 0x7FFu;
    if (!e->guest_ready)      m |= GRFI_GATE_GUEST;
    if (!e->accessors_linked) m |= GRFI_GATE_ACCESSORS;
    if (e->importer_running)  m |= GRFI_GATE_IMPORTER;
    if (e->removal_pending)   m |= GRFI_GATE_REMOVAL;
    if (e->scan_in_flight)    m |= GRFI_GATE_SCAN;
    if (e->screen_open)       m |= GRFI_GATE_SCREEN;
    if (!e->in_play)          m |= GRFI_GATE_INPLAY;
    if (e->race_or_scene)     m |= GRFI_GATE_RACE;
    if (e->spray_active)      m |= GRFI_GATE_SPRAY;
    if (!e->obj7_idle)        m |= GRFI_GATE_OBJ7;
    if (!e->design_read)      m |= GRFI_GATE_READ;
    return m;
}

/* ---- the request -------------------------------------------------
 * A confirmed pick waits for its safe moment, skater_swap's
 * shape: SKATER_SWAP_WAIT's 3 seconds, no longer -- a change
 * asked for before a scene should not land half a minute later.
 * A wall being sprayed and a slow drive end by themselves, so for
 * those alone it waits up to GRFI_CHANGE_LIMIT.
 * If no safe moment comes the request lapses whole: the writes
 * and the rebuild start are one gated step, so nothing is ever
 * half-applied. The one exception is the rebuild start itself:
 * the stock screen retries func_000256A0 until object 7 takes
 * it (its state 0x18), so a start refused at the landing moment
 * (the grid already written) is owed, and retried whenever
 * object 7 is next idle -- the game's own choreography, not a
 * second change. */
#define GRFI_CHANGE_WAIT 3.0
#define GRFI_CHANGE_LIMIT 20.0
#define GRFI_GATE_PATIENT (GRFI_GATE_SPRAY | GRFI_GATE_READ)

typedef struct {
    int active;          /* a pick is waiting for its moment */
    int cls;             /* the size class being changed */
    grfi_pick pick;      /* what it changes to */
    double deadline;     /* arm time + GRFI_CHANGE_WAIT */
    double limit;        /* arm time + GRFI_CHANGE_LIMIT */
    int rebuild_owed;    /* landed, but the rebuild start was refused */
} grfi_change_req;

enum { GRFI_STEP_WAIT, GRFI_STEP_LAND, GRFI_STEP_LAPSE, GRFI_STEP_START };

static void grfi_change_req_arm(grfi_change_req *r, int cls,
                                grfi_pick pick, double now)
{
    if (!r) return;
    r->cls = cls;
    r->pick = pick;
    r->deadline = now + GRFI_CHANGE_WAIT;
    r->limit = now + GRFI_CHANGE_LIMIT;
    r->rebuild_owed = 0;
    r->active = 1;
}

/* One step of a waiting request: LAND when every gate holds,
 * LAPSE once the deadline has passed (checked first only when
 * the moment is not safe -- a safe moment exactly at the
 * deadline still lands), WAIT otherwise. LAND and LAPSE retire
 * the request. */
static int grfi_change_req_step(grfi_change_req *r, double now,
                                uint32_t missing)
{
    if (!r || !r->active) return GRFI_STEP_WAIT;
    if (missing == 0) {
        r->active = 0;
        return GRFI_STEP_LAND;
    }
    if (now > ((missing & ~(uint32_t)GRFI_GATE_PATIENT) ? r->deadline : r->limit)) {
        r->active = 0;
        return GRFI_STEP_LAPSE;
    }
    return GRFI_STEP_WAIT;
}

/* The landing happened: started says whether object 7 took the
 * rebuild at once. */
static void grfi_change_req_landed(grfi_change_req *r, int started)
{
    if (!r) return;
    r->active = 0;
    r->rebuild_owed = started ? 0 : 1;
}

/* One step of an owed rebuild: START when object 7 is idle (the
 * caller retries the start; on acceptance it clears the owed
 * flag through grfi_change_req_landed's counterpart below). */
static int grfi_change_req_rebuild_step(const grfi_change_req *r,
                                        int obj7_idle)
{
    if (!r || !r->rebuild_owed) return GRFI_STEP_WAIT;
    return obj7_idle ? GRFI_STEP_START : GRFI_STEP_WAIT;
}

static void grfi_change_req_rebuild_done(grfi_change_req *r)
{
    if (r) r->rebuild_owed = 0;
}

#endif /* JSRF_GRFI_CHANGE_H */
