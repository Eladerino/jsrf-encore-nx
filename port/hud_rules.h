/* The HUD catches' decisions (port/recomp_manual.c) as pure functions of
 * what a catch read, so they can be checked on a computer
 * (tests/hud_pieces). Each one leans toward the game's own piece: when
 * what was read does not hold together, the catch calls the game's draw
 * through and the overlay draws nothing in its place.
 *
 * The node offsets these read are the PAL disc's, from ReJet's HUD notes
 * (Rossybergg), and are still to be confirmed on this disc by a logged
 * session; the checks against the game's own counts below are what keep
 * a wrong offset from showing a wrong number. */
#ifndef JSRF_HUD_RULES_H
#define JSRF_HUD_RULES_H

#include <stdint.h>
#include <string.h>

/* ---- the graffiti soul popup, "GET No. N" -------------------------------- */

/* Its state: 3 while it holds, 5 while it fades, 6 once it is done. */
#define HUD_SOUL_FADING 5u
#define HUD_SOUL_DONE   6u

/* The game keeps 256 souls (0x100 bits in its save, counted from 0), so
 * its popup can say 1 to 256; the ones it hands out run to 140. */
#define HUD_SOUL_LAST   256u

/* The number is taken only when the game's own count agrees: stat 0xB is
 * the last soul found, counted from 0, and the popup shows it counted
 * from 1. A number read where the field is not fails this. found < 0:
 * the count could not be read, so nothing is taken. */
static inline int hud_soul_confirmed(uint32_t no, uint32_t state, int32_t found)
{
    return found >= 0 && no >= 1u && no <= HUD_SOUL_LAST && (uint32_t)found + 1u == no
        && state <= HUD_SOUL_DONE;
}

/* The popup's fade as 0..1. The notes give it as 0..255; until a session
 * names its form on this disc it is read as an integer or a float in that
 * range, or as a float 0..1. Anything else is not a fade and reads as
 * fully shown, so a wrong guess can never hide the number: that includes
 * a float under a millionth, which is what a guest pointer or a small
 * count looks like when read as a float, never a fade a game would keep. */
static inline float hud_soul_alpha(uint32_t raw)
{
    float f;
    if (raw <= 255u) return (float)raw / 255.0f;
    memcpy(&f, &raw, sizeof f);
    if (f >= 1e-6f && f <= 1.0f) return f;
    if (f > 1.0f && f <= 255.0f) return f / 255.0f;
    return 1.0f;
}

/* How far ours has faded out, 0..1. Only the popup's own fade moves it:
 * before that ours is fully shown, whatever the fade field holds. */
static inline float hud_soul_out(uint32_t state, uint32_t fade_raw)
{
    return state == HUD_SOUL_FADING ? 1.0f - hud_soul_alpha(fade_raw) : 0.0f;
}

/* Ours shows from the popup's first confirmed frame until its fade ends:
 * while its draw is being seen, and before the fade even when the draw
 * goes unseen for a moment (the pickup's camera spin), up to 3 s. */
static inline int hud_soul_shown(int confirmed, uint32_t state, double since_seen)
{
    if (!confirmed || state >= HUD_SOUL_DONE) return 0;
    if (since_seen < 0.15) return 1;
    return state < HUD_SOUL_FADING && since_seen < 3.0;
}

/* Why a popup is the game's own and not ours, for the log: the first of
 * these that holds. deck: ours can draw. alone: one player. */
static inline const char *hud_soul_why(uint32_t no, uint32_t state, int32_t found,
                                       int deck, int alone)
{
    if (!deck)                              return "Classic, or our HUD can't draw";
    if (!alone)                             return "a second player";
    if (no < 1u || no > HUD_SOUL_LAST)      return "not a soul's number";
    if (state > HUD_SOUL_DONE)              return "not a state it has";
    if (found < 0)                          return "the game's count wasn't there to read";
    if ((uint32_t)found + 1u != no)         return "the game's count says another soul";
    return "none found";
}

/* What the log has said of the popups drawing now, so each soul caught
 * gets one line, and one more only if it changes hands between ours and
 * the game's. A popup is forgotten once it is done or 3 s unseen, and one
 * number never gets more than HUD_SOUL_LINES of them. */
#define HUD_SOUL_LINES 4
typedef struct {
    struct { uint32_t node, no; int ours, lines; double seen; } p[4];
} HudSoulSaid;

/* The popup at node, drawing with this number: 1 when it wants a line. A
 * popup with no number has caught nothing yet. */
static inline int hud_soul_say(HudSoulSaid *h, uint32_t node, uint32_t no,
                               uint32_t state, int ours, double now)
{
    int i, at = -1, old = 0;
    if (!node || !no) return 0;
    for (i = 0; i < 4; i++) {
        if (h->p[i].node == node) { at = i; break; }
        if (!h->p[i].node || (h->p[old].node && h->p[i].seen < h->p[old].seen)) old = i;
    }
    if (state == HUD_SOUL_DONE) {
        if (at >= 0) h->p[at].node = 0;
        return 0;
    }
    if (at < 0 || h->p[at].no != no || now - h->p[at].seen > 3.0) {
        if (at < 0) at = old;
        h->p[at].node = node;
        h->p[at].no = no;
        h->p[at].lines = 0;
        h->p[at].ours = !ours;
    }
    h->p[at].seen = now;
    if (h->p[at].ours == ours || h->p[at].lines >= HUD_SOUL_LINES) return 0;
    h->p[at].ours = ours;
    h->p[at].lines++;
    return 1;
}

/* ---- the item slot and a boost ready --------------------------------------- */

/* The item stat (0xC): -1 nothing, 0 a boost ready, 1-8 a pickup. Any
 * other value is not this stat, and the item counts as unknown. */
static inline int hud_item_plausible(int32_t item) { return item >= -1 && item <= 8; }

/* The slot's state while it spins through the icons after a pickup. */
#define HUD_ITEM_SPIN 8u

/* The game's item slot is left to Deck only while it shows nothing Deck
 * draws in its place: no pickup held, no pickup's spin. A boost ready
 * (item and icon 0) is BOOST! on the deck; a pickup is the game's own
 * slot, since Deck draws none. Every sign of a pickup counts: the slot's
 * state, the icon it shows, and the item stat when it is known. */
static inline int hud_item_slot_idle(uint32_t state, int32_t icon, int item_known, int32_t item)
{
    if (state == HUD_ITEM_SPIN || icon > 0) return 0;
    return !(item_known && item > 0);
}

/* A boost is ready when the item stat says so (0), whatever the cans: a
 * pickup held (1-8) takes the boost's place on the button. Without the
 * stat, the cans as before: a boost costs `cost` of them. */
static inline int hud_boost_ready(int item_known, int32_t item, int32_t cans, int32_t cost)
{
    return item_known ? item == 0 : cans >= cost;
}

/* ---- the area's tags -------------------------------------------------------- */

/* Numbers that could be an area's tags: some spots, no more done than
 * there are. Anything else did not come from a tag count. */
static inline int hud_tags_plausible(int32_t total, int32_t done)
{
    return total >= 1 && total <= 200 && done >= 0 && done <= total;
}

/* The tags popup counts other things sprayed too (the police in a fight,
 * with a total of their own), so its numbers are the area's tags only
 * when its total is the area's, as the game's own summary gave it in
 * this stage, and its count has not gone back (a tag once done stays
 * done; the summary itself may set any count). */
static inline int hud_tags_is_area(int32_t done, int32_t total, int area_known,
                                   int32_t area_total, int32_t area_done)
{
    return area_known && hud_tags_plausible(total, done) && total == area_total
        && done >= area_done;
}

/* ---- the race: timer, place and lap ------------------------------------- */

#define HUD_TIMER_HIDDEN 0x80000000u   /* the timer node's flags: set, it draws nothing */
#define HUD_RACE_MODE 3                /* the timer node's mode in a race */

/* A time the timer could be showing, in seconds, and the node not hidden.
 * The kit draws up to 99:59:99, so anything past that is not a time it
 * could show (nor, on this game's courses, one the game would). */
static inline int hud_timer_ok(float secs, uint32_t flags)
{
    return !(flags & HUD_TIMER_HIDDEN) && secs == secs && secs >= 0.0f && secs < 6000.0f;
}

/* The place and lap nodes hold the number the game shows; the stat getter's
 * own count (8 the place, 9 the lap) may start from 0 or from 1, which a
 * logged race will settle, so it agrees either way. Without the getter's
 * count a node's number is never taken: an offset wrong on this disc then
 * leaves the game's own piece drawing. */
static inline int hud_race_agrees(int32_t shown, int32_t stat)
{
    return shown == stat || shown == stat + 1;
}

static inline int hud_place_ok(int32_t place, int stat_known, int32_t stat)
{
    return place >= 1 && place <= 8 && stat_known && hud_race_agrees(place, stat);
}

static inline int hud_lap_ok(int32_t lap, int32_t laps, int stat_known, int32_t stat)
{
    return laps >= 1 && laps <= 9 && lap >= 1 && lap <= laps && stat_known
        && hud_race_agrees(lap, stat);
}

/* ---- LEFT: the area's remaining tags ----------------------------------- */

/* Frames a completion's kick stays suppressed after the total (or the
 * stage) changes: inside the window the count still moves, it just does
 * not kick, so a settling area never flashes. */
#define HUD_LEFT_SUPPRESS 30u

/* The remaining counter's state, fed one frame of the registry's pair
 * at a time. The number shown is always the pair as read; the machine
 * only decides when a pair may be shown. A stage's total is shown once
 * two consecutive frames agree on it (an area change can never file
 * the last area's number under the new one); a done read against a
 * steady total is shown at once, so a completion moves LEFT on its own
 * frame; a reading that cannot be a count (done past the total, or a
 * total that was shown and is gone) hides the counter and is reported
 * once per episode. A stage with no spots shows nothing. */
typedef struct {
    int stage;            /* the stage the candidate belongs to; -2 none */
    int32_t cand_total;   /* the total the agreement is counting */
    unsigned agree;       /* consecutive frames on that total */
    int show;             /* the counter is up */
    int32_t total, done;  /* the pair shown, while show */
    unsigned suppress;    /* frames of kick suppression left */
    int bad;              /* inside a reading that cannot be a count */
    unsigned long frame;  /* frames read so far */
} hud_left;

/* hud_left_frame's event: a bad episode started this frame (log once). */
#define HUD_LEFT_LOG_BAD 1

static inline int hud_left_frame(hud_left *L, int stage, int32_t total, int32_t done)
{
    int ev = 0;
    int bad = done < 0 || done > total || (total == 0 && L->show);
    L->frame++;
    if (L->suppress) L->suppress--;
    if (bad) {
        if (!L->bad) ev |= HUD_LEFT_LOG_BAD;
        L->bad = 1;
        L->show = 0;
        L->agree = 0;
        L->cand_total = -1;
        L->stage = stage;
        return ev;
    }
    L->bad = 0;
    if (total == 0) {          /* no spots here, or not loaded yet */
        L->show = 0;
        L->agree = 0;
        L->cand_total = 0;
        L->stage = stage;
        return ev;
    }
    if (stage != L->stage || total != L->cand_total) {
        /* a new stage, or its total moved: hold the counter until the
         * total agrees with itself on the next frame, and keep kicks
         * quiet while the area settles */
        L->stage = stage;
        L->cand_total = total;
        L->agree = 1;
        L->show = 0;
        L->suppress = HUD_LEFT_SUPPRESS;
        return ev;
    }
    if (L->agree < 2) L->agree++;
    if (L->agree >= 2) {
        L->show = 1;
        L->total = total;
        L->done = done;
    }
    return ev;
}

/* What is left, while the counter is up: total - done, from the pair
 * read this frame, never from anywhere else. */
static inline int32_t hud_left_value(const hud_left *L)
{
    return L->show ? L->total - L->done : 0;
}

/* A completion may kick the counter only while it is up and the area
 * has settled. Inside the suppression window the number still moves
 * (the next frame's read shows it); it just does not kick. */
static inline int hud_left_kick(const hud_left *L)
{
    return L->show && L->suppress == 0;
}

/* The last player completion, as the wrap on the game's completion
 * call recorded it: the pair the game published for it, and the frame
 * the counter's own count had reached. A popup is that completion's
 * only while its pair is the stamp's, the stamp is fresh and
 * unconsumed, and the popup's life did not begin long before it (a
 * life already running when the stamp lands was rebuilt by the
 * completion in place; its first frame is the earlier one, which the
 * same bound admits). Consumed by the first popup it names, so a
 * second popup with the same numbers is not the player's. */
typedef struct {
    int valid, consumed;
    int32_t done, total;
    unsigned long frame;
} hud_left_stamp;

#define HUD_LEFT_STAMP_FRAMES 90ul   /* a stamp lives a second and a half */

static inline int hud_left_popup_is_player(hud_left_stamp *st, int32_t done, int32_t total,
                                           unsigned long life_frame, unsigned long now_frame)
{
    if (!st->valid || st->consumed) return 0;
    if (done != st->done || total != st->total) return 0;
    if (now_frame < st->frame || now_frame - st->frame > HUD_LEFT_STAMP_FRAMES) return 0;
    if (life_frame > st->frame + 4) return 0;   /* this life began after the stamp's popup */
    st->consumed = 1;
    return 1;
}

/* ---- the game's own mission banner ---------------------------------------
 * The text box draw (0xF8130) puts up every window the game shows; the
 * mission's is the one whose style word carries the banner bit, and the
 * draw itself draws only while the box's state is 2..7 (its own early-out
 * range, read in its generated code). In Deck the Encore banner and the
 * corner strip carry the objective, so the game's own draw of it stands
 * down -- but only when the box is provably showing that objective: the
 * text typed so far in the box, cleaned of the text box's own codes the
 * way phone_goal.h cleans the runner's string, must be the start of the
 * line the mission reader published. Anything else -- a talk box (no
 * banner bit), a different banner, a line that does not match -- calls
 * through untouched, and in Classic nothing is stood down at all. */

#define HUD_BANNER_STYLE 0x40000000u   /* the style word's banner bit (node +0x48) */

/* Clean one raw line of the text box's text the way phone_goal_read
 * cleans the runner's (port/phone_goal.h): $x/$y/$c codes dropped with
 * their digits ($c takes one digit, as the game's own cleaner has it),
 * $n a space, other $ letters dropped, control characters folded to
 * spaces, runs of spaces collapsed, the ends trimmed. 0 on a byte
 * outside plain ASCII or a line too long for out: the caller reads both
 * as "not the objective's line" and calls the draw through. */
static inline int hud_banner_clean(char *out, size_t cap, const char *src)
{
    size_t n = 0;
    int space = 1, code = 0;
    if (!cap) return 0;
    for (; *src; src++) {
        uint8_t c = (uint8_t)*src;
        if (code == '$') {
            code = c == 'x' || c == 'y' || c == 'c' ? c : 0;
            if (c >= 'a' && c <= 'z') { if (c != 'n') continue; c = ' '; }
        } else if (code && c >= '0' && c <= '9') {
            if (code == 'c') code = 0;
            continue;
        } else code = 0;
        if (c == '$') { code = '$'; continue; }
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        if (c < 0x20 || c > 0x7E) return 0;
        if (c == ' ') {
            if (space) continue;
            space = 1;
        } else space = 0;
        if (n + 1 >= cap) return 0;
        out[n++] = (char)c;
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    return 1;
}

/* 1 when the box's typed-so-far text is the objective being shown: the
 * cleaned typed text is the start of the reader's line, with at least
 * one character of it up. goal is the reader's current line (already
 * cleaned by the reader), "" for none; typed is the box's raw buffer. */
static inline int hud_banner_is_objective(const char *goal, const char *typed)
{
    char clean[200];
    size_t n;
    if (!goal || !typed || !goal[0]) return 0;
    if (!hud_banner_clean(clean, sizeof clean, typed)) return 0;
    n = strlen(clean);
    return n > 0 && strncmp(goal, clean, n) == 0;
}

/* The stand-down itself: ours is Deck (hud_skip_style), or the HUD
 * hidden, which leaves the game's pieces out on the same terms as the
 * other catches; then the banner style bit, the state inside the range
 * the draw itself draws in, and the box proven to be showing the
 * objective. Every term is needed; any one missing calls through. */
static inline int hud_banner_skip(int ours, uint32_t style, uint32_t state, int objective)
{
    return ours && (style & HUD_BANNER_STYLE) != 0 && state >= 2u && state <= 7u && objective;
}

#endif
