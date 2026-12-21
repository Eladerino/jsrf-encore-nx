/* cheats.h -- Cheats batch 1: the pure decision pieces.
 *
 * Every gate in the batch sits on a writer, a reader, or a request
 * flag the game itself uses (CHEATS-BATCH1-SPEC-2026-12-21.md). What
 * is pure -- the decision each wrapper or menu row makes -- lives
 * here so the host suite (tests/cheats) can prove it without a guest:
 *
 *   - the full-health / full-cans button mapping onto the game's own
 *     stat getter/setter index pair;
 *   - the no-damage gate: (toggle, amount) -> effective amount;
 *   - the stage-unlock gate: (toggle, reader type) -> forced or not;
 *   - the save-block latch: armed when the unlock is first used,
 *     cleared by a save load or at session end, never by the toggle;
 *   - the restart-to-title apply decision: pending x flow mission;
 *   - the position-slot record: serialise, parse, and the restore
 *     decision (same stage only).
 *
 * Nothing here touches guest memory, files, or the clock. */
#ifndef JSRF_CHEATS_H
#define JSRF_CHEATS_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ---- the stat pair (spec section 3a) --------------------------------
 * The game's stat getter func_001084E0 / setter func_00108640 share
 * an index map on the player's body: 0 health cap, 1 health,
 * 4 can cap, 5 cans, 6 banked score. A refill button is the setter
 * fed from the matching cap getter: current := cap. */
enum { CHEATS_BTN_HEALTH = 0, CHEATS_BTN_CANS = 1 };

static inline int cheats_button_indices(int button, int *set_index, int *get_index)
{
    switch (button) {
    case CHEATS_BTN_HEALTH: *set_index = 1; *get_index = 0; return 1;
    case CHEATS_BTN_CANS:   *set_index = 5; *get_index = 4; return 1;
    default: return 0;
    }
}

/* ---- the no-damage gate (spec section 1) ----------------------------
 * The wrapper around the game's one damage subtractor calls the
 * original with this amount. Kind, mode and flag are never inputs:
 * they pass through untouched by construction, so hit reactions, hit
 * marks and the invulnerability timers run exactly as stock. */
static inline int32_t cheats_gate_amount(int on, int32_t amount)
{
    return on ? 0 : amount;
}

/* ---- the stage-unlock gate (spec section 2) --------------------------
 * The progress reader func_00039DB0(type, index): while the session
 * toggle is on, type 3 (the stage-progress set) reads as set. Every
 * other type, and every call with the toggle off, is the game's own
 * answer. The gate never writes a stored bit. */
static inline int cheats_unlock_forced(int on, int type)
{
    return on && type == 3;
}

/* ---- the save-block latch (spec section 2) ---------------------------
 * Playing a stage under the unlock writes genuine progress bits into
 * the progress object at stage teardown; a later save would persist
 * them. So once the unlock has been armed this session, saving is
 * blocked until the latch clears: on a save LOAD (a load replaces
 * the progress object's bits wholesale, so nothing played under the
 * unlock survives to be saved) or at session end. Turning the unlock
 * toggle back off does NOT clear it. */
typedef struct { int armed; } cheats_save_latch;

static inline void cheats_latch_arm(cheats_save_latch *l) { l->armed = 1; }
static inline void cheats_latch_on_load(cheats_save_latch *l) { l->armed = 0; }
static inline int  cheats_latch_blocked(const cheats_save_latch *l) { return l->armed; }

/* ---- quick restart to title (spec section 3c) ------------------------
 * The trigger is game value 0x19B, set through the game's own value
 * setter from a latched request at a safe flow point. At the title
 * mission (0x5A) there is nothing to restart from -- and the value is
 * cleared at stage entry anyway -- so the request holds until the
 * flow is somewhere else. */
#define CHEATS_TITLE_MISSION 0x5Au
#define CHEATS_RESTART_VALUE 0x19Bu

static inline int cheats_restart_apply(int pending, uint32_t mission)
{
    return pending && mission != CHEATS_TITLE_MISSION;
}

/* ---- position slots (spec section 3d) --------------------------------
 * A position state is what the game's own garage constructor
 * snapshots per actor: position (+0xCA4) and yaw (+0xCC0, the game's
 * integer angle), keyed by the stage (object 9's key at +0x104C).
 * Velocity is not stored: a restore zeroes it, so a slot saved
 * mid-fall does not keep its fall speed. Slots live in Encore's own
 * settings storage, never the game save. A restore is refused
 * unless the slot's stage is the stage being played. */
#define CHEATS_SLOT_NAME_MAX 32

typedef struct {
    int      used;
    char     name[CHEATS_SLOT_NAME_MAX];
    uint32_t stage;
    float    pos[3];
    int32_t  yaw;
} cheats_slot;

/* One line, versioned, pipe-separated; the name goes last and may not
 * contain '|' or a newline (cheats_slot_format strips both). */
static inline int cheats_slot_format(const cheats_slot *s, char *buf, size_t n)
{
    char name[CHEATS_SLOT_NAME_MAX];
    size_t i;
    if (!s || !buf || !s->used) return 0;
    for (i = 0; i + 1 < sizeof name && s->name[i]; i++)
        name[i] = (s->name[i] == '|' || s->name[i] == '\n' || s->name[i] == '\r')
                      ? ' ' : s->name[i];
    name[i] = 0;
    return snprintf(buf, n, "v1|%08X|%.9g,%.9g,%.9g|%d|%s",
                    (unsigned)s->stage,
                    (double)s->pos[0], (double)s->pos[1], (double)s->pos[2],
                    (int)s->yaw, name) > 0;
}

static inline int cheats_slot_parse(const char *line, cheats_slot *out)
{
    unsigned stage;
    double x, y, z;
    int yaw;
    char name[CHEATS_SLOT_NAME_MAX];
    if (!line || !out) return 0;
    if (sscanf(line, "v1|%8x|%lf,%lf,%lf|%d|%31[^\n]",
               &stage, &x, &y, &z, &yaw, name) != 6)
        return 0;
    memset(out, 0, sizeof *out);
    out->used = 1;
    out->stage = (uint32_t)stage;
    out->pos[0] = (float)x; out->pos[1] = (float)y; out->pos[2] = (float)z;
    out->yaw = (int32_t)yaw;
    snprintf(out->name, sizeof out->name, "%s", name);
    return 1;
}

static inline int cheats_slot_restore_ok(const cheats_slot *s, uint32_t stage)
{
    return s && s->used && s->stage == stage;
}

#endif /* JSRF_CHEATS_H */
