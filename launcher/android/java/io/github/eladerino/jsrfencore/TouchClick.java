/*
 * JSRF Encore, GPL-3.0.
 */
package io.github.eladerino.jsrfencore;

/**
 * The left stick's click on the on-screen controls (TouchPadView): what
 * bit it is in the buttons word, and where its button stands. Plain
 * arithmetic, no Android (TouchClickTest).
 *
 * A pad's click is the steering thumb pressing the stick it is already
 * holding. A touch has no press to give. A second finger on the stick
 * was tried for it and read as a chore, so the click here is a button
 * of its own: a pill beside the stick, like Back and Start, within the
 * steering thumb's reach and held the pills' way. One way only: no
 * gesture on the stick itself, so nothing about steering can be
 * mistaken for the click, and the click never touches the push.
 */
final class TouchClick {
    private TouchClick() {}

    /** The click's bit in the buttons word (the keyboard's bits,
     *  nv2a_gl.c): src/input/xinput_device.c's kb_merge turns it into
     *  the pad's left-thumb button, the click the game's slide reads. */
    static final int BIT = 1 << 10;

    /** Where the button's centre stands, out from the stick's centre:
     *  the stick's own radius, a clear edge, and the button's half
     *  width, so the button sits beside the stick on its centre line,
     *  clear of the disc at any stick size. TouchPadView mirrors the
     *  centre when the sides are swapped, which puts the button on the
     *  stick's other side by the same rule. */
    static float centreX(float stickX, float reach, float edge, float halfW) {
        return stickX + reach + edge + halfW;
    }
}
