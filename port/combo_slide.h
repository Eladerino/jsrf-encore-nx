/* SHUFFLE: COMBO (port/recomp_manual.c, "SHUFFLE: COMBO"): a tap of the
 * shuffle button round a landing slides, and the slide keeps the combo.
 *
 * The game ends a combo in one place, the landing (sub_000A0610 calls
 * sub_0009C350). Nothing on the ground ends one, the slide included. So the
 * whole feature is one combo end held back, at a landing, until it is known
 * whether a slide comes of it:
 *  - a tap up to COMBO_PRESS_EARLY updates before the ground, or the button
 *    down as it is touched, is shown to the game as its own pressed bit for
 *    the skating step, up to COMBO_GRACE steps, until the slide starts. A
 *    later tap needs no help. The entry, with its test of the speed, its
 *    writes and its sound, is always the game's own;
 *  - no slide by then, or a jump first: the combo ends there, by the game's
 *    own call;
 *  - a slide: it holds the combo for a while, longer the faster it began.
 *    When that is up, or the slide is over on the ground, the combo ends. A
 *    jump or a rail before then takes the combo on;
 *  - a kerb, a stair, the lip of a slope: the game takes the skater off the
 *    ground and lands them again, and puts the slide away as it does. With no
 *    trick in it and within COMBO_ROLL updates that is not a landing of its
 *    own: the slide, or the wait for one, goes on where it was.
 *
 * The slide's own speed can't be the limit: the game's bleeds so slowly (a
 * measured 0.0016 an update from about 1.5) that it lasts some twelve
 * seconds. So the hold has a count of its own, COMBO_HOLD updates for each
 * unit of speed the slide began with, times SHUFFLE SPEED: about four
 * seconds from an ordinary 1.5. The slide itself goes on as the game has it.
 * Downhill costs neither. A boost pressed in it lifts the speed and lets the
 * game start the slide afresh, and the hold with it.
 *
 * It turns as skating does, toward the stick, where the game's own slide
 * waits until the stick is 60 degrees off and then leans about a degree an
 * update.
 *
 * This is the part with no guest memory in it, so it can be checked on a
 * computer (tests/combo_slide). */
#ifndef JSRF_COMBO_SLIDE_H
#define JSRF_COMBO_SLIDE_H

#include <stdint.h>

#define COMBO_PRESS_EARLY 20    /* updates a tap in the air is kept: a third of a second */
#define COMBO_GRACE       15    /* skating steps a landing waits for a slide */
#define COMBO_ROLL        40    /* updates off the ground that are still the same slide */
#define COMBO_TAP_GUARD   10    /* steps of a slide a second tap can't end it in */
#define COMBO_HOLD        160   /* updates a slide holds the combo, for each 1.0 of its speed */
#define COMBO_HOLD_LEAST  60
#define COMBO_HOLD_MOST   1200
#define COMBO_LEAN_STEP   0.1f          /* the game's own step of the body's lean */
#define COMBO_LEAN_FULL   0x1555        /* 30 degrees off the stick leans all the way */

typedef struct {
    uint32_t who;       /* the skater all this is about; 0: nothing going on */
    uint32_t next;      /* the update the next skating step belongs to */
    int grace;          /* steps the held-back end still waits */
    int want;           /* the tap to show the game while it does */
    int live;           /* a slide of this mode is running */
    int age;            /* its steps so far */
    int left, full;     /* steps it still holds the combo, and how many it began with */
    float boost;        /* a boost was pressed in it: how much of one was paid for */
    int32_t count;      /* the combo's tricks at its last step */
    float bleed;        /* and what the slide lost an update */
    int roll;           /* it rolled off something: the next slide is this one, going on */
} ComboSlide;

/* Landings a combo can live through: onto the ground (kinds 1 to 4 by height,
 * 8 a long drop) from the air, a wall or a half pipe. 9 and 10 hurt. */
static inline int combo_landing(uint32_t from, uint32_t kind)
{
    return (from == 2 || from == 4 || from == 5 || from == 6)
        && ((kind >= 1 && kind <= 4) || kind == 8);
}

static inline int combo_press_fresh(int have, uint32_t at, uint32_t now)
{
    return have && now - at <= COMBO_PRESS_EARLY;
}

/* A slide has started, at this speed; pct is SHUFFLE SPEED. */
static inline void combo_slide_begin(ComboSlide *c, float speed, int pct)
{
    const float n = speed * COMBO_HOLD * (float)pct / 100.0f;
    c->grace = c->want = c->roll = 0;
    c->live = 1;
    c->age = 0;
    c->left = c->full = n > COMBO_HOLD_MOST ? COMBO_HOLD_MOST : n > COMBO_HOLD_LEAST ? (int)n : COMBO_HOLD_LEAST;
    c->boost = 0;
}

/* Whether who's landing now, with count tricks in the combo, is the same
 * slide, or the same wait for one, after a kerb. A jump has forgotten it by
 * then, and a trick on the way makes it a new one. */
static inline int combo_rolled(const ComboSlide *c, uint32_t who, uint32_t now, int32_t count)
{
    const int32_t off = (int32_t)(now - c->next);       /* -1 in the update it left the ground in */
    return who && c->who == who && off >= -1 && off <= COMBO_ROLL && count > 0 && count == c->count
        && (c->live ? c->left > 0 : c->grace > 0);
}

/* The landing of one. */
static inline void combo_slide_rolled(ComboSlide *c, uint32_t now, int tapped)
{
    c->next = now + 1u;
    c->boost = 0;
    if (c->live || c->roll) {
        c->live = 0;
        c->roll = c->want = 1;
        c->grace = COMBO_GRACE;
    } else
        c->want |= tapped;      /* a wait goes on with the steps it had */
}

/* Its slide has started again: the hold, and what the slide loses, as they were. */
static inline void combo_slide_resume(ComboSlide *c)
{
    c->grace = c->want = c->roll = 0;
    c->live = 1;
}

/* How much of the hold is left, 1 to 0. */
static inline float combo_slide_meter(const ComboSlide *c)
{
    return (c->live || c->roll) && c->full > 0 ? (float)c->left / (float)c->full : 0;
}

/* The game's skating turn at this speed, in 65536ths of a circle an update
 * (it counts in ten degrees), times SHUFFLE STEERING. */
static inline int32_t combo_turn_step(float speed, float most, float base, float spread, int pct)
{
    float v = speed < 0 ? -speed : speed, t;
    if (!(most > 0)) return 0;
    if (v > most) v = most;
    t = ((1.0f - v / most) * spread + base) * 1820.0f * (float)pct / 100.0f;
    return t > 0 && t < 0x4000 ? (int32_t)t : t > 0 ? 0x4000 : 0;
}

/* The heading, turned toward the stick by at most step, the short way. */
static inline uint32_t combo_turn(uint32_t yaw, uint32_t stick, int32_t step)
{
    const int32_t d = (int16_t)(uint16_t)(stick - yaw);
    if (d <= step && d >= -step) return stick & 0xFFFFu;
    return (yaw + (uint32_t)(d > 0 ? step : -step)) & 0xFFFFu;
}

/* The body's lean, into the turn; the game's sign: positive lowers the heading. */
static inline float combo_lean(float lean, uint32_t yaw, uint32_t stick)
{
    float to = -(float)(int16_t)(uint16_t)(stick - yaw) / COMBO_LEAN_FULL;
    if (to > 1) to = 1;
    if (to < -1) to = -1;
    if (to > lean + COMBO_LEAN_STEP) return lean + COMBO_LEAN_STEP;
    if (to < lean - COMBO_LEAN_STEP) return lean - COMBO_LEAN_STEP;
    return to;
}

/* What a boost in a slide costs beyond what its press took: the game's whole
 * price, or the cans there are. The share paid for is the share of the way to
 * boost speed it lifts the slide. */
static inline float combo_boost_pay(int32_t *cans, int32_t price, int32_t taken, int free)
{
    int32_t more;
    if (free || price < 1 || taken >= price) return 1.0f;
    more = price - taken;
    if (more > *cans) more = *cans > 0 ? *cans : 0;
    *cans -= more;
    return (float)(taken + more) / (float)price;
}

#endif
