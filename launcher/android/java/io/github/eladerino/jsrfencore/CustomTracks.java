package io.github.eladerino.jsrfencore;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Locale;

/**
 * Custom tracks: the .adx files the Encore menu's MUSIC page plays, copied
 * into the folder the engine reads them from (ADD CUSTOM TRACKS, which asks
 * JsrfActivity for the phone's file picker). Plain Java, no Android
 * (CustomTracksTest).
 */
final class CustomTracks {
    private CustomTracks() {}

    /** The menu lists a file whose name is shorter than 96 bytes
     *  (CUSTOM_NAME_MAX in src/nv2a_dk/nv2a_dk_menu.c). */
    static final int NAME_MAX_BYTES = 95;

    /** Characters a FAT card refuses in a name, and so a phone's storage
     *  sometimes does as well. */
    private static final String REFUSED = "/\\:*?\"<>|";

    /** The menu's own test of a file (custom_adx_header_valid in
     *  nv2a_dk_menu.c): the first 32 bytes of a CRI ADX file the game's
     *  decoder can be handed. Signature 0x8000, encoding 3 or 4, one or two
     *  channels, a sample rate of 8 to 96 kHz, some samples, version 3 or 4. */
    static boolean isAdx(byte[] h, int n) {
        if (h == null || n < 32 || h.length < 32) return false;
        if ((h[0] & 0xFF) != 0x80 || h[1] != 0) return false;
        if (h[4] != 3 && h[4] != 4) return false;
        if (h[18] != 3 && h[18] != 4) return false;
        if (h[7] < 1 || h[7] > 2) return false;
        long rate = be32(h, 8), samples = be32(h, 12);
        return rate >= 8000 && rate <= 96000 && samples != 0;
    }

    private static long be32(byte[] h, int o) {
        return ((h[o] & 0xFFL) << 24) | ((h[o + 1] & 0xFFL) << 16)
             | ((h[o + 2] & 0xFFL) << 8) | (h[o + 3] & 0xFFL);
    }

    /** The name a picked file gets in the folder: its own, ending .adx
     *  (the menu lists nothing else), with characters a FAT card refuses
     *  and control characters as underscores, and cut short enough for the
     *  menu's list. The menu shows it with underscores as spaces. */
    static String leafFor(String name) {
        String stem = name == null ? "" : name.trim();
        if (stem.toLowerCase(Locale.ROOT).endsWith(".adx")) stem = stem.substring(0, stem.length() - 4);
        StringBuilder b = new StringBuilder();
        int bytes = 0;
        for (int k = 0; k < stem.length(); ) {
            int cp = stem.codePointAt(k);
            k += Character.charCount(cp);
            if (cp < 0x20 || cp == 0x7F || REFUSED.indexOf(cp) >= 0) cp = '_';
            String c = new String(Character.toChars(cp));
            int len = c.getBytes(StandardCharsets.UTF_8).length;
            if (bytes + len + 4 > NAME_MAX_BYTES) break;
            b.append(c);
            bytes += len;
        }
        String s = b.toString().trim();
        while (s.endsWith(".")) s = s.substring(0, s.length() - 1).trim();
        if (s.isEmpty()) s = "track";
        return s + ".adx";
    }

    /** What became of one file. */
    static final class Result {
        /** The name it was saved under, or null when it was not. */
        final String saved;
        /** Why it was not, for the person: null when it was. */
        final String why;
        Result(String saved, String why) { this.saved = saved; this.why = why; }
    }

    /** Copies one picked file into dir when it reads as ADX, under
     *  leafFor(name), replacing a file of that name. It is written beside
     *  the others under a name the menu does not list and renamed when
     *  whole, so an open menu never lists half a file. */
    static Result copy(InputStream in, String name, File dir) throws IOException {
        byte[] hdr = new byte[32];
        int got = readFully(in, hdr);
        if (!isAdx(hdr, got)) return new Result(null, "not an ADX file");
        if (!dir.isDirectory() && !dir.mkdirs()) return new Result(null, "the folder could not be made");
        String leaf = leafFor(name);
        File part = new File(dir, "." + leaf + ".part");
        File dst = new File(dir, leaf);
        long total = got;
        try (OutputStream out = new FileOutputStream(part)) {
            out.write(hdr, 0, got);
            byte[] buf = new byte[1 << 16];
            for (int n; (n = in.read(buf)) > 0; ) {
                out.write(buf, 0, n);
                total += n;
            }
        } catch (IOException e) {
            part.delete();
            throw e;
        }
        if (total < 64) {   /* the menu's floor too */
            part.delete();
            return new Result(null, "not an ADX file");
        }
        if (!part.renameTo(dst)) {
            dst.delete();
            if (!part.renameTo(dst)) {
                part.delete();
                return new Result(null, "it could not be saved");
            }
        }
        return new Result(leaf, null);
    }

    /** Fills b as far as the stream goes; how much it got. */
    static int readFully(InputStream in, byte[] b) throws IOException {
        int got = 0;
        while (got < b.length) {
            int n = in.read(b, got, b.length - got);
            if (n < 0) break;
            got += n;
        }
        return got;
    }
}
