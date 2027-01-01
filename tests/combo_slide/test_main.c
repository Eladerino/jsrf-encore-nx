/* Run with: python tests/combo_slide/run.py */
#include "../../port/recomp_manual.c"
#include "dk_hudkit.h"
#include "dk_hud_score.h"

#define CAM 0x100000u
#define WHO 0x110000u
#define DRV 0x120000u
#define DRV2 0x122000u
#define MGR 0x130000u
#define STATS 0x140000u
#define PARAMS 0x151000u
#define STACK 0x20000u
#define SES 0x160000u       /* the player's window, which the HUD's numbers are in */
#define HOLDER 0x170000u
#define DEG(d) ((int)((d) * 65536.0 / 360.0))
#define SKATE 1.62f
#define TOP 2.7777f
#define B_JUMP 1
#define B_BOOST 2
#define B_CLICK 0x20

ptrdiff_t g_xbox_mem_offset;
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_ebp;
static uint8_t *M;
static int fails, checks;
extern int shmode, shsteer, shspeed, shlean, hold;    /* prefs.c */
uint32_t nv2a_gl_flips(void) { return 0; }
uint8_t g_xbox_page_taken[XBOX_GUEST_MAX_PAGES / 8u];
const char *encore_env_get(const char *k) { return getenv(k); }
recomp_func_t recomp_lookup(uint32_t va) { (void)va; fails++; printf("a lookup of %08X\n", va); return 0; }

static uint32_t *U(uint32_t a) { return (uint32_t *)(M + a); }
static int32_t *I(uint32_t a) { return (int32_t *)(M + a); }
static float *F(uint32_t a) { return (float *)(M + a); }
#define YAW (*I(WHO + 0xCC0))
#define SPEED (*F(WHO + 0xCD4))
#define DECEL (*F(WHO + 0x12C))
#define LEAN (*F(WHO + 0x130))
#define SLIDE (*U(WHO + 0xE74))
#define TIMER (*U(WHO + 0xE60))
#define STATE (*U(WHO + 0xE50))
#define COUNT (*I(WHO + 0x1050))
#define CANS (*I(WHO + 0xFA0))
#define SLOPE (*I(WHO + 0x1120))
#define UPD (*U(WHO + 0xC94))
#define WORD (*U(DRV + 0x8C4))
#define EQ(a, b) do { long x_ = (long)(a), y_ = (long)(b); checks++; \
    if (x_ != y_) { if (fails++ < 30) printf("line %d: %s is %ld, not %ld\n", __LINE__, #a, x_, y_); } } while (0)
#define NEAR(a, b, e) do { double x_ = (a), y_ = (b); checks++; \
    if (!(fabs(x_ - y_) <= (e))) { if (fails++ < 30) printf("line %d: %s is %.4f, not %.4f\n", __LINE__, #a, x_, y_); } } while (0)
#define OK(c) do { checks++; if (!(c)) { if (fails++ < 30) printf("line %d: not %s\n", __LINE__, #c); } } while (0)

/* ---- the game's side: what each function does to the fields the hooks
 * read, in its own order (not its code) ---- */
static int ends, counts, entries, sounds, exits, depth, deepest;
static int land_kind = 1;

/* scratch registers are the callee's to spoil; the rest are not */
static void spoil(void) { g_eax = 0xDEAD; g_ecx = 0xBEEF; g_edx = 0xF00D; }

/* The stack as the lifted code keeps it: a call pushes a return address, and
 * the callee's ret takes it off again, its arguments with it. A hook that
 * answers a call without running the game's function has to do the same: one
 * that doesn't leaves the caller popping its saved registers a word out,
 * which is what froze the first phone build of this. */
#define RA 0x000A06EAu
static void push(uint32_t v) { g_esp -= 4; *U(g_esp) = v; }
static uint32_t pop(void) { const uint32_t v = *U(g_esp); g_esp += 4; return v; }
static void ret(int args) { const uint32_t at = *U(g_esp); OK(at == RA || at == 0x9C350u); g_esp += 4u + 4u * (uint32_t)args; }

/* The game's call to the player's window: what it is told goes into the
 * window first, then the one function with the kind of it. */
static int hud_on;
void sub_001077D0_gen(void) { EQ(g_ecx, SES); spoil(); ret(1); }
static void window_told(uint32_t kind, int a, int b, int c)
{
    const uint32_t at = g_esp;
    if (kind == 1) *I(SES + 0x16C4) = a;
    else { *I(SES + 0x16CC) = a; *I(SES + 0x16D0) = b; *I(SES + 0x16D4) = c; }
    push(kind); push(RA); g_ecx = SES; sub_001077D0(); EQ(g_esp, at);
}

void sub_0009C350_gen(void)
{
    const uint32_t who = g_ecx;
    EQ(who, WHO);
    if (++depth > deepest) deepest = depth;
    ends++;
    if (COUNT > 0) { counts++; if (hud_on) window_told(1, COUNT, 0, 0); }
    *I(WHO + 0xC4C) = *I(WHO + 0xC50) = *I(WHO + 0x104C) = 0; COUNT = 0; *I(WHO + 0x1B8) = 0;
    spoil();
    depth--;
    ret(0);
}
void sub_000A0610_gen(void)     /* onto the ground */
{
    const uint32_t kind = *U(g_esp + 4);
    push(g_esi); push(g_edi); g_esi = WHO;       /* kept over the call, as the game does */
    SLIDE = 0; LEAN = 0; *U(WHO + 0x134) = 0; *U(WHO + 0x118) = 1; *U(WHO + 0x120) = 0;
    if (kind != 10) { g_ecx = WHO; push(RA); sub_0009C350(); STATE = 1; }
    else STATE = 10;
    g_edi = pop(); g_esi = pop();
    spoil();
    ret(1);
}
void sub_0009B190_gen(void)     /* a jump, a trick in it, or off an edge, with none */
{
    EQ(g_ecx, WHO); STATE = 2;
    if (*U(g_esp + 4) != 5) { COUNT++; *I(WHO + 0x104C) += 20; }
    spoil(); ret(1);
}
void sub_0009C690_gen(void)     /* the boost button */
{
    if (*I(WHO + 0xFB4) < 0 && (WORD & 0x20000u) && !TIMER && CANS >= 10) {
        CANS -= 10; TIMER = 180; SLIDE = 0; *I(WHO + 0xE64) = -1;
    }
    spoil();
    ret(1);
}
static int adiff(int a, int b) { return (int16_t)(uint16_t)(b - a); }
void sub_000A0F10_gen(void)
{
    const int held = *F(DRV + 0x8C0) > 0, stick = *I(DRV + 0x8BC);
    const int d = adiff(YAW, stick);
    EQ(g_ecx, WHO);
    if (held && *U(WHO + 0x120)) { SPEED += DECEL; if (SPEED <= 0 || abs(d) <= 0x6AAA) *U(WHO + 0x120) = 0; }
    else if (SLIDE) {
        if (!held) *U(WHO + 0x134) = 1;
        SPEED += DECEL;
        if ((held && abs(d) < 0x2AAA && *U(WHO + 0x134)) || (WORD & 0x200000u)) { SLIDE = 0; exits++; }
        else if (held && abs(d) > 0x6AAA) { *U(WHO + 0x120) = 1; DECEL = -0.05f; SLIDE = 0; }
        else {
            float l = LEAN;
            if (held && d <= -0x2AAA) l += 0.1f; else if (held && d >= 0x2AAA) l -= 0.1f;
            else l = l > 0.1f ? l - 0.1f : l < -0.1f ? l + 0.1f : 0;
            LEAN = l > 1 ? 1 : l < -1 ? -1 : l;
            YAW += (int)(LEAN * -182.0f);
            if (SPEED <= 0.23148148f) SLIDE = 0;
        }
    } else if ((WORD & 0x200000u) && SPEED > *F(PARAMS + 0x14)) {
        TIMER = 0; SLIDE = 1; *U(WHO + 0x134) = 0; LEAN = 0;
        SPEED -= *F(PARAMS + 0x1C); DECEL = -(SPEED / *F(PARAMS + 0x18));
        entries++; sounds++;
    } else {
        const float want = TIMER ? TOP : held ? SKATE : 0;
        SPEED += SPEED < want ? 0.02f : SPEED > want ? -0.02f : 0;
        if (held) YAW = d > 500 ? YAW + 500 : d < -500 ? YAW - 500 : stick;
    }
    spoil();
    ret(0);
}
void sub_0009A170_gen(void) { spoil(); ret(0); }
void sub_00094AB0_gen(void) {}
void sub_000A2960_gen(void) {}
void sub_00013A80_gen(void) {}
void sub_000A5070_gen(void) {}
int kernel_flipq_on(void) { return 0; }

/* ---- an update of the game: the pad, the skater's step, the camera, then
 * the move: the ground, the jump and the boost button ---- */
static int was, cam_last = 1, land_now, land_from = 2, edge_now;
static void call(void (*fn)(void), int arg)
{
    g_ecx = WHO; g_ebx = 0x11; g_esi = 0x22; g_edi = 0x33; g_esp = STACK;
    if (arg >= 0) push((uint32_t)arg);
    push(RA);
    fn();
    EQ(g_esp, STACK); EQ(g_ebx, 0x11); EQ(g_esi, 0x22); EQ(g_edi, 0x33);
}
static void camera(void) { uint32_t w = WHO; if (shuffle_combo()) combo_slide_frame(M, w); }
static void update(int b)
{
    uint32_t word = (uint32_t)b | (uint32_t)((b & ~was & 0x3F) << 16);
    WORD = word; was = b;
    if (STATE <= 1) {
        if (TIMER) TIMER--;
        call(sub_000A0F10, -1);
        EQ(WORD, word);
    } else call(sub_0009A170, -1);
    if (!cam_last) camera();
    if (STATE <= 1) {
        if (edge_now) call(sub_0009B190, 5);        /* before the button, as the move finds no ground first */
        else if (word & 0x10000u) call(sub_0009B190, 0);
        else call(sub_0009C690, 1);
    } else if (land_now) { STATE = land_from; call(sub_000A0610, land_kind); }
    land_now = edge_now = 0;
    UPD += 1;
    if (cam_last) camera();
}
static void run(int n, int b) { while (n-- > 0) update(b); }
static void land(int b) { land_now = 1; update(b); }
static void edge(int air, int b) { edge_now = 1; update(b); EQ(STATE, 2); run(air, b); land(b); }     /* off a kerb and down */
static void stick(int deg, float push) { *U(DRV + 0x8BC) = DEG(deg) & 0xFFFF; *F(DRV + 0x8C0) = push; }

static void fresh(int mode)
{
    int inv;
    memset(M + WHO, 0, 0x2000); memset(M + DRV, 0, 0x1000); memset(M + DRV2, 0, 0x1000);
    memset(M + MGR, 0, 0x8000); memset(M + STATS, 0, 0x400); memset(M + PARAMS, 0, 0x100);
    *U(ACT_MGR) = MGR; *U(MGR + 0x98 + 4 * 0xC) = DRV;
    *U(WHO + 0x24) = DRV; *U(WHO + 0xC90) = STATS; *U(DRV) = DRV_CLASS; *I(WHO + 0xE64) = -1;
    for (inv = 0; inv < 2; inv++) {
        const uint32_t mv = STATS + 0xA8 + inv * 0x98;
        *F(mv + 4) = TOP; *F(mv + 8) = SKATE; *F(mv + 0x10) = 2.0f; *I(mv + 0x2C) = 0x400;
        *F(mv + 0x5C) = 0.1f; *F(mv + 0x60) = 0.6f; *F(mv + 0x64) = 0.06f; *F(mv + 0x68) = 0.3f;
        *I(mv + 0x58) = 0x6AAA;
    }
    *U(WHO + 0x2A0) = PARAMS;
    *F(PARAMS + 0x14) = 0.5f; *F(PARAMS + 0x18) = 900.0f; *F(PARAMS + 0x1C) = 0.1f; *I(PARAMS + 0x20) = 180;
    *I(STATS + 0x4C) = 10;
    *I(WHO + 0xFB4) = -1; CANS = 20; *I(WHO + 0xFA4) = 30;
    *F(SHUFFLE_TURN_RATE_ADDR) = -182.0f; *F(SHUFFLE_LEAN_STEP_ADDR) = 0.1f;
    memset(&s_combo, 0, sizeof s_combo); memset(&s_boost_hold, 0, sizeof s_boost_hold);
    s_combo_landing = 0; s_combo_tap = 0;
    memset(g_xbox_page_taken, 0, sizeof g_xbox_page_taken);
    ends = counts = entries = sounds = exits = deepest = 0; was = 0; hold = 0;
    shmode = mode; shsteer = shspeed = shlean = 100; land_kind = 1; land_from = 2;
    UPD = 1000; STATE = 2; COUNT = 5; *I(WHO + 0x104C) = 1234; *I(WHO + 0x1B8) = 1;
    SPEED = SKATE; stick(0, 1);
}
static void landed_sliding(void) { fresh(2); run(5, 0); update(B_CLICK); land(0); update(0); EQ(SLIDE, 1); EQ(COUNT, 5); }

static unsigned rs = 12345;
static unsigned rnd(unsigned n) { rs = rs * 1103515245u + 12345u; return (rs >> 16) % n; }

int main(void)
{
    int off, held, i;
    setvbuf(stdout, NULL, _IONBF, 0);
    M = calloc(1, 0x4000000);
    g_xbox_mem_offset = (ptrdiff_t)M;

    /* the pure rules */
    EQ(combo_turn(0xFFF0, 0x0010, 100), 0x0010); EQ(combo_turn(0xFFF0, 0x1000, 0x20), 0x0010);
    EQ(combo_turn(0x0010, 0xF000, 0x20), 0xFFF0); EQ(combo_turn(0, 0x8000, 5), 0xFFFB);
    NEAR(combo_turn_step(1.62f, 2.0f, 0.1f, 0.6f, 100), (0.19 * 0.6 + 0.1) * 1820, 2);
    EQ(combo_turn_step(1, 0, 1, 1, 100), 0);
    { int32_t c = 20; NEAR(combo_boost_pay(&c, 10, 10, 0), 1, 0); EQ(c, 20);
      c = 19; NEAR(combo_boost_pay(&c, 10, 1, 0), 1, 0); EQ(c, 10);
      c = 4; NEAR(combo_boost_pay(&c, 10, 1, 0), 0.5, 1e-6); EQ(c, 0);
      c = 9; NEAR(combo_boost_pay(&c, 10, 0, 1), 1, 0); EQ(c, 9); }

    /* the tap, from two updates more than count before the ground to two after, let
     * go after three or kept down, the camera before or after the move (after
     * it, it sees a tap one update late, which is one update more to land in) */
    for (cam_last = 0; cam_last < 2; cam_last++) for (held = 0; held < 2; held++) for (off = -COMBO_PRESS_EARLY - 2; off <= COMBO_GRACE + 2; off++) {
        int f, keep;
        fresh(2);
        for (f = -30; f <= 35; f++) {
            const int b = (held ? f >= off : f >= off && f < off + 3) ? B_CLICK : 0;
            if (f == 0) land(b); else update(b);
        }
        keep = held ? off <= COMBO_GRACE : off >= -COMBO_PRESS_EARLY - cam_last && off <= COMBO_GRACE;
        checks++;
        if ((COUNT == 5) != keep || SLIDE != (keep || off > 0) || entries != (int)(keep || off > 0) || counts != !keep) {
            fails++; printf("%s tap at %+d, camera %d: count %d, slide %u, entries %d, ends %d\n", held ? "held" : "short", off, cam_last, COUNT, SLIDE, entries, counts);
        }
    }
    cam_last = 1;

    /* ORIGINAL and ENHANCED: every landing ends the combo, whatever is pressed */
    for (i = 0; i < 2; i++) { fresh(i); run(3, 0); update(B_CLICK); land(B_CLICK); EQ(COUNT, 0); EQ(ends, 1); run(30, 0); EQ(SLIDE, 0); }

    /* the hold runs out: one end, by the game's call, the meter falls to
     * nothing, and the slide goes on without it, still turning */
    landed_sliding(); EQ(*I(WHO + 0x1B8), 0); EQ(entries, 1); EQ(sounds, 1); EQ(ends, 0);
    { float m0 = combo_slide_meter(&s_combo); int n = 0;
      NEAR(m0, 1, 1e-6);
      while (COUNT && n < 400) { float m1; EQ(COUNT, 5); update(0); n++; m1 = combo_slide_meter(&s_combo); OK(m1 < m0); m0 = m1; }
      EQ(n, (int)((SKATE - 0.1f) * 160)); NEAR(m0, 0, 0); EQ(COUNT, 0); EQ(counts, 1); EQ(SLIDE, 1);
      stick(30, 1); run(12, 0); NEAR(YAW & 0xFFFF, DEG(30), 1); EQ(SLIDE, 1);
      n = 0; while (SLIDE && n < 2000) { update(0); n++; } OK(n > 300 && n < 2000); run(50, 0); EQ(ends, 1); }
    /* the tape on the HUD: the hold while it holds a combo on the ground, and
     * nothing in the air, on a rail, with no combo, or with COMBO put away */
    fresh(2); run(5, 0); NEAR(xbox_hud_combo_hold(), 0, 0); update(B_CLICK); land(0); NEAR(xbox_hud_combo_hold(), 0, 0);
    update(0); NEAR(xbox_hud_combo_hold(), 1, 1e-6); run(100, 0); NEAR(xbox_hud_combo_hold(), combo_slide_meter(&s_combo), 0); OK(xbox_hud_combo_hold() < 0.7f);
    shmode = 0; NEAR(xbox_hud_combo_hold(), 0, 0); shmode = 2; run(140, 0); OK(xbox_hud_combo_hold() > 0); run(5, 0); EQ(COUNT, 0); EQ(SLIDE, 1); NEAR(xbox_hud_combo_hold(), 0, 0);
    landed_sliding(); OK(xbox_hud_combo_hold() > 0); update(B_JUMP); NEAR(xbox_hud_combo_hold(), 0, 0); run(9, 0); NEAR(xbox_hud_combo_hold(), 0, 0);
    landed_sliding(); STATE = 3; SLIDE = 0; update(0); EQ(COUNT, 5); NEAR(xbox_hud_combo_hold(), 0, 0);
    fresh(2); COUNT = 0; update(B_CLICK); land(0); run(3, 0); EQ(SLIDE, 1); NEAR(xbox_hud_combo_hold(), 0, 0);
    landed_sliding(); combo_slide_frame(M, 0); NEAR(xbox_hud_combo_hold(), 0, 0);
    /* slower in, shorter; and never under a second */
    fresh(2); SPEED = 0.8f; run(1, 0); SPEED = 0.8f; update(B_CLICK); land(0); update(0); OK(s_combo.full > 100 && s_combo.full < 125);
    fresh(2); *F(PARAMS + 0x14) = 0.2f; update(B_CLICK); land(0); SPEED = 0.3f; update(0); EQ(s_combo.full, 60);
    /* SHUFFLE SPEED at 200: twice as long */
    fresh(2); shspeed = 200; run(5, 0); update(B_CLICK); land(0); update(0); EQ(SLIDE, 1);
    { int n = 0; while (COUNT && n < 800) { update(0); n++; } NEAR(n, (SKATE - 0.05f) * 320, 1); }

    /* a jump carries it, and the next landing asks again */
    landed_sliding(); run(20, 0); update(B_JUMP); EQ(STATE, 2); EQ(COUNT, 6); EQ(ends, 0);
    run(30, 0); update(B_CLICK); run(3, 0); land(0); update(0); EQ(SLIDE, 1); EQ(COUNT, 6); EQ(entries, 2);
    update(B_JUMP); run(10, 0); land(0); EQ(COUNT, 7); run(COMBO_GRACE - 1, 0); EQ(COUNT, 7); update(0); EQ(COUNT, 0); EQ(counts, 1);
    /* a hop inside the wait is not a slide: the end comes before the jump's trick */
    fresh(2); run(3, 0); land(0); run(3, 0); EQ(COUNT, 5); update(B_JUMP); EQ(counts, 1); EQ(COUNT, 1); EQ(STATE, 2);
    /* a rail from the slide, off it by a jump, and down: carried */
    landed_sliding(); run(5, 0); STATE = 3; SLIDE = 0; run(40, 0); EQ(COUNT, 5); STATE = 2; run(4, 0); update(B_CLICK); land(0); update(0); EQ(COUNT, 5); EQ(SLIDE, 1);
    /* a rail inside the wait, then a jump off it: the wait is forgotten */
    fresh(2); run(3, 0); land(0); run(2, 0); STATE = 3; run(20, 0); call(sub_0009B190, 0); EQ(ends, 0); EQ(COUNT, 6);

    /* hurt, or a fall that hurts: the game's end, at once */
    fresh(2); update(B_CLICK); land_kind = 9; land(B_CLICK); EQ(COUNT, 0); EQ(ends, 1);
    landed_sliding(); STATE = 9; run(20, 0); EQ(COUNT, 5); call(sub_000A0610, 1); EQ(COUNT, 0); EQ(ends, 1); run(5, 0); EQ(ends, 1);
    /* a wall and a half pipe land the same as the air, a scene does not */
    fresh(2); update(B_CLICK); land_from = 4; land_kind = 2; land(0); update(0); EQ(COUNT, 5); EQ(SLIDE, 1);
    fresh(2); update(B_CLICK); land_from = 27; land_kind = 0; land(0); EQ(COUNT, 0);

    /* too slow to slide: the wait, then the end */
    fresh(2); SPEED = 0.3f; stick(0, 0); update(B_CLICK); land(B_CLICK); run(COMBO_GRACE - 1, B_CLICK); EQ(COUNT, 5); update(B_CLICK); EQ(COUNT, 0); EQ(entries, 0);
    /* a second tap ends it, but not one of a double tap at the ground */
    landed_sliding(); update(B_CLICK); update(0); EQ(SLIDE, 1); EQ(COUNT, 5); run(12, 0); update(B_CLICK); EQ(SLIDE, 0); EQ(COUNT, 0); EQ(counts, 1);

    /* it turns with the stick inside sixty degrees, the stick can be let go
     * and pushed again, and straight back still brakes */
    landed_sliding(); stick(30, 1); run(15, 0); NEAR(YAW & 0xFFFF, DEG(30), 1); EQ(SLIDE, 1);
    stick(30, 0); run(3, 0); stick(40, 1); run(8, 0); EQ(SLIDE, 1); NEAR(YAW & 0xFFFF, DEG(40), 1);
    stick(220, 1); update(0); EQ(SLIDE, 0); EQ(COUNT, 0); EQ(counts, 1);
    landed_sliding(); stick(90, 1); i = YAW; update(0); OK(YAW > i && YAW - i < 1000);
    { const int one = YAW - i; landed_sliding(); shsteer = 200; stick(90, 1); i = YAW; update(0); NEAR(YAW - i, 2 * one, 3); }
    OK(LEAN < 0); EQ(*(uint32_t *)F(SHUFFLE_TURN_RATE_ADDR), 0xC3360000u);
    /* spraying keeps the heading the game gives it */
    landed_sliding(); stick(30, 1); *U(WHO + 0x464) = 0x5000; i = YAW; run(3, 0); EQ(YAW, i); EQ(SLIDE, 1);

    /* downhill is free, and a slide that never slows still lets go */
    landed_sliding(); run(5, 0); SLOPE = -0x1000; { const float v = SPEED; run(300, 0); NEAR(SPEED, v, 0); EQ(COUNT, 5); }
    SLOPE = 0; run(237, 0); EQ(COUNT, 5); run(1, 0); EQ(COUNT, 0);
    landed_sliding(); for (i = 0; i < 400 && COUNT; i++) { SPEED = 1.5f; update(0); } EQ(COUNT, 0); EQ(i, 243);

    /* a boost: its price, boost speed, a new slide of the game's own */
    landed_sliding(); run(60, 0); { const float v = SPEED; update(B_BOOST); EQ(CANS, 10); EQ(SLIDE, 0); update(0);
      EQ(SLIDE, 1); EQ(TIMER, 0); EQ(entries, 2); EQ(COUNT, 5); EQ(ends, 0); NEAR(SPEED, TOP - 0.1f, 1e-4); OK(SPEED > v); NEAR(combo_slide_meter(&s_combo), 1, 1e-6); }
    /* no paint: nothing */
    landed_sliding(); CANS = 3; update(B_BOOST); EQ(SLIDE, 1); EQ(CANS, 3);
    /* HOLD: the same price, or what there is for its share */
    landed_sliding(); hold = 1; update(B_BOOST); EQ(CANS, 10); update(0); EQ(SLIDE, 1); EQ(COUNT, 5); NEAR(SPEED, TOP - 0.1f, 1e-4);
    landed_sliding(); hold = 1; CANS = 5; { const float v = SPEED; update(B_BOOST); EQ(CANS, 0); { const float v1 = SPEED; update(0); EQ(SLIDE, 1); NEAR(SPEED, v1 + (TOP - v1) * 0.5f - 0.1f, 1e-4); (void)v; } }
    /* a boost at a target is the game's, and the slide is over */
    landed_sliding(); update(B_BOOST); *I(WHO + 0xE64) = 7; s_combo.boost = 0; update(0); EQ(COUNT, 0); EQ(SLIDE, 0);

    /* turned off, a second player, a new area: no combo is left hanging */
    landed_sliding(); shmode = 0; update(0); EQ(COUNT, 0); EQ(ends, 1);
    landed_sliding(); *U(MGR + 0x98 + 4 * 0xD) = DRV2; *U(DRV2) = DRV_CLASS; *U(DRV2 + 0x8AC) = 1; update(0); EQ(COUNT, 0);
    fresh(2); update(B_CLICK); land(0); UPD = 5; COUNT = 0; run(3, 0); EQ(entries, 0); EQ(ends, 0);
    fresh(2); *U(MGR + 0x98 + 4 * 0xD) = DRV2; *U(DRV2) = DRV_CLASS; *U(DRV2 + 0x8AC) = 1; update(B_CLICK); land(B_CLICK); EQ(COUNT, 0);

    /* off a kerb and down again: no jump, so no end, and the slide goes on
     * with the hold, the speed and the bleed it had, no new tap asked */
    for (i = 0; i <= 36; i += 6) { landed_sliding(); run(20, 0); edge_now = 1; update(0); EQ(STATE, 2); OK(xbox_hud_combo_hold() > 0);
        run(i, 0); OK(xbox_hud_combo_hold() > 0); land(0); OK(xbox_hud_combo_hold() > 0); EQ(COUNT, 5); update(0); EQ(SLIDE, 1); EQ(entries, 2); }
    landed_sliding(); run(20, 0);
    { const float v = SPEED, d = DECEL; const int left = s_combo.left, full = s_combo.full; int n = 0;
      edge(12, 0); EQ(SLIDE, 0); EQ(COUNT, 5); EQ(ends, 0);
      update(0); EQ(SLIDE, 1); EQ(COUNT, 5); EQ(s_combo.full, full); OK(left - s_combo.left <= 2); NEAR(SPEED, v + d, 0.01f); NEAR(DECEL, d, 1e-6);
      while (COUNT && n < 400) { update(0); n++; } NEAR(n, left, 2); EQ(ends, 1); EQ(counts, 1); }
    /* a flight of steps, one after another */
    landed_sliding(); for (i = 0; i < 8; i++) { run(3, 0); edge(4, 0); } EQ(COUNT, 5); run(2, 0); EQ(SLIDE, 1); EQ(ends, 0);
    /* a bump right after the landing, with the tap still to come, and with it made */
    fresh(2); run(3, 0); land(0); run(4, 0); edge(5, 0); EQ(COUNT, 5); EQ(ends, 0); update(B_CLICK); update(0); EQ(SLIDE, 1); EQ(COUNT, 5);
    fresh(2); update(B_CLICK); edge_now = 0; land(0); edge(5, 0); update(0); EQ(SLIDE, 1); EQ(COUNT, 5);
    /* and with no tap at all the wait is no longer for it: one end */
    fresh(2); run(3, 0); land(0); run(4, 0); edge(5, 0); run(COMBO_GRACE + 1, 0); EQ(COUNT, 0); EQ(counts, 1); EQ(SLIDE, 0);
    /* a long way down is a landing of its own: a tap, or the end */
    landed_sliding(); edge(COMBO_ROLL + 5, 0); run(COMBO_GRACE + 1, 0); EQ(COUNT, 0); EQ(counts, 1);
    landed_sliding(); edge_now = 1; update(0); run(COMBO_ROLL + 5, 0); NEAR(xbox_hud_combo_hold(), 0, 0); update(B_CLICK); land(0); update(0); EQ(SLIDE, 1); EQ(COUNT, 5); NEAR(combo_slide_meter(&s_combo), 1, 1e-6);
    /* a trick on the way down, or a jump, asks for its own tap too */
    landed_sliding(); edge_now = 1; update(0); COUNT++; run(5, 0); land(0); run(COMBO_GRACE + 1, 0); EQ(COUNT, 0);
    landed_sliding(); update(B_JUMP); COUNT--; run(5, 0); land(0); run(COMBO_GRACE + 1, 0); EQ(COUNT, 0);
    /* into a half pipe's bottom and out of it, the same */
    landed_sliding(); run(10, 0); STATE = 5; run(10, 0); OK(xbox_hud_combo_hold() > 0); land_from = 5; land(0); EQ(COUNT, 5); update(0); EQ(SLIDE, 1);

    /* the skater's pages, or the pad's, given back by an area on its way out: not read */
    landed_sliding(); g_xbox_page_taken[WHO >> 15] = 0xFF;
    OK(!combo_skater(M, WHO)); combo_slide_frame(M, WHO); NEAR(xbox_hud_combo_hold(), 0, 0);
    landed_sliding(); g_xbox_page_taken[DRV >> 15] = 0xFF; OK(!combo_skater(M, WHO));

    /* the HUD's combo, off the calls the game makes: trick by trick, for as
     * long as the combo, whatever the game's own window does */
    { static HkState hk; int ss, sc, fin, st, i; uint32_t score, base, mult, accum, total, tricks; float fade;
#define READ() xbox_hud_read_score(&ss, &score, &sc, &base, &mult, &accum, &total, &fade, &fin, &st, &tricks)
#define CORE() (s_snap.valid = 1, s_snap.multi_until = 0, s_snap.visible[HUD_HEALTH] = 1, s_snap.seen[HUD_HEALTH] = jsrf_now())
#define WINDOW(f) (s_trio.valid = s_trio.visible = 1, s_trio.fade = (f), s_trio.seen = jsrf_now())
#define NO_WINDOW() (s_trio.seen = jsrf_now() - 1.5)
#define FRAME() (CORE(), hud_combo_poll(SES, jsrf_now()))
#define RAIL (*I(WHO + 0x104C))
#define HUD() (fresh(0), hud_on = 1, COUNT = RAIL = 0, *U(0x22FCE0) = MGR, *U(MGR + 0x98 + 4 * 20) = HOLDER, \
               *U(HOLDER + 0x24) = WHO, memset(M + SES, 0, 0x1700), *U(SES + 0x16B8) = 20, memset(&s_trio, 0, sizeof s_trio), \
               s_core.ses = SES, s_core.at = jsrf_now())
#define TRICK(p, x) (window_told(2, p, x, RAIL), RAIL += (p) * (x), COUNT++, WINDOW(1), FRAME())
#define SHOWS(n, f) do { READ(); EQ(sc, 1); EQ(ss, 1); EQ(score, n); EQ(total, n); EQ(fin, f); \
          DRAWN(); EQ(hk.show_score, 1); EQ(hk.score, n); EQ(hk.show_combo, 1); EQ(hk.combo_finished, f); } while (0)     /* and on the screen */
#define DRAWN() (memset(&hk, 0, sizeof hk), hud_score_state(&hk, 3))
      memcpy(s_hud_lk, k_hud_lookup, sizeof s_hud_lk); memcpy(s_hud_soff, k_hud_soff, sizeof s_hud_soff); s_hud_any = s_sc_any = 1;
      g_esp = STACK;
      HUD(); READ(); EQ(sc, 0); EQ(ss, 0);                                       /* before any combo */
      /* rail to rail: the game's own number goes back to nothing each time */
      TRICK(10, 1); RAIL = 0; TRICK(10, 1); RAIL = 0; TRICK(500, 1); RAIL = 0; TRICK(10, 1); TRICK(10, 4); SHOWS(570, 0); EQ(base, 10); EQ(mult, 4); EQ(accum, 10);
      NO_WINDOW(); FRAME(); SHOWS(570, 0); NEAR(fade, 1, 0);                     /* a long grind: the window gone, the combo not */
      s_snap.seen[HUD_HEALTH] = jsrf_now() - 1; READ(); EQ(sc, 0); FRAME();      /* no HUD, as in a pause */
      call(sub_0009C350, -1); EQ(s_trio.combo.running, 0); SHOWS(570, 1); NEAR(fade, 1, 0);      /* its end, held */
      s_trio.combo.ended -= 1.75; READ(); EQ(fin, 1); OK(fade > 0.3f && fade < 0.6f);
      s_trio.combo.ended -= 0.3; READ(); EQ(sc, 0); EQ(ss, 0);
      /* the next one a moment after another: its own */
      TRICK(500, 1); TRICK(500, 2); call(sub_0009C350, -1); SHOWS(1500, 0); TRICK(10, 1); SHOWS(10, 0); RAIL = 0; TRICK(20, 1); SHOWS(30, 0);
      /* a trick missed on a rail: the game drops the combo and tells nobody */
      TRICK(1000, 8); COUNT = RAIL = 0; FRAME(); EQ(s_trio.combo.running, 0); SHOWS(8030, 0); TRICK(10, 1); SHOWS(10, 0);
      COUNT = RAIL = 0; TRICK(20, 1); SHOWS(20, 0);                              /* and begun again before a frame of it */
      /* the game's count is the last combo's, and not for beside a new one */
      HUD(); TRICK(500, 1); TRICK(500, 2); call(sub_0009C350, -1); s_trio.tricks_valid = 1; s_trio.tricks = 2;
      FRAME(); s_trio.count_seen = jsrf_now(); READ(); EQ(st, 1); EQ(tricks, 2);
      TRICK(10, 1); s_trio.count_seen = jsrf_now(); READ(); EQ(st, 0); SHOWS(10, 0);
      /* Jet Technique's score takes the total's place, and only while it is on */
      s_count.jet = 7200; s_count.jet_seen = jsrf_now(); DRAWN(); EQ(hk.score, 7200); EQ(hk.show_score, 1); EQ(hk.show_combo, 1);
      memset(&hk, 0, sizeof hk); hud_score_state(&hk, 2); EQ(hk.score, 10);
      s_count.jet_seen = jsrf_now() - 1; SHOWS(10, 0); s_count.jet = 0; s_count.jet_seen = 0; SHOWS(10, 0);
      HUD(); TRICK(20, 1);
      /* somebody else's window, and a skater that can't be read */
      s_core.ses = SES + 0x8000; { const int n = s_trio.combo.total; window_told(2, 10, 1, 0); EQ(s_trio.combo.total, n); } s_core.ses = SES;
      *U(HOLDER + 0x24) = 0; window_told(2, 10, 2, 0); FRAME(); SHOWS(40, 0); *U(HOLDER + 0x24) = WHO;
      /* SHUFFLE: COMBO keeps it going over the ground */
      HUD(); for (i = 0; i < 5; i++) TRICK(20, 1);
      shmode = 2; run(5, 0); update(B_CLICK); land(0); update(0); EQ(SLIDE, 1); EQ(COUNT, 5); EQ(*I(WHO + 0x1B8), 0); NO_WINDOW();
      { int n = 0; while (COUNT && n < 400) { FRAME(); SHOWS(100, 0); update(0); n++; } OK(n > 150); EQ(s_trio.combo.running, 0); FRAME(); SHOWS(100, 1); }
      hud_on = 0; s_hud_any = s_sc_any = -1; memset(s_hud_lk, 0, sizeof s_hud_lk); memset(&s_core, 0, sizeof s_core);
      memset(&s_trio, 0, sizeof s_trio); }

    /* half a million updates of anything at all */
    { int on_ground_no_slide = 0, held_for = 0, slides = 0, b = 0, n;
      fresh(2); land_kind = 1;
      for (n = 0; n < 500000; n++) {
          int count0, counts0;
          if (rnd(6) == 0) b ^= B_CLICK;
          if (rnd(25) == 0) b ^= B_JUMP;
          if (rnd(40) == 0) b ^= B_BOOST;
          if (rnd(10) == 0) stick((int)rnd(360), rnd(4) ? 1.0f : 0.0f);
          if (rnd(200) == 0) SLOPE = (int)rnd(0x2000) - 0x1000;
          if (rnd(300) == 0) CANS = (int)rnd(30);
          if (rnd(500) == 0) SPEED = rnd(300) / 100.0f;
          if (rnd(2000) == 0) { shmode = (int)rnd(3); }
          if (rnd(3000) == 0) { UPD = rnd(100000); COUNT = 0; STATE = 1; SLIDE = 0; TIMER = 0; }     /* an area loads */
          if (rnd(700) == 0 && STATE <= 1) { STATE = 9; }                                 /* a hit */
          if (rnd(400) == 0 && STATE <= 2) { STATE = 3; SLIDE = 0; COUNT++; }             /* a rail */
          if (rnd(900) == 0) { hold = !hold; }
          edge_now = STATE <= 1 && rnd(60) == 0;
          if (rnd(50) == 0) shspeed = 50 + 10 * (int)rnd(26);
          land_now = STATE > 1 && rnd(30) == 0;
          land_from = (int)STATE; land_kind = (int[]){ 1, 2, 3, 4, 8, 9 }[rnd(6)];
          if (land_now && STATE == 3) { STATE = land_from = 2; }
          count0 = COUNT; counts0 = counts;
          update(b);
          EQ(deepest <= 1, 1);
          if (counts > counts0 + 1) { fails++; printf("two ends in one update\n"); }
          if (counts > counts0 && !count0) { fails++; printf("an end with no combo\n"); }
          /* on the ground with no slide, a combo is only ever waiting for one */
          if (STATE <= 1 && !SLIDE && COUNT > 0 && !(s_combo.live && s_combo.boost > 0)) on_ground_no_slide++; else on_ground_no_slide = 0;
          if (on_ground_no_slide > COMBO_GRACE + 1) { fails++; printf("update %d: a combo held with no slide\n", n); break; }
          /* and one slide holds one no longer than its count allows */
          if (STATE > 1 || COUNT <= 0 || SLOPE < 0 || entries != slides) held_for = 0; else held_for++;
          slides = entries;
          if (held_for > COMBO_HOLD_MOST + COMBO_GRACE) { fails++; printf("update %d: a slide that never lets go\n", n); break; }
          if (SPEED < 0 || SPEED != SPEED) { SPEED = 0; }
      }
      printf("random play: %d slides, %d combo ends, %u events noted\n", entries, counts, s_combo_logged);
      OK(entries > 2000 && counts > 2000);
      combo_slide_frozen_lines(); }

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
