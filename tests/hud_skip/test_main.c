/* Run with: python tests/hud_skip/run.py
 *
 * The B3 trio skip decision and the B5 count skip decision
 * (port/hud_skip.h) without the game:
 * identity resolves only for the trio-slot node of the core's
 * local-player session (the slot word is an object ID, resolved
 * through the manager table by hud_slot_resolve), a node life
 * counts its calls from 1 with
 * a new life on a new node or a long silence, and the skip fires
 * in Deck only, on identity, from the life's second call -- with
 * visibility nowhere in the decision, so a hidden frame and a
 * visible one with the same identity and call number decide the
 * same. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_skip.h"

static void fail(const char *what)
{
    fprintf(stderr, "FAIL %s\n", what);
    exit(1);
}

/* A fake manager table for the slotid case: 0x1DF4 entries (the
 * game's LK_ID_MAX) behind an injected reader, with a read count
 * so the bounds guard can be checked for not reading at all. */
#define FAKE_TABLE_ADDR 0x400000u
#define FAKE_ID_MAX 0x1DF4u
static uint32_t fake_table[FAKE_ID_MAX];
static unsigned fake_reads;

static uint32_t fake_read(void *ctx, uint32_t addr)
{
    uint32_t base = *(const uint32_t *)ctx;
    fake_reads++;
    return fake_table[(addr - base) / 4u];
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";

    if (!strcmp(name, "identity")) {
        /* the local player's trio-slot node resolves */
        if (!hud_trio_identity(0x2000u, 0x2000u, 0x5000u, 0x5000u))
            fail("identity: local match");
        /* another player's session never does */
        if (hud_trio_identity(0x3000u, 0x2000u, 0x5000u, 0x5000u))
            fail("identity: other session");
        /* no core resolution yet: fail closed */
        if (hud_trio_identity(0x2000u, 0u, 0x5000u, 0x5000u))
            fail("identity: core unresolved");
        if (hud_trio_identity(0u, 0x2000u, 0x5000u, 0x5000u))
            fail("identity: node session unresolved");
        /* the right session but not its trio-slot node */
        if (hud_trio_identity(0x2000u, 0x2000u, 0x6000u, 0x5000u))
            fail("identity: not the slot node");
        printf("identity: local only, fail closed\n");
    } else if (!strcmp(name, "life")) {
        struct hud_life lf;
        memset(&lf, 0, sizeof lf);
        if (hud_life_call(&lf, 0x5000u, 10.00, 0.25) != 1) fail("life: first");
        if (hud_life_call(&lf, 0x5000u, 10.02, 0.25) != 2) fail("life: second");
        if (hud_life_call(&lf, 0x5000u, 10.04, 0.25) != 3) fail("life: third");
        /* a different node is a new life */
        if (hud_life_call(&lf, 0x6000u, 10.06, 0.25) != 1) fail("life: new node");
        /* the same address after a long silence is a new life too:
         * the allocator may have reused it for the next combo's node */
        if (hud_life_call(&lf, 0x6000u, 10.08, 0.25) != 2) fail("life: reuse count");
        if (hud_life_call(&lf, 0x6000u, 11.50, 0.25) != 1) fail("life: gap resets");
        printf("life: counts from 1, resets on node and gap\n");
    } else if (!strcmp(name, "first")) {
        struct hud_life lf;
        unsigned long c;
        memset(&lf, 0, sizeof lf);
        /* call 1 of the life goes through, call 2 skips (Deck,
         * identity proven) -- the census +0x29 first-call write is
         * sidestepped, never skipped over */
        c = hud_life_call(&lf, 0x5000u, 20.00, 0.25);
        if (hud_trio_skip(3, 1, c)) fail("first: call 1 skipped");
        c = hud_life_call(&lf, 0x5000u, 20.02, 0.25);
        if (!hud_trio_skip(3, 1, c)) fail("first: call 2 not skipped");
        printf("first: call 1 through, skip from call 2\n");
    } else if (!strcmp(name, "matrix")) {
        /* Classic never skips, however proven the call */
        if (hud_trio_skip(0, 1, 2)) fail("matrix: classic");
        if (hud_trio_skip(0, 1, 99)) fail("matrix: classic late");
        /* no identity, no skip, however late in a life */
        if (hud_trio_skip(3, 0, 2)) fail("matrix: no identity");
        if (hud_trio_skip(3, 0, 99)) fail("matrix: no identity late");
        /* Deck + identity + call 2 on: skip */
        if (!hud_trio_skip(3, 1, 2)) fail("matrix: deck identity call 2");
        if (!hud_trio_skip(3, 1, 172)) fail("matrix: deck identity call 172");
        printf("matrix: deck and identity and call >= 2 only\n");
    } else if (!strcmp(name, "novis")) {
        /* Visibility independence: the decision has no visibility
         * input, so the catch reaches it with the same three values
         * on a frame the host will draw (visible) and on one it will
         * not (mask bit clear or fade read as 0). Both decide skip;
         * the host draw's own gate lives in the snapshot reader. */
        int visible_frame = hud_trio_skip(3, 1, 2);
        int hidden_frame = hud_trio_skip(3, 1, 2);
        if (!visible_frame || visible_frame != hidden_frame)
            fail("novis: decision depends on visibility");
        printf("novis: visibility is not an input\n");
    } else if (!strcmp(name, "cpixel")) {
        /* B5: the count draw's pixel branch is passes 0/3/5/8 and
         * nothing else -- 2 and 7 write only the node's depth, the
         * rest store nothing and emit nothing (B2b store read) */
        if (!hud_count_pixel_pass(0u)) fail("cpixel: 0");
        if (!hud_count_pixel_pass(3u)) fail("cpixel: 3");
        if (!hud_count_pixel_pass(5u)) fail("cpixel: 5");
        if (!hud_count_pixel_pass(8u)) fail("cpixel: 8");
        if (hud_count_pixel_pass(2u)) fail("cpixel: 2 depth");
        if (hud_count_pixel_pass(7u)) fail("cpixel: 7 depth");
        if (hud_count_pixel_pass(1u)) fail("cpixel: 1");
        if (hud_count_pixel_pass(4u)) fail("cpixel: 4");
        if (hud_count_pixel_pass(6u)) fail("cpixel: 6");
        if (hud_count_pixel_pass(9u)) fail("cpixel: 9");
        printf("cpixel: passes 0/3/5/8 only\n");
    } else if (!strcmp(name, "cidentity")) {
        /* the count identity is the trio's matrix, on the count slot */
        if (!hud_count_identity(0x2000u, 0x2000u, 0x5000u, 0x5000u))
            fail("cidentity: local match");
        if (hud_count_identity(0x3000u, 0x2000u, 0x5000u, 0x5000u))
            fail("cidentity: other session");
        if (hud_count_identity(0x2000u, 0u, 0x5000u, 0x5000u))
            fail("cidentity: core unresolved");
        if (hud_count_identity(0u, 0x2000u, 0x5000u, 0x5000u))
            fail("cidentity: node session unresolved");
        if (hud_count_identity(0x2000u, 0x2000u, 0x6000u, 0x5000u))
            fail("cidentity: not the slot node");
        printf("cidentity: local only, fail closed\n");
    } else if (!strcmp(name, "cmatrix")) {
        /* Classic never skips, however proven the call */
        if (hud_count_skip(0, 1, 1)) fail("cmatrix: classic");
        /* no identity, no skip */
        if (hud_count_skip(3, 0, 1)) fail("cmatrix: no identity");
        /* no proven count, no skip: the guest count still draws
         * and the host shows none (section 2d) */
        if (hud_count_skip(3, 1, 0)) fail("cmatrix: unproven");
        if (hud_count_skip(3, 0, 0)) fail("cmatrix: neither");
        /* Deck + identity + proven: skip */
        if (!hud_count_skip(3, 1, 1)) fail("cmatrix: deck identity proven");
        printf("cmatrix: deck and identity and proven only\n");
    } else if (!strcmp(name, "cfirst")) {
        /* NO first-call exemption for the count: the decision has
         * no life-call input, so call 1 of a node's life skips on
         * the same terms as any other call. Locked in beside the
         * trio's opposite rule so the difference cannot drift into
         * an accident: the trio's call 1 goes through because its
         * draw wrote a byte at node +0x29 on call 1 only (census);
         * the count draw has no first-call store at all (B2b). */
        if (!hud_count_skip(3, 1, 1)) fail("cfirst: count call 1 not skipped");
        if (hud_trio_skip(3, 1, 1)) fail("cfirst: trio call 1 skipped");
        if (!hud_trio_skip(3, 1, 2)) fail("cfirst: trio call 2 not skipped");
        printf("cfirst: count call 1 skips, trio call 1 through\n");
    } else if (!strcmp(name, "cnovis")) {
        /* visibility is not an input to the count decision either:
         * a visible frame and a hidden one with the same identity
         * and proof decide identically */
        int visible_frame = hud_count_skip(3, 1, 1);
        int hidden_frame = hud_count_skip(3, 1, 1);
        if (!visible_frame || visible_frame != hidden_frame)
            fail("cnovis: decision depends on visibility");
        printf("cnovis: visibility is not an input\n");
    } else if (!strcmp(name, "slotid")) {
        /* The slot word is an object ID, not a pointer: the graded
         * run's trio ID 0x119D and count ID 0x116A, resolved
         * through the manager table onto the caught node. */
        uint32_t base = FAKE_TABLE_ADDR;
        uint32_t resolved;
        memset(fake_table, 0, sizeof fake_table);
        fake_table[0x119Du] = 0x5000u;   /* the trio node */
        fake_table[0x116Au] = 0x6000u;   /* the count node */
        fake_reads = 0;
        /* an in-bounds ID resolves onto the node, and the identity
         * path proceeds on the resolved pointer */
        resolved = hud_slot_resolve(fake_read, &base, base,
                                    0x119Du, FAKE_ID_MAX);
        if (resolved != 0x5000u) fail("slotid: trio resolve");
        if (!hud_trio_identity(0x2000u, 0x2000u, resolved, 0x5000u))
            fail("slotid: trio identity on resolved");
        resolved = hud_slot_resolve(fake_read, &base, base,
                                    0x116Au, FAKE_ID_MAX);
        if (resolved != 0x6000u) fail("slotid: count resolve");
        if (!hud_count_identity(0x2000u, 0x2000u, resolved, 0x6000u))
            fail("slotid: count identity on resolved");
        /* the raw ID itself is not the pointer: feeding it to the
         * identity check as the slot node fails, as it did in play
         * before the fix */
        if (hud_trio_identity(0x2000u, 0x2000u, 0x119Du, 0x5000u))
            fail("slotid: raw id passed as pointer");
        /* a different node in the entry fails closed */
        resolved = hud_slot_resolve(fake_read, &base, base,
                                    0x116Au, FAKE_ID_MAX);
        if (hud_trio_identity(0x2000u, 0x2000u, resolved, 0x5000u))
            fail("slotid: wrong node identity");
        /* a null entry resolves to 0, which matches no node */
        resolved = hud_slot_resolve(fake_read, &base, base,
                                    0x0042u, FAKE_ID_MAX);
        if (resolved != 0u) fail("slotid: null entry");
        if (hud_trio_identity(0x2000u, 0x2000u, resolved, 0x5000u))
            fail("slotid: null entry identity");
        /* out-of-bounds IDs fail closed without a single read:
         * the negative word and the id_max word */
        fake_reads = 0;
        if (hud_slot_resolve(fake_read, &base, base,
                             0xFFFFFFFFu, FAKE_ID_MAX) != 0u)
            fail("slotid: negative id");
        if (hud_slot_resolve(fake_read, &base, base,
                             FAKE_ID_MAX, FAKE_ID_MAX) != 0u)
            fail("slotid: id_max id");
        if (fake_reads != 0) fail("slotid: bounds guard read");
        /* the last in-bounds ID still resolves */
        fake_table[FAKE_ID_MAX - 1] = 0x7000u;
        if (hud_slot_resolve(fake_read, &base, base,
                             FAKE_ID_MAX - 1, FAKE_ID_MAX) != 0x7000u)
            fail("slotid: last valid id");
        /* no reader, or no table, fails closed */
        if (hud_slot_resolve(NULL, &base, base, 0x119Du,
                             FAKE_ID_MAX) != 0u)
            fail("slotid: no reader");
        if (hud_slot_resolve(fake_read, &base, 0u, 0x119Du,
                             FAKE_ID_MAX) != 0u)
            fail("slotid: no table");
        printf("slotid: id resolves onto the node, fail closed\n");
    } else if (!strcmp(name, "hide")) {
        /* HUD hide (item 39): identity-gated like the skips it
         * stands beside; the trio keeps its first-call rule, the
         * count has none; style is not an input -- hidden hides
         * under either HUD. */
        if (!hud_trio_hide(1, 1, 2)) fail("trio hide at call 2");
        if (hud_trio_hide(1, 1, 1)) fail("trio hide at call 1");
        if (hud_trio_hide(1, 0, 5)) fail("trio hide without identity");
        if (hud_trio_hide(0, 1, 5)) fail("trio hide while shown");
        if (!hud_count_hide(1, 1)) fail("count hide");
        if (hud_count_hide(1, 0)) fail("count hide without identity");
        if (hud_count_hide(0, 1)) fail("count hide while shown");
        printf("hide: white hides the trio and the count, identity-gated\n");
    } else if (!strcmp(name, "ready")) {
        /* the plain piece skip (row 798): Deck and visible are not
         * enough on their own -- until the host front-end reports
         * ready, the game's piece draws, so the frames after
         * character select with the menu never opened (front-end
         * cold) show the game's HUD rather than none at all */
        if (hud_piece_skip(3, 1, 0)) fail("ready: deck visible cold");
        /* warm: the skip is as it always was */
        if (!hud_piece_skip(3, 1, 1)) fail("ready: deck visible warm");
        /* Classic never skips, warm or cold */
        if (hud_piece_skip(0, 1, 1)) fail("ready: classic warm");
        if (hud_piece_skip(0, 1, 0)) fail("ready: classic cold");
        /* a hidden piece is not skipped either way */
        if (hud_piece_skip(3, 0, 1)) fail("ready: hidden warm");
        if (hud_piece_skip(3, 0, 0)) fail("ready: hidden cold");
        printf("ready: the piece skip needs the host HUD ready\n");
    } else {
        fprintf(stderr, "unknown case %s\n", name);
        return 1;
    }
    return 0;
}
