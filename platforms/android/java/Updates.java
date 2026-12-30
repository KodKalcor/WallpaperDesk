package io.github.kodkalcor.wallpaperdesk;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.widget.Toast;

import java.util.Locale;

final class Updates {
    private static final String PROJECT = "https://github.com/KodKalcor/WallpaperDesk";
    private static final String[] MODES = {"Спрашивать перед скачиванием и установкой",
            "Скачивать автоматически", "Проверять только вручную"};
    private static final int ASK = 0, AUTO = 1, MANUAL = 2;
    private static final long INTERVAL = 6 * 3600000L;
    private final Activity host;
    private final SharedPreferences preferences;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final String installed;
    private Thread worker;
    private AlertDialog progress;
    private int generation;
    private boolean foreground;

    Updates(Activity activity) {
        host = activity;
        preferences = host.getSharedPreferences("updates", Activity.MODE_PRIVATE);
        String version;
        try { version = host.getPackageManager().getPackageInfo(host.getPackageName(), 0).versionName; }
        catch (Exception e) { version = ""; }
        installed = version;
    }

    private int mode() {
        int value = preferences.getInt("mode", ASK);
        return (value == MANUAL || value == AUTO) ? value : ASK;
    }

    private void message(String text) {
        if (foreground) Toast.makeText(host, text, Toast.LENGTH_LONG).show();
    }

    private void open(String url) {
        try { host.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url))); }
        catch (RuntimeException e) { message("Для открытия ссылки нужен браузер."); }
    }

    void about() {
        String[] links = {"Разработчик — KodKalcor", "Издатель — VARNETH INTERACTIVE",
                "Исходный код", "Лицензия MIT", "История версий"};
        String[] urls = {"https://github.com/KodKalcor", "https://varneth.ru/", PROJECT,
                PROJECT + "/blob/main/LICENSE", ReleaseClient.RELEASES};
        new AlertDialog.Builder(host).setTitle("WallpaperDesk  " + installed)
                .setIcon(R.drawable.mark).setItems(links, (d, i) -> open(urls[i]))
                .setPositiveButton("Обновления", (d, i) -> settings())
                .setNegativeButton("Закрыть", null).show();
    }

    void settings() {
        int[] selected = {mode()};
        new AlertDialog.Builder(host).setTitle("Обновления  ·  " + installed)
                .setSingleChoiceItems(MODES, selected[0], (d, i) -> selected[0] = i)
                .setPositiveButton("Применить", (d, i) -> {
                    if (mode() != selected[0]) cancel();
                    preferences.edit().putInt("mode", selected[0]).apply();
                    message("Установку всегда подтверждает пользователь в Android.");
                }).setNegativeButton("Отмена", null)
                .setNeutralButton("Проверить сейчас", (d, i) -> check(true)).show();
    }

    void resume() {
        foreground = true;
        main.postDelayed(() -> {
            if (!foreground || worker != null || mode() == MANUAL || host.isFinishing()) return;
            long delta = System.currentTimeMillis() - preferences.getLong("last", 0);
            if (delta < 0 || delta >= INTERVAL) check(false);
        }, 4000);
    }

    void pause() {
        foreground = false;
        main.removeCallbacksAndMessages(null);
        cancel();
    }

    private void cancel() {
        ++generation;
        if (worker != null) worker.interrupt();
        worker = null;
        if (progress != null) progress.dismiss();
        progress = null;
    }

    private void busy(String text) {
        progress = new AlertDialog.Builder(host).setTitle("Обновления").setMessage(text)
                .setNegativeButton("Отменить", (d, i) -> cancel()).setOnCancelListener(d -> cancel()).show();
    }

    private void finish(int token, Runnable next) {
        main.post(() -> {
            if (token != generation || !foreground || host.isFinishing() || host.isDestroyed()) return;
            worker = null;
            if (progress != null) progress.dismiss();
            progress = null;
            next.run();
        });
    }

    private void check(boolean explicit) {
        cancel();
        preferences.edit().putLong("last", System.currentTimeMillis()).apply();
        if (explicit) busy("Проверяем подписанный список версий на GitHub…");
        int token = generation;
        worker = new Thread(() -> {
            try {
                ReleaseClient release = ReleaseClient.check(installed);
                finish(token, () -> {
                    if (release == null) {
                        if (explicit) message("У вас актуальная версия WallpaperDesk.");
                    } else if (explicit || mode() != MANUAL) {
                        if (!explicit && mode() == AUTO) download(release);
                        else offer(release);
                    }
                });
            } catch (Exception e) {
                finish(token, () -> {
                    if (explicit) message("Не удалось получить или проверить список версий.");
                });
            }
        }, "WallpaperDesk check");
        worker.start();
    }

    private String label(ReleaseClient next) {
        return String.format(Locale.getDefault(), "WallpaperDesk %s  ·  Android  ·  %.1f МБ",
                next.version, next.size / 1048576.);
    }

    private void offer(ReleaseClient next) {
        boolean saved = ReleaseFile.location(host, next.sha).isFile();
        String question = saved ? "Проверить APK ещё раз и открыть установщик Android?" :
                "Скачать APK с GitHub? Установка потребует отдельного подтверждения.";
        new AlertDialog.Builder(host).setTitle("Доступно обновление")
                .setMessage(label(next) + "\n\n" + question)
                .setPositiveButton(saved ? "Установить" : "Скачать", (d, i) -> {
                    if (saved) install(next); else download(next);
                }).setNegativeButton("Позже", null)
                .setNeutralButton("Что нового", (d, i) -> open(ReleaseClient.RELEASES + "tag/v" + next.version)).show();
    }

    private void download(ReleaseClient next) {
        cancel();
        busy(label(next) + "\n\nЗагрузка…");
        int token = generation;
        worker = new Thread(() -> {
            try {
                int[] last = {-1};
                next.download(host, n -> {
                    int percent = (int)(100L * n / next.size);
                    if (percent == last[0]) return;
                    last[0] = percent;
                    main.post(() -> {
                        if (token == generation && progress != null)
                            progress.setMessage(label(next) + "\n\n" + (percent == 100 ?
                                    "Проверяем файл…" : "Загрузка  ·  " + percent + " %"));
                    });
                });
                finish(token, () -> offer(next));
            } catch (Exception e) {
                finish(token, () -> message("Не удалось загрузить или проверить APK. Обновление не установлено."));
            }
        }, "WallpaperDesk download");
        worker.start();
    }

    private void install(ReleaseClient next) {
        cancel();
        busy("Проверяем версию и подпись приложения…");
        int token = generation;
        worker = new Thread(() -> {
            try {
                if (!next.ready(host)) {
                    ReleaseFile.location(host, next.sha).delete();
                    finish(token, () -> message("Проверка APK не пройдена. Скачайте его заново."));
                    return;
                }
                finish(token, () -> {
                    // Android presents its own approval screen. No background
                    // service, device-management privileges or silent install.
                    Uri uri = new Uri.Builder().scheme("content").authority(ReleaseFile.AUTHORITY)
                            .appendPath(next.sha).build();
                    Intent installer = new Intent(Intent.ACTION_VIEW).setDataAndType(uri, ReleaseFile.TYPE)
                            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                    try { host.startActivity(installer); }
                    catch (RuntimeException e) { message("Установщик Android недоступен на этом устройстве."); }
                });
            } catch (Exception e) {
                finish(token, () -> message("Не удалось проверить APK."));
            }
        }, "WallpaperDesk verify");
        worker.start();
    }
}
