package io.github.eladerino.jsrfencore;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;

/**
 * ADD GRAFFITI's picture work: turn a picked picture into an EGT1
 * container the engine importer (port/graffiti_import.h) turns into
 * a real graffiti save. Plain Java like CustomTracks, so the maths
 * is host-tested (CustomGraffitiTest); JsrfActivity only decodes the
 * picture and hands the pixels over.
 *
 * The size is automatic, from the picture's shape: about square is
 * S, about 3:2 is M, about 2:1 is L, wider is XL, and taller than
 * square is S. SS is never picked (it shares S's canvas; the game
 * tells the two apart by a field the picture cannot know). The
 * picture is fitted inside the canvas with transparent margins --
 * never cropped, never stretched -- and encoded as DXT3 with the
 * small encoder below, written fresh for this feature.
 *
 * The container layout is the one in docs/mods.md, byte for byte
 * the same as the C side parses:
 *
 *   "EGT1", u16 version 1, u8 size class, u8 reserved,
 *   u16 canvas width, u16 canvas height, u8 name length + name,
 *   u32 payload length, the DXT3 payload, SHA-256 of the payload.
 *
 * Records and logs keep counts only, never a file's name -- the
 * [CUSTOM] rule, applied here too. The name inside the container is
 * the tag's display name; it is data for the player, not a record.
 */
final class CustomGraffiti {

    static final int SS = 0, S = 1, M = 2, L = 3, XL = 4;
    static final int[] CANVAS_W = {128, 128, 384, 512, 1024};
    static final int[] CANVAS_H = {128, 128, 256, 256, 256};
    static final String[] SIZE_NAME = {"SS", "S", "M", "L", "XL"};

    /** Pictures bigger than this on a side, or heavier than this as
     * a file, are refused: decoding them costs more memory than a
     * 1024-wide texture can ever repay. */
    static final int MAX_SIDE = 4096;
    static final long MAX_BYTES = 16L * 1024 * 1024;

    /** The game's own cap on graffiti saves, all sources together. */
    static final int SLOT_CAP = 280;

    private CustomGraffiti() {
    }

    static final class Result {
        /** The container bytes, or null when refused (why says why).
         * writeFile returns ok with a null egt: its product is the
         * file on disk, not bytes. */
        final byte[] egt;
        final int kind;
        final String why;

        private Result(byte[] egt, int kind, String why) {
            this.egt = egt;
            this.kind = kind;
            this.why = why;
        }

        static Result ok(byte[] egt, int kind) {
            return new Result(egt, kind, null);
        }

        static Result refused(String why) {
            return new Result(null, -1, why);
        }
    }

    /** A parsed container, for the .egt pass-through and the tests. */
    static final class Parsed {
        final int kind;
        final String name;
        final int payloadLen;

        Parsed(int kind, String name, int payloadLen) {
            this.kind = kind;
            this.name = name;
            this.payloadLen = payloadLen;
        }
    }

    // -- the size choice ------------------------------------------------

    /**
     * The size class for a picture of w x h, by shape alone. The
     * boundaries sit at the geometric means of the canvas aspects
     * (1, 1.5, 2, 4), so a shape is "about" the canvas it is
     * multiplicatively closest to. Taller than square is S.
     */
    static int sizeFor(int w, int h) {
        if (w <= 0 || h <= 0) return -1;
        if (h >= w) return S;
        double aspect = (double) w / (double) h;
        if (aspect < Math.sqrt(1.5)) return S;
        if (aspect < Math.sqrt(3.0)) return M;
        if (aspect < Math.sqrt(8.0)) return L;
        return XL;
    }

    /** Fit iw x ih inside cw x ch: {scaledW, scaledH, offX, offY}.
     * One scale for both axes, centred; small pictures scale up so
     * the tag fills its canvas. */
    static int[] fit(int iw, int ih, int cw, int ch) {
        double scale = Math.min((double) cw / iw, (double) ch / ih);
        int sw = Math.max(1, (int) Math.round(iw * scale));
        int sh = Math.max(1, (int) Math.round(ih * scale));
        if (sw > cw) sw = cw;
        if (sh > ch) sh = ch;
        return new int[]{sw, sh, (cw - sw) / 2, (ch - sh) / 2};
    }

    // -- pixels ----------------------------------------------------------

    /**
     * Bitmap pixels arrive premultiplied; the encoder wants straight
     * alpha. In place. A fully clear pixel becomes 0; a fully solid
     * one is already right.
     */
    static void unpremultiply(int[] px) {
        for (int i = 0; i < px.length; i++) {
            int p = px[i];
            int a = p >>> 24;
            if (a == 0) {
                px[i] = 0;
            } else if (a != 255) {
                int r = Math.min(255, ((p >> 16) & 0xFF) * 255 / a);
                int g = Math.min(255, ((p >> 8) & 0xFF) * 255 / a);
                int b = Math.min(255, (p & 0xFF) * 255 / a);
                px[i] = (a << 24) | (r << 16) | (g << 8) | b;
            }
        }
    }

    static boolean orientationSwaps(int orientation) {
        return orientation >= 5 && orientation <= 8;
    }

    static int orientedWidth(int w, int h, int orientation) {
        return orientationSwaps(orientation) ? h : w;
    }

    static int orientedHeight(int w, int h, int orientation) {
        return orientationSwaps(orientation) ? w : h;
    }

    /**
     * Apply an EXIF orientation (1..8) to a raw pixel array, so the
     * device path and the host tests run the same code. Unknown
     * values act as 1. Returns a new array of orientedWidth x
     * orientedHeight.
     */
    static int[] applyOrientation(int[] px, int w, int h, int orientation) {
        int ow = orientedWidth(w, h, orientation);
        int oh = orientedHeight(w, h, orientation);
        int[] out = new int[ow * oh];
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                int X, Y;
                switch (orientation) {
                    case 2:  X = w - 1 - x; Y = y;         break;
                    case 3:  X = w - 1 - x; Y = h - 1 - y; break;
                    case 4:  X = x;         Y = h - 1 - y; break;
                    case 5:  X = y;         Y = x;         break;
                    case 6:  X = h - 1 - y; Y = x;         break;
                    case 7:  X = h - 1 - y; Y = w - 1 - x; break;
                    case 8:  X = y;         Y = w - 1 - x; break;
                    default: X = x;         Y = y;         break;
                }
                out[Y * ow + X] = px[y * w + x];
            }
        }
        return out;
    }

    /**
     * Place px (w x h, straight alpha) on the kind's canvas: fitted
     * inside, centred, transparent margins, nearest-neighbour (the
     * canvas is a texture; the game's own scaling does the rest).
     * Returns exactly canvas-sized pixels.
     */
    static int[] compose(int[] px, int w, int h, int kind) {
        int cw = CANVAS_W[kind], ch = CANVAS_H[kind];
        int[] f = fit(w, h, cw, ch);
        int sw = f[0], sh = f[1], ox = f[2], oy = f[3];
        int[] out = new int[cw * ch];
        for (int cy = oy; cy < oy + sh; cy++) {
            int sy = (cy - oy) * h / sh;
            for (int cx = ox; cx < ox + sw; cx++) {
                int sx = (cx - ox) * w / sw;
                out[cy * cw + cx] = px[sy * w + sx];
            }
        }
        return out;
    }

    // -- DXT3 (BC2) encode ------------------------------------------------
    // Written fresh for this feature. Alpha is the explicit 4-bit
    // kind (16 levels); colour is two RGB565 endpoints with the
    // four-colour palette between them. Fully clear pixels are given
    // the block's average visible colour as their (invisible) colour,
    // so a decoder that ignores alpha has nothing to bleed.

    private static int quant565(int r, int g, int b) {
        return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
    }

    private static int expandR(int c) { int v = (c >> 11) & 31; return (v << 3) | (v >> 2); }
    private static int expandG(int c) { int v = (c >> 5) & 63;  return (v << 2) | (v >> 4); }
    private static int expandB(int c) { int v = c & 31;         return (v << 3) | (v >> 2); }

    static byte[] encodeDXT3(int[] argb, int w, int h) {
        byte[] out = new byte[(w / 4) * (h / 4) * 16];
        int[] block = new int[16];
        int at = 0;
        for (int by = 0; by < h; by += 4) {
            for (int bx = 0; bx < w; bx += 4) {
                for (int y = 0; y < 4; y++)
                    System.arraycopy(argb, (by + y) * w + bx, block, y * 4, 4);
                encodeBlock(block, out, at);
                at += 16;
            }
        }
        return out;
    }

    private static void encodeBlock(int[] px, byte[] out, int at) {
        // alpha: eight bytes, two pixels a byte, low nibble first
        for (int y = 0; y < 4; y++) {
            for (int pair = 0; pair < 2; pair++) {
                int a0 = px[y * 4 + pair * 2] >>> 24;
                int a1 = px[y * 4 + pair * 2 + 1] >>> 24;
                int n0 = Math.min(15, (a0 + 8) / 17);
                int n1 = Math.min(15, (a1 + 8) / 17);
                out[at + y * 2 + pair] = (byte) (n0 | (n1 << 4));
            }
        }
        // endpoints: the visible pair farthest apart in RGB
        int avgR = 0, avgG = 0, avgB = 0, visible = 0;
        for (int p : px) {
            if ((p >>> 24) > 0) {
                avgR += (p >> 16) & 0xFF;
                avgG += (p >> 8) & 0xFF;
                avgB += p & 0xFF;
                visible++;
            }
        }
        int c0 = 0, c1 = 0;
        if (visible > 0) {
            avgR /= visible; avgG /= visible; avgB /= visible;
            int bi = 0, bj = 0, best = -1;
            for (int i = 0; i < 16; i++) {
                if ((px[i] >>> 24) == 0) continue;
                for (int j = i + 1; j < 16; j++) {
                    if ((px[j] >>> 24) == 0) continue;
                    int dr = ((px[i] >> 16) & 0xFF) - ((px[j] >> 16) & 0xFF);
                    int dg = ((px[i] >> 8) & 0xFF) - ((px[j] >> 8) & 0xFF);
                    int db = (px[i] & 0xFF) - (px[j] & 0xFF);
                    int d = dr * dr + dg * dg + db * db;
                    if (d > best) { best = d; bi = i; bj = j; }
                }
            }
            c0 = quant565((px[bi] >> 16) & 0xFF, (px[bi] >> 8) & 0xFF, px[bi] & 0xFF);
            c1 = quant565((px[bj] >> 16) & 0xFF, (px[bj] >> 8) & 0xFF, px[bj] & 0xFF);
            if (c1 > c0) { int t = c0; c0 = c1; c1 = t; }
        }
        out[at + 8] = (byte) (c0 & 0xFF);
        out[at + 9] = (byte) (c0 >> 8);
        out[at + 10] = (byte) (c1 & 0xFF);
        out[at + 11] = (byte) (c1 >> 8);
        // the palette, in expanded 8-bit space
        int[] pr = new int[4], pg = new int[4], pb = new int[4];
        pr[0] = expandR(c0); pg[0] = expandG(c0); pb[0] = expandB(c0);
        pr[1] = expandR(c1); pg[1] = expandG(c1); pb[1] = expandB(c1);
        pr[2] = (2 * pr[0] + pr[1]) / 3; pg[2] = (2 * pg[0] + pg[1]) / 3; pb[2] = (2 * pb[0] + pb[1]) / 3;
        pr[3] = (pr[0] + 2 * pr[1]) / 3; pg[3] = (pg[0] + 2 * pg[1]) / 3; pb[3] = (pb[0] + 2 * pb[1]) / 3;
        int bits = 0;
        for (int i = 0; i < 16; i++) {
            int p = px[i];
            int r = (p >>> 24) > 0 ? (p >> 16) & 0xFF : avgR;
            int g = (p >>> 24) > 0 ? (p >> 8) & 0xFF : avgG;
            int b = (p >>> 24) > 0 ? p & 0xFF : avgB;
            int pick = 0, bestD = Integer.MAX_VALUE;
            for (int k = 0; k < 4; k++) {
                int dr = r - pr[k], dg = g - pg[k], db = b - pb[k];
                int d = dr * dr + dg * dg + db * db;
                if (d < bestD) { bestD = d; pick = k; }
            }
            bits |= pick << (2 * i);
        }
        out[at + 12] = (byte) (bits & 0xFF);
        out[at + 13] = (byte) ((bits >> 8) & 0xFF);
        out[at + 14] = (byte) ((bits >> 16) & 0xFF);
        out[at + 15] = (byte) ((bits >> 24) & 0xFF);
    }

    // -- the container ----------------------------------------------------

    static boolean isEgt1(byte[] buf, int len) {
        return buf != null && len >= 4
                && buf[0] == 'E' && buf[1] == 'G' && buf[2] == 'T' && buf[3] == '1';
    }

    static byte[] sha256(byte[] data, int off, int len) {
        try {
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            md.update(data, off, len);
            return md.digest();
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException("SHA-256 missing", e);
        }
    }

    static String hex(byte[] bytes, int len) {
        StringBuilder sb = new StringBuilder(len * 2);
        for (int i = 0; i < len; i++) {
            sb.append(Character.forDigit((bytes[i] >> 4) & 15, 16));
            sb.append(Character.forDigit(bytes[i] & 15, 16));
        }
        return sb.toString();
    }

    /** The UTF-8 name bytes, capped at the format's 64 without
     * splitting a character. */
    static byte[] nameBytes(String name) {
        if (name == null) name = "";
        byte[] raw = name.getBytes(StandardCharsets.UTF_8);
        if (raw.length <= 64) return raw;
        int n = 64;
        while (n > 0 && (raw[n] & 0xC0) == 0x80) n--;
        byte[] out = new byte[n];
        System.arraycopy(raw, 0, out, 0, n);
        return out;
    }

    static byte[] buildEgt1(int kind, String name, byte[] payload) {
        byte[] nb = nameBytes(name);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        out.write('E'); out.write('G'); out.write('T'); out.write('1');
        out.write(1); out.write(0);            // version 1, little-endian
        out.write(kind); out.write(0);
        out.write(CANVAS_W[kind] & 0xFF); out.write(CANVAS_W[kind] >> 8);
        out.write(CANVAS_H[kind] & 0xFF); out.write(CANVAS_H[kind] >> 8);
        out.write(nb.length);
        out.write(nb, 0, nb.length);
        int p = payload.length;
        out.write(p & 0xFF); out.write((p >> 8) & 0xFF);
        out.write((p >> 16) & 0xFF); out.write((p >> 24) & 0xFF);
        out.write(payload, 0, p);
        byte[] digest = sha256(payload, 0, p);
        out.write(digest, 0, digest.length);
        return out.toByteArray();
    }

    /** Validate a whole container, mirroring the C parser's checks.
     * Null when anything is off. */
    static Parsed parseEgt1(byte[] buf) {
        if (buf == null || buf.length < 13) return null;
        if (!isEgt1(buf, buf.length)) return null;
        if ((buf[4] & 0xFF) != 1 || buf[5] != 0) return null;
        int kind = buf[6] & 0xFF;
        if (kind >= CANVAS_W.length) return null;
        int w = (buf[8] & 0xFF) | ((buf[9] & 0xFF) << 8);
        int h = (buf[10] & 0xFF) | ((buf[11] & 0xFF) << 8);
        if (w != CANVAS_W[kind] || h != CANVAS_H[kind]) return null;
        int nlen = buf[12] & 0xFF;
        if (nlen > 64) return null;
        int at = 13 + nlen;
        if (buf.length < at + 4) return null;
        int plen = (buf[at] & 0xFF) | ((buf[at + 1] & 0xFF) << 8)
                | ((buf[at + 2] & 0xFF) << 16) | ((buf[at + 3] & 0xFF) << 24);
        if (plen != (CANVAS_W[kind] / 4) * (CANVAS_H[kind] / 4) * 16) return null;
        if (buf.length != at + 4 + plen + 32) return null;
        byte[] digest = sha256(buf, at + 4, plen);
        for (int i = 0; i < 32; i++)
            if (digest[i] != buf[at + 4 + plen + i]) return null;
        String name = new String(buf, 13, nlen, StandardCharsets.UTF_8);
        return new Parsed(kind, name, plen);
    }

    // -- the pipeline ------------------------------------------------------

    /**
     * Pixels in (straight alpha after unpremultiply, orientation
     * already applied), a container out. The caller checks the raw
     * dimensions first (bounds decode), so this only refuses what it
     * can see: a side over MAX_SIDE, or nothing at all.
     */
    static Result fromPixels(int[] px, int w, int h, String name) {
        if (px == null || w <= 0 || h <= 0 || px.length < w * h)
            return Result.refused("the picture could not be read");
        if (w > MAX_SIDE || h > MAX_SIDE)
            return Result.refused("the picture is over 4096 pixels on a side");
        int kind = sizeFor(w, h);
        int[] canvas = compose(px, w, h, kind);
        byte[] payload = encodeDXT3(canvas, CANVAS_W[kind], CANVAS_H[kind]);
        return Result.ok(buildEgt1(kind, name, payload), kind);
    }

    /** A display name to a tag name: drop the extension and any
     * character that has no business in a file or a save list. */
    static String tagName(String displayName) {
        if (displayName == null) return "Tag";
        String s = displayName;
        int dot = s.lastIndexOf('.');
        if (dot > 0) s = s.substring(0, dot);
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < s.length() && sb.length() < 48; i++) {
            char c = s.charAt(i);
            if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?'
                    || c == '"' || c == '<' || c == '>' || c == '|') c = ' ';
            sb.append(c);
        }
        String out = sb.toString().trim();
        return out.isEmpty() ? "Tag" : out;
    }

    /** The import folder's file name for a container: the tag name
     * plus the payload hash's first eight hex digits, so two
     * different pictures never overwrite each other and the same
     * picture always lands on the same name. */
    static String fileNameFor(String name, byte[] egt) {
        Parsed p = parseEgt1(egt);
        String stem = tagName(name).replace(' ', '_');
        if (p == null) return stem + ".egt";
        int at = 13 + nameBytes(p.name).length + 4;
        String hash = hex(sha256(egt, at, p.payloadLen), 4);
        return stem + "-" + hash + ".egt";
    }

    // -- files, in CustomTracks' shape --------------------------------------

    /** Read a whole stream with a byte cap; null when it runs over. */
    static byte[] readCapped(InputStream in, long cap) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[65536];
        long total = 0;
        int n;
        while ((n = in.read(buf)) >= 0) {
            total += n;
            if (total > cap) return null;
            out.write(buf, 0, n);
        }
        return out.toByteArray();
    }

    /** Write bytes via a .part file, renamed when whole. */
    static Result writeFile(byte[] bytes, File dest) {
        File part = new File(dest.getParentFile(), dest.getName() + ".part");
        try {
            FileOutputStream out = new FileOutputStream(part);
            try {
                out.write(bytes);
                out.flush();
            } finally {
                out.close();
            }
            if (!part.renameTo(dest)) {
                part.delete();
                return Result.refused("the import file could not be written");
            }
            return Result.ok(null, -1);
        } catch (IOException e) {
            part.delete();
            return Result.refused("the import file could not be written");
        }
    }
}
