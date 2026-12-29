package io.github.kodkalcor.wallpaperdesk;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.PowerManager;
import android.service.wallpaper.WallpaperService;
import android.view.GestureDetector;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

public final class DeskService extends WallpaperService {
    @Override public Engine onCreateEngine() { return new Desktop(); }

    private final class Desktop extends Engine {
        private final HandlerThread thread = new HandlerThread("WallpaperDesk");
        private Handler work, ui;
        private boolean destroyed;
        private LiveSession session;
        private GestureDetector gestures;
        private final SharedPreferences.OnSharedPreferenceChangeListener settings = (prefs, key) -> {
            if (Show.KEY.equals(key)) reload();
        };
        private final BroadcastReceiver changes = new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                if (Intent.ACTION_CONFIGURATION_CHANGED.equals(intent.getAction())) {
                    boolean night = LiveSession.nightMode(context);
                    work.post(() -> session.appearance(night));
                } else work.post(session::resume);
            }
        };

        private void reload() {
            work.post(() -> {
                session.reload();
                boolean enabled = session.gesturesEnabled();
                ui.post(() -> { if (!destroyed) setTouchEventsEnabled(enabled); });
            });
        }

        @Override public void onCreate(SurfaceHolder holder) {
            super.onCreate(holder);
            thread.start();
            work = new Handler(thread.getLooper());
            session = new LiveSession(getApplicationContext(), work, isPreview());
            ui = new Handler(getMainLooper());
            reload();
            setOffsetNotificationsEnabled(false);
            setTouchEventsEnabled(false);
            gestures = new GestureDetector(DeskService.this, new GestureDetector.SimpleOnGestureListener() {
                @Override public boolean onDown(MotionEvent e) { return true; }
                @Override public boolean onDoubleTap(MotionEvent e) {
                    work.post(session::next);
                    return true;
                }
            });
            Show.prefs(DeskService.this).registerOnSharedPreferenceChangeListener(settings);
            IntentFilter filter = new IntentFilter(Intent.ACTION_TIME_CHANGED);
            filter.addAction(Intent.ACTION_TIMEZONE_CHANGED);
            filter.addAction(Intent.ACTION_CONFIGURATION_CHANGED);
            filter.addAction(PowerManager.ACTION_POWER_SAVE_MODE_CHANGED);
            if (Build.VERSION.SDK_INT >= 33)
                registerReceiver(changes, filter, Context.RECEIVER_NOT_EXPORTED);
            else registerReceiver(changes, filter);
        }

        @Override public void onTouchEvent(MotionEvent event) { gestures.onTouchEvent(event); }
        @Override public void onVisibilityChanged(boolean visible) {
            work.post(() -> {
                if (visible) session.appearance(LiveSession.nightMode(DeskService.this));
                session.visible(visible);
            });
        }

        @Override public void onSurfaceChanged(SurfaceHolder holder, int format, int width, int height) {
            Surface surface = holder.getSurface();
            work.post(() -> session.attach(surface, width, height));
        }

        @Override public void onSurfaceDestroyed(SurfaceHolder holder) {
            CountDownLatch released = new CountDownLatch(1);
            work.post(() -> {
                try { session.detach(); }
                finally { released.countDown(); }
            });
            try { released.await(1500, TimeUnit.MILLISECONDS); }
            catch (InterruptedException interrupted) { Thread.currentThread().interrupt(); }
            super.onSurfaceDestroyed(holder);
        }

        @Override public void onDestroy() {
            destroyed = true;
            Show.prefs(DeskService.this).unregisterOnSharedPreferenceChangeListener(settings);
            unregisterReceiver(changes);
            work.post(session::close);
            thread.quitSafely();
            super.onDestroy();
        }
    }
}
