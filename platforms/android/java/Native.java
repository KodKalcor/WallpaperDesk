package io.github.kodkalcor.wallpaperdesk;

import android.graphics.Bitmap;
import android.view.Surface;

final class Native {
    static { System.loadLibrary("wallpaperdesk"); }
    private Native() {}

    static native long allocate();
    static native void dispose(long deck);
    static native boolean add(long deck, int seconds, int minute, int fit);
    static native void appearance(long deck, boolean dark);
    static native int start(long deck, int mode, int seed, int index, int local);
    static native void ready(long deck, boolean video, long duration, long now, int local);
    static native int tick(long deck, long now, int local, boolean active);
    static native int delay(long deck, long now);
    static native int move(long deck, int direction);
    static native int skip(long deck);
    static native byte[][] parse(byte[] source);

    static native long surface(Surface surface);
    static native void release(long graphics);
    static native int texture(long graphics);
    static native boolean photo(long graphics, Bitmap bitmap, int fit);
    static native int frame(long graphics, float[] transform, int width, int height,
                            int fit, int fps, long timestampNanos, boolean force);
}
