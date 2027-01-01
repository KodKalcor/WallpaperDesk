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
import java.util.function.ToIntFunction;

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
    private final ToIntFunction<MediaPlayer> readPosition;
    private final Runnable afterDraw;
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
    private long deck, graphics, nextFrame, nextRecovery;
    private Surface surface;
    private int index = -1, width, height, rate, weight = -1;
    private boolean visible, manual, accepted, shown, closed, granted;
    private boolean following, rebuilding, measuring;
    private int measured;
    private int[] lengths;
    private Layer front, back;
    private AudioFocusRequest focus;
    private int requestId;

    private final class Layer {
        final int slot, item;
        final Show.Step step;
        final Runnable timeout = () -> failed(this);
        final Runnable retry = this::retryResident;
        MediaPlayer player;
        SurfaceTexture texture;
        int w, h, offset, knownDuration;
        boolean loading, prepared, playing, seeking, ready, hasSound, rewind;
        long offsetAt, seekStarted, textureStamp, updatedAt, lastSingle, previousGap;
        int seekCost;
        boolean corrected, queuedFrame, retained;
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

        void retryResident() {
            if (!current() || !retained || !rebuilding || ready || !active()) return;
            // Some codecs acknowledge a seek without ever delivering another
            // texture. Give this item one fresh decoder on the current clock.
            retained = false;
            followTimeline(false);
            resume();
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
                    // A final notification from before the cover can still
                    // occupy the surface queue. Consume it before seeking and
                    // never let it turn into the first frame of the reveal.
                    if (queuedFrame) {
                        texture.updateTexImage();
                        queuedFrame = false;
                    }
                    seeking = true;
                    if (offsetAt > 0) {
                        // Charge open/prepare time only when returning from automatic
                        // occlusion. Manual pause always holds the requested frame.
                        seekStarted = now();
                        int duration = lengths[item];
                        long elapsed = Math.max(0, seekStarted - offsetAt);
                        if (duration > 0) {
                            offset = (int)((offset + elapsed) % duration);
                            // A first seek includes cold startup and can cost
                            // far more than a second one. A prediction must
                            // never wrap an outgoing clip ahead of time.
                            if (corrected) offset = Math.min(duration - 1, offset + seekCost);
                        }
                        offsetAt = 0;
                    }
                    try {
                        player.seekTo((long)offset, MediaPlayer.SEEK_CLOSEST);
                        if (retained) work.postDelayed(retry, 900);
                        return;
                    } catch (IllegalArgumentException | UnsupportedOperationException unsupported) {
                        seeking = false;
                        offset = 0;
                    }
                }
                player.start();
                playing = true;
                // A paused seek can deliver its only buffer before the
                // completion callback. Both run on the EGL owner's looper.
                if (queuedFrame && !ready) frame(texture);
            } catch (RuntimeException e) { failed(this); }
        }

        int updateTexture(SurfaceTexture input) {
            input.updateTexImage();
            queuedFrame = false;
            if (w <= 0 || h <= 0) return 0;
            long stamp = input.getTimestamp();
            if (rebuilding && (stamp != textureStamp || !ready)) {
                updatedAt = now();
                textureStamp = stamp;
            }
            input.getTransformMatrix(matrix);
            return Native.frame(graphics, slot, matrix, w, h, step.fit, rate, stamp, !ready);
        }

        boolean refresh() {
            if (!playing || !ready || texture == null || now() - updatedAt < 16) return true;
            // Media calls can block our looper while the codec keeps
            // enqueueing buffers. Its player clock is not proof of which
            // image is actually bound to the external GL texture.
            try { if (updateTexture(texture) >= 0) return true; }
            catch (RuntimeException ignored) {}
            failed(this);
            return false;
        }

        void frame(SurfaceTexture input) {
            if (texture != input) return;
            if (!active() || !playing) {
                queuedFrame = true;
                return;
            }
            try {
                int result = updateTexture(input);
                if (result < 0) failed(this);
                else if (result == 1) {
                    if (!ready) available();
                    else if (this == front && shown && weight < 0) {
                        if (back == null && show.syncHidden && accepted && !manual) {
                            long time = now(), gap = lastSingle > 0 ? time - lastSingle : 0;
                            lastSingle = time;
                            // A sparse video can legitimately have long
                            // intervals. Only check an unexpected gap, and
                            // only when a new frame is already available.
                            boolean late = gap >= Math.max(250, previousGap * 3);
                            previousGap = gap;
                            if (late && time >= nextRecovery) {
                                recover(time);
                                return;
                            }
                        }
                        if (!Native.present(graphics, slot, 0)) failed(this);
                    }
                }
            } catch (RuntimeException e) { failed(this); }
        }

        void available() {
            work.removeCallbacks(retry);
            retained = false;
            work.removeCallbacks(timeout);
            loading = false;
            ready = true;
            if (seekStarted > 0) {
                seekCost = (int)Math.min(120, Math.max(0, now() - seekStarted) / 2);
                seekStarted = 0;
            }
            // A manual hold and a cold start have no running playhead yet.
            // Keep the first frame in its external texture while GL starts.
            // Only a synchronized reveal counts this time as playback.
            if (!visible || (!rebuilding && (this == back || !shown))) pause();
            if (this == back) Native.stage(deck, step.video, duration(), now(), !front.step.video);
            if (!active()) return;
            if (rebuilding && back != null && front.ready && back.ready) {
                // Drain queued callbacks for both layers before the first
                // swap. The same runnable is cancelled on every new hide.
                work.removeCallbacks(advance);
                work.post(advance);
            } else resume();
        }

        void pause() {
            lastSingle = previousGap = 0;
            work.removeCallbacks(retry);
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
            // These are local files. Avoid another synchronous IPC round
            // trip on every clock correction for the same prepared source.
            if (prepared && knownDuration == 0) {
                try { knownDuration = Math.max(0, player.getDuration()); }
                catch (RuntimeException ignored) {}
            }
            return knownDuration;
        }

        int position() {
            if (prepared && !seeking && !rewind) {
                try { return loopPosition(readPosition.applyAsInt(player), knownDuration); }
                catch (RuntimeException ignored) {}
            }
            return offset;
        }

        boolean onTime(int target) {
            long delta = Math.abs((long)position() - target);
            int duration = lengths[item];
            if (duration > 0) {
                delta %= duration;
                delta = Math.min(delta, duration - delta);
            }
            return delta <= 100;
        }

        void release() {
            ++generation;
            work.removeCallbacks(retry);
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
            offsetAt = seekStarted = textureStamp = updatedAt = 0;
            knownDuration = 0;
            corrected = queuedFrame = retained = false;
        }
    }

    LiveSession(Context application, Handler handler, boolean inPreview) {
        this(application, handler, inPreview, MediaPlayer::getCurrentPosition, null);
    }

    LiveSession(Context application, Handler handler, boolean inPreview,
                ToIntFunction<MediaPlayer> position, Runnable drawn) {
        context = application;
        work = handler;
        preview = inPreview;
        readPosition = position;
        afterDraw = drawn;
        sound = context.getSystemService(AudioManager.class);
        power = context.getSystemService(PowerManager.class);
        dark = nightMode(context);
    }

    static boolean nightMode(Context context) {
        int mode = context.getResources().getConfiguration().uiMode;
        return (mode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;
    }

    static long now() { return SystemClock.elapsedRealtime(); }

    // At a loop boundary some players briefly report duration + a few
    // milliseconds. Save a valid seek offset if the surface is lost here.
    static int loopPosition(int reported, int duration) {
        if (reported <= 0) return 0;
        return duration > 0 && reported >= duration ? reported % duration : reported;
    }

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
        following = rebuilding = measuring = false;
        nextRecovery = 0;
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
        // A planned hold is not a missed dissolve callback.
        nextFrame = 0;
        long time = now();
        Native.tick(deck, time, Show.local(), false, show.fadeMs);
        boolean count = accepted && !manual && show.syncHidden;
        following |= count || rebuilding;
        rebuilding = false;
        Native.hidden(deck, time, count);
    }

    private Layer restore(Layer old, int slot, int target, int offset, long time, boolean initial) {
        if (old != null && old.item == target && old.ready) {
            if (!old.step.video) return old;
            if (old.prepared && !old.seeking) {
                // One measured correction per player at most. Do not chase
                // frame quantisation or loop indefinitely on a slow codec.
                if (!initial && (!rebuilding || old.corrected || old.onTime(offset))) return old;
                old.pause();
                old.volume(0);
                old.ready = false;
                old.loading = old.rewind = true;
                old.offset = offset;
                old.offsetAt = rebuilding ? time : 0;
                old.corrected = !initial;
                old.retained = initial && rebuilding;
                return old;
            }
        }
        if (old != null) old.release();
        if (target < 0) return null;
        Layer fresh = new Layer(slot, target);
        fresh.offset = offset;
        if (rebuilding && fresh.step.video) {
            fresh.rewind = true;
            fresh.offsetAt = time;
        }
        return fresh;
    }

    private long followTimeline(boolean initial) {
        following = false;
        long time = now();
        int[] target = Native.follow(deck, time, Show.local(), show.fadeMs, manual);
        rebuilding = target != null && target[5] != 0;
        if (target == null) return 0;
        // The outgoing video may have expired while both players were
        // seeking. Reuse its successor, including the already drawn texture.
        if (back != null && back.item == target[0] && (front == null || front.item != target[0])) {
            Layer previous = front;
            front = back;
            back = previous;
        }
        int slot = front == null ? 0 : front.slot;
        // Keep a resident decoder when returning to the same movie. No
        // intermediate scenes are opened, even after a long absence.
        boolean unchanged = front != null && front.item == target[0] && !front.step.video &&
                back == null && target[2] < 0;
        index = target[0];
        front = restore(front, slot, index, target[1], time, initial);
        back = restore(back, 1 - slot, target[2], target[3], time, initial);
        if (back != null && back.ready)
            Native.stage(deck, back.step.video, back.duration(), time, !front.step.video);
        weight = target[4];
        if (!unchanged) shown = false;
        nextFrame = 0;
        return time;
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
        rate = power.isPowerSaveMode() ? 15 : Show.RATES[show.rate];
        long sampledAt = 0;
        if (following) sampledAt = followTimeline(true);
        else if (rebuilding && front != null && front.ready && (back == null || back.ready))
            sampledAt = followTimeline(false);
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
        if (sampledAt != 0) {
            // Read the latest queued buffers *after* all player queries,
            // for a single video as well as both sides of a dissolve.
            if (!front.refresh() || (back != null && !back.refresh())) return;
            // A delayed IPC reply can also cross an entire scene boundary.
            // Resample before the first swap. The shared resume state
            // limits these passes even on permanently slow devices.
            if (rebuilding && now() - sampledAt >= 16) {
                work.post(advance);
                return;
            }
        }
        if (!shown) {
            if (!Native.render(graphics, front.slot, Math.max(0, weight), true)) { failed(front); return; }
            if (afterDraw != null) afterDraw.run();
            // A cold GL draw may compile a shader or wait for a buffer.
            // Until swap this frame is private. Resample both players and
            // the mix (even for two photos) if it expired while drawing.
            // The final pass in wd_resume_step always commits.
            if (rebuilding && sampledAt != 0 && now() - sampledAt >= 100) {
                work.post(advance);
                return;
            }
            if (!Native.swap(graphics)) { failed(front); return; }
            shown = true;
            if (front.step.video && back == null && show.syncHidden) front.lastSingle = now();
            // A fast first swap already displayed this blend interval.
            if (sampledAt != 0 && weight >= 0 && back != null)
                nextFrame = sampledAt + (1000 + rate / 2) / rate;
            if (!accepted) {
                Native.ready(deck, front.step.video, front.duration(), now(), Show.local());
                accepted = true;
            }
            // A lone photo never needs another swap while its surface survives.
            if (!front.step.video && show.steps.size() == 1) Native.discard(graphics, front.slot);
        }
        rebuilding = false;
        measureNext();
        if (manual) {
            Native.tick(deck, now(), Show.local(), false, show.fadeMs);
            front.pause();
            if (back != null) back.pause();
            return;
        }
        // The restored playhead already includes all time up to the last
        // sample. A surface's first swap can block the looper for several
        // vsync intervals. Count those intervals exactly once, including
        // when they complete a dissolve before the next callback.
        int target = Native.tick(deck, sampledAt != 0 ? sampledAt : now(), Show.local(), true, show.fadeMs);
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

    // Let the same native clock used on reveal select the layers. Keep
    // live players and seek only the one that is late. Yield once so the
    // media queue drains and the held clock acquires an elapsed interval.
    private void recover(long time) {
        nextRecovery = time + 2000;
        Native.tick(deck, time, Show.local(), false, show.fadeMs);
        Native.hidden(deck, time, true);
        front.corrected = false;
        if (back != null) back.corrected = false;
        shown = false;
        rebuilding = true;
        work.removeCallbacks(advance);
        work.postDelayed(advance, 1);
    }

    private void blend() {
        work.removeCallbacks(dissolve);
        if (!active() || !shown || back == null || !back.ready) return;
        long time = now();
        int interval = (1000 + rate / 2) / rate;
        if (weight >= 0 && nextFrame > 0 && time - nextFrame >= 250 && time >= nextRecovery &&
                show.syncHidden && accepted && !manual && (front.playing || back.playing)) {
            recover(time);
            return;
        }
        if (weight >= 0 && time - nextFrame >= interval) {
            // When the looper missed a whole interval, video callbacks can
            // still be queued behind this very timer. Drain both textures
            // before applying the current gain and opacity to the picture.
            if (!front.refresh() || !back.refresh()) return;
            time = now();
        }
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
            nextFrame = time + interval;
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
        rebuilding = false;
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
