package com.dragonlr;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.net.Uri;
import android.widget.Toast;
import android.content.pm.ActivityInfo;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/**
 * DragonLR Android launcher.
 *
 * This first UI pass implements the launcher navigation and screen hierarchy.
 * Game runtime, SDL3, SAF and native settings are intentionally not invoked here.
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

        TextView status = label("ANDROID  •  UI PREVIEW", 9, ACCENT, true);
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
        addInfo("SISTEMA LISTO", "Interfaz del launcher activa. La conexión con el motor se incorporará en una etapa posterior.");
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
        addSection("Port actual");
        addCard("HD", "Budokai 3 HD Collection (Xbox 360)",
                "Objetivo principal del port · versión USA",
                () -> showGameDetails("Dragon Ball Z: Budokai 3 HD Collection"));
        addInfo("COMPATIBILIDAD ACTUAL", "El port Android de DragonLR está basado en la recompilación Xenos de Budokai 3 HD. La ejecución todavía no está integrada en el launcher.");
        addSection("Versiones alternativas");
        addCard("PS2", "Budokai 3 (PlayStation 2)",
                "No compatible con el motor actual · requiere una ruta de ejecución distinta",
                () -> showNotice("Budokai 3 · PS2", "La versión PS2 no puede cargarse con el motor Xenos de este port. Se muestra en la biblioteca como alternativa futura; no está habilitada para iniciar."));
        addCard("◇", "Otros Budokai",
                "Budokai 1, Budokai 2 y Infinite World no son juegos ejecutables en este port actual",
                () -> showNotice("Otros Budokai", "El proyecto HD tiene herramientas para importar ciertos recursos de otros títulos, pero eso no significa que sus juegos completos sean compatibles con este port Android."));
        addBack();
    }

    private void showGameDetails(String game) {
        selectedGame = game;
        beginPage("Biblioteca / Juego", "Budokai 3 HD Collection",
                "Versión Xbox 360 · juego principal de DragonLR.");
        addInfo("JUEGO SELECCIONADO", "Dragon Ball Z: Budokai 3 HD Collection (Xbox 360)");
        addCard("▶", "Iniciar juego", "El motor Android aún no está conectado al launcher", () ->
                showNotice("Iniciar juego", "El acceso está preparado visualmente. La ejecución nativa y el enlace con SDL3 todavía no están conectados."));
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
        beginPage("Entrada / Gamepad", "Controles", "Perfil de botones para mando Xbox 360 y controles táctiles.");
        addSection("Mando Xbox 360 · distribución sugerida");
        addInfo("VISTA DEL MANDO", "Y       LB       RB\nX       VIEW   MENU   B\n        A\nLT             RT");
        addInfo("STICK IZQUIERDO", "Mover al personaje · caminar y desplazarse.");
        addInfo("CRUCETA (D-PAD)", "Navegación por menús y selección de opciones.");
        addInfo("A · VERDE", "Patada / acción secundaria.");
        addInfo("B · ROJO", "Guardia / defensa.");
        addInfo("X · AZUL", "Golpe / ataque principal.");
        addInfo("Y · AMARILLO", "Ki / ataque energético.");
        addInfo("LB / RB", "Acciones auxiliares o cambio de habilidades.");
        addInfo("LT / RT", "Acciones secundarias configurables.");
        addInfo("START / BACK", "Pausa / menú y volver.");
        addSection("Perfil de entrada");
        addCard("◈", "Asignación de botones", "Cambiar las acciones asignadas al mando", this::showControlMapping);
        addCard("▣", "Controles táctiles", "Distribución y tamaño de botones en pantalla", () -> showSettingCategory("Controles táctiles", new String[]{"Distribución táctil", "Tamaño de botones", "Opacidad de botones", "Vibración"}));
        addInfo("ESTADO", "Esquema de referencia. La lectura del mando Bluetooth/USB y el envío de entradas al juego requieren completar la integración SDL3; todavía no se afirma compatibilidad funcional en el motor.");
        addCard("‹", "Volver a ajustes", "Regresar a las categorías", this::showSettings);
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
        addInfo("APLICACIÓN", "Los valores se guardan inmediatamente. Los ajustes que requieren el motor se aplicarán cuando se conecte el runtime Android.");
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
            prefs.edit().putString("iso_uri", uri.toString()).apply();
            Toast.makeText(this, "ISO guardada. El motor aún debe montar archivos mediante SAF.", Toast.LENGTH_LONG).show();
            showFiles();
        } else if (requestCode == PICK_GAME_FOLDER) {
            prefs.edit().putString("folder_uri", uri.toString()).apply();
            Toast.makeText(this, "Carpeta guardada; falta enlazarla al motor.", Toast.LENGTH_LONG).show();
            showFiles();
        }
    }

    private void showFiles() {
        beginPage("Administración", "Archivos del juego",
                "Accesos para preparar los datos necesarios.");
        addCard("▧", "Seleccionar archivo ISO", selectedFileSummary("iso_uri", "No hay ISO seleccionada"), this::pickIso);
        addCard("▤", "Carpeta de datos", selectedFileSummary("folder_uri", "No hay carpeta seleccionada"), this::pickGameFolder);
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
        addInfo("ESTADO", "La interfaz está separada del motor. SDL3, SAF, controles táctiles y ajustes nativos siguen pendientes.");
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
