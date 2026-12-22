/* The camera walls' side of the game's memory: its line test, and the eye
 * put on a published camera and taken off again. Included by
 * recomp_manual.c, and by tests/camera_walls/guest_main.c with stand-ins
 * for the game's two functions. The includer has the guest registers,
 * g_xbox_mem_offset, xbox_guest_span and guest_call_cdecl.
 *
 * Every file this runs through must be compiled with the pinned guest
 * registers where the build pins them (recomp_guest_regs.h; the list is in
 * port/CMakeLists.txt). camera_walls.c is one of those files although it
 * names no guest register: it calls the line test below, which does. Built
 * without them it kept its own pointers in w19-w25, the line test wrote the
 * game's registers over them, and the next view_corner read through what
 * was left. That was the RECOMP_CAM_WALLS=1 crash of Nov 11. */
#ifndef JSRF_CAMERA_WALLS_GUEST_H
#define JSRF_CAMERA_WALLS_GUEST_H

#define CAM_WALL_ARG       0x0BCu      /* what the wall test takes first: the surfaces near the camera */
#define CAM_WORLD          0x0022FCE8u /* the collision world, the wall test's this */
#define CAM_WALL_MASK      0x33B7u     /* what the wall test stops at */
#define CAM_WALL_ANY       0xFFFFFFFFu /* its last argument, as sub_000A5B60 passes it */
#define CAM_WALL_LINE_RET  0x000A602Au /* where sub_000A5B60's line test returns to */
#define CAM_WALL_NEAR_RET  0x000A604Cu /* where its nearest-hit call returns to */
#define CAM_WALL_LOCALS    0x50u       /* sub_000A5B60's locals: the test's scratch */
#define CAM_WALL_HITS      0x40u       /* the hit record in them */
#define CAM_WALL_POINT_1   0x2Cu       /* the point in a hit from the record's first list */
#define CAM_WALL_POINT_2   0x50u       /* and from its second */
#define CAM_WALL_ENDS      0x18u       /* a line's two ends, kept past those locals */

/* The world keeps every hit of a game frame in two tables of 600, one for
 * the stage and one for moving objects, and its line test adds to them with
 * no check for the end. The game asks a few lines a frame; a view kept out
 * of walls can ask dozens, so each of ours gives its entries back once read
 * and none is asked with a table nearly full. */
#define WORLD_STAGE_HITS   0x60u       /* how many the stage's holds */
#define WORLD_OBJECT_HITS  0x68u       /* and the objects' */
#define WORLD_HITS_MAX     600u        /* what each has room for (the world's constructor, 0x16040) */
#define WORLD_HITS_ROOM    100u        /* left free for one line's own hits */

extern void sub_00018260(void);
extern void sub_000194B0(void);

/* How much of the line from a to b is open, 0 to 1: up to the nearest hit. */
static double camwall_game_line(uint32_t cam, uint32_t scr, const double a[3], const double b[3])
{
    uint8_t *m = (uint8_t *)g_xbox_mem_offset;
    float *ends = (float *)(m + scr + CAM_WALL_LOCALS);
    uint32_t *stage = (uint32_t *)(m + CAM_WORLD + WORLD_STAGE_HITS);
    uint32_t *object = (uint32_t *)(m + CAM_WORLD + WORLD_OBJECT_HITS);
    const uint32_t had_stage = *stage, had_object = *object;
    uint32_t args[6], r, res;
    double len2 = 0, along = 0, open = 1.0;
    int k;
    if (had_stage > WORLD_HITS_MAX - WORLD_HITS_ROOM || had_object > WORLD_HITS_MAX - WORLD_HITS_ROOM)
        return 1.0;
    for (k = 0; k < 3; k++) { ends[k] = (float)a[k]; ends[3 + k] = (float)b[k]; }
    args[0] = cam + CAM_WALL_ARG; args[1] = scr + CAM_WALL_LOCALS;
    args[2] = scr + CAM_WALL_LOCALS + 3 * sizeof(float);
    args[3] = scr + CAM_WALL_HITS; args[4] = CAM_WALL_MASK; args[5] = CAM_WALL_ANY;
    g_ecx = CAM_WORLD;
    if (!guest_call_cdecl(sub_00018260, CAM_WALL_LINE_RET, 6, args)) return 1.0;
    *(uint32_t *)(m + scr) = 0;
    args[0] = scr + CAM_WALL_HITS; args[1] = scr;
    g_ecx = CAM_WORLD;
    r = guest_call_cdecl(sub_000194B0, CAM_WALL_NEAR_RET, 2, args);
    res = *(uint32_t *)(m + scr);
    if (xbox_guest_span(res, CAM_WALL_POINT_2 + 3 * sizeof(float))) {
        const float *hit = (const float *)(m + res + (r ? CAM_WALL_POINT_2 : CAM_WALL_POINT_1));
        for (k = 0; k < 3; k++) {
            len2 += (b[k] - a[k]) * (b[k] - a[k]);
            along += (hit[k] - a[k]) * (b[k] - a[k]);
        }
        if (len2 > 0) {
            along /= len2;
            open = along < 0 ? 0 : along > 1 ? 1 : along;
        }
    } else {
        static int once;
        if (res && !once++) fprintf(stderr, "[CAMWALL] wall test gave %08X; no wall test\n", res);
    }
    *stage = had_stage;
    *object = had_object;
    return open;
}

/* camwall_eye's line test: the scratch on the guest stack, for this camera. */
struct camwall_line_at { uint32_t cam, scr; unsigned lines; };
static double camwall_line(void *ctx, const double a[3], const double b[3])
{
    struct camwall_line_at *at = (struct camwall_line_at *)ctx;
    at->lines++;
    return camwall_game_line(at->cam, at->scr, a, b);
}

/* ---- the published eye ----------------------------------------------------
 * The eye the picture is drawn from (+0x44) is moved after the game has
 * published it, and put back before the camera next runs, so the game
 * always works from its own. */
#define CAM_PUB_EYE        0x044u      /* the eye the picture is drawn from */
#define CAM_PUB_TARGET     0x05Cu      /* what it looks at */
#define CAM_PUB_DISTANCE   0x230u      /* between them: the skater's own fade reads it (sub_00081860) */

static struct camwall_moved {
    uint32_t cam;
    int on;
    float game_eye[3], our_eye[3], game_distance, our_distance;
} s_camwall_moved[CAMWALL_CAMERAS];

/* The game's own eye back on camera cam, unless something else has moved it
 * since. */
static void camwall_take_off(uint8_t *m, uint32_t cam)
{
    int i;
    for (i = 0; i < CAMWALL_CAMERAS; i++) {
        struct camwall_moved *v = &s_camwall_moved[i];
        float *eye, *distance;
        if (!v->on || v->cam != cam) continue;
        v->on = 0;
        if (!xbox_guest_span(cam, 0x240u)) return;
        eye = (float *)(m + cam + CAM_PUB_EYE);
        distance = (float *)(m + cam + CAM_PUB_DISTANCE);
        if (!memcmp(eye, v->our_eye, sizeof v->our_eye)) memcpy(eye, v->game_eye, sizeof v->game_eye);
        if (*distance == v->our_distance) *distance = v->game_distance;
        return;
    }
}

/* Camera cam's published eye kept out of walls, w its state; eye_line as in
 * camwall_clear, and the view starting ahead of the eye, half_w by half_h
 * either side. How many lines it took; what it did in *did. */
static unsigned camwall_put_on(uint8_t *m, uint32_t cam, struct camwall *w, int eye_line,
                               double ahead, double half_w, double half_h, struct camwall_did *did)
{
    static unsigned next;
    float *eye = (float *)(m + cam + CAM_PUB_EYE), *distance = (float *)(m + cam + CAM_PUB_DISTANCE);
    const float *tgt = (const float *)(m + cam + CAM_PUB_TARGET);
    const uint32_t sv_eax = g_eax, sv_ecx = g_ecx, sv_edx = g_edx;
    struct camwall_line_at at;
    float out[3];
    int i, moved;
    g_esp -= CAM_WALL_LOCALS + CAM_WALL_ENDS;
    at.cam = cam; at.scr = g_esp; at.lines = 0;
    moved = camwall_eye(w, tgt, eye, eye_line, ahead, half_w, half_h, camwall_line, &at, out, did);
    g_esp += CAM_WALL_LOCALS + CAM_WALL_ENDS;
    g_eax = sv_eax; g_ecx = sv_ecx; g_edx = sv_edx;
    if (!moved) return at.lines;
    for (i = 0; i < CAMWALL_CAMERAS && s_camwall_moved[i].cam != cam; i++) {}
    if (i == CAMWALL_CAMERAS) i = next++ % CAMWALL_CAMERAS;
    {
        struct camwall_moved *v = &s_camwall_moved[i];
        double d2 = 0;
        int k;
        v->cam = cam;
        v->on = 1;
        memcpy(v->game_eye, eye, sizeof v->game_eye);
        v->game_distance = *distance;
        for (k = 0; k < 3; k++) d2 += ((double)out[k] - tgt[k]) * ((double)out[k] - tgt[k]);
        memcpy(eye, out, sizeof out);
        *distance = (float)sqrt(d2);
        memcpy(v->our_eye, out, sizeof out);
        v->our_distance = *distance;
    }
    return at.lines;
}

#endif
