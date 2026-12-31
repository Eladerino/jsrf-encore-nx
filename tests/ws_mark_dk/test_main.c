/* Run with: python tests/ws_mark_dk/run.py */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#include "nv2a_wide.h"     /* the menus marks' codec */
#include "nv2a_backend.h"  /* Nv2aBackend, Nv2aRawBatch */

uint32_t nv2a_pb_scan(uint32_t start_va, uint32_t end_va);

#define GUEST_SPAN 0x90000000u
#define STREAM     0x80100000u
#define NOP        0x0100u
#define BEGIN_END  0x17FCu
#define ELEM32     0x1808u
#define FLIP_INC   0x012Cu
#define TAG(id)    (0x57534200u | (id))

static uint8_t *s_guest;
static uint32_t s_put;
static Nv2aRawBatch s_batch[8];
static unsigned s_nb, s_swm;
static int s_failures;

/* The executor's outside world, stubbed: the guest memory, and nothing
 * behind the back end but this test's own batch recorder. */
ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)(uintptr_t)s_guest; }
uint32_t g_xbox_image_lo, g_xbox_image_hi;
uint32_t xbox_ContiguousAllocatedBytes(void) { return 0; }
int xbox_log_quiet(void) { return 1; }
int xbox_nv2a_software_method_sync(uint32_t subch, uint32_t param)
{ (void)subch; (void)param; s_swm++; return 0; }
void xbox_nv2a_software_method(uint32_t subch, uint32_t param)
{ (void)subch; (void)param; s_swm++; }
int nv2a_backend_queue_on(void) { return 0; }
void nv2a_backend_queue_sync(int all) { (void)all; }
void nv2a_backend_queue_store(volatile uint32_t *word, uint32_t value)
{ *word = value; }
void nv2a_pb_time_begin(void) {}
void nv2a_pb_time_end(unsigned methods) { (void)methods; }

static void fake_draw_raw(const Nv2aRawBatch *b)
{
    if (s_nb < 8) s_batch[s_nb] = *b;
    s_nb++;
}
static const Nv2aBackend s_backend = { .draw_raw = fake_draw_raw };

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); s_failures++; } } while (0)

static void put(uint32_t method, uint32_t param)
{
    uint32_t w[2] = { 1u << 18 | method, param };
    memcpy(s_guest + s_put, w, 8);
    s_put += 8;
}

static void mark(unsigned piece, int side)
{
    put(NOP, nv2a_wide_hud_mark(piece, side, 0));
}

static void draw(void)
{
    put(BEGIN_END, 8);
    put(ELEM32, 0); put(ELEM32, 1); put(ELEM32, 2);
    put(BEGIN_END, 0);
}

static void walk(void)
{
    s_nb = 0;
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
    g_xbox_image_lo = 0;
    g_xbox_image_hi = 0xFFFFFFFFu;
    nv2a_backend_register(&s_backend);

    /* A plain menu's frame: FILL, then STRIP, no draw between. Both
     * marks have to reach the draw that follows, each on its own batch
     * field; with one shared field the STRIP would have replaced the
     * FILL and the menu would never fill. */
    mark(3, NV2A_WIDE_HUD_FILL);
    mark(8, NV2A_WIDE_HUD_STRIP);
    draw();
    walk();
    CHECK(s_nb == 1);
    CHECK(s_batch[0].ws_menu_fill == nv2a_wide_hud_mark(3, NV2A_WIDE_HUD_FILL, 0));
    CHECK(s_batch[0].ws_menu_strip == nv2a_wide_hud_mark(8, NV2A_WIDE_HUD_STRIP, 0));
    CHECK(s_batch[0].ws_mark == 0);
    CHECK(s_swm == 0);              /* a mark never becomes a software method */

    /* A part opens and draws; its closing mark is followed at once by a
     * FILL. The second draw's batch carries the close on ws_mark and
     * the fill on its own field: the part is closed AND the frame is
     * filled. With one field the fill would have replaced the close and
     * the part would have stayed open until the flip. */
    mark(7, NV2A_WIDE_HUD_LEFT);
    draw();
    mark(0, NV2A_WIDE_HUD_NONE);
    mark(4, NV2A_WIDE_HUD_FILL);
    draw();
    walk();
    CHECK(s_nb == 2);
    CHECK(s_batch[0].ws_mark == nv2a_wide_hud_mark(7, NV2A_WIDE_HUD_LEFT, 0));
    CHECK(s_batch[1].ws_mark == nv2a_wide_hud_mark(0, NV2A_WIDE_HUD_NONE, 0));
    CHECK(s_batch[1].ws_menu_fill == nv2a_wide_hud_mark(4, NV2A_WIDE_HUD_FILL, 0));

    /* The producer tag rides the same executor on its own batch field
     * (issue #82): the lap count's tag 3 reaches its draw and the
     * closing marker clears it for the next; the trick name's tag 5,
     * left open, is dropped by the flip. */
    put(NOP, TAG(3));
    draw();
    put(NOP, TAG(0));
    draw();
    walk();
    CHECK(s_nb == 2);
    CHECK(s_batch[0].ws_tag == 3 && s_batch[1].ws_tag == 0);
    CHECK(s_swm == 0);              /* a tag never becomes a software method */

    put(NOP, TAG(5));
    draw();
    put(FLIP_INC, 0);
    draw();
    walk();
    CHECK(s_nb == 2);
    CHECK(s_batch[0].ws_tag == 5 && s_batch[1].ws_tag == 0);

    /* The flip drops all three fields: a fill left open never fills
     * the next frame. */
    mark(5, NV2A_WIDE_HUD_FILL);
    put(FLIP_INC, 0);
    draw();
    walk();
    CHECK(s_nb == 1);
    CHECK(s_batch[0].ws_menu_fill == 0 && s_batch[0].ws_menu_strip == 0
          && s_batch[0].ws_mark == 0);

    if (s_failures) { printf("ws_mark_dk: %d failures\n", s_failures); return 1; }
    printf("ws_mark_dk: all cases pass\n");
    return 0;
}
