package io.github.eladerino.jsrfencore;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.text.Normalizer;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * What a custom track is called: the name file beside it, a first guess
 * at a name for a track that has none, and how the Deck will draw it.
 * Plain Java, no Android (SongNamesTest).
 *
 * The name file is <track>.txt beside <track>.adx: the title on the first
 * line, the artist on the second (optional), UTF-8. The engine reads it
 * each time the track starts (xbox_song_name_file in kernel_mods.c), and
 * it wins over Encore Studio's titles.txt, which is Studio's to write.
 */
final class SongNames {
    private SongNames() {}

    /** Encore Studio's own limits (mods.py), well inside the engine's. */
    static final int TITLE_MAX_BYTES = 150;
    static final int ARTIST_MAX_BYTES = 90;

    /** A title and an artist, never null; "" is none. */
    static final class Name {
        final String title, artist;
        /** The file's name says which game song it stands in for, not what
         *  it is: only the player knows. */
        final boolean unsure;
        Name(String title, String artist, boolean unsure) {
            this.title = title; this.artist = artist; this.unsure = unsure;
        }
    }

    /* ---- the game's own songs, by file ---- */

    /** The BGM folder's files and the songs they hold (k_np_names in
     *  src/kernel/kernel_file.c; SongNamesTest holds the two together). A
     *  song pack made for the game keeps these file names whatever it
     *  puts in them. */
    private static final String[][] STOCK = {
        { "concept", "The Concept of Love" }, { "buttrfly", "Fly Like a Butterfly" },
        { "dealer", "Funky Dealer" }, { "future", "Shape Da Future" },
        { "pathetic", "Teknopathetic" }, { "oldies", "Oldies But Happies" },
        { "likeit", "Like It Like This Like That" },
        { "lovelove", "I Love Love You (Love Love Super Dimension Mix)" },
        { "baby_t", "Baby-T" }, { "rockiton", "Rock It On (D.S. Remix)" },
        { "sneakman", "Sneakman (Toronto Mix)" }, { "letmom", "Let Mom Sleep (No Sleep Remix)" },
        { "thats", "That's Enough (B.B. Rights Mix)" },
        { "sweet", "Sweet Soul Brother (B.B. Rights Mix)" },
        { "grace", "Grace & Glory (B.B.M.H. Mix)" }, { "whatbout", "What About the Future" },
        { "bokfresh", "Bokfresh" }, { "intent", "Statement of Intent" },
        { "victory", "Ill Victory Beat" }, { "model", "I'm Not a Model" },
        { "poompoom", "Me Likey the Poom Poom" }, { "birthday", "Birthday Cake" },
        { "answer", "The Answer (The Latch Brothers Remix)" }, { "bounce", "Latch Brother Bounce" },
        { "latchula", "Count Latchula" }, { "aisle10", "Aisle 10" }, { "koto", "Koto Stomp" },
        { "mic", "Rockin' the Mic (The Latch Brothers Remix)" },
        { "scrappy", "The Scrappy (The Latch Brothers Remix)" },
        { "ending", "Sweet Soul Brother (B.B. Rights Mix)" },
        { "s_set_01a", "DJ Mix 01A" }, { "s_set_01b", "DJ Mix 01B" },
        { "s_set_02a", "DJ Mix 02A" }, { "s_set_02b", "DJ Mix 02B" },
        { "s_set_03a", "DJ Mix 03A" }, { "s_set_03b", "DJ Mix 03B" }, { "set_04", "DJ Mix 04" },
        { "s_set_05a", "DJ Mix 05A" }, { "s_set_05b", "DJ Mix 05B" },
        { "s_set_06", "DJ Mix S06" }, { "set_06", "DJ Mix 06" },
        { "s_set_07a", "DJ Mix 07A" }, { "s_set_07b", "DJ Mix 07B" },
        { "s_set_08a", "DJ Mix 08A" }, { "s_set_08b", "DJ Mix 08B" },
        { "s_set_09a", "DJ Mix 09A" }, { "s_set_09b", "DJ Mix 09B" },
        { "title", "Title Theme" }, { "g_park", "Garage Theme" }, { "ending_l", "Ending (Long)" },
        { "ending_s", "Ending (Short)" }, { "clear", "Mission Clear" }, { "g_over", "Game Over" },
        { "clr_dj1", "DJ Interlude" }, { "dj_demo1", "DJ Demo" },
    };
    private static final Map<String, String> BY_STEM = new HashMap<>();
    static { for (String[] s : STOCK) BY_STEM.put(s[0], s[1]); }

    /** The game song a file of this name stands in for, or null. */
    static String gameSong(String leaf) {
        return BY_STEM.get(stem(leaf).toLowerCase(Locale.ROOT));
    }

    static String stem(String leaf) {
        int dot = leaf.lastIndexOf('.');
        return dot > 0 ? leaf.substring(0, dot) : leaf;
    }

    /* ---- the text of a name ---- */

    /** One line, trimmed, at most max bytes of UTF-8 and never cut inside a
     *  character. The quotes and dashes a phone's keyboard puts in by
     *  itself become the plain ones, which are the ones the Deck draws. */
    static String clean(String s, int max) {
        if (s == null) return "";
        s = Normalizer.normalize(s, Normalizer.Form.NFC);
        StringBuilder b = new StringBuilder();
        boolean space = false;
        int bytes = 0;
        for (int k = 0; k < s.length(); ) {
            int cp = s.codePointAt(k);
            k += Character.charCount(cp);
            if (cp == 0x2018 || cp == 0x2019 || cp == 0x02BC || cp == 0x00B4 || cp == 0x0060) cp = '\'';
            else if (cp == 0x201C || cp == 0x201D) cp = '"';
            else if (cp >= 0x2010 && cp <= 0x2015) cp = '-';
            if (Character.isWhitespace(cp) || Character.isSpaceChar(cp) || Character.isISOControl(cp)) {
                space = b.length() > 0;
                continue;
            }
            if (cp == 0xFEFF || Character.getType(cp) == Character.SURROGATE) continue;
            String c = new String(Character.toChars(cp));
            int len = c.getBytes(StandardCharsets.UTF_8).length + (space ? 1 : 0);
            if (bytes + len > max) break;
            if (space) b.append(' ');
            space = false;
            b.append(c);
            bytes += len;
        }
        return b.toString();
    }

    private static final String FOLD =   /* tape_window in dk_hudkit.c */
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPSAAAAAAACEEEEIIIIDNOOOOO/OUUUUYPY";

    /** The line the Deck draws: its lettering is capitals, digits and a few
     *  marks. An accented letter loses its accent, and what the Deck has no
     *  shape for is a gap or nothing at all. "" when nothing would show. */
    static String onTheDeck(String title, String artist) {
        String s = artist.isEmpty() ? title : title + " - " + artist;
        StringBuilder b = new StringBuilder();
        boolean any = false;
        for (int k = 0; k < s.length(); k++) {
            char c = s.charAt(k);
            if (c >= 0xC0 && c <= 0xFF) c = FOLD.charAt(c - 0xC0);
            else if (c >= 0x80) continue;
            else if (c >= 'a' && c <= 'z') c -= 32;
            boolean drawn = c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || "x/-.,:!'()&?".indexOf(c) >= 0;
            any |= c >= 'A' && c <= 'Z' || c >= '0' && c <= '9';
            b.append(drawn ? c : ' ');
        }
        return any ? b.toString().trim() : "";
    }

    /* ---- the name file ---- */

    static File nameFile(File dir, String leaf) { return new File(dir, stem(leaf) + ".txt"); }

    /** The name a track has been given, or null when it has none. */
    static Name read(File dir, String leaf) {
        try (InputStream in = new FileInputStream(nameFile(dir, leaf))) {
            byte[] b = new byte[2048];
            return parse(new String(b, 0, CustomTracks.readFully(in, b), StandardCharsets.UTF_8));
        } catch (IOException e) {
            return null;
        }
    }

    /** A name file's text: title, then artist. Null when it names nothing. */
    static Name parse(String text) {
        String[] l = text.split("\r\n|\r|\n", 3);
        String title = clean(l[0], TITLE_MAX_BYTES);
        if (title.isEmpty()) return null;
        return new Name(title, l.length > 1 ? clean(l[1], ARTIST_MAX_BYTES) : "", false);
    }

    /** Writes the name file, or removes it when the title is empty (the
     *  Deck then shows the file name). Whole or not at all: it is written
     *  under another name and moved into place. */
    static void write(File dir, String leaf, String title, String artist) throws IOException {
        title = clean(title, TITLE_MAX_BYTES);
        artist = clean(artist, ARTIST_MAX_BYTES);
        File dst = nameFile(dir, leaf);
        if (title.isEmpty()) {
            if (dst.exists() && !dst.delete()) throw new IOException("the old name could not be removed");
            return;
        }
        File part = new File(dir, "." + dst.getName() + ".part");
        try (OutputStream out = new FileOutputStream(part)) {
            out.write((title + "\n" + (artist.isEmpty() ? "" : artist + "\n")).getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            part.delete();
            throw e;
        }
        if (!part.renameTo(dst)) {
            dst.delete();
            if (!part.renameTo(dst)) {
                part.delete();
                throw new IOException("the name could not be saved");
            }
        }
    }

    /* ---- a first guess ---- */

    private static final Pattern TRACK_NO = Pattern.compile("^(?:\\d{1,3}\\s*[._)-]\\s*|0\\d\\s+)(?=\\D)");
    private static final Pattern PACK_ID = Pattern.compile("_(?=[0-9a-f]*\\d)[0-9a-f]{5,6}$");

    /** The name to put in the box before the player types. known is a name
     *  the pack itself gave (its own name file or track list), or null; pack
     *  is the zip's file name, or null for a file picked by itself. */
    static Name guess(String leaf, String pack, Name known) {
        if (known != null) return known;
        String stem = stem(leaf);
        if (gameSong(leaf) != null) {
            /* aisle10.adx in a pack is whatever its maker put there. Its
             * file name would read as the game's own Aisle 10, so say
             * where it is from until the player names it. */
            String from = pack == null ? "" : packName(pack);
            return new Name(clean((from.isEmpty() ? "Custom" : from) + " (" + stem + ")", TITLE_MAX_BYTES), "", true);
        }
        String s = stem.indexOf(' ') < 0 ? stem.replace('_', ' ') : stem;
        s = clean(TRACK_NO.matcher(clean(s, 400)).replaceFirst(""), 400);
        int dash = s.indexOf(" - ");
        if (dash > 0 && s.indexOf(" - ", dash + 3) < 0) {   /* Artist - Title, as most files are named */
            String a = clean(s.substring(0, dash), ARTIST_MAX_BYTES);
            String t = clean(s.substring(dash + 3), TITLE_MAX_BYTES);
            if (!a.isEmpty() && !t.isEmpty()) return new Name(t, a, false);
        }
        s = clean(s, TITLE_MAX_BYTES);
        return new Name(s.isEmpty() ? clean(stem, TITLE_MAX_BYTES) : s, "", false);
    }

    /** brc_bgm_1a2b3.zip as "brc bgm": the id a mod site adds to a
     *  download's name is not part of it. */
    static String packName(String zip) {
        String s = PACK_ID.matcher(stem(zip)).replaceFirst("");
        return clean(s.replace('_', ' '), 40);
    }

    private static final Pattern LISTED =
        Pattern.compile("^\\W*([\\w '()&.-]+?)(\\.adx)?\\s*(->|=>|=|:|\\t|\\s[-\\u2013\\u2014]\\s)\\s*(\\S.*)$",
                Pattern.CASE_INSENSITIVE);

    /** The names a pack's read-me gives its files: lines such as
     *  "aisle10.adx = Acquire" or "aisle10 -> 2 Mello - Acquire". Only for a
     *  stem in stems (lower case), and a plain dash or colon counts only
     *  after a whole file name, as "title - ..." is ordinary prose. */
    static Map<String, Name> listed(String text, java.util.Set<String> stems) {
        Map<String, Name> found = new HashMap<>();
        for (String line : text.split("\r\n|\r|\n")) {
            if (line.length() > 300) continue;
            Matcher m = LISTED.matcher(line);
            if (!m.matches()) continue;
            String stem = m.group(1).trim().toLowerCase(Locale.ROOT);
            String sep = m.group(3).trim();
            boolean arrow = sep.equals("->") || sep.equals("=>") || sep.equals("=");
            if (!stems.contains(stem) || (m.group(2) == null && !arrow) || found.containsKey(stem)) continue;
            String said = clean(m.group(4), 300);
            if (said.isEmpty() || said.toLowerCase(Locale.ROOT).endsWith(".adx")) continue;
            Name n = guess(said.replace('.', '\u2024') + ".x", null, null);   /* the same Artist - Title split */
            found.put(stem, new Name(n.title.replace('\u2024', '.'), n.artist.replace('\u2024', '.'), false));
        }
        return found;
    }
}
