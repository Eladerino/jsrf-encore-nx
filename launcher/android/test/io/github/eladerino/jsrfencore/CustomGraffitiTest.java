package io.github.eladerino.jsrfencore;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

/**
 * CustomGraffiti's maths on synthetic pictures only: the size
 * choice and its boundaries, the fit, EXIF orientations, alpha
 * handling, the DXT3 round trip through a test-side decoder, the
 * EGT1 container and its refusals, and the file helpers.
 */
public final class CustomGraffitiTest {

    @Rule public final TemporaryFolder tmp = new TemporaryFolder();

    private static int argb(int a, int r, int g, int b) {
        return (a << 24) | (r << 16) | (g << 8) | b;
    }

    private static int[] solid(int w, int h, int px) {
        int[] out = new int[w * h];
        Arrays.fill(out, px);
        return out;
    }

    // -- the size choice ------------------------------------------------

    @Test public void sizesByShape() {
        assertEquals(CustomGraffiti.S, CustomGraffiti.sizeFor(100, 100));
        assertEquals(CustomGraffiti.S, CustomGraffiti.sizeFor(122, 100)); // 1.22 < sqrt(1.5)
        assertEquals(CustomGraffiti.M, CustomGraffiti.sizeFor(123, 100));
        assertEquals(CustomGraffiti.M, CustomGraffiti.sizeFor(150, 100));
        assertEquals(CustomGraffiti.M, CustomGraffiti.sizeFor(173, 100)); // 1.73 < sqrt(3)
        assertEquals(CustomGraffiti.L, CustomGraffiti.sizeFor(174, 100));
        assertEquals(CustomGraffiti.L, CustomGraffiti.sizeFor(200, 100));
        assertEquals(CustomGraffiti.L, CustomGraffiti.sizeFor(282, 100)); // 2.82 < sqrt(8)
        assertEquals(CustomGraffiti.XL, CustomGraffiti.sizeFor(283, 100));
        assertEquals(CustomGraffiti.XL, CustomGraffiti.sizeFor(400, 100));
        // taller than square is always S; SS is never picked
        assertEquals(CustomGraffiti.S, CustomGraffiti.sizeFor(100, 200));
        assertEquals(CustomGraffiti.S, CustomGraffiti.sizeFor(99, 100));
        assertEquals(-1, CustomGraffiti.sizeFor(0, 10));
    }

    @Test public void fitInsideCentred() {
        assertFit(new int[]{384, 192, 0, 32}, CustomGraffiti.fit(1000, 500, 384, 256));
        assertFit(new int[]{64, 128, 32, 0}, CustomGraffiti.fit(500, 1000, 128, 128));
        assertFit(new int[]{128, 128, 0, 0}, CustomGraffiti.fit(10, 10, 128, 128));
        assertFit(new int[]{384, 256, 0, 0}, CustomGraffiti.fit(384, 256, 384, 256));
        assertFit(new int[]{1024, 256, 0, 0}, CustomGraffiti.fit(2000, 500, 1024, 256));
    }

    private static void assertFit(int[] want, int[] got) {
        assertEquals(Arrays.toString(want), Arrays.toString(got));
    }

    // -- EXIF --------------------------------------------------------------

    @Test public void orientationSixRotatesNinetyClockwise() {
        int[] px = {1, 2, 3, 4, 5, 6}; // 3 wide, 2 tall
        int[] out = CustomGraffiti.applyOrientation(px, 3, 2, 6);
        assertEquals(2, CustomGraffiti.orientedWidth(3, 2, 6));
        assertEquals(3, CustomGraffiti.orientedHeight(3, 2, 6));
        // (0,0)=1 goes to the top-right; (2,1)=6 to the bottom-left
        assertEquals(1, out[0 * 2 + 1]);
        assertEquals(6, out[2 * 2 + 0]);
        // the whole turned array, row by row
        assertEquals(Arrays.toString(new int[]{4, 1, 5, 2, 6, 3}), Arrays.toString(out));
    }

    @Test public void orientationTwoFlipsHorizontally() {
        int[] px = {1, 2, 3, 4, 5, 6};
        int[] out = CustomGraffiti.applyOrientation(px, 3, 2, 2);
        assertEquals(Arrays.toString(new int[]{3, 2, 1, 6, 5, 4}), Arrays.toString(out));
    }

    @Test public void orientationFiveTransposes() {
        int[] px = {1, 2, 3, 4, 5, 6};
        int[] out = CustomGraffiti.applyOrientation(px, 3, 2, 5);
        assertEquals(Arrays.toString(new int[]{1, 4, 2, 5, 3, 6}), Arrays.toString(out));
    }

    @Test public void orientationEightRotatesNinetyCounterClockwise() {
        int[] px = {1, 2, 3, 4, 5, 6};
        int[] out = CustomGraffiti.applyOrientation(px, 3, 2, 8);
        assertEquals(Arrays.toString(new int[]{3, 6, 2, 5, 1, 4}), Arrays.toString(out));
    }

    @Test public void orientationOneAndUnknownAreIdentity() {
        int[] px = {1, 2, 3, 4, 5, 6};
        assertEquals(Arrays.toString(px),
                Arrays.toString(CustomGraffiti.applyOrientation(px, 3, 2, 1)));
        assertEquals(Arrays.toString(px),
                Arrays.toString(CustomGraffiti.applyOrientation(px, 3, 2, 99)));
    }

    // -- alpha ---------------------------------------------------------------

    @Test public void unpremultiplyRestoresStraightAlpha() {
        int[] px = {argb(128, 64, 32, 0), argb(0, 90, 90, 90), argb(255, 10, 20, 30)};
        CustomGraffiti.unpremultiply(px);
        assertEquals(argb(128, 127, 63, 0), px[0]); // 64*255/128 = 127, 32*255/128 = 63
        assertEquals(0, px[1]);
        assertEquals(argb(255, 10, 20, 30), px[2]);
    }

    // -- compose ----------------------------------------------------------------

    @Test public void composeFitsWithTransparentMargins() {
        int red = argb(255, 255, 0, 0), blue = argb(255, 0, 0, 255);
        int[] px = {red, blue}; // 2 x 1
        int[] canvas = CustomGraffiti.compose(px, 2, 1, CustomGraffiti.S);
        assertEquals(128 * 128, canvas.length);
        assertEquals(0, canvas[0]);                       // the margin is clear
        assertEquals(red, canvas[32 * 128 + 0]);          // placed rows start at 32
        assertEquals(blue, canvas[32 * 128 + 127]);
        assertEquals(blue, canvas[95 * 128 + 64]);        // sx = 64*2/128 = 1
        assertEquals(0, canvas[96 * 128 + 0]);            // below the picture again
    }

    // -- DXT3 ---------------------------------------------------------------------

    /** A test-side decoder, the standard one, written for the tests. */
    private static int[] decodeDXT3(byte[] src, int w, int h) {
        int[] out = new int[w * h];
        for (int by = 0; by < h / 4; by++) {
            for (int bx = 0; bx < w / 4; bx++) {
                int at = (by * (w / 4) + bx) * 16;
                int c0 = (src[at + 8] & 0xFF) | ((src[at + 9] & 0xFF) << 8);
                int c1 = (src[at + 10] & 0xFF) | ((src[at + 11] & 0xFF) << 8);
                int[][] pal = new int[4][3];
                pal[0] = expand(c0);
                pal[1] = expand(c1);
                for (int i = 0; i < 3; i++) {
                    pal[2][i] = (2 * pal[0][i] + pal[1][i]) / 3;
                    pal[3][i] = (pal[0][i] + 2 * pal[1][i]) / 3;
                }
                int bits = (src[at + 12] & 0xFF) | ((src[at + 13] & 0xFF) << 8)
                        | ((src[at + 14] & 0xFF) << 16) | ((src[at + 15] & 0xFF) << 24);
                for (int y = 0; y < 4; y++) {
                    for (int x = 0; x < 4; x++) {
                        int abyte = src[at + y * 2 + x / 2] & 0xFF;
                        int a = (((x & 1) != 0 ? abyte >> 4 : abyte & 15) * 17);
                        int ci = (bits >> (2 * (y * 4 + x))) & 3;
                        out[(by * 4 + y) * w + bx * 4 + x] =
                                argb(a, pal[ci][0], pal[ci][1], pal[ci][2]);
                    }
                }
            }
        }
        return out;
    }

    private static int[] expand(int c) {
        int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        return new int[]{(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)};
    }

    private static void assertClose(int want, int got, int tol, String what) {
        assertTrue(what + ": want " + want + " got " + got, Math.abs(want - got) <= tol);
    }

    @Test public void dxt3SolidColourRoundTrips() {
        int[] px = solid(4, 4, argb(255, 200, 30, 90));
        int[] back = decodeDXT3(CustomGraffiti.encodeDXT3(px, 4, 4), 4, 4);
        for (int p : back) {
            assertClose(255, p >>> 24, 0, "alpha");
            assertClose(200, (p >> 16) & 0xFF, 8, "red");
            assertClose(30, (p >> 8) & 0xFF, 8, "green");
            assertClose(90, p & 0xFF, 8, "blue");
        }
    }

    @Test public void dxt3AlphaEdgeCases() {
        // fully clear stays fully clear
        int[] back = decodeDXT3(CustomGraffiti.encodeDXT3(solid(4, 4, 0), 4, 4), 4, 4);
        for (int p : back) assertEquals(0, p >>> 24);
        // half alpha lands on a middle level (8 of 15 -> 136)
        back = decodeDXT3(CustomGraffiti.encodeDXT3(
                solid(4, 4, argb(128, 10, 200, 60)), 4, 4), 4, 4);
        for (int p : back) assertClose(128, p >>> 24, 9, "half alpha");
        // a block half clear, half red: no red bleeds into the clear half
        int[] px = new int[16];
        for (int y = 0; y < 4; y++) {
            px[y * 4] = argb(255, 255, 0, 0);
            px[y * 4 + 1] = argb(255, 255, 0, 0);
        }
        back = decodeDXT3(CustomGraffiti.encodeDXT3(px, 4, 4), 4, 4);
        assertClose(255, (back[0] >> 16) & 0xFF, 8, "the red half");
        assertEquals(0, back[2] >>> 24);
        assertEquals(0, back[3] >>> 24);
    }

    @Test public void dxt3GradientStaysInOrder() {
        int[] px = new int[16];
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 4; x++)
                px[y * 4 + x] = argb(255, x * 85, 0, 0);
        int[] back = decodeDXT3(CustomGraffiti.encodeDXT3(px, 4, 4), 4, 4);
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 4; x++)
                assertClose(x * 85, (back[y * 4 + x] >> 16) & 0xFF, 24, "gradient step " + x);
    }

    // -- the container -------------------------------------------------------------

    @Test public void pipelineBuildsAValidContainer() {
        int[] px = solid(64, 32, argb(255, 40, 120, 200));
        CustomGraffiti.Result r = CustomGraffiti.fromPixels(px, 64, 32, "My Tag");
        assertNotNull(r.egt);
        assertNull(r.why);
        assertEquals(CustomGraffiti.L, r.kind); // 2:1 shape
        CustomGraffiti.Parsed p = CustomGraffiti.parseEgt1(r.egt);
        assertNotNull(p);
        assertEquals(CustomGraffiti.L, p.kind);
        assertEquals("My Tag", p.name);
        assertEquals(131072, p.payloadLen);
        assertTrue(CustomGraffiti.isEgt1(r.egt, r.egt.length));
    }

    @Test public void containerRefusals() {
        byte[] good = CustomGraffiti.fromPixels(
                solid(16, 16, argb(255, 1, 2, 3)), 16, 16, "t").egt;
        assertNotNull(good);
        byte[] bad = good.clone();
        bad[20] ^= 0x40; // a name/payload-area byte the hash or layout notices
        if (CustomGraffiti.parseEgt1(bad) != null) {
            // byte 20 may sit in the name for a 1-letter name; flip a payload byte instead
            bad = good.clone();
            bad[bad.length - 40] ^= 0x40;
            assertNull(CustomGraffiti.parseEgt1(bad));
        }
        assertNull(CustomGraffiti.parseEgt1(Arrays.copyOf(good, good.length - 1)));
        assertNull(CustomGraffiti.parseEgt1(new byte[]{1, 2, 3}));
        assertNull(CustomGraffiti.parseEgt1(null));
        assertFalse(CustomGraffiti.isEgt1(new byte[]{1, 2, 3, 4}, 4));
    }

    @Test public void pipelineRefusals() {
        CustomGraffiti.Result r = CustomGraffiti.fromPixels(new int[16], 4097, 4, "big");
        // w*h must match the array for the size refusal to be the one that fires;
        // a short array refuses as unreadable, which is also a refusal
        assertNull(r.egt);
        assertNotNull(r.why);
        r = CustomGraffiti.fromPixels(new int[4097 * 2], 4097, 2, "big");
        assertNull(r.egt);
        assertTrue(r.why.contains("4096"));
        r = CustomGraffiti.fromPixels(null, 4, 4, "none");
        assertNull(r.egt);
        assertNotNull(r.why);
        r = CustomGraffiti.fromPixels(new int[16], 0, 4, "flat");
        assertNull(r.egt);
    }

    // -- names and files -------------------------------------------------------------

    @Test public void tagNamesAreTamed() {
        assertEquals("my photo", CustomGraffiti.tagName("my photo.PNG"));
        assertEquals("a b c", CustomGraffiti.tagName("a/b:c.jpg"));
        assertEquals("Tag", CustomGraffiti.tagName(""));
        assertEquals("Tag", CustomGraffiti.tagName(null));
    }

    @Test public void fileNamesSeparateDifferentPictures() {
        byte[] a = CustomGraffiti.fromPixels(solid(16, 16, argb(255, 255, 0, 0)), 16, 16, "same").egt;
        byte[] b = CustomGraffiti.fromPixels(solid(16, 16, argb(255, 0, 0, 255)), 16, 16, "same").egt;
        String fa = CustomGraffiti.fileNameFor("same", a);
        String fb = CustomGraffiti.fileNameFor("same", b);
        assertNotEquals(fa, fb);
        assertEquals(fa, CustomGraffiti.fileNameFor("same", a));
        assertTrue(fa.endsWith(".egt"));
    }

    @Test public void nameBytesCapAt64WithoutSplitting() {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < 40; i++) sb.append('é'); // 2 bytes each: 80 bytes
        byte[] nb = CustomGraffiti.nameBytes(sb.toString());
        assertEquals(64, nb.length);
        assertEquals(32, new String(nb, StandardCharsets.UTF_8).length());
    }

    @Test public void writeAndReadBack() throws Exception {
        File dir = tmp.newFolder("graffiti-import");
        File dest = new File(dir, "tag.egt");
        byte[] bytes = CustomGraffiti.fromPixels(
                solid(16, 16, argb(255, 9, 9, 9)), 16, 16, "t").egt;
        CustomGraffiti.Result r = CustomGraffiti.writeFile(bytes, dest);
        assertNull(r.why);
        assertTrue(dest.isFile());
        byte[] back = CustomGraffiti.readCapped(
                new ByteArrayInputStream(readAll(dest)), CustomGraffiti.MAX_BYTES);
        assertEquals(bytes.length, back.length);
        assertNull(CustomGraffiti.readCapped(
                new ByteArrayInputStream(new byte[100]), 50));
    }

    private static byte[] readAll(File f) throws Exception {
        byte[] out = new byte[(int) f.length()];
        java.io.FileInputStream in = new java.io.FileInputStream(f);
        try {
            int at = 0, n;
            while ((n = in.read(out, at, out.length - at)) > 0) at += n;
        } finally {
            in.close();
        }
        return out;
    }
}
