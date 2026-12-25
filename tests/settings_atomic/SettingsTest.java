package io.github.eladerino.jsrfencore;

import java.io.File;
import java.io.FileWriter;
import java.nio.file.Files;

/** Host test for the Android Settings store's safe writes (the D6
 *  rework): driven against the real Settings.java with dummy data.
 *  Proves a killed-mid-write settings file leaves the previous good
 *  copy intact and loadable: the write lands through a unique temp,
 *  the previous file is kept as .bak, a leftover temp is ignored,
 *  and a lost file reads (and rebuilds) from its .bak. */
public class SettingsTest {
    static int failures = 0;

    static void check(boolean ok, String what) {
        System.out.println((ok ? "settings_atomic: " : "settings_atomic FAIL: ") + what);
        if (!ok) failures++;
    }

    static void write(File f, String text) throws Exception {
        try (FileWriter w = new FileWriter(f)) { w.write(text); }
    }

    public static void main(String[] args) throws Exception {
        File dir = Files.createTempDirectory("settings-atomic").toFile();
        File f = new File(dir, "settings");
        File bak = new File(f.getPath() + ".bak");

        Settings.set(f, "scale", 2);
        check(Settings.get(f, "scale", -1) == 2, "first set lands and reads back");
        Settings.set(f, "fps", 60);
        check(Settings.get(f, "scale", -1) == 2 && Settings.get(f, "fps", -1) == 60,
              "second key keeps the first");
        check(bak.isFile() && new String(Files.readAllBytes(bak.toPath())).contains("scale=2"),
              ".bak holds the previous whole file");
        Settings.set(f, "scale", 3);
        check(Settings.get(f, "scale", -1) == 3, "update replaces in place");

        // A killed write's leftover: a torn unique temp beside the
        // file. The real file must be untouched and loadable.
        File stray = new File(dir, "settings.123456.tmp");
        write(stray, "scale=9\nfps=");
        check(Settings.get(f, "scale", -1) == 3 && Settings.get(f, "fps", -1) == 60,
              "leftover torn temp ignored, previous good copy intact");

        // The old code's fatal window: the real file gone (its
        // remove-then-rename fallback), only the .bak left. Reads
        // fall back to the .bak, and the next set rebuilds the file.
        Files.delete(f.toPath());
        check(Settings.get(f, "scale", -1) == 2,
              "missing file reads its .bak (the pre-update copy)");
        Settings.set(f, "scale", 4);
        check(f.isFile() && Settings.get(f, "scale", -1) == 4,
              "set after the loss rebuilds the file whole");

        // No temp litter after successful writes.
        boolean litter = false;
        for (File x : dir.listFiles())
            if (x.getName().endsWith(".tmp") && !x.equals(stray)) litter = true;
        check(!litter, "no temp files left behind by completed writes");

        // Review 3: a settings file that is there but cannot be
        // read (an open failure other than simply missing) must be
        // left exactly as it stands by a set -- never rebuilt from
        // the one new line. (Skipped when the process is privileged
        // enough that the permission bit does not block the read.)
        File locked = new File(dir, "locked");
        write(locked, "scale=7\nfps=30\n");
        locked.setReadable(false, false);
        boolean blocked;
        try (java.io.FileInputStream probe = new java.io.FileInputStream(locked)) {
            blocked = false;
        } catch (Exception e) {
            blocked = true;
        }
        if (blocked) {
            Settings.set(locked, "scale", 9);
            locked.setReadable(true, false);
            check(new String(Files.readAllBytes(locked.toPath()))
                      .equals("scale=7\nfps=30\n"),
                  "unreadable settings file left exactly as it stands");
        } else {
            System.out.println("settings_atomic: unreadable-file case skipped (reads not blocked)");
        }

        if (failures > 0) { System.out.println("settings_atomic: FAIL"); System.exit(1); }
        System.out.println("settings_atomic: all checks pass");
    }
}
