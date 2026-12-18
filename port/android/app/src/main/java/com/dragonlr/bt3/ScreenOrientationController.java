package com.dragonlr.bt3;

import android.app.Activity;
import android.content.pm.ActivityInfo;
import android.os.Looper;

/** Applies the active Lua mod's orientation request on Android's UI thread. */
final class ScreenOrientationController {
    private static volatile int requested =
            ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE;

    private ScreenOrientationController() {}

    static void apply(Activity activity, int orientation) {
        final int value = orientation == 0
                ? ActivityInfo.SCREEN_ORIENTATION_PORTRAIT
                : ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE;
        requested = value;
        Runnable change = () -> {
            if (!activity.isFinishing() && !activity.isDestroyed()) {
                activity.setRequestedOrientation(value);
            }
        };
        if (Looper.myLooper() == Looper.getMainLooper()) {
            change.run();
        } else {
            activity.runOnUiThread(change);
        }
    }

    static void reapply(Activity activity) {
        apply(activity, requested == ActivityInfo.SCREEN_ORIENTATION_PORTRAIT ? 0 : 1);
    }
}
