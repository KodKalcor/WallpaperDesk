package io.github.kodkalcor.wallpaperdesk;

import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.SurfaceTexture;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.media.MediaPlayer;
import android.os.Handler;
import android.os.PowerManager;
import android.os.SystemClock;
import android.util.Log;
import android.view.Surface;

import java.io.IOException;

import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

// All MediaPlayer, SurfaceTexture and EGL calls run on the engine's looper.
// Still images and missing duration metadata are read on a file worker.
final class LiveSession {
    private static final AudioAttributes MEDIA = new AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build();
    private static final int UNITY = 65536;
    private static LiveSession owner;
    private final Context context;
    private final Handler work;
    private final boolean preview;
    private final AudioManager sound;
    private final PowerManager power;
    private final float[] matrix = new float[16];
    private final Runnable advance = this::resume;
    private final Runnable unload = this::dropSurface;
    private final Runnable dissolve = this::blend;
    private final ThreadPoolExecutor photos = new ThreadPoolExecutor(0, 1, 1, TimeUnit.SECONDS,
            new LinkedBlockingQueue<>());

    private Show show;
    private boolean dark;
    private Runnable unavailable;
    void onUnavailable(Runnable listener) { unavailable = listener; }
    private long deck, graphics, nextFrame;
    private Surface surface;
    private int index = -1, width, height, rate, weight = -1;
    private boolean visible, manual, accepted, shown, closed, granted;
    private boolean following, measuring;
    private int measured, hiddenAt;
    private int[] lengths;
    private Layer front, back;
    private AudioFocusRequest focus;
    private int requestId;

    private final class Layer {
        final int slot, item;
        final Show.Step step;
        final Runnable timeout = () -> failed(this);
        MediaPlayer player;
        SurfaceTexture texture;
        int w, h, offset;
        boolean loading, prepared, playing, seeking, ready, hasSound, rewind;
        volatile int generation;

        Layer(int slot, int item) {
            this.slot = slot;
            this.item = item;
            step = show.steps.get(item);
        }

        boolean current() { return this == front || this == back; }

        void arm() {
            work.removeCallbacks(timeout);
            if (!ready && active()) work.postDelayed(timeout, 15000);
        }

        void load() {
            if (loading || ready || !active()) return;
            loading = true;
            arm();
            try {
                if (step.video) movie();
                else {
                    final int id = generation, outW = width, outH = height;
                    photos.execute(() -> {
                        if (generation != id) return;
                        Bitmap decoded = null;
                        try { decoded = Pictures.decode(context, step, outW, outH, false); }
                        catch (IOException | RuntimeException | OutOfMemoryError ignored) {}
                        final Bitmap image = decoded;
                        if (generation != id || !work.post(() -> {
                            try {
                                if (generation != id || !current() || closed) return;
                                if (image != null && Native.photo(graphics, slot, image, step.fit)) available();
                                else failed(this);
                            } finally { if (image != null) image.recycle(); }
                        })) {
                            if (image != null) image.recycle();
                        }
                    });
                }
            } catch (IOException | RuntimeException | OutOfMemoryError problem) { failed(this); }
        }

        void movie() throws IOException {
            int id = Native.texture(graphics, slot);
            if (id == 0) throw new IOException("texture");
            texture = new SurfaceTexture(id);
            texture.setOnFrameAvailableListener(this::frame, work);
            player = new MediaPlayer();
            Surface output = new Surface(texture);
            try { player.setSurface(output); } finally { output.release(); }
            player.setAudioAttributes(MEDIA);
            player.setVolume(0, 0);
            player.setScreenOnWhilePlaying(false);
            try (AssetFileDescriptor fd = step.descriptor(context)) { player.setDataSource(fd); }
            player.setOnErrorListener((p, what, extra) -> {
                if (player == p) failed(this);
                return true;
            });
            player.setOnVideoSizeChangedListener((p, width, height) -> {
                if (player == p && width > 0 && height > 0) { w = width; h = height; }
            });
            player.setOnPreparedListener(p -> {
                if (player != p) return;
                prepared = true;
                try {
                    p.setLooping(true);
                    w = p.getVideoWidth();
                    h = p.getVideoHeight();
                    noteLength(item, duration());
                    for (MediaPlayer.TrackInfo track : p.getTrackInfo())
                        if (track.getTrackType() == MediaPlayer.TrackInfo.MEDIA_TRACK_TYPE_AUDIO) hasSound = true;
                } catch (RuntimeException ignored) {}
                if (active()) play();
            });
            player.setOnSeekCompleteListener(p -> {
                if (player != p || !seeking) return;
                seeking = false;
                offset = 0;
                if (active()) play();
            });
            player.prepareAsync();
        }

        void play() {
            if (!prepared || seeking || playing || !active()) return;
            if (ready && (manual || (this == back && weight < 0))) return;
            try {
                if (offset > 0 || rewind) {
                    rewind = false;
                    seeking = true;
                    try {
                        player.seekTo((long)offset, MediaPlayer.SEEK_CLOSEST);
                        return;
                    } catch (IllegalArgumentException | UnsupportedOperationException unsupported) {
                        seeking = false;
                        offset = 0;
                    }
                }
                player.start();
                playing = true;
            } catch (RuntimeException e) { failed(this); }
        }

        void frame(SurfaceTexture input) {
            if (texture != input || !active() || !playing) return;
            try {
                input.updateTexImage();
                if (w <= 0 || h <= 0) return;
                input.getTransformMatrix(matrix);
                int result = Native.frame(graphics, slot, matrix, w, h, step.fit, rate, input.getTimestamp(), !ready);
                if (result < 0) failed(this);
                else if (result == 1) {
                    if (!ready) available();
                    else if (this == front && shown && weight < 0 && !Native.present(graphics, slot, 0))
                        failed(this);
                }
            } catch (RuntimeException e) { failed(this); }
        }

        void available() {
            work.removeCallbacks(timeout);
            loading = false;
            ready = true;
            // Keep the first decoded frame in its original external texture.
            // Never play the incoming sound or advance its time in preroll.
            if (this == back || !visible || (back != null && !shown)) pause();
            if (this == back) Native.stage(deck, step.video, duration(), now(), !front.step.video);
            if (active()) resume();
        }

        void pause() {
            work.removeCallbacks(timeout);
            if (playing && player != null) {
                try { player.pause(); } catch (IllegalStateException ignored) {}
                playing = false;
            }
        }

        void volume(float value) {
            if (prepared && hasSound) {
                try { player.setVolume(value, value); } catch (IllegalStateException ignored) {}
            }
        }

        int duration() {
            if (prepared) try { return Math.max(0, player.getDuration()); } catch (RuntimeException ignored) {}
            return 0;
        }

        int position() {
            if (prepared && !seeking && !rewind) {
                try { return Math.max(0, player.getCurrentPosition()); }
                catch (RuntimeException ignored) {}
            }
            return offset;
        }

        void release() {
            ++generation;
            work.removeCallbacks(timeout);
            offset = position();
            if (player != null) {
                MediaPlayer old = player;
                player = null;
                old.release();
            }
            if (texture != null) {
                texture.setOnFrameAvailableListener(null);
                texture.release();
                texture = null;
            }
            if (graphics != 0) Native.discard(graphics, slot);
            loading = prepared = seeking = playing = ready = hasSound = rewind = false;
        }
    }

    LiveSession(Context application, Handler handler, boolean inPreview) {
        context = application;
        work = handler;
        preview = inPreview;
        sound = context.getSystemService(AudioManager.class);
        power = context.getSystemService(PowerManager.class);
        dark = nightMode(context);
    }

    static boolean nightMode(Context context) {
        int mode = context.getResources().getConfiguration().uiMode;
        return (mode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;
    }

    static long now() { return SystemClock.elapsedRealtime(); }

    void appearance(boolean darkNow) {
        if (closed || dark == darkNow) return;
        dark = darkNow;
        if (show != null && show.mode == Show.THEME) {
            Native.appearance(deck, dark);
            if (active()) resume();
        }
    }

    void reload() { configure(Show.load(context, null)); }

    boolean gesturesEnabled() { return show != null && show.gestures; }

    private void noteLength(int item, int duration) {
        if (duration > 0) {
            lengths[item] = duration;
            Native.length(deck, item, duration);
        }
    }

    // Older saved lists and built-in examples have no duration field. Read
    // one missing header at a time after the first frame and yield to photos.
    private void measureNext() {
        if (closed || measuring || !visible || !shown || !show.syncHidden) return;
        while (measured < lengths.length) {
            int item = measured++;
            Show.Step step = show.steps.get(item);
            if (!step.video || lengths[item] != 0) continue;
            int[] current = lengths;
            measuring = true;
            photos.execute(() -> {
                int duration = step.measure(context);
                work.post(() -> {
                    if (closed || current != lengths) return;
                    measuring = false;
                    if (lengths[item] == 0) noteLength(item, duration);
                    measureNext();
                });
            });
            return;
        }
    }

    void configure(Show snapshot) {
        if (closed) return;
        if (show != null && index >= 0 && show.samePlaylist(snapshot)) {
            boolean changed = show.unloadSeconds != snapshot.unloadSeconds;
            if (show.fadeMs != snapshot.fadeMs && back != null && weight < 0) cancel();
            show = snapshot;
            if (!visible || surface == null) freeze();
            if (changed && !visible) scheduleUnload();
            if (show.volume == 0) dropAudio();
            if (active()) resume();
            return;
        }
        stopMedia();
        front = back = null;
        Native.dispose(deck);
        show = snapshot;
        deck = show.createDeck();
        following = measuring = false;
        measured = 0;
        lengths = new int[show.steps.size()];
        for (int i = 0; i < lengths.length; ++i) noteLength(i, show.steps.get(i).duration);
        Native.appearance(deck, dark);
        index = Native.start(deck, show.mode, (int)System.nanoTime(), -1, Show.local());
        accepted = false;
        weight = -1;
        resume();
        if (!visible) scheduleUnload();
    }

    void attach(Surface value, int w, int h) {
        if (closed) return;
        if (surface != value || width != w || height != h) detach();
        surface = value;
        width = w;
        height = h;
        resume();
    }

    void detach() {
        freeze();
        dropSurface();
        surface = null;
    }

    void visible(boolean active) { setVisibility(active, false); }

    void manualPause() { setVisibility(false, true); }

    private void freeze() {
        if (deck == 0) return;
        long time = now();
        Native.tick(deck, time, Show.local(), false, show.fadeMs);
        boolean count = accepted && !manual && show.syncHidden;
        if (count && !following) {
            following = true;
            hiddenAt = position();
        }
        Native.hidden(deck, time, count);
    }

    private Layer restore(Layer old, int slot, int target, int offset) {
        if (old != null && old.item == target && old.ready) {
            if (!old.step.video) return old;
            if (old.prepared && !old.seeking) {
                old.pause();
                old.ready = false;
                old.loading = old.rewind = true;
                old.offset = offset;
                return old;
            }
        }
        if (old != null) old.release();
        if (target < 0) return null;
        Layer fresh = new Layer(slot, target);
        fresh.offset = offset;
        return fresh;
    }

    private void followTimeline() {
        if (!following) return;
        following = false;
        int[] target = Native.follow(deck, hiddenAt, now(), Show.local(), show.fadeMs);
        if (target == null) return;
        int slot = front == null ? 0 : front.slot;
        // Keep a resident decoder when returning to the same movie. No
        // intermediate scenes are opened, even after a long absence.
        boolean unchanged = front != null && front.item == target[0] && !front.step.video &&
                back == null && target[2] < 0;
        index = target[0];
        front = restore(front, slot, index, target[1]);
        back = restore(back, 1 - slot, target[2], target[3]);
        weight = target[4];
        if (!unchanged) shown = false;
        nextFrame = 0;
    }

    private void setVisibility(boolean active, boolean hold) {
        if (closed || (visible == active && manual == hold)) return;
        visible = active;
        manual = hold;
        work.removeCallbacks(unload);
        if (visible) {
            resume();
            return;
        }
        work.removeCallbacks(advance);
        work.removeCallbacks(dissolve);
        freeze();
        dropAudio();
        if (front != null) front.pause();
        if (back != null) {
            back.pause();
            if (show.mode == Show.DAILY && !manual) cancel();
        }
        if (manual && !shown) resume();
        else scheduleUnload();
    }

    private void scheduleUnload() {
        work.removeCallbacks(unload);
        if (!visible && !manual && graphics != 0 && show != null && show.unloadSeconds > 0)
            work.postDelayed(unload, 1000L * show.unloadSeconds);
    }

    void next() { if (show != null && show.gestures) move(1); }

    void move(int direction) {
        if (!active() || !shown || show.steps.size() <= 1) return;
        if (back != null) {
            if (weight >= UNITY / 2 && back.ready) {
                if (!Native.present(graphics, front.slot, UNITY)) { failed(back); return; }
                promote();
            } else cancel();
        }
        int target = Native.move(deck, direction, now(), show.fadeMs);
        if (target >= 0) stage(target);
        else schedule();
    }

    private boolean active() {
        // A foreground preview can return paused with a brand new Surface.
        // Permit exactly one silent frame on it, then hold until the user plays.
        return !closed && (visible || (manual && !shown))
                && surface != null && surface.isValid() && index >= 0;
    }

    void resume() {
        work.removeCallbacks(advance);
        if (!active()) return;
        followTimeline();
        rate = power.isPowerSaveMode() ? 15 : Show.RATES[show.rate];
        if (graphics == 0) graphics = Native.surface(surface);
        if (graphics == 0) {
            Log.w("WallpaperDesk", "EGL surface unavailable");
            if (unavailable != null) unavailable.run();
            return;
        }
        if (front == null) front = new Layer(0, index);
        if (!front.ready || (!shown && back != null && !back.ready)) {
            // A recreated surface needs both decoded frames and both seeks
            // before a paused dissolve can resume from its original point.
            for (Layer layer : new Layer[]{front, back}) {
                if (layer == null || !layer.current() || layer.ready) continue;
                if (!layer.loading) layer.load();
                else { layer.arm(); layer.play(); }
            }
            return;
        }
        if (!shown) {
            if (!Native.present(graphics, front.slot, Math.max(0, weight))) { failed(front); return; }
            shown = true;
            if (!accepted) {
                Native.ready(deck, front.step.video, front.duration(), now(), Show.local());
                accepted = true;
            }
            // A lone photo never needs another swap while its surface survives.
            if (!front.step.video && show.steps.size() == 1) Native.discard(graphics, front.slot);
        }
        measureNext();
        if (manual) {
            Native.tick(deck, now(), Show.local(), false, show.fadeMs);
            front.pause();
            if (back != null) back.pause();
            return;
        }
        int target = Native.tick(deck, now(), Show.local(), true, show.fadeMs);
        front.play();
        if (front == null) return;
        audio();
        if (target >= 0) stage(target);
        else if (back == null) schedule();
        else if (back.ready) blend();
        else {
            if (!back.loading) back.load();
            else { back.arm(); back.play(); }
        }
    }

    private void schedule() {
        work.removeCallbacks(advance);
        if (!active() || !shown) return;
        int delay = Native.delay(deck, now(), show.fadeMs);
        if (delay >= 0) work.postDelayed(advance, delay);
    }

    private void stage(int target) {
        work.removeCallbacks(advance);
        weight = -1;
        back = new Layer(1 - front.slot, target);
        back.load();
    }

    private void blend() {
        work.removeCallbacks(dissolve);
        if (!active() || !shown || back == null || !back.ready) return;
        long time = now();
        int at = Native.weight(deck, time);
        if (at < 0) { schedule(); return; }
        boolean beginning = weight < 0;
        weight = at;
        if (beginning || !back.playing && back.step.video) {
            nextFrame = time;
            back.play();
            if (back == null) return;
            audio();
        }
        if (granted) gain(true);
        if (at == UNITY || time >= nextFrame) {
            if (at > 0 && !Native.present(graphics, front.slot, at)) { failed(back); return; }
            nextFrame = time + (1000 + rate / 2) / rate;
        }
        if (at == UNITY) {
            promote();
            schedule();
            return;
        }
        long wait = Math.max(1, nextFrame - now());
        if (granted) wait = Math.min(16, wait);
        int left = Native.delay(deck, now(), show.fadeMs);
        work.postDelayed(dissolve, Math.min(wait, Math.max(1, left)));
    }

    private void promote() {
        work.removeCallbacks(dissolve);
        Native.commit(deck, now(), Show.local());
        Layer old = front;
        front = back;
        back = null;
        weight = -1;
        index = front.item;
        old.release();
        audio();
    }

    private void cancel() {
        work.removeCallbacks(dissolve);
        if (back == null) return;
        Native.cancel(deck);
        Layer old = back;
        back = null;
        weight = -1;
        old.release();
        if (shown && active() && front.ready) Native.present(graphics, front.slot, 0);
        audio();
    }

    private void failed(Layer bad) {
        if (!bad.current() || closed) return;
        Log.w("WallpaperDesk", "Cannot display step " + (bad.item + 1));
        work.removeCallbacks(dissolve);
        if (bad == back) {
            back = null;
            weight = -1;
            bad.release();
            int target = Native.skip(deck, now());
            if (target >= 0) back = new Layer(1 - front.slot, target);
            if (active() && shown && front.ready) Native.present(graphics, front.slot, 0);
            audio();
        } else {
            if (back != null && back.ready && active() && Native.present(graphics, front.slot, UNITY)) {
                promote();
                shown = true;
            } else {
                cancel();
                dropAudio();
                front = null;
                bad.release();
                index = Native.skip(deck, now());
                accepted = shown = false;
            }
        }
        // Never recurse through a long sequence of unavailable documents.
        if (index >= 0) work.post(advance);
        else if (unavailable != null) unavailable.run();
    }

    private void gain(boolean allowed) {
        granted = allowed;
        float value = granted && active() && !manual ? show.volume * 0.01f : 0;
        float incoming = Math.max(0, weight) / (float)UNITY;
        if (front != null) front.volume(value * (1 - incoming));
        if (back != null) back.volume(value * incoming);
    }

    private void audio() {
        boolean hasTrack = (front != null && front.hasSound) || (back != null && weight >= 0 && back.hasSound);
        if (!hasTrack || preview || !visible || manual || show.volume == 0 || sound == null) {
            dropAudio();
            return;
        }
        if (focus != null) { gain(granted); return; }
        synchronized (LiveSession.class) {
            if (owner != null && owner != this) return;
            owner = this;
        }
        final int request = ++requestId;
        focus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(MEDIA).setWillPauseWhenDucked(true)
                .setOnAudioFocusChangeListener(change -> {
                    if (requestId != request || focus == null) return;
                    if (change == AudioManager.AUDIOFOCUS_LOSS) dropAudio();
                    else gain(change == AudioManager.AUDIOFOCUS_GAIN);
                }, work).build();
        try { gain(sound.requestAudioFocus(focus) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED); }
        catch (RuntimeException denied) { gain(false); }
        if (!granted) dropAudio();
    }

    private void dropAudio() {
        if (focus == null) return;
        AudioFocusRequest previous = focus;
        focus = null;
        gain(false);
        try { sound.abandonAudioFocusRequest(previous); } catch (RuntimeException ignored) {}
        synchronized (LiveSession.class) { if (owner == this) owner = null; }
    }

    private void stopMedia() {
        work.removeCallbacks(unload);
        work.removeCallbacks(advance);
        work.removeCallbacks(dissolve);
        dropAudio();
        if (front != null) front.release();
        if (back != null) back.release();
        shown = false;
    }

    boolean resident() { return graphics != 0; }
    int position() { return front == null ? 0 : front.position(); }
    int incomingPosition() { return back == null ? 0 : back.position(); }
    int opacity() { return weight; }
    int selected() { return index; }

    private void dropSurface() {
        stopMedia();
        Native.release(graphics);
        graphics = 0;
    }

    void close() {
        closed = true;
        dropSurface();
        photos.shutdownNow();
        front = back = null;
        Native.dispose(deck);
        deck = 0;
    }
}
