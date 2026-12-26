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

#define STATE  (*U(WHO + 0xE50))
#define GRINDS (*U(WHO + 0x10CC))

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

    /* CANS FROM GRIND TRICKS: only with HOLD and its own switch */
    fresh(5); *U(WHO + 0x10CC) = 1; run(0, 1); EQ(CANS, 5);
    fresh(5); grind = 1; *U(WHO + 0x10CC) = 1; run(0, 3); EQ(CANS, 6); *U(WHO + 0x10CC) = 2; run(0, 3); EQ(CANS, 7);
    *U(WHO + 0x10CC) = 0; run(0, 3); EQ(CANS, 7); *U(WHO + 0x10CC) = 1; run(0, 1); EQ(CANS, 8);
    fresh(5); hold = 0; grind = 1; *U(WHO + 0x10CC) = 1; run(0, 3); EQ(CANS, 5);
    /* in the air: from 2 on, and only then; each can is heard once and counted
     * for the HUD; a new jump's count of 0 is nothing */
    { const unsigned c0 = xbox_hud_trick_cans(); can_sounds = 0;
      fresh(5); grind = 1; *U(WHO + 0x10D0) = 1; run(0, 3); EQ(CANS, 5); EQ(can_sounds, 0);
      fresh(5); grind = 2; *U(WHO + 0x10CC) = 1; run(0, 3); EQ(CANS, 5);
      *U(WHO + 0x10D0) = 1; run(0, 3); EQ(CANS, 6); *U(WHO + 0x10D0) = 2; run(0, 3); EQ(CANS, 7); EQ(can_sounds, 2);
      *U(WHO + 0x10D0) = 0; run(0, 9); EQ(CANS, 7); *U(WHO + 0x10D0) = 1; run(0, 3); EQ(CANS, 8);
      fresh(5); grind = 3; *U(WHO + 0x10D0) = 1; run(0, 3); *U(WHO + 0x10CC) = 1; run(0, 3); EQ(CANS, 7); EQ(can_sounds, 5);
      EQ(xbox_hud_trick_cans() - c0, 5);
      fresh(30); grind = 3; *U(WHO + 0x10D0) = 1; run(0, 3); EQ(CANS, 30); EQ(can_sounds, 5); }
    fresh(30); grind = 1; *U(WHO + 0x10CC) = 1; run(0, 3); EQ(CANS, 30);
    EQ(boost_trick_cans(3, 28, 30), 2); EQ(boost_trick_cans(500, 5, 30), 0); EQ(boost_trick_cans(0, 5, 30), 0);
    EQ(boost_tricks_since(1, 3), 2); EQ(boost_tricks_since(2, 2), 0); EQ(boost_tricks_since(3, 0), 0);
    /* The trick a rail is landed with, which the game's count leaves out.
     * State 1 skating, 2 in the air, 3 on a rail; the count goes back to 0
     * at each landing, as the game sets it. */
    { can_sounds = 0;
      fresh(5); grind = 1; STATE = 2; run(0, 30); EQ(CANS, 5);
      STATE = 3; run(0, 1); EQ(CANS, 6); run(0, 200); EQ(CANS, 6); EQ(can_sounds, 1);       /* once, however long the rail */
      GRINDS = 1; run(0, 30); EQ(CANS, 7); GRINDS = 2; run(0, 30); EQ(CANS, 8);              /* and each one after it */
      GRINDS = 0; run(0, 60); EQ(CANS, 8); GRINDS = 1; run(0, 5); EQ(CANS, 9);               /* a miss is nothing */
      /* three short rails, no time for a second trick on any */
      fresh(5); grind = 1;
      for (n = 0; n < 3; n++) { STATE = 2; run(0, 25); STATE = 3; GRINDS = 0; run(0, 8); }
      EQ(CANS, 8);
      /* a rail in pieces, and one lost for a moment, are one rail */
      fresh(5); grind = 1; STATE = 2; run(0, 25); STATE = 3; run(0, 20); GRINDS = 1; run(0, 10); EQ(CANS, 7);
      GRINDS = 0; run(0, 20); EQ(CANS, 7); STATE = 2; run(0, 11); STATE = 3; run(0, 20); EQ(CANS, 7);
      STATE = 2; run(0, 12); STATE = 3; run(0, 1); EQ(CANS, 8);
      /* a new rail and its next trick between two looks: neither is lost, nor paid twice */
      fresh(5); grind = 1; STATE = 2; run(0, 25); STATE = 3; GRINDS = 1; run(0, 1); EQ(CANS, 7); run(0, 50); EQ(CANS, 7);
      fresh(5); grind = 1; GRINDS = 3; STATE = 3; run(0, 9); n = CANS; GRINDS = 1; run(0, 9); EQ(CANS, n + 1);
      /* already on the rail when first seen, or when the switch is turned on */
      fresh(5); grind = 1; STATE = 3; boost_hold_frame(CAM, WHO); hold = 0; boost_hold_frame(CAM, WHO); hold = 1; n = CANS; run(0, 40); EQ(CANS, n);
      /* off, in the air only, in CLASSIC, a full rack */
      fresh(5); grind = 0; STATE = 2; run(0, 25); STATE = 3; run(0, 9); EQ(CANS, 5);
      fresh(5); grind = 2; STATE = 2; run(0, 25); STATE = 3; run(0, 9); EQ(CANS, 5);
      fresh(5); grind = 1; hold = 0; STATE = 2; run(0, 25); STATE = 3; run(0, 9); EQ(CANS, 5);
      fresh(30); grind = 1; STATE = 2; run(0, 25); STATE = 3; run(0, 9); EQ(CANS, 30);
      /* BOTH: an air trick chained, then the rail under it: a can each */
      fresh(5); grind = 3; STATE = 2; run(0, 25); *U(WHO + 0x10D0) = 1; run(0, 3); EQ(CANS, 6); STATE = 3; run(0, 9); EQ(CANS, 7);
      /* a wall ride, a half pipe and skating are no rail */
      fresh(5); grind = 1; for (n = 0; n < 23; n++) if (n != 3) { STATE = (unsigned)n; run(0, 15); } EQ(CANS, 5); }

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
