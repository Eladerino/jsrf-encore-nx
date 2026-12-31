/* phone_goal.h -- the line of the mission you are on, for the Deck HUD's
 * mission line and the Encore phone's standby screen, read where the game keeps it (W25's design,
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
#include <string.h>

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
    int space = 1, ended = 0, code = 0;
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
        /* The text box's own codes, should a line hold any: $x and $y
         * with a place, $c with a colour, $n for a new line, and others of
         * one letter. None is something to read. */
        if (code == '$') {
            code = c == 'x' || c == 'y' || c == 'c' ? c : 0;
            if (c >= 'a' && c <= 'z') { if (c != 'n') continue; c = ' '; }
        } else if (code && c >= '0' && c <= '9') {
            if (code == 'c') code = 0;
            continue;
        } else code = 0;
        if (c == '$') { code = '$'; continue; }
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

/* 1 while the game shows a call (its first line of text, +0x264): the box
 * sits bottom left, where the mission line and the area's name do. */
static inline int phone_goal_call(const PhoneGoalMem *m)
{
    uint32_t game, run, on;
    return m->rd32(m->ctx, PHONE_GOAL_GAME, &game) && game
        && m->rd32(m->ctx, game + 0x98u + 4u * 9u, &run) && run
        && m->rd32(m->ctx, run + 0x264u, &on) && on != 0;
}

/* The line kept up after the game takes its own away: the game shows each
 * one for a while, in the middle of the picture. It stays until the next
 * line, another mission or another stage. (Whether a line can be done with
 * and no other take its place is for a run on a device to show: the
 * [MISSION LINE] log lines have when each came and went.) */
typedef struct {
    char line[200];
    uint32_t mission;
    int stage;
    /* What the centre banner is told by: said is the last line it was given
     * in this area, serial counts the times it was given one. The same line
     * taken down and put back (the mission's number moving on as dialogue
     * starts, or play stopping for a scene) is not a new one; entering an
     * area is a new start, so its line shows once more, once an entry. */
    char said[200];
    unsigned serial;
} MissionLine;

/* now is the line read this time, "" for none. Returns 1 when what is kept
 * has changed. */
static inline int mission_line_step(MissionLine *k, const char *now, uint32_t mission, int stage)
{
    int fresh = 0;
    size_t n;
    if (k->stage != stage) k->said[0] = 0;
    if (k->mission != mission || k->stage != stage) {
        fresh = k->line[0] != 0;
        k->line[0] = 0;
        k->mission = mission;
        k->stage = stage;
    }
    if (!now[0] || !strcmp(now, k->line)) return fresh;
    n = strlen(now);
    if (n >= sizeof k->line) n = sizeof k->line - 1;
    memcpy(k->line, now, n);
    k->line[n] = 0;
    if (strcmp(k->line, k->said)) {
        memcpy(k->said, k->line, n + 1);
        if (!++k->serial) k->serial = 1;            /* 0 is "not known" to the banner */
    }
    return 1;
}

#endif
