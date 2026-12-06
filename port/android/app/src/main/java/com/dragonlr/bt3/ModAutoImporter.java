package com.dragonlr.bt3;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Installs a mod of any kind from a staged folder: the launcher copies what the player picked (files, a folder, ZIP or
 * .pak archives) into a temporary folder, and this class looks at what is in it and puts each piece where the game
 * reads it:
 *
 *   folder with mod.lua / a lone .lua      -> gamedata/mods/<name>/            (Lua mods)
 *   folder with character.json             -> gamedata/mods/characters/<name>/ (character packages)
 *   .unk, maps.txt                         -> stages/                          (added stages)
 *   .mp3 .wav .flac .adx                   -> songs/                           (added music)
 *   .m4a .aac .ogg .opus                   -> songs/, decoded to .wav
 *   .png .dds                              -> textures/                        (replacement textures, PCSX2 naming)
 *   .jpg .jpeg .bmp .webp                  -> textures/, converted to .png
 *   anything else (BT3's own resources)    -> gamedata/mods/, with its folders  (read by the engine's resource loader)
 *
 * What it does NOT do: it does not convert images or sounds into BT3's own binary resource formats (that needs the
 * resource ID of each file), and it does not open archives that are not ZIP (a proprietary .pak). Both are reported
 * in the summary instead of being installed as if they worked.
 */
final class ModAutoImporter {
    interface Host {
        File modsDirectory();
        File charactersDirectory();
        File stagesDirectory();
        File songsDirectory();
        File texturesDirectory();
        File uniqueDestination(File directory, String name) throws IOException;
        void decodeAudioToWav(File input, File output) throws Exception;
    }

    static final class Report {
        final Map<String, Integer> installed = new LinkedHashMap<>();
        final List<String> notes = new ArrayList<>();

        void add(String kind) { installed.put(kind, installed.containsKey(kind) ? installed.get(kind) + 1 : 1); }

        int total() {
            int sum = 0;
            for (int value : installed.values()) sum += value;
            return sum;
        }

        String text() {
            StringBuilder out = new StringBuilder();
            if (installed.isEmpty()) out.append("No se instaló nada.\n");
            for (Map.Entry<String, Integer> entry : installed.entrySet()) {
                out.append("• ").append(entry.getValue()).append("  ").append(entry.getKey()).append('\n');
            }
            if (!notes.isEmpty()) {
                out.append('\n');
                int shown = 0;
                for (String note : notes) {
                    if (++shown > 12) { out.append("… y ").append(notes.size() - 12).append(" avisos más.\n"); break; }
                    out.append("– ").append(note).append('\n');
                }
            }
            return out.toString().trim();
        }
    }

    private static final int MAX_ENTRIES = 20000;
    private static final long MAX_BYTES = 3L << 30; // 3 GB extracted from the archives of one import
    private final Host host;
    private final Report report = new Report();
    private final List<File> extractedRoots = new ArrayList<>(); // (the folders the archives were opened into)
    private long extractedBytes;
    private int extractedEntries;

    private ModAutoImporter(Host host) { this.host = host; }

    static Report install(File staged, Host host) throws Exception {
        ModAutoImporter importer = new ModAutoImporter(host);
        importer.expandArchives(staged, 0);
        importer.route(staged, staged);
        return importer.report;
    }

    // ---- archives ----

    private static boolean isZip(File file) {
        try (InputStream in = new FileInputStream(file)) {
            byte[] magic = new byte[4];
            return in.read(magic) == 4 && magic[0] == 'P' && magic[1] == 'K' && magic[2] == 3 && magic[3] == 4;
        } catch (IOException error) {
            return false;
        }
    }

    private void expandArchives(File directory, int depth) throws Exception {
        File[] children = directory.listFiles();
        if (children == null) return;
        for (File child : children) {
            if (child.isDirectory()) { expandArchives(child, depth); continue; }
            String lower = child.getName().toLowerCase(Locale.ROOT);
            boolean candidate = lower.endsWith(".zip") || lower.endsWith(".pak") || lower.endsWith(".mod") || lower.endsWith(".pk3");
            if (!candidate) continue;
            if (!isZip(child)) {
                report.notes.add(child.getName() + ": no es un archivo ZIP (formato propietario). No se puede abrir; extráelo antes con su herramienta.");
                continue;
            }
            if (depth >= 2) { report.notes.add(child.getName() + ": archivo dentro de archivos demasiado anidado; se omitió."); continue; }
            String base = child.getName().substring(0, child.getName().lastIndexOf('.'));
            File target = new File(child.getParentFile(), base);
            for (int n = 2; target.exists(); n++) target = new File(child.getParentFile(), base + " (" + n + ")");
            if (!target.mkdirs()) throw new IOException("No se pudo crear la carpeta temporal de " + child.getName());
            extractZip(child, target);
            extractedRoots.add(target);
            child.delete();
            expandArchives(target, depth + 1);
        }
    }

    private void extractZip(File archive, File target) throws IOException {
        byte[] buffer = new byte[65536];
        String root = target.getCanonicalPath() + File.separator;
        try (ZipInputStream zip = new ZipInputStream(new FileInputStream(archive))) {
            ZipEntry entry;
            while ((entry = zip.getNextEntry()) != null) {
                if (++extractedEntries > MAX_ENTRIES) throw new IOException("El paquete supera el límite de elementos.");
                String name = entry.getName() == null ? "" : entry.getName().replace('\\', '/');
                if (name.isEmpty() || name.indexOf(0) >= 0 || name.startsWith("/") || name.matches("^[A-Za-z]:.*")) {
                    throw new IOException(archive.getName() + " contiene una ruta no válida.");
                }
                File out = new File(target, name);
                if (!out.getCanonicalPath().startsWith(root) && !out.getCanonicalPath().equals(target.getCanonicalPath())) {
                    throw new IOException(archive.getName() + " intenta salir de su carpeta.");
                }
                if (entry.isDirectory()) { out.mkdirs(); continue; }
                File parent = out.getParentFile();
                if (parent != null && !parent.isDirectory() && !parent.mkdirs()) throw new IOException("No se pudo crear " + parent.getName());
                try (FileOutputStream stream = new FileOutputStream(out)) {
                    int count;
                    while ((count = zip.read(buffer)) != -1) {
                        extractedBytes += count;
                        if (extractedBytes > MAX_BYTES) throw new IOException("El paquete se expande por encima del límite de tamaño.");
                        stream.write(buffer, 0, count);
                    }
                }
            }
        }
    }

    // ---- routing ----

    private static boolean hasFile(File directory, String name) {
        File[] files = directory.listFiles();
        if (files == null) return false;
        for (File file : files) if (file.isFile() && file.getName().equalsIgnoreCase(name)) return true;
        return false;
    }

    private void route(File root, File directory) throws Exception {
        File[] children = directory.listFiles();
        if (children == null) return;
        // A folder that is a unit (a Lua mod or a character) is installed whole, with the folders inside it.
        if (directory != root && hasFile(directory, "character.json")) {
            copyTree(directory, host.uniqueDestination(host.charactersDirectory(), directory.getName()));
            report.add("personaje (paquete con character.json)");
            return;
        }
        if (directory != root && hasFile(directory, "mod.lua")) {
            copyTree(directory, host.uniqueDestination(host.modsDirectory(), directory.getName()));
            report.add("mod Lua (carpeta con mod.lua)");
            return;
        }
        if (directory == root && hasFile(directory, "character.json")) {
            copyTree(directory, host.uniqueDestination(host.charactersDirectory(), "personaje"));
            report.add("personaje (paquete con character.json)");
            return;
        }
        if (directory == root && hasFile(directory, "mod.lua")) {
            copyTree(directory, host.uniqueDestination(host.modsDirectory(), "mod"));
            report.add("mod Lua (carpeta con mod.lua)");
            return;
        }
        for (File child : children) {
            if (child.isDirectory()) route(root, child);
            else routeFile(root, child);
        }
    }

    private void routeFile(File root, File file) throws Exception {
        String name = file.getName();
        String lower = name.toLowerCase(Locale.ROOT);
        if (lower.endsWith(".lua")) {
            String stem = name.substring(0, name.length() - 4);
            File folder = host.uniqueDestination(host.modsDirectory(), stem);
            if (!folder.mkdirs()) throw new IOException("No se pudo crear la carpeta del mod Lua.");
            copyFile(file, new File(folder, "mod.lua"));
            report.add("mod Lua (archivo suelto)");
        } else if (lower.endsWith(".unk") || lower.equals("maps.txt")) {
            copyInto(file, host.stagesDirectory(), name);
            report.add(lower.equals("maps.txt") ? "manifiesto de escenarios (maps.txt)" : "escenario (.unk)");
        } else if (lower.endsWith(".mp3") || lower.endsWith(".wav") || lower.endsWith(".flac") || lower.endsWith(".adx")) {
            if (looksLikeVoice(root, file)) { installNative(root, file, "voz (se instala tal cual; el motor la lee solo en su formato nativo)"); return; }
            copyInto(file, host.songsDirectory(), name);
            report.add("canción");
        } else if (lower.endsWith(".m4a") || lower.endsWith(".aac") || lower.endsWith(".ogg") || lower.endsWith(".opus")) {
            File songs = host.songsDirectory();
            if (!songs.isDirectory() && !songs.mkdirs()) throw new IOException("No se pudo crear la carpeta de canciones.");
            try {
                host.decodeAudioToWav(file, host.uniqueDestination(songs, name.substring(0, name.lastIndexOf('.')) + ".wav"));
                report.add("canción (convertida a .wav)");
            } catch (Exception error) {
                report.notes.add(name + ": no se pudo convertir el audio (" + (error.getMessage() == null ? "formato no admitido" : error.getMessage()) + ").");
            }
        } else if (lower.endsWith(".png") || lower.endsWith(".dds")) {
            copyTexture(root, file, name);
            report.add("textura de reemplazo (" + lower.substring(lower.lastIndexOf('.') + 1) + ")");
        } else if (lower.endsWith(".jpg") || lower.endsWith(".jpeg") || lower.endsWith(".bmp") || lower.endsWith(".webp")) {
            Bitmap bitmap = BitmapFactory.decodeFile(file.getAbsolutePath());
            if (bitmap == null) {
                report.notes.add(name + ": no se pudo leer la imagen.");
                return;
            }
            File converted = new File(file.getParentFile(), name.substring(0, name.lastIndexOf('.')) + ".png");
            try (FileOutputStream stream = new FileOutputStream(converted)) {
                bitmap.compress(Bitmap.CompressFormat.PNG, 100, stream);
            } finally {
                bitmap.recycle();
            }
            copyTexture(root, converted, converted.getName());
            report.add("textura de reemplazo (convertida a .png)");
        } else if (lower.endsWith(".zip") || lower.endsWith(".pak") || lower.endsWith(".mod") || lower.endsWith(".pk3")) {
            // an archive that could not be opened: already reported
        } else if (lower.equals("readme.txt") || lower.endsWith(".md") || lower.equals("license.txt") || lower.equals("credits.txt")) {
            // documentation of the mod: not installed
        } else {
            installNative(root, file, "recurso nativo de BT3");
        }
    }

    private static boolean looksLikeVoice(File root, File file) {
        String relative = relative(root, file).toLowerCase(Locale.ROOT);
        return relative.contains("/voice") || relative.contains("/voz") || relative.contains("/voces") || relative.startsWith("voice")
                || relative.startsWith("voz");
    }

    private void installNative(File root, File file, String kind) throws Exception {
        File destination = new File(host.modsDirectory(), strippedRelative(root, file));
        copyFile(file, destination);
        report.add(kind);
    }

    private void copyTexture(File root, File file, String name) throws Exception {
        // a folder named "textures" inside the mod is kept as it is (the engine reads the whole tree)
        String relative = relative(root, file).replace('\\', '/');
        int at = relative.toLowerCase(Locale.ROOT).lastIndexOf("textures/");
        String inside = at >= 0 ? relative.substring(at + "textures/".length()) : name;
        copyFile(file, new File(host.texturesDirectory(), inside.isEmpty() ? name : inside));
    }

    private static String relative(File root, File file) {
        String base = root.getAbsolutePath();
        String path = file.getAbsolutePath();
        String rel = path.startsWith(base) ? path.substring(base.length()) : file.getName();
        while (rel.startsWith("/")) rel = rel.substring(1);
        return rel;
    }

    // a single wrapper folder around the whole mod ("MyMod/…") is not kept: the resources go under gamedata/mods as the mod laid them out
    private String strippedRelative(File root, File file) {
        for (File opened : extractedRoots) { // inside an opened archive: the paths start at the archive's own root
            if (file.getAbsolutePath().startsWith(opened.getAbsolutePath() + File.separator)) {
                return relative(opened, file).replace('\\', '/');
            }
        }
        String relative = relative(root, file).replace('\\', '/');
        File[] top = root.listFiles();
        if (top != null && top.length == 1 && top[0].isDirectory() && relative.contains("/")) {
            relative = relative.substring(relative.indexOf('/') + 1);
        }
        return relative;
    }

    // ---- copying ----

    private static void copyInto(File file, File directory, String name) throws IOException {
        if (!directory.isDirectory() && !directory.mkdirs()) throw new IOException("No se pudo crear " + directory.getName());
        File target = new File(directory, name);
        copyFile(file, target);
    }

    private static void copyTree(File from, File to) throws IOException {
        if (!to.isDirectory() && !to.mkdirs()) throw new IOException("No se pudo crear " + to.getName());
        File[] children = from.listFiles();
        if (children == null) return;
        for (File child : children) {
            File target = new File(to, child.getName());
            if (child.isDirectory()) copyTree(child, target);
            else copyFile(child, target);
        }
    }

    private static void copyFile(File from, File to) throws IOException {
        File parent = to.getParentFile();
        if (parent != null && !parent.isDirectory() && !parent.mkdirs()) throw new IOException("No se pudo crear " + parent.getName());
        byte[] buffer = new byte[65536];
        try (InputStream in = new FileInputStream(from); FileOutputStream out = new FileOutputStream(to)) {
            int count;
            while ((count = in.read(buffer)) != -1) out.write(buffer, 0, count);
            out.getFD().sync();
        }
    }
}
