/* Run with: python tests/air_control/run.py */
#include "../../port/recomp_manual.c"

#define CAM 0x100000u
#define WHO 0x110000u
#define DRV 0x120000u
#define DRV2 0x122000u
#define MGR 0x130000u
#define STATS 0x140000u
#define FX 0x150000u
#define PARAMS 0x151000u
#define DEG(d) ((int)((d) * 65536.0 / 360.0))
#define SKATE 1.62f
#define TOP 2.7777f

ptrdiff_t g_xbox_mem_offset;
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
static uint8_t *M;
static int fails, checks;
extern int mode, hold, air, bsteer;     /* prefs.c: mode 1 is AIR STEERING at 3X, 2 the dash too */
uint32_t nv2a_gl_flips(void) { return 0; }
const char *encore_env_get(const char *k) { return getenv(k); }

static uint32_t *U(uint32_t a) { return (uint32_t *)(M + a); }
static int32_t *I(uint32_t a) { return (int32_t *)(M + a); }
static float *F(uint32_t a) { return (float *)(M + a); }
#define YAW (*U(WHO + 0xCC0))
#define SPEED (*F(WHO + 0xCD4))
#define RISE (*F(WHO + 0xCDC))
#define EQ(a, b) do { long x_ = (long)(a), y_ = (long)(b); checks++; \
    if (x_ != y_) { fails++; printf("line %d: %s is %ld, not %ld\n", __LINE__, #a, x_, y_); } } while (0)
#define NEAR(a, b, e) do { double x_ = (a), y_ = (b); checks++; \
    if (!(fabs(x_ - y_) <= (e))) { fails++; printf("line %d: %s is %.4f, not %.4f\n", __LINE__, #a, x_, y_); } } while (0)

/* ---- the game's side: the air step ---- */
static int wall;            /* the next step meets one */
void sub_0009A170_gen(void)
{
    const uint32_t mv = STATS + (*U(WHO + 0x1168) ? 0x140u : 0xA8u);
    if (*U(WHO + 0xAA0) == 2) RISE -= 0.043f;
    else if (++*U(WHO + 0xAAC) >= 30) *U(WHO + 0xAA0) = 2;
    if (*F(DRV + 0x8C0) > 0.5f) {
        const int off = (int16_t)(uint16_t)(*U(DRV + 0x8BC) - YAW), size = off < 0 ? -off : off;
        if (size < *I(mv + 0x84)) {
            if (off > *I(mv + 0x7C)) YAW += *I(mv + 0x80);
            if (off < -*I(mv + 0x7C)) YAW -= *I(mv + 0x80);
        } else { SPEED -= 0.0154f; if (SPEED < 0) SPEED = 0; }
    }
    if (wall) { SPEED *= 0.3f; wall = 0; }
}
/* the game's boost sound: one copy, and a handle that only names the sound */
static int playing, starts, stops, moves;
static float heard[3];
static void game_sound_start(void) { EQ(g_ecx, WHO); playing = 1; starts++; g_eax = 0x640006; g_ecx = 77; g_esp += 4; }
static void game_sound_stop(void) { EQ(*U(g_esp + 4), 0x640006); playing = 0; stops++; g_eax = 1; g_esp += 4; }
static void game_sound_move(void) { EQ(*U(g_esp + 4), 0x640006); memcpy(heard, M + *U(g_esp + 8), 12); moves++; g_esp += 4; }
static int no_sounds;
recomp_func_t recomp_lookup(uint32_t va)
{
    if (no_sounds) return 0;
    return va == 0xA21C0u ? game_sound_start : va == 0x1186D0u ? game_sound_stop : va == 0x118BD0u ? game_sound_move : 0;
}
/* what asks whether a boost is on, to draw it */
static int flames, blur;
void sub_00094AB0_gen(void) { flames = *U(WHO + 0xE60) != 0; }
void sub_000A2960_gen(void) { blur = *U(WHO + 0xE60) != 0; }
/* the game's item button, on the ground and in the air */
static int used, start_ok = 1;
void sub_0009C690_gen(void)
{
    const int button = *U(g_esp + 4), press = (*U(DRV + 0x8C4) & 0x20000u) != 0;
    if (*I(WHO + 0xFB4) < 0) {
        if (button && press && !*U(WHO + 0xE60) && start_ok && *I(WHO + 0xFA0) >= 10) { *I(WHO + 0xFA0) -= 10; *U(WHO + 0xE60) = 180; }
    } else if (press) { used++; *I(WHO + 0xFB4) = -1; }
}
/* the skating step's turn at a speed, as the game works it out */
static float skated;
void sub_000A0F10_gen(void)
{
    const uint32_t mv = STATS + (*U(WHO + 0x1168) ? 0x140u : 0xA8u);
    skated = *U(WHO + 0xE60) ? (1 - SPEED / *F(mv + 4)) * *F(mv + 0x68) + *F(mv + 0x64) : (1 - SPEED / 2.3148f) * *F(mv + 0x60) + *F(mv + 0x5C);
    g_eax = 3;
}
static float skate(void) { g_ecx = WHO; g_eax = 0; sub_000A0F10(); EQ(g_eax, 3); return skated; }
void sub_00013A80_gen(void) {}
int kernel_flipq_on(void) { return 0; }
static int was, item_first;
static void item(void) { g_ecx = WHO; g_esp = 0x20000; *U(g_esp + 4) = *U(WHO + 0xE50) != 2; sub_0009C690(); }
/* one pass of the game: b is what is held, 2 boost, 1 jump */
static void buttons(int b)
{
    const int air = *U(WHO + 0xE50) == 2;
    *U(DRV + 0x8C4) = b | (b & ~was & 3) << 16;
    was = b;
    if (*U(WHO + 0xE60)) --*U(WHO + 0xE60);
    if (!air || item_first) item();
    if (air) { g_ecx = WHO; g_esp = 0x20000; g_ebx = 5; sub_0009A170(); EQ(g_esp, 0x20000); EQ(g_ebx, 5); }
    if (air && !item_first) item();
    boost_hold_frame(CAM, WHO);
    air_dash_frame(WHO);
    { const uint32_t t = *U(WHO + 0xE60);
      g_ecx = FX; sub_00094AB0(); g_ecx = CAM; sub_000A2960(); EQ(*U(WHO + 0xE60), t); }
    air_burst_tick();
}
static void frame(int dash) { buttons(dash ? 2 : 0); }
static void run(int n) { while (n--) frame(0); }
static void leap(void) { *U(WHO + 0xE50) = 2; *U(WHO + 0xAA0) = 0; *U(WHO + 0xAAC) = 0; RISE = 1; }
static void stick(int deg, float push) { *U(DRV + 0x8BC) = DEG(deg) & 0xFFFF; *F(DRV + 0x8C0) = push; }
static void fresh(int m)
{
    int inv;
    memset(M + WHO, 0, 0x2000); memset(M + DRV, 0, 0x1000); memset(M + DRV2, 0, 0x1000);
    memset(M + MGR, 0, 0x8000); memset(M + STATS, 0, 0x400);
    *U(ACT_MGR) = MGR; *U(MGR + 0x98 + 4 * 0xC) = DRV;
    *U(WHO + 0x24) = DRV; *U(WHO + 0xC90) = STATS; *U(DRV) = DRV_CLASS; *I(WHO + 0xE64) = -1;
    for (inv = 0; inv < 2; inv++) {
        const uint32_t mv = STATS + 0xA8 + inv * 0x98;
        *F(mv + 4) = TOP; *F(mv + 8) = SKATE;
        *F(mv + 0x5C) = 0.1f; *F(mv + 0x60) = 0.6f; *F(mv + 0x64) = 0.06f; *F(mv + 0x68) = 0.3f;
        *I(mv + 0x7C) = 0x71C; *I(mv + 0x80) = inv ? 0x6D : 0x5B; *I(mv + 0x84) = 0x6AAA;
    }
    memset(&s_air_dash, 0, sizeof s_air_dash); s_air_who = s_air_frames = 0;
    *U(FX + 0x24) = WHO; *U(CAM + 0x24) = WHO;
    *I(WHO + 0xFB4) = -1; *I(WHO + 0xFA0) = 20; *I(WHO + 0xFA4) = 30;
    *U(WHO + 0x2A0) = PARAMS; *I(PARAMS + 0x20) = 180; *I(STATS + 0x4C) = 10;
    memset(&s_boost_hold, 0, sizeof s_boost_hold); s_air_press = s_air_burst = 0; s_air_sound = -1; s_air_item = 0;
    playing = starts = stops = moves = used = item_first = no_sounds = 0; start_ok = 1; hold = 0;
    mode = m; air = m ? 300 : 100; bsteer = 100; was = 0; wall = 0; SPEED = SKATE;
    leap();
}
static double turned(void) { return (int16_t)(uint16_t)YAW * 360.0 / 65536; }

int main(void)
{
    int k;
    setvbuf(stdout, NULL, _IONBF, 0);
    M = calloc(1, 0x4000000);
    g_xbox_mem_offset = (ptrdiff_t)M;

    /* how far a jump of 60 frames bends */
    fresh(0); stick(120, 1); run(60); NEAR(turned(), 30, 0.2); EQ(*I(STATS + 0x128), 0x5B);
    fresh(1); stick(120, 1); run(60); NEAR(turned(), 90, 0.5); EQ(*I(STATS + 0x128), 0x5B); EQ(*I(STATS + 0x1C0), 0x6D);
    fresh(1); stick(-120, 1); run(60); NEAR(turned(), -90, 0.5);
    fresh(1); *U(WHO + 0x1168) = 1; stick(120, 1); run(60); NEAR(turned(), 107.8, 0.5); EQ(*I(STATS + 0x1C0), 0x6D);
    /* it comes to rest on the stick, without swinging past it */
    fresh(1); stick(40, 1); run(60); { double t = turned(); NEAR(t, 35, 5.1); run(20); NEAR(turned(), t, 0.001); }
    /* under half a push nothing; straight back brakes and does not turn */
    fresh(1); stick(90, 0.4f); run(60); NEAR(turned(), 0, 0); NEAR(SPEED, SKATE, 0);
    fresh(1); stick(180, 1); run(20); NEAR(turned(), 0, 0); NEAR(SPEED, SKATE - 20 * 0.0154, 0.001);
    EQ(air_steer_step(0x5B, 0x71C, 300), 0x111); EQ(air_steer_step(0x400, 0x71C, 300), 0x71C); EQ(air_steer_step(0x800, 0x71C, 300), 0x800);
    EQ(air_steer_step(0, 0x71C, 300), 0); EQ(air_steer_step(-5, 0x71C, 300), -5); EQ(air_steer_step(0x5B, 0, 300), 0x111);

    /* every step of the row, for a light skater and a heavy one: the same
     * share of their own, never past the straight-on band */
    { static const int pct[] = { 150, 200, 250, 300, 400, 500, 600 }; static const int own[] = { 54, 91, 127 }; int j;
      for (k = 0; k < 7; k++) for (j = 0; j < 3; j++) {
          fresh(1); air = pct[k]; *I(STATS + 0x128) = own[j]; *I(STATS + 0x12C) = 0x7FFF; stick(179, 1); run(20);
          NEAR(turned(), 20.0 * (own[j] * pct[k] / 100) * 360 / 65536, 0.01); EQ(*I(STATS + 0x128), own[j]);
      } }
    /* the dash without the steering: a push, and only its own bend */
    fresh(2); air = 100; run(10); frame(1); NEAR(SPEED, TOP, 0.001); stick(120, 1); run(10); NEAR(turned(), 10 * (0x5B * 166 / 100) * 360.0 / 65536, 0.1);
    fresh(2); air = 100; stick(120, 1); run(60); NEAR(turned(), 30, 0.2);

    /* boosting: the turn at full speed by the row's step, less of a change
     * the slower it is, the table put back, ordinary skating left alone */
    fresh(0); *U(WHO + 0xE60) = 60; SPEED = TOP; NEAR(skate(), 0.06, 0.0001); bsteer = 200; NEAR(skate(), 0.12, 0.0001); bsteer = 600; NEAR(skate(), 0.36, 0.0001);
    NEAR(*F(STATS + 0x10C), 0.06f, 0); bsteer = 500; NEAR(skate(), 0.30, 0.0001); SPEED = SKATE; NEAR(skate(), 0.425, 0.001);
    *U(WHO + 0xE60) = 0; NEAR(skate(), 0.28, 0.001);        /* what 5X at full speed is held against */
    *U(WHO + 0xE60) = 60; *U(WHO + 0x1168) = 1; SPEED = TOP; NEAR(skate(), 0.30, 0.0001); NEAR(*F(STATS + 0x1A4), 0.06f, 0);
    fresh(0); bsteer = 500; *U(WHO + 0xE60) = 60; SPEED = TOP; *U(DRV + 0x8B4) = 4; NEAR(skate(), 0.06, 0.0001);

    /* the dash: STEERING alone has none, and the press it left the ground with is not one */
    fresh(1); run(10); frame(1); NEAR(SPEED, SKATE, 0);
    fresh(0); run(10); frame(1); NEAR(SPEED, SKATE, 0); EQ(s_air_dash.spent, 0);
    fresh(2); frame(1); frame(1); NEAR(SPEED, SKATE, 0); EQ(s_air_dash.spent, 0);
    fresh(2); run(10); buttons(1); buttons(0); NEAR(SPEED, SKATE, 0); EQ(s_air_dash.spent, 0);    /* jump is not it */
    /* straight on: boost speed at once, for 8 frames, then easing over 26 to
     * what they had, never by a jolt: not at the start of it, nor at the end */
    fresh(2); run(10); frame(1); NEAR(SPEED, TOP, 0.001); NEAR(turned(), 0, 0); run(8); NEAR(SPEED, TOP, 0.001); run(13); NEAR(SPEED, (TOP + SKATE) / 2, 0.001);
    run(13); NEAR(SPEED, SKATE, 0.001); run(20); NEAR(SPEED, SKATE, 0.001);
    { float v, most = 0, first = 0, last = 0; fresh(2); run(10); frame(1); run(8);
      for (k = 0; k < 26; k++) { v = SPEED; run(1); v -= SPEED; if (v > most) most = v; if (!k) first = v; last = v; }
      checks += 3; if (most > 0.07f) fails++; if (first > 0.01f) fails++; if (last > 0.01f) fails++; }
    /* held down: 20 frames more at the top; let go on the way, it eases from there */
    fresh(2); run(10); for (k = 0; k < 29; k++) frame(1); NEAR(SPEED, TOP, 0.001); frame(1); checks++; if (SPEED >= TOP) fails++;
    for (k = 0; k < 25; k++) frame(1); NEAR(SPEED, SKATE, 0.001); EQ(s_air_dash.left, 0);
    fresh(2); run(10); for (k = 0; k < 15; k++) frame(1); NEAR(SPEED, TOP, 0.001); run(26); NEAR(SPEED, SKATE, 0.001);
    /* let go and pressed again is not held */
    fresh(2); run(10); frame(1); run(2); for (k = 0; k < 6; k++) frame(1); NEAR(SPEED, TOP, 0.001); for (k = 0; k < 26; k++) frame(1); NEAR(SPEED, SKATE, 0.001);
    /* it can be bent while it pushes: 2.5 degrees a frame, then 1.5 again */
    fresh(2); run(10); frame(1); stick(170, 1); *I(STATS + 0x12C) = 0x7FFF; run(20); NEAR(turned(), 50, 0.6); run(15); { double t = turned(); run(10); NEAR(turned() - t, 15, 0.2); } EQ(*I(STATS + 0x128), 0x5B);
    /* once a jump */
    frame(1); NEAR(SPEED, SKATE, 0.001); run(1); frame(1); NEAR(SPEED, SKATE, 0.001);
    /* back after a landing, a rail, or a new jump no frame was seen before */
    *U(WHO + 0xE50) = 1; run(1); leap(); run(5); frame(1); NEAR(SPEED, TOP, 0.001);
    *U(WHO + 0xE50) = 3; run(1); leap(); run(5); SPEED = SKATE; frame(1); NEAR(SPEED, TOP, 0.001);
    run(8); leap(); run(5); SPEED = SKATE; frame(1); NEAR(SPEED, TOP, 0.001);
    /* the way the stick is held, whatever that is; the sharper, the slower after */
    fresh(2); run(10); stick(90, 1); frame(1); NEAR(turned(), 90, 0.5); run(36); NEAR(SPEED, SKATE * 0.75, 0.01);
    fresh(2); run(10); stick(180, 1); frame(1); NEAR(fabs(turned()), 180, 0.1); NEAR(SPEED, TOP, 0.02); stick(180, 1); run(36); NEAR(SPEED, SKATE * 0.75, 0.02);
    fresh(2); run(10); stick(90, 0.3f); frame(1); NEAR(turned(), 0, 0);
    /* skating backwards: on the way they are going, or the way held */
    fresh(2); SPEED = -SKATE; run(10); frame(1); NEAR(fabs(turned()), 180, 0.1); NEAR(SPEED, TOP, 0.001);
    /* from a standing jump; and never slower than they were */
    fresh(2); SPEED = 0; run(10); frame(1); NEAR(SPEED, TOP, 0.001); run(36); NEAR(SPEED, SKATE * 0.75, 0.001);
    fresh(2); SPEED = 4; run(10); frame(1); NEAR(SPEED, 4, 0.001); run(36); NEAR(SPEED, 4, 0.001);
    /* a fall starts over, a rise is left alone */
    fresh(2); run(10); frame(1); NEAR(RISE, 1, 0);
    fresh(2); run(50); checks++; if (RISE > 0.3f) fails++; RISE = -0.8f; frame(1); NEAR(RISE, 0, 0); run(1); NEAR(RISE, -0.043, 0.0001);
    /* a wall on the way ends the push at the speed the game made of it */
    fresh(2); run(10); frame(1); run(3); wall = 1; run(1); { float v = SPEED; checks++; if (v > 1) fails++; run(30); NEAR(SPEED, v, 0); }
    /* pulled back during it: the game's own brake still counts */
    fresh(2); run(10); frame(1); stick(180, 1); run(34); NEAR(SPEED, SKATE - 34 * 0.0154, 0.01);

    /* versus, a recorded run, a computer's skater, a boost at its target, a hit */
    fresh(2); *U(MGR + 0x98 + 4 * 0xD) = DRV2; *U(DRV2) = DRV_CLASS; *U(DRV2 + 0x8AC) = 1; stick(120, 1); run(59); frame(1); NEAR(turned(), 30, 0.2); NEAR(SPEED, SKATE, 0);
    for (k = 2; k < 5; k += 2) { fresh(2); *U(DRV + 0x8B4) = k; stick(120, 1); run(59); frame(1); NEAR(turned(), 30, 0.2); NEAR(SPEED, SKATE, 0); }
    fresh(2); *U(WHO + 0xE60) = 200; *I(WHO + 0xE64) = 7; stick(120, 1); run(59); frame(1); NEAR(turned(), 30, 0.2); NEAR(SPEED, SKATE, 0);
    fresh(2); *I(WHO + 0x1174) = 5; run(10); frame(1); NEAR(SPEED, SKATE, 0);
    /* a boost with no target: both work */
    fresh(2); *U(WHO + 0xE60) = 50; run(10); frame(1); NEAR(SPEED, TOP, 0.001);

    /* the burst: flames, blur and the boost's sound for a third of a second, and
     * nothing of a boost but that */
    fresh(2); run(10); EQ(flames | blur | starts, 0); *F(WHO + 0xCA4) = 12; frame(1);
    EQ(flames, 1); EQ(blur, 1); EQ(starts, 1); EQ(playing, 1); NEAR(heard[0], 12, 0); EQ(*U(WHO + 0xE60), 0); EQ(*I(WHO + 0xFA0), 20);
    EQ(air_burst_on(WHO), 1);
    for (k = 0; k < 17; k++) { *F(WHO + 0xCA4) += 1; frame(0); EQ(flames & blur & playing, 1); }
    NEAR(heard[0], 29, 0); run(2); EQ(playing, 0); EQ(stops, 1); run(1); EQ(flames | blur, 0); EQ(moves, 20);
    /* held, it lasts as long as the full speed and a little on */
    fresh(2); run(10); for (k = 0; k < 29; k++) { frame(1); EQ(flames & blur & playing, 1); } for (k = 0; k < 11; k++) { frame(1); EQ(flames & blur, 1); } for (k = 0; k < 3; k++) frame(1); EQ(flames | blur | playing, 0); EQ(starts, 1); EQ(stops, 1);
    /* it ends by itself in a scene that stops every other step */
    fresh(2); run(10); frame(1); for (k = 0; k < 20; k++) sub_00013A80(); EQ(playing, 0); EQ(stops, 1); EQ(s_air_burst, 0);
    /* without the game's sound calls it is only silent */
    fresh(2); no_sounds = 1; run(10); frame(1); EQ(flames & blur, 1); run(30); EQ(starts + stops + moves, 0);
    /* over a boost under way the sound is the boost's own */
    fresh(2); *U(WHO + 0xE60) = 50; run(10); frame(1); EQ(starts, 0);
    /* landing and boosting during it: the burst's sound stops first */
    fresh(2); run(10); frame(1); EQ(playing, 1); *U(WHO + 0xE50) = 1; run(1); EQ(playing, 1); frame(1); EQ(*U(WHO + 0xE60), 180); EQ(playing, 0); EQ(*I(WHO + 0xFA0), 10);

    /* what the press costs, and what it does to a landing: CLASSIC */
    fresh(2); run(10); for (k = 0; k < 40; k++) frame(1); *U(WHO + 0xE50) = 1; for (k = 0; k < 40; k++) frame(1);
    EQ(*U(WHO + 0xE60), 0); EQ(*I(WHO + 0xFA0), 20); run(1); frame(1); EQ(*U(WHO + 0xE60), 180); EQ(*I(WHO + 0xFA0), 10);
    /* HOLD: a tap does nothing on landing; kept down, it is a boost there */
    fresh(2); hold = 1; run(10); for (k = 0; k < 5; k++) frame(1); *U(WHO + 0xE50) = 1; run(20); EQ(*U(WHO + 0xE60), 0); EQ(*I(WHO + 0xFA0), 20);
    fresh(2); hold = 1; run(10); for (k = 0; k < 40; k++) frame(1); EQ(*I(WHO + 0xFA0), 20); EQ(*U(WHO + 0xE60), 0);
    *U(WHO + 0xE50) = 1; frame(1); EQ(*U(WHO + 0xE60) != 0, 1); EQ(*I(WHO + 0xFA0), 19); EQ(*U(DRV + 0x8C4), 2); EQ(s_air_press, 0);
    for (k = 0; k < 36; k++) frame(1); EQ(*I(WHO + 0xFA0), 17); run(3); EQ(*U(WHO + 0xE60), 0); EQ(*I(WHO + 0xFA0), 17);
    /* a late dash held on: the boost waits for the dash's length */
    fresh(2); hold = 1; run(10); for (k = 0; k < 5; k++) frame(1); *U(WHO + 0xE50) = 1; for (k = 0; k < 15; k++) frame(1); EQ(*U(WHO + 0xE60), 0);
    for (k = 0; k < 2; k++) frame(1); EQ(*U(WHO + 0xE60) != 0, 1);
    /* on a rail as well; not without paint; and it can wait for the game */
    fresh(2); hold = 1; run(10); for (k = 0; k < 40; k++) frame(1); *U(WHO + 0xE50) = 3; frame(1); EQ(*U(WHO + 0xE60) != 0, 1);
    fresh(2); hold = 1; *I(WHO + 0xFA0) = 0; run(10); for (k = 0; k < 40; k++) frame(1); EQ(s_air_dash.spent, 1); *U(WHO + 0xE50) = 1; for (k = 0; k < 9; k++) frame(1); EQ(*U(WHO + 0xE60), 0); EQ(*I(WHO + 0xFA0), 0);
    fresh(2); hold = 1; run(10); for (k = 0; k < 40; k++) frame(1); *U(WHO + 0xE50) = 1; start_ok = 0; frame(1); EQ(*I(WHO + 0xFA0), 20); start_ok = 1; frame(1); EQ(*U(WHO + 0xE60) != 0, 1); EQ(*I(WHO + 0xFA0), 19);
    /* a held boost carried into a jump, let go, and a dash: no more cans */
    fresh(2); hold = 1; *U(WHO + 0xE50) = 1; for (k = 0; k < 5; k++) frame(1); EQ(*I(WHO + 0xFA0), 19); leap(); run(1); EQ(*U(WHO + 0xE60) != 0, 1); run(1);
    for (k = 0; k < 40; k++) frame(1); EQ(s_air_dash.spent, 1); EQ(*I(WHO + 0xFA0), 19); EQ(*U(WHO + 0xE60), 0);
    /* with the dash not chosen, a press in the air is nothing, held or not */
    fresh(1); hold = 1; run(10); for (k = 0; k < 40; k++) frame(1); *U(WHO + 0xE50) = 1; for (k = 0; k < 5; k++) frame(1); EQ(*U(WHO + 0xE60), 0); EQ(starts, 0);

    /* a pickup: the press uses it, and is no dash, whichever comes first */
    for (k = 0; k < 2; k++) {
        fresh(2); hold = 1; item_first = k; *I(WHO + 0xFB4) = 9; run(10); frame(1); EQ(used, 1); EQ(s_air_dash.spent, 0); EQ(starts, 0); EQ(s_air_press, 0); NEAR(SPEED, SKATE, 0);
        run(2); frame(1); EQ(s_air_dash.spent, 1);
    }

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
