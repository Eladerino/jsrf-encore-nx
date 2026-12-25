/* Run with: python tests/camera_walls/guest.py
 *
 * The camera walls against a stand-in for the game's memory:
 * port/camera_walls_guest.h and port/camera_walls.c as they are, over 64 MB
 * laid out where the game has its camera, its collision world and that
 * world's hit tables, with made-up walls. The two game functions are
 * written the way generated code is: arguments off the guest stack, every
 * scratch register overwritten, and no check for a table's end.
 */
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(JSRF_GUEST_REGS_IN_CPU)
uint32_t g_eax, g_ecx, g_edx, g_ebx, g_esi, g_edi, g_esp;
int g_fp_top;
#endif
uint32_t g_ebp;
ptrdiff_t g_xbox_mem_offset;

#define RAM (64u << 20)
static int xbox_guest_span(uint32_t va, uint32_t n) { return va >= 0x10000u && (uint64_t)va + n <= RAM; }

/* As recomp_manual.c has it. */
static uint32_t guest_call_cdecl(void (*fn)(void), uint32_t ra, int nargs, const uint32_t *args)
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    uint32_t sv[8], ret;
    int top = g_fp_top, i;
    sv[0] = g_eax; sv[1] = g_ecx; sv[2] = g_edx; sv[3] = g_ebx;
    sv[4] = g_esp; sv[5] = g_ebp; sv[6] = g_esi; sv[7] = g_edi;
    for (i = nargs - 1; i >= 0; i--) { g_esp -= 4; *(uint32_t *)(m + g_esp) = args[i]; }
    g_esp -= 4; *(uint32_t *)(m + g_esp) = ra;
    fn();
    ret = g_eax;
    g_eax = sv[0]; g_ecx = sv[1]; g_edx = sv[2]; g_ebx = sv[3];
    g_esp = sv[4]; g_ebp = sv[5]; g_esi = sv[6]; g_edi = sv[7];
    g_fp_top = top;
    return ret;
}

#include "camera_walls.h"
#include "camera_walls_guest.h"

#define CAM     0x00800000u
#define STACK   0x00700000u
#define TABLE   0x00900000u     /* the stage's hits, 0x58 bytes each */
#define HIT     0x58u
#define GUARD   0x5AFE5AFEu

static double s_wall[8][4];     /* the side of a plane where n.p < c is solid */
static int s_walls;
static unsigned s_most_hits;    /* the furthest the table was filled */
#define U32(va) (*(uint32_t *)((uint8_t *)g_xbox_mem_offset + (va)))
#define F32(va) (*(float *)((uint8_t *)g_xbox_mem_offset + (va)))
#define FAIL(...) do { fprintf(stderr, "FAIL line %d: ", __LINE__); fprintf(stderr, __VA_ARGS__); \
                       fprintf(stderr, "\n"); exit(1); } while (0)

void sub_00018260(void)
{
    const uint32_t sp = g_esp, world = g_ecx, a = U32(sp + 8), b = U32(sp + 12), rec = U32(sp + 16);
    const uint32_t surfaces = U32(sp + 4), mask = U32(sp + 20), any = U32(sp + 24);
    int i, k, met = 0;
    if (world != CAM_WORLD || surfaces != CAM + CAM_WALL_ARG || mask != CAM_WALL_MASK || any != CAM_WALL_ANY)
        FAIL("the line test was asked with %08X %08X %08X %08X", world, surfaces, mask, any);
    U32(rec) = U32(rec + 4) = U32(rec + 8) = U32(rec + 12) = 0;
    for (i = 0; i < s_walls; i++) {
        double ga = -s_wall[i][3], gb = ga, t;
        uint32_t n = U32(world + WORLD_STAGE_HITS), h = TABLE + n * HIT;
        for (k = 0; k < 3; k++) { ga += s_wall[i][k] * F32(a + 4 * k); gb += s_wall[i][k] * F32(b + 4 * k); }
        if (!(ga >= 0 && gb < 0)) continue;     /* from the front only, as the game's */
        t = ga / (ga - gb);
        for (k = 0; k < 3; k++) F32(h + CAM_WALL_POINT_1 + 4 * k) = (float)(F32(a + 4 * k) + t * (F32(b + 4 * k) - F32(a + 4 * k)));
        F32(h + 0x38) = (float)t;
        if (!met) U32(rec) = h;
        U32(rec + 4)++;
        U32(world + WORLD_STAGE_HITS) = n + 1;
        if (n + 1 > s_most_hits) s_most_hits = n + 1;
        met = 1;
    }
    g_ecx = 0xCCCCCCCCu; g_edx = 0xDDDDDDDDu; g_ebx = 0xBBBBBBBBu; g_esi = 0x51515151u; g_edi = 0xD1D1D1D1u;
    g_eax = (uint32_t)met;
    g_esp = sp + 4 + 24;
}

void sub_000194B0(void)
{
    const uint32_t sp = g_esp, rec = U32(sp + 4), out = U32(sp + 8), n = U32(rec + 4);
    uint32_t i, best = U32(rec);
    for (i = 0; i < n; i++)
        if (F32(U32(rec) + i * HIT + 0x38) < F32(best + 0x38)) best = U32(rec) + i * HIT;
    U32(out) = best;
    g_ecx = 0xCCCCCCCCu; g_edx = 0xDDDDDDDDu; g_ebx = 0xBBBBBBBBu; g_esi = 0x51515151u; g_edi = 0xD1D1D1D1u;
    g_eax = 0;                  /* from the stage's list */
    g_esp = sp + 4 + 8;
}

static void wall(double x, double y, double z, double c)
{
    double *w = s_wall[s_walls++];
    w[0] = x; w[1] = y; w[2] = z; w[3] = c;
}

/* The skating camera behind a player at the origin: 14 up, 36 back. */
static const float s_eye[3] = { 0, 18, -36 }, s_tgt[3] = { 0, 14, 0 };
static void publish(const float eye[3])
{
    int k;
    double d2 = 0;
    for (k = 0; k < 3; k++) {
        F32(CAM + CAM_PUB_EYE + 4 * k) = eye[k];
        F32(CAM + CAM_PUB_TARGET + 4 * k) = s_tgt[k];
        d2 += (eye[k] - s_tgt[k]) * (eye[k] - s_tgt[k]);
    }
    F32(CAM + CAM_PUB_DISTANCE) = (float)sqrt(d2);
}
static double solid_by(const float p[3])      /* how far inside a wall, or below 0 */
{
    double worst = -1e9;
    int i;
    for (i = 0; i < s_walls; i++)
        worst = fmax(worst, s_wall[i][3] - s_wall[i][0] * p[0] - s_wall[i][1] * p[1] - s_wall[i][2] * p[2]);
    return worst;
}

int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    const double ahead = 1.0, hw = 1.023, hh = 0.575;     /* 75 degrees at 4:3, widened to 16:9 */
    struct camwall w = CAMWALL_START;
    struct camwall_did did;
    uint8_t *ram = calloc(1, RAM), *m = ram;
    float eye[3], drawn[3];
    const float *pub;
    unsigned lines;
    int i, k;
    if (!ram) return 2;
    g_xbox_mem_offset = (ptrdiff_t)ram;
    pub = (const float *)(m + CAM + CAM_PUB_EYE);
    g_esp = STACK; g_eax = 1; g_ecx = 2; g_edx = 3; g_ebx = 4; g_esi = 5; g_edi = 6; g_fp_top = 7;
    U32(TABLE + WORLD_HITS_MAX * HIT) = GUARD;

    if (!strcmp(c, "frame")) {
        /* A wall along the view, 0.9 to its right: seen, moved across from,
         * and the game's own eye back after. */
        wall(-1, 0, 0, -0.9);
        publish(s_eye);
        U32(CAM_WORLD + WORLD_STAGE_HITS) = 12;
        U32(CAM_WORLD + WORLD_OBJECT_HITS) = 3;
        lines = camwall_put_on(m, CAM, &w, 0, ahead, hw, hh, &did);
        if (g_esp != STACK || g_eax != 1 || g_ecx != 2 || g_edx != 3 || g_ebx != 4 || g_esi != 5
         || g_edi != 6 || g_fp_top != 7) FAIL("the guest's registers were not put back");
        if (did.by != CAMWALL_ACROSS || !(pub[0] < 0)) FAIL("by %d, eye x %.3f", did.by, pub[0]);
        if (U32(CAM_WORLD + WORLD_STAGE_HITS) != 12 || U32(CAM_WORLD + WORLD_OBJECT_HITS) != 3)
            FAIL("the hit tables were left at %u and %u", U32(CAM_WORLD + WORLD_STAGE_HITS),
                 U32(CAM_WORLD + WORLD_OBJECT_HITS));
        camwall_take_off(m, CAM);
        if (memcmp(pub, s_eye, sizeof s_eye)) FAIL("the game's eye did not come back");
        fprintf(stderr, "frame: %u lines, %.2f across\n", lines, did.across);
    } else if (!strcmp(c, "turned")) {
        /* The right stick has turned the eye through a wall 20 behind the
         * player: in to it, the skater's fade told, and both back after. */
        float far_;
        wall(0, 0, 1, -20);
        publish(s_eye);
        far_ = F32(CAM + CAM_PUB_DISTANCE);
        camwall_put_on(m, CAM, &w, 1, ahead, hw, hh, &did);
        if (solid_by(pub) > 1e-3) FAIL("the eye is %.3f inside the wall", solid_by(pub));
        if (!(F32(CAM + CAM_PUB_DISTANCE) < 21)) FAIL("distance %.2f", F32(CAM + CAM_PUB_DISTANCE));
        camwall_take_off(m, CAM);
        if (memcmp(pub, s_eye, sizeof s_eye) || F32(CAM + CAM_PUB_DISTANCE) != far_)
            FAIL("the game's eye or distance did not come back");
        /* An eye something else has since moved is left alone. */
        camwall_put_on(m, CAM, &w, 1, ahead, hw, hh, &did);
        F32(CAM + CAM_PUB_EYE) = 5;
        memcpy(drawn, pub, sizeof drawn);
        camwall_take_off(m, CAM);
        if (memcmp(pub, drawn, sizeof drawn)) FAIL("an eye moved by something else was overwritten");
    } else if (!strcmp(c, "open")) {
        /* Nothing near: five lines, and not a byte of the camera changed. */
        static uint8_t before[0x240];
        publish(s_eye);
        memcpy(before, m + CAM, sizeof before);
        lines = camwall_put_on(m, CAM, &w, 0, ahead, hw, hh, &did);
        if (lines != 5) FAIL("%u lines", lines);
        if (memcmp(before, m + CAM, sizeof before)) FAIL("the camera changed with nothing near");
    } else if (!strcmp(c, "full")) {
        /* A table the game has nearly filled: nothing is asked. */
        wall(-1, 0, 0, -0.9);
        publish(s_eye);
        U32(CAM_WORLD + WORLD_STAGE_HITS) = WORLD_HITS_MAX - 5;
        camwall_put_on(m, CAM, &w, 0, ahead, hw, hh, &did);
        if (s_most_hits) FAIL("a line was asked with %u hits kept", WORLD_HITS_MAX - 5);
        if (memcmp(pub, s_eye, sizeof s_eye)) FAIL("the eye moved with nothing asked");
    } else if (!strcmp(c, "rooms")) {
        /* 60000 frames skating through made-up rooms, turned and not. */
        unsigned most = 0;
        double total = 0;
        srand(1);
        for (i = 0; i < 60000; i++) {
            double a = (rand() % 6283) / 1000.0, tilt = (rand() % 100) / 100.0 - 0.3;
            if (i % 40 == 0) {
                s_walls = 0;
                wall(0, 1, 0, 0);
                for (k = rand() % 5; k > 0; k--) {
                    double b = (rand() % 6283) / 1000.0;
                    wall(cos(b), 0, sin(b), -(1 + rand() % 40));
                }
                eye[0] = (float)(36 * sin(a)); eye[1] = (float)(14 + 20 * tilt); eye[2] = (float)(36 * cos(a));
            }
            eye[0] += 0.05f;
            publish(eye);
            U32(CAM_WORLD + WORLD_STAGE_HITS) = (uint32_t)(rand() % 500);
            lines = camwall_put_on(m, CAM, &w, i & 1024 ? 1 : 0, ahead, hw, hh, &did);
            if (lines > most) most = lines;
            total += lines;
            for (k = 0; k < 3; k++) if (!(fabs(pub[k]) < 200)) FAIL("frame %d: eye %f", i, pub[k]);
            if (g_esp != STACK) FAIL("frame %d: the guest stack moved", i);
            camwall_take_off(m, CAM);
            if (memcmp(pub, eye, sizeof eye)) FAIL("frame %d: the game's eye did not come back", i);
        }
        if (U32(TABLE + WORLD_HITS_MAX * HIT) != GUARD || s_most_hits > WORLD_HITS_MAX)
            FAIL("the hit table overran: %u", s_most_hits);
        if (most > CAMWALL_LINES_MOST) FAIL("%u lines in a frame", most);
        fprintf(stderr, "rooms: %u lines at most in a frame, %.1f on average\n", most, total / i);
    } else {
        fprintf(stderr, "no case %s\n", c);
        return 2;
    }
    printf("ok %s\n", c);
    free(ram);
    return 0;
}
