package com.dragonlr.bt3;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.view.MotionEvent;
import android.view.View;

import java.util.ArrayList;
import java.util.List;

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
    private boolean running, hidden, controlsEnabled = true, settingsOpen, editorMode;
    private float sizeScale = 1.0f;
    private int opacity = 48;
    private Control selected;
    private int editorPointer = -1;
    private float editorOffsetX, editorOffsetY;
    private android.content.SharedPreferences settings;
    private int themeFill = 0xB8173B2D, themeBorder = 0xFF4FE39A;
    private int themePressed = 0xFF2A8C61, themeText = 0xFFE8FFF3;
    private float themeOpacity = 0.72f;
    private float themeBorderWidth = 3.0f;
    private int themeShape = 0;
    private org.json.JSONObject visualThemeConfig;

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
        loadVisualTheme(context);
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

    /** Loads a Godot-exported theme from shared app-private storage, then falls back to the packaged default. */
    private void loadVisualTheme(Context context) {
        try {
            java.io.File sharedTheme = new java.io.File(context.getFilesDir(), "controller_theme.json");
            try (java.io.InputStream input = sharedTheme.isFile()
                    ? new java.io.FileInputStream(sharedTheme)
                    : context.getAssets().open("controller_theme.json")) {
                java.io.ByteArrayOutputStream output = new java.io.ByteArrayOutputStream();
                byte[] buffer = new byte[2048];
                int count;
                while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
                org.json.JSONObject root = new org.json.JSONObject(output.toString("UTF-8"));
                if (!"dragonlr-controller-theme".equals(root.optString("format"))) return;
                visualThemeConfig = root;
                org.json.JSONObject theme = root.optJSONObject("theme");
                if (theme == null) return;
                themeFill = android.graphics.Color.parseColor(theme.optString("fill", "#173B2D"));
                themeBorder = android.graphics.Color.parseColor(theme.optString("border", "#4FE39A"));
                themePressed = android.graphics.Color.parseColor(theme.optString("pressed", "#2A8C61"));
                themeText = android.graphics.Color.parseColor(theme.optString("text", "#E8FFF3"));
                themeOpacity = Math.max(0.15f, Math.min(1.0f, (float)theme.optDouble("opacity", 0.72)));
                themeBorderWidth = Math.max(1.0f, Math.min(8.0f, (float)theme.optDouble("border_width", 3.0)));
                String shape = theme.optString("shape", "circle");
                themeShape = "square".equals(shape) ? 1 : "rounded".equals(shape) ? 4 : 0;
            }
        } catch (Exception ignored) {
            // Keep the built-in DragonLR theme if the private export is absent or invalid.
        }
    }

    /** Applies visual placement/size data only. SDL button and axis identifiers remain fixed in code. */
    private void loadExportedLayout(int width, int height) {
        if (visualThemeConfig == null || width <= 0 || height <= 0) return;
        org.json.JSONArray layout = visualThemeConfig.optJSONArray("layout");
        if (layout == null) return;
        for (int i = 0; i < layout.length(); i++) {
            org.json.JSONObject item = layout.optJSONObject(i);
            if (item == null) continue;
            int button = item.optInt("button", -1);
            int axis = item.optInt("axis", -1);
            boolean stick = item.optBoolean("stick", false);
            for (Control control : controls) {
                if (control.button != button || control.axis != axis || control.stick != stick) continue;
                String key = layoutKey(control);
                // In-game manual adjustments take precedence over the exported editor defaults.
                if (settings.contains(key + "_x")) break;
                control.x = (float)Math.max(0.0, Math.min(1.0, item.optDouble("x", 0.5))) * width;
                control.y = (float)Math.max(0.0, Math.min(1.0, item.optDouble("y", 0.5))) * height;
                float radius = (float)item.optDouble("r", 0.07);
                control.r = Math.max(height * 0.025f, Math.min(height * 0.24f, radius * height));
                break;
            }
        }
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
    }

    private String layoutKey(Control c) {
        return c.button >= 0 || c.button == TOGGLE
                ? "layout_b" + c.button : "layout_a" + c.axis;
    }

    private void loadLayout(int width, int height) {
        if (width <= 0 || height <= 0) return;
        loadExportedLayout(width, height);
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
            int alpha = Math.round(opacity * themeOpacity * 2.55f);
            paint.setColor(c.down ? themePressed : themeFill);
            paint.setAlpha(c.down ? Math.min(255, alpha + 36) : Math.round(alpha * 0.72f));
            paint.setStyle(Paint.Style.FILL);
            drawControlShape(canvas, c);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(editing && c == selected ? themeBorderWidth + 2 : themeBorderWidth);
            paint.setColor(editing && c == selected ? 0xFFFFCF50 : themeBorder);
            paint.setAlpha(editing && c == selected ? 255 : alpha);
            drawControlShape(canvas, c);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(themeText);
            paint.setAlpha(255);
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
        int shape = c.shape == 0 ? themeShape : c.shape;
        switch (shape) {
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
            case 4: // rounded rectangle
                canvas.drawRoundRect(c.x - r, c.y - r * 0.78f, c.x + r, c.y + r * 0.78f,
                        r * 0.30f, r * 0.30f, paint);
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
