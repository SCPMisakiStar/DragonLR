package com.dragonlr.bt3;

import android.os.Bundle;
import android.app.Activity;
import android.net.Uri;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.os.Build;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

import org.libsdl.app.SDLActivity;

/** SDL's activity with the on-screen controller on top (port/android/loader.cpp). */
public class GameActivity extends SDLActivity {
    private static final int REQUEST_EXPORT_TOUCH_PROFILE = 7410;
    private static final int REQUEST_IMPORT_TOUCH_PROFILE = 7411;
    private TouchControls touchControls;
    private BluetoothTransport bluetoothTransport;
    private LinearLayout touchEditorToolbar;
    private TextView touchEditorVisibilityButton;
    private TextView touchEditorCollapseButton;
    private View touchEditorActions;
    private View touchColorPanel;
    private View touchAddPanel;
    private android.os.PowerManager thermalPowerManager;
    private android.os.PowerManager.OnThermalStatusChangedListener thermalStatusListener;
    private android.window.OnBackInvokedCallback systemBackCallback;

    static native boolean nativeRunning();
    static native boolean nativeSettingsOpen();
    static native boolean nativeToggleSettings();
    static native boolean nativeMenuTouch();
    /** The app left (true) or came back to (false) the screen: the game stops at its next vertical blank / goes on. */
    static native void nativeAppPause(boolean paused);
    /** Android's thermal status (PowerManager.THERMAL_STATUS_*: 0 none .. 3 severe .. 6 shutdown). */
    static native void nativeThermal(int status);
    /** 0: is the MISC button on screen? 1: the player tapped it (opens the short settings list). */
    static native boolean nativeMiscButton(int click);
    static native void nativeButton(int button, boolean down);
    static native void nativeAxis(int axis, int value);
    static native void nativeTrimCaches();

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

    // SDL may request portrait again after creating its window; keep the game in landscape.
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        bluetoothTransport = new BluetoothTransport(this);
        // GameActivity runs in :game, so install a Java crash handler in this process too.
        DiagnosticsManager.installCrashHandler(this);
        DiagnosticsManager.attachSession(this, getIntent() != null ? getIntent().getStringExtra("dragonlr.diagnostic.path") : null);
        // Enforce landscape at runtime as well as in AndroidManifest.xml.
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
        applyImmersiveMode();
        if (Build.VERSION.SDK_INT >= 33) {
            systemBackCallback = this::onBackPressed;
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                    android.window.OnBackInvokedDispatcher.PRIORITY_OVERLAY, systemBackCallback);
        }
        watchThermal();
        getWindow().getDecorView().setOnSystemUiVisibilityChangeListener(
                visibility -> applyImmersiveMode());
        String diagnosticPath = getIntent() != null ? getIntent().getStringExtra("dragonlr.diagnostic.path") : null;
        DiagnosticsManager.recordToPath(diagnosticPath, "Actividad del juego iniciada.");
        DiagnosticsManager.recordToPath(diagnosticPath, "Proceso Android PID=" + android.os.Process.myPid());
        if (mLayout != null) { // (null when SDL's libraries could not be loaded: SDL shows why)
            touchControls = new TouchControls(this);
            mLayout.addView(touchControls, new ViewGroup.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        }
    }

    /** Tells the game how hot the phone is (API 29+), so it can spend less before Android throttles it. */
    private void watchThermal() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            return;
        }
        thermalPowerManager = (android.os.PowerManager) getSystemService(android.content.Context.POWER_SERVICE);
        if (thermalPowerManager == null) {
            return;
        }
        try {
            nativeThermal(thermalPowerManager.getCurrentThermalStatus());
            thermalStatusListener = status -> {
                try {
                    nativeThermal(status);
                } catch (UnsatisfiedLinkError ignored) {
                    // the game library is not loaded (yet)
                }
            };
            thermalPowerManager.addThermalStatusListener(getMainExecutor(), thermalStatusListener);
        } catch (RuntimeException | UnsatisfiedLinkError ignored) {
            thermalStatusListener = null;
            // a device without thermal reporting: the game just keeps its settings
        }
    }

    private void stopWatchingThermal() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            return;
        }
        if (thermalPowerManager != null && thermalStatusListener != null) {
            try {
                thermalPowerManager.removeThermalStatusListener(thermalStatusListener);
            } catch (RuntimeException ignored) {
                // The system service may already be shutting down with this Activity.
            }
        }
        thermalStatusListener = null;
        thermalPowerManager = null;
    }

    @Override
    public void setRequestedOrientation(int requestedOrientation) {
        // SDL can request an orientation after its native window starts. Keep the game locked to landscape.
        super.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
    }

    @Override
    public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        // Release unpinned renderer caches as soon as Android reports foreground
        // memory pressure; waiting for CRITICAL leaves no room for recovery.
        if (level >= android.content.ComponentCallbacks2.TRIM_MEMORY_RUNNING_LOW) {
            nativeTrimCaches();
        }
    }

    @Override
    public void onLowMemory() {
        super.onLowMemory();
        nativeTrimCaches();
    }

    @Override
    protected void onPause() {
        /* Release synthetic buttons and axes while the native SDL bridge is still alive. */
        if (touchControls != null) {
            touchControls.releaseForInactiveWindow();
        }
        nativeAppPause(true);
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        nativeAppPause(false);
        super.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
        applyImmersiveMode();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            applyImmersiveMode();
        } else if (touchControls != null) {
            /* Do not leave synthetic inputs held while Android has taken window focus. */
            touchControls.releaseForInactiveWindow();
        }
    }

    /** Opens the Android touch-layout editor above the running game. Called from the native Controls page. */
    public void openTouchEditor() {
        runOnUiThread(() -> {
            if (isFinishing() || touchControls == null || mLayout == null) return;
            if (touchEditorToolbar != null) {
                mLayout.removeView(touchEditorToolbar);
                touchEditorToolbar = null;
            }
            closeColorPicker(false);
            touchControls.beginEditor();

            // Compact floating panel centered at the top of the screen.
            touchEditorToolbar = new LinearLayout(this);
            touchEditorToolbar.setOrientation(LinearLayout.VERTICAL);
            touchEditorToolbar.setPadding(dp(4), dp(3), dp(4), dp(4));
            GradientDrawable panelBackground = new GradientDrawable();
            panelBackground.setColor(Color.argb(238, 8, 14, 22));
            panelBackground.setCornerRadius(dp(12));
            panelBackground.setStroke(dp(1), Color.argb(210, 255, 207, 80));
            touchEditorToolbar.setBackground(panelBackground);
            touchEditorToolbar.setElevation(dp(10));

            // A single small toggle remains visible while the editor is in compact mode.
            LinearLayout header = new LinearLayout(this);
            header.setOrientation(LinearLayout.HORIZONTAL);
            header.setGravity(Gravity.CENTER);

            touchEditorCollapseButton = addEditorAction(header, "⚙", () -> {
                boolean show = touchEditorActions.getVisibility() != View.VISIBLE;
                touchEditorActions.setVisibility(show ? View.VISIBLE : View.GONE);
                ViewGroup.LayoutParams current = touchEditorToolbar.getLayoutParams();
                current.width = show ? dp(360) : ViewGroup.LayoutParams.WRAP_CONTENT;
                touchEditorToolbar.setLayoutParams(current);
                touchEditorToolbar.post(() -> {
                    float centeredX = (mLayout.getWidth() - touchEditorToolbar.getWidth()) / 2f;
                    touchEditorToolbar.setX(Math.max(0, centeredX));
                    touchEditorToolbar.setY(dp(8));
                });
                touchEditorCollapseButton.setContentDescription(
                        show ? "Ocultar opciones del editor" : "Mostrar opciones del editor");
            });
            touchEditorCollapseButton.setTextSize(14);
            touchEditorCollapseButton.setMinWidth(dp(38));
            touchEditorCollapseButton.setMinHeight(dp(25));
            touchEditorCollapseButton.setPadding(0, 0, 0, 0);
            touchEditorCollapseButton.setLayoutParams(new LinearLayout.LayoutParams(dp(38), dp(25)));
            GradientDrawable toggleBackground = new GradientDrawable();
            toggleBackground.setColor(Color.argb(115, 8, 14, 22));
            toggleBackground.setCornerRadius(dp(7));
            toggleBackground.setStroke(dp(1), Color.argb(110, 255, 207, 80));
            touchEditorCollapseButton.setBackground(toggleBackground);
            touchEditorToolbar.addView(header, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(28)));

            LinearLayout actionsPanel = new LinearLayout(this);
            actionsPanel.setOrientation(LinearLayout.VERTICAL);
            actionsPanel.setPadding(0, 0, 0, 0);

            LinearLayout styleRow = new LinearLayout(this);
            styleRow.setOrientation(LinearLayout.HORIZONTAL);
            styleRow.setGravity(Gravity.CENTER);
            TextView[] styleButton = new TextView[1];
            styleButton[0] = addEditorAction(styleRow,
                    "Modo: " + TouchControls.STYLE_NAMES[touchControls.getStyle()],
                    () -> styleButton[0].setText("Modo: " + touchControls.cycleStyle()));
            actionsPanel.addView(styleRow, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(32)));

            LinearLayout actionButtons = new LinearLayout(this);
            actionButtons.setOrientation(LinearLayout.HORIZONTAL);
            actionButtons.setGravity(Gravity.CENTER);
            addEditorAction(actionButtons, "Agregar", this::openAddControlPicker);
            addEditorAction(actionButtons, "Quitar", this::removeSelectedTouchControl);
            addEditorAction(actionButtons, "Estilo", this::cycleSelectedTouchStyle);
            addEditorAction(actionButtons, "−", () -> touchControls.resizeSelected(-1));
            addEditorAction(actionButtons, "+", () -> touchControls.resizeSelected(1));
            addEditorAction(actionButtons, "Forma", () -> {
                String nextShape = touchControls.cycleSelectedShape();
                if (nextShape == null) {
                    Toast.makeText(this, touchControls.getStyle() == TouchControls.STYLE_CLASSIC
                            ? "Selecciona primero un control."
                            : "La forma solo se cambia en el estilo Clásico.", Toast.LENGTH_SHORT).show();
                } else {
                    Toast.makeText(this, "Forma: " + nextShape, Toast.LENGTH_SHORT).show();
                }
            });
            touchEditorVisibilityButton = addEditorAction(actionButtons,
                    touchControls.areControlsEnabled() ? "Ocultar" : "Mostrar", () -> {
                        touchControls.toggleControlsEnabled();
                        if (touchEditorVisibilityButton != null) {
                            touchEditorVisibilityButton.setText(
                                    touchControls.areControlsEnabled() ? "Ocultar" : "Mostrar");
                        }
                    });
            addEditorAction(actionButtons, "Reset", () -> {
                touchControls.resetLayout();
                Toast.makeText(this, "Distribución táctil restaurada.", Toast.LENGTH_SHORT).show();
            });
            addEditorAction(actionButtons, "Guardar", () -> closeTouchEditor());
            addEditorAction(actionButtons, "Color", this::openColorPicker);
            addEditorAction(actionButtons, "Exportar", this::exportTouchProfile);
            addEditorAction(actionButtons, "Importar", this::importTouchProfile);
            HorizontalScrollView actionScroll = new HorizontalScrollView(this);
            actionScroll.setHorizontalScrollBarEnabled(false);
            actionScroll.addView(actionButtons, new HorizontalScrollView.LayoutParams(
                    HorizontalScrollView.LayoutParams.WRAP_CONTENT, HorizontalScrollView.LayoutParams.MATCH_PARENT));
            actionsPanel.addView(actionScroll, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(34)));

            LinearLayout slidersRow = new LinearLayout(this);
            slidersRow.setOrientation(LinearLayout.HORIZONTAL);
            slidersRow.setGravity(Gravity.CENTER_VERTICAL);

            TextView opacityLabel = new TextView(this);
            opacityLabel.setText("Op.");
            opacityLabel.setTextColor(Color.WHITE);
            opacityLabel.setTextSize(11);
            slidersRow.addView(opacityLabel, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(36)));
            SeekBar opacity = new SeekBar(this);
            opacity.setMax(70);
            opacity.setProgress(touchControls.getOpacity() - 20);
            opacity.setProgressTintList(android.content.res.ColorStateList.valueOf(0xFFFFCF50));
            opacity.setThumbTintList(android.content.res.ColorStateList.valueOf(0xFFFFCF50));
            slidersRow.addView(opacity, new LinearLayout.LayoutParams(0, dp(28), 1));
            opacity.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                @Override public void onProgressChanged(SeekBar bar, int value, boolean fromUser) {
                    touchControls.setOpacity(value + 20, false);
                }
                @Override public void onStartTrackingTouch(SeekBar bar) { }
                @Override public void onStopTrackingTouch(SeekBar bar) {
                    touchControls.setOpacity(bar.getProgress() + 20, true);
                }
            });

            TextView sizeLabel = new TextView(this);
            sizeLabel.setText("Tam.");
            sizeLabel.setTextColor(Color.WHITE);
            sizeLabel.setTextSize(11);
            sizeLabel.setPadding(dp(6), 0, 0, 0);
            slidersRow.addView(sizeLabel, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(36)));
            SeekBar size = new SeekBar(this);
            size.setMax(40);
            size.setProgress(touchControls.getSizeScale() - 80);
            size.setProgressTintList(android.content.res.ColorStateList.valueOf(0xFFFFCF50));
            size.setThumbTintList(android.content.res.ColorStateList.valueOf(0xFFFFCF50));
            slidersRow.addView(size, new LinearLayout.LayoutParams(0, dp(36), 1));
            size.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                @Override public void onProgressChanged(SeekBar bar, int value, boolean fromUser) {
                    if (fromUser) touchControls.setSizeScale(value + 80);
                }
                @Override public void onStartTrackingTouch(SeekBar bar) { }
                @Override public void onStopTrackingTouch(SeekBar bar) { }
            });
            actionsPanel.addView(slidersRow, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(30)));

            touchEditorActions = actionsPanel;
            touchEditorToolbar.addView(touchEditorActions, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

            int screenWidth = getResources().getDisplayMetrics().widthPixels;
            int panelWidth = Math.min(screenWidth - dp(32), dp(360));
            FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(
                    panelWidth, FrameLayout.LayoutParams.WRAP_CONTENT,
                    Gravity.TOP | Gravity.CENTER_HORIZONTAL);
            params.gravity = Gravity.TOP | Gravity.LEFT;
            params.topMargin = 0;
            // Position explicitly inside the game surface so the button stays at the true top center.
            mLayout.addView(touchEditorToolbar, params);
            touchEditorToolbar.post(() -> {
                float centeredX = (mLayout.getWidth() - touchEditorToolbar.getWidth()) / 2f;
                touchEditorToolbar.setX(Math.max(0, centeredX));
                touchEditorToolbar.setY(dp(8));
            });
            touchEditorToolbar.bringToFront();
            Toast.makeText(this, "Arrastra los controles. Selecciona uno para ajustar su tamaño.",
                    Toast.LENGTH_LONG).show();
        });
    }

    private void exportTouchProfile() {
        if (touchControls == null) return;
        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("application/json");
        intent.putExtra(Intent.EXTRA_TITLE, "tenkaichi-duo-controls.json");
        startActivityForResult(intent, REQUEST_EXPORT_TOUCH_PROFILE);
    }

    private void importTouchProfile() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("application/json");
        startActivityForResult(intent, REQUEST_IMPORT_TOUCH_PROFILE);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != Activity.RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        if (requestCode == REQUEST_EXPORT_TOUCH_PROFILE) {
            try (OutputStream output = getContentResolver().openOutputStream(uri)) {
                if (output == null || touchControls == null) throw new java.io.IOException("No se pudo abrir el archivo.");
                output.write(touchControls.exportProfileJson().getBytes("UTF-8"));
                output.flush();
                Toast.makeText(this, "Perfil exportado en JSON.", Toast.LENGTH_LONG).show();
            } catch (Exception error) {
                Toast.makeText(this, "No se pudo exportar el perfil: " + error.getMessage(), Toast.LENGTH_LONG).show();
            }
        } else if (requestCode == REQUEST_IMPORT_TOUCH_PROFILE) {
            try (InputStream input = getContentResolver().openInputStream(uri);
                 ByteArrayOutputStream bytes = new ByteArrayOutputStream()) {
                if (input == null) throw new java.io.IOException("No se pudo leer el archivo.");
                byte[] buffer = new byte[4096];
                int count;
                while ((count = input.read(buffer)) != -1) bytes.write(buffer, 0, count);
                String json = new String(bytes.toByteArray(), "UTF-8");
                if (touchControls != null && touchControls.importProfileJson(json)) {
                    Toast.makeText(this, "Perfil de controles importado correctamente.", Toast.LENGTH_LONG).show();
                } else {
                    Toast.makeText(this, "El JSON no es válido o no es compatible con esta versión.", Toast.LENGTH_LONG).show();
                }
            } catch (Exception error) {
                Toast.makeText(this, "No se pudo importar el perfil: " + error.getMessage(), Toast.LENGTH_LONG).show();
            }
        }
    }

    private int dp(float value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private TextView addEditorAction(LinearLayout row, String label, Runnable action) {
        TextView button = new TextView(this);
        button.setText(label);
        button.setTextColor(0xFFFFCF50);
        button.setTextSize(10);
        button.setGravity(Gravity.CENTER);
        button.setPadding(dp(5), 0, dp(5), 0);
        button.setMinWidth(dp(28));
        button.setMinHeight(dp(28));
        GradientDrawable background = new GradientDrawable();
        background.setColor(Color.argb(150, 36, 44, 55));
        background.setCornerRadius(dp(6));
        background.setStroke(dp(1), Color.argb(150, 255, 207, 80));
        button.setBackground(background);
        button.setClickable(true);
        button.setFocusable(true);
        button.setOnClickListener(v -> action.run());
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, dp(30));
        params.setMargins(dp(1), 0, dp(1), 0);
        row.addView(button, params);
        return button;
    }

    private void removeSelectedTouchControl() {
        if (touchControls == null || touchControls.getStyle() != TouchControls.STYLE_HYBRID) {
            Toast.makeText(this, "Quitar está disponible en el modo Híbrido.", Toast.LENGTH_SHORT).show();
            return;
        }
        if (!touchControls.removeSelectedControl()) {
            Toast.makeText(this, "Selecciona primero un botón para quitarlo.", Toast.LENGTH_SHORT).show();
        }
    }

    private void cycleSelectedTouchStyle() {
        if (touchControls == null || touchControls.getStyle() != TouchControls.STYLE_HYBRID) {
            Toast.makeText(this, "Tipo está disponible en el modo Híbrido.", Toast.LENGTH_SHORT).show();
            return;
        }
        String next = touchControls.cycleSelectedVisualStyle();
        if (next == null) {
            Toast.makeText(this, "Selecciona primero un botón agregado.", Toast.LENGTH_SHORT).show();
        } else {
            Toast.makeText(this, "Estilo del control: " + next, Toast.LENGTH_SHORT).show();
        }
    }

    /** Opens the list of controls that can be added to a Hybrid layout. */
    private void openAddControlPicker() {
        if (touchControls == null || touchEditorToolbar == null || mLayout == null || touchAddPanel != null) return;
        if (touchControls.getStyle() != TouchControls.STYLE_HYBRID) {
            Toast.makeText(this, "Agregar botones está disponible en el modo Híbrido.", Toast.LENGTH_SHORT).show();
            return;
        }
        String[] ids = touchControls.availableControlIds();
        if (ids.length == 0) {
            Toast.makeText(this, "Ya agregaste todos los controles disponibles.", Toast.LENGTH_SHORT).show();
            return;
        }

        FrameLayout holder = new FrameLayout(this);
        holder.setClickable(true);
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(dp(10), dp(8), dp(10), dp(8));
        panel.setBackground(editorPanelBackground());
        panel.setElevation(dp(14));
        panel.setClickable(true);

        TextView title = new TextView(this);
        title.setText("Agregar controles · elige su estilo");
        title.setTextColor(0xFFFFCF50);
        title.setTextSize(15);
        title.setGravity(Gravity.CENTER);
        panel.addView(title, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(34)));

        ScrollView list = new ScrollView(this);
        LinearLayout entries = new LinearLayout(this);
        entries.setOrientation(LinearLayout.VERTICAL);
        for (String id : ids) {
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);

            TextView name = new TextView(this);
            name.setText(touchControls.controlName(id));
            name.setTextColor(Color.WHITE);
            name.setTextSize(11);
            name.setGravity(Gravity.CENTER_VERTICAL);
            name.setSingleLine(true);
            name.setPadding(dp(4), 0, dp(4), 0);
            row.addView(name, new LinearLayout.LayoutParams(0, dp(36), 1));

            addHybridStyleChoice(row, id, TouchControls.STYLE_CLASSIC, "C");
            addHybridStyleChoice(row, id, TouchControls.STYLE_PS2, "PS2");
            addHybridStyleChoice(row, id, TouchControls.STYLE_AURA, "Aura");
            addHybridStyleChoice(row, id, TouchControls.STYLE_GOLD, "Gold");
            entries.addView(row, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(40)));
        }
        list.addView(entries);
        panel.addView(list, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1));

        LinearLayout footer = new LinearLayout(this);
        footer.setGravity(Gravity.CENTER);
        addEditorAction(footer, "Cerrar", this::closeAddControlPicker);
        panel.addView(footer, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(36)));

        holder.addView(panel, new FrameLayout.LayoutParams(
                Math.min(dp(360), getResources().getDisplayMetrics().widthPixels - dp(32)),
                Math.max(dp(220), Math.min(dp(460),
                getResources().getDisplayMetrics().heightPixels - dp(80))), Gravity.CENTER));
        touchAddPanel = holder;
        mLayout.addView(holder, new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        touchEditorToolbar.setVisibility(View.GONE);
    }

    private void addHybridStyleChoice(LinearLayout row, String controlId, int sourceStyle, String label) {
        TextView choice = addEditorAction(row, label, () -> {
            if (touchControls.addControl(controlId, sourceStyle)) {
                closeAddControlPicker();
            }
        });
        LinearLayout.LayoutParams params = (LinearLayout.LayoutParams) choice.getLayoutParams();
        params.width = dp(label.equals("Aura") ? 48 : 38);
        params.height = dp(32);
        params.setMargins(dp(2), 0, dp(2), 0);
        choice.setLayoutParams(params);
        choice.setTextSize(9);
    }

    private GradientDrawable editorPanelBackground() {
        GradientDrawable background = new GradientDrawable();
        background.setColor(Color.argb(242, 8, 14, 22));
        background.setCornerRadius(dp(12));
        background.setStroke(dp(1), Color.argb(210, 255, 207, 80));
        return background;
    }

    private void closeAddControlPicker() {
        if (touchAddPanel != null && mLayout != null) mLayout.removeView(touchAddPanel);
        touchAddPanel = null;
        if (touchEditorToolbar != null) touchEditorToolbar.setVisibility(View.VISIBLE);
    }

    /** The colour wheel, as a panel over the game (a dialog would take the window's focus away from SDL). */
    private void openColorPicker() {
        if (touchControls == null || touchColorPanel != null) return;
        closeAddControlPicker();
        if (!touchControls.beginColor()) {
            Toast.makeText(this, touchControls.getStyle() == TouchControls.STYLE_HYBRID
                    ? "Selecciona un botón con tipo Clásico para cambiar su color."
                    : touchControls.getStyle() == TouchControls.STYLE_CLASSIC
                    ? "Selecciona primero un control."
                    : "El color solo se cambia en el estilo Clásico.", Toast.LENGTH_SHORT).show();
            return;
        }
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setGravity(Gravity.CENTER_HORIZONTAL);
        panel.setPadding(dp(10), dp(8), dp(10), dp(8));
        GradientDrawable background = new GradientDrawable();
        background.setColor(Color.argb(238, 8, 14, 22));
        background.setCornerRadius(dp(12));
        background.setStroke(dp(1), Color.argb(210, 255, 207, 80));
        panel.setBackground(background);
        panel.setElevation(dp(12));
        panel.setClickable(true); // touches on the panel do not reach the buttons under it

        TextView title = new TextView(this);
        title.setText("Color · " + touchControls.getPickedName());
        title.setTextColor(0xFFFFCF50);
        title.setTextSize(13);
        title.setGravity(Gravity.CENTER);
        panel.addView(title);

        ColorWheelView wheel = new ColorWheelView(this, touchControls.getPickedColor(),
                rgb -> touchControls.previewColor(rgb));
        // Small enough for the whole panel to fit the height of any phone.
        int size = Math.max(dp(110), Math.min(dp(180),
                getResources().getDisplayMetrics().heightPixels - dp(150)));
        LinearLayout.LayoutParams wheelParams = new LinearLayout.LayoutParams(size, size);
        wheelParams.setMargins(0, dp(4), 0, dp(4));
        panel.addView(wheel, wheelParams);

        LinearLayout brightness = new LinearLayout(this);
        brightness.setGravity(Gravity.CENTER_VERTICAL);
        TextView brightnessLabel = new TextView(this);
        brightnessLabel.setText("Brillo");
        brightnessLabel.setTextColor(Color.WHITE);
        brightnessLabel.setTextSize(11);
        brightness.addView(brightnessLabel);
        SeekBar bar = new SeekBar(this);
        bar.setMax(75);
        bar.setProgress(Math.round(wheel.getValue() * 100) - 25);
        bar.setProgressTintList(android.content.res.ColorStateList.valueOf(0xFFFFCF50));
        bar.setThumbTintList(android.content.res.ColorStateList.valueOf(0xFFFFCF50));
        bar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar b, int value, boolean fromUser) {
                if (fromUser) wheel.setValue((value + 25) / 100.0f);
            }
            @Override public void onStartTrackingTouch(SeekBar b) { }
            @Override public void onStopTrackingTouch(SeekBar b) { }
        });
        brightness.addView(bar, new LinearLayout.LayoutParams(0, dp(30), 1));
        panel.addView(brightness, new LinearLayout.LayoutParams(dp(200), dp(32)));

        LinearLayout buttons = new LinearLayout(this);
        buttons.setGravity(Gravity.CENTER);
        addEditorAction(buttons, "Original", () -> {
            touchControls.previewColor(TouchControls.NO_COLOR);
            closeColorPicker(true);
        });
        addEditorAction(buttons, "Cancelar", () -> closeColorPicker(false));
        addEditorAction(buttons, "Aceptar", () -> closeColorPicker(true));
        panel.addView(buttons);

        FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(
                dp(220), FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.CENTER_VERTICAL | (touchControls.isPickedOnLeft() ? Gravity.RIGHT : Gravity.LEFT));
        params.setMargins(dp(24), 0, dp(24), 0);
        // SDL's layout is a RelativeLayout: a full-screen holder places the panel by gravity.
        FrameLayout holder = new FrameLayout(this);
        holder.addView(panel, params);
        touchColorPanel = holder;
        mLayout.addView(holder, new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        if (touchEditorToolbar != null) touchEditorToolbar.setVisibility(View.GONE);
    }

    private void closeColorPicker(boolean keep) {
        if (touchControls != null) touchControls.endColor(keep);
        if (touchColorPanel != null && mLayout != null) mLayout.removeView(touchColorPanel);
        touchColorPanel = null;
        if (touchEditorToolbar != null) touchEditorToolbar.setVisibility(View.VISIBLE);
    }

    private void closeTouchEditor() {
        closeAddControlPicker();
        closeColorPicker(false);
        if (touchControls != null) touchControls.endEditor();
        if (touchEditorToolbar != null && mLayout != null) {
            mLayout.removeView(touchEditorToolbar);
            touchEditorToolbar = null;
        }
        touchEditorVisibilityButton = null;
        touchEditorCollapseButton = null;
        touchEditorActions = null;
        Toast.makeText(this, "Distribución de controles guardada.", Toast.LENGTH_SHORT).show();
    }

    /**
     * Called by the native settings window ("Apply now"): the game library cannot be started a second time in one
     * process (loader.cpp ends the process when the game ends), so this process is left and RelaunchActivity, in
     * the app's main process, starts the same game again as soon as this process is gone.
     */
    public void restartGame() {
        runOnUiThread(() -> {
            if (isFinishing()) return;
            Intent current = getIntent();
            String diagnosticPath = current != null ? current.getStringExtra("dragonlr.diagnostic.path") : null;
            DiagnosticsManager.recordToPath(diagnosticPath, "Reiniciando el motor para aplicar ajustes.");
            Intent relaunch = new Intent(GameActivity.this, RelaunchActivity.class);
            relaunch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_NO_ANIMATION);
            if (current != null && current.getExtras() != null) relaunch.putExtras(current.getExtras());
            startActivity(relaunch);
            finish();
        });
    }

    /** Called by the native Start + Select menu to return to the app's launcher. */
    public void returnToLauncher() {
        runOnUiThread(() -> {
            if (isFinishing()) return;
            DiagnosticsManager.recordToPath(getIntent() != null ? getIntent().getStringExtra("dragonlr.diagnostic.path") : null, "Regresando al Launcher desde el menú Start + Select.");
            Intent launcher = new Intent(GameActivity.this, LauncherActivity.class);
            launcher.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK
                    | Intent.FLAG_ACTIVITY_CLEAR_TOP
                    | Intent.FLAG_ACTIVITY_SINGLE_TOP);
            // El launcher vive en el proceso principal; terminar también :game evita dejar
            // el motor nativo pausado en segundo plano tras abandonar la partida.
            nativeAppPause(true);
            startActivity(launcher);
            finish();
            android.os.Process.killProcess(android.os.Process.myPid());
        });
    }


    /* Native Bluetooth bridge. All adapter/discovery operations are dispatched to Android's UI thread. */
    public void portBluetoothStartHost() {
        runOnUiThread(() -> { if (bluetoothTransport != null) bluetoothTransport.startHost(); });
    }

    public void portBluetoothStartDiscovery() {
        runOnUiThread(() -> { if (bluetoothTransport != null) bluetoothTransport.startDiscovery(); });
    }

    public void portBluetoothConnect(String address) {
        runOnUiThread(() -> { if (bluetoothTransport != null) bluetoothTransport.connect(address); });
    }

    public int portBluetoothStatus() {
        return bluetoothTransport != null ? bluetoothTransport.status() : BluetoothTransport.ERROR;
    }

    public int portBluetoothDeviceCount() {
        return bluetoothTransport != null ? bluetoothTransport.deviceCount() : 0;
    }

    public String portBluetoothDeviceName(int index) {
        return bluetoothTransport != null ? bluetoothTransport.deviceName(index) : "";
    }

    public String portBluetoothDeviceAddress(int index) {
        return bluetoothTransport != null ? bluetoothTransport.deviceAddress(index) : "";
    }

    public String portBluetoothError() {
        return bluetoothTransport != null ? bluetoothTransport.error() : "Bluetooth no disponible.";
    }

    public int portBluetoothRead(byte[] destination, int timeoutMs) {
        return bluetoothTransport != null ? bluetoothTransport.readFrame(destination, timeoutMs) : 0;
    }

    public boolean portBluetoothWrite(byte[] frame) {
        return bluetoothTransport != null && bluetoothTransport.writeFrame(frame);
    }

    public void portBluetoothStopDiscovery() {
        runOnUiThread(() -> { if (bluetoothTransport != null) bluetoothTransport.stopDiscovery(); });
    }

    public void portBluetoothStop() {
        runOnUiThread(() -> { if (bluetoothTransport != null) bluetoothTransport.stop(); });
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == 7520 && bluetoothTransport != null) {
            boolean granted = grantResults.length > 0;
            for (int result : grantResults) granted &= result == android.content.pm.PackageManager.PERMISSION_GRANTED;
            bluetoothTransport.onPermissionsResult(granted);
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (bluetoothTransport != null) bluetoothTransport.onActivityResult(requestCode, resultCode);
    }

    @Override
    public void onBackPressed() {
        if (bluetoothTransport != null && bluetoothTransport.connectionPending()) {
            bluetoothTransport.cancel();
            return;
        }
        if (touchAddPanel != null) {
            closeAddControlPicker();
            return;
        }
        if (touchColorPanel != null) {
            closeColorPicker(false);
            return;
        }
        if (touchEditorToolbar != null) {
            closeTouchEditor();
            return;
        }
        DiagnosticsManager.recordToPath(getIntent() != null ? getIntent().getStringExtra("dragonlr.diagnostic.path") : null,
                "Botón Atrás pulsado en el juego.");
        if (nativeToggleSettings()) {
            return; // Android system Back toggles the TenkaichiDuo overlay while the game is running.
        }
        super.onBackPressed();
    }

    @Override
    protected void onDestroy() {
        if (Build.VERSION.SDK_INT >= 33 && systemBackCallback != null) {
            getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback(systemBackCallback);
            systemBackCallback = null;
        }
        stopWatchingThermal();
        if (bluetoothTransport != null) bluetoothTransport.stop();
        closeAddControlPicker();
        closeColorPicker(false);
        if (touchEditorToolbar != null && mLayout != null) {
            mLayout.removeView(touchEditorToolbar);
            touchEditorToolbar = null;
        }
        if (touchControls != null) touchControls.endEditor();
        DiagnosticsManager.recordToPath(getIntent() != null ? getIntent().getStringExtra("dragonlr.diagnostic.path") : null, "Actividad del juego cerrada.");
        super.onDestroy();
    }
}
