package io.github.kodkalcor.wallpaperdesk;

import android.app.Activity;
import android.content.res.AssetFileDescriptor;
import android.graphics.PixelFormat;
import android.media.Image;
import android.media.ImageReader;
import android.media.MediaPlayer;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Message;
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
    private Show themed, quick, retained, dissolve, synced;
    private long anchor, overlapBegan, lastBlendFrame, longestBlendGap, revealed;
    private int[] before, middle;
    private int secondPhoto;
    private int fraction, intermediate, a = -1, b, directions;
    private boolean held, advanced;
    private Handler worker;
    private ImageReader sink;
    private int frames, first, phase, pausedAt;
    private long restored;
    private boolean done, changed;
    private boolean clock, longRun, loops, delayedReply;
    private boolean delayedBlend, stallDecoder, delayedDraw, endReveal;
    private int drawPhase;
    private MediaPlayer lagging;
    private int positionChecks;
    private long deliveryMs;
    private final int[] levels = new int[20];
    private final int[] frameTimes = {-1, -1};
    private long againAt;
    private Runnable afterSample;
    private TextView status;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        status = new TextView(this);
        status.setText("WallpaperDesk · testing…");
        setContentView(status);
        thread = new HandlerThread("WallpaperDesk test player");
        thread.start();
        worker = new Handler(thread.getLooper()) {
            @Override public void dispatchMessage(Message message) {
                if (delayedReply && !delayedBlend && phase == 14 && afterSample != null &&
                        message.getCallback() != null) {
                    // Delay one already scheduled mix before it runs. The
                    // incoming texture notifications queue behind this call.
                    delayedBlend = true;
                    Log.i(TAG, "Delay active transition by 380 ms");
                    if (stallDecoder) {
                        if (lagging == null) { finishTest(false, "second decoder not captured"); return; }
                        Log.i(TAG, "Hold one video during the delayed callback");
                        lagging.pause();
                    }
                    SystemClock.sleep(380);
                    if (stallDecoder) { lagging.start(); lagging = null; }
                }
                super.dispatchMessage(message);
            }
        };
        boolean scale = getIntent().getBooleanExtra("scale", false);
        worker.post(() -> {
            try {
                if (scale) {
                    ScaleTest.run(this);
                    finishTest(true, "scale · 48 frames per file");
                } else exercise();
            } catch (Exception | AssertionError e) {
                Log.e(TAG, "Test exception", e);
                finishTest(false, e.toString());
            }
        });
    }

    private static void check(boolean ok, String info) {
        if (!ok) throw new AssertionError(info);
    }

    // The movie loops every second, but the overlap and both gains last four.
    private static void shortLoop() {
        long deck = Native.allocate();
        check(deck != 0, "test deck");
        try {
            check(Native.add(deck, 0, 0, 0) && Native.add(deck, 10, 1, 0), "loop steps");
            check(Native.start(deck, 0, 1, 0, 0) == 0, "loop start");
            Native.length(deck, 0, 10000);
            Native.length(deck, 1, 1000);
            Native.ready(deck, true, 10000, 0, 0);
            Native.tick(deck, 700, 700, false, 4000);
            Native.hidden(deck, 700, true);
            int[] first = Native.follow(deck, 8350, 8350, 4000, false);
            check(first != null && first[0] == 0 && first[1] == 8350 &&
                    first[2] == 1 && first[3] == 350, "third loop position");
            Native.stage(deck, true, 1000, 8350, false);
            int[] next = Native.follow(deck, 9000, 9000, 4000, false);
            check(next != null && next[1] == 9000 && next[3] == 0 &&
                    next[4] == 49152 && Native.weight(deck, 9000) == next[4], "gain across loop");
            int[] after = Native.follow(deck, 10020, 10020, 4000, false);
            check(after != null && after[0] == 1 && after[1] == 20 && after[2] < 0, "loop commit");
        } finally {
            Native.dispose(deck);
        }
        check(LiveSession.loopPosition(-1, 1000) == 0 &&
                LiveSession.loopPosition(1014, 0) == 1014 &&
                LiveSession.loopPosition(999, 1000) == 999 &&
                LiveSession.loopPosition(1000, 1000) == 0 &&
                LiveSession.loopPosition(1014, 1000) == 14 &&
                LiveSession.loopPosition(7014, 1000) == 14, "media service loop offset");
        Log.i(TAG, "Short movie position and four-second overlap OK");
    }

    private void exercise() throws Exception {
        shortLoop();
        String tag = ReleaseClient.RELEASES + "latest/download/WallpaperDesk.files";
        String assets = "https://release-assets.githubusercontent.com/github-production-release-asset/";
        check(ReleaseClient.allowed(tag) &&
                ReleaseClient.allowed(assets + "1516835790/test?name=a%20b"), "release endpoints");
        for (String invalid : new String[]{null, tag.replace("https:", "http:"),
                tag.replace("github.com", "github.com.example"), tag.replace("github.com", "github.com@other.example"),
                tag.replace("KodKalcor", "other"), tag + "#fragment", tag + "\r\n", tag + "/..",
                ReleaseClient.RELEASES + "%2e%2e/test", assets + "1516835791/wrong"})
            check(!ReleaseClient.allowed(invalid), "unexpected redirect " + invalid);
        check(Native.catalog(null, "0.5.0") == null && Native.catalog(new byte[8200], "0.5.0") == null &&
                Native.catalog("version 8.0.0\n".getBytes(StandardCharsets.UTF_8), "0.5.0") == null,
                "unsigned or oversized release");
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
        legacy.remove("syncHidden");
        check(tour.syncHidden && Show.load(this, legacy.toString()).syncHidden, "default hidden clock");
        check(tour.fadeMs == 5000, "default overlap");
        legacy.remove("fadeMs");
        check(Show.load(this, legacy.toString()).fadeMs == 5000, "legacy overlap");
        legacy.put("fadeMs", 2000000);
        check(Show.load(this, legacy.toString()).fadeMs == 5000, "invalid overlap");
        legacy.remove("unloadSeconds");
        check(Show.load(this, legacy.toString()).unloadSeconds == 30, "legacy settings");
        legacy.put("unloadSeconds", -1);
        check(Show.load(this, legacy.toString()).unloadSeconds == 30, "invalid delay");
        dissolve = new Show();
        for (int i : new int[]{0, 2, 1, 3}) {
            Show.Step step = new Show.Step(tour.steps.get(i));
            step.seconds = 10;
            dissolve.steps.add(step);
        }
        dissolve.validate();
        synced = new Show();
        loops = getIntent().getBooleanExtra("loops", false);
        synced.fadeMs = loops ? 4000 : 2000;
        synced.unloadSeconds = 2;
        clock = getIntent().getBooleanExtra("clock", false);
        for (int i : new int[]{1, 3}) {
            boolean shortMovie = loops && !synced.steps.isEmpty();
            String name = shortMovie ? "loop1.mp4" : "clock" + synced.steps.size() + ".mp4";
            Show.Step step = clock ? new Show.Step("", name, true)
                    : new Show.Step(tour.steps.get(i));
            step.seconds = shortMovie ? 10 : 0;
            check(Math.abs(step.measure(this) - (shortMovie ? 1000 : 10000)) < 120, "movie duration");
            synced.steps.add(step);
        }
        synced.validate();
        Show demo = new Show();
        demo.gestures = true;
        demo.syncHidden = false;
        demo.fadeMs = 0; // verify the instant-switch option before the overlap tests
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
        check(!quick.syncHidden && Show.load(this, quick.serialize()).unloadSeconds == 1 &&
                Show.load(this, retained.serialize()).unloadSeconds == 0 &&
                quick.samePlaylist(retained) && !demo.samePlaylist(tour), "memory settings");
        themed = new Show();
        themed.mode = Show.THEME;
        themed.fadeMs = 0;
        themed.steps.add(tour.steps.get(0));
        themed.steps.add(tour.steps.get(2));
        // The visible theme must outlast the nominal photo duration.
        themed.validate();
        Log.i(TAG, "Settings, filenames, playlists and APK assets passed");
        sink = ImageReader.newInstance(320, 180, PixelFormat.RGBA_8888, 3);
        sink.setOnImageAvailableListener(this::frame, worker);
        engine = new LiveSession(getApplicationContext(), worker, true, this::readPosition, this::afterDraw);
        longRun = getIntent().getBooleanExtra("sync", false);
        delayedReply = getIntent().getBooleanExtra("delayedReply", false);
        delayedDraw = getIntent().getBooleanExtra("delayedDraw", false);
        stallDecoder = getIntent().getBooleanExtra("stallDecoder", false);
        endReveal = getIntent().getBooleanExtra("endReveal", false);
        if (endReveal) {
            check(loops && clock && longRun && !delayedReply && !delayedDraw, "end reveal options");
            testFaintMarkers();
        }
        if (longRun) phase = 12;
        if (getIntent().getBooleanExtra("photoReturn", false)) {
            phase = 18;
            delayedDraw = true;
            Show photos = new Show();
            photos.fadeMs = 2000;
            photos.unloadSeconds = 1;
            for (int i = 0; i < 2; i++) {
                Show.Step step = new Show.Step(dissolve.steps.get(i));
                step.seconds = 6;
                photos.steps.add(step);
            }
            photos.validate();
            engine.configure(photos);
        } else engine.configure(phase == 12 ? synced : demo);
        engine.attach(sink.getSurface(), 320, 180);
        engine.visible(true);
        worker.postDelayed(() -> finishTest(false, "timeout at phase " + phase), 90000);
    }

    private int stallAt() {
        if (endReveal) return phase == 14 || phase == 15 ? 2 : 0;
        if (!delayedReply) return 0;
        if (phase == 13) return 1;
        return phase == 14 || phase == 16 ? 2 : 0;
    }

    private void afterDraw() {
        if (phase == 31 && drawPhase != phase) {
            drawPhase = phase;
            Log.i(TAG, "Delay cold draw after manual hold by 1000 ms");
            SystemClock.sleep(1000);
            return;
        }
        if (!delayedDraw || drawPhase == phase ||
                (phase != 13 && phase != 14 && phase != 16 && phase != 19 && phase != 21 && phase != 22)) return;
        drawPhase = phase;
        int delay = phase == 22 ? 5100 : phase == 16 || phase == 21 ? 500 : 380;
        Log.i(TAG, "Phase " + phase + " delay draw by " + delay + " ms");
        SystemClock.sleep(delay);
    }

    private int readPosition(MediaPlayer player) {
        int position = player.getCurrentPosition();
        // Simulate a delayed reply from the media service after it
        // sampled the last layer. The real decoders keep running.
        int at = stallAt();
        if (!done && at > 0 && ++positionChecks == at) {
            if ((phase == 13 || phase == 14) && stallDecoder) lagging = player;
            int delay = phase == 16 ? 500 : 380;
            // Return just before the end of one dissolve, then just after
            // the end of the same dissolve one complete cycle later.
            if (endReveal) delay = Math.max(0, (phase == 14 ? 9720 : 22060) - elapsed());
            Log.i(TAG, "Phase " + phase + " delay position reply " + at + " by " + delay + " ms");
            SystemClock.sleep(delay);
        }
        return position;
    }

    private void frame(ImageReader reader) {
        if (done) return;
        int hash = 1;
        int[] pixels = phase == 10 || (phase >= 18 && phase <= 20) ? new int[260 * 3] : null;
        try (Image image = reader.acquireLatestImage()) {
            if (image == null) return;
            Image.Plane plane = image.getPlanes()[0];
            ByteBuffer data = plane.getBuffer();
            if (clock && phase >= 12) {
                // Diagnostic only. EGL normally timestamps a queued buffer
                // on CLOCK_MONOTONIC. Do not rely on that time base for the
                // pass/fail decision or subtract a delayed callback.
                long timestamp = image.getTimestamp(), age = System.nanoTime() - timestamp;
                deliveryMs = timestamp > 0 && age >= 0 && age < 90000000000L ? age / 1000000 : -1;
                for (int row = 0; row < 2; ++row)
                    frameTimes[row] = readClock(data, plane.getRowStride(), plane.getPixelStride(), row);
            }
            int n = 0;
            for (int y = 8; y < 180; y += 14)
                for (int x = 8; x < 320; x += 16) {
                    int base = y * plane.getRowStride() + x * plane.getPixelStride();
                    hash = hash * 31 + data.getInt(base);
                    if (pixels != null) for (int c = 0; c < 3; c++) pixels[n++] = data.get(base + c) & 255;
                }
        }
        ++frames;
        if (phase >= 18 && phase <= 22) {
            photoReturn(hash, pixels);
            return;
        }
        if (clock && phase >= 13 && phase <= 17) {
            if (afterSample != null) {
                if (LiveSession.now() < againAt || !checkPixels(true)) return;
                Runnable follow = afterSample;
                afterSample = null;
                follow.run();
                return;
            }
            if (!checkPixels(false)) return;
        }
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
            if (drawPhase != phase) { finishTest(false, "missing cold draw"); return; }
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
            if (engine.selected() != 3) return; // the outgoing movie stays live during decoding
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
            if (hash != first) { finishTest(false, "light item not restored"); return; }
            Log.i(TAG, "Light, hidden, dark and light again");
            phase = 10;
            engine.configure(dissolve);
        } else if (phase == 10) {
            int alpha = engine.opacity();
            long now = LiveSession.now();
            if (lastBlendFrame != 0) longestBlendGap = Math.max(longestBlendGap, now - lastBlendFrame);
            if (engine.selected() == 0) {
                if (before == null) {
                    before = pixels;
                    restored = now;
                }
                if (alpha > 0) {
                    if (intermediate == 0) overlapBegan = now - restored;
                    lastBlendFrame = now;
                    intermediate++;
                }
                if (middle == null && alpha > 30000 && alpha < 36000) {
                    middle = pixels;
                    fraction = alpha;
                }
            } else {
                long elapsed = now - restored;
                Log.i(TAG, "Photo timing: first overlap " + overlapBegan + " ms, longest gap "
                        + longestBlendGap + " ms, midpoint " + fraction + "/65536, total " + elapsed + " ms");
                if (middle == null || intermediate < 25 || elapsed < 9400 || elapsed > 12000) {
                    finishTest(false, "missing overlap, frames " + intermediate + ", elapsed " + elapsed); return;
                }
                int errors = 0, changes = 0;
                for (int i = 0; i < pixels.length; ++i) {
                    int expected = before[i] + ((pixels[i] - before[i]) * fraction + 32768) / 65536;
                    if (Math.abs(middle[i] - expected) > 4) errors++;
                    if (Math.abs(before[i] - pixels[i]) > 25) changes++;
                }
                if (errors > 20 || changes < 120) {
                    finishTest(false, "blend errors " + errors + " changed channels " + changes); return;
                }
                Log.i(TAG, "Photo dissolve " + intermediate + " frames, " + elapsed + " ms, RGB errors " + errors);
                phase = 11;
            }
        } else if (phase == 11) {
            int current = engine.selected(), alpha = engine.opacity();
            if (current == 0) {
                if (directions != 14 || !held || !advanced) {
                    finishTest(false, "overlap mask " + directions + ", live " + advanced + ", held " + held);
                    return;
                }
                Log.i(TAG, "All four overlap directions passed");
                phase = 12;
                engine.configure(synced);
                return;
            }
            if (alpha < 3000 || alpha > 63000) return;
            directions |= 1 << current;
            if (current != 2) return;
            int out = engine.position(), in = engine.incomingPosition();
            if (a < 0) { a = out; b = in; }
            if (out > a + 450 && in > b + 450) advanced = true;
            if (advanced && !held && alpha > 24000 && alpha < 52000) {
                held = true;
                engine.manualPause();
                int frozen = frames;
                worker.postDelayed(() -> {
                    if (done) return;
                    if (frames > frozen + 1 || engine.opacity() != alpha ||
                            Math.abs(engine.position() - out) > 300 || Math.abs(engine.incomingPosition() - in) > 300) {
                        finishTest(false, "dual pause drift"); return;
                    }
                    Log.i(TAG, "Two live movies at " + out + " / " + in + " ms, held at " + alpha);
                    engine.visible(true);
                }, 1100);
            }
        } else if (phase == 12) {
            // One clock for the whole run, including every decoder restart.
            if (anchor == 0) anchor = LiveSession.now();
            if (elapsed() >= 700) skipHidden(13, loops ? 1540 : 2300, true);
        } else if (phase >= 13 && phase <= 17) {
            if (!checkTimeline()) return;
            if (phase == 13) verifyRunning(() -> skipHidden(14, loops ? 8350 : 8200, false));
            else if (endReveal && phase == 14) verifyRunning(() -> skipHidden(15, 20350, false));
            else if (endReveal && phase == 15)
                verifyRunning(() -> finishTest(true, "faint frame and expired transition"));
            else if (phase == 14) verifyRunning(() -> skipHidden(15, loops ? 14320 : 13400, false));
            // In the delayed case cross the end of the dissolve while
            // waiting for the second reply, including a one-second loop.
            else if (phase == 15) verifyRunning(() -> skipHidden(16, delayedReply || delayedDraw
                    ? (loops ? 21700 : 17700) : (loops ? 20400 : 17980), false));
            // Remain covered for more than a full cycle and return halfway
            // through a new dissolve, with no reset of the time origin.
            else if (phase == 16 && longRun && !loops) verifyRunning(() -> skipHidden(17, 41000, false));
            else verifyRunning(() -> finishTest(true, "visible timeline, step " + engine.selected()
                    + " at " + engine.position() + " ms, weight " + engine.opacity()));
        }
    }

    // Measure the mix in the actual queued buffer, independently of the
    // opacity reported by the deck. A and B are six seconds each, with
    // two seconds of overlap starting at seconds four and eight.
    private void photoReturn(int hash, int[] pixels) {
        if (phase == 18) {
            anchor = LiveSession.now();
            first = hash;
            before = pixels;
            skipHidden(19, 4350, false);
        } else if (phase == 19) {
            fraction = elapsed() - 4000;
            if (drawPhase != 19 || fraction < 380 || fraction >= 1900 || engine.selected() != 0) {
                finishTest(false, "missed photo overlap at " + elapsed());
                return;
            }
            middle = pixels;
            phase = 20;
        } else if (phase == 20) {
            if (engine.selected() != 1) return;
            long projection = 0, contrast = 0;
            for (int i = 0; i < pixels.length; ++i) {
                int delta = pixels[i] - before[i];
                projection += delta * (middle[i] - before[i]);
                contrast += delta * delta;
            }
            long measured = contrast == 0 ? -1 : (projection * 2000 + contrast / 2) / contrast;
            Log.i(TAG, "Photo mix at " + fraction + " ms, RGB " + measured + " ms");
            if (Math.abs(measured - fraction) > 140) {
                finishTest(false, "stale photo opacity");
                return;
            }
            secondPhoto = hash;
            skipHidden(21, 9700, false);
        } else {
            // On the second reveal a five-second stall skips the end
            // of B -> A and the whole following A -> B transition.
            int time = elapsed(), start = phase == 21 ? 10000 : 22000;
            int want = phase == 21 ? 0 : 1;
            if (drawPhase != phase || time < start || time >= start + 2000) {
                finishTest(false, "missed photo window " + start + " at " + time);
                return;
            }
            if (engine.selected() != want || engine.opacity() >= 0 || hash != (want == 0 ? first : secondPhoto)) {
                finishTest(false, "wrong still " + engine.selected() + " at " + time);
                return;
            }
            Log.i(TAG, "Photo " + want + " matched pixels at " + time + " ms");
            if (phase == 21) skipHidden(22, 17700, false);
            else finishTest(true, "both photo boundaries");
        }
    }

    private int distance(int row, int actual, int expected) {
        if (actual < 0) return Integer.MAX_VALUE;
        if (!loops || row == 0) return Math.abs(actual - expected);
        if (actual > 1000) return Integer.MAX_VALUE;
        int diff = Math.abs(actual - expected % 1000);
        return Math.min(diff, 1000 - diff);
    }

    private boolean checkTimeline() {
        int position = engine.position(), incoming = engine.incomingPosition(), opacity = engine.opacity();
        int span = synced.fadeMs, stride = 10000 - span;
        int time = elapsed(), played = time % stride, latest = (time / stride) % 2;
        boolean blending = time >= stride && played < span;
        int selected = blending ? 1 - latest : latest;
        int expected = blending ? stride + played : played;
        if (loops && selected == 1) expected %= 1000;
        logResume(expected, position);
        // A looping MediaPlayer may already report 0 for the next pass.
        // Accept this only if the outgoing pixels still prove that the
        // correct final frame was presented.
        boolean wrapped = clock && finalPixels(expected, position, frameTimes[selected]);
        boolean good = engine.selected() == selected && (wrapped ||
                distance(selected, position, expected) <= (phase == 13 || phase == 15 ? 300 : 350));
        if (blending) {
            good &= distance(latest, incoming, played) <= 350 &&
                    opacity >= 0 && Math.abs(opacity - played * 65536 / span) <= 5000;
            if (good) Log.i(TAG, "Rebuilt two layers " + position + " / " + incoming + " ms at " + opacity);
        } else {
            good &= opacity < 0;
            if (good && phase == 13) Log.i(TAG, "Synchronized resident video " + position + " ms");
        }
        if (!good) finishTest(false, "at " + time + " ms expected step " + selected + ", got "
                + engine.selected() + " at " + position + " / " + incoming + " ms, weight " + opacity);
        return good;
    }

    private void verifyRunning(Runnable next) {
        if (!clock) { next.run(); return; }
        againAt = LiveSession.now() + 180;
        if (endReveal && phase == 14) againAt = Math.max(againAt, anchor + 10250);
        afterSample = next;
        if (phase == 13 && stallDecoder) {
            if (lagging == null) { finishTest(false, "single decoder not captured"); return; }
            // Drop media time immediately after a correct first swap.
            // The engine itself receives no pause or visibility event.
            Log.i(TAG, "Hold single video after reveal for 520 ms");
            lagging.pause();
            SystemClock.sleep(520);
            lagging.start();
            lagging = null;
        }
    }

    private int elapsed() { return (int)(LiveSession.now() - anchor); }

    private static boolean finalPixels(int expected, int position, int stamp) {
        return expected >= 9650 && position >= 0 && position + 10000L - expected <= 350 &&
                Math.abs(stamp - expected) <= 320;
    }

    // At 4% opacity even a white marker only reaches 10/255. For a dim
    // row, demand five matching readings of each cell, all within one
    // level of a black or white reference. Never infer a missing frame
    // number from the service clock, the other movie or the expected time.
    private int readClock(ByteBuffer data, int stride, int pixel, int row) {
        int base = 10 * row;
        int center = (45 + row * 90) * stride + 16 * pixel;
        for (int i = 0; i < 10; ++i)
            levels[base + i] = data.get(center + i * 32 * pixel) & 255;
        int black = levels[base], white = levels[base + 9];
        if (white - black < 4) return -1;
        int midpoint = (white + black) / 2;
        int frame = 0;
        for (int i = 0; i < 10; ++i) {
            int level = levels[base + i];
            boolean set = level > midpoint;
            if (i > 0 && i < 9 && set) frame |= 1 << (i - 1);
            if (white - black >= 20) continue;
            int want = set ? white : black;
            if (Math.abs(level - want) > 1) return -1;
            for (int probe = 0; probe < 4; ++probe) {
                int x = i * 32 + ((probe & 1) == 0 ? -6 : 6);
                int y = probe < 2 ? -6 : 6;
                if (Math.abs((data.get(center + y * stride + x * pixel) & 255) - want) > 1) return -1;
            }
        }
        return frame * 40;
    }

    private void testFaintMarkers() {
        byte[] image = new byte[320 * 90];
        ByteBuffer data = ByteBuffer.wrap(image);
        int frame = 245;
        for (int y = 0; y < 90; ++y) {
            for (int bit = 0; bit < 9; ++bit)
                if (bit == 8 || (frame & (1 << bit)) != 0) {
                    int start = y * 320 + (bit + 1) * 32;
                    Arrays.fill(image, start, start + 32, (byte)9);
                }
        }
        check(finalPixels(9856, 7, readClock(data, 320, 1, 0)), "faint final frame");
        image[(45 - 6) * 320 + (48 + 6)] = 0;
        check(readClock(data, 320, 1, 0) < 0, "conflicting faint pixel");
        Arrays.fill(image, (byte)0);
        check(readClock(data, 320, 1, 0) < 0, "absent faint row");
        for (int y = 0; y < 90; ++y) Arrays.fill(image, y * 320 + 288, (y + 1) * 320, (byte)9);
        int first = readClock(data, 320, 1, 0);
        check(first == 0 && !finalPixels(9856, 7, first), "visible early loop");
    }

    private boolean checkPixels(boolean later) {
        if (later && phase == 14 && delayedReply && !delayedBlend) {
            finishTest(false, "transition callback was not delayed");
            return false;
        }
        if (positionChecks < stallAt()) {
            finishTest(false, "missing delayed position reply at phase " + phase);
            return false;
        }
        int now = elapsed(), top = frameTimes[0], bottom = frameTimes[1];
        int span = synced.fadeMs, stride = 10000 - span, cycle = 2 * stride;
        int first = now % cycle, second = (now + stride) % cycle;
        Log.i(TAG, (later ? "Later" : "Visible") + " frame at " + now + " ms: " + top + " / " + bottom +
                " ms, white levels " + levels[9] + " / " + levels[19] + ", delivery " + deliveryMs + " ms");
        if (endReveal && phase == 14 && !later) {
            if (now < 9700 || now >= 10000 || levels[9] >= 20 || distance(0, top, now) > 320) {
                finishTest(false, "missed faint outgoing frame at " + now);
                return false;
            }
        } else if (endReveal && phase >= 14) {
            int start = phase == 14 ? 10000 : 22000;
            if (now < start || now >= start + 1000 || top >= 0 || levels[9] > 1 ||
                    engine.selected() != 1 || engine.opacity() >= 0) {
                finishTest(false, "outgoing movie after deadline at " + now);
                return false;
            }
        }
        // The scheduled delay crosses the end of one dissolve. If cold
        // startup also crossed 24 s, another dissolve is due. Validate
        // that pair and its actual opacity below, using the same clock.
        if ((delayedReply || delayedDraw) && phase == 16 && now < 24000 &&
                (engine.opacity() >= 0 || (loops ? top : bottom) >= 0)) {
            finishTest(false, "expired layer survived a slow reveal");
            return false;
        }
        boolean firstDue = (first < 9700 || (first < 10000 && top >= 0)) && (now < stride || first > 300);
        boolean secondDue = now > stride + 300 && second > 300 &&
                (second < 9700 || (second < 10000 && bottom >= 0));
        int mix = now < stride ? 0 : first < stride ? Math.max(0, span - first) : Math.min(span, first - stride);
        int alpha = (mix * 255 + span / 2) / span;
        if (Math.abs(levels[9] - (255 - alpha)) > 30 || Math.abs(levels[19] - alpha) > 30 ||
                Math.abs(levels[9] + levels[19] - 255) > 10) {
            finishTest(false, "wrong visible opacity " + levels[9] + " / " + levels[19] + " at " + now);
            return false;
        }
        if ((firstDue && distance(0, top, first) > 320) ||
                (secondDue && distance(1, bottom, second) > 320) ||
                (first > 10200 && first < cycle - 200 && top >= 0) ||
                ((now < stride - 200 || (second > 10200 && second < cycle - 200)) && bottom >= 0)) {
            finishTest(false, "stale or missing frame " + top + " / " + bottom + " at " + now);
            return false;
        }
        return true;
    }

    private void logResume(int planned, int actual) {
        Log.i(TAG, "Resume phase " + phase + ", planned " + planned + " ms, got " + actual
                + " ms, error " + (actual - planned) + " ms, setup " + (LiveSession.now() - revealed) + " ms");
    }

    private void skipHidden(int target, long point, boolean resident) {
        engine.visible(false);
        phase = -target;
        int frozen = frames;
        worker.postDelayed(() -> {
            if (done) return;
            if (frames > frozen + 1 || engine.resident() != resident) {
                finishTest(false, "before " + target + " extra frames=" + (frames - frozen) +
                        " resident=" + engine.resident() + " expected=" + resident); return;
            }
            positionChecks = 0;
            phase = target;
            revealed = LiveSession.now();
            Log.i(TAG, "Show phase " + target + ", scheduler delay " + (revealed - anchor - point) + " ms");
            engine.visible(true);
            // Hold only the test player's handler after the two asynchronous
            // opens. The first decoded textures must account for this delay.
            if (longRun && target == 17) SystemClock.sleep(350);
        }, Math.max(1, anchor + point - LiveSession.now()));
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
        String result = (ok ? "PASS " : "FAIL ") + detail + (frames > 0 ? " (" + frames + " frames)" : "");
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
