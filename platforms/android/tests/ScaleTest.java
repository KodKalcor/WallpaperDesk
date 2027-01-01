package io.github.kodkalcor.wallpaperdesk;

import android.content.Context;
import android.graphics.Bitmap;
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
        boolean vertical = name.equals("rotate");
        ScaleJob.Option[] available = ScaleJob.options(app, source, vertical ? 360 : 640, vertical ? 640 : 360, 0);
        check(available[0] != null && "Для экрана".equals(available[0].advice), "2x best fit");
        for (int i = 1; i < available.length; i++)
            check(available[i] == null || available[i].advice == null, "multiple preferred sizes");
        check(Native.scaleChoice(640, 360, 1080, 1920, 0, 31)[0] == 4, "portrait cover");
        check(Native.scaleChoice(640, 360, 1080, 1920, 1, 31)[0] == 1, "portrait contain");
        check(Native.scaleChoice(640, 360, 1080, 1920, 0, 5)[0] == 2, "codec mask");
        check(Native.scaleChoice(640, 360, 1080, 1920, 0, 0)[0] == -1, "no encoder");
        check(Native.scaleChoice(1920, 1080, 1280, 720, 0, 31)[1] == 1, "original sufficient");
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
        Show.Step reopened = new Show.Step(saved.steps.get(0));
        reopened.fit = 1;
        reopened.seconds = 37;
        reopened.minute = 400;
        Show.Step restored = reopened.restore(app);
        check(restored != null && !restored.hasSource() && restored.uri.isEmpty() &&
                source.name.equals(restored.name) && restored.duration == original &&
                restored.fit == 1 && restored.seconds == 37 && restored.minute == 400 &&
                java.util.Arrays.equals(digest(app, restored), before), "restore after restart and editing");
        check(saved.steps.get(0).hasSource() && saved.steps.get(0).seconds == 53 &&
                !saved.steps.get(1).hasSource(), "editor modified original list");
        ScaleJob reuse = new ScaleJob();
        Show.Step again = reuse.run(app, restored, 0, 1);
        check(again.uri.equals(result.uri) && again.hasSource() && again.seconds == 37 &&
                reuse.cached && reuse.frames == 0, "reuse after restore should keep the edited step");
        sourceLinks(app, result);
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

    private static void sourceLinks(Context app, Show.Step result) throws Exception {
        String uri = "content://example.invalid/document/42";
        Show.Step document = new Show.Step(uri, "Private title.mp4", true);
        Show list = new Show();
        list.steps.add(document.rendered(result.uri, result.name, result.duration));
        list.steps.add(new Show.Step(list.steps.get(0)));
        list = Show.load(app, list.serialize());
        check(list.documents().size() == 1 && list.documents().contains(uri), "retain source permission");
        byte[] portable = list.export();
        String text = new String(portable, java.nio.charset.StandardCharsets.UTF_8);
        check(text.contains(result.name) && !text.contains("Private title") && !text.contains(uri) &&
                !text.contains(ScaleJob.PREFIX), "private source in .wdlist");
        list.read(app, new java.io.ByteArrayInputStream(portable), false);
        list.steps.remove(0);
        check(list.documents().contains(uri), "release while a duplicate still needs the file");
        list.steps.clear();
        check(list.documents().isEmpty(), "unused source permission");

        Show.Step missing = new Show.Step("", "missing-original.mp4", true);
        list.steps.add(missing.rendered(result.uri, result.name, result.duration));
        Show.Step kept = Show.load(app, list.serialize()).steps.get(0);
        check(kept.hasSource() && kept.restore(app) == null && kept.uri.equals(result.uri) &&
                java.util.Arrays.equals(digest(app, result), digest(app, kept)), "lost source must keep the copy");

        org.json.JSONObject data = new org.json.JSONObject(list.serialize());
        org.json.JSONArray row = data.getJSONArray("steps").getJSONArray(0);
        row.remove(7);
        Show older = Show.load(app, data.toString());
        check(older.samePlaylist(list) && !older.steps.get(0).hasSource(), "legacy seven-field step");
        row.put(new org.json.JSONArray().put("file:///wrong").put("untrusted.mp4"));
        Show damaged = Show.load(app, data.toString());
        check(damaged.samePlaylist(list) && !damaged.steps.get(0).hasSource(), "invalid optional source");
    }

    private static int marker(Bitmap frame, int row) {
        int number = 0;
        check(frame.getWidth() == 640 && frame.getHeight() == 360, "comparison size");
        for (int k = 0; k < 10; k++) {
            int x = k * 64 + 32, y = row == 0 ? 90 : 270;
            int color = frame.getPixel(x, y), level = (color >> 8) & 255;
            check((color >>> 24) == 255 && (level < 12 || level > 243), "marker contrast");
            check((frame.getPixel(x, 359 - y) & 255) < 12, "second row black");
            if (k == 0) check(level < 12, "black reference");
            else if (k == 9) check(level > 243, "white reference");
            else if (level > 243) number |= 1 << (k - 1);
        }
        return number;
    }

    private static void preview(Context app) throws Exception {
        File folder = new File(app.getFilesDir(), "Upscaled");
        String[] before = folder.list();
        int[] expected = {38, 125, 213};
        for (int row = 0; row < 2; row++) {
            for (int i = 0; i < 3; i++) {
                ScaleJob job = new ScaleJob();
                ScaleJob.Frame frame = job.preview(app, input("clock" + row), 0, i, i);
                int left = marker(frame.left, row), right = marker(frame.right, row);
                Log.i("WdSessionTest", "Comparison row " + row + " sample " + i +
                        " frames " + left + " / " + right + " stamp " + frame.timeUs);
                check(left == expected[i] && right == left && frame.timeUs == left * 40000L, "preview time");
                check(!job.cached && job.frames == 0 && !frame.left.sameAs(frame.right), "two different filters");
            }
        }
        ScaleJob.Frame portrait = new ScaleJob().preview(app, input("rotate"), 2, 1, 1);
        check(portrait.rotation % 180 == 90 && portrait.left.getWidth() == 1152 &&
                portrait.right.getHeight() == 648 && !portrait.left.sameAs(portrait.right), "portrait crop");
        ScaleJob cancel = new ScaleJob();
        cancel.cancelled = true;
        try {
            cancel.preview(app, input("scale"), 0, 0, 1);
            throw new AssertionError("cancelled preview completed");
        } catch (InterruptedIOException expectedStop) {}
        check(java.util.Arrays.equals(before, folder.list()), "preview wrote to the cache");
    }

    static void run(Context app) throws Exception {
        File directory = new File(app.getFilesDir(), "Upscaled");
        check(directory.isDirectory() || directory.mkdirs(), "create private cache");
        File abandoned = File.createTempFile(".render-", ".part", directory);
        File unrelated = File.createTempFile(".render-unrelated-", ".part", directory);
        try {
            preview(app);
            check(abandoned.exists() && unrelated.exists(), "frame comparison changed the cache");
            clip(app, "scale");
            check(!abandoned.exists() && unrelated.exists(), "recover only prior temporary exports");
        } finally {
            Files.deleteIfExists(abandoned.toPath());
            Files.deleteIfExists(unrelated.toPath());
        }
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
        for (File f : work) check(!f.getName().matches("\\.render--?[0-9]+\\.part"), "unfinished file");
        try {
            ScaleJob.file(app, "upscaled:../wrong");
            throw new AssertionError("private path escaped");
        } catch (IOException expected) {}
    }
}
