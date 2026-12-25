/* Run with: python tests/air_control/run.py */
#include "../../port/recomp_manual.c"

#define CAM 0x100000u
#define WHO 0x110000u
#define DRV 0x120000u
#define DRV2 0x122000u
#define MGR 0x130000u
#define STATS 0x140000u
#define DEG(d) ((int)((d) * 65536.0 / 360.0))
#define SKATE 1.62f
#define TOP 2.7777f

ptrdiff_t g_xbox_mem_offset;
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
static uint8_t *M;
static int fails, checks;
extern int mode;            /* prefs.c */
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
static int jump_was;
static void frame(int jump)
{
    *U(DRV + 0x8C4) = jump ? 1u | (jump_was ? 0 : 0x10000u) : 0;
    jump_was = jump;
    if (*U(WHO + 0xE50) == 2) { g_ecx = WHO; g_esp = 0x20000; sub_0009A170(); }
    air_dash_frame(WHO);
}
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
        *I(mv + 0x7C) = 0x71C; *I(mv + 0x80) = inv ? 0x6D : 0x5B; *I(mv + 0x84) = 0x6AAA;
    }
    memset(&s_air_dash, 0, sizeof s_air_dash); s_air_who = s_air_frames = 0;
    mode = m; jump_was = 0; wall = 0; SPEED = SKATE;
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
    EQ(air_steer_step(0x5B, 0x71C), 0x111); EQ(air_steer_step(0x400, 0x71C), 0x71C); EQ(air_steer_step(0x800, 0x71C), 0x800);
    EQ(air_steer_step(0, 0x71C), 0); EQ(air_steer_step(-5, 0x71C), -5); EQ(air_steer_step(0x5B, 0), 0x111);

    /* the dash: STEERING alone has none, and the jump's own press is not one */
    fresh(1); run(10); frame(1); NEAR(SPEED, SKATE, 0);
    fresh(0); run(10); frame(1); NEAR(SPEED, SKATE, 0); EQ(s_air_dash.spent, 0);
    fresh(2); frame(1); frame(1); NEAR(SPEED, SKATE, 0); EQ(s_air_dash.spent, 0);
    /* straight on: boost speed at once, fading to what they had */
    fresh(2); run(10); frame(1); NEAR(SPEED, TOP, 0.001); NEAR(turned(), 0, 0); run(10); NEAR(SPEED, (TOP + SKATE) / 2, 0.001);
    run(10); NEAR(SPEED, SKATE, 0.001); run(20); NEAR(SPEED, SKATE, 0.001);
    /* once a jump */
    frame(1); NEAR(SPEED, SKATE, 0.001); run(1); frame(1); NEAR(SPEED, SKATE, 0.001);
    /* back after a landing, a rail, or a new jump no frame was seen before */
    *U(WHO + 0xE50) = 1; run(1); leap(); run(5); frame(1); NEAR(SPEED, TOP, 0.001);
    *U(WHO + 0xE50) = 3; run(1); leap(); run(5); SPEED = SKATE; frame(1); NEAR(SPEED, TOP, 0.001);
    run(8); leap(); run(5); SPEED = SKATE; frame(1); NEAR(SPEED, TOP, 0.001);
    /* the way the stick is held, whatever that is; the sharper, the slower after */
    fresh(2); run(10); stick(90, 1); frame(1); NEAR(turned(), 90, 0.5); run(30); NEAR(SPEED, SKATE * 0.75, 0.01);
    fresh(2); run(10); stick(180, 1); frame(1); NEAR(fabs(turned()), 180, 0.1); NEAR(SPEED, TOP, 0.02); stick(180, 1); run(30); NEAR(SPEED, SKATE * 0.75, 0.02);
    fresh(2); run(10); stick(90, 0.3f); frame(1); NEAR(turned(), 0, 0);
    /* skating backwards: on the way they are going, or the way held */
    fresh(2); SPEED = -SKATE; run(10); frame(1); NEAR(fabs(turned()), 180, 0.1); NEAR(SPEED, TOP, 0.001);
    /* from a standing jump; and never slower than they were */
    fresh(2); SPEED = 0; run(10); frame(1); NEAR(SPEED, TOP, 0.001); run(30); NEAR(SPEED, SKATE * 0.75, 0.001);
    fresh(2); SPEED = 4; run(10); frame(1); NEAR(SPEED, 4, 0.001); run(30); NEAR(SPEED, 4, 0.001);
    /* a fall starts over, a rise is left alone */
    fresh(2); run(10); frame(1); NEAR(RISE, 1, 0);
    fresh(2); run(50); checks++; if (RISE > 0.3f) fails++; RISE = -0.8f; frame(1); NEAR(RISE, 0, 0); run(1); NEAR(RISE, -0.043, 0.0001);
    /* a wall on the way ends the push at the speed the game made of it */
    fresh(2); run(10); frame(1); run(3); wall = 1; run(1); { float v = SPEED; checks++; if (v > 1) fails++; run(15); NEAR(SPEED, v, 0); }
    /* pulled back during it: the game's own brake still counts */
    fresh(2); run(10); frame(1); stick(180, 1); run(20); NEAR(SPEED, SKATE - 20 * 0.0154, 0.01);

    /* versus, a recorded run, a computer's skater, a boost at its target, a hit */
    fresh(2); *U(MGR + 0x98 + 4 * 0xD) = DRV2; *U(DRV2) = DRV_CLASS; *U(DRV2 + 0x8AC) = 1; stick(120, 1); run(59); frame(1); NEAR(turned(), 30, 0.2); NEAR(SPEED, SKATE, 0);
    for (k = 2; k < 5; k += 2) { fresh(2); *U(DRV + 0x8B4) = k; stick(120, 1); run(59); frame(1); NEAR(turned(), 30, 0.2); NEAR(SPEED, SKATE, 0); }
    fresh(2); *U(WHO + 0xE60) = 50; *I(WHO + 0xE64) = 7; stick(120, 1); run(59); frame(1); NEAR(turned(), 30, 0.2); NEAR(SPEED, SKATE, 0);
    fresh(2); *I(WHO + 0x1174) = 5; run(10); frame(1); NEAR(SPEED, SKATE, 0);
    /* a boost with no target: both work */
    fresh(2); *U(WHO + 0xE60) = 50; run(10); frame(1); NEAR(SPEED, TOP, 0.001);

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
