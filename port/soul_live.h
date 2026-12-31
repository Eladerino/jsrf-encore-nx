/* The live graffiti soul indicator's reading and state (the flow step
 * in port/recomp_manual.c, the badge in src/nv2a_dk/dk_hudkit.c), as
 * pure functions of guest memory and time, so they can be checked on
 * a computer (tests/hud_pieces, the soul_live cases).
 *
 * While one of an area's special graffiti soul challenges is under way
 * and on track, the soul's badge shows on the HUD; on failing it turns
 * red, holds, and fades out; the award fades it out without the red.
 * The behaviour is spriteice/JSRF-PC's graffiti soul indicator,
 * re-implemented here in Encore's own code (credit: spriteice); the
 * game offsets below are the game's own layout, as his census and
 * Encore's flow step (flow + 0x58 / + 0x5C) already know them.
 *
 * Which challenge, and what state it is in, is read from the mission's
 * own script and nothing kept per area: the award that sets a notebook
 * flag (RT[C0] to RT[10F]) from one of two detectors.
 *   - A course (op 0x11): steps the skater does in boxes, which fail
 *     in fail boxes. Its record for the player says how far it has
 *     got. Progress counts once the game can fail the run: past its
 *     first step, or partway through a first step that has fail
 *     boxes. Progress going back to nothing without the course done
 *     is a failure (the game's own fail path clears the record the
 *     same way; reading the drop, not the failed flag, does not
 *     depend on the order of the frame's updates).
 *   - Sheets (op 0x20): the mission flags in the award's conditions
 *     that a touch (op 1) sets -- Shibuya Terminal's platforms. The
 *     first set is progress, each new one pulses the badge, and all
 *     of them cleared is a failure.
 * The challenge is under way while the award's other conditions hold,
 * and over when its notebook flag is set (the soul awarded). An award
 * with no progress to show before it shows nothing. Nothing here is
 * ever guessed: a read that does not hold together says no challenge,
 * and a sample that cannot be read hides the badge. */
#ifndef JSRF_SOUL_LIVE_H
#define JSRF_SOUL_LIVE_H

#include <stdint.h>
#include <string.h>

/* The mission flow (the flow step's object), one per mission. */
#define SOUL_LIVE_FLOW_MISSION 0x58u
#define SOUL_LIVE_FLOW_STATE   0x5Cu
#define SOUL_LIVE_FLOW_COURSES 0x94u
#define SOUL_LIVE_FLOW_SCRIPT  0x1040u
#define SOUL_LIVE_FLOW_SIZE    0x1044u
#define SOUL_LIVE_STATE_SETUP  14u
#define SOUL_LIVE_STATE_NEXT   93u
#define SOUL_LIVE_STATE_HANDOVER 94u

/* The script: a list (pointer, count) per record type, type t at
 * 0x34 + 8 * t. */
#define SOUL_LIVE_SCRIPT_COURSES  0xB4u    /* type 16 */
#define SOUL_LIVE_SCRIPT_TRIGGERS 0x17Cu   /* type 41 */
#define SOUL_LIVE_SCRIPT_SIZE     0x184u

/* A trigger: 0x54 bytes. */
#define SOUL_LIVE_TRIGGER_SIZE 0x54u
#define SOUL_LIVE_TRIGGER_IF   0x00u
#define SOUL_LIVE_TRIGGER_SETS 0x08u
#define SOUL_LIVE_TRIGGER_OP   0x10u
#define SOUL_LIVE_TRIGGER_ARGS 0x14u
#define SOUL_LIVE_TRIGGERS_MOST 1024u
#define SOUL_LIVE_OP_TOUCH  0x01u
#define SOUL_LIVE_OP_COURSE 0x11u
#define SOUL_LIVE_OP_SHEETS 0x20u

/* A flag word: bank, index, value. */
#define SOUL_LIVE_FLAG_BANK(w)  ((w) & 7u)
#define SOUL_LIVE_FLAG_INDEX(w) (((w) >> 3) & 0xFFFFu)
#define SOUL_LIVE_FLAG_VALUE(w) (((w) >> 19) & 1u)
#define SOUL_LIVE_FLAGS         0x001EFFB0u
#define SOUL_LIVE_BANK_MF       0u
#define SOUL_LIVE_BANK_RT       3u
#define SOUL_LIVE_BANKS         4u
#define SOUL_LIVE_BANK_FLAGS    0x200u
#define SOUL_LIVE_AWARD_FIRST   0xC0u
#define SOUL_LIVE_AWARD_LAST    0x10Fu
#define SOUL_LIVE_LIST_MOST     64u
#define SOUL_LIVE_CONDITIONS    32u

/* A course object and its per-player record; a step. */
#define SOUL_LIVE_COURSE_STEPS   0x00u
#define SOUL_LIVE_COURSE_PLAYERS 0x04u
#define SOUL_LIVE_PLAYERS        4u
#define SOUL_LIVE_RECORD_DONE    0x00u
#define SOUL_LIVE_RECORD_FAILED  0x04u
#define SOUL_LIVE_RECORD_STEP    0x08u
#define SOUL_LIVE_RECORD_TIMER   0x0Cu
#define SOUL_LIVE_RECORD_AMOUNT  0x10u
#define SOUL_LIVE_RECORD_SIZE    0x14u
#define SOUL_LIVE_STEP_FAILS     0x1Cu
#define SOUL_LIVE_STEP_SIZE      0x20u

/* The badge's motion, in seconds (1 is its size). */
#define SOUL_LIVE_IN_TIME    0.25
#define SOUL_LIVE_IN_FROM    1.15
#define SOUL_LIVE_PULSE_TIME 0.3
#define SOUL_LIVE_PULSE_TO   1.2
#define SOUL_LIVE_RED_TIME   0.15
#define SOUL_LIVE_RED_HOLD   1.0
#define SOUL_LIVE_OUT_TIME   0.25
#define SOUL_LIVE_OUT_TO     1.15
#define SOUL_LIVE_RED_MOST   0.5f

static int (*soul_live_readable_hook)(uint32_t va, uint32_t len);

static inline uint32_t soul_live_guest32(const uint8_t *mem, uint32_t va)
{
    uint32_t v;
    memcpy(&v, mem + va, sizeof v);
    return v;
}

static inline int soul_live_in_guest(uint32_t va, uint32_t size, uint32_t top)
{
    if (!(va >= 0x10000u && size <= top && va <= top - size)) return 0;
    if (soul_live_readable_hook && !soul_live_readable_hook(va, size)) return 0;
    return 1;
}

/* The live build's page-taken check, wired in by the flow step's TU
 * (soul_live_set_readable_hook below, with xbox_guest_readable): a
 * range can pass the span check above and still sit on a page the
 * game has since decommitted, and reading it faults -- the Rokkaku
 * exit crash, where the course record's page went away mid-teardown
 * while the tracker kept sampling its cached challenge. The header
 * stays pure for its host tests (tests/hud_pieces), which leave the
 * hook unset and get the span check alone, as before. */
static inline void soul_live_set_readable_hook(int (*fn)(uint32_t va, uint32_t len))
{
    soul_live_readable_hook = fn;
}

/* The flag manager's banks, by bank number. */
static const uint32_t k_soul_live_bank[SOUL_LIVE_BANKS] = { 0x6A14u, 0x18u, 0x58u, 0x98u };

/* A flag's value now (0 or 1), or -1 when the word names no flag. */
static inline int soul_live_flag_now(const uint8_t *mem, uint32_t top, uint32_t word)
{
    uint32_t bank = SOUL_LIVE_FLAG_BANK(word), index = SOUL_LIVE_FLAG_INDEX(word), at;
    if (bank >= SOUL_LIVE_BANKS || index >= SOUL_LIVE_BANK_FLAGS) return -1;
    at = SOUL_LIVE_FLAGS + k_soul_live_bank[bank] + (index >> 5) * 4u;
    if (!soul_live_in_guest(at, 4, top)) return -1;
    return (int)((soul_live_guest32(mem, at) >> (index & 31u)) & 1u);
}

static inline int soul_live_holds(const uint8_t *mem, uint32_t top, uint32_t word)
{
    return soul_live_flag_now(mem, top, word) == (int)SOUL_LIVE_FLAG_VALUE(word);
}

/* A trigger's flag list at +list: its count, with the list's address in
 * *at, or -1 when it is not in memory. */
static inline int soul_live_flag_list(const uint8_t *mem, uint32_t top, uint32_t trigger,
                                      uint32_t list, uint32_t *at)
{
    uint32_t n = soul_live_guest32(mem, trigger + list + 4);
    *at = soul_live_guest32(mem, trigger + list);
    if (!n) return 0;
    if (n > SOUL_LIVE_LIST_MOST || !soul_live_in_guest(*at, 4 * n, top)) return -1;
    return (int)n;
}

/* The notebook flag a trigger sets, or 0 for none. */
static inline uint32_t soul_live_award_of(const uint8_t *mem, uint32_t top, uint32_t trigger)
{
    uint32_t at, w;
    int n = soul_live_flag_list(mem, top, trigger, SOUL_LIVE_TRIGGER_SETS, &at), k;
    for (k = 0; k < n; k++) {
        w = soul_live_guest32(mem, at + 4u * (uint32_t)k);
        if (SOUL_LIVE_FLAG_BANK(w) == SOUL_LIVE_BANK_RT && SOUL_LIVE_FLAG_VALUE(w)
         && SOUL_LIVE_FLAG_INDEX(w) >= SOUL_LIVE_AWARD_FIRST
         && SOUL_LIVE_FLAG_INDEX(w) <= SOUL_LIVE_AWARD_LAST)
            return w;
    }
    return 0;
}

/* Whether a touch (op 1) among the n triggers at base sets flag word. */
static inline int soul_live_touch_sets(const uint8_t *mem, uint32_t top, uint32_t base,
                                       uint32_t n, uint32_t word)
{
    uint32_t i, at;
    for (i = 0; i < n; i++) {
        uint32_t t = base + i * SOUL_LIVE_TRIGGER_SIZE;
        int k, m;
        if (soul_live_guest32(mem, t + SOUL_LIVE_TRIGGER_OP) != SOUL_LIVE_OP_TOUCH) continue;
        m = soul_live_flag_list(mem, top, t, SOUL_LIVE_TRIGGER_SETS, &at);
        for (k = 0; k < m; k++)
            if (soul_live_guest32(mem, at + 4u * (uint32_t)k) == word) return 1;
    }
    return 0;
}

enum { SOUL_LIVE_NONE, SOUL_LIVE_COURSE, SOUL_LIVE_SHEETS };

typedef struct {
    int kind;
    uint32_t flow, mission, script;
    unsigned trigger, others;
    uint32_t award;
    unsigned nif;
    uint32_t cond[SOUL_LIVE_CONDITIONS];
    unsigned nsheets;
    uint32_t sheet[SOUL_LIVE_CONDITIONS];
    uint32_t player, course;
} SoulLiveChallenge;

/* Read the challenge of the mission whose flow is at flow: 1 and c
 * filled when it has one to show, 0 and c->kind SOUL_LIVE_NONE when
 * it has not (or cannot be read whole). */
static inline int soul_live_read(const uint8_t *mem, uint32_t top, uint32_t flow,
                                 SoulLiveChallenge *c)
{
    uint32_t base, n, i, at;
    memset(c, 0, sizeof *c);
    c->kind = SOUL_LIVE_NONE;
    c->flow = flow;
    if (!soul_live_in_guest(flow, SOUL_LIVE_FLOW_SIZE, top)) return 0;
    c->mission = soul_live_guest32(mem, flow + SOUL_LIVE_FLOW_MISSION);
    c->script = soul_live_guest32(mem, flow + SOUL_LIVE_FLOW_SCRIPT);
    if (!soul_live_in_guest(c->script, SOUL_LIVE_SCRIPT_SIZE, top)) return 0;
    base = soul_live_guest32(mem, c->script + SOUL_LIVE_SCRIPT_TRIGGERS);
    n = soul_live_guest32(mem, c->script + SOUL_LIVE_SCRIPT_TRIGGERS + 4);
    if (!n || n > SOUL_LIVE_TRIGGERS_MOST
     || !soul_live_in_guest(base, n * SOUL_LIVE_TRIGGER_SIZE, top)) return 0;
    for (i = 0; i < n; i++) {
        uint32_t t = base + i * SOUL_LIVE_TRIGGER_SIZE;
        uint32_t op = soul_live_guest32(mem, t + SOUL_LIVE_TRIGGER_OP), award;
        SoulLiveChallenge found = *c;
        int k, m;
        if (op != SOUL_LIVE_OP_COURSE && op != SOUL_LIVE_OP_SHEETS) continue;
        award = soul_live_award_of(mem, top, t);
        if (!award) continue;
        m = soul_live_flag_list(mem, top, t, SOUL_LIVE_TRIGGER_IF, &at);
        if (m < 0 || m > (int)SOUL_LIVE_CONDITIONS) continue;
        found.trigger = i;
        found.award = award;
        for (k = 0; k < m; k++) {
            uint32_t w = soul_live_guest32(mem, at + 4u * (uint32_t)k);
            if (op == SOUL_LIVE_OP_SHEETS && SOUL_LIVE_FLAG_BANK(w) == SOUL_LIVE_BANK_MF
             && SOUL_LIVE_FLAG_VALUE(w) && soul_live_touch_sets(mem, top, base, n, w))
                found.sheet[found.nsheets++] = w;
            else
                found.cond[found.nif++] = w;
        }
        if (op == SOUL_LIVE_OP_COURSE) {
            found.kind = SOUL_LIVE_COURSE;
            found.player = soul_live_guest32(mem, t + SOUL_LIVE_TRIGGER_ARGS);
            found.course = soul_live_guest32(mem, t + SOUL_LIVE_TRIGGER_ARGS + 4);
        } else if (found.nsheets) {
            found.kind = SOUL_LIVE_SHEETS;
        } else {
            continue;       /* no progress to show before the award */
        }
        if (c->kind == SOUL_LIVE_NONE) *c = found;
        else c->others++;
    }
    return c->kind != SOUL_LIVE_NONE;
}

typedef struct {
    int under_way, awarded, progress, done, failed, moving, step;
} SoulLiveSample;

/* The course's record for its player, with the course object in
 * *course_at, or 0 while the mission's setup has not made it yet. */
static inline uint32_t soul_live_course_record(const uint8_t *mem, uint32_t top,
                                               const SoulLiveChallenge *c,
                                               uint32_t *course_at)
{
    uint32_t courses = soul_live_guest32(mem, c->flow + SOUL_LIVE_FLOW_COURSES);
    uint32_t count, course, record;
    count = soul_live_guest32(mem, c->script + SOUL_LIVE_SCRIPT_COURSES + 4);
    if (c->course >= count || c->player >= SOUL_LIVE_PLAYERS || !courses) return 0;
    if (!soul_live_in_guest(courses, 4 * count, top)) return 0;
    course = soul_live_guest32(mem, courses + 4u * c->course);
    if (!course || !soul_live_in_guest(course, SOUL_LIVE_COURSE_PLAYERS + 4 * SOUL_LIVE_PLAYERS, top))
        return 0;
    record = soul_live_guest32(mem, course + SOUL_LIVE_COURSE_PLAYERS + 4u * c->player);
    if (!record || !soul_live_in_guest(record, SOUL_LIVE_RECORD_SIZE, top)) return 0;
    *course_at = course;
    return record;
}

/* Whether the game can fail the course's first step: 1 it has fail
 * boxes, 0 it has none, -1 its steps cannot be read. */
static inline int soul_live_first_step_fails(const uint8_t *mem, uint32_t top, uint32_t course)
{
    uint32_t entry = soul_live_guest32(mem, course + SOUL_LIVE_COURSE_STEPS), steps, count;
    if (!soul_live_in_guest(entry, 8, top)) return -1;
    steps = soul_live_guest32(mem, entry);
    count = soul_live_guest32(mem, entry + 4);
    if (!count || !soul_live_in_guest(steps, SOUL_LIVE_STEP_SIZE, top)) return -1;
    return soul_live_guest32(mem, steps + SOUL_LIVE_STEP_FAILS) != 0;
}

/* What the challenge is doing this frame: 1, or 0 when it cannot be
 * read (and s says nothing). */
static inline int soul_live_sample(const uint8_t *mem, uint32_t top,
                                   const SoulLiveChallenge *c, SoulLiveSample *s)
{
    unsigned k;
    memset(s, 0, sizeof *s);
    if (c->kind == SOUL_LIVE_NONE
     || !soul_live_in_guest(c->flow, SOUL_LIVE_FLOW_SIZE, top)
     || !soul_live_in_guest(c->script, SOUL_LIVE_SCRIPT_SIZE, top))
        return 0;
    s->awarded = soul_live_flag_now(mem, top, c->award) == 1;
    s->under_way = 1;
    for (k = 0; k < c->nif; k++)
        if (!soul_live_holds(mem, top, c->cond[k])) s->under_way = 0;
    if (c->kind == SOUL_LIVE_SHEETS) {
        for (k = 0; k < c->nsheets; k++)
            if (soul_live_holds(mem, top, c->sheet[k])) s->progress++;
        s->done = s->progress == (int)c->nsheets;
    } else {
        uint32_t course = 0, record = soul_live_course_record(mem, top, c, &course);
        if (record) {
            s->done = soul_live_guest32(mem, record + SOUL_LIVE_RECORD_DONE) != 0;
            s->failed = soul_live_guest32(mem, record + SOUL_LIVE_RECORD_FAILED) != 0;
            s->step = (int)soul_live_guest32(mem, record + SOUL_LIVE_RECORD_STEP);
            s->moving = s->step || soul_live_guest32(mem, record + SOUL_LIVE_RECORD_TIMER)
                     || soul_live_guest32(mem, record + SOUL_LIVE_RECORD_AMOUNT);
            s->progress = s->step || (s->moving && soul_live_first_step_fails(mem, top, course) != 0);
        }
    }
    return 1;
}

/* The badge's state from frame to frame. */
enum { SOUL_LIVE_HIDDEN, SOUL_LIVE_IN, SOUL_LIVE_ON, SOUL_LIVE_FAILING, SOUL_LIVE_OUT };
enum { SOUL_LIVE_SAME, SOUL_LIVE_SHOWN, SOUL_LIVE_PULSED, SOUL_LIVE_FAILED,
       SOUL_LIVE_DONE, SOUL_LIVE_ENDED };

typedef struct {
    int phase;
    double at, pulse_at;
    int red, last;
} SoulLiveShow;

static inline void soul_live_reset(SoulLiveShow *show)
{
    memset(show, 0, sizeof *show);
    show->phase = SOUL_LIVE_HIDDEN;
    show->pulse_at = -1.0;
}

static inline void soul_live_begin(SoulLiveShow *show, int phase, double now)
{
    show->phase = phase;
    show->at = now;
    if (phase != SOUL_LIVE_ON) show->pulse_at = -1.0;
    if (phase == SOUL_LIVE_IN) show->red = 0;
}

/* Move the badge on to time now with this frame's sample: what it
 * changed (SOUL_LIVE_* events). */
static inline int soul_live_step(SoulLiveShow *show, int kind, const SoulLiveSample *s,
                                 double now)
{
    int showing, event = SOUL_LIVE_SAME, progress = s->failed ? 0 : s->progress;
    if (show->phase == SOUL_LIVE_IN && now - show->at >= SOUL_LIVE_IN_TIME)
        soul_live_begin(show, SOUL_LIVE_ON, show->at + SOUL_LIVE_IN_TIME);
    if (show->phase == SOUL_LIVE_FAILING
     && now - show->at >= SOUL_LIVE_RED_TIME + SOUL_LIVE_RED_HOLD) {
        soul_live_begin(show, SOUL_LIVE_OUT, show->at + SOUL_LIVE_RED_TIME + SOUL_LIVE_RED_HOLD);
        show->red = 1;
    }
    if (show->phase == SOUL_LIVE_OUT && now - show->at >= SOUL_LIVE_OUT_TIME)
        soul_live_begin(show, SOUL_LIVE_HIDDEN, show->at + SOUL_LIVE_OUT_TIME);
    if (show->pulse_at >= 0.0 && now - show->pulse_at >= SOUL_LIVE_PULSE_TIME)
        show->pulse_at = -1.0;
    showing = show->phase == SOUL_LIVE_IN || show->phase == SOUL_LIVE_ON;
    if (s->awarded || !s->under_way) {
        if (showing) {
            soul_live_begin(show, SOUL_LIVE_OUT, now);
            event = s->awarded ? SOUL_LIVE_DONE : SOUL_LIVE_ENDED;
        }
        show->last = 0;
        return event;
    }
    if (progress > 0) {
        if (!showing) {
            soul_live_begin(show, SOUL_LIVE_IN, now);
            event = SOUL_LIVE_SHOWN;
        } else if (kind == SOUL_LIVE_SHEETS && progress > show->last) {
            show->pulse_at = now;
            event = SOUL_LIVE_PULSED;
        }
    } else if (showing && show->last > 0 && !s->done) {
        soul_live_begin(show, SOUL_LIVE_FAILING, now);
        event = SOUL_LIVE_FAILED;
    }
    show->last = progress;
    return event;
}

static inline float soul_live_clamp01(double v)
{
    return v <= 0.0 ? 0.0f : v >= 1.0 ? 1.0f : (float)v;
}

/* The badge to draw at time now: 1 and *alpha (0..1), *red (0..1) and
 * *scale (1 is its size) filled when it shows, 0 when it does not. */
static inline int soul_live_quad(const SoulLiveShow *show, double now,
                                 float *alpha, float *red, float *scale)
{
    double t = now - show->at;
    *alpha = 0.0f; *red = 0.0f; *scale = 1.0f;
    switch (show->phase) {
    case SOUL_LIVE_IN:
        *alpha = soul_live_clamp01(t / SOUL_LIVE_IN_TIME);
        *scale = (float)(SOUL_LIVE_IN_FROM + (1.0 - SOUL_LIVE_IN_FROM) * *alpha);
        break;
    case SOUL_LIVE_ON:
        *alpha = 1.0f;
        if (show->pulse_at >= 0.0) {
            double p = soul_live_clamp01((now - show->pulse_at) / SOUL_LIVE_PULSE_TIME);
            *scale = (float)(1.0 + (SOUL_LIVE_PULSE_TO - 1.0) * (p < 0.5 ? 2.0 * p : 2.0 - 2.0 * p));
        }
        break;
    case SOUL_LIVE_FAILING:
        *alpha = 1.0f;
        *red = soul_live_clamp01(t / SOUL_LIVE_RED_TIME) * SOUL_LIVE_RED_MOST;
        break;
    case SOUL_LIVE_OUT:
        *alpha = 1.0f - soul_live_clamp01(t / SOUL_LIVE_OUT_TIME);
        *scale = (float)(1.0 + (SOUL_LIVE_OUT_TO - 1.0) * soul_live_clamp01(t / SOUL_LIVE_OUT_TIME));
        *red = show->red ? SOUL_LIVE_RED_MOST : 0.0f;
        break;
    default:
        return 0;
    }
    return *alpha > 0.0f;
}

#endif /* JSRF_SOUL_LIVE_H */
