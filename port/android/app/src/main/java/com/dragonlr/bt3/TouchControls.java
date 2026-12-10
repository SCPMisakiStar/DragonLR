package com.dragonlr.bt3;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.view.MotionEvent;
import android.view.View;

import java.util.ArrayList;
import java.util.List;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * A PS2 controller on the screen. Shown once the game runs; the small button at the top hides and shows it.
 * Button and axis numbers are SDL's gamepad numbers.
 */
final class TouchControls extends View {
    private static final int AXIS_L2 = 4, AXIS_R2 = 5, TOGGLE = -100;

    private static final class Control {
        final String label;
        final int button;   // SDL button, or -1
        final int axis;     // a stick's X axis, or a trigger's axis, or -1
        final boolean stick;
        float x, y, r;
        boolean down;
        int shape; // 0 circle, 1 square, 2 triangle, 3 rectangle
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
    private boolean running, hidden, controlsEnabled = true, settingsOpen, editorMode, profileApplied;
    private float sizeScale = 1.0f;
    private int opacity = 48;
    private Control selected;
    private int editorPointer = -1;
    private float editorOffsetX, editorOffsetY;
    private android.content.SharedPreferences settings;

    private Control cross = button("X", 0), circle = button("O", 1), square = button("[]", 2), triangle = button("/\\", 3);
    private final Control select = button("SEL", 4), start = button("START", 6), l3 = button("L3", 7), r3 = button("R3", 8);
    private final Control l1 = button("L1", 9), r1 = button("R1", 10);
    private final Control up = button("^", 11), down = button("v", 12), left = button("<", 13), right = button(">", 14);
    private final Control l2 = add(new Control("L2", -1, AXIS_L2, false)), r2 = add(new Control("R2", -1, AXIS_R2, false));
    private final Control leftStick = add(new Control("", -1, 0, true)), rightStick = add(new Control("", -1, 2, true));
    private final Control toggle = add(new Control("=", TOGGLE, -1, false));

    TouchControls(Context context) {
        super(context);
        settings = context.getSharedPreferences("dragonlr_game_settings", Context.MODE_PRIVATE);
        controlsEnabled = settings.getBoolean("touch_visible", true);
        sizeScale = Math.max(0.8f, Math.min(1.2f, settings.getInt("touch_size", 100) / 100.0f));
        opacity = Math.max(20, Math.min(90, settings.getInt("touch_opacity", 48)));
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
        for (Control c : controls) {
            if (c.stick) {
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

    /** Applies one layout array exported by Godot's ControllerEditor. Coordinates are normalized
     * against its 660x430 design canvas; action names match controller_editor.gd. */
    boolean applyProfileJson(String json, boolean persist) {
        try {
            JSONArray layout = new JSONArray(json);
            releaseControls();
            controls.clear();
            hidden = false;
            selected = null;
            toggle = add(new Control("=", TOGGLE, -1, false));
            place(toggle, getWidth() / 2f, getHeight() * 0.22f, getHeight() * 0.04f);
            leftStick = null;
            rightStick = null;
            int unsupported = 0;
            for (int i = 0; i < layout.length(); i++) {
                JSONObject item = layout.getJSONObject(i);
                String kind = item.optString("kind", "");
                String action = item.optString("action", "");
                float x = (float)item.optDouble("x", 0.5) * getWidth();
                float y = (float)item.optDouble("y", 0.5) * getHeight();
                float w = (float)item.optDouble("w", 58.0);
                float h = (float)item.optDouble("h", 58.0);
                float radius = Math.max(getHeight() * 0.025f,
                        Math.min(getHeight() * 0.16f, Math.max(w, h) * getHeight() / 430.0f * 0.5f));
                if (kind.equals("CRUCETA") || action.equals("dpad")) {
                    float d = radius * 0.92f;
                    addMapped("↑", 11, -1, false, x, y - d, radius * 0.78f);
                    addMapped("↓", 12, -1, false, x, y + d, radius * 0.78f);
                    addMapped("←", 13, -1, false, x - d, y, radius * 0.78f);
                    addMapped("→", 14, -1, false, x + d, y, radius * 0.78f);
                    continue;
                }
                if (action.equals("left_stick")) {
                    leftStick = addMapped("", -1, 0, true, x, y, radius);
                    continue;
                }
                if (action.equals("right_stick")) {
                    rightStick = addMapped("", -1, 2, true, x, y, radius);
                    continue;
                }
                int button = buttonForAction(action);
                int axis = action.equals("l2") ? AXIS_L2 : action.equals("r2") ? AXIS_R2 : -1;
                if (button < 0 && axis < 0) {
                    unsupported++;
                    continue;
                }
                addMapped(labelForKind(kind), button, axis, false, x, y, radius);
            }
            if (leftStick == null) leftStick = new Control("", -1, 0, true);
            if (rightStick == null) rightStick = new Control("", -1, 2, true);
            saveLayout();
            profileApplied = true;
            if (persist) settings.edit().putString("controller_profile_json", layout.toString()).apply();
            invalidate();
            return unsupported == 0;
        } catch (Exception error) {
            return false;
        }
    }

    private Control addMapped(String label, int button, int axis, boolean stick,
                              float x, float y, float radius) {
        Control control = add(new Control(label, button, axis, stick));
        control.x = x;
        control.y = y;
        control.r = radius;
        return control;
    }

    private static int buttonForAction(String action) {
        switch (action) {
            case "cross": return 0;
            case "circle": return 1;
            case "square": return 2;
            case "triangle": return 3;
            case "select":
            case "share": return 4;
            case "system": return 5;
            case "start":
            case "options": return 6;
            case "l3": return 7;
            case "r3": return 8;
            case "l1": return 9;
            case "r1": return 10;
            case "dpad_up": return 11;
            case "dpad_down": return 12;
            case "dpad_left": return 13;
            case "dpad_right": return 14;
            default: return -1;
        }
    }

    private static String labelForKind(String kind) {
        if (kind.equals("□ CUADRADO")) return "□";
        if (kind.equals("△ TRIÁNGULO")) return "△";
        if (kind.equals("○ CÍRCULO")) return "○";
        if (kind.equals("× EQUIS")) return "×";
        if (kind.equals("SELECT / SHARE")) return "SEL";
        if (kind.equals("BOTÓN PS")) return "PS";
        return kind;
    }

    private void place(Control c, float x, float y, float r) {
        c.x = x;
        c.y = y;
        c.r = r * sizeScale;
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldW, int oldH) {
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
        loadLayout(w, h);
        String savedProfile = settings.getString("controller_profile_json", "");
        if (!savedProfile.isEmpty() && !profileApplied) applyProfileJson(savedProfile, false);
    }

    private String layoutKey(Control c) {
        return c.button >= 0 || c.button == TOGGLE
                ? "layout_b" + c.button : "layout_a" + c.axis;
    }

    private void loadLayout(int width, int height) {
        if (width <= 0 || height <= 0) return;
        for (Control c : controls) {
            String key = layoutKey(c);
            if (settings.contains(key + "_x")) {
                c.x = settings.getFloat(key + "_x", c.x / width) * width;
                c.y = settings.getFloat(key + "_y", c.y / height) * height;
                c.r = Math.max(height * 0.025f,
                        Math.min(height * 0.24f, settings.getFloat(key + "_r", c.r / height) * height));
                c.shape = Math.max(0, Math.min(3, settings.getInt(key + "_shape", 0)));
            }
        }
    }

    private void saveLayout() {
        if (getWidth() <= 0 || getHeight() <= 0) return;
        android.content.SharedPreferences.Editor edit = settings.edit();
        for (Control c : controls) {
            String key = layoutKey(c);
            edit.putFloat(key + "_x", c.x / getWidth());
            edit.putFloat(key + "_y", c.y / getHeight());
            edit.putFloat(key + "_r", c.r / getHeight());
            edit.putInt(key + "_shape", c.shape);
        }
        edit.apply();
    }

    void beginEditor() {
        editorMode = true;
        hidden = false;
        selected = null;
        editorPointer = -1;
        releaseControls();
        invalidate();
    }

    void endEditor() {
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
        if (!editorMode || selected == null) return null;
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
        settings.edit().putBoolean("touch_visible", controlsEnabled).apply();
        invalidate();
    }

    boolean areControlsEnabled() { return controlsEnabled; }

    void resetLayout() {
        android.content.SharedPreferences.Editor edit = settings.edit();
        for (String key : settings.getAll().keySet()) {
            if (key.startsWith("layout_")) edit.remove(key);
        }
        edit.apply();
        selected = null;
        onSizeChanged(getWidth(), getHeight(), getWidth(), getHeight());
        invalidate();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        if (editorMode) {
            drawControls(canvas, true);
            return;
        }
        if (!running || !controlsEnabled || settingsOpen || GameActivity.nativeSettingsOpen()) {
            return;
        }
        drawControls(canvas, false);
    }

    private void drawControls(Canvas canvas, boolean editing) {
        for (Control c : controls) {
            if (!editing && hidden && c != toggle) {
                continue;
            }
            int alpha = Math.round(opacity * 255.0f / 100.0f);
            paint.setColor(c.down ? (alpha << 24) | 0x00FFFFFF
                    : (Math.round(alpha * 0.34f) << 24) | 0x00FFFFFF);
            paint.setStyle(Paint.Style.FILL);
            drawControlShape(canvas, c);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(editing && c == selected ? 5 : 3);
            paint.setColor(editing && c == selected ? 0xFFFFCF50 : (alpha << 24) | 0x00FFFFFF);
            drawControlShape(canvas, c);
            paint.setStyle(Paint.Style.FILL);
            if (c.stick) {
                canvas.drawCircle(c.x + c.kx * c.r * 0.6f, c.y + c.ky * c.r * 0.6f, c.r * 0.4f, paint);
            } else {
                paint.setTextAlign(Paint.Align.CENTER);
                paint.setTextSize(c.r * (c.label.length() > 3 ? 0.6f : 0.85f));
                canvas.drawText(c.label, c.x, c.y - (paint.ascent() + paint.descent()) / 2, paint);
            }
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

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (editorMode) {
            int action = e.getActionMasked(), index = e.getActionIndex();
            if (action == MotionEvent.ACTION_DOWN) {
                float x = e.getX(index), y = e.getY(index);
                selected = null;
                for (Control c : controls) {
                    if (inside(c, x, y, 1.5f)) {
                        selected = c;
                        break;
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
        if (!running || !controlsEnabled || GameActivity.nativeSettingsOpen()) {
            return false; // Settings owns the touch; let SDL/ImGui receive it.
        }
        int action = e.getActionMasked(), index = e.getActionIndex();
        boolean lifted = action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP;
        boolean cancel = action == MotionEvent.ACTION_CANCEL;
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            float x = e.getX(index), y = e.getY(index);
            if (inside(toggle, x, y, 1.5f)) {
                hidden = !hidden;
            } else if (!hidden) {
                for (Control c : controls) {
                    if (c.stick && c.pointer < 0 && inside(c, x, y, 1.25f)) {
                        c.pointer = e.getPointerId(index);
                        break;
                    }
                }
            }
        }
        for (Control c : controls) {
            if (c == toggle) {
                continue;
            }
            if (c.stick) {
                float kx = 0, ky = 0;
                int at = c.pointer < 0 ? -1 : e.findPointerIndex(c.pointer);
                if (at < 0 || cancel || hidden || (lifted && at == index)) {
                    c.pointer = -1;
                } else {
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
                if ((lifted && i == index) || (leftStick != null && id == leftStick.pointer) || (rightStick != null && id == rightStick.pointer)) {
                    continue;
                }
                pressed |= inside(c, e.getX(i), e.getY(i), 1.2f);
            }
            if (pressed != c.down) {
                c.down = pressed;
                if (c.button >= 0) {
                    GameActivity.nativeButton(c.button, pressed);
                } else {
                    GameActivity.nativeAxis(c.axis, pressed ? 32767 : -32768);
                }
            }
        }
        invalidate();
        return true;
    }
}
