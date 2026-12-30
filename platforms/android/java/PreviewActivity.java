package io.github.kodkalcor.wallpaperdesk;

import android.app.Activity;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.Toast;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

// Foreground playback is also available on TV and launchers without live wallpaper support.
public final class PreviewActivity extends Activity implements SurfaceHolder.Callback {
    static final String DRAFT = "fullscreen";
    private final HandlerThread thread = new HandlerThread("WallpaperDesk foreground");
    private Handler worker;
    private LiveSession engine;
    private LinearLayout controls;
    private Button toggle;
    private boolean paused, resumed;
    private final Runnable hide = () -> controls.setVisibility(View.GONE);

    private Button action(String name, Runnable command) {
        Button button = new Button(this);
        button.setAllCaps(false);
        button.setText(name);
        button.setTextColor(Color.WHITE);
        button.setTextSize(14);
        button.setMinimumWidth(0);
        button.setMinWidth(0);
        button.setBackgroundResource(android.R.drawable.list_selector_background);
        button.setPadding(4, 4, 4, 4);
        button.setOnClickListener(v -> command.run());
        controls.addView(button, new LinearLayout.LayoutParams(0, -2, 1));
        return button;
    }

    @SuppressWarnings("deprecation")
    private void fullscreen() {
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController bars = getWindow().getInsetsController();
            if (bars != null) {
                bars.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                bars.hide(WindowInsets.Type.systemBars());
            }
        } else {
            getWindow().getDecorView().setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION |
                    View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_STABLE |
                    View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        paused = state != null && state.getBoolean("paused");
        thread.start();
        worker = new Handler(thread.getLooper());
        engine = new LiveSession(getApplicationContext(), worker, false);
        worker.post(() -> {
            String draft = Show.prefs(this).getString(DRAFT, null);
            engine.onUnavailable(() -> runOnUiThread(() -> {
                if (!isFinishing() && !isDestroyed()) {
                    Toast.makeText(this, "Не удалось показать файлы. Проверьте кодек и доступ.", Toast.LENGTH_LONG).show();
                    finish();
                }
            }));
            engine.configure(Show.load(this, draft));
        });
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.BLACK);
        SurfaceView output = new SurfaceView(this);
        output.getHolder().addCallback(this);
        output.setOnClickListener(v -> {
            if (controls.getVisibility() == View.VISIBLE && !paused) controls.setVisibility(View.GONE);
            else reveal();
        });
        root.addView(output, new FrameLayout.LayoutParams(-1, -1));
        controls = new LinearLayout(this);
        controls.setBackgroundColor(0xa5091939);
        controls.setGravity(Gravity.CENTER);
        controls.setOrientation(LinearLayout.HORIZONTAL);
        action("Выйти", this::finish);
        action("Назад", () -> change(-1));
        toggle = action(paused ? "Пуск" : "Пауза", this::pause);
        action("Дальше", () -> change(1));
        root.addView(controls, new FrameLayout.LayoutParams(-1, -2, Gravity.BOTTOM));
        setContentView(root);
        toggle.requestFocus();
    }

    private void reveal() {
        controls.removeCallbacks(hide);
        controls.setVisibility(View.VISIBLE);
        if (!paused) controls.postDelayed(hide, 3200);
    }

    private void pause() {
        paused = !paused;
        toggle.setText(paused ? "Пуск" : "Пауза");
        if (resumed && paused) worker.post(engine::manualPause);
        else if (resumed) worker.post(() -> engine.visible(true));
        reveal();
    }

    private void change(int way) {
        if (paused) pause();
        worker.post(() -> engine.move(way));
        reveal();
    }

    @Override public boolean onKeyDown(int code, KeyEvent event) {
        switch (code) {
            case KeyEvent.KEYCODE_MEDIA_PLAY: if (paused) pause(); return true;
            case KeyEvent.KEYCODE_MEDIA_PAUSE: if (!paused) pause(); return true;
            case KeyEvent.KEYCODE_MEDIA_STOP: finish(); return true;
            case KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE:
            case KeyEvent.KEYCODE_SPACE: pause(); return true;
            case KeyEvent.KEYCODE_MEDIA_NEXT: change(1); return true;
            case KeyEvent.KEYCODE_MEDIA_PREVIOUS: change(-1); return true;
            case KeyEvent.KEYCODE_DPAD_RIGHT:
                if (!controls.isShown()) { change(1); return true; }
                break;
            case KeyEvent.KEYCODE_DPAD_LEFT:
                if (!controls.isShown()) { change(-1); return true; }
                break;
            case KeyEvent.KEYCODE_DPAD_CENTER:
            case KeyEvent.KEYCODE_ENTER:
                if (!controls.isShown()) { reveal(); toggle.requestFocus(); return true; }
                break;
        }
        reveal();
        return super.onKeyDown(code, event);
    }

    @Override public void onConfigurationChanged(android.content.res.Configuration configuration) {
        super.onConfigurationChanged(configuration);
        boolean night = LiveSession.nightMode(this);
        if (worker != null) worker.post(() -> engine.appearance(night));
    }

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        fullscreen();
        reveal();
        if (paused) worker.post(engine::manualPause);
        else worker.post(() -> engine.visible(true));
    }

    @Override protected void onPause() {
        resumed = false;
        controls.removeCallbacks(hide);
        if (paused) worker.post(engine::manualPause);
        else worker.post(() -> engine.visible(false));
        super.onPause();
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        state.putBoolean("paused", paused);
    }

    @Override public void surfaceCreated(SurfaceHolder holder) {}
    @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        Surface surface = holder.getSurface();
        worker.post(() -> engine.attach(surface, width, height));
    }
    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        CountDownLatch released = new CountDownLatch(1);
        worker.post(() -> {
            try { engine.detach(); }
            finally { released.countDown(); }
        });
        try { released.await(1500, TimeUnit.MILLISECONDS); }
        catch (InterruptedException interrupted) { Thread.currentThread().interrupt(); }
    }

    @Override public void onDestroy() {
        worker.post(engine::close);
        thread.quitSafely();
        if (isFinishing()) Show.prefs(this).edit().remove(DRAFT).apply();
        super.onDestroy();
    }
}
