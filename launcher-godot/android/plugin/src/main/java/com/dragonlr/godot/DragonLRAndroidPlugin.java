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

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.lang.reflect.Method;
import java.util.List;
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
        if (requestCode == REQUEST_MOD_FOLDER) {
            if (resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
                Uri tree = data.getData();
                Activity activity = getActivity();
                if (activity != null) {
                    try {
                        activity.getContentResolver().takePersistableUriPermission(tree,
                            data.getFlags() & (Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION));
                    } catch (SecurityException ignored) { }
                    importModTree(activity, tree, pendingModSection);
                } else setImportState("failed", 0, "La actividad Android no está disponible.");
            } else setImportState("idle", 0, "Importación de carpeta cancelada.");
            return;
        }
        if (requestCode == REQUEST_MOD_IMPORT) {
            if (resultCode == Activity.RESULT_OK && data != null) {
                java.util.ArrayList<Uri> selected = new java.util.ArrayList<>();
                if (data.getClipData() != null) {
                    for (int i = 0; i < data.getClipData().getItemCount(); i++) {
                        Uri item = data.getClipData().getItemAt(i).getUri();
                        if (item != null) selected.add(item);
                    }
                } else if (data.getData() != null) selected.add(data.getData());
                importModUris(getActivity(), selected, pendingModSection);
            } else {
                setImportState("idle", 0, "Importación cancelada.");
            }
            return;
        }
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

    private static final int REQUEST_MOD_IMPORT = 0xD722;
    private static final int REQUEST_MOD_FOLDER = 0xD723;
    private volatile int pendingModSection = 0;

    private File appExternalRoot() { return getActivity() == null ? null : getActivity().getExternalFilesDir(null); }
    private File modsRoot() {
        File external = appExternalRoot();
        return external == null ? null : new File(new File(external, "gamedata"), "mods");
    }
    private File stagesRoot() {
        File external = appExternalRoot();
        if (external == null) return null;
        File nearby = new File(external, "stages");
        return nearby.isDirectory() ? nearby : new File(new File(external, "gamedata"), "stages");
    }
    private File songsRoot() {
        File external = appExternalRoot();
        return external == null ? null : new File(external, "songs");
    }
    private File disabledRoot(int section) {
        File external = appExternalRoot();
        if (external == null) return null;
        String name = section == 1 ? "lua" : section >= 2 && section <= 4 ? "replacements"
            : section == 5 ? "stages" : "songs";
        return new File(new File(external, ".dragonlr-disabled"), name);
    }
    private File activeRoot(int section) {
        if (section == 1) return modsRoot();
        if (section >= 2 && section <= 4) return modsRoot();
        if (section == 5) return stagesRoot();
        if (section == 6) return songsRoot();
        if (section == 7) { File root = modsRoot(); return root == null ? null : new File(root, "characters"); }
        if (section == 8) { File root = modsRoot(); return root == null ? null : new File(root, "Extra"); }
        return null;
    }
    private File safeModPath(File root, String relative) throws Exception {
        if (root == null || relative == null || relative.isEmpty()) throw new java.io.IOException("Ruta de contenido no válida.");
        File base = root.getCanonicalFile();
        File target = new File(base, relative).getCanonicalFile();
        if (!target.getPath().startsWith(base.getPath() + File.separator)) throw new java.io.IOException("La ruta sale de la carpeta permitida.");
        return target;
    }
    private boolean luaEnabled(String folder) {
        File external = appExternalRoot();
        File prefsFile = external == null ? null : new File(external, "bt3_mods.txt");
        if (prefsFile == null || !prefsFile.isFile()) return false;
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(new FileInputStream(prefsFile), StandardCharsets.UTF_8))) {
            String line;
            while ((line = reader.readLine()) != null) {
                int at = line.indexOf('=');
                if (at > 0 && folder.equals(line.substring(0, at).trim())) return !"0".equals(line.substring(at + 1).trim());
            }
        } catch (Exception ignored) { }
        return false;
    }
    private void setLuaEnabled(String folder, boolean enabled) throws Exception {
        if (folder.contains("=") || folder.contains("\n") || folder.contains("\r")) throw new java.io.IOException("Nombre de Mod Lua no válido.");
        File external = appExternalRoot();
        if (external == null) throw new java.io.IOException("Almacenamiento de la aplicación no disponible.");
        File settings = new File(external, "bt3_mods.txt");
        List<String> lines = new java.util.ArrayList<>();
        boolean replaced = false;
        if (settings.isFile()) try (BufferedReader reader = new BufferedReader(new InputStreamReader(new FileInputStream(settings), StandardCharsets.UTF_8))) {
            String line;
            while ((line = reader.readLine()) != null) {
                int at = line.indexOf('=');
                String key = at > 0 ? line.substring(0, at).trim() : "";
                if (folder.equals(key)) {
                    if (!replaced) lines.add(folder + "=" + (enabled ? "1" : "0"));
                    replaced = true;
                } else lines.add(line);
            }
        }
        if (!replaced) lines.add(folder + "=" + (enabled ? "1" : "0"));
        AtomicFile atomic = new AtomicFile(settings);
        FileOutputStream out = null;
        try {
            out = atomic.startWrite();
            for (String line : lines) { out.write(line.getBytes(StandardCharsets.UTF_8)); out.write('\n'); }
            atomic.finishWrite(out);
        } catch (Exception error) { if (out != null) atomic.failWrite(out); throw error; }
    }
    private void collectModFiles(File base, File current, JSONArray out, int section, boolean enabled, int depth) throws Exception {
        if (base == null || current == null || depth > 12 || out.length() >= 100) return;
        File[] children = current.listFiles();
        if (children == null) return;
        java.util.Arrays.sort(children, (a,b) -> a.getName().compareToIgnoreCase(b.getName()));
        for (File child : children) {
            if (out.length() >= 100) break;
            if (child.isDirectory()) {
                if (section == 1) {
                    if (new File(child, "mod.lua").isFile()) {
                        JSONObject item = new JSONObject();
                        item.put("name", child.getName()); item.put("relative", child.getName());
                        item.put("enabled", luaEnabled(child.getName())); item.put("kind", "lua");
                        out.put(item);
                    }
                } else if (!(section >= 2 && section <= 4 && new File(child, "mod.lua").isFile()) && section != 5) {
                    collectModFiles(base, child, out, section, enabled, depth + 1);
                } else if (section == 7 || section == 8) {
                    JSONObject item = new JSONObject();
                    item.put("name", child.getName()); item.put("relative", base.toURI().relativize(child.toURI()).getPath());
                    item.put("enabled", enabled); item.put("kind", "folder");
                    out.put(item);
                }
            } else if (child.isFile()) {
                String lower = child.getName().toLowerCase(java.util.Locale.ROOT);
                boolean accepted = (section >= 2 && section <= 4)
                    || (section == 5 && lower.endsWith(".unk"))
                    || (section == 6 && (lower.endsWith(".mp3") || lower.endsWith(".wav") || lower.endsWith(".flac") || lower.endsWith(".adx") || lower.endsWith(".m4a")));
                if (accepted) {
                    JSONObject item = new JSONObject();
                    item.put("name", child.getName()); item.put("relative", base.toURI().relativize(child.toURI()).getPath());
                    item.put("enabled", enabled); item.put("kind", "file");
                    out.put(item);
                }
            }
        }
    }
    @UsedByGodot public String getModEntries(int section) {
        JSONArray out = new JSONArray();
        if (section < 1 || section > 8) return out.toString();
        try {
            File active = activeRoot(section), disabled = disabledRoot(section);
            if ((section == 7 || section == 8) && active != null && active.isDirectory()) {
                File[] children = active.listFiles();
                if (children != null) {
                    java.util.Arrays.sort(children, (a,b) -> a.getName().compareToIgnoreCase(b.getName()));
                    for (File child : children) {
                        if (!child.isDirectory() || child.getName().startsWith(".") || out.length() >= 100) continue;
                        JSONObject item = new JSONObject();
                        item.put("name", child.getName());
                        item.put("relative", child.getName());
                        item.put("enabled", true);
                        item.put("kind", "folder");
                        item.put("valid", section != 7 || new File(child, "character.json").isFile());
                        out.put(item);
                    }
                }
            } else {
                if (active != null && active.isDirectory()) collectModFiles(active, active, out, section, true, 0);
                if (section != 1 && disabled != null && disabled.isDirectory()) collectModFiles(disabled, disabled, out, section, false, 0);
            }
        } catch (Exception ignored) { }
        return out.toString();
    }
    @UsedByGodot public boolean toggleModEntry(int section, String relative, boolean currentlyEnabled) {
        if (section < 1 || section > 6) return false;
        try {
            if (section == 1) {
                File root = activeRoot(1);
                File mod = safeModPath(root, relative);
                if (!new File(mod, "mod.lua").isFile()) return false;
                setLuaEnabled(relative, !currentlyEnabled);
                return true;
            }
            File fromRoot = currentlyEnabled ? activeRoot(section) : disabledRoot(section);
            File toRoot = currentlyEnabled ? disabledRoot(section) : activeRoot(section);
            File from = safeModPath(fromRoot, relative), to = safeModPath(toRoot, relative);
            if (!from.exists() || to.exists()) return false;
            File parent = to.getParentFile();
            if (parent != null && !parent.isDirectory() && !parent.mkdirs()) return false;
            return from.renameTo(to);
        } catch (Exception ignored) { return false; }
    }
    @UsedByGodot public boolean deleteModEntry(int section, String relative, boolean enabled) {
        if (section < 1 || section > 8) return false;
        try {
            File root = section == 1 ? activeRoot(1) : (enabled ? activeRoot(section) : disabledRoot(section));
            File target = safeModPath(root, relative);
            deleteRecursively(target);
            if (target.exists()) return false;
            if (section == 1) {
                File external = appExternalRoot();
                File settings = external == null ? null : new File(external, "bt3_mods.txt");
                if (settings != null && settings.isFile()) {
                    List<String> lines = new java.util.ArrayList<>();
                    try (BufferedReader reader = new BufferedReader(new InputStreamReader(new FileInputStream(settings), StandardCharsets.UTF_8))) {
                        String line;
                        while ((line = reader.readLine()) != null) {
                            int at = line.indexOf('=');
                            String key = at > 0 ? line.substring(0, at).trim() : "";
                            if (!key.equals(relative) && !key.startsWith(relative + ".")) lines.add(line);
                        }
                    }
                    AtomicFile atomic = new AtomicFile(settings); FileOutputStream out = null;
                    try { out = atomic.startWrite(); for (String line : lines) { out.write(line.getBytes(StandardCharsets.UTF_8)); out.write('\n'); } atomic.finishWrite(out); }
                    catch (Exception error) { if (out != null) atomic.failWrite(out); throw error; }
                }
            }
            return true;
        } catch (Exception ignored) { return false; }
    }

    private static final String PREFS_GAME_SETTINGS = "dragonlr_game_settings";
    @UsedByGodot public String getAndroidSettings() {
        JSONObject result = new JSONObject();
        try {
            File external = appExternalRoot();
            File file = external == null ? null : new File(external, "bt3_settings.txt");
            if (file != null && file.isFile()) try (BufferedReader reader = new BufferedReader(new InputStreamReader(new FileInputStream(file), StandardCharsets.UTF_8))) {
                String line;
                while ((line = reader.readLine()) != null) {
                    int at = line.indexOf('=');
                    if (at > 0) result.put(line.substring(0, at).trim(), line.substring(at + 1).trim());
                }
            }
            Activity activity = getActivity();
            if (activity != null) {
                android.content.SharedPreferences prefs = activity.getSharedPreferences(PREFS_GAME_SETTINGS, Context.MODE_PRIVATE);
                result.put("touch_visible", prefs.getBoolean("touch_visible", true) ? 1 : 0);
                result.put("touch_size", prefs.getInt("touch_size", 100));
                result.put("touch_opacity", prefs.getInt("touch_opacity", 48));
                result.put("language_prompt_always", prefs.getBoolean("language_prompt_always", false) ? 1 : 0);
            }
        } catch (Exception ignored) { }
        return result.toString();
    }
    @UsedByGodot public boolean saveAndroidEngineSetting(String key, String value) {
        if (key == null || !key.matches("[A-Za-z0-9_]{1,64}") || value == null || value.length() > 128) return false;
        if (!(value.matches("-?[0-9]+") || (key.equals("menu_lang") && value.matches("[A-Za-z0-9_-]{1,32}")))) return false;
        File external = appExternalRoot();
        if (external == null) return false;
        File file = new File(external, "bt3_settings.txt"), temp = new File(external, "bt3_settings.txt.tmp");
        java.util.LinkedHashMap<String,String> values = new java.util.LinkedHashMap<>();
        if (file.isFile()) try (BufferedReader reader = new BufferedReader(new InputStreamReader(new FileInputStream(file), StandardCharsets.UTF_8))) {
            String line; while ((line = reader.readLine()) != null) { int at=line.indexOf('='); if(at>0) values.put(line.substring(0,at).trim(),line.substring(at+1).trim()); }
        } catch(Exception ignored) { return false; }
        String stored = key.equals("menu_lang") ? "\"" + value + "\"" : value;
        values.put(key, stored);
        try (FileOutputStream out = new FileOutputStream(temp)) {
            for (java.util.Map.Entry<String,String> entry : values.entrySet()) {
                out.write((entry.getKey()+"="+entry.getValue()+"\n").getBytes(StandardCharsets.UTF_8));
            }
            out.getFD().sync();
        } catch(Exception ignored) { temp.delete(); return false; }
        if (file.exists() && !file.delete()) { temp.delete(); return false; }
        return temp.renameTo(file);
    }
    @UsedByGodot public boolean saveAndroidPreference(String key, int value) {
        Activity activity = getActivity();
        if (activity == null) return false;
        android.content.SharedPreferences.Editor edit = activity.getSharedPreferences(PREFS_GAME_SETTINGS, Context.MODE_PRIVATE).edit();
        switch (key) {
            case "touch_visible": case "language_prompt_always": edit.putBoolean(key, value != 0); break;
            case "touch_size": if (value < 80 || value > 120) return false; edit.putInt(key, value); break;
            case "touch_opacity": if (value < 20 || value > 90) return false; edit.putInt(key, value); break;
            default: return false;
        }
        edit.apply(); return true;
    }
    @UsedByGodot public boolean startModFileImport(int section) {
        Activity activity = getActivity();
        if (activity == null || section < 1 || section > 8 || isImportBusy()) return false;
        try {
            pendingModSection = section;
            setImportState("waiting", 0, "Selecciona los archivos para importar.");
            Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            picker.addCategory(Intent.CATEGORY_OPENABLE);
            picker.setType("*/*");
            picker.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            activity.startActivityForResult(picker, REQUEST_MOD_IMPORT);
            return true;
        } catch (Exception ignored) { return false; }
    }

    private void importCharacterPak(Activity activity, Uri uri, String archiveName, File destination) throws Exception {
        File staging = new File(destination, ".pak-import-" + System.nanoTime());
        if (!staging.mkdirs()) throw new java.io.IOException("No se pudo crear el área temporal del paquete.");
        try {
            int entries = 0;
            long total = 0L;
            byte[] buffer = new byte[65536];
            InputStream raw = activity.getContentResolver().openInputStream(uri);
            if (raw == null) throw new java.io.IOException("No se pudo abrir el paquete.");
            try (java.util.zip.ZipInputStream zip = new java.util.zip.ZipInputStream(raw)) {
                java.util.zip.ZipEntry entry;
                while ((entry = zip.getNextEntry()) != null) {
                    if (++entries > 4096) throw new java.io.IOException("El paquete supera el límite de elementos.");
                    String name = entry.getName();
                    if (name == null || name.isEmpty()) throw new java.io.IOException("Ruta vacía dentro del paquete.");
                    String normalized = name.replace('\\', '/');
                    if (normalized.startsWith("/") || normalized.matches("^[A-Za-z]:.*")) throw new java.io.IOException("Ruta absoluta no permitida.");
                    for (String part : normalized.split("/")) if (part.equals("..") || part.equals(".")) throw new java.io.IOException("Ruta insegura dentro del paquete.");
                    File output = new File(staging, normalized);
                    String root = staging.getCanonicalPath() + File.separator;
                    if (!output.getCanonicalPath().startsWith(root)) throw new java.io.IOException("Ruta fuera del paquete.");
                    if (entry.isDirectory()) {
                        if (!output.isDirectory() && !output.mkdirs()) throw new java.io.IOException("No se pudo crear una carpeta.");
                    } else {
                        File parent = output.getParentFile();
                        if (parent == null || (!parent.isDirectory() && !parent.mkdirs())) throw new java.io.IOException("No se pudo crear una carpeta.");
                        try (FileOutputStream out = new FileOutputStream(output)) {
                            long fileSize = 0L; int n;
                            while ((n = zip.read(buffer)) != -1) {
                                fileSize += n; total += n;
                                if (fileSize > 128L * 1024L * 1024L || total > 512L * 1024L * 1024L) throw new java.io.IOException("El paquete supera los límites de extracción.");
                                out.write(buffer, 0, n);
                            }
                            out.getFD().sync();
                        }
                    }
                    zip.closeEntry();
                }
            } catch (java.util.zip.ZipException invalid) {
                throw new java.io.IOException("Este .pak no es un contenedor ZIP compatible.");
            }
            File packageRoot = new File(staging, "character.json");
            if (!packageRoot.isFile()) {
                File[] children = staging.listFiles();
                packageRoot = null;
                if (children != null) for (File child : children) {
                    if (child.isDirectory() && new File(child, "character.json").isFile()) {
                        if (packageRoot != null) throw new java.io.IOException("El paquete contiene varias carpetas de personaje.");
                        packageRoot = new File(child, "character.json");
                    }
                }
            }
            if (packageRoot == null) throw new java.io.IOException("No se encontró character.json en el paquete.");
            File source = packageRoot.getParentFile();
            String base = archiveName.replaceFirst("(?i)\\.pak$", "");
            File target = new File(destination, base); int suffix = 2;
            while (target.exists()) target = new File(destination, base + " (" + (suffix++) + ")");
            if (!source.renameTo(target)) throw new java.io.IOException("No se pudo instalar el paquete extraído.");
        } finally { deleteRecursively(staging); }
    }


    @UsedByGodot public boolean startModFolderImport(int section) {
        Activity activity = getActivity();
        if (activity == null || section < 1 || section > 8 || isImportBusy()) return false;
        try {
            pendingModSection = section;
            setImportState("waiting", 0, "Selecciona la carpeta que contiene el contenido.");
            Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            activity.startActivityForResult(picker, REQUEST_MOD_FOLDER);
            return true;
        } catch (Exception ignored) { return false; }
    }

    private void importModTree(Activity activity, Uri tree, int section) {
        setImportState("copying", 0, "Copiando carpeta desde el proveedor de documentos Android.");
        new Thread(() -> {
            File target = null;
            try {
                File destination = activeRoot(section);
                if (destination == null || (!destination.isDirectory() && !destination.mkdirs())) {
                    throw new java.io.IOException("No se pudo preparar la carpeta de destino.");
                }
                String documentId = android.provider.DocumentsContract.getTreeDocumentId(tree);
                Uri rootDocument = android.provider.DocumentsContract.buildDocumentUriUsingTree(tree, documentId);
                String folderName = queryDocumentName(activity, rootDocument);
                String safeName = new File(folderName).getName();
                if (safeName.isEmpty() || safeName.equals(".") || safeName.equals("..")) safeName = "Contenido importado";
                target = new File(destination, safeName);
                int suffix = 2;
                while (target.exists()) target = new File(destination, safeName + " (" + (suffix++) + ")");
                if (!target.mkdirs()) throw new java.io.IOException("No se pudo crear la carpeta del contenido.");
                int[] copied = {0};
                copySafTree(activity, tree, documentId, target, section, 0, copied);
                if (copied[0] == 0) throw new java.io.IOException("La carpeta no contiene archivos.");
                if (section == 1 && !new File(target, "mod.lua").isFile()) {
                    throw new java.io.IOException("La carpeta de Mods Lua debe contener mod.lua en su raíz.");
                }
                if (section == 7 && !new File(target, "character.json").isFile()) {
                    throw new java.io.IOException("El paquete de personaje debe contener character.json en su raíz.");
                }
                setImportState("completed", 100, copied[0] + " archivo(s) importado(s) desde la carpeta.");
            } catch (Exception error) {
                if (target != null) deleteRecursively(target);
                setImportState("failed", 0, "No se pudo importar la carpeta: " + safeMessage(error));
            }
        }, "DragonLR-Mod-Folder-Import").start();
    }

    private String queryDocumentName(Activity activity, Uri document) {
        try (Cursor cursor = activity.getContentResolver().query(document,
                new String[] { android.provider.DocumentsContract.Document.COLUMN_DISPLAY_NAME },
                null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                String name = cursor.getString(0);
                if (name != null && !name.trim().isEmpty()) return new File(name).getName();
            }
        } catch (Exception ignored) { }
        return "Contenido importado";
    }

    private void copySafTree(Activity activity, Uri tree, String documentId, File destination,
                             int section, int depth, int[] copied) throws Exception {
        if (depth > 20 || copied[0] >= 5000) throw new java.io.IOException("La carpeta supera los límites de seguridad.");
        Uri children = android.provider.DocumentsContract.buildChildDocumentsUriUsingTree(tree, documentId);
        try (Cursor cursor = activity.getContentResolver().query(children,
                new String[] {
                    android.provider.DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                    android.provider.DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                    android.provider.DocumentsContract.Document.COLUMN_MIME_TYPE
                }, null, null, null)) {
            if (cursor == null) throw new java.io.IOException("No se pudo leer la carpeta seleccionada.");
            while (cursor.moveToNext()) {
                String childId = cursor.getString(0);
                String name = cursor.getString(1);
                String mime = cursor.getString(2);
                if (name == null || name.isEmpty() || name.equals(".") || name.equals("..")) continue;
                String safeName = new File(name).getName();
                if (safeName.isEmpty()) continue;
                File output = new File(destination, safeName);
                if (android.provider.DocumentsContract.Document.MIME_TYPE_DIR.equals(mime)) {
                    if (!output.isDirectory() && !output.mkdirs()) throw new java.io.IOException("No se pudo crear " + safeName);
                    copySafTree(activity, tree, childId, output, section, depth + 1, copied);
                } else {
                    if (output.exists()) {
                        int dot = safeName.lastIndexOf('.');
                        String base = dot > 0 ? safeName.substring(0, dot) : safeName;
                        String ext = dot > 0 ? safeName.substring(dot) : "";
                        int suffix = 2;
                        do { output = new File(destination, base + " (" + (suffix++) + ")" + ext); }
                        while (output.exists());
                    }
                    Uri fileUri = android.provider.DocumentsContract.buildDocumentUriUsingTree(tree, childId);
                    try (InputStream input = activity.getContentResolver().openInputStream(fileUri);
                         FileOutputStream out = new FileOutputStream(output)) {
                        if (input == null) throw new java.io.IOException("No se pudo leer " + safeName);
                        byte[] buffer = new byte[65536]; int n;
                        while ((n = input.read(buffer)) != -1) out.write(buffer, 0, n);
                        out.getFD().sync();
                    }
                    copied[0]++;
                }
            }
        }
    }

    private void importModUris(Activity activity, java.util.ArrayList<Uri> uris, int section) {
        new Thread(() -> {
            int count = 0; String error = "";
            try {
                File destination = section == 1 ? activeRoot(1) : activeRoot(section);
                if (destination == null || (!destination.isDirectory() && !destination.mkdirs())) throw new java.io.IOException("No se pudo preparar la carpeta de destino.");
                for (Uri uri : uris) {
                    String name = displayName(activity, uri);
                    String lower = name.toLowerCase(java.util.Locale.ROOT);
                    if (section == 1 && !lower.endsWith(".lua")) continue;
                    if (section == 5 && !(lower.endsWith(".unk") || lower.equals("maps.txt"))) continue;
                    if (section == 6 && !(lower.endsWith(".mp3") || lower.endsWith(".wav") || lower.endsWith(".flac") || lower.endsWith(".adx") || lower.endsWith(".m4a"))) continue;
                    if (section == 7 && !lower.endsWith(".pak")) continue;
                    if (section == 7) {
                        importCharacterPak(activity, uri, name, destination);
                        count++;
                        continue;
                    }
                    if (section == 1) {
                        String folder = name.substring(0, name.length() - 4);
                        File target = new File(destination, folder);
                        int suffix=2; while(target.exists()) target=new File(destination, folder+" ("+(suffix++)+")");
                        if (!target.mkdirs()) throw new java.io.IOException("No se pudo crear la carpeta del Mod Lua.");
                        File output = new File(target, "mod.lua");
                        try (InputStream in=activity.getContentResolver().openInputStream(uri); FileOutputStream out=new FileOutputStream(output)) {
                            if(in==null) throw new java.io.IOException("No se pudo leer "+name);
                            byte[] buf=new byte[65536]; int n; while((n=in.read(buf))!=-1) out.write(buf,0,n); out.getFD().sync();
                        }
                    } else {
                        File output = new File(destination, name); int suffix=2;
                        while(output.exists()) { int dot=name.lastIndexOf('.'); String base=dot>0?name.substring(0,dot):name; String ext=dot>0?name.substring(dot):""; output=new File(destination,base+" ("+(suffix++)+")"+ext); }
                        try (InputStream in=activity.getContentResolver().openInputStream(uri); FileOutputStream out=new FileOutputStream(output)) {
                            if(in==null) throw new java.io.IOException("No se pudo leer "+name);
                            byte[] buf=new byte[65536]; int n; while((n=in.read(buf))!=-1) out.write(buf,0,n); out.getFD().sync();
                        }
                    }
                    count++;
                }
                if (count == 0) error = "No se encontraron archivos compatibles para esta categoría.";
            } catch (Exception failure) { error = failure.getMessage() == null ? "Error de importación." : failure.getMessage(); }
            final int imported = count; final String message = error;
            setImportState(imported > 0 ? "completed" : "failed", imported > 0 ? 100 : 0,
                imported > 0 ? imported + " archivo(s) añadido(s)." : message);
        }, "DragonLR-Mod-Import").start();
    }



    @UsedByGodot public String getAvailableUiLanguages() {
        JSONArray result = new JSONArray();
        try {
            String selected = getSelectedFolder();
            if (!isSafeFolder(selected)) return result.toString();
            File base = new File(new File(new File(getActivity().getFilesDir(), "gamedata"), selected), "translations/ui");
            if (!base.isDirectory()) {
                File external = getActivity().getExternalFilesDir(null);
                if (external != null) base = new File(new File(new File(external, "gamedata"), selected), "translations/ui");
            }
            File[] files = base.listFiles((dir, name) -> name.toLowerCase(java.util.Locale.ROOT).endsWith(".json"));
            if (files == null) return result.toString();
            java.util.Arrays.sort(files, (a,b) -> a.getName().compareToIgnoreCase(b.getName()));
            for (File file : files) {
                if (result.length() >= 100) break;
                try (InputStream input = new FileInputStream(file)) {
                    byte[] bytes = new byte[(int)Math.min(file.length(), 256 * 1024)];
                    int read = input.read(bytes);
                    if (read <= 0) continue;
                    JSONObject data = new JSONObject(new String(bytes, 0, read, StandardCharsets.UTF_8));
                    String locale = data.optString("locale", "");
                    String name = data.optString("name", "");
                    if (!locale.isEmpty() && !name.isEmpty() && data.has("labels")) {
                        JSONObject item = new JSONObject();
                        item.put("locale", locale); item.put("name", name);
                        result.put(item);
                    }
                } catch (Exception ignored) { }
            }
        } catch (Exception ignored) { }
        return result.toString();
    }

    @UsedByGodot public String getDiagnosticReport() {
        Activity activity = getActivity();
        if (activity == null) return "Diagnóstico Android no disponible.";
        try {
            File external = activity.getExternalFilesDir(null);
            if (external == null) return "El almacenamiento externo privado no está disponible.";
            File dir = new File(external, "logs");
            File[] logs = dir.listFiles((folder, name) -> name.endsWith(".txt"));
            if (logs == null || logs.length == 0) return "Todavía no hay registros de diagnóstico Android.";
            java.util.Arrays.sort(logs, (a,b) -> Long.compare(b.lastModified(), a.lastModified()));
            File latest = logs[0];
            try (InputStream input = new FileInputStream(latest)) {
                long skip = Math.max(0L, latest.length() - 180L * 1024L);
                while (skip > 0) { long n = input.skip(skip); if (n <= 0) break; skip -= n; }
                java.io.ByteArrayOutputStream output = new java.io.ByteArrayOutputStream();
                byte[] buffer = new byte[8192]; int count;
                while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
                return "Registro: " + latest.getName() + "\n\n" + output.toString("UTF-8");
            }
        } catch (Exception error) {
            return "No se pudo leer el registro: " + safeMessage(error);
        }
    }

}
