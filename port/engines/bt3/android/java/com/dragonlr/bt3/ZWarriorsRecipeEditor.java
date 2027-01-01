package com.dragonlr.bt3;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.util.AtomicFile;
import android.view.Gravity;
import android.view.View;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.Map;

/** Small recipe authoring screen. It does not generate or enable a playable fighter. */
final class ZWarriorsRecipeEditor {
    private static final String[] CORE_KEYS = {
            "body", "moves", "effects", "voice", "stance", "style"
    };
    private static final String[] SLOT_KEYS = {
            "hair", "head", "face", "chest", "waist", "upperarms",
            "forearms", "hands", "hips", "shins", "feet", "accessories"
    };
    private static final String[] EXTRA_KEYS = {"extra1", "extra2", "extra3", "extra4"};

    private ZWarriorsRecipeEditor() { }

    static void show(Activity activity, LinearLayout content, File directory, Runnable onBack) {
        showList(activity, content, directory, onBack);
    }

    private static void showList(Activity activity, LinearLayout content,
                                 File directory, Runnable onBack) {
        content.removeAllViews();
        addTitle(activity, content, "Z WARRIORS · RECETAS");
        addNote(activity, content, "Crea y guarda recetas warrior.txt para preparar personajes personalizados. Esta herramienta todavía no genera modelos ni habilita luchadores en combate.");
        addAction(activity, content, "VOLVER A PERSONAJES", onBack);
        addAction(activity, content, "NUEVA RECETA", () ->
                showForm(activity, content, directory, null, onBack));

        if (!directory.exists() && !directory.mkdirs()) {
            addNote(activity, content, "No se pudo crear la carpeta de recetas.");
            return;
        }
        File[] files = directory.listFiles((dir, name) ->
                name.toLowerCase(java.util.Locale.ROOT).endsWith(".txt") &&
                new File(dir, name).isFile());
        if (files == null || files.length == 0) {
            addNote(activity, content, "Todavía no hay recetas guardadas.");
            return;
        }
        Arrays.sort(files, (a, b) -> a.getName().compareToIgnoreCase(b.getName()));
        addNote(activity, content, "RECETAS GUARDADAS");
        for (File file : files) {
            LinkedHashMap<String, String> values = read(file);
            String label = values.get("name");
            if (label == null || label.trim().isEmpty()) label = file.getName();
            final File selected = file;
            addAction(activity, content, "EDITAR · " + label, () ->
                    showForm(activity, content, directory, selected, onBack));
        }
    }

    private static void showForm(Activity activity, LinearLayout content, File directory,
                                 File existing, Runnable onBack) {
        content.removeAllViews();
        LinkedHashMap<String, String> values = existing == null
                ? new LinkedHashMap<>() : read(existing);
        addTitle(activity, content, existing == null ? "NUEVA RECETA" : "EDITAR RECETA");
        addAction(activity, content, "VOLVER A RECETAS", () ->
                showList(activity, content, directory, onBack));

        LinkedHashMap<String, EditText> fields = new LinkedHashMap<>();
        fields.put("name", addField(activity, content, "NOMBRE", "Mi personaje", values.get("name")));
        addNote(activity, content, "DATOS PRINCIPALES");
        fields.put("body", addField(activity, content, "BODY · PERSONAJE BASE", "Goku, costume 2", values.get("body")));
        fields.put("moves", addField(activity, content, "MOVES · BANCO DE MOVIMIENTOS", "Vacío = usar body", values.get("moves")));
        fields.put("effects", addField(activity, content, "EFFECTS", "Vacío = usar moves", values.get("effects")));
        fields.put("voice", addField(activity, content, "VOICE", "Vacío = usar moves", values.get("voice")));
        fields.put("stance", addField(activity, content, "STANCE", "Vacío = usar body", values.get("stance")));
        fields.put("style", addField(activity, content, "STYLE · IDENTIDAD OPCIONAL", "Opcional", values.get("style")));

        addNote(activity, content, "PIEZAS DEL PERSONAJE");
        addNote(activity, content, "Usa nombre de personaje y, opcionalmente, costume 1–4. Escribe none para dejar una pieza deliberadamente vacía. Si una pieza se deja en blanco, no se añade un donante.");
        for (String key : SLOT_KEYS) {
            fields.put(key, addField(activity, content, key.toUpperCase(java.util.Locale.ROOT),
                    "Ej.: Vegeta, costume 2 · none · vacío", values.get(key)));
        }

        addNote(activity, content, "CAPAS ADICIONALES");
        addNote(activity, content, "Formato: slot:personaje. Ej.: hair:Goku, costume 2 · accessories:Vegeta · tail:Raditz.");
        for (String key : EXTRA_KEYS) {
            fields.put(key, addField(activity, content, key.toUpperCase(java.util.Locale.ROOT),
                    "Ej.: hair:Goku, costume 2", values.get(key)));
        }

        addAction(activity, content, "GUARDAR RECETA", () ->
                save(activity, content, directory, existing, fields, onBack));
    }

    private static void save(Activity activity, LinearLayout content, File directory, File existing,
                             LinkedHashMap<String, EditText> fields, Runnable onBack) {
        String name = value(fields, "name").trim();
        String body = value(fields, "body").trim();
        if (name.isEmpty() || body.isEmpty()) {
            new AlertDialog.Builder(activity).setTitle("Faltan datos")
                    .setMessage("Escribe un nombre y un personaje base (body) antes de guardar.")
                    .setPositiveButton("Aceptar", null).show();
            return;
        }
        String slug = slug(name);
        if (slug.isEmpty()) {
            Toast.makeText(activity, "El nombre no contiene caracteres válidos.", Toast.LENGTH_LONG).show();
            return;
        }
        if (!directory.exists() && !directory.mkdirs()) {
            Toast.makeText(activity, "No se pudo crear la carpeta de recetas.", Toast.LENGTH_LONG).show();
            return;
        }
        File target = new File(directory, slug + ".txt");
        if (target.exists() && (existing == null || !target.equals(existing))) {
            new AlertDialog.Builder(activity).setTitle("La receta ya existe")
                    .setMessage("Ya existe una receta con ese nombre. Elige otro nombre para no sobrescribirla.")
                    .setPositiveButton("Aceptar", null).show();
            return;
        }

        LinkedHashMap<String, String> values = existing == null
                ? new LinkedHashMap<>() : read(existing);
        values.put("name", name);
        for (Map.Entry<String, EditText> entry : fields.entrySet()) {
            String key = entry.getKey();
            if ("name".equals(key)) continue;
            String value = entry.getValue().getText().toString().trim();
            if (value.isEmpty()) values.remove(key);
            else values.put(key, value);
        }
        if (!values.containsKey("moves")) values.remove("moves");

        StringBuilder text = new StringBuilder("# Z Warriors recipe\n");
        for (Map.Entry<String, String> entry : values.entrySet()) {
            text.append(entry.getKey()).append('=').append(entry.getValue()).append('\n');
        }
        byte[] bytes = text.toString().getBytes(StandardCharsets.UTF_8);
        AtomicFile atomic = new AtomicFile(target);
        FileOutputStream output = null;
        try {
            output = atomic.startWrite();
            output.write(bytes);
            output.getFD().sync();
            atomic.finishWrite(output);
            if (existing != null && !existing.equals(target)) existing.delete();
            Toast.makeText(activity, "Receta guardada: " + target.getName(), Toast.LENGTH_LONG).show();
            showList(activity, content, directory, onBack);
        } catch (Exception error) {
            if (output != null) atomic.failWrite(output);
            Toast.makeText(activity, "No se pudo guardar la receta: " + error.getMessage(),
                    Toast.LENGTH_LONG).show();
        }
    }

    private static LinkedHashMap<String, String> read(File file) {
        LinkedHashMap<String, String> values = new LinkedHashMap<>();
        if (file == null || !file.isFile()) return values;
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(
                new FileInputStream(file), StandardCharsets.UTF_8))) {
            String line;
            while ((line = reader.readLine()) != null) {
                String value = line.trim();
                if (value.isEmpty() || value.startsWith("#")) continue;
                int split = value.indexOf('=');
                if (split <= 0) continue;
                String key = value.substring(0, split).trim();
                String field = value.substring(split + 1).trim();
                if (!key.isEmpty()) values.put(key, field);
            }
        } catch (Exception ignored) { }
        return values;
    }

    private static String value(LinkedHashMap<String, EditText> fields, String key) {
        EditText field = fields.get(key);
        return field == null ? "" : field.getText().toString();
    }

    private static String slug(String value) {
        String normalized = value.toLowerCase(java.util.Locale.ROOT).trim()
                .replaceAll("[^a-z0-9]+", "-");
        while (normalized.startsWith("-")) normalized = normalized.substring(1);
        while (normalized.endsWith("-")) normalized = normalized.substring(0, normalized.length() - 1);
        return normalized.length() > 48 ? normalized.substring(0, 48) : normalized;
    }

    private static EditText addField(Activity activity, LinearLayout content,
                                     String label, String hint, String initial) {
        TextView title = new TextView(activity);
        title.setText(label);
        title.setTextColor(Color.rgb(255, 207, 80));
        title.setTextSize(11);
        title.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
        title.setPadding(dp(activity, 2), dp(activity, 10), dp(activity, 2), dp(activity, 3));
        content.addView(title, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        EditText input = new EditText(activity);
        input.setSingleLine(true);
        input.setTextSize(14);
        input.setTextColor(Color.WHITE);
        input.setHintTextColor(Color.LTGRAY);
        input.setHint(hint);
        input.setPadding(dp(activity, 10), dp(activity, 5), dp(activity, 10), dp(activity, 5));
        input.setText(initial == null ? "" : initial);
        GradientDrawable background = new GradientDrawable();
        background.setColor(Color.argb(180, 22, 25, 32));
        background.setCornerRadius(dp(activity, 5));
        background.setStroke(dp(activity, 1), Color.argb(150, 110, 125, 150));
        input.setBackground(background);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(activity, 42));
        content.addView(input, params);
        return input;
    }

    private static void addTitle(Activity activity, LinearLayout content, String title) {
        TextView text = new TextView(activity);
        text.setText(title);
        text.setTextColor(Color.rgb(255, 207, 80));
        text.setTextSize(16);
        text.setTypeface(Typeface.create("sans-serif", Typeface.BOLD));
        text.setPadding(0, dp(activity, 10), 0, dp(activity, 8));
        content.addView(text);
    }

    private static void addNote(Activity activity, LinearLayout content, String value) {
        TextView text = new TextView(activity);
        text.setText(value);
        text.setTextColor(Color.LTGRAY);
        text.setTextSize(11);
        text.setPadding(0, dp(activity, 8), 0, dp(activity, 8));
        content.addView(text);
    }

    private static void addAction(Activity activity, LinearLayout content, String label, Runnable action) {
        TextView button = new TextView(activity);
        button.setText(label);
        button.setTextColor(Color.WHITE);
        button.setTextSize(14);
        button.setGravity(Gravity.CENTER_VERTICAL);
        button.setPadding(dp(activity, 12), dp(activity, 10), dp(activity, 12), dp(activity, 10));
        button.setMinHeight(dp(activity, 44));
        button.setOnClickListener(view -> action.run());
        content.addView(button, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
    }

    private static int dp(Activity activity, float value) {
        return (int) (value * activity.getResources().getDisplayMetrics().density + 0.5f);
    }
}
