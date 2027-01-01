package com.dragonlr.bt3;

import android.content.Context;
import android.opengl.GLSurfaceView;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;

import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

public final class ZWarriorsPreviewView extends GLSurfaceView {
    private final String gameDataDirectory;
    private final String modelPath;
    private final int movesFighterId;
    private float lastX;
    private float lastY;
    private boolean dragging;
    private boolean released;
    private final ScaleGestureDetector scaleDetector;

    public ZWarriorsPreviewView(Context context, String gameDataDirectory,
                                int movesFighterId, String modelPath) {
        super(context);
        this.gameDataDirectory = gameDataDirectory;
        this.movesFighterId = movesFighterId;
        this.modelPath = modelPath;
        setEGLContextClientVersion(3);
        setEGLConfigChooser(8, 8, 8, 8, 16, 0);
        setPreserveEGLContextOnPause(true);
        scaleDetector = new ScaleGestureDetector(context,
                new ScaleGestureDetector.SimpleOnScaleGestureListener() {
                    @Override public boolean onScale(ScaleGestureDetector detector) {
                        if (ZWarriorsPreviewNative.LOADED) {
                            final float delta = (detector.getScaleFactor() - 1.0f) * 1.5f;
                            queueEvent(() -> ZWarriorsPreviewNative.nativeZoomDelta(delta));
                        }
                        return true;
                    }
                });
        setRenderer(new Renderer() {
            @Override public void onSurfaceCreated(GL10 gl, EGLConfig config) {
                if (!ZWarriorsPreviewNative.LOADED) return;
                ZWarriorsPreviewNative.nativeOnSurfaceCreated();
                int[] parts = new int[12];
                int[] sizes = new int[7];
                java.util.Arrays.fill(parts, -1);
                java.util.Arrays.fill(sizes, 100);
                ZWarriorsPreviewNative.nativeSetCharacterEx(
                        ZWarriorsPreviewView.this.gameDataDirectory, "bt3",
                        ZWarriorsPreviewView.this.movesFighterId, 0, 0,
                        parts, sizes, ZWarriorsPreviewView.this.modelPath,
                        0, 0, 0, 0, 0, 0.0f, 1.0f, 0);
            }
            @Override public void onSurfaceChanged(GL10 gl, int width, int height) {
                if (ZWarriorsPreviewNative.LOADED)
                    ZWarriorsPreviewNative.nativeOnSurfaceChanged(width, height);
            }
            @Override public void onDrawFrame(GL10 gl) {
                if (ZWarriorsPreviewNative.LOADED)
                    ZWarriorsPreviewNative.nativeOnDrawFrame();
            }
        });
        setRenderMode(RENDERMODE_CONTINUOUSLY);
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        scaleDetector.onTouchEvent(event);
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                lastX = event.getX();
                lastY = event.getY();
                dragging = true;
                return true;
            case MotionEvent.ACTION_POINTER_DOWN:
                dragging = false;
                return true;
            case MotionEvent.ACTION_MOVE:
                if (dragging && event.getPointerCount() == 1 &&
                        ZWarriorsPreviewNative.LOADED) {
                    float x = event.getX();
                    float y = event.getY();
                    float dx = x - lastX;
                    float dy = y - lastY;
                    queueEvent(() -> ZWarriorsPreviewNative.nativeOrbit(
                            -dx * 0.45f, -dy * 0.35f));
                    lastX = x;
                    lastY = y;
                }
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
            case MotionEvent.ACTION_POINTER_UP:
                dragging = false;
                return true;
            default:
                return true;
        }
    }

    public void releasePreview() {
        if (released) return;
        released = true;
        if (ZWarriorsPreviewNative.LOADED) {
            CountDownLatch releasedLatch = new CountDownLatch(1);
            try {
                queueEvent(() -> {
                    try { ZWarriorsPreviewNative.nativeRelease(); }
                    finally { releasedLatch.countDown(); }
                });
                releasedLatch.await(750, TimeUnit.MILLISECONDS);
            } catch (Exception ignored) { }
        }
        onPause();
    }

    @Override protected void onDetachedFromWindow() {
        releasePreview();
        super.onDetachedFromWindow();
    }
}
