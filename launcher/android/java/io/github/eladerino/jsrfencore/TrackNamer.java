package io.github.eladerino.jsrfencore;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.graphics.Typeface;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.BaseAdapter;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.IOException;
import java.util.List;
import java.util.Locale;

/**
 * The naming screens for custom tracks, in the app's own dialogs: a list of
 * songs, and a box for one song's title and artist with the line the Deck
 * will show and a button to hear it. Used by ADD CUSTOM TRACKS (naming()
 * with adding true: each song can be left out) and by NAME CUSTOM TRACKS
 * (songs already in the folder). It changes the Song objects only; what is
 * done with them is the caller's.
 */
final class TrackNamer {
    interface Done {
        /** The player finished: go with the names as they stand. */
        void done();
        /** Only when adding: nothing is to be added. */
        void cancelled();
        /** One song's name was saved in its box. */
        void named(TrackImport.Song s);
        /** The game's own sound is held while a song is heard. */
        void holdSound(boolean on);
    }

    private final Activity mAct;
    private final List<TrackImport.Song> mSongs;
    private final boolean mAdding;
    private final int mRoom;
    private final Done mDone;
    private final Listen mListen;
    private AlertDialog mList;
    private Rows mRows;
    private boolean mOver;

    TrackNamer(Activity act, List<TrackImport.Song> songs, boolean adding, int room, Done done) {
        mAct = act; mSongs = songs; mAdding = adding; mRoom = room; mDone = done;
        mListen = new Listen(done);
        if (adding) for (int k = room; k < songs.size(); k++) songs.get(k).keep = false;
    }

    private AlertDialog.Builder dialog() {
        return new AlertDialog.Builder(mAct, android.R.style.Theme_DeviceDefault_Dialog_Alert);
    }

    private int dp(float v) { return Math.round(v * mAct.getResources().getDisplayMetrics().density); }

    void show() {
        if (mAdding && mSongs.size() == 1) { edit(0, true); return; }   /* one song: straight to its box */
        list();
    }

    /** The app is going away or behind another: no sound goes on. */
    void pause() { mListen.stop(); }

    /* ---- the list ---- */

    private int kept() {
        int n = 0;
        for (TrackImport.Song s : mSongs) if (s.keep) n++;
        return n;
    }

    private void list() {
        ListView v = new ListView(mAct);
        mRows = new Rows();
        v.setAdapter(mRows);
        v.setOnItemClickListener((p, row, at, id) -> edit(at, false));
        AlertDialog.Builder b = dialog().setTitle(mAdding ? "Name your songs" : "Name custom tracks").setView(v);
        if (mAdding) {
            b.setPositiveButton("Add", null).setNegativeButton("Cancel", (d, w) -> cancel());
            b.setOnCancelListener(d -> cancel());
        } else {
            b.setPositiveButton("Done", (d, w) -> finish());
            b.setOnCancelListener(d -> finish());
        }
        mList = b.create();
        mList.setCanceledOnTouchOutside(false);
        mList.show();
        if (mAdding) mList.getButton(DialogInterface.BUTTON_POSITIVE).setOnClickListener(x -> {
            if (kept() == 0) return;
            mList.dismiss();
            finish();
        });
        count();
    }

    private void count() {
        if (!mAdding || mList == null) return;
        int n = kept();
        Button b = mList.getButton(DialogInterface.BUTTON_POSITIVE);
        b.setText(n == 1 ? "Add 1 song" : "Add " + n + " songs");
        b.setEnabled(n > 0);
        mList.setTitle(mSongs.size() > mRoom ? "Name your songs (room for " + mRoom + " more)" : "Name your songs");
    }

    private void finish() {
        if (mOver) return;
        mOver = true;
        mListen.stop();
        mDone.done();
    }

    private void cancel() {
        if (mOver) return;
        mOver = true;
        mListen.stop();
        mDone.cancelled();
    }

    /** "aisle10.adx, 3:24. Named after the game's Aisle 10" */
    private static String about(TrackImport.Song s) {
        String t = String.format(Locale.ROOT, "%s, %d:%02d", s.leaf, s.seconds / 60, s.seconds % 60);
        String game = SongNames.gameSong(s.leaf);
        return game == null ? t : t + ". Named after the game's " + game;
    }

    private final class Rows extends BaseAdapter {
        @Override public int getCount() { return mSongs.size(); }
        @Override public Object getItem(int k) { return mSongs.get(k); }
        @Override public long getItemId(int k) { return k; }

        @Override
        public View getView(int k, View old, ViewGroup parent) {
            final TrackImport.Song s = mSongs.get(k);
            LinearLayout row = new LinearLayout(mAct);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setMinimumHeight(dp(56));
            row.setPadding(dp(mAdding ? 12 : 24), dp(6), dp(24), dp(6));
            if (mAdding) {
                CheckBox c = new CheckBox(mAct);
                c.setChecked(s.keep);
                c.setFocusable(false);           /* or the row takes no taps */
                c.setContentDescription("Add " + TrackImport.shown(s));
                c.setOnClickListener(x -> {
                    if (!s.keep && kept() >= mRoom) { c.setChecked(false); return; }
                    s.keep = c.isChecked();
                    count();
                });
                row.addView(c);
            }
            LinearLayout text = new LinearLayout(mAct);
            text.setOrientation(LinearLayout.VERTICAL);
            TextView name = new TextView(mAct);
            name.setTextAppearance(android.R.style.TextAppearance_DeviceDefault_Medium);
            name.setText(TrackImport.shown(s));
            if (s.unsure) name.setTypeface(null, Typeface.ITALIC);
            TextView sub = new TextView(mAct);
            sub.setTextAppearance(android.R.style.TextAppearance_DeviceDefault_Small);
            sub.setText(s.unsure ? "Tap to name it. " + about(s) : about(s));
            text.addView(name);
            text.addView(sub);
            row.addView(text, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
            return row;
        }
    }

    /* ---- one song's box ---- */

    private EditText field(String hint, String text) {
        EditText e = new EditText(mAct);
        e.setHint(hint);
        e.setText(text);
        e.setSingleLine(true);
        e.setSelectAllOnFocus(true);
        e.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_WORDS);
        /* Landscape: keep the box and the Deck's line in sight, not the
         * keyboard's own full-screen editor. */
        e.setImeOptions(EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_ACTION_NEXT);
        return e;
    }

    /** only: the one song being added, with no list behind the box. */
    private void edit(final int at, final boolean only) {
        final TrackImport.Song s = mSongs.get(at);
        final EditText title = field("Song", s.title);
        final EditText artist = field("Artist (optional)", s.artist);
        final TextView deck = new TextView(mAct), about = new TextView(mAct);
        final Button listen = new Button(mAct);
        about.setText(about(s));
        listen.setText("Listen");
        TextWatcher w = new TextWatcher() {
            @Override public void beforeTextChanged(CharSequence c, int a, int b, int d) { }
            @Override public void onTextChanged(CharSequence c, int a, int b, int d) { }
            @Override public void afterTextChanged(Editable e) {
                String t = SongNames.clean(title.getText().toString(), SongNames.TITLE_MAX_BYTES);
                String a = SongNames.clean(artist.getText().toString(), SongNames.ARTIST_MAX_BYTES);
                String line = SongNames.onTheDeck(t.isEmpty() ? s.leaf : t, t.isEmpty() ? "" : a);
                deck.setText(line.isEmpty()
                    ? "The Deck only has the letters A to Z, so this would show as blank"
                    : "On the Deck: " + line);
            }
        };
        title.addTextChangedListener(w);
        artist.addTextChangedListener(w);
        w.afterTextChanged(null);
        LinearLayout box = new LinearLayout(mAct);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(24), dp(8), dp(24), 0);
        LinearLayout top = new LinearLayout(mAct);
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.addView(about, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        top.addView(listen);
        box.addView(top);
        box.addView(title);
        box.addView(artist);
        box.addView(deck);
        ScrollView scroll = new ScrollView(mAct);
        scroll.addView(box);

        final boolean next = !only && at + 1 < mSongs.size();
        AlertDialog.Builder b = dialog()
            .setTitle(only ? "What is this song called?" : "Song " + (at + 1) + " of " + mSongs.size())
            .setView(scroll)
            .setPositiveButton(only ? "Add song" : "Save", null)
            .setNegativeButton(only ? "Cancel" : "Back", null);
        if (next) b.setNeutralButton("Save and next", null);
        final AlertDialog d = b.create();
        d.setCanceledOnTouchOutside(false);
        d.setOnCancelListener(x -> { mListen.stop(); if (only) cancel(); });
        if (d.getWindow() != null)       /* the keyboard shrinks the box instead of covering it */
            d.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        d.show();
        listen.setOnClickListener(x -> {
            if (mListen.playing()) { mListen.stop(); return; }
            mListen.start(s, () -> mAct.runOnUiThread(() -> listen.setText("Listen")),
                why -> mAct.runOnUiThread(() -> about.setText(why)));
            if (mListen.playing()) listen.setText("Stop");
        });
        final Runnable save = () -> {
            mListen.stop();
            s.title = SongNames.clean(title.getText().toString(), SongNames.TITLE_MAX_BYTES);
            s.artist = s.title.isEmpty() ? "" : SongNames.clean(artist.getText().toString(), SongNames.ARTIST_MAX_BYTES);
            s.unsure = s.title.isEmpty();
            mDone.named(s);
            if (mRows != null) mRows.notifyDataSetChanged();
            d.dismiss();
        };
        d.getButton(DialogInterface.BUTTON_POSITIVE).setOnClickListener(x -> { save.run(); if (only) finish(); });
        d.getButton(DialogInterface.BUTTON_NEGATIVE).setOnClickListener(x -> { mListen.stop(); d.dismiss(); if (only) cancel(); });
        if (next) d.getButton(DialogInterface.BUTTON_NEUTRAL).setOnClickListener(x -> { save.run(); edit(at + 1, false); });
    }

    /* ---- hearing one ---- */

    private interface Said { void why(String line); }

    /** Plays a song from a little way in, 30 seconds of it, on a thread of
     *  its own. One at a time. */
    private static final class Listen {
        private static final int SECONDS = 30;
        private final Done mDone;
        private volatile Thread mPlaying;
        Listen(Done d) { mDone = d; }

        boolean playing() { return mPlaying != null; }

        void stop() {
            Thread t = mPlaying;
            if (t == null) return;
            t.interrupt();
            try { t.join(1000); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
        }

        void start(final TrackImport.Song s, final Runnable ended, final Said said) {
            stop();
            Thread t = new Thread(() -> {
                AudioTrack out = null;
                boolean held = false;
                try (AdxDecoder d = new AdxDecoder(s.file)) {
                    int mask = d.channels == 1 ? AudioFormat.CHANNEL_OUT_MONO : AudioFormat.CHANNEL_OUT_STEREO;
                    int min = AudioTrack.getMinBufferSize(d.rate, mask, AudioFormat.ENCODING_PCM_16BIT);
                    out = new AudioTrack(
                        new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
                            .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build(),
                        new AudioFormat.Builder().setSampleRate(d.rate).setChannelMask(mask)
                            .setEncoding(AudioFormat.ENCODING_PCM_16BIT).build(),
                        Math.max(min, d.rate * d.channels / 2), AudioTrack.MODE_STREAM, 0);
                    if (out.getState() != AudioTrack.STATE_INITIALIZED) throw new IOException("the sound could not start");
                    mDone.holdSound(true);
                    held = true;
                    out.play();
                    if (s.seconds > 45) d.seek(15);       /* past a quiet start */
                    short[] pcm = new short[d.perFrame() * d.channels];
                    long left = (long) SECONDS * d.rate;
                    for (int n; left > 0 && !Thread.interrupted() && (n = d.frame(pcm)) > 0; left -= n)
                        if (out.write(pcm, 0, n * d.channels) < 0) break;
                } catch (IOException | RuntimeException e) {
                    said.why("It can't be played here: " + (e.getMessage() != null ? e.getMessage() : "unknown file"));
                } finally {
                    if (out != null) { try { out.pause(); out.flush(); } catch (IllegalStateException e) { /* never started */ } out.release(); }
                    if (held) mDone.holdSound(false);
                    mPlaying = null;
                    ended.run();
                }
            }, "JSRF song preview");
            mPlaying = t;
            t.start();
        }
    }
}
