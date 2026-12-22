package io.github.eladerino.jsrfencore;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;

import static org.junit.Assert.*;

public class CustomTracksTest {
    @Rule public TemporaryFolder tmp = new TemporaryFolder();

    /** A header the menu lists (custom_adx_header_valid): 44.1 kHz stereo,
     *  encoding 3, version 4, then a body. */
    private static byte[] adx(int length) {
        byte[] b = new byte[length];
        b[0] = (byte) 0x80; b[1] = 0;
        b[2] = 0; b[3] = 0x20;          /* data offset: not tested */
        b[4] = 3;                       /* standard ADPCM */
        b[5] = 18; b[6] = 4;
        b[7] = 2;                       /* stereo */
        b[8] = 0; b[9] = 0; b[10] = (byte) 0xAC; b[11] = 0x44;   /* 44100 */
        b[12] = 0; b[13] = 0x10; b[14] = 0; b[15] = 0;           /* samples */
        b[18] = 4;                      /* version */
        for (int i = 32; i < length; i++) b[i] = (byte) i;
        return b;
    }

    @Test
    public void theMenusHeaderTestIsKept() {
        assertTrue(CustomTracks.isAdx(adx(64), 32));
        byte[] b = adx(64);
        b[0] = 0x49;                     /* "ID3": an MP3 renamed */
        assertFalse(CustomTracks.isAdx(b, 32));
        b = adx(64); b[4] = 0x10;        /* AHX, another codec */
        assertFalse(CustomTracks.isAdx(b, 32));
        b = adx(64); b[18] = 5;
        assertFalse(CustomTracks.isAdx(b, 32));
        b = adx(64); b[7] = 6;           /* six channels */
        assertFalse(CustomTracks.isAdx(b, 32));
        b = adx(64); b[10] = 0; b[11] = 0x10;   /* 16 Hz */
        assertFalse(CustomTracks.isAdx(b, 32));
        b = adx(64); b[13] = 0;          /* no samples */
        assertFalse(CustomTracks.isAdx(b, 32));
        assertFalse(CustomTracks.isAdx(adx(64), 31));
    }

    @Test
    public void namesEndAdxAndFitTheMenusList() {
        assertEquals("Concept_of_Love.adx", CustomTracks.leafFor("Concept_of_Love.adx"));
        assertEquals("Concept_of_Love.adx", CustomTracks.leafFor("Concept_of_Love.ADX"));
        assertEquals("song.adx", CustomTracks.leafFor("song"));
        assertEquals("a_b_c_d.adx", CustomTracks.leafFor("a:b?c/d.adx"));
        assertEquals("track.adx", CustomTracks.leafFor(""));
        assertEquals("track.adx", CustomTracks.leafFor(null));
        assertEquals("track.adx", CustomTracks.leafFor("..."));
        char[] longName = new char[200];
        Arrays.fill(longName, 'x');
        String cut = CustomTracks.leafFor(new String(longName) + ".adx");
        assertTrue(cut.endsWith(".adx"));
        assertTrue(cut.getBytes(StandardCharsets.UTF_8).length <= CustomTracks.NAME_MAX_BYTES);
        /* Cut between characters, never inside one. */
        StringBuilder jp = new StringBuilder();
        for (int i = 0; i < 60; i++) jp.append("\u30b8");   /* three bytes each */
        String j = CustomTracks.leafFor(jp + ".adx");
        assertTrue(j.getBytes(StandardCharsets.UTF_8).length <= CustomTracks.NAME_MAX_BYTES);
        assertTrue(j.substring(0, j.length() - 4).chars().allMatch(c -> c == 0x30b8));
    }

    @Test
    public void anAdxFileIsCopiedWhole() throws Exception {
        File dir = new File(tmp.getRoot(), "custom_tracks");   /* made by the copy */
        byte[] b = adx(200000);
        CustomTracks.Result r = CustomTracks.copy(new ByteArrayInputStream(b), "My Track.adx", dir);
        assertNull(r.why);
        assertEquals("My Track.adx", r.saved);
        assertArrayEquals(b, Files.readAllBytes(new File(dir, "My Track.adx").toPath()));
        assertArrayEquals(new String[] { "My Track.adx" }, dir.list());   /* no part file left */
    }

    @Test
    public void aFileOfTheSameNameIsReplaced() throws Exception {
        File dir = tmp.newFolder("custom_tracks");
        Files.write(new File(dir, "x.adx").toPath(), new byte[] { 1, 2, 3 });
        byte[] b = adx(5000);
        assertNotNull(CustomTracks.copy(new ByteArrayInputStream(b), "x.adx", dir).saved);
        assertArrayEquals(b, Files.readAllBytes(new File(dir, "x.adx").toPath()));
    }

    @Test
    public void anythingElseIsLeftOut() throws Exception {
        File dir = tmp.newFolder("custom_tracks");
        byte[] mp3 = "ID3\u0003\u0000 an mp3 renamed to adx, and some more bytes after it".getBytes(StandardCharsets.ISO_8859_1);
        CustomTracks.Result r = CustomTracks.copy(new ByteArrayInputStream(mp3), "song.adx", dir);
        assertNull(r.saved);
        assertNotNull(r.why);
        /* A good header on a file too short for the menu. */
        r = CustomTracks.copy(new ByteArrayInputStream(adx(48)), "short.adx", dir);
        assertNull(r.saved);
        assertEquals(0, dir.list().length);
    }

    @Test
    public void aFailedReadLeavesNothingBehind() throws Exception {
        File dir = tmp.newFolder("custom_tracks");
        InputStream broken = new FilterInputStream(new ByteArrayInputStream(adx(100000))) {
            int done;
            @Override public int read(byte[] b, int off, int len) throws IOException {
                if (done > 40000) throw new IOException("the drive went away");
                int n = super.read(b, off, Math.min(len, 8192));
                if (n > 0) done += n;
                return n;
            }
        };
        try {
            CustomTracks.copy(broken, "cut.adx", dir);
            fail("the read error was swallowed");
        } catch (IOException expected) {
            /* said by the caller */
        }
        assertEquals(0, dir.list().length);
    }

    @Test
    public void shortReadsStillFillTheHeader() throws Exception {
        byte[] b = adx(64);
        InputStream trickle = new FilterInputStream(new ByteArrayInputStream(b)) {
            @Override public int read(byte[] d, int off, int len) throws IOException {
                return super.read(d, off, Math.min(len, 3));
            }
        };
        byte[] hdr = new byte[32];
        assertEquals(32, CustomTracks.readFully(trickle, hdr));
        assertTrue(CustomTracks.isAdx(hdr, 32));
    }
}
