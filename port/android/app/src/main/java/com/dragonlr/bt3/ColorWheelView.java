package com.dragonlr.bt3;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RadialGradient;
import android.graphics.Shader;
import android.graphics.SweepGradient;
import android.view.MotionEvent;
import android.view.View;

/** The round colour picker: the angle is the hue, the distance from the middle the saturation. */
final class ColorWheelView extends View {
    interface Listener {
        void onColor(int rgb);
    }

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Listener listener;
    private Shader hues, whitening;
    private float hue, saturation, value = 1;
    private float centre, radius;

    ColorWheelView(Context context, int rgb, Listener listener) {
        super(context);
        this.listener = listener;
        float[] hsv = toHsv(rgb);
        hue = hsv[0];
        saturation = hsv[1];
        value = Math.max(0.25f, hsv[2]);
    }

    /** 0.25..1: darker colours than that could not be seen over the game. */
    void setValue(float next) {
        value = Math.max(0.25f, Math.min(1, next));
        invalidate();
        listener.onColor(color());
    }

    float getValue() { return value; }

    int color() { return fromHsv(hue, saturation, value); }

    @Override
    protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        centre = Math.min(w, h) / 2f;
        radius = centre * 0.90f; // room for the marker
        hues = new SweepGradient(centre, centre, new int[] {0xFFFF0000, 0xFFFFFF00, 0xFF00FF00,
                0xFF00FFFF, 0xFF0000FF, 0xFFFF00FF, 0xFFFF0000}, null);
        whitening = new RadialGradient(centre, centre, Math.max(1, radius), 0xFFFFFFFF, 0x00FFFFFF,
                Shader.TileMode.CLAMP);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0xFF000000);
        paint.setShader(hues);
        canvas.drawCircle(centre, centre, radius, paint);
        paint.setShader(whitening);
        canvas.drawCircle(centre, centre, radius, paint);
        paint.setShader(null);
        paint.setColor(Math.round((1 - value) * 255) << 24); // the brightness, as a shade over the wheel
        canvas.drawCircle(centre, centre, radius, paint);

        double angle = Math.toRadians(hue);
        float x = centre + (float) Math.cos(angle) * saturation * radius;
        float y = centre + (float) Math.sin(angle) * saturation * radius;
        paint.setColor(0xFF000000 | color());
        canvas.drawCircle(x, y, radius * 0.085f, paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(radius * 0.035f);
        paint.setColor(0xFFFFFFFF);
        canvas.drawCircle(x, y, radius * 0.085f, paint);
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_MOVE) {
            pick(e.getX(0), e.getY(0));
        }
        return true;
    }

    private void pick(float x, float y) {
        float dx = x - centre, dy = y - centre;
        hue = (float) ((Math.toDegrees(Math.atan2(dy, dx)) + 360) % 360);
        saturation = radius > 0 ? Math.min(1, (float) Math.hypot(dx, dy) / radius) : 0;
        invalidate();
        listener.onColor(color());
    }

    /** RGB from hue in degrees, saturation and value in 0..1. */
    static int fromHsv(float h, float s, float v) {
        float sector = (h % 360) / 60;
        float chroma = v * s, second = chroma * (1 - Math.abs(sector % 2 - 1)), base = v - chroma;
        float r = 0, g = 0, b = 0;
        switch ((int) sector) {
            case 0: r = chroma; g = second; break;
            case 1: r = second; g = chroma; break;
            case 2: g = chroma; b = second; break;
            case 3: g = second; b = chroma; break;
            case 4: r = second; b = chroma; break;
            default: r = chroma; b = second; break;
        }
        return (Math.round((r + base) * 255) << 16) | (Math.round((g + base) * 255) << 8)
                | Math.round((b + base) * 255);
    }

    static float[] toHsv(int rgb) {
        float r = ((rgb >> 16) & 255) / 255f, g = ((rgb >> 8) & 255) / 255f, b = (rgb & 255) / 255f;
        float max = Math.max(r, Math.max(g, b)), span = max - Math.min(r, Math.min(g, b));
        float h = 0;
        if (span > 0) {
            h = max == r ? (g - b) / span : max == g ? (b - r) / span + 2 : (r - g) / span + 4;
            h = (h * 60 + 360) % 360;
        }
        return new float[] {h, max > 0 ? span / max : 0, max};
    }
}
