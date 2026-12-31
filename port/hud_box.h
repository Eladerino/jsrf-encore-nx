/* hud_box.h -- the score boxes, the yes or no question, Retry after a lost
 * mission and the message box, for the Deck's own (port/recomp_manual.c,
 * "Score boxes, questions, Retry and messages"). Pure, for tests/hud_catch.
 *
 * Which of the game's objects each is, where it keeps its fields and which
 * message is which come from ReJet's notes and source (NOTICE); the code is
 * written here. The last three hold the game up until they are answered, so
 * anything about one that isn't known for sure leaves it the game's. */
#ifndef JSRF_HUD_BOX_H
#define JSRF_HUD_BOX_H

#include <stdint.h>
#include <string.h>

/* The score boxes (0x10CA60): four entries, a side each. */
#define SCORE_FIRST  0x130u     /* the first of them, */
#define SCORE_SIZE   0x104u     /* and how far apart */
#define SCORE_BOX    0x00u      /* in one: its box, 0 for a side not there, */
#define SCORE_HEAD   0x04u      /* its picture, */
#define SCORE_FACE   0x08u      /* whose that is, */
#define SCORE_COUNT  0x10u      /* how many, */
#define SCORE_WHOSE  0x14u      /* 1 to 4 a player, 5 and 7 a rival, */
#define SCORE_TEAM   0x18u      /* and the team they are on, 0 none */
#define SCORE_PLACE  0x460u     /* 0 and 3 near the bottom, 1 and 2 the middle */
#define SCORE_STATE  0x46Cu     /* 2 once they are up */
#define SCORE_NEED   0x540u     /* the last entry's end */
#define SCORE_SIDES  4

typedef struct { uint32_t box, head, whose, team; int32_t face, count; } ScoreSide;

/* Whether the entries hold a match's scores, all of them: how many sides, or
 * 0 for the game's boxes to stay. One thing out of place and none is taken. */
static inline int score_sides(const ScoreSide s[SCORE_SIDES], uint32_t place, uint32_t state)
{
    int i, n = 0;
    if (state != 2u || place > 3u) return 0;
    for (i = 0; i < SCORE_SIDES; i++) {
        if (!s[i].box || !s[i].head || !s[i].whose) continue;
        if (s[i].whose > 8u || s[i].team > 2u || s[i].face < 0 || s[i].face > 63
            || s[i].count < 0 || s[i].count > 9999) return 0;
        n++;
    }
    return n;
}

/* Which of the four colours a side has: its team's, or its player's own; a
 * rival's is the first that isn't player one's. */
static inline int score_colour(uint32_t whose, uint32_t team)
{
    if (team) return (int)team - 1;
    return whose >= 1u && whose <= 4u ? (int)whose - 1 : 1;
}

/* A skater's name by the number of their picture in a match; "" not known. */
static inline const char *score_name(int32_t face)
{
    static const char *const name[] = {
        "BEAT", "GUM", "CORN", "COMBO", "BOOGIE", "GARAM", "RHYTH", "CUBE", "YOYO", "SODA", "CLUTCH", "JAZZ",
        "POISON JAM", "RAPID 99", "IMMORTALS", "NOISE TANKS", "DOOM RIDERS", "LOVE SHOCKERS", "POTTS",
        "ZERO BEAT", "ROBOY", "NT-3000", "GOUJI", "A.KU.MU"
    };
    return face >= 0 && face < (int32_t)(sizeof name / sizeof name[0]) ? name[face] : "";
}

/* The yes or no question (0xF9AE0). Its answer is read through its pointer
 * at every draw and kept nowhere. */
#define ASK_ANSWER   0x64u      /* where the answer is: 0 yes, 1 no */
#define ASK_WORDS    0x84u      /* what it asks */
#define ASK_NEED     0x88u
/* Retry (0x10F670): the object that asks has the choice. */
#define AGAIN_ASKER  0x24u
#define AGAIN_MISSION 0x5Cu     /* 9 to 12, the lessons, leave for the Garage, the rest for the title */
#define AGAIN_NEED   0x60u
#define AGAIN_CHOICE 0xE0u      /* in the asker: 1 again, 0 leave */
#define AGAIN_ASKER_NEED 0xE4u
/* These two draw in two passes, 0 and 8; the message box in one. */
#define BOX_PASS2    8u
#define MSG_PASS     0x13u

/* What is asked: HK_ASK_ in dk_hudkit.h, which tests/hud_pieces checks. */
enum { ASK_NONE, ASK_READY, ASK_RETRY, ASK_CONTINUE, ASK_AGAIN_GARAGE, ASK_AGAIN_TITLE };

/* The question by its words, put in capitals by talk_text. Any other is one
 * asked in a speech bubble, which stays the game's with its bubble. */
static inline int ask_which(const char *words)
{
    return !strcmp(words, "ARE YOU READY?") ? ASK_READY : !strcmp(words, "RETRY?") ? ASK_RETRY
         : !strcmp(words, "CONTINUE?") ? ASK_CONTINUE : ASK_NONE;
}

/* The answer or the choice, as Encore shows it: 0 the first, 1 the second,
 * -1 for a value that is neither. */
static inline int ask_answer(uint32_t v) { return v <= 1u ? (int)v : -1; }
static inline int again_answer(uint32_t v) { return v <= 1u ? 1 - (int)v : -1; }
static inline int again_which(uint32_t mission)
{ return mission >= 9u && mission <= 12u ? ASK_AGAIN_GARAGE : ASK_AGAIN_TITLE; }

/* The message box (0x6EC80). */
#define MSG_STYLE    0x98u      /* bit 22: the game ends itself as it draws it */
#define MSG_ENDS     0x400000u
#define MSG_PORT     0x9Cu
#define MSG_WORDS    0xA0u
#define MSG_NEED     0xA4u
#define MSG_TABLE    0x001FBCA8u    /* a table of messages for each language */

/* What it says: HK_MSG_ in dk_hudkit.h, which tests/hud_pieces checks. */
enum { MSG_NONE, MSG_LOADING, MSG_SAVING, MSG_LOADED, MSG_SAVED, MSG_CANT_LOAD, MSG_CANT_SAVE, MSG_NO_TAGS,
       MSG_LOST, MSG_LOST_START, MSG_KINDS };

/* The table's messages Encore has words of its own for. The rest stay the
 * game's: too little room (3) and trouble with the disc (11) say what only
 * the game knows, and any other is one nobody has seen. */
static const struct { uint8_t at, is; } k_msg_known[] = {
    { 0, MSG_LOADING }, { 1, MSG_CANT_LOAD }, { 5, MSG_SAVING }, { 6, MSG_CANT_SAVE }, { 7, MSG_CANT_SAVE },
    { 8, MSG_LOADED }, { 9, MSG_SAVED }, { 12, MSG_LOST }, { 14, MSG_NO_TAGS },
};
#define MSG_KNOWN (sizeof k_msg_known / sizeof k_msg_known[0])
#define MSG_LOST_AT 10u         /* a line with the port's number put in: known by how it starts */

/* Of those, the ones that wait to be pressed away. */
static inline int msg_waits(int msg) { return msg >= MSG_LOADED && msg <= MSG_NO_TAGS; }

/* says is made from form, a line with a % where something was put in: the
 * same up to there, and enough of it to tell. */
static inline int msg_made_from(const char *says, const char *form)
{
    const size_t n = strcspn(form, "%");
    return n >= 8 && form[n] == '%' && !strncmp(says, form, n);
}

/* ---- Whether a box that holds the game up may be left out -----------------
 * The overlay says at every present whether it can draw (box_beat), and
 * tells of each such box it did draw. A box is left out only while the last
 * present could, so with the overlay gone, hidden or under Encore's own menu
 * the game's is back at the very draw that asks. And one the overlay says it
 * can draw but doesn't, for BOX_PATIENCE and BOX_DRAWS draws of it, is given
 * back and stays the game's until it is gone: nobody waits on a screen they
 * can't see. */
#define BOX_PATIENCE 0.4
#define BOX_DRAWS    8
#define BOX_GONE     0.5        /* not drawn for this long: the next is another */

typedef struct {
    uint32_t node;
    double at, since;           /* the last draw of it, and the first, or the last one Encore's was seen after */
    unsigned drawn;             /* the overlay's count of boxes of its kind drawn, when last looked at */
    unsigned waited;            /* draws since that moved */
    int refused;
} BoxHold;

/* One draw of the box at node: 1 to leave it out. */
static inline int box_hold(BoxHold *h, uint32_t node, int can_draw, unsigned drawn, double now)
{
    if (h->node != node || !(now >= h->at) || now - h->at > BOX_GONE) {
        memset(h, 0, sizeof *h);
        h->node = node;
        h->since = now;
        h->drawn = drawn;
    }
    h->at = now;
    if (h->refused || !can_draw) {
        h->since = now;                         /* its wait starts when the overlay is back */
        h->waited = 0;
        h->drawn = drawn;
        return 0;
    }
    if (drawn != h->drawn) {
        h->drawn = drawn;
        h->since = now;
        h->waited = 0;
    } else if (++h->waited > BOX_DRAWS && now - h->since > BOX_PATIENCE) {
        h->refused = 1;
        return 0;
    }
    return 1;
}

/* ---- The other counts (0x1040B0's, when they aren't the player's tags) ---- */
static inline int count_ok(int32_t done, int32_t total) { return done >= 0 && total > 0 && done <= total && total <= 999; }
/* The popup's fade: as strong as it says, whole where that is no share of one. */
static inline float count_in(float f) { return f > 1e-6f && f <= 1 ? f : 1; }

#endif
