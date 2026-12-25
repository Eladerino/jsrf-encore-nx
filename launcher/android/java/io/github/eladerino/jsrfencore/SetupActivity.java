package io.github.eladerino.jsrfencore;

import android.app.Activity;
import android.content.ClipData;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.SequenceInputStream;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.TimeZone;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * The first screen. If the game is in the app's folder (game/, with
 * default.xbe and Media/ in it), it starts it straight away. If not, it says
 * how to put it there: pick the disc image (.iso), which it unpacks
 * (port/ios/xiso.c, through port/android/jsrf_android.c), or copy the
 * extracted folder in from a computer over USB.
 */
public class SetupActivity extends Activity {
    static {
        System.loadLibrary("SDL2");
        System.loadLibrary("main");
    }

    static native String nativeVersion();
    static native boolean nativeProbe(String path);
    static native String nativeCheckImage(String path);
    static native String nativeCheckGame(String dir);
    native String nativeUnpack(String iso, String dest);

    private static final int PICK_ISO = 1;

    private TextView mStatus;
    private ProgressBar mBar;
    private Button mPick, mCheck;
    private volatile boolean mCancel;
    private boolean mBusy;

    private File gameDir() {
        return new File(getExternalFilesDir(null), "game");
    }

    static boolean isGame(File d) {
        return new File(d, "default.xbe").isFile() && new File(d, "Media").isDirectory();
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        File g = gameDir();
        boolean found = isGame(g);
        Log.i("JSRF", "game folder " + g + ": " + (found ? "the game is there"
              : "no game (folder " + (g.isDirectory() ? "exists" : "missing")
                + ", default.xbe " + (new File(g, "default.xbe").isFile() ? "yes" : "no")
                + ", Media " + (new File(g, "Media").isDirectory() ? "yes" : "no") + ")"));
        if (found) {
            startGame();
            return;
        }
        showSetup();
    }

    private void startGame() {
        // Another build of the game (European, Japanese, a Sega GT 2002 combo
        // disc) starts and then crashes a few seconds in: the engine is the
        // standalone US disc's code.
        String other = nativeCheckGame(gameDir().getAbsolutePath());
        if (other != null) {
            if (mStatus == null) showSetup();
            status("These files won't work with JSRF Encore.\n\n" + other
                   + "\n\nReplace the files in " + gameDir().getAbsolutePath() + " with a standalone US disc's.");
            return;
        }
        startActivity(new Intent(this, JsrfActivity.class));
        finish();
    }

    /* Encore's look (ENCORE-LOOK.md, Claude's design): the kit's colours.
     * Yellow leads, cyan is second, charcoal is every plate and window,
     * ink is the keyline and the lettering on yellow. */
    private static final int GROUND = Color.rgb(18, 18, 26);
    private static final int WINDOW = Color.rgb(10, 10, 15);
    private static final int FRAME_HI = Color.rgb(34, 35, 44);
    private static final int INK = Color.rgb(12, 12, 18);
    private static final int SENTENCE = Color.rgb(200, 200, 208);
    private static final int NAME = Color.rgb(248, 248, 242);
    private static final int YEL_T = Color.rgb(255, 230, 70);
    private static final int YEL_B = Color.rgb(246, 172, 0);
    private static final int CYA_T = Color.rgb(124, 238, 255);
    private static final int CYA_B = Color.rgb(16, 172, 226);

    /** The ground: charcoal with the halftone dots the cassette sits on,
     *  drawn once into a tile and repeated. */
    private Drawable ground() {
        float d = getResources().getDisplayMetrics().density;
        int tile = Math.round(26 * d);
        Bitmap b = Bitmap.createBitmap(tile, tile, Bitmap.Config.ARGB_8888);
        Canvas cv = new Canvas(b);
        cv.drawColor(GROUND);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setColor(Color.rgb(43, 44, 58));
        cv.drawCircle(tile * 0.25f, tile * 0.25f, 1.7f * d, p);
        cv.drawCircle(tile * 0.75f, tile * 0.75f, 1.7f * d, p);
        BitmapDrawable bd = new BitmapDrawable(getResources(), b);
        bd.setTileModeXY(Shader.TileMode.REPEAT, Shader.TileMode.REPEAT);
        return bd;
    }

    /** The cyan line sprayed under a title, with its drips. */
    private static final class SprayLine extends Drawable {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        @Override public void draw(Canvas cv) {
            android.graphics.Rect r = getBounds();
            paint.setShader(new LinearGradient(r.left, 0, r.right, 0, CYA_T, CYA_B,
                    Shader.TileMode.CLAMP));
            float h = r.height() * 0.45f;
            cv.drawRect(r.left, r.top, r.right, r.top + h, paint);
            float[] at = { 0.18f, 0.47f, 0.78f };
            float[] len = { 1.0f, 0.65f, 0.85f };
            for (int i = 0; i < at.length; i++) {
                float x = r.left + r.width() * at[i];
                float w = r.height() * 0.24f;
                drip(cv, x, r.top + h, (r.height() - h) * len[i], w);
            }
            paint.setShader(null);
        }
        /** Encore's one paint drip (the HUD kit's hk_drip, same profile):
         *  it grows out of the line at (x, y), wide at a curved shoulder,
         *  thinning down a neck to a round bead, in the line's own paint. */
        private void drip(Canvas cv, float x, float y, float len, float w) {
            final int n = 14;
            final float ry = 0.76f * w, y0 = y - 0.45f * w, yb = y + len - ry;
            if (len < 1.2f * w) {
                cv.drawOval(x - 0.8f * w, y - 0.37f * w, x + 0.8f * w, y + 0.87f * w, paint);
                return;
            }
            android.graphics.Path p = new android.graphics.Path();
            float[] hx = new float[n + 1], hy = new float[n + 1];
            for (int i = 0; i <= n; i++) {
                float t = (float) i / n, half;
                hy[i] = y0 + (yb - y0) * t;
                if (t < 0.22f) { float q = 1f - t / 0.22f; half = w * (0.48f + 1.05f * q * q); }
                else { float q = (t - 0.22f) / 0.78f; half = w * (0.48f - 0.22f * q + 0.36f * q * q * q); }
                hx[i] = half;
            }
            p.moveTo(x - hx[0], hy[0]);
            for (int i = 1; i <= n; i++) p.lineTo(x - hx[i], hy[i]);
            for (int i = n; i >= 0; i--) p.lineTo(x + hx[i], hy[i]);
            p.close();
            cv.drawPath(p, paint);
            cv.drawOval(x - 0.66f * w, yb - ry, x + 0.66f * w, yb + ry, paint);
        }
        @Override public void setAlpha(int a) { paint.setAlpha(a); }
        @Override public void setColorFilter(ColorFilter f) { paint.setColorFilter(f); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** A cut tab (the look's shape: leaning, two corners cut), ink
     *  keyline, a soft shadow down and right. Yellow while it is the main
     *  button, charcoal otherwise; dimmed while the view is disabled. */
    private static final class CutTab extends Drawable {
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint shadow = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final boolean yellow;
        private final float density;
        CutTab(boolean yellow, float density) {
            this.yellow = yellow;
            this.density = density;
            line.setStyle(Paint.Style.STROKE);
            line.setColor(INK);
            shadow.setColor(Color.argb(110, 0, 0, 0));
        }
        private Path shape(android.graphics.Rect r, float ox, float oy) {
            float lean = r.height() * 0.14f, cut = r.height() * 0.38f;
            Path p = new Path();
            p.moveTo(r.left + lean + ox, r.top + oy);
            p.lineTo(r.right - cut + ox, r.top + oy);
            p.lineTo(r.right + ox, r.top + cut + oy);
            p.lineTo(r.right - lean + ox, r.bottom + oy);
            p.lineTo(r.left + cut + ox, r.bottom + oy);
            p.lineTo(r.left + ox, r.bottom - cut + oy);
            p.close();
            return p;
        }
        @Override public void draw(Canvas cv) {
            android.graphics.Rect r = getBounds();
            boolean on = true;
            for (int s : getState()) if (s == -android.R.attr.state_enabled) on = false;
            float sh = 2.5f * density;
            cv.drawPath(shape(r, sh, sh), shadow);
            fill.setShader(new LinearGradient(0, r.top, 0, r.bottom,
                    yellow ? YEL_T : FRAME_HI, yellow ? YEL_B : GROUND, Shader.TileMode.CLAMP));
            fill.setAlpha(on ? 255 : 130);
            cv.drawPath(shape(r, 0, 0), fill);
            fill.setShader(null);
            line.setStrokeWidth(2 * density);
            line.setAlpha(on ? 255 : 130);
            cv.drawPath(shape(r, 0, 0), line);
        }
        @Override public void setAlpha(int a) { }
        @Override public void setColorFilter(ColorFilter f) { }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
        @Override public boolean isStateful() { return true; }
    }

    /** A setup button in the look: bold leaning capitals, ink on yellow,
     *  white on charcoal. The words are the ones it has always had. */
    private Button tab(String text, boolean yellow) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(true);
        b.setTextSize(13.5f);
        b.setTypeface(Typeface.DEFAULT_BOLD);
        b.getPaint().setTextSkewX(-0.15f);
        b.setTextColor(yellow ? INK : NAME);
        b.setBackground(new CutTab(yellow, getResources().getDisplayMetrics().density));
        b.setPadding(dp(14), dp(12), dp(14), dp(12));
        return b;
    }

    private void showSetup() {
        int pad = dp(24);
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(pad, pad, pad, pad);

        /* The title in the kit's lettering: JSRF in white, ENCORE in
         * yellow, the sprayed cyan line under it. */
        LinearLayout titleRow = new LinearLayout(this);
        titleRow.setOrientation(LinearLayout.HORIZONTAL);
        titleRow.setGravity(Gravity.BOTTOM);
        for (String word : new String[] { "JSRF ", "ENCORE" }) {
            TextView t = new TextView(this);
            t.setText(word);
            t.setTextSize(32);
            t.setTypeface(Typeface.DEFAULT_BOLD);
            t.getPaint().setTextSkewX(-0.2f);
            t.setTextColor(word.startsWith("E") ? YEL_T : NAME);
            titleRow.addView(t);
        }
        col.addView(titleRow);
        View spray = new View(this);
        spray.setBackground(new SprayLine());
        LinearLayout.LayoutParams sprayLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(9));
        sprayLp.setMargins(0, dp(1), 0, dp(14));
        col.addView(spray, sprayLp);

        /* The words, unchanged, in the dark window. */
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        GradientDrawable win = new GradientDrawable();
        win.setColor(WINDOW);
        win.setCornerRadius(dp(14));
        win.setStroke(dp(2), INK);
        panel.setBackground(win);
        panel.setPadding(dp(16), dp(14), dp(16), dp(14));
        TextView body = new TextView(this);
        body.setTextSize(15);
        body.setTextColor(SENTENCE);
        body.setText("This plays your own copy of Jet Set Radio Future: the standalone US disc. "
                + "Nothing of the game comes with the app.\n\n"
                + "Choose the disc image (.iso) of your copy: it is unpacked once into the app, "
                + "which needs about 3 GB of free space. A zip of the extracted game folder "
                + "works too, also split into parts (.part00, .part01 and so on): choose all "
                + "the parts at once.\n\n"
                + "Or copy the extracted game folder (the one with default.xbe and Media in it) "
                + "from a computer over USB, named \"game\", into:\n"
                + "Android/data/" + getPackageName() + "/files/\n\n"
                + "Your saves live in that folder too, in game/UDATA and game/TDATA. Picking a "
                + "disc image again does not lose them: they are carried into the new copy, and "
                + "a backup is put in files/save-backups first. Uninstalling the app deletes "
                + "everything, so keep a copy of game/UDATA somewhere if you might uninstall.");
        panel.addView(body);
        col.addView(panel);

        /* The two buttons side by side, as cut tabs. */
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams rowLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        rowLp.setMargins(0, dp(14), 0, 0);
        mPick = tab("Choose the disc image (.iso) or zip", true);
        mPick.setOnClickListener(v -> pickIso());
        LinearLayout.LayoutParams pickLp = new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        pickLp.setMargins(0, 0, dp(5), 0);
        row.addView(mPick, pickLp);

        mCheck = tab("I copied the folder: start", false);
        mCheck.setOnClickListener(v -> {
            if (isGame(gameDir())) startGame();
            else status("No game there yet: " + gameDir().getAbsolutePath()
                        + " needs default.xbe and Media in it.");
        });
        LinearLayout.LayoutParams checkLp = new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        checkLp.setMargins(dp(5), 0, 0, 0);
        row.addView(mCheck, checkLp);
        col.addView(row, rowLp);

        mBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        mBar.setMax(1000);
        mBar.setProgressTintList(ColorStateList.valueOf(YEL_T));
        mBar.setVisibility(View.GONE);
        LinearLayout.LayoutParams barLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        barLp.setMargins(0, dp(12), 0, 0);
        col.addView(mBar, barLp);

        mStatus = new TextView(this);
        mStatus.setTextSize(15);
        mStatus.setTextColor(SENTENCE);
        mStatus.setPadding(0, dp(12), 0, 0);
        col.addView(mStatus);

        TextView ver = new TextView(this);
        ver.setTextSize(12);
        ver.setTextColor(Color.rgb(130, 130, 142));
        ver.setPadding(0, dp(24), 0, 0);
        ver.setText("Version " + nativeVersion()
                + ". An unofficial fan project, not affiliated with or endorsed by SEGA.");
        col.addView(ver);

        ScrollView scroll = new ScrollView(this);
        scroll.setBackground(ground());
        scroll.setFillViewport(true);
        scroll.addView(col);
        /* Android 15 and later draw an app under the status and navigation
         * bars: keep the text out from under them (and the camera's notch). */
        scroll.setOnApplyWindowInsetsListener((v, in) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets b = in.getInsets(WindowInsets.Type.systemBars()
                                                         | WindowInsets.Type.displayCutout());
                v.setPadding(b.left, b.top, b.right, b.bottom);
            } else {
                v.setPadding(in.getSystemWindowInsetLeft(), in.getSystemWindowInsetTop(),
                             in.getSystemWindowInsetRight(), in.getSystemWindowInsetBottom());
            }
            return in;
        });
        setContentView(scroll);
    }

    private void pickIso() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);   /* a zip in parts */
        startActivityForResult(i, PICK_ISO);
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK_ISO || result != RESULT_OK || data == null) return;
        List<Uri> picked = new ArrayList<>();
        ClipData clip = data.getClipData();
        if (clip != null)
            for (int k = 0; k < clip.getItemCount(); k++) picked.add(clip.getItemAt(k).getUri());
        else if (data.getData() != null)
            picked.add(data.getData());
        if (picked.isEmpty()) return;
        List<Part> parts = new ArrayList<>();
        boolean zip = picked.size() > 1;
        for (Uri u : picked) {
            Part p = describe(u);
            parts.add(p);
            if (ZipParts.isZipName(p.name)) zip = true;
        }
        if (zip) unpackZip(parts);
        else unpack(picked.get(0));
    }

    /* ---- a zip of the extracted folder, whole or in parts ---- */

    private static final class Part implements Comparable<Part> {
        final Uri uri;
        final String name;
        final long size;
        Part(Uri uri, String name, long size) { this.uri = uri; this.name = name; this.size = size; }
        @Override public int compareTo(Part o) { return ZipParts.compare(name, o.name); }
    }

    private Part describe(Uri u) {
        String name = u.getLastPathSegment();
        long size = -1;
        try (Cursor c = getContentResolver().query(u,
                new String[] { OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE }, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                if (!c.isNull(0)) name = c.getString(0);
                if (!c.isNull(1)) size = c.getLong(1);
            }
        } catch (Exception e) {
            /* keep what the address says */
        }
        return new Part(u, name == null ? "" : name, size);
    }

    /** The picked parts, one after the other, counting what has been read. */
    private final class Joined extends FilterInputStream {
        long done;
        final long total;
        Joined(List<Part> parts, long total) throws IOException {
            super(join(parts));
            this.total = total;
        }
        @Override public int read() throws IOException {
            int b = super.read();
            if (b >= 0) done++;
            return b;
        }
        @Override public int read(byte[] b, int off, int len) throws IOException {
            if (mCancel) throw new IOException("stopped");
            int n = super.read(b, off, len);
            if (n > 0) done += n;
            return n;
        }
    }

    private InputStream join(List<Part> parts) throws IOException {
        List<InputStream> ins = new ArrayList<>();
        for (Part p : parts) {
            InputStream in = getContentResolver().openInputStream(p.uri);
            if (in == null) throw new IOException("could not open " + p.name);
            ins.add(in);
        }
        return new SequenceInputStream(Collections.enumeration(ins));
    }

    private void unpackZip(final List<Part> parts) {
        Collections.sort(parts);
        String gap = ZipParts.missing(namesOf(parts));
        if (gap != null) {
            status(gap);
            return;
        }
        long total = 0;
        for (Part p : parts) total = p.size < 0 || total < 0 ? -1 : total + p.size;
        /* Row 1020: the swap also copies the current saves whole
         * (SaveGuard's backup, before anything is deleted), so the
         * check counts them beside the unpack itself. */
        long saves = SaveGuard.savesSize(gameDir());
        long free = getExternalFilesDir(null).getUsableSpace();
        if (total > 0 && free < total + saves + 200L * 1024 * 1024) {
            status(String.format("Not enough free space: unpacking needs about %.1f GB, "
                                 + "and there is %.1f GB.", (total + saves + 200e6) / 1e9, free / 1e9));
            return;
        }
        final File dest = gameDir();
        final File tmp = new File(dest.getParentFile(), "game.unpacking");
        deleteTree(tmp);
        mBusy = true;
        mCancel = false;
        mPick.setEnabled(false);
        mCheck.setEnabled(false);
        mBar.setProgress(0);
        mBar.setVisibility(View.VISIBLE);
        status("Unpacking the zip... (a few minutes; keep the app open)");
        final long all = total;
        new Thread(() -> {
            String err = null;
            File root = null;
            try (Joined in = new Joined(parts, all); ZipInputStream z = new ZipInputStream(in)) {
                byte[] buf = new byte[1 << 16];
                long said = 0;
                ZipEntry e;
                while ((e = z.getNextEntry()) != null) {
                    File out = ZipParts.target(tmp, e.getName());
                    if (out == null) continue;                 /* a name that would leave the folder */
                    if (e.isDirectory()) {
                        out.mkdirs();
                        continue;
                    }
                    File dir = out.getParentFile();
                    if (dir != null) dir.mkdirs();
                    try (OutputStream o = new FileOutputStream(out)) {
                        int n;
                        while ((n = z.read(buf)) > 0) o.write(buf, 0, n);
                    }
                    if (in.done - said > (8 << 20)) {
                        said = in.done;
                        onUnpackProgress(in.done, all);
                    }
                }
                root = ZipParts.gameRoot(tmp);
                if (root == null)
                    err = "The zip was unpacked, but it has no default.xbe and Media in it: "
                        + "it is not this game, or a part is missing.";
            } catch (Exception ex) {
                err = mCancel ? "Stopped." : "Could not unpack the zip: " + ex.getMessage()
                        + (parts.size() > 1 ? " (are all the parts there, and whole?)" : "");
            }
            if (err == null) {
                String wrong = nativeCheckGame(root.getAbsolutePath());
                if (wrong != null) err = wrong;
            }
            if (err == null)
                err = SaveGuard.installTree(root, dest, backupsRoot(), stamp());
            deleteTree(tmp);
            final String message = err;
            runOnUiThread(() -> {
                mBusy = false;
                mBar.setVisibility(View.GONE);
                mPick.setEnabled(true);
                mCheck.setEnabled(true);
                if (message == null) startGame();
                else status(message);
            });
        }, "jsrf-unzip").start();
    }

    private static List<String> namesOf(List<Part> parts) {
        List<String> n = new ArrayList<>();
        for (Part p : parts) n.add(p.name);
        return n;
    }

    private void unpack(Uri uri) {
        final ParcelFileDescriptor pfd;
        try {
            pfd = getContentResolver().openFileDescriptor(uri, "r");
        } catch (Exception e) {
            status("Could not open that file: " + e.getMessage());
            return;
        }
        if (pfd == null) {
            status("Could not open that file.");
            return;
        }
        /* The unpacker takes the picked file as "fd:N": a picker hands out a
         * descriptor, not a path. */
        final String iso = "fd:" + pfd.getFd();
        String wrong = nativeCheckImage(iso);
        if (wrong != null) {
            close(pfd);
            status(wrong);
            return;
        }
        /* Row 1020: as in unpackZip, the saves copy the swap makes
         * counts beside the image and the margin. */
        long need = pfd.getStatSize() + SaveGuard.savesSize(gameDir())
                + 200L * 1024 * 1024;
        long free = getExternalFilesDir(null).getUsableSpace();
        if (pfd.getStatSize() > 0 && free < need) {
            close(pfd);
            status(String.format("Not enough free space: unpacking needs about %.1f GB, "
                                 + "and there is %.1f GB.", need / 1e9, free / 1e9));
            return;
        }
        final File dest = gameDir();
        final File tmp = new File(dest.getParentFile(), "game.unpacking");
        deleteTree(tmp);
        mBusy = true;
        mCancel = false;
        mPick.setEnabled(false);
        mCheck.setEnabled(false);
        mBar.setProgress(0);
        mBar.setVisibility(View.VISIBLE);
        status("Unpacking... (a few minutes; keep the app open)");
        new Thread(() -> {
            String err = nativeUnpack(iso, tmp.getAbsolutePath());
            close(pfd);
            if (err == null && !isGame(tmp))
                err = "The image was unpacked, but it has no default.xbe and Media in it: "
                    + "it is not this game.";
            if (err == null)
                err = SaveGuard.installTree(tmp, dest, backupsRoot(), stamp());
            if (err != null) deleteTree(tmp);
            final String message = err;
            runOnUiThread(() -> {
                mBusy = false;
                mBar.setVisibility(View.GONE);
                mPick.setEnabled(true);
                mCheck.setEnabled(true);
                if (message == null) startGame();
                else status(message);
            });
        }, "jsrf-unpack").start();
    }

    /** Called by nativeUnpack, on the unpacking thread. false stops it. */
    boolean onUnpackProgress(long done, long total) {
        final int p = total > 0 ? (int) (done * 1000 / total) : 0;
        runOnUiThread(() -> {
            mBar.setProgress(p);
            status(String.format("Unpacking... %d%%", p / 10));
        });
        return !mCancel;
    }

    @Override
    public void onBackPressed() {
        if (mBusy) {
            mCancel = true;
            status("Stopping...");
            return;
        }
        super.onBackPressed();
    }

    private void status(String s) {
        mStatus.setText(s);
    }

    private int dp(int v) {
        return (int) (v * getResources().getDisplayMetrics().density + 0.5f);
    }

    private static void close(ParcelFileDescriptor p) {
        try {
            p.close();
        } catch (Exception e) {
            /* nothing to do */
        }
    }

    /** Where the save backups go: files/save-backups, beside game/. */
    private File backupsRoot() {
        return new File(gameDir().getParentFile(), "save-backups");
    }

    private static String stamp() {
        /* UTC: the one time base every backup family uses
         * (Review 3). The C-side stamps are gmtime; a local-time
         * stamp here sorted the setup family against a different
         * clock than the launch and removal families beside it. */
        SimpleDateFormat f =
            new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US);
        f.setTimeZone(TimeZone.getTimeZone("UTC"));
        return f.format(new Date());
    }

    static void deleteTree(File f) {
        SaveGuard.deleteTree(f);
    }
}
