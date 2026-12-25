package io.github.eladerino.jsrfencore;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.util.Arrays;

/**
 * S1 host test for SaveGuard (Handoffs row 968): a plain main (no
 * JUnit on the build route), run with
 *   launcher/android/test/run_save_guard_test.sh
 * which compiles SaveGuard.java and this file with javac and runs it.
 * Every check throws on failure, so a clean run prints the pass line.
 *
 * It builds a fake app folder in a temp dir: an old game tree holding
 * sentinel saves, an unpacked new tree, and an "outside" folder that
 * symlinks in the trees point at. It then runs the same swap
 * SetupActivity runs (SaveGuard.installTree) and checks the saves
 * survive byte for byte, the backup folder is there, a failed backup
 * refuses before anything is deleted, and no delete or move ever
 * follows a symlink out of the tree.
 */
public class SaveGuardTest {

    private static final String STAMP = "20261223-010203";

    private static void ok(boolean cond, String what) {
        if (!cond) throw new AssertionError(what);
    }

    private static void bytes(byte[] want, File got, String what) throws IOException {
        ok(got.isFile(), what + ": missing file " + got);
        byte[] b = Files.readAllBytes(got.toPath());
        if (!Arrays.equals(want, b))
            throw new AssertionError(what + ": bytes differ in " + got);
    }

    private static File write(File f, byte[] data) throws IOException {
        File p = f.getParentFile();
        if (p != null) p.mkdirs();
        Files.write(f.toPath(), data);
        return f;
    }

    private static byte[] pattern(int seed, int len) {
        byte[] b = new byte[len];
        for (int i = 0; i < len; i++) b[i] = (byte) (seed + i * 31);
        return b;
    }

    private static void rm(File f) {
        /* The test's own cleanup: plain, and only ever aimed at the
         * temp dir the test made. */
        if (f == null || !f.exists()) return;
        File[] kids = f.isDirectory() && !Files.isSymbolicLink(f.toPath()) ? f.listFiles() : null;
        if (kids != null) for (File k : kids) rm(k);
        f.delete();
    }

    public static void main(String[] args) throws Exception {
        File base = Files.createTempDirectory("saveguard").toFile();
        try {
            swapKeepsSavesByteForByte(new File(base, "case1"));
            backupFailureRefusesBeforeAnyDelete(new File(base, "case2"));
            deleteTreeSparesSymlinkTargets(new File(base, "case3"));
            firstInstallHasNothingToGuard(new File(base, "case4"));
            setupBackupsPruneToNewestFive(new File(base, "case5"));
            savesSizeCountsWhatTheCopyCopies(new File(base, "case6"));
            setupPruneProtectsTheJustWritten(new File(base, "case7"));
        } finally {
            rm(base);
        }
        System.out.println("SaveGuardTest: all cases pass");
    }

    /** The whole swap, as SetupActivity runs it: the old tree's saves
     *  land in the new tree byte for byte, the backup folder holds the
     *  same bytes, the disc's empty save folders are replaced, and a
     *  symlink inside UDATA moves as a link without its target ever
     *  being read as part of the tree. */
    private static void swapKeepsSavesByteForByte(File dir) throws Exception {
        File files = new File(dir, "files");
        File dest = new File(files, "game");
        File tmp = new File(files, "game.unpacking");
        File backups = new File(files, "save-backups");
        File outside = new File(dir, "outside");
        byte[] precious = pattern(7, 512);
        write(new File(outside, "precious.bin"), precious);

        /* The old tree: a game, with the player's saves in it. */
        byte[] saveDat = pattern(1, 4096);
        byte[] saveMeta = pattern(2, 64);
        byte[] tdata = pattern(3, 128);
        write(new File(dest, "default.xbe"), pattern(9, 100));
        write(new File(dest, "Media/stock.dat"), pattern(9, 100));
        write(new File(dest, "UDATA/5345000a/85BE4CFBC301/save.dat"), saveDat);
        write(new File(dest, "UDATA/5345000a/85BE4CFBC301/SaveMeta.xbx"), saveMeta);
        write(new File(dest, "TDATA/5345000a/settings.bin"), tdata);
        Files.createSymbolicLink(new File(dest, "UDATA/linked").toPath(), outside.toPath());

        /* The new tree: the disc's copy, with its own empty save
         * folders and no TDATA at all. */
        byte[] xbe = pattern(5, 100);
        write(new File(tmp, "default.xbe"), xbe);
        write(new File(tmp, "Media/stock.dat"), pattern(5, 100));
        ok(new File(tmp, "UDATA/5345000a/85BE4CFBC301").mkdirs(), "case1: make disc save folder");

        String err = SaveGuard.installTree(tmp, dest, backups, STAMP);
        ok(err == null, "case1: swap refused: " + err);

        /* The new game is in place, with the player's saves in it. */
        bytes(xbe, new File(dest, "default.xbe"), "case1: new game in place");
        bytes(saveDat, new File(dest, "UDATA/5345000a/85BE4CFBC301/save.dat"), "case1: save.dat carried");
        bytes(saveMeta, new File(dest, "UDATA/5345000a/85BE4CFBC301/SaveMeta.xbx"), "case1: SaveMeta carried");
        bytes(tdata, new File(dest, "TDATA/5345000a/settings.bin"), "case1: TDATA carried");
        ok(!tmp.exists(), "case1: the unpacking folder was renamed away");

        /* The backup folder holds the same bytes. */
        File bak = new File(backups, STAMP + "-setup");
        bytes(saveDat, new File(bak, "UDATA/5345000a/85BE4CFBC301/save.dat"), "case1: backup save.dat");
        bytes(saveMeta, new File(bak, "UDATA/5345000a/85BE4CFBC301/SaveMeta.xbx"), "case1: backup SaveMeta");
        bytes(tdata, new File(bak, "TDATA/5345000a/settings.bin"), "case1: backup TDATA");

        /* The link moved as a link; what it points at was never touched. */
        ok(Files.isSymbolicLink(new File(dest, "UDATA/linked").toPath()), "case1: link stayed a link");
        bytes(precious, new File(outside, "precious.bin"), "case1: symlink target untouched");
    }

    /** A backup that cannot be written refuses the swap before
     *  anything is deleted: the old tree stands exactly as it was. */
    private static void backupFailureRefusesBeforeAnyDelete(File dir) throws Exception {
        File files = new File(dir, "files");
        File dest = new File(files, "game");
        File tmp = new File(files, "game.unpacking");
        byte[] saveDat = pattern(1, 2048);
        byte[] xbe = pattern(9, 100);
        write(new File(dest, "default.xbe"), xbe);
        write(new File(dest, "Media/stock.dat"), pattern(9, 100));
        write(new File(dest, "UDATA/5345000a/85BE4CFBC301/save.dat"), saveDat);
        write(new File(tmp, "default.xbe"), pattern(5, 100));
        write(new File(tmp, "Media/stock.dat"), pattern(5, 100));
        /* save-backups as a plain file: no backup folder can be made
         * under it, so the copy must fail. */
        write(new File(files, "save-backups"), pattern(0, 16));

        String err = SaveGuard.installTree(tmp, dest, new File(files, "save-backups"), STAMP);
        ok(err != null, "case2: swap went ahead despite the failed backup");

        bytes(xbe, new File(dest, "default.xbe"), "case2: old game still in place");
        bytes(saveDat, new File(dest, "UDATA/5345000a/85BE4CFBC301/save.dat"), "case2: saves untouched");
        ok(new File(tmp, "default.xbe").isFile(), "case2: unpacked tree untouched");
    }

    /** deleteTree on a tree full of links deletes the links and the
     *  tree, and nothing the links point at. */
    private static void deleteTreeSparesSymlinkTargets(File dir) throws Exception {
        File outside = new File(dir, "outside");
        byte[] precious = pattern(7, 512);
        byte[] preciousFile = pattern(8, 256);
        write(new File(outside, "precious.bin"), precious);
        write(new File(dir, "outside-file.bin"), preciousFile);

        File tree = new File(dir, "tree");
        write(new File(tree, "real/file.bin"), pattern(1, 32));
        Files.createSymbolicLink(new File(tree, "dir-link").toPath(), outside.toPath());
        Files.createSymbolicLink(new File(tree, "file-link").toPath(),
                                 new File(dir, "outside-file.bin").toPath());
        Files.createSymbolicLink(new File(tree, "real/inner-link").toPath(), outside.toPath());

        SaveGuard.deleteTree(tree);
        ok(!tree.exists(), "case3: tree still there");
        bytes(precious, new File(outside, "precious.bin"), "case3: linked folder's contents untouched");
        bytes(preciousFile, new File(dir, "outside-file.bin"), "case3: linked file untouched");
    }

    /** Row 1020: seven setup backups land, the newest five stay.
     *  The two oldest go whole; the neighbours in the same root (a
     *  -launch folder, an unrelated folder, a plain file wearing a
     *  setup name) are not the setup family's and survive; the
     *  saves themselves are never touched. */
    private static void setupBackupsPruneToNewestFive(File dir) throws Exception {
        File files = new File(dir, "files");
        File dest = new File(files, "game");
        File backups = new File(files, "save-backups");
        byte[] saveDat = pattern(1, 2048);
        write(new File(dest, "UDATA/5345000a/85BE4CFBC301/save.dat"), saveDat);
        write(new File(dest, "TDATA/5345000a/settings.bin"), pattern(3, 128));

        String[] stamps = { "20261220-000001", "20261221-000002", "20261222-000003",
                            "20261223-000004", "20261224-000005", "20261225-000006",
                            "20261226-000007" };
        for (String s : stamps) {
            File out = SaveGuard.backupSaves(dest, backups, s);
            ok(out != null && out.isDirectory(), "case5: backup made for " + s);
        }
        ok(!new File(backups, stamps[0] + "-setup").exists(), "case5: oldest setup backup survived");
        ok(!new File(backups, stamps[1] + "-setup").exists(), "case5: second setup backup survived");
        for (int i = 2; i < stamps.length; i++)
            ok(new File(backups, stamps[i] + "-setup").isDirectory(),
               "case5: kept backup missing: " + stamps[i]);
        bytes(saveDat, new File(backups, stamps[6] + "-setup/UDATA/5345000a/85BE4CFBC301/save.dat"),
              "case5: newest backup's bytes");

        /* Neighbours planted after the fact are not pruned either:
         * prune once more by hand and check them. */
        byte[] launchBytes = pattern(4, 64);
        write(new File(backups, "20261219-000000-launch/UDATA/x.bin"), launchBytes);
        write(new File(backups, "keep-me/note.txt"), pattern(5, 32));
        write(new File(backups, "20261227-000008-setup"), pattern(6, 16));
        SaveGuard.pruneSetupBackups(backups, SaveGuard.SETUP_BACKUPS_KEEP);
        bytes(launchBytes, new File(backups, "20261219-000000-launch/UDATA/x.bin"),
              "case5: launch backup untouched");
        ok(new File(backups, "keep-me/note.txt").isFile(), "case5: unrelated folder untouched");
        ok(new File(backups, "20261227-000008-setup").isFile(), "case5: file with a setup name untouched");

        /* The saves in the game tree are exactly as they were. */
        bytes(saveDat, new File(dest, "UDATA/5345000a/85BE4CFBC301/save.dat"), "case5: saves untouched");
    }

    /** Review 3: a backup written with the clock behind the older
     *  stamps sorts oldest of all; the prune its own write triggers
     *  must not take it. The just-written folder survives and the
     *  next-oldest goes instead. */
    private static void setupPruneProtectsTheJustWritten(File dir) throws Exception {
        File files = new File(dir, "files");
        File dest = new File(files, "game");
        File backups = new File(files, "save-backups");
        byte[] saveDat = pattern(1, 2048);
        write(new File(dest, "UDATA/5345000a/85BE4CFBC301/save.dat"), saveDat);
        String[] stamps = { "20261221-000001", "20261222-000002", "20261223-000003",
                            "20261224-000004", "20261225-000005" };
        for (String s : stamps)
            ok(SaveGuard.backupSaves(dest, backups, s) != null, "case7: backup " + s);
        /* The clock runs behind: this write stamps older than all five. */
        File out = SaveGuard.backupSaves(dest, backups, "20260101-000000");
        ok(out != null, "case7: skewed backup refused");
        ok(new File(backups, "20260101-000000-setup").isDirectory(),
           "case7: the just-written backup was pruned by its own pass");
        ok(!new File(backups, "20261221-000001-setup").exists(),
           "case7: the next-oldest should have gone instead");
        for (int i = 1; i < stamps.length; i++)
            ok(new File(backups, stamps[i] + "-setup").isDirectory(),
               "case7: kept backup missing: " + stamps[i]);
        bytes(saveDat, new File(backups, "20260101-000000-setup/UDATA/5345000a/85BE4CFBC301/save.dat"),
              "case7: skewed backup's bytes");
    }

    /** Row 1020: savesSize counts what backupSaves would copy: the
     *  real files, a link to a file at its target's size, and not a
     *  link to a folder (skipped, never followed). */
    private static void savesSizeCountsWhatTheCopyCopies(File dir) throws Exception {
        File files = new File(dir, "files");
        File dest = new File(files, "game");
        File outside = new File(dir, "outside");
        write(new File(dest, "UDATA/a.bin"), pattern(1, 1000));
        write(new File(dest, "UDATA/sub/b.bin"), pattern(2, 500));
        write(new File(dest, "TDATA/c.bin"), pattern(3, 250));
        write(new File(outside, "linked.bin"), pattern(4, 300));
        write(new File(outside, "folder/inner.bin"), pattern(5, 700));
        Files.createSymbolicLink(new File(dest, "UDATA/linked-file").toPath(),
                                 new File(outside, "linked.bin").toPath());
        Files.createSymbolicLink(new File(dest, "UDATA/linked-dir").toPath(),
                                 new File(outside, "folder").toPath());
        ok(SaveGuard.savesSize(dest) == 1000 + 500 + 250 + 300,
           "case6: savesSize = " + SaveGuard.savesSize(dest));
        ok(SaveGuard.savesSize(new File(files, "no-game")) == 0, "case6: absent tree counts zero");
    }

    /** A first install (no game folder yet, nothing to guard) goes
     *  through and makes no backup folder. */
    private static void firstInstallHasNothingToGuard(File dir) throws Exception {
        File files = new File(dir, "files");
        File dest = new File(files, "game");
        File tmp = new File(files, "game.unpacking");
        File backups = new File(files, "save-backups");
        byte[] xbe = pattern(5, 100);
        write(new File(tmp, "default.xbe"), xbe);
        write(new File(tmp, "Media/stock.dat"), pattern(5, 100));

        String err = SaveGuard.installTree(tmp, dest, backups, STAMP);
        ok(err == null, "case4: first install refused: " + err);
        bytes(xbe, new File(dest, "default.xbe"), "case4: game in place");
        ok(!backups.exists(), "case4: a backup folder was made out of nothing");
    }
}
