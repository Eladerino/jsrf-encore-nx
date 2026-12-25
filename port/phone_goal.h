/* phone_goal.h -- the line of the mission you are on, for the Encore
 * phone's standby screen, read where the game keeps it (W25's design,
 * Handoffs row 1070): the mission runner is object 9 of the game's table,
 * its second line of text is on while +0x280 is not 0, +0x290 is the
 * command that put it up, and the command holds one string a language.
 * The game takes it down itself when the mission is done, and what other
 * people shout never goes through it.
 *
 * Every step is checked, and anything unexpected is no line at all: a
 * letter outside plain English counts, since what the other languages'
 * bytes mean has not been worked out. Pure over the two readers, for
 * tests/phone_goal. */
#ifndef JSRF_PHONE_GOAL_H
#define JSRF_PHONE_GOAL_H

#include <stddef.h>
#include <stdint.h>

#define PHONE_GOAL_GAME 0x0022FCE0u
#define PHONE_GOAL_LANG 0x001FC724u

typedef struct {
    int (*rd32)(void *ctx, uint32_t va, uint32_t *out);     /* 0 when it can't be read */
    int (*rd8)(void *ctx, uint32_t va, uint8_t *out);
    void *ctx;
} PhoneGoalMem;

/* 1 and the line in out, or 0 and "". A line too long for out is cut at a
 * word; the phone scrolls what it is given. */
static inline int phone_goal_read(const PhoneGoalMem *m, char *out, size_t cap)
{
    uint32_t game, run, on, cmd, lang, text;
    size_t n = 0, i, word = 0;
    int space = 1, ended = 0;
    if (!cap) return 0;
    out[0] = 0;
    if (!m->rd32(m->ctx, PHONE_GOAL_GAME, &game) || !game) return 0;
    if (!m->rd32(m->ctx, game + 0x98u + 4u * 9u, &run) || !run) return 0;
    if (!m->rd32(m->ctx, run + 0x280u, &on) || !on) return 0;
    if (!m->rd32(m->ctx, run + 0x290u, &cmd) || !cmd) return 0;
    if (!m->rd32(m->ctx, PHONE_GOAL_LANG, &lang) || lang > 4u) return 0;
    if (!m->rd32(m->ctx, cmd + 0x14u + 4u * lang, &text) || !text) return 0;
    for (i = 0; i < 400; i++) {
        uint8_t c;
        if (!m->rd8(m->ctx, text + (uint32_t)i, &c)) { out[0] = 0; return 0; }
        if (!c) { ended = 1; break; }
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        if (c < 0x20 || c > 0x7E) { out[0] = 0; return 0; }
        if (c == ' ') {
            if (space) continue;
            space = 1;
            if (n < cap) word = n;
        } else space = 0;
        if (n + 1 < cap) out[n] = (char)c;
        n++;
    }
    if (!ended) { out[0] = 0; return 0; }           /* not a line of text */
    if (n + 1 > cap) n = word ? word : cap - 1;
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    return n > 0;
}

#endif
