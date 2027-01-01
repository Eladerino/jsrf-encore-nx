package io.github.eladerino.jsrfencore;

import android.content.Context;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.IOException;

/** The plain settings file, written by the setup screen and read back by
 *  the engine library at start (port/android/jsrf_android.c's cfg_get).
 *  One "key=value" per line, ints only -- the format the desktop
 *  launchers' settings file has always used.
 *
 *  Writes are safe (the D6 rework, matching port/safe_write.h on the
 *  native side): the new contents go to a temp file unique to this
 *  write, are flushed and synced, the previous file is kept as
 *  <name>.bak, and the temp is renamed over the file. The old code
 *  wrote through one shared "settings.tmp" name and, when the rename
 *  refused to replace, deleted the real file and renamed again -- a
 *  crash in that window lost the settings, and two writers could
 *  share the temp. Reads fall back to the .bak when the file itself
 *  is missing, and a leftover temp from a killed write is ignored. */
final class Settings {
    private Settings() {}

    static File file(Context c) {
        return new File(c.getExternalFilesDir(null), "settings");
    }

    static synchronized int get(Context c, String key, int def) {
        return get(file(c), key, def);
    }

    static synchronized void set(Context c, String key, int value) {
        set(file(c), key, value);
    }

    /** File-based core, kept free of Context so the host test
     *  (tests/settings_atomic) can drive it directly. */
    static int get(File f, String key, int def) {
        File src = f.isFile() ? f : new File(f.getPath() + ".bak");
        if (!src.isFile()) return def;
        try (BufferedReader r = new BufferedReader(new FileReader(src))) {
            String line;
            while ((line = r.readLine()) != null) {
                int eq = line.indexOf('=');
                if (eq > 0 && line.substring(0, eq).equals(key)) {
                    try {
                        return Integer.parseInt(line.substring(eq + 1).trim());
                    } catch (NumberFormatException e) {
                        return def;
                    }
                }
            }
        } catch (IOException e) {
            return def;
        }
        return def;
    }

    static void set(File f, String key, int value) {
        StringBuilder out = new StringBuilder();
        boolean done = false;
        File src = f.isFile() ? f : new File(f.getPath() + ".bak");
        if (src.isFile() && !src.canRead()) {
            // Not this app's to read (put there over adb, say): kept
            // aside whole, or every change would be refused from now
            // on without a word (port/safe_write.h, safe_store_aside).
            File to = new File(src.getPath() + ".unreadable");
            for (int k = 2; to.exists() && k < 10; k++)
                to = new File(src.getPath() + ".unreadable" + k);
            if (to.exists() || !src.renameTo(to)) return;
            src = f.isFile() ? f : new File(f.getPath() + ".bak");
        }
        if (src.isFile()) {
            try (BufferedReader r = new BufferedReader(new FileReader(src))) {
                String line;
                while ((line = r.readLine()) != null) {
                    int eq = line.indexOf('=');
                    if (eq > 0 && line.substring(0, eq).equals(key)) {
                        if (!done) {
                            out.append(key).append('=').append(value).append('\n');
                            done = true;
                        }
                    } else {
                        out.append(line).append('\n');
                    }
                }
            } catch (IOException e) {
                // The file is there but could not be read whole --
                // an open failure other than simply missing, or an
                // error mid-read. Writing back only what was read
                // would lose the rest of the store, so it is left
                // exactly as it stands (Review 3).
                return;
            }
        }
        if (!done) out.append(key).append('=').append(value).append('\n');

        File tmp = null;
        try {
            tmp = File.createTempFile(f.getName() + ".", ".tmp",
                    f.getParentFile());
            try (FileOutputStream os = new FileOutputStream(tmp)) {
                os.write(out.toString().getBytes("UTF-8"));
                os.flush();
                os.getFD().sync();
            }
            File bak = new File(f.getPath() + ".bak");
            if (f.isFile()) {
                if (bak.exists() && !bak.delete()) return;
                if (!f.renameTo(bak)) return;
            }
            if (!tmp.renameTo(f)) {
                // Put the previous file back rather than lose it.
                if (!f.exists() && bak.isFile()) bak.renameTo(f);
                return;
            }
            tmp = null;   // renamed into place
        } catch (IOException e) {
            // The previous file (or its .bak) still stands.
        } finally {
            if (tmp != null) tmp.delete();
        }
    }

    /** The swipe and the controller's stick share CAMERA SPEED and the two
     *  invert switches from 0.7.0. Before, the swipe had its own (lookspeed
     *  1 to 5, lookinvx, lookinvy). Once, where the two differ: the one that
     *  was changed from its default is kept, and where both were, the
     *  swipe's while the on-screen controls are on, or else the
     *  controller's. The old lines stay, so an older build still finds
     *  them. Runs before the engine reads the file. */
    static synchronized void shareCamera(File f) {
        if (!f.isFile() || get(f, "cam_shared", 0) != 0) return;
        final int[] percent = { 50, 75, 100, 150, 200 };
        int step = Math.max(1, Math.min(percent.length, get(f, "lookspeed", 3)));
        boolean touch = get(f, "touch", 1) != 0;
        share(f, "cam_speed", percent[step - 1], 100, touch);
        share(f, "cam_invert_x", get(f, "lookinvx", 0) != 0 ? 1 : 0, 0, touch);
        share(f, "cam_invert_y", get(f, "lookinvy", 0) != 0 ? 1 : 0, 0, touch);
        set(f, "cam_shared", 1);
    }

    private static void share(File f, String key, int swipe, int def, boolean touch) {
        int stick = get(f, key, def);
        if (swipe == stick || swipe == def || (stick != def && !touch)) return;
        set(f, key, swipe);
    }
}
