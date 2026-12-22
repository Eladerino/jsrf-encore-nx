package io.github.eladerino.jsrfencore;

import org.junit.Test;

import static org.junit.Assert.*;

public class TouchLayoutTest {
    private static final float E = 0.01f;

    @Test
    public void aSpotRoundTripsOnTheSameScreen() {
        final float[] spot = TouchLayout.spotOf(2100, 700, 2400, 1080, 1.3f);
        assertEquals(1f, spot[0], 0f);  // (nearer the right edge)
        final float[] back = TouchLayout.pointOf(TouchLayout.parse(TouchLayout.format(spot)), 2400, 1080);
        assertEquals(2100, back[0], 1f);
        assertEquals(700, back[1], 1f);
        assertEquals(1.3f, TouchLayout.parse(TouchLayout.format(spot))[3], E);
    }

    @Test
    public void aRightSideControlKeepsItsDistanceFromTheRightOnAWiderScreen() {
        final float[] spot = TouchLayout.spotOf(2100, 700, 2400, 1080, 1f);
        final float[] wide = TouchLayout.pointOf(spot, 2640, 1080);
        assertEquals(2340, wide[0], 1f);
        assertEquals(700, wide[1], 1f);
    }

    @Test
    public void aLeftSideControlKeepsItsDistanceFromTheLeft() {
        final float[] spot = TouchLayout.spotOf(300, 800, 2400, 1080, 1f);
        assertEquals(0f, spot[0], 0f);
        assertEquals(300, TouchLayout.pointOf(spot, 2640, 1080)[0], 1f);
    }

    @Test
    public void badSpotsAreIgnored() {
        assertNull(TouchLayout.parse(null));
        assertNull(TouchLayout.parse(""));
        assertNull(TouchLayout.parse("1,2,3"));
        assertNull(TouchLayout.parse("2,0.1,0.1,1"));
        assertNull(TouchLayout.parse("0,x,0.1,1"));
        assertNull(TouchLayout.parse("0,0.1,0.1,0"));
        assertNull(TouchLayout.parse("0,NaN,0.1,1"));
    }

    @Test
    public void sizeStepsStayInBounds() {
        float s = 1f;
        for (int i = 0; i < 40; i++) s = TouchLayout.step(s, true);
        assertEquals(TouchLayout.MAX_SCALE, s, E);
        for (int i = 0; i < 40; i++) s = TouchLayout.step(s, false);
        assertEquals(TouchLayout.MIN_SCALE, s, E);
        assertEquals(TouchLayout.MAX_SCALE, TouchLayout.parse("0,0.1,0.1,9")[3], E);
    }

    @Test
    public void aSpotPastTheEdgeLandsOnTheScreen() {
        final float[] p = TouchLayout.pointOf(new float[] { 1f, 3f, 2f, 1f }, 2400, 1080);
        assertEquals(0f, p[0], E);
        assertEquals(1080f, p[1], E);
    }

    @Test
    public void eachWayTheScreenIsHeldHasItsOwnName() {
        assertEquals("land", TouchLayout.orientation(2400, 1080));
        assertEquals("port", TouchLayout.orientation(1080, 2400));
    }
}
