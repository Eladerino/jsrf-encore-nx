package io.github.eladerino.jsrfencore;

import org.junit.Test;

import static org.junit.Assert.*;

public class TouchLookTest {
    private static final float E = 1e-4f, W = 2400, H = 1080, SLOP = 20;

    private static TouchLook look(int percent, boolean ix, boolean iy) {
        final TouchLook l = new TouchLook();
        l.setup(percent, ix, iy, W, H, SLOP);
        return l;
    }

    @Test
    public void aFullWidthDragTurnsHalfRoundAt100Percent() {
        final TouchLook l = look(100, false, false);
        l.down(0, 500, 0);
        final float[] d = l.move(W, 500);
        assertEquals(Math.PI, d[0], E);
        assertEquals(0, d[1], E);
    }

    @Test
    public void dragUpLooksUpAndTheInvertSwitchesFlipEachWay() {
        float[] d;
        TouchLook l = look(100, false, false);
        l.down(1200, 1000, 0);
        d = l.move(1200, 1000 - H);
        assertEquals(Math.PI / 2, d[1], E);
        l = look(100, true, true);
        l.down(1200, 1000, 0);
        d = l.move(1200 + W / 2, 1000 - H);
        assertEquals(-Math.PI / 2, d[0], E);
        assertEquals(-Math.PI / 2, d[1], E);
    }

    @Test
    public void theSpeedScalesTheTurn() {
        final TouchLook slow = look(50, false, false), fast = look(200, false, false);
        slow.down(0, 0, 0);
        fast.down(0, 0, 0);
        assertEquals(Math.PI * 0.5, slow.move(W, 0)[0], E);
        assertEquals(Math.PI * 2, fast.move(W, 0)[0], E);
    }

    @Test
    public void movesAreSinceTheLastCall() {
        final TouchLook l = look(100, false, false);
        l.down(0, 0, 0);
        l.move(W / 4, 0);
        assertEquals(Math.PI / 4, l.move(W / 2, 0)[0], E);
    }

    @Test
    public void twoQuickTapsCloseTogetherAreADoubleTap() {
        final TouchLook l = look(100, false, false);
        assertFalse(l.down(1800, 400, 1000));
        l.up(1050);
        assertTrue(l.down(1805, 402, 1200));
        l.up(1250);
        assertFalse("a third tap starts over", l.down(1805, 402, 1300));
    }

    @Test
    public void aDragOrASlowOrDistantSecondTapIsNot() {
        TouchLook l = look(100, false, false);
        l.down(1800, 400, 0);
        l.move(1900, 400);
        l.up(50);
        assertFalse(l.down(1800, 400, 100));
        l = look(100, false, false);
        l.down(1800, 400, 0);
        l.up(50);
        assertFalse(l.down(1800, 400, 50 + TouchLook.DOUBLE_TAP_MS + 1));
        l = look(100, false, false);
        l.down(1800, 400, 0);
        l.up(50);
        assertFalse(l.down(1800 + SLOP * 4, 400, 100));
    }

    @Test
    public void nothingTurnsWithoutAFinger() {
        final TouchLook l = look(100, false, false);
        final float[] d = l.move(100, 100);
        assertEquals(0, d[0], 0);
        assertEquals(0, d[1], 0);
    }
}
