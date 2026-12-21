/* Run with: python tests/hud_skip/run.py
 *
 * The B3 trio skip decision (port/hud_skip.h) without the game:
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
    } else {
        fprintf(stderr, "unknown case %s\n", name);
        return 1;
    }
    return 0;
}
