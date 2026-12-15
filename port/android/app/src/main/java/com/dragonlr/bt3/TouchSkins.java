package com.dragonlr.bt3;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;

/** Drawing of the "PS2" and "Aura Ki" touch styles; the classic one is drawn by TouchControls. */
final class TouchSkins {
    private static final int WHITE = 0xFFFFFF, GOLD = 0xFFCF50, CYAN = 0x45D9FF, AMBER = 0xFF9A2E;
    private static final int GREEN = 0x4FE0B0, RED = 0xFF6B6B, BLUE = 0x7FA8FF, PINK = 0xF28AD2;

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private Canvas canvas;
    private int alpha;

    void draw(Canvas target, int style, TouchControls.Control c, int opacityAlpha, boolean selected) {
        canvas = target;
        alpha = opacityAlpha;
        if (style == TouchControls.STYLE_PS2) {
            ps2(c);
        } else {
            aura(c);
        }
        if (selected) {
            stroke(GOLD, 1f, 4);
            paint.setColor(0xFF000000 | GOLD);
            canvas.drawCircle(c.x, c.y, c.r * 1.25f, paint);
        }
    }

    // ------------------------------------------------------------------ PS2: dark matte plastic, coloured symbols

    private void ps2(TouchControls.Control c) {
        float x = c.x, y = c.y, r = c.r;
        if (c.stick) {
            fill(0x101217, 0.75f);
            canvas.drawCircle(x, y, r, paint);
            stroke(0x8A909C, 0.8f, r * 0.035f);
            canvas.drawCircle(x, y, r, paint);
            float kx = x + c.kx * r * 0.45f, ky = y + c.ky * r * 0.45f;
            fill(0x2B2E36, 1f);
            canvas.drawCircle(kx, ky, r * 0.66f, paint);
            fill(c.down ? 0x454A56 : 0x191B21, 1f); // the hollow of the cap
            canvas.drawCircle(kx, ky, r * 0.43f, paint);
            stroke(0xAAB0BC, 0.9f, r * 0.030f);
            canvas.drawCircle(kx, ky, r * 0.66f, paint);
            stroke(0x8A909C, 0.7f, r * 0.040f);
            for (int i = 0; i < 24; i++) { // the grip around the cap
                double a = i * Math.PI / 12;
                float cos = (float) Math.cos(a), sin = (float) Math.sin(a);
                canvas.drawLine(kx + cos * r * 0.51f, ky + sin * r * 0.51f,
                        kx + cos * r * 0.60f, ky + sin * r * 0.60f, paint);
            }
        } else if (c.button >= 11 && c.button <= 14) {
            direction(c);
        } else if (c.button >= 0 && c.button <= 3) {
            fill(c.down ? 0x555B69 : 0x17191F, c.down ? 1f : 0.85f);
            canvas.drawCircle(x, y, r, paint);
            stroke(0x8A909C, 0.8f, r * 0.07f);
            canvas.drawCircle(x, y, r * 0.96f, paint);
            symbol(c.button, x, y, r * 0.47f, r * 0.13f);
        } else if (isShoulder(c)) {
            boolean outer = c.label.endsWith("2");
            float top = outer ? 1.15f : 1.35f, bottom = outer ? 1.35f : 1.15f;
            path.reset(); // two stacked keys, each a slight trapezoid
            path.moveTo(x - r * top, y - r * 0.75f);
            path.lineTo(x + r * top, y - r * 0.75f);
            path.lineTo(x + r * bottom, y + r * 0.75f);
            path.lineTo(x - r * bottom, y + r * 0.75f);
            path.close();
            fill(c.down ? 0x555B69 : 0x17191F, c.down ? 1f : 0.85f);
            canvas.drawPath(path, paint);
            stroke(0x8A909C, 0.8f, r * 0.07f);
            canvas.drawPath(path, paint);
            text(c.label, x, y, r * 0.85f, WHITE);
        } else if (c.button == 4) { // SELECT: a small bar
            path.reset();
            path.addRect(x - r * 0.95f, y - r * 0.42f, x + r * 0.95f, y + r * 0.42f, Path.Direction.CW);
            key(c);
            text("SELECT", x, y - r * 1.0f, r * 0.55f, WHITE);
        } else if (c.button == 6) { // START: a small arrowhead
            path.reset();
            path.moveTo(x - r * 0.75f, y - r * 0.62f);
            path.lineTo(x + r * 0.95f, y);
            path.lineTo(x - r * 0.75f, y + r * 0.62f);
            path.close();
            key(c);
            text("START", x, y - r * 1.0f, r * 0.55f, WHITE);
        } else if (c.button == TouchControls.TOGGLE) { // the mode button, with its red light
            fill(0x17191F, 0.9f);
            canvas.drawCircle(x, y, r * 0.75f, paint);
            stroke(0x8A909C, 0.8f, r * 0.10f);
            canvas.drawCircle(x, y, r * 0.75f, paint);
            fill(0xFF3B30, 1f);
            canvas.drawCircle(x, y, r * 0.24f, paint);
        } else { // L3, R3
            round(c, 0x17191F, 0x8A909C, WHITE);
        }
    }

    /** One arm of the directional cross: a key that points at the middle. */
    private void direction(TouchControls.Control c) {
        float ox = c.button == 13 ? -1 : c.button == 14 ? 1 : 0; // outwards from the middle
        float oy = c.button == 11 ? -1 : c.button == 12 ? 1 : 0;
        float px = -oy, py = ox, r = c.r;
        path.reset();
        path.moveTo(c.x + ox * r + px * r * 0.68f, c.y + oy * r + py * r * 0.68f);
        path.lineTo(c.x + ox * r - px * r * 0.68f, c.y + oy * r - py * r * 0.68f);
        path.lineTo(c.x - ox * r * 0.10f - px * r * 0.68f, c.y - oy * r * 0.10f - py * r * 0.68f);
        path.lineTo(c.x - ox * r * 0.75f, c.y - oy * r * 0.75f);
        path.lineTo(c.x - ox * r * 0.10f + px * r * 0.68f, c.y - oy * r * 0.10f + py * r * 0.68f);
        path.close();
        key(c);
        fill(WHITE, c.down ? 1f : 0.8f);
        path.reset();
        path.moveTo(c.x + ox * r * 0.72f, c.y + oy * r * 0.72f);
        path.lineTo(c.x + ox * r * 0.38f + px * r * 0.24f, c.y + oy * r * 0.38f + py * r * 0.24f);
        path.lineTo(c.x + ox * r * 0.38f - px * r * 0.24f, c.y + oy * r * 0.38f - py * r * 0.24f);
        path.close();
        canvas.drawPath(path, paint);
    }

    private void key(TouchControls.Control c) {
        fill(c.down ? 0x555B69 : 0x17191F, c.down ? 1f : 0.85f);
        canvas.drawPath(path, paint);
        stroke(0x8A909C, 0.8f, c.r * 0.07f);
        canvas.drawPath(path, paint);
    }

    // ------------------------------------------------------------------ Aura Ki: dark glass hexagons and energy

    private void aura(TouchControls.Control c) {
        float x = c.x, y = c.y, r = c.r;
        boolean leftHalf = c.button >= 11 || c.label.startsWith("L") || (c.stick && c.axis == 0);
        int energy = c.button == 0 ? BLUE : c.button == 1 ? RED : c.button == 2 ? AMBER : c.button == 3 ? GREEN
                : leftHalf ? CYAN : c.button == 4 || c.button == 6 || c.button == TouchControls.TOGGLE ? GOLD : AMBER;
        if (c.stick) {
            fill(0x07121C, 0.45f);
            canvas.drawCircle(x, y, r, paint);
            stroke(energy, 0.9f, r * 0.025f);
            canvas.drawCircle(x, y, r, paint);
            stroke(energy, 0.35f, r * 0.020f);
            canvas.drawCircle(x, y, r * 0.66f, paint);
            fill(energy, 0.9f);
            for (int i = 0; i < 4; i++) { // the four directions
                float ox = i == 0 ? -1 : i == 1 ? 1 : 0, oy = i == 2 ? -1 : i == 3 ? 1 : 0;
                path.reset();
                path.moveTo(x + ox * r * 0.93f, y + oy * r * 0.93f);
                path.lineTo(x + ox * r * 0.78f - oy * r * 0.09f, y + oy * r * 0.78f + ox * r * 0.09f);
                path.lineTo(x + ox * r * 0.78f + oy * r * 0.09f, y + oy * r * 0.78f - ox * r * 0.09f);
                path.close();
                canvas.drawPath(path, paint);
            }
            float kx = x + c.kx * r * 0.6f, ky = y + c.ky * r * 0.6f;
            fill(energy, c.down ? 0.45f : 0.20f);
            canvas.drawCircle(kx, ky, r * 0.50f, paint);
            fill(energy, c.down ? 1f : 0.75f);
            canvas.drawCircle(kx, ky, r * 0.34f, paint);
            fill(WHITE, 0.9f);
            canvas.drawCircle(kx, ky, r * 0.12f, paint);
            return;
        }
        boolean wide = isShoulder(c);
        if (c.down) { // the flare of a pressed button
            fill(energy, 0.30f);
            hexagon(x, y, r * 1.28f, wide);
            canvas.drawPath(path, paint);
        }
        hexagon(x, y, r, wide);
        fill(c.down ? energy : 0x07121C, c.down ? 0.85f : 0.65f);
        canvas.drawPath(path, paint);
        stroke(energy, 1f, Math.max(2f, r * 0.07f));
        canvas.drawPath(path, paint);
        if (c.button >= 0 && c.button <= 3) {
            if (c.button == 2) { // the main button
                stroke(energy, 0.5f, r * 0.03f);
                hexagon(x, y, r * 0.80f, false);
                canvas.drawPath(path, paint);
            }
            symbol(c.button, x, y, r * 0.42f, r * 0.11f);
        } else if (c.button >= 11 && c.button <= 14) {
            float ox = c.button == 13 ? -1 : c.button == 14 ? 1 : 0, oy = c.button == 11 ? -1 : c.button == 12 ? 1 : 0;
            path.reset();
            path.moveTo(x + ox * r * 0.45f, y + oy * r * 0.45f);
            path.lineTo(x - ox * r * 0.20f - oy * r * 0.42f, y - oy * r * 0.20f + ox * r * 0.42f);
            path.lineTo(x - ox * r * 0.20f + oy * r * 0.42f, y - oy * r * 0.20f - ox * r * 0.42f);
            path.close();
            fill(WHITE, 1f);
            canvas.drawPath(path, paint);
        } else {
            String label = c.button == 4 ? "SEL" : c.button == 6 ? "START" : c.label;
            text(label, x, y, r * (label.length() > 3 ? 0.52f : 0.80f), WHITE);
        }
    }

    private void hexagon(float x, float y, float r, boolean wide) {
        path.reset();
        float w = wide ? r * 1.40f : r, h = wide ? r * 0.82f : r * 0.90f;
        float shoulder = wide ? w - h * 0.55f : w * 0.52f;
        path.moveTo(x - w, y);
        path.lineTo(x - shoulder, y - h);
        path.lineTo(x + shoulder, y - h);
        path.lineTo(x + w, y);
        path.lineTo(x + shoulder, y + h);
        path.lineTo(x - shoulder, y + h);
        path.close();
    }

    // ------------------------------------------------------------------ shared

    private static boolean isShoulder(TouchControls.Control c) {
        return c.button == 9 || c.button == 10 || (!c.stick && c.button == -1);
    }

    /** Cross, circle, square, triangle (SDL buttons 0..3), drawn as lines so every font looks the same. */
    private void symbol(int button, float x, float y, float s, float width) {
        stroke(button == 0 ? BLUE : button == 1 ? RED : button == 2 ? PINK : GREEN, 1f, width);
        if (button == 0) {
            canvas.drawLine(x - s * 0.85f, y - s * 0.85f, x + s * 0.85f, y + s * 0.85f, paint);
            canvas.drawLine(x + s * 0.85f, y - s * 0.85f, x - s * 0.85f, y + s * 0.85f, paint);
        } else if (button == 1) {
            canvas.drawCircle(x, y, s, paint);
        } else {
            path.reset();
            if (button == 2) {
                path.addRect(x - s * 0.9f, y - s * 0.9f, x + s * 0.9f, y + s * 0.9f, Path.Direction.CW);
            } else {
                path.moveTo(x, y - s * 1.1f);
                path.lineTo(x + s * 1.05f, y + s * 0.72f);
                path.lineTo(x - s * 1.05f, y + s * 0.72f);
                path.close();
            }
            canvas.drawPath(path, paint);
        }
    }

    private void round(TouchControls.Control c, int body, int rim, int ink) {
        fill(c.down ? 0x555B69 : body, c.down ? 1f : 0.85f);
        canvas.drawCircle(c.x, c.y, c.r, paint);
        stroke(rim, 0.8f, c.r * 0.08f);
        canvas.drawCircle(c.x, c.y, c.r, paint);
        text(c.label, c.x, c.y, c.r * 0.80f, ink);
    }

    /** Colours are RGB; strength scales the user's opacity (a pressed control may go past it a little). */
    private void color(int rgb, float strength) {
        int a = Math.min(255, Math.round(alpha * strength * 1.25f));
        paint.setColor((a << 24) | rgb);
    }

    private void fill(int rgb, float strength) {
        paint.setStyle(Paint.Style.FILL);
        color(rgb, strength);
    }

    private void stroke(int rgb, float strength, float width) {
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(width);
        color(rgb, strength);
    }

    private void text(String value, float x, float y, float size, int rgb) {
        fill(rgb, 1f);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(size);
        canvas.drawText(value, x, y - (paint.ascent() + paint.descent()) / 2, paint);
    }
}
