package io.github.kodkalcor.wallpaperdesk;

import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.media.MediaPlayer;
import android.os.SystemClock;
import android.util.Log;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.InterruptedIOException;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

// Assets exist only in the separate -ScaleTest package. Never read a user's playlist.
final class ScaleTest {
    private static void check(boolean ok, String detail) {
        if (!ok) throw new AssertionError(detail);
    }

    private static Show.Step input(String name) {
        Show.Step source = new Show.Step("", name + ".mp4", true);
        source.fit = 2;
        source.minute = 1050;
        source.seconds = 53;
        return source;
    }

    private static byte[] digest(Context app, Show.Step input) throws Exception {
        java.security.MessageDigest hash = java.security.MessageDigest.getInstance("SHA-256");
        try (InputStream stream = input.open(app)) {
            byte[] data = new byte[8192];
            for (int n; (n = stream.read(data)) > 0;) hash.update(data, 0, n);
        }
        return hash.digest();
    }

    private static void clip(Context app, String name) throws Exception {
        Show.Step source = input(name);
        check(ScaleJob.options(app, source)[0] != null, "2x encoder missing");
        byte[] before = digest(app, source);
        int original = source.measure(app);
        ScaleJob job = new ScaleJob();
        long start = SystemClock.elapsedRealtime();
        Show.Step result = job.run(app, source, 0, 1);
        if (job.cached) {
            check(ScaleJob.file(app, result.uri).delete(), "remove our earlier test result");
            job = new ScaleJob();
            result = job.run(app, source, 0, 1);
        }
        check(job.frames == 48 && job.progress == 1000 && !job.cached, "expected 48 frames");
        check(job.width == 640 && job.height == 360 && result.duration == 2000, "resolution or duration");
        check(result.fit == 2 && result.minute == 1050 && result.seconds == 53, "step metadata");
        check(source.uri.isEmpty() && original > 0 && source.measure(app) == original &&
                java.util.Arrays.equals(digest(app, source), before), "original modified");
        Show list = new Show();
        list.steps.add(result);
        list.steps.add(source);
        Show saved = Show.load(app, list.serialize());
        check(saved.samePlaylist(list), "copy persistence");
        ScaleJob reuse = new ScaleJob();
        check(reuse.run(app, source, 0, 1).uri.equals(result.uri) && reuse.cached && reuse.frames == 0,
                "same request should use the existing file");
        MediaPlayer player = new MediaPlayer();
        try (AssetFileDescriptor fd = saved.steps.get(0).descriptor(app)) {
            player.setVolume(0, 0);
            player.setDataSource(fd);
            player.prepare();
            check(Math.abs(player.getDuration() - 2000) < 70, "copy duration " + player.getDuration());
        } finally { player.release(); }
        File exported = new File(app.getExternalFilesDir(null), name + "-copy.mp4");
        try (InputStream stream = result.open(app)) {
            Files.copy(stream, exported.toPath(), StandardCopyOption.REPLACE_EXISTING);
        }
        Log.i("WdSessionTest", result.name + " " + job.frames + " frames, cached and playable in "
                + (SystemClock.elapsedRealtime() - start) + " ms");
    }

    static void run(Context app) throws Exception {
        clip(app, "scale");
        clip(app, "rotate");
        ScaleJob cancel = new ScaleJob();
        Thread stopper = new Thread(() -> {
            long until = SystemClock.elapsedRealtime() + 20000;
            while (cancel.frames < 1 && SystemClock.elapsedRealtime() < until) SystemClock.sleep(4);
            cancel.cancelled = true;
        });
        stopper.start();
        try {
            cancel.run(app, input("scale"), 0, 2);
            throw new AssertionError("cancel completed");
        } catch (InterruptedIOException expected) {
            check(cancel.frames > 0 && cancel.frames < 48, "cancel after at least one frame");
        } finally { stopper.join(); }
        File[] work = new File(app.getFilesDir(), "Upscaled").listFiles();
        check(work != null, "copy folder");
        for (File f : work) check(!f.getName().endsWith(".part"), "unfinished file");
        try {
            ScaleJob.file(app, "upscaled:../wrong");
            throw new AssertionError("private path escaped");
        } catch (IOException expected) {}
    }
}
