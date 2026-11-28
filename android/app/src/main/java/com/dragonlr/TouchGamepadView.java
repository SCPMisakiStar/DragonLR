package com.dragonlr;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.util.SparseIntArray;
import android.view.MotionEvent;
import android.view.View;

/** Transparent SDL virtual-gamepad overlay. Pointer IDs are tracked independently. */
final class TouchGamepadView extends View {
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final SparseIntArray pointerControls = new SparseIntArray();
    private final int[] pressedCounts = new int[18];
    private final android.content.SharedPreferences prefs;
    private int opacity = 58;
    private float scale = 1.0f;
    private boolean enabled = true;

    private static final int NONE = -1;
    private static final int[] BUTTON_IDS = {
        11, 12, 13, 14, 9, 10, 0, 1, 2, 3, 6, 4
    };
    private static final String[] LABELS = {
        "▲", "▼", "◀", "▶", "LB", "RB", "A", "B", "X", "Y", "START", "BACK"
    };

    TouchGamepadView(Context context) {
        super(context);
        prefs = context.getSharedPreferences("dragonlr_launcher", Context.MODE_PRIVATE);
        setLayerType(View.LAYER_TYPE_HARDWARE, null);
        setClickable(true);
        refreshPreferences();
    }

    void refreshPreferences() {
        enabled = prefs.getBoolean("touch_enabled", true);
        scale = Math.max(0.70f, Math.min(1.40f, prefs.getInt("touch_size", 100) / 100f));
        opacity = Math.max(20, Math.min(100, prefs.getInt("touch_opacity", 58)));
        invalidate();
    }

    private float radius() { return Math.min(getWidth(), getHeight()) * 0.047f * scale; }

    private float[][] centers() {
        float w = getWidth(), h = getHeight();
        return new float[][] {
            {w*.145f, h*.635f}, {w*.145f, h*.765f},
            {w*.080f, h*.700f}, {w*.210f, h*.700f},
            {w*.285f, h*.145f}, {w*.715f, h*.145f},
            {w*.875f, h*.700f}, {w*.810f, h*.635f},
            {w*.810f, h*.765f}, {w*.745f, h*.700f},
            {w*.565f, h*.900f}, {w*.435f, h*.900f}
        };
    }

    private float[][] triggerCenters() {
        return new float[][] {{getWidth()*.285f, getHeight()*.265f},
                              {getWidth()*.715f, getHeight()*.265f}};
    }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        if (!enabled || getWidth() == 0 || getHeight() == 0) return;
        int alpha = Math.round(190 * opacity / 100f);
        float r = radius();
        float[][] c = centers();
        for (int i = 0; i < c.length; i++) {
            boolean down = pressedCounts[BUTTON_IDS[i]] > 0;
            paint.setStyle(Paint.Style.FILL);
            paint.setColor((down ? 0xFF00CDE0 : 0xFF101B2B) & 0x00FFFFFF | ((down ? 225 : alpha) << 24));
            canvas.drawCircle(c[i][0], c[i][1], r, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(Math.max(2f, r*.055f));
            paint.setColor((0xFFB9EAF0 & 0x00FFFFFF) | ((int)(alpha*.9f) << 24));
            canvas.drawCircle(c[i][0], c[i][1], r, paint);
            paint.setStyle(Paint.Style.FILL);
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTextSize(i >= 10 ? r*.34f : r*.72f);
            paint.setFakeBoldText(true);
            paint.setColor(0xEEFFFFFF);
            canvas.drawText(LABELS[i], c[i][0], c[i][1] + paint.getTextSize()*.34f, paint);
        }
        float[][] triggers = triggerCenters();
        String[] names = {"LT", "RT"};
        for (int i=0;i<2;i++) {
            RectF rect = new RectF(triggers[i][0]-r*1.15f, triggers[i][1]-r*.52f,
                    triggers[i][0]+r*1.15f, triggers[i][1]+r*.52f);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(0x660D1727);
            canvas.drawRoundRect(rect, r*.3f, r*.3f, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(2f);
            paint.setColor(0x99B9EAF0);
            canvas.drawRoundRect(rect, r*.3f, r*.3f, paint);
            paint.setStyle(Paint.Style.FILL);
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTextSize(r*.42f);
            paint.setColor(0xEEFFFFFF);
            canvas.drawText(names[i], triggers[i][0], triggers[i][1]+paint.getTextSize()*.35f, paint);
        }
    }

    private int hit(float x, float y) {
        float r = radius()*1.22f;
        float[][] c = centers();
        for (int i=0;i<c.length;i++) {
            float dx=x-c[i][0], dy=y-c[i][1];
            if (dx*dx+dy*dy <= r*r) return BUTTON_IDS[i];
        }
        float[][] t=triggerCenters();
        for (int i=0;i<2;i++) {
            if (Math.abs(x-t[i][0]) < r*1.15f && Math.abs(y-t[i][1]) < r*.55f) return 16+i;
        }
        return NONE;
    }

    private void changeControl(int id, boolean down) {
        if (id == NONE) return;
        if (id >= 16) {
            int before=pressedCounts[id];
            pressedCounts[id]=Math.max(0, before+(down?1:-1));
            if ((before==0 && pressedCounts[id]>0) || (before>0 && pressedCounts[id]==0))
                GameActivity.nativeSetTrigger(id-16, pressedCounts[id]>0 ? 1f : 0f);
            return;
        }
        int before=pressedCounts[id];
        pressedCounts[id]=Math.max(0, before+(down?1:-1));
        if ((before==0 && pressedCounts[id]>0) || (before>0 && pressedCounts[id]==0))
            GameActivity.nativeSetButton(id, pressedCounts[id]>0);
        invalidate();
    }

    private void assignPointer(int pointerId, float x, float y) {
        int next=hit(x,y), old=pointerControls.get(pointerId,NONE);
        if (next==old) return;
        if (old!=NONE) changeControl(old,false);
        if (next!=NONE) changeControl(next,true);
        if (next==NONE) pointerControls.delete(pointerId);
        else pointerControls.put(pointerId,next);
    }

    private void releasePointer(int pointerId) {
        int old=pointerControls.get(pointerId,NONE);
        if (old!=NONE) changeControl(old,false);
        pointerControls.delete(pointerId);
    }

    void releaseAll() {
        for (int i=0;i<pointerControls.size();i++)
            changeControl(pointerControls.valueAt(i), false);
        pointerControls.clear();
        java.util.Arrays.fill(pressedCounts,0);
        invalidate();
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        if (!enabled) return false;
        int action=event.getActionMasked();
        int index=event.getActionIndex();
        switch(action) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN:
                assignPointer(event.getPointerId(index),event.getX(index),event.getY(index));
                return true;
            case MotionEvent.ACTION_MOVE:
                for(int i=0;i<event.getPointerCount();i++)
                    assignPointer(event.getPointerId(i),event.getX(i),event.getY(i));
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
                releasePointer(event.getPointerId(index));
                return true;
            case MotionEvent.ACTION_CANCEL:
                releaseAll();
                return true;
            default:
                return true;
        }
    }
}
