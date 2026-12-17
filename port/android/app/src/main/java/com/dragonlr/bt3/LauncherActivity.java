package com.dragonlr.bt3;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.ClipboardManager;
import android.content.ClipData;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.content.pm.ActivityInfo;
import android.database.Cursor;
import android.media.AudioFormat;
import android.media.MediaCodec;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.Drawable;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.BufferedReader;
import java.io.FileInputStream;
import java.io.InputStreamReader;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.io.OutputStreamWriter;
import android.util.AtomicFile;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.ArrayList;
import java.util.List;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

public class LauncherActivity extends Activity {
    static {
        System.loadLibrary("SDL3");
        System.loadLibrary("main");
    }

    private static native byte[] nativeGetCharacterCatalog(String charactersDirectory);
    private static native void nativeStartExtraction(String root, String iso, String installName, String diagnosticPath);
    private static native String nativePollExtraction();
    private static native boolean nativeExtractionRunning();
    private static native void nativeJoinExtraction();

    private static final int NORMAL_COLOR = Color.WHITE;
    private static final int HIGHLIGHT_COLOR = Color.rgb(255, 207, 80);
    private static final int DISABLED_COLOR = Color.rgb(195, 195, 195);
    private static final long TRANSITION_OUT_DURATION = 220;
    private static final long TRANSITION_IN_DURATION = 260;

    private TextView highlightedOption;
    private FrameLayout currentMenuRoot;
    private LinearLayout currentMenuColumn;
    private Typeface launcherTypeface;
    private boolean transitioning;
    private int menuScreen = 0;
    private int activePanel = 0;
    private FrameLayout activeSidePanel;
    private boolean isoExtracting;
    private boolean dragonEnvironmentDownloadRunning;
    private LinearLayout extractionProgressView;
    private ProgressBar extractionProgressBar;
    private TextView extractionProgressLabel;
    private static final int REQUEST_IMPORT_ISO = 1401;
    private static final int REQUEST_SAVE_LOG = 1402;
    private static final int REQUEST_MOD_FILES = 1403;
    private static final int REQUEST_MOD_FOLDER = 1404;
    private int pendingModSection = 0;
    private int characterCatalogRequestId;
    private String pendingLogText = "";
    private static final String PREFS_LIBRARY = "dragonlr_iso_library";
    private static final String PREF_LIBRARY_JSON = "entries";
    private static final String PREF_SELECTED_FOLDER = "selected_folder";
    private static final String EXTRA_INSTALL_FOLDER = "dragonlr.iso.install";

    private void applyImmersiveMode() {
        Window window = getWindow();
        window.setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN,
                WindowManager.LayoutParams.FLAG_FULLSCREEN);
        window.getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams params = window.getAttributes();
            params.layoutInDisplayCutoutMode =
                    WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            window.setAttributes(params);
        }
    }

    private TextView createMenuOption(String label) {
        TextView option = new TextView(this);
        option.setText(label);
        option.setTextColor(NORMAL_COLOR);
        option.setTextSize(15);
        option.setTypeface(launcherTypeface);
        option.setLetterSpacing(0.035f);
        option.setGravity(Gravity.CENTER_VERTICAL);
        option.setPadding(dp(2), dp(6), dp(12), dp(6));
        option.setBackgroundColor(Color.TRANSPARENT);
        option.setMinHeight(dp(40));
        option.setFocusable(true);
        option.setClickable(false);
        return option;
    }

    private FrameLayout createMenuRoot(boolean showBack) {
        FrameLayout frame = new FrameLayout(this);
        frame.setBackgroundColor(Color.BLACK);

        ScrollView menuScroll = new ScrollView(this);
        menuScroll.setFillViewport(false);
        menuScroll.setClipToPadding(false);
        menuScroll.setVerticalScrollBarEnabled(false);
        menuScroll.setOverScrollMode(View.OVER_SCROLL_IF_CONTENT_SCROLLS);
        menuScroll.setDescendantFocusability(ViewGroup.FOCUS_AFTER_DESCENDANTS);
        FrameLayout.LayoutParams scrollParams = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT,
                Gravity.START | Gravity.TOP);
        frame.addView(menuScroll, scrollParams);

        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setGravity(Gravity.TOP);
        column.setPadding(dp(38), dp(96), dp(20), dp(28));
        menuScroll.addView(column, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT, ScrollView.LayoutParams.WRAP_CONTENT));
        currentMenuColumn = column;

        if (showBack) {
            TextView back = new TextView(this);
            back.setText("‹  VOLVER");
            back.setTextColor(Color.WHITE);
            back.setTextSize(13);
            back.setTypeface(launcherTypeface);
            back.setLetterSpacing(0.025f);
            back.setGravity(Gravity.CENTER);
            back.setPadding(dp(10), dp(5), dp(14), dp(5));
            back.setMinHeight(dp(38));
            back.setBackgroundColor(Color.TRANSPARENT);
            back.setClickable(true);
            back.setFocusable(true);
            back.setOnClickListener(v -> navigateBack());
            FrameLayout.LayoutParams backParams = new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.WRAP_CONTENT,
                    FrameLayout.LayoutParams.WRAP_CONTENT,
                    Gravity.TOP | Gravity.START);
            backParams.leftMargin = dp(12);
            backParams.topMargin = dp(8);
            frame.addView(back, backParams);
        }
        return frame;
    }

    private void addMenuOption(LinearLayout column, String label, boolean enabled) {
        TextView option = createMenuOption(label);
        option.setEnabled(enabled);
        option.setFocusable(enabled);
        if (!enabled) option.setTextColor(DISABLED_COLOR);

        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        if (column.getChildCount() > 0) params.topMargin = dp(1);
        column.addView(option, params);
        option.setOnClickListener(v -> {
            if (!transitioning) {
                clearHighlight();
                onOptionSelected(option);
            }
        });
        option.setOnTouchListener((view, event) -> {
            if (transitioning) return false;
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    highlightOption(option, false);
                    break;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    if (highlightedOption == option) clearHighlight();
                    break;
            }
            // Preserve normal click handling and menu navigation.
            return false;
        });
        option.setOnHoverListener((view, event) -> {
            if (transitioning) return false;
            if (event.getActionMasked() == MotionEvent.ACTION_HOVER_ENTER
                    || event.getActionMasked() == MotionEvent.ACTION_HOVER_MOVE) {
                highlightOption(option, false);
            } else if (event.getActionMasked() == MotionEvent.ACTION_HOVER_EXIT
                    && highlightedOption == option) {
                clearHighlight();
            }
            return false;
        });
    }

    private void showMainMenu() {
        FrameLayout root = createMenuRoot(false);
        addMenuOption(currentMenuColumn, "Budokai Tenkaichi 3", true);
        addMenuOption(currentMenuColumn, "Budokai 3 HD (Beta)", false);
        currentMenuRoot = root;
        menuScreen = 0;
        setContentView(root);
        applyImmersiveMode();
    }

    private void showBudokaiTenkaichi3Menu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Empezar", true);
        addMenuOption(currentMenuColumn, "Mods", true);
        addMenuOption(currentMenuColumn, "Opciones", true);
        addMenuOption(currentMenuColumn, "Avanzado", true);
        addMenuOption(currentMenuColumn, "Registro de actualización", true);
        currentMenuRoot = root;
        menuScreen = 1;
        setContentView(root);
        applyImmersiveMode();
    }

    private void showModsMenu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Mods Lua", true);
        addMenuOption(currentMenuColumn, "Texturas", true);
        addMenuOption(currentMenuColumn, "Voces", true);
        addMenuOption(currentMenuColumn, "Escenarios", true);
        addMenuOption(currentMenuColumn, "Musicas", true);
        addMenuOption(currentMenuColumn, "Personajes", true);
        addMenuOption(currentMenuColumn, "Extra", true);
        currentMenuRoot = root;
        menuScreen = 5;
        activePanel = 0;
        activeSidePanel = null;
        setContentView(root);
        applyImmersiveMode();
    }

    private void transitionToModsMenu() {
        if (transitioning || currentMenuRoot == null) return;
        transitioning = true;
        clearHighlight();
        FrameLayout outgoingRoot = currentMenuRoot;
        outgoingRoot.animate().translationX(-dp(70)).alpha(0f)
                .setDuration(TRANSITION_OUT_DURATION)
                .withEndAction(() -> {
                    showModsMenu();
                    FrameLayout incomingRoot = currentMenuRoot;
                    incomingRoot.setTranslationX(dp(70));
                    incomingRoot.setAlpha(0f);
                    incomingRoot.animate().translationX(0f).alpha(1f)
                            .setDuration(TRANSITION_IN_DURATION)
                            .withEndAction(() -> transitioning = false).start();
                }).start();
    }

    private File sharedModsDirectory() {
        File root = getExternalFilesDir(null);
        return root == null ? null : new File(new File(root, "gamedata"), "mods");
    }

    /** Read-only validated custom-character catalog. Call from a worker thread. */
    public String getCustomCharacterCatalogJson() {
        File mods = sharedModsDirectory();
        if (mods == null) return "{\"schema\":1,\"packages\":[]}";
        byte[] data = nativeGetCharacterCatalog(new File(mods, "characters").getAbsolutePath());
        return data == null ? "{\"schema\":1,\"packages\":[]}"
                : new String(data, StandardCharsets.UTF_8);
    }
    private void startDragonEnvironmentDownload(TextView status, ProgressBar progress, String ref) {
        if (dragonEnvironmentDownloadRunning) return;
        dragonEnvironmentDownloadRunning = true;
        progress.setProgress(0);
        progress.setVisibility(View.VISIBLE);
        status.setText("Descargando " + ref + "...");
        new Thread(() -> DragonEnvironmentDownloader.downloadAndInstall(this, ref,
                new DragonEnvironmentDownloader.Listener() {
            @Override
            public void onProgress(String fileName, long downloaded, long total) {
                runOnUiThread(() -> {
                    int percent = total <= 0 ? 0 : (int) Math.min(100L, downloaded * 100L / total);
                    progress.setProgress(percent);
                    status.setText(fileName + " — " + percent + "%");
                });
            }

            @Override
            public void onComplete(String version) {
                runOnUiThread(() -> {
                    dragonEnvironmentDownloadRunning = false;
                    Toast.makeText(LauncherActivity.this,
                            "Dragon Environment " + version + " instalado y verificado.",
                            Toast.LENGTH_LONG).show();
                    if (menuScreen == 5 && activePanel == 9) showModsPanel(9);
                });
            }

            @Override
            public void onError(String message) {
                runOnUiThread(() -> {
                    dragonEnvironmentDownloadRunning = false;
                    status.setText("No se pudo completar la descarga.");
                    progress.setVisibility(View.GONE);
                    Toast.makeText(LauncherActivity.this,
                            "Error al descargar Dragon Environment: " + message,
                            Toast.LENGTH_LONG).show();
                });
            }
        }), "DragonLR-Environment-Download").start();
    }

    private File songsDirectory() {
        File root = getExternalFilesDir(null);
        return root == null ? null : new File(root, "songs");
    }

    private void showModsPanel(int section) {
        if (menuScreen != 5 || currentMenuRoot == null || section < 1 || section > 9) return;
        if (activeSidePanel != null) currentMenuRoot.removeView(activeSidePanel);
        activePanel = section;
        FrameLayout panelRoot = new FrameLayout(this);
        panelRoot.setBackground(sidePanelFrameBackground());
        panelRoot.setElevation(dp(8));
        FrameLayout.LayoutParams panelParams = new FrameLayout.LayoutParams(
                (int) (getResources().getDisplayMetrics().widthPixels * 0.62f),
                FrameLayout.LayoutParams.MATCH_PARENT, Gravity.END);
        panelParams.setMargins(0, dp(22), dp(22), dp(22));
        panelRoot.setLayoutParams(panelParams);

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(false);
        scroll.setClipToPadding(false);
        scroll.setVerticalScrollBarEnabled(true);
        scroll.setOverScrollMode(View.OVER_SCROLL_IF_CONTENT_SCROLLS);
        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(26), dp(26), dp(26), dp(22));
        scroll.addView(content, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT, ScrollView.LayoutParams.WRAP_CONTENT));
        panelRoot.addView(scroll, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        String heading;
        switch (section) {
            case 1: heading = "MODS LUA"; break;
            case 2: heading = "TEXTURAS"; break;
            case 3: heading = "MODELOS"; break;
            case 4: heading = "VOCES"; break;
            case 5: heading = "ESCENARIOS"; break;
            case 6: heading = "MÚSICAS"; break;
            case 7: heading = "PERSONAJES"; break;
            default: heading = "EXTRAS"; break;
        }
        content.addView(createPanelText(heading, 23, HIGHLIGHT_COLOR),
                new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(42)));

        if (section == 8) {
            addSettingNote(content, "Módulos adicionales para ampliar la experiencia de DragonLR.");
            addImportAction(content, "DRAGON ENVIRONMENT   ›", () -> showModsPanel(9));
        } else if (section == 9) {
            addImportAction(content, "‹ VOLVER A EXTRAS", () -> showModsPanel(8));
            addSettingNote(content, "Dragon Environment");
            addSettingNote(content, "Ciclo de día y noche, clima dinámico, niebla de profundidad, iluminación solar direccional, partículas 3D y tormentas.");
            addSettingNote(content, "Las versiones se obtienen del repositorio DragonLR-Content. Si todavía no hay etiquetas publicadas, se ofrece la versión actual de desarrollo.");

            File extraDir = new File(new File(sharedModsDirectory(), "Extra"), "DragonEnvironment");
            File activeLua = new File(extraDir, "mod.lua");
            File disabledLua = new File(extraDir, "mod.lua.disabled");
            boolean installed = activeLua.isFile() || disabledLua.isFile();
            boolean extraEnabled = activeLua.isFile();
            String installedVersion = installed ? DragonEnvironmentDownloader.installedVersion(this) : "";
            addSettingNote(content, installed
                    ? "INSTALADO · " + installedVersion + (extraEnabled ? " · ACTIVADO" : " · DESACTIVADO")
                    : "NO INSTALADO");

            if (installed) {
                addImportAction(content, extraEnabled ? "DESACTIVAR MÓDULO" : "ACTIVAR MÓDULO", () -> {
                    File source = extraEnabled ? activeLua : disabledLua;
                    File destination = extraEnabled ? disabledLua : activeLua;
                    if (source.isFile() && source.renameTo(destination)) {
                        Toast.makeText(this, extraEnabled
                                ? "Dragon Environment desactivado."
                                : "Dragon Environment activado para el próximo inicio.",
                                Toast.LENGTH_SHORT).show();
                        showModsPanel(9);
                    } else {
                        Toast.makeText(this, "No se pudo cambiar el estado del módulo.", Toast.LENGTH_LONG).show();
                    }
                });
            }

            TextView versionStatus = createPanelText("Consultando versiones disponibles...", 10, NORMAL_COLOR);
            versionStatus.setPadding(dp(2), dp(8), dp(2), dp(8));
            content.addView(versionStatus, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
            ProgressBar downloadProgress = new ProgressBar(this, null,
                    android.R.attr.progressBarStyleHorizontal);
            downloadProgress.setMax(100);
            downloadProgress.setProgress(0);
            downloadProgress.setVisibility(View.GONE);
            LinearLayout.LayoutParams progressParams = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(8));
            progressParams.bottomMargin = dp(10);
            content.addView(downloadProgress, progressParams);

            if (installed) {
                addImportAction(content, "ELIMINAR DRAGON ENVIRONMENT", () -> new AlertDialog.Builder(this)
                        .setTitle("Eliminar Dragon Environment")
                        .setMessage("Se eliminarán los archivos instalados de este módulo. Los demás mods no se modificarán.")
                        .setNegativeButton("CANCELAR", null)
                        .setPositiveButton("ELIMINAR", (dialog, which) -> {
                            if (DragonEnvironmentDownloader.uninstall(this)) {
                                Toast.makeText(this, "Dragon Environment eliminado.", Toast.LENGTH_SHORT).show();
                                showModsPanel(9);
                            } else {
                                Toast.makeText(this, "No se pudo eliminar el módulo.", Toast.LENGTH_LONG).show();
                            }
                        }).show());
            }

            new Thread(() -> {
                try {
                    List<String> versions = DragonEnvironmentDownloader.availableVersions();
                    List<String> labels = new ArrayList<>();
                    for (String ref : versions) {
                        try { labels.add(DragonEnvironmentDownloader.versionLabel(ref)); }
                        catch (Exception ignored) { labels.add(ref); }
                    }
                    runOnUiThread(() -> {
                        if (menuScreen != 5 || activePanel != 9 || content.getParent() == null) return;
                        versionStatus.setText("VERSIONES DISPONIBLES");
                        for (int i = 0; i < versions.size(); i++) {
                            final String ref = versions.get(i);
                            String label = labels.get(i);
                            boolean current = installed && !installedVersion.isEmpty()
                                    && label.contains(installedVersion.replaceFirst("^v", ""));
                            addImportAction(content, (current ? "INSTALADA · " : "INSTALAR · ") + label,
                                    () -> startDragonEnvironmentDownload(versionStatus, downloadProgress, ref));
                        }
                    });
                } catch (Exception error) {
                    runOnUiThread(() -> versionStatus.setText(
                            "No se pudieron consultar las versiones. Comprueba tu conexión e inténtalo de nuevo."));
                }
            }, "DragonLR-Environment-Versions").start();
        } else {
            addModImportActions(content, section);
        }

        if (section == 8 || section == 9) {
            if (section == 9) addSettingNote(content, "El módulo se carga mediante el sistema de Mods Lua al iniciar el juego. Sus efectos se limitan a combates locales y se desactivan en sesiones en línea.");
        } else if (section == 1) {
            addSettingNote(content, "Formato aceptado: archivos .lua. El motor carga los scripts Lua y aplica su estado al iniciar el juego. F1 > Mods conserva sus ajustes internos.");
            addSettingNote(content, "Ruta: gamedata/mods");
            addLuaMods(content, sharedModsDirectory());
        } else if (section == 2) {
            addSettingNote(content, "Formato aceptado: recursos de textura en el formato binario nativo que espera cada ruta/ID de BT3 (por ejemplo, recursos internos identificados como #AMT). No se convierten imágenes PNG/JPG automáticamente; deben estar preparadas para el cargador original.");
            addSettingNote(content, "Ruta: gamedata/mods");
            addExistingFiles(content, sharedModsDirectory(), section);
        } else if (section == 3) {
            addSettingNote(content, "Formato: recursos de modelos y skins en los formatos ya implementados por DragonLR; la asignación al personaje debe ser automática.");
            addSettingNote(content, "Ruta compartida: gamedata/mods");
            addExistingFiles(content, sharedModsDirectory(), section);
        } else if (section == 4) {
            addSettingNote(content, "Formato aceptado: archivos de voz en el formato nativo que espera cada ruta/ID del juego. Esta sección no convierte MP3/WAV ni valida la extensión: el recurso debe ser compatible con el cargador original.");
            addSettingNote(content, "Ruta compartida: gamedata/mods");
            addExistingFiles(content, sharedModsDirectory(), section);
        } else if (section == 5) {
            addSettingNote(content, "Formatos aceptados: archivos de escenario .unk y manifiesto opcional maps.txt. El motor utiliza estos archivos para registrar los escenarios adicionales.");
            addSettingNote(content, "Ruta: stages");
            addStageFiles(content, stagesDirectory());
        } else if (section == 6) {
            addSettingNote(content, "Formatos: .mp3, .wav, .flac y .adx; también .m4a, que se convierte a WAV durante la importación. Las canciones nuevas se detectan al iniciar el juego.");
            addSettingNote(content, "Ruta: songs");
            addExistingFiles(content, songsDirectory(), section);
        } else if (section == 7) {
            addSettingNote(content, "Catálogo de paquetes validados mediante el mismo verificador nativo del motor. Esta vista es informativa: no selecciona personajes ni modifica partidas.");
            addSettingNote(content, "Ruta: gamedata/mods/characters");
            showCharacterCatalog(content, panelRoot);
        }
        currentMenuRoot.addView(panelRoot);
        activeSidePanel = panelRoot;
        panelRoot.setTranslationX(dp(90));
        panelRoot.setAlpha(0f);
        panelRoot.animate().translationX(0f).alpha(1f).setDuration(TRANSITION_IN_DURATION).start();
    }


    private void showCharacterCatalog(LinearLayout content, FrameLayout panelRoot) {
        TextView status = createPanelText("Preparando catálogo...", 11, Color.LTGRAY);
        status.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        status.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams statusParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        statusParams.topMargin = dp(8);
        statusParams.bottomMargin = dp(6);
        content.addView(status, statusParams);

        ProgressBar progress = new ProgressBar(this);
        progress.setIndeterminate(true);
        LinearLayout.LayoutParams progressParams = new LinearLayout.LayoutParams(dp(24), dp(24));
        progressParams.bottomMargin = dp(8);
        content.addView(progress, progressParams);

        LinearLayout results = new LinearLayout(this);
        results.setOrientation(LinearLayout.VERTICAL);
        content.addView(results, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        addImportAction(content, "ACTUALIZAR CATÁLOGO", () ->
                loadCharacterCatalog(results, content, panelRoot, status, progress));
        loadCharacterCatalog(results, content, panelRoot, status, progress);
    }

    private void loadCharacterCatalog(LinearLayout results, LinearLayout content,
                                      FrameLayout panelRoot, TextView status, ProgressBar progress) {
        final int requestId = ++characterCatalogRequestId;
        results.removeAllViews();
        status.setText("Validando paquetes y recursos...");
        progress.setVisibility(View.VISIBLE);
        new Thread(() -> {
            String catalog = null;
            String failure = null;
            try {
                catalog = getCustomCharacterCatalogJson();
            } catch (Exception error) {
                failure = "No se pudo consultar el catálogo.";
            } catch (LinkageError error) {
                failure = "El componente nativo del catálogo no está disponible.";
            }
            final String result = catalog;
            final String errorMessage = failure;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed() || menuScreen != 5 || activePanel != 7
                        || activeSidePanel != panelRoot || content.getParent() == null
                        || results.getParent() != content || requestId != characterCatalogRequestId) return;
                progress.setVisibility(View.GONE);
                if (errorMessage != null || result == null) {
                    status.setText(errorMessage != null ? errorMessage : "No se recibió el catálogo.");
                    return;
                }
                try {
                    JSONObject root = new JSONObject(result);
                    if (root.optInt("schema", -1) != 1) {
                        throw new org.json.JSONException("Unsupported catalog schema");
                    }
                    JSONArray packages = root.optJSONArray("packages");
                    if (packages == null) throw new org.json.JSONException("Missing package list");
                    status.setText("PAQUETES VALIDADOS · " + packages.length());
                    final Typeface catalogRegularTypeface =
                            Typeface.create("sans-serif", Typeface.NORMAL);
                    if (packages.length() == 0) {
                        addSettingNote(results, "No se encontraron paquetes válidos. Comprueba que cada carpeta incluya un character.json compatible.");
                        return;
                    }
                    for (int i = 0; i < packages.length(); i++) {
                        JSONObject item = packages.optJSONObject(i);
                        if (item == null) continue;
                        String name = item.optString("name", "Paquete sin nombre");
                        String packageId = item.optString("id", "sin-id");
                        String version = item.optString("version", "sin versión");
                        long runtimeId = item.optLong("runtime_id", 0L);
                        int baseId = item.optInt("base_character_id", -1);
                        int declaredAssetCount = item.optInt("assets_count", 0);
                        JSONArray assets = item.optJSONArray("assets");
                        if (assets == null) assets = new JSONArray();
                        int validAssetCount = 0;
                        for (int assetIndex = 0; assetIndex < assets.length(); assetIndex++) {
                            JSONObject asset = assets.optJSONObject(assetIndex);
                            if (asset != null && !asset.optString("path", "").isEmpty()
                                    && asset.optLong("size_bytes", -1L) >= 0L) {
                                validAssetCount++;
                            }
                        }
                        String packageDirectory = item.optString("directory", "");

                        // Stable aliases for the callbacks created below.
                        final JSONArray packageAssets = assets;
                        final int validAssetTotal = validAssetCount;

                        LinearLayout card = new LinearLayout(this);
                        card.setOrientation(LinearLayout.VERTICAL);
                        card.setPadding(dp(14), dp(10), dp(14), dp(10));
                        card.setBackground(panelBackground(Color.argb(170, 28, 31, 40), 7));
                        LinearLayout.LayoutParams cardParams = new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                        cardParams.topMargin = dp(8);
                        results.addView(card, cardParams);

                        TextView title = createPanelText(name, 15, HIGHLIGHT_COLOR);
                        title.setGravity(Gravity.CENTER_VERTICAL);
                        card.addView(title, new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

                        String runtimeLabel = String.format(java.util.Locale.US, "0x%08X", runtimeId);
                        String baseLabel = baseId >= 0
                                ? String.format(java.util.Locale.US, "0x%02X", baseId) : "no disponible";
                        TextView details = createPanelText(
                                "ID: " + packageId
                                + "\nVersión: " + version
                                + "\nID runtime: " + runtimeLabel
                                + "\nPersonaje base: " + baseLabel
                                + "\nRecursos declarados: " + declaredAssetCount
                                + "\nRecursos revalidados: " + packageAssets.length(),
                                11, Color.LTGRAY);
                        details.setTypeface(catalogRegularTypeface);
                        details.setLetterSpacing(0.01f);
                        details.setGravity(Gravity.TOP);
                        LinearLayout.LayoutParams detailParams = new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                        detailParams.topMargin = dp(5);
                        card.addView(details, detailParams);

                        LinearLayout assetList = new LinearLayout(this);
                        assetList.setOrientation(LinearLayout.VERTICAL);
                        final boolean[] assetsRendered = {false};
                        final String[][] calculatedHashes = {null};
                        final boolean[] integrityOperationRunning = {false};
                        final TextView[] baselineButtonRef = {null};
                        final java.util.concurrent.atomic.AtomicBoolean integrityCancelled =
                                new java.util.concurrent.atomic.AtomicBoolean(false);
                        card.addOnAttachStateChangeListener(new View.OnAttachStateChangeListener() {
                            @Override public void onViewAttachedToWindow(View view) { }
                            @Override public void onViewDetachedFromWindow(View view) {
                                integrityCancelled.set(true);
                            }
                        });
                        assetList.setVisibility(View.GONE);
                        LinearLayout.LayoutParams assetListParams = new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                        assetListParams.topMargin = dp(5);
                        card.addView(assetList, assetListParams);

                        TextView assetToggle = createPanelText(
                                "VER RECURSOS (" + validAssetTotal + ")  ▾",
                                11, HIGHLIGHT_COLOR);
                        assetToggle.setGravity(Gravity.CENTER);
                        assetToggle.setPadding(dp(8), dp(8), dp(8), dp(8));
                        assetToggle.setFocusable(true);
                        assetToggle.setClickable(true);
                        LinearLayout.LayoutParams toggleParams = new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, dp(38));
                        toggleParams.topMargin = dp(5);
                        card.addView(assetToggle, toggleParams);
                        assetToggle.setOnClickListener(v -> {
                            boolean expanded = assetList.getVisibility() != View.VISIBLE;
                            if (expanded && !assetsRendered[0]) {
                                for (int assetIndex = 0; assetIndex < packageAssets.length(); assetIndex++) {
                                    JSONObject asset = packageAssets.optJSONObject(assetIndex);
                                    if (asset == null) continue;
                                    String relativePath = asset.optString("path", "");
                                    long sizeBytes = asset.optLong("size_bytes", -1L);
                                    if (relativePath.isEmpty() || sizeBytes < 0L) continue;
                                    String digest = calculatedHashes[0] != null
                                            && assetIndex < calculatedHashes[0].length
                                            ? calculatedHashes[0][assetIndex] : null;
                                    TextView assetText = createPanelText(
                                            relativePath + "\n" + sizeBytes + " bytes"
                                            + (digest == null ? " · ruta y tamaño revalidados"
                                                    : "\nSHA-256: " + digest),
                                            10, Color.LTGRAY);
                                    assetText.setTypeface(catalogRegularTypeface);
                                    assetText.setGravity(Gravity.TOP);
                                    assetText.setPadding(dp(8), dp(5), dp(8), dp(5));
                                    assetList.addView(assetText, new LinearLayout.LayoutParams(
                                            LinearLayout.LayoutParams.MATCH_PARENT,
                                            LinearLayout.LayoutParams.WRAP_CONTENT));
                                }
                                assetsRendered[0] = true;
                            }
                            assetList.setVisibility(expanded ? View.VISIBLE : View.GONE);
                            assetToggle.setText(expanded
                                    ? "OCULTAR RECURSOS  ▴"
                                    : "VER RECURSOS (" + validAssetTotal + ")  ▾");
                        });

                        TextView hashStatus = createPanelText(
                                "Las huellas SHA-256 son fingerprints locales; no existe un hash de origen firmado para compararlas.",
                                9, Color.LTGRAY);
                        hashStatus.setTypeface(catalogRegularTypeface);
                        hashStatus.setPadding(dp(2), dp(5), dp(2), dp(2));
                        card.addView(hashStatus, new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
                        TextView hashButton = createPanelText("CALCULAR HUELLAS SHA-256", 11, HIGHLIGHT_COLOR);
                        hashButton.setGravity(Gravity.CENTER);
                        hashButton.setPadding(dp(8), dp(8), dp(8), dp(8));
                        hashButton.setFocusable(true);
                        hashButton.setClickable(true);
                        card.addView(hashButton, new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, dp(38)));
                        hashButton.setOnClickListener(v -> {
                            if (packageDirectory.isEmpty()) {
                                hashStatus.setText("No se recibió la ruta del paquete.");
                                return;
                            }
                            if (integrityOperationRunning[0]) return;
                            integrityOperationRunning[0] = true;
                            hashButton.setEnabled(false);
                            if (baselineButtonRef[0] != null) baselineButtonRef[0].setEnabled(false);
                            hashButton.setText("CALCULANDO SHA-256...");
                            hashStatus.setText("Leyendo recursos en segundo plano. Los archivos no se modifican.");
                            new Thread(() -> {
                                byte[] readBuffer = new byte[64 * 1024];
                                String[] hashes = new String[packageAssets.length()];
                                String hashFailureMessage = null;
                                for (int assetIndex = 0; assetIndex < packageAssets.length(); assetIndex++) {
                                    JSONObject asset = packageAssets.optJSONObject(assetIndex);
                                    if (integrityCancelled.get()) return;
                                    if (asset == null) {
                                        hashFailureMessage = "Metadatos de recurso no válidos.";
                                        continue;
                                    }
                                    hashes[assetIndex] = sha256PackageAsset(packageDirectory,
                                            asset.optString("path", ""), asset.optLong("size_bytes", -1L),
                                            integrityCancelled, readBuffer);
                                    if (integrityCancelled.get()) return;
                                    if (hashes[assetIndex] == null) {
                                        hashFailureMessage = "Uno o más recursos cambiaron, faltan o no pudieron leerse.";
                                    }
                                }
                                final String hashFailure = hashFailureMessage;
                                runOnUiThread(() -> {
                                    if (isFinishing() || isDestroyed() || menuScreen != 5 || activePanel != 7
                                            || activeSidePanel != panelRoot || card.getParent() != results) return;
                                    integrityOperationRunning[0] = false;
                                    hashButton.setEnabled(true);
                                    if (baselineButtonRef[0] != null) {
                                        baselineButtonRef[0].setEnabled(true);
                                        baselineButtonRef[0].setText("CREAR / COMPARAR REFERENCIA LOCAL");
                                    }
                                    calculatedHashes[0] = hashes;
                                    if (assetsRendered[0]) {
                                        int childIndex = 0;
                                        for (int assetIndex = 0; assetIndex < packageAssets.length(); assetIndex++) {
                                            JSONObject asset = packageAssets.optJSONObject(assetIndex);
                                            if (asset == null) continue;
                                            String path = asset.optString("path", "");
                                            long bytes = asset.optLong("size_bytes", -1L);
                                            if (path.isEmpty() || bytes < 0L) continue;
                                            TextView assetText = (TextView) assetList.getChildAt(childIndex++);
                                            String digest = assetIndex < hashes.length ? hashes[assetIndex] : null;
                                            assetText.setText(path + "\n" + bytes + " bytes"
                                                    + (digest == null ? " · SHA-256 no disponible"
                                                            : "\nSHA-256: " + digest));
                                        }
                                    }
                                    hashStatus.setText(hashFailure == null
                                            ? "Huellas calculadas. Compáralas con una referencia confiable para detectar cambios."
                                            : hashFailure);
                                    hashButton.setText("RECALCULAR HUELLAS SHA-256");
                                });
                            }, "DragonLR-Character-SHA256").start();
                        });

                        TextView baselineButton = createPanelText(
                                "CREAR / COMPARAR REFERENCIA LOCAL", 11, HIGHLIGHT_COLOR);
                        baselineButton.setGravity(Gravity.CENTER);
                        baselineButton.setPadding(dp(8), dp(8), dp(8), dp(8));
                        baselineButton.setFocusable(true);
                        baselineButton.setClickable(true);
                        LinearLayout.LayoutParams baselineParams = new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, dp(38));
                        baselineParams.topMargin = dp(4);
                        card.addView(baselineButton, baselineParams);
                        baselineButtonRef[0] = baselineButton;
                        baselineButton.setOnClickListener(v -> {
                            if (packageDirectory.isEmpty() || packageAssets.length() != declaredAssetCount) {
                                hashStatus.setText("No se puede crear una referencia con recursos incompletos.");
                                return;
                            }
                            if (integrityOperationRunning[0]) return;
                            integrityOperationRunning[0] = true;
                            baselineButton.setEnabled(false);
                            hashButton.setEnabled(false);
                            baselineButton.setText("COMPROBANDO ARCHIVOS...");
                            new Thread(() -> {
                                byte[] readBuffer = new byte[64 * 1024];
                                JSONObject current = new JSONObject();
                                JSONArray entries = new JSONArray();
                                String baselineFailureMessage = null;
                                try {
                                    current.put("schema", 1);
                                    current.put("package_id", packageId);
                                    current.put("package_version", version);
                                    current.put("assets", entries);
                                    for (int assetIndex = 0; assetIndex < packageAssets.length(); assetIndex++) {
                                        JSONObject asset = packageAssets.optJSONObject(assetIndex);
                                        if (integrityCancelled.get()) return;
                                        if (asset == null) {
                                            baselineFailureMessage = "Metadatos incompletos; no se creó ninguna referencia.";
                                            break;
                                        }
                                        String relativePath = asset.optString("path", "");
                                        long sizeBytes = asset.optLong("size_bytes", -1L);
                                        String digest = sha256PackageAsset(packageDirectory, relativePath, sizeBytes,
                                                integrityCancelled, readBuffer);
                                        if (integrityCancelled.get()) return;
                                        if (digest == null) {
                                            baselineFailureMessage = "Un recurso falta, cambió de tamaño o no pudo leerse.";
                                            break;
                                        }
                                        JSONObject entry = new JSONObject();
                                        entry.put("path", relativePath);
                                        entry.put("size_bytes", sizeBytes);
                                        entry.put("sha256", digest);
                                        entries.put(entry);
                                    }
                                } catch (org.json.JSONException error) {
                                    baselineFailureMessage = "No se pudo preparar la referencia local.";
                                }
                                if (integrityCancelled.get()) return;
                                final String problem = baselineFailureMessage;
                                final String snapshot = current.toString();
                                final String prefKey = characterBaselineKey(packageDirectory, packageId, version);
                                SharedPreferences preferences = getSharedPreferences(
                                        "dragonlr_character_integrity", MODE_PRIVATE);
                                String saved = preferences.getString(prefKey, null);
                                JSONObject previous = null;
                                if (problem == null && saved != null) {
                                    try { previous = new JSONObject(saved); }
                                    catch (org.json.JSONException ignored) { previous = null; }
                                }
                                final JSONObject oldBaseline = previous;
                                runOnUiThread(() -> {
                                    if (isFinishing() || isDestroyed() || menuScreen != 5 || activePanel != 7
                                            || activeSidePanel != panelRoot || card.getParent() != results) return;
                                    integrityOperationRunning[0] = false;
                                    baselineButton.setEnabled(true);
                                    hashButton.setEnabled(true);
                                    baselineButton.setText("CREAR / COMPARAR REFERENCIA LOCAL");
                                    if (problem != null) {
                                        hashStatus.setText(problem);
                                        return;
                                    }
                                    if (oldBaseline == null) {
                                        new AlertDialog.Builder(LauncherActivity.this)
                                                .setTitle("Crear referencia local")
                                                .setMessage("Se guardarán las huellas actuales de este paquete en los datos privados de la aplicación. Esta referencia representa tu aceptación local; no es una firma oficial ni demuestra el origen del paquete.")
                                                .setNegativeButton("Cancelar", (dialog, which) ->
                                                        hashStatus.setText("No se guardó ninguna referencia."))
                                                .setPositiveButton("Guardar", (dialog, which) -> {
                                                    getSharedPreferences("dragonlr_character_integrity", MODE_PRIVATE)
                                                            .edit().putString(prefKey, snapshot).apply();
                                                    hashStatus.setText("Referencia local guardada para la versión " + version + ".");
                                                }).show();
                                        return;
                                    }
                                    JSONArray oldEntries = oldBaseline.optJSONArray("assets");
                                    JSONArray newEntries = null;
                                    try { newEntries = new JSONObject(snapshot).optJSONArray("assets"); }
                                    catch (org.json.JSONException ignored) { }
                                    if (oldBaseline.optInt("schema", -1) != 1
                                            || !packageId.equals(oldBaseline.optString("package_id", ""))
                                            || !version.equals(oldBaseline.optString("package_version", ""))
                                            || oldEntries == null || newEntries == null
                                            || oldEntries.length() != newEntries.length()) {
                                        hashStatus.setText("La referencia guardada no coincide con esta versión o estructura. No se comparó.");
                                        return;
                                    }
                                    int changed = 0;
                                    for (int index = 0; index < newEntries.length(); index++) {
                                        JSONObject now = newEntries.optJSONObject(index);
                                        JSONObject before = oldEntries.optJSONObject(index);
                                        if (now == null || before == null
                                                || !now.optString("path", "").equals(before.optString("path", ""))
                                                || now.optLong("size_bytes", -1L) != before.optLong("size_bytes", -2L)
                                                || !now.optString("sha256", "").equals(before.optString("sha256", "!"))) {
                                            changed++;
                                        }
                                    }
                                    hashStatus.setText(changed == 0
                                            ? "Sin diferencias respecto a la referencia local guardada."
                                            : changed + " recurso(s) difieren de la referencia local. Revisa el paquete antes de aceptarlo.");
                                });
                            }, "DragonLR-Character-Integrity").start();
                        });

                        if (packageAssets.length() != declaredAssetCount) {
                            addSettingNote(card, "Aviso: no todos los recursos declarados pudieron revalidarse. Actualiza el catálogo y revisa el paquete.");
                        }
                    }
                } catch (org.json.JSONException error) {
                    status.setText("El catálogo recibido no tiene un formato válido.");
                }
            });
        }, "DragonLR-Character-Catalog").start();
    }

    private String sha256PackageAsset(String packageDirectory, String relativePath, long expectedSize,
                                       java.util.concurrent.atomic.AtomicBoolean cancelled, byte[] buffer) {
        if (cancelled.get() || relativePath == null || relativePath.isEmpty()
                || expectedSize < 0L || buffer == null || buffer.length == 0) return null;
        try {
            File root = new File(packageDirectory).getCanonicalFile();
            File target = new File(root, relativePath).getCanonicalFile();
            String rootPath = root.getPath();
            String targetPath = target.getPath();
            if (!targetPath.startsWith(rootPath + File.separator)
                    || !target.isFile() || target.length() != expectedSize) return null;
            MessageDigest digest = MessageDigest.getInstance("SHA-256");
            long total = 0L;
            try (InputStream input = new FileInputStream(target)) {
                int count;
                while (!cancelled.get() && (count = input.read(buffer)) != -1) {
                    total += count;
                    if (total > expectedSize) return null;
                    digest.update(buffer, 0, count);
                }
            }
            if (cancelled.get() || total != expectedSize || target.length() != expectedSize) return null;
            byte[] bytes = digest.digest();
            char[] hex = "0123456789abcdef".toCharArray();
            StringBuilder result = new StringBuilder(bytes.length * 2);
            for (byte value : bytes) {
                int v = value & 0xff;
                result.append(hex[v >>> 4]).append(hex[v & 0x0f]);
            }
            return result.toString();
        } catch (Exception ignored) {
            return null;
        }
    }

    private String characterBaselineKey(String packageDirectory, String packageId, String version) {
        try {
            MessageDigest digest = MessageDigest.getInstance("SHA-256");
            String identity = new File(packageDirectory).getCanonicalPath()
                    + "\n" + packageId + "\n" + version;
            byte[] bytes = digest.digest(identity.getBytes(StandardCharsets.UTF_8));
            StringBuilder key = new StringBuilder("package_");
            char[] hex = "0123456789abcdef".toCharArray();
            for (byte value : bytes) {
                int v = value & 0xff;
                key.append(hex[v >>> 4]).append(hex[v & 0x0f]);
            }
            return key.toString();
        } catch (Exception error) {
            return "package_invalid_identity";
        }
    }

    private void addModImportActions(LinearLayout content, int section) {
        // Ambas modalidades están disponibles en todas las categorías:
        // archivos sueltos o una carpeta raíz con toda su estructura.
        if (section == 7) {
            addImportAction(content, "AÑADIR PAQUETE (.PAK)", () -> openModFilePicker(section));
            addImportAction(content, "AÑADIR PAQUETE (CARPETA RAÍZ)", () -> openModFolderPicker(section));
            addSettingNote(content, "Se aceptan .pak basados en ZIP que contengan character.json y sus recursos, o la carpeta raíz del personaje.");
            addSettingNote(content, "Los .pak propietarios de otros motores/juegos requieren un extractor específico.");
        } else {
            addImportAction(content, "AÑADIR ARCHIVO(S)", () -> openModFilePicker(section));
            addImportAction(content, "AÑADIR CARPETA COMPLETA", () -> openModFolderPicker(section));
            if (section == 1) addSettingNote(content, "Para un Mod Lua completo, selecciona la carpeta raíz que contiene mod.lua. También puedes añadir archivos .lua individuales.");
            else addSettingNote(content, "Puedes importar archivos individuales o seleccionar la carpeta raíz del mod para conservar su estructura interna.");
        }
    }

    private void addImportAction(LinearLayout content, String label, Runnable action) {
        TextView button = createPanelText(label, 13, HIGHLIGHT_COLOR);
        button.setGravity(Gravity.CENTER);
        button.setPadding(dp(12), dp(10), dp(12), dp(10));
        button.setBackground(panelBackground(Color.argb(190, 28, 31, 40), 7));
        button.setFocusable(true);
        button.setClickable(true);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.bottomMargin = dp(8);
        content.addView(button, params);
        button.setOnClickListener(v -> action.run());
    }

    private void openModFilePicker(int section) {
        pendingModSection = section;
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        picker.addCategory(Intent.CATEGORY_OPENABLE);
        picker.setType("*/*");
        picker.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(picker, REQUEST_MOD_FILES);
    }

    private void openModFolderPicker(int section) {
        pendingModSection = section;
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(picker, REQUEST_MOD_FOLDER);
    }

    private File modImportDirectory(int section) {
        if (section >= 1 && section <= 4) return sharedModsDirectory();
        if (section == 5) return stagesDirectory();
        if (section == 6) return songsDirectory();
        if (section == 7) {
            File mods = sharedModsDirectory();
            return mods == null ? null : new File(mods, "characters");
        }
        if (section == 8) {
            File mods = sharedModsDirectory();
            return mods == null ? null : new File(mods, "Extra");
        }
        return null;
    }

    private String modSectionName(int section) {
        switch (section) {
            case 1: return "Mods Lua";
            case 2: return "Texturas";
            case 3: return "Modelos";
            case 4: return "Voces";
            case 5: return "Escenarios";
            case 6: return "Músicas";
            case 7: return "Personajes";
            case 8: return "Extra";
            default: return "Mods";
        }
    }

    private boolean isAllowedModFile(String name, int section) {
        String lower = name.toLowerCase(java.util.Locale.ROOT);
        if (section == 1) return lower.endsWith(".lua");
        if (section == 5) return lower.endsWith(".unk") || lower.equals("maps.txt");
        if (section == 6) return isSupportedSong(lower) || lower.endsWith(".m4a");
        if (section == 7) return lower.endsWith(".pak");
        return section >= 2 && section <= 4;
    }

    private File uniqueDestination(File directory, String name) throws java.io.IOException {
        String safe = new File(name).getName();
        if (safe.isEmpty() || safe.equals(".") || safe.equals("..")) throw new java.io.IOException("Nombre de archivo no válido.");
        File candidate = new File(directory, safe);
        if (!candidate.exists()) return candidate;
        int dot = safe.lastIndexOf('.');
        String base = dot > 0 ? safe.substring(0, dot) : safe;
        String extension = dot > 0 ? safe.substring(dot) : "";
        int suffix = 2;
        do { candidate = new File(directory, base + " (" + suffix++ + ")" + extension); }
        while (candidate.exists());
        return candidate;
    }

    private void importSelectedModFiles(List<Uri> uris, int section) {
        File destination = modImportDirectory(section);
        if (destination == null) {
            Toast.makeText(this, "No se pudo determinar la carpeta de destino.", Toast.LENGTH_LONG).show();
            return;
        }
        Toast.makeText(this, "Importando " + modSectionName(section) + "...", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            int imported = 0;
            String failure = null;
            try {
                if (!destination.exists() && !destination.mkdirs()) throw new java.io.IOException("No se pudo crear la carpeta de destino.");
                for (Uri uri : uris) {
                    String name = normalizeSongImportName(uri, displayName(uri), section);
                    if (section == 7 && name.toLowerCase(java.util.Locale.ROOT).endsWith(".pak")) {
                        importPakCharacter(uri, name, destination);
                        imported++;
                        continue;
                    }
                    if (!isAllowedModFile(name, section)) continue;
                    if (section == 6) {
                        importSongUri(uri, name, destination);
                        imported++;
                        continue;
                    }
                    File outputFile;
                    if (section == 1) {
                        String modName = name.substring(0, name.length() - 4);
                        File modFolder = uniqueDestination(destination, modName);
                        if (!modFolder.mkdirs()) throw new java.io.IOException("No se pudo crear la carpeta del Mod Lua.");
                        outputFile = new File(modFolder, "mod.lua");
                    } else {
                        outputFile = uniqueDestination(destination, name);
                    }
                    try (InputStream input = getContentResolver().openInputStream(uri);
                         FileOutputStream output = new FileOutputStream(outputFile)) {
                        if (input == null) throw new java.io.IOException("No se pudo leer " + name);
                        byte[] buffer = new byte[65536];
                        int count;
                        while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
                        output.getFD().sync();
                    }
                    imported++;
                }
            } catch (Exception error) {
                failure = error.getMessage() == null ? "Error de lectura." : error.getMessage();
            }
            final int count = imported;
            final String errorText = failure;
            runOnUiThread(() -> {
                if (count > 0) Toast.makeText(this, count + " archivo(s) importado(s).", Toast.LENGTH_LONG).show();
                else Toast.makeText(this, errorText == null ? "No se encontraron archivos compatibles para esta sección." : "Error al importar: " + errorText, Toast.LENGTH_LONG).show();
                if (menuScreen == 5) showModsPanel(section);
            });
        }, "DragonLR-Mod-File-Import").start();
    }

    /*
     * .pak support is intentionally limited to ZIP-container packages. The extension
     * alone does not identify a format: proprietary Unreal/game PAK variants are rejected
     * until their specific index/compression/encryption format is implemented.
     */
    private void importPakCharacter(Uri uri, String archiveName, File destination) throws Exception {
        File staging = new File(destination, ".pak-import-" + System.nanoTime());
        if (!staging.mkdirs()) throw new java.io.IOException("No se pudo crear el área temporal del paquete.");
        try {
            int entries = 0;
            long totalBytes = 0L;
            byte[] buffer = new byte[65536];
            InputStream raw = getContentResolver().openInputStream(uri);
            if (raw == null) throw new java.io.IOException("No se pudo abrir " + archiveName);
            try (ZipInputStream zip = new ZipInputStream(raw)) {
                ZipEntry entry;
                while ((entry = zip.getNextEntry()) != null) {
                    if (++entries > 4096) throw new java.io.IOException("El .pak supera el límite de 4096 elementos.");
                    String entryName = entry.getName();
                    if (entryName == null || entryName.isEmpty()
                            || entryName.indexOf(0) >= 0) {
                        throw new java.io.IOException("El .pak contiene una ruta vacía o no válida.");
                    }
                    String normalized = entryName.replace('\\', '/');
                    if (normalized.startsWith("/") || normalized.matches("^[A-Za-z]:.*")) {
                        throw new java.io.IOException("El .pak contiene una ruta absoluta.");
                    }
                    String[] parts = normalized.split("/");
                    for (String part : parts) {
                        if (part.equals("..") || part.equals(".")) {
                            throw new java.io.IOException("El .pak intenta salir de su carpeta.");
                        }
                    }
                    File output = new File(staging, normalized);
                    if (output.exists() && !entry.isDirectory()) {
                        throw new java.io.IOException("El .pak contiene rutas duplicadas.");
                    }
                    String rootPath = staging.getCanonicalPath() + File.separator;
                    String outputPath = output.getCanonicalPath();
                    if (!outputPath.startsWith(rootPath) && !outputPath.equals(staging.getCanonicalPath())) {
                        throw new java.io.IOException("Ruta insegura dentro del .pak.");
                    }
                    if (entry.isDirectory()) {
                        if (!output.isDirectory() && !output.mkdirs()) {
                            throw new java.io.IOException("No se pudo crear una carpeta del .pak.");
                        }
                    } else {
                        File parent = output.getParentFile();
                        if (parent == null || (!parent.isDirectory() && !parent.mkdirs())) {
                            throw new java.io.IOException("No se pudo crear la carpeta de un recurso.");
                        }
                        long fileBytes = 0L;
                        try (FileOutputStream stream = new FileOutputStream(output)) {
                            int read;
                            while ((read = zip.read(buffer)) != -1) {
                                fileBytes += read;
                                totalBytes += read;
                                if (fileBytes > 128L * 1024L * 1024L
                                        || totalBytes > 512L * 1024L * 1024L) {
                                    throw new java.io.IOException("El .pak supera los límites de extracción (128 MB por archivo / 512 MB total).");
                                }
                                stream.write(buffer, 0, read);
                            }
                            stream.getFD().sync();
                        }
                    }
                    zip.closeEntry();
                }
            } catch (java.util.zip.ZipException invalidArchive) {
                throw new java.io.IOException("Este .pak no es un contenedor ZIP compatible. Su formato requiere un extractor específico.");
            }

            File packageRoot = null;
            if (new File(staging, "character.json").isFile()) {
                packageRoot = staging;
            } else {
                File[] children = staging.listFiles();
                if (children != null) {
                    for (File child : children) {
                        if (child.isDirectory() && new File(child, "character.json").isFile()) {
                            if (packageRoot != null) {
                                throw new java.io.IOException("El .pak contiene más de un paquete de personaje.");
                            }
                            packageRoot = child;
                        }
                    }
                }
            }
            if (packageRoot == null) {
                throw new java.io.IOException("El .pak no contiene character.json en la raíz ni en una única carpeta raíz.");
            }

            String baseName = archiveName.replaceFirst("(?i)\\.pak$", "");
            File target = uniqueDestination(destination, baseName);
            if (!packageRoot.renameTo(target)) {
                throw new java.io.IOException("No se pudo instalar el paquete extraído.");
            }
        } finally {
            deleteRecursively(staging);
        }
    }

    private void importModFolder(Uri treeUri, int section) {
        File destination = modImportDirectory(section);
        if (destination == null) {
            Toast.makeText(this, "No se pudo determinar la carpeta de destino.", Toast.LENGTH_LONG).show();
            return;
        }
        Toast.makeText(this, "Importando carpeta de " + modSectionName(section) + "...", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            int[] imported = {0};
            String failure = null;
            try {
                if (!destination.exists() && !destination.mkdirs()) throw new java.io.IOException("No se pudo crear la carpeta de destino.");
                String rootId = DocumentsContract.getTreeDocumentId(treeUri);
                Uri rootDocument = DocumentsContract.buildDocumentUriUsingTree(treeUri, rootId);
                File target = uniqueDestination(destination, queryDocumentName(rootDocument));
                if (!target.mkdirs()) throw new java.io.IOException("No se pudo crear la carpeta del mod.");
                copySafDirectory(treeUri, rootId, target, section, 0, imported);
                if (imported[0] == 0) {
                    deleteRecursively(target);
                    throw new java.io.IOException("La carpeta no contiene archivos compatibles para esta sección.");
                }
            } catch (Exception error) {
                failure = error.getMessage() == null ? "Error al leer la carpeta." : error.getMessage();
            }
            final int count = imported[0];
            final String errorText = failure;
            runOnUiThread(() -> {
                if (count > 0) Toast.makeText(this, count + " archivo(s) importado(s) desde la carpeta.", Toast.LENGTH_LONG).show();
                else Toast.makeText(this, "No se pudo importar la carpeta: " + errorText, Toast.LENGTH_LONG).show();
                if (menuScreen == 5) showModsPanel(section);
            });
        }, "DragonLR-Mod-Folder-Import").start();
    }

    private void copySafDirectory(Uri treeUri, String documentId, File destination,
                                  int section, int depth, int[] imported) throws Exception {
        if (depth > 20 || imported[0] >= 5000) throw new java.io.IOException("La carpeta supera el límite de seguridad de importación.");
        Uri childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, documentId);
        try (Cursor cursor = getContentResolver().query(childrenUri,
                new String[] { DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                        DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                        DocumentsContract.Document.COLUMN_MIME_TYPE }, null, null, null)) {
            if (cursor == null) throw new java.io.IOException("No se pudo leer el contenido de la carpeta.");
            while (cursor.moveToNext()) {
                String childId = cursor.getString(0);
                String name = cursor.getString(1);
                String mime = cursor.getString(2);
                if (name == null || name.isEmpty() || name.equals(".") || name.equals("..")) continue;
                File child = new File(destination, new File(name).getName());
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(mime)) {
                    if (!child.exists() && !child.mkdirs()) throw new java.io.IOException("No se pudo crear " + name);
                    copySafDirectory(treeUri, childId, child, section, depth + 1, imported);
                } else {
                    // No filtrar por extensión: las carpetas de mods pueden incluir manifiestos y recursos auxiliares.
                    Uri fileUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, childId);
                    name = normalizeSongImportName(fileUri, name, section);
                    child = new File(destination, new File(name).getName());
                    if (section == 6 && name.toLowerCase(java.util.Locale.ROOT).endsWith(".m4a")) {
                        importSongUri(fileUri, name, destination);
                        imported[0]++;
                        continue;
                    }
                    if (child.exists()) child = uniqueDestination(destination, name);
                    try (InputStream input = getContentResolver().openInputStream(fileUri);
                         FileOutputStream output = new FileOutputStream(child)) {
                        if (input == null) throw new java.io.IOException("No se pudo leer " + name);
                        byte[] buffer = new byte[65536];
                        int count;
                        while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
                        output.getFD().sync();
                    }
                    imported[0]++;
                }
            }
        }
    }

    private String queryDocumentName(Uri documentUri) {
        try (Cursor cursor = getContentResolver().query(documentUri,
                new String[] { DocumentsContract.Document.COLUMN_DISPLAY_NAME }, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                String name = cursor.getString(0);
                if (name != null && !name.trim().isEmpty()) return new File(name).getName();
            }
        } catch (Exception ignored) { }
        return "Mod importado";
    }

    private File stagesDirectory() {
        File root = getExternalFilesDir(null);
        if (root == null) return null;
        File nearby = new File(root, "stages");
        if (nearby.isDirectory()) return nearby;
        return new File(new File(root, "gamedata"), "stages");
    }

    private File disabledModsDirectory(int section) {
        File root = getExternalFilesDir(null);
        if (root == null) return null;
        String folder = section == 1 ? "lua"
                : section >= 2 && section <= 4 ? "replacements"
                : section == 5 ? "stages" : "songs";
        return new File(new File(root, ".dragonlr-disabled"), folder);
    }

    private boolean isLuaModEnabled(String folder) {
        File root = getExternalFilesDir(null);
        if (root == null) return false;
        File settings = new File(root, "bt3_mods.txt");
        if (!settings.isFile()) return false;
        try (BufferedReader reader = new BufferedReader(
                new InputStreamReader(new FileInputStream(settings), "UTF-8"))) {
            String line;
            while ((line = reader.readLine()) != null) {
                int equals = line.indexOf('=');
                if (equals > 0 && line.substring(0, equals).trim().equals(folder)) {
                    return Double.parseDouble(line.substring(equals + 1).trim()) != 0.0;
                }
            }
        } catch (Exception error) {
            DiagnosticsManager.record("No se pudo leer el estado del Mod Lua: " + error.getMessage());
        }
        return false;
    }

    private void writeLuaModEnabled(String folder, boolean enabled) throws Exception {
        if (folder == null || folder.isEmpty() || folder.indexOf('=') >= 0
                || folder.indexOf('\n') >= 0 || folder.indexOf('\r') >= 0) {
            throw new java.io.IOException("El nombre de este Mod Lua no es compatible con la configuración del motor.");
        }
        File root = getExternalFilesDir(null);
        if (root == null) throw new java.io.IOException("No se puede acceder al almacenamiento de la app.");
        File settings = new File(root, "bt3_mods.txt");
        List<String> lines = new ArrayList<>();
        boolean replaced = false;
        if (settings.isFile()) {
            try (BufferedReader reader = new BufferedReader(
                    new InputStreamReader(new FileInputStream(settings), "UTF-8"))) {
                String line;
                while ((line = reader.readLine()) != null) {
                    int equals = line.indexOf('=');
                    String key = equals > 0 ? line.substring(0, equals).trim() : "";
                    if (key.equals(folder)) {
                        if (!replaced) lines.add(folder + "=" + (enabled ? "1" : "0"));
                        replaced = true;
                    } else {
                        lines.add(line);
                    }
                }
            }
        }
        if (!replaced) lines.add(folder + "=" + (enabled ? "1" : "0"));
        AtomicFile atomic = new AtomicFile(settings);
        FileOutputStream output = null;
        try {
            output = atomic.startWrite();
            OutputStreamWriter writer = new OutputStreamWriter(output, "UTF-8");
            for (String line : lines) {
                writer.write(line);
                writer.write("\n");
            }
            writer.flush();
            atomic.finishWrite(output);
        } catch (Exception error) {
            if (output != null) atomic.failWrite(output);
            throw error;
        }
    }

    private void removeLuaModSettings(String folder) {
        File root = getExternalFilesDir(null);
        if (root == null) return;
        File settings = new File(root, "bt3_mods.txt");
        if (!settings.isFile()) return;
        List<String> lines = new ArrayList<>();
        try (BufferedReader reader = new BufferedReader(
                new InputStreamReader(new FileInputStream(settings), "UTF-8"))) {
            String line;
            while ((line = reader.readLine()) != null) {
                int equals = line.indexOf('=');
                String key = equals > 0 ? line.substring(0, equals).trim() : "";
                if (!key.equals(folder) && !key.startsWith(folder + ".")) lines.add(line);
            }
            AtomicFile atomic = new AtomicFile(settings);
            FileOutputStream output = atomic.startWrite();
            try {
                OutputStreamWriter writer = new OutputStreamWriter(output, "UTF-8");
                for (String settingLine : lines) {
                    writer.write(settingLine);
                    writer.write("\n");
                }
                writer.flush();
                atomic.finishWrite(output);
            } catch (Exception error) {
                atomic.failWrite(output);
                throw error;
            }
        } catch (Exception error) {
            DiagnosticsManager.record("No se pudo limpiar la configuración del Mod Lua: " + error.getMessage());
        }
    }

    private File resolveManagedPath(File base, String relative) throws Exception {
        if (base == null || relative == null || relative.isEmpty()) {
            throw new java.io.IOException("Ruta de mod no válida.");
        }
        File canonicalBase = base.getCanonicalFile();
        File target = new File(canonicalBase, relative).getCanonicalFile();
        String prefix = canonicalBase.getPath() + File.separator;
        if (!target.getPath().startsWith(prefix)) {
            throw new java.io.IOException("La ruta del mod sale de su carpeta permitida.");
        }
        return target;
    }

    private void toggleManagedFile(int section, String relative, boolean currentlyActive) {
        File activeRoot = section >= 1 && section <= 4 ? sharedModsDirectory()
                : section == 5 ? stagesDirectory() : songsDirectory();
        File disabledRoot = disabledModsDirectory(section);
        try {
            File from = resolveManagedPath(currentlyActive ? activeRoot : disabledRoot, relative);
            File to = resolveManagedPath(currentlyActive ? disabledRoot : activeRoot, relative);
            if (!from.exists()) throw new java.io.IOException("El archivo ya no existe.");
            if (to.exists()) throw new java.io.IOException("Ya existe un archivo con ese nombre en el destino.");
            File parent = to.getParentFile();
            if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
                throw new java.io.IOException("No se pudo preparar la carpeta de destino.");
            }
            if (!from.renameTo(to)) throw new java.io.IOException("Android no pudo mover el archivo.");
            Toast.makeText(this, currentlyActive ? "Contenido desactivado." : "Contenido activado.",
                    Toast.LENGTH_SHORT).show();
            showModsPanel(section);
        } catch (Exception error) {
            Toast.makeText(this, "No se pudo cambiar el estado: " + error.getMessage(),
                    Toast.LENGTH_LONG).show();
        }
    }

    private void confirmDeleteManaged(int section, File target, String label, String luaFolder) {
        new AlertDialog.Builder(this)
                .setTitle("Eliminar contenido")
                .setMessage("¿Eliminar definitivamente \"" + label + "\"? Esta acción no se puede deshacer.")
                .setNegativeButton("CANCELAR", null)
                .setPositiveButton("ELIMINAR", (dialog, which) -> {
                    try {
                        File allowedRoot = section == 1 ? sharedModsDirectory()
                                : section >= 2 && section <= 4 ? sharedModsDirectory()
                                : section == 5 ? stagesDirectory() : songsDirectory();
                        File disabledRoot = disabledModsDirectory(section);
                        String allowed = target.getCanonicalPath();
                        if (allowedRoot == null || disabledRoot == null) {
                            throw new java.io.IOException("No se puede acceder a la carpeta de mods.");
                        }
                        String activePrefix = allowedRoot.getCanonicalPath() + File.separator;
                        String disabledPrefix = disabledRoot.getCanonicalPath() + File.separator;
                        if (!allowed.startsWith(activePrefix) && !allowed.startsWith(disabledPrefix)) {
                            throw new java.io.IOException("La ruta no pertenece a la biblioteca de mods.");
                        }
                        deleteRecursively(target);
                        if (target.exists()) throw new java.io.IOException("No se pudo eliminar el contenido.");
                        if (luaFolder != null) removeLuaModSettings(luaFolder);
                        Toast.makeText(this, "Contenido eliminado.", Toast.LENGTH_SHORT).show();
                        showModsPanel(section);
                    } catch (Exception error) {
                        Toast.makeText(this, "No se pudo eliminar: " + error.getMessage(),
                                Toast.LENGTH_LONG).show();
                    }
                }).show();
    }

    private void addManagedRow(LinearLayout content, String label, String action,
                               Runnable onAction, Runnable onDelete) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(4), dp(5), dp(4), dp(5));
        TextView name = createPanelText(label, 10, NORMAL_COLOR);
        name.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        name.setMaxLines(3);
        row.addView(name, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        TextView toggle = createPanelText(action, 10, HIGHLIGHT_COLOR);
        toggle.setGravity(Gravity.CENTER);
        toggle.setPadding(dp(7), dp(7), dp(7), dp(7));
        toggle.setFocusable(true);
        toggle.setClickable(true);
        toggle.setOnClickListener(v -> onAction.run());
        row.addView(toggle, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        TextView remove = createPanelText("ELIMINAR", 10, Color.rgb(255, 120, 120));
        remove.setGravity(Gravity.CENTER);
        remove.setPadding(dp(7), dp(7), dp(3), dp(7));
        remove.setFocusable(true);
        remove.setClickable(true);
        remove.setOnClickListener(v -> onDelete.run());
        row.addView(remove, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        content.addView(row, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
    }

    private void addLuaMods(LinearLayout content, File directory) {
        if (directory == null || !directory.isDirectory()) {
            addSettingNote(content, "Todavía no hay carpetas de Mods Lua instaladas.");
            return;
        }
        File[] entries = directory.listFiles();
        if (entries == null) {
            addSettingNote(content, "No se pudo leer la carpeta de Mods Lua.");
            return;
        }
        java.util.Arrays.sort(entries, (a, b) -> a.getName().compareToIgnoreCase(b.getName()));
        int count = 0;
        for (File entry : entries) {
            if (entry.isDirectory() && new File(entry, "mod.lua").isFile()) {
                String folder = entry.getName();
                boolean enabled = isLuaModEnabled(folder);
                addManagedRow(content, folder, enabled ? "DESACTIVAR" : "ACTIVAR",
                        () -> {
                            try {
                                writeLuaModEnabled(folder, !enabled);
                                Toast.makeText(this, enabled ? "Mod Lua desactivado." : "Mod Lua activado para el próximo inicio.",
                                        Toast.LENGTH_LONG).show();
                                showModsPanel(1);
                            } catch (Exception error) {
                                Toast.makeText(this, "No se pudo cambiar el estado: " + error.getMessage(),
                                        Toast.LENGTH_LONG).show();
                            }
                        },
                        () -> confirmDeleteManaged(1, entry, folder, folder));
                count++;
                if (count >= 100) break;
            }
        }
        if (count == 0) addSettingNote(content, "Todavía no hay Mods Lua instalados.");
        else if (count >= 100) addSettingNote(content, "Se muestran los primeros 100 mods.");
    }


    private void addStageFiles(LinearLayout content, File directory) {
        addSettingNote(content, "ACTIVOS");
        int count = addManagedFilesFromDirectory(content, directory, 5, false);
        addSettingNote(content, "DESACTIVADOS");
        count += addManagedFilesFromDirectory(content, disabledModsDirectory(5), 5, true);
        if (count == 0) addSettingNote(content, "Todavía no hay escenarios añadidos.");
        File manifest = directory == null ? null : new File(directory, "maps.txt");
        if (manifest != null && manifest.isFile()) addSettingNote(content, "Manifiesto detectado: maps.txt");
    }

    private int addManagedFilesFromDirectory(LinearLayout content, File base, int section, boolean disabled) {
        if (base == null || !base.isDirectory()) return 0;
        List<String> files = new ArrayList<>();
        collectManagedFiles(base, base, files, section, 0);
        int shown = 0;
        for (String relative : files) {
            try {
                File entry = resolveManagedPath(base, relative);
                addManagedRow(content, relative, disabled ? "ACTIVAR" : "DESACTIVAR",
                        () -> toggleManagedFile(section, relative, !disabled),
                        () -> confirmDeleteManaged(section, entry, relative, null));
                shown++;
                if (shown >= 100) break;
            } catch (Exception error) {
                DiagnosticsManager.record("Se omitió una ruta de mod no válida: " + error.getMessage());
            }
        }
        if (shown >= 100) addSettingNote(content, "Se muestran los primeros 100 archivos.");
        return shown;
    }

    private void addExistingFiles(LinearLayout content, File directory, int section) {
        String empty = section == 6 ? "Todavía no hay canciones añadidas."
                : "Todavía no hay archivos de reemplazo instalados.";
        addSettingNote(content, "ACTIVOS");
        int count = addManagedFilesFromDirectory(content, directory, section, false);
        addSettingNote(content, "DESACTIVADOS");
        count += addManagedFilesFromDirectory(content, disabledModsDirectory(section), section, true);
        if (count == 0) addSettingNote(content, empty);
    }

    private void collectManagedFiles(File base, File current, List<String> files,
                                     int section, int depth) {
        if (depth > 12 || files.size() >= 100) return;
        File[] entries = current.listFiles();
        if (entries == null) return;
        java.util.Arrays.sort(entries, (a, b) -> a.getName().compareToIgnoreCase(b.getName()));
        for (File entry : entries) {
            if (files.size() >= 100) return;
            if (entry.isDirectory()) {
                if (section >= 2 && section <= 4
                        && new File(entry, "mod.lua").isFile()) continue;
                if (section == 5) continue; // The stage loader scans .unk files at the root.
                collectManagedFiles(base, entry, files, section, depth + 1);
            } else if (entry.isFile()) {
                String lower = entry.getName().toLowerCase(java.util.Locale.ROOT);
                boolean accepted = section >= 2 && section <= 4
                        || section == 5 && lower.endsWith(".unk")
                        || section == 6 && isSupportedSong(lower);
                if (accepted) {
                    String relative = base.toURI().relativize(entry.toURI()).getPath();
                    files.add(relative.isEmpty() ? entry.getName() : relative);
                }
            }
        }
    }

    private boolean isSupportedSong(String name) {
        String lower = name.toLowerCase(java.util.Locale.ROOT);
        return lower.endsWith(".mp3") || lower.endsWith(".wav")
                || lower.endsWith(".flac") || lower.endsWith(".adx");
    }

    /*
     * Some Android document providers expose a MIME type but omit the filename extension.
     * Keep the import filter reliable by deriving a known song suffix from that MIME type.
     */
    private String normalizeSongImportName(Uri uri, String name, int section) {
        if (section != 6 || isSupportedSong(name)) return name;
        String mime = getContentResolver().getType(uri);
        if (mime == null) return name;
        String lower = mime.toLowerCase(java.util.Locale.ROOT);
        if ("audio/mpeg".equals(lower) || "audio/mp3".equals(lower)) return name + ".mp3";
        if ("audio/mp4".equals(lower) || "audio/x-m4a".equals(lower)) return name + ".m4a";
        if ("audio/wav".equals(lower) || "audio/x-wav".equals(lower)) return name + ".wav";
        if ("audio/flac".equals(lower) || "audio/x-flac".equals(lower)) return name + ".flac";
        if ("audio/vnd.dlna.adts".equals(lower)) return name + ".aac";
        return name;
    }

    /*
     * M4A is a container, not a codec. Decode its audio track with Android's platform decoder
     * and store PCM16 WAV, which the existing miniaudio path already supports.
     */
    private void importSongUri(Uri uri, String name, File destination) throws Exception {
        String lower = name.toLowerCase(java.util.Locale.ROOT);
        if (!lower.endsWith(".m4a")) {
            File output = uniqueDestination(destination, name);
            try (InputStream input = getContentResolver().openInputStream(uri);
                 FileOutputStream stream = new FileOutputStream(output)) {
                if (input == null) throw new java.io.IOException("No se pudo leer " + name);
                byte[] buffer = new byte[65536];
                int count;
                while ((count = input.read(buffer)) != -1) stream.write(buffer, 0, count);
                stream.getFD().sync();
            }
            return;
        }

        File staged = File.createTempFile("dragonlr-song-", ".m4a", getCacheDir());
        try {
            try (InputStream input = getContentResolver().openInputStream(uri);
                 FileOutputStream stream = new FileOutputStream(staged)) {
                if (input == null) throw new java.io.IOException("No se pudo leer " + name);
                byte[] buffer = new byte[65536];
                int count;
                while ((count = input.read(buffer)) != -1) stream.write(buffer, 0, count);
                stream.getFD().sync();
            }
            String base = name.substring(0, name.length() - 4);
            File wav = uniqueDestination(destination, base + ".wav");
            decodeM4aToWav(staged, wav);
        } finally {
            staged.delete();
        }
    }

    private void decodeM4aToWav(File input, File output) throws Exception {
        MediaExtractor extractor = new MediaExtractor();
        MediaCodec decoder = null;
        boolean decoderStarted = false;
        boolean success = false;
        long dataBytes = 0;
        int sampleRate = 0;
        int channels = 0;
        FileOutputStream wav = null;
        try {
            extractor.setDataSource(input.getAbsolutePath());
            int audioTrack = -1;
            MediaFormat sourceFormat = null;
            for (int i = 0; i < extractor.getTrackCount(); i++) {
                MediaFormat candidate = extractor.getTrackFormat(i);
                String mime = candidate.getString(MediaFormat.KEY_MIME);
                if (mime != null && mime.startsWith("audio/")) {
                    audioTrack = i;
                    sourceFormat = candidate;
                    break;
                }
            }
            if (audioTrack < 0 || sourceFormat == null) {
                throw new java.io.IOException("El M4A no contiene una pista de audio compatible.");
            }
            String mime = sourceFormat.getString(MediaFormat.KEY_MIME);
            decoder = MediaCodec.createDecoderByType(mime);
            decoder.configure(sourceFormat, null, null, 0);
            decoder.start();
            decoderStarted = true;

            wav = new FileOutputStream(output);
            FileChannel channel = wav.getChannel();
            writeWavHeader(channel, 0, 0, 0);

            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            boolean inputDone = false;
            boolean outputDone = false;
            while (!outputDone) {
                if (!inputDone) {
                    int inputIndex = decoder.dequeueInputBuffer(10000);
                    if (inputIndex >= 0) {
                        ByteBuffer inputBuffer = decoder.getInputBuffer(inputIndex);
                        if (inputBuffer == null) throw new java.io.IOException("No se pudo acceder al búfer del decodificador.");
                        inputBuffer.clear();
                        int size = extractor.readSampleData(inputBuffer, 0);
                        if (size < 0) {
                            decoder.queueInputBuffer(inputIndex, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM);
                            inputDone = true;
                        } else {
                            long presentationTime = extractor.getSampleTime();
                            decoder.queueInputBuffer(inputIndex, 0, size, presentationTime, 0);
                            extractor.advance();
                        }
                    }
                }

                int outputIndex = decoder.dequeueOutputBuffer(info, 10000);
                if (outputIndex == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    MediaFormat decoded = decoder.getOutputFormat();
                    sampleRate = decoded.getInteger(MediaFormat.KEY_SAMPLE_RATE);
                    channels = decoded.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
                    int encoding = decoded.containsKey(MediaFormat.KEY_PCM_ENCODING)
                            ? decoded.getInteger(MediaFormat.KEY_PCM_ENCODING)
                            : AudioFormat.ENCODING_PCM_16BIT;
                    if (encoding != AudioFormat.ENCODING_PCM_16BIT || sampleRate <= 0 || channels < 1 || channels > 2) {
                        throw new java.io.IOException("El M4A usa una salida PCM no compatible (se requiere PCM16 mono o estéreo).");
                    }
                } else if (outputIndex >= 0) {
                    ByteBuffer outputBuffer = decoder.getOutputBuffer(outputIndex);
                    if (info.size > 0) {
                        if (outputBuffer == null || sampleRate <= 0 || channels <= 0) {
                            throw new java.io.IOException("El decodificador M4A no entregó un formato PCM válido.");
                        }
                        if (dataBytes + info.size > 0xFFFFFFFFL - 36L) {
                            throw new java.io.IOException("El M4A convertido supera el límite del formato WAV.");
                        }
                        outputBuffer.position(info.offset);
                        outputBuffer.limit(info.offset + info.size);
                        while (outputBuffer.hasRemaining()) dataBytes += channel.write(outputBuffer);
                    }
                    boolean end = (info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0;
                    decoder.releaseOutputBuffer(outputIndex, false);
                    if (end) outputDone = true;
                }
            }
            if (dataBytes == 0 || sampleRate == 0 || channels == 0) {
                throw new java.io.IOException("No se pudo decodificar la pista de audio del M4A.");
            }
            writeWavHeader(channel, sampleRate, channels, dataBytes);
            channel.force(true);
            success = true;
        } finally {
            if (decoder != null) {
                if (decoderStarted) {
                    try { decoder.stop(); } catch (Exception ignored) { }
                }
                decoder.release();
            }
            extractor.release();
            if (wav != null) wav.close();
            if (!success) output.delete();
        }
    }

    private void writeWavHeader(FileChannel channel, int sampleRate, int channels, long dataBytes)
            throws java.io.IOException {
        ByteBuffer header = ByteBuffer.allocate(44).order(ByteOrder.LITTLE_ENDIAN);
        header.put(new byte[] {'R','I','F','F'});
        header.putInt((int) (36 + dataBytes));
        header.put(new byte[] {'W','A','V','E','f','m','t',' '});
        header.putInt(16);
        header.putShort((short) 1);
        header.putShort((short) channels);
        header.putInt(sampleRate);
        header.putInt(sampleRate * channels * 2);
        header.putShort((short) (channels * 2));
        header.putShort((short) 16);
        header.put(new byte[] {'d','a','t','a'});
        header.putInt((int) dataBytes);
        header.flip();
        channel.position(0);
        while (header.hasRemaining()) channel.write(header);
    }

    private void showEmpezarMenu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Jugar", true);
        addMenuOption(currentMenuColumn, "Biblioteca", true);
        addMenuOption(currentMenuColumn, "DLC's (Pruebas)", true);
        addMenuOption(currentMenuColumn, "Gameplay", true);
        addMenuOption(currentMenuColumn, "Misc", true);
        currentMenuRoot = root;
        menuScreen = 2;
        activePanel = 0;
        activeSidePanel = null;
        setContentView(root);
        applyImmersiveMode();
    }

    private void showDlcTestsMenu() {
        FrameLayout root = createMenuRoot(true);
        TextView heading = createPanelText("DLC's (PRUEBAS)", 23, HIGHLIGHT_COLOR);
        currentMenuColumn.addView(heading, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(42)));
        TextView note = createPanelText(
                "Área experimental del framework DLC. La integración de personajes y contenido jugable todavía está en desarrollo.",
                13, Color.LTGRAY);
        note.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        note.setPadding(0, dp(8), dp(18), dp(8));
        currentMenuColumn.addView(note, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        currentMenuRoot = root;
        menuScreen = 6;
        activePanel = 0;
        activeSidePanel = null;
        setContentView(root);
        applyImmersiveMode();
    }

    private GradientDrawable panelBackground(int color, float radius) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(color);
        drawable.setCornerRadius(dp(radius));
        drawable.setStroke(dp(1), Color.argb(105, 255, 255, 255));
        return drawable;
    }

    private GradientDrawable sidePanelFrameBackground() {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(Color.argb(226, 8, 10, 17));
        drawable.setCornerRadius(dp(16));
        drawable.setStroke(dp(1), Color.argb(150, 255, 190, 65));
        return drawable;
    }

    private TextView createPanelText(String value, int size, int color) {
        TextView text = new TextView(this);
        text.setText(value);
        text.setTextColor(color);
        text.setTextSize(size);
        text.setTypeface(launcherTypeface);
        text.setLetterSpacing(0.025f);
        text.setGravity(Gravity.CENTER_VERTICAL);
        return text;
    }

    private void addPanelAction(LinearLayout content, String label, boolean enabled, Runnable callback) {
        TextView action = createPanelText(label, 15, enabled ? NORMAL_COLOR : DISABLED_COLOR);
        action.setPadding(dp(16), dp(8), dp(16), dp(8));
        action.setMinHeight(dp(48));
        action.setBackgroundColor(Color.TRANSPARENT);
        action.setEnabled(enabled);
        action.setFocusable(enabled);
        action.setClickable(enabled);
        if (enabled) {
            action.setOnTouchListener((view, event) -> {
                switch (event.getActionMasked()) {
                    case MotionEvent.ACTION_DOWN:
                        action.setShadowLayer(dp(9), 0, 0, Color.rgb(255, 183, 35));
                        view.animate().scaleX(1.015f).scaleY(1.015f).alpha(0.86f).setDuration(90).start();
                        break;
                    case MotionEvent.ACTION_UP:
                    case MotionEvent.ACTION_CANCEL:
                        action.setShadowLayer(0, 0, 0, Color.TRANSPARENT);
                        view.animate().scaleX(1f).scaleY(1f).alpha(1f).setDuration(90).start();
                        break;
                }
                return false;
            });
        }
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(10);
        content.addView(action, params);
        if (enabled && callback != null) {
            action.setOnClickListener(v -> callback.run());
        }
    }

    private void showSidePanel(int panel) {
        if (transitioning || (menuScreen != 2 && menuScreen != 3) || panel < 1 || panel > 6) return;
        if (activePanel == panel && activeSidePanel != null) return;
        if (activeSidePanel != null) {
            activeSidePanel.animate().cancel();
            currentMenuRoot.removeView(activeSidePanel);
        }

        activePanel = panel;
        FrameLayout panelRoot = new FrameLayout(this);
        panelRoot.setBackground(sidePanelFrameBackground());
        panelRoot.setElevation(dp(8));
        FrameLayout.LayoutParams panelParams = new FrameLayout.LayoutParams(
                (int) (getResources().getDisplayMetrics().widthPixels * 0.62f),
                FrameLayout.LayoutParams.MATCH_PARENT, Gravity.END);
        panelParams.setMargins(0, dp(22), dp(22), dp(22));
        panelRoot.setLayoutParams(panelParams);

        ScrollView panelScroll = new ScrollView(this);
        panelScroll.setFillViewport(false);
        panelScroll.setClipToPadding(false);
        panelScroll.setVerticalScrollBarEnabled(true);
        panelScroll.setOverScrollMode(View.OVER_SCROLL_IF_CONTENT_SCROLLS);

        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setGravity(Gravity.TOP);
        content.setPadding(dp(26), dp(26), dp(26), dp(22));
        panelScroll.addView(content, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT, ScrollView.LayoutParams.WRAP_CONTENT));
        panelRoot.addView(panelScroll, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        String panelTitle = panel == 1 ? "JUGAR" : panel == 2 ? "BIBLIOTECA" : panel == 3 ? "INFO" : panel == 4 ? "DEBUG" : panel == 5 ? "HISTORIAL" : "MISC";
        TextView title = createPanelText(panelTitle, 23, HIGHLIGHT_COLOR);
        content.addView(title, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(42)));

        TextView subtitle = createPanelText(
                panel == 1
                        ? "Inicia Budokai Tenkaichi 3 con la ISO seleccionada."
                        : panel == 2
                        ? "Administra las imágenes ISO de tu biblioteca."
                        : panel == 3
                        ? "Información técnica del dispositivo."
                        : panel == 4
                        ? "Diagnóstico y métricas disponibles."
                        : panel == 5
                        ? "Registros de sesiones y errores guardados."
                        : "Ajustes de inicio compartidos con el motor y el menú del juego.",
                12, Color.rgb(210, 210, 210));
        subtitle.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        subtitle.setLetterSpacing(0.01f);
        LinearLayout.LayoutParams subtitleParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        subtitleParams.topMargin = dp(5);
        content.addView(subtitle, subtitleParams);

        if (panel == 1) {
            addPanelAction(content, "JUGAR", true, this::launchSelectedGame);
            TextView note = createPanelText(
                    "La partida utilizará la instalación que esté seleccionada en Biblioteca.",
                    11, Color.LTGRAY);
            note.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
            LinearLayout.LayoutParams noteParams = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            noteParams.topMargin = dp(14);
            content.addView(note, noteParams);
        } else if (panel == 2) {
            addPanelAction(content, "IMPORTAR ISO", true, this::openIsoPicker);
            TextView section = createPanelText("ISO IMPORTADAS", 14, HIGHLIGHT_COLOR);
            LinearLayout.LayoutParams sectionParams = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(42));
            sectionParams.topMargin = dp(18);
            content.addView(section, sectionParams);

            JSONArray entries = readLibrary();
            if (entries.length() == 0) {
                TextView empty = createPanelText("Todavía no hay ISO en la biblioteca.", 12, Color.LTGRAY);
                empty.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
                empty.setGravity(Gravity.CENTER);
                empty.setPadding(dp(12), dp(18), dp(12), dp(18));
                empty.setBackground(panelBackground(Color.argb(35, 255, 255, 255), 8));
                content.addView(empty, new LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT, dp(76)));
            } else {
                String selectedFolder = libraryPrefs().getString(PREF_SELECTED_FOLDER, "");
                for (int i = 0; i < entries.length(); i++) {
                    JSONObject entry = entries.optJSONObject(i);
                    if (entry == null) continue;
                    String name = entry.optString("name", "ISO");
                    String folder = entry.optString("folder", "");
                    boolean selected = folder.equals(selectedFolder);
                    addPanelAction(content, (selected ? "✓  " : "") + name
                            + (selected ? "  · SELECCIONADA" : ""), true,
                            () -> selectLibraryEntry(folder));
                    addPanelAction(content, "ELIMINAR ISO", false,
                            () -> confirmDeleteLibraryEntry(name, folder));
                }
            }

            TextView hint = createPanelText(
                    "Las ISO compatibles (USA: SLUS-21678) aparecerán aquí para que puedas elegir cuál utilizar.",
                    11, Color.LTGRAY);
            hint.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
            LinearLayout.LayoutParams hintParams = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            hintParams.topMargin = dp(12);
            content.addView(hint, hintParams);
        } else if (panel == 3) {
            addPanelAction(content, "COPIAR INFORMACION", true,
                    () -> copyText("Información del dispositivo", DiagnosticsManager.deviceInfo(this)));
            addPanelAction(content, "ACTUALIZAR INFORMACION", true,
                    () -> refreshSidePanel(3));
            TextView info = createPanelText(DiagnosticsManager.deviceInfo(this), 12, Color.LTGRAY);
            info.setTypeface(Typeface.create("monospace", Typeface.NORMAL));
            content.addView(info, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        } else if (panel == 4) {
            addPanelAction(content, "DIAGNOSTICO DEL JUEGO", true,
                    this::showDiagnosticReport);
            addPanelAction(content, "ACTUALIZAR DATOS", true,
                    () -> refreshSidePanel(4));
            addPanelAction(content, "ABRIR HISTORIAL", true,
                    () -> showSidePanel(5));
            TextView debug = createPanelText(buildDebugReport(),
                    12, Color.LTGRAY);
            debug.setTypeface(Typeface.create("monospace", Typeface.NORMAL));
            content.addView(debug, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        } else if (panel == 5) {
            addPanelAction(content, "ACTUALIZAR HISTORIAL", true,
                    () -> refreshSidePanel(5));
            DiagnosticsManager.importNativeLog(this);
            File[] logs = DiagnosticsManager.listLogs(this);
            if (logs.length == 0) {
                TextView empty = createPanelText("Todavía no hay registros guardados.", 12, Color.LTGRAY);
                content.addView(empty);
            } else {
                for (File log : logs) {
                    String label = log.getName() + "  ·  "
                            + android.text.format.DateFormat.format("dd/MM/yyyy HH:mm", log.lastModified());
                    addPanelAction(content, label, true, () -> showLogActions(log));
                }
            }
        } else if (panel == 6) {
            addSettingNote(content, "Estos ajustes se guardan en bt3_settings.txt y se comparten con Misc dentro del juego. Se aplican al iniciar una partida.");
            addMiscEngineToggle(content, "Skip Logo", "skip_logos");
            addMiscEngineToggle(content, "Skip Video", "skip_intro");
            addMiscEngineToggle(content, "Skip Copyright", "skip_copyright");
        }

        currentMenuRoot.addView(panelRoot);
        activeSidePanel = panelRoot;
        panelRoot.setTranslationX(dp(90));
        panelRoot.setAlpha(0f);
        panelRoot.animate().translationX(0f).alpha(1f)
                .setDuration(TRANSITION_IN_DURATION).start();
    }



    private static final String PREFS_GAME_SETTINGS = "dragonlr_game_settings";

    private File engineSettingsFile() {
        File root = getExternalFilesDir(null);
        return root == null ? null : new File(root, "bt3_settings.txt");
    }

    private Map<String, String> readEngineSettings() {
        Map<String, String> values = new LinkedHashMap<>();
        File file = engineSettingsFile();
        if (file == null || !file.isFile()) return values;
        try (java.io.BufferedReader reader = new java.io.BufferedReader(new java.io.FileReader(file))) {
            String line;
            while ((line = reader.readLine()) != null) {
                int equals = line.indexOf('=');
                if (equals <= 0) continue;
                values.put(line.substring(0, equals).trim(), line.substring(equals + 1).trim());
            }
        } catch (Exception error) {
            DiagnosticsManager.record("No se pudieron leer los ajustes nativos: " + error.getMessage());
        }
        return values;
    }

    private int engineSetting(String key, int fallback) {
        String value = readEngineSettings().get(key);
        if (value == null) return fallback;
        try { return Integer.parseInt(value); }
        catch (NumberFormatException ignored) { return fallback; }
    }

    private void saveEngineSetting(String key, int value) {
        Map<String, String> values = readEngineSettings();
        values.put(key, Integer.toString(value));
        writeEngineSettings(values);
    }

    private void saveEngineTextSetting(String key, String value) {
        Map<String, String> values = readEngineSettings();
        String quote = String.valueOf((char) 34);
        values.put(key, quote + value.replace(quote, "'").replace('\n', ' ') + quote);
        writeEngineSettings(values);
    }

    private void writeEngineSettings(Map<String, String> values) {
        File file = engineSettingsFile();
        if (file == null) {
            Toast.makeText(this, "No se pudo acceder al almacenamiento de ajustes.", Toast.LENGTH_LONG).show();
            return;
        }
        File temp = new File(file.getParentFile(), file.getName() + ".tmp");
        try {
            StringBuilder data = new StringBuilder();
            for (Map.Entry<String, String> entry : values.entrySet()) {
                data.append(entry.getKey()).append('=').append(entry.getValue()).append('\n');
            }
            try (FileOutputStream output = new FileOutputStream(temp)) {
                output.write(data.toString().getBytes("UTF-8"));
                output.getFD().sync();
            }
            if (file.exists() && !file.delete()) throw new java.io.IOException("No se pudo reemplazar el archivo");
            if (!temp.renameTo(file)) throw new java.io.IOException("No se pudo guardar el archivo");
            Toast.makeText(this, "Ajuste guardado. Se aplicará al iniciar el juego.", Toast.LENGTH_SHORT).show();
        } catch (Exception error) {
            temp.delete();
            DiagnosticsManager.record("Error guardando ajustes: " + error.getMessage());
            Toast.makeText(this, "No se pudo guardar el ajuste.", Toast.LENGTH_LONG).show();
        }
    }

    private void addSettingNote(LinearLayout content, String message) {
        TextView note = createPanelText(message, 11, Color.LTGRAY);
        note.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        note.setGravity(Gravity.TOP);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(8);
        params.bottomMargin = dp(10);
        content.addView(note, params);
    }

    private void addEngineSlider(LinearLayout content, String label, String key,
                                 int fallback, int min, int max, String suffix) {
        int initial = Math.max(min, Math.min(max, engineSetting(key, fallback)));
        TextView value = createPanelText(label + " · " + initial + suffix, 14, NORMAL_COLOR);
        LinearLayout.LayoutParams titleParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(30));
        titleParams.topMargin = dp(14);
        content.addView(value, titleParams);
        SeekBar slider = new SeekBar(this);
        slider.setMax(max - min);
        slider.setProgress(initial - min);
        slider.setProgressTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        slider.setThumbTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        content.addView(slider, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(36)));
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            int selected = initial;
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                selected = min + progress;
                value.setText(label + " · " + selected + suffix);
            }
            @Override public void onStartTrackingTouch(SeekBar bar) { }
            @Override public void onStopTrackingTouch(SeekBar bar) {
                if (selected != initial) saveEngineSetting(key, selected);
            }
        });
    }

    private static final int[] INTERNAL_RESOLUTION_Q = {
            1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
            20, 24, 28, 32
    };

    private String internalResolutionLabel(int quarterScale) {
        if (quarterScale % 4 == 0) return (quarterScale / 4) + "x";
        return String.format(java.util.Locale.US, "%.2fx", quarterScale / 4.0);
    }

    private void saveInternalResolution(int quarterScale) {
        Map<String, String> values = readEngineSettings();
        values.put("scale_q", Integer.toString(quarterScale));
        // Keep the legacy whole-number setting usable by older builds.
        values.put("scale", Integer.toString(Math.max(1, quarterScale / 4)));
        writeEngineSettings(values);
    }

    private void addInternalResolutionSlider(LinearLayout content) {
        int legacyScale = Math.max(1, Math.min(8, engineSetting("scale", 1)));
        int savedQuarterScale = engineSetting("scale_q", legacyScale * 4);
        int initialIndex = 0;
        int nearestDistance = Integer.MAX_VALUE;
        for (int i = 0; i < INTERNAL_RESOLUTION_Q.length; i++) {
            int distance = Math.abs(INTERNAL_RESOLUTION_Q[i] - savedQuarterScale);
            if (distance < nearestDistance) {
                nearestDistance = distance;
                initialIndex = i;
            }
        }

        final int initial = INTERNAL_RESOLUTION_Q[initialIndex];
        TextView value = createPanelText("Resolución interna · " + internalResolutionLabel(initial), 14, NORMAL_COLOR);
        LinearLayout.LayoutParams titleParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(30));
        titleParams.topMargin = dp(14);
        content.addView(value, titleParams);

        SeekBar slider = new SeekBar(this);
        slider.setMax(INTERNAL_RESOLUTION_Q.length - 1);
        slider.setProgress(initialIndex);
        slider.setProgressTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        slider.setThumbTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        content.addView(slider, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(36)));
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            int selected = initial;
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                int index = Math.max(0, Math.min(INTERNAL_RESOLUTION_Q.length - 1, progress));
                selected = INTERNAL_RESOLUTION_Q[index];
                value.setText("Resolución interna · " + internalResolutionLabel(selected));
            }
            @Override public void onStartTrackingTouch(SeekBar bar) { }
            @Override public void onStopTrackingTouch(SeekBar bar) {
                if (selected != initial) saveInternalResolution(selected);
            }
        });
    }

    private void addMiscEngineToggle(LinearLayout content, String label, String key) {
        int initial = engineSetting(key, 0);
        addPanelAction(content, label + " · " + (initial != 0 ? "ACTIVADO" : "DESACTIVADO"), true, () -> {
            int next = engineSetting(key, 0) == 0 ? 1 : 0;
            saveEngineSetting(key, next);
            refreshSidePanel(6);
        });
    }

    private void addEngineToggle(LinearLayout content, String label, String key, int fallback) {
        boolean initial = engineSetting(key, fallback) != 0;
        addPanelAction(content, label + " · " + (initial ? "ACTIVADO" : "DESACTIVADO"), true, () -> {
            int next = engineSetting(key, fallback) == 0 ? 1 : 0;
            saveEngineSetting(key, next);
            showSettingsPanel(activePanel);
        });
    }

    private void addEngineChoice(LinearLayout content, String label, String key, int fallback,
                                 int[] values, String[] names) {
        addSettingNote(content, label);
        int current = engineSetting(key, fallback);
        for (int i = 0; i < values.length; i++) {
            final int selected = values[i];
            final String name = names[i];
            addPanelAction(content, (current == selected ? "✓  " : "") + name, true, () -> {
                saveEngineSetting(key, selected);
                showSettingsPanel(activePanel);
            });
        }
    }

    private void addEngineBitToggle(LinearLayout content, String label, int bit) {
        int flags = engineSetting("fx_off", 0);
        boolean enabled = (flags & bit) == 0;
        addPanelAction(content, label + " · " + (enabled ? "ACTIVADO" : "DESACTIVADO"), true, () -> {
            int next = engineSetting("fx_off", 0);
            next = (next & bit) == 0 ? (next | bit) : (next & ~bit);
            saveEngineSetting("fx_off", next);
            showSettingsPanel(activePanel);
        });
    }

    private void addMenuLayoutOptions(LinearLayout content) {
        addSettingNote(content, "Presentación de los menús");
        int wide = engineSetting("menus_wide", 0);
        int fourThree = engineSetting("menus_43", 0);
        int current = wide != 0 ? 2 : fourThree != 0 ? 1 : 0;
        String[] names = {"Estirados", "Proporción 4:3", "Panorámicos (beta)"};
        for (int i = 0; i < names.length; i++) {
            final int choice = i;
            addPanelAction(content, (current == i ? "✓  " : "") + names[i], true, () -> {
                saveEngineSetting("menus_43", choice == 1 ? 1 : 0);
                saveEngineSetting("menus_wide", choice == 2 ? 1 : 0);
                showSettingsPanel(activePanel);
            });
        }
    }

    private void addPreferenceToggle(LinearLayout content, String label, String key, boolean fallback) {
        android.content.SharedPreferences prefs = getSharedPreferences(PREFS_GAME_SETTINGS, MODE_PRIVATE);
        boolean initial = prefs.getBoolean(key, fallback);
        addPanelAction(content, label + " · " + (initial ? "ACTIVADO" : "DESACTIVADO"), true, () -> {
            boolean next = !prefs.getBoolean(key, fallback);
            prefs.edit().putBoolean(key, next).apply();
            showSettingsPanel(activePanel);
        });
    }

    private void addTouchStyleChoice(LinearLayout content) {
        android.content.SharedPreferences prefs = getSharedPreferences(PREFS_GAME_SETTINGS, MODE_PRIVATE);
        int saved = prefs.getInt("touch_style", TouchControls.STYLE_CLASSIC);
        int style = saved >= 0 && saved < TouchControls.STYLE_NAMES.length ? saved : TouchControls.STYLE_CLASSIC;
        addPanelAction(content, "Estilo de controles · " + TouchControls.STYLE_NAMES[style], true, () -> {
            prefs.edit().putInt("touch_style", (style + 1) % TouchControls.STYLE_NAMES.length).apply();
            showSettingsPanel(activePanel);
        });
    }

    private void addPreferenceSlider(LinearLayout content, String label, String key,
                                     int fallback, int min, int max, String suffix) {
        android.content.SharedPreferences prefs = getSharedPreferences(PREFS_GAME_SETTINGS, MODE_PRIVATE);
        int initial = Math.max(min, Math.min(max, prefs.getInt(key, fallback)));
        TextView value = createPanelText(label + " · " + initial + suffix, 14, NORMAL_COLOR);
        LinearLayout.LayoutParams titleParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(30));
        titleParams.topMargin = dp(14);
        content.addView(value, titleParams);
        SeekBar slider = new SeekBar(this);
        slider.setMax(max - min);
        slider.setProgress(initial - min);
        slider.setProgressTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        slider.setThumbTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        content.addView(slider, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(36)));
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            int selected = initial;
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                selected = min + progress;
                value.setText(label + " · " + selected + suffix);
            }
            @Override public void onStartTrackingTouch(SeekBar bar) { }
            @Override public void onStopTrackingTouch(SeekBar bar) {
                prefs.edit().putInt(key, selected).apply();
            }
        });
    }

    private File selectedGameDataDirectory() {
        JSONObject selected = selectedLibraryEntry();
        if (selected == null) return null;
        String folder = selected.optString("folder", "");
        File internal = new File(new File(getFilesDir(), "gamedata"), folder);
        if (new File(internal, ".installed").isFile()) return internal;
        File external = getExternalFilesDir(null);
        return external == null ? null : new File(new File(external, "gamedata"), folder);
    }

    private List<String[]> availableUiLanguages() {
        List<String[]> languages = new ArrayList<>();
        File gameData = selectedGameDataDirectory();
        if (gameData == null) return languages;
        File directory = new File(new File(gameData, "translations"), "ui");
        File[] files = directory.listFiles((dir, name) -> name.toLowerCase(java.util.Locale.ROOT).endsWith(".json"));
        if (files == null) return languages;
        for (File file : files) {
            try {
                byte[] bytes = java.nio.file.Files.readAllBytes(file.toPath());
                JSONObject json = new JSONObject(new String(bytes, "UTF-8"));
                String locale = json.optString("locale", "");
                String name = json.optString("name", "");
                if (!locale.isEmpty() && !name.isEmpty() && json.has("labels")) {
                    languages.add(new String[] {locale, name});
                }
            } catch (Exception ignored) { }
        }
        return languages;
    }

    private void addAspectOptions(LinearLayout content) {
        addSettingNote(content, "Relación de aspecto");
        int current = engineSetting("aspect_milli", 1333);
        int[] values = {1333, 1600, 1778, 2389, 3556};
        String[] names = {"4:3 · Original", "16:10", "16:9 · Panorámica", "21:9 · Ultrapanorámica", "32:9 · Super ultrapanorámica"};
        for (int i = 0; i < values.length; i++) {
            final int aspect = values[i];
            final String name = names[i];
            addPanelAction(content, (current == aspect ? "✓  " : "") + name, true, () -> {
                saveEngineSetting("aspect_milli", aspect);
                showSettingsPanel(1);
            });
        }
    }

    private void showSettingsPanel(int category) {
        if ((menuScreen != 4 && !(menuScreen == 2 && category == 8))
                || category < 1 || category > 8 || currentMenuRoot == null) return;
        if (activeSidePanel != null) currentMenuRoot.removeView(activeSidePanel);
        activePanel = category;
        FrameLayout panelRoot = new FrameLayout(this);
        panelRoot.setBackground(sidePanelFrameBackground());
        panelRoot.setElevation(dp(8));
        FrameLayout.LayoutParams panelParams = new FrameLayout.LayoutParams(
                (int) (getResources().getDisplayMetrics().widthPixels * 0.62f),
                FrameLayout.LayoutParams.MATCH_PARENT, Gravity.END);
        panelParams.setMargins(0, dp(22), dp(22), dp(22));
        panelRoot.setLayoutParams(panelParams);

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(false);
        scroll.setClipToPadding(false);
        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(26), dp(26), dp(26), dp(22));
        scroll.addView(content, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT, ScrollView.LayoutParams.WRAP_CONTENT));
        panelRoot.addView(scroll, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        String title = category == 1 ? "PANTALLA" : category == 2 ? "EFECTOS"
                : category == 3 ? "SONIDO" : category == 4 ? "CONTROLES"
                : category == 5 ? "RENDIMIENTO" : category == 6 ? "INTERFAZ"
                : category == 7 ? "IDIOMA" : "GAMEPLAY";
        String subtitle = category == 1 ? "Resolución, calidad visual de escenarios, proporción y sincronización."
                : category == 2 ? "Activa, desactiva y ajusta los efectos gráficos del juego."
                : category == 3 ? "Controla por separado cada grupo de sonido."
                : category == 4 ? "Personaliza los controles táctiles de la pantalla."
                : category == 5 ? "Ajustes para equilibrar fluidez y calidad visual."
                : category == 6 ? "Configura el HUD, los menús y los elementos de la interfaz."
                : category == 7 ? "Selecciona un idioma instalado para los textos del juego."
                : "Opciones que modifican los controles y la experiencia de juego.";
        content.addView(createPanelText(title, 23, HIGHLIGHT_COLOR),
                new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(42)));
        addSettingNote(content, subtitle);

        if (category == 1) {
            addInternalResolutionSlider(content);
            addSettingNote(content, "1x = 512 × 448 (resolución original). De 0.25x a 4x hay pasos de 0.25x; después se conservan 5x, 6x, 7x y 8x. Las escalas inferiores a 1x reducen la resolución interna.");
            addEngineSlider(content, "Calidad de escenarios", "stage_quality", 100, 0, 100, "%");
            addSettingNote(content, "100% conserva los escenarios originales. Al bajar el nivel se simplifican progresivamente las texturas, elementos animados y capas visuales; 0% aplica un aspecto más plano y tipo plástico. No modifica colisiones ni funcionamiento de objetos.");
            addAspectOptions(content);
            addEngineToggle(content, "Filtrado 2D suave", "smooth_2d", 1);
            addEngineToggle(content, "Sincronización vertical (V-Sync)", "vsync", 0);
            addSettingNote(content, "Android mantiene el juego en pantalla completa e inmersiva.");
        } else if (category == 2) {
            addEngineSlider(content, "Reducción de efectos", "fx_reduction", 100, 0, 100, "%");
            addSettingNote(content, "100% conserva los efectos originales. Los niveles inferiores reducen gradualmente los filtros gráficos configurables; 0% desactiva estos filtros. El ajuste se guarda y se aplica al iniciar el juego.");
            addEngineBitToggle(content, "Contorno", 1);
            addEngineBitToggle(content, "Tinte translúcido", 2);
            addEngineBitToggle(content, "Tinte de profundidad", 4);
            addEngineBitToggle(content, "Resplandor y brillo", 8);
            addEngineBitToggle(content, "Desenfoque de distancia", 16);
            addEngineBitToggle(content, "Desenfoque de movimiento", 32);
            addEngineBitToggle(content, "Clima", 64);
            addEngineSlider(content, "Intensidad del resplandor", "glow", 60, 0, 200, "%");
            addEngineSlider(content, "Intensidad del brillo", "glare", 60, 0, 200, "%");
            addEngineToggle(content, "Desenfoque de escenario nítido", "sharp_blur", 1);
            addSettingNote(content, "La reducción de efectos también limita impactos visuales de combate. No modifica daño, colisiones ni lógica de combate. 100% conserva todos los efectos; valores menores reducen su frecuencia. Por debajo de 100% puede cambiar la apariencia.");
        } else if (category == 3) {
            addEngineSlider(content, "Música", "music", 100, 0, 200, "%");
            addEngineSlider(content, "Efectos", "effects", 100, 0, 200, "%");
            addEngineSlider(content, "Voces", "voices", 100, 0, 200, "%");
            addEngineSlider(content, "Sonidos del escenario", "stage_sounds", 100, 0, 200, "%");
            addEngineToggle(content, "La música sigue la velocidad del juego", "music_follows_speed", 0);
            addSettingNote(content, "Los niveles usan la misma escala de 0 a 200% que el menú interno, apartado Audio.");
        } else if (category == 4) {
            addPreferenceToggle(content, "Mostrar controles táctiles", "touch_visible", true);
            addTouchStyleChoice(content);
            addPreferenceSlider(content, "Tamaño de botones", "touch_size", 100, 80, 120, "%");
            addPreferenceSlider(content, "Opacidad", "touch_opacity", 48, 20, 90, "%");
            addSettingNote(content, "Estos ajustes son exclusivos de la pantalla táctil. Las asignaciones del mando físico y la vibración se configuran en el menú interno, apartado Controls.");
        } else if (category == 5) {
            addSettingNote(content, "DRAGONOPTIMIZATION · MÓDULO NATIVO. Requiere DragonLR 0.1.39.6-android como versión mínima. Los controles siguientes escriben bt3_settings.txt y son consumidos por el motor nativo C/C++; no se crea una segunda copia de los ajustes.");
            addEngineToggle(content, "Salto de fotogramas", "frame_skip", 1);
            addEngineChoice(content, "Renderizador", "gpu_api", 0,
                    new int[] {0, 1}, new String[] {"Vulkan (recomendado)", "OpenGL ES"});
            addEngineToggle(content, "Omitir comparación de profundidad redundante (experimental)", "gpu_skip_always_depth", 0);
            addSettingNote(content, "Solo Vulkan. Omite la comparación de profundidad cuando el estado es ALWAYS, el dibujo no escribe profundidad y no usa stencil. Es una operación redundante por definición; no modifica la profundidad almacenada ni el orden de dibujo. Puede no aportar FPS en GPU móviles basadas en tiles. Desactivado por defecto y requiere reiniciar.");
            addEngineToggle(content, "Índices VU de 16 bits (experimental)", "gpu_vu_index16", 0);
            addSettingNote(content, "Solo funciona con Vulkan. Reduce a la mitad el tamaño de los índices transferidos cuando el frame tiene como máximo 65.536 vértices VU; requiere una conversión en CPU y podría no mejorar el rendimiento en todos los equipos. Si se supera ese límite, el motor vuelve automáticamente a índices de 32 bits. Desactivado por defecto y requiere reiniciar el juego.");
            addEngineChoice(content, "Hilo de renderizado", "render_thread", 1,
                    new int[] {1, 0}, new String[] {"Activado (recomendado)", "Desactivado"});
            addSettingNote(content, "En Vulkan y equipos con más de 2 núcleos lógicos, separa el envío gráfico del hilo del juego para solapar trabajo de CPU. Requiere reiniciar. OpenGL y equipos de 2 núcleos o menos lo desactivan automáticamente.");
            addEngineToggle(content, "Medir el tiempo de GPU (diagnóstico)", "gpu_time_probe", 0);
            addSettingNote(content, "Un frame de cada 30 espera a que la GPU esté libre y mide su tiempo a solas, y lo escribe en el registro (gpu-alone). Provoca un tirón pequeño cada segundo; úsalo solo para enviar registros. En Vulkan, 10 frames después se mide otro con todos los recortes a 1 píxel (gpu-lab) para separar el coste de relleno del coste por draw, y otro sin ningún draw (gpu-lab-nodraw) para medir solo los pases, otro sin cargar ni guardar adjuntos (gpu-lab-nopass) otro sin repetir nada, solo las subidas (gpu-lab-uploads) y otro sin copias ni efectos (gpu-lab-nonative): esos frames se ven mal a propósito. Con OpenGL ES no hay tirón: se mide un frame de cada 4 con una consulta asíncrona de la GPU (gpu-gl), si el driver la ofrece.");
            addEngineToggle(content, "Compartir la copia de alfa por frame (experimental)", "gpu_date_share", 0);
            addSettingNote(content, "Hace una sola copia de los bytes alfa por frame en vez de una por cada tanda de capas que los consultan. Cada copia corta el pase de render y en la Mali de un combate pesado cuestan unos 12 ms. Solo comparte entre tandas de capas del escenario (las de la interfaz, como las barras de vida, siguen con su copia propia). Puede cambiar el aspecto de alguna capa del escenario: si lo ves, déjalo desactivado. Requiere reiniciar.");
            addEngineChoice(content, "Movimiento fluido", "interp", 0,
                    new int[] {0, 1, 2, 3},
                    new String[] {"Desactivado · 30 imágenes", "60 imágenes", "120 imágenes", "240 imágenes"});
            addEngineToggle(content, "Caché persistente de texturas", "tex_cache", 0);
            addSettingNote(content, "La caché guarda en almacenamiento las texturas de reemplazo ya decodificadas y sus mipmaps para reutilizarlas al iniciar de nuevo. No almacena modelos, animaciones, colisiones ni el estado de destrucción de los escenarios. Los hashes de las texturas del juego se siguen comprobando en tiempo real. Requiere reiniciar el juego y ocupa almacenamiento adicional.");
            addSettingNote(content, "Son opciones del apartado Video del menú interno. El renderizador y el movimiento fluido pueden requerir reiniciar el juego; el movimiento fluido puede aumentar la carga y la latencia.");
        } else if (category == 6) {
            addEngineChoice(content, "Estilo del HUD", "hud_layout", 0,
                    new int[] {0, 1, 2},
                    new String[] {"En los bordes", "Barras de vida extendidas", "Centrado · estilo 4:3"});
            addMenuLayoutOptions(content);
            addEngineChoice(content, "Barras laterales", "side_bars", 0,
                    new int[] {0, 1, 2},
                    new String[] {"Negras", "Borde", "Paneles de personajes"});
            addSettingNote(content, "Las opciones avanzadas de fuentes y tipografías permanecen en el apartado UI del menú interno porque dependen del catálogo de fuentes nativo.");
        } else if (category == 8) {
            addEngineToggle(content, "Estilo Sparking Zero", "gameplay_modern", 0);
            addSettingNote(content, "Controles y HUD similar a Sparking Zero. La carga de ki se realiza con L2 y el panel de técnicas se abre con L1, el cambio de personajes en batallas por equipos se ejecuta L1+R1.");
            addEngineChoice(content, "Estilo de controles", "gameplay_controls", 1,
                    new int[] {0, 1},
                    new String[] {"Controles clásicos", "Controles modernos"});
            addSettingNote(content, "Controles clásicos: respetan los comandos originales ahora ejecutándose con L1 y su comando correspondiente.");
            addSettingNote(content, "Controles modernos: los controles estándar de Sparking Zero ejecutándose con L1 presionado.");
            addEngineToggle(content, "Intercambio de cuerpos de Ginyu", "ginyu_body_swap", 0);
            addSettingNote(content, "Cuando la Ultimate de Ginyu impacta correctamente, intercambia su cuerpo con el del rival alcanzado. Esta opción es independiente y está desactivada por defecto.");
        } else {
            String current = readEngineSettings().get("menu_lang");
            if (current == null) current = "en";
            else current = current.replace("\"", "");
            final String selectedLocale = current;
            addPanelAction(content, (current.equals("en") ? "✓  " : "") + "English (original)", true,
                    () -> { saveEngineTextSetting("menu_lang", "en"); showSettingsPanel(7); });
            List<String[]> languages = availableUiLanguages();
            if (languages.isEmpty()) {
                addSettingNote(content, "No se encontraron paquetes de idioma adicionales en la instalación seleccionada. Puedes instalar traducciones compatibles en translations/ui.");
            } else {
                for (String[] language : languages) {
                    final String locale = language[0], name = language[1];
                    addPanelAction(content, (selectedLocale.equals(locale) ? "✓  " : "") + name, true,
                            () -> { saveEngineTextSetting("menu_lang", locale); showSettingsPanel(7); });
                }
            }
            addPreferenceToggle(content, "Mostrar selector de idioma al iniciar", "language_prompt_always", false);
            addSettingNote(content, "El idioma elegido se guarda en menu_lang, la misma preferencia que utiliza el apartado UI del menú interno. Se aplica al volver a iniciar el juego.");
        }

        currentMenuRoot.addView(panelRoot);
        activeSidePanel = panelRoot;
        panelRoot.setTranslationX(dp(90));
        panelRoot.setAlpha(0f);
        panelRoot.animate().translationX(0f).alpha(1f).setDuration(TRANSITION_IN_DURATION).start();
    }

    private void showSettingsMenu() {
        showSettingsMenu(1);
    }

    private void showSettingsMenu(int initialCategory) {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Pantalla", true);
        addMenuOption(currentMenuColumn, "Efectos", true);
        addMenuOption(currentMenuColumn, "Sonido", true);
        addMenuOption(currentMenuColumn, "Controles", true);
        addMenuOption(currentMenuColumn, "Rendimiento", true);
        addMenuOption(currentMenuColumn, "Interfaz", true);
        addMenuOption(currentMenuColumn, "Idioma", true);
        currentMenuRoot = root;
        menuScreen = 4;
        activePanel = 0;
        activeSidePanel = null;
        setContentView(root);
        applyImmersiveMode();
        showSettingsPanel(initialCategory);
    }

    private void transitionToSettingsMenu() {
        transitionToSettingsMenu(1);
    }

    private void transitionToSettingsMenu(int initialCategory) {
        if (transitioning || currentMenuRoot == null) return;
        transitioning = true;
        clearHighlight();
        FrameLayout outgoingRoot = currentMenuRoot;
        outgoingRoot.animate().translationX(-dp(70)).alpha(0f)
                .setDuration(TRANSITION_OUT_DURATION)
                .withEndAction(() -> {
                    showSettingsMenu(initialCategory);
                    FrameLayout incomingRoot = currentMenuRoot;
                    incomingRoot.setTranslationX(dp(70));
                    incomingRoot.setAlpha(0f);
                    incomingRoot.animate().translationX(0f).alpha(1f)
                            .setDuration(TRANSITION_IN_DURATION)
                            .withEndAction(() -> transitioning = false).start();
                }).start();
    }

    private void showAdvancedMenu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Info", true);
        addMenuOption(currentMenuColumn, "Debug", true);
        addMenuOption(currentMenuColumn, "Historial", true);
        currentMenuRoot = root;
        menuScreen = 3;
        activePanel = 0;
        activeSidePanel = null;
        setContentView(root);
        applyImmersiveMode();
    }

    private void transitionToAdvancedMenu() {
        if (transitioning || currentMenuRoot == null) return;
        transitioning = true;
        clearHighlight();
        FrameLayout outgoingRoot = currentMenuRoot;
        outgoingRoot.animate().translationX(-dp(70)).alpha(0f)
                .setDuration(TRANSITION_OUT_DURATION)
                .withEndAction(() -> {
                    showAdvancedMenu();
                    FrameLayout incomingRoot = currentMenuRoot;
                    incomingRoot.setTranslationX(dp(70));
                    incomingRoot.setAlpha(0f);
                    incomingRoot.animate().translationX(0f).alpha(1f)
                            .setDuration(TRANSITION_IN_DURATION)
                            .withEndAction(() -> transitioning = false).start();
                }).start();
    }

    private void copyText(String label, String value) {
        ClipboardManager clipboard = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
        if (clipboard == null) {
            Toast.makeText(this, "No se pudo acceder al portapapeles.", Toast.LENGTH_LONG).show();
            return;
        }
        clipboard.setPrimaryClip(ClipData.newPlainText(label, value));
        Toast.makeText(this, "Información copiada.", Toast.LENGTH_SHORT).show();
    }

    private String buildDebugReport() {
        android.app.ActivityManager manager =
                (android.app.ActivityManager) getSystemService(ACTIVITY_SERVICE);
        android.app.ActivityManager.MemoryInfo memory = new android.app.ActivityManager.MemoryInfo();
        if (manager != null) manager.getMemoryInfo(memory);
        android.os.Debug.MemoryInfo processMemory = new android.os.Debug.MemoryInfo();
        android.os.Debug.getMemoryInfo(processMemory);
        Runtime runtime = Runtime.getRuntime();
        return "=== ESTADO DEL DISPOSITIVO ===\n"
                + "RAM disponible: " + String.format(java.util.Locale.getDefault(), "%.2f GB", memory.availMem / 1073741824.0)
                + "\nRAM total: " + String.format(java.util.Locale.getDefault(), "%.2f GB", memory.totalMem / 1073741824.0)
                + "\nMemoria PSS de la app: " + processMemory.getTotalPss() / 1024 + " MB"
                + "\nHeap usado por Java: " + (runtime.totalMemory() - runtime.freeMemory()) / 1048576 + " MB"
                + "\nHeap máximo de Java: " + runtime.maxMemory() / 1048576 + " MB"
                + "\n\nFPS: sin telemetría conectada al renderizador nativo."
                + "\nVelocidad del juego: sin telemetría conectada al motor."
                + "\n\nLos registros de sesión, errores y salida nativa están en Historial.";
    }

    private void showDiagnosticReport() {
        new AlertDialog.Builder(this)
                .setTitle("DIAGNOSTICO DEL JUEGO")
                .setMessage(DiagnosticsManager.deviceInfo(this) + "\n" + buildDebugReport())
                .setPositiveButton("COPIAR INFORME", (dialog, which) ->
                        copyText("Informe de diagnóstico", DiagnosticsManager.deviceInfo(this)
                                + "\n" + buildDebugReport()))
                .setNegativeButton("CERRAR", null)
                .show();
    }

    private void refreshSidePanel(int panel) {
        if (activeSidePanel != null && currentMenuRoot != null) {
            activeSidePanel.animate().cancel();
            currentMenuRoot.removeView(activeSidePanel);
            activeSidePanel = null;
        }
        activePanel = 0;
        showSidePanel(panel);
    }

    private void showLogActions(File log) {
        try {
            String value = DiagnosticsManager.read(log);
            new AlertDialog.Builder(this)
                    .setTitle(log.getName())
                    .setMessage("¿Qué deseas hacer con este registro?")
                    .setPositiveButton("COPIAR", (dialog, which) -> {
                        ClipboardManager clipboard = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
                        if (clipboard != null) clipboard.setPrimaryClip(ClipData.newPlainText(log.getName(), value));
                        Toast.makeText(this, "Log copiado.", Toast.LENGTH_SHORT).show();
                    })
                    .setNeutralButton("COMPARTIR", (dialog, which) -> {
                        Intent share = new Intent(Intent.ACTION_SEND);
                        share.setType("text/plain");
                        share.putExtra(Intent.EXTRA_SUBJECT, log.getName());
                        share.putExtra(Intent.EXTRA_TEXT, value);
                        startActivity(Intent.createChooser(share, "Compartir registro"));
                    })
                    .setNegativeButton("GUARDAR .TXT", (dialog, which) -> {
                        pendingLogText = value;
                        Intent save = new Intent(Intent.ACTION_CREATE_DOCUMENT);
                        save.addCategory(Intent.CATEGORY_OPENABLE);
                        save.setType("text/plain");
                        save.putExtra(Intent.EXTRA_TITLE, log.getName());
                        startActivityForResult(save, REQUEST_SAVE_LOG);
                    }).show();
        } catch (Exception error) {
            Toast.makeText(this, "No se pudo leer el registro.", Toast.LENGTH_LONG).show();
        }
    }

    private void hideSidePanel(Runnable after) {
        if (activeSidePanel == null) {
            if (after != null) after.run();
            return;
        }
        FrameLayout panel = activeSidePanel;
        activeSidePanel = null;
        activePanel = 0;
        panel.animate().translationX(dp(90)).alpha(0f)
                .setDuration(TRANSITION_OUT_DURATION)
                .withEndAction(() -> {
                    if (currentMenuRoot != null) currentMenuRoot.removeView(panel);
                    if (after != null) after.run();
                }).start();
    }

    private TextView findOptionAt(LinearLayout column, float x, float y) {
        for (int i = 0; i < column.getChildCount(); i++) {
            View child = column.getChildAt(i);
            if (!(child instanceof TextView) || !child.isEnabled()) continue;
            Rect bounds = new Rect();
            child.getHitRect(bounds);
            if (bounds.contains((int) x, (int) y)) return (TextView) child;
        }
        return null;
    }

    private Drawable createGoldSelectionFrame() {
        GradientDrawable frame = new GradientDrawable();
        frame.setColor(Color.TRANSPARENT);
        frame.setStroke(dp(1), Color.argb(155, 225, 177, 65));
        return frame;
    }

    private boolean highlightedByGamepad;

    private void highlightOption(TextView option, boolean gamepadSelection) {
        if (option == null || !option.isEnabled()) return;
        if (highlightedOption == option) {
            if (highlightedByGamepad != gamepadSelection) {
                highlightedByGamepad = gamepadSelection;
                option.setBackground(gamepadSelection
                        ? createGoldSelectionFrame() : null);
            }
            return;
        }
        clearHighlight();
        highlightedOption = option;
        highlightedByGamepad = gamepadSelection;
        option.setTextColor(HIGHLIGHT_COLOR);
        // El marco fino dorado se reserva exclusivamente para la navegación con mando.
        option.setBackground(gamepadSelection ? createGoldSelectionFrame() : null);
        option.setShadowLayer(0, 0, 0, Color.TRANSPARENT);
        option.animate().cancel();
        option.setScaleX(1f);
        option.setScaleY(1f);
        option.animate().scaleX(1.01f).scaleY(1.01f)
                .setDuration(90).start();
    }

    private void updateHighlight(LinearLayout column, float x, float y) {
        highlightOption(findOptionAt(column, x, y), false);
    }

    private void clearHighlight() {
        if (highlightedOption != null) {
            highlightedOption.setTextColor(menuScreen == 0
                    && !highlightedOption.isEnabled() ? DISABLED_COLOR : NORMAL_COLOR);
            highlightedOption.setShadowLayer(0, 0, 0, Color.TRANSPARENT);
            highlightedOption.setBackgroundColor(Color.TRANSPARENT);
            highlightedOption.animate().scaleX(1.0f).scaleY(1.0f)
                    .setDuration(110).start();
            highlightedOption = null;
        }
        highlightedByGamepad = false;
    }

    private boolean trackingMenuTouch;

    private void updateHighlightFromRawTouch(MotionEvent event) {
        if (currentMenuColumn == null || event == null) return;
        int[] location = new int[2];
        currentMenuColumn.getLocationOnScreen(location);
        float x = event.getRawX() - location[0];
        float y = event.getRawY() - location[1];
        updateHighlight(currentMenuColumn, x, y);
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (event != null && !transitioning) {
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    trackingMenuTouch = true;
                    updateHighlightFromRawTouch(event);
                    break;
                case MotionEvent.ACTION_MOVE:
                    if (trackingMenuTouch) updateHighlightFromRawTouch(event);
                    break;
                case MotionEvent.ACTION_UP:
                    if (trackingMenuTouch) updateHighlightFromRawTouch(event);
                    trackingMenuTouch = false;
                    break;
                case MotionEvent.ACTION_CANCEL:
                    trackingMenuTouch = false;
                    break;
                case MotionEvent.ACTION_POINTER_UP:
                    if (event.getPointerCount() <= 2) trackingMenuTouch = false;
                    break;
            }
        } else if (transitioning) {
            trackingMenuTouch = false;
        }
        return super.dispatchTouchEvent(event);
    }

    private void attachMenuInput(LinearLayout column) {
        column.setOnTouchListener((view, event) -> {
            if (transitioning) return true;
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                case MotionEvent.ACTION_MOVE:
                case MotionEvent.ACTION_POINTER_DOWN:
                    updateHighlight(column, event.getX(), event.getY());
                    return true;
                case MotionEvent.ACTION_UP:
                    TextView selected = findOptionAt(column, event.getX(), event.getY());
                    clearHighlight();
                    if (selected != null) onOptionSelected(selected);
                    return true;
                case MotionEvent.ACTION_CANCEL:
                    clearHighlight();
                    return true;
                default:
                    return true;
            }
        });
        column.setOnHoverListener((view, event) -> {
            if (transitioning) return true;
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_HOVER_ENTER:
                case MotionEvent.ACTION_HOVER_MOVE:
                    updateHighlight(column, event.getX(), event.getY());
                    return true;
                case MotionEvent.ACTION_HOVER_EXIT:
                    clearHighlight();
                    return true;
                default:
                    return false;
            }
        });
    }

    private TextView gamepadOption(int direction) {
        if (currentMenuColumn == null) return null;
        int count = currentMenuColumn.getChildCount();
        int current = -1;
        for (int i = 0; i < count; i++) {
            View child = currentMenuColumn.getChildAt(i);
            if (child == highlightedOption) { current = i; break; }
        }
        int start = current < 0 ? (direction > 0 ? -1 : count) : current;
        for (int step = 1; step <= count; step++) {
            int index = start + direction * step;
            if (index < 0 || index >= count) break;
            View child = currentMenuColumn.getChildAt(index);
            if (child instanceof TextView && child.isEnabled() && child.isClickable()) {
                return (TextView) child;
            }
        }
        return null;
    }

    private boolean handleGamepadKey(int keyCode) {
        if (transitioning || isoExtracting) return true;
        switch (keyCode) {
            case android.view.KeyEvent.KEYCODE_DPAD_UP:
                TextView up = gamepadOption(-1);
                if (up != null) highlightOption(up, true);
                return true;
            case android.view.KeyEvent.KEYCODE_DPAD_DOWN:
                TextView down = gamepadOption(1);
                if (down != null) highlightOption(down, true);
                return true;
            case android.view.KeyEvent.KEYCODE_DPAD_CENTER:
            case android.view.KeyEvent.KEYCODE_ENTER:
            case android.view.KeyEvent.KEYCODE_BUTTON_A:
                if (highlightedOption == null) {
                    TextView first = gamepadOption(1);
                    if (first != null) highlightOption(first, true);
                } else {
                    TextView selected = highlightedOption;
                    clearHighlight();
                    onOptionSelected(selected);
                }
                return true;
            case android.view.KeyEvent.KEYCODE_BUTTON_B:
            case android.view.KeyEvent.KEYCODE_BACK:
            case android.view.KeyEvent.KEYCODE_ESCAPE:
                navigateBack();
                return true;
            default:
                return false;
        }
    }

    @Override
    public boolean dispatchKeyEvent(android.view.KeyEvent event) {
        int source = event.getSource();
        boolean controller = (source & android.view.InputDevice.SOURCE_GAMEPAD) == android.view.InputDevice.SOURCE_GAMEPAD
                || (source & android.view.InputDevice.SOURCE_JOYSTICK) == android.view.InputDevice.SOURCE_JOYSTICK
                || (source & android.view.InputDevice.SOURCE_DPAD) == android.view.InputDevice.SOURCE_DPAD;
        if (controller && event.getAction() == android.view.KeyEvent.ACTION_DOWN
                && event.getRepeatCount() == 0 && handleGamepadKey(event.getKeyCode())) {
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    private void onOptionSelected(TextView option) {
        DiagnosticsManager.record("Opción seleccionada: " + option.getText());
        if (menuScreen == 0
                && "Budokai Tenkaichi 3".contentEquals(option.getText())) {
            transitionToBudokaiTenkaichi3Menu();
        } else if (menuScreen == 1
                && "Empezar".contentEquals(option.getText())) {
            transitionToEmpezarMenu();
        } else if (menuScreen == 2
                && "Jugar".contentEquals(option.getText())) {
            showSidePanel(1);
        } else if (menuScreen == 2
                && "Biblioteca".contentEquals(option.getText())) {
            showSidePanel(2);
        } else if (menuScreen == 2
                && "DLC's (Pruebas)".contentEquals(option.getText())) {
            showDlcTestsMenu();
        } else if (menuScreen == 2
                && "Gameplay".contentEquals(option.getText())) {
            showSettingsPanel(8);
        } else if (menuScreen == 2
                && "Misc".contentEquals(option.getText())) {
            showSidePanel(6);
        } else if (menuScreen == 1
                && "Mods".contentEquals(option.getText())) {
            transitionToModsMenu();
        } else if (menuScreen == 1
                && "Opciones".contentEquals(option.getText())) {
            transitionToSettingsMenu();
        } else if (menuScreen == 1
                && "Avanzado".contentEquals(option.getText())) {
            transitionToAdvancedMenu();
        } else if (menuScreen == 5) {
            if ("Extra".contentEquals(option.getText())) showModsPanel(8);
            else if ("Mods Lua".contentEquals(option.getText())) showModsPanel(1);
            else if ("Texturas".contentEquals(option.getText())) showModsPanel(2);
            else if ("Voces".contentEquals(option.getText())) showModsPanel(4);
            else if ("Escenarios".contentEquals(option.getText())) showModsPanel(5);
            else if ("Musicas".contentEquals(option.getText())) showModsPanel(6);
            else if ("Personajes".contentEquals(option.getText())) showModsPanel(7);
        } else if (menuScreen == 4) {
            if ("Pantalla".contentEquals(option.getText())) showSettingsPanel(1);
            else if ("Efectos".contentEquals(option.getText())) showSettingsPanel(2);
            else if ("Sonido".contentEquals(option.getText())) showSettingsPanel(3);
            else if ("Controles".contentEquals(option.getText())) showSettingsPanel(4);
            else if ("Rendimiento".contentEquals(option.getText())) showSettingsPanel(5);
            else if ("Interfaz".contentEquals(option.getText())) showSettingsPanel(6);
            else if ("Idioma".contentEquals(option.getText())) showSettingsPanel(7);
        } else if (menuScreen == 3) {
            if ("Info".contentEquals(option.getText())) showSidePanel(3);
            else if ("Debug".contentEquals(option.getText())) showSidePanel(4);
            else if ("Historial".contentEquals(option.getText())) showSidePanel(5);
        }
    }

    private void transitionToEmpezarMenu() {
        if (transitioning || currentMenuRoot == null) return;
        transitioning = true;
        clearHighlight();

        FrameLayout outgoingRoot = currentMenuRoot;
        outgoingRoot.animate()
                .translationX(-dp(70))
                .alpha(0f)
                .setDuration(TRANSITION_OUT_DURATION)
                .withEndAction(() -> {
                    showEmpezarMenu();
                    FrameLayout incomingRoot = currentMenuRoot;
                    incomingRoot.setTranslationX(dp(70));
                    incomingRoot.setAlpha(0f);
                    incomingRoot.animate()
                            .translationX(0f)
                            .alpha(1f)
                            .setDuration(TRANSITION_IN_DURATION)
                            .withEndAction(() -> transitioning = false)
                            .start();
                })
                .start();
    }

    private void transitionToBudokaiTenkaichi3Menu() {
        if (transitioning || currentMenuRoot == null) return;
        transitioning = true;
        clearHighlight();

        FrameLayout outgoingRoot = currentMenuRoot;
        outgoingRoot.animate()
                .translationX(-dp(70))
                .alpha(0f)
                .setDuration(TRANSITION_OUT_DURATION)
                .withEndAction(() -> {
                    showBudokaiTenkaichi3Menu();
                    FrameLayout incomingRoot = currentMenuRoot;
                    incomingRoot.setTranslationX(dp(70));
                    incomingRoot.setAlpha(0f);
                    incomingRoot.animate()
                            .translationX(0f)
                            .alpha(1f)
                            .setDuration(TRANSITION_IN_DURATION)
                            .withEndAction(() -> transitioning = false)
                            .start();
                })
                .start();
    }

    private void navigateBack() {
        if (isoExtracting || transitioning || menuScreen == 0 || currentMenuRoot == null) return;
        if (activeSidePanel != null) {
            hideSidePanel(null);
            return;
        }
        transitioning = true;
        clearHighlight();

        FrameLayout outgoingRoot = currentMenuRoot;
        outgoingRoot.animate()
                .translationX(dp(70))
                .alpha(0f)
                .setDuration(TRANSITION_OUT_DURATION)
                .withEndAction(() -> {
                    if (menuScreen == 2 || menuScreen == 3 || menuScreen == 4 || menuScreen == 5 || menuScreen == 6) {
                        showBudokaiTenkaichi3Menu();
                    } else {
                        showMainMenu();
                    }
                    FrameLayout incomingRoot = currentMenuRoot;
                    incomingRoot.setTranslationX(-dp(70));
                    incomingRoot.setAlpha(0f);
                    incomingRoot.animate()
                            .translationX(0f)
                            .alpha(1f)
                            .setDuration(TRANSITION_IN_DURATION)
                            .withEndAction(() -> transitioning = false)
                            .start();
                })
                .start();
    }


    private SharedPreferences libraryPrefs() {
        return getSharedPreferences(PREFS_LIBRARY, MODE_PRIVATE);
    }

    private JSONArray readLibrary() {
        try {
            return new JSONArray(libraryPrefs().getString(PREF_LIBRARY_JSON, "[]"));
        } catch (Exception ignored) {
            return new JSONArray();
        }
    }

    private void refreshLibraryPanel() {
        if (activeSidePanel != null && currentMenuRoot != null) {
            activeSidePanel.animate().cancel();
            currentMenuRoot.removeView(activeSidePanel);
            activeSidePanel = null;
        }
        activePanel = 0;
        showSidePanel(2);
    }

    // Once an installation is complete, its source ISO is no longer needed by the game.
    // Older versions retained a second 3-4 GB copy in files/library.
    private void cleanupRedundantIsoCopies() {
        File external = getExternalFilesDir(null);
        if (external == null) return;
        File libraryDir = new File(external, "library");
        JSONArray entries = readLibrary();
        boolean changed = false;
        for (int i = 0; i < entries.length(); i++) {
            JSONObject entry = entries.optJSONObject(i);
            if (entry == null) continue;
            String folder = entry.optString("folder", "");
            if (folder.isEmpty()) continue;
            File internalInstalled = new File(
                    new File(new File(getFilesDir(), "gamedata"), folder), ".installed");
            File externalInstalled = new File(
                    new File(new File(external, "gamedata"), folder), ".installed");
            if (!internalInstalled.isFile() && !externalInstalled.isFile()) continue;
            String sourcePath = entry.optString("path", "");
            if (!sourcePath.isEmpty()) {
                try {
                    File source = new File(sourcePath).getCanonicalFile();
                    File allowedDir = libraryDir.getCanonicalFile();
                    if (source.getParentFile() != null
                            && source.getParentFile().equals(allowedDir)
                            && source.isFile()) {
                        if (source.delete()) {
                            DiagnosticsManager.record("ISO original eliminada tras verificar la instalación: "
                                    + source.getName());
                        } else {
                            DiagnosticsManager.record("No se pudo eliminar la ISO original redundante: "
                                    + source.getName());
                        }
                    }
                } catch (Exception error) {
                    DiagnosticsManager.record("No se pudo verificar la ruta de una ISO antigua: "
                            + error.getMessage());
                }
                entry.remove("path");
                changed = true;
            }
        }
        if (changed) {
            libraryPrefs().edit().putString(PREF_LIBRARY_JSON, entries.toString()).apply();
        }
    }

    private void confirmDeleteLibraryEntry(String name, String folder) {
        if (isoExtracting) return;
        if (folder == null || !folder.matches("iso [0-9]+")) {
            Toast.makeText(this, "No se pudo validar la instalación seleccionada.", Toast.LENGTH_LONG).show();
            return;
        }
        new AlertDialog.Builder(this)
                .setTitle("Eliminar ISO de la biblioteca")
                .setMessage("Se eliminará \"" + name + "\" de la biblioteca y también sus archivos de juego instalados. Esta acción no se puede deshacer.")
                .setNegativeButton("CANCELAR", null)
                .setPositiveButton("ELIMINAR", (dialog, which) -> {
                    if (isoExtracting) return;
                    try {
                        File internalRoot = new File(getFilesDir(), "gamedata");
                        File externalBase = getExternalFilesDir(null);
                        File externalRoot = externalBase == null ? null : new File(externalBase, "gamedata");
                        File internalInstall = new File(internalRoot, folder);
                        File externalInstall = externalRoot == null ? null : new File(externalRoot, folder);
                        if (!deleteLibraryInstallDirectory(internalRoot, internalInstall)
                                || (externalInstall != null
                                && !deleteLibraryInstallDirectory(externalRoot, externalInstall))) {
                            Toast.makeText(this, "No se pudo eliminar completamente la instalación.", Toast.LENGTH_LONG).show();
                            return;
                        }

                        JSONArray entries = readLibrary();
                        JSONArray remaining = new JSONArray();
                        for (int i = 0; i < entries.length(); i++) {
                            JSONObject entry = entries.optJSONObject(i);
                            if (entry == null || !folder.equals(entry.optString("folder", ""))) {
                                if (entry != null) remaining.put(entry);
                            }
                        }
                        SharedPreferences.Editor editor = libraryPrefs().edit()
                                .putString(PREF_LIBRARY_JSON, remaining.toString());
                        if (folder.equals(libraryPrefs().getString(PREF_SELECTED_FOLDER, ""))) {
                            editor.remove(PREF_SELECTED_FOLDER);
                        }
                        editor.apply();
                        Toast.makeText(this, "ISO eliminada de la biblioteca.", Toast.LENGTH_SHORT).show();
                        refreshLibraryPanel();
                    } catch (Exception error) {
                        DiagnosticsManager.record("Error al eliminar una instalación de la biblioteca: "
                                + error.getMessage());
                        Toast.makeText(this, "No se pudo eliminar la ISO.", Toast.LENGTH_LONG).show();
                    }
                }).show();
    }

    private boolean deleteLibraryInstallDirectory(File root, File target) throws java.io.IOException {
        if (root == null || target == null || !target.exists()) return true;
        File canonicalRoot = root.getCanonicalFile();
        File canonicalTarget = target.getCanonicalFile();
        if (!canonicalRoot.equals(canonicalTarget.getParentFile())) {
            throw new java.io.IOException("La ruta de instalación no pertenece a gamedata.");
        }
        return deleteRecursivelyChecked(canonicalTarget);
    }

    private boolean deleteRecursivelyChecked(File file) {
        if (file == null || !file.exists()) return true;
        if (file.isDirectory()) {
            File[] children = file.listFiles();
            if (children == null) return false;
            for (File child : children) {
                if (!deleteRecursivelyChecked(child)) return false;
            }
        }
        return file.delete();
    }

    private void selectLibraryEntry(String folder) {
        if (isoExtracting) return;
        libraryPrefs().edit().putString(PREF_SELECTED_FOLDER, folder).apply();
        refreshLibraryPanel();
        Toast.makeText(this, "ISO seleccionada.", Toast.LENGTH_SHORT).show();
    }

    private JSONObject selectedLibraryEntry() {
        String selected = libraryPrefs().getString(PREF_SELECTED_FOLDER, "");
        JSONArray entries = readLibrary();
        for (int i = 0; i < entries.length(); i++) {
            JSONObject entry = entries.optJSONObject(i);
            if (entry != null && selected.equals(entry.optString("folder", ""))) return entry;
        }
        return null;
    }

    private void launchSelectedGame() {
        if (isoExtracting) return;
        JSONObject entry = selectedLibraryEntry();
        if (entry == null) {
            Toast.makeText(this, "Primero importa y selecciona una ISO en Biblioteca.", Toast.LENGTH_LONG).show();
            return;
        }
        String folder = entry.optString("folder", "");
        if (folder.isEmpty() || !isInstalled(folder)) {
            Toast.makeText(this, "Esta ISO todavía no está extraída. Vuelve a importarla desde Biblioteca.", Toast.LENGTH_LONG).show();
            return;
        }
        DiagnosticsManager.record("Iniciando juego desde la instalación: " + folder);
        Intent game = new Intent(this, GameActivity.class);
        game.putExtra(EXTRA_INSTALL_FOLDER, folder);
        game.putExtra("dragonlr.diagnostic.path", DiagnosticsManager.activeLogPath(this));
        DiagnosticsManager.record("Lanzando motor nativo. Instalacion: " + folder);
        startActivity(game);
    }

    // Game data is unpacked into internal storage; earlier versions used the app's shared storage.
    private boolean isInstalled(String folder) {
        if (new File(new File(new File(getFilesDir(), "gamedata"), folder), ".installed").isFile()) return true;
        File shared = getExternalFilesDir(null);
        return shared != null
                && new File(new File(new File(shared, "gamedata"), folder), ".installed").isFile();
    }

    // Folders of extractions that never finished (the app was closed). Only call while none is running.
    private void deleteUnfinishedInstalls() {
        File[] folders = new File(getFilesDir(), "gamedata").listFiles();
        if (folders == null) return;
        for (File folder : folders) {
            if (folder.isDirectory() && folder.getName().startsWith("iso ")
                    && !new File(folder, ".installed").isFile()) {
                deleteRecursively(folder);
            }
        }
    }

    private void openIsoPicker() {
        if (isoExtracting) return;
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        picker.addCategory(Intent.CATEGORY_OPENABLE);
        picker.setType("*/*");
        picker.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
                "application/x-iso9660-image", "application/octet-stream"
        });
        picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(picker, REQUEST_IMPORT_ISO);
    }

    private String displayName(Uri uri) {
        String name = null;
        try (Cursor cursor = getContentResolver().query(uri,
                new String[] { android.provider.OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int index = cursor.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME);
                if (index >= 0) name = cursor.getString(index);
            }
        } catch (Exception ignored) { }
        if (name == null || name.trim().isEmpty()) name = "Budokai Tenkaichi 3.iso";
        return name;
    }

    private String nextInstallFolder(JSONArray entries) {
        int next = 1;
        for (int i = 0; i < entries.length(); i++) {
            JSONObject entry = entries.optJSONObject(i);
            if (entry == null) continue;
            String folder = entry.optString("folder", "");
            if (folder.startsWith("iso ")) {
                try { next = Math.max(next, Integer.parseInt(folder.substring(4)) + 1); }
                catch (NumberFormatException ignored) { }
            }
        }
        File internal = new File(getFilesDir(), "gamedata");
        File shared = new File(getExternalFilesDir(null), "gamedata");
        while (new File(internal, "iso " + next).exists() || new File(shared, "iso " + next).exists()) next++;
        return "iso " + next;
    }

    private void importIso(Uri uri) {
        final String originalName = displayName(uri);
        Toast.makeText(this, "Copiando ISO a la biblioteca...", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            File base = getExternalFilesDir(null);
            File destination = null;
            try {
                if (base == null) throw new java.io.IOException("No se pudo acceder al almacenamiento de la aplicación.");
                File library = new File(base, "library");
                if (!library.exists() && !library.mkdirs()) {
                    throw new java.io.IOException("No se pudo crear la biblioteca.");
                }
                String safeName = originalName.replaceAll("[^A-Za-z0-9._-]", "_");
                if (!safeName.toLowerCase().endsWith(".iso")) safeName += ".iso";
                destination = new File(library, System.currentTimeMillis() + "_" + safeName);
                try (InputStream input = getContentResolver().openInputStream(uri);
                     FileOutputStream output = new FileOutputStream(destination)) {
                    if (input == null) throw new java.io.IOException("No se pudo abrir el archivo.");
                    byte[] buffer = new byte[1024 * 1024];
                    int count;
                    while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
                    output.getFD().sync();
                }
                final File copiedIso = destination;
                final String folder = nextInstallFolder(readLibrary());
                runOnUiThread(() -> beginIsoExtraction(copiedIso, folder, originalName));
            } catch (Exception error) {
                if (destination != null) destination.delete();
                final String message = error.getMessage() != null ? error.getMessage() : "error de lectura";
                runOnUiThread(() -> Toast.makeText(this,
                        "No se pudo importar la ISO: " + message, Toast.LENGTH_LONG).show());
            }
        }, "DragonLR-ISO-Import").start();
    }

    private void beginIsoExtraction(File iso, String folder, String originalName) {
        if (isoExtracting || nativeExtractionRunning()) {
            iso.delete();
            return;
        }
        isoExtracting = true;
        showExtractionProgress();
        final File base = getFilesDir();

        new Thread(() -> {
            try {
                deleteUnfinishedInstalls();
                File installerLog = DiagnosticsManager.createInstallerLog(this);
                DiagnosticsManager.record("Inicio de diagnóstico de instalación ISO: " + originalName);
                nativeStartExtraction(base.getAbsolutePath(), iso.getAbsolutePath(), folder,
                        installerLog.getAbsolutePath());
            } catch (Throwable error) {
                iso.delete();
                runOnUiThread(() -> {
                    isoExtracting = false;
                    hideExtractionProgress();
                    Toast.makeText(this, "No se pudo iniciar la extracción: " + error.getMessage(),
                            Toast.LENGTH_LONG).show();
                });
                return;
            }
            boolean success = false;
            String failure = "";
            while (nativeExtractionRunning()) {
                String line;
                while ((line = nativePollExtraction()) != null) {
                    if (line.startsWith("@note ")) {
                        int percentAt = line.indexOf('%');
                        if (percentAt > 0) {
                            int start = percentAt - 1;
                            while (start >= 0 && Character.isDigit(line.charAt(start))) start--;
                            try {
                                int percent = Integer.parseInt(line.substring(start + 1, percentAt));
                                final int value = Math.max(0, Math.min(100, percent));
                                runOnUiThread(() -> updateExtractionProgress(value));
                            } catch (NumberFormatException ignored) { }
                        }
                    } else if (line.startsWith("@done")) {
                        success = true;
                    } else if (line.startsWith("@stopped ")) {
                        failure = line.substring(9).replace("\\n", " ");
                    }
                }
                try { Thread.sleep(60); }
                catch (InterruptedException ignored) { Thread.currentThread().interrupt(); break; }
            }
            String line;
            while ((line = nativePollExtraction()) != null) {
                if (line.startsWith("@done")) success = true;
                else if (line.startsWith("@stopped ")) failure = line.substring(9).replace("\\n", " ");
            }
            nativeJoinExtraction();
            final boolean extracted = success;
            final String errorText = failure;
            if (!extracted) {
                // (here, not on the UI thread: there can be tens of thousands of files)
                deleteRecursively(new File(new File(base, "gamedata"), folder));
                iso.delete();
            }
            runOnUiThread(() -> {
                DiagnosticsManager.record(extracted ? "Extracción ISO completada." : "Extracción ISO detenida: " + errorText);
                isoExtracting = false;
                hideExtractionProgress();
                if (extracted) {
                    try {
                        JSONArray entries = readLibrary();
                        JSONObject entry = new JSONObject();
                        entry.put("name", originalName);
                        entry.put("folder", folder);
                        entries.put(entry);
                        // The extracted game data is the installed copy; keep no second ISO-sized copy.
                        if (iso.isFile() && !iso.delete()) {
                            DiagnosticsManager.record("No se pudo eliminar la ISO temporal tras extraer: "
                                    + iso.getName());
                        }
                        libraryPrefs().edit()
                                .putString(PREF_LIBRARY_JSON, entries.toString())
                                .putString(PREF_SELECTED_FOLDER, folder)
                                .apply();
                        Toast.makeText(this, "ISO extraída y añadida a la biblioteca.", Toast.LENGTH_LONG).show();
                        if (activePanel == 2) refreshLibraryPanel();
                    } catch (Exception error) {
                        Toast.makeText(this, "La ISO se extrajo, pero no se pudo guardar en la biblioteca.",
                                Toast.LENGTH_LONG).show();
                    }
                } else {
                    Toast.makeText(this, "No se pudo extraer la ISO: "
                            + (errorText.isEmpty() ? "error desconocido" : errorText), Toast.LENGTH_LONG).show();
                }
            });
        }, "DragonLR-ISO-Extract").start();
    }

    private void showExtractionProgress() {
        if (currentMenuRoot == null) return;
        extractionProgressView = new LinearLayout(this);
        extractionProgressView.setOrientation(LinearLayout.VERTICAL);
        extractionProgressView.setPadding(dp(12), dp(8), dp(12), dp(8));
        extractionProgressView.setBackground(panelBackground(Color.argb(190, 8, 10, 17), 8));

        extractionProgressLabel = createPanelText("EXTRAYENDO ISO · 0%", 11, HIGHLIGHT_COLOR);
        extractionProgressView.addView(extractionProgressLabel,
                new LinearLayout.LayoutParams(dp(220), dp(22)));

        extractionProgressBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        extractionProgressBar.setMax(100);
        extractionProgressBar.setProgress(0);
        extractionProgressBar.setProgressTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        extractionProgressBar.setProgressBackgroundTintList(ColorStateList.valueOf(Color.argb(90, 255, 255, 255)));
        extractionProgressView.addView(extractionProgressBar,
                new LinearLayout.LayoutParams(dp(220), dp(8)));

        FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM | Gravity.START);
        params.leftMargin = dp(38);
        params.bottomMargin = dp(22);
        currentMenuRoot.addView(extractionProgressView, params);
    }

    private void updateExtractionProgress(int percent) {
        if (extractionProgressBar == null || extractionProgressLabel == null) return;
        extractionProgressBar.setProgress(percent);
        extractionProgressLabel.setText("EXTRAYENDO ISO · " + percent + "%");
    }

    private void hideExtractionProgress() {
        if (extractionProgressView != null && currentMenuRoot != null) {
            currentMenuRoot.removeView(extractionProgressView);
        }
        extractionProgressView = null;
        extractionProgressBar = null;
        extractionProgressLabel = null;
    }

    private void deleteRecursively(File file) {
        if (file == null || !file.exists()) return;
        if (file.isDirectory()) {
            File[] children = file.listFiles();
            if (children != null) {
                for (File child : children) deleteRecursively(child);
            }
        }
        file.delete();
    }
    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if ((requestCode == REQUEST_MOD_FILES || requestCode == REQUEST_MOD_FOLDER)
                && resultCode == RESULT_OK && data != null) {
            Uri selected = data.getData();
            if (selected == null) return;
            try {
                getContentResolver().takePersistableUriPermission(selected, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (SecurityException ignored) { }
            if (requestCode == REQUEST_MOD_FOLDER) {
                importModFolder(selected, pendingModSection);
            } else {
                List<Uri> selectedFiles = new ArrayList<>();
                if (data.getClipData() != null) {
                    for (int i = 0; i < data.getClipData().getItemCount(); i++) {
                        Uri item = data.getClipData().getItemAt(i).getUri();
                        if (item != null) selectedFiles.add(item);
                    }
                } else selectedFiles.add(selected);
                importSelectedModFiles(selectedFiles, pendingModSection);
            }
            return;
        }
        if (requestCode == REQUEST_SAVE_LOG && resultCode == RESULT_OK && data != null && data.getData() != null) {
            try (java.io.OutputStream output = getContentResolver().openOutputStream(data.getData())) {
                if (output != null) output.write(pendingLogText.getBytes("UTF-8"));
                Toast.makeText(this, "Registro guardado como .txt.", Toast.LENGTH_SHORT).show();
            } catch (Exception error) {
                Toast.makeText(this, "No se pudo guardar el registro.", Toast.LENGTH_LONG).show();
            }
            pendingLogText = "";
            return;
        }
        if (resultCode != RESULT_OK || data == null) return;
        if (requestCode != REQUEST_IMPORT_ISO) return;
        Uri uri = data.getData();
        if (uri == null) return;
        try {
            getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException ignored) { }
        importIso(uri);
    }

    @Override
    public void onBackPressed() {
        if (!transitioning && menuScreen > 0) {
            navigateBack();
        }
        // On the first launcher screen, keep the app open instead of exiting.
    }

    private int dp(float value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    @Override
    protected void onResume() {
        super.onResume();
        DiagnosticsManager.record("Launcher en primer plano.");
        DiagnosticsManager.importNativeLog(this);
        if (menuScreen == 3 && activePanel == 5 && activeSidePanel != null) {
            refreshSidePanel(5);
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        DiagnosticsManager.installCrashHandler(this);
        DiagnosticsManager.startSession(this);
        DiagnosticsManager.record("Launcher iniciado.");
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        launcherTypeface = Typeface.createFromAsset(
                getAssets(), "fonts/Barge-Black.otf");
        applyImmersiveMode();
        DiagnosticsManager.importNativeLog(this);
        cleanupRedundantIsoCopies();
        showMainMenu();
    }

    @Override
    protected void onDestroy() {
        DiagnosticsManager.record("Launcher Activity destruida; el registro unificado permanece abierto.");
        super.onDestroy();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) applyImmersiveMode();
        else clearHighlight();
    }
}
