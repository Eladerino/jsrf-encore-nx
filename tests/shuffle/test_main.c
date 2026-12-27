/* Run with: python tests/shuffle/run.py */
#include "../../port/recomp_manual.c"

#define CAM 0x100000u
#define WHO 0x110000u
#define DRV 0x120000u
#define DRV2 0x122000u
#define MGR 0x130000u
#define STATS 0x140000u
#define PARAMS 0x151000u
#define DEG(d) ((int)((d) * 65536.0 / 360.0))
#define SKATE 1.62f
#define TOP 2.7777f
/* the pad's held bits, as the game latches them (the pressed edge of a
 * bit is the bit sixteen up: sub_0007FAA0 tests 0x200000 for the click) */
#define B_JUMP 1
#define B_BOOST 2
#define B_TRICK3 8
#define B_TRICK2 0x10
#define B_CLICK 0x20

ptrdiff_t g_xbox_mem_offset;
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
static uint8_t *M;
static int fails, checks;
extern int shmode, shsteer, shspeed;    /* prefs.c */
uint32_t nv2a_gl_flips(void) { return 0; }
const char *encore_env_get(const char *k) { return getenv(k); }

static uint32_t *U(uint32_t a) { return (uint32_t *)(M + a); }
static int32_t *I(uint32_t a) { return (int32_t *)(M + a); }
static float *F(uint32_t a) { return (float *)(M + a); }
#define YAW (*I(WHO + 0xCC0))
#define SPEED (*F(WHO + 0xCD4))
#define DECEL (*F(WHO + 0x12C))
#define SLIDE (*U(WHO + 0xE74))
#define TIMER (*U(WHO + 0xE60))
#define COUNT (*I(WHO + 0x1050))
#define ACCUM (*I(WHO + 0x104C))
#define EQ(a, b) do { long x_ = (long)(a), y_ = (long)(b); checks++; \
    if (x_ != y_) { fails++; printf("line %d: %s is %ld, not %ld\n", __LINE__, #a, x_, y_); } } while (0)
#define NEAR(a, b, e) do { double x_ = (a), y_ = (b); checks++; \
    if (!(fabs(x_ - y_) <= (e))) { fails++; printf("line %d: %s is %.4f, not %.4f\n", __LINE__, #a, x_, y_); } } while (0)

/* ---- the game's side ---- */
static int slide_hooks, bank_events, end_calls, bb10_calls, bb30_calls, lookup_miss;

/* the slide's own sound and spray hook, and the combo end the bar's
 * banking calls by name */
static void fake_slide_hook(void) { EQ(g_ecx, WHO); slide_hooks++; }
static void fake_combo_end(void);
recomp_func_t recomp_lookup(uint32_t va)
{
    if (va == 0x000A22F0u) return fake_slide_hook;
    if (va == 0x0009C350u && !lookup_miss) return fake_combo_end;
    return 0;
}
static void fake_combo_end(void) { sub_0009C350_gen(); }

/* the combo end: banks the count event, then clears the fields */
void sub_0009C350_gen(void)
{
    end_calls++;
    if (COUNT > 0) bank_events++;
    *I(WHO + 0xC4C) = 0; *I(WHO + 0xC50) = 0; ACCUM = 0; COUNT = 0; *I(WHO + 0x1B8) = 0;
}
/* the silent clears */
void sub_0009BB10_gen(void) { bb10_calls++; *I(WHO + 0xC4C) = 0; *I(WHO + 0xC50) = 0; ACCUM = 0; }
void sub_0009BB30_gen(void) { bb30_calls++; COUNT = 0; }

/* the landing picker: a move start, which ends the combo but for move 10 */
static int pick_move = 1;
void sub_00099F10_gen(void)
{
    if (pick_move != 10) { g_ecx = WHO; sub_0009C350(); }
}

/* the game's item button: a boost, at the CLASSIC price */
void sub_0009C690_gen(void)
{
    if (*I(WHO + 0xFB4) < 0 && (*U(DRV + 0x8C4) & 0x20000u) && !TIMER && *I(WHO + 0xFA0) >= 10) {
        *I(WHO + 0xFA0) -= 10;
        TIMER = 180;
    }
}

/* the ground mover, with the slide in it: the entry the census read
 * (sub_000A0F10's own writes, in its order), the bleed applied a pass,
 * and a lean that charges toward the held stick and turns the heading.
 * The lean's size is a model; what is checked is what the port does
 * with the turn it makes, not the game's exact rate. */
void sub_000A0F10_gen(void)
{
    const uint32_t params = *U(WHO + 0x2A0);
    const uint32_t latch = *U(DRV + 0x8C4);
    if (!SLIDE) {
        if ((latch & 0x200000u) && SPEED > *F(params + 0x14)) {
            TIMER = 0; SLIDE = 1; *U(WHO + 0x134) = 0; *F(WHO + 0x130) = 0;
            SPEED -= *F(params + 0x1C);
            DECEL = -(SPEED / *F(params + 0x18));
            *U(WHO + 0x11C) = 0x83; *U(WHO + 0x118) = 0; slide_hooks++;
            *U(WHO + 0xA80) = 0;
        }
    } else if (latch & 0x200000u) {
        SLIDE = 0; *U(WHO + 0x11C) = 0x84; *U(WHO + 0x118) = 1;
    }
    if (SLIDE) {
        const int diff = (int16_t)(uint16_t)(*U(DRV + 0x8BC) - (uint32_t)YAW);
        float lean = *F(WHO + 0x130);
        if (*F(DRV + 0x8C0) > 0.5f && (diff > 0x2AAA || diff < -0x2AAA))
            lean += diff > 0 ? 0.1f : -0.1f;
        else
            lean += lean > 0 ? -0.1f : lean < 0 ? 0.1f : 0;
        if (lean > 1) lean = 1;
        if (lean < -1) lean = -1;
        *F(WHO + 0x130) = lean;
        YAW += (int)(lean * 182.0f);
        SPEED += DECEL;
        if (SPEED < 0) SPEED = 0;
        if (SPEED <= 0.23148148f) SLIDE = 0;
    }
    g_eax = 3;
}
/* steps the hooks name but these tests never drive */
void sub_0009A170_gen(void) {}
void sub_00094AB0_gen(void) {}
void sub_000A2960_gen(void) {}
void sub_00013A80_gen(void) {}
void sub_000A5070_gen(void) {}
int kernel_flipq_on(void) { return 0; }

static int was;
static void buttons(int b)
{
    *U(DRV + 0x8C4) = (uint32_t)b | (uint32_t)((b & ~was & 0x3F) << 16);
    was = b;
}
static void skate(int b) { buttons(b); g_ecx = WHO; g_esp = 0x20000; sub_000A0F10(); }
static void run(int n, int b) { while (n--) skate(b); }
static void stick(int deg, float push) { *U(DRV + 0x8BC) = DEG(deg) & 0xFFFF; *F(DRV + 0x8C0) = push; }
static void combo(void) { COUNT = 5; ACCUM = 1234; *I(WHO + 0xC4C) = 3; *I(WHO + 0xC50) = 2; }
static float divisor = 30.0f;

static void fresh(int enhanced)
{
    int inv;
    memset(M + WHO, 0, 0x2000); memset(M + DRV, 0, 0x1000); memset(M + DRV2, 0, 0x1000);
    memset(M + MGR, 0, 0x8000); memset(M + STATS, 0, 0x400); memset(M + PARAMS, 0, 0x100);
    *U(ACT_MGR) = MGR; *U(MGR + 0x98 + 4 * 0xC) = DRV;
    *U(WHO + 0x24) = DRV; *U(WHO + 0xC90) = STATS; *U(DRV) = DRV_CLASS; *I(WHO + 0xE64) = -1;
    for (inv = 0; inv < 2; inv++) {
        const uint32_t mv = STATS + 0xA8 + inv * 0x98;
        *F(mv + 4) = TOP; *F(mv + 8) = SKATE;
        *F(mv + 0x5C) = 0.1f; *F(mv + 0x60) = 0.6f; *F(mv + 0x64) = 0.06f; *F(mv + 0x68) = 0.3f;
        *I(mv + 0x7C) = 0x71C; *I(mv + 0x80) = 0x5B; *I(mv + 0x84) = 0x6AAA;
    }
    *U(WHO + 0x2A0) = PARAMS;
    *F(PARAMS + 0x14) = 0.5f; *F(PARAMS + 0x18) = divisor; *F(PARAMS + 0x1C) = 0.3f; *I(PARAMS + 0x20) = 180;
    *I(STATS + 0x4C) = 10;
    *I(WHO + 0xFB4) = -1; *I(WHO + 0xFA0) = 20; *I(WHO + 0xFA4) = 30;
    *U(WHO + 0xE50) = 1;    /* on the ground */
    memset(&s_shuffle, 0, sizeof s_shuffle);
    s_shuffle_pending = 0; s_shuffle_land_hold = 0;
    s_shuffle_bar_vis = 0; s_shuffle_bar_bits[0] = s_shuffle_bar_bits[1] = 0;
    slide_hooks = bank_events = end_calls = bb10_calls = bb30_calls = lookup_miss = 0;
    pick_move = 1; was = 0;
    shmode = enhanced; shsteer = 100; shspeed = 100;
    SPEED = SKATE; YAW = 0;
    stick(0, 0);
}

int main(void)
{
    int k;
    setvbuf(stdout, NULL, _IONBF, 0);
    M = calloc(1, 0x4000000);
    g_xbox_mem_offset = (ptrdiff_t)M;

    /* the pure rules (port/shuffle.h) */
    { ShuffleHold h; float sp, dc;
      memset(&h, 0, sizeof h);
      EQ(shuffle_hold_stands(&h, WHO), 0);
      shuffle_begin(&h, WHO);
      EQ(h.bar, SHUFFLE_BAR_FULL); EQ(shuffle_hold_stands(&h, WHO), 1); EQ(shuffle_hold_stands(&h, WHO + 4), 0);
      for (k = 0; k < SHUFFLE_BAR_FULL - 1; k++) EQ(shuffle_bar_step(&h), 0);
      EQ(h.bar, 1); EQ(shuffle_bar_step(&h), 1); EQ(h.banked, 1); EQ(shuffle_hold_stands(&h, WHO), 0);
      EQ(shuffle_refill(&h, 1), 0);            /* after the bank, a press buys nothing */
      shuffle_begin(&h, WHO);
      EQ(shuffle_refill(&h, 1), 1); EQ(shuffle_refill(&h, 1), 0); EQ(shuffle_refill(&h, 2), 1); EQ(shuffle_refill(&h, 3), 0);
      shuffle_end(&h); EQ(h.who, 0);
      sp = 2.0f; dc = -0.05f; shuffle_scale_entry(&sp, &dc, 0.3f, 100); NEAR(sp, 2.0, 1e-6); NEAR(dc, -0.05, 1e-6);
      sp = 2.0f; dc = -0.05f; shuffle_scale_entry(&sp, &dc, 0.3f, 200); NEAR(sp, 2.15, 1e-6); NEAR(dc, -0.025, 1e-6);
      sp = 2.0f; dc = -0.05f; shuffle_scale_entry(&sp, &dc, 0.3f, 50); NEAR(sp, 1.7, 1e-6); NEAR(dc, -0.1, 1e-6);
      NEAR(shuffle_boost_decel(2.4f, 30.0f, 100), -0.08, 1e-6);
      NEAR(shuffle_boost_decel(2.4f, 30.0f, 200), -0.04, 1e-6);
      EQ(shuffle_steer_delta(182, 200), 364); EQ(shuffle_steer_delta(-91, 50), -45); }

    /* ORIGINAL: the game's own slide, and nothing of the port's on it,
     * whatever the rows say */
    fresh(0); shsteer = 200; shspeed = 200; combo();
    skate(B_CLICK); EQ(SLIDE, 1); NEAR(DECEL, -((SKATE - 0.3f) / 30.0f), 1e-6);
    { const float d0 = DECEL; run(5, 0); NEAR(DECEL, d0, 0); }
    g_ecx = WHO; sub_0009C350(); EQ(end_calls, 1); EQ(COUNT, 0);        /* no hold: the end runs */
    combo(); TIMER = 0;
    buttons(B_BOOST); g_ecx = WHO; g_esp = 0x20000; sub_0009C690(); EQ(TIMER, 180); EQ(*I(WHO + 0xFA0), 10);
    run(3, 0); EQ(TIMER, 180);                                          /* no conversion */

    /* ENHANCED, the rows at 100: the entry is the game's, and the hold
     * stands over the combo while the slide lasts */
    fresh(1); combo();
    skate(B_CLICK); EQ(SLIDE, 1); NEAR(DECEL, -((SKATE - 0.3f) / 30.0f), 1e-6); EQ(s_shuffle.who, WHO);
    g_ecx = WHO; sub_0009C350(); EQ(end_calls, 0); EQ(COUNT, 5);        /* the end stands down */
    g_ecx = WHO; sub_0009BB10(); EQ(bb10_calls, 0); EQ(ACCUM, 1234);    /* and the clears */
    g_ecx = WHO; sub_0009BB30(); EQ(bb30_calls, 0); EQ(COUNT, 5);
    skate(0); skate(B_CLICK); EQ(SLIDE, 0);                             /* the game's own exit */
    g_ecx = WHO; sub_0009C350(); EQ(end_calls, 1); EQ(COUNT, 0);        /* stock rules again */

    /* STEERING at 200: the lean's turn, doubled; at 100, the game's */
    divisor = 10000.0f;
    fresh(0); SPEED = 2.6f; stick(120, 1);
    skate(B_CLICK); run(10, 0); { const int stock = YAW;
      fresh(1); SPEED = 2.6f; stick(120, 1); skate(B_CLICK); run(10, 0); NEAR(YAW, stock, 2);
      fresh(1); shsteer = 200; SPEED = 2.6f; stick(120, 1); skate(B_CLICK); run(10, 0); NEAR(YAW, 2.0 * stock, 3); }
    divisor = 30.0f;

    /* SPEED at 200 and at 50: the bleed and the loss, scaled. The entry
     * frame's own tick is the game's, at the unscaled bleed; the row
     * scales what the entry wrote from the next frame on. */
    fresh(1); shspeed = 200; SPEED = 2.6f;
    skate(B_CLICK); NEAR(DECEL, -((2.6f - 0.3f) / 30.0f) * 0.5f, 1e-5); NEAR(SPEED, 2.6f - 0.3f - (2.3f / 30.0f) + 0.15f, 1e-4);
    fresh(1); shspeed = 50; SPEED = 2.6f;
    skate(B_CLICK); NEAR(DECEL, -((2.6f - 0.3f) / 30.0f) * 2.0f, 1e-5); NEAR(SPEED, 2.6f - 0.3f - (2.3f / 30.0f) - 0.3f, 1e-4);

    /* the auto-start: L3 on the way down, the landing keeps the combo,
     * and the first ground pass is sliding */
    divisor = 10000.0f;
    fresh(1); combo(); SPEED = 2.6f; *U(WHO + 0xE50) = 2;
    buttons(B_CLICK); g_ecx = WHO; g_esp = 0x20000; sub_00099F10();
    EQ(end_calls, 0); EQ(COUNT, 5);                                     /* the landing's end stood down */
    *U(WHO + 0xE50) = 1;
    skate(0); EQ(SLIDE, 1); EQ(*U(WHO + 0x11C), 0x83); EQ(slide_hooks, 1); EQ(s_shuffle.who, WHO);
    { int show; float frac, flash; xbox_hud_read_shuffle_bar(&show, &frac, &flash); EQ(show, 1); NEAR(frac, 239.0 / 240.0, 0.01); }
    g_ecx = WHO; sub_0009BB10(); EQ(bb10_calls, 0); EQ(ACCUM, 1234);    /* a hit cannot clear it either */
    /* without the press, a landing is the game's: the combo ends */
    fresh(1); combo(); SPEED = 2.6f; *U(WHO + 0xE50) = 2;
    buttons(0); g_ecx = WHO; g_esp = 0x20000; sub_00099F10();
    EQ(end_calls, 1); EQ(COUNT, 0);
    *U(WHO + 0xE50) = 1; skate(0); EQ(SLIDE, 0);
    /* and in ORIGINAL the press at a landing is nothing */
    fresh(0); combo(); SPEED = 2.6f; *U(WHO + 0xE50) = 2;
    buttons(B_CLICK); g_ecx = WHO; g_esp = 0x20000; sub_00099F10();
    EQ(end_calls, 1); *U(WHO + 0xE50) = 1; skate(0); EQ(SLIDE, 0);
    divisor = 30.0f;

    /* the bar runs out: the combo banks by the game's own call, the
     * slide runs on, and the clears are the game's again */
    divisor = 10000.0f;
    fresh(1); combo(); SPEED = 2.6f;
    skate(B_CLICK); EQ(SLIDE, 1);
    run(SHUFFLE_BAR_FULL - 2, 0); EQ(bank_events, 0); EQ(COUNT, 5);
    run(1, 0); EQ(bank_events, 1); EQ(COUNT, 0); EQ(ACCUM, 0); EQ(SLIDE, 1);
    { int show; float frac, flash; xbox_hud_read_shuffle_bar(&show, &frac, &flash); EQ(show, 0); }
    combo(); g_ecx = WHO; sub_0009BB10(); EQ(bb10_calls, 1);            /* no hold left */
    /* the fallback, when the game's call cannot be made: the fields
     * cleared directly, the combo still drops, no event banked */
    fresh(1); combo(); SPEED = 2.6f; lookup_miss = 1;
    skate(B_CLICK); run(SHUFFLE_BAR_FULL - 1, 0);
    EQ(bank_events, 0); EQ(COUNT, 0); EQ(ACCUM, 0); EQ(*I(WHO + 0xC4C), 0);
    divisor = 30.0f;

    /* the trick buttons refill the bar, once a type a slide, and give
     * no score for it */
    divisor = 10000.0f;
    fresh(1); combo(); SPEED = 2.6f;
    skate(B_CLICK); run(140, 0); EQ(s_shuffle.bar, SHUFFLE_BAR_FULL - 141);
    skate(B_TRICK2); EQ(s_shuffle.bar, SHUFFLE_BAR_FULL - 1); EQ(ACCUM, 1234);
    { int show; float frac, flash; xbox_hud_read_shuffle_bar(&show, &frac, &flash); EQ(show, 1); checks++; if (!(flash > 0)) fails++; }
    skate(B_TRICK2); EQ(s_shuffle.bar, SHUFFLE_BAR_FULL - 2);           /* the same type again: nothing */
    skate(B_TRICK3); EQ(s_shuffle.bar, SHUFFLE_BAR_FULL - 1);           /* the other type: a refill */
    skate(B_TRICK3); EQ(s_shuffle.bar, SHUFFLE_BAR_FULL - 2);
    SPEED = 0.2f; skate(0); EQ(SLIDE, 0); EQ(s_shuffle.who, 0);         /* the slide ends, the hold with it */
    SPEED = 2.6f; skate(B_CLICK); EQ(SLIDE, 1);
    run(140, 0); skate(B_TRICK2); EQ(s_shuffle.bar, SHUFFLE_BAR_FULL - 1);  /* a new slide: both types again */
    divisor = 30.0f;

    /* a boost fired into the slide: its speed, fed in, the timer
     * cleared, the cans the game's own price */
    fresh(1); combo(); SPEED = 2.6f;
    skate(B_CLICK); EQ(SLIDE, 1); run(5, 0);
    buttons(B_BOOST); g_ecx = WHO; g_esp = 0x20000; sub_0009C690();
    EQ(TIMER, 180); EQ(*I(WHO + 0xFA0), 10);
    skate(0); EQ(TIMER, 0); NEAR(SPEED, TOP, 1e-6); NEAR(DECEL, -(TOP / 30.0f), 1e-5);
    fresh(1); shspeed = 200; SPEED = 2.6f;
    skate(B_CLICK); run(5, 0);
    buttons(B_BOOST); g_ecx = WHO; g_esp = 0x20000; sub_0009C690();
    skate(0); EQ(TIMER, 0); NEAR(SPEED, TOP, 1e-6); NEAR(DECEL, -(TOP / 30.0f) * 0.5f, 1e-5);

    /* a game of two: ENHANCED leaves the game's shuffle alone */
    fresh(1); combo();
    *U(MGR + 0x98 + 4 * 0xD) = DRV2; *U(DRV2) = DRV_CLASS; *U(DRV2 + 0x8AC) = 1;
    skate(B_CLICK); EQ(SLIDE, 1); EQ(s_shuffle.who, 0);
    g_ecx = WHO; sub_0009C350(); EQ(end_calls, 1); EQ(COUNT, 0);

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
