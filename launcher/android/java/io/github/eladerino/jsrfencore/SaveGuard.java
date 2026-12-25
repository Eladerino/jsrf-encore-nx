package io.github.eladerino.jsrfencore;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * The save guard for a setup re-pick (S1, Handoffs row 968).
 *
 * The saves live inside the game folder (game/UDATA, game/TDATA), and a
 * re-pick used to delete that whole folder before moving the new copy
 * in: that delete is the second actor of the Dec 22 save wipe. So
 * putting an unpacked tree in place now goes through here, in order:
 *
 *   1. back the save folders up whole, into
 *      files/save-backups/&lt;stamp&gt;-setup/; a failed copy refuses the
 *      swap before anything is deleted;
 *   2. move the save folders out of the old tree into the new one
 *      (taking the place of the empty ones the disc brought);
 *   3. only then delete the old tree and rename the new one in.
 *
 * Plain Java, no Android (SaveGuardTest), apart from java.nio.file for
 * the symlink check, which is there since API 26 and the app's floor
 * is 29.
 */
final class SaveGuard {
    private SaveGuard() {}

    /** The folders inside game/ that hold the player's own data. */
    static final String[] SAVE_DIRS = { "UDATA", "TDATA" };

    static boolean isSymlink(File f) {
        return Files.isSymbolicLink(f.toPath());
    }

    /** Recursive delete that never follows a symlink: a link is deleted
     *  itself and its target is never touched. (The old deleteTree in
     *  SetupActivity walked straight through links: File.listFiles on a
     *  linked folder lists the target's children.) */
    static void deleteTree(File f) {
        if (f == null) return;
        if (!isSymlink(f) && f.isDirectory()) {
            File[] kids = f.listFiles();
            if (kids != null)
                for (File k : kids) deleteTree(k);
        }
        f.delete();
    }

    /** Copy a tree whole. A symlink is never followed into a folder: a
     *  link to a file copies as that file's contents, a link to a
     *  folder is skipped, so a copy stays inside the tree it started
     *  in. Throws on any failure. */
    static void copyTree(File src, File dst) throws IOException {
        if (isSymlink(src)) {
            if (src.isFile()) copyFile(src, dst);
            return;
        }
        if (src.isDirectory()) {
            if (!dst.isDirectory()) {
                dst.mkdirs();
                if (!dst.isDirectory())
                    throw new IOException("could not make the folder " + dst);
            }
            File[] kids = src.listFiles();
            if (kids == null)
                throw new IOException("could not list " + src);
            for (File k : kids) copyTree(k, new File(dst, k.getName()));
            return;
        }
        copyFile(src, dst);
    }

    private static void copyFile(File src, File dst) throws IOException {
        File parent = dst.getParentFile();
        if (parent != null) parent.mkdirs();
        try (InputStream in = new FileInputStream(src);
             OutputStream out = new FileOutputStream(dst)) {
            byte[] buf = new byte[1 << 16];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        }
    }

    /** Copy the save folders of the game tree at gameDir whole into
     *  backupsRoot/&lt;stamp&gt;-setup/. Returns the folder written, or
     *  null when there was nothing to back up. Throws when a copy
     *  fails: the caller must refuse to go on. */
    static File backupSaves(File gameDir, File backupsRoot, String stamp) throws IOException {
        boolean any = false;
        for (String name : SAVE_DIRS)
            if (new File(gameDir, name).exists()) { any = true; break; }
        if (!any) return null;
        File out = new File(backupsRoot, stamp + "-setup");
        for (String name : SAVE_DIRS) {
            File src = new File(gameDir, name);
            if (src.exists()) copyTree(src, new File(out, name));
        }
        pruneSetupBackups(backupsRoot, SETUP_BACKUPS_KEEP, out.getName());
        return out;
    }

    /** How many setup backups are kept (row 1020): the newest few.
     *  The -launch folders sharing the root are the launch backup's
     *  own business (save_backup.h prunes those itself) and are
     *  never touched here. */
    static final int SETUP_BACKUPS_KEEP = 5;

    /** A setup backup's folder name: the caller's stamp
     *  (yyyyMMdd-HHmmss, SetupActivity's stamp) and -setup, nothing
     *  else. */
    private static boolean isSetupName(String name) {
        if (name.length() != 21 || !name.endsWith("-setup")) return false;
        for (int i = 0; i < 15; i++) {
            char c = name.charAt(i);
            if (i == 8) { if (c != '-') return false; }
            else if (c < '0' || c > '9') return false;
        }
        return true;
    }

    /** Delete the oldest setup backups in backupsRoot until keep
     *  remain (the stamp sorts chronologically, so name order is
     *  age order). Only folders with the setup shape go, and only
     *  through deleteTree, which never follows a symlink. */
    static void pruneSetupBackups(File backupsRoot, int keep) {
        pruneSetupBackups(backupsRoot, keep, null);
    }

    /** As above, except protectName -- the folder the caller just
     *  wrote -- is never taken by this pass (Review 3): with the
     *  device clock behind the older stamps it sorts oldest of
     *  all, and the prune its own write triggered would delete
     *  the backup it exists to keep. It still counts toward
     *  keep; the next-oldest goes instead. */
    static void pruneSetupBackups(File backupsRoot, int keep,
                                  String protectName) {
        if (backupsRoot == null || keep < 0) return;
        File[] kids = backupsRoot.listFiles();
        if (kids == null) return;
        List<File> setups = new ArrayList<>();
        for (File k : kids)
            if (k.isDirectory() && !isSymlink(k) && isSetupName(k.getName()))
                setups.add(k);
        Collections.sort(setups);
        while (setups.size() > keep) {
            File victim = null;
            for (File s : setups)
                if (protectName == null ||
                        !s.getName().equals(protectName)) {
                    victim = s;
                    break;
                }
            if (victim == null) break;
            setups.remove(victim);
            deleteTree(victim);
        }
    }

    /** The bytes a copy of the save folders at gameDir would take:
     *  what the free-space check counts beside the unpack itself
     *  (row 1020), because the swap backs the saves up whole before
     *  anything is deleted. Counted the way copyTree copies: a link
     *  to a file counts the file's bytes, a link to a folder is
     *  skipped, never followed into. */
    static long savesSize(File gameDir) {
        long total = 0;
        for (String name : SAVE_DIRS) {
            File src = new File(gameDir, name);
            if (src.exists() || isSymlink(src)) total += treeSize(src);
        }
        return total;
    }

    private static long treeSize(File f) {
        if (isSymlink(f)) return f.isFile() ? f.length() : 0;
        if (f.isDirectory()) {
            long total = 0;
            File[] kids = f.listFiles();
            if (kids != null)
                for (File k : kids) total += treeSize(k);
            return total;
        }
        return f.length();
    }

    /** Move one tree to another place. When both are folders (the
     *  player's folder and the empty one the disc brought), the
     *  contents move across one entry at a time, same-named entries
     *  taking the disc copy's place, folder pairs merging the same
     *  way; the emptied source folder is then removed. A rename does
     *  the move where it can (the normal case inside the app folder);
     *  a copy and delete stands in where it cannot. Throws when a
     *  move fails. */
    static void moveTree(File src, File dst) throws IOException {
        if (!src.exists() && !isSymlink(src)) return;
        if (isSymlink(src) || !src.isDirectory() || !dst.isDirectory()) {
            if (dst.exists() || isSymlink(dst)) deleteTree(dst);
            moveOne(src, dst);
            return;
        }
        File[] kids = src.listFiles();
        if (kids == null)
            throw new IOException("could not list " + src);
        for (File k : kids) moveTree(k, new File(dst, k.getName()));
        if (!src.delete())
            throw new IOException("could not remove the emptied folder " + src);
    }

    private static void moveOne(File src, File dst) throws IOException {
        File parent = dst.getParentFile();
        if (parent != null) parent.mkdirs();
        if (src.renameTo(dst)) return;
        copyTree(src, dst);
        deleteTree(src);
        if (src.exists() || isSymlink(src))
            throw new IOException("could not move " + src + " into place");
    }

    /** Move the save folders out of the old game tree into the new one. */
    static void moveSaves(File oldGame, File newTree) throws IOException {
        for (String name : SAVE_DIRS) {
            File src = new File(oldGame, name);
            if (src.exists() || isSymlink(src))
                moveTree(src, new File(newTree, name));
        }
    }

    /** Put the unpacked tree newTree in place of the game folder dest,
     *  keeping the saves, in the order at the top of this file. Returns
     *  an error sentence, or null when the new tree is in place.
     *
     *  On an error the saves are left where they can be found: a failed
     *  backup changes nothing at all; a failed move puts back what it
     *  moved before answering (and the error names the backup folder
     *  when even that falls short); a failed final rename moves the
     *  saves back into a fresh game folder, so they stay in place
     *  whatever happens to the unpacked tree. */
    static String installTree(File newTree, File dest, File backupsRoot, String stamp) {
        File backup;
        try {
            backup = backupSaves(dest, backupsRoot, stamp);
        } catch (IOException e) {
            return "Your saves could not be backed up, so nothing was changed: "
                    + e.getMessage();
        }
        try {
            moveSaves(dest, newTree);
        } catch (IOException e) {
            try {
                moveSaves(newTree, dest);
            } catch (IOException ignored) {
                /* the backup named below still holds them */
            }
            return "Your saves could not be carried into the new copy, so the old "
                    + "one was left in place"
                    + (backup != null ? " (a backup is in " + backup.getAbsolutePath() + ")" : "")
                    + ": " + e.getMessage();
        }
        deleteTree(dest);
        if (!newTree.renameTo(dest)) {
            if (dest.mkdirs()) {
                try {
                    moveSaves(newTree, dest);
                } catch (IOException ignored) {
                    /* the backup still holds them */
                }
            }
            return "Could not move the unpacked game into place.";
        }
        return null;
    }
}
