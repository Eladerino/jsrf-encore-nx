/* Run with: python tests/cutscene_music/run.py
 *
 * The cutscene music watcher (port/cutscene_music.h) without the
 * game: a cutscene that stops the player's track hands it back
 * when the scene ends into silence; the game resuming on its own,
 * a mission change, or play not coming back each end the watch
 * without a fire; a cutscene's own music is waited out, not
 * mistaken for either the pick or the silence.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cutscene_music.h"

#define NONE_ID CUTSCENE_MUSIC_NONE_ID
#define CARRIER 0x3Cu

static void fail(const char *what)
{
    fprintf(stderr, "FAIL %s\n", what);
    exit(1);
}

static struct cutscene_music_facts facts(int scene_live, int in_play,
                                         uint32_t id9c, int adx0, int adx1,
                                         int cur_custom, int cur_mix,
                                         uint32_t mission, double now)
{
    struct cutscene_music_facts f;
    f.scene_live = scene_live; f.in_play = in_play;
    f.id9c = id9c; f.adx0 = adx0; f.adx1 = adx1;
    f.cur_custom = cur_custom; f.cur_mix = cur_mix;
    f.mission = mission; f.now = now;
    return f;
}

static void step(struct cutscene_music *cm, struct cutscene_music_facts *f,
                 enum cutscene_music_action want, const char *what)
{
    uint32_t fire = 0;
    if (cutscene_music_step(cm, f, &fire) != want) fail(what);
}

/* The pick (id, sounding on channel 0) is heard in play, then a
 * cutscene runs and stops it, then the scene ends into silence. */
static void through_cutscene(struct cutscene_music *cm, uint32_t id,
                             int custom, uint32_t mission)
{
    struct cutscene_music_facts f;
    f = facts(0, 1, id, 3, 0, custom, 0, mission, 10.0);
    step(cm, &f, CUTSCENE_MUSIC_ACT_NONE, "hearing the pick acted");
    if (!cm->have_pick || cm->pick_id != id || cm->pick_custom != custom)
        fail("the pick was not remembered");
    f = facts(1, 1, NONE_ID, 0, 0, 0, 0, mission, 11.0);
    step(cm, &f, CUTSCENE_MUSIC_ACT_NONE, "the cutscene acted");
    if (!cm->watching) fail("the cutscene did not start a watch");
    f = facts(1, 1, NONE_ID, 0, 0, 0, 0, mission, 20.0);
    step(cm, &f, CUTSCENE_MUSIC_ACT_NONE, "the cutscene acted");
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    struct cutscene_music cm;
    struct cutscene_music_facts f;
    uint32_t fire = 0;

    memset(&cm, 0, sizeof cm);
    if (!strcmp(name, "resume")) {
        through_cutscene(&cm, 7, 0, 0x20);
        /* Back in play, still silent, inside the grace: nothing yet. */
        f = facts(0, 1, NONE_ID, 0, 0, 0, 0, 0x20, 20.5);
        step(&cm, &f, CUTSCENE_MUSIC_ACT_NONE, "the grace fired early");
        /* The grace over, the silence still there: the pick returns. */
        f = facts(0, 1, NONE_ID, 0, 0, 0, 0, 0x20, 21.5);
        if (cutscene_music_step(&cm, &f, &fire) != CUTSCENE_MUSIC_ACT_FIRE)
            fail("the silence after the cutscene did not fire");
        if (fire != 7) fail("the wrong id came back");
        if (cm.watching) fail("the watch stayed up after firing");
        printf("resume: a cutscene's silence hands the pick back\n");
    } else if (!strcmp(name, "customresume")) {
        through_cutscene(&cm, CARRIER, 1, 0x20);
        f = facts(0, 1, NONE_ID, 0, 0, 0, 0, 0x20, 21.5);
        if (cutscene_music_step(&cm, &f, &fire) != CUTSCENE_MUSIC_ACT_FIRE)
            fail("the stopped custom did not fire");
        if (fire != CARRIER || !cm.pick_custom)
            fail("the fire lost the custom pick");
        printf("customresume: a stopped custom pick is re-fired as a custom\n");
    } else if (!strcmp(name, "gameresumes")) {
        through_cutscene(&cm, 7, 0, 0x20);
        /* The game's flow asks for a track of its own first. */
        f = facts(0, 1, 9, 3, 0, 0, 0, 0x20, 20.5);
        if (cutscene_music_step(&cm, &f, &fire) != CUTSCENE_MUSIC_ACT_DROP)
            fail("the game's own resumption did not end the watch");
        if (cm.drop != CUTSCENE_MUSIC_DROP_GAME_RESUMED)
            fail("the drop blamed the wrong cause");
        /* And the new track becomes the pick the next cutscene keeps. */
        f = facts(0, 1, 9, 3, 0, 0, 0, 0x20, 21.0);
        step(&cm, &f, CUTSCENE_MUSIC_ACT_NONE, "hearing the new pick acted");
        if (cm.pick_id != 9) fail("the new track was not remembered");
        printf("gameresumes: the game's own next track ends the watch\n");
    } else if (!strcmp(name, "scenemusic")) {
        /* The pick is heard; the cutscene plays music of its own
         * (id 42), which its teardown then takes away. */
        f = facts(0, 1, 7, 3, 0, 0, 0, 0x20, 10.0);
        step(&cm, &f, CUTSCENE_MUSIC_ACT_NONE, "hearing the pick acted");
        f = facts(1, 1, 42, 3, 0, 0, 0, 0x20, 11.0);
        step(&cm, &f, CUTSCENE_MUSIC_ACT_NONE, "the scene's music acted");
        f = facts(1, 1, 42, 3, 0, 0, 0, 0x20, 20.0);
        step(&cm, &f, CUTSCENE_MUSIC_ACT_NONE, "the scene's music acted");
        /* Just ended: the scene's id still current, still sounding.
         * Neither a resumption nor the silence: the watch waits. */
        f = facts(0, 1, 42, 3, 0, 0, 0, 0x20, 20.5);
        step(&cm, &f, CUTSCENE_MUSIC_ACT_NONE, "the scene's music ended the watch");
        /* Teardown done, silence past the grace: the pick returns. */
        f = facts(0, 1, NONE_ID, 0, 0, 0, 0, 0x20, 21.5);
        if (cutscene_music_step(&cm, &f, &fire) != CUTSCENE_MUSIC_ACT_FIRE)
            fail("the pick did not come back after the scene's music");
        if (fire != 7) fail("the scene's music came back instead of the pick");
        printf("scenemusic: a cutscene's own music is waited out\n");
    } else if (!strcmp(name, "mission")) {
        through_cutscene(&cm, 7, 0, 0x20);
        f = facts(0, 1, NONE_ID, 0, 0, 0, 0, 0x21, 20.5);
        if (cutscene_music_step(&cm, &f, &fire) != CUTSCENE_MUSIC_ACT_DROP)
            fail("a mission change did not end the watch");
        if (cm.drop != CUTSCENE_MUSIC_DROP_MISSION)
            fail("the drop blamed the wrong cause");
        printf("mission: a mission change hands the music to the game\n");
    } else if (!strcmp(name, "nopick")) {
        /* Silence before the cutscene too: nothing to bring back. */
        f = facts(0, 1, NONE_ID, 0, 0, 0, 0, 0x20, 10.0);
        step(&cm, &f, CUTSCENE_MUSIC_ACT_NONE, "silence acted");
        f = facts(1, 1, NONE_ID, 0, 0, 0, 0, 0x20, 11.0);
        step(&cm, &f, CUTSCENE_MUSIC_ACT_NONE, "the cutscene acted");
        if (cm.watching) fail("a watch started over silence");
        f = facts(0, 1, NONE_ID, 0, 0, 0, 0, 0x20, 21.5);
        step(&cm, &f, CUTSCENE_MUSIC_ACT_NONE, "the silence fired");
        printf("nopick: silence before a cutscene stays silence after it\n");
    } else if (!strcmp(name, "late")) {
        through_cutscene(&cm, 7, 0, 0x20);
        /* Play does not come back (a long load): inside the window
         * the watch waits; past it, it gives up. */
        f = facts(0, 0, NONE_ID, 0, 0, 0, 0, 0x20, 25.0);
        step(&cm, &f, CUTSCENE_MUSIC_ACT_NONE, "the wait inside the window acted");
        f = facts(0, 0, NONE_ID, 0, 0, 0, 0, 0x20, 31.0);
        if (cutscene_music_step(&cm, &f, &fire) != CUTSCENE_MUSIC_ACT_DROP)
            fail("the watch outlived its window");
        if (cm.drop != CUTSCENE_MUSIC_DROP_LATE)
            fail("the drop blamed the wrong cause");
        printf("late: play that does not come back ends the watch\n");
    } else if (!strcmp(name, "fading")) {
        through_cutscene(&cm, 7, 0, 0x20);
        /* The id field is clear but a channel is still finishing:
         * not silence yet, however long it takes. */
        f = facts(0, 1, NONE_ID, 4, 0, 0, 0, 0x20, 22.0);
        step(&cm, &f, CUTSCENE_MUSIC_ACT_NONE, "a sounding fade fired");
        f = facts(0, 1, NONE_ID, 0, 0, 0, 0, 0x20, 22.5);
        if (cutscene_music_step(&cm, &f, &fire) != CUTSCENE_MUSIC_ACT_FIRE)
            fail("the settled silence did not fire");
        if (fire != 7) fail("the wrong id came back");
        printf("fading: a channel still finishing is not silence\n");
    } else {
        fprintf(stderr, "no case %s\n", name);
        return 1;
    }
    return 0;
}
