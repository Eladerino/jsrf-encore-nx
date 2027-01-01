/* Two players one above the other (recomp_manual.c, "Split screen, stacked";
 * the SPLIT SCREEN LAYOUT row). The game only ever puts two side by side. What
 * that takes is here and pure, so tests/split_stack has it on a computer.
 *
 * Where the game keeps it: the parts of the screen are one table by the number
 * of players, copied to each player's camera every frame, and the projection
 * and what is culled follow the part's own shape. The HUD's places are more
 * tables, a row for each number of players. So two players' rows are swapped
 * for ones that fit, the rows for one, three and four left alone, and only if
 * each holds just what is expected. Tables, classes and fields as Jet2Decomp
 * (CC0) names them; the stacked values are Encore's own.
 *
 * A stacked part is 640 by 240. Its sprites are drawn as in a part of the four
 * (320 by 240), with the view twice as wide, so they keep that size and shape;
 * hence most of the rows are the four's own right-hand ones. */
#ifndef JSRF_SPLIT_STACK_H
#define JSRF_SPLIT_STACK_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#define STACK_VIEW_VA   0x264ED0u   /* the part being drawn: x, y, width, height */
#define STACK_DEV_VT    0x001E0F00u /* the graphics device's class, */
#define STACK_DEV_ANGLE 0x48u       /* its field of view, 0x10000 to a turn, */
#define STACK_DEV_PIXEL 0x60u       /* and a pixel's height over its width */
#define STACK_WORDS 16

typedef struct { uint32_t va; int n, whole; float side[STACK_WORDS], stack[STACK_WORDS]; } StackRow;
/* Player 1's words, then player 2's. */
static const StackRow k_stack_row[] = {
    { 0x215668u, 8, 1, { 0, 0, 320, 480,  320, 0, 640, 480 }, { 0, 0, 640, 240,  0, 240, 640, 480 } },   /* the parts; */
    { 0x2205B8u, 6, 0, { -271, 0, 0,  0, 0, 0 }, { 0, 0, 0,  0, 238, 0 } },                               /* the gauge, */
    { 0x2212B0u, 6, 0, { -280, -28, 0,  0, -28, 0 }, { 38, -35, 0,  38, 190, 0 } },                       /* the cans' count, */
    { 0x2213A0u, 6, 0, { -7, 20, 0,  -15, 20, 0 }, { 24, -2, 0,  24, 1, 0 } },                            /* the can, */
    { 0x220BF0u, 6, 0, { 0, 20, 0,  -8, 20, 0 }, { 30, -2, 0,  30, 1, 0 } },                              /* the pickup, */
    { 0x2202C0u, 6, 0, { -280, 221, 0,  0, 221, 0 }, { 0, 46, 0,  0, 254, 0 } },                          /* the place, */
    { 0x2203C0u, 6, 0, { -429, 257, 0,  -149, 257, 0 }, { -149, 82, 0,  -149, 290, 0 } },                 /* the lap, */
    { 0x221650u, 6, 0, { -180, 50, 0,  120, 50, 0 }, { -30, -60, 0,  -30, 170, 0 } },                     /* a result's clock, */
    { 0x21FE30u, 6, 0, { 0, 0, 0,  -5, 0, 0 }, { 0, -3, 0,  0, 0, 0 } },                                  /* a sign, */
    { 0x2200B8u, 16, 0, { 200, 0, 450, 200, 600, 140, 300, 100,  -100, 0, 500, 200, 550, 140, 300, 130 },
                        { 70, 150, 450, 300, 600, 200, 300, 180,  70, -50, 500, 300, 600, 200, 300, 180 } }, /* and a thrown can's way */
};
enum { STACK_ROWS = sizeof k_stack_row / sizeof k_stack_row[0] };

static inline uint32_t stack_word(const StackRow *r, const float *v, int i)
{
    uint32_t w = (uint32_t)(int32_t)v[i];
    if (!r->whole) memcpy(&w, &v[i], sizeof w);
    return w;
}
/* What a row holds: 0 side by side, 1 stacked, -1 neither. */
static inline int stack_row_is(const StackRow *r, const uint32_t *at)
{
    int i, side = 1, stack = 1;
    for (i = 0; i < r->n; i++) {
        side &= at[i] == stack_word(r, r->side, i);
        stack &= at[i] == stack_word(r, r->stack, i);
    }
    return stack ? 1 : side ? 0 : -1;
}

static inline int stack_part(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    return x == 0 && w == 640 && h == 240 && (y == 0 || y == 240);
}

/* What an angle is asked for: the sprites' few degrees and the 60 that a
 * boost's blur and a thrown can use, or a camera on the street. */
#define STACK_DEG(d) ((uint32_t)((d) * 65536.0 / 360.0))
static inline int stack_flat(uint32_t angle) { return angle <= STACK_DEG(10) || (angle >= STACK_DEG(60) && angle <= STACK_DEG(60) + 1u); }
/* Side by side a camera's 75 degrees across leave plenty up and down; across a
 * stacked part they would leave 32, with no room for the skater's feet. At 100
 * across it is 48. Never past 120. */
static inline uint32_t stack_angle(uint32_t angle)
{
    const double pi = 3.14159265358979323846, most = tan(pi / 3);
    const double k = stack_flat(angle) ? 2.0 : tan(50 * pi / 180) / tan(37.5 * pi / 180);
    double t;
    if (!angle || angle >= 0x8000u) return angle;
    t = tan(angle * pi / 65536) * k;
    if (t > most) t = most;
    if (atan(t) * 65536 / pi < angle) return angle;
    return 2u * (uint32_t)(atan(t) * 32768 / pi + 0.5);     /* even: the game halves it */
}
/* A boost draws the street into a square picture and lays that over the part:
 * frame by frame in turns into the two ActMan keeps, 512 by 512 and 128 by
 * 128. A pixel this shape has it come out as the part does. */
static inline int stack_square(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    return !x && !y && w == h && (w == 512 || w == 128);
}
static inline float stack_pixel(uint32_t w, uint32_t h) { return (float)w * 240.0f / ((float)h * 640.0f); }

/* Markers over somebody (the talk icon and a tag's size, a target, a tag's
 * paint left) sit at their spot on the screen, less the middle of the part,
 * which the game has worked out for side by side in their code. What is added
 * to it, the same number in each, makes up the difference. */
static const struct { uint32_t va, who, add; } k_stack_marker[] = {
    { 0x100D80u, 0x48u, 0x74u }, { 0x1068E0u, 0x4Cu, 0x8Cu }, { 0x105070u, 0x48u, 0x5Cu },
};
enum { STACK_MARKERS = sizeof k_stack_marker / sizeof k_stack_marker[0] };
#define STACK_ADD_X (-32.0f)
#define STACK_ADD_Y 24.0f
static inline void stack_marker(int who, float *x, float *y) { *x = who ? 0.0f : -64.0f; *y = who ? 48.0f : 0.0f; }
#endif
