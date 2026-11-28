package com.dragonlr;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.net.Uri;
import android.database.Cursor;
import android.provider.OpenableColumns;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import android.content.pm.ActivityInfo;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

/**
 * DragonLR Android launcher.
 *
 * Android launcher. ISO files selected through SAF are copied into SDL3's
 * private preference directory, then GameActivity starts the native runtime.
 */
public final class MainActivity extends Activity {
    private static final int BG = Color.rgb(8, 11, 19);
    private static final int PANEL = Color.rgb(17, 23, 36);
    private static final int PANEL_ALT = Color.rgb(22, 31, 47);
    private static final int TEXT = Color.rgb(238, 243, 250);
    private static final int MUTED = Color.rgb(145, 160, 181);
    private static final int ACCENT = Color.rgb(0, 205, 220);
    private static final int ACCENT_2 = Color.rgb(255, 151, 62);

    private LinearLayout root;
    private LinearLayout content;
    private String selectedGame = "Dragon Ball Z: Budokai 3 HD Collection";
    private String currentPage = "home";
    private android.content.SharedPreferences prefs;
    private static final int PICK_ISO = 4101, PICK_GAME_FOLDER = 4102;
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private volatile boolean isoImportRunning = false;
    private volatile int isoImportPercent = 0;
    private volatile long isoImportTotal = -1;
    private volatile String isoImportStatus = "";
    private ProgressBar isoProgressBar;
    private TextView isoProgressText;
    private TextView isoProgressStatus;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_PORTRAIT);
        getWindow().setStatusBarColor(BG);
        getWindow().setNavigationBarColor(BG);
        getWindow().getDecorView().setSystemUiVisibility(0);
        prefs = getSharedPreferences("dragonlr_launcher", MODE_PRIVATE);
        showHome();
    }

    private int dp(float value) {
        return (int) (value * getResources().getDisplayMetrics().density + 0.5f);
    }

    private GradientDrawable shape(int color, int strokeColor, int radius) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(color);
        drawable.setCornerRadius(dp(radius));
        if (strokeColor != Color.TRANSPARENT) {
            drawable.setStroke(dp(1), strokeColor);
        }
        return drawable;
    }

    private TextView label(String value, int size, int color, boolean bold) {
        TextView view = new TextView(this);
        view.setText(value);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setGravity(Gravity.CENTER_VERTICAL);
        view.setFontFeatureSettings("kern");
        if (bold) view.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        return view;
    }

    private void beginPage(String eyebrow, String title, String subtitle) {
        currentPage = title;
        root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(BG);
        root.setPadding(dp(20), dp(12), dp(20), dp(12));

        LinearLayout top = new LinearLayout(this);
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.setOrientation(LinearLayout.HORIZONTAL);

        TextView brand = label("DRAGONLR", 17, TEXT, true);
        brand.setLetterSpacing(0.12f);
        top.addView(brand, new LinearLayout.LayoutParams(0, dp(42), 1));

        TextView status = label("ANDROID  •  SDL3 LAUNCHER", 9, ACCENT, true);
        status.setGravity(Gravity.CENTER);
        status.setPadding(dp(9), dp(7), dp(9), dp(7));
        status.setBackground(shape(PANEL_ALT, Color.rgb(36, 72, 86), 20));
        top.addView(status);
        root.addView(top);

        View line = new View(this);
        line.setBackgroundColor(Color.rgb(35, 48, 66));
        LinearLayout.LayoutParams lineParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(1));
        lineParams.topMargin = dp(7);
        root.addView(line, lineParams);

        if (isoImportRunning) addImportProgressBanner();

        TextView small = label(eyebrow.toUpperCase(), 10, ACCENT, true);
        small.setLetterSpacing(0.16f);
        LinearLayout.LayoutParams smallParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(25));
        smallParams.topMargin = dp(17);
        root.addView(small, smallParams);

        TextView heading = label(title, 27, TEXT, true);
        LinearLayout.LayoutParams headingParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        root.addView(heading, headingParams);

        TextView detail = label(subtitle, 12, MUTED, false);
        detail.setLineSpacing(dp(2), 1f);
        LinearLayout.LayoutParams detailParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        detailParams.topMargin = dp(5);
        detailParams.bottomMargin = dp(15);
        root.addView(detail, detailParams);

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(false);
        scroll.setClipToPadding(false);
        content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setClipToPadding(false);
        scroll.addView(content, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT, ScrollView.LayoutParams.WRAP_CONTENT));
        root.addView(scroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1));

        TextView footer = label("DRAGONLR  /  PROYECTO EN DESARROLLO", 9, MUTED, true);
        footer.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams footerParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(32));
        footerParams.topMargin = dp(7);
        root.addView(footer, footerParams);
        setContentView(root);
    }

    private void addSection(String title) {
        TextView view = label(title.toUpperCase(), 10, MUTED, true);
        view.setLetterSpacing(0.13f);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(30));
        params.topMargin = dp(9);
        content.addView(view, params);
    }

    private void addCard(String icon, String title, String description, Runnable action) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.HORIZONTAL);
        card.setGravity(Gravity.CENTER_VERTICAL);
        card.setPadding(dp(14), dp(12), dp(12), dp(12));
        card.setBackground(shape(PANEL, Color.rgb(36, 49, 68), 14));
        card.setClickable(true);
        card.setFocusable(true);
        card.setOnClickListener(v -> action.run());

        TextView glyph = label(icon, 21, ACCENT, true);
        glyph.setGravity(Gravity.CENTER);
        glyph.setBackground(shape(PANEL_ALT, Color.rgb(35, 70, 84), 11));
        card.addView(glyph, new LinearLayout.LayoutParams(dp(43), dp(43)));

        LinearLayout texts = new LinearLayout(this);
        texts.setOrientation(LinearLayout.VERTICAL);
        texts.setPadding(dp(12), 0, dp(5), 0);
        TextView name = label(title, 15, TEXT, true);
        TextView desc = label(description, 11, MUTED, false);
        desc.setMaxLines(2);
        texts.addView(name);
        LinearLayout.LayoutParams descParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        descParams.topMargin = dp(3);
        texts.addView(desc, descParams);
        card.addView(texts, new LinearLayout.LayoutParams(0,
                LinearLayout.LayoutParams.WRAP_CONTENT, 1));

        TextView arrow = label("›", 25, ACCENT_2, false);
        arrow.setGravity(Gravity.CENTER);
        card.addView(arrow, new LinearLayout.LayoutParams(dp(22), dp(40)));

        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.bottomMargin = dp(9);
        content.addView(card, params);
    }

    private void addInfo(String title, String message) {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(14), dp(13), dp(14), dp(13));
        box.setBackground(shape(PANEL_ALT, Color.rgb(39, 62, 78), 13));
        box.addView(label(title, 13, ACCENT_2, true));
        TextView body = label(message, 11, MUTED, false);
        body.setLineSpacing(dp(3), 1f);
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        p.topMargin = dp(5);
        box.addView(body, p);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(8);
        params.bottomMargin = dp(8);
        content.addView(box, params);
    }

    private void addBack() {
        addCard("‹", "Volver al menú", "Regresar a la pantalla anterior", this::showHome);
    }

    private void showHome() {
        beginPage("Launcher principal", "Centro de juego",
                "Tu espacio para iniciar y organizar DragonLR.");
        addInfo("DRAGON BALL Z: BUDOKAI 3 HD", "Importa tu ISO de Xbox 360 y pulsa Jugar para abrir el runtime nativo SDL3.");
        addSection("Menú principal");
        addCard("▶", "Jugar", "Selecciona el juego al que quieres entrar", this::showGames);
        addCard("⚙", "Ajustes", "Gráficos, rendimiento, pantalla y controles", this::showSettings);
        addCard("◇", "Mods", "Contenido adicional y perfiles", this::showMods);
        addCard("▦", "Archivos del juego", "ISO, carpeta de datos y región", this::showFiles);
        addCard("✦", "Herramientas", "Utilidades y opciones avanzadas", this::showTools);
        addCard("ⓘ", "Información", "Estado del proyecto y versión", this::showInfo);
    }

    private void showGames() {
        beginPage("Biblioteca", "Budokai compatibles",
                "Juegos y versiones reconocidos por el proyecto, con su estado de compatibilidad.");
        addSection("Único juego compatible con este motor");
        addCard("HD", "Budokai 3 HD Collection (Xbox 360)",
                "Motor Xenos / ReXGlue · runtime Android SDL3",
                () -> showGameDetails("Dragon Ball Z: Budokai 3 HD Collection"));
        addInfo("BIBLIOTECA", "Este port está destinado a Budokai 3 HD Collection para Xbox 360. No se muestran versiones PS2 ni otros juegos porque requieren motores distintos.");
        addBack();
    }

    private void showGameDetails(String game) {
        selectedGame = game;
        beginPage("Biblioteca / Juego", "Budokai 3 HD Collection",
                "Versión Xbox 360 · juego principal de DragonLR.");
        addInfo("JUEGO SELECCIONADO", "Dragon Ball Z: Budokai 3 HD Collection (Xbox 360)");
        addCard("▶", "Jugar", "Abrir el runtime nativo de Budokai 3 HD", this::launchGame);
        addCard("▣", "Archivos del juego", "Preparar los datos de la versión compatible", this::showFiles);
        addCard("⚙", "Configuración", "Opciones específicas de Budokai 3 HD", () ->
                showSettingCategory("Budokai 3 HD Collection", new String[]{"Región", "Idioma del juego", "Relación de aspecto"}));
        addCard("‹", "Volver a biblioteca", "Regresar a la lista de versiones", this::showGames);
    }

    private void showSettings() {
        beginPage("Personalización", "Ajustes",
                "Organiza las opciones del launcher y del juego.");
        addCard("▤", "Gráficos", "Resolución, texturas y calidad visual", () ->
                showSettingCategory("Gráficos", new String[]{"Escala de resolución", "Calidad gráfica", "Texturas HD", "Filtrado anisotrópico", "Antialiasing", "Efectos de imagen"}));
        addCard("◴", "Rendimiento", "Límite de FPS y sincronización", () ->
                showSettingCategory("Rendimiento", new String[]{"Límite de FPS", "V-Sync", "Modo de bajo rendimiento", "Resolución reducida"}));
        addCard("▣", "Pantalla", "Orientación, proporción y presentación", () ->
                showSettingCategory("Pantalla", new String[]{"Relación de aspecto", "Modo de pantalla", "Escala de interfaz"}));
        addCard("文", "Idioma", "Idioma de la interfaz y del juego", () ->
                showSettingCategory("Idioma", new String[]{"Idioma del launcher", "Idioma del juego"}));
        addCard("♫", "Audio", "Opciones de sonido", () ->
                showSettingCategory("Audio", new String[]{"Volumen general", "Música", "Efectos de sonido"}));
        addCard("⌖", "Controles", "Mando Xbox 360 y distribución táctil", this::showControls);
        addCard("‹", "Volver al menú", "Regresar a la pantalla principal", this::showHome);
    }

    private void showControls() {
        beginPage("Entrada / Gamepad", "Controles", "Configura el mando físico y la distribución táctil del juego.");
        addSection("Controles táctiles");
        addCard("◉", "Mostrar controles táctiles", prefs.getBoolean("touch_enabled", true) ? "Activados durante el juego" : "Desactivados", () -> {
            boolean enabled = !prefs.getBoolean("touch_enabled", true);
            prefs.edit().putBoolean("touch_enabled", enabled).apply();
            showControls();
        });
        addCard("＋", "Tamaño de botones", "Actual: " + prefs.getInt("touch_size", 100) + "% · Cambiar tamaño", () ->
                chooseTouchValue("Tamaño de botones", "touch_size", 70, 140, 100));
        addCard("◐", "Opacidad", "Actual: " + prefs.getInt("touch_opacity", 58) + "% · Cambiar transparencia", () ->
                chooseTouchValue("Opacidad de controles", "touch_opacity", 20, 100, 58));
        addCard("↺", "Restablecer distribución", "Volver al tamaño y transparencia iniciales", () -> {
            prefs.edit().putInt("touch_size", 100).putInt("touch_opacity", 58)
                    .putBoolean("touch_enabled", true).apply();
            showControls();
        });
        addInfo("MULTITOUCH", "La capa táctil admite varios dedos a la vez: puedes mantener la dirección y pulsar botones de acción simultáneamente.");
        addSection("Mando físico");
        addInfo("CONEXIÓN", "Usa un mando Xbox 360 con cable USB mediante adaptador OTG, o su receptor inalámbrico USB si Android reconoce ese receptor. El mando Xbox 360 no utiliza Bluetooth.");
        addInfo("ENTRADA", "El mando físico y los controles táctiles están pensados para funcionar simultáneamente mediante SDL3.");
        addCard("‹", "Volver a ajustes", "Regresar a las categorías", this::showSettings);
    }

    private void chooseTouchValue(String title, String key, int min, int max, int fallback) {
        android.widget.LinearLayout box = new android.widget.LinearLayout(this);
        box.setOrientation(android.widget.LinearLayout.VERTICAL);
        box.setPadding(dp(20), dp(12), dp(20), dp(4));
        android.widget.SeekBar seek = new android.widget.SeekBar(this);
        seek.setMax(max - min);
        seek.setProgress(Math.max(0, Math.min(max - min, prefs.getInt(key, fallback) - min)));
        TextView value = label(String.valueOf(seek.getProgress() + min) + "%", 15, TEXT, true);
        value.setGravity(Gravity.CENTER);
        box.addView(value);
        box.addView(seek);
        seek.setOnSeekBarChangeListener(new android.widget.SeekBar.OnSeekBarChangeListener() {
            public void onProgressChanged(android.widget.SeekBar bar, int progress, boolean fromUser) {
                value.setText((progress + min) + "%");
            }
            public void onStartTrackingTouch(android.widget.SeekBar bar) {}
            public void onStopTrackingTouch(android.widget.SeekBar bar) {}
        });
        new AlertDialog.Builder(this).setTitle(title).setView(box)
                .setNegativeButton("Cancelar", null)
                .setPositiveButton("Guardar", (dialog, which) -> {
                    prefs.edit().putInt(key, seek.getProgress() + min).apply();
                    showControls();
                }).show();
    }

    private void showControlMapping() {
        beginPage("Entrada / Asignación", "Mapa Xbox 360", "Toca una acción para elegir su botón asignado.");
        String[][] mappings = {
            {"Movimiento", "Stick izquierdo"}, {"Golpe", "X"}, {"Patada", "A"},
            {"Ki", "Y"}, {"Guardia", "B"}, {"Acción auxiliar 1", "LB"},
            {"Acción auxiliar 2", "RB"}, {"Acción auxiliar 3", "LT"},
            {"Acción auxiliar 4", "RT"}, {"Pausa", "START"}, {"Menú anterior", "BACK"}
        };
        String[] buttons = {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "START", "BACK", "D-PAD ↑", "D-PAD ↓", "D-PAD ←", "D-PAD →"};
        for (String[] mapping : mappings) {
            String key = "xbox_map_" + mapping[0].toLowerCase().replace(" ", "_");
            String current = prefs.getString(key, mapping[1]);
            addCard("⌖", mapping[0], "Asignado: " + current, () -> chooseOption(mapping[0], buttons, key));
        }
        addCard("↺", "Restablecer esquema", "Recuperar la asignación sugerida", () -> {
            android.content.SharedPreferences.Editor editor = prefs.edit();
            for (String[] mapping : mappings) editor.remove("xbox_map_" + mapping[0].toLowerCase().replace(" ", "_"));
            editor.apply(); showControlMapping();
        });
        addCard("‹", "Volver a controles", "Regresar al perfil de mando", this::showControls);
    }

    private void showSettingCategory(String category, String[] options) {
        beginPage("Ajustes / " + category, category, "Preferencias locales guardadas en este dispositivo.");
        for (String option : options) {
            String key = settingKey(category, option);
            String value = prefs.getString(key, defaultOption(option));
            addCard("◈", option, "Actual: " + value + " · Toca para cambiar", () ->
                    chooseOption(option, settingChoices(option), key));
        }
        addInfo("APLICACIÓN", "Estas preferencias visuales locales todavía no se sincronizan con todos los cvars del motor nativo.");
        addCard("‹", "Volver a ajustes", "Regresar a las categorías", this::showSettings);
    }

    private String settingKey(String category, String option) {
        return ("setting_" + category + "_" + option).toLowerCase().replace(" ", "_");
    }

    private String defaultOption(String option) {
        if (option.toLowerCase().contains("fps")) return "60";
        if (option.toLowerCase().contains("v-sync")) return "Activado";
        if (option.toLowerCase().contains("volumen")) return "100%";
        return "Predeterminado";
    }

    private String[] settingChoices(String option) {
        String lower = option.toLowerCase();
        if (lower.contains("idioma")) return new String[]{"Español", "English", "日本語", "Deutsch", "Français", "Italiano"};
        if (lower.contains("fps")) return new String[]{"30", "45", "60", "90", "120", "Sin límite"};
        if (lower.contains("escala") || lower.contains("resolución")) return new String[]{"1x", "2x", "3x", "4x", "5x", "6x"};
        if (lower.contains("calidad") || lower.contains("texturas")) return new String[]{"Baja", "Media", "Alta", "Ultra"};
        if (lower.contains("aspecto")) return new String[]{"Automático", "16:9", "4:3"};
        if (lower.contains("volumen") || lower.contains("música") || lower.contains("sonido")) return new String[]{"0%", "25%", "50%", "75%", "100%"};
        if (lower.contains("v-sync") || lower.contains("vibración")) return new String[]{"Activado", "Desactivado"};
        if (lower.contains("antialiasing")) return new String[]{"Desactivado", "FXAA", "MSAA 2x"};
        if (lower.contains("filtrado")) return new String[]{"Desactivado", "2x", "4x", "8x", "16x"};
        if (lower.contains("pantalla")) return new String[]{"Automático", "Completa", "Ventana"};
        if (lower.contains("tamaño") || lower.contains("sensibilidad")) return new String[]{"Pequeño", "Normal", "Grande"};
        return new String[]{"Predeterminado", "Activado", "Desactivado"};
    }

    private void chooseOption(String title, String[] choices, String key) {
        String current = prefs.getString(key, choices[0]);
        int selected = Math.max(0, java.util.Arrays.asList(choices).indexOf(current));
        new AlertDialog.Builder(this).setTitle(title).setSingleChoiceItems(choices, selected, (dialog, which) -> {
            prefs.edit().putString(key, choices[which]).apply();
            dialog.dismiss();
            Toast.makeText(this, "Guardado: " + choices[which], Toast.LENGTH_SHORT).show();
            if ("region".equals(key)) showFiles();
            else showSettingCategory(currentPage, choices);
        }).setNegativeButton("Cancelar", null).show();
    }

    private String selectedFileSummary(String key, String emptyText) {
        String saved = prefs.getString(key, "");
        if (saved.isEmpty()) return emptyText;
        Uri uri = Uri.parse(saved);
        String segment = uri.getLastPathSegment();
        return segment == null || segment.isEmpty() ? "Ubicación seleccionada y guardada" : segment;
    }

    private void pickIso() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.setType("*/*");
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{"application/octet-stream", "application/x-iso9660-image"});
        startActivityForResult(intent, PICK_ISO);
    }

    private String displayName(Uri uri) {
        try (Cursor cursor = getContentResolver().query(uri, null, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int index = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (index >= 0) return cursor.getString(index);
            }
        } catch (Exception ignored) { }
        return "budokai3_hd.iso";
    }

    private void addImportProgressBanner() {
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(dp(12), dp(9), dp(12), dp(9));
        panel.setBackground(shape(PANEL_ALT, Color.rgb(0, 105, 120), 12));

        LinearLayout heading = new LinearLayout(this);
        heading.setGravity(Gravity.CENTER_VERTICAL);
        TextView title = label("IMPORTACIÓN DE ISO", 10, ACCENT, true);
        heading.addView(title, new LinearLayout.LayoutParams(0, dp(22), 1));
        isoProgressText = label(isoImportTotal > 0 ? isoImportPercent + "%" : "Procesando…", 11, TEXT, true);
        heading.addView(isoProgressText);
        panel.addView(heading);

        isoProgressBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        isoProgressBar.setMax(100);
        isoProgressBar.setProgress(isoImportPercent);
        isoProgressBar.setIndeterminate(isoImportTotal <= 0);
        LinearLayout.LayoutParams barParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(6));
        barParams.topMargin = dp(5);
        panel.addView(isoProgressBar, barParams);

        isoProgressStatus = label(isoImportStatus.isEmpty()
                ? "Copiando en segundo plano. Puedes seguir usando el menú."
                : isoImportStatus, 10, MUTED, false);
        LinearLayout.LayoutParams statusParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        statusParams.topMargin = dp(4);
        panel.addView(isoProgressStatus, statusParams);

        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(10);
        root.addView(panel, params);
    }

    private long getIsoSize(Uri source) {
        try (Cursor cursor = getContentResolver().query(
                source, new String[]{OpenableColumns.SIZE}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int index = cursor.getColumnIndex(OpenableColumns.SIZE);
                if (index >= 0 && !cursor.isNull(index)) return cursor.getLong(index);
            }
        } catch (Exception ignored) { }
        return -1;
    }

    private String formatBytes(long bytes) {
        if (bytes < 1024L * 1024L) {
            return String.format(java.util.Locale.ROOT, "%.0f KB", bytes / 1024.0);
        }
        if (bytes >= 1024L * 1024L * 1024L) {
            return String.format(java.util.Locale.ROOT, "%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
        }
        return String.format(java.util.Locale.ROOT, "%.1f MB", bytes / (1024.0 * 1024.0));
    }

    private void updateIsoProgress(long copied, long total) {
        if (total > 0) isoImportPercent = (int) Math.min(100L, copied * 100L / total);
        isoImportStatus = total > 0
                ? "Copiando " + formatBytes(copied) + " de " + formatBytes(total)
                : "Copiados " + formatBytes(copied);
        mainHandler.post(() -> {
            if (isoProgressBar != null) {
                isoProgressBar.setIndeterminate(total <= 0);
                if (total > 0) isoProgressBar.setProgress(isoImportPercent);
            }
            if (isoProgressText != null) {
                isoProgressText.setText(total > 0 ? isoImportPercent + "%" : "Procesando…");
            }
            if (isoProgressStatus != null) isoProgressStatus.setText(isoImportStatus);
        });
    }

    private void importIso(Uri source) {
        if (isoImportRunning) {
            Toast.makeText(this, "Ya hay una importación de ISO en curso.", Toast.LENGTH_SHORT).show();
            return;
        }
        isoImportRunning = true;
        isoImportPercent = 0;
        isoImportTotal = getIsoSize(source);
        isoImportStatus = "Preparando copia en segundo plano…";
        showFiles();

        new Thread(() -> {
            File directory = new File(getFilesDir(), "DragonLR/DragonLR");
            File temporary = new File(directory, "budokai3_hd.iso.importing");
            File destination = new File(directory, "budokai3_hd.iso");
            File backup = null;
            String error = null;
            long total = isoImportTotal;
            long copied = 0;
            try {
                if (!directory.exists() && !directory.mkdirs()) {
                    throw new java.io.IOException("No se pudo crear el almacenamiento privado.");
                }
                if (temporary.exists() && !temporary.delete()) {
                    throw new java.io.IOException("No se pudo limpiar una importación anterior.");
                }
                try (InputStream input = getContentResolver().openInputStream(source);
                     FileOutputStream output = new FileOutputStream(temporary)) {
                    if (input == null) throw new java.io.IOException("Android no pudo abrir el archivo seleccionado.");
                    byte[] buffer = new byte[1024 * 1024];
                    int count;
                    while ((count = input.read(buffer)) != -1) {
                        output.write(buffer, 0, count);
                        copied += count;
                        if (total <= 0 || copied == total || copied % (4L * 1024L * 1024L) < buffer.length) {
                            updateIsoProgress(copied, total);
                        }
                    }
                    output.getFD().sync();
                }
                if (temporary.length() == 0) throw new java.io.IOException("El archivo seleccionado está vacío.");
                if (total > 0 && copied != total) {
                    throw new java.io.IOException("La copia terminó antes de completar el tamaño esperado.");
                }

                if (destination.exists()) {
                    backup = new File(directory, "budokai3_hd.iso.backup." + System.currentTimeMillis());
                    if (!destination.renameTo(backup)) {
                        throw new java.io.IOException("No se pudo crear la copia de seguridad de la ISO anterior.");
                    }
                }
                if (!temporary.renameTo(destination)) {
                    if (backup != null) backup.renameTo(destination);
                    throw new java.io.IOException("No se pudo finalizar la copia de la ISO.");
                }
            } catch (Exception exception) {
                error = exception.getMessage() == null ? "Error al copiar la ISO." : exception.getMessage();
                if (temporary.exists()) temporary.delete();
            }

            final String failure = error;
            mainHandler.post(() -> {
                isoImportRunning = false;
                if (failure != null) {
                    isoImportStatus = "La importación no se completó.";
                    Toast.makeText(this, failure, Toast.LENGTH_LONG).show();
                } else {
                    isoImportPercent = 100;
                    isoImportStatus = "ISO importada correctamente.";
                    if (isoProgressBar != null) {
                        isoProgressBar.setIndeterminate(false);
                        isoProgressBar.setProgress(100);
                    }
                    if (isoProgressText != null) isoProgressText.setText("100%");
                    prefs.edit()
                            .putString("iso_uri", source.toString())
                            .putString("iso_path", destination.getAbsolutePath())
                            .apply();
                    Toast.makeText(this, "ISO copiada al almacenamiento privado de DragonLR.", Toast.LENGTH_LONG).show();
                }
                if (isoProgressStatus != null) isoProgressStatus.setText(isoImportStatus);
            });
        }, "DragonLR-ISO-Import").start();
    }

    private void launchGame() {
        String isoPath = prefs.getString("iso_path", "");
        File iso = isoPath.isEmpty() ? null : new File(isoPath);
        if (iso == null || !iso.isFile() || iso.length() == 0) {
            showNotice("Falta la ISO", "Primero selecciona e importa tu ISO de Budokai 3 HD desde Archivos del juego. DragonLR necesita una copia local para que el motor Xenos pueda montarla.");
            return;
        }
        Intent intent = new Intent(this, GameActivity.class);
        intent.putExtra("dragonlr.iso_path", iso.getAbsolutePath());
        startActivity(intent);
    }

    private void pickGameFolder() {
        startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), PICK_GAME_FOLDER);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        int flags = data.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION;
        try { getContentResolver().takePersistableUriPermission(uri, flags); } catch (SecurityException ignored) { }
        if (requestCode == PICK_ISO) {
            String name = displayName(uri).toLowerCase(java.util.Locale.ROOT);
            if (!name.endsWith(".iso")) {
                Toast.makeText(this, "Selecciona una imagen .iso de Xbox 360.", Toast.LENGTH_LONG).show();
                return;
            }
            importIso(uri);
        } else if (requestCode == PICK_GAME_FOLDER) {
            prefs.edit().putString("folder_uri", uri.toString()).apply();
            Toast.makeText(this, "Carpeta registrada. La importación de carpetas aún no está conectada.", Toast.LENGTH_LONG).show();
            showFiles();
        }
    }

    private void showFiles() {
        beginPage("Administración", "Archivos del juego",
                "Importa la imagen de disco que utilizará el motor Xenos.");
        addCard("▧", "Importar ISO de Xbox 360", selectedFileSummary("iso_path", "No hay ISO importada"), this::pickIso);
        addInfo("COPIA PRIVADA", "DragonLR copia la ISO a files/DragonLR/DragonLR dentro del almacenamiento privado. Si importas otra, conserva la anterior como respaldo.");
        addCard("◎", "Región del juego", "Actual: " + prefs.getString("region", "USA"), () -> chooseOption("Región", new String[]{"USA", "Europa"}, "region"));
        addBack();
    }

    private void showMods() {
        beginPage("Contenido adicional", "Mods",
                "Organiza las modificaciones disponibles.");
        addCard("◇", "Administrar mods", "Lista e instalación de modificaciones", () ->
                showNotice("Administrar mods", "La interfaz de administración está prevista; el pipeline nativo aún debe conectarse."));
        addCard("▤", "Perfiles", "Cambiar entre configuraciones de mods", () ->
                showNotice("Perfiles", "Los perfiles se conectarán al sistema de mods existente."));
        addCard("＋", "Importar mod", "Añadir contenido desde el almacenamiento", () ->
                showNotice("Importar mod", "La importación requiere integrar el selector SAF y validar los paquetes."));
        addBack();
    }

    private void showTools() {
        beginPage("Sistema", "Herramientas",
                "Utilidades de mantenimiento y diagnóstico.");
        addCard("⌁", "Diagnóstico", "Información técnica y estado del sistema", () ->
                showNotice("Diagnóstico", "El panel de diagnóstico se conectará con los datos reales del motor."));
        addCard("↻", "Comprobar actualizaciones", "Buscar nuevas versiones", () ->
                showNotice("Actualizaciones", "La comprobación de actualizaciones todavía no está conectada."));
        addCard("▣", "Registros", "Información de ejecución y errores", () ->
                showNotice("Registros", "La lectura de registros se añadirá en una etapa posterior."));
        addBack();
    }

    private void showInfo() {
        beginPage("Acerca de", "Información",
                "Detalles del launcher DragonLR.");
        addInfo("DRAGONLR ANDROID", "Launcher Android en desarrollo. Interfaz inicial y navegación local.");
        addInfo("COMPATIBILIDAD", "Android 10 o superior · ABI arm64-v8a.");
        addInfo("ESTADO", "La importación ISO usa SAF y almacenamiento privado. El runtime nativo se inicia en una Activity SDL3 separada; la validación final depende de compilar y probar el APK en un dispositivo compatible.");
        addBack();
    }

    private void showNotice(String title, String message) {
        beginPage("Información", title, "Esta opción está incluida en la estructura del launcher.");
        addInfo("ESTADO DE INTEGRACIÓN", message);
        addCard("‹", "Volver al menú principal", "Regresar al inicio", this::showHome);
    }

    @Override
    public void onBackPressed() {
        if ("Centro de juego".equals(currentPage)) {
            super.onBackPressed();
        } else if ("Seleccionar juego".equals(currentPage)) {
            showHome();
        } else if ("Ajustes".equals(currentPage)) {
            showHome();
        } else {
            showHome();
        }
    }
}
