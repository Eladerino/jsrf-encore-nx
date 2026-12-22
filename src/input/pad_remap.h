/* pad_remap.h -- which button does which job.
 *
 * The game only ever sees an Xbox pad. This layer sits between the pad in
 * the player's hands and that Xbox pad: the player's choice is kept as a
 * PadMap (for each job, up to two buttons), and turned into a route (for
 * each button, the one Xbox input it drives) that the input layer walks on
 * every poll. The two shapes hold the same fact read from opposite ends:
 * the menu asks "what does JUMP use?", the poll asks "what is this button
 * for?".
 *
 * Buttons are named by where they sit (south is the bottom face button),
 * never by what is printed on them, because the same seat is B on a
 * Nintendo pad and A on an Xbox one. A saved map means the same buttons
 * whichever pad reads it.
 *
 * Three rules, kept by every function here, are what make a map safe
 * without a warning or an unlock combination:
 *   - every job the game has keeps at least one button, so nothing can be
 *     lost (Encore's own, CHANGE SKATER, starts with none and may have none);
 *   - a button does one job, so confirm (JUMP) and back (DASH) can never
 *     be the same press;
 *   - the d-pad, the sticks and the menu's own button are not in the map,
 *     so the game's menus and Encore's can always be moved through.
 *
 * Header only, no SDL and no globals: the Switch, Android and the host
 * test (tests/pad_remap) compile the same code. */
#ifndef PAD_REMAP_H
#define PAD_REMAP_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The pad's buttons, by seat. */
enum { PAD_SRC_NONE, PAD_SRC_SOUTH, PAD_SRC_EAST, PAD_SRC_WEST, PAD_SRC_NORTH,
       PAD_SRC_L1, PAD_SRC_R1, PAD_SRC_L2, PAD_SRC_R2, PAD_SRC_L3, PAD_SRC_R3,
       PAD_SRC_START, PAD_SRC_COUNT };

/* The jobs, in the menu's order. SEGA's manual gives each one's button and
 * says Black and White are not used, so L and R start out free. */
enum { PAD_ACT_JUMP, PAD_ACT_DASH, PAD_ACT_TRICK, PAD_ACT_TURN,
       PAD_ACT_CAMERA, PAD_ACT_SPRAY, PAD_ACT_PAUSE,
       PAD_ACT_SKATER,      /* Encore's own: the Xbox pad has no input for it */
       PAD_ACT_COUNT };
static inline int pad_act_optional(int a) { return a == PAD_ACT_SKATER; }

#define PAD_SLOTS 2

typedef struct { uint8_t src[PAD_ACT_COUNT][PAD_SLOTS]; } PadMap;

/* Where a route sends a button: 1..8 are the Xbox pad's analog buttons plus
 * one, in xinput_xbox.h's order (A B X Y Black White LT RT). */
enum { PAD_TO_NONE = 0, PAD_TO_A = 1, PAD_TO_B, PAD_TO_X, PAD_TO_Y,
       PAD_TO_BLACK, PAD_TO_WHITE, PAD_TO_LT, PAD_TO_RT,
       PAD_TO_START, PAD_TO_L3, PAD_TO_R3, PAD_TO_SKATER };

/* Four bits a button, so the whole route is one 64-bit word: the menu
 * publishes it from the renderer's thread and the game's thread reads it
 * whole, with no lock and no half-changed map. */
typedef uint64_t PadRoute;

/* A trigger counts as pressed past this for a job that is not a trigger's:
 * the Xbox SDK's own threshold for its analog buttons. */
#define PAD_PRESS_LEVEL 30

static inline const char *pad_src_key(int s)
{
    static const char *const k[PAD_SRC_COUNT] = {
        "", "south", "east", "west", "north", "l1", "r1", "l2", "r2", "l3", "r3", "start" };
    return s > 0 && s < PAD_SRC_COUNT ? k[s] : "";
}
static inline const char *pad_act_key(int a)
{
    static const char *const k[PAD_ACT_COUNT] = {
        "jump", "dash", "trick", "turn", "camera", "spray", "pause", "skater" };
    return a >= 0 && a < PAD_ACT_COUNT ? k[a] : "";
}
static inline int pad_act_default(int a)
{
    static const uint8_t d[PAD_ACT_COUNT] = {
        PAD_SRC_SOUTH, PAD_SRC_EAST, PAD_SRC_WEST, PAD_SRC_NORTH,
        PAD_SRC_L2, PAD_SRC_R2, PAD_SRC_START, PAD_SRC_NONE };
    return d[a];
}

static inline void pad_map_default(PadMap *m)
{
    int a;
    memset(m, 0, sizeof *m);
    for (a = 0; a < PAD_ACT_COUNT; a++) m->src[a][0] = (uint8_t)pad_act_default(a);
}
static inline int pad_map_is_default(const PadMap *m)
{
    PadMap d;
    pad_map_default(&d);
    return memcmp(m, &d, sizeof d) == 0;
}

/* The job a button does, or -1; *slot says which of its two places. */
static inline int pad_map_find(const PadMap *m, int src, int *slot)
{
    int a, k;
    for (a = 0; a < PAD_ACT_COUNT; a++)
        for (k = 0; k < PAD_SLOTS; k++)
            if (src && m->src[a][k] == src) { if (slot) *slot = k; return a; }
    return -1;
}

/* What a bind did, so the menu can say it. */
enum { PAD_BIND_SET,      /* the button took the place */
       PAD_BIND_SWAPPED,  /* and the job it came from got the old button */
       PAD_BIND_TAKEN,    /* and the job it came from has one fewer */
       PAD_BIND_CLEARED,  /* pressed its own button: the place is empty */
       PAD_BIND_KEPT,     /* the job's only button: nothing changed */
       PAD_BIND_REFUSED   /* another job's only button: nothing changed */ };

/* Put src on a job's slot. A button already busy elsewhere trades places
 * with the one it pushes out, the way two keys on a ring swap: no job ends
 * up empty and no button ends up doing two. *other gets the job that
 * changed with this one, or -1. */
static inline int pad_map_bind(PadMap *m, int act, int slot, int src, int *other)
{
    int k = 0, a, old;
    if (other) *other = -1;
    if (act < 0 || act >= PAD_ACT_COUNT || src <= 0 || src >= PAD_SRC_COUNT) return PAD_BIND_KEPT;
    if (slot != 1 || !m->src[act][0]) slot = 0;
    old = m->src[act][slot];
    a = pad_map_find(m, src, &k);
    if (a == act && k == slot) {
        if (!m->src[act][1] && !pad_act_optional(act)) return PAD_BIND_KEPT;
        if (slot == 0) m->src[act][0] = m->src[act][1];
        m->src[act][1] = 0;
        return PAD_BIND_CLEARED;
    }
    if (a < 0) { m->src[act][slot] = (uint8_t)src; return PAD_BIND_SET; }
    if (other && a != act) *other = a;
    /* A job that can do without gives its button up and gets none back: a
     * player who moves JUMP to it did not ask for A to change skaters. */
    if (old && !(a != act && pad_act_optional(a))) {
        m->src[a][k] = (uint8_t)old;
        m->src[act][slot] = (uint8_t)src;
        return a == act ? PAD_BIND_SET : PAD_BIND_SWAPPED;
    }
    /* An empty second place has nothing to trade. */
    if (a == act) return PAD_BIND_KEPT;
    if (!m->src[a][1] && !pad_act_optional(a)) return PAD_BIND_REFUSED;
    if (k == 0) m->src[a][0] = m->src[a][1];
    m->src[a][1] = 0;
    m->src[act][slot] = (uint8_t)src;
    return PAD_BIND_TAKEN;
}

/* Make any map obey the rules above, changing as little as it can: a
 * hand-edited line keeps what it got right. */
static inline void pad_map_repair(PadMap *m)
{
    uint32_t used = 0;
    int a, b, k, s;
    for (a = 0; a < PAD_ACT_COUNT; a++) {
        for (k = 0; k < PAD_SLOTS; k++) {
            s = m->src[a][k];
            if (s >= PAD_SRC_COUNT || (used & (1u << s))) m->src[a][k] = 0;
            else if (s) used |= 1u << s;
        }
        if (!m->src[a][0]) { m->src[a][0] = m->src[a][1]; m->src[a][1] = 0; }
    }
    for (a = 0; a < PAD_ACT_COUNT; a++) {
        if (m->src[a][0] || pad_act_optional(a)) continue;
        s = pad_act_default(a);
        if (used & (1u << s))
            for (s = 1; s < PAD_SRC_COUNT && (used & (1u << s)); s++) {}
        if (s >= PAD_SRC_COUNT)     /* all in use: a job with two gives one up */
            for (b = 0; b < PAD_ACT_COUNT; b++)
                if (m->src[b][1]) { s = m->src[b][1]; m->src[b][1] = 0; break; }
        m->src[a][0] = (uint8_t)s;
        used |= 1u << s;
    }
}

/* The settings file's line: "jump:south,dash:east,...,spray:r2+r1,...". */
static inline void pad_map_format(const PadMap *m, char *out, size_t n)
{
    size_t off = 0;
    int a;
    if (n) out[0] = 0;
    for (a = 0; a < PAD_ACT_COUNT && off < n; a++)
        if (m->src[a][0]) off += (size_t)snprintf(out + off, n - off, "%s%s:%s%s%s", a ? "," : "",
                                pad_act_key(a), pad_src_key(m->src[a][0]),
                                m->src[a][1] ? "+" : "", pad_src_key(m->src[a][1]));
}
static inline void pad_map_parse(PadMap *m, const char *s)
{
    char word[16];
    int a = -1, slot = 0, i;
    size_t n;
    memset(m, 0, sizeof *m);
    while (s && *s) {
        n = strcspn(s, ":+, \t\r\n");
        snprintf(word, sizeof word, "%.*s", (int)(n < sizeof word ? n : sizeof word - 1), s);
        s += n;
        if (*s == ':') {
            for (a = PAD_ACT_COUNT - 1; a >= 0 && strcmp(word, pad_act_key(a)); a--) {}
            slot = 0;
        } else if (word[0] && a >= 0 && slot < PAD_SLOTS) {
            for (i = 1; i < PAD_SRC_COUNT; i++)
                if (!strcmp(word, pad_src_key(i))) { m->src[a][slot++] = (uint8_t)i; break; }
        }
        if (*s == ',') a = -1;
        if (*s) s++;
    }
    pad_map_repair(m);
}

static inline PadRoute pad_route_put(PadRoute r, int src, int to)
{ return (r & ~((PadRoute)15 << (4 * src))) | ((PadRoute)to << (4 * src)); }

/* L, R and the stick clicks pass through as the Xbox buttons they have
 * always been until a job takes them. The other buttons have no second
 * meaning to fall back on, so one that is taken off its job rests. */
static inline PadRoute pad_route_from_map(const PadMap *m)
{
    static const uint8_t to[PAD_ACT_COUNT] = {
        PAD_TO_A, PAD_TO_B, PAD_TO_X, PAD_TO_Y, PAD_TO_LT, PAD_TO_RT, PAD_TO_START, PAD_TO_SKATER };
    PadRoute r = 0;
    int a, k;
    r = pad_route_put(r, PAD_SRC_L1, PAD_TO_BLACK);
    r = pad_route_put(r, PAD_SRC_R1, PAD_TO_WHITE);
    r = pad_route_put(r, PAD_SRC_L3, PAD_TO_L3);
    r = pad_route_put(r, PAD_SRC_R3, PAD_TO_R3);
    for (a = 0; a < PAD_ACT_COUNT; a++)
        for (k = 0; k < PAD_SLOTS; k++)
            if (m->src[a][k]) r = pad_route_put(r, m->src[a][k], to[a]);
    return r;
}
static inline PadRoute pad_route_default(void)
{
    PadMap m;
    pad_map_default(&m);
    return pad_route_from_map(&m);
}

/* The Nintendo layout trades the face buttons in pairs. It is applied to
 * the pad before the map, so turning it on moves whatever A and B do to
 * each other, remapped or not. Its own inverse, so the menu uses the same
 * call to show which printed button a saved seat now is. */
static inline int pad_src_nintendo(int s)
{
    switch (s) {
    case PAD_SRC_SOUTH: return PAD_SRC_EAST;
    case PAD_SRC_EAST:  return PAD_SRC_SOUTH;
    case PAD_SRC_WEST:  return PAD_SRC_NORTH;
    case PAD_SRC_NORTH: return PAD_SRC_WEST;
    default:            return s;
    }
}

/* One poll: val[] is how far each button is down (0..255, a plain button is
 * 0 or 255), added to what buttons and analog already hold, so a second
 * source merges instead of replacing. A trigger keeps its travel only on
 * its own kind of input; anywhere else it is up or down. Returns 1 while a
 * CHANGE SKATER button is down, which the game itself is never told. */
static inline int pad_route_apply(PadRoute r, int nintendo, const uint8_t val[PAD_SRC_COUNT],
                                   uint16_t *buttons, uint8_t analog[8])
{
    int s, skater = 0;
    for (s = 1; s < PAD_SRC_COUNT; s++) {
        int to = (int)((r >> (4 * (nintendo ? pad_src_nintendo(s) : s))) & 15);
        uint8_t v = val[s];
        if (!v || !to) continue;
        if (to != PAD_TO_LT && to != PAD_TO_RT) v = v > PAD_PRESS_LEVEL ? 255 : 0;
        if (!v) continue;
        if (to == PAD_TO_SKATER) skater = 1;
        else if (to <= PAD_TO_RT) { if (v > analog[to - 1]) analog[to - 1] = v; }
        else *buttons |= to == PAD_TO_START ? 0x0010 : to == PAD_TO_L3 ? 0x0040 : 0x0080;
    }
    return skater;
}

/* ---- Press to bind ---------------------------------------------------------
 *
 * The A press that opened the prompt is still down on its first poll, and
 * the button that answers it is still down after it closes. So only a
 * button that goes down while listening counts, and the menu gets no
 * buttons back until the answer has been let go, or it would act on it. */
enum { PAD_CAP_IDLE, PAD_CAP_LISTEN, PAD_CAP_DRAIN };
#define PAD_CAP_MS    10000u
#define PAD_DRAIN_MS  2000u   /* a stuck button must not hold the menu shut */
typedef struct { int state; uint16_t prev, held; uint32_t at; } PadCapture;

static inline void pad_capture_begin(PadCapture *c, uint16_t down, uint32_t now)
{ c->state = PAD_CAP_LISTEN; c->prev = down; c->held = 0; c->at = now; }

/* down has bit s set for each button s that is down. Returns the button
 * that answered, -1 when time ran out, 0 otherwise. */
static inline int pad_capture_step(PadCapture *c, uint16_t down, uint32_t now)
{
    uint16_t fresh = (uint16_t)(down & ~c->prev);
    int s, got = 0;
    c->prev = down;
    if (c->state == PAD_CAP_DRAIN) {
        if (!(down & c->held) || now - c->at >= PAD_DRAIN_MS) c->state = PAD_CAP_IDLE;
        return 0;
    }
    if (c->state != PAD_CAP_LISTEN) return 0;
    for (s = 1; s < PAD_SRC_COUNT && !got; s++) if (fresh & (1u << s)) got = s;
    if (!got && now - c->at < PAD_CAP_MS) return 0;
    c->state = PAD_CAP_DRAIN;
    c->held = down;
    c->at = now;
    return got ? got : -1;
}

#endif /* PAD_REMAP_H */
