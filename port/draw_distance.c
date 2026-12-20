/* Draw distance (draw_distance.h). No state of its own: the hook in
 * recomp_manual.c keeps what lasts from one pick to the next. */
#include <string.h>
#include "draw_distance.h"

static int same_word(const char *s, const char *word)
{
    for (; *word; s++, word++) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != *word) return 0;
    }
    return *s == 0;
}

int drawdist_level_parse(const char *s)
{
    static const char *const names[] = { "original", "nearby", "far" };
    int i;
    if (!s) return DRAWDIST_ORIGINAL;
    if (s[0] >= '0' && s[0] <= '2' && s[1] == 0) return s[0] - '0';
    for (i = 0; i < DRAWDIST_LEVELS; i++)
        if (same_word(s, names[i])) return i;
    return DRAWDIST_ORIGINAL;
}

const char *drawdist_level_name(int level)
{
    static const char *const names[] = { "ORIGINAL", "NEARBY", "FAR" };
    return names[level > 0 && level < DRAWDIST_LEVELS ? level : 0];
}

int drawdist_zones_for(int level)
{
    return level == DRAWDIST_FAR ? 6 : level == DRAWDIST_NEARBY ? 3 : 0;
}

void drawdist_range_for(int level, struct drawdist_range *out)
{
    /* Twice and three times the game's reach, in step with the 3 and 6
     * zones the scenery half adds. ORIGINAL is spelt out as the game's
     * literals rather than computed, so it compares equal bit for bit with
     * what the disc holds. */
    if (level == DRAWDIST_NEARBY) {
        out->end = 1000.0f;
    } else if (level == DRAWDIST_FAR) {
        out->end = 1500.0f;
    } else {
        out->scale = 0.02f;
        out->start = 450.0f;
        out->end = 500.0f;
        return;
    }
    out->start = out->end - out->end / 10.0f;
    out->scale = 1.0f / (out->end - out->start);
}

static int range_level(const uint8_t *guest)
{
    int l;
    for (l = 0; l < DRAWDIST_LEVELS; l++) {
        struct drawdist_range r;
        float f[3];
        drawdist_range_for(l, &r);
        f[0] = r.scale;
        f[1] = r.start;
        f[2] = r.end;
        if (!memcmp(guest, f, sizeof f)) return l;
    }
    return -1;
}

int drawdist_range_step(uint8_t *guest, int level, int *have)
{
    struct drawdist_range r;
    float f[3];
    int now = range_level(guest);
    if (level < 0 || level >= DRAWDIST_LEVELS) level = DRAWDIST_ORIGINAL;
    *have = now;
    if (now == level) return DRAWDIST_RANGE_KEPT;
    if (now < 0) return DRAWDIST_RANGE_FOREIGN;
    drawdist_range_for(level, &r);
    f[0] = r.scale;
    f[1] = r.start;
    f[2] = r.end;
    /* Byte copies: the guest's floats have no alignment the host can count
     * on, and both sides are little-endian. */
    memcpy(guest, f, sizeof f);
    *have = level;
    return DRAWDIST_RANGE_WROTE;
}

void drawdist_watch_reset(struct drawdist_watch *w)
{
    memset(w, 0, sizeof *w);
}

void drawdist_watch_pick(struct drawdist_watch *w, const uint8_t *before, const uint8_t *after,
                         unsigned n)
{
    unsigned i, any = 0;
    if (n > DRAWDIST_WATCH_BYTES) n = DRAWDIST_WATCH_BYTES;
    for (i = 0; i < n; i++)
        if (before[i] != after[i]) {
            if (w->changes[i] != UINT16_MAX) w->changes[i]++;
            any = 1;
        }
    w->picks++;
    w->changed_picks += any;
}

int drawdist_watch_top(const struct drawdist_watch *w, int k, unsigned off[], unsigned count[])
{
    int have = 0, j;
    unsigned i;
    for (i = 0; i < DRAWDIST_WATCH_BYTES && k > 0; i++) {
        unsigned c = w->changes[i];
        if (!c || (have == k && c <= count[k - 1])) continue;
        j = have < k ? have++ : k - 1;
        /* Strictly more to move up, so an equal count keeps the lower
         * offset ahead of it. */
        while (j > 0 && count[j - 1] < c) {
            count[j] = count[j - 1];
            off[j] = off[j - 1];
            j--;
        }
        count[j] = c;
        off[j] = i;
    }
    return have;
}

void drawdist_callers_reset(struct drawdist_callers *c)
{
    memset(c, 0, sizeof *c);
}

void drawdist_callers_add(struct drawdist_callers *c, uint32_t ra)
{
    unsigned i;
    for (i = 0; i < c->kept; i++)
        if (c->ra[i] == ra) {
            c->n[i]++;
            return;
        }
    if (c->kept < DRAWDIST_CALLERS) {
        c->ra[c->kept] = ra;
        c->n[c->kept++] = 1;
        return;
    }
    c->other++;
}
