package io.github.eladerino.jsrfencore;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;

import java.io.File;
import java.io.FileNotFoundException;

/** Serves the game's two log files to the share sheet, by name only.
 *
 *  EXPORT LOGS (the menu's FILE page) shares Logs/last-run.log and
 *  Logs/previous-run.log; other apps refuse file:// URIs on modern
 *  Android, so the files go out as content URIs through this
 *  provider. It answers exactly two names -- anything else is not
 *  found -- and it is not exported: a share grants the receiver a
 *  one-off read of the URI it was handed. The build has no androidx
 *  (build_apk.sh is aapt2 + javac + d8, no Gradle), so this is a
 *  plain framework ContentProvider where the draft on public main
 *  reached for androidx's FileProvider. */
public class LogShareProvider extends ContentProvider {

    @Override
    public boolean onCreate() {
        return true;
    }

    /** The content URI for one of the log files. */
    public static Uri uriFor(Context ctx, File f) {
        return new Uri.Builder()
            .scheme("content")
            .authority(ctx.getPackageName() + ".logs")
            .appendPath(f.getName())
            .build();
    }

    private File fileFor(Uri uri) {
        String name = uri.getLastPathSegment();
        if (!"last-run.log".equals(name) && !"previous-run.log".equals(name))
            return null;
        File base = getContext().getExternalFilesDir(null);
        if (base == null) base = getContext().getFilesDir();
        return new File(new File(base, "Logs"), name);
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode)
            throws FileNotFoundException {
        if (!"r".equals(mode)) throw new FileNotFoundException("read only");
        File f = fileFor(uri);
        if (f == null || !f.exists())
            throw new FileNotFoundException(String.valueOf(uri));
        return ParcelFileDescriptor.open(f, ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override
    public String getType(Uri uri) {
        return "text/plain";
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection,
                        String[] selectionArgs, String sortOrder) {
        return null;
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        return null;
    }

    @Override
    public int delete(Uri uri, String selection, String[] selectionArgs) {
        return 0;
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection,
                      String[] selectionArgs) {
        return 0;
    }
}
