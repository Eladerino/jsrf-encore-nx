/* Run with: python tests/custom_handback/run.py
 *
 * The custom track's hand-back (port/custom_handback.h) without the
 * game: a non-looping custom that plays through hands the music
 * back to the id that was current before it, a game change or stop
 * cancels the hand-back, a looping custom never triggers it, and a
 * second pick supersedes the first pick's target.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "custom_handback.h"

#define CARRIER CUSTOM_HANDBACK_CARRIER
#define NONE_ID CUSTOM_HANDBACK_NONE_ID

static void fail(const char *what)
{
    fprintf(stderr, "FAIL %s\n", what);
    exit(1);
}

static struct custom_handback_facts facts(uint32_t now_id, uint32_t now_seq,
                                          uint32_t id9c, uint32_t idb8,
                                          int adx0, int adx1, int on_carrier,
                                          uint32_t mission, double now)
{
    struct custom_handback_facts f;
    f.now_id = now_id; f.now_seq = now_seq;
    f.id9c = id9c; f.idb8 = idb8;
    f.adx0 = adx0; f.adx1 = adx1;
    f.cur_ch = 0;
    f.on_carrier = on_carrier;
    /* No jingle, and both channels at full gain with no fade
     * running: the pre-episode world every older case lives in.
     * The jingle cases set these fields after building. */
    f.jingle_busy = 0;
    f.gain0 = 1.0f; f.gain1 = 1.0f;
    f.fade0_on = 0; f.fade1_on = 0;
    f.fade0_to = 0.0f; f.fade1_to = 0.0f;
    f.mission = mission; f.now = now;
    return f;
}

static void arm(struct custom_handback *hb, uint32_t resume, int valid,
                uint32_t seq, uint32_t mission, double now)
{
    memset(hb, 0, sizeof *hb);
    custom_handback_arm(hb, resume, valid, seq, mission, now);
}

/* The carrier becomes current and sounds on channel 0. */
static void step_current(struct custom_handback *hb, uint32_t seq,
                         uint32_t mission, double now)
{
    struct custom_handback_facts f =
        facts(CARRIER, seq + 1, CARRIER, NONE_ID, 3, 0, 1, mission, now);
    uint32_t fire = 0;
    if (custom_handback_step(hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
        fail("becoming current acted");
    if (!hb->active || !hb->current_seen || !hb->sounded)
        fail("current/sounded did not latch");
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    struct custom_handback hb;
    uint32_t fire = 0;

    if (!strcmp(name, "refire")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        /* The file plays through: PLAYEND on its handle, the game
         * commits the end by clearing its current id. */
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 5, 0, 1, 0x20, 95.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_FIRE)
            fail("the end did not fire the hand-back");
        if (fire != 7) fail("the hand-back fired the wrong id");
        if (hb.active) fail("the machine stayed armed after firing");
        printf("refire: end of the custom re-fires the id before it\n");
    } else if (!strcmp(name, "gamechange")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        /* The game starts a mission track over the custom. */
        f = facts(9, 102, 9, NONE_ID, 3, 0, 1, 0x20, 5.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_DROP)
            fail("a game change did not drop the arm");
        if (hb.drop != CUSTOM_HANDBACK_DROP_GAME_CHANGED)
            fail("the drop blamed the wrong cause");
        printf("gamechange: the game's own change cancels the hand-back\n");
    } else if (!strcmp(name, "looping")) {
        int i;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        /* An hour of the carrier sounding, id current throughout:
         * a looping file's whole life, and no step may act. */
        for (i = 0; i < 3600; i++) {
            struct custom_handback_facts f = facts(
                CARRIER, 101, CARRIER, NONE_ID, 3, 0, 1, 0x20, 1.0 + i);
            if (custom_handback_step(&hb, &f, &fire)
                    != CUSTOM_HANDBACK_ACT_NONE)
                fail("a looping custom triggered the machine");
        }
        if (!hb.active) fail("a looping custom disarmed the machine");
        printf("looping: a looping custom never triggers the hand-back\n");
    } else if (!strcmp(name, "supersede")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        /* A second pick fires; the host glue re-arms with the
         * chained target (what played before both customs). */
        custom_handback_arm(&hb, 7, 1, 140, 0x20, 10.0);
        step_current(&hb, 140, 0x20, 10.1);
        /* It is promoted on the other channel, the first one's fade
         * done: the arm follows it there. */
        f = facts(CARRIER, 141, CARRIER, NONE_ID, 0, 3, 1, 0x20, 11.0);
        f.cur_ch = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the second pick's promotion acted");
        f = facts(CARRIER, 141, NONE_ID, NONE_ID, 0, 5, 1, 0x20, 40.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_FIRE)
            fail("the second pick's end did not fire");
        if (fire != 7) fail("the chain lost the original target");
        printf("supersede: a second pick supersedes, target kept\n");
    } else if (!strcmp(name, "stop")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        /* The game stops the music itself: id cleared, the handle
         * forced to stopped, nothing played through. */
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 0, 0, 1, 0x20, 5.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_DROP)
            fail("a game stop did not drop the arm");
        if (hb.drop != CUSTOM_HANDBACK_DROP_GAME_STOPPED)
            fail("a game stop was misread as an end");
        printf("stop: the game stopping its music is not an end\n");
    } else if (!strcmp(name, "stopother")) {
        struct custom_handback_facts f;
        int ch;
        /* The game stops the custom while the other channel still
         * holds PLAYEND from an old fade or a line of speech: a stop,
         * whichever channel the custom is on. */
        for (ch = 0; ch < 2; ch++) {
            arm(&hb, 7, 1, 100, 0x20, 0.0);
            f = facts(CARRIER, 101, CARRIER, NONE_ID, ch ? 5 : 3, ch ? 3 : 5,
                      1, 0x20, 0.1);
            f.cur_ch = ch;
            if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
                fail("the other channel's end acted under the custom");
            f = facts(CARRIER, 101, NONE_ID, NONE_ID, ch ? 5 : 0, ch ? 0 : 5,
                      1, 0x20, 5.0);
            if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_DROP)
                fail("a stop beside the other channel's end fired");
            if (hb.drop != CUSTOM_HANDBACK_DROP_GAME_STOPPED)
                fail("a stop beside the other channel's end blamed the wrong cause");
        }
        /* The other way about: the custom's own end still fires with
         * the other channel stopped or at its own end. */
        for (ch = 0; ch < 2; ch++) {
            arm(&hb, 7, 1, 100, 0x20, 0.0);
            step_current(&hb, 100, 0x20, 0.1);
            f = facts(CARRIER, 101, NONE_ID, NONE_ID, 5, ch ? 5 : 0, 1, 0x20, 95.0);
            fire = 0;
            if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_FIRE
             || fire != 7)
                fail("the custom's own end did not fire");
        }
        printf("stopother: a stop beside the other channel's end is a stop\n");
    } else if (!strcmp(name, "notarget")) {
        struct custom_handback_facts f;
        arm(&hb, NONE_ID, 0, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 5, 0, 1, 0x20, 30.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_DROP)
            fail("an end with no target acted wrong");
        if (hb.drop != CUSTOM_HANDBACK_DROP_NO_TARGET)
            fail("the no-target end blamed the wrong cause");
        printf("notarget: an end over prior silence resumes nothing\n");
    } else if (!strcmp(name, "nevercurrent")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        /* The open failed: the old id stands, nothing sounds, and
         * the grace window runs out. */
        f = facts(7, 100, 7, NONE_ID, 0, 0, 0, 0x20, 5.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the arm dropped inside its grace window");
        f = facts(7, 100, 7, NONE_ID, 0, 0, 0, 0x20, 11.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_DROP)
            fail("a dead open never dropped");
        if (hb.drop != CUSTOM_HANDBACK_DROP_NEVER_CURRENT)
            fail("the dead open blamed the wrong cause");
        printf("nevercurrent: a fire that never lands is given up\n");
    } else if (!strcmp(name, "mission")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 3, 0, 1, 0x21, 5.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_DROP)
            fail("a mission change did not drop the arm");
        if (hb.drop != CUSTOM_HANDBACK_DROP_MISSION)
            fail("the mission drop blamed the wrong cause");
        printf("mission: a mission change hands the music to the game\n");
    } else if (!strcmp(name, "fading")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        /* The old channel reaches its own end during its fade while
         * the carrier still sounds: not the carrier's end. */
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 3, 5, 1, 0x20, 2.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the old channel's end fired the hand-back");
        /* The carrier ends while the old channel is still fading
         * out: wait for the fade to finish, then fire. */
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 5, 3, 1, 0x20, 30.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the hand-back fired over a sounding channel");
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 5, 0, 1, 0x20, 31.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_FIRE)
            fail("the settled end did not fire");
        if (fire != 7) fail("the fading case fired the wrong id");
        printf("fading: only the carrier's own settled end fires\n");
    } else if (!strcmp(name, "staged")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        /* The fast path staged the carrier in +0xB8, sounding on the
         * standby channel while the old id is still current: past
         * the grace window, the arm must hold, not drop. */
        f = facts(7, 100, 7, CARRIER, 3, 3, 1, 0x20, 20.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("a staged carrier dropped inside its wait");
        if (!hb.active || hb.current_seen)
            fail("the staged state was misread");
        /* Promotion copies the staged id across; then its end is
         * the ordinary one. */
        step_current(&hb, 100, 0x20, 25.0);
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 5, 0, 1, 0x20, 60.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_FIRE)
            fail("the promoted carrier's end did not fire");
        if (fire != 7) fail("the staged case fired the wrong id");
        printf("staged: a staged carrier waits for promotion, then fires\n");
    } else if (!strcmp(name, "stagedother")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        /* The custom plays through, but another track is already
         * staged on the fast path (a pick in flight): no fire. */
        f = facts(CARRIER, 101, NONE_ID, 9, 5, 0, 1, 0x20, 95.0);
        if (custom_handback_step(&hb, &f, &fire) == CUSTOM_HANDBACK_ACT_FIRE)
            fail("an end with another id staged fired the hand-back");
        /* The same end with the carrier itself staged still fires. */
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        f = facts(CARRIER, 101, NONE_ID, CARRIER, 5, 0, 1, 0x20, 95.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_FIRE || fire != 7)
            fail("an end with the carrier staged did not fire");
        printf("stagedother: another id staged at the end does not fire\n");
    } else if (!strcmp(name, "jingleduck")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        /* The clear jingle opens over the custom on channel 0:
         * it sounds on channel 1's handle while channel 0's gain
         * is ducked away. The arm must ride through untouched. */
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 3, 3, 1, 0x20, 20.0);
        f.jingle_busy = 1; f.gain0 = 0.5f;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the jingle's opening acted");
        if (!hb.active || !hb.jingle_seen)
            fail("the episode did not open");
        /* The completion's own mission change lands mid-jingle:
         * deferred, not a drop. */
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 3, 3, 1, 0x21, 25.0);
        f.jingle_busy = 1; f.gain0 = 0.0f;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the mission change inside the episode acted");
        if (!hb.active) fail("the mission change inside the episode dropped");
        /* The jingle clears; the grace runs; the gain is still at
         * the floor with no fade running: the restore never came. */
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 3, 0, 1, 0x21, 28.4);
        f.gain0 = 0.0f;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the jingle's clear acted inside the grace");
        f.now = 29.0;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the judge fired inside the grace");
        f.now = 29.6;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_GAIN)
            fail("the stranded gain was not answered");
        if (!hb.active) fail("the gain answer disarmed the machine");
        if (custom_handback_natural_end(CUSTOM_HANDBACK_ACT_GAIN, hb.drop))
            fail("the gain answer read as a natural end");
        /* The custom plays on and ends on its own much later, in
         * the mission the boundary left behind (re-based, not
         * dropped): the ordinary hand-back still fires. */
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 5, 0, 1, 0x21, 95.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_FIRE)
            fail("the end after the episode did not fire");
        if (fire != 7) fail("the end after the episode fired the wrong id");
        printf("jingleduck: a ducked custom whose restore never lands gets its gain back\n");
    } else if (!strcmp(name, "jingleduckhealed")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 3, 3, 1, 0x20, 20.0);
        f.jingle_busy = 1; f.gain0 = 0.2f;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the jingle's opening acted");
        /* The jingle clears and the game's own restore is already
         * landing: a fade running back toward full, gain still
         * low. The machine must not answer what is not stranded. */
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 3, 0, 1, 0x20, 28.4);
        f.gain0 = 0.0f; f.fade0_on = 1; f.fade0_to = 1.0f;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the jingle's clear acted inside the grace");
        f.now = 29.6;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("a restore already landing was answered");
        if (!hb.active || hb.jingle_seen)
            fail("the healed episode did not close quietly");
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 5, 0, 1, 0x20, 95.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_FIRE)
            fail("the end after the healed episode did not fire");
        if (fire != 7) fail("the healed case fired the wrong id");
        printf("jingleduckhealed: a restore already landing is left alone\n");
    } else if (!strcmp(name, "jingletheft")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        /* The carrier is current on channel 1 -- the jingle's own
         * handle. */
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 0, 3, 1, 0x20, 0.1);
        f.cur_ch = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("becoming current on channel 1 acted");
        if (hb.carrier_ch != 1) fail("the carrier's channel was not learned");
        /* The jingle takes the handle: the stream sounding on it
         * is the jingle now, the id unmoved. */
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 0, 3, 1, 0x20, 20.0);
        f.cur_ch = 1; f.jingle_busy = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the theft acted at its opening");
        if (!hb.jingle_seen) fail("the episode did not open");
        /* The completion's mission change lands mid-jingle. */
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 0, 3, 1, 0x21, 26.7);
        f.cur_ch = 1; f.jingle_busy = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the mission change inside the episode acted");
        /* The jingle ends; the game's end check commits it as the
         * music's end (id cleared, the jingle's PLAYEND on the
         * carrier's handle), and nothing is fired in answer. */
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 0, 5, 1, 0x21, 28.4);
        f.cur_ch = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the stranded end fired inside the grace");
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 0, 0, 1, 0x21, 29.6);
        f.cur_ch = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_FIRE)
            fail("the stranded end did not fire the hand-back");
        if (fire != 7) fail("the theft fired the wrong id");
        if (hb.active) fail("the machine stayed armed after the theft's fire");
        printf("jingletheft: a stolen carrier's stranded end fires the hand-back\n");
    } else if (!strcmp(name, "jingletheftnotarget")) {
        struct custom_handback_facts f;
        arm(&hb, NONE_ID, 0, 100, 0x20, 0.0);
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 0, 3, 1, 0x20, 0.1);
        f.cur_ch = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("becoming current on channel 1 acted");
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 0, 3, 1, 0x20, 20.0);
        f.cur_ch = 1; f.jingle_busy = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the theft acted at its opening");
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 0, 0, 1, 0x20, 28.4);
        f.cur_ch = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the stranded end acted inside the grace");
        f.now = 29.6;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_DROP)
            fail("a stolen end over prior silence acted wrong");
        if (hb.drop != CUSTOM_HANDBACK_DROP_NO_TARGET)
            fail("the stolen no-target end blamed the wrong cause");
        if (!custom_handback_natural_end(CUSTOM_HANDBACK_ACT_DROP, hb.drop))
            fail("the stolen no-target end is not the classifier's natural end");
        printf("jingletheftnotarget: a stolen end over prior silence resumes nothing\n");
    } else if (!strcmp(name, "jinglegamefires")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 0, 3, 1, 0x20, 0.1);
        f.cur_ch = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("becoming current on channel 1 acted");
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 0, 3, 1, 0x20, 20.0);
        f.cur_ch = 1; f.jingle_busy = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the theft acted at its opening");
        /* Inside the episode the game fires its own next track:
         * its choice stands, episode or not. */
        f = facts(9, 103, 9, NONE_ID, 0, 3, 1, 0x21, 24.0);
        f.cur_ch = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_DROP)
            fail("the game's fire inside the episode did not drop");
        if (hb.drop != CUSTOM_HANDBACK_DROP_GAME_CHANGED)
            fail("the game's fire inside the episode blamed the wrong cause");
        printf("jinglegamefires: the game's own fire inside an episode still stands\n");
    } else if (!strcmp(name, "jinglecarriertaken")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 3, 3, 1, 0x20, 20.0);
        f.jingle_busy = 1; f.gain0 = 0.4f;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the jingle's opening acted");
        /* Under the jingle the game re-fires its own SET 01A: by
         * the judge, the carrier stream is the game's own file
         * again and sounding. */
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 3, 0, 0, 0x20, 28.4);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the re-taken carrier acted inside the grace");
        f.now = 29.6;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_DROP)
            fail("the re-taken carrier did not drop");
        if (hb.drop != CUSTOM_HANDBACK_DROP_CARRIER_TAKEN)
            fail("the re-taken carrier blamed the wrong cause");
        printf("jinglecarriertaken: the game's own set stream under a jingle is its business\n");
    } else if (!strcmp(name, "jinglelost")) {
        struct custom_handback_facts f;
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 3, 3, 1, 0x20, 20.0);
        f.jingle_busy = 1;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the jingle's opening acted");
        /* The jingle clears but nothing settles: the id still
         * names the carrier, the stream is neither sounding nor
         * ended. The judge waits, then gives the episode up. */
        f = facts(CARRIER, 101, CARRIER, NONE_ID, 0, 0, 1, 0x20, 21.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the unsettled episode acted inside the grace");
        f.now = 22.5;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_NONE)
            fail("the unsettled episode acted before its timeout");
        f.now = 50.5;
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_DROP)
            fail("the unsettled episode never dropped");
        if (hb.drop != CUSTOM_HANDBACK_DROP_EPISODE_LOST)
            fail("the unsettled episode blamed the wrong cause");
        if (custom_handback_natural_end(CUSTOM_HANDBACK_ACT_DROP, hb.drop))
            fail("the lost episode read as a natural end");
        printf("jinglelost: an episode that never settles is given up\n");
    } else if (!strcmp(name, "naturalend")) {
        struct custom_handback_facts f;
        int d;
        /* The classifier's table, read straight off the enums:
         * the fire and the no-target drop are natural ends; every
         * other terminal is the game taking its music back. */
        if (!custom_handback_natural_end(CUSTOM_HANDBACK_ACT_FIRE,
                                         CUSTOM_HANDBACK_DROP_NONE))
            fail("the fire is not a natural end");
        if (!custom_handback_natural_end(CUSTOM_HANDBACK_ACT_DROP,
                                         CUSTOM_HANDBACK_DROP_NO_TARGET))
            fail("the no-target drop is not a natural end");
        if (custom_handback_natural_end(CUSTOM_HANDBACK_ACT_GAIN,
                                         CUSTOM_HANDBACK_DROP_NONE))
            fail("the gain restore read as a natural end");
        for (d = CUSTOM_HANDBACK_DROP_NONE; d <= CUSTOM_HANDBACK_DROP_NO_TARGET; d++) {
            if (d != CUSTOM_HANDBACK_DROP_NO_TARGET
                && custom_handback_natural_end(CUSTOM_HANDBACK_ACT_DROP, d))
                fail("a game-side drop read as a natural end");
            if (custom_handback_natural_end(CUSTOM_HANDBACK_ACT_NONE, d))
                fail("no action read as a natural end");
        }
        /* And the machine's own terminals agree with the table:
         * drive both natural ends the way the cases above do. */
        arm(&hb, 7, 1, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 5, 0, 1, 0x20, 95.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_FIRE
            || !custom_handback_natural_end(CUSTOM_HANDBACK_ACT_FIRE, hb.drop))
            fail("the machine's fire is not the classifier's natural end");
        arm(&hb, NONE_ID, 0, 100, 0x20, 0.0);
        step_current(&hb, 100, 0x20, 0.1);
        f = facts(CARRIER, 101, NONE_ID, NONE_ID, 5, 0, 1, 0x20, 30.0);
        if (custom_handback_step(&hb, &f, &fire) != CUSTOM_HANDBACK_ACT_DROP
            || hb.drop != CUSTOM_HANDBACK_DROP_NO_TARGET
            || !custom_handback_natural_end(CUSTOM_HANDBACK_ACT_DROP, hb.drop))
            fail("the machine's no-target drop is not the classifier's natural end");
        printf("naturalend: only the fire and the no-target drop read as a natural end\n");
    } else {
        fail("unknown case");
    }
    return 0;
}
