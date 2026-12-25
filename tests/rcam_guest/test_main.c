/* Run with: python tests/rcam_guest/run.py */
#include "../../port/recomp_manual.c"

#define CAM 0x100000u
#define WHO 0x110000u
#define DRV 0x120000u
#define DEG 57.29578f

ptrdiff_t g_xbox_mem_offset;
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
static uint8_t *M;
static int fails, checks, asked_behind;
static short raw_x, raw_y;
static int speed = 100;
extern int stays, closer, mode_pref, drag_flags;     /* prefs.c */
extern float drag_yaw;
int encore_stick_raw_right(short *x, short *y) { *x = raw_x; *y = raw_y; return 1; }
int encore_stick_cam_speed(void) { return speed; }
int encore_stick_cam_invert_x(void) { return 0; }
int encore_stick_cam_invert_y(void) { return 0; }
uint32_t nv2a_gl_flips(void) { return 0; }
const char *encore_env_get(const char *k) { return getenv(k); }

static float *F(uint32_t a) { return (float *)(M + a); }
static uint32_t *U(uint32_t a) { return (uint32_t *)(M + a); }
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

/* ---- the game's side, as little of it as the camera needs ---- */
static void approach(float *v, const float *to) { for (int k = 0; k < 3; k++) v[k] += (to[k] - v[k]) * 0.2f; }
void sub_000A6100_gen(void)
{
    float *kept = F(CAM + 0x1E4), *look = F(CAM + 0x1F0), *at = F(WHO + 0xCA4), eye[3], tgt[3], face = *F(WHO + 0x800);
    const uint32_t mode = *U(CAM + 0x208);
    float a = atan2f(kept[0] - at[0], kept[2] - at[2]), dx = kept[0] - at[0], dz = kept[2] - at[2], d = sqrtf(dx * dx + dz * dz);
    if (*U(WHO + 0xE5C)) {      /* straight behind */
        *U(WHO + 0xE5C) = 0; asked_behind++;
        kept[0] = at[0] - sinf(face) * 38; kept[1] = at[1] + 18; kept[2] = at[2] - cosf(face) * 38;
        memcpy(look, at, 12); look[1] += 14;
        a = atan2f(kept[0] - at[0], kept[2] - at[2]); d = 38;
    }
    if (mode == 5) {            /* 1.5 degrees a frame towards behind */
        float off = rcam_wrap(face + 3.14159265f - a), step = 1.5f / DEG;
        a += off > step ? step : off < -step ? -step : off;
    }
    if (d > 38) d = 38;
    if (d < 33) d = 33;
    eye[0] = at[0] + sinf(a) * d; eye[1] = at[1] + 18; eye[2] = at[2] + cosf(a) * d;
    tgt[0] = eye[0] - sinf(a) * 38; tgt[1] = at[1] + 14; tgt[2] = eye[2] - cosf(a) * 38;
    approach(look, tgt); approach(kept, eye);
    memcpy(F(CAM + 0x20C), kept, 12); memcpy(F(CAM + 0x218), look, 12);
}
/* The game's line test: open, or met at half its length. */
static int wall;
static uint32_t line_a, line_b;
void sub_00018260(void) { line_a = *U(g_esp + 8); line_b = *U(g_esp + 12); g_eax = wall; }
void sub_000194B0(void)
{
    *U(*U(g_esp + 8)) = 0x130000u;
    for (int k = 0; k < 3; k++) F(0x130000u + CAM_WALL_POINT_1)[k] = (F(line_a)[k] + F(line_b)[k]) / 2;
    g_eax = 0;
}
void sub_000A28B0_gen(void)
{
    const uint32_t mode = *U(CAM + 0x208);
    if (mode == 3 || mode == 4 || mode == 5) { g_ecx = CAM; sub_000A6100(); }
    else {                      /* placed afresh each frame, straight behind */
        float *at = F(WHO + 0xCA4), face = *F(WHO + 0x800);
        F(CAM + 0x20C)[0] = at[0] - sinf(face) * 38; F(CAM + 0x20C)[1] = at[1] + 18; F(CAM + 0x20C)[2] = at[2] - cosf(face) * 38;
        memcpy(F(CAM + 0x218), at, 12); F(CAM + 0x218)[1] += 14;
        memcpy(F(CAM + 0x1E4), F(CAM + 0x20C), 12); memcpy(F(CAM + 0x1F0), F(CAM + 0x218), 12);
    }
    memcpy(M + CAM + 0x44, M + CAM + 0x20C, 12);
    memcpy(M + CAM + 0x5C, M + CAM + 0x218, 12);
    *(int32_t *)(M + CAM + 0x228) = (int16_t)lrintf(rcam_heading(F(CAM + 0x44), F(CAM + 0x5C)) * 65536.0f / 6.28318531f);
}
/* One game frame: the skater moves by v the way they face. */
static float s_stick_up;
static void frame(float v)
{
    XBOX_INPUT_STATE st;
    float face = *F(WHO + 0x800);
    memset(&st, 0, sizeof st);
    st.Gamepad.sThumbLY = (short)(s_stick_up * 32767);
    rcam_note_pad(&st);
    s_rcam_frames++;
    rcam_restore(M, CAM);
    F(WHO + 0xCA4)[0] += sinf(face) * v; F(WHO + 0xCA4)[2] += cosf(face) * v;
    g_ecx = CAM;
    sub_000A28B0();
}
static void run(int n, float v) { while (n--) frame(v); }
static float view(void) { return rcam_heading(F(CAM + 0x44), F(CAM + 0x5C)) * DEG; }
static float steer(void) { return *(int32_t *)(M + CAM + 0x228) * 360.0f / 65536.0f; }
static float off(float a, float b) { return fabsf(rcam_wrap((a - b) / DEG)) * DEG; }
static float dist(void) { float *e = F(CAM + 0x44), *t = F(WHO + 0xCA4); return hypotf(e[0] - t[0], e[2] - t[2]); }
static float height(void) { return F(CAM + 0x44)[1] - F(WHO + 0xCA4)[1]; }
static void start(int stay, int how)
{
    memset(M + CAM, 0, 0x1000); memset(M + WHO, 0, 0x2000); memset(M + DRV, 0, 0x1000);
    memset(&s_rcam, 0, sizeof s_rcam); memset(&s_rw_hold, 0, sizeof s_rw_hold);
    *U(DRV) = DRV_CLASS;
    *U(WHO + CHR_DRIVER) = DRV; *U(CAM + 0x24) = WHO; *U(CAM + 0x208) = 3; *U(WHO + 0xE5C) = 1;
    stays = stay; mode_pref = how; closer = 0; speed = 100; raw_x = raw_y = 0; s_stick_up = 0; wall = 0;
    run(3, 0);
}
static void push(float x, int n, float v) { raw_x = (short)(x * 32767); run(n, v); raw_x = 0; }

int main(void)
{
    float a, b, h0, d0;
    M = calloc(1, 0x4000000);
    g_xbox_mem_offset = (ptrdiff_t)M;
    g_esp = 0x3000000;

    /* A push turns the view right, and the skater's heading with it. */
    start(0, 1);
    CHECK(off(view(), 0) < 0.5f);
    push(1, 30, 0); run(30, 0);
    a = view();
    CHECK(a > 65 && a < 85 && off(steer(), a) < 0.5f);
    /* BACK AS YOU SKATE: it waits while they stand, and goes as they move. */
    run(300, 0);
    CHECK(off(view(), a) < 1);
    run(20, 0.8f); b = view();
    CHECK(b < a - 5 && b > 10);
    run(200, 0.8f);
    CHECK(off(view(), 0) < 3);

    /* CAMERA SPEED scales the turn at a full push too. */
    start(0, 1); speed = 50; push(1, 30, 0); run(30, 0); b = view();
    CHECK(fabsf(b - a / 2) < 2);
    start(0, 1); speed = 200; push(1, 15, 0); run(30, 0);
    CHECK(fabsf(view() - a) < 2);

    /* STAYS PUT: the direction is kept while they skate off to the side,
     * until L. */
    start(1, 1);
    run(60, 0.8f);
    CHECK(off(view(), 0) < 1);              /* nothing held before the first turn */
    push(1, 30, 0.8f); a = view(); run(300, 0.8f);
    CHECK(off(view(), a) < 5);
    run(1, 0); b = view(); run(100, 0);
    CHECK(off(view(), b) < 4);
    *F(WHO + 0x800) = -1.2f; run(200, 0.8f);
    CHECK(off(view(), a) < 5);
    /* Onto a rail, where the game turns the camera behind, and off it into
     * the air: still held, with no jump on the way. */
    *U(CAM + 0x208) = 5; a = view(); frame(0.8f); CHECK(off(view(), a) < 3); run(120, 0.8f); CHECK(off(view(), a) < 6);
    *U(CAM + 0x208) = 6; frame(0.8f); CHECK(off(view(), a) < 6); run(60, 0.8f); CHECK(off(view(), a) < 6);
    *U(CAM + 0x208) = 3; frame(0.8f); CHECK(off(view(), a) < 8); run(60, 0.8f); CHECK(off(view(), a) < 6);
    /* An enemy locked on to: the game points the camera, and the hold ends. */
    *U(CAM + 0x208) = 9; run(2, 0); CHECK(!s_rcam.stay.set && off(view(), -1.2f * DEG) < 1);

    /* The swipe turns by its own angle, once; the double tap puts the view
     * behind, as L does. */
    start(1, 1);
    drag_yaw = 0.5f; drag_flags = 1; run(30, 0);
    CHECK(off(view(), 0.5f * DEG) < 1.5f);
    asked_behind = 0; drag_flags = 2; run(2, 0);
    CHECK(asked_behind == 1 && off(view(), 0) < 1 && !s_rcam.stay.set);
    run(60, 0); CHECK(asked_behind == 1);

    /* On a rail a turn holds against the game's own pull while the stick is
     * over, then goes slowly back behind. */
    start(0, 1); *U(CAM + 0x208) = 5; run(5, 0.8f);
    push(1, 30, 0.8f); a = view(); CHECK(a > 50);
    run(60, 0.8f); b = view(); CHECK(b < a - 8 && b > 3);
    run(600, 0.8f); CHECK(off(view(), 0) < 3);

    /* In a half pipe the picture is turned, by the same amount, and landing
     * carries it over. */
    start(0, 1); *U(CAM + 0x208) = 6; run(3, 0);
    push(1, 30, 0); a = view(); CHECK(a > 65 && a < 85 && off(steer(), a) < 0.5f);
    run(60, 0); CHECK(off(view(), a) < 0.5f);
    *U(CAM + 0x208) = 3; frame(0); b = view(); run(40, 0); CHECK(off(view(), a) < 3);
    CHECK(s_rcam.yaw == 0);
    /* The graffiti camera: a turn goes back by itself. */
    start(0, 1); *U(CAM + 0x208) = 13; run(3, 0);
    push(1, 30, 0); CHECK(view() > 50); run(120, 0); CHECK(off(view(), 0) < 1);

    /* LOOK ONLY: up on the left stick keeps its course while the view
     * turns, and steers by the view again once that is back. */
    start(0, 2); s_stick_up = 1; run(5, 0.8f);
    push(1, 20, 0.8f); CHECK(view() > 25 && off(steer(), 0) < 2);
    run(300, 0.8f); CHECK(off(view(), 0) < 3 && !s_rw_hold.holding);
    /* At rest it steers by the view with the next push. */
    start(0, 2); push(1, 30, 0); run(10, 0); CHECK(off(steer(), view()) < 0.5f);

    /* Off: the game's own camera, bit for bit. */
    start(0, 0); raw_x = 32767; drag_yaw = 1; drag_flags = 1; run(30, 0); raw_x = 0;
    CHECK(off(view(), 0) < 0.5f && !s_rcam.applied && memcmp(F(CAM + 0x44), F(CAM + 0x20C), 12) == 0);

    /* CLOSE: nearer and lower, eased in, the same direction, on rails too
     * and with the camera's turn off; and the game's own eye left alone. */
    start(0, 1); run(60, 0.8f); d0 = dist(); h0 = height();
    closer = 1; frame(0.8f); CHECK(dist() > d0 * 0.95f);
    run(90, 0.8f);
    CHECK(fabsf(dist() / d0 - 0.78f) < 0.03f && fabsf(height() / h0 - 0.8f) < 0.03f && off(view(), 0) < 1);
    CHECK(fabsf(hypotf(F(CAM + 0x1E4)[0] - F(WHO + 0xCA4)[0], F(CAM + 0x1E4)[2] - F(WHO + 0xCA4)[2]) - d0) < 1);
    *U(CAM + 0x208) = 5; run(30, 0.8f); CHECK(fabsf(dist() / d0 - 0.78f) < 0.04f);
    *U(CAM + 0x208) = 6; a = dist(); frame(0.8f); CHECK(dist() < a * 1.12f); run(90, 0); CHECK(fabsf(dist() - 38) < 0.5f);
    start(0, 0); closer = 1; run(90, 0); CHECK(dist() < 32);
    *U(CAM + 0x208) = 12; frame(0); CHECK(fabsf(dist() - 38) < 0.1f);

    /* The tilt: stays at rest, trails off with the turn. */
    start(0, 1); raw_y = 32767; run(20, 0); raw_y = 0; h0 = height(); CHECK(h0 < 14); run(60, 0); CHECK(fabsf(height() - h0) < 0.5f);
    run(200, 0.8f); CHECK(fabsf(height() - 18) < 0.5f);

    /* A tilt that meets a wall comes in front of it. */
    start(0, 1); wall = 1; raw_y = 32767; run(20, 0); raw_y = 0;
    CHECK(fabsf(dist() - (38 / 2 - 0.5f)) < 1.5f);

    /* Another player's camera is left alone. */
    start(0, 1); *U(DRV + DRV_PAD) = 1; push(1, 30, 0); CHECK(off(view(), 0) < 0.5f);

    printf("rcam_guest: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
