/* Host test for the inlay card module: draw the page in both layouts, a
 * banner and the old-save banner against the real kit, and check that
 * nothing is dropped from the surfaces' own buffers (with every track
 * done, the page's heaviest state, too), that a page is drawn once and
 * kept until something on it changes, that a frame wider than 16:9
 * centres it, and that the phone's tap zones cover what is drawn. */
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
    int sn = 0, n, i, layout;
    float lo, hi;
    ach_page_in in;
    ach_page_out out;
    static ach_state full;
    HkBuf *pb, *bb;

    memset(&st, 0, sizeof st);
    /* a believable mid-game state: a spread of done and in progress */
    ach_credit(&st, ACH_A1, 1, "2026-12-01");
    ach_credit(&st, ACH_C6, 140, "2026-12-20");
    st.progress[ACH_C4] = 17;
    st.progress[ACH_A9] = 9;
    st.progress[ACH_B3] = 4;
    st.progress[ACH_C7] = 3;

    memset(&in, 0, sizeof in);
    for (layout = ACH_LAYOUT_CARD; layout <= ACH_LAYOUT_PHONE; layout++) {
        in.layout = layout; in.pad = 1; in.fw = 1920; in.fh = 1080;
        in.sel = ACH_A9; in.paused = 0;
        n = ach_card_draw_page(&st, &in, &out);
        pb = ach_card_page_buffer();
        printf("layout %d: %d verts, dropped %d, sans %d\n", layout, n, pb->dropped, out.sans_n);
        CHECK(n == pb->n && n > 40000 && pb->dropped == 0);
        CHECK(out.sans_n > 0 && out.rebuilt);
        CHECK(out.scale > 1.499f && out.scale < 1.501f);
        /* kept, then drawn again for a pick, a pause and progress */
        ach_card_draw_page(&st, &in, &out);
        CHECK(!out.rebuilt && out.sans_n > 0 && pb->n == n);
        in.sel = ACH_C4;
        ach_card_draw_page(&st, &in, &out); CHECK(out.rebuilt);
        in.paused = "Mods pause the run";
        ach_card_draw_page(&st, &in, &out); CHECK(out.rebuilt);
        st.progress[ACH_C4]++;
        ach_card_draw_page(&st, &in, &out); CHECK(out.rebuilt);
        ach_card_draw_page(&st, &in, &out); CHECK(!out.rebuilt);
        CHECK(layout == ACH_LAYOUT_PHONE ? out.zone_n == 15 : out.zone_n == 0);

        /* wider than 16:9: as far from one side as from the other */
        in.fw = 2340;
        ach_card_draw_page(&st, &in, &out);
        lo = 1e9f; hi = 0;
        for (i = 6; i < pb->n; i++) {   /* past the scrim */
            if (pb->v[i].x < lo) lo = pb->v[i].x;
            if (pb->v[i].x > hi) hi = pb->v[i].x;
        }
        printf("  2340 wide: %.0f to %.0f\n", lo, hi);
        CHECK(lo > 0 && hi < 2340 && lo - (2340 - hi) < 12 && lo - (2340 - hi) > -12);
    }

    /* the phone's zones, by where they are on a 2340x1080 screen */
    CHECK(ach_card_zone_at(&out, 200, 100) == ACH_Z_SIDE + 0);
    CHECK(ach_card_zone_at(&out, 200, 980) == ACH_Z_SIDE + 3);
    CHECK(ach_card_zone_at(&out, 900, 200) == ACH_Z_ROW + 20);   /* C's first */
    CHECK(ach_card_zone_at(&out, 900, 975) == ACH_Z_ROW + 29);   /* and last */
    CHECK(ach_card_zone_at(&out, 2210, 130) == ACH_Z_CLOSE);
    CHECK(ach_card_zone_at(&out, 1800, 500) == ACH_Z_NONE);
    for (i = 0; i < out.zone_n; i++) {      /* 48 dp at 3 px a dp, or a full row */
        const ach_zone *z = &out.zones[i];
        CHECK(z->what < ACH_Z_SIDE ? z->y1 - z->y0 > 84 : z->y1 - z->y0 >= 144);
        CHECK(z->x1 - z->x0 >= 144);
        CHECK(z->x0 >= 0 && z->y0 >= 0 && z->x1 <= 2340 && z->y1 <= 1080);
    }

    /* every track done: the heaviest page */
    for (i = 0; i < ACH_TRACKS; i++) full.unlocked[i] = 1;
    for (layout = ACH_LAYOUT_CARD; layout <= ACH_LAYOUT_PHONE; layout++) {
        in.layout = layout;
        n = ach_card_draw_page(&full, &in, &out);
        printf("layout %d, all done: %d verts, dropped %d\n", layout, n, pb->dropped);
        CHECK(pb->dropped == 0 && n <= ACH_CARD_PAGE_CAP);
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
    ach_card_draw_page(&full, &in, &out);
    CHECK(out.rebuilt && ach_card_page_buffer()->n > 0);    /* not a page freed since */
    ach_card_release();

    printf(fails ? "ach_card: %d FAILURES\n" : "ach_card: all pass\n", fails);
    return fails != 0;
}
