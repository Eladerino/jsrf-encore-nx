/* Stacked split screen on made-up guest memory: see run.py. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "hud_split.h"
#include "split_stack.h"

static uint8_t ram[0x280000];
#define MEM32(a) (*(uint32_t *)(void *)(ram + (a)))
#define MEMF(a) (*(float *)(void *)(ram + (a)))
typedef void (*recomp_func_t)(void);
static uint32_t g_esp, g_ecx;
static int xbox_guest_span(uint32_t a, uint32_t n) { return a >= 0x1000u && a < sizeof ram && n <= sizeof ram - a; }
static recomp_func_t recomp_lookup(uint32_t va);
static int ws43_log_on(void) { return 0; }
static int nv2a_ws_true_wide(void) { return 0; }
static void ws43_census(uint32_t esp) { (void)esp; }
static void ws_widen_culling(uint32_t cam) { (void)cam; }
static int notes, row;
void nv2a_ws_note_split(void) { notes++; }
static uint32_t split_stack_camera(uint32_t *angle);

#include "stack.h"
int dk_menu_split_stacked(void) { return row; }

static int bad;
#define CHECK(x) do { if (!(x)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
#define NEAR(a, b, e) do { const double a_ = (a), b_ = (b); if (!(fabs(a_ - b_) <= (e))) { bad++; printf("FAIL line %d: %s is %g, not %g\n", __LINE__, #a, a_, b_); } } while (0)
enum { MGR = 0x2000, DEV = 0x20000, NODE = 0x21000, STACK = 0x3F000 };

/* The game's own: what setting the camera leaves behind (CMGameGL's
 * SetProjection, UpdateProjection and UpdateViewVolume). */
static double tanh_, focal, shape, top;
void sub_00153FE0_gen(void)
{
    const uint32_t dev = MEM32(g_esp + 4), angle = MEM32(g_esp + 8);
    const int w = (int)MEM32(STACK_VIEW_VA + 8), h = (int)MEM32(STACK_VIEW_VA + 12);
    const float pixel = MEMF(dev + STACK_DEV_PIXEL);
    MEM32(dev + STACK_DEV_ANGLE) = angle;
    tanh_ = tan((double)(angle >> 1) * 2 * 3.14159265358979 / 65536);
    focal = (w >> 1) / tanh_;
    shape = w / ((double)h * pixel);                    /* _22 */
    top = (h >> 1) * pixel * tanh_ / (w >> 1);          /* the slope culled to */
    g_esp += 20;
}
static void camera(uint32_t x, uint32_t y, uint32_t w, uint32_t h, double deg)
{
    MEM32(STACK_VIEW_VA) = x; MEM32(STACK_VIEW_VA + 4) = y; MEM32(STACK_VIEW_VA + 8) = w; MEM32(STACK_VIEW_VA + 12) = h;
    g_esp = STACK; MEM32(STACK + 4) = DEV; MEM32(STACK + 8) = STACK_DEG(deg); g_ecx = STACK_DEV_VT;
    sub_00153FE0();
    CHECK(g_esp == STACK + 20);
    CHECK(MEM32(DEV + STACK_DEV_ANGLE) == STACK_DEG(deg));      /* whatever was done, the game's own is what it finds */
}
/* A spot in front of the camera, on the picture (ProjectToScreen). */
static void spot(double x, double y, double z, double *sx, double *sy)
{
    const double X = (int)MEM32(STACK_VIEW_VA), Y = (int)MEM32(STACK_VIEW_VA + 4), w = (int)MEM32(STACK_VIEW_VA + 8), h = (int)MEM32(STACK_VIEW_VA + 12);
    *sx = X + w / 2 + x / z * focal; *sy = Y + h / 2 - y / z * focal;
}
/* A marker's draw: the thing it marks, 30 off and 12 right, 5 up, seen by a
 * 75 degree camera; the sum is CPlayerBubble::PlaceSprite's for two. */
static double at[2], want[2];
static void marker_draw(int i)
{
    const uint32_t node = g_ecx, who = MEM32(node + k_stack_marker[i].who), add = node + k_stack_marker[i].add;
    const uint32_t *v = (const uint32_t *)(const void *)(ram + 0x215668 + 16 * who);
    const uint32_t part[4] = { v[0], v[1], v[2], v[3] };
    double ox, oy;
    camera(part[0], part[1], part[2] - part[0], part[3] - part[1], 75);
    spot(12, 5, 30, &want[0], &want[1]);
    ox = (want[0] - (who ? 320 : 0)) * 0.2;
    oy = (2 * want[1] - 240) * -0.1;
    camera(part[0], part[1], part[2] - part[0], part[3] - part[1], 3);
    spot(MEMF(add) + ox, MEMF(add + 4) + oy, 1220, &at[0], &at[1]);
    g_esp = STACK + 8;
}
static void m0(void) { marker_draw(0); }
static void m1(void) { marker_draw(1); }
static void m2(void) { marker_draw(2); }
static recomp_func_t recomp_lookup(uint32_t va) { return va == 0x100D80 ? m0 : va == 0x1068E0 ? m1 : va == 0x105070 ? m2 : (recomp_func_t)0; }

static void game(int players)
{
    int i, k;
    memset(ram, 0, sizeof ram);
    MEM32(0x22FCE0) = MGR;
    MEM32(MGR + 0x7868 + 48) = (uint32_t)players;
    MEM32(DEV) = STACK_DEV_VT; MEMF(DEV + STACK_DEV_PIXEL) = 1;
    for (i = 0; i < STACK_ROWS; i++)
        for (k = 0; k < k_stack_row[i].n; k++) MEM32(k_stack_row[i].va + 4u * (uint32_t)k) = stack_word(&k_stack_row[i], k_stack_row[i].side, k);
    /* and something in the rows on both sides of each */
    for (i = 0; i < STACK_ROWS; i++) MEM32(k_stack_row[i].va - 4) = MEM32(k_stack_row[i].va + 4u * (uint32_t)k_stack_row[i].n) = 0xABCD0000u + (uint32_t)i;
}

int main(void)
{
    static uint8_t before[sizeof ram];
    double fx, fy, hx, hy;
    int i, k, n, was;

    /* the row, there and back, and nothing else written */
    game(2); memcpy(before, ram, sizeof ram);
    row = 0; split_stack_sync(); CHECK(!split_stacked() && !memcmp(before, ram, sizeof ram));
    row = 1; split_stack_sync(); CHECK(split_stacked() && split_stack_two());
    CHECK(MEM32(0x215668) == 0 && MEM32(0x215670) == 640 && MEM32(0x215674) == 240 && MEM32(0x21567C) == 240 && MEM32(0x215684) == 480);
    for (i = n = 0; i < (int)sizeof ram; i += 4) n += memcmp(ram + i, before + i, 4) != 0;
    for (i = k = 0; i < STACK_ROWS; i++) { int j; for (j = 0; j < k_stack_row[i].n; j++) k += stack_word(&k_stack_row[i], k_stack_row[i].side, j) != stack_word(&k_stack_row[i], k_stack_row[i].stack, j); }
    CHECK(n == k && k > 40);
    for (i = 0; i < STACK_ROWS; i++) CHECK(MEM32(k_stack_row[i].va - 4) == 0xABCD0000u + (uint32_t)i || i == 0);
    row = 0; split_stack_sync(); CHECK(!split_stacked() && !memcmp(before, ram, sizeof ram));
    row = 1; split_stack_sync(); game(2); split_stack_sync(); CHECK(split_stacked() && MEM32(0x215670) == 640);  /* the game started over */

    /* the two parts: each its own half, all of the screen between them, and the
     * places that go with them inside their own */
    for (i = 0; i < 2; i++) {
        const float y0 = 240.0f * (float)i, *gauge = (float *)(void *)(ram + 0x2205B8 + 12 * i), *place = (float *)(void *)(ram + 0x2202C0 + 12 * i),
                    *lap = (float *)(void *)(ram + 0x2203C0 + 12 * i), *cans = (float *)(void *)(ram + 0x2212B0 + 12 * i);
        CHECK(MEM32(0x215668 + 16 * i + 4) == 240u * (unsigned)i && MEM32(0x215668 + 16 * i + 12) == 240u * (unsigned)i + 240u);
        CHECK(36 + gauge[1] >= y0 && 36 + 12 + gauge[1] <= y0 + 240 && 447 + gauge[0] < 640);
        CHECK(152 + place[1] >= y0 && 152 + 27 + place[1] <= y0 + 240 && 530 + 25 + place[0] <= 640);
        CHECK(122 + lap[1] >= y0 && 122 + 27 + lap[1] <= y0 + 240 && 520 + lap[0] > 0);
        CHECK(86 + cans[1] >= y0 && 86 + 19 + cans[1] <= y0 + 240);
    }

    /* the street, in each part: its shape right, wider than the game's, and the
     * skater in it head to foot (14 up is looked at, from 38 off) */
    for (i = 0; i < 2; i++) {
        was = notes;
        camera(0, 240u * (unsigned)i, 640, 240, 75);
        CHECK(notes == was + 1);
        NEAR(tanh_, tan(50 * 3.14159265 / 180), 2e-3);
        NEAR(shape, 640.0 / 240, 1e-6);                 /* square pixels */
        NEAR(top, tanh_ * 240 / 640, 1e-6);             /* culled to just what is seen */
        CHECK(38 * top > 14 && 38 * top < 20);
        spot(0, -14, 38, &fx, &fy); spot(0, 2, 38, &hx, &hy);
        CHECK(fy < 240 * (i + 1) && hy > 240 * i && fx == 320);
    }
    /* a sprite is as big as in one of four's parts, and as far down */
    camera(0, 0, 640, 240, 3); spot(1, 0, 1220, &fx, &fy); spot(0, 0, 1220, &hx, &hy);
    k = row; row = 0; split_stack_sync(); MEM32(MGR + 0x7868 + 48) = 4;
    { double ax, ay, bx, by; camera(320, 0, 320, 240, 3); spot(1, 0, 1220, &ax, &ay); spot(0, 0, 1220, &bx, &by); NEAR(fx - hx, ax - bx, 0.02); CHECK(hy == by); NEAR(ax - bx, 5, 0.02);
      /* so the right-hand places of the four's are the same spot on the screen: 32 more from the middle */
      camera(320, 0, 320, 240, 3); spot(-8 + 20, 0, 1220, &ax, &ay);
      row = k; split_stack_sync(); MEM32(MGR + 0x7868 + 48) = 2;
      camera(0, 0, 640, 240, 3); spot(24 + 20, 0, 1220, &bx, &by); NEAR(ax, bx, 0.3); }

    /* not ours: one, three or four, side by side's own shape, a cutscene's halves, a menu's page */
    { static const struct { int players; uint32_t v[4]; int row; } not_ours[] = {
          { 1, { 0, 0, 640, 480 }, 1 }, { 1, { 0, 0, 640, 240 }, 1 }, { 1, { 0, 240, 640, 240 }, 1 }, { 3, { 0, 0, 320, 240 }, 1 }, { 3, { 160, 240, 320, 240 }, 1 },
          { 4, { 320, 240, 320, 240 }, 1 }, { 2, { 0, 0, 640, 480 }, 1 }, { 2, { 51, 42, 159, 19 }, 1 }, { 2, { 0, 0, 320, 480 }, 0 }, { 2, { 0, 0, 640, 240 }, 0 } };
      for (i = 0; i < (int)(sizeof not_ours / sizeof not_ours[0]); i++) {
          const uint32_t *v = not_ours[i].v;
          row = not_ours[i].row; split_stack_sync(); MEM32(MGR + 0x7868 + 48) = (uint32_t)not_ours[i].players;
          was = notes;
          camera(v[0], v[1], v[2], v[3], 75);
          NEAR(tanh_, tan(37.5 * 3.14159265 / 180), 1e-3); CHECK(notes == was && MEMF(DEV + STACK_DEV_PIXEL) == 1);
      } }
    row = 1; split_stack_sync(); MEM32(MGR + 0x7868 + 48) = 2;

    /* a boost: into a square picture, then laid over the part */
    split_stack_view(1);
    camera(0, 0, 512, 512, 75);
    NEAR(tanh_, tan(50 * 3.14159265 / 180), 2e-3); NEAR(shape, 640.0 / 240, 1e-6); NEAR(top, tanh_ * 240 / 640, 1e-5);
    CHECK(MEMF(DEV + STACK_DEV_PIXEL) != 1);
    camera(0, 0, 512, 512, 75); NEAR(shape, 640.0 / 240, 1e-6);
    camera(0, 0, 640, 240, 60); CHECK(MEMF(DEV + STACK_DEV_PIXEL) == 1); NEAR(shape, 640.0 / 240, 1e-6); NEAR(tanh_, 2 * tan(3.14159265 / 6), 2e-3);
    /* the frames between go into the small one: the same shape and the same angle */
    camera(0, 0, 128, 128, 75); NEAR(shape, 640.0 / 240, 1e-6);
    camera(0, 0, 256, 256, 75); NEAR(shape, 1, 1e-6);     /* not a boost's */
    camera(0, 0, 512, 512, 75); split_stack_view(0); CHECK(MEMF(DEV + STACK_DEV_PIXEL) == 1);
    camera(0, 0, 512, 512, 75); NEAR(shape, 1, 1e-6);     /* and a square picture at any other time is its own */

    /* the device as the first argument, or in the register alone; anything else is not touched */
    { uint32_t a = 0;
      MEM32(STACK_VIEW_VA + 8) = 640; MEM32(STACK_VIEW_VA + 12) = 240; MEM32(STACK_VIEW_VA) = MEM32(STACK_VIEW_VA + 4) = 0;
      g_esp = STACK; MEM32(STACK + 4) = STACK_DEG(75); MEM32(STACK + 8) = 0x3F800000; g_ecx = DEV;
      CHECK(split_stack_camera(&a) == DEV && a == STACK_DEG(75) && MEM32(STACK + 4) > a && MEM32(STACK + 8) == 0x3F800000);
      g_ecx = NODE; MEM32(STACK + 4) = NODE; CHECK(!split_stack_camera(&a) && MEM32(STACK + 4) == NODE);
      g_esp = 4; CHECK(!split_stack_camera(&a)); }

    /* the markers: on their mark in both parts, and only then moved */
    for (i = 0; i < STACK_MARKERS; i++) {
        const recomp_func_t f = split_stack_hook(k_stack_marker[i].va);
        uint32_t add = NODE + k_stack_marker[i].add;
        CHECK(f != 0);
        for (k = 0; f && k < 2; k++) {
            memset(ram + NODE, 0, 0x200);
            MEM32(NODE + k_stack_marker[i].who) = (uint32_t)k; MEMF(add) = -32; MEMF(add + 4) = 24; MEMF(add + 8) = 1220;
            g_ecx = NODE; f();
            NEAR(at[0], want[0], 0.35); NEAR(at[1], want[1], 0.35);
            CHECK(want[1] > 240 * k && want[1] < 240 * k + 240);
            CHECK(MEMF(add) == -32 && MEMF(add + 4) == 24 && MEMF(add + 8) == 1220);
        }
        MEMF(add) = 7; g_ecx = NODE; f(); CHECK(MEMF(add) == 7);        /* not where the game puts it */
        MEMF(add) = -32; row = 0; split_stack_sync(); CHECK(!split_stack_hook(k_stack_marker[i].va));
        MEM32(NODE + k_stack_marker[i].who) = 0; g_ecx = NODE; f(); NEAR(at[0], want[0], 0.35); NEAR(at[1], want[1], 0.35);  /* side by side, as the game has it */
        row = 1; split_stack_sync();
    }
    CHECK(!split_stack_hook(0x100D84));

    /* a layout that isn't the one we know: all of it left alone, for good */
    game(2); MEMF(k_stack_row[6].va) = -428; memcpy(before, ram, sizeof ram);
    split_stack_sync(); CHECK(!split_stacked() && !memcmp(before, ram, sizeof ram));
    game(2); memcpy(before, ram, sizeof ram); split_stack_sync(); CHECK(!split_stacked() && !memcmp(before, ram, sizeof ram));

    if (!bad) printf("split_stack: all hold\n");
    return bad != 0;
}
