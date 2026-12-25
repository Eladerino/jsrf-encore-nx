package io.github.eladerino.jsrfencore;

/**
 * D11 host test for FrameRate.chooseMode: a plain main (no JUnit on
 * the build route), run with
 *   launcher/android/test/run_frame_rate_test.sh
 * which compiles FrameRate.java and this file with javac and runs it.
 * Every check throws on failure, so a clean run prints the pass line.
 */
public class FrameRateTest {

    private static void eq(int want, int got, String what) {
        if (want != got) throw new AssertionError(what + ": want " + want + ", got " + got);
    }

    private static void is(boolean want, boolean got, String what) {
        if (want != got) throw new AssertionError(what + ": want " + want + ", got " + got);
    }

    public static void main(String[] args) {
        /* A 120 Hz phone whose current mode is its 90 Hz one: the 60 Hz
         * mode at the same resolution wins over the 120 Hz one. */
        eq(1, FrameRate.chooseMode(
                new int[]{2400, 2400, 2400, 1080},
                new int[]{1080, 1080, 1080, 2400},
                new float[]{90f, 60f, 120f, 60f},
                2400, 1080), "60 at the current resolution");

        /* No 60 at the current resolution: 120 there beats 60 elsewhere. */
        eq(1, FrameRate.chooseMode(
                new int[]{2400, 2400, 1080},
                new int[]{1080, 1080, 2400},
                new float[]{90f, 120f, 60f},
                2400, 1080), "120 at the current resolution");

        /* Only off-resolution candidates: 60 anywhere beats 120 anywhere. */
        eq(0, FrameRate.chooseMode(
                new int[]{1080, 1080},
                new int[]{2400, 2400},
                new float[]{60f, 120f},
                2400, 1080), "60 at another resolution");

        /* Nothing at 60 or 120 (a 90 Hz-only panel): leave it alone. */
        eq(-1, FrameRate.chooseMode(
                new int[]{2400, 2400},
                new int[]{1080, 1080},
                new float[]{90f, 90f},
                2400, 1080), "no suitable mode");

        /* Fractional panel rates (59.94, 119.88) count as 60 and 120. */
        eq(0, FrameRate.chooseMode(
                new int[]{2400},
                new int[]{1080},
                new float[]{59.94f},
                2400, 1080), "59.94 counts as 60");
        eq(0, FrameRate.chooseMode(
                new int[]{2400},
                new int[]{1080},
                new float[]{119.88f},
                2400, 1080), "119.88 counts as 120");

        /* The setFrameRate overload boundary (row 967 fix 5): the
         * three-argument call with CHANGE_FRAME_RATE_ALWAYS exists
         * from API 31; API 30, which introduced setFrameRate, gets
         * the two-argument call. */
        is(false, FrameRate.useAlwaysChange(29), "API 29 has no setFrameRate at all");
        is(false, FrameRate.useAlwaysChange(30), "API 30: two-argument call");
        is(true,  FrameRate.useAlwaysChange(31), "API 31: CHANGE_FRAME_RATE_ALWAYS");
        is(true,  FrameRate.useAlwaysChange(35), "API 35: CHANGE_FRAME_RATE_ALWAYS");

        System.out.println("FrameRateTest: all cases pass");
    }
}
