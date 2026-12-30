package io.github.kodkalcor.wallpaperdesk;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileNotFoundException;

// Non-exported. The Android installer can read just the verified APK to
// which the foreground activity granted a temporary, read-only URI.
public final class ReleaseFile extends ContentProvider {
    static final String TYPE = "application/vnd.android.package-archive";
    static final String AUTHORITY = "io.github.kodkalcor.wallpaperdesk.update";

    static File location(Context context, String digest) {
        if (digest == null || !digest.matches("[0-9a-f]{64}")) throw new IllegalArgumentException();
        return new File(new File(context.getCacheDir(), "updates"), digest + ".apk");
    }

    private File resolve(Uri uri) {
        if (!"content".equals(uri.getScheme()) || !AUTHORITY.equals(uri.getAuthority()) ||
                uri.getQuery() != null || uri.getFragment() != null ||
                uri.getEncodedPath() == null || !uri.getEncodedPath().matches("/[0-9a-f]{64}"))
            throw new IllegalArgumentException();
        return location(getContext(), uri.getLastPathSegment());
    }

    @Override public boolean onCreate() { return true; }
    @Override public String getType(Uri uri) { resolve(uri); return TYPE; }

    @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (!"r".equals(mode)) throw new FileNotFoundException();
        return ParcelFileDescriptor.open(resolve(uri), ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override public Cursor query(Uri uri, String[] columns, String selection, String[] args, String order) {
        File file = resolve(uri);
        if (columns == null) columns = new String[]{OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        MatrixCursor results = new MatrixCursor(columns, 1);
        MatrixCursor.RowBuilder row = results.newRow();
        for (String column : columns) {
            if (OpenableColumns.DISPLAY_NAME.equals(column)) row.add("WallpaperDesk.apk");
            else if (OpenableColumns.SIZE.equals(column)) row.add(file.length());
            else row.add(null);
        }
        return results;
    }

    @Override public Uri insert(Uri uri, ContentValues values) { throw new UnsupportedOperationException(); }
    @Override public int update(Uri uri, ContentValues v, String s, String[] a) { throw new UnsupportedOperationException(); }
    @Override public int delete(Uri uri, String s, String[] a) { throw new UnsupportedOperationException(); }
}
