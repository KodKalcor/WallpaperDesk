package io.github.kodkalcor.wallpaperdesk;

import android.app.Activity;
import android.content.res.AssetFileDescriptor;
import android.graphics.PixelFormat;
import android.media.Image;
import android.media.ImageReader;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import android.util.Log;
import android.widget.TextView;

import java.io.ByteArrayInputStream;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

// Separate package with no wallpaper service and no access to production preferences.
public final class SessionTest extends Activity {
    private static final String TAG = "WdSessionTest";
    private HandlerThread thread;
    private LiveSession engine;
    private Show themed, quick, retained;
    private Handler worker;
    private ImageReader sink;
    private int frames, first, phase, pausedAt;
    private long restored;
    private boolean done, changed;
    private TextView status;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        status = new TextView(this);
        status.setText("WallpaperDesk · testing…");
        setContentView(status);
        thread = new HandlerThread("WallpaperDesk test player");
        thread.start();
        worker = new Handler(thread.getLooper());
        worker.post(() -> {
            try { exercise(); }
            catch (Exception | AssertionError e) { finishTest(false, e.toString()); }
        });
    }

    private static void check(boolean ok, String info) {
        if (!ok) throw new AssertionError(info);
    }

    private void exercise() throws Exception {
        Show tour = new Show();
        tour.example(this, "Tour");
        Show daily = new Show();
        daily.example(this, "Day");
        check(daily.mode == 3 && daily.steps.size() == 6, "daily list");
        byte[] file = tour.export();
        Show clone = new Show();
        clone.read(this, new ByteArrayInputStream(file), false);
        check(Arrays.equals(file, clone.export()) && clone.steps.size() == 6, "UTF-8 round trip");
        check(Arrays.equals(file, Show.load(this, tour.serialize()).export()), "settings");
        for (int mode : new int[]{Show.THEME, Show.SIGN_IN}) {
            clone.mode = mode;
            byte[] special = clone.export();
            Show incoming = new Show();
            incoming.read(this, new ByteArrayInputStream(special), false);
            check(incoming.mode == mode && Arrays.equals(incoming.export(), special), "trigger round trip");
            check(Show.load(this, incoming.serialize()).mode == mode, "trigger settings");
        }
        byte[] emoji = "WallpaperDesk/1\tloop\n0\t00:00\tcover\t🌄.png\n".getBytes(StandardCharsets.UTF_8);
        check(new String(Native.parse(emoji)[1], StandardCharsets.UTF_8).endsWith("🌄.png"), "UTF-8 JNI");
        for (Show.Step s : tour.steps) {
            try (AssetFileDescriptor fd = s.descriptor(this)) {
                check(fd.getLength() > 0, "seekable asset");
            }
        }
        check(tour.volume == 0 && !tour.gestures && tour.rate == 2 && tour.unloadSeconds == 30, "safe defaults");
        org.json.JSONObject legacy = new org.json.JSONObject(tour.serialize());
        legacy.remove("unloadSeconds");
        check(Show.load(this, legacy.toString()).unloadSeconds == 30, "legacy settings");
        legacy.put("unloadSeconds", -1);
        check(Show.load(this, legacy.toString()).unloadSeconds == 30, "invalid delay");
        Show demo = new Show();
        demo.gestures = true;
        tour.steps.get(0).seconds = 2;
        tour.steps.get(1).seconds = 60;
        tour.steps.get(2).seconds = 60;
        demo.steps.add(tour.steps.get(0));
        demo.steps.add(tour.steps.get(1));
        demo.steps.add(new Show.Step("", "missing.png", false));
        demo.steps.add(tour.steps.get(2));
        demo.validate();
        quick = Show.load(this, demo.serialize());
        quick.unloadSeconds = 1;
        quick.rate = 1;
        retained = Show.load(this, demo.serialize());
        retained.unloadSeconds = 0;
        check(Show.load(this, quick.serialize()).unloadSeconds == 1 &&
                Show.load(this, retained.serialize()).unloadSeconds == 0 &&
                quick.samePlaylist(retained) && !demo.samePlaylist(tour), "memory settings");
        themed = new Show();
        themed.mode = Show.THEME;
        themed.steps.add(tour.steps.get(0));
        themed.steps.add(tour.steps.get(2));
        // The visible theme must outlast the nominal photo duration.
        themed.validate();
        Log.i(TAG, "Settings, filenames, playlists and APK assets passed");
        sink = ImageReader.newInstance(320, 180, PixelFormat.RGBA_8888, 3);
        sink.setOnImageAvailableListener(this::frame, worker);
        engine = new LiveSession(getApplicationContext(), worker, true);
        engine.configure(demo);
        engine.attach(sink.getSurface(), 320, 180);
        engine.visible(true);
        worker.postDelayed(() -> finishTest(false, "timeout at phase " + phase), 55000);
    }

    private void frame(ImageReader reader) {
        if (done) return;
        int hash = 1;
        try (Image image = reader.acquireLatestImage()) {
            if (image == null) return;
            Image.Plane plane = image.getPlanes()[0];
            ByteBuffer data = plane.getBuffer();
            for (int y = 8; y < 180; y += 14)
                for (int x = 8; x < 320; x += 16)
                    hash = hash * 31 + data.getInt(y * plane.getRowStride() + x * plane.getPixelStride());
        }
        ++frames;
        if (phase == 0) {
            first = hash;
            phase = 1;
            engine.visible(false);
            worker.postDelayed(() -> {
                if (done) return;
                if (frames != 1) { finishTest(false, "hidden photo rerendered"); return; }
                phase = 2;
                restored = SystemClock.elapsedRealtime();
                engine.visible(true);
                Log.i(TAG, "Static photo rendered once and held during pause");
            }, 2700);
        } else if (phase == 1) {
            finishTest(false, "rendered when hidden");
        } else if (phase == 2) {
            if (SystemClock.elapsedRealtime() - restored < 1000) {
                finishTest(false, "timer did not freeze");
                return;
            }
            if (hash == first) { finishTest(false, "identical movie and photo"); return; }
            first = hash;
            phase = 3;
        } else if (phase == 3) {
            if (hash != first) changed = true;
            if (frames >= 5 && changed && engine.position() >= 1600) {
                Log.i(TAG, "Timer resumed and video frames differ");
                phase = 30;
                engine.manualPause();
                pausedAt = engine.position();
                engine.configure(quick);
                worker.postDelayed(this::hidden, 1450);
            }
        } else if (phase == 31) {
            int position = engine.position();
            if (Math.abs(position - pausedAt) > 700) {
                finishTest(false, "position mismatch " + pausedAt + " -> " + position);
                return;
            }
            Log.i(TAG, "Restored video " + pausedAt + " -> " + position + " ms");
            engine.configure(retained);
            if (Math.abs(engine.position() - position) > 500) {
                finishTest(false, "settings restarted video");
                return;
            }
            engine.manualPause();
            pausedAt = engine.position();
            phase = 32;
            worker.postDelayed(() -> {
                if (done) return;
                engine.visible(false);
                engine.detach();
                phase = 33;
                engine.manualPause();
                engine.attach(sink.getSurface(), 320, 180);
            }, 200);
        } else if (phase == 33) {
            int position = engine.position();
            if (Math.abs(position - pausedAt) > 700) {
                finishTest(false, "paused seek " + pausedAt + " -> " + position);
                return;
            }
            int frozen = frames;
            phase = 34;
            worker.postDelayed(() -> {
                if (done) return;
                if (frozen != frames || Math.abs(position - engine.position()) > 100) {
                    finishTest(false, "paused playback continued after attach");
                    return;
                }
                Log.i(TAG, "Recreated surface received one paused video frame at " + position + " ms");
                engine.visible(true);
                phase = 4;
                engine.next();
            }, 1400);
        } else if (phase == 4) {
            int currentPhoto = hash;
            phase = 5;
            worker.postDelayed(() -> {
                if (done) return;
                if (phase != 5) { finishTest(false, "unexpected frame after skip"); return; }
                Log.i(TAG, "Invalid document skipped and next photo stable");
                engine.manualPause();
                engine.visible(false);
                engine.detach();
                first = currentPhoto;
                phase = 35;
                engine.attach(sink.getSurface(), 320, 180);
                engine.manualPause();
            }, 1300);
        } else if (phase == 35) {
            if (hash != first) { finishTest(false, "paused photo changed"); return; }
            Log.i(TAG, "Recreated surface restored paused photo");
            phase = 6;
            engine.visible(true);
            engine.appearance(false);
            engine.configure(themed);
        } else if (phase == 5) phase = -1;
        else if (phase == 6) {
            first = hash;
            phase = 7;
            worker.postDelayed(() -> {
                if (done) return;
                if (phase != 7) { finishTest(false, "theme advanced on timer"); return; }
                engine.visible(false);
                engine.appearance(true);
                worker.postDelayed(() -> {
                    if (done) return;
                    if (phase != 7) { finishTest(false, "hidden theme rendered"); return; }
                    phase = 8;
                    engine.visible(true);
                }, 300);
            }, 2500);
        } else if (phase == 7) phase = -1;
        else if (phase == 8) {
            if (hash == first) { finishTest(false, "dark item not selected"); return; }
            phase = 9;
            engine.appearance(false);
        } else if (phase == 9) {
            finishTest(hash == first, "light, hidden, dark and light again");
        }
    }

    private void hidden() {
        if (done) return;
        if (!engine.resident() || Math.abs(engine.position() - pausedAt) > 300) {
            finishTest(false, "manual pause released video");
            return;
        }
        engine.visible(false);
        engine.configure(retained);
        worker.postDelayed(() -> {
            if (done) return;
            if (!engine.resident()) { finishTest(false, "never ignored"); return; }
            engine.configure(quick);
            worker.postDelayed(() -> {
                if (done) return;
                if (engine.resident()) { finishTest(false, "hidden surface retained"); return; }
                Log.i(TAG, "Manual pause and never held, timed release cleared EGL");
                phase = 31;
                engine.visible(true);
            }, 1500);
        }, 1400);
    }

    private void finishTest(boolean ok, String detail) {
        if (done) return;
        done = true;
        String result = (ok ? "PASS " : "FAIL ") + detail + " (" + frames + " frames)";
        Log.i(TAG, result);
        release();
        runOnUiThread(() -> status.setText(result));
    }

    private void release() {
        if (engine != null) { engine.close(); engine = null; }
        if (sink != null) { sink.close(); sink = null; }
        thread.quitSafely();
    }

    @Override public void onDestroy() {
        worker.post(() -> { done = true; release(); });
        super.onDestroy();
    }
}
