package io.github.eladerino.jsrfencore;

/**
 * D11: 60 Hz on phones -- the display-mode half, as pure maths.
 *
 * On API 30 and up JsrfActivity asks the surface itself for 60 Hz
 * (Surface.setFrameRate). Below that, the only route is the window's
 * preferredDisplayModeId: pick one of the display's supported modes
 * whose refresh rate is 60 Hz (the rate the content runs at), or
 * 120 Hz (an even multiple, so a 60 Hz cadence still lands on whole
 * refreshes), preferring the current mode's resolution so the pick
 * never changes the picture's size. -1: no such mode, leave the
 * window's preference alone.
 *
 * The choice is here, over plain arrays, so it can be tested without
 * a phone (launcher/android/test/.../FrameRateTest.java).
 */
final class FrameRate {

    private FrameRate() { }

    private static boolean near(float rate, float target) {
        return Math.abs(rate - target) < 0.5f;
    }

    /** Whether the three-argument setFrameRate (with a change
     *  strategy) exists and should be used: API 31 added it. With
     *  CHANGE_FRAME_RATE_ALWAYS the surface takes the requested rate
     *  even when nothing about the content changes, which is what a
     *  game running at a steady 60 Hz wants; below 31 only the
     *  two-argument call exists. Pure, so the host test can pin the
     *  boundary (row 967 fix 5). */
    static boolean useAlwaysChange(int sdkInt) {
        return sdkInt >= 31;
    }

    /** The index into the parallel mode arrays of the mode to prefer,
     *  or -1 for none. widths/heights in pixels, rates in Hz. */
    static int chooseMode(int[] widths, int[] heights, float[] rates,
                          int curWidth, int curHeight) {
        int at60 = -1, at120 = -1, any60 = -1, any120 = -1;
        for (int i = 0; i < rates.length; i++) {
            boolean sameSize = widths[i] == curWidth && heights[i] == curHeight;
            if (near(rates[i], 60f)) {
                if (sameSize && at60 < 0) at60 = i;
                if (any60 < 0) any60 = i;
            } else if (near(rates[i], 120f)) {
                if (sameSize && at120 < 0) at120 = i;
                if (any120 < 0) any120 = i;
            }
        }
        if (at60 >= 0) return at60;
        if (at120 >= 0) return at120;
        if (any60 >= 0) return any60;
        return any120;
    }
}
