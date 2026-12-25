/* tests/stick_feel -- D2's pure shaping (port/stick_feel.h),
 * driven without the game.
 *
 * sweep:    a sweep table over stick positions -- inside the zone
 *           nothing, the edge starts at the first live value, the
 *           rim reaches exactly 1.0, and the output grows smoothly
 *           (monotone, direction kept) along every ray.
 * nosnap:   no axis snapping -- a shallow push and a diagonal near
 *           the centre keep both axes alive, where the stock
 *           per-axis zeroing kills the small axis outright.
 * original: ORIGINAL STICK reproduces the stock output exactly --
 *           the bridge passes the axes through untouched, so the
 *           stock poll's zeroing sees exactly what it always saw.
 * guest:    the dead zone property the wrap hands the game.
 * bootread: the saved ORIGINAL STICK key resolves before the boot
 *           write that consumes it (row 967 fix 4).
 * rawcam:   the right stick noted before shaping is the pad's own,
 *           the feed the right-stick camera reads (row 967 fix 4);
 *           and the per-poll zero: a poll whose sources stay
 *           silent (touch released, pad gone) reads (0,0), and
 *           other ports never note (Review 2, findings F1). The
 *           case drives the header's running note/read functions
 *           over its own storage, not a copy of them.
 * cam:      the camera speed and inverts -- 100% is the baseline
 *           shape unchanged, the rim clamps, the flips flip.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "stick_feel.h"

/* The raw note's storage: the pad bridge owns it in the game;
 * the suite provides its own, as the header's contract allows. */
volatile int stick_raw_rx, stick_raw_ry, stick_raw_valid;

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    printf("  FAIL: %s (line %d)\n", #cond, __LINE__); fails++; } } while (0)
static int feq(float a, float b, float tol) { return fabsf(a - b) <= tol; }
static float mag16(short x, short y)
{ return sqrtf((float)x * (float)x + (float)y * (float)y) / 32767.0f; }

static void case_sweep(void)
{
    /* The sweep table: positions along eight rays, magnitudes from
     * rest to past the rim, at the Switch default zone (12%). */
    static const float dirs[8][2] = {
        { 1.0f, 0.0f }, { 0.7071f, 0.7071f }, { 0.0f, 1.0f }, { -0.7071f, 0.7071f },
        { -1.0f, 0.0f }, { -0.7071f, -0.7071f }, { 0.0f, -1.0f }, { 0.7071f, -0.7071f }
    };
    int d, i;
    for (d = 0; d < 8; d++) {
        float prev = -1.0f;
        for (i = 0; i <= 40; i++) {
            float m = (float)i / 40.0f;         /* 0 .. 1 in 2.5% steps */
            short axes[4] = {
                stick_float_to_s16(dirs[d][0] * m), stick_float_to_s16(dirs[d][1] * m), 0, 0
            };
            float om;
            stick_shape_axes(axes, 12, 0);
            om = mag16(axes[0], axes[1]);
            if (m <= 0.10f) CHECK(om == 0.0f);                    /* inside the zone */
            if (m > 0.125f) {
                CHECK(om >= STICK_FIRST_LIVE_LEFT - 0.01f);       /* at/past the edge: live at once */
                CHECK(om >= prev - 0.001f);                       /* never steps back */
                prev = om;
            }
            if (m == 1.0f) CHECK(feq(om, 1.0f, 0.001f));          /* the rim reaches 1.0 */
        }
    }
    /* The edge itself: just outside 12% along an axis, the output
     * magnitude is the first live value, not a hair above zero. */
    {
        short axes[4] = { stick_float_to_s16(0.13f), 0, 0, 0 };
        stick_shape_axes(axes, 12, 0);
        CHECK(feq(mag16(axes[0], axes[1]), STICK_FIRST_LIVE_LEFT, 0.01f));
    }
    /* The corner (past the rim): magnitude clamps to exactly 1.0,
     * direction kept. */
    {
        short axes[4] = { 32767, 32767, 0, 0 };
        stick_shape_axes(axes, 12, 0);
        CHECK(axes[0] == axes[1]);
        CHECK(feq(mag16(axes[0], axes[1]), 1.0f, 0.001f));
    }
    /* Zone extremes: 0% is live from the first touch (at the first
     * live value), 40% holds until 40%. */
    {
        short a0[4] = { stick_float_to_s16(0.02f), 0, 0, 0 };
        short a40[4] = { stick_float_to_s16(0.39f), 0, 0, 0 };
        stick_shape_axes(a0, 0, 0);
        CHECK(feq(mag16(a0[0], a0[1]), STICK_FIRST_LIVE_LEFT, 0.02f));
        stick_shape_axes(a40, 40, 0);
        CHECK(a40[0] == 0 && a40[1] == 0);
    }
    /* The right stick: its own first live value (0.25) at the edge,
     * 1.0 at the rim. */
    {
        short axes[4] = { 0, 0, stick_float_to_s16(0.13f), 0 };
        stick_shape_axes(axes, 12, 0);
        CHECK(feq(mag16(axes[2], axes[3]), STICK_FIRST_LIVE_RIGHT, 0.01f));
        axes[2] = 32767; axes[3] = 0;
        stick_shape_axes(axes, 12, 0);
        CHECK(axes[2] == 32767 && axes[3] == 0);
    }
    printf("sweep: edge at the first live value, rim at 1.0, smooth along every ray\n");
}

static void case_nosnap(void)
{
    /* A shallow push: mostly X, a little Y. Stock zeroes the Y axis
     * on its own (below its square zone) and the skater snaps to
     * the X axis; the round zone keeps both, in proportion. */
    short axes[4] = { stick_float_to_s16(0.30f), stick_float_to_s16(0.03f), 0, 0 };
    CHECK(stick_stock_axis(axes[1]) == 0);        /* stock: Y is dead */
    CHECK(stick_stock_axis(axes[0]) != 0);
    stick_shape_axes(axes, 12, 0);
    CHECK(axes[0] != 0 && axes[1] != 0);
    CHECK(feq((float)axes[1] / (float)axes[0], 0.1f, 0.01f));   /* direction kept */
    /* A diagonal near the centre: both axes equal, both alive, at
     * every step out -- no staircase. */
    {
        int i;
        short prev = 0;
        for (i = 0; i <= 10; i++) {
            float m = 0.13f + 0.02f * (float)i;
            short a[4] = { stick_float_to_s16(m * 0.7071f), stick_float_to_s16(m * 0.7071f), 0, 0 };
            stick_shape_axes(a, 12, 0);
            CHECK(a[0] == a[1] || a[0] == a[1] + 1 || a[0] + 1 == a[1]);
            CHECK(a[0] > prev);                   /* strictly growing, no plateau snap */
            prev = a[0];
        }
    }
    printf("nosnap: shallow and diagonal pushes keep both axes, in proportion\n");
}

static void case_original(void)
{
    /* ORIGINAL: the bridge is the identity, so what the stock poll
     * makes of the state is the stock output, exactly, everywhere
     * on the sweep grid. */
    int i, j;
    for (i = -20; i <= 20; i++) {
        for (j = -20; j <= 20; j++) {
            short raw[4] = {
                stick_float_to_s16((float)i / 20.0f), stick_float_to_s16((float)j / 20.0f),
                stick_float_to_s16((float)j / 20.0f), stick_float_to_s16((float)-i / 20.0f)
            };
            short shaped[4];
            int k;
            memcpy(shaped, raw, sizeof raw);
            stick_shape_axes(shaped, 12, 1);
            for (k = 0; k < 4; k++) {
                CHECK(shaped[k] == raw[k]);
                CHECK(stick_stock_axis(shaped[k]) == stick_stock_axis(raw[k]));
            }
        }
    }
    printf("original: pass-through exact, stock output reproduced exactly\n");
}

static void case_bootread(void)
{
    /* The resolution the boot-time getter makes (stick_feel.h): the
     * variable stands over the saved key, and with neither, off. */
    CHECK(stick_original_saved(0, 0, 0) == 0);
    CHECK(stick_original_saved(0, 0, 1) == 1);   /* the saved key, read before the boot write */
    CHECK(stick_original_saved(1, 0, 1) == 0);   /* the variable stands over the file */
    CHECK(stick_original_saved(1, 1, 0) == 1);
    /* And the answer drives the guest property as before. */
    CHECK(stick_guest_deadzone(stick_original_saved(0, 0, 1)) == STICK_STOCK_DEADZONE);
    CHECK(stick_guest_deadzone(stick_original_saved(0, 0, 0)) == 0);
    printf("bootread: saved ORIGINAL STICK resolves before the boot write, variable over file\n");
}

static void case_rawcam(void)
{
    /* The camera's raw feed: the bridge notes the right stick
     * before shaping, so the noted values are the pad's own, while
     * the shaped state the game gets has the round dead zone's
     * first-live jump in it -- at a 30% push the two already differ,
     * which is the double shaping the camera used to apply its own
     * dead zone and curve on top of. */
    short raw[4] = { 0, 0, stick_float_to_s16(0.30f), 0 };
    short shaped[4];
    memcpy(shaped, raw, sizeof raw);
    stick_shape_axes(shaped, 12, 0);
    CHECK(raw[2] == stick_float_to_s16(0.30f) && raw[3] == 0);   /* the note is untouched */
    CHECK(shaped[2] != raw[2]);                                  /* the game gets the shaped stick */
    CHECK(feq(mag16(shaped[2], shaped[3]), 0.4034f, 0.01f));     /* first-live rescale applied */
    CHECK(feq(mag16(raw[2], raw[3]), 0.30f, 0.01f));             /* the camera starts from 0.30 */
    /* Under ORIGINAL STICK there is no shaping, so raw and shaped
     * agree and the camera sees the stock stick, as it should. */
    memcpy(shaped, raw, sizeof raw);
    stick_shape_axes(shaped, 12, 1);
    CHECK(shaped[2] == raw[2] && shaped[3] == raw[3]);
    /* The per-poll zero (Review 2, F1), through the running
     * note/read functions: each poll begins at (0,0) and a source
     * overwrites it; a poll with no source keeps the zero. */
    {
        short x = -1, y = -1;
        stick_raw_valid = 0;
        CHECK(stick_raw_read(&x, &y) == 0);          /* no poll yet: the caller falls back */
        stick_raw_poll_begin(0);
        stick_raw_note(0, 20000, 0);                 /* the pad pushes right */
        CHECK(stick_raw_read(&x, &y) == 1 && x == 20000 && y == 0);
        stick_raw_poll_begin(0);
        stick_raw_note(0, 0, 15000);                 /* the touch stick replaces it */
        CHECK(stick_raw_read(&x, &y) == 1 && x == 0 && y == 15000);
        stick_raw_poll_begin(0);                     /* touch released: nothing notes */
        CHECK(stick_raw_read(&x, &y) == 1 && x == 0 && y == 0);
        stick_raw_poll_begin(0);                     /* the pad is gone: nothing notes */
        CHECK(stick_raw_read(&x, &y) == 1 && x == 0 && y == 0);
        stick_raw_note(1, 9000, 9000);               /* another port never notes */
        stick_raw_poll_begin(1);
        CHECK(stick_raw_read(&x, &y) == 1 && x == 0 && y == 0);
    }
    printf("rawcam: the camera's raw right stick is the pad's own, shaping kept for the game; a silent poll reads zero\n");
}

static void case_guest(void)
{
    CHECK(stick_guest_deadzone(0) == 0);
    CHECK(stick_guest_deadzone(1) == STICK_STOCK_DEADZONE);
    CHECK(STICK_STOCK_DEADZONE == 2500);
    /* The stock threshold the poll derives from 2500, in counts. */
    CHECK(stick_stock_axis(8190) == 0);
    CHECK(stick_stock_axis(8191) == 8191);
    CHECK(stick_stock_axis(-8190) == 0);
    CHECK(stick_stock_axis(-8191) == -8191);
    printf("guest: property 0 shaped, 2500 under ORIGINAL, stock threshold 8191\n");
}

static void case_cam(void)
{
    float x, y;
    /* 100%, no inverts: the baseline shape, unchanged. */
    stick_cam_shape(0.3f, -0.4f, 100, 0, 0, &x, &y);
    CHECK(feq(x, 0.3f, 1e-6f) && feq(y, -0.4f, 1e-6f));
    /* 200% doubles a small push; 50% halves it. */
    stick_cam_shape(0.3f, 0.0f, 200, 0, 0, &x, &y);
    CHECK(feq(x, 0.6f, 1e-6f));
    stick_cam_shape(0.3f, 0.0f, 50, 0, 0, &x, &y);
    CHECK(feq(x, 0.15f, 1e-6f));
    /* Past the rim at 200%: clamped to 1.0, direction kept. */
    stick_cam_shape(0.6f, 0.8f, 200, 0, 0, &x, &y);
    CHECK(feq(sqrtf(x * x + y * y), 1.0f, 1e-6f));
    CHECK(feq(y / x, 0.8f / 0.6f, 1e-5f));
    /* The inverts flip their own axis only. */
    stick_cam_shape(0.3f, -0.4f, 100, 1, 0, &x, &y);
    CHECK(feq(x, -0.3f, 1e-6f) && feq(y, -0.4f, 1e-6f));
    stick_cam_shape(0.3f, -0.4f, 100, 0, 1, &x, &y);
    CHECK(feq(x, 0.3f, 1e-6f) && feq(y, 0.4f, 1e-6f));
    printf("cam: 100%% unchanged, speed scales and clamps, inverts flip their axis\n");
}

int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "sweep")) case_sweep();
    else if (!strcmp(c, "nosnap")) case_nosnap();
    else if (!strcmp(c, "original")) case_original();
    else if (!strcmp(c, "guest")) case_guest();
    else if (!strcmp(c, "bootread")) case_bootread();
    else if (!strcmp(c, "rawcam")) case_rawcam();
    else if (!strcmp(c, "cam")) case_cam();
    else { printf("unknown case '%s'\n", c); return 2; }
    if (fails) { printf("%s: %d failure(s)\n", c, fails); return 1; }
    return 0;
}
