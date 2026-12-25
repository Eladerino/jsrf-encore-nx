/* Hold Start to skip a cutscene: the part with no game in it
 * (cutscene_skip.h). */
#include <string.h>
#include "cutscene_skip.h"

void cskip_begin(CskipHold *h, int start_held)
{
    h->hold = 0;
    h->latched = start_held != 0;
    h->fired = 0;
}

int cskip_step(CskipHold *h, int start_held)
{
    if (!start_held) {
        h->hold = 0;
        h->latched = 0;
        return 0;
    }
    if (h->latched)
        return 0;
    if (++h->hold < CSKIP_HOLD_FRAMES)
        return 0;
    /* The bar stays full while Start is still down, and nothing more
     * happens until it is let go. */
    h->hold = CSKIP_HOLD_FRAMES;
    h->latched = 1;
    h->fired = 1;
    return 1;
}

float cskip_fill(const CskipHold *h)
{
    float f = (float)h->hold / (float)CSKIP_HOLD_FRAMES;
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

int cskip_seen_bit(uint32_t n, uint32_t *word, uint32_t *mask)
{
    if (n >= CSKIP_SEEN_BITS)
        return 0;
    *word = n >> 5;
    *mask = 1u << (n & 31u);
    return 1;
}

void cskip_number_init(CskipNumber *n, uint32_t value)
{
    n->value = value;
    n->same = 1;
    n->changes = 0;
}

void cskip_number_step(CskipNumber *n, uint32_t value)
{
    if (value == n->value) {
        if (n->same < 1000000) n->same++;
    } else {
        n->value = value;
        n->same = 1;
        if (n->changes < 1000000) n->changes++;
    }
}

int cskip_number_shown(const CskipNumber *n)
{
    return n->value < CSKIP_SEEN_BITS && n->changes <= 1;
}

int cskip_number_ok(const CskipNumber *n)
{
    return cskip_number_shown(n) && n->same >= CSKIP_HOLD_FRAMES;
}

CskipScene *cskip_scene(CskipScene *t, uint32_t obj, double now, uint32_t number,
                        int start_held, int *fresh)
{
    CskipScene *s;
    int i, k;
    for (i = 0; i < CSKIP_SCENES; i++)
        if (t[i].obj == obj && now - t[i].last < CSKIP_GONE_S) {
            s = &t[i];
            s->last = now;
            s->updates++;
            cskip_number_step(&s->number, number);
            *fresh = 0;
            return s;
        }
    for (i = 0; i < CSKIP_SCENES; i++)
        if (!t[i].obj || now - t[i].last >= CSKIP_GONE_S)
            break;
    if (i == CSKIP_SCENES)
        for (i = 0, k = 1; k < CSKIP_SCENES; k++)
            if (t[k].last < t[i].last)
                i = k;
    s = &t[i];
    memset(s, 0, sizeof *s);
    s->obj = obj;
    s->began = s->last = now;
    s->updates = 1;
    s->fed_at = -1;
    cskip_begin(&s->hold, start_held);
    cskip_number_init(&s->number, number);
    *fresh = 1;
    return s;
}

void cskip_fired(CskipScene *t, CskipScene *s, uint32_t n, int bit_was_set)
{
    int i;
    /* A second skip in the same cutscene (the first not taken) keeps the
     * claim on a bit the first one set, for the same number. */
    s->bit_ours = !bit_was_set || (s->bit_ours && s->bit_n == n);
    s->bit_n = n;
    s->fed_at = s->updates;
    for (i = 0; i < CSKIP_SCENES; i++)
        if (t[i].obj)
            t[i].hold.latched = 1;
}

int cskip_put_back(CskipScene *s)
{
    if (!s->bit_ours || s->fed_at < 0 || s->updates - s->fed_at < CSKIP_TAKE_FRAMES)
        return 0;
    s->bit_ours = 0;
    /* The task went on to another cutscene: the skip was taken. */
    return s->number.value == s->bit_n;
}

float cskip_alpha(double age, double idle, float fill, int show)
{
    float a = 0;
    /* The update stopped (the cutscene ended, or the game paused): gone
     * within a few frames, without waiting for anything else. */
    if (!show || idle > 0.25)
        return 0;
    if (age < 0) age = 0;
    if (age < 0.25)      a = (float)(age / 0.25);
    else if (age < 3.0)  a = 1;
    else if (age < 3.5)  a = (float)(1.0 - (age - 3.0) / 0.5);
    if (fill > 0)
        a = 1;
    return a;
}

int cskip_prompt_show(const CskipScene *s)
{
    /* Just asked for: the cutscene is ending, the prompt goes. */
    return s->obj && cskip_number_shown(&s->number) && !(s->hold.fired && s->hold.latched);
}

float cskip_prompt_alpha(const CskipScene *s, double now)
{
    return cskip_alpha(now - s->began, now - s->last, cskip_fill(&s->hold), cskip_prompt_show(s));
}
