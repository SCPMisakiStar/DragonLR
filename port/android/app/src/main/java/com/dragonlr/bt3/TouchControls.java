package com.dragonlr.bt3;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.os.SystemClock;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.view.MotionEvent;
import android.view.View;

import java.util.ArrayList;
import java.util.List;

/**
 * A PS2 controller on the screen. Shown once the game runs; the small button at the top hides and shows it.
 * Button and axis numbers are SDL's gamepad numbers.
 */
final class TouchControls extends View {
    private static final int AXIS_L2 = 4, AXIS_R2 = 5;
    static final int TOGGLE = -100;
    static final int NO_COLOR = -1;
    /** A pressed control grows this much, over GROW_MS, and goes back over SHRINK_MS. */
    private static final float BUTTON_GROWTH = 0.16f, STICK_GROWTH = 0.07f, GROW_MS = 70, SHRINK_MS = 130;
    /** Stored in the "touch_style" preference: do not reorder. */
    static final int STYLE_CLASSIC = 0, STYLE_PS2 = 1, STYLE_AURA = 2, STYLE_HYBRID = 3, STYLE_GOLD = 4;
    static final String[] STYLE_NAMES = {"Clásico", "PS2", "Aura Ki", "Híbrido", "Gold Shock"};

    static final class Control {
        final String label;
        final int button;   // SDL button, or -1
        final int axis;     // a stick's X axis, or a trigger's axis, or -1
        final boolean stick;
        float x, y, r;
        // Unmodified geometry for this control in the active design.
        float baseX, baseY, baseR;
        float press;        // 0 at rest .. 1 fully pressed: drives the grow animation
        float homeX, homeY; // floating stick: where it rests
        boolean floating;   // floating stick: moved under the finger for now
        boolean down;
        boolean active = true; // Hybrid: whether this control is currently on screen
        int visualStyle = STYLE_CLASSIC; // Hybrid: each control can use its own visual style
        int shape; // 0 circle, 1 square, 2 triangle, 3 rectangle
        // PSP mode: this slot becomes a one-touch SELECT + <chord> button (see TouchControls.refreshPspMode).
        int chord = -1;
        String chordName = "", chordKeys = "";
        int color = NO_COLOR; // RGB chosen by the user (Classic style)
        int pointer = -1;   // sticks: the finger that holds it
        float kx, ky;       // sticks: -1..1

        Control(String label, int button, int axis, boolean stick) {
            this.label = label;
            this.button = button;
            this.axis = axis;
            this.stick = stick;
        }
    }

    private final List<Control> controls = new ArrayList<>();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private boolean running, hidden, controlsEnabled = true, settingsOpen, editorMode;
    private boolean pspMode; // Modo PSP: the Tag Team chords replace L2, R2, L3, R3 and the right stick is hidden
    private float sizeScale = 1.0f;
    private int opacity = 48;
    private int style = STYLE_CLASSIC;
    private final TouchSkins skins;
    private long lastFrame;
    private final Runnable pollTask = this::poll;
    private Control selected, colorTarget;
    private int colorBefore;
    private int editorPointer = -1;
    private float editorOffsetX, editorOffsetY;
    private android.content.SharedPreferences settings;
    private long goldCreditUntil;
    private long lastHapticAt;
    private static final long GOLD_CREDIT_DURATION_MS = 2600L;

    private final Control cross = button("X", 0), circle = button("O", 1), square = button("[]", 2), triangle = button("/\\", 3);
    private final Control select = button("SEL", 4), start = button("START", 6), l3 = button("L3", 7), r3 = button("R3", 8);
    private final Control l1 = button("L1", 9), r1 = button("R1", 10);
    private final Control up = button("^", 11), down = button("v", 12), left = button("<", 13), right = button(">", 14);
    private final Control l2 = add(new Control("L2", -1, AXIS_L2, false)), r2 = add(new Control("R2", -1, AXIS_R2, false));
    private final Control leftStick = add(new Control("", -1, 0, true)), rightStick = add(new Control("", -1, 2, true));
    private final Control toggle = add(new Control("=", TOGGLE, -1, false));

    TouchControls(Context context) {
        super(context);
        skins = new TouchSkins(context);
        settings = context.getSharedPreferences("dragonlr_game_settings", Context.MODE_PRIVATE);
        controlsEnabled = settings.getBoolean("touch_visible", true);
        sizeScale = Math.max(0.8f, Math.min(1.2f, settings.getInt("touch_size", 104) / 100.0f));
        opacity = Math.max(0, Math.min(90, settings.getInt("touch_opacity", 50)));
        style = validStyle(settings.getInt("touch_style", STYLE_PS2));
        for (Control c : controls) {
            c.color = settings.getInt(colorKey(c), NO_COLOR);
            c.visualStyle = validVisualStyle(settings.getInt(visualKey(c), STYLE_CLASSIC));
            c.active = c == toggle || style != STYLE_HYBRID || settings.getBoolean(activeKey(c), false);
        }
        // Modo PSP (launcher: Comenzar > Gameplay). With the engine's profile on, SELECT + button stands in for the
        // buttons a PSP does not have; these four slots send that pair with one touch.
        l2.chord = 9;  l2.chordName = "CARGA";  l2.chordKeys = "SEL+L1";
        r2.chord = 10; r2.chordName = "BAJAR";  r2.chordKeys = "SEL+R1";
        l3.chord = 1;  l3.chordName = "TRANSF."; l3.chordKeys = "SEL+\u25CB";
        r3.chord = 3;  r3.chordName = "CAMBIO"; r3.chordKeys = "SEL+\u25B3";
        refreshPspMode();
    }

    /** A number from the settings file the engine reads (bt3_settings.txt), or fallback. */
    private int nativeSetting(String name, int fallback) {
        java.io.File root = getContext().getExternalFilesDir(null);
        java.io.File file = root == null ? null : new java.io.File(root, "bt3_settings.txt");
        if (file == null || !file.isFile()) return fallback;
        try (java.io.BufferedReader reader = new java.io.BufferedReader(new java.io.FileReader(file))) {
            String line;
            while ((line = reader.readLine()) != null) {
                if (line.startsWith(name + "=")) {
                    return Integer.parseInt(line.substring(line.indexOf('=') + 1).trim());
                }
            }
        } catch (Exception ignored) { }
        return fallback;
    }

    /** Same rule as the engine's Port_GameplayTtt: the option is on and Gameplay Modern is off. */
    private void refreshPspMode() {
        boolean on = nativeSetting("gameplay_ttt", 0) != 0 && nativeSetting("gameplay_modern", 0) == 0;
        if (on == pspMode) return;
        releaseControls(); // (a button held under the old meaning is let go first)
        pspMode = on;
        invalidate();
    }

    /** Whether a control is on screen and takes touch: the PSP chords always, the right stick never, in Modo PSP. */
    private boolean live(Control c) {
        if (pspMode && c == rightStick) return false;
        if (pspMode && c.chord >= 0) return true;
        return c.active;
    }

    /** Sends a control's press or release. A PSP chord presses SELECT first and the button after it, and lets go in reverse. */
    private void sendControl(Control c, boolean pressed) {
        if (pspMode && c.chord >= 0) {
            if (pressed) {
                GameActivity.nativeButton(select.button, true);
                GameActivity.nativeButton(c.chord, true);
            } else {
                GameActivity.nativeButton(c.chord, false);
                GameActivity.nativeButton(select.button, false);
            }
        } else if (c.button >= 0) {
            GameActivity.nativeButton(c.button, pressed);
        } else if (c.axis >= 0) {
            GameActivity.nativeAxis(c.axis, pressed ? 32767 : -32768);
        }
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        removeCallbacks(pollTask);
        post(pollTask);
    }

    @Override
    protected void onDetachedFromWindow() {
        removeCallbacks(pollTask);
        releaseControls();
        super.onDetachedFromWindow();
    }

    private Control add(Control c) {
        controls.add(c);
        return c;
    }

    private Control button(String label, int number) {
        return add(new Control(label, number, -1, false));
    }

    /** Reads the shared native setting so the launcher and in-game menu always control the same value. */
    private int touchHapticStrength() {
        java.io.File root = getContext().getExternalFilesDir(null);
        java.io.File file = root == null ? null : new java.io.File(root, "bt3_settings.txt");
        if (file == null || !file.isFile()) return 5;
        try (java.io.BufferedReader reader = new java.io.BufferedReader(new java.io.FileReader(file))) {
            String line;
            while ((line = reader.readLine()) != null) {
                if (line.startsWith("touch_haptic_strength=")) {
                    int value = Integer.parseInt(line.substring(line.indexOf('=') + 1).trim());
                    return Math.max(0, Math.min(10, value));
                }
            }
        } catch (Exception ignored) { }
        return 5;
    }

    /** One short pulse on a new button press; held buttons and stick movement never repeat it. */
    private void performTouchHaptic() {
        int strength = touchHapticStrength();
        if (strength <= 0) return;
        long now = SystemClock.uptimeMillis();
        if (now - lastHapticAt < 30L) return;
        lastHapticAt = now;
        Vibrator vibrator = (Vibrator) getContext().getSystemService(Context.VIBRATOR_SERVICE);
        if (vibrator == null || !vibrator.hasVibrator()) return;
        int duration = vibrator.hasAmplitudeControl() ? 22 : 8 + strength * 3;
        int amplitude = vibrator.hasAmplitudeControl() ? Math.max(1, strength * 25) : VibrationEffect.DEFAULT_AMPLITUDE;
        vibrator.vibrate(VibrationEffect.createOneShot(duration, amplitude));
    }

    private void poll() {
        boolean now = GameActivity.nativeRunning();
        boolean menu = now && GameActivity.nativeSettingsOpen();
        boolean misc = now && !menu && GameActivity.nativeMiscButton(0);
        if (misc != miscVisible) {
            miscVisible = misc;
            miscPointer = -1;
            invalidate();
        }
        if (menu && !settingsOpen) {
            releaseControls();
        }
        if (now && !running) {
            refreshPspMode(); // the game just started: the launcher may have changed the option
        }
        if (now != running || menu != settingsOpen) {
            running = now;
            settingsOpen = menu;
            invalidate();
        }
        if (isAttachedToWindow()) {
            postDelayed(pollTask, 150);
        }
    }

    /* Clear every synthetic touch input before Android/SDL suspends the activity. */
    void releaseForInactiveWindow() {
        releaseControls();
        invalidate();
    }

    private void releaseControls() {
        for (Control c : controls) {
            c.press = 0;
            if (c.stick) {
                rest(c);
                if (c.kx != 0.0f || c.ky != 0.0f) {
                    GameActivity.nativeAxis(c.axis, 0);
                    GameActivity.nativeAxis(c.axis + 1, 0);
                }
                c.pointer = -1;
                c.kx = c.ky = 0.0f;
                c.down = false;
            } else if (c.down) {
                c.down = false;
                sendControl(c, false);
            }
        }
    }

    /** Puts a floating stick back where it rests. */
    private static void rest(Control c) {
        if (c.floating) {
            c.x = c.homeX;
            c.y = c.homeY;
            c.floating = false;
        }
    }

    private void place(Control c, float x, float y, float r) {
        c.x = x;
        c.y = y;
        c.r = r * sizeScale;
        c.baseX = x;
        c.baseY = y;
        c.baseR = c.r;
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        for (Control c : controls) c.shape = 0;
        if (style == STYLE_HYBRID) {
            layoutClassic(w, h); // familiar starting positions for controls added later
        } else if (style == STYLE_PS2) {
            layoutPs2(w, h);
        } else if (style == STYLE_AURA) {
            layoutAura(w, h);
        } else if (style == STYLE_GOLD) {
            layoutGold(w, h);
        } else {
            layoutClassic(w, h);
        }
        loadLayout(w, h);
    }

    private void layoutClassic(int w, int h) {
        float u = h;
        place(l2, 0.12f * u, 0.09f * u, 0.07f * u);
        place(l1, 0.30f * u, 0.09f * u, 0.07f * u);
        place(r2, w - 0.12f * u, 0.09f * u, 0.07f * u);
        place(r1, w - 0.30f * u, 0.09f * u, 0.07f * u);
        float dx = 0.22f * u, dy = 0.34f * u, d = 0.095f * u;
        place(up, dx, dy - d, 0.055f * u);
        place(down, dx, dy + d, 0.055f * u);
        place(left, dx - d, dy, 0.055f * u);
        place(right, dx + d, dy, 0.055f * u);
        place(leftStick, 0.36f * u, 0.74f * u, 0.17f * u);
        float fx = w - 0.27f * u, fy = 0.50f * u, f = 0.13f * u;
        place(triangle, fx, fy - f, 0.075f * u);
        place(cross, fx, fy + f, 0.075f * u);
        place(square, fx - f, fy, 0.075f * u);
        place(circle, fx + f, fy, 0.075f * u);
        place(rightStick, w - 0.56f * u, 0.80f * u, 0.12f * u);
        place(l3, 0.10f * u, 0.90f * u, 0.055f * u);
        place(r3, w - 0.10f * u, 0.90f * u, 0.055f * u);
        place(select, w / 2f - 0.14f * u, 0.92f * u, 0.055f * u);
        place(start, w / 2f + 0.14f * u, 0.92f * u, 0.055f * u);
        place(toggle, w / 2f, 0.22f * u, 0.04f * u);
    }

    /** Symmetric like the console's pad: cross and face buttons above, both sticks below and towards the middle. */
    private void layoutPs2(int w, int h) {
        float u = h;
        place(l2, 0.15f * u, 0.065f * u, 0.060f * u);
        place(l1, 0.15f * u, 0.180f * u, 0.060f * u);
        place(r2, w - 0.15f * u, 0.065f * u, 0.060f * u);
        place(r1, w - 0.15f * u, 0.180f * u, 0.060f * u);
        float dx = 0.24f * u, dy = 0.45f * u, d = 0.100f * u;
        place(up, dx, dy - d, 0.062f * u);
        place(down, dx, dy + d, 0.062f * u);
        place(left, dx - d, dy, 0.062f * u);
        place(right, dx + d, dy, 0.062f * u);
        float fx = w - 0.26f * u, fy = 0.45f * u, f = 0.130f * u;
        place(triangle, fx, fy - f, 0.072f * u);
        place(cross, fx, fy + f, 0.072f * u);
        place(square, fx - f, fy, 0.072f * u);
        place(circle, fx + f, fy, 0.072f * u);
        place(leftStick, 0.50f * u, 0.73f * u, 0.140f * u);
        place(rightStick, w - 0.50f * u, 0.73f * u, 0.140f * u);
        place(l3, 0.10f * u, 0.90f * u, 0.055f * u);
        place(r3, w - 0.10f * u, 0.90f * u, 0.055f * u);
        place(select, w / 2f - 0.11f * u, 0.93f * u, 0.050f * u);
        place(start, w / 2f + 0.11f * u, 0.93f * u, 0.050f * u);
        place(toggle, w / 2f, 0.80f * u, 0.038f * u);
    }

    /**
     * Touch first, not a drawn gamepad: the movement stick appears under the left thumb, one big attack button sits
     * in the right corner with dash, guard and ki as arcs around it, and the triggers are tabs on the edges.
     */
    private void layoutAura(int w, int h) {
        float u = h;
        place(l2, 0.12f * u, 0.095f * u, 0.058f * u);
        place(l1, 0.12f * u, 0.235f * u, 0.058f * u);
        place(r2, w - 0.12f * u, 0.095f * u, 0.058f * u);
        place(r1, w - 0.12f * u, 0.235f * u, 0.058f * u);
        float dx = 0.19f * u, dy = 0.44f * u, d = 0.082f * u;
        place(up, dx, dy - d, 0.050f * u);
        place(down, dx, dy + d, 0.050f * u);
        place(left, dx - d, dy, 0.050f * u);
        place(right, dx + d, dy, 0.050f * u);
        place(leftStick, 0.32f * u, 0.755f * u, 0.150f * u);
        float ax = w - 0.24f * u, ay = 0.72f * u, orbit = 0.300f * u, side = orbit * 0.70711f;
        place(square, ax, ay, 0.140f * u);
        place(cross, ax - orbit, ay, 0.074f * u);
        place(circle, ax - side, ay - side, 0.074f * u);
        place(triangle, ax, ay - orbit, 0.074f * u);
        place(rightStick, w - 0.75f * u, 0.855f * u, 0.100f * u);
        place(l3, 0.065f * u, 0.935f * u, 0.042f * u);
        place(r3, w - 0.065f * u, 0.935f * u, 0.042f * u);
        place(select, w / 2f - 0.09f * u, 0.065f * u, 0.045f * u);
        place(start, w / 2f + 0.09f * u, 0.065f * u, 0.045f * u);
        place(toggle, w / 2f, 0.165f * u, 0.036f * u);
    }

    private void layoutGold(int w, int h) {
        float u = h;
        place(l2, 0.15f*u, 0.075f*u, 0.060f*u); place(l1, 0.15f*u, 0.185f*u, 0.060f*u);
        place(r2, w-0.15f*u, 0.075f*u, 0.060f*u); place(r1, w-0.15f*u, 0.185f*u, 0.060f*u);
        float dx=0.23f*u, dy=0.43f*u, d=0.095f*u;
        place(up,dx,dy-d,0.060f*u); place(down,dx,dy+d,0.060f*u);
        place(left,dx-d,dy,0.060f*u); place(right,dx+d,dy,0.060f*u);
        float fx=w-0.25f*u, fy=0.43f*u, f=0.125f*u;
        place(triangle,fx,fy-f,0.072f*u); place(cross,fx,fy+f,0.072f*u);
        place(square,fx-f,fy,0.072f*u); place(circle,fx+f,fy,0.072f*u);
        place(leftStick,0.39f*u,0.76f*u,0.135f*u); place(rightStick,w-0.39f*u,0.76f*u,0.135f*u);
        place(l3,0.10f*u,0.91f*u,0.050f*u); place(r3,w-0.10f*u,0.91f*u,0.050f*u);
        place(select,w/2f-0.105f*u,0.91f*u,0.050f*u); place(start,w/2f+0.105f*u,0.91f*u,0.050f*u);
        place(toggle,w/2f,0.22f*u,0.038f*u);
    }

    private static int validStyle(int value) {
        return value >= STYLE_CLASSIC && value <= STYLE_GOLD ? value : STYLE_CLASSIC;
    }

    private static int validVisualStyle(int value) {
        return value >= STYLE_CLASSIC && value <= STYLE_GOLD ? value : STYLE_CLASSIC;
    }

    int getStyle() { return style; }

    /** Changes the style; each one keeps its own positions and sizes. */
    String cycleStyle() {
        if (editorMode) saveLayout();
        releaseControls();
        style = validStyle(style + 1);
        goldCreditUntil = style == STYLE_GOLD ? SystemClock.uptimeMillis() + GOLD_CREDIT_DURATION_MS : 0L;
        hidden = false;
        for (Control c : controls) {
            c.active = c == toggle || style != STYLE_HYBRID || settings.getBoolean(activeKey(c), false);
        }
        settings.edit().putInt("touch_style", style).apply();
        selected = null;
        editorPointer = -1;
        onSizeChanged(getWidth(), getHeight(), getWidth(), getHeight());
        invalidate();
        return STYLE_NAMES[style];
    }

    private String layoutPrefix() {
        // Each style has its own layout; Hybrid stores the positions of its individually selected controls.
        return style == STYLE_CLASSIC ? "layout_" : style == STYLE_AURA ? "layout_s2b_"
                : style == STYLE_HYBRID ? "layout_hybrid_" : "layout_s" + style + "_";
    }

    private String controlId(Control c) {
        return c.button >= 0 || c.button == TOGGLE ? "b" + c.button : "a" + c.axis;
    }

    private String activeKey(Control c) { return "hybrid_active_" + controlId(c); }
    private String visualKey(Control c) { return "hybrid_visual_" + controlId(c); }

    private String layoutKey(Control c) {
        return layoutPrefix() + controlId(c);
    }

    /** Standard designs share geometry; Aura Ki and Hybrid each have an isolated geometry group. */
    private String syncGeometryKey(Control c) {
        String group = style == STYLE_AURA ? "aura_" : style == STYLE_HYBRID ? "hybrid_" : "standard_";
        return "touch_sync_" + group + controlId(c);
    }

    private String legacySyncGeometryKey(Control c) {
        return "touch_sync_" + controlId(c);
    }

    /** Seeds the uploaded profile as the first-run geometry for the standard design group. */
    private void seedDefaultStandardGeometry(Control c, String key) {
        float dx = 0f, dy = 0f, scale = 1f;
        switch (controlId(c)) {
            case "b7": dx = 0.3033223450f; dy = 0.0011291504f; break;
            case "b8": dx = -0.2865933180f; dy = -0.0011222840f; break;
            case "b-100": dx = -0.4284780622f; dy = 0.0664283782f; break;
            default: break;
        }
        settings.edit()
                .putFloat(key + "_dx", dx)
                .putFloat(key + "_dy", dy)
                .putFloat(key + "_scale", scale)
                .apply();
    }

    private void applySyncedGeometry(Control c, int width, int height) {
        String key = syncGeometryKey(c);
        if (!settings.contains(key + "_dx")) return;
        float dx = settings.getFloat(key + "_dx", 0f) * width;
        float dy = settings.getFloat(key + "_dy", 0f) * height;
        float scale = Math.max(0.35f, Math.min(2.5f, settings.getFloat(key + "_scale", 1f)));
        c.r = Math.max(height * 0.025f, Math.min(height * 0.24f, c.baseR * scale));
        c.x = Math.max(c.r, Math.min(width - c.r, c.baseX + dx));
        c.y = Math.max(c.r, Math.min(height - c.r, c.baseY + dy));
    }

    private void loadControlLayout(Control c, int width, int height) {
        if (width <= 0 || height <= 0) return;
        String key = layoutKey(c);
        if (settings.contains(key + "_shape")) {
            c.shape = Math.max(0, Math.min(3, settings.getInt(key + "_shape", 0)));
        }

        String syncKey = syncGeometryKey(c);
        if (settings.contains(syncKey + "_dx")) {
            applySyncedGeometry(c, width, height);
            return;
        }

        // Migrate the former globally shared geometry into the currently selected group.
        String legacySyncKey = legacySyncGeometryKey(c);
        // Previous releases used one global key. Assign that legacy layout to the
        // standard group only, so Aura Ki and Hybrid start with their own defaults.
        if (style != STYLE_AURA && style != STYLE_HYBRID
                && settings.contains(legacySyncKey + "_dx")) {
            settings.edit()
                    .putFloat(syncKey + "_dx", settings.getFloat(legacySyncKey + "_dx", 0f))
                    .putFloat(syncKey + "_dy", settings.getFloat(legacySyncKey + "_dy", 0f))
                    .putFloat(syncKey + "_scale", settings.getFloat(legacySyncKey + "_scale", 1f))
                    .remove(legacySyncKey + "_dx")
                    .remove(legacySyncKey + "_dy")
                    .remove(legacySyncKey + "_scale")
                    .apply();
            applySyncedGeometry(c, width, height);
            return;
        }

        // Migrate an older per-design layout into the currently selected group.
        if (settings.contains(key + "_x")) {
            float oldX = settings.getFloat(key + "_x", c.x / width) * width;
            float oldY = settings.getFloat(key + "_y", c.y / height) * height;
            float oldR = settings.getFloat(key + "_r", c.r / height) * height;
            float scale = c.baseR > 0f ? oldR / c.baseR : 1f;
            settings.edit()
                    .putFloat(syncKey + "_dx", (oldX - c.baseX) / width)
                    .putFloat(syncKey + "_dy", (oldY - c.baseY) / height)
                    .putFloat(syncKey + "_scale", Math.max(0.35f, Math.min(2.5f, scale)))
                    .apply();
            applySyncedGeometry(c, width, height);
        } else if (style != STYLE_AURA && style != STYLE_HYBRID) {
            // First-run standard layouts use the imported default profile. Aura Ki and
            // Hybrid deliberately keep their independent native starting layouts.
            seedDefaultStandardGeometry(c, syncKey);
            applySyncedGeometry(c, width, height);
        }
    }

    private void loadLayout(int width, int height) {
        if (width <= 0 || height <= 0) return;
        for (Control c : controls) loadControlLayout(c, width, height);
    }

    private void saveLayout() {
        if (getWidth() <= 0 || getHeight() <= 0) return;
        int width = getWidth(), height = getHeight();
        android.content.SharedPreferences.Editor edit = settings.edit();
        for (Control c : controls) {
            if (!c.active && c != toggle) continue;
            String syncKey = syncGeometryKey(c);
            float scale = c.baseR > 0f ? c.r / c.baseR : 1f;
            edit.putFloat(syncKey + "_dx", (c.x - c.baseX) / width);
            edit.putFloat(syncKey + "_dy", (c.y - c.baseY) / height);
            edit.putFloat(syncKey + "_scale", Math.max(0.35f, Math.min(2.5f, scale)));
            // Shape remains design-specific; only position and size are synchronized.
            edit.putInt(layoutKey(c) + "_shape", c.shape);
        }
        edit.apply();
    }

    /** Not a "layout_" key: resetting the positions keeps the colours. */
    private String colorKey(Control c) {
        return "color_" + (c.button >= 0 || c.button == TOGGLE ? "b" + c.button : "a" + c.axis);
    }

    /** Starts choosing the selected control's colour; false if there is none (or the style has its own colours). */
    boolean beginColor() {
        if (!editorMode || selected == null || selectedStyle(selected) != STYLE_CLASSIC) return false;
        colorTarget = selected;
        colorBefore = selected.color;
        return true;
    }

    /** The colour being chosen, for the picker to start from (white: none yet). */
    int getPickedColor() {
        return colorTarget == null || colorTarget.color == NO_COLOR ? 0xFFFFFF : colorTarget.color;
    }

    String getPickedName() {
        if (colorTarget == null) return "";
        if (colorTarget.stick) return colorTarget == leftStick ? "Stick izquierdo" : "Stick derecho";
        return colorTarget.button == TOGGLE ? "Ocultar controles" : colorTarget.label;
    }

    /** Shows the colour on the button without keeping it yet. NO_COLOR: the original white. */
    void previewColor(int rgb) {
        if (colorTarget == null) return;
        colorTarget.color = rgb == NO_COLOR ? NO_COLOR : rgb & 0xFFFFFF;
        invalidate();
    }

    void endColor(boolean keep) {
        if (colorTarget == null) return;
        if (!keep) {
            colorTarget.color = colorBefore;
        } else if (colorTarget.color == NO_COLOR) {
            settings.edit().remove(colorKey(colorTarget)).apply();
        } else {
            settings.edit().putInt(colorKey(colorTarget), colorTarget.color).apply();
        }
        colorTarget = null;
        invalidate();
    }

    /** Which half of the screen the chosen control is on, so the picker can open on the other. */
    boolean isPickedOnLeft() {
        return colorTarget != null && colorTarget.x < getWidth() / 2f;
    }

    void beginEditor() {
        editorMode = true;
        hidden = false;
        selected = null;
        editorPointer = -1;
        releaseControls();
        invalidate();
    }

    private int selectedStyle(Control c) {
        return style == STYLE_HYBRID ? c.visualStyle : style;
    }

    void endEditor() {
        endColor(false);
        if (!editorMode) return; // (also called when the activity closes: the defaults are not a user's layout)
        saveLayout();
        editorMode = false;
        selected = null;
        editorPointer = -1;
        invalidate();
    }

    void resizeSelected(float amount) {
        if (!editorMode || selected == null || getHeight() <= 0) return;
        selected.r = Math.max(getHeight() * 0.025f,
                Math.min(getHeight() * 0.24f, selected.r + amount * getHeight() * 0.01f));
        saveLayout();
        invalidate();
    }

    String cycleSelectedShape() {
        if (!editorMode || selected == null || selectedStyle(selected) != STYLE_CLASSIC) return null;
        selected.shape = (selected.shape + 1) % 4;
        saveLayout();
        invalidate();
        return shapeName(selected.shape);
    }

    String getSelectedShapeName() {
        return selected == null ? "Forma" : shapeName(selected.shape);
    }

    private static String shapeName(int shape) {
        switch (shape) {
            case 1: return "Cuadrado";
            case 2: return "Triángulo";
            case 3: return "Rectángulo";
            default: return "Círculo";
        }
    }

    void setOpacity(int value, boolean persist) {
        opacity = Math.max(0, Math.min(90, value));
        if (persist) settings.edit().putInt("touch_opacity", opacity).apply();
        invalidate();
    }

    int getOpacity() { return opacity; }

    void setSizeScale(int percent) {
        float next = Math.max(0.8f, Math.min(1.2f, percent / 100.0f));
        float factor = next / sizeScale;
        sizeScale = next;
        for (Control c : controls) {
            c.r *= factor;
            c.baseR *= factor;
        }
        settings.edit().putInt("touch_size", Math.round(sizeScale * 100)).apply();
        saveLayout();
        invalidate();
    }

    int getSizeScale() { return Math.round(sizeScale * 100); }

    /** Exports a portable, versioned profile that can be reviewed and edited as plain JSON. */
    String exportProfileJson() {
        try {
            org.json.JSONObject root = new org.json.JSONObject();
            root.put("format", "dragonlr-touch-profile");
            root.put("schema_version", 1);
            root.put("style", style);
            root.put("size_scale_percent", getSizeScale());
            root.put("opacity", opacity);
            root.put("controls_visible", controlsEnabled);
            org.json.JSONArray entries = new org.json.JSONArray();
            for (Control c : controls) {
                String key = syncGeometryKey(c);
                org.json.JSONObject item = new org.json.JSONObject();
                item.put("id", controlId(c));
                item.put("x_offset", settings.getFloat(key + "_dx", 0f));
                item.put("y_offset", settings.getFloat(key + "_dy", 0f));
                item.put("size_multiplier", settings.getFloat(key + "_scale", 1f));
                entries.put(item);
            }
            root.put("controls", entries);
            return root.toString(2);
        } catch (org.json.JSONException impossible) {
            throw new IllegalStateException("Could not serialize touch profile", impossible);
        }
    }

    /** Validates the complete JSON before committing any preference changes. */
    boolean importProfileJson(String json) {
        try {
            org.json.JSONObject root = new org.json.JSONObject(json);
            if (!"dragonlr-touch-profile".equals(root.getString("format"))
                    || root.getInt("schema_version") != 1) return false;

            int importedStyle = root.getInt("style");
            int importedSize = root.getInt("size_scale_percent");
            int importedOpacity = root.getInt("opacity");
            boolean importedVisible = root.getBoolean("controls_visible");
            if (importedStyle < STYLE_CLASSIC || importedStyle > STYLE_GOLD
                    || importedSize < 80 || importedSize > 120
                    || importedOpacity < 0 || importedOpacity > 90) return false;

            org.json.JSONArray entries = root.getJSONArray("controls");
            if (entries.length() < 1 || entries.length() > controls.size()) return false;
            java.util.HashSet<String> seen = new java.util.HashSet<>();
            org.json.JSONObject[] validated = new org.json.JSONObject[entries.length()];
            for (int i = 0; i < entries.length(); i++) {
                org.json.JSONObject item = entries.getJSONObject(i);
                String id = item.getString("id");
                if (findControl(id) == null || !seen.add(id)) return false;
                double dx = item.getDouble("x_offset");
                double dy = item.getDouble("y_offset");
                double scale = item.getDouble("size_multiplier");
                if (Double.isNaN(dx) || Double.isInfinite(dx) || Math.abs(dx) > 1.5
                        || Double.isNaN(dy) || Double.isInfinite(dy) || Math.abs(dy) > 1.5
                        || Double.isNaN(scale) || Double.isInfinite(scale)
                        || scale < 0.35 || scale > 2.5) return false;
                validated[i] = item;
            }

            android.content.SharedPreferences.Editor edit = settings.edit()
                    .putInt("touch_style", importedStyle)
                    .putInt("touch_size", importedSize)
                    .putInt("touch_opacity", importedOpacity)
                    .putBoolean("touch_visible", importedVisible);
            String importedGroup = importedStyle == STYLE_AURA ? "aura_"
                    : importedStyle == STYLE_HYBRID ? "hybrid_" : "standard_";
            for (org.json.JSONObject item : validated) {
                if ("b-101".equals(item.getString("id"))) continue; // Legacy combined MENU control is no longer supported.
                String key = "touch_sync_" + importedGroup + item.getString("id");
                edit.putFloat(key + "_dx", (float) item.getDouble("x_offset"))
                        .putFloat(key + "_dy", (float) item.getDouble("y_offset"))
                        .putFloat(key + "_scale", (float) item.getDouble("size_multiplier"));
            }
            if (!edit.commit()) return false;

            style = importedStyle;
            sizeScale = importedSize / 100.0f;
            opacity = importedOpacity;
            controlsEnabled = importedVisible;
            hidden = false;
            for (Control c : controls) {
                c.active = c == toggle || style != STYLE_HYBRID
                        || settings.getBoolean(activeKey(c), false);
            }
            selected = null;
            editorPointer = -1;
            if (getWidth() > 0 && getHeight() > 0) {
                onSizeChanged(getWidth(), getHeight(), getWidth(), getHeight());
            }
            invalidate();
            return true;
        } catch (Exception invalidProfile) {
            return false;
        }
    }

    void toggleControlsEnabled() {
        controlsEnabled = !controlsEnabled;
        if (!controlsEnabled) releaseControls();
        settings.edit().putBoolean("touch_visible", controlsEnabled).apply();
        invalidate();
    }

    boolean areControlsEnabled() { return controlsEnabled; }

    void resetLayout() {
        android.content.SharedPreferences.Editor edit = settings.edit();
        for (String key : settings.getAll().keySet()) {
            // Reset only the active synchronization group; other groups keep their layouts.
            boolean sharedGeometry = key.startsWith("touch_sync_" +
                    (style == STYLE_AURA ? "aura_" : style == STYLE_HYBRID ? "hybrid_" : "standard_"))
                    || (style != STYLE_AURA && style != STYLE_HYBRID
                    && key.startsWith("touch_sync_") && !key.startsWith("touch_sync_aura_")
                    && !key.startsWith("touch_sync_hybrid_"));
            boolean legacyGeometry = (key.startsWith("layout_") || key.startsWith("layout_s"))
                    && (key.endsWith("_x") || key.endsWith("_y") || key.endsWith("_r"));
            boolean ownShape = (style == STYLE_CLASSIC
                    ? key.startsWith("layout_b") || key.startsWith("layout_a")
                    : key.startsWith(layoutPrefix())) && key.endsWith("_shape");
            if (sharedGeometry || legacyGeometry || ownShape) edit.remove(key);
        }
        if (style == STYLE_HYBRID) {
            for (Control c : controls) {
                if (c == toggle) continue;
                c.active = false;
                edit.remove(activeKey(c));
            }
        }
        edit.apply();
        selected = null;
        onSizeChanged(getWidth(), getHeight(), getWidth(), getHeight());
        invalidate();
    }

    String[] availableControlIds() {
        List<String> ids = new ArrayList<>();
        for (Control c : controls) {
            if (c != toggle && !c.active) ids.add(controlId(c));
        }
        return ids.toArray(new String[0]);
    }

    String controlName(String id) {
        Control c = findControl(id);
        if (c == null) return "";
        if (c == leftStick) return "Stick izquierdo";
        if (c == rightStick) return "Stick derecho";
        return c.label;
    }

    private Control findControl(String id) {
        if (id == null) return null;
        for (Control c : controls) if (controlId(c).equals(id)) return c;
        return null;
    }

    /** Places one logical control using the complete layout rules of its chosen source style. */
    private void placeHybridDefault(Control c, int controlStyle) {
        float w = getWidth(), u = getHeight();
        if (w <= 0 || u <= 0) return;

        if (controlStyle == STYLE_PS2) {
            if (c.stick) {
                place(c, c.axis == 0 ? 0.50f * u : w - 0.50f * u, 0.73f * u, 0.14f * u);
            } else if (c.axis == AXIS_L2 || c.axis == AXIS_R2) {
                place(c, c.axis == AXIS_L2 ? 0.15f * u : w - 0.15f * u, 0.065f * u, 0.060f * u);
            } else if (c.button >= 11 && c.button <= 14) {
                float dx = 0.24f * u, dy = 0.45f * u, d = 0.100f * u;
                float x = c.button == 13 ? dx - d : c.button == 14 ? dx + d : dx;
                float y = c.button == 11 ? dy - d : c.button == 12 ? dy + d : dy;
                place(c, x, y, 0.062f * u);
            } else if (c.button >= 0 && c.button <= 3) {
                float fx = w - 0.26f * u, fy = 0.45f * u, d = 0.130f * u;
                float x = c.button == 2 ? fx - d : c.button == 1 ? fx + d : fx;
                float y = c.button == 3 ? fy - d : c.button == 0 ? fy + d : fy;
                place(c, x, y, 0.072f * u);
            } else if (c.button == 9 || c.button == 10) {
                place(c, c.button == 9 ? 0.15f * u : w - 0.15f * u, 0.180f * u, 0.060f * u);
            } else if (c.button == 4 || c.button == 6) {
                place(c, w / 2f + (c.button == 4 ? -0.11f : 0.11f) * u, 0.93f * u, 0.050f * u);
            } else if (c.button == 7 || c.button == 8) {
                place(c, c.button == 7 ? 0.10f * u : w - 0.10f * u, 0.90f * u, 0.055f * u);
            }
            return;
        }

        if (controlStyle == STYLE_GOLD) {
            if (c.stick) place(c,c.axis==0?0.39f*u:w-0.39f*u,0.76f*u,0.135f*u);
            else if(c.axis==AXIS_L2||c.axis==AXIS_R2) place(c,c.axis==AXIS_L2?0.15f*u:w-0.15f*u,0.075f*u,0.060f*u);
            else if(c.button>=11&&c.button<=14){float dx=0.23f*u,dy=0.43f*u,d=0.095f*u;place(c,c.button==13?dx-d:c.button==14?dx+d:dx,c.button==11?dy-d:c.button==12?dy+d:dy,0.060f*u);}
            else if(c.button>=0&&c.button<=3){float fx=w-0.25f*u,fy=0.43f*u,d=0.125f*u;place(c,c.button==2?fx-d:c.button==1?fx+d:fx,c.button==3?fy-d:c.button==0?fy+d:fy,0.072f*u);}
            else if(c.button==9||c.button==10) place(c,c.button==9?0.15f*u:w-0.15f*u,0.185f*u,0.060f*u);
            else if(c.button==4||c.button==6) place(c,w/2f+(c.button==4?-0.105f:0.105f)*u,0.91f*u,0.050f*u);
            else if(c.button==7||c.button==8) place(c,c.button==7?0.10f*u:w-0.10f*u,0.91f*u,0.050f*u);
            return;
        }
        if (controlStyle == STYLE_AURA) {
            if (c.stick) {
                place(c, c.axis == 0 ? 0.32f * u : w - 0.75f * u,
                        c.axis == 0 ? 0.755f * u : 0.855f * u,
                        c.axis == 0 ? 0.150f * u : 0.100f * u);
            } else if (c.axis == AXIS_L2 || c.axis == AXIS_R2) {
                place(c, c.axis == AXIS_L2 ? 0.12f * u : w - 0.12f * u, 0.095f * u, 0.058f * u);
            } else if (c.button >= 11 && c.button <= 14) {
                float dx = 0.19f * u, dy = 0.44f * u, d = 0.082f * u;
                float x = c.button == 13 ? dx - d : c.button == 14 ? dx + d : dx;
                float y = c.button == 11 ? dy - d : c.button == 12 ? dy + d : dy;
                place(c, x, y, 0.050f * u);
            } else if (c.button >= 0 && c.button <= 3) {
                float ax = w - 0.24f * u, ay = 0.72f * u, orbit = 0.300f * u, side = orbit * 0.70711f;
                if (c.button == 2) place(c, ax, ay, 0.140f * u);
                else if (c.button == 0) place(c, ax - orbit, ay, 0.074f * u);
                else if (c.button == 1) place(c, ax - side, ay - side, 0.074f * u);
                else place(c, ax, ay - orbit, 0.074f * u);
            } else if (c.button == 9 || c.button == 10) {
                place(c, c.button == 9 ? 0.12f * u : w - 0.12f * u, 0.235f * u, 0.058f * u);
            } else if (c.button == 4 || c.button == 6) {
                place(c, w / 2f + (c.button == 4 ? -0.09f : 0.09f) * u, 0.065f * u, 0.045f * u);
            } else if (c.button == 7 || c.button == 8) {
                place(c, c.button == 7 ? 0.065f * u : w - 0.065f * u, 0.935f * u, 0.042f * u);
            }
            return;
        }

        // Classic source style.
        if (c.stick) {
            place(c, c.axis == 0 ? 0.36f * u : w - 0.56f * u,
                    c.axis == 0 ? 0.74f * u : 0.80f * u,
                    c.axis == 0 ? 0.17f * u : 0.12f * u);
        } else if (c.axis == AXIS_L2 || c.axis == AXIS_R2) {
            place(c, c.axis == AXIS_L2 ? 0.12f * u : w - 0.12f * u, 0.09f * u, 0.07f * u);
        } else if (c.button >= 11 && c.button <= 14) {
            float dx = 0.22f * u, dy = 0.34f * u, d = 0.095f * u;
            float x = c.button == 13 ? dx - d : c.button == 14 ? dx + d : dx;
            float y = c.button == 11 ? dy - d : c.button == 12 ? dy + d : dy;
            place(c, x, y, 0.055f * u);
        } else if (c.button >= 0 && c.button <= 3) {
            float fx = w - 0.27f * u, fy = 0.50f * u, d = 0.13f * u;
            float x = c.button == 2 ? fx - d : c.button == 1 ? fx + d : fx;
            float y = c.button == 3 ? fy - d : c.button == 0 ? fy + d : fy;
            place(c, x, y, 0.075f * u);
        } else if (c.button == 9 || c.button == 10) {
            place(c, c.button == 9 ? 0.30f * u : w - 0.30f * u, 0.09f * u, 0.07f * u);
        } else if (c.button == 4 || c.button == 6) {
            place(c, w / 2f + (c.button == 4 ? -0.14f : 0.14f) * u, 0.92f * u, 0.055f * u);
        } else if (c.button == 7 || c.button == 8) {
            place(c, c.button == 7 ? 0.10f * u : w - 0.10f * u, 0.90f * u, 0.055f * u);
        }
    }

    boolean addControl(String id, int requestedStyle) {
        if (!editorMode || style != STYLE_HYBRID) return false;
        Control c = findControl(id);
        if (c == null || c == toggle || c.active) return false;
        int controlStyle = validVisualStyle(requestedStyle);
        c.visualStyle = controlStyle;
        placeHybridDefault(c, controlStyle);
        loadControlLayout(c, getWidth(), getHeight());
        c.active = true;
        settings.edit().putBoolean(activeKey(c), true)
                .putInt(visualKey(c), controlStyle).apply();
        selected = c;
        saveLayout();
        invalidate();
        return true;
    }

    boolean removeSelectedControl() {
        if (!editorMode || style != STYLE_HYBRID || selected == null || selected == toggle) return false;
        saveLayout();
        releaseControls();
        selected.active = false;
        settings.edit().putBoolean(activeKey(selected), false).apply();
        selected = null;
        invalidate();
        return true;
    }

    String getSelectedControlName() {
        if (selected == null) return "";
        if (selected.stick) return selected == leftStick ? "Stick izquierdo" : "Stick derecho";
        return selected.label;
    }

    String cycleSelectedVisualStyle() {
        if (!editorMode || style != STYLE_HYBRID || selected == null || selected == toggle) return null;
        selected.visualStyle = (selected.visualStyle + 1) % 4;
        settings.edit().putInt(visualKey(selected), selected.visualStyle).apply();
        invalidate();
        return STYLE_NAMES[selected.visualStyle];
    }

    @Override
    protected void onDraw(Canvas canvas) {
        if (editorMode) {
            drawControls(canvas, true);
            return;
        }
        if (!running || (!controlsEnabled && style != STYLE_HYBRID)
                || settingsOpen || GameActivity.nativeSettingsOpen()) {
            return;
        }
        drawControls(canvas, false);
        if (miscVisible) {
            drawMisc(canvas);
        }
    }

    private void drawControls(Canvas canvas, boolean editing) {
        long now = SystemClock.uptimeMillis();
        float elapsed = Math.min(32, Math.max(0, now - lastFrame)); // (a long pause counts as one frame)
        lastFrame = now;
        boolean moving = false;
        for (Control c : controls) {
            if ((!live(c) && c != toggle)
                    || (!editing && hidden && c != toggle)
                    || (!editing && !controlsEnabled && c != toggle)) {
                continue;
            }
            float target = c.down ? 1 : 0;
            c.press = target > c.press
                    ? Math.min(target, c.press + elapsed / GROW_MS)
                    : Math.max(target, c.press - elapsed / SHRINK_MS);
            moving |= c.press != target;
            float scale = 1 + c.press * (c.stick ? STICK_GROWTH : BUTTON_GROWTH);
            canvas.save();
            canvas.scale(scale, scale, c.x, c.y);
            drawControl(canvas, c, editing);
            canvas.restore();
        }
        if (moving) postInvalidateOnAnimation();
        if (style == STYLE_GOLD && goldCreditUntil > now) {
            float remain=(goldCreditUntil-now)/(float)GOLD_CREDIT_DURATION_MS;
            float creditProgress=1f-remain;
            int a=Math.round(220*Math.max(0f,Math.min(1f,Math.min(creditProgress/0.14f,remain/0.20f))));
            paint.setStyle(Paint.Style.FILL); paint.setTextAlign(Paint.Align.CENTER);
            paint.setTextSize(Math.max(10f,getHeight()*0.016f)); paint.setColor((Math.max(0,Math.min(255,a))<<24)|0x00FFFFFF);
            canvas.drawText("Diseño de controles: THERADITZ14 🇦🇷",getWidth()/2f,getHeight()*0.115f,paint);
            postInvalidateOnAnimation();
        }
        if (editing) {
            paint.setStyle(Paint.Style.FILL);
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTextSize(Math.max(14, getHeight() * 0.022f));
            paint.setColor(0xFFFFCF50);
            if (selected != null) {
                canvas.drawText(selected.label.isEmpty() ? (selected.stick ? "STICK" : "CONTROL") : selected.label,
                        selected.x, Math.max(getHeight() * 0.20f, selected.y - selected.r - 12), paint);
            }
        }
    }

    private void drawControl(Canvas canvas, Control c, boolean editing) {
        // Apply opacity to the complete control (including utility controls) without
        // changing its hit area or touch handling. At 0%, it remains fully interactive.
        int layer = canvas.saveLayerAlpha(c.x - c.r * 2.0f, c.y - c.r * 2.0f,
                c.x + c.r * 2.0f, c.y + c.r * 2.0f,
                Math.round(opacity * 255.0f / 100.0f));
        if (c == toggle) {
            drawUtilityControl(canvas, c, editing);
            canvas.restoreToCount(layer);
            return;
        }
        if (pspMode && c.chord >= 0) {
            drawChord(canvas, c, editing);
            canvas.restoreToCount(layer);
            return;
        }
        int alpha = 255;
        int visualStyle = selectedStyle(c);
        if (visualStyle != STYLE_CLASSIC) {
            boolean face = c == cross || c == circle || c == triangle;
            float anchorX = face ? auraAttackAnchorX() : auraPadCenterX();
            float anchorY = face ? auraAttackAnchorY() : auraPadCenterY();
            skins.draw(canvas, visualStyle, c, alpha, editing && c == selected, anchorX, anchorY);
            canvas.restoreToCount(layer);
            return;
        }
        boolean tinted = c.color != NO_COLOR;
        int rgb = tinted ? c.color : 0x00FFFFFF;
        float rest = tinted ? 0.50f : 0.34f; // a colour needs a fuller body than white to be told apart
        paint.setColor(c.down ? (alpha << 24) | rgb : (Math.round(alpha * rest) << 24) | rgb);
        paint.setStyle(Paint.Style.FILL);
        drawControlShape(canvas, c);
        paint.setStyle(Paint.Style.STROKE);
        boolean marked = editing && c == selected;
        paint.setStrokeWidth(marked ? 5 : 3);
        paint.setColor(marked ? 0xFFFFCF50 : (alpha << 24) | rgb);
        drawControlShape(canvas, c);
        paint.setStyle(Paint.Style.FILL);
        // A coloured button keeps its colour while selected; its label turns white when the body is lit.
        if (tinted) paint.setColor((alpha << 24) | (c.down && !c.stick ? 0x00FFFFFF : rgb));
        if (c.stick) {
            canvas.drawCircle(c.x + c.kx * c.r * 0.6f, c.y + c.ky * c.r * 0.6f, c.r * 0.4f, paint);
        } else {
            paint.setTextAlign(Paint.Align.CENTER);
            String label = style == STYLE_HYBRID && c == toggle ? "+" : c.label;
            paint.setTextSize(c.r * (label.length() > 3 ? 0.6f : 0.85f));
            canvas.drawText(label, c.x, c.y - (paint.ascent() + paint.descent()) / 2, paint);
        }
        canvas.restoreToCount(layer);
    }

    /** A PSP chord button: one round look for every style, the action on top and the two buttons it presses below. */
    private void drawChord(Canvas canvas, Control c, boolean editing) {
        boolean tinted = c.color != NO_COLOR;
        int rgb = tinted ? c.color : 0x00FFFFFF;
        boolean marked = editing && c == selected;
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(c.down ? 0xFF000000 | rgb : (Math.round(255 * 0.34f) << 24) | rgb);
        canvas.drawCircle(c.x, c.y, c.r, paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(marked ? 5 : 3);
        paint.setColor(marked ? 0xFFFFCF50 : 0xFF000000 | rgb);
        canvas.drawCircle(c.x, c.y, c.r, paint);
        paint.setStyle(Paint.Style.FILL);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setColor(c.down ? 0xFF000000 : 0xFF000000 | rgb); // (a lit button is solid: dark text)
        paint.setTextSize(c.r * (c.chordName.length() > 6 ? 0.34f : 0.40f));
        canvas.drawText(c.chordName, c.x, c.y - c.r * 0.10f - (paint.ascent() + paint.descent()) / 2, paint);
        paint.setTextSize(c.r * 0.28f);
        canvas.drawText(c.chordKeys, c.x, c.y + c.r * 0.42f - (paint.ascent() + paint.descent()) / 2, paint);
    }

    private void drawUtilityControl(Canvas canvas, Control c, boolean editing) {
        float r = c.r;
        int alpha = Math.round(opacity * 255f / 100f);
        boolean marked = editing && c == selected;
        float left = c.x - r * 1.32f, top = c.y - r * 0.82f;
        float right = c.x + r * 1.32f, bottom = c.y + r * 0.82f;
        paint.setStyle(Paint.Style.FILL);
        paint.setColor((Math.min(230, alpha + 35) << 24) | 0x00101828);
        canvas.drawRoundRect(left, top, right, bottom, r * 0.48f, r * 0.48f, paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(marked ? Math.max(3f, r * 0.10f) : Math.max(1.5f, r * 0.055f));
        paint.setColor(marked ? 0xFFFFCF50 : (Math.min(220, alpha + 65) << 24) | 0x00E8F0FF);
        canvas.drawRoundRect(left, top, right, bottom, r * 0.48f, r * 0.48f, paint);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0xFFFFCF50);
        Path eye = new Path();
        eye.moveTo(c.x - r * 0.62f, c.y);
        eye.quadTo(c.x, c.y - r * 0.62f, c.x + r * 0.62f, c.y);
        eye.quadTo(c.x, c.y + r * 0.62f, c.x - r * 0.62f, c.y);
        eye.close();
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(Math.max(2f, r * 0.12f));
        canvas.drawPath(eye, paint);
        paint.setStyle(Paint.Style.FILL);
        canvas.drawCircle(c.x, c.y, r * 0.18f, paint);
        paint.setStyle(Paint.Style.FILL);
    }

    private float auraAttackAnchorX() {
        if (style != STYLE_HYBRID || (square.active && square.visualStyle == STYLE_AURA)) return square.x;
        return getWidth() - 0.24f * getHeight();
    }

    private float auraAttackAnchorY() {
        if (style != STYLE_HYBRID || (square.active && square.visualStyle == STYLE_AURA)) return square.y;
        return 0.72f * getHeight();
    }

    private float auraPadCenterX() {
        if (style != STYLE_HYBRID || (left.active && right.active
                && left.visualStyle == STYLE_AURA && right.visualStyle == STYLE_AURA)) {
            return (left.x + right.x) / 2f;
        }
        return 0.19f * getHeight();
    }

    private float auraPadCenterY() {
        if (style != STYLE_HYBRID || (up.active && down.active
                && up.visualStyle == STYLE_AURA && down.visualStyle == STYLE_AURA)) {
            return (up.y + down.y) / 2f;
        }
        return 0.44f * getHeight();
    }

    private void drawControlShape(Canvas canvas, Control c) {
        float r = c.r;
        Path path = new Path();
        switch (c.shape) {
            case 1: // square
                path.addRect(c.x - r, c.y - r, c.x + r, c.y + r, Path.Direction.CW);
                canvas.drawPath(path, paint);
                break;
            case 2: // triangle
                path.moveTo(c.x, c.y - r);
                path.lineTo(c.x + r * 0.92f, c.y + r * 0.78f);
                path.lineTo(c.x - r * 0.92f, c.y + r * 0.78f);
                path.close();
                canvas.drawPath(path, paint);
                break;
            case 3: // rectangle
                path.addRect(c.x - r * 1.35f, c.y - r * 0.75f,
                        c.x + r * 1.35f, c.y + r * 0.75f, Path.Direction.CW);
                canvas.drawPath(path, paint);
                break;
            default:
                canvas.drawCircle(c.x, c.y, r, paint);
                break;
        }
    }

    private static boolean inside(Control c, float x, float y, float slack) {
        float dx = x - c.x, dy = y - c.y, r = c.r * slack;
        return dx * dx + dy * dy <= r * r;
    }

    private boolean hits(Control c, float x, float y) {
        if (pspMode && c.chord >= 0) return inside(c, x, y, 1.2f);
        int visualStyle = selectedStyle(c);
        if (visualStyle == STYLE_AURA) {
            if (c == l1 || c == l2 || c == r1 || c == r2) {
                return Math.abs(x - c.x) <= c.r * 1.75f && Math.abs(y - c.y) <= c.r * 1.1f;
            }
            if (c == cross || c == circle || c == triangle) {
                float anchorX = auraAttackAnchorX(), anchorY = auraAttackAnchorY();
                float orbit = (float) Math.hypot(c.x - anchorX, c.y - anchorY);
                if (orbit > c.r * 2.4f) { // still around the attack button: an arc
                    float distance = (float) Math.hypot(x - anchorX, y - anchorY);
                    double turn = Math.atan2(y - anchorY, x - anchorX) - Math.atan2(c.y - anchorY, c.x - anchorX);
                    turn = Math.abs(Math.atan2(Math.sin(turn), Math.cos(turn)));
                    return Math.abs(distance - orbit) <= c.r * 1.1f && turn <= Math.toRadians(TouchSkins.ARC / 2 + 2);
                }
            }
        }
        if (visualStyle != STYLE_CLASSIC && (c == l1 || c == l2 || c == r1 || c == r2)) {
            // The new styles draw wide shoulder buttons: the touch area matches them.
            float widthSlack = visualStyle == STYLE_GOLD ? 1.65f : 1.45f;
            return Math.abs(x - c.x) <= c.r * widthSlack && Math.abs(y - c.y) <= c.r * 1.05f;
        }
        return inside(c, x, y, visualStyle == STYLE_GOLD ? 1.38f : 1.2f);
    }

    /**
     * New styles only: while the four directions still form a cross, it works as one pad with diagonals.
     * Returns null if this finger is not on the pad (or the user has pulled the cross apart).
     */
    private boolean[] padDirections(float x, float y) {
        if (style == STYLE_CLASSIC) return null;
        if (style == STYLE_HYBRID) {
            if (!up.active || !down.active || !left.active || !right.active) return null;
            int directionStyle = selectedStyle(up);
            if (directionStyle == STYLE_CLASSIC || selectedStyle(down) != directionStyle
                    || selectedStyle(left) != directionStyle || selectedStyle(right) != directionStyle) return null;
        }
        float cx = (left.x + right.x) / 2, cy = (up.y + down.y) / 2;
        float rx = (right.x - left.x) / 2, ry = (down.y - up.y) / 2;
        float slack = up.r * 0.6f;
        if (rx <= 0 || ry <= 0 || Math.abs(up.x - cx) > slack || Math.abs(down.x - cx) > slack
                || Math.abs(left.y - cy) > slack || Math.abs(right.y - cy) > slack
                || Math.abs(rx - ry) > slack) {
            return null;
        }
        float dx = x - cx, dy = y - cy;
        float distance = (float) Math.hypot(dx, dy), reach = rx + right.r * 1.1f;
        if (distance > reach || distance < rx * 0.25f) return null;
        float nx = dx / distance, ny = dy / distance, edge = 0.3827f; // sin 22.5°: eight equal sectors
        return new boolean[] {ny < -edge, ny > edge, nx < -edge, nx > edge}; // up, down, left, right
    }

    /** Aura Ki: a finger on free ground in the lower left brings the movement stick under itself. */
    private void floatStick(int pointer, float x, float y) {
        if (!leftStick.active || leftStick.pointer >= 0
                || (style != STYLE_AURA && style != STYLE_GOLD
                && !(style == STYLE_HYBRID && (leftStick.visualStyle == STYLE_AURA || leftStick.visualStyle == STYLE_GOLD)))
                || x > getWidth() * 0.42f || y < getHeight() * 0.35f) return;
        // Gold Shock: keep the tap-to-place zone close to the stick instead of
        // allowing it to appear anywhere across the lower-left side of the screen.
        if (selectedStyle(leftStick) == STYLE_GOLD) {
            float dx = x - leftStick.x, dy = y - leftStick.y;
            if (dx * dx + dy * dy > leftStick.r * leftStick.r * 1.10f * 1.10f) return;
        }
        for (Control c : controls) {
            if (c.active && !c.stick && (hits(c, x, y) || (padDirections(x, y) != null))) return;
        }
        leftStick.homeX = leftStick.x;
        leftStick.homeY = leftStick.y;
        leftStick.floating = true;
        leftStick.x = x;
        leftStick.y = y;
        leftStick.pointer = pointer;
    }

    /** A floating stick is dragged along when the finger goes past its rim, so turning back is immediate. */
    private static void follow(Control c, float x, float y) {
        float dx = x - c.x, dy = y - c.y, reach = c.r * 0.8f, len = (float) Math.hypot(dx, dy);
        if (len > reach) {
            c.x += dx * (len - reach) / len;
            c.y += dy * (len - reach) / len;
        }
    }

    // ---- MISC: a button over the Options screen and the fight's pause menu; it opens the short list of the main settings ----
    private boolean miscVisible;
    private int miscPointer = -1;

    private float miscLeft() { return getWidth() - miscWidth() - Math.min(getWidth(), getHeight()) * 0.03f; }
    private float miscTop() { return Math.min(getWidth(), getHeight()) * 0.03f; }
    private float miscWidth() { return Math.min(getWidth(), getHeight()) * 0.30f; }
    private float miscHeight() { return Math.min(getWidth(), getHeight()) * 0.095f; }

    private boolean inMisc(float x, float y) {
        return miscVisible && x >= miscLeft() && x <= miscLeft() + miscWidth()
                && y >= miscTop() && y <= miscTop() + miscHeight();
    }

    private final android.graphics.Path miscBar = new android.graphics.Path();

    private void drawMisc(Canvas canvas) {
        // Drawn like one of the Options screen's plates: a rounded bar with a chevron band, blue and see-through while
        // idle, yellow while pressed (the cursor's colour in the game), the label in cream with a dark outline.
        float l = miscLeft(), t = miscTop(), r = l + miscWidth(), b = t + miscHeight(), rad = miscHeight() * 0.5f;
        boolean down = miscPointer >= 0;
        android.graphics.Path bar = miscBar;
        bar.reset();
        bar.addRoundRect(l, t, r, b, rad, rad, android.graphics.Path.Direction.CW);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(down ? 0xF2EAF06A : 0xC63F63C8);
        canvas.drawPath(bar, paint);
        canvas.save();
        canvas.clipPath(bar);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(Math.max(1.5f, miscHeight() * 0.07f));
        paint.setColor(down ? 0x40FFFFFF : 0x4A9FC4F0);
        float step = miscHeight() * 0.42f, mid = (t + b) / 2f, half = miscHeight() * 0.2f;
        for (float x = l - step; x < r + step; x += step) { // a band of chevrons ">>>" through the middle
            canvas.drawLine(x, mid - half, x + half, mid, paint);
            canvas.drawLine(x + half, mid, x, mid + half, paint);
        }
        canvas.restore();
        paint.setStrokeWidth(Math.max(2f, miscHeight() * 0.06f));
        paint.setColor(down ? 0xFFF6FFB4 : 0xFFA9C8F2);
        canvas.drawPath(bar, paint);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(miscHeight() * 0.54f);
        float x = (l + r) / 2f, y = (t + b) / 2f - (paint.ascent() + paint.descent()) / 2f;
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeJoin(Paint.Join.ROUND);
        paint.setStrokeWidth(Math.max(3f, miscHeight() * 0.13f));
        paint.setColor(down ? 0xFF6B4A10 : 0xFF2B2466);
        canvas.drawText("MISC", x, y, paint);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(down ? 0xFFFFF4C8 : 0xFFF4F1FF);
        canvas.drawText("MISC", x, y, paint);
        paint.setStrokeJoin(Paint.Join.MITER);
    }

    /** A finger on the MISC button is not a menu gesture and not a stick; lifted on the button it opens the list. */
    private boolean miscGesture(MotionEvent e) {
        int action = e.getActionMasked(), index = e.getActionIndex();
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            if (miscPointer < 0 && inMisc(e.getX(index), e.getY(index))) {
                miscPointer = e.getPointerId(index);
                invalidate();
                return true;
            }
            return false;
        }
        if (miscPointer < 0) {
            return false;
        }
        if (action == MotionEvent.ACTION_CANCEL) {
            miscPointer = -1;
            invalidate();
        } else if ((action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP)
                && e.getPointerId(index) == miscPointer) {
            boolean open = inMisc(e.getX(index), e.getY(index));
            miscPointer = -1;
            invalidate();
            if (open) {
                GameActivity.nativeMiscButton(1);
            }
        }
        return false;
    }

    // ---- Game menus by touch: a finger that starts off every button drives the 2D menus like a phone game ----
    // Drag along one axis (locked once it passes the slop): up/down or left/right moves the cursor one step per
    // 8.5% of the screen. Short tap: confirm. Long press, two-finger tap or a tap in the top-left corner: cancel.
    private int menuPointer = -1;
    private float menuAnchorX, menuAnchorY, menuStartX, menuStartY;
    private long menuStartMs;
    private boolean menuDragged, menuTwoFinger;
    private int menuAxis; // 0 = undecided, 1 = horizontal, 2 = vertical
    private boolean menuLongFired;
    private final Runnable menuLongPress = new Runnable() {
        @Override
        public void run() {
            if (menuPointer >= 0 && !menuDragged && !menuLongFired) {
                menuLongFired = true;
                pulse(1); // long press: cancel / back
            }
        }
    };

    /** Presses a pad button for a moment (long enough for one game frame to see it, short enough not to repeat). */
    private void pulse(final int button) {
        GameActivity.nativeButton(button, true);
        postDelayed(new Runnable() {
            @Override
            public void run() {
                GameActivity.nativeButton(button, false);
            }
        }, 70);
    }

    private boolean onAnyControl(float x, float y) {
        for (Control c : controls) {
            if (c.active && inside(c, x, y, 1.4f)) {
                return true;
            }
        }
        return inMisc(x, y);
    }

    private void menuEnd() {
        menuPointer = -1;
        removeCallbacks(menuLongPress);
    }

    /** Returns true when this event's finger belongs to the menu gesture (so no floating stick should take it). */
    private boolean menuGesture(MotionEvent e) {
        int action = e.getActionMasked(), index = e.getActionIndex();
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            if (menuPointer < 0 && GameActivity.nativeMenuTouch()
                    && !onAnyControl(e.getX(index), e.getY(index))) {
                menuPointer = e.getPointerId(index);
                menuStartX = menuAnchorX = e.getX(index);
                menuStartY = menuAnchorY = e.getY(index);
                menuStartMs = SystemClock.uptimeMillis();
                menuDragged = menuTwoFinger = menuLongFired = false;
                menuAxis = 0;
                postDelayed(menuLongPress, 650);
                return true;
            }
            if (menuPointer >= 0 && !menuDragged && !menuLongFired
                    && !onAnyControl(e.getX(index), e.getY(index))) {
                menuTwoFinger = true; // a second finger while the first is still: cancel on lift
            }
            return false;
        }
        if (menuPointer < 0) {
            return false;
        }
        int at = e.findPointerIndex(menuPointer);
        if (action == MotionEvent.ACTION_CANCEL || at < 0) {
            menuEnd();
            return false;
        }
        if (action == MotionEvent.ACTION_MOVE) {
            float stepX = Math.max(getWidth() * 0.085f, 40f), stepY = Math.max(getHeight() * 0.085f, 40f);
            float dx = e.getX(at) - menuAnchorX, dy = e.getY(at) - menuAnchorY;
            if (menuAxis == 0) {
                float slop = Math.max(getHeight() * 0.03f, 18f);
                float tx = e.getX(at) - menuStartX, ty = e.getY(at) - menuStartY;
                if (Math.abs(tx) > slop || Math.abs(ty) > slop) {
                    menuAxis = Math.abs(tx) > Math.abs(ty) ? 1 : 2;
                    menuDragged = true;
                    removeCallbacks(menuLongPress);
                }
            }
            if (menuAxis == 2 && Math.abs(dy) >= stepY) {
                menuAnchorY += dy > 0 ? stepY : -stepY;
                pulse(dy > 0 ? 11 : 12); // finger up -> next entry (down), like scrolling a phone list
            } else if (menuAxis == 1 && Math.abs(dx) >= stepX) {
                menuAnchorX += dx > 0 ? stepX : -stepX;
                pulse(dx > 0 ? 14 : 13); // finger right -> right
            }
        } else if ((action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP)
                && (e.getPointerId(index) == menuPointer || menuTwoFinger)) {
            long held = SystemClock.uptimeMillis() - menuStartMs;
            if (!menuDragged && !menuLongFired && held < 450) {
                boolean corner = menuStartX < getWidth() * 0.12f && menuStartY < getHeight() * 0.16f;
                pulse(menuTwoFinger || corner ? 1 : 0); // tap confirms; two fingers or the top-left corner cancel
            }
            menuEnd();
        }
        return false;
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (editorMode) {
            int action = e.getActionMasked(), index = e.getActionIndex();
            if (action == MotionEvent.ACTION_DOWN) {
                float x = e.getX(index), y = e.getY(index);
                selected = null;
                for (Control c : controls) {
                    if (!c.active) continue;
                    if (inside(c, x, y, 1.5f) && (selected == null
                            || Math.hypot(x - c.x, y - c.y) < Math.hypot(x - selected.x, y - selected.y))) {
                        selected = c;
                    }
                }
                if (selected != null) {
                    editorPointer = e.getPointerId(index);
                    editorOffsetX = selected.x - x;
                    editorOffsetY = selected.y - y;
                }
                invalidate();
                return true;
            }
            if (action == MotionEvent.ACTION_MOVE && selected != null && editorPointer >= 0) {
                int at = e.findPointerIndex(editorPointer);
                if (at >= 0) {
                    float margin = selected.r;
                    selected.x = Math.max(margin, Math.min(getWidth() - margin, e.getX(at) + editorOffsetX));
                    selected.y = Math.max(margin, Math.min(getHeight() - margin, e.getY(at) + editorOffsetY));
                    invalidate();
                }
                return true;
            }
            if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL
                    || action == MotionEvent.ACTION_POINTER_UP) {
                editorPointer = -1;
                saveLayout();
                invalidate();
                return true;
            }
            return true;
        }
        if (!running || (!controlsEnabled && style != STYLE_HYBRID) || GameActivity.nativeSettingsOpen()) {
            return false; // Settings owns the touch; let SDL/ImGui receive it.
        }
        boolean miscFinger = miscGesture(e);
        boolean menuFinger = menuGesture(e) || miscFinger;
        int action = e.getActionMasked(), index = e.getActionIndex();
        boolean lifted = action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP;
        boolean cancel = action == MotionEvent.ACTION_CANCEL;
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            float x = e.getX(index), y = e.getY(index);
            if (inside(toggle, x, y, 1.5f)) {
                if (style == STYLE_HYBRID) {
                    ((GameActivity) getContext()).openTouchEditor();
                    return true;
                }
                hidden = !hidden;
                toggle.press = 1;
            } else if (!hidden && controlsEnabled) {
                boolean taken = false;
                for (Control c : controls) {
                    if (live(c) && c.stick && c.pointer < 0
                            && inside(c, x, y, selectedStyle(c) == STYLE_GOLD ? 1.40f : 1.25f)) {
                        c.pointer = e.getPointerId(index);
                        taken = true;
                        break;
                    }
                }
                if (!taken && !menuFinger && (style == STYLE_AURA || style == STYLE_GOLD
                        || (style == STYLE_HYBRID && leftStick.active
                        && (leftStick.visualStyle == STYLE_AURA || leftStick.visualStyle == STYLE_GOLD)))) {
                    floatStick(e.getPointerId(index), x, y);
                }
            }
        }
        for (Control c : controls) {
            if (!controlsEnabled && style == STYLE_HYBRID) continue;
            if (c == toggle || !live(c)) {
                continue;
            }
            if (c.stick) {
                float kx = 0, ky = 0;
                int at = c.pointer < 0 ? -1 : e.findPointerIndex(c.pointer);
                if (at < 0 || cancel || hidden || (lifted && at == index)) {
                    c.pointer = -1;
                    rest(c);
                } else {
                    if (c.floating) {
                        follow(c, e.getX(at), e.getY(at));
                    }
                    kx = (e.getX(at) - c.x) / (c.r * 0.8f);
                    ky = (e.getY(at) - c.y) / (c.r * 0.8f);
                    float len = (float) Math.hypot(kx, ky);
                    if (len > 1) {
                        kx /= len;
                        ky /= len;
                    }
                }
                if (kx != c.kx || ky != c.ky) {
                    c.kx = kx;
                    c.ky = ky;
                    GameActivity.nativeAxis(c.axis, Math.round(kx * 32767));
                    GameActivity.nativeAxis(c.axis + 1, Math.round(ky * 32767));
                }
                c.down = c.pointer >= 0;
                continue;
            }
            boolean pressed = false;
            for (int i = 0; i < e.getPointerCount() && !cancel && !hidden; i++) {
                int id = e.getPointerId(i);
                if ((lifted && i == index) || id == leftStick.pointer || id == rightStick.pointer) {
                    continue;
                }
                int direction = c == up ? 0 : c == down ? 1 : c == left ? 2 : c == right ? 3 : -1;
                boolean[] pad = direction < 0 ? null : padDirections(e.getX(i), e.getY(i));
                pressed |= pad != null ? pad[direction] : hits(c, e.getX(i), e.getY(i));
            }
            if (pressed != c.down) {
                c.down = pressed;
                if (pressed && (c.button >= 0 || c.axis == AXIS_L2 || c.axis == AXIS_R2)) {
                    performTouchHaptic();
                }
                sendControl(c, pressed);
            }
        }
        invalidate();
        return true;
    }
}
