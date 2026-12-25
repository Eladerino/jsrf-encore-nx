/* The right-stick camera made on the game's own camera (rcam_turn.h). */
#include <math.h>
#include "rcam_turn.h"

void rcam_turn_about(float eye[3], const float centre[3], float yaw)
{
    const float ca = cosf(yaw), sa = sinf(yaw);
    const float x = eye[0] - centre[0], z = eye[2] - centre[2];
    eye[0] = centre[0] + x * ca + z * sa;
    eye[2] = centre[2] + z * ca - x * sa;
}

void rcam_tilt_about(const float tgt[3], float eye[3], float pitch, float el_min, float el_max)
{
    float v[3], h, len, el, el2, lo, hi;
    v[0] = eye[0] - tgt[0]; v[1] = eye[1] - tgt[1]; v[2] = eye[2] - tgt[2];
    h = sqrtf(v[0] * v[0] + v[2] * v[2]);
    len = sqrtf(h * h + v[1] * v[1]);
    /* Straight above or below, or at the target: no direction across to
     * keep, so no tilt. */
    if (pitch == 0.0f || !(h > 1e-3f) || !(len > 1e-3f))
        return;
    el = atan2f(v[1], h);
    lo = el < el_min ? el : el_min;
    hi = el > el_max ? el : el_max;
    el2 = el - pitch;
    if (el2 < lo) el2 = lo;
    if (el2 > hi) el2 = hi;
    eye[0] = tgt[0] + v[0] * (len * cosf(el2) / h);
    eye[1] = tgt[1] + len * sinf(el2);
    eye[2] = tgt[2] + v[2] * (len * cosf(el2) / h);
}

int rcam_pull_in(const float tgt[3], float eye[3], double open, double margin, double least)
{
    double v[3], len, keep;
    int k;
    if (!(open < 1.0))
        return 1;
    for (k = 0; k < 3; k++) v[k] = (double)eye[k] - tgt[k];
    len = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (!(len > 0))
        return 1;
    if (open < 0) open = 0;
    keep = open * len - margin;
    if (keep < least)
        return 0;
    for (k = 0; k < 3; k++) eye[k] = (float)(tgt[k] + v[k] * (keep / len));
    return 1;
}

int rcam_hold_step(RcamHold *h, int turning, int moving, int recentre, int heading)
{
    if (recentre || !moving) {
        h->holding = 0;
        return 0;
    }
    /* Held from the first update of a turn made with the movement stick
     * held; a second turn under the same hold keeps the first course. */
    if (!h->holding && turning) {
        h->holding = 1;
        h->heading = heading;
    }
    return h->holding;
}

float rcam_wrap(float a)
{
    while (a >  3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}

float rcam_heading(const float eye[3], const float at[3])
{
    return atan2f(at[0] - eye[0], at[2] - eye[2]);
}

float rcam_stay_step(RcamStay *s, float turn, float heading)
{
    if (turn != 0.0f) {
        s->at = rcam_wrap((s->set ? s->at : heading) + turn);
        s->set = 1;
    }
    return s->set ? rcam_wrap(s->at - heading) : 0.0f;
}

float rcam_trail(float turn, float moved, float r)
{
    if (!(moved > 0.0f) || !(r > 1.0f))
        return turn;
    return 2.0f * atanf(tanf(turn * 0.5f) * expf(-moved / r));
}

void rcam_close(const float tgt[3], float eye[3], float feet, float lift, float k, float el_min)
{
    const float dx = eye[0] - tgt[0], dy = eye[1] - tgt[1], dz = eye[2] - tgt[2];
    const float in = 1.0f - (1.0f - RCAM_CLOSE_ACROSS) * k;
    const float h = sqrtf(dx * dx + dz * dz) * in, above = eye[1] - feet;
    float y = dy, lo;
    if (!(k > 0.0f))
        return;
    if (above > 0.0f) y -= above * (1.0f - RCAM_CLOSE_HEIGHT) * k;
    if (lift > 0.0f) y -= lift * RCAM_CLOSE_LIFT * k;
    /* Never lower than el_min has it, unless the game's own eye was. */
    lo = h * tanf(el_min);
    if (dy * in < lo) lo = dy * in;
    if (y < lo) y = lo;
    eye[0] = tgt[0] + dx * in;
    eye[1] = tgt[1] + y;
    eye[2] = tgt[2] + dz * in;
}
