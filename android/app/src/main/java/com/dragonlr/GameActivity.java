package com.dragonlr;

import android.os.Bundle;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;

import org.libsdl.app.SDLActivity;

/**
 * SDL3 host activity with a transparent, multi-touch virtual gamepad overlay.
 */
public final class GameActivity extends SDLActivity {
    private TouchGamepadView touchGamepad;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        View content = findViewById(android.R.id.content);
        if (content instanceof FrameLayout) {
            touchGamepad = new TouchGamepadView(this);
            ((FrameLayout) content).addView(touchGamepad,
                    new FrameLayout.LayoutParams(
                            FrameLayout.LayoutParams.MATCH_PARENT,
                            FrameLayout.LayoutParams.MATCH_PARENT));
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (touchGamepad != null) touchGamepad.refreshPreferences();
    }

    @Override
    protected void onDestroy() {
        if (touchGamepad != null) touchGamepad.releaseAll();
        super.onDestroy();
    }

    static native void nativeSetButton(int button, boolean pressed);
    static native void nativeSetTrigger(int trigger, float value);
}
