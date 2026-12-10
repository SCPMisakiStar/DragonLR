package com.dragonlr.godot;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.util.AtomicFile;

import org.json.JSONArray;
import org.json.JSONObject;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.GodotPlugin;
import org.godotengine.godot.plugin.UsedByGodot;

import androidx.annotation.NonNull;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;

/**
 * Android bridge for the Godot launcher. It reuses the existing DragonLR
 * extractor entry points; it does not implement a second ISO extraction format.
 */
public final class DragonLRAndroidPlugin extends GodotPlugin {
    private static final String GAME_ACTIVITY = "com.dragonlr.bt3.GameActivity";
    private static final String LEGACY_LAUNCHER = "com.dragonlr.bt3.LauncherActivity";
    private static final String EXTRA_INSTALL_FOLDER = "dragonlr.iso.install";
    private static final String EXTRA_DIAGNOSTIC_PATH = "dragonlr.diagnostic.path";
    private static final int REQUEST_IMPORT_ISO = 0xD721;
    private static final String PREFS_LIBRARY = "dragonlr_iso_library";
    private static final String PREF_ENTRIES = "entries";
    private static final String PREF_SELECTED = "selected_folder";

    private volatile String importState = "idle";
    private volatile int importProgress = 0;
    private volatile String importMessage = "Esperando una ISO.";

    public DragonLRAndroidPlugin(Godot godot) { super(godot); }

    @NonNull @Override public String getPluginName() { return "DragonLRAndroid"; }

    @UsedByGodot public boolean isReady() {
        Activity activity = getActivity();
        if (activity == null) return false;
        try {
            activity.getPackageManager().getActivityInfo(
                new android.content.ComponentName(activity, GAME_ACTIVITY), 0);
            return true;
        } catch (Exception ignored) { return false; }
    }

    /** Stores visual data only; SDL button and axis assignments remain native and fixed. */
    @UsedByGodot public boolean writeControllerTheme(String jsonText) {
        Activity activity = getActivity();
        if (activity == null || jsonText == null || jsonText.length() > 256 * 1024) return false;
        try {
            JSONObject root = new JSONObject(jsonText);
            if (!"dragonlr-controller-theme".equals(root.optString("format"))) return false;
            if (root.optInt("version", -1) != 2) return false;
            if (root.optJSONObject("theme") == null || root.optJSONArray("layout") == null) return false;
            AtomicFile target = new AtomicFile(new File(activity.getFilesDir(), "controller_theme.json"));
            FileOutputStream output = null;
            try {
                output = target.startWrite();
                output.write(root.toString().getBytes(StandardCharsets.UTF_8));
                output.flush();
                target.finishWrite(output);
                return true;
            } catch (Exception error) {
                if (output != null) target.failWrite(output);
                return false;
            }
        } catch (Exception ignored) { return false; }
    }

    @UsedByGodot public String getLibraryEntries() {
        Activity activity = getActivity();
        if (activity == null) return "[]";
        return activity.getSharedPreferences(PREFS_LIBRARY, Context.MODE_PRIVATE)
            .getString(PREF_ENTRIES, "[]");
    }

    @UsedByGodot public String getSelectedFolder() {
        Activity activity = getActivity();
        if (activity == null) return "";
        return activity.getSharedPreferences(PREFS_LIBRARY, Context.MODE_PRIVATE)
            .getString(PREF_SELECTED, "");
    }

    @UsedByGodot public boolean selectLibraryEntry(String folder) {
        Activity activity = getActivity();
        if (activity == null || !isSafeFolder(folder) || !isInstallReady(folder)) return false;
        try {
            JSONArray entries = new JSONArray(getLibraryEntries());
            boolean found = false;
            for (int i = 0; i < entries.length(); i++) {
                JSONObject item = entries.optJSONObject(i);
                if (item != null && folder.equals(item.optString("folder", ""))) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
            activity.getSharedPreferences(PREFS_LIBRARY, Context.MODE_PRIVATE)
                .edit().putString(PREF_SELECTED, folder).apply();
            return true;
        } catch (Exception ignored) { return false; }
    }

    @UsedByGodot public boolean isInstallReady(String folder) {
        Activity activity = getActivity();
        if (activity == null || !isSafeFolder(folder)) return false;
        File privateMarker = new File(new File(new File(activity.getFilesDir(), "gamedata"), folder), ".installed");
        if (privateMarker.isFile()) return true;
        File external = activity.getExternalFilesDir(null);
        return external != null && new File(new File(new File(external, "gamedata"), folder), ".installed").isFile();
    }

    @UsedByGodot public boolean launchGame(String folder) {
        Activity activity = getActivity();
        if (activity == null || !isInstallReady(folder)) return false;
        try {
            Class<?> gameClass = Class.forName(GAME_ACTIVITY);
            Intent game = new Intent(activity, gameClass);
            game.putExtra(EXTRA_INSTALL_FOLDER, folder);
            game.putExtra(EXTRA_DIAGNOSTIC_PATH,
                new File(activity.getFilesDir(), "dragonlr-diagnostics.log").getAbsolutePath());
            activity.startActivity(game);
            return true;
        } catch (Exception ignored) { return false; }
    }

    /** Opens Android's document picker. The selected ISO is copied to cache and then removed. */
    @UsedByGodot public boolean startIsoImport() {
        Activity activity = getActivity();
        if (activity == null || !isReady() || isImportBusy()) return false;
        try {
            Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            picker.addCategory(Intent.CATEGORY_OPENABLE);
            picker.setType("*/*");
            picker.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
                "application/x-iso9660-image", "application/octet-stream"
            });
            picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            importState = "waiting";
            importProgress = 0;
            importMessage = "Selecciona la imagen ISO USA de Budokai Tenkaichi 3.";
            activity.startActivityForResult(picker, REQUEST_IMPORT_ISO);
            return true;
        } catch (Exception error) {
            setImportState("failed", 0, "No se pudo abrir el selector de archivos: " + safeMessage(error));
            return false;
        }
    }

    @UsedByGodot public String getIsoImportStatus() {
        JSONObject result = new JSONObject();
        try {
            result.put("state", importState);
            result.put("progress", importProgress);
            result.put("message", importMessage);
            result.put("busy", isImportBusy());
            return result.toString();
        } catch (Exception ignored) {
            return "{\"state\":\"failed\",\"progress\":0,\"message\":\"No se pudo leer el estado de importación.\",\"busy\":false}";
        }
    }

    @Override public void onMainActivityResult(int requestCode, int resultCode, Intent data) {
        super.onMainActivityResult(requestCode, resultCode, data);
        if (requestCode != REQUEST_IMPORT_ISO) return;
        if (resultCode != Activity.RESULT_OK || data == null || data.getData() == null) {
            setImportState("idle", 0, "Importación cancelada. No se modificó la biblioteca.");
            return;
        }
        final Uri selected = data.getData();
        final Activity activity = getActivity();
        if (activity == null) {
            setImportState("failed", 0, "La actividad Android dejó de estar disponible.");
            return;
        }
        setImportState("copying", 0, "Copiando la ISO al almacenamiento temporal de DragonLR.");
        new Thread(() -> importIso(activity, selected), "DragonLR-Godot-ISO-Import").start();
    }

    private void importIso(Activity activity, Uri uri) {
        File temporaryIso = null;
        String folder = "";
        boolean extracted = false;
        String failure = "";
        try {
            String originalName = displayName(activity, uri);
            temporaryIso = File.createTempFile("dragonlr-import-", ".iso", activity.getCacheDir());
            try (InputStream input = activity.getContentResolver().openInputStream(uri);
                 FileOutputStream output = new FileOutputStream(temporaryIso)) {
                if (input == null) throw new java.io.IOException("Android no pudo abrir el documento seleccionado.");
                byte[] buffer = new byte[1024 * 1024];
                long copied = 0;
                int count;
                while ((count = input.read(buffer)) != -1) {
                    output.write(buffer, 0, count);
                    copied += count;
                    // The native extractor reports its own detailed percentage after this copy.
                    setImportState("copying", 0, "Copiando ISO (" + humanSize(copied) + ").");
                }
                output.getFD().sync();
            }
            if (temporaryIso.length() < 1024L * 1024L) {
                throw new java.io.IOException("El archivo seleccionado es demasiado pequeño para ser una ISO de juego.");
            }

            JSONArray entries = new JSONArray(getLibraryEntries());
            folder = nextInstallFolder(activity, entries);
            setImportState("extracting", 0, "Iniciando el extractor nativo de DragonLR.");
            extracted = runNativeExtraction(activity, temporaryIso, folder);
            if (!extracted) throw new java.io.IOException(importMessage);

            File marker = new File(new File(new File(activity.getFilesDir(), "gamedata"), folder), ".installed");
            if (!marker.isFile()) {
                File external = activity.getExternalFilesDir(null);
                File externalMarker = external == null ? null
                    : new File(new File(new File(external, "gamedata"), folder), ".installed");
                if (externalMarker == null || !externalMarker.isFile()) {
                    throw new java.io.IOException("El extractor terminó, pero no apareció el marcador de instalación.");
                }
            }

            JSONObject entry = new JSONObject();
            entry.put("name", originalName);
            entry.put("folder", folder);
            entries.put(entry);
            activity.getSharedPreferences(PREFS_LIBRARY, Context.MODE_PRIVATE).edit()
                .putString(PREF_ENTRIES, entries.toString())
                .putString(PREF_SELECTED, folder)
                .apply();
            setImportState("completed", 100, "ISO extraída y añadida a la biblioteca.");
        } catch (Throwable error) {
            failure = safeMessage(error);
            if (!folder.isEmpty()) {
                File install = new File(new File(activity.getFilesDir(), "gamedata"), folder);
                deleteRecursively(install);
            }
            setImportState("failed", importProgress, "No se pudo importar la ISO: " + failure);
        } finally {
            if (temporaryIso != null) temporaryIso.delete();
        }
    }

    private boolean runNativeExtraction(Activity activity, File iso, String folder) throws Exception {
        // Trigger LauncherActivity's static library loading, then call the exact JNI methods
        // already exported by port/android/loader.cpp. This avoids duplicating extraction code.
        Class<?> owner = Class.forName(LEGACY_LAUNCHER, true, activity.getClassLoader());
        Method start = owner.getDeclaredMethod("nativeStartExtraction",
            String.class, String.class, String.class, String.class);
        Method poll = owner.getDeclaredMethod("nativePollExtraction");
        Method running = owner.getDeclaredMethod("nativeExtractionRunning");
        Method join = owner.getDeclaredMethod("nativeJoinExtraction");
        start.setAccessible(true);
        poll.setAccessible(true);
        running.setAccessible(true);
        join.setAccessible(true);

        String diagnostic = new File(activity.getFilesDir(), "dragonlr-diagnostics.log").getAbsolutePath();
        start.invoke(null, activity.getFilesDir().getAbsolutePath(), iso.getAbsolutePath(), folder, diagnostic);
        boolean success = false;
        String failure = "";
        while (Boolean.TRUE.equals(running.invoke(null))) {
            String line;
            while ((line = (String) poll.invoke(null)) != null) {
                if (line.startsWith("@note ")) {
                    int percentAt = line.indexOf('%');
                    if (percentAt > 0) {
                        int startAt = percentAt - 1;
                        while (startAt >= 0 && Character.isDigit(line.charAt(startAt))) startAt--;
                        try {
                            int percent = Integer.parseInt(line.substring(startAt + 1, percentAt));
                            setImportState("extracting", Math.max(0, Math.min(100, percent)), line.substring(6));
                        } catch (NumberFormatException ignored) { }
                    } else {
                        setImportState("extracting", importProgress, line.substring(6));
                    }
                } else if (line.startsWith("@done")) {
                    success = true;
                } else if (line.startsWith("@stopped ")) {
                    failure = line.substring(9).replace("\\n", " ");
                }
            }
            try { Thread.sleep(60L); }
            catch (InterruptedException interrupted) {
                Thread.currentThread().interrupt();
                failure = "La extracción fue interrumpida.";
                break;
            }
        }
        String line;
        while ((line = (String) poll.invoke(null)) != null) {
            if (line.startsWith("@done")) success = true;
            else if (line.startsWith("@stopped ")) failure = line.substring(9).replace("\\n", " ");
        }
        join.invoke(null);
        if (!success) {
            importMessage = failure.isEmpty()
                ? "El extractor terminó sin confirmar la instalación."
                : failure;
            return false;
        }
        return true;
    }

    private String nextInstallFolder(Activity activity, JSONArray entries) throws Exception {
        int next = 1;
        for (int i = 0; i < entries.length(); i++) {
            JSONObject item = entries.optJSONObject(i);
            if (item == null) continue;
            String folder = item.optString("folder", "");
            if (folder.startsWith("iso ")) {
                try { next = Math.max(next, Integer.parseInt(folder.substring(4)) + 1); }
                catch (NumberFormatException ignored) { }
            }
        }
        File privateRoot = new File(activity.getFilesDir(), "gamedata");
        File external = activity.getExternalFilesDir(null);
        File externalRoot = external == null ? null : new File(external, "gamedata");
        while (new File(privateRoot, "iso " + next).exists()
                || (externalRoot != null && new File(externalRoot, "iso " + next).exists())) next++;
        return "iso " + next;
    }

    private String displayName(Activity activity, Uri uri) {
        try (Cursor cursor = activity.getContentResolver().query(uri,
                new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                String name = cursor.getString(0);
                if (name != null && !name.trim().isEmpty()) return new File(name).getName();
            }
        } catch (Exception ignored) { }
        return "Budokai Tenkaichi 3.iso";
    }

    private boolean isImportBusy() {
        return "waiting".equals(importState) || "copying".equals(importState) || "extracting".equals(importState);
    }

    private synchronized void setImportState(String state, int progress, String message) {
        importState = state;
        importProgress = Math.max(0, Math.min(100, progress));
        importMessage = message == null ? "" : message;
    }

    private boolean isSafeFolder(String folder) {
        return folder != null && folder.matches("iso [0-9]+");
    }

    private String humanSize(long bytes) {
        if (bytes >= 1024L * 1024L * 1024L) return String.format(java.util.Locale.US, "%.2f GB", bytes / 1073741824.0);
        return String.format(java.util.Locale.US, "%.0f MB", bytes / 1048576.0);
    }

    private String safeMessage(Throwable error) {
        Throwable cause = error;
        while (cause.getCause() != null) cause = cause.getCause();
        return cause.getMessage() == null ? cause.getClass().getSimpleName() : cause.getMessage();
    }

    private void deleteRecursively(File file) {
        if (file == null || !file.exists()) return;
        if (file.isDirectory()) {
            File[] children = file.listFiles();
            if (children != null) for (File child : children) deleteRecursively(child);
        }
        file.delete();
    }
}
