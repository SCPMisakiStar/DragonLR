package com.dragonlr.bt3;

import android.content.Context;
import android.content.SharedPreferences;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/**
 * Export/import of the user's configuration and named configuration profiles.
 *
 * A snapshot is one JSON document with three parts: the engine settings
 * (bt3_settings.txt as key/value strings) and the launcher preferences (typed).
 * Device-specific or sensitive data is never included: absolute paths, content
 * URIs, library/ISO data, diagnostics and the character-integrity store.
 */
final class ConfigProfiles {
    static final int FORMAT = 1;
    static final String MIME = "application/json";
    static final String DEFAULT_FILE = "dragonlr-config.json";

    /** Launcher preference stores that carry user settings. */
    static final String[] PREF_STORES = {
            "dragonlr_game_settings",
            "dragonlr_launcher_video",
            "dragonlr_launcher_music",
            "dragonlr_launcher_layers",
    };
    /** Engine keys measured on this device; they must not travel to another one. */
    private static final Set<String> ENGINE_EXCLUDED = new HashSet<>(
            Arrays.asList("gpu_targets_peak"));
    private static final int MAX_BYTES = 256 * 1024;
    private static final int MAX_VALUE = 512;

    private ConfigProfiles() { }

    private static boolean deviceSpecific(String key, Object value) {
        String lower = key.toLowerCase(Locale.ROOT);
        if (lower.contains("path") || lower.contains("uri") || lower.endsWith("_name")
                || lower.contains("token") || lower.contains("secret")) return true;
        if (value instanceof String) {
            String text = (String) value;
            return text.startsWith("/") || text.startsWith("content:") || text.startsWith("file:");
        }
        return false;
    }

    private static boolean validKey(String key) {
        return key != null && key.matches("[A-Za-z0-9_.\\-]{1,64}");
    }

    static JSONObject snapshot(Context context, Map<String, String> engine) throws JSONException {
        JSONObject root = new JSONObject();
        root.put("app", "DragonLR");
        root.put("format", FORMAT);
        root.put("created", System.currentTimeMillis());
        JSONObject engineJson = new JSONObject();
        for (Map.Entry<String, String> entry : engine.entrySet()) {
            if (ENGINE_EXCLUDED.contains(entry.getKey()) || !validKey(entry.getKey())) continue;
            engineJson.put(entry.getKey(), entry.getValue());
        }
        root.put("engine", engineJson);
        JSONObject prefsJson = new JSONObject();
        for (String store : PREF_STORES) {
            SharedPreferences prefs = context.getSharedPreferences(store, Context.MODE_PRIVATE);
            JSONObject storeJson = new JSONObject();
            for (Map.Entry<String, ?> entry : prefs.getAll().entrySet()) {
                Object value = entry.getValue();
                if (!validKey(entry.getKey()) || value == null || deviceSpecific(entry.getKey(), value)) continue;
                JSONObject typed = new JSONObject();
                if (value instanceof Boolean) typed.put("t", "b");
                else if (value instanceof Integer) typed.put("t", "i");
                else if (value instanceof Long) typed.put("t", "l");
                else if (value instanceof Float) typed.put("t", "f");
                else if (value instanceof String) typed.put("t", "s");
                else continue;
                typed.put("v", value);
                storeJson.put(entry.getKey(), typed);
            }
            prefsJson.put(store, storeJson);
        }
        root.put("launcher", prefsJson);
        return root;
    }

    /** Parses and validates a document; returns null if it is not a DragonLR configuration. */
    static JSONObject parse(InputStream input) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buffer = new byte[8192];
        int count;
        while ((count = input.read(buffer)) != -1) {
            out.write(buffer, 0, count);
            if (out.size() > MAX_BYTES) throw new IOException("Archivo demasiado grande.");
        }
        try {
            JSONObject root = new JSONObject(new String(out.toByteArray(), StandardCharsets.UTF_8));
            if (!"DragonLR".equals(root.optString("app")) || root.optInt("format", 0) != FORMAT
                    || !root.has("engine") || !root.has("launcher")) return null;
            return root;
        } catch (JSONException error) {
            return null;
        }
    }

    /** Engine map to write: the snapshot's keys plus device-measured keys kept from the current file. */
    static Map<String, String> mergedEngine(JSONObject root, Map<String, String> current) {
        Map<String, String> result = new LinkedHashMap<>();
        for (String key : ENGINE_EXCLUDED) {
            if (current.containsKey(key)) result.put(key, current.get(key));
        }
        JSONObject engine = root.optJSONObject("engine");
        if (engine == null) return result;
        java.util.Iterator<String> keys = engine.keys();
        while (keys.hasNext()) {
            String key = keys.next();
            String value = engine.optString(key, null);
            if (!validKey(key) || value == null || value.length() > MAX_VALUE
                    || value.indexOf('\n') >= 0 || value.indexOf('\r') >= 0
                    || ENGINE_EXCLUDED.contains(key)) continue;
            result.put(key, value);
        }
        return result;
    }

    /** Applies the launcher preferences. Keys not present in the snapshot are reset to their default. */
    static void applyLauncher(Context context, JSONObject root) {
        JSONObject launcher = root.optJSONObject("launcher");
        if (launcher == null) return;
        for (String store : PREF_STORES) {
            JSONObject storeJson = launcher.optJSONObject(store);
            if (storeJson == null) continue;
            SharedPreferences prefs = context.getSharedPreferences(store, Context.MODE_PRIVATE);
            SharedPreferences.Editor editor = prefs.edit();
            for (Map.Entry<String, ?> entry : prefs.getAll().entrySet()) {
                if (!deviceSpecific(entry.getKey(), entry.getValue())) editor.remove(entry.getKey());
            }
            java.util.Iterator<String> keys = storeJson.keys();
            while (keys.hasNext()) {
                String key = keys.next();
                JSONObject typed = storeJson.optJSONObject(key);
                if (typed == null || !validKey(key)) continue;
                String type = typed.optString("t");
                try {
                    switch (type) {
                        case "b": editor.putBoolean(key, typed.getBoolean("v")); break;
                        case "i": editor.putInt(key, typed.getInt("v")); break;
                        case "l": editor.putLong(key, typed.getLong("v")); break;
                        case "f": editor.putFloat(key, (float) typed.getDouble("v")); break;
                        case "s": {
                            String text = typed.getString("v");
                            if (text.length() <= MAX_VALUE && !deviceSpecific(key, text)) editor.putString(key, text);
                            break;
                        }
                        default: break;
                    }
                } catch (JSONException ignored) { }
            }
            editor.apply();
        }
    }

    // ---- named profiles, private storage -------------------------------------------------

    static String cleanName(String raw) {
        if (raw == null) return "";
        StringBuilder out = new StringBuilder();
        for (int i = 0; i < raw.length() && out.length() < 32; i++) {
            char c = raw.charAt(i);
            if (Character.isLetterOrDigit(c) || c == ' ' || c == '.' || c == '_' || c == '-') out.append(c);
        }
        String name = out.toString().trim();
        while (name.startsWith(".")) name = name.substring(1).trim();
        return name;
    }

    private static File dir(Context context) {
        File dir = new File(context.getFilesDir(), "profiles");
        if (!dir.isDirectory()) dir.mkdirs();
        return dir;
    }

    static List<String> list(Context context) {
        List<String> names = new ArrayList<>();
        File[] files = dir(context).listFiles();
        if (files != null) {
            for (File file : files) {
                String name = file.getName();
                if (file.isFile() && name.endsWith(".json")) names.add(name.substring(0, name.length() - 5));
            }
        }
        Collections.sort(names, String.CASE_INSENSITIVE_ORDER);
        return names;
    }

    static boolean exists(Context context, String name) {
        return new File(dir(context), name + ".json").isFile();
    }

    static void save(Context context, String name, JSONObject snapshot) throws IOException {
        File file = new File(dir(context), name + ".json");
        File temp = new File(dir(context), name + ".json.tmp");
        try (FileOutputStream output = new FileOutputStream(temp)) {
            output.write(snapshot.toString().getBytes(StandardCharsets.UTF_8));
            output.getFD().sync();
        }
        if (!temp.renameTo(file)) {
            temp.delete();
            throw new IOException("No se pudo guardar el perfil.");
        }
    }

    static JSONObject load(Context context, String name) throws IOException {
        try (InputStream input = new java.io.FileInputStream(new File(dir(context), name + ".json"))) {
            return parse(input);
        }
    }

    static boolean delete(Context context, String name) {
        return new File(dir(context), name + ".json").delete();
    }
}
