package com.dragonlr.bt3;

import android.os.Bundle;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.os.Build;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

/** SDL's activity with the on-screen controller on top (port/android/loader.cpp). */
public class GameActivity extends SDLActivity {
    static native boolean nativeRunning();
    static native boolean nativeSettingsOpen();
    static native void nativeButton(int button, boolean down);
    static native void nativeAxis(int axis, int value);

    @Override
    protected String[] getLibraries() {
        // libbt3.so is not named here: libmain.so loads it at the address it needs.
        return new String[] {"SDL3", "main"};
    }

    private void applyImmersiveMode() {
        Window window = getWindow();
        window.setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN,
                WindowManager.LayoutParams.FLAG_FULLSCREEN);
        final int flags = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION;
        window.getDecorView().setSystemUiVisibility(flags);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams params = window.getAttributes();
            params.layoutInDisplayCutoutMode =
                    WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            window.setAttributes(params);
        }
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        // Enforce landscape at runtime as well as in AndroidManifest.xml.
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
        applyImmersiveMode();
        getWindow().getDecorView().setOnSystemUiVisibilityChangeListener(
                visibility -> applyImmersiveMode());
        DiagnosticsManager.record("Actividad del juego iniciada.");
        if (mLayout != null) { // (null when SDL's libraries could not be loaded: SDL shows why)
            mLayout.addView(new TouchControls(this), new ViewGroup.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        }
    }

    @Override
    public void setRequestedOrientation(int requestedOrientation) {
        // SDL can request an orientation after its native window starts. Keep the game locked to landscape.
        super.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
    }

    @Override
    protected void onResume() {
        super.onResume();
        super.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
        applyImmersiveMode();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            applyImmersiveMode();
        }
    }

    /** Called by the native Start + Select menu to return to the app's launcher. */
    public void returnToLauncher() {
        runOnUiThread(() -> {
            if (isFinishing()) return;
            DiagnosticsManager.record("Regresando al Launcher desde el menú Start + Select.");
            Intent launcher = new Intent(GameActivity.this, LauncherActivity.class);
            launcher.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK
                    | Intent.FLAG_ACTIVITY_CLEAR_TOP
                    | Intent.FLAG_ACTIVITY_SINGLE_TOP);
            startActivity(launcher);
            finish();
        });
    }

    @Override
    protected void onDestroy() {
        DiagnosticsManager.record("Actividad del juego cerrada.");
        super.onDestroy();
    }
}
