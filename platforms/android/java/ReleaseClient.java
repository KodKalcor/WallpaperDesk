package io.github.kodkalcor.wallpaperdesk;

import android.content.Context;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.os.Build;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InterruptedIOException;
import java.io.OutputStream;
import java.net.URL;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.util.Arrays;

import javax.net.ssl.HttpsURLConnection;

// Invoked by the foreground editor only. No account, media, identifiers or
// preferences are sent. The release location is fixed in the application.
final class ReleaseClient {
    static final String RELEASES = "https://github.com/KodKalcor/WallpaperDesk/releases/";
    private static final String ASSETS = "https://release-assets.githubusercontent.com/github-production-release-asset/1516835790/";
    private static final int CATALOG_LIMIT = 8192;

    interface Progress { void bytes(int n); }

    final String version, url, sha;
    final int size;

    private ReleaseClient(String[] fields) {
        version = fields[0];
        size = Integer.parseInt(fields[1]);
        url = fields[2];
        sha = fields[3];
    }

    static boolean allowed(String url) {
        if (url == null || url.length() > 8192 || (!url.startsWith(RELEASES) && !url.startsWith(ASSETS)))
            return false;
        int query = url.indexOf('?');
        String path = query < 0 ? url : url.substring(0, query);
        return !path.contains("..") && !path.contains("%") && !path.contains("\\") && !url.contains("#")
                && !url.contains("\r") && !url.contains("\n");
    }

    private static void transfer(String link, int limit, OutputStream output, Progress progress) throws IOException {
        byte[] buffer = new byte[65536];
        for (int redirects = 0; redirects < 5; redirects++) {
            if (!allowed(link)) throw new IOException("redirect");
            if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
            HttpsURLConnection http = (HttpsURLConnection)new URL(link).openConnection();
            try {
                http.setInstanceFollowRedirects(false);
                http.setUseCaches(false);
                http.setConnectTimeout(12000);
                http.setReadTimeout(15000);
                http.setRequestProperty("User-Agent", "WallpaperDesk");
                http.setRequestProperty("Accept-Encoding", "identity");
                int response = http.getResponseCode();
                if (response == 301 || response == 302 || response == 303 || response == 307 || response == 308) {
                    link = http.getHeaderField("Location");
                    continue;
                }
                if (response != 200 || http.getContentLengthLong() > limit) throw new IOException("response");
                try (InputStream input = http.getInputStream()) {
                    int total = 0;
                    for (int n; (n = input.read(buffer)) != -1;) {
                        if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
                        if (n > limit - total) throw new IOException("size");
                        output.write(buffer, 0, n);
                        total += n;
                        if (progress != null) progress.bytes(total);
                    }
                }
                return;
            } finally { http.disconnect(); }
        }
        throw new IOException("redirect limit");
    }

    static ReleaseClient parse(byte[] document, String installed) throws IOException {
        String[] result = Native.catalog(document, installed);
        if (result == null) throw new IOException("signature");
        return result.length == 0 ? null : new ReleaseClient(result);
    }

    static ReleaseClient check(String installed) throws IOException {
        ByteArrayOutputStream body = new ByteArrayOutputStream(CATALOG_LIMIT);
        transfer(RELEASES + "latest/download/WallpaperDesk.files", CATALOG_LIMIT, body, null);
        return parse(body.toByteArray(), installed);
    }

    // The pinned catalog authenticates the complete APK. Also reject a
    // different application identity, version code or Android signing key.
    @SuppressWarnings("deprecation")
    boolean verify(Context context, File apk) throws Exception {
        if (!apk.isFile() || apk.length() != size) return false;
        MessageDigest hash = MessageDigest.getInstance("SHA-256");
        try (FileInputStream input = new FileInputStream(apk)) {
            byte[] buffer = new byte[65536];
            for (int n; (n = input.read(buffer)) != -1;) {
                if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
                hash.update(buffer, 0, n);
            }
        }
        StringBuilder text = new StringBuilder(64);
        for (byte b : hash.digest()) text.append(Integer.toHexString((b & 255) + 256).substring(1));
        if (!sha.contentEquals(text)) return false;
        PackageManager manager = context.getPackageManager();
        // Android 9 collects archive certificates only when GET_SIGNATURES
        // is present, even if GET_SIGNING_CERTIFICATES was requested.
        int flags = PackageManager.GET_SIGNATURES;
        if (Build.VERSION.SDK_INT >= 28) flags |= PackageManager.GET_SIGNING_CERTIFICATES;
        PackageInfo installed = manager.getPackageInfo(context.getPackageName(), flags);
        PackageInfo next = manager.getPackageArchiveInfo(apk.getAbsolutePath(), flags);
        if (next == null || !installed.packageName.equals(next.packageName) || !version.equals(next.versionName))
            return false;
        if (Build.VERSION.SDK_INT >= 28) return next.getLongVersionCode() > installed.getLongVersionCode()
                && installed.signingInfo != null && next.signingInfo != null
                && Arrays.equals(installed.signingInfo.getApkContentsSigners(), next.signingInfo.getApkContentsSigners());
        return next.versionCode > installed.versionCode && next.signatures != null && next.signatures.length > 0
                && Arrays.equals(installed.signatures, next.signatures);
    }

    boolean ready(Context context) throws Exception {
        return verify(context, ReleaseFile.location(context, sha));
    }

    void download(Context context, Progress progress) throws Exception {
        File destination = ReleaseFile.location(context, sha);
        File directory = destination.getParentFile();
        if (!directory.isDirectory() && !directory.mkdirs()) throw new IOException("directory");
        if (ready(context)) return;
        File part = File.createTempFile("wd-", ".part.apk", directory);
        try {
            try (FileOutputStream stream = new FileOutputStream(part)) {
                transfer(url, size, stream, progress);
                stream.getFD().sync();
            }
            if (!verify(context, part) || Thread.currentThread().isInterrupted()) throw new IOException("file");
            Files.move(part.toPath(), destination.toPath(), StandardCopyOption.ATOMIC_MOVE,
                    StandardCopyOption.REPLACE_EXISTING);
        } finally { part.delete(); }
    }
}
