package org.yfmredecomp.game;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.FileNotFoundException;
import java.util.List;
import java.util.Locale;

/* The files the player shares from the game, handed to the app they pick in
 * the system's share sheet: read only, one file at a time, and only to an app
 * the share's Intent grants it to (android:exported="false",
 * android:grantUriPermissions="true" in tools/pc/package_android.py's
 * manifest). Three roots, by the URI's path:
 *
 *   /<name>                    the crash report (src/pc/platform/android_report.c),
 *                              a copy it writes into the cache folder's shared/;
 *   /replays/<name>            a replay (notes/replays.md, "Android"): the
 *   /replays/received/<name>   replays/ of the app's external files folder and
 *                              the copies it took in there, served where they
 *                              are (no copy is made), names ending in
 *                              .yfmreplay only;
 *   /exports/<name>            the saves transfer's exported file
 *                              (src/pc/saves/save_transfer.h): exports/ of
 *                              that folder, names ending in .yfmsaves only.
 *                              Never backups/ or imports/, which hold the
 *                              player's earlier progress and a file taken in,
 *                              not something to send on.
 *
 * Any other path is refused, and so is a name that is empty, has a slash or a
 * backslash, holds "..", or starts with a dot, so nothing else is reached.
 * One of the port's own Java classes (src/pc/platform/android/*.java,
 * compiled with SDL's by package_android.py); the game's activity is SDL's
 * SDLActivity. */
public class ReportProvider extends ContentProvider {
    public static final String AUTHORITY = "org.yfmredecomp.game.reports";
    static final String REPLAY = ".yfmreplay";
    static final String SAVES = ".yfmsaves";

    /** A name served: one plain name, nothing that climbs or hides. */
    static boolean plainName(String name) {
        return name != null && !name.isEmpty() && !name.startsWith(".") && !name.contains("/")
                && !name.contains("\\") && !name.contains("..") && name.indexOf('\0') < 0;
    }

    /** Whether `uri` is under the replays root (its type is a zip's). */
    private static boolean replay(Uri uri) {
        List<String> parts = uri.getPathSegments();
        return parts != null && parts.size() > 1 && "replays".equals(parts.get(0));
    }

    /** Whether `uri` is under the saves exports root (a zip too). */
    private static boolean saves(Uri uri) {
        List<String> parts = uri.getPathSegments();
        return parts != null && parts.size() == 2 && "exports".equals(parts.get(0));
    }

    private File file(Uri uri) throws FileNotFoundException {
        List<String> parts = uri.getPathSegments();
        File folder = null;
        String name = null;
        if (parts != null && parts.size() == 1) {
            name = parts.get(0);
            folder = new File(getContext().getCacheDir(), "shared");
        } else if (parts != null && parts.size() >= 2 && "replays".equals(parts.get(0))
                && (parts.size() == 2 || (parts.size() == 3 && "received".equals(parts.get(1))))) {
            File files = getContext().getExternalFilesDir(null);
            name = parts.get(parts.size() - 1);
            if (files != null && name != null && name.toLowerCase(Locale.ROOT).endsWith(REPLAY)) {
                folder = new File(files, "replays");
                if (parts.size() == 3) folder = new File(folder, "received");
            }
        } else if (saves(uri)) {
            File files = getContext().getExternalFilesDir(null);
            name = parts.get(1);
            if (files != null && name != null && name.toLowerCase(Locale.ROOT).endsWith(SAVES))
                folder = new File(files, "exports");
        }
        if (folder == null || !plainName(name)) throw new FileNotFoundException(String.valueOf(uri));
        File file = new File(folder, name);
        if (!file.isFile()) throw new FileNotFoundException(String.valueOf(uri));
        return file;
    }

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public String getType(Uri uri) {
        return replay(uri) || saves(uri) ? "application/zip" : "text/plain";
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (mode != null && !mode.equals("r")) throw new FileNotFoundException("read only: " + uri);
        return ParcelFileDescriptor.open(file(uri), ParcelFileDescriptor.MODE_READ_ONLY);
    }

    /* The name and size the receiving app shows (Discord, mail, chats). */
    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] arguments, String order) {
        File file;
        try {
            file = file(uri);
        } catch (FileNotFoundException missing) {
            return null;
        }
        if (projection == null) projection = new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        String[] columns = new String[projection.length];
        Object[] row = new Object[projection.length];
        int count = 0;
        for (String column : projection) {
            if (OpenableColumns.DISPLAY_NAME.equals(column)) {
                columns[count] = column;
                row[count++] = file.getName();
            } else if (OpenableColumns.SIZE.equals(column)) {
                columns[count] = column;
                row[count++] = file.length();
            }
        }
        String[] kept = new String[count];
        Object[] values = new Object[count];
        System.arraycopy(columns, 0, kept, 0, count);
        System.arraycopy(row, 0, values, 0, count);
        MatrixCursor cursor = new MatrixCursor(kept, 1);
        cursor.addRow(values);
        return cursor;
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException("read only");
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] arguments) {
        throw new UnsupportedOperationException("read only");
    }

    @Override
    public int delete(Uri uri, String selection, String[] arguments) {
        throw new UnsupportedOperationException("read only");
    }
}
