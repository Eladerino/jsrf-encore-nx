/* SHUFFLE: ENHANCED (port/recomp_manual.c, the ground mover sub_000A0F10).
 * The design is SHUFFLE-MOVE-CENSUS-2026-12-26.md, as cut down on
 * Dec 27, 2026.
 *
 * The game's shuffle is a slide inside the ground mover: the left-stick
 * click at speed sets a flag, the speed loses a flat per-character amount
 * and then bleeds by a deceleration set once at entry (speed after the
 * loss over the character's divisor), and the steering is a lean that
 * turns the heading by the lean times a rate constant the game reads
 * from its own data. ORIGINAL is that, untouched: the port does not read
 * the slide at all.
 *
 * ENHANCED is the slide with its three numbers tuned, and nothing else:
 *  - STEERING acts on the turn rate itself. While a slide is live, the
 *    rate constant (SHUFFLE_TURN_RATE_ADDR below) is scaled by the row
 *    for the mover's pass and put back after it, the same swap the
 *    boost turn makes on its table field. The game then does its own
 *    arithmetic at the new rate: the turn an update at a given lean
 *    scales with the row. 100% writes nothing.
 *  - SPEED scales what an entry wrote: its loss refunded or taken again
 *    by the row's share, and its deceleration in proportion, both as
 *    shares of the character's own numbers, so 100% is the game's
 *    exactly.
 *  - LEAN scales the lean's charge: how fast the lean builds toward
 *    its clamp, and falls back when the stick centres. The charge is
 *    one step an update, read from a constant the whole game shares
 *    (SHUFFLE_LEAN_STEP_ADDR below), so that constant is NOT swapped
 *    the way the rate is; the wrap instead rebuilds the lean's
 *    movement across the pass at the row's step (shuffle_lean_moved).
 *    100% writes nothing.
 *
 * What ENHANCED carried for a day (Dec 26-27) and no longer does: a
 * landing auto-start, a combo hold with a bar under the combo, trick
 * button refills, and a boost fed into the slide. Brandon cut them
 * after his PC session froze at the moment the auto-start activated on
 * a landing; the BRC-style hold is parked for a fresh look with Claude
 * rather than redesigned here. The slide starts, ends, holds a combo
 * and takes a boost exactly as the game does them. The hold came back on
 * Dec 28 as a choice of its own, COMBO, built another way: see
 * port/combo_slide.h.
 *
 * This is the part with no guest memory in it, so it can be checked on a
 * computer (tests/shuffle). */
#ifndef JSRF_SHUFFLE_H
#define JSRF_SHUFFLE_H

/* The guest address of the slide's turn rate: the float the mover's two
 * lean turns read (guest 0x000A1607 on the stick-held path, 0x000A1930
 * on the stick-released path), -182 heading units per unit of lean, each
 * time multiplied by the lean and converted by the game's own helper
 * into the heading. Its only other reader in the game is sub_000D0140,
 * which the mover never calls, so a scaled value standing for one mover
 * pass is read by the slide's turns and by nothing else. */
#define SHUFFLE_TURN_RATE_ADDR 0x1CD510u

/* The guest address of the lean's charge step: the float every charge
 * and decay of the lean adds or takes (0.1, proven from the game's own
 * data), read by the mover's eight sites (guest 0x000A1508 and its
 * seven siblings) and by its helper sub_0007FB80. It is a constant the
 * whole game shares -- 89 reads across some forty functions -- so,
 * unlike the turn rate above, it is never swapped: the wrap reads it
 * (read only) to rebuild the lean's movement at the row's step. */
#define SHUFFLE_LEAN_STEP_ADDR 0x1CC128u

/* The SPEED row at an entry, on what the entry wrote: the deceleration
 * scales against the row (200% bleeds half as fast, 50% twice), and the
 * entry loss is refunded or taken again by the same share, so the speed
 * kept moves with the bleed. 100% writes nothing. */
static inline void shuffle_scale_entry(float *speed, float *decel, float loss, int pct)
{
    if (pct == 100) return;
    *speed += loss * (1.0f - 100.0f / (float)pct);
    if (*speed < 0) *speed = 0;
    *decel *= 100.0f / (float)pct;
}

/* The STEERING row on the game's own turn rate: the rate scaled by the
 * row, so the degrees an update at a given lean scale with it. 100% is
 * the game's rate back. */
static inline float shuffle_turn_rate(float rate, int pct)
{
    return rate * (float)pct / 100.0f;
}

/* The LEAN row on the lean's movement across one mover pass, rebuilt
 * from the lean standing before it (lean0), the lean the game left
 * (lean1) and the game's own step. A pass over a live slide moves the
 * lean by one step at most, in one of two ways, and the two are told
 * apart by where the game left it:
 *  - a charge, toward the clamp on the stick's side: the game leaves
 *    the lean past zero when it crosses, or at the clamp; the scaled
 *    movement is the scaled step from lean0, clamped the same way.
 *  - a decay, toward zero, which stops at zero: the game leaves the
 *    lean at zero or on lean0's side of it; the scaled movement is
 *    the scaled step toward zero, stopping there.
 * A value the game left at exactly zero is read as the decay's stop,
 * and a movement toward zero is read as a decay: a charge that lands
 * on exactly zero, or flips the stick inside the last step, is then
 * one pass behind at the centre rather than lent a lean the stick
 * never asked for. 100% is the game's value back. */
static inline float shuffle_lean_moved(float lean0, float lean1, float step, int pct)
{
    float d, out;
    if (pct == 100 || lean1 == lean0) return lean1;
    d = lean1 - lean0;
    if ((lean0 > 0 && d < 0 && lean1 >= 0) || (lean0 < 0 && d > 0 && lean1 <= 0)) {
        out = lean0 - (lean0 > 0 ? step : -step) * (float)pct / 100.0f;
        if (lean0 > 0 && out < 0) out = 0;
        if (lean0 < 0 && out > 0) out = 0;
        return out;
    }
    out = lean0 + (d > 0 ? step : -step) * (float)pct / 100.0f;
    if (out > 1.0f) out = 1.0f;
    if (out < -1.0f) out = -1.0f;
    return out;
}

#endif
