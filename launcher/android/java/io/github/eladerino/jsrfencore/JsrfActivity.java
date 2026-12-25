package io.github.eladerino.jsrfencore;

import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.media.ExifInterface;
import android.hardware.input.InputManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.util.Log;
import android.view.Display;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.RelativeLayout;
import android.widget.Toast;

import java.io.File;
import java.io.ByteArrayInputStream;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;

import org.libsdl.app.SDLActivity;

/**
 * The game: SDL's activity, which loads libSDL2.so and libmain.so (the
 * engine) and calls its SDL_main with the folders below
 * (port/android/jsrf_android.c reads them). On top of SDL's surface, the
 * on-screen controls (TouchPadView) while no controller is connected, and
 * the settings button.
 */
public class JsrfActivity extends SDLActivity
        implements TouchPadView.Listener, InputManager.InputDeviceListener {

    /* port/android/jsrf_android.c */
    static native void nativeTouch(int buttons, int analog, int x, int y, boolean stick, boolean shown);
    static native boolean nativeWidescreen();
    static native void nativeSetWidescreen(boolean on);
    static native boolean nativeRstickCamera();
    static native void nativeSetRstickCamera(boolean on);
    /* The touch camera (TouchPadView): a drag's turn in radians, or a recentre;
     * and the floating right stick, -32767..32767 each way, y up. */
    static native void nativeTouchLook(float dyaw, float dpitch, boolean recentre);
    static native void nativeTouchRstick(int x, int y, boolean on);
    static native String nativeVersion();
    static native void nativeLog(String line);
    /* The Encore menu (src/nv2a_dk/gl): opened from the gear; while it is
     * open the pad hands it every finger. */
    static native boolean nativeHasMenu();
    static native boolean nativeMenuIsOpen();
    static native void nativeMenuOpen(boolean on);
    static native void nativeMenuTouch(float fx, float fy, boolean down);
    /* The flip phone (dk_phone_imgui.cpp): 0 not to be had now, 1 shut, 2 up
     * and box is where (left, top, right, bottom, as fractions); a finger on
     * it (0 down, 1 move, 2 up, 3 cancelled); its button; and where the
     * controls on the left end, 0 for none. */
    static native int nativePhoneWhere(float[] box);
    static native void nativePhoneTouch(float fx, float fy, int what);
    static native void nativePhoneButton();
    static native void nativePhoneControls(float fx);
    /* The menu's TOUCH page: whether its MOVE AND RESIZE CONTROLS was tapped
     * (taken once). */
    static native boolean nativeTouchEditTake();
    /* The menu's MUSIC page: whether ADD CUSTOM TRACKS was tapped (taken
     * once), and the folder the engine reads custom tracks from. */
    static native boolean nativeTracksImportTake();
    static native String nativeCustomTracksDir();
    /* The same page's NAME CUSTOM TRACKS (taken once); the file name of the
     * custom track playing now, or ""; word that one has a new name, so the
     * Deck takes it at once; and the game's sound held at nothing while a
     * song is heard in the naming screen. */
    static native boolean nativeTracksNameTake();
    static native String nativeCustomTrackPlaying();
    static native void nativeCustomTrackRenamed(String leaf);
    static native void nativeHoldSound(boolean on);
    static native boolean nativeGraffitiImportTake();
    static native String nativeGraffitiImportDir();
    /* The menu's FILE page: whether EXPORT LOGS was tapped (taken once),
     * and the two log files it shares. */
    static native boolean nativeLogExportTake();
    static native String nativeLogExportPaths();

    private static final int PICK_TRACKS = 0x4A53;
    private static final int PICK_GRAFFITI = 0x4752;

    private TouchPadView mPad;
    private InputManager mInput;
    private String mPadsSaid = "";
    private TrackNamer mNamer;      /* the naming screens, while they are up */

    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL2", "main" };
    }

    @Override
    protected String[] getArguments() {
        File data = getExternalFilesDir(null);
        return new String[] {
            new File(data, "game").getAbsolutePath(),   /* default.xbe and Media/ */
            data.getAbsolutePath(),                      /* Logs/, settings, save/ */
            getCacheDir().getAbsolutePath(),             /* temporary files */
        };
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (mLayout == null) return;        /* SDL could not load the engine: it says so */
        mPad = new TouchPadView(this, this);
        mLayout.addView(mPad, new RelativeLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        mInput = (InputManager) getSystemService(INPUT_SERVICE);
        if (mInput != null) mInput.registerInputDeviceListener(this, null);
        updateControls();
        updateCamera();
        hookFrameRate();
    }

    /* ---- D11: 60 Hz on phones ----
     *
     * The content runs at 60 Hz, but nothing ever said so, and a 90 or
     * 120 Hz phone presented it on its own cadence: judder, worst on a
     * slow camera pan. When SDL's surface is created: on API 30+ the
     * surface itself is told (setFrameRate, fixed source -- the rate
     * does not vary); below that, the window's preferredDisplayModeId
     * is set to a 60 or 120 Hz mode at the current resolution
     * (FrameRate.chooseMode). Reapplied on surfaceChanged, which is
     * how a recreated surface arrives. */

    private void hookFrameRate() {
        SurfaceView sv = findSurfaceView(mLayout);
        if (sv == null) return;
        sv.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override public void surfaceCreated(SurfaceHolder h) {
                applyFrameRate(h.getSurface());
            }
            @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int hh) {
                applyFrameRate(h.getSurface());
            }
            @Override public void surfaceDestroyed(SurfaceHolder h) { }
        });
        Surface s = sv.getHolder().getSurface();
        if (s != null && s.isValid()) applyFrameRate(s);
    }

    private static SurfaceView findSurfaceView(View v) {
        if (v instanceof SurfaceView) return (SurfaceView) v;
        if (v instanceof ViewGroup) {
            ViewGroup g = (ViewGroup) v;
            for (int i = 0; i < g.getChildCount(); i++) {
                SurfaceView found = findSurfaceView(g.getChildAt(i));
                if (found != null) return found;
            }
        }
        return null;
    }

    private void applyFrameRate(Surface surface) {
        if (surface == null) return;
        if (Build.VERSION.SDK_INT >= 30) {
            /* Row 967 fix (5): on API 31+ ask with the change strategy
             * that always applies the rate; on 30 the two-argument
             * call is all there is. Either call is wrapped: a device
             * that refuses it (an OEM build without the method, an
             * argument it dislikes) keeps its own cadence -- the game
             * runs either way, and an uncaught throw here would take
             * the whole surface callback down with it. */
            try {
                if (FrameRate.useAlwaysChange(Build.VERSION.SDK_INT)) {
                    surface.setFrameRate(60f, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE,
                            Surface.CHANGE_FRAME_RATE_ALWAYS);
                } else {
                    surface.setFrameRate(60f, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE);
                }
            } catch (RuntimeException | LinkageError refused) {
                /* The surface keeps its own cadence. */
            }
            return;
        }
        Display display = getWindowManager().getDefaultDisplay();
        Display.Mode[] modes = display.getSupportedModes();
        Display.Mode cur = display.getMode();
        int n = modes.length;
        int[] w = new int[n], h = new int[n];
        float[] rates = new float[n];
        for (int i = 0; i < n; i++) {
            w[i] = modes[i].getPhysicalWidth();
            h[i] = modes[i].getPhysicalHeight();
            rates[i] = modes[i].getRefreshRate();
        }
        int pick = FrameRate.chooseMode(w, h, rates,
                cur.getPhysicalWidth(), cur.getPhysicalHeight());
        if (pick < 0) return;
        WindowManager.LayoutParams lp = getWindow().getAttributes();
        if (lp.preferredDisplayModeId != modes[pick].getModeId()) {
            lp.preferredDisplayModeId = modes[pick].getModeId();
            getWindow().setAttributes(lp);
        }
    }

    @Override
    protected void onPause() {
        if (mPad != null) mPad.reset();
        if (mNamer != null) mNamer.pause();
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        if (mInput != null) mInput.unregisterInputDeviceListener(this);
        super.onDestroy();
    }

    /** Landscape, either way up. SDL would let a resizable window turn with
     *  the phone, into portrait too. */
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    /* ---- controllers and the on-screen controls ---- */

    @Override public void onInputDeviceAdded(int id)   { updateControls(); }
    @Override public void onInputDeviceRemoved(int id) { updateControls(); }
    @Override public void onInputDeviceChanged(int id) { updateControls(); }

    /** Android calls it a gamepad or a joystick. */
    private static boolean looksLikePad(InputDevice d) {
        if (d == null || d.isVirtual()) return false;
        int s = d.getSources();
        return (s & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
            || (s & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
    }

    /** Its sticks' and triggers' axes, and its d-pad's when it reports one as
     *  axes: {axes, hat axes}, counted as SDL counts them. */
    private static int[] axesOf(InputDevice d) {
        int axes = 0, hats = 0;
        for (InputDevice.MotionRange r : d.getMotionRanges()) {
            if ((r.getSource() & InputDevice.SOURCE_CLASS_JOYSTICK) == 0) continue;
            if (r.getAxis() == MotionEvent.AXIS_HAT_X || r.getAxis() == MotionEvent.AXIS_HAT_Y) hats++;
            else axes++;
        }
        return new int[] { axes, hats };
    }

    /** A controller: a gamepad with a stick or a d-pad that reports as axes.
     *
     *  Being called a gamepad is not enough. Phones list some of their own
     *  parts as gamepads -- the fingerprint reader's or the side buttons'
     *  device declares gamepad buttons -- and counting those hid the on-screen
     *  controls on such a phone with nothing connected. They have no axes.
     *  SDL is told the same (SDL_TV_REMOTE_AS_JOYSTICK in
     *  port/android/jsrf_android.c), so the engine does not take one for
     *  player 1's controller either. */
    private static boolean isController(InputDevice d) {
        if (!looksLikePad(d)) return false;
        int[] a = axesOf(d);
        return a[0] >= 2 || a[1] >= 2;
    }

    private static final String[] TOUCH_CAM = { "swipe", "stick", "off" };

    /** The touch camera's settings, out to the pad. */
    private void updateCamera() {
        Settings.shareCamera(Settings.file(this));
        if (mPad == null) return;
        mPad.setCamera(nativeRstickCamera(),
                Settings.get(this, "touchcam", TouchPadView.CAM_SWIPE),
                Settings.get(this, "cam_speed", TouchLook.DEFAULT_SPEED),
                Settings.get(this, "cam_invert_x", 0) != 0,
                Settings.get(this, "cam_invert_y", 0) != 0);
    }

    private boolean touchPref() {
        return Settings.get(this, "touch", 1) != 0;
    }

    /** The on-screen controls while no controller is connected (and the
     *  player has not turned them off). */
    private void updateControls() {
        if (mPad == null) return;
        boolean pad = false;
        StringBuilder said = new StringBuilder();
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice d = InputDevice.getDevice(id);
            if (!looksLikePad(d)) continue;
            boolean c = isController(d);
            int[] a = axesOf(d);
            if (c) pad = true;
            /* Into the log: what each device Android calls a gamepad was
             * taken for. Its name and counts only -- a descriptor can carry
             * a Bluetooth address, and logs end up in public issues. */
            said.append(String.format(java.util.Locale.ROOT, "[PAD] Android: %s: %d axes, %d hat axes -- %s\n",
                    d.getName(), a[0], a[1], c ? "a controller" : "no stick or d-pad, not a controller"));
        }
        boolean want = !pad && touchPref();
        mPad.setControls(want);
        said.append("[PAD] Android: on-screen controls ").append(pad ? "hidden (a controller)" : want ? "shown" : "hidden (the setting)");
        String line = said.toString();
        if (!line.equals(mPadsSaid)) {
            mPadsSaid = line;
            Log.i("JSRF", line);
            for (String l : line.split("\n")) nativeLog(l);
        }
    }

    /* ---- settings ---- */

    private AlertDialog.Builder dialog() {
        return new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert);
    }

    /** The menu has closed: the TOUCH page's settings again, and its layout
     *  editor if MOVE AND RESIZE CONTROLS closed it, or the file picker if
     *  the MUSIC page's ADD CUSTOM TRACKS or the GRAFFITI page's ADD
     *  GRAFFITI did. */
    @Override
    public void onMenuClosed() {
        if (mPad == null) return;
        mPad.loadSettings();
        updateControls();
        updateCamera();
        boolean edit = nativeTouchEditTake();
        boolean tracks = nativeTracksImportTake();
        boolean names = nativeTracksNameTake();
        boolean graffiti = nativeGraffitiImportTake();
        boolean logs = nativeLogExportTake();
        if (edit) mPad.startEditing();
        else if (tracks) pickTracks();
        else if (names) nameTracks();
        else if (graffiti) pickGraffiti();
        else if (logs) shareLogs();
    }

    /* ---- log export (the menu's EXPORT LOGS) ---- */

    /** Share Logs/last-run.log and Logs/previous-run.log through the
     *  phone's share sheet. The paths are the native side's (open_log
     *  in jsrf_android.c keeps them); the content URIs come from
     *  LogShareProvider, which serves those two names and nothing
     *  else. */
    private void shareLogs() {
        ArrayList<Uri> uris = new ArrayList<>();
        String paths = nativeLogExportPaths();
        if (paths != null) {
            for (String p : paths.split("\n")) {
                File f = new File(p);
                if (f.exists()) uris.add(LogShareProvider.uriFor(this, f));
            }
        }
        if (uris.isEmpty()) {
            Toast.makeText(this, "No log files yet", Toast.LENGTH_SHORT).show();
            return;
        }
        Intent send = new Intent(Intent.ACTION_SEND_MULTIPLE);
        send.setType("text/plain");
        send.putParcelableArrayListExtra(Intent.EXTRA_STREAM, uris);
        send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        ClipData clip = ClipData.newUri(getContentResolver(), "logs", uris.get(0));
        for (int i = 1; i < uris.size(); i++)
            clip.addItem(new ClipData.Item(uris.get(i)));
        send.setClipData(clip);
        mPad.reset();
        try {
            startActivity(Intent.createChooser(send, "Share logs"));
        } catch (ActivityNotFoundException e) {
            Toast.makeText(this, "No app can take the logs", Toast.LENGTH_SHORT).show();
        }
    }

    /* ---- custom tracks (the menu's ADD CUSTOM TRACKS) ---- */

    /** Where the engine reads custom tracks (port/recomp_manual.c): the
     *  app's folder's custom_tracks unless options.txt names another. A
     *  phone's file manager cannot reach it (Android/data), hence the
     *  picker. */
    private File tracksDir() {
        String d = nativeCustomTracksDir();
        if (d != null && d.startsWith("/")) return new File(d);
        return new File(getExternalFilesDir(null), "custom_tracks");
    }

    /** The phone's file picker, several at once. ADX has no file type of
     *  its own to ask for, so every file is offered: .adx files and zips of
     *  them are taken (TrackImport), and then each song is named. */
    private void pickTracks() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        mPad.reset();
        try {
            startActivityForResult(i, PICK_TRACKS);
        } catch (ActivityNotFoundException e) {
            dialog().setTitle("Custom tracks")
                .setMessage("This device has no file picker. A computer connected by USB can put .adx files in "
                    + tracksDir().getAbsolutePath() + ".")
                .setPositiveButton("OK", null)
                .show();
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result != RESULT_OK || data == null) return;
        if (request == PICK_GRAFFITI) { graffitiPicked(data); return; }
        if (request != PICK_TRACKS) return;
        final List<Uri> picked = new ArrayList<>();
        ClipData clip = data.getClipData();
        if (clip != null)
            for (int k = 0; k < clip.getItemCount(); k++) picked.add(clip.getItemAt(k).getUri());
        else if (data.getData() != null)
            picked.add(data.getData());
        if (picked.isEmpty()) return;
        final File dir = tracksDir();
        Toast.makeText(this, "Reading what you picked...", Toast.LENGTH_SHORT).show();
        /* Off the main thread: a file from a cloud drive is downloaded as
         * it is read. */
        new Thread(() -> {
            TrackImport in = null;
            String why = null;
            try {
                in = new TrackImport(new File(dir, ".import"));
                for (Uri u : picked) {
                    String name = displayName(u);
                    try (InputStream raw = getContentResolver().openInputStream(u)) {
                        if (raw == null) in.left.add(name + ": it could not be opened");
                        else in.read(raw, name, dir.getUsableSpace());
                    } catch (Exception e) {
                        in.left.add(name + ": it could not be opened");
                    }
                }
            } catch (java.io.IOException e) {
                why = e.getMessage();
            }
            final TrackImport got = in;
            final String failed = why;
            /* Counts only: logs end up in public issues, and a file's name
             * is the player's own. */
            nativeLog("[CUSTOM] app: " + picked.size() + " picked file(s), " + (got == null ? 0 : got.songs.size())
                + " song(s) to name, " + (got == null ? 0 : got.left.size()) + " left out");
            runOnUiThread(() -> tracksRead(got, failed, dir));
        }, "JSRF custom tracks").start();
    }

    /** The songs are in the waiting folder: name them, then add them. */
    private void tracksRead(final TrackImport in, String failed, final File dir) {
        if (isFinishing() || isDestroyed()) { if (in != null) in.clear(); return; }
        int room = TrackImport.room(dir);
        if (in == null) { tracksAdded(0, "\n" + failed); return; }
        if (in.songs.isEmpty()) { in.clear(); tracksAdded(0, lines(in.left)); return; }
        if (room == 0) {
            in.clear();
            dialog().setTitle("Custom tracks")
                .setMessage("The custom tracks folder is full: it holds " + TrackImport.TRACKS_MAX + " songs. Nothing was added.")
                .setPositiveButton("OK", null).show();
            return;
        }
        mNamer = new TrackNamer(this, in.songs, true, room, new TrackNamer.Done() {
            @Override public void done() {
                mNamer = null;
                new Thread(() -> {
                    final int n = in.add(dir);
                    nativeLog("[CUSTOM] app: " + n + " song(s) added to the custom_tracks folder");
                    runOnUiThread(() -> tracksAdded(n, lines(in.left)));
                }, "JSRF custom tracks").start();
            }
            @Override public void cancelled() { mNamer = null; in.clear(); }
            @Override public void named(TrackImport.Song s) { }
            @Override public void holdSound(boolean on) { nativeHoldSound(on); }
        });
        mNamer.show();
    }

    private static String lines(List<String> l) {
        StringBuilder b = new StringBuilder();
        for (String s : l) b.append("\n").append(s);
        return b.toString();
    }

    /** NAME CUSTOM TRACKS: the songs in the folder, the one playing first. */
    private void nameTracks() {
        final File dir = tracksDir();
        final List<TrackImport.Song> songs = TrackImport.list(dir);
        if (songs.isEmpty()) {
            Toast.makeText(this, "No custom tracks yet", Toast.LENGTH_SHORT).show();
            return;
        }
        String now = nativeCustomTrackPlaying();
        for (int k = 0; k < songs.size(); k++)
            if (songs.get(k).leaf.equals(now)) { songs.add(0, songs.remove(k)); break; }
        mPad.reset();
        mNamer = new TrackNamer(this, songs, false, 0, new TrackNamer.Done() {
            @Override public void done() { mNamer = null; }
            @Override public void cancelled() { mNamer = null; }
            @Override public void named(TrackImport.Song s) {
                try {
                    SongNames.write(dir, s.leaf, s.title, s.artist);
                    nativeCustomTrackRenamed(s.leaf);
                } catch (java.io.IOException e) {
                    Toast.makeText(JsrfActivity.this, "The name could not be saved: " + e.getMessage(), Toast.LENGTH_LONG).show();
                }
            }
            @Override public void holdSound(boolean on) { nativeHoldSound(on); }
        });
        mNamer.show();
    }

    /** What the picker's files came to, said once the songs are in. */
    private void tracksAdded(int added, String left) {
        if (isFinishing() || isDestroyed()) return;
        String done = added == 0 ? "No song was added."
            : added == 1 ? "1 song added. Play it from the menu: MUSIC, then PLAY A CUSTOM TRACK."
            : added + " songs added. Play them from the menu: MUSIC, then PLAY A CUSTOM TRACK.";
        if (left.isEmpty()) {
            Toast.makeText(this, done, Toast.LENGTH_LONG).show();
            return;
        }
        dialog().setTitle("Custom tracks")
            .setMessage(done + "\n\nLeft out:" + left
                + "\n\nOnly real CRI ADX files play: convert your audio first (VGAudio encodes ADX and "
                + "writes loop points).")
            .setPositiveButton("OK", null)
            .show();
    }

    /* ---- graffiti (the menu's GRAFFITI page: ADD GRAFFITI) ---- */

    /** Where the engine's importer reads tag containers
     *  (port/recomp_manual.c): the app folder's mods/graffiti-import
     *  unless options.txt names another. */
    private File graffitiDir() {
        String d = nativeGraffitiImportDir();
        if (d != null && d.startsWith("/")) return new File(d);
        return new File(new File(getExternalFilesDir(null), "mods"), "graffiti-import");
    }

    /** The phone's file picker, several at once: pictures and Studio's
     *  .egt files alike, so every file is offered and CustomGraffiti
     *  sorts out what each one is. */
    private void pickGraffiti() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        mPad.reset();
        try {
            startActivityForResult(i, PICK_GRAFFITI);
        } catch (ActivityNotFoundException e) {
            dialog().setTitle("Add graffiti")
                .setMessage("This device has no file picker. A computer connected by USB can put .egt tag files in "
                    + graffitiDir().getAbsolutePath() + ".")
                .setPositiveButton("OK", null)
                .show();
        }
    }

    private void graffitiPicked(Intent data) {
        final List<Uri> picked = new ArrayList<>();
        ClipData clip = data.getClipData();
        if (clip != null)
            for (int k = 0; k < clip.getItemCount(); k++) picked.add(clip.getItemAt(k).getUri());
        else if (data.getData() != null)
            picked.add(data.getData());
        if (picked.isEmpty()) return;
        final File dir = graffitiDir();
        Toast.makeText(this, picked.size() == 1 ? "Adding the tag..." : "Adding " + picked.size() + " tags...",
                Toast.LENGTH_SHORT).show();
        /* Off the main thread: decoding a big photo takes a moment, and
         * a file from a cloud drive is downloaded as it is read. */
        new Thread(() -> {
            int added = 0;
            final int[] bySize = new int[CustomGraffiti.SIZE_NAME.length];
            StringBuilder left = new StringBuilder();
            for (Uri u : picked) {
                String name = displayName(u);
                String why = addGraffiti(u, name, dir, bySize);
                if (why == null) added++;
                else left.append("\n").append(name).append(": ").append(why);
            }
            final int n = added;
            final String whyLeft = left.toString();
            /* Counts only, as with custom tracks. */
            nativeLog("[GRFI] app: " + n + " of " + picked.size() + " picked file(s) turned into tag containers");
            runOnUiThread(() -> graffitiAdded(n, bySize, whyLeft));
        }, "JSRF add graffiti").start();
    }

    /** One picked file to one container in the import folder. Null on
     *  success, else why it was left out. */
    private String addGraffiti(Uri u, String name, File dir, int[] bySize) {
        byte[] bytes;
        try (InputStream in = getContentResolver().openInputStream(u)) {
            if (in == null) return "it could not be opened";
            bytes = CustomGraffiti.readCapped(in, CustomGraffiti.MAX_BYTES);
        } catch (Exception e) {
            return "it could not be read";
        }
        if (bytes == null) return "the file is over 16 MB";
        if (!dir.isDirectory() && !dir.mkdirs()) return "the import folder could not be made";

        /* A Studio-made container goes in as it is, once it checks out. */
        if (CustomGraffiti.isEgt1(bytes, bytes.length)) {
            CustomGraffiti.Parsed p = CustomGraffiti.parseEgt1(bytes);
            if (p == null) return "the .egt file is not a valid tag";
            CustomGraffiti.Result w = CustomGraffiti.writeFile(bytes,
                    new File(dir, CustomGraffiti.fileNameFor(p.name, bytes)));
            if (w.why != null) return w.why;
            bySize[p.kind]++;
            return null;
        }

        /* A picture: bounds first (a side over 4096 is refused before
         * any full decode), then a decode sampled down to what a
         * 1024-wide texture can use, EXIF orientation honoured. */
        BitmapFactory.Options bounds = new BitmapFactory.Options();
        bounds.inJustDecodeBounds = true;
        BitmapFactory.decodeByteArray(bytes, 0, bytes.length, bounds);
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0)
            return "the picture could not be read";
        if (bounds.outWidth > CustomGraffiti.MAX_SIDE || bounds.outHeight > CustomGraffiti.MAX_SIDE)
            return "the picture is over 4096 pixels on a side";
        int orientation = 1;
        try {
            orientation = new ExifInterface(new ByteArrayInputStream(bytes))
                    .getAttributeInt(ExifInterface.TAG_ORIENTATION, 1);
        } catch (Exception e) {
            /* no readable EXIF: the picture is taken as it lies */
        }
        int sample = 1;
        while (bounds.outWidth / (sample * 2) >= 1024 && bounds.outHeight / (sample * 2) >= 1024)
            sample *= 2;
        BitmapFactory.Options opts = new BitmapFactory.Options();
        opts.inSampleSize = sample;
        Bitmap bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.length, opts);
        if (bmp == null) return "the picture could not be read";
        int w = bmp.getWidth(), h = bmp.getHeight();
        int[] px = new int[w * h];
        bmp.getPixels(px, 0, w, 0, 0, w, h);
        bmp.recycle();
        CustomGraffiti.unpremultiply(px);
        int[] turned = CustomGraffiti.applyOrientation(px, w, h, orientation);
        CustomGraffiti.Result r = CustomGraffiti.fromPixels(turned,
                CustomGraffiti.orientedWidth(w, h, orientation),
                CustomGraffiti.orientedHeight(w, h, orientation),
                CustomGraffiti.tagName(name));
        if (r.egt == null) return r.why;
        CustomGraffiti.Result wr = CustomGraffiti.writeFile(r.egt,
                new File(dir, CustomGraffiti.fileNameFor(CustomGraffiti.tagName(name), r.egt)));
        if (wr.why != null) return wr.why;
        bySize[r.kind]++;
        return null;
    }

    /** What the pick came to: the toast names the count and the sizes,
     *  as the menu page promises. */
    private void graffitiAdded(int added, int[] bySize, String left) {
        if (isFinishing() || isDestroyed()) return;
        StringBuilder sizes = new StringBuilder();
        for (int k = 0; k < bySize.length; k++) {
            if (bySize[k] == 0) continue;
            if (sizes.length() > 0) sizes.append(", ");
            sizes.append(bySize[k]).append(" ").append(CustomGraffiti.SIZE_NAME[k]);
        }
        String done = added == 0 ? "No tag was added."
            : added + (added == 1 ? " tag" : " tags") + " added: " + sizes
                + ". They join the graffiti list the next time you open it in the Garage.";
        if (left.isEmpty()) {
            Toast.makeText(this, done, Toast.LENGTH_LONG).show();
            return;
        }
        dialog().setTitle("Add graffiti")
            .setMessage(done + "\n\nLeft out:" + left
                + "\n\nEach picture is fitted to the tag size its shape is closest to; "
                + "a picture over 4096 pixels on a side, or a file over 16 MB, cannot be taken.")
            .setPositiveButton("OK", null)
            .show();
    }

    /** A picked file's own name, as the picker shows it. */
    private String displayName(Uri u) {
        String name = u.getLastPathSegment();
        try (Cursor c = getContentResolver().query(u, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) name = c.getString(0);
        } catch (Exception e) {
            /* keep what the address says */
        }
        return name == null ? "track" : name;
    }

    /** The gear: the Encore menu, the same one the Switch build has (its
     *  TOUCH page holds the on-screen controls' settings and the layout
     *  editor). A build without it falls back to the app's own dialog. */
    @Override
    public void onSettings() {
        if (!nativeHasMenu()) {
            onTouchSettings();
            return;
        }
        mPad.setMenu(true);
        nativeMenuOpen(true);
    }

    /** The app's own settings dialog, for a build without the Encore menu
     *  only: the menu's DISPLAY, CONTROLLER and TOUCH pages carry all of it. */
    private void onTouchSettings() {
        final boolean wide = nativeWidescreen();
        final boolean touch = touchPref();
        final boolean rcam = nativeRstickCamera();
        final int scale = Settings.get(this, "scale", 2);
        final int cam = Math.max(0, Math.min(2, Settings.get(this, "touchcam", TouchPadView.CAM_SWIPE)));
        final int speed = Settings.get(this, "cam_speed", TouchLook.DEFAULT_SPEED);
        final boolean invx = Settings.get(this, "cam_invert_x", 0) != 0;
        final boolean invy = Settings.get(this, "cam_invert_y", 0) != 0;
        String[] items = {
            "Widescreen: " + (wide ? "on" : "off"),
            "On-screen controls: " + (touch ? "shown" : "hidden"),
            "Resolution: " + scale + "x",
            "Camera on the right stick: " + (rcam ? "on" : "off"),
            "Touch camera: " + TOUCH_CAM[cam] + (rcam ? "" : " (with the camera on the right stick)"),
            "Camera speed: " + speed + "%",
            "Invert left and right: " + (invx ? "on" : "off"),
            "Invert up and down: " + (invy ? "on" : "off"),
            "Controls",
        };
        mPad.reset();
        dialog().setTitle("JSRF Encore " + nativeVersion())
            .setItems(items, (d, which) -> {
                switch (which) {
                case 0:
                    nativeSetWidescreen(!wide);
                    break;
                case 1:
                    Settings.set(this, "touch", touch ? 0 : 1);
                    updateControls();
                    break;
                case 2:
                    pickScale(scale);
                    break;
                case 3:
                    nativeSetRstickCamera(!rcam);
                    updateCamera();
                    break;
                case 4:
                    Settings.set(this, "touchcam", (cam + 1) % 3);
                    updateCamera();
                    break;
                case 5:
                    Settings.set(this, "cam_speed", speed < 100 ? 100 : speed < 150 ? 150 : speed < 200 ? 200 : 50);
                    updateCamera();
                    break;
                case 6:
                    Settings.set(this, "cam_invert_x", invx ? 0 : 1);
                    updateCamera();
                    break;
                case 7:
                    Settings.set(this, "cam_invert_y", invy ? 0 : 1);
                    updateCamera();
                    break;
                default:
                    showControls();
                    break;
                }
            })
            .setNegativeButton("Close", null)
            .show();
    }

    private void pickScale(int now) {
        String[] items = new String[4];
        for (int s = 1; s <= 4; s++)
            items[s - 1] = s + "x (" + 640 * s + " x " + 480 * s + ")" + (s == now ? "  ✓" : "");
        dialog().setTitle("Resolution")
            .setItems(items, (d, which) -> {
                Settings.set(this, "scale", which + 1);
                if (which + 1 != now)
                    Toast.makeText(this, "Used the next time the game starts.", Toast.LENGTH_LONG).show();
            })
            .setNegativeButton("Cancel", null)
            .show();
    }

    private void showControls() {
        dialog().setTitle("Controls")
            .setMessage("A controller works as on the console (Xbox, PlayStation, Switch Pro and "
                + "others, over Bluetooth or USB): A jump, R trigger talk and spray, Start, "
                + "Back/Select Back.\n\n"
                + "On screen: put your left thumb anywhere on the left half to steer; A B X Y are "
                + "the pad's, R and L its triggers, and BLACK and WHITE the Xbox's Black and White "
                + "buttons; Start and Back are at the top, and the layout editor (the menu's TOUCH "
                + "page) moves any of them.\n\n"
                + "With the camera on the right stick (the settings), a controller's right stick "
                + "turns the camera around you, and it trails in behind you as you move; "
                + "L trigger puts it straight behind at once.\n\n"
                + "On screen, with the camera on the right stick, the right half turns it too "
                + "(Touch camera in the settings): Swipe drags the view round, and a double tap "
                + "puts it straight behind; Stick gives a right stick where your thumb lands; "
                + "Off leaves the right half to the buttons. Camera speed and the invert switches "
                + "are in the settings as well.\n\n"
                + "A keyboard: WASD (by position) moves, arrows the camera, Space jump, E spray, "
                + "Enter Start, Esc Back.\n\n"
                + "A new resolution is used the next time the game starts.")
            .setPositiveButton("OK", null)
            .show();
    }
}
