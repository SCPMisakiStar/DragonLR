package com.dragonlr.bt3;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import java.io.IOException;
import java.io.InputStream;
import java.util.HashMap;
import java.util.Map;

/** Drawing of the "PS2" and "Aura Ki" touch styles; the classic one is drawn by TouchControls. */
final class TouchSkins {
    /** Degrees covered by each of the arcs around the Aura Ki attack button. */
    static final float ARC = 39;
    private static final int WHITE = 0xFFFFFF, GOLD = 0xFFCF50, CYAN = 0x45D9FF, AMBER = 0xFF9A2E;
    private static final int GREEN = 0x4FE0B0, RED = 0xFF6B6B, BLUE = 0x7FA8FF, PINK = 0xF28AD2;

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final RectF bitmapDestination = new RectF();
    private final Map<String, Bitmap> assets = new HashMap<>();
    TouchSkins(Context context) {
        String[] names={"cross","circle","square","triangle","l1","l2","l3","r1","r2","r3","joystick_base","joystick_knob","dpad_up","dpad_down","dpad_left","dpad_right","select","start"};
        for (String name : names) {
            Bitmap bitmap = loadAsset(context, name);
            if (bitmap != null) assets.put(name, bitmap);
        }
    }

    /**
     * Decode oversized source PNGs at a sensible HUD resolution instead of retaining
     * full-resolution textures that are only drawn as small on-screen controls.
     */
    private static Bitmap loadAsset(Context context, String name) {
        String basePath = "touch_controls/dualshock_custom/" + name;
        String path = basePath + ".webp";
        BitmapFactory.Options bounds = new BitmapFactory.Options();
        bounds.inJustDecodeBounds = true;
        try (InputStream in = context.getAssets().open(path)) {
            BitmapFactory.decodeStream(in, null, bounds);
        } catch (IOException webpMissing) {
            path = basePath + ".png";
            try (InputStream in = context.getAssets().open(path)) {
                BitmapFactory.decodeStream(in, null, bounds);
            } catch (IOException pngMissing) {
                return null;
            }
        }
        int sample = 1;
        int largest = Math.max(bounds.outWidth, bounds.outHeight);
        while (largest / sample > 512) sample *= 2;
        BitmapFactory.Options options = new BitmapFactory.Options();
        options.inSampleSize = sample;
        options.inPreferredConfig = Bitmap.Config.ARGB_8888;
        try (InputStream in = context.getAssets().open(path)) {
            return BitmapFactory.decodeStream(in, null, options);
        } catch (IOException ignored) {
            return null;
        }
    }
    private final Path path = new Path();
    private Canvas canvas;
    private int alpha;

    /** anchor: the attack button for the face buttons, the middle of the pad for the directions. */
    void draw(Canvas target, int style, TouchControls.Control c, int opacityAlpha, boolean selected,
              float anchorX, float anchorY) {
        canvas = target;
        alpha = opacityAlpha;
        if (style == TouchControls.STYLE_GOLD && gold(c)) {
            if(selected){stroke(0xFFCF50,1f,4);paint.setColor(0xFFFFCF50);canvas.drawCircle(c.x,c.y,c.r*1.18f,paint);}
            return;
        }
        if (style == TouchControls.STYLE_PS2) {
            ps2(c);
        } else {
            aura(c, anchorX, anchorY);
        }
        if (selected) {
            stroke(GOLD, 1f, 4);
            paint.setColor(0xFF000000 | GOLD);
            canvas.drawCircle(c.x, c.y, c.r * 1.25f, paint);
        }
    }

    /** Render the supplied Gold Shock PNGs while preserving existing logical touch targets. */
    private boolean gold(TouchControls.Control c) {
        if(c.stick){
            Bitmap base=assets.get("joystick_base"),knob=assets.get("joystick_knob");
            if(base==null||knob==null)return false;
            drawBitmap(base,c.x,c.y,c.r*2.58f,c.r*2.58f);
            float travel=c.r*0.52f;
            drawBitmap(knob,c.x+c.kx*travel+c.r*0.08f,c.y+c.ky*travel+c.r*0.05f,c.r*0.88f,c.r*0.88f);
            return true;
        }
        String name=null;
        if(c.button>=0&&c.button<=3) name=new String[]{"cross","circle","square","triangle"}[c.button];
        else if(c.button==4)name="select"; else if(c.button==6)name="start";
        else if(c.button==7)name="l3"; else if(c.button==8)name="r3";
        else if(c.button==9)name="l1"; else if(c.button==10)name="r1";
        else if(c.axis==4)name="l2"; else if(c.axis==5)name="r2";
        else if(c.button==11)name="dpad_up"; else if(c.button==12)name="dpad_down";
        else if(c.button==13)name="dpad_left"; else if(c.button==14)name="dpad_right";
        Bitmap bitmap=name==null?null:assets.get(name); if(bitmap==null)return false;
        // Enlarged Gold Shock artwork while leaving touch targets and saved layout coordinates unchanged.
        float width=c.r*2.65f,height=c.r*2.65f;
        if(name.equals("l1")||name.equals("l2")||name.equals("r1")||name.equals("r2")){
            width=c.r*3.10f;height=c.r*3.10f;
        }
        if(name.equals("select")||name.equals("start")||name.equals("l1")||name.equals("l2")||name.equals("r1")||name.equals("r2")){
            float ratio=bitmap.getWidth()/(float)Math.max(1,bitmap.getHeight());
            if(ratio>=1f)height=width/ratio;else width=height*ratio;
        }
        drawBitmap(bitmap,c.x,c.y,width,height); return true;
    }
    private void drawBitmap(Bitmap bitmap,float x,float y,float width,float height){
        paint.setAlpha(alpha);
        paint.setStyle(Paint.Style.FILL);
        bitmapDestination.set(x-width/2f,y-height/2f,x+width/2f,y+height/2f);
        canvas.drawBitmap(bitmap,null,bitmapDestination,paint);
        paint.setAlpha(255);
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

    // ------------------------------------------------------------------ Aura Ki: flat energy shapes and action icons

    private void aura(TouchControls.Control c, float ax, float ay) {
        float x = c.x, y = c.y, r = c.r;
        if (c.stick) {
            energyStick(c);
        } else if (c.button == 2) { // the attack button
            fill(c.down ? AMBER : 0x1A1206, c.down ? 0.85f : 0.60f);
            canvas.drawCircle(x, y, r, paint);
            stroke(AMBER, 1f, r * 0.055f);
            canvas.drawCircle(x, y, r, paint);
            stroke(AMBER, 0.45f, r * 0.025f);
            canvas.drawCircle(x, y, r * 0.86f, paint);
            burst(x, y - r * 0.10f, r * 0.46f);
            text("GOLPE", x, y + r * 0.50f, r * 0.20f, WHITE);
            symbol(2, x, y + r * 0.73f, r * 0.085f, r * 0.025f);
        } else if (c.button == 0 || c.button == 1 || c.button == 3) {
            int energy = c.button == 0 ? BLUE : c.button == 1 ? RED : GREEN;
            float dx = x - ax, dy = y - ay, orbit = (float) Math.hypot(dx, dy);
            if (orbit > r * 2.4f) {
                sector(ax, ay, orbit - r, orbit + r, (float) Math.toDegrees(Math.atan2(dy, dx)), ARC);
            } else { // pulled next to the attack button in the editor
                path.reset();
                circle(x, y, r);
            }
            panel(c, energy);
            icon(c.button, x, y - r * 0.16f, r * 0.44f);
            text(c.button == 0 ? "DASH" : c.button == 1 ? "GUARDIA" : "KI", x, y + r * 0.50f, r * 0.27f, WHITE);
        } else if (c.button >= 11 && c.button <= 14) { // one quarter of the round pad
            float outwards = c.button == 11 ? -90 : c.button == 12 ? 90 : c.button == 13 ? 180 : 0;
            float reach = (float) Math.hypot(x - ax, y - ay);
            sector(ax, ay, Math.max(r * 0.35f, reach - r * 0.85f), reach + r * 0.85f, outwards, 80);
            panel(c, CYAN);
            float ox = (float) Math.cos(Math.toRadians(outwards)), oy = (float) Math.sin(Math.toRadians(outwards));
            stroke(WHITE, 0.9f, r * 0.14f); // a chevron
            canvas.drawLine(x - oy * r * 0.30f, y + ox * r * 0.30f, x + ox * r * 0.28f, y + oy * r * 0.28f, paint);
            canvas.drawLine(x + oy * r * 0.30f, y - ox * r * 0.30f, x + ox * r * 0.28f, y + oy * r * 0.28f, paint);
        } else if (isShoulder(c)) { // a capsule tab with what it does
            boolean leftSide = c.label.startsWith("L");
            capsule(x, y, r * 1.70f, r);
            panel(c, leftSide ? CYAN : AMBER);
            String action = c.label.equals("L1") ? "FIJAR" : c.label.equals("L2") ? "CARGAR KI"
                    : c.label.equals("R1") ? "SUBIR" : "BAJAR";
            text(action, x, y - r * 0.20f, r * 0.50f, WHITE);
            text(c.label, x, y + r * 0.46f, r * 0.36f, leftSide ? CYAN : AMBER);
        } else if (c.button == 4 || c.button == 6) { // menu buttons: a small capsule with an icon
            capsule(x, y, r * 1.45f, r * 0.80f);
            panel(c, GOLD);
            fill(WHITE, 0.95f);
            path.reset();
            if (c.button == 6) { // pause
                rect(x - r * 0.34f, y - r * 0.38f, x - r * 0.10f, y + r * 0.38f);
                rect(x + r * 0.10f, y - r * 0.38f, x + r * 0.34f, y + r * 0.38f);
                canvas.drawPath(path, paint);
            } else { // zoom
                stroke(WHITE, 0.95f, r * 0.13f);
                canvas.drawCircle(x - r * 0.08f, y - r * 0.08f, r * 0.27f, paint);
                canvas.drawLine(x + r * 0.11f, y + r * 0.11f, x + r * 0.38f, y + r * 0.38f, paint);
            }
        } else { // the hide button, L3, R3
            path.reset();
            circle(x, y, r);
            panel(c, c.label.equals("L3") ? CYAN : c.label.equals("R3") ? AMBER : GOLD);
            if (c.button == TouchControls.TOGGLE) {
                fill(WHITE, 0.95f);
                for (int i = -1; i <= 1; i++) canvas.drawCircle(x + i * r * 0.42f, y, r * 0.13f, paint);
            } else {
                text(c.label, x, y, r * 0.80f, WHITE);
            }
        }
    }

    private void energyStick(TouchControls.Control c) {
        float x = c.x, y = c.y, r = c.r;
        int energy = c.axis == 0 ? CYAN : AMBER;
        fill(energy, c.down ? 0.16f : 0.08f); // no hard rim: a soft pool of energy
        canvas.drawCircle(x, y, r, paint);
        fill(energy, c.down ? 0.18f : 0.10f);
        canvas.drawCircle(x, y, r * 0.70f, paint);
        stroke(energy, c.down ? 0.90f : 0.45f, r * 0.030f);
        for (int i = 0; i < 4; i++) {
            arcLine(x, y, r, i * 90 + 20, 50);
        }
        float kx = x + c.kx * r * 0.6f, ky = y + c.ky * r * 0.6f;
        if (c.down && (c.kx != 0 || c.ky != 0)) { // where it is being pushed
            stroke(WHITE, 0.9f, r * 0.055f);
            arcLine(x, y, r * 1.06f, (float) Math.toDegrees(Math.atan2(c.ky, c.kx)) - 22, 44);
        }
        fill(energy, 0.35f);
        canvas.drawCircle(kx, ky, r * 0.46f, paint);
        fill(energy, c.down ? 1f : 0.70f);
        canvas.drawCircle(kx, ky, r * 0.33f, paint);
        fill(WHITE, c.down ? 0.95f : 0.60f);
        canvas.drawCircle(kx, ky, r * 0.14f, paint);
    }

    /** Fills and rims the current path; a pressed one lights up in its colour. */
    private void panel(TouchControls.Control c, int energy) {
        fill(c.down ? energy : 0x0A1420, c.down ? 0.85f : 0.55f);
        canvas.drawPath(path, paint);
        stroke(energy, c.down ? 1f : 0.80f, Math.max(2f, c.r * 0.06f));
        canvas.drawPath(path, paint);
    }

    private void icon(int button, float x, float y, float s) {
        stroke(WHITE, 0.95f, s * 0.17f);
        if (button == 0) { // dash: two chevrons
            for (float o = -0.35f; o <= 0.4f; o += 0.7f) {
                canvas.drawLine(x + (o - 0.25f) * s, y - s * 0.55f, x + (o + 0.30f) * s, y, paint);
                canvas.drawLine(x + (o + 0.30f) * s, y, x + (o - 0.25f) * s, y + s * 0.55f, paint);
            }
        } else if (button == 1) { // guard: a shield
            path.reset();
            path.moveTo(x, y - s * 0.75f);
            path.lineTo(x + s * 0.62f, y - s * 0.45f);
            path.lineTo(x + s * 0.50f, y + s * 0.25f);
            path.lineTo(x, y + s * 0.75f);
            path.lineTo(x - s * 0.50f, y + s * 0.25f);
            path.lineTo(x - s * 0.62f, y - s * 0.45f);
            path.close();
            canvas.drawPath(path, paint);
        } else { // ki: a ball in flight
            canvas.drawLine(x - s * 0.90f, y, x - s * 0.30f, y, paint);
            canvas.drawLine(x - s * 0.70f, y - s * 0.40f, x - s * 0.15f, y - s * 0.40f, paint);
            canvas.drawLine(x - s * 0.70f, y + s * 0.40f, x - s * 0.15f, y + s * 0.40f, paint);
            fill(WHITE, 0.95f);
            canvas.drawCircle(x + s * 0.35f, y, s * 0.42f, paint);
        }
        symbol(button, x + s * 1.35f, y, s * 0.22f, s * 0.09f); // the console button it is
    }

    /** An impact star for the attack button. */
    private void burst(float x, float y, float s) {
        path.reset();
        for (int i = 0; i < 16; i++) {
            double a = i * Math.PI / 8 - Math.PI / 2;
            float d = i % 2 == 0 ? (i % 4 == 0 ? s : s * 0.80f) : s * 0.40f;
            float px = x + (float) Math.cos(a) * d, py = y + (float) Math.sin(a) * d;
            if (i == 0) path.moveTo(px, py); else path.lineTo(px, py);
        }
        path.close();
        fill(WHITE, 0.95f);
        canvas.drawPath(path, paint);
    }

    /** A piece of a ring around (cx, cy), centred on the given angle (degrees, 0 = right, 90 = down). */
    private void sector(float cx, float cy, float inner, float outer, float middle, float sweep) {
        path.reset();
        int steps = 14;
        for (int i = 0; i <= steps; i++) {
            double a = Math.toRadians(middle - sweep / 2 + sweep * i / steps);
            float px = cx + (float) Math.cos(a) * outer, py = cy + (float) Math.sin(a) * outer;
            if (i == 0) path.moveTo(px, py); else path.lineTo(px, py);
        }
        for (int i = steps; i >= 0; i--) {
            double a = Math.toRadians(middle - sweep / 2 + sweep * i / steps);
            path.lineTo(cx + (float) Math.cos(a) * inner, cy + (float) Math.sin(a) * inner);
        }
        path.close();
    }

    /** Strokes a piece of a circle as one line. */
    private void arcLine(float cx, float cy, float radius, float from, float sweep) {
        path.reset();
        for (int i = 0; i <= 12; i++) {
            double a = Math.toRadians(from + sweep * i / 12);
            float px = cx + (float) Math.cos(a) * radius, py = cy + (float) Math.sin(a) * radius;
            if (i == 0) path.moveTo(px, py); else path.lineTo(px, py);
        }
        canvas.drawPath(path, paint);
    }

    private void capsule(float x, float y, float halfWidth, float halfHeight) {
        path.reset();
        float flat = halfWidth - halfHeight;
        for (int end = 0; end < 2; end++) { // the right cap, then the left one
            for (int i = 0; i <= 10; i++) {
                double a = -Math.PI / 2 + Math.PI * (end + i / 10.0);
                float px = x + (end == 0 ? flat : -flat) + (float) Math.cos(a) * halfHeight;
                float py = y + (float) Math.sin(a) * halfHeight;
                if (end == 0 && i == 0) path.moveTo(px, py); else path.lineTo(px, py);
            }
        }
        path.close();
    }

    private void circle(float x, float y, float r) {
        for (int i = 0; i < 32; i++) {
            double a = Math.PI * 2 * i / 32;
            float px = x + (float) Math.cos(a) * r, py = y + (float) Math.sin(a) * r;
            if (i == 0) path.moveTo(px, py); else path.lineTo(px, py);
        }
        path.close();
    }

    private void rect(float l, float t, float r, float b) {
        path.addRect(l, t, r, b, Path.Direction.CW);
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
