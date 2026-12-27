/* custom_handback.h -- the custom track's hand-back: when a custom
 * track that does not loop plays through to its end, the area's own
 * music comes back.
 *
 * A custom pick (or a district assignment's custom file) rides the
 * game's SET 01A carrier: the port fires the game's own PlayBGM for
 * the carrier with the stream open redirected at the player's file,
 * so the game believes its own set is playing. That is also why
 * nothing used to happen at the end of a non-looping file: the game
 * does not know a foreign track began, so it starts nothing when it
 * finishes -- the channel simply sits silent until the game's next
 * own music change. This machine is the missing watcher. It is
 * armed at every custom fire with the id the game had current just
 * before (the resume target), and it fires that id back through
 * PlayBGM when -- and only when -- the carrier stream provably
 * played through to its end.
 *
 * The evidence, all of it guest state the sound manager keeps:
 *
 *   - sndmgr+0x9C is the game's current-id field. PlayBGM's flip
 *     path writes the new id there; the per-frame update
 *     (sub_00116C30) writes 0xFFFFFFFF there when the current
 *     channel's stream is over. sndmgr+0xB8 is the same id as the
 *     fast path stages it, before promotion copies it across.
 *   - sndmgr+0x68/+0x6C are the two BGM channels' CRI ADX handles.
 *     The byte at handle+1 is the ADX status -- the exact byte
 *     sub_0013BF30 reads for the game's own end check: 0 stopped,
 *     3 playing, 4 finishing the decode, 5 played to the end.
 *     PLAYEND (5) is reached only by playing through; a deliberate
 *     stop forces the status to 0 (and the game's stop path,
 *     sub_001165D0, writes +0x9C = 0xFFFFFFFF itself). So a handle
 *     at 5 beside a cleared +0x9C is a natural end, and a cleared
 *     +0x9C with the handle at 0 is the game taking its music away
 *     on purpose -- the two are never confused here.
 *   - sndmgr+0x78 is the current channel, 0 or 1: the one +0x9C is
 *     playing on. Only the carrier's own channel is asked whether it
 *     ended or was stopped. The other one says nothing about it: an
 *     old track that faded out can sit at PLAYEND there, and channel
 *     1's handle is also one of the game's two speech slots, so a
 *     line of speech that finished can leave it at PLAYEND too.
 *   - A looping file never reaches PLAYEND: the ADX wraps inside
 *     its loop points and the status stays at playing forever, so
 *     looping customs can never trigger the hand-back.
 *
 * The game's own choices outrank the hand-back at every step. If
 * the [BGM] watcher publishes a different real id after the fire,
 * if the current-id field moves to a different real id once the
 * carrier has been confirmed current, if the flow's mission moves
 * on, or if the carrier stream is opened as the game's own file
 * again, the machine drops silently: whatever the game did stands.
 * A second custom fire re-arms the machine (the host glue keeps the
 * original resume target across chained customs), so a newer pick
 * supersedes instead of stacking.
 *
 * The machine is pure: the host side (recomp_manual.c) reads the
 * guest fields into the facts struct each flow step and carries
 * out the one action the machine returns. tests/custom_handback
 * drives it without the game.
 */
#ifndef JSRF_CUSTOM_HANDBACK_H
#define JSRF_CUSTOM_HANDBACK_H

#include <stdint.h>

#define CUSTOM_HANDBACK_CARRIER 0x3Cu         /* SET 01A, the carrier's table id */
#define CUSTOM_HANDBACK_NONE_ID 0xFFFFFFFFu   /* the game's "no current id" */

/* The ADX status bytes the machine reads (see the header). */
#define CUSTOM_HANDBACK_ADX_STOP    0
#define CUSTOM_HANDBACK_ADX_PLAY    3
#define CUSTOM_HANDBACK_ADX_DECEND  4
#define CUSTOM_HANDBACK_ADX_PLAYEND 5

/* How long a fire may go without the carrier ever becoming current
 * (or staged) before the arm is given up as a dead open: the pick's
 * own disclosed shape (the channel stays on whatever it had) stands
 * in that case, and no music is invented for it. */
#define CUSTOM_HANDBACK_NEVER_CURRENT_S 10.0

enum custom_handback_action {
    CUSTOM_HANDBACK_ACT_NONE = 0,
    CUSTOM_HANDBACK_ACT_FIRE,   /* re-fire the resume id now */
    CUSTOM_HANDBACK_ACT_DROP    /* give the arm up; drop says why */
};

enum custom_handback_drop {
    CUSTOM_HANDBACK_DROP_NONE = 0,
    CUSTOM_HANDBACK_DROP_GAME_CHANGED,  /* a different real id became current */
    CUSTOM_HANDBACK_DROP_MISSION,       /* the flow's mission moved on */
    CUSTOM_HANDBACK_DROP_CARRIER_TAKEN, /* the carrier stream is the game's own again */
    CUSTOM_HANDBACK_DROP_GAME_STOPPED,  /* the game stopped the music itself */
    CUSTOM_HANDBACK_DROP_NEVER_CURRENT, /* the fire never landed */
    CUSTOM_HANDBACK_DROP_NO_TARGET      /* it ended; nothing was playing before */
};

struct custom_handback {
    int      active;
    uint32_t resume_id;     /* what to re-fire at the end */
    int      resume_valid;  /* 0: nothing was playing; silence is the target */
    uint32_t fire_seq;      /* the watcher's publish count at fire time */
    uint32_t fire_mission;  /* the flow's mission at fire time */
    double   fire_at;
    int      current_seen;  /* the carrier became the game's current id */
    int      sounded;       /* a BGM handle was heard playing out the fire */
    int      carrier_ch;    /* the channel the carrier plays on, -1 until known */
    int      drop;          /* enum custom_handback_drop, once dropped */
};

/* One step's worth of guest state, read by the host side. The ADX
 * fields are -1 when the handle could not be read this step; the
 * machine judges nothing on an unreadable handle. */
struct custom_handback_facts {
    uint32_t now_id;    /* the [BGM] watcher's last published id */
    uint32_t now_seq;   /* the watcher's publish count */
    uint32_t id9c;      /* sndmgr+0x9C: the game's current-id field */
    uint32_t idb8;      /* sndmgr+0xB8: the fast path's staged id */
    int      adx0;      /* channel 0's ADX status byte, or -1 */
    int      adx1;      /* channel 1's ADX status byte, or -1 */
    int      cur_ch;    /* sndmgr+0x78: the game's current channel */
    int      on_carrier;/* the carrier stream last opened as a custom file */
    uint32_t mission;   /* the flow's mission now */
    double   now;
};

static inline void custom_handback_arm(struct custom_handback *hb,
                                       uint32_t resume_id, int resume_valid,
                                       uint32_t fire_seq, uint32_t fire_mission,
                                       double now)
{
    hb->active = 1;
    hb->resume_id = resume_id;
    hb->resume_valid = resume_valid;
    hb->fire_seq = fire_seq;
    hb->fire_mission = fire_mission;
    hb->fire_at = now;
    hb->current_seen = 0;
    hb->sounded = 0;
    hb->carrier_ch = -1;
    hb->drop = CUSTOM_HANDBACK_DROP_NONE;
}

static inline int custom_handback_drop(struct custom_handback *hb, int why)
{
    hb->active = 0;
    hb->drop = why;
    return CUSTOM_HANDBACK_ACT_DROP;
}

static inline int custom_handback_sounding(int adx)
{
    return adx == CUSTOM_HANDBACK_ADX_PLAY || adx == CUSTOM_HANDBACK_ADX_DECEND;
}

/* Advance the machine one step. Returns an action; on FIRE the
 * resume id is written to *fire_id. Terminal actions (FIRE, DROP)
 * deactivate the machine. */
static inline int custom_handback_step(struct custom_handback *hb,
                                       const struct custom_handback_facts *f,
                                       uint32_t *fire_id)
{
    int ended, stopped, sounding;

    if (!hb->active) return CUSTOM_HANDBACK_ACT_NONE;

    /* The area (or the mission inside it) moved on: the game's own
     * entry machinery owns the music from here. */
    if (f->mission != hb->fire_mission)
        return custom_handback_drop(hb, CUSTOM_HANDBACK_DROP_MISSION);

    /* The watcher published a different real id after our fire:
     * the game (or a newer pick through the game's changer) chose
     * something else. Its choice stands. */
    if (f->now_seq != hb->fire_seq
     && f->now_id != CUSTOM_HANDBACK_NONE_ID
     && f->now_id != CUSTOM_HANDBACK_CARRIER)
        return custom_handback_drop(hb, CUSTOM_HANDBACK_DROP_GAME_CHANGED);

    /* The carrier is current once either the watcher has published
     * it or the manager's own current field holds it. (The staged
     * fast path shows in +0xB8 first; that alone is not current.) */
    if (f->now_id == CUSTOM_HANDBACK_CARRIER
     || f->id9c == CUSTOM_HANDBACK_CARRIER)
        hb->current_seen = 1;

    /* The channel the carrier is on, taken for as long as the manager
     * holds it current: a second custom can move to the other one. */
    if (f->id9c == CUSTOM_HANDBACK_CARRIER
     && (f->cur_ch == 0 || f->cur_ch == 1))
        hb->carrier_ch = f->cur_ch;

    /* Once the carrier has been confirmed current, the manager's
     * current field moving to a different real id is a game change
     * the watcher has not published yet -- the same verdict. */
    if (hb->current_seen
     && f->id9c != CUSTOM_HANDBACK_NONE_ID
     && f->id9c != CUSTOM_HANDBACK_CARRIER)
        return custom_handback_drop(hb, CUSTOM_HANDBACK_DROP_GAME_CHANGED);

    sounding = custom_handback_sounding(f->adx0)
            || custom_handback_sounding(f->adx1);
    if (sounding && (hb->current_seen || f->idb8 == CUSTOM_HANDBACK_CARRIER))
        hb->sounded = 1;

    /* The stream sounding on the carrier is not a custom file any
     * more: the game re-took its own set stream. What plays is the
     * game's business again. */
    if (hb->current_seen && hb->sounded && !f->on_carrier)
        return custom_handback_drop(hb, CUSTOM_HANDBACK_DROP_CARRIER_TAKEN);

    /* Ended or stopped is the carrier's own channel's to say. Only when
     * that channel was never learned does either one count. */
    if (hb->carrier_ch >= 0) {
        int adx = hb->carrier_ch ? f->adx1 : f->adx0;
        ended = adx == CUSTOM_HANDBACK_ADX_PLAYEND;
        stopped = adx == CUSTOM_HANDBACK_ADX_STOP;
    } else {
        ended = (f->adx0 == CUSTOM_HANDBACK_ADX_PLAYEND
              || f->adx1 == CUSTOM_HANDBACK_ADX_PLAYEND);
        stopped = (f->adx0 == CUSTOM_HANDBACK_ADX_STOP
                || f->adx1 == CUSTOM_HANDBACK_ADX_STOP);
    }

    /* The natural end: a handle played through to PLAYEND, nothing
     * is still sounding, and the game has committed the end by
     * clearing its current id. Re-fire what was playing before --
     * or, when nothing was, let the silence stand as the game's
     * own prior state. */
    if (hb->current_seen && hb->sounded && ended && !sounding
     && f->id9c == CUSTOM_HANDBACK_NONE_ID
     /* review 4: another id already staged on the fast path is a game
      * or player change in flight, not the custom's end */
     && (f->idb8 == CUSTOM_HANDBACK_NONE_ID || f->idb8 == CUSTOM_HANDBACK_CARRIER)) {
        if (!hb->resume_valid)
            return custom_handback_drop(hb, CUSTOM_HANDBACK_DROP_NO_TARGET);
        if (fire_id) *fire_id = hb->resume_id;
        hb->active = 0;
        return CUSTOM_HANDBACK_ACT_FIRE;
    }

    /* The current id is cleared and nothing played through: the
     * game stopped the music itself (its stop path clears the id
     * with the handle forced to stopped). No hand-back; a stop is
     * a choice. */
    if (hb->current_seen && f->id9c == CUSTOM_HANDBACK_NONE_ID
     && !ended && !sounding && stopped)
        return custom_handback_drop(hb, CUSTOM_HANDBACK_DROP_GAME_STOPPED);

    /* The fire never landed: the carrier never became current, was
     * never even staged, and nothing is sounding past the grace
     * window. The pick's dead-open shape stands. */
    if (!hb->current_seen && f->idb8 != CUSTOM_HANDBACK_CARRIER
     && !sounding && f->now - hb->fire_at > CUSTOM_HANDBACK_NEVER_CURRENT_S)
        return custom_handback_drop(hb, CUSTOM_HANDBACK_DROP_NEVER_CURRENT);

    return CUSTOM_HANDBACK_ACT_NONE;
}

/* Is a terminal outcome the custom's own natural end? Only two
 * are: the fire (what was playing before comes back) and the
 * no-target drop (nothing was playing; the silence stood). The
 * machine reaches both only from the PLAYEND branch above --
 * the file finished on its own. Every other drop is the game
 * taking its music back (a change, a stop, a mission moving
 * on), and no other consumer may answer those. The auto-draw's
 * wiring reads this table and tests/custom_handback pins it,
 * so the mapping cannot drift from the machine. */
static inline int custom_handback_natural_end(int act, int drop)
{
    return act == CUSTOM_HANDBACK_ACT_FIRE
        || (act == CUSTOM_HANDBACK_ACT_DROP
            && drop == CUSTOM_HANDBACK_DROP_NO_TARGET);
}

#endif /* JSRF_CUSTOM_HANDBACK_H */
