package io.github.eladerino.jsrfencore;

import org.junit.Test;

import java.lang.reflect.Method;

import static org.junit.Assert.*;

public class TouchClickTest {
    @Test
    public void theBitIsTheInputLayersLeftThumbBit() {
        /* src/input/xinput_device.c, kb_merge: bit 0x0400 of the
         * buttons word is the pad's left-thumb button. */
        assertEquals(0x0400, TouchClick.BIT);
    }

    /* The button beside a stick centred at x = 260 whose base radius
     * is 100, the clear edge 30 and the button's half width 78 (the
     * "L3" pill at 15 dp on a 3x phone): its centre stands at 468, its
     * near edge at 390, the disc's edge at 360. */
    private static float centreX(float reach) {
        return TouchClick.centreX(260, reach, 30, 78);
    }

    @Test
    public void theButtonStandsBesideTheStickClearOfTheDisc() {
        assertEquals(468f, centreX(100), 0.01f);
        /* The near edge is the clear edge past the disc, exactly. */
        assertEquals(30f, centreX(100) - 78 - (260 + 100), 0.01f);
    }

    @Test
    public void theButtonKeepsItsClearanceAtAnyStickSize() {
        for (float reach : new float[] { 45, 60, 100, 144, 201.6f }) {
            assertEquals(30f, centreX(reach) - 78 - (260 + reach), 0.01f);
            assertTrue(centreX(reach) - 78 > 260 + reach);
        }
    }

    @Test
    public void thereIsNoGestureOnTheStick() {
        /* One way to the click on touch, the button: TouchClick holds
         * no disc test for a finger on the stick to fire it with. */
        for (Method m : TouchClick.class.getDeclaredMethods())
            assertFalse("onStick".equals(m.getName()));
    }
}
