package io.github.eladerino.jsrfencore;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

import static org.junit.Assert.*;

public class ZipPartsTest {
    @Rule public TemporaryFolder tmp = new TemporaryFolder();

    @Test
    public void zipsAndTheirPartsAreZips() {
        assertTrue(ZipParts.isZipName("game.zip"));
        assertTrue(ZipParts.isZipName("jsrf-game-extracted.zip.part00"));
        assertTrue(ZipParts.isZipName("game.zip.001"));
        assertFalse(ZipParts.isZipName("JSRF.iso"));
        assertFalse(ZipParts.isZipName("disc.iso.001"));
    }

    @Test
    public void partsSortByNumber() {
        List<String> n = new ArrayList<>(Arrays.asList("g.zip.part10", "g.zip.part2", "g.zip.part00", "g.zip.part1"));
        n.sort(ZipParts::compare);
        assertEquals(Arrays.asList("g.zip.part00", "g.zip.part1", "g.zip.part2", "g.zip.part10"), n);
    }

    @Test
    public void aGapInThePartsIsSaid() {
        assertNull(ZipParts.missing(Arrays.asList("g.zip.part00", "g.zip.part01", "g.zip.part02")));
        assertNull(ZipParts.missing(Arrays.asList("g.zip.001", "g.zip.002")));
        assertNotNull(ZipParts.missing(Arrays.asList("g.zip.part00", "g.zip.part02")));
        assertNotNull(ZipParts.missing(Arrays.asList("g.zip.part03", "g.zip.part04")));
        assertNull(ZipParts.missing(Arrays.asList("game.zip")));
    }

    @Test
    public void entriesStayInTheFolder() throws Exception {
        File d = tmp.newFolder("out");
        assertEquals(new File(d, "Media/a.bin").getCanonicalPath(),
                ZipParts.target(d, "Media/a.bin").getCanonicalPath());
        assertNull(ZipParts.target(d, "../evil"));
        assertNull(ZipParts.target(d, "Media/../../evil"));
        assertNotNull(ZipParts.target(d, "/default.xbe"));
    }

    @Test
    public void theGameFolderIsFoundUpToTwoDown() throws Exception {
        File d = tmp.newFolder("u");
        assertNull(ZipParts.gameRoot(d));
        File g = new File(d, "JSRF/game");
        new File(g, "Media").mkdirs();
        assertTrue(new File(g, "default.xbe").createNewFile());
        assertEquals(g.getCanonicalPath(), ZipParts.gameRoot(d).getCanonicalPath());
    }
}
