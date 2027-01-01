package io.github.kodkalcor.wallpaperdesk;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import android.view.View;
import android.widget.SeekBar;

// Only the two centre patches reach this view. A drag changes a clip
// rectangle, never the decoder, filter or backing bitmaps.
final class ScaleView extends View implements SeekBar.OnSeekBarChangeListener {
    private final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final SeekBar slider;
    private final float density;
    private ScaleJob.Frame sample;
    private float left, right;
    private boolean natural;

    ScaleView(Context context, SeekBar slider) {
        super(context);
        this.slider = slider;
        density = getResources().getDisplayMetrics().density;
        slider.setMax(100);
        slider.setProgress(50);
        slider.setContentDescription("Граница сравнения");
        slider.setOnSeekBarChangeListener(this);
        setBackgroundColor(0xff101929);
        show(null);
    }

    void show(ScaleJob.Frame frame) {
        sample = frame;
        slider.setEnabled(frame != null);
        invalidate();
    }

    void naturalSize(boolean enabled) {
        natural = enabled;
        paint.setFilterBitmap(!enabled);
        invalidate();
    }

    private void drawHalf(Canvas canvas, Bitmap bitmap, int degrees, float scale, float from, float to) {
        if (to <= from) return;
        canvas.save();
        canvas.clipRect(from, 0, to, getHeight());
        canvas.translate(natural ? getWidth() / 2 : getWidth() / 2f, natural ? getHeight() / 2 : getHeight() / 2f);
        canvas.rotate(degrees);
        canvas.scale(scale, scale);
        canvas.drawBitmap(bitmap, -bitmap.getWidth() / 2f, -bitmap.getHeight() / 2f, paint);
        canvas.restore();
    }

    @Override protected void onDraw(Canvas canvas) {
        if (sample == null) return;
        Bitmap image = sample.left;
        boolean turn = sample.rotation % 180 != 0;
        int w = turn ? image.getHeight() : image.getWidth();
        int h = turn ? image.getWidth() : image.getHeight();
        float scale = natural ? 1f : Math.min((float)getWidth() / w, (float)getHeight() / h);
        left = Math.max(0, (getWidth() - w * scale) / 2);
        right = getWidth() - left;
        float top = Math.max(0, (getHeight() - h * scale) / 2);
        float x = left + slider.getProgress() * (right - left) / 100;
        drawHalf(canvas, image, sample.rotation, scale, left, x);
        drawHalf(canvas, sample.right, sample.rotation, scale, x, right);
        if (x > left && x < right) {
            paint.setColor(0xff2356db);
            paint.setStrokeWidth(3 * density);
            canvas.drawLine(x, top, x, getHeight() - top, paint);
            paint.setColor(0xffffffff);
            paint.setStrokeWidth(density);
            canvas.drawLine(x, top, x, getHeight() - top, paint);
        }
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        if (sample == null || right <= left) return false;
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_MOVE ||
                action == MotionEvent.ACTION_UP)
            slider.setProgress(Math.round((event.getX() - left) * 100 / (right - left)));
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL)
            getParent().requestDisallowInterceptTouchEvent(false);
        if (action == MotionEvent.ACTION_UP) performClick();
        return true;
    }

    @Override public boolean performClick() {
        super.performClick();
        return true;
    }

    @Override public void onProgressChanged(SeekBar bar, int value, boolean fromUser) { invalidate(); }
    @Override public void onStartTrackingTouch(SeekBar bar) {}
    @Override public void onStopTrackingTouch(SeekBar bar) {}
}
