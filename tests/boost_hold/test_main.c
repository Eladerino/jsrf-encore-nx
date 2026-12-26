/* Run with: python tests/boost_hold/run.py */
#include "../../port/recomp_manual.c"

#define CAM 0x100000u
#define WHO 0x110000u
#define DRV 0x120000u
#define DRV2 0x122000u
#define MGR 0x130000u
#define STATS 0x140000u
#define PARAMS 0x141000u

ptrdiff_t g_xbox_mem_offset;
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
static uint8_t *M;
static int fails, checks;
extern int hold, grind;     /* prefs.c */
static int can_sounds;
static void game_can_sound(void) { can_sounds++; g_esp += 4; }
recomp_func_t recomp_lookup(uint32_t va) { return va == 0xA2350u ? game_can_sound : 0; }
uint32_t nv2a_gl_flips(void) { return 0; }
const char *encore_env_get(const char *k) { return getenv(k); }

static uint32_t *U(uint32_t a) { return (uint32_t *)(M + a); }
static int32_t *I(uint32_t a) { return (int32_t *)(M + a); }
#define CANS (*I(WHO + 0xFA0))
#define TIMER (*U(WHO + 0xE60))
#define EQ(a, b) do { long x_ = (long)(a), y_ = (long)(b); checks++; \
    if (x_ != y_) { fails++; printf("line %d: %s is %ld, not %ld\n", __LINE__, #a, x_, y_); } } while (0)

/* ---- the game's side: the item button, and the timer it counts down ---- */
static int button, last_button, asked, ended;
void sub_0009C690_gen(void)
{
    asked++;
    if (*I(WHO + 0xFB4) < 0 && (*U(DRV + 0x8C4) & 0x20000u) && TIMER == 0
        && CANS >= *I(STATS + 0x4C)) {
        CANS -= *I(STATS + 0x4C);
        TIMER = *U(PARAMS + 0x20);
    }
}
static void frame(int b)
{
    *U(DRV + 0x8C4) = b ? 2u | (last_button ? 0 : 0x20000u) : 0;
    last_button = b;
    ended = 0;
    if (TIMER > 0) { if (--TIMER == 0) ended = 1; }
    else ended = 0;
    g_ecx = WHO; g_esp = 0x20000;
    sub_0009C690();
    *U(CAM + 0x1AC) = TIMER ? *U(CAM + 0x1AC) + 1 : 0;
    boost_hold_frame(CAM, WHO);
}
static int run(int b, int n) { int k, on = 0; for (k = 0; k < n; k++) { frame(b); on += TIMER != 0; } return on; }
static void fresh(int cans)
{
    memset(M + WHO, 0, 0x2000); memset(M + DRV, 0, 0x1000); memset(M + DRV2, 0, 0x1000);
    memset(M + MGR, 0, 0x8000); memset(M + CAM, 0, 0x400);
    memset(&s_boost_hold, 0, sizeof s_boost_hold);
    *U(ACT_MGR) = MGR;
    *U(MGR + 0x98 + 4 * 0xC) = DRV;
    *U(WHO + 0x24) = DRV; *U(WHO + 0x2A0) = PARAMS; *U(WHO + 0xC90) = STATS;
    *U(DRV) = DRV_CLASS;
    *I(STATS + 0x4C) = 10; *U(PARAMS + 0x20) = 180;
    *I(WHO + 0xFA4) = 30; *I(WHO + 0xFB4) = -1;
    CANS = cans; last_button = 0; hold = 1; grind = 0;
    if (recomp_cheat_infinite_cans_state()) recomp_cheat_infinite_cans_toggle();
    run(0, 2);
}

/* the game scoring a trick: the kind on the stack, the skater in ecx */
static int scored;
static void game_score(void) { scored++; g_esp += 8; *U(WHO + 0x1050) += 1; }
void sub_0009BFE0_gen(void) { game_score(); }
void sub_0009C130_gen(void) { game_score(); }
static void trick(int air, uint32_t kind)
{
    *U(WHO + 0x10CC) = *U(WHO + 0x10D0) = 0;
    g_ecx = WHO; g_esp = 0x20000 - 8; *U(g_esp + 4) = kind;
    if (air) sub_0009C130(); else sub_0009BFE0();
    EQ(g_esp, 0x20000);
}

int main(void)
{
    int n;
    setvbuf(stdout, NULL, _IONBF, 0);
    M = calloc(1, 0x4000000);
    g_xbox_mem_offset = (ptrdiff_t)M;

    /* the rate: ten cans last the game's own three seconds */
    EQ(boost_hold_per(10, 180), 18); EQ(boost_hold_per(0, 180), 18); EQ(boost_hold_per(10, 0), 18);
    EQ(boost_hold_per(7, 180), 26);
    fresh(10); n = run(1, 400); EQ(CANS, 0); checks++;
    if (n < 179 || n > 182) { fails++; printf("ten cans last %d frames\n", n); }
    EQ(TIMER, 0);
    /* a second in: a third of it used, whatever the timer reads */
    fresh(30); run(1, 60); EQ(CANS, 26); EQ(TIMER, BOOST_HOLD_KEEP);
    /* a tap: one can, one can's worth */
    fresh(30); run(1, 1); EQ(CANS, 29); n = 1 + run(0, 60); EQ(CANS, 29); checks++;
    if (n < 17 || n > 20) { fails++; printf("a tap lasts %d frames\n", n); }
    /* let go later: it ends on the next frame, the game's own way */
    fresh(30); run(1, 50); n = CANS; frame(0); EQ(TIMER, 1); frame(0); EQ(TIMER, 0); EQ(ended, 1); EQ(CANS, n);
    /* and a new press starts another */
    frame(1); EQ(TIMER, BOOST_HOLD_KEEP); EQ(CANS, n - 1);
    /* pressed again before a tap's can is used: it goes on, nothing extra */
    fresh(30); run(1, 3); run(0, 4); run(1, 6); EQ(CANS, 29); EQ(TIMER, BOOST_HOLD_KEEP);
    /* fewer cans than the game asks, down to one, and none */
    fresh(3); n = run(1, 200); EQ(CANS, 0); checks++;
    if (n < 53 || n > 56) { fails++; printf("three cans last %d frames\n", n); }
    fresh(0); EQ(run(1, 30), 0); EQ(CANS, 0);
    /* the game stops it (a brake, a hit): holding on does not bring it back */
    fresh(30); run(1, 30); n = CANS; TIMER = 0; EQ(run(1, 60), 0); EQ(CANS, n);
    run(0, 1); run(1, 1); EQ(TIMER, BOOST_HOLD_KEEP);
    /* a pause: no frames counted, no paint used */
    fresh(30); run(1, 5); n = CANS;
    for (int k = 0; k < 500; k++) boost_hold_frame(CAM, WHO);
    EQ(CANS, n);
    /* the blur never reaches the count it fades out at */
    fresh(30); for (n = 0; n < 500; n++) { frame(1); if (TIMER > 1 && *U(CAM + 0x1AC) >= 0x8Cu) break; }
    EQ(n, 500);
    EQ(boost_blur_frame(0x80), 0x40); EQ(boost_blur_frame(0x81), 0x41); EQ(boost_blur_frame(5), 5);
    /* INFINITE SPRAY CANS */
    fresh(10); recomp_cheat_infinite_cans_toggle(); EQ(run(1, 600), 600); EQ(CANS, 10); recomp_cheat_infinite_cans_toggle();
    /* a skater who pays another price */
    fresh(20); *I(STATS + 0x4C) = 5; run(1, 72); EQ(CANS, 18); *I(STATS + 0x4C) = 10;

    /* CLASSIC: ten cans, 180 frames, whatever the button does after */
    fresh(30); hold = 0; run(1, 1); EQ(CANS, 20); EQ(TIMER, 180); EQ(run(0, 300), 179); EQ(CANS, 20);
    fresh(9); hold = 0; EQ(run(1, 30), 0); EQ(CANS, 9);
    /* turned to CLASSIC with a boost running: it runs out */
    fresh(30); run(1, 40); n = CANS; hold = 0; run(1, 80); EQ(TIMER, 0); EQ(CANS, n);
    /* two pads, a recorded run, a computer's skater, a pickup: the game's own */
    fresh(30); *U(MGR + 0x98 + 4 * 0xD) = DRV2; *U(DRV2) = DRV_CLASS; *U(DRV2 + 0x8AC) = 1; run(1, 1); EQ(CANS, 20); EQ(TIMER, 180);
    /* (a computer's skater beside you, in a race, changes nothing for you) */
    fresh(30); *U(MGR + 0x98 + 4 * 0xD) = DRV2; *U(DRV2) = DRV_CLASS; *U(DRV2 + 0x8AC) = DRV_NO_PAD; run(1, 1); EQ(CANS, 29);
    fresh(30); *U(DRV + 0x8B4) = 2; run(1, 1); EQ(CANS, 20); EQ(TIMER, 180);
    fresh(30); *U(DRV + 0x8B4) = 4; run(1, 1); EQ(CANS, 20); EQ(TIMER, 180);
    fresh(30); *I(WHO + 0xFB4) = 3; asked = 0; run(1, 2); EQ(asked, 2); EQ(CANS, 30); EQ(TIMER, 0);

    /* CANS FROM TRICKS: a can for each trick the game scores with one of the
     * two trick buttons (kinds 2 and 3), whatever its mission counters say:
     * here they are cleared every frame, as a mission's script can. */
    { static const struct { int from, grind, air; } rows[] = { { 0, 0, 0 }, { 1, 1, 0 }, { 2, 0, 1 }, { 3, 1, 1 } };
      for (int r = 0; r < 4; r++) {
          fresh(5); grind = rows[r].from; can_sounds = 0; scored = 0;
          for (n = 0; n < 4; n++) { trick(0, 2 + (n & 1)); run(0, 30); }
          EQ(CANS, 5 + 4 * rows[r].grind); EQ(can_sounds, 4 * rows[r].grind);
          for (n = 0; n < 3; n++) { trick(1, 3 - (n & 1)); run(0, 30); }
          EQ(CANS, 5 + 4 * rows[r].grind + 3 * rows[r].air); EQ(scored, 7);
          /* landing on a rail, and the trick a fast jump starts with, pay nothing */
          n = CANS; trick(0, 1); run(0, 40); trick(1, 1); run(0, 40); EQ(CANS, n); EQ(scored, 9);
      } }
    /* two between two looks are two; a look between changes nothing */
    fresh(5); grind = 1; { const unsigned c0 = xbox_hud_trick_cans(); trick(0, 2); trick(0, 3); run(0, 1); EQ(CANS, 7); run(0, 60); EQ(CANS, 7); EQ(xbox_hud_trick_cans() - c0, 2); }
    /* the game's counters going up by themselves pay nothing any more */
    fresh(5); grind = 3; for (n = 1; n < 6; n++) { *U(WHO + 0x10CC) = n; *U(WHO + 0x10D0) = n; run(0, 3); } EQ(CANS, 5);
    /* a full rack takes no more, and nothing is heard */
    fresh(30); grind = 3; can_sounds = 0; trick(0, 2); trick(1, 3); EQ(CANS, 30); EQ(can_sounds, 0);
    fresh(29); grind = 3; trick(0, 2); trick(1, 3); EQ(CANS, 30); EQ(can_sounds, 1);
    /* paid while a held boost runs the cans down */
    fresh(10); grind = 1; run(1, 40); n = CANS; trick(0, 2); EQ(CANS, n + 1); EQ(TIMER, BOOST_HOLD_KEEP);
    /* CLASSIC, two pads, a recorded run, a computer's skater, another skater: the game's own */
    fresh(5); grind = 3; hold = 0; trick(0, 2); trick(1, 2); EQ(CANS, 5);
    fresh(5); grind = 3; *U(MGR + 0x98 + 4 * 0xD) = DRV2; *U(DRV2) = DRV_CLASS; *U(DRV2 + 0x8AC) = 1; trick(0, 2); EQ(CANS, 5);
    fresh(5); grind = 3; *U(DRV + 0x8B4) = 2; trick(0, 2); trick(1, 2); EQ(CANS, 5);
    fresh(5); grind = 3; *U(DRV + 0x8B4) = 4; trick(0, 2); trick(1, 2); EQ(CANS, 5);
    fresh(5); grind = 3; *U(DRV + 0x8AC) = DRV_NO_PAD; trick(0, 2); EQ(CANS, 5);
    /* a pickup is told from a trick's can, and is not one */
    fresh(5); grind = 1; { const unsigned c0 = xbox_hud_trick_cans(); CANS += 5; run(0, 2); EQ(CANS, 10); EQ(xbox_hud_trick_cans() - c0, 0); EQ(s_cans_last, 10);
      trick(0, 2); EQ(s_cans_last, 11); run(0, 2); EQ(CANS, 11); }

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
