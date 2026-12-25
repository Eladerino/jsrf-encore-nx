/* music_buttons.h -- the two pad buttons the game never reads
 * (master list item 39, first half).
 *
 * On the Xbox pad, Black and White are analog buttons 4 and 5.
 * Encore's pad bridges feed them from the host pad's shoulders
 * (the XInput path maps LEFT_SHOULDER to Black and RIGHT_SHOULDER
 * to White; the SDL paths land on the same two slots), which is
 * why the master list names them L and R. The game itself never
 * reads either slot, so in play they are free: Black steps the
 * music to the next track (the menu's NEXT TRACK, through the
 * same latch a menu pick uses), and White takes the HUD off the
 * screen and brings it back.
 *
 * The decision is this pure state machine (tests/music_buttons):
 * levels in, one-step pulses out. The gate is the caller's (the
 * flow wrapper's in-play gate, with the Encore menu shut). While
 * the gate is shut the levels are still tracked, so a button held
 * across the gate opening is not a press -- the boot hurry's
 * lesson, kept.
 */
#ifndef JSRF_MUSIC_BUTTONS_H
#define JSRF_MUSIC_BUTTONS_H

struct music_btn_state { int black_was, white_was; };
struct music_btn_pulse { int next, hide; };

static inline struct music_btn_pulse
music_btn_step(struct music_btn_state *s, int black, int white,
               int gate_open)
{
    struct music_btn_pulse p;
    p.next = (gate_open && black && !s->black_was) ? 1 : 0;
    p.hide = (gate_open && white && !s->white_was) ? 1 : 0;
    s->black_was = black ? 1 : 0;
    s->white_was = white ? 1 : 0;
    return p;
}

#endif /* JSRF_MUSIC_BUTTONS_H */
