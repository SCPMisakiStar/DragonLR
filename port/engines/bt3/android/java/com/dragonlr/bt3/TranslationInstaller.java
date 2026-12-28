package com.dragonlr.bt3;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Installs, lists and exports the engine's translation catalogs.
 *
 * The engine reads {@code <gamedata>/game-text/translations/{labels,ui,port}/<locale>.json}
 * (menu_translation.c). A catalog is only installed here after it passes the checks the
 * engine makes on its header: schema_version 1, a locale equal to the file name, a name
 * and a "labels" object. The kind of a catalog is taken from its entry ids.
 */
final class TranslationInstaller {
    static final String[] KINDS = {"labels", "ui", "port"};
    static final String[] KIND_NAMES = {"Etiquetas de menús", "Interfaz del juego", "Textos del port"};
    private static final int MAX_BYTES = 32 * 1024 * 1024;
    private static final Pattern LOCALE = Pattern.compile("[a-z]{2,3}(-[A-Za-z]{2,3})?");
    private static final Pattern HEADER_LOCALE = Pattern.compile("\"locale\"\\s*:\\s*\"([^\"]{1,15})\"");
    private static final Pattern HEADER_NAME = Pattern.compile("\"name\"\\s*:\\s*\"([^\"]{1,48})\"");

    private TranslationInstaller() { }

    static File root(File gameData) {
        return new File(new File(gameData, "game-text"), "translations");
    }

    /** Result of one import: {@code error == null} means installed. */
    static final class Result {
        final String file;
        final String error;
        final String detail;
        Result(String file, String error, String detail) { this.file = file; this.error = error; this.detail = detail; }
    }

    static String kindOfId(String id) {
        if (id.startsWith("pzs3us1/") || id.startsWith("pzs3eu1/")) return "ui";
        if (id.startsWith("quit/") || id.startsWith("net/") || id.startsWith("region/")
                || id.startsWith("update/") || id.startsWith("tbo/")) return "port";
        return "labels";
    }

    static Result install(File gameData, String sourceName, InputStream input) {
        try {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[64 * 1024];
            int count;
            while ((count = input.read(buffer)) != -1) {
                out.write(buffer, 0, count);
                if (out.size() > MAX_BYTES) return new Result(sourceName, "El archivo es demasiado grande.", null);
            }
            JSONObject json = new JSONObject(new String(out.toByteArray(), StandardCharsets.UTF_8));
            if (json.optInt("schema_version", 0) != 1) return new Result(sourceName, "schema_version debe ser 1.", null);
            String locale = json.optString("locale", "");
            String name = json.optString("name", "");
            JSONObject labels = json.optJSONObject("labels");
            if (!LOCALE.matcher(locale).matches()) return new Result(sourceName, "El código de idioma (locale) debe ser como es, fr o pt-BR.", null);
            if (locale.equalsIgnoreCase("en")) return new Result(sourceName, "El inglés original no se puede reemplazar.", null);
            if (name.isEmpty() || name.length() >= 48) return new Result(sourceName, "Falta el nombre del idioma (name).", null);
            if (labels == null || labels.length() == 0) return new Result(sourceName, "No contiene textos (labels).", null);
            Iterator<String> keys = labels.keys();
            String kind = kindOfId(keys.next());
            File directory = new File(root(gameData), kind);
            if (!directory.isDirectory() && !directory.mkdirs()) return new Result(sourceName, "No se pudo crear la carpeta de idiomas.", null);
            File target = new File(directory, locale + ".json");
            File temp = new File(directory, locale + ".json.tmp");
            try (FileOutputStream output = new FileOutputStream(temp)) {
                output.write(out.toByteArray());
                output.getFD().sync();
            }
            if (!temp.renameTo(target)) {
                temp.delete();
                return new Result(sourceName, "No se pudo guardar el archivo.", null);
            }
            return new Result(sourceName, null, name + " (" + locale + ") · " + KIND_NAMES[indexOf(kind)]
                    + " · " + labels.length() + " textos");
        } catch (JSONException error) {
            return new Result(sourceName, "No es un JSON válido.", null);
        } catch (IOException | RuntimeException error) {
            return new Result(sourceName, "No se pudo leer: " + error.getMessage(), null);
        }
    }

    private static int indexOf(String kind) {
        for (int i = 0; i < KINDS.length; i++) if (KINDS[i].equals(kind)) return i;
        return 0;
    }

    /** Languages installed in any of the three folders (and the legacy launcher folder): {locale, name}. */
    static List<String[]> list(File gameData) {
        Map<String, String[]> found = new LinkedHashMap<>();
        List<File> directories = new ArrayList<>();
        for (String kind : KINDS) directories.add(new File(root(gameData), kind));
        directories.add(new File(new File(gameData, "translations"), "ui"));
        for (File directory : directories) {
            File[] files = directory.listFiles((dir, n) -> n.toLowerCase(java.util.Locale.ROOT).endsWith(".json"));
            if (files == null) continue;
            for (File file : files) {
                String[] header = header(file);
                if (header != null && !header[0].equalsIgnoreCase("en") && !found.containsKey(header[0])) {
                    found.put(header[0], header);
                }
            }
        }
        List<String[]> result = new ArrayList<>(found.values());
        java.util.Collections.sort(result, (a, b) -> a[1].compareToIgnoreCase(b[1]));
        return result;
    }

    /** Reads only the start of the file; the catalogs put locale and name before their texts. */
    private static String[] header(File file) {
        try (InputStream input = new FileInputStream(file)) {
            byte[] buffer = new byte[4096];
            int count = input.read(buffer);
            if (count <= 0) return null;
            String head = new String(buffer, 0, count, StandardCharsets.UTF_8);
            Matcher locale = HEADER_LOCALE.matcher(head);
            Matcher name = HEADER_NAME.matcher(head);
            if (!locale.find() || !name.find()) return null;
            String fileLocale = file.getName().substring(0, file.getName().length() - 5);
            if (!fileLocale.equals(locale.group(1))) return null;
            return new String[] {locale.group(1), name.group(1)};
        } catch (IOException error) {
            return null;
        }
    }

    static File source(File gameData, String kind) {
        return new File(new File(root(gameData), kind), "en.json");
    }

    static void copyTo(File source, OutputStream output) throws IOException {
        try (InputStream input = new FileInputStream(source)) {
            byte[] buffer = new byte[64 * 1024];
            int count;
            while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
        }
    }
}
