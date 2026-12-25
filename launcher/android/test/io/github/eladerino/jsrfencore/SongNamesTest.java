package io.github.eladerino.jsrfencore;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import static org.junit.Assert.*;

public class SongNamesTest {
    @Rule public TemporaryFolder tmp = new TemporaryFolder();

    private static void guessed(String title, String artist, boolean unsure, SongNames.Name n) {
        assertEquals(title, n.title);
        assertEquals(artist, n.artist);
        assertEquals(unsure, n.unsure);
    }

    @Test
    public void aFileNamedForAGameSongIsNeverGivenThatSongsName() {
        guessed("brc bgm (aisle10)", "", true, SongNames.guess("aisle10.adx", "brc_bgm_1a2b3.zip", null));
        guessed("Custom (koto)", "", true, SongNames.guess("KOTO.ADX".toLowerCase(), null, null));
        assertEquals("Aisle 10", SongNames.gameSong("Aisle10.ADX"));
        assertNull(SongNames.gameSong("acquire.adx"));
    }

    @Test
    public void aFilesOwnNameIsReadAsPeopleWriteThem() {
        guessed("Acquire", "2 Mello", false, SongNames.guess("2 Mello - Acquire.adx", "x.zip", null));
        guessed("Acquire", "2 Mello", false, SongNames.guess("03. 2 Mello - Acquire.adx", null, null));
        guessed("Last Hoorah", "", false, SongNames.guess("07_Last_Hoorah.adx", null, null));
        guessed("Last Hoorah", "", false, SongNames.guess("01 Last Hoorah.adx", null, null));
        guessed("99 Problems", "", false, SongNames.guess("99 Problems.adx", null, null));
        guessed("A - B - C", "", false, SongNames.guess("A - B - C.adx", null, null));   /* no telling: whole */
        guessed("1", "", false, SongNames.guess("1.adx", null, null));
    }

    @Test
    public void aNameThePackGaveIsKept() {
        guessed("Acquire", "2 Mello", false, SongNames.guess("aisle10.adx", "p.zip", new SongNames.Name("Acquire", "2 Mello", false)));
    }

    @Test
    public void aPacksTrackListIsRead() {
        String text = "BRC music pack v1.2\r\nInstall: copy to Media\r\n\r\naisle10.adx = 2 Mello - Acquire\r\n"
            + "* koto.adx - Last Hoorah (feat. Someone) v1.5\r\nanswer -> Precious Thing\r\n"
            + "title - the pack's title is not a song\r\nbounce: nor is this\r\nmodel.adx = \r\nvictory.adx -> scrappy.adx\r\n"
            + "nothere.adx = Not In The Zip\r\naisle10.adx = A second go\r\n";
        Map<String, SongNames.Name> n = SongNames.listed(text, new HashSet<>(Arrays.asList(
            "aisle10", "koto", "answer", "title", "bounce", "model", "victory")));
        assertEquals(new HashSet<>(Arrays.asList("aisle10", "koto", "answer")), n.keySet());
        guessed("Acquire", "2 Mello", false, n.get("aisle10"));
        guessed("Last Hoorah (feat. Someone) v1.5", "", false, n.get("koto"));
        guessed("Precious Thing", "", false, n.get("answer"));
    }

    @Test
    public void aNameIsOneCleanLine() {
        assertEquals("Rockin' the \"Mic\" - live", SongNames.clean("  Rockin\u2019 the\t\u201cMic\u201d \u2013\n live\u0007 ", 100));
        assertEquals("", SongNames.clean(" \n\t", 100));
        assertEquals("", SongNames.clean(null, 100));
        assertEquals("caf", SongNames.clean("caf\u00e9", 4));         /* not half a letter */
        assertEquals("caf\u00e9", SongNames.clean("cafe\u0301", 5));  /* joined, then it fits */
        assertEquals("ab", SongNames.clean("ab cd", 3));
    }

    @Test
    public void whatTheDeckWillDraw() {
        assertEquals("ACQUIRE - 2 MELLO", SongNames.onTheDeck("Acquire", "2 Mello"));
        assertEquals("CAFE  1 & (LIVE)", SongNames.onTheDeck("Caf\u00e9 #1 & (Live)", "").replace("CAFE   1", "CAFE  1"));
        assertEquals("", SongNames.onTheDeck("\u30b8\u30a7\u30c3\u30c8", ""));
        assertEquals("", SongNames.onTheDeck("...", ""));
    }

    @Test
    public void theNameFileGoesThereAndBack() throws Exception {
        File d = tmp.getRoot();
        assertNull(SongNames.read(d, "a.b.adx"));
        SongNames.write(d, "a.b.adx", "Acquire", "2 Mello");
        assertEquals("Acquire\n2 Mello\n", new String(Files.readAllBytes(new File(d, "a.b.txt").toPath()), StandardCharsets.UTF_8));
        guessed("Acquire", "2 Mello", false, SongNames.read(d, "a.b.adx"));
        SongNames.write(d, "a.b.adx", "Last Hoorah", "");
        guessed("Last Hoorah", "", false, SongNames.read(d, "a.b.adx"));
        assertArrayEquals(new String[] { "a.b.txt" }, d.list());
        SongNames.write(d, "a.b.adx", "  ", "ignored");
        assertEquals(0, d.list().length);
        Files.write(new File(d, "x.txt").toPath(), "\uFEFFFrom Studio\r\nSomeone\r\n".getBytes(StandardCharsets.UTF_8));
        guessed("From Studio", "Someone", false, SongNames.read(d, "x.adx"));
    }

    /** The table here and the engine's (k_np_names) are one list. Skipped
     *  where the source tree is not beside the test. */
    @Test
    public void theGamesSongsMatchTheEngines() throws Exception {
        File c = new File(System.getProperty("jsrf.root", "../.."), "src/kernel/kernel_file.c");
        org.junit.Assume.assumeTrue(c.isFile());
        String s = new String(Files.readAllBytes(c.toPath()), StandardCharsets.UTF_8);
        s = s.substring(s.indexOf("k_np_names[] = {"));
        s = s.substring(0, s.indexOf("};"));
        Matcher m = Pattern.compile("\\{ \"([^\"]+)\",\\s*\"([^\"]*)\", \"([^\"]*)\" \\}").matcher(s);
        int n = 0;
        while (m.find()) { n++; assertEquals(m.group(3), SongNames.gameSong(m.group(1) + ".adx")); }
        assertEquals(55, n);
    }
}
