package io.github.eladerino.jsrfencore;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.Charset;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * ADD CUSTOM TRACKS in two steps, with the naming between them: read()
 * takes what the player picked, loose .adx files or zips of them, into a
 * waiting folder and works out a first name for each; add() moves the ones
 * they kept into custom_tracks with their names. Nothing is in the menu's
 * list until add(), and no track already there is ever replaced by a
 * different one. Plain Java, no Android (TrackImportTest).
 */
final class TrackImport {
    /** The menu lists this many (CUSTOM_MAX in nv2a_dk_menu.c). */
    static final int TRACKS_MAX = 64;
    /** A read-me longer than this is not a track list. */
    private static final int TEXT_MAX = 64 * 1024;
    /** Far past any song: a zip can claim to hold anything. */
    private static final long SONG_MAX = 512L * 1024 * 1024;

    /** One song waiting for its name. The screen changes title, artist and
     *  keep; the rest is what was found. */
    static final class Song {
        /** The .adx as it stands now: in the waiting folder, or (list())
         *  in custom_tracks. */
        File file;
        /** Its own file name, as picked or in the zip. */
        String leaf;
        String title, artist;
        /** The name is only a placeholder: the file is named for the game
         *  song it stands in for. */
        boolean unsure;
        boolean keep = true;
        int seconds;
    }

    final File waiting;
    final List<Song> songs = new ArrayList<>();
    /** What was not taken, a line each: "name: why". */
    final List<String> left = new ArrayList<>();
    private int mCount;

    TrackImport(File waiting) throws IOException {
        this.waiting = waiting;
        clear();
        if (!waiting.isDirectory() && !waiting.mkdirs()) throw new IOException("the folder could not be made");
    }

    /** Empties the waiting folder (files only: nothing else is ever put
     *  there) and removes it. */
    void clear() {
        File[] old = waiting.listFiles();
        if (old != null) for (File f : old) if (f.isFile()) f.delete();
        waiting.delete();
    }

    /* ---- reading what was picked ---- */

    /** One picked file. free is the room on the phone in bytes; a song that
     *  would leave less than 200 MB of it is not taken. */
    void read(InputStream raw, String name, long free) {
        BufferedInputStream in = new BufferedInputStream(raw, 1 << 16);
        try {
            byte[] h = new byte[8];
            in.mark(16);
            int n = CustomTracks.readFully(in, h);
            in.reset();
            if (n >= 4 && h[0] == 'P' && h[1] == 'K') {
                readZip(in, name, free);
            } else if (n >= 6 && (h[0] == '7' && h[1] == 'z' && (h[2] & 0xFF) == 0xBC
                                  || h[0] == 'R' && h[1] == 'a' && h[2] == 'r' && h[3] == '!')) {
                left.add(name + ": only zip files can be opened here. Unpack it on the phone, then pick the .adx files");
            } else {
                Song s = stage(in, name, free);
                if (s != null) named(s, null, null);
            }
        } catch (IOException e) {
            left.add(name + ": it could not be copied (" + why(e) + ")");
        }
    }

    private static String why(Exception e) {
        return e.getMessage() != null ? e.getMessage() : e.getClass().getSimpleName();
    }

    private void readZip(InputStream in, String zip, long free) {
        List<Song> got = new ArrayList<>();
        Map<String, String> texts = new HashMap<>();   /* path without .txt, lower case */
        Map<String, Song> paths = new HashMap<>();     /* path without .adx, lower case */
        StringBuilder all = new StringBuilder();
        int adx = 0;
        /* Old zips name their files in the DOS character set; one that says
         * it is UTF-8 is read as that either way. */
        Charset cs = Charset.isSupported("IBM437") ? Charset.forName("IBM437") : StandardCharsets.ISO_8859_1;
        try (ZipInputStream z = new ZipInputStream(in, cs)) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                String path = e.getName().replace('\\', '/');
                String leaf = path.substring(path.lastIndexOf('/') + 1);
                String low = path.toLowerCase(Locale.ROOT);
                if (e.isDirectory() || leaf.isEmpty() || leaf.startsWith(".") || low.startsWith("__macosx/")) continue;
                if (low.endsWith(".adx")) {
                    adx++;
                    Song s = stage(new Unclosed(z), leaf, free - used());
                    if (s == null) continue;
                    got.add(s);
                    paths.put(low.substring(0, low.length() - 4), s);
                } else if (low.endsWith(".txt") || low.endsWith(".md") || low.endsWith(".nfo")) {
                    String t = text(z);
                    if (t == null) continue;
                    if (low.endsWith(".txt")) texts.put(low.substring(0, low.length() - 4), t);
                    all.append(t).append('\n');
                }
            }
        } catch (IOException | IllegalArgumentException ex) {
            left.add(zip + ": the zip could not be read to its end (" + why(ex) + ")");
        }
        if (adx == 0) {
            left.add(zip + ": there are no .adx files in it");
            return;
        }
        HashSet<String> stems = new HashSet<>();
        for (Song s : got) stems.add(SongNames.stem(s.leaf).toLowerCase(Locale.ROOT));
        Map<String, SongNames.Name> listed = SongNames.listed(all.toString(), stems);
        for (Map.Entry<String, Song> p : paths.entrySet()) {
            Song s = p.getValue();
            String t = texts.get(p.getKey());
            String stem = SongNames.stem(s.leaf).toLowerCase(Locale.ROOT);
            SongNames.Name known = t == null || reserved(stem) ? null : SongNames.parse(t);
            named(s, zip, known != null ? known : listed.get(stem));
        }
        got.sort((a, b) -> a.leaf.compareToIgnoreCase(b.leaf));
        /* named() put them at the end in the map's order: put them in the
         * order the player will know them by. */
        songs.removeAll(got);
        songs.addAll(got);
    }

    private long used() {
        long n = 0;
        File[] f = waiting.listFiles();
        if (f != null) for (File x : f) n += x.length();
        return n;
    }

    /** A zip entry's stream, which must stay open for the next entry. */
    private static final class Unclosed extends FilterInputStream {
        Unclosed(InputStream in) { super(in); }
        @Override public void close() { }
    }

    private static String text(InputStream in) throws IOException {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        byte[] buf = new byte[4096];
        for (int n; (n = in.read(buf)) > 0; ) {
            if (b.size() + n > TEXT_MAX) return null;
            b.write(buf, 0, n);
        }
        try {
            return StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(b.toByteArray())).toString();
        } catch (CharacterCodingException e) {
            return new String(b.toByteArray(), StandardCharsets.ISO_8859_1);
        }
    }

    /** Copies one song into the waiting folder, or says why not. */
    private Song stage(InputStream in, String name, long free) throws IOException {
        final long room = Math.min(SONG_MAX, free - 200L * 1024 * 1024);
        InputStream capped = new FilterInputStream(in) {
            long got;
            @Override public int read(byte[] b, int off, int len) throws IOException {
                int n = super.read(b, off, len);
                if (n > 0 && (got += n) > room)
                    throw new IOException(room == SONG_MAX ? "it is too big for a song" : "the phone is almost full");
                return n;
            }
        };
        CustomTracks.Result r = CustomTracks.copy(capped, "song" + mCount++, waiting);
        if (r.saved == null) {
            left.add(name + ": " + r.why);
            return null;
        }
        Song s = new Song();
        s.file = new File(waiting, r.saved);
        s.leaf = name;
        s.seconds = seconds(s.file);
        return s;
    }

    private void named(Song s, String zip, SongNames.Name known) {
        SongNames.Name n = SongNames.guess(s.leaf, zip, known);
        s.title = n.title;
        s.artist = n.artist;
        s.unsure = n.unsure;
        songs.add(s);
    }

    /** How long a track runs, from its header: 0 when it cannot be read. */
    static int seconds(File f) {
        byte[] h = new byte[32];
        try (InputStream in = new FileInputStream(f)) {
            if (!CustomTracks.isAdx(h, CustomTracks.readFully(in, h))) return 0;
        } catch (IOException e) {
            return 0;
        }
        ByteBuffer b = ByteBuffer.wrap(h);
        return (int) ((b.getInt(12) & 0xFFFFFFFFL) / (b.getInt(8) & 0xFFFFFFFFL));
    }

    /* ---- the folder ---- */

    /** titles.txt is Encore Studio's table and README.txt the folder's own
     *  note: a track of either name could not have a name file. */
    private static boolean reserved(String stem) {
        return stem.equals("titles") || stem.equals("readme");
    }

    private static String[] adxIn(File dir) {
        String[] f = dir.list((d, n) -> !n.startsWith(".") && n.toLowerCase(Locale.ROOT).endsWith(".adx"));
        return f == null ? new String[0] : f;
    }

    /** How many more songs the menu's list has room for. */
    static int room(File dir) {
        int n = 0;
        for (String f : adxIn(dir)) if (seconds(new File(dir, f)) > 0) n++;
        return Math.max(0, TRACKS_MAX - n);
    }

    /** The songs already in the folder, for renaming. One Encore Studio
     *  named (titles.txt) shows its file name here until it is given a name
     *  on the phone. */
    static List<Song> list(File dir) {
        List<Song> out = new ArrayList<>();
        for (String leaf : adxIn(dir)) {
            Song s = new Song();
            s.file = new File(dir, leaf);
            s.leaf = leaf;
            if ((s.seconds = seconds(s.file)) == 0) continue;
            SongNames.Name n = SongNames.read(dir, leaf);
            s.title = n == null ? "" : n.title;
            s.artist = n == null ? "" : n.artist;
            s.unsure = n == null;
            out.add(s);
        }
        Collections.sort(out, (a, b) -> shown(a).compareToIgnoreCase(shown(b)));
        return out;
    }

    /** The line a song goes by. */
    static String shown(Song s) {
        if (s.title.isEmpty()) return s.leaf;
        return s.artist.isEmpty() ? s.title : s.title + " - " + s.artist;
    }

    private static boolean same(File a, File b) throws IOException {
        if (a.length() != b.length()) return false;
        try (InputStream x = new BufferedInputStream(new FileInputStream(a), 1 << 16);
             InputStream y = new BufferedInputStream(new FileInputStream(b), 1 << 16)) {
            byte[] p = new byte[1 << 16], q = new byte[1 << 16];
            for (int n; (n = CustomTracks.readFully(x, p)) > 0; ) {
                if (CustomTracks.readFully(y, q) != n) return false;
                for (int k = 0; k < n; k++) if (p[k] != q[k]) return false;
            }
            return true;
        }
    }

    /** The file name a song gets: its own, or its own with a number when the
     *  folder has another song of that name. Every pack made for the game
     *  uses the same few names, so the second pack must not wipe the first. */
    private static String freeLeaf(File dir, String leaf) {
        HashSet<String> taken = new HashSet<>();
        for (String f : adxIn(dir)) taken.add(f.toLowerCase(Locale.ROOT));
        String want = CustomTracks.leafFor(leaf);
        if (reserved(SongNames.stem(want).toLowerCase(Locale.ROOT)))
            want = CustomTracks.leafFor(SongNames.stem(want) + " track");
        String base = SongNames.stem(want), out = want;
        for (int k = 2; taken.contains(out.toLowerCase(Locale.ROOT)); k++) {
            String tail = " (" + k + ")";
            String b = base;
            while ((b + tail + ".adx").getBytes(StandardCharsets.UTF_8).length > CustomTracks.NAME_MAX_BYTES)
                b = b.substring(0, b.offsetByCodePoints(b.length(), -1));
            out = b + tail + ".adx";
        }
        return out;
    }

    /** Moves the kept songs into dir with their names, and empties the
     *  waiting folder. How many are in the folder for it, new or already
     *  there; what could not be added goes to left. The name goes first, so
     *  the menu never lists a song before its name. */
    int add(File dir) {
        int n = 0;
        if (!dir.isDirectory() && !dir.mkdirs()) {
            left.add(dir.getName() + ": the folder could not be made");
            return 0;
        }
        for (Song s : songs) {
            if (!s.keep) continue;
            try {
                String there = null;
                for (String f : adxIn(dir)) if (same(new File(dir, f), s.file)) { there = f; break; }
                String leaf = there != null ? there : freeLeaf(dir, s.leaf);
                SongNames.write(dir, leaf, s.title, s.artist);
                if (there == null && !s.file.renameTo(new File(dir, leaf))) {
                    SongNames.write(dir, leaf, "", "");
                    throw new IOException("it could not be saved");
                }
                n++;
            } catch (IOException e) {
                left.add(shown(s) + ": " + why(e));
            }
        }
        clear();
        return n;
    }
}
