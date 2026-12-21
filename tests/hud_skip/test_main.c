/* Run with: python tests/hud_skip/run.py
 *
 * The B3 trio skip decision and the B5 count skip decision
 * (port/hud_skip.h) without the game:
 * identity resolves only for the trio-slot node of the core's
 * local-player session, a node life counts its calls from 1 with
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
    } else {
        fprintf(stderr, "unknown case %s\n", name);
        return 1;
    }
    return 0;
}
