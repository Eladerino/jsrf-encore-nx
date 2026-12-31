/* Run with: python tests/ws_tag/run.py */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#include "nv2a_wide.h"   /* the menus marks' codec */

uint32_t nv2a_pb_scan(uint32_t start_va, uint32_t end_va);

#define GUEST_SPAN 0x90000000u
#define STREAM     0x80100000u
#define NOP        0x0100u
#define FLIP_STALL 0x0130u
#define BEGIN_END  0x17FCu
#define TAG(id)    (0x57534200u | (id))

static uint8_t *s_guest;
static uint32_t s_put;
static uint32_t s_drawn[8];         /* the marker each draw was made under */
static int s_flag_at[8];            /* the queueing function's flag, then */
static int s_mark_side[8];          /* the menus mark each draw was made under */
static unsigned s_mark_piece[8];
static int s_mark_fill[8];
static unsigned s_draws, s_swm;
static volatile int s_flag;
static int s_failures;

ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)(uintptr_t)s_guest; }
void xbox_nv2a_software_method(uint32_t subch, uint32_t param) { (void)subch; (void)param; s_swm++; }
void test_on_draw(uint32_t tag)
{
    if (s_draws < 8) { s_drawn[s_draws] = tag; s_flag_at[s_draws] = s_flag; }
    s_draws++;
}
void test_on_mark(int side, unsigned piece, int fill)
{
    if (s_draws < 8) {
        s_mark_side[s_draws] = side;
        s_mark_piece[s_draws] = piece;
        s_mark_fill[s_draws] = fill;
    }
}

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); s_failures++; } } while (0)

static void put(uint32_t method, uint32_t param)
{
    uint32_t w[2] = { 1u << 18 | method, param };
    memcpy(s_guest + s_put, w, 8);
    s_put += 8;
}

static void draw(void) { put(BEGIN_END, 8); put(BEGIN_END, 0); }

/* What the wrap of sub_00050690 does: queue the picture between markers. */
static void queue_preview(void)
{
    s_flag = 1;
    put(NOP, TAG(2));
    draw();
    put(NOP, TAG(0));
    s_flag = 0;
}

static void walk(void)
{
    s_draws = 0;
    s_swm = 0;
    nv2a_pb_scan(STREAM, s_put);
    s_put = STREAM;
}

int main(void)
{
    s_guest = mmap(NULL, GUEST_SPAN, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (s_guest == MAP_FAILED) { printf("FAIL: no guest memory\n"); return 1; }
    s_put = STREAM;

    /* The panel, the preview, then a boost blur's quad, in one frame. */
    draw();
    queue_preview();
    draw();
    walk();
    CHECK(s_draws == 3);
    CHECK(s_drawn[0] == 0 && s_drawn[1] == 2 && s_drawn[2] == 0);
    CHECK(s_flag_at[1] == 0);       /* why a plain flag cannot do this */
    CHECK(s_swm == 0);

    /* The title's own trap still goes through; a plain NOP does nothing. */
    put(NOP, 5);
    put(NOP, 0);
    walk();
    CHECK(s_swm == 1);

    /* The closing marker was refused for want of room: the flip ends it. */
    put(NOP, TAG(2));
    draw();
    put(FLIP_STALL, 0);
    draw();
    walk();
    CHECK(s_draws == 2 && s_drawn[0] == 2 && s_drawn[1] == 0);

    /* The HUD family's own tags ride the same stream (issue #82): the
     * lap count's 3 and the race position's 4 open and close around
     * their draws, and the trick name's 5, left open, ends at the flip. */
    put(NOP, TAG(3));
    draw();
    put(NOP, TAG(0));
    put(NOP, TAG(4));
    draw();
    put(NOP, TAG(0));
    walk();
    CHECK(s_draws == 2 && s_drawn[0] == 3 && s_drawn[1] == 4);
    CHECK(s_swm == 0);

    put(NOP, TAG(5));
    draw();
    put(FLIP_STALL, 0);
    draw();
    walk();
    CHECK(s_draws == 2 && s_drawn[0] == 5 && s_drawn[1] == 0);
    CHECK(s_swm == 0);

    /* The menus marker, through the same walk: open, then close. */
    put(NOP, nv2a_wide_hud_mark(7, NV2A_WIDE_HUD_LEFT, 0));
    draw();
    put(NOP, nv2a_wide_hud_mark(0, NV2A_WIDE_HUD_NONE, 0));
    draw();
    walk();
    CHECK(s_draws == 2);
    CHECK(s_mark_side[0] == NV2A_WIDE_HUD_LEFT && s_mark_piece[0] == 7);
    CHECK(s_mark_side[1] == NV2A_WIDE_HUD_NONE);
    CHECK(s_swm == 0);              /* a mark never becomes a software method */

    /* An unreadable code is dropped: the part it fell in is unchanged. */
    put(NOP, nv2a_wide_hud_mark(7, NV2A_WIDE_HUD_LEFT, 0));
    put(NOP, NV2A_WIDE_MARK_TAG | (3u << 8) | 14u);   /* a code past the table */
    draw();
    put(NOP, nv2a_wide_hud_mark(0, NV2A_WIDE_HUD_NONE, 0));
    walk();
    CHECK(s_draws == 1 && s_mark_side[0] == NV2A_WIDE_HUD_LEFT);
    CHECK(s_swm == 0);

    /* A lost closing menus mark ends at the flip, like the tag's. */
    put(NOP, nv2a_wide_hud_mark(9, NV2A_WIDE_HUD_RIGHT, 0));
    draw();
    put(FLIP_STALL, 0);
    draw();
    walk();
    CHECK(s_draws == 2 && s_mark_side[0] == NV2A_WIDE_HUD_RIGHT
          && s_mark_side[1] == NV2A_WIDE_HUD_NONE);

    /* A FILL mark arms the frame's fill; the draws after it see it. */
    put(NOP, nv2a_wide_hud_mark(0, NV2A_WIDE_HUD_FILL, 0));
    draw();
    put(NOP, nv2a_wide_hud_mark(0, NV2A_WIDE_HUD_NONE, 0));
    walk();
    CHECK(s_draws == 1 && s_mark_fill[0] == 1);
    CHECK(s_swm == 0);

    if (s_failures) return 1;
    printf("ws_tag: all cases pass\n");
    return 0;
}
