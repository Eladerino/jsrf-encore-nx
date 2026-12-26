/* cutscene_music.h -- the music a cutscene stopped comes back.
 *
 * A track plays -- the player's pick, or the area's own music. A
 * cutscene begins, and the game's own stop path takes the music
 * away: sub_001165D0 forces the ADX status to 0 and writes the
 * sound manager's current-id field (sndmgr+0x9C) to "none" itself.
 * When the scene ends back into the same area, the game's flow
 * often asks for nothing new, so the channel sits silent until the
 * game's next own music change. That is the first item of issue
 * #80, and the reporter sees it in Unleashed too: the stop and the
 * silence after it are the game's own, and no watcher in the port
 * brought the track back at the cutscene's boundary.
 *
 * This machine is that watcher. Out of a cutscene, in play, it
 * remembers what is sounding: the current id, whether it is a
 * custom file riding the carrier, the mix a stand-in id plays
 * with. A cutscene over that pick starts a watch. When the scene
 * ends, the flow is back in play in the same mission, the
 * current-id field is still "none" and no BGM channel is sounding,
 * and the silence has lasted the grace below -- long enough for
 * the game's own next request to land first -- the host side hands
 * the pick back: a plain id through PlayBGM, a custom pick
 * through the custom latch.
 *
 * The game's own choices outrank the watcher at every step, as
 * with the custom hand-back (custom_handback.h) -- whose stand-
 * down on a game stop this does not disturb: the hand-back gives
 * a stopped custom up as the game taking its music away, and this
 * watcher is what brings the pick itself back. A different real
 * id after the scene is the game resuming on its own and ends the
 * watch; a mission change hands the music to the flow that owns
 * the new mission; a pick fired by any other consumer in the same
 * step stands the watch down (the host side drops it).
 *
 * A cutscene may play music of its own. The last real id current
 * while the scene was live is taken as the scene's, and waited
 * out: it is neither a resumption (it is not a different id) nor
 * the silence (it is still current, or still sounding), so the
 * watch resolves only once the scene's own teardown has cleared
 * it and the silence that follows has lasted the grace.
 *
 * The machine is pure: the host side (recomp_manual.c) reads the
 * guest fields into the facts struct each flow step and carries
 * out the one action the machine returns. tests/cutscene_music
 * drives it without the game.
 */
#ifndef JSRF_CUTSCENE_MUSIC_H
#define JSRF_CUTSCENE_MUSIC_H

#include <stdint.h>

#define CUTSCENE_MUSIC_NONE_ID 0xFFFFFFFFu   /* the game's "no current id" */

/* How long the silence after a cutscene must last before the
 * watcher calls it the cutscene's doing: a next request the game
 * means to make lands well inside this. */
#define CUTSCENE_MUSIC_GRACE_S 1.0

/* How long after a cutscene's end the return is still the
 * cutscene's business. Past this the watch is given up: the flow
 * went somewhere that takes longer than a return to play, and
 * its silence is its own. */
#define CUTSCENE_MUSIC_WINDOW_S 10.0

enum cutscene_music_action {
    CUTSCENE_MUSIC_ACT_NONE = 0,
    CUTSCENE_MUSIC_ACT_FIRE,   /* re-fire the remembered pick now */
    CUTSCENE_MUSIC_ACT_DROP    /* give the watch up; drop says why */
};

enum cutscene_music_drop {
    CUTSCENE_MUSIC_DROP_NONE = 0,
    CUTSCENE_MUSIC_DROP_GAME_RESUMED, /* a different real id is current again */
    CUTSCENE_MUSIC_DROP_MISSION,      /* the flow's mission moved on */
    CUTSCENE_MUSIC_DROP_LATE,         /* play did not come back inside the window */
    CUTSCENE_MUSIC_DROP_PICK_FIRED    /* a pick fired in the same step (host-set) */
};

struct cutscene_music {
    /* The remembered pick: what was sounding in play, out of a
     * cutscene, at the last step that had something sounding. */
    int      have_pick;
    uint32_t pick_id;      /* the game's current id; the carrier for a custom pick */
    int      pick_custom;  /* the pick is a custom file on the carrier */
    int      pick_mix;     /* the mix override the pick plays with, 0 for none */
    uint32_t pick_mission; /* the flow's mission while the pick sounded */
    /* The watch over one cutscene. */
    int      watching;
    uint32_t scene_id;     /* the last real id current while the scene was live */
    double   scene_last;   /* when the scene last read live */
    int      drop;         /* enum cutscene_music_drop, once dropped */
};

/* One step's worth of guest state, read by the host side. The ADX
 * fields are -1 when the handle could not be read this step; the
 * machine judges nothing on an unreadable handle beyond its not
 * sounding. */
struct cutscene_music_facts {
    int      scene_live;   /* a cutscene task updated within the fence window */
    int      in_play;      /* the flow gate the music consumers use */
    uint32_t id9c;         /* sndmgr+0x9C: the game's current-id field */
    int      adx0, adx1;   /* the BGM channels' ADX status bytes, -1 unread */
    int      cur_custom;   /* the current id is the carrier, a custom file on it */
    int      cur_mix;      /* the mix override the current id plays with, 0 none */
    uint32_t mission;      /* the flow's mission now */
    double   now;
};

/* A BGM channel sounding: playing, or finishing its decode. The
 * other statuses (stopped, played to the end) are not sound. */
static inline int cutscene_music_sounding(const struct cutscene_music_facts *f)
{
    return f->adx0 == 3 || f->adx0 == 4 || f->adx1 == 3 || f->adx1 == 4;
}

static inline enum cutscene_music_action cutscene_music_drop(struct cutscene_music *cm, int why)
{
    cm->watching = 0;
    cm->drop = why;
    return CUTSCENE_MUSIC_ACT_DROP;
}

static inline enum cutscene_music_action cutscene_music_step(struct cutscene_music *cm,
                                                             const struct cutscene_music_facts *f,
                                                             uint32_t *fire_id)
{
    if (f->scene_live) {
        /* The pick freezes as it was. The scene's own music, if
         * any, is remembered only to be waited out afterwards. */
        if (cm->have_pick && !cm->watching) {
            cm->watching = 1;
            cm->scene_id = CUTSCENE_MUSIC_NONE_ID;
            cm->drop = CUTSCENE_MUSIC_DROP_NONE;
        }
        if (cm->watching) {
            cm->scene_last = f->now;
            if (f->id9c != CUTSCENE_MUSIC_NONE_ID) cm->scene_id = f->id9c;
        }
        return CUTSCENE_MUSIC_ACT_NONE;
    }
    if (!cm->watching) {
        /* In play with something sounding: that is the pick to
         * remember, refreshed every step, so a change of track
         * outside a cutscene is the pick the next cutscene keeps. */
        if (f->in_play && f->id9c != CUTSCENE_MUSIC_NONE_ID) {
            cm->have_pick = 1;
            cm->pick_id = f->id9c;
            cm->pick_custom = f->cur_custom;
            cm->pick_mix = f->cur_mix;
            cm->pick_mission = f->mission;
        }
        return CUTSCENE_MUSIC_ACT_NONE;
    }
    /* The scene is over; the watch resolves here. */
    if (f->mission != cm->pick_mission)
        return cutscene_music_drop(cm, CUTSCENE_MUSIC_DROP_MISSION);
    if (f->now - cm->scene_last > CUTSCENE_MUSIC_WINDOW_S)
        return cutscene_music_drop(cm, CUTSCENE_MUSIC_DROP_LATE);
    if (f->id9c != CUTSCENE_MUSIC_NONE_ID && f->id9c != cm->scene_id)
        return cutscene_music_drop(cm, CUTSCENE_MUSIC_DROP_GAME_RESUMED);
    if (!f->in_play)
        return CUTSCENE_MUSIC_ACT_NONE;
    if (f->id9c != CUTSCENE_MUSIC_NONE_ID)
        return CUTSCENE_MUSIC_ACT_NONE;   /* the scene's own music, not yet taken away */
    if (cutscene_music_sounding(f))
        return CUTSCENE_MUSIC_ACT_NONE;   /* a fade still sounding */
    if (f->now - cm->scene_last < CUTSCENE_MUSIC_GRACE_S)
        return CUTSCENE_MUSIC_ACT_NONE;
    cm->watching = 0;
    if (fire_id) *fire_id = cm->pick_id;
    return CUTSCENE_MUSIC_ACT_FIRE;
}

#endif
