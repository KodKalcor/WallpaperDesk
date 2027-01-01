package io.github.kodkalcor.wallpaperdesk;

import android.content.res.AssetFileDescriptor;
import android.graphics.ImageFormat;
import android.graphics.Rect;
import android.media.Image;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.media.MediaMuxer;
import android.os.SystemClock;
import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;

// Platform adapter for a single offline transcode. Native code owns the
// filters and pixel buffers. No Surface, player or audio device is opened.
final class ScaleCodec implements AutoCloseable {
    private static final int EOS = MediaCodec.BUFFER_FLAG_END_OF_STREAM;
    private static final int FLEXIBLE = MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible;
    private final MediaExtractor source = new MediaExtractor();
    private final MediaCodec.BufferInfo decoded = new MediaCodec.BufferInfo();
    private final MediaCodec.BufferInfo encoded = new MediaCodec.BufferInfo();
    private final MediaCodec.BufferInfo packet = new MediaCodec.BufferInfo();
    private final int[] layout = new int[12];
    private MediaExtractor sound;
    private MediaCodec decoder, encoder;
    private MediaMuxer mux;
    private MediaFormat input, audioFormat;
    private ByteBuffer samples;
    private int rate, videoTrack = -1, audioTrack = -1;
    private boolean sourceEnd, videoEnd, encoderEnd, complete, pending;
    private int written, audioCount;
    private long origin = Long.MIN_VALUE, time = -1, last = -1, soundTime = -1;
    int w, h, rotation;
    long duration;

    static int number(MediaFormat f, String key, int fallback) {
        return f.containsKey(key) ? f.getInteger(key) : fallback;
    }

    boolean audio() { return audioFormat != null; }

    void read(AssetFileDescriptor fd) throws IOException {
        source.setDataSource(fd);
        for (int i = 0; i < source.getTrackCount(); i++) {
            MediaFormat track = source.getTrackFormat(i);
            String mime = track.getString(MediaFormat.KEY_MIME);
            if (mime == null) continue;
            if (mime.startsWith("video/") && input == null) {
                source.selectTrack(i);
                input = track;
            } else if (mime.startsWith("audio/") && !audio()) {
                if (!MediaFormat.MIMETYPE_AUDIO_AAC.equals(mime))
                    throw new IOException("Для сохранения звука на Android нужна дорожка AAC");
                audioFormat = track;
                sound = new MediaExtractor();
                sound.setDataSource(fd);
                sound.selectTrack(i);
            }
        }
        if (input == null || !input.containsKey(MediaFormat.KEY_DURATION))
            throw new IOException("Не удалось определить длительность видео");
        w = input.getInteger(MediaFormat.KEY_WIDTH);
        h = input.getInteger(MediaFormat.KEY_HEIGHT);
        duration = input.getLong(MediaFormat.KEY_DURATION);
        rotation = number(input, MediaFormat.KEY_ROTATION, 0);
        rate = number(input, MediaFormat.KEY_FRAME_RATE, 30);
        if (rate < 1) rate = 30;
        if (rate > 60 || duration <= 0 || duration > 86400000000L ||
                rotation < 0 || rotation > 270 || rotation % 90 != 0)
            throw new IOException("Поддерживается видео до 60 кадров/с и 24 часов");
        int transfer = number(input, MediaFormat.KEY_COLOR_TRANSFER, 0);
        if (transfer == MediaFormat.COLOR_TRANSFER_ST2084 || transfer == MediaFormat.COLOR_TRANSFER_HLG ||
                input.containsKey(MediaFormat.KEY_HDR_STATIC_INFO))
            throw new IOException("Для апскейла выберите видео SDR");
    }

    private int bitrate(int width, int height) {
        return (int)Math.max(2000000L, Math.min(60000000L, (long)width * height * rate / 4));
    }

    long estimate(int width, int height) {
        return duration * (bitrate(width, height) + (audio() ? 512000L : 0)) / 8000000 + (1 << 20);
    }

    static final class Choice {
        final String codec;
        final MediaFormat format;
        Choice(String name, MediaFormat format) { codec = name; this.format = format; }
    }

    Choice encoder(int width, int height) {
        if (width <= 0 || height <= 0) return null;
        MediaFormat out = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width, height);
        out.setInteger(MediaFormat.KEY_COLOR_FORMAT, FLEXIBLE);
        out.setInteger(MediaFormat.KEY_FRAME_RATE, rate);
        out.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 2);
        for (String key : new String[]{MediaFormat.KEY_COLOR_STANDARD,
                MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.KEY_COLOR_RANGE}) {
            if (number(input, key, 0) > 0) out.setInteger(key, input.getInteger(key));
        }
        int desired = bitrate(width, height);
        for (MediaCodecInfo info : new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos()) {
            if (!info.isEncoder()) continue;
            try {
                MediaCodecInfo.CodecCapabilities caps = info.getCapabilitiesForType(MediaFormat.MIMETYPE_VIDEO_AVC);
                MediaCodecInfo.VideoCapabilities video = caps.getVideoCapabilities();
                if (video == null || !video.areSizeAndRateSupported(width, height, rate)) continue;
                int actual = video.getBitrateRange().clamp(desired);
                if (actual < desired / 2) continue;
                out.setInteger(MediaFormat.KEY_BIT_RATE, actual);
                if (caps.isFormatSupported(out)) return new Choice(info.getName(), out);
            } catch (IllegalArgumentException ignored) {}
        }
        return null;
    }

    private void configureDecoder() throws IOException {
        input.setInteger(MediaFormat.KEY_COLOR_FORMAT, FLEXIBLE);
        input.setInteger(MediaFormat.KEY_ROTATION, 0);
        decoder = MediaCodec.createDecoderByType(input.getString(MediaFormat.KEY_MIME));
        decoder.configure(input, null, null, 0);
    }

    private void configure(ScaleJob job, File file) throws IOException {
        Choice selected = encoder(job.width, job.height);
        if (selected == null)
            throw new IOException("Кодек устройства не поддерживает этот размер или частоту. Выберите меньший размер");
        configureDecoder();
        encoder = MediaCodec.createByCodecName(selected.codec);
        encoder.configure(selected.format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
        if (audio()) samples = ByteBuffer.allocateDirect(1024 * 1024);
        mux = new MediaMuxer(file.getAbsolutePath(), MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4);
        mux.setOrientationHint(rotation);
        decoder.start();
        encoder.start();
    }

    private void transfer(Image image, boolean output, int width, int height, long plan) throws IOException {
        if (image == null || image.getFormat() != ImageFormat.YUV_420_888)
            throw new IOException("Кодек не предоставил кадр YUV 4:2:0");
        Rect rect = image.getCropRect();
        Image.Plane[] planes = image.getPlanes();
        if (rect.left < 0 || rect.top < 0 || ((rect.left | rect.top) & 1) != 0 || planes.length != 3 ||
                rect.width() < width || rect.height() < height ||
                (!output && (rect.width() != width || rect.height() != height)))
            throw new IOException("Размер кадра изменился во время обработки");
        for (int c = 0; c < 3; c++) {
            ByteBuffer data = planes[c].getBuffer();
            int row = planes[c].getRowStride(), pixel = planes[c].getPixelStride();
            int unit = c == 0 ? 1 : 2;
            long offset = data.position() + (long)(rect.top / unit) * row + (long)(rect.left / unit) * pixel;
            if (offset > data.limit() || (output && data.isReadOnly()))
                throw new IOException("Недоступная область кадра");
            layout[c * 4] = (int)offset;
            layout[c * 4 + 1] = data.limit();
            layout[c * 4 + 2] = row;
            layout[c * 4 + 3] = pixel;
        }
        if (!Native.scaleFrame(plan, output, planes[0].getBuffer(), planes[1].getBuffer(),
                planes[2].getBuffer(), layout)) throw new IOException("Неполный кадр видео");
    }

    private boolean input() throws IOException {
        if (sourceEnd) return false;
        int n = decoder.dequeueInputBuffer(0);
        if (n < 0) return false;
        ByteBuffer data = decoder.getInputBuffer(n);
        if (data == null) throw new IOException("Нет буфера декодера");
        int size = source.readSampleData(data, 0);
        if (size < 0) {
            decoder.queueInputBuffer(n, 0, 0, 0, EOS);
            sourceEnd = true;
        } else {
            if (size > data.capacity() || (source.getSampleFlags() & MediaExtractor.SAMPLE_FLAG_ENCRYPTED) != 0)
                throw new IOException("Нужен обычный локальный ролик без защиты");
            decoder.queueInputBuffer(n, 0, size, source.getSampleTime(), 0);
            source.advance();
        }
        return true;
    }

    private boolean decode(long plan) throws IOException {
        if (pending || videoEnd) return false;
        int n = decoder.dequeueOutputBuffer(decoded, 5000);
        if (n < 0) return n == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED;
        videoEnd = (decoded.flags & EOS) != 0;
        try {
            if (decoded.size > 0 && (decoded.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) == 0) {
                // Some platform extractors expose the initial MP4 composition
                // offset for reordered frames. Use the first displayed image
                // as zero while retaining every subsequent VFR interval.
                if (origin == Long.MIN_VALUE) origin = decoded.presentationTimeUs;
                long stamp = decoded.presentationTimeUs - origin;
                if (stamp < 0 || stamp <= time || stamp > duration + 334000)
                    throw new IOException("Неверный порядок кадров видео");
                // The codec owns this image until releaseOutputBuffer.
                transfer(decoder.getOutputImage(n), false, w, h, plan);
                time = stamp;
                pending = true;
            }
        } finally { decoder.releaseOutputBuffer(n, false); }
        return true;
    }

    private int color(MediaFormat format, String key) {
        int value = number(format, key, 0);
        return value != 0 ? value : number(input, key, 0);
    }

    ScaleJob.Frame preview(ScaleJob job, long plan, int sample, int patchW, int patchH) throws IOException {
        // PTS can begin after zero on a file with composition offsets. Seek
        // back to a sync point and discard earlier frames before scaling.
        long first = Math.max(0, source.getSampleTime());
        long target = duration * (15 + 35 * sample) / 100;
        if (first > Long.MAX_VALUE - duration) throw new IOException("Неверное время начала видео");
        source.seekTo(first + target, MediaExtractor.SEEK_TO_PREVIOUS_SYNC);
        configureDecoder();
        decoder.start();
        long started = SystemClock.elapsedRealtime();
        while (!videoEnd) {
            job.check();
            if (SystemClock.elapsedRealtime() - started > 20000)
                throw new IOException("Не удалось найти кадр. Выберите другой момент");
            input();
            int n = decoder.dequeueOutputBuffer(decoded, 5000);
            if (n < 0) continue;
            videoEnd = (decoded.flags & EOS) != 0;
            try {
                if (decoded.size <= 0 || (decoded.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0 ||
                        decoded.presentationTimeUs < first + target) continue;
                long stamp = decoded.presentationTimeUs - first;
                if (stamp > duration + 334000) break;
                MediaFormat format = decoder.getOutputFormat(n);
                int standard = color(format, MediaFormat.KEY_COLOR_STANDARD);
                int matrix = standard == MediaFormat.COLOR_STANDARD_BT2020 ? 2 :
                        standard == MediaFormat.COLOR_STANDARD_BT709 ||
                        (standard == 0 && (w >= 1280 || h > 576)) ? 1 : 0;
                boolean full = color(format, MediaFormat.KEY_COLOR_RANGE) == MediaFormat.COLOR_RANGE_FULL;
                transfer(decoder.getOutputImage(n), false, w, h, plan);
                job.check();
                ScaleJob.Frame frame = new ScaleJob.Frame(patchW, patchH, rotation, stamp);
                if (!Native.scaleCompare(plan, matrix, full, frame.left, frame.right))
                    throw new IOException("Не удалось сравнить кадры");
                return frame;
            } finally { decoder.releaseOutputBuffer(n, false); }
        }
        throw new IOException("Не удалось получить кадр. Выберите другой момент");
    }

    private boolean encode(ScaleJob job, long plan) throws IOException {
        if ((!pending && !videoEnd) || encoderEnd) return false;
        int n = encoder.dequeueInputBuffer(5000);
        if (n < 0) return false;
        if (!pending) {
            encoder.queueInputBuffer(n, 0, 0, duration, EOS);
            encoderEnd = true;
        } else {
            transfer(encoder.getInputImage(n), true, job.width, job.height, plan);
            encoder.queueInputBuffer(n, 0, job.width * job.height * 3 / 2, time, 0);
            pending = false;
            job.frames++;
            job.progress = (int)Math.min(990, time * 1000 / duration);
        }
        return true;
    }

    private void copyAudio(ScaleJob job, long until) throws IOException {
        if (sound == null) return;
        while (sound.getSampleTrackIndex() >= 0 && sound.getSampleTime() <= until) {
            job.check();
            long stamp = sound.getSampleTime();
            if (stamp < 0) { sound.advance(); continue; }
            if (stamp <= soundTime || (sound.getSampleFlags() & MediaExtractor.SAMPLE_FLAG_ENCRYPTED) != 0)
                throw new IOException("Не удалось сохранить звуковую дорожку");
            samples.clear();
            int size = sound.readSampleData(samples, 0);
            if (size <= 0 || size > samples.capacity()) throw new IOException("Неполный пакет AAC");
            packet.set(0, size, stamp, MediaCodec.BUFFER_FLAG_KEY_FRAME);
            mux.writeSampleData(audioTrack, samples, packet);
            audioCount++;
            soundTime = stamp;
            sound.advance();
        }
    }

    private boolean output(ScaleJob job) throws IOException {
        int n = encoder.dequeueOutputBuffer(encoded, encoderEnd ? 5000 : 0);
        if (n == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
            if (videoTrack >= 0) throw new IOException("Кодек изменил формат записи");
            videoTrack = mux.addTrack(encoder.getOutputFormat());
            if (audio()) audioTrack = mux.addTrack(audioFormat);
            mux.start();
            return true;
        }
        if (n < 0) return false;
        try {
            if (encoded.size > 0 && (encoded.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) == 0) {
                long stamp = encoded.presentationTimeUs;
                ByteBuffer data = encoder.getOutputBuffer(n);
                if (videoTrack < 0 || data == null || stamp <= last)
                    throw new IOException("Кодек нарушил порядок кадров");
                copyAudio(job, stamp);
                mux.writeSampleData(videoTrack, data, encoded);
                last = stamp;
                written++;
            }
            complete = (encoded.flags & EOS) != 0;
        } finally { encoder.releaseOutputBuffer(n, false); }
        return true;
    }

    void write(ScaleJob job, long plan, File file) throws IOException {
        configure(job, file);
        long alive = SystemClock.elapsedRealtime();
        while (!complete) {
            job.check();
            boolean moved = output(job);
            moved |= input();
            moved |= decode(plan);
            moved |= encode(job, plan);
            long now = SystemClock.elapsedRealtime();
            if (moved) alive = now;
            if (now - alive > 15000) throw new IOException("Кодек не отвечает");
            if (file.length() > ScaleJob.LIMIT) throw new IOException("Копия превысила 4 ГиБ");
        }
        if (written == 0 || written != job.frames) throw new IOException("Кодек пропустил кадры");
        copyAudio(job, Long.MAX_VALUE);
        if (audio() && audioCount == 0) throw new IOException("Пустая звуковая дорожка");
        // An explicit MP4 end marker preserves the duration of a variable-rate final frame.
        if (duration > last) {
            packet.set(0, 0, duration, EOS);
            mux.writeSampleData(videoTrack, ByteBuffer.allocateDirect(1), packet);
        }
        mux.stop();
        mux.release();
        mux = null;
    }

    @Override public void close() {
        try { if (encoder != null) encoder.release(); } catch (RuntimeException ignored) {}
        try { if (decoder != null) decoder.release(); } catch (RuntimeException ignored) {}
        try { if (mux != null) mux.release(); } catch (RuntimeException ignored) {}
        if (sound != null) sound.release();
        source.release();
    }
}
