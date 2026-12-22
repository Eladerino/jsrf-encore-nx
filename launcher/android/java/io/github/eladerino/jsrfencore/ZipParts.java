package io.github.eladerino.jsrfencore;

import java.io.File;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * A zip of the extracted game folder, whole or split into parts
 * (name.zip.part00, .part01 ... or .zip.001, .002 ...), which are the
 * zip's bytes cut in pieces: read one after the other, they are the zip.
 * Plain Java, no Android (ZipPartsTest).
 */
final class ZipParts {
    private ZipParts() {}

    private static final Pattern PART = Pattern.compile("^(.*?)\\.(?:part)?(\\d{1,4})$", Pattern.CASE_INSENSITIVE);

    /** A zip, or a numbered part of one. */
    static boolean isZipName(String name) {
        String n = name.toLowerCase(Locale.ROOT);
        if (n.endsWith(".zip")) return true;
        Matcher m = PART.matcher(n);
        return m.matches() && (m.group(1).endsWith(".zip") || n.matches(".*\\.part\\d{1,4}$"));
    }

    /** The part's number, or -1 for a name with none. */
    static int number(String name) {
        Matcher m = PART.matcher(name);
        return m.matches() ? Integer.parseInt(m.group(2)) : -1;
    }

    /** By name, the part numbers as numbers (part2 before part10). */
    static int compare(String a, String b) {
        Matcher ma = PART.matcher(a), mb = PART.matcher(b);
        if (ma.matches() && mb.matches()) {
            int c = ma.group(1).compareToIgnoreCase(mb.group(1));
            if (c != 0) return c;
            return Integer.compare(Integer.parseInt(ma.group(2)), Integer.parseInt(mb.group(2)));
        }
        return a.compareToIgnoreCase(b);
    }

    /** Names already in order: a sentence for the player if a part is
     *  missing in the run, null if they are all there (or not parts). */
    static String missing(List<String> sorted) {
        if (sorted.size() < 2) return null;
        int first = number(sorted.get(0));
        if (first < 0) return null;
        if (first > 1) return "The first part is missing: choose all the parts at once.";
        for (int k = 1; k < sorted.size(); k++) {
            int n = number(sorted.get(k));
            if (n != first + k)
                return "Part " + (first + k) + " is missing: choose all the parts at once.";
        }
        return null;
    }

    /** Where an entry goes under `dir`, or null for a name that would land
     *  outside it. */
    static File target(File dir, String entry) throws IOException {
        String e = entry.replace('\\', '/');
        while (e.startsWith("/")) e = e.substring(1);
        if (e.isEmpty()) return null;
        File out = new File(dir, e);
        String base = dir.getCanonicalPath() + File.separator;
        String path = out.getCanonicalPath();
        if (!(path + (e.endsWith("/") ? File.separator : "")).startsWith(base) && !path.equals(dir.getCanonicalPath()))
            return null;
        return out;
    }

    static boolean isGame(File d) {
        return new File(d, "default.xbe").isFile() && new File(d, "Media").isDirectory();
    }

    /** The folder with default.xbe and Media in it: the unpacked folder
     *  itself, or one or two folders down. null if there is none. */
    static File gameRoot(File dir) {
        List<File> level = new ArrayList<>();
        level.add(dir);
        for (int depth = 0; depth < 3; depth++) {
            List<File> next = new ArrayList<>();
            for (File d : level) {
                if (isGame(d)) return d;
                File[] kids = d.listFiles();
                if (kids != null)
                    for (File k : kids) if (k.isDirectory() && !k.getName().startsWith("__MACOSX")) next.add(k);
            }
            level = next;
        }
        return null;
    }
}
