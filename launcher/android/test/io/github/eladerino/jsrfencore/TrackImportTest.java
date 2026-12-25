package io.github.eladerino.jsrfencore;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

import static org.junit.Assert.*;

public class TrackImportTest {
    private static final long PLENTY = 8L << 30;
    @Rule public TemporaryFolder tmp = new TemporaryFolder();
    private File dir;
    private TrackImport in;

    @Before public void folder() throws Exception {
        dir = tmp.newFolder("custom_tracks");
        in = new TrackImport(new File(dir, ".import"));
    }

    /** 90 seconds of 44.1 kHz by its header; seed makes one unlike another. */
    private static byte[] adx(int seed) {
        byte[] b = new byte[3000];
        b[0] = (byte) 0x80; b[3] = 0x20; b[4] = 3; b[5] = 18; b[6] = 4; b[7] = 2;
        b[10] = (byte) 0xAC; b[11] = 0x44; b[13] = 0x3C; b[14] = (byte) 0x8F; b[18] = 4;
        for (int k = 32; k < b.length; k++) b[k] = (byte) (k * seed);
        return b;
    }

    private static byte[] zip(Object... nameThenBytes) throws Exception {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        try (ZipOutputStream z = new ZipOutputStream(o)) {
            for (int k = 0; k < nameThenBytes.length; k += 2) {
                z.putNextEntry(new ZipEntry((String) nameThenBytes[k]));
                Object v = nameThenBytes[k + 1];
                if (v != null) z.write(v instanceof byte[] ? (byte[]) v : ((String) v).getBytes(StandardCharsets.UTF_8));
                z.closeEntry();
            }
        }
        return o.toByteArray();
    }

    private void read(byte[] b, String name) { in.read(new ByteArrayInputStream(b), name, PLENTY); }
    private TrackImport.Song song(String leaf) {
        for (TrackImport.Song s : in.songs) if (s.leaf.equals(leaf)) return s;
        throw new AssertionError("no " + leaf);
    }
    private String text(String f) throws Exception {
        return new String(Files.readAllBytes(new File(dir, f).toPath()), StandardCharsets.UTF_8);
    }

    @Test
    public void aPackOfManySongsComesInWithANameEach() throws Exception {
        read(zip("Media/", null, "Media/Z_ADX/BGM/koto.adx", adx(3), "Media/Z_ADX/BGM/aisle10.adx", adx(5),
                 "Media/Z_ADX/BGM/Aisle10.txt", "Acquire\n2 Mello\n", "readme.txt", "koto.adx = Last Hoorah\n",
                 "Media/Z_ADX/BGM/answer.adx", adx(7), "2 Mello - Agua.adx", adx(9), "__MACOSX/._koto.adx", "junk",
                 "cover.png", "png", "fake.adx", "ID3 not adx at all, though it says so in its name"), "brc_bgm_1a2b3.zip");
        assertEquals(4, in.songs.size());
        assertEquals("2 Mello - Agua.adx", in.songs.get(0).leaf);      /* in file order */
        assertEquals("aisle10.adx", in.songs.get(1).leaf);
        assertEquals("Acquire - 2 Mello", TrackImport.shown(song("aisle10.adx")));
        assertEquals("Last Hoorah", TrackImport.shown(song("koto.adx")));
        assertEquals("Agua - 2 Mello", TrackImport.shown(song("2 Mello - Agua.adx")));
        assertEquals("brc bgm (answer)", song("answer.adx").title);
        assertTrue(song("answer.adx").unsure);
        assertFalse(song("koto.adx").unsure);
        assertEquals(90, song("koto.adx").seconds, 1);
        assertEquals(1, in.left.size());
        assertTrue(in.left.get(0).startsWith("fake.adx: "));
        assertEquals(0, TrackImport.list(dir).size());                 /* nothing listed yet */

        song("answer.adx").title = "Precious Thing";
        song("2 Mello - Agua.adx").keep = false;
        assertEquals(3, in.add(dir));
        assertEquals("Acquire\n2 Mello\n", text("aisle10.txt"));
        assertEquals("Precious Thing\n", text("answer.txt"));
        assertArrayEquals(adx(3), Files.readAllBytes(new File(dir, "koto.adx").toPath()));
        assertFalse(new File(dir, "2 Mello - Agua.adx").exists());
        assertFalse(in.waiting.exists());
        assertEquals("Acquire - 2 Mello", TrackImport.shown(TrackImport.list(dir).get(0)));
        assertEquals(TrackImport.TRACKS_MAX - 3, TrackImport.room(dir));
    }

    @Test
    public void aSecondPackDoesNotWipeTheFirst() throws Exception {
        read(adx(3), "aisle10.adx");
        in.songs.get(0).title = "First";
        assertEquals(1, in.add(dir));
        in = new TrackImport(new File(dir, ".import"));
        read(adx(5), "AISLE10.adx");
        in.songs.get(0).title = "Second";
        assertEquals(1, in.add(dir));
        assertEquals("First\n", text("aisle10.txt"));
        assertEquals("Second\n", text("AISLE10 (2).txt"));
        assertArrayEquals(adx(3), Files.readAllBytes(new File(dir, "aisle10.adx").toPath()));
        /* the same song again is the same file, with the newer name */
        in = new TrackImport(new File(dir, ".import"));
        read(adx(5), "aisle10.adx");
        in.songs.get(0).title = "Second, renamed";
        assertEquals(1, in.add(dir));
        assertEquals("Second, renamed\n", text("AISLE10 (2).txt"));
        assertEquals(2, TrackImport.list(dir).size());
    }

    @Test
    public void anOldNameFileIsNotLeftOnANewSong() throws Exception {
        Files.write(new File(dir, "aisle10.txt").toPath(), "Someone Else\n".getBytes(StandardCharsets.UTF_8));
        read(adx(3), "aisle10.adx");
        in.songs.get(0).title = "";
        assertEquals(1, in.add(dir));
        assertFalse(new File(dir, "aisle10.txt").exists());
        assertEquals("aisle10.adx", TrackImport.shown(TrackImport.list(dir).get(0)));
    }

    @Test
    public void theFoldersOwnFilesAreNotWrittenOver() throws Exception {
        Files.write(new File(dir, "titles.txt").toPath(), "jsrf-titles 1\n".getBytes(StandardCharsets.UTF_8));
        read(adx(3), "Titles.adx");
        read(adx(5), "readme.adx");
        assertEquals(2, in.add(dir));
        assertEquals("jsrf-titles 1\n", text("titles.txt"));
        assertTrue(new File(dir, "Titles track.adx").exists());
        assertTrue(new File(dir, "readme track.adx").exists());
    }

    @Test
    public void aLongNameStillGetsItsNumber() throws Exception {
        StringBuilder b = new StringBuilder();
        for (int k = 0; k < 60; k++) b.append('\u30b8');
        read(adx(3), b + ".adx");
        read(adx(5), b + ".adx");
        assertEquals(2, in.add(dir));
        String[] f = dir.list((d, n) -> n.endsWith(".adx"));
        assertEquals(2, f.length);
        for (String n : f) assertTrue(n.getBytes(StandardCharsets.UTF_8).length <= CustomTracks.NAME_MAX_BYTES);
    }

    @Test
    public void otherArchivesAndEmptyZipsSaySo() throws Exception {
        read(new byte[] { '7', 'z', (byte) 0xBC, (byte) 0xAF, 0x27, 0x1C, 0, 0, 0 }, "a.7z");
        read("Rar!\u001a\u0007\u0000 and more".getBytes(StandardCharsets.ISO_8859_1), "b.rar");
        read(zip("song.mp3", "ID3"), "c.zip");
        assertEquals(0, in.songs.size());
        assertEquals(3, in.left.size());
        assertTrue(in.left.get(0).contains("only zip"));
        assertTrue(in.left.get(2).contains("no .adx"));
    }

    @Test
    public void aCutZipKeepsWhatCameBeforeTheCut() throws Exception {
        byte[] z = zip("koto.adx", adx(3), "answer.adx", adx(7));
        read(java.util.Arrays.copyOf(z, z.length * 6 / 10), "cut.zip");
        assertEquals(1, in.songs.size());
        assertFalse(in.left.isEmpty());
        assertEquals(1, in.waiting.list().length);
    }

    @Test
    public void aFullPhoneStopsTheCopy() throws Exception {
        in.read(new ByteArrayInputStream(adx(3)), "koto.adx", 200L * 1024 * 1024 + 1000);
        assertEquals(0, in.songs.size());
        assertTrue(in.left.get(0).contains("almost full"));
        assertEquals(0, in.waiting.list().length);
    }

    @Test
    public void aZipCannotReachOutsideTheFolder() throws Exception {
        read(zip("../../evil.adx", adx(3), "..\\up.adx", adx(5)), "z.zip");
        assertEquals(2, in.add(dir));
        assertTrue(new File(dir, "evil.adx").exists() && new File(dir, "up.adx").exists());
        assertEquals(1, tmp.getRoot().list().length);
    }
}
