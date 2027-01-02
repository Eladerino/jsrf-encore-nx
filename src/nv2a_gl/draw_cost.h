/*
 * What a frame's drawing costs, and the two ways of sending a small draw
 * compared (RECOMP_GL_SMALL_RING=ab; nv2a_gfx_gl.c does the sending).
 *
 * A frame's rate says nothing about why it is slow: the processor can be busy
 * handing the draws over, or the graphics chip busy drawing them. So for each
 * frame shown this keeps how long it was after the one before, the time the
 * render thread spent in the title's draws, the part of it that went on
 * sending small draws their vertices, the time in the swap, and -- where the
 * driver can say -- the graphics chip's own time. Frames are kept apart by how
 * many draws they have, since 99th Street's widest view has three times the
 * draws of anywhere else and an average over both describes neither, and by
 * which way was in use.
 *
 * Nothing here calls OpenGL: the caller passes times in, so the sums can be
 * tested on their own (tests/small_ring).
 */
#ifndef NV2A_DRAW_COST_H
#define NV2A_DRAW_COST_H

#include <stdio.h>
#include <string.h>

enum { DC_OLD = 0, DC_RING = 1, DC_WAYS = 2, DC_BINS = 4 };
#define DC_TURN    120          /* frames of each way in turn */
#define DC_SETTLE  6            /* not counted after a change: the frames in
                                 * flight were made the other way */
#define DC_SLOWEST 250.0        /* ms: a longer gap is a load or a pause, or a
                                 * fault: left out of the sums and counted */

typedef struct {
    unsigned long n, n_gpu, slow;
    double apart, draws, small, sent, drawing, swap, gpu;   /* sums, ms */
} DcSum;

typedef struct {
    DcSum    sum[DC_BINS][DC_WAYS];
    unsigned turn;              /* frames since the last change of way */
    int      way;
} DcAccount;

/* One frame. */
typedef struct {
    double   apart, sent, drawing, swap;                    /* ms */
    unsigned draws, small;
} DcFrame;

static inline int dc_bin(unsigned draws)
{
    return draws < 300 ? 0 : draws < 600 ? 1 : draws < 900 ? 2 : 3;
}

/* The way the next frame goes: `mode` 0 the old one, 1 the ring, 2 each in
 * turn. Called once a frame. */
static inline int dc_next(DcAccount *a, int mode)
{
    int was = a->way;
    if (mode != 2) a->way = mode ? DC_RING : DC_OLD;
    else if (a->turn + 1 >= DC_TURN) a->way = !a->way;
    a->turn = a->way != was ? 0 : a->turn + 1;
    return a->way;
}

/* Count the frame that just ended. Returns where it went, for the graphics
 * chip's time to follow it there when it comes (dc_gpu), or -1. */
static inline int dc_frame(DcAccount *a, const DcFrame *f)
{
    int b = dc_bin(f->draws);
    DcSum *s;
    if (a->turn < DC_SETTLE || f->apart <= 0.0) return -1;
    s = &a->sum[b][a->way];
    if (f->apart > DC_SLOWEST) { s->slow++; return -1; }
    s->n++;
    s->apart += f->apart; s->draws += f->draws; s->small += f->small;
    s->sent += f->sent; s->drawing += f->drawing; s->swap += f->swap;
    return b * DC_WAYS + a->way;
}

static inline void dc_gpu(DcAccount *a, int where, double ms)
{
    DcSum *s;
    if (where < 0 || where >= DC_BINS * DC_WAYS) return;
    s = &a->sum[where / DC_WAYS][where % DC_WAYS];
    s->n_gpu++; s->gpu += ms;
}

static inline void dc_report(const DcAccount *a, FILE *out)
{
    static const char *const bin[DC_BINS] = { "under 300", "300 to 599", "600 to 899", "900 and more" };
    static const char *const way[DC_WAYS] = { "one at a time", "ring" };
    int b, w;
    for (b = 0; b < DC_BINS; b++)
        for (w = 0; w < DC_WAYS; w++) {
            const DcSum *s = &a->sum[b][w];
            double n = (double)s->n;
            char gpu[48] = "graphics chip not known";
            if (s->slow > 3)            /* a load is one or two, a fault goes on */
                fprintf(out, "[DRAWCOST] %s draws, %s: %lu frames took over %.0f ms each, left out of the sums\n",
                        bin[b], way[w], s->slow, DC_SLOWEST);
            if (s->n < 30) continue;
            if (s->n_gpu) snprintf(gpu, sizeof gpu, "graphics chip %.1f ms", s->gpu / (double)s->n_gpu);
            fprintf(out, "[DRAWCOST] %s draws, %s: %lu frames, %.1f ms apart, %.0f draws (%.0f small) | "
                    "drawing %.1f ms (%.2f of it sending the small ones), swap %.1f ms, %s\n",
                    bin[b], way[w], s->n, s->apart / n, s->draws / n, s->small / n,
                    s->drawing / n, s->sent / n, s->swap / n, gpu);
        }
}

#endif
