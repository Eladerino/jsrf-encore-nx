package io.github.eladerino.jsrfencore;

import android.app.Activity;
import android.content.ClipData;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import android.util.Log;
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
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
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

    private void showSetup() {
        boolean wide = getResources().getConfiguration().screenWidthDp >= 600;
        int pad = dp(24);
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(pad, wide ? dp(10) : pad, pad, pad);   /* on its side a phone is short */

        col.addView(new SetupLook.Title(this));

        TextView body = new TextView(this);
        body.setTextSize(16);
        body.setTextColor(HudKit.SOFT);
        body.setBackground(SetupLook.window(getResources().getDisplayMetrics().density));
        body.setPadding(dp(14), dp(12), dp(14), dp(12));
        body.setText("This plays your own copy of Jet Set Radio Future: the standalone US disc. "
                + "Nothing of the game comes with the app.\n\n"
                + "Choose the disc image (.iso) of your copy: it is unpacked once into the app, "
                + "which needs about 3 GB of free space. A zip of the extracted game folder "
                + "works too, also split into parts (.part00, .part01 and so on): choose all "
                + "the parts at once.\n\n"
                + "Or copy the extracted game folder (the one with default.xbe and Media in it) "
                + "from a computer over USB, named \"game\", into:\n"
                + "Android/data/" + getPackageName() + "/files/\n\n"
                + "Your saves are kept in that folder too, so uninstalling the app deletes them: "
                + "copy game/UDATA somewhere to keep them.");
        LinearLayout.LayoutParams under = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        under.topMargin = dp(8);
        col.addView(body, under);

        /* The two choices side by side where there is room, the longer one wider. */
        LinearLayout choices = new LinearLayout(this);
        choices.setOrientation(wide ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        col.addView(choices, under);

        mPick = new SetupLook.Tab(this, "Choose the disc image (.iso) or zip", true);
        mPick.setOnClickListener(v -> pickIso());
        choices.addView(mPick, choice(wide, 62));

        mCheck = new SetupLook.Tab(this, "I copied the folder: start", false);
        mCheck.setOnClickListener(v -> {
            if (isGame(gameDir())) startGame();
            else status("No game there yet: " + gameDir().getAbsolutePath()
                        + " needs default.xbe and Media in it.");
        });
        choices.addView(mCheck, choice(wide, 54));

        mBar = new SetupLook.Bar(this);
        mBar.setMax(1000);
        mBar.setVisibility(View.GONE);
        col.addView(mBar);

        mStatus = new TextView(this);
        mStatus.setTextSize(16);
        mStatus.setTextColor(HudKit.WHITE);
        mStatus.setPadding(0, dp(12), 0, 0);
        col.addView(mStatus);

        TextView ver = new TextView(this);
        ver.setTextSize(12);
        ver.setTextColor(Color.rgb(150, 152, 162));
        ver.setPadding(0, dp(24), 0, 0);
        ver.setText("Version " + nativeVersion()
                + ". An unofficial fan project, not affiliated with or endorsed by SEGA.");
        col.addView(ver);

        ScrollView scroll = new ScrollView(this);
        scroll.setBackground(new SetupLook.Ground(getResources().getDisplayMetrics().density));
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

    private static LinearLayout.LayoutParams choice(boolean wide, float share) {
        return wide ? new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, share)
                : new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
                                                LinearLayout.LayoutParams.WRAP_CONTENT);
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
        long free = getExternalFilesDir(null).getUsableSpace();
        if (total > 0 && free < total + 200L * 1024 * 1024) {
            status(String.format("Not enough free space: unpacking needs about %.1f GB, "
                                 + "and there is %.1f GB.", (total + 200e6) / 1e9, free / 1e9));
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
            if (err == null) {
                deleteTree(dest);
                if (!root.renameTo(dest)) err = "Could not move the unpacked game into place.";
            }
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
        long need = pfd.getStatSize() + 200L * 1024 * 1024;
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
            if (err == null) {
                deleteTree(dest);
                if (!tmp.renameTo(dest)) err = "Could not move the unpacked game into place.";
            }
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

    static void deleteTree(File f) {
        File[] kids = f.listFiles();
        if (kids != null)
            for (File k : kids) deleteTree(k);
        f.delete();
    }
}
