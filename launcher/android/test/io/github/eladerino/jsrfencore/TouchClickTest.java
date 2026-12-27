package io.github.eladerino.jsrfencore;

import org.junit.Test;

import static org.junit.Assert.*;

public class TouchClickTest {
    /* A stick centred at (260, 670) with a base radius of 100, its hit
     * area grown by 1.3 as TouchPadView grows them: the disc a finger
     * counts as on reaches 130 from the centre. */
    private static boolean on(float x, float y) {
        return TouchClick.onStick(260, 670, 100, 1.3f, x, y);
    }

    @Test
    public void theBitIsTheInputLayersLeftThumbBit() {
        /* src/input/xinput_device.c, kb_merge: bit 0x0400 of the
         * buttons word is the pad's left-thumb button. */
        assertEquals(0x0400, TouchClick.BIT);
    }

    @Test
    public void theCentreAndTheKnobAreOnTheStick() {
        assertTrue(on(260, 670));            /* the centre, at rest */
        assertTrue(on(360, 670));            /* the knob at a full push */
        assertTrue(on(260 + 91, 670 + 91));  /* a full push on the diagonal */
    }

    @Test
    public void pastTheDiscIsNotTheStick() {
        assertFalse(on(260 + 131, 670));     /* just past the grown disc */
        assertFalse(on(260, 670 - 200));     /* above the stick, short of any button */
        assertFalse(on(600, 670));           /* the middle of the screen */
    }

    @Test
    public void aZeroRadiusStickHasNoClick() {
        assertFalse(TouchClick.onStick(260, 670, 0, 1.3f, 260, 670));
    }
}
