package io.github.kodkalcor.wallpaperdesk;

import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Matrix;
import android.media.ExifInterface;
import android.media.MediaMetadataRetriever;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.util.LruCache;
import android.widget.ImageView;

import java.io.IOException;
import java.io.InputStream;
import java.lang.ref.WeakReference;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

final class Pictures {
    // Lives only as long as the editor. A recycled row may have a new request
    // by the time the decoder finishes. Never post stale thumbnails to it.
    private static final class Job {
        volatile boolean cancelled;
    }

    private final ExecutorService queue = Executors.newSingleThreadExecutor();
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final LruCache<String, Bitmap> images = new LruCache<String, Bitmap>(4096) {
        @Override protected int sizeOf(String key, Bitmap image) {
            return Math.max(1, image.getAllocationByteCount() / 1024);
        }
    };
    private volatile boolean closed;

    void close() {
        closed = true;
        queue.shutdownNow();
        images.evictAll();
    }

    void bind(ImageView view, Show.Step step, boolean large) {
        if (view.getTag() instanceof Job) ((Job)view.getTag()).cancelled = true;
        view.setImageDrawable(null);
        if (closed || step == null) return;
        String key = (large ? "large/" : "row/") + (step.uri.isEmpty() ? step.name : step.uri);
        Bitmap found = images.get(key);
        if (found != null) { view.setImageBitmap(found); return; }
        Job job = new Job();
        view.setTag(job);
        WeakReference<ImageView> ref = new WeakReference<>(view);
        Context app = view.getContext().getApplicationContext();
        queue.execute(() -> {
            if (job.cancelled || closed) return;
            try {
                int w = large ? 672 : 168, h = large ? 378 : 94;
                Bitmap thumbnail = step.video ? poster(app, step, w, h) : decode(app, step, w, h, true);
                if (thumbnail == null || closed) return;
                images.put(key, thumbnail);
                ui.post(() -> {
                    ImageView dest = ref.get();
                    if (dest != null && !closed && dest.getTag() == job)
                        dest.setImageBitmap(thumbnail);
                });
            } catch (IOException | RuntimeException | OutOfMemoryError ignored) {}
        });
    }

    private static Bitmap poster(Context app, Show.Step step, int w, int h) throws IOException {
        if (Build.VERSION.SDK_INT < 27) return null;
        MediaMetadataRetriever reader = new MediaMetadataRetriever();
        try (AssetFileDescriptor fd = step.descriptor(app)) {
            reader.setDataSource(fd.getFileDescriptor(), fd.getStartOffset(),
                    fd.getLength() < 0 ? Long.MAX_VALUE : fd.getLength());
            return reader.getScaledFrameAtTime(0, MediaMetadataRetriever.OPTION_CLOSEST_SYNC, w, h);
        } finally { reader.release(); }
    }

    static Bitmap decode(Context context, Show.Step step, int width, int height, boolean small) throws IOException {
        BitmapFactory.Options options = new BitmapFactory.Options();
        options.inJustDecodeBounds = true;
        try (InputStream stream = step.open(context)) { BitmapFactory.decodeStream(stream, null, options); }
        int w = options.outWidth, h = options.outHeight;
        if (w <= 0 || h <= 0 || w > 65536 || h > 65536) throw new IOException("size");
        int orientation = 1;
        if ("image/jpeg".equals(options.outMimeType) || "image/heif".equals(options.outMimeType)) {
            try (InputStream stream = step.open(context)) {
                orientation = new ExifInterface(stream).getAttributeInt(ExifInterface.TAG_ORIENTATION, 1);
            } catch (IOException ignored) {}
        }
        options.inSampleSize = 1;
        int targetW = orientation >= 5 ? height : width;
        int targetH = orientation >= 5 ? width : height;
        while (Math.max(w, h) > (small ? 1600 : 4096) || (long)w * h > (small ? 786432 : 8388608) ||
                ((small || step.fit != 3) && w / 2 >= targetW && h / 2 >= targetH && targetW > 0 && targetH > 0)) {
            w /= 2;
            h /= 2;
            options.inSampleSize *= 2;
        }
        options.inJustDecodeBounds = false;
        options.inPreferredConfig = Bitmap.Config.ARGB_8888;
        Bitmap image;
        try (InputStream stream = step.open(context)) { image = BitmapFactory.decodeStream(stream, null, options); }
        if (image == null) throw new IOException("decode");
        if (orientation < 2 || orientation > 8) return image;
        Matrix m = new Matrix();
        switch (orientation) {
            case 2: m.setScale(-1, 1); break;
            case 3: m.setRotate(180); break;
            case 4: m.setScale(1, -1); break;
            case 5: m.setRotate(90); m.postScale(-1, 1); break;
            case 6: m.setRotate(90); break;
            case 7: m.setRotate(-90); m.postScale(-1, 1); break;
            case 8: m.setRotate(-90); break;
        }
        Bitmap rotated = Bitmap.createBitmap(image, 0, 0, image.getWidth(), image.getHeight(), m, true);
        if (rotated != image) image.recycle();
        return rotated;
    }
}
