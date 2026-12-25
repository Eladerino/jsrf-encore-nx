/* Hold Start to skip a cutscene: the part with no game in it
 * (cutscene_skip.c). The hooks are in recomp_manual.c: sub_00023790, the
 * cutscene task's update, and XInputGetState for the pad.
 *
 * The game already skips a cutscene on a press of A or Start, but only one
 * whose "seen" bit is set, so a first viewing always plays to the end. Here
 * a hold of Start during a cutscene sets that bit and then shows the
 * cutscene's update one Start press, so the game ends it its own way (the
 * fade, the flow going on) instead of anything being cut short from
 * outside. The facts and the addresses come from ReJet (Rossybergg's PC
 * loader for the game: its docs/PROGRESS.md and SUBSYSTEMS.md, and its
 * table of US addresses); the code is this port's own. */
#ifndef JSRF_CUTSCENE_SKIP_H
#define JSRF_CUTSCENE_SKIP_H

#include <stdint.h>

/* Game frames Start must be held: 0.6 s at the game's 60. Long enough that
 * a tap meant for something else never skips, short enough to feel like
 * an answer to the button. Counted in the cutscene's own updates, so a
 * slow frame or a pause doesn't eat into it. */
#define CSKIP_HOLD_FRAMES 36

/* The seen bits: one per cutscene, 512 of them. A number past that is not
 * one the bits can say anything about, so no bit is set for it. */
#define CSKIP_SEEN_BITS 512u

/* Updates after the skip was asked for that the cutscene may still run
 * before it counts as not taken (three seconds: the game's own end fades
 * out first). Then the seen bit this set is put back as it was, so a wrong
 * guess at the cutscene's number leaves no mark on the save. */
#define CSKIP_TAKE_FRAMES 180

/* The hold, kept for one cutscene. */
typedef struct {
    int hold;       /* its updates with Start held, up to CSKIP_HOLD_FRAMES */
    int latched;    /* Start must be let go before a hold counts again */
    int fired;      /* the skip was asked for in this cutscene */
} CskipHold;

/* A cutscene starts. A Start already held then was pressed for what came
 * before it (a menu, the cutscene before), so it has to be let go first:
 * one hold never skips two cutscenes that play back to back. */
void cskip_begin(CskipHold *h, int start_held);

/* One of the cutscene's updates, with Start held or not. 1 on the update
 * the hold reaches CSKIP_HOLD_FRAMES: skip now. Then Start has to be let go
 * before it can count again. */
int cskip_step(CskipHold *h, int start_held);

/* How full the prompt's bar is, 0 to 1. */
float cskip_fill(const CskipHold *h);

/* Where cutscene n's seen bit is among the seen bits taken as 32-bit
 * words: word index and mask, bit n % 32 of word n / 32, as the game's
 * story-flag banks keep theirs. 0 (and nothing written) past the bits. */
int cskip_seen_bit(uint32_t n, uint32_t *word, uint32_t *mask);

/* The cutscene's number as read at each update. A field that is the
 * number stays the same; one that keeps moving is not it. One change is
 * allowed, for a task that sets its number in its first update. */
typedef struct {
    uint32_t value;     /* as read last */
    int      same;      /* updates in a row it read the same, this one too */
    int      changes;   /* times it changed after the first read */
} CskipNumber;
void cskip_number_init(CskipNumber *n, uint32_t value);
void cskip_number_step(CskipNumber *n, uint32_t value);
/* Worth a prompt: in range, and not a field that moves. */
int cskip_number_shown(const CskipNumber *n);
/* A bit may be set for it: that, and still for the whole hold. */
int cskip_number_ok(const CskipNumber *n);

/* One cutscene the update was seen for. Several can run at once (one
 * ending as the next starts); each keeps its own hold and number. */
typedef struct {
    uint32_t    obj;        /* the task's guest address; 0 for a free entry */
    double      began;      /* when it was first seen, seconds */
    double      last;       /* when its update last ran */
    int         updates;    /* its updates so far, this one counted */
    int         fed_at;     /* the update the skip was asked at, -1 for none */
    int         bit_ours;   /* the seen bit was clear and this set it */
    uint32_t    bit_n;      /* which one */
    int         logged;     /* what the log has said about it, CSKIP_LOG_ bits */
    CskipHold   hold;
    CskipNumber number;
} CskipScene;

#define CSKIP_LOG_WORDS 1   /* the pad's words, once Start was held */

#define CSKIP_SCENES 4
/* An update gap after which a task at the same address is a new
 * cutscene: the game frees one task and may build the next in its place. */
#define CSKIP_GONE_S 0.5

/* Once a cutscene's update: its entry in t (CSKIP_SCENES of them), with
 * its number as read now (stepped, or the first read of a new one) and
 * its update counted. A task seen before keeps its entry; a new one (begun
 * with start_held, as cskip_begin) takes a free place, one gone for
 * CSKIP_GONE_S, or else the one updated longest ago. *fresh says which. */
CskipScene *cskip_scene(CskipScene *t, uint32_t obj, double now, uint32_t number,
                        int start_held, int *fresh);

/* A skip was asked for in s at its current update, with bit n of the seen
 * bits: set by this (it was clear) or already set. Every hold in t is
 * latched: one hold, one skip, however many cutscenes are running. */
void cskip_fired(CskipScene *t, CskipScene *s, uint32_t n, int bit_was_set);

/* 1 once, when a skip this set a bit for has not been taken: the cutscene
 * still runs CSKIP_TAKE_FRAMES updates on, with the same number. The bit
 * goes back to clear then (the caller's write); the entry forgets it. */
int cskip_put_back(CskipScene *s);

/* The prompt's strength, 0 (hidden) to 1, for a cutscene that began age
 * seconds ago and was last updated idle seconds ago, its bar at fill: it
 * fades in as the cutscene starts, stays three seconds and fades out, so it
 * is seen without sitting over the whole scene; and it is up whenever Start
 * is being held. show 0 hides it. In plain values, so the overlay's thread
 * can work it out from what the game's thread published. */
float cskip_alpha(double age, double idle, float fill, int show);

/* Whether scene s has a prompt at all: not for a cutscene no bit can be
 * set for, nor once the skip is asked for (it is ending). */
int cskip_prompt_show(const CskipScene *s);

/* cskip_alpha for scene s at time now. */
float cskip_prompt_alpha(const CskipScene *s, double now);

#endif
