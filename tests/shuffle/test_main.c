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
extern int shmode, shsteer, shspeed, shlean;    /* prefs.c */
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
#define RATE (*F(SHUFFLE_TURN_RATE_ADDR))
#define LEAN (*F(WHO + 0x130))
#define EQ(a, b) do { long x_ = (long)(a), y_ = (long)(b); checks++; \
    if (x_ != y_) { fails++; printf("line %d: %s is %ld, not %ld\n", __LINE__, #a, x_, y_); } } while (0)
#define NEAR(a, b, e) do { double x_ = (a), y_ = (b); checks++; \
    if (!(fabs(x_ - y_) <= (e))) { fails++; printf("line %d: %s is %.4f, not %.4f\n", __LINE__, #a, x_, y_); } } while (0)

/* ---- the game's side ---- */
static int slide_hooks, bank_events, end_calls, bb10_calls, bb30_calls;
static float rate_at_start;   /* the turn rate standing when a pass began */

/* the slide's own sound and spray hook, called by name from the mover */
static void fake_slide_hook(void) { EQ(g_ecx, WHO); slide_hooks++; }
recomp_func_t recomp_lookup(uint32_t va)
{
    if (va == 0x000A22F0u) return fake_slide_hook;
    return 0;
}

/* the combo end: banks the count event, then clears the fields. The
 * port wraps it for COMBO alone (tests/combo_slide): in the two modes here
 * the scenarios call it the way the game does and must get the game's. */
void sub_0009C350_gen(void)
{
    end_calls++;
    if (COUNT > 0) bank_events++;
    *I(WHO + 0xC4C) = 0; *I(WHO + 0xC50) = 0; ACCUM = 0; COUNT = 0; *I(WHO + 0x1B8) = 0;
}
/* the silent clears, likewise unwrapped */
void sub_0009BB10(void) { bb10_calls++; *I(WHO + 0xC4C) = 0; *I(WHO + 0xC50) = 0; ACCUM = 0; }
void sub_0009BB30(void) { bb30_calls++; COUNT = 0; }

/* the landing picker: a move start, which ends the combo but for move 10 */
static int pick_move = 1;
void sub_00099F10(void)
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
 * and a lean that charges toward the held stick and turns the heading
 * by the lean times the turn rate read from the game's own data, the
 * way the game's two slide turns read it. What is checked is what the
 * port does with the rate and the entry, not the game's exact lean. */
void sub_000A0F10_gen(void)
{
    const uint32_t params = *U(WHO + 0x2A0);
    const uint32_t latch = *U(DRV + 0x8C4);
    rate_at_start = RATE;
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
        else {
            const float was_lean = lean;
            lean += lean > 0 ? -0.1f : lean < 0 ? 0.1f : 0;
            if ((was_lean > 0 && lean < 0) || (was_lean < 0 && lean > 0)) lean = 0;   /* the game's decay stops at zero */
        }
        if (lean > 1) lean = 1;
        if (lean < -1) lean = -1;
        *F(WHO + 0x130) = lean;
        YAW += (int)(lean * RATE);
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
void sub_000A0610_gen(void) {}
void sub_0009B190_gen(void) {}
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
    RATE = 182.0f;          /* the game's own turn rate, in its data */
    *F(SHUFFLE_LEAN_STEP_ADDR) = 0.1f;   /* the game's own charge step, in its data */
    rate_at_start = 0;
    slide_hooks = bank_events = end_calls = bb10_calls = bb30_calls = 0;
    pick_move = 1; was = 0;
    shmode = enhanced; shsteer = 100; shspeed = 100; shlean = 100;
    SPEED = SKATE; YAW = 0;
    stick(0, 0);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    M = calloc(1, 0x4000000);
    g_xbox_mem_offset = (ptrdiff_t)M;

    /* the pure rules (port/shuffle.h) */
    { float sp, dc;
      sp = 2.0f; dc = -0.05f; shuffle_scale_entry(&sp, &dc, 0.3f, 100); NEAR(sp, 2.0, 1e-6); NEAR(dc, -0.05, 1e-6);
      sp = 2.0f; dc = -0.05f; shuffle_scale_entry(&sp, &dc, 0.3f, 200); NEAR(sp, 2.15, 1e-6); NEAR(dc, -0.025, 1e-6);
      sp = 2.0f; dc = -0.05f; shuffle_scale_entry(&sp, &dc, 0.3f, 50); NEAR(sp, 1.7, 1e-6); NEAR(dc, -0.1, 1e-6);
      sp = 2.0f; dc = -0.05f; shuffle_scale_entry(&sp, &dc, 0.3f, 300); NEAR(sp, 2.2, 1e-6); NEAR(dc, -0.05 / 3.0, 1e-6);
      NEAR(shuffle_turn_rate(-182.0f, 100), -182.0, 1e-6);
      NEAR(shuffle_turn_rate(-182.0f, 200), -364.0, 1e-6);
      NEAR(shuffle_turn_rate(-182.0f, 50), -91.0, 1e-6);
      NEAR(shuffle_turn_rate(-182.0f, 300), -546.0, 1e-6);
      NEAR(shuffle_turn_rate(182.0f, 150), 273.0, 1e-6);
      NEAR(shuffle_lean_moved(0.0f, 0.1f, 0.1f, 100), 0.1, 1e-6);
      NEAR(shuffle_lean_moved(0.0f, 0.1f, 0.1f, 50), 0.05, 1e-6);
      NEAR(shuffle_lean_moved(0.2f, 0.3f, 0.1f, 300), 0.5, 1e-6);
      NEAR(shuffle_lean_moved(0.95f, 1.0f, 0.1f, 300), 1.0, 1e-6);
      NEAR(shuffle_lean_moved(0.95f, 1.0f, 0.1f, 50), 1.0, 1e-6);
      NEAR(shuffle_lean_moved(0.05f, -0.05f, 0.1f, 300), -0.25, 1e-6);
      NEAR(shuffle_lean_moved(0.5f, 0.4f, 0.1f, 300), 0.2, 1e-6);
      NEAR(shuffle_lean_moved(0.08f, 0.0f, 0.1f, 300), 0.0, 1e-6);
      NEAR(shuffle_lean_moved(0.08f, 0.0f, 0.1f, 50), 0.03, 1e-6);
      NEAR(shuffle_lean_moved(-0.5f, -0.4f, 0.1f, 300), -0.2, 1e-6);
      NEAR(shuffle_lean_moved(-0.95f, -1.0f, 0.1f, 200), -1.0, 1e-6);
      NEAR(shuffle_lean_moved(0.3f, 0.3f, 0.1f, 300), 0.3, 1e-6); }

    /* ORIGINAL: the game's own slide, and nothing of the port's on it,
     * whatever the rows say */
    fresh(0); shsteer = 300; shspeed = 300; combo();
    skate(B_CLICK); EQ(SLIDE, 1); NEAR(DECEL, -((SKATE - 0.3f) / 30.0f), 1e-6);
    { const float d0 = DECEL; run(5, 0); NEAR(DECEL, d0, 0); NEAR(rate_at_start, 182.0, 1e-6); NEAR(RATE, 182.0, 1e-6); }
    g_ecx = WHO; sub_0009C350(); EQ(end_calls, 1); EQ(COUNT, 0);        /* no hold: the end runs */
    combo(); TIMER = 0;
    buttons(B_BOOST); g_ecx = WHO; g_esp = 0x20000; sub_0009C690(); EQ(TIMER, 180); EQ(*I(WHO + 0xFA0), 10);
    run(3, 0); EQ(TIMER, 180);                                          /* no conversion */

    /* ENHANCED, the rows at 100: the game's entry, the game's rate, and
     * the game's combo rules -- a combo ends mid-slide as stock does */
    fresh(1); combo();
    skate(B_CLICK); EQ(SLIDE, 1); NEAR(DECEL, -((SKATE - 0.3f) / 30.0f), 1e-6); NEAR(rate_at_start, 182.0, 1e-6);
    g_ecx = WHO; sub_0009C350(); EQ(end_calls, 1); EQ(COUNT, 0); EQ(SLIDE, 1);
    combo(); g_ecx = WHO; sub_0009BB10(); EQ(bb10_calls, 1); EQ(ACCUM, 0);
    g_ecx = WHO; sub_0009BB30(); EQ(bb30_calls, 1); EQ(COUNT, 0);
    skate(0); skate(B_CLICK); EQ(SLIDE, 0);                             /* the game's own exit */

    /* STEERING on the rate itself: a sliding pass runs with the rate
     * scaled in the game's own data and the constant restored after,
     * bit for bit; a pass with no slide never sees the scaled rate */
    divisor = 10000.0f;
    fresh(1); shsteer = 300; SPEED = 2.6f; stick(120, 1);
    skate(0); NEAR(rate_at_start, 182.0, 1e-6);                         /* not sliding: the game's rate */
    skate(B_CLICK); EQ(SLIDE, 1);
    { const uint32_t bits = *U(SHUFFLE_TURN_RATE_ADDR);
      skate(0); NEAR(rate_at_start, 546.0, 1e-6); EQ(*U(SHUFFLE_TURN_RATE_ADDR), bits); }
    fresh(1); SPEED = 2.6f; stick(120, 1);
    skate(B_CLICK); YAW = 0; run(10, 0); { const int stock = YAW;
      fresh(1); shsteer = 200; SPEED = 2.6f; stick(120, 1);
      skate(B_CLICK); YAW = 0; run(10, 0); NEAR(YAW, 2.0 * stock, 6);
      fresh(1); shsteer = 50; SPEED = 2.6f; stick(120, 1);
      skate(B_CLICK); YAW = 0; run(10, 0); NEAR(YAW, stock / 2.0, 6);
      fresh(1); shsteer = 300; SPEED = 2.6f; stick(120, 1);
      skate(B_CLICK); YAW = 0; run(10, 0); NEAR(YAW, 3.0 * stock, 10); }
    divisor = 30.0f;

    /* SPEED at 200, 50 and 300: the bleed and the loss, scaled. The
     * entry frame's own tick is the game's, at the unscaled bleed; the
     * row scales what the entry wrote from the next frame on. */
    fresh(1); shspeed = 200; SPEED = 2.6f;
    skate(B_CLICK); NEAR(DECEL, -((2.6f - 0.3f) / 30.0f) * 0.5f, 1e-5); NEAR(SPEED, 2.6f - 0.3f - (2.3f / 30.0f) + 0.15f, 1e-4);
    fresh(1); shspeed = 50; SPEED = 2.6f;
    skate(B_CLICK); NEAR(DECEL, -((2.6f - 0.3f) / 30.0f) * 2.0f, 1e-5); NEAR(SPEED, 2.6f - 0.3f - (2.3f / 30.0f) - 0.3f, 1e-4);
    fresh(1); shspeed = 300; SPEED = 2.6f;
    skate(B_CLICK); NEAR(DECEL, -((2.6f - 0.3f) / 30.0f) / 3.0f, 1e-5); NEAR(SPEED, 2.6f - 0.3f - (2.3f / 30.0f) + 0.2f, 1e-4);

    /* LEAN at 300 and 50: the lean builds by the row's step a pass
     * and falls back by it. The fake charges the game's 0.1 a pass;
     * the entry frame's own tick is the game's, as with SPEED, and the
     * game's step in its data is only ever read. */
    divisor = 10000.0f;
    fresh(1); shlean = 300; SPEED = 2.6f; stick(120, 1);
    skate(B_CLICK); EQ(SLIDE, 1); NEAR(LEAN, 0.1, 1e-5);
    skate(0); NEAR(LEAN, 0.4, 1e-5);
    skate(0); NEAR(LEAN, 0.7, 1e-5);
    skate(0); NEAR(LEAN, 1.0, 1e-5);                       /* the clamp */
    stick(0, 0); skate(0); NEAR(LEAN, 0.7, 1e-5);          /* the fall, by the row's step too */
    skate(0); NEAR(LEAN, 0.4, 1e-5);
    skate(0); NEAR(LEAN, 0.1, 1e-5);
    skate(0); NEAR(LEAN, 0, 1e-5);                         /* and it stops at zero */
    NEAR(*F(SHUFFLE_LEAN_STEP_ADDR), 0.1, 1e-6);           /* the constant was only read */
    fresh(1); shlean = 50; SPEED = 2.6f; stick(120, 1);
    skate(B_CLICK); NEAR(LEAN, 0.1, 1e-5);
    skate(0); NEAR(LEAN, 0.15, 1e-5);
    skate(0); NEAR(LEAN, 0.2, 1e-5);
    fresh(0); shlean = 300; SPEED = 2.6f; stick(120, 1);   /* ORIGINAL: the game's lean */
    skate(B_CLICK); skate(0); NEAR(LEAN, 0.2, 1e-5);
    skate(0); NEAR(LEAN, 0.3, 1e-5);
    divisor = 30.0f;

    /* a landing is the game's again: a press on the way down arms
     * nothing, the picker's combo end runs, and move 10 keeps its
     * combo by the game's own exception */
    fresh(1); combo(); SPEED = 2.6f; *U(WHO + 0xE50) = 2;
    buttons(B_CLICK); g_ecx = WHO; g_esp = 0x20000; sub_00099F10();
    EQ(end_calls, 1); EQ(COUNT, 0);
    *U(WHO + 0xE50) = 1; skate(0); EQ(SLIDE, 0);
    fresh(1); combo(); SPEED = 2.6f; *U(WHO + 0xE50) = 2; pick_move = 10;
    buttons(B_CLICK); g_ecx = WHO; g_esp = 0x20000; sub_00099F10();
    EQ(end_calls, 0); EQ(COUNT, 5);
    *U(WHO + 0xE50) = 1; skate(0); EQ(SLIDE, 0);

    /* a boost fired into the slide in ENHANCED: the port converts
     * nothing; the timer stands and the bleed is the entry's own */
    fresh(1); combo(); SPEED = 2.6f;
    skate(B_CLICK); EQ(SLIDE, 1); run(5, 0);
    { const float d0 = DECEL;
      buttons(B_BOOST); g_ecx = WHO; g_esp = 0x20000; sub_0009C690();
      EQ(TIMER, 180); EQ(*I(WHO + 0xFA0), 10);
      run(3, 0); EQ(TIMER, 180); NEAR(DECEL, d0, 0);
      checks++; if (!(SPEED < TOP)) { fails++; printf("a boost was converted: speed %.4f\n", (double)SPEED); } }

    /* a game of two: ENHANCED leaves the game's shuffle alone */
    fresh(1); shsteer = 200; shspeed = 200; shlean = 300; combo();
    *U(MGR + 0x98 + 4 * 0xD) = DRV2; *U(DRV2) = DRV_CLASS; *U(DRV2 + 0x8AC) = 1;
    skate(B_CLICK); EQ(SLIDE, 1); NEAR(DECEL, -((SKATE - 0.3f) / 30.0f), 1e-6); NEAR(rate_at_start, 182.0, 1e-6);
    g_ecx = WHO; sub_0009C350(); EQ(end_calls, 1); EQ(COUNT, 0);
    stick(120, 1); run(2, 0); NEAR(LEAN, 0.2, 1e-5);       /* versus: the game's lean too */

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
