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

// Confined to a single Looper, including all SurfaceTexture and EGL operations.
final class LiveSession {
    private static final AudioAttributes MEDIA = new AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build();
    private static LiveSession owner;
    private final Context context;
    private final Handler work;
    private final boolean preview;
    private final AudioManager sound;
    private final PowerManager power;
    private final float[] matrix = new float[16];
    private final Runnable advance = this::resume;
    private final Runnable unload = this::dropSurface;
    private final Runnable timeout = this::failed;

    private Show show;
    private boolean dark;
    private Runnable unavailable;
    void onUnavailable(Runnable listener) { unavailable = listener; }
    private long deck, graphics;
    private Surface surface;
    private int index = -1, width, height, imageWidth, imageHeight, offset, rate;
    private boolean visible, manual, accepted, shown, playing, prepared, seeking, closed, granted;
    private MediaPlayer player;
    private SurfaceTexture texture;
    private AudioFocusRequest focus;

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

    void configure(Show snapshot) {
        if (closed) return;
        // A preferences-only save must not recreate the decoder, replay the
        // first playlist step or restart its countdown.
        if (show != null && index >= 0 && show.samePlaylist(snapshot)) {
            int previous = show.volume;
            boolean changed = show.unloadSeconds != snapshot.unloadSeconds;
            show = snapshot;
            if (changed && !visible) scheduleUnload();
            if (active()) {
                if (previous != show.volume && playing) {
                    if (show.volume == 0) dropAudio();
                    else if (focus == null) audio();
                    else gain(granted);
                }
                resume();
            }
            return;
        }
        work.removeCallbacks(unload);
        stopMedia();
        Native.dispose(deck);
        show = snapshot;
        deck = show.createDeck();
        Native.appearance(deck, dark);
        index = Native.start(deck, show.mode, (int)System.nanoTime(), -1, Show.local());
        accepted = false;
        offset = 0;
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
        if (deck != 0) Native.tick(deck, SystemClock.elapsedRealtime(), Show.local(), false);
        dropSurface();
        surface = null;
    }

    void visible(boolean active) { setVisibility(active, false); }

    void manualPause() { setVisibility(false, true); }

    private void setVisibility(boolean active, boolean hold) {
        if (closed) return;
        if (visible == active && manual == hold) return;
        visible = active;
        manual = hold;
        work.removeCallbacks(unload);
        if (visible) {
            resume();
            return;
        }
        work.removeCallbacks(advance);
        work.removeCallbacks(timeout);
        Native.tick(deck, SystemClock.elapsedRealtime(), Show.local(), false);
        dropAudio();
        freeze();
        if (manual && !shown) resume();
        else scheduleUnload();
    }

    private void freeze() {
        if (playing) {
            try { player.pause(); } catch (IllegalStateException e) { stopMedia(); }
            playing = false;
        }
    }

    private void scheduleUnload() {
        work.removeCallbacks(unload);
        if (!visible && !manual && graphics != 0 && show != null && show.unloadSeconds > 0)
            work.postDelayed(unload, 1000L * show.unloadSeconds);
    }

    void next() { if (show != null && show.gestures) move(1); }

    void move(int direction) {
        if (active() && show.steps.size() > 1) {
            int target = Native.move(deck, direction);
            if (target >= 0) change(target);
        }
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
        if (graphics == 0) graphics = Native.surface(surface);
        if (graphics == 0) {
            Log.w("WallpaperDesk", "EGL surface unavailable");
            if (unavailable != null) unavailable.run();
            return;
        }
        long now = SystemClock.elapsedRealtime();
        // A restored video needs another asynchronous prepare and seek.
        // Keep elapsed-time playlists frozen until a new frame is visible.
        boolean advanceNow = !manual && (!accepted || shown || show.mode == Show.DAILY || show.mode == Show.THEME);
        int target = Native.tick(deck, now, Show.local(), advanceNow);
        if (target >= 0) {
            change(target);
            return;
        }
        if (!shown && player == null) {
            load();
        } else if (player != null && !playing) {
            armTimeout();
            if (prepared) play();
        }
        schedule();
    }

    private void schedule() {
        work.removeCallbacks(advance);
        if (!active() || !shown) return;
        int delay = Native.delay(deck, SystemClock.elapsedRealtime());
        if (delay >= 0) work.postDelayed(advance, delay);
    }

    private void change(int target) {
        stopMedia();
        accepted = false;
        offset = 0;
        index = target;
        if (index >= 0 && active()) load();
    }

    private void failed() {
        stopMedia();
        if (!active()) return;
        Log.w("WallpaperDesk", "Cannot display step " + (index + 1));
        index = Native.skip(deck);
        accepted = false;
        offset = 0;
        // Never recurse for a long sequence of unavailable documents.
        if (index >= 0) work.post(advance);
        else if (unavailable != null) unavailable.run();
    }

    private void displayed(long duration) {
        work.removeCallbacks(timeout);
        shown = true;
        if (!accepted) {
            Native.ready(deck, player != null, duration, SystemClock.elapsedRealtime(), Show.local());
            accepted = true;
        }
        if (manual) {
            Native.tick(deck, SystemClock.elapsedRealtime(), Show.local(), false);
            freeze();
            return;
        }
        if (active()) {
            int target = Native.tick(deck, SystemClock.elapsedRealtime(), Show.local(), true);
            if (target >= 0) { change(target); return; }
        }
        schedule();
    }

    private void armTimeout() {
        work.removeCallbacks(timeout);
        if (!shown && active()) work.postDelayed(timeout, 15000);
    }

    private void load() {
        Show.Step step = show.steps.get(index);
        try {
            if (step.video) {
                movie(step);
                return;
            }
            Bitmap image = Pictures.decode(context, step, width, height, false);
            boolean ok;
            try { ok = Native.photo(graphics, image, step.fit); }
            finally { image.recycle(); }
            if (ok) displayed(0); else failed();
        } catch (IOException | RuntimeException | OutOfMemoryError problem) {
            failed();
        }
    }

    private void movie(Show.Step step) throws IOException {
        int id = Native.texture(graphics);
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
            if (player == p) failed();
            return true;
        });
        player.setOnVideoSizeChangedListener((p, w, h) -> {
            if (player == p && w > 0 && h > 0) { imageWidth = w; imageHeight = h; }
        });
        player.setOnPreparedListener(p -> {
            if (player != p) return;
            prepared = true;
            if (active()) play();
        });
        player.setOnSeekCompleteListener(p -> {
            if (player != p || !seeking) return;
            seeking = false;
            offset = 0;
            if (active()) play();
        });
        armTimeout();
        player.prepareAsync();
    }

    private void play() {
        if (seeking || playing || !prepared || !active()) return;
        try {
            player.setLooping(true);
            imageWidth = player.getVideoWidth();
            imageHeight = player.getVideoHeight();
            if (offset > 0) {
                seeking = true;
                try {
                    player.seekTo((long)offset, MediaPlayer.SEEK_CLOSEST);
                    return;
                } catch (IllegalArgumentException | UnsupportedOperationException unsupported) {
                    seeking = false;
                    offset = 0;
                }
            }
            if (!manual) audio();
            player.start();
            playing = true;
        } catch (RuntimeException e) { failed(); }
    }

    private void frame(SurfaceTexture input) {
        if (texture != input || !active() || !playing) return;
        try {
            input.updateTexImage();
            if (imageWidth <= 0 || imageHeight <= 0) return;
            input.getTransformMatrix(matrix);
            int result = Native.frame(graphics, matrix, imageWidth, imageHeight,
                    show.steps.get(index).fit, rate, input.getTimestamp(), !shown);
            if (result < 0) failed();
            else if (result == 1 && !shown) displayed(player.getDuration());
        } catch (RuntimeException e) { failed(); }
    }

    private void gain(boolean allowed) {
        granted = allowed;
        if (player == null) return;
        float value = granted && active() ? show.volume * 0.01f : 0;
        try { player.setVolume(value, value); } catch (IllegalStateException ignored) {}
    }

    private void audio() {
        if (preview || manual || show.volume == 0 || sound == null) return;
        boolean hasTrack = false;
        try {
            for (MediaPlayer.TrackInfo track : player.getTrackInfo()) {
                if (track.getTrackType() == MediaPlayer.TrackInfo.MEDIA_TRACK_TYPE_AUDIO) hasTrack = true;
            }
        } catch (RuntimeException ignored) { return; }
        if (!hasTrack) return;
        synchronized (LiveSession.class) {
            if (owner != null && owner != this) return;
            owner = this;
        }
        final MediaPlayer source = player;
        focus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(MEDIA).setWillPauseWhenDucked(true)
                .setOnAudioFocusChangeListener(change -> {
                    if (source != player || focus == null) return;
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
        work.removeCallbacks(advance);
        work.removeCallbacks(timeout);
        dropAudio();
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
        prepared = seeking = playing = shown = false;
    }

    boolean resident() { return graphics != 0; }

    int position() {
        if (prepared && player != null && !seeking) {
            try { return Math.max(0, player.getCurrentPosition()); }
            catch (RuntimeException ignored) {}
        }
        return offset;
    }

    private void dropSurface() {
        work.removeCallbacks(unload);
        offset = position();
        stopMedia();
        Native.release(graphics);
        graphics = 0;
    }

    void close() {
        closed = true;
        dropSurface();
        Native.dispose(deck);
        deck = 0;
    }
}
