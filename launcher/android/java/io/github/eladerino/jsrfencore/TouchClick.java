/*
 * JSRF Encore, GPL-3.0.
 */
package io.github.eladerino.jsrfencore;

/**
 * The left stick's click on the on-screen controls (TouchPadView): what
 * bit it is in the buttons word, and whether a finger is on the stick.
 * Plain arithmetic, no Android (TouchClickTest).
 *
 * A pad's click is the steering thumb pressing the stick it is already
 * holding, so the push never breaks. A touch has no press to give, so
 * the click here is a second finger on the stick the first is steering
 * with -- the same shape: the steering finger is untouched, and the
 * finger that clicks lands on the stick itself, past every button's
 * own hit area (TouchPadView's down tries the buttons first), so
 * nothing else can be mistaken for it. A quick tap of the steering
 * finger itself would not do: every steering touch starts the same
 * way, and with a floating stick a lift and a fresh touch is how a
 * player centres the stick again, so a tap could only be told from a
 * steering start once it had already ended the push.
 */
final class TouchClick {
    private TouchClick() {}

    /** The click's bit in the buttons word (the keyboard's bits,
     *  nv2a_gl.c): src/input/xinput_device.c's kb_merge turns it into
     *  the pad's left-thumb button, the click the game's slide reads. */
    static final int BIT = 1 << 10;

    /** A finger at (x, y) is on the stick whose centre is at (cx, cy)
     *  and whose base is drawn with radius reach: within the base disc,
     *  grown by grow, as a control's hit area is a little larger than
     *  what is drawn (TouchPadView's HIT_GROW). The knob rides inside
     *  the disc wherever the push has taken it, so the disc is the
     *  stick, whole. */
    static boolean onStick(float cx, float cy, float reach, float grow, float x, float y) {
        return Math.hypot(x - cx, y - cy) < reach * grow;
    }
}
