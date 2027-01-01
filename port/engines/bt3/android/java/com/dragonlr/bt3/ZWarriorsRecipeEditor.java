package com.dragonlr.bt3;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.ProgressDialog;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.util.AtomicFile;
import android.view.Gravity;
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
import org.json.JSONObject;

/** Recipe editor backed by the native package builder and isolated GLES3 model preview. */
final class ZWarriorsRecipeEditor {
    private static final String[] SLOT_KEYS = {
            "hair", "head", "face", "chest", "waist", "upperarms",
            "forearms", "hands", "hips", "shins", "feet", "accessories"
    };
    private static final String[] EXTRA_KEYS = {"extra1", "extra2", "extra3", "extra4"};
    private static final String[] ANIMATION_KEYS = {
            "anim_move", "anim_charge", "anim_ki", "anim_grab", "anim_guard",
            "anim_intro", "anim_victory", "anim_taunt", "finishers"
    };
    private static final String[] TECHNIQUE_KEYS = {
            "blast1_1", "blast1_2", "blast1_1fx", "blast1_2fx",
            "blast2_1", "blast2_2", "ultimate", "blast2_1fx", "blast2_2fx",
            "ultimatefx", "cam_blast2_1", "cam_blast2_2",
            "cam_ultimate_in", "cam_ultimate_loop"
    };

    private ZWarriorsRecipeEditor() { }

    static void show(Activity activity, LinearLayout content, File directory,
                     File gameDataDirectory, Runnable onBack) {
        showList(activity, content, directory, gameDataDirectory, onBack);
    }

    private static void showList(Activity activity, LinearLayout content,
                                 File directory, File gameDataDirectory, Runnable onBack) {
        content.removeAllViews();
        addTitle(activity, content, "Z WARRIORS · RECETAS");
        addNote(activity, content, "Crea recetas warrior.txt y genera un paquete de personaje validado con vista previa 3D. El paquete se instala como personaje personalizado; todavía no modifica luchadores originales.");
        addAction(activity, content, "VOLVER A PERSONAJES", onBack);
        addAction(activity, content, "NUEVA RECETA", () ->
                showForm(activity, content, directory, gameDataDirectory, null, onBack));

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
                    showForm(activity, content, directory, gameDataDirectory, selected, onBack));
        }
    }

    private static void showForm(Activity activity, LinearLayout content, File directory,
                                 File gameDataDirectory, File existing, Runnable onBack) {
        content.removeAllViews();
        LinkedHashMap<String, String> values = existing == null
                ? new LinkedHashMap<>() : read(existing);
        addTitle(activity, content, existing == null ? "NUEVA RECETA" : "EDITAR RECETA");
        addAction(activity, content, "VOLVER A RECETAS", () ->
                showList(activity, content, directory, gameDataDirectory, onBack));

        LinkedHashMap<String, EditText> fields = new LinkedHashMap<>();
        fields.put("name", addField(activity, content, "NOMBRE", "Mi personaje", values.get("name")));
        addNote(activity, content, "DATOS PRINCIPALES");
        fields.put("body", addField(activity, content, "BODY · PERSONAJE BASE", "Goku, costume 2 o mod/MiMod", values.get("body")));
        fields.put("moves", addField(activity, content, "MOVES · BANCO DE MOVIMIENTOS", "Roster original · vacío = usar body", values.get("moves")));
        fields.put("effects", addField(activity, content, "EFFECTS", "Roster o mod/MiMod · vacío = usar moves", values.get("effects")));
        fields.put("voice", addField(activity, content, "VOICE · ROSTER ORIGINAL", "Goku · vacío = usar moves", values.get("voice")));
        fields.put("stance", addField(activity, content, "STANCE", "Roster o mod/MiMod · vacío = usar body", values.get("stance")));
        fields.put("style", addField(activity, content, "STYLE · ROSTER ORIGINAL", "Opcional · Goku", values.get("style")));
        addNote(activity, content, "VOICE y STYLE se validan y se guardan como fuentes del paquete. La transferencia de audio y de estadísticas/atributos al personaje todavía está pendiente.");
        addNote(activity, content, "MOVES, VOICE y STYLE deben ser luchadores del roster original. BODY, EFFECTS, STANCE y las piezas también admiten mod/NombreDeCarpeta. Si BODY es un mod, especifica MOVES con un luchador original.");

        addNote(activity, content, "ANIMACIONES Y TÉCNICAS");
        addNote(activity, content, "Vacío = heredar del banco base. En donantes de técnica puedes añadir :1, :2 o :3 para elegir la ranura de origen. Los movimientos melee/rush siempre vienen de MOVES.");
        for (String key : ANIMATION_KEYS) {
            fields.put(key, addField(activity, content, key.toUpperCase(java.util.Locale.ROOT),
                    "Donante opcional · vacío = predeterminado", values.get(key)));
        }
        for (String key : TECHNIQUE_KEYS) {
            fields.put(key, addField(activity, content, key.toUpperCase(java.util.Locale.ROOT),
                    "Donante opcional · ej.: Goku:1 o mod/MiMod:2", values.get(key)));
        }

        addNote(activity, content, "PIEZAS DEL PERSONAJE");
        addNote(activity, content, "Usa nombre de personaje y, opcionalmente, costume 1–4. Escribe none para dejar una pieza deliberadamente vacía. Si una pieza se deja en blanco, no se añade un donante.");
        for (String key : SLOT_KEYS) {
            fields.put(key, addField(activity, content, key.toUpperCase(java.util.Locale.ROOT),
                    "Ej.: Vegeta, costume 2 · mod/MiMod · none · vacío", values.get(key)));
        }

        addNote(activity, content, "CAPAS ADICIONALES");
        addNote(activity, content, "Formato: slot:personaje. Ej.: hair:Goku, costume 2 · accessories:Vegeta · tail:Raditz.");
        for (String key : EXTRA_KEYS) {
            fields.put(key, addField(activity, content, key.toUpperCase(java.util.Locale.ROOT),
                    "Ej.: hair:Goku, costume 2", values.get(key)));
        }

        addAction(activity, content, "GENERAR E INSTALAR · VISTA 3D", () ->
                generateAndPreview(activity, directory, gameDataDirectory, existing, fields, onBack));
        addAction(activity, content, "GUARDAR RECETA", () ->
                save(activity, content, directory, gameDataDirectory, existing, fields, onBack));
    }

    private static void save(Activity activity, LinearLayout content, File directory,
                             File gameDataDirectory, File existing,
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
            showList(activity, content, directory, gameDataDirectory, onBack);
        } catch (Exception error) {
            if (output != null) atomic.failWrite(output);
            Toast.makeText(activity, "No se pudo guardar la receta: " + error.getMessage(),
                    Toast.LENGTH_LONG).show();
        }
    }

    private static void generateAndPreview(Activity activity, File directory,
                                            File gameDataDirectory, File existing,
                                            LinkedHashMap<String, EditText> fields,
                                            Runnable onBack) {
        String name = value(fields, "name").trim();
        String body = value(fields, "body").trim();
        String packageSlug = slug(name);
        File modsDirectory = directory.getParentFile();
        if (name.isEmpty() || body.isEmpty() || packageSlug.isEmpty()) {
            new AlertDialog.Builder(activity).setTitle("Faltan datos")
                    .setMessage("Escribe un nombre válido y un personaje base antes de generar.")
                    .setPositiveButton("Aceptar", null).show();
            return;
        }
        if (gameDataDirectory == null || !gameDataDirectory.isDirectory() ||
                modsDirectory == null || !modsDirectory.isDirectory()) {
            Toast.makeText(activity, "Selecciona primero una instalación del juego y la carpeta de mods.",
                    Toast.LENGTH_LONG).show();
            return;
        }
        if (!ZWarriorsPreviewNative.LOADED) {
            Toast.makeText(activity, "El generador/visor nativo no está disponible en esta compilación.",
                    Toast.LENGTH_LONG).show();
            return;
        }

        final String recipeText;
        try {
            recipeText = serializeRecipe(existing, fields, name);
            persistRecipe(directory, existing, fields);
        } catch (Exception error) {
            new AlertDialog.Builder(activity).setTitle("No se pudo guardar la receta")
                    .setMessage(error.getMessage() == null ? "Error de escritura." : error.getMessage())
                    .setPositiveButton("Aceptar", null).show();
            return;
        }
        // Stable package IDs let the native installer atomically replace this recipe's
        // previous generated fighter instead of accumulating timestamped duplicates.
        String packageId = "zw-" + packageSlug;
        ProgressDialog progress = new ProgressDialog(activity);
        progress.setMessage("Generando y validando el personaje...");
        progress.setCancelable(false);
        progress.show();
        new Thread(() -> {
            String result = null;
            try {
                result = ZWarriorsPreviewNative.nativeInstallRecipePackage(
                        recipeText, packageId, name,
                        gameDataDirectory.getAbsolutePath(),
                        modsDirectory.getAbsolutePath());
            } catch (Throwable ignored) { }
            final String nativeResult = result;
            activity.runOnUiThread(() -> {
                if (progress.isShowing()) progress.dismiss();
                if (nativeResult == null) {
                    new AlertDialog.Builder(activity).setTitle("No se pudo generar")
                            .setMessage("La receta se guardó, pero el modelo o alguno de sus recursos no superó la validación. No se instaló un personaje incompleto.")
                            .setPositiveButton("Aceptar", null).show();
                    return;
                }
                try {
                    JSONObject data = new JSONObject(nativeResult);
                    int movesId = data.getInt("moves_id");
                    String modelPath = data.getString("model_path");
                    int runtimeId = data.getInt("runtime_id");
                    LinearLayout previewContainer = new LinearLayout(activity);
                    previewContainer.setOrientation(LinearLayout.VERTICAL);
                    TextView caption = new TextView(activity);
                    caption.setText("Paquete instalado · ID " + runtimeId +
                            " · movimientos base " + movesId +
                            "\nVista 3D con animación base de MOVES; las animaciones y efectos compuestos se usan en el paquete del juego." +
                            "\nArrastra para girar y pellizca para acercar.");
                    caption.setTextColor(Color.LTGRAY);
                    caption.setTextSize(11);
                    caption.setPadding(dp(activity, 10), dp(activity, 8),
                            dp(activity, 10), dp(activity, 8));
                    previewContainer.addView(caption);
                    ZWarriorsPreviewView preview = new ZWarriorsPreviewView(
                            activity, gameDataDirectory.getAbsolutePath(), movesId, modelPath);
                    previewContainer.addView(preview, new LinearLayout.LayoutParams(
                            LinearLayout.LayoutParams.MATCH_PARENT, dp(activity, 390)));
                    AlertDialog dialog = new AlertDialog.Builder(activity)
                            .setTitle("VISTA 3D · " + name)
                            .setView(previewContainer)
                            .setPositiveButton("CERRAR", null)
                            .create();
                    dialog.setOnDismissListener(ignored -> {
                        preview.releasePreview();
                        onBack.run();
                    });
                    dialog.show();
                } catch (Exception error) {
                    Toast.makeText(activity, "El paquete se instaló, pero no se pudo abrir la vista previa.",
                            Toast.LENGTH_LONG).show();
                }
            });
        }, "ZWarriors-Generate").start();
    }

    private static void persistRecipe(File directory, File existing,
                                      LinkedHashMap<String, EditText> fields) throws Exception {
        String name = value(fields, "name").trim();
        String packageSlug = slug(name);
        if (packageSlug.isEmpty()) throw new IllegalArgumentException("Nombre no válido.");
        if (!directory.exists() && !directory.mkdirs())
            throw new IllegalStateException("No se pudo crear la carpeta de recetas.");
        File target = new File(directory, packageSlug + ".txt");
        if (target.exists() && (existing == null || !target.equals(existing)))
            throw new IllegalStateException("Ya existe una receta con ese nombre.");
        String text = serializeRecipe(existing, fields, name);
        AtomicFile atomic = new AtomicFile(target);
        FileOutputStream output = null;
        try {
            output = atomic.startWrite();
            output.write(text.getBytes(StandardCharsets.UTF_8));
            output.getFD().sync();
            atomic.finishWrite(output);
            if (existing != null && !existing.equals(target)) existing.delete();
        } catch (Exception error) {
            if (output != null) atomic.failWrite(output);
            throw error;
        }
    }

    private static String serializeRecipe(File existing,
                                          LinkedHashMap<String, EditText> fields,
                                          String name) {
        LinkedHashMap<String, String> values = existing == null
                ? new LinkedHashMap<>() : read(existing);
        values.put("name", name);
        for (Map.Entry<String, EditText> entry : fields.entrySet()) {
            String key = entry.getKey();
            if ("name".equals(key)) continue;
            String field = entry.getValue().getText().toString().trim();
            if (field.isEmpty()) values.remove(key);
            else values.put(key, field);
        }
        if (!values.containsKey("moves")) values.remove("moves");
        StringBuilder text = new StringBuilder("# Z Warriors recipe\n");
        for (Map.Entry<String, String> entry : values.entrySet())
            text.append(entry.getKey()).append('=').append(entry.getValue()).append('\n');
        return text.toString();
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
