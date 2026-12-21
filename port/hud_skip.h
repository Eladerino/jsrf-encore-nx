/* The B3 trio skip decision (port/recomp_manual.c, hud_trio_caught) as
 * pure functions of what the catch read, so they can be checked on a
 * computer (tests/hud_skip). The governing terms are row 421 changes
 * 1-2 plus the Dec 21 census ruling (B1 LIVE RESULT in the design
 * record): the skip is gated on IDENTITY -- the trio-slot node of the
 * session the HUD core resolved as the local player -- never on
 * timing (multi_until is a log line only, not a gate) and never on
 * visibility (only the host draw gates on visible); and the first
 * call of each node life goes through, because the census found one
 * unexplained byte write at node +0x29 on call 1 only -- skipping
 * starts at call 2 and sidesteps it instead of assuming it away. */
#ifndef JSRF_HUD_SKIP_H
#define JSRF_HUD_SKIP_H

#include <stdint.h>

/* Identity: the session the node's own id resolves to is the session
 * the HUD core resolved as the local player, and the node is that
 * session's trio-slot node. Any zero or mismatch fails closed: the
 * guest draw calls through and the guest display stays the game's. */
static inline int hud_trio_identity(uint32_t node_ses, uint32_t core_ses,
                                    uint32_t slot_node, uint32_t node)
{
    return node != 0 && node_ses != 0 && core_ses != 0
        && node_ses == core_ses && slot_node == node;
}

/* One node's life: its consecutive draw calls with no silence longer
 * than gap seconds. A different node, or a longer silence, starts a
 * new life at call 1. The catch counts only calls that passed the
 * identity gate, so the count is the call's number within the life of
 * the identified local trio node. */
struct hud_life { uint32_t node; double last; unsigned long calls; };

static inline unsigned long hud_life_call(struct hud_life *life,
                                          uint32_t node, double now,
                                          double gap)
{
    if (life->node != node || now - life->last > gap) {
        life->node = node;
        life->calls = 0;
    }
    life->calls++;
    life->last = now;
    return life->calls;
}

/* The skip itself: Deck only, identity proven, from the life's second
 * call on. Visibility is deliberately not an input -- whether the
 * host draws in the guest's place is the snapshot reader's business
 * (it gates on visible there), never the skip's. */
static inline int hud_trio_skip(int style, int identity_ok,
                                unsigned long life_call)
{
    return style != 0 && identity_ok && life_call >= 2;
}

#endif /* JSRF_HUD_SKIP_H */
