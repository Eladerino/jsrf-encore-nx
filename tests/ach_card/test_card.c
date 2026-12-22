/* Host test for the inlay card module: draw both page pairs, a
 * banner and the old-save banner against the real kit, and check
 * the spec's vertex budget: page fits its own 100,352-vert buffer
 * (and could never fit the shared HK_MAX_VERTS 32,768), banner fits
 * its own 16,384, nothing dropped, plain-type lines collected. */
#include <stdio.h>
#include <string.h>

#include "achievements.h"
#include "ach_card.h"
#include "dk_hudkit.h"   /* HK_MAX_VERTS */

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    ach_state st;
    ach_sans sans[64];
    int sn = 0, n, pair;
    HkBuf *pb, *bb;

    memset(&st, 0, sizeof st);
    /* a believable mid-game state: a spread of done and in progress */
    ach_credit(&st, ACH_A1, 1, "2026-12-01");
    ach_credit(&st, ACH_C6, 140, "2026-12-20");
    st.progress[ACH_C4] = 17;
    st.progress[ACH_A9] = 9;
    st.progress[ACH_B3] = 4;
    st.progress[ACH_C7] = 3;

    for (pair = 0; pair < 2; pair++) {
        n = ach_card_draw_page(&st, pair, pair ? ACH_C4 : ACH_A9,
                               pair ? "Mods pause the run" : 0,
                               1.5f, 1920, 1080, sans, 64, &sn);
        pb = ach_card_page_buffer();
        printf("page pair %d: %d verts, dropped %d, sans %d\n",
               pair, n, pb->dropped, sn);
        CHECK(n == pb->n);
        CHECK(pb->dropped == 0);
        CHECK(n <= ACH_CARD_PAGE_CAP);
        CHECK(sn > 0);
    }

    n = ach_card_draw_banner(&st, ACH_C6, 0, 28, 0.35f, 1.5f, sans, 64, &sn);
    bb = ach_card_banner_buffer();
    printf("banner: %d verts, dropped %d, sans %d\n", n, bb->dropped, sn);
    CHECK(bb->dropped == 0);
    CHECK(n <= ACH_CARD_BANNER_CAP);
    CHECK(sn == 1 && sans[0].is_desc);

    n = ach_card_draw_banner(&st, -2, 23, 28, 0.0f, 1.5f, sans, 64, &sn);
    printf("summary banner: %d verts, dropped %d\n", n, bb->dropped);
    CHECK(bb->dropped == 0);
    CHECK(n <= ACH_CARD_BANNER_CAP);

    ach_card_release();
    CHECK(ach_card_page_buffer()->cap == ACH_CARD_PAGE_CAP);
    ach_card_release();

    printf(fails ? "ach_card: %d FAILURES\n" : "ach_card: all pass\n", fails);
    return fails != 0;
}
