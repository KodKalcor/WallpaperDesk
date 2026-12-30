package io.github.kodkalcor.wallpaperdesk;

import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.system.ErrnoException;
import android.system.Os;
import java.io.File;
import java.io.IOException;
import java.io.InterruptedIOException;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.concurrent.atomic.AtomicBoolean;

// One foreground request. Use a single pinned, seekable descriptor for the
// fingerprint and both tracks, including the offset of an uncompressed asset.
final class ScaleJob {
    static final String PREFIX = "upscaled:";
    static final String[] TARGETS = {"2×", "HD", "Full HD", "QHD", "4K"};
    static final String[] DETAILS = {"Мягко", "Баланс", "Чётко"};
    static final long LIMIT = (1L << 32) - 1;
    private static final AtomicBoolean BUSY = new AtomicBoolean();
    volatile boolean cancelled;
    volatile int progress;
    volatile String stage = "Проверка видео";
    boolean cached;
    volatile int frames;
    int width, height;

    void check() throws InterruptedIOException {
        if (cancelled || Thread.currentThread().isInterrupted())
            throw new InterruptedIOException("Обработка остановлена");
    }

    static File file(Context app, String uri) throws IOException {
        if (!uri.matches("upscaled:[0-9a-f]{64}")) throw new IOException("Некорректный адрес копии");
        return new File(new File(app.getFilesDir(), "Upscaled"), uri.substring(PREFIX.length()) + ".mp4");
    }

    static final class Option {
        final String title;
        final long mib;
        Option(String title, long bytes) { this.title = title; mib = 1 + (bytes >> 20); }
    }

    static Option[] options(Context app, Show.Step source) throws IOException {
        try (AssetFileDescriptor fd = source.descriptor(app); ScaleCodec codec = new ScaleCodec()) {
            codec.read(fd);
            int[] sizes = Native.scaleSizes(codec.w, codec.h);
            Option[] options = new Option[TARGETS.length];
            for (int i = 0; i < options.length; ++i) {
                int x = sizes[2 * i], y = sizes[2 * i + 1];
                if (i != 0 && x == sizes[0] && y == sizes[1]) continue;
                if (codec.encoder(x, y) == null) continue;
                String size = codec.rotation % 180 == 0 ? x + "×" + y : y + "×" + x;
                options[i] = new Option(TARGETS[i] + " · " + size, codec.estimate(x, y));
            }
            return options;
        } catch (RuntimeException e) { throw new IOException("Не удалось проверить форматы устройства", e); }
    }

    private String fingerprint(AssetFileDescriptor fd, int detail) throws IOException, ErrnoException {
        MessageDigest hash;
        try { hash = MessageDigest.getInstance("SHA-256"); }
        catch (NoSuchAlgorithmException e) { throw new IOException("Недоступна проверка файла", e); }
        long start = fd.getStartOffset(), count = fd.getLength();
        if (start < 0 || count <= 0 || count > LIMIT || start > Long.MAX_VALUE - count)
            throw new IOException("Нужен локальный файл до 4 ГиБ с известным размером");
        hash.update((byte)2);
        for (int n : new int[]{width, height, detail}) {
            hash.update((byte)(n >> 8));
            hash.update((byte)n);
        }
        byte[] buffer = new byte[128 * 1024];
        for (long offset = 0; offset < count;) {
            check();
            int read = Os.pread(fd.getFileDescriptor(), buffer, 0,
                    (int)Math.min(buffer.length, count - offset), start + offset);
            if (read <= 0) throw new IOException("Исходный файл изменился");
            hash.update(buffer, 0, read);
            offset += read;
        }
        StringBuilder text = new StringBuilder(PREFIX);
        for (byte b : hash.digest()) text.append(Character.forDigit((b >> 4) & 15, 16))
                .append(Character.forDigit(b & 15, 16));
        return text.toString();
    }

    private void verify(File file, ScaleCodec job) throws IOException {
        if (!file.isFile() || file.length() <= 0 || file.length() > LIMIT)
            throw new IOException("Копия не найдена или слишком велика");
        MediaExtractor reader = new MediaExtractor();
        try {
            reader.setDataSource(file.getAbsolutePath());
            boolean picture = false, sound = false;
            for (int i = 0; i < reader.getTrackCount(); i++) {
                MediaFormat track = reader.getTrackFormat(i);
                String mime = track.getString(MediaFormat.KEY_MIME);
                if (MediaFormat.MIMETYPE_VIDEO_AVC.equals(mime)) {
                    picture = width == track.getInteger(MediaFormat.KEY_WIDTH)
                            && height == track.getInteger(MediaFormat.KEY_HEIGHT)
                            && job.rotation == ScaleCodec.number(track, MediaFormat.KEY_ROTATION, 0)
                            && track.containsKey(MediaFormat.KEY_DURATION)
                            && Math.abs(track.getLong(MediaFormat.KEY_DURATION) - job.duration) <= 334000;
                    reader.selectTrack(i);
                } else if (MediaFormat.MIMETYPE_AUDIO_AAC.equals(mime)) sound = true;
            }
            if (!picture || sound != job.audio() || reader.getSampleTrackIndex() < 0)
                throw new IOException("Не удалось проверить изображение, длительность и звук копии");
        } finally { reader.release(); }
    }

    Show.Step run(Context app, Show.Step source, int target, int detail) throws IOException {
        if (!source.video || target < 0 || target >= TARGETS.length || detail < 0 || detail >= DETAILS.length)
            throw new IOException("Выберите видео и настройки");
        check();
        if (!BUSY.compareAndSet(false, true)) throw new IOException("Дождитесь завершения предыдущей обработки");
        long plan = 0;
        File temp = null;
        try (AssetFileDescriptor fd = source.descriptor(app); ScaleCodec codec = new ScaleCodec()) {
            codec.read(fd);
            int[] size = new int[2];
            plan = Native.scaleOpen(codec.w, codec.h, target, detail, size);
            if (plan == 0) throw new IOException("Выберите размер больше исходного в пределах 4K");
            width = size[0];
            height = size[1];
            String uri = fingerprint(fd, detail);
            File result = file(app, uri);
            File folder = result.getParentFile();
            if (!folder.isDirectory() && !folder.mkdirs() && !folder.isDirectory())
                throw new IOException("Нет доступа к папке для копий");
            check();
            cached = result.exists();
            if (cached) verify(result, codec);
            else {
                long estimate = codec.estimate(width, height);
                if (estimate > LIMIT) throw new IOException("Копия может превысить 4 ГиБ. Уменьшите разрешение");
                if (estimate + (16L << 20) > folder.getUsableSpace())
                    throw new IOException("Для копии нужно около " + ((estimate >> 20) + 1) + " МиБ свободного места");
                temp = File.createTempFile(".render-", ".part", folder);
                stage = "Создание копии";
                codec.write(this, plan, temp);
                check();
                stage = "Проверка копии";
                verify(temp, codec);
                if (!uri.equals(fingerprint(fd, detail))) throw new IOException("Исходный файл изменился");
                check();
                // Both paths are private and on the same filesystem. Never
                // replace a previously completed result or the input.
                Os.link(temp.getAbsolutePath(), result.getAbsolutePath());
            }
            progress = 1000;
            String name = source.name;
            int dot = name.lastIndexOf('.');
            if (dot > 0) name = name.substring(0, dot);
            String dimensions = codec.rotation % 180 == 0 ? width + "×" + height : height + "×" + width;
            Show.Step copy = new Show.Step(uri, name + " · " + dimensions + " · " + DETAILS[detail] + ".mp4", true);
            copy.duration = (int)((codec.duration + 500) / 1000);
            return source.withVideo(copy);
        } catch (ErrnoException | RuntimeException e) {
            throw new IOException("Проверьте доступ к файлу и поддержку кодека на устройстве", e);
        } finally {
            if (temp != null) temp.delete();
            Native.scaleClose(plan);
            BUSY.set(false);
        }
    }
}
