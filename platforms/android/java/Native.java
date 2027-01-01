package io.github.kodkalcor.wallpaperdesk;

import android.graphics.Bitmap;
import android.view.Surface;
import java.security.GeneralSecurityException;
import java.security.KeyFactory;
import java.security.Signature;
import java.security.spec.X509EncodedKeySpec;

final class Native {
    static { System.loadLibrary("wallpaperdesk"); }
    private Native() {}

    static native long allocate();
    static native void dispose(long deck);
    static native boolean add(long deck, int seconds, int minute, int fit);
    static native void appearance(long deck, boolean dark);
    static native int start(long deck, int mode, int seed, int index, int local);
    static native void ready(long deck, boolean video, long duration, long now, int local);
    static native int tick(long deck, long now, int local, boolean active, int fade);
    static native int delay(long deck, long now, int fade);
    static native int move(long deck, int direction, long now, int fade);
    static native int skip(long deck, long now);
    static native void stage(long deck, boolean video, long duration, long now, boolean outgoingPhoto);
    static native int weight(long deck, long now);
    static native void commit(long deck, long now, int local);
    static native void cancel(long deck);
    static native void length(long deck, int item, int duration);
    static native void hidden(long deck, long now, boolean count);
    static native int[] follow(long deck, long now, int local, int fade, boolean hold);
    static native byte[][] parse(byte[] source);
    static native String[] catalog(byte[] document, String installed);
    static native int[] scaleSizes(int w, int h);
    static native int[] scaleChoice(int w, int h, int displayW, int displayH, int fit, int mask);
    static native long scaleOpen(int w, int h, int target, int detail, int[] dimensions);
    static native boolean scaleFrame(long handle, boolean output, java.nio.ByteBuffer y,
            java.nio.ByteBuffer u, java.nio.ByteBuffer v, int[] layout);
    static native boolean scaleCompare(long handle, int matrix, boolean full,
                                       android.graphics.Bitmap left, android.graphics.Bitmap right);
    static native void scaleClose(long handle);

    // Called only by the C23 catalog parser. Use the platform's RSA provider.
    private static boolean verifySignature(byte[] key, byte[] body, byte[] signed) {
        try {
            Signature verifier = Signature.getInstance("SHA256withRSA");
            verifier.initVerify(KeyFactory.getInstance("RSA").generatePublic(new X509EncodedKeySpec(key)));
            verifier.update(body);
            return verifier.verify(signed);
        } catch (GeneralSecurityException | RuntimeException e) { return false; }
    }

    static native long surface(Surface surface);
    static native void release(long graphics);
    static native int texture(long graphics, int slot);
    static native void discard(long graphics, int slot);
    static native boolean render(long graphics, int slot, int weight, boolean defer);
    static native boolean swap(long graphics);
    static boolean present(long graphics, int slot, int weight) {
        return render(graphics, slot, weight, false);
    }
    static native boolean photo(long graphics, int slot, Bitmap bitmap, int fit);
    static native int frame(long graphics, int slot, float[] transform, int width, int height,
                            int fit, int fps, long timestampNanos, boolean force);
}
