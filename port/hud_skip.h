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

/* The plain piece skip's host gate (Handoffs row 798, decomps.md
 * B.2): the game's health, gauge, spray and boost pieces are left
 * out only when the redrawn HUD is actually going to draw in their
 * place -- a non-Classic style, the piece visible, AND the host
 * front-end initialised. Until the front-end is warm the guest
 * piece draws: on Android nothing warmed it before the first menu
 * open, so the catch suppressed the game's HUD while the overlay
 * drew nothing, and the HUD was missing after character select. */
static inline int hud_piece_skip(int style, int visible, int host_ready)
{
    return style != 0 && visible && host_ready;
}

/* B5: the count draw's pixel branch. The decomp groups passes
 * 0/3/5/8 into one identical pixel branch (B2b store read): those
 * are the only arguments that can put the guest count on screen.
 * Passes 2/7 write only the node's depth field, and every other
 * pass stores nothing and emits nothing, so they call through. */
static inline int hud_count_pixel_pass(uint32_t arg)
{
    return arg == 0u || arg == 3u || arg == 5u || arg == 8u;
}

/* The count node's identity check is the trio's, unchanged: the
 * check is slot-generic (the caller passes its own slot's node),
 * so this forwards rather than duplicating the logic. */
static inline int hud_count_identity(uint32_t node_ses, uint32_t core_ses,
                                     uint32_t slot_node, uint32_t node)
{
    return hud_trio_identity(node_ses, core_ses, slot_node, node);
}

/* The B5 count skip: Deck only, identity proven, and a count
 * proven for the host to show in the guest's place -- consumed at
 * the setter's count case (CASE=1) or read through the getter
 * (design section 2d: where consumption has not proven the count,
 * the guest count still draws and the host shows none).
 * Visibility is not an input, on the trio's terms. There is NO
 * life-call input either: the B2b store read found no first-call
 * store in this draw body, so call 1 of a life skips like any
 * other call -- the deliberate contrast with hud_trio_skip above,
 * whose call-1-through rule answers a census byte write at node
 * +0x29 that this node does not have. */
static inline int hud_count_skip(int style, int identity_ok,
                                 int count_proven)
{
    return style != 0 && identity_ok && count_proven;
}

/* Slot-word resolution (the Dec 21 graded-run fix). The session's
 * slot words (SO_TRIO_SLOT, SO_COUNT_SLOT) hold the node's object
 * ID, not its pointer -- 0x119D for the trio node, 0x116A for the
 * count node, on every call the graded run logged. Comparing the
 * raw word to the node pointer can never pass, and the graded run
 * proved it never did: both catches exited at the slot branch on
 * 100% of calls, so the identity gate was never evaluated in play.
 * The ID resolves through the manager table -- the game's own
 * lookup, the same one hud_sc_session uses for session ids:
 * entry = table[id], guarded by 0 <= id < id_max. The resolution
 * is a pure function of an injected word reader so it can be
 * checked on a computer (tests/hud_skip); the catch injects the
 * guest-memory reader. Any failure -- no reader, no table, an
 * out-of-bounds ID -- returns 0; a null entry reads as 0 too, and
 * 0 matches no node, so every caller fails closed. */
typedef uint32_t (*hud_word_read_fn)(void *ctx, uint32_t addr);

static inline uint32_t hud_slot_resolve(hud_word_read_fn read_word,
                                        void *ctx, uint32_t table_addr,
                                        uint32_t slot_id, uint32_t id_max)
{
    if (!read_word || !table_addr) return 0;
    if ((int32_t)slot_id < 0 || slot_id >= id_max) return 0;
    return read_word(ctx, table_addr + slot_id * 4u);
}

/* HUD hide (item 39): the White button's toggle. While it is on,
 * the host draws no HUD at all, so the draws the catches exist to
 * replace are left out on the same identity terms, with nothing
 * needed in their place: the trio keeps its life-call rule (its
 * first call still goes through, for the census's byte write),
 * the count keeps identity only (no proven count is needed when
 * nothing is shown instead). Style is not an input: hidden hides
 * under either HUD. */
static inline int hud_trio_hide(int hidden, int identity_ok,
                                unsigned long life_call)
{
    return hidden && identity_ok && life_call >= 2;
}
static inline int hud_count_hide(int hidden, int identity_ok)
{
    return hidden && identity_ok;
}

#endif /* JSRF_HUD_SKIP_H */
