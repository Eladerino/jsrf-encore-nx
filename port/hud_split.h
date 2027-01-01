/* Split screen's HUD (recomp_manual.c, "Split screen"; drawn by
 * src/nv2a_dk/dk_hudkit.c's hk_draw_split): what the shared cassette is read
 * from, and what may be taken. Pure, so tests/hud_split has it on a computer.
 *
 * With one player every piece belongs to the skater the core found. With two
 * or more, a piece names its window, the window its camera, and the camera
 * which part of the screen it has: that number is the player's place on the
 * cassette. Fields as Jet2Decomp (CC0) names them. */
#ifndef JSRF_HUD_SPLIT_H
#define JSRF_HUD_SPLIT_H

#include <stddef.h>
#include <stdint.h>

#define SPLIT_SIDES 4
#define SPLIT_CAMERAS     (4u * 12u)    /* of the manager's variables: the players' cameras */
#define SPLIT_CAMERA_VIEW 0x98u         /* of a camera: its part of the screen, from 0 */
#define SPLIT_CHR_WHO     0xFBCu        /* of a skater: which one it is */
/* whose window a piece is: the score's, the place's and the lap's own words for it */
#define SPLIT_SCORE_OWNER 0x178u
#define SPLIT_PLACE_OWNER 0x12Cu
#define SPLIT_LAP_OWNER   0x1F0u
#define SPLIT_SCORE_BIT   0x40000000u   /* what a window shows, as in the core's masks */
#define SPLIT_PLACE_BIT   0x800000u
#define SPLIT_LAP_BIT     0x10000u
#define SPLIT_SIGN_FLAGS  0x5Cu         /* of a sign: */
#define SPLIT_SIGN_OWN    0x10000000u   /* in one player's part, and not across the screen */

/* How far each has got: two objects, one for races and one for flags and the
 * ball. Phase 2 is under way; the kinds are 0 none, 1 to 4 a player, 5 and 6 one
 * without a pad. */
#define LINE_RACE_AT    0x84u
#define LINE_RACE_KIND  0xBCu
#define LINE_RACE_PHASE 0x108u
#define LINE_RACE_NEED  0x10Cu
#define LINE_BALL_FIRST 0x44u
#define LINE_BALL_SIZE  0x28u
#define LINE_BALL_KIND  0x14u
#define LINE_BALL_AT    0x24u
#define LINE_BALL_PHASE 0xF8u
#define LINE_BALL_WITH  0x11Cu          /* where the one with the ball is, below 0 for nobody */
#define LINE_BALL_NEED  0x120u
#define LINE_GOING 2u

typedef struct {
    int boost, cans, score, item, place, lap;       /* which of these are up */
    int who;                                        /* the skater, -1 not known */
    float health;
    int can, can_most;
    uint32_t points;
    int pickup, pickup_spin;
    float pickup_fade;
    int nth, lap_now, laps;
} HudSplitSide;
typedef struct {
    int n;                                          /* players, 0 for none of it */
    int stacked;                                    /* two, one above the other */
    HudSplitSide side[SPLIT_SIDES];
    int line;                                       /* how far each has got is up */
    int kind[SPLIT_SIDES];
    float at[SPLIT_SIDES], ball;                    /* 0 to 1; the ball's below 0 for none */
} HudSplit;

/* Two to four is a split screen; anything else is no such thing. */
static inline int split_count(uint32_t cameras) { return cameras >= 2u && cameras <= SPLIT_SIDES ? (int)cameras : 0; }

/* A line may be taken with at least one on it, every kind one of the game's
 * and everybody somewhere along it (a hair over is held to the end). */
static inline int split_line_ok(uint32_t phase, const uint32_t *kind, float *at)
{
    int i, on = 0;
    if (phase != LINE_GOING) return 0;
    for (i = 0; i < SPLIT_SIDES; i++) {
        if (kind[i] > 6u) return 0;
        if (!kind[i]) continue;
        if (!(at[i] >= 0.0f && at[i] <= 1.05f)) return 0;
        if (at[i] > 1.0f) at[i] = 1.0f;
        on++;
    }
    return on > 0;
}
#endif
