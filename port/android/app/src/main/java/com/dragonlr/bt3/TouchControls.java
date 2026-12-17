package com.dragonlr.bt3;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;

import java.util.ArrayList;
import java.util.List;
import java.util.HashSet;
import java.util.Set;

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
        float press;        // 0 at rest .. 1 fully pressed: drives the grow animation
        float homeX, homeY; // floating stick: where it rests
        boolean floating;   // floating stick: moved under the finger for now
        boolean down;
        boolean active = true; // Hybrid: whether this control is currently on screen
        int visualStyle = STYLE_CLASSIC; // Hybrid: each control can use its own visual style
        int shape; // 0 circle, 1 square, 2 triangle, 3 rectangle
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
    private final Set<Integer> luaTouchPointers = new HashSet<>();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private boolean running, hidden, controlsEnabled = true, settingsOpen, editorMode;
    private float sizeScale = 1.0f;
    private int opacity = 48;
    private int style = STYLE_CLASSIC;
    private final TouchSkins skins;
    private long lastFrame;
    private Control selected, colorTarget;
    private int colorBefore;
    private int editorPointer = -1;
    private float editorOffsetX, editorOffsetY;
    private android.content.SharedPreferences settings;
    private long goldCreditUntil;
    private static final long GOLD_CREDIT_DURATION_MS = 2600L;

    // Legends HUD cards are independent touch targets in battle portrait mode.
    // SDL Gamepad button IDs: Cross=0, Circle=1, Square=2, Triangle=3, L1=9.
    private final int[] legendCardPointers = {-1, -1, -1, -1};
    private final boolean[] legendCardDown = new boolean[4];
    private final int[] legendButtonRefs = new int[16];
    private int legendL2Refs;
    // Vertical movement gesture for the Legends HUD portrait layout.
    private int legendMovePointer = -1;
    private boolean legendMoveXDown;
    // Hitbox follows the green frame in the reference image (left portrait card area).
    private static final float LEGEND_MOVE_ZONE_RIGHT = 0.33f;
    private static final float LEGEND_MOVE_ZONE_TOP = 0.60f;
    private static final float LEGEND_MOVE_ZONE_BOTTOM = 0.83f;
    private static final float LEGEND_MOVE_CENTER_Y = 0.715f;
    private static final float LEGEND_MOVE_MAX_TRAVEL = 0.105f;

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
        sizeScale = Math.max(0.8f, Math.min(1.2f, settings.getInt("touch_size", 100) / 100.0f));
        opacity = Math.max(20, Math.min(90, settings.getInt("touch_opacity", 48)));
        style = validStyle(settings.getInt("touch_style", STYLE_CLASSIC));
        for (Control c : controls) {
            c.color = settings.getInt(colorKey(c), NO_COLOR);
            c.visualStyle = validVisualStyle(settings.getInt(visualKey(c), STYLE_CLASSIC));
            c.active = c == toggle || style != STYLE_HYBRID || settings.getBoolean(activeKey(c), false);
        }
        poll();
    }

    private Control add(Control c) {
        controls.add(c);
        return c;
    }

    private Control button(String label, int number) {
        return add(new Control(label, number, -1, false));
    }

    private void poll() {
        boolean now = GameActivity.nativeRunning();
        boolean menu = now && GameActivity.nativeSettingsOpen();
        if (menu && !settingsOpen) {
            releaseControls();
        }
        if (now != running || menu != settingsOpen) {
            running = now;
            settingsOpen = menu;
            invalidate();
        }
        postDelayed(this::poll, 150);
    }

    private void releaseControls() {
        releaseLegendCards();
        releaseLegendMovement();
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
                if (c.button >= 0) {
                    GameActivity.nativeButton(c.button, false);
                } else if (c.axis >= 0) {
                    GameActivity.nativeAxis(c.axis, -32768);
                }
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

    private void loadControlLayout(Control c, int width, int height) {
        if (width <= 0 || height <= 0) return;
        String key = layoutKey(c);
        if (settings.contains(key + "_x")) {
            c.x = settings.getFloat(key + "_x", c.x / width) * width;
            c.y = settings.getFloat(key + "_y", c.y / height) * height;
            c.r = Math.max(height * 0.025f,
                    Math.min(height * 0.24f, settings.getFloat(key + "_r", c.r / height) * height));
            c.shape = Math.max(0, Math.min(3, settings.getInt(key + "_shape", 0)));
        }
    }

    private void loadLayout(int width, int height) {
        if (width <= 0 || height <= 0) return;
        for (Control c : controls) loadControlLayout(c, width, height);
    }

    private void saveLayout() {
        if (getWidth() <= 0 || getHeight() <= 0) return;
        android.content.SharedPreferences.Editor edit = settings.edit();
        for (Control c : controls) {
            if (!c.active && c != toggle) continue;
            String key = layoutKey(c);
            edit.putFloat(key + "_x", c.x / getWidth());
            edit.putFloat(key + "_y", c.y / getHeight());
            edit.putFloat(key + "_r", c.r / getHeight());
            edit.putInt(key + "_shape", c.shape);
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
        opacity = Math.max(20, Math.min(90, value));
        if (persist) settings.edit().putInt("touch_opacity", opacity).apply();
        invalidate();
    }

    int getOpacity() { return opacity; }

    void setSizeScale(int percent) {
        float next = Math.max(0.8f, Math.min(1.2f, percent / 100.0f));
        float factor = next / sizeScale;
        sizeScale = next;
        for (Control c : controls) c.r *= factor;
        settings.edit().putInt("touch_size", Math.round(sizeScale * 100)).apply();
        saveLayout();
        invalidate();
    }

    int getSizeScale() { return Math.round(sizeScale * 100); }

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
            // The classic keys are "layout_b.." / "layout_a..": the others must survive its reset.
            boolean own = style == STYLE_CLASSIC
                    ? key.startsWith("layout_b") || key.startsWith("layout_a")
                    : key.startsWith(layoutPrefix());
            if (own) edit.remove(key);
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
    }

    private void drawControls(Canvas canvas, boolean editing) {
        long now = SystemClock.uptimeMillis();
        float elapsed = Math.min(32, Math.max(0, now - lastFrame)); // (a long pause counts as one frame)
        lastFrame = now;
        boolean moving = false;
        for (Control c : controls) {
            if ((editing && c == toggle) || (!c.active && c != toggle)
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
        int alpha = Math.round(opacity * 255.0f / 100.0f);
        int visualStyle = selectedStyle(c);
        if (visualStyle != STYLE_CLASSIC) {
            boolean face = c == cross || c == circle || c == triangle;
            float anchorX = face ? auraAttackAnchorX() : auraPadCenterX();
            float anchorY = face ? auraAttackAnchorY() : auraPadCenterY();
            skins.draw(canvas, visualStyle, c, alpha, editing && c == selected, anchorX, anchorY);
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

    private boolean legendCardsEnabled() {
        return !editorMode && !GameActivity.nativeSettingsOpen()
                && ((GameActivity) getContext()).isBattlePortrait();
    }

    /** Card row matches the four equal-width cards drawn by dragon_legends_hud/mod.lua. */
    private int legendCardAt(float x, float y) {
        float left = getWidth() * 0.02f;
        float right = getWidth() * 0.98f;
        float top = getHeight() * 0.875f;
        if (x < left || x >= right || y < top || y > getHeight()) return -1;
        return Math.max(0, Math.min(3, (int) ((x - left) * 4f / (right - left))));
    }

    private boolean isLegendPointer(int pointerId) {
        for (int id : legendCardPointers) if (id == pointerId) return true;
        return false;
    }

    /** The marked left-side area acts as a vertical, pressure-by-distance movement stick. */
    private boolean inLegendMoveZone(float x, float y) {
        return legendCardsEnabled()
                && x >= 0f && x <= getWidth() * LEGEND_MOVE_ZONE_RIGHT
                && y >= getHeight() * LEGEND_MOVE_ZONE_TOP
                && y <= getHeight() * LEGEND_MOVE_ZONE_BOTTOM;
    }

    private void updateLegendMovement(float y) {
        float center = getHeight() * LEGEND_MOVE_CENTER_Y;
        float delta = y - center;
        float neutral = Math.min(getWidth() * 0.087f, getHeight() * 0.040f);
        float max = getHeight() * LEGEND_MOVE_MAX_TRAVEL;
        float distance = Math.abs(delta);
        float magnitude = distance <= neutral ? 0f
                : Math.min(1f, (distance - neutral) / Math.max(1f, max - neutral));
        // SDL stick Y is negative for up/forward and positive for down/back.
        GameActivity.nativeAxis(0, 0);
        GameActivity.nativeAxis(1, Math.round(Math.signum(delta) * magnitude * 32767f));
        // Hold Cross (X) together with either forward or backward movement, but not in neutral.
        boolean pressX = magnitude > 0f;
        if (pressX != legendMoveXDown) {
            legendMoveXDown = pressX;
            setLegendButton(0, pressX);
        }
    }

    private void releaseLegendMovement() {
        if (legendMovePointer >= 0) {
            legendMovePointer = -1;
            GameActivity.nativeAxis(0, 0);
            GameActivity.nativeAxis(1, 0);
        }
        if (legendMoveXDown) {
            legendMoveXDown = false;
            setLegendButton(0, false);
        }
    }

    private void updateLegendMovementTouch(MotionEvent e, int action, int index,
            boolean lifted, boolean cancel) {
        if (!legendCardsEnabled()) {
            releaseLegendMovement();
            return;
        }
        if (cancel) {
            releaseLegendMovement();
            return;
        }
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            int id = e.getPointerId(index);
            float x = e.getX(index), y = e.getY(index);
            if (legendMovePointer < 0 && !isLegendPointer(id) && !isLuaTouchPointer(id)
                    && leftStick.pointer < 0 && rightStick.pointer < 0
                    && inLegendMoveZone(x, y)) {
                legendMovePointer = id;
                updateLegendMovement(y);
            }
        }
        if (legendMovePointer >= 0) {
            if (lifted && e.getPointerId(index) == legendMovePointer) {
                releaseLegendMovement();
            } else {
                int at = e.findPointerIndex(legendMovePointer);
                if (at >= 0) updateLegendMovement(e.getY(at));
                else releaseLegendMovement();
            }
        }
    }

    private void setLegendButton(int button, boolean down) {
        if (button < 0 || button >= legendButtonRefs.length) return;
        if (down) {
            if (legendButtonRefs[button]++ == 0) GameActivity.nativeButton(button, true);
        } else if (legendButtonRefs[button] > 0) {
            if (--legendButtonRefs[button] == 0) GameActivity.nativeButton(button, false);
        }
    }

    /** L2 is an SDL trigger axis, not a gamepad button. Keep it held while either source requests it. */
    private void setLegendL2(boolean down) {
        if (down) {
            legendL2Refs++;
        } else if (legendL2Refs > 0) {
            legendL2Refs--;
        }
        GameActivity.nativeAxis(AXIS_L2, (legendL2Refs > 0 || l2.down) ? 32767 : -32768);
    }

    private void setLegendCard(int card, boolean down) {
        if (card < 0 || card >= legendCardDown.length || legendCardDown[card] == down) return;
        legendCardDown[card] = down;
        switch (card) {
            case 0: // Golpe: Square -> BTLB_RUSH
                setLegendButton(2, down);
                break;
            case 1: // Ki / Súper ataque 1: L2 + Triangle
                setLegendL2(down);
                setLegendButton(3, down);
                break;
            case 2: // Guardia: Circle -> BTLB_GUARD
                setLegendButton(1, down);
                break;
            case 3: // Blast 1: L1 modifier + Triangle
                setLegendButton(9, down);
                setLegendButton(3, down);
                break;
        }
    }

    private void releaseLegendCards() {
        for (int i = 0; i < legendCardPointers.length; i++) {
            legendCardPointers[i] = -1;
            setLegendCard(i, false);
        }
    }

    private void updateLegendCardTouches(MotionEvent e, int action, int index, boolean lifted, boolean cancel) {
        if (!legendCardsEnabled() || cancel) {
            releaseLegendCards();
            return;
        }
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            int card = legendCardAt(e.getX(index), e.getY(index));
            if (card >= 0 && legendCardPointers[card] < 0) {
                legendCardPointers[card] = e.getPointerId(index);
                setLegendCard(card, true);
            }
        }
        if (lifted) {
            int liftedId = e.getPointerId(index);
            for (int i = 0; i < legendCardPointers.length; i++) {
                if (legendCardPointers[i] == liftedId) {
                    legendCardPointers[i] = -1;
                    setLegendCard(i, false);
                }
            }
        }
    }

    private boolean hits(Control c, float x, float y) {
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

    private void dispatchLuaTouch(MotionEvent e, int action, int index, boolean lifted, boolean cancel) {
        GameActivity activity=(GameActivity)getContext();
        long now=SystemClock.uptimeMillis();
        if(action==MotionEvent.ACTION_DOWN || action==MotionEvent.ACTION_POINTER_DOWN) {
            int id=e.getPointerId(index);
            if(activity.nativeTouch(0,id,e.getX(index)/Math.max(1,getWidth()),e.getY(index)/Math.max(1,getHeight()),now))
                luaTouchPointers.add(id);
        } else if(action==MotionEvent.ACTION_MOVE) {
            for(int i=0;i<e.getPointerCount();i++) { int id=e.getPointerId(i);
                if(luaTouchPointers.contains(id)) activity.nativeTouch(2,id,e.getX(i)/Math.max(1,getWidth()),e.getY(i)/Math.max(1,getHeight()),now);
            }
        } else if(lifted) {
            int id=e.getPointerId(index);
            if(luaTouchPointers.contains(id)) {
                activity.nativeTouch(1,id,e.getX(index)/Math.max(1,getWidth()),e.getY(index)/Math.max(1,getHeight()),now);
                luaTouchPointers.remove(id);
            }
        } else if(cancel) {
            for(Integer id:new ArrayList<>(luaTouchPointers)) {
                int at=e.findPointerIndex(id);
                float x=at>=0?e.getX(at)/Math.max(1,getWidth()):0;
                float y=at>=0?e.getY(at)/Math.max(1,getHeight()):0;
                activity.nativeTouch(3,id,x,y,now);
            }
            luaTouchPointers.clear();
        }
    }
    private boolean isLuaTouchPointer(int id) { return luaTouchPointers.contains(id); }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (editorMode) {
            int action = e.getActionMasked(), index = e.getActionIndex();
            if (action == MotionEvent.ACTION_DOWN) {
                float x = e.getX(index), y = e.getY(index);
                selected = null;
                for (Control c : controls) {
                    if (c == toggle || !c.active) continue;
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
        if (!running || GameActivity.nativeSettingsOpen()
                || (!controlsEnabled && style != STYLE_HYBRID && !((GameActivity) getContext()).isBattlePortrait())) {
            return false; // Settings owns the touch; let SDL/ImGui receive it.
        }
        int action = e.getActionMasked(), index = e.getActionIndex();
        boolean lifted = action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP;
        boolean cancel = action == MotionEvent.ACTION_CANCEL;
        dispatchLuaTouch(e, action, index, lifted, cancel);
        updateLegendCardTouches(e, action, index, lifted, cancel);
        updateLegendMovementTouch(e, action, index, lifted, cancel);
        if (!controlsEnabled && style != STYLE_HYBRID) {
            invalidate();
            return true; // HUD cards remain active even when the decorative gamepad is hidden.
        }
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            float x = e.getX(index), y = e.getY(index);
            if (isLegendPointer(e.getPointerId(index)) || isLuaTouchPointer(e.getPointerId(index))) {
                // This finger belongs to a HUD card; don't also press a gamepad control.
            } else if (inside(toggle, x, y, 1.5f)) {
                if (style == STYLE_HYBRID) {
                    ((GameActivity) getContext()).openTouchEditor();
                    return true;
                }
                hidden = !hidden;
                toggle.press = 1;
            } else if (!hidden && controlsEnabled) {
                boolean taken = false;
                for (Control c : controls) {
                    if (!isLegendPointer(e.getPointerId(index)) && !isLuaTouchPointer(e.getPointerId(index)) && c.active && c.stick && c.pointer < 0
                            && inside(c, x, y, selectedStyle(c) == STYLE_GOLD ? 1.40f : 1.25f)) {
                        c.pointer = e.getPointerId(index);
                        taken = true;
                        break;
                    }
                }
                if (!taken && (style == STYLE_AURA || style == STYLE_GOLD
                        || (style == STYLE_HYBRID && leftStick.active
                        && (leftStick.visualStyle == STYLE_AURA || leftStick.visualStyle == STYLE_GOLD)))) {
                    floatStick(e.getPointerId(index), x, y);
                }
            }
        }
        if (!controlsEnabled && style == STYLE_HYBRID) {
            invalidate();
            return true; // The plus button remains usable while the game controls are hidden.
        }
        for (Control c : controls) {
            if (c == toggle || !c.active) {
                continue;
            }
            if (c.stick) {
                if (c == leftStick && legendMovePointer >= 0) continue;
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
                if ((lifted && i == index) || isLegendPointer(id) || isLuaTouchPointer(id)
                        || id == leftStick.pointer || id == rightStick.pointer || id == legendMovePointer) {
                    continue;
                }
                int direction = c == up ? 0 : c == down ? 1 : c == left ? 2 : c == right ? 3 : -1;
                boolean[] pad = direction < 0 ? null : padDirections(e.getX(i), e.getY(i));
                pressed |= pad != null ? pad[direction] : hits(c, e.getX(i), e.getY(i));
            }
            if (pressed != c.down) {
                c.down = pressed;
                if (c.button >= 0) {
                    GameActivity.nativeButton(c.button, pressed);
                } else {
                    GameActivity.nativeAxis(c.axis, (c == l2 && legendL2Refs > 0) || pressed ? 32767 : -32768);
                }
            }
        }
        invalidate();
        return true;
    }
}
