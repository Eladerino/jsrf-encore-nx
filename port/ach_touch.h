/* ach_touch.h -- touch hit areas for the achievements inlay card.
 *
 * Pure geometry, no state: given a point in the card's own
 * 1280x720 space (the menu side divides the framebuffer point by
 * its card scale, fb_h / 720), say what was tapped. The numbers
 * are port/ach_card.c list()'s own, copied -- if that layout
 * moves, these move with it (tests/ach_touch pins them):
 *
 *   the plate runs x0=66, y0=36; each side column starts at
 *   X = x0+262 + k*441 and is W=427 wide, its rows at lx = X+18
 *   with w = W-36 = 391, the first row at y0+92, pitch 42.5,
 *   height 40, ten rows a side; the side letters A-D sit on the
 *   left rail at x0+30, y = y0+308 + i*45, with their lamps
 *   running out to x0+222.
 *
 * A row's hit band is its full pitch, so the rule line under a
 * row belongs to that row's band -- a finger finds no dead
 * strips in the list. A letter's band is the letter, its lamps
 * and its count, one pitch tall.
 */
#ifndef ACH_TOUCH_H
#define ACH_TOUCH_H

#ifdef __cplusplus
extern "C" {
#endif

/* The track a tap at (cx, cy) lands on, as the card's selection
 * index 0..39 for the pair on show (0 = sides A+B, 1 = C+D),
 * or -1 when the tap is on no row. */
static inline int ach_hit_track(float cx, float cy, int pair)
{
    int k;
    for (k = 0; k < 2; k++) {
        const float lx = 66.0f + 262.0f + (float)k * 441.0f + 18.0f;
        if (cx >= lx && cx < lx + 391.0f) {
            const float y = cy - (36.0f + 92.0f);
            const int r = (int)(y / 42.5f);
            if (y >= 0.0f && r < 10)
                return (pair ? 20 : 0) + k * 10 + r;
        }
    }
    return -1;
}

/* The side letter a tap at (cx, cy) lands on: 0..3 for A..D, or
 * -1. Which pair a side belongs to is the caller's to compare:
 * sides 0,1 are pair 0 and sides 2,3 are pair 1. */
static inline int ach_hit_side(float cx, float cy)
{
    int i;
    if (cx < 66.0f + 10.0f || cx >= 66.0f + 230.0f) return -1;
    for (i = 0; i < 4; i++) {
        const float y = 36.0f + 308.0f + (float)i * 45.0f;
        if (cy >= y - 22.5f && cy < y + 22.5f) return i;
    }
    return -1;
}

#ifdef __cplusplus
}
#endif
#endif /* ACH_TOUCH_H */
