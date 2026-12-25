package android.content;

import java.io.File;

/** Host-test stub: just enough of android.content.Context for
 *  Settings.file(Context) to compile and run off-device. The test
 *  drives the File-based core; this stub is never shipped. */
public class Context {
    public File getExternalFilesDir(String type) { return null; }
}
