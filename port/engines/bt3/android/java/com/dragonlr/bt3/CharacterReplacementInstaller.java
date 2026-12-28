package com.dragonlr.bt3;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Installs a character REPLACEMENT package: the ZIP that Avanzado > Personajes extracts, after the files in it were edited
 * or replaced, goes back into the game as loose files under {@code mods/pzs3us1/<id-1>.bin}, which the engine reads
 * instead of the disc's (port/src/plat_file.c). Nothing is added to the character-select screen: the fighter that
 * answers to that slot is the one that changes.
 *
 * What is checked before anything is written (a file that fails stops the whole install): the manifest, that every file's
 * id belongs to the slot (a package cannot write other ids), the destination buffer the loader gives each kind of file
 * (docs/port/character_mod_runtime_design.md, sector-rounded), and the container layout (docs/port/character_packs.md);
 * models must carry "pmdl" as their third entry. That a file passes says it is well-formed, not that it plays.
 */
final class CharacterReplacementInstaller {
    static final String META_DIR = ".dragonlr-characters";
    private static final long MAX_ENTRY = 4L * 1024 * 1024;
    private static final long MAX_TOTAL = 48L * 1024 * 1024;
    private static final int SECTOR = 2048;
    private static final int PART1_LAST = 0xD47;

    private CharacterReplacementInstaller() { }

    static final class Result {
        final boolean ok;
        final String message;
        Result(boolean ok, String message) { this.ok = ok; this.message = message; }
    }

    /** Role and destination capacity of a file id for a slot, or null if the id does not belong to the slot. */
    private static long capacityOf(int slot, int id, String[] role) {
        int model = 0x590 + slot * 10;
        if (id >= model && id < model + 8) { role[0] = "model"; return 0xCE000; }
        if (id == model + 8) { role[0] = "animation"; return 0x160800; }
        if (id == model + 9) { role[0] = "animation"; return 0xCE800; }
        if (id == 8 + slot * 2 || id == 9 + slot * 2) { role[0] = "side"; return 0x1000; }
        if (id == 0xBDA + slot || id == 0xC7B + slot) { role[0] = "voice"; return 0x90800; }
        return -1;
    }

    private static long u32(byte[] d, int at) {
        return (d[at] & 0xFFL) | (d[at + 1] & 0xFFL) << 8 | (d[at + 2] & 0xFFL) << 16 | (d[at + 3] & 0xFFL) << 24;
    }

    /** Offset-table container check: count, count+1 offsets non-decreasing, the last equal to the size. */
    private static String containerError(byte[] d) {
        if (d.length < 8) return "demasiado corto";
        long count = u32(d, 0);
        if (count < 1 || count > 4096 || 4 + 4 * (count + 1) > d.length) return "tabla de bloques inválida";
        long prev = 0;
        for (int i = 0; i <= count; i++) {
            long off = u32(d, 4 + 4 * i);
            if (off < prev || off > d.length) return "offsets fuera de orden o fuera del archivo";
            prev = off;
        }
        if (prev != d.length) return "el último offset no coincide con el tamaño";
        return null;
    }

    private static String fileError(String role, byte[] d) {
        if (role.equals("side")) return d.length == 0 ? "vacío" : null;
        String error = containerError(d);
        if (error != null) return error;
        if (role.equals("model") && d.length > 64) {
            long count = u32(d, 0);
            if (count < 3) return "el modelo no tiene tercer bloque";
            long entry = u32(d, 12);
            if (entry + 4 > d.length || d[(int) entry] != 'p' || d[(int) entry + 1] != 'm'
                    || d[(int) entry + 2] != 'd' || d[(int) entry + 3] != 'l') return "el tercer bloque no es un modelo (pmdl)";
        }
        return null;
    }

    private static File target(File modsRoot, int id) {
        return id <= PART1_LAST ? new File(modsRoot, String.format("pzs3us1/%05d.bin", id - 1))
                : new File(modsRoot, String.format("pzs3us2/%05d.bin", id - (PART1_LAST + 1)));
    }

    private static File metaFile(File modsRoot, int slot) {
        return new File(new File(modsRoot, META_DIR), String.format("slot_%03d.json", slot));
    }

    private static byte[] readBounded(InputStream in, long limit) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buffer = new byte[64 * 1024];
        int count;
        while ((count = in.read(buffer)) != -1) {
            out.write(buffer, 0, count);
            if (out.size() > limit) throw new IOException("Un archivo del paquete es demasiado grande.");
        }
        return out.toByteArray();
    }

    private static String readSmall(File file) throws IOException {
        try (InputStream in = new java.io.FileInputStream(file)) {
            return new String(readBounded(in, 64 * 1024), StandardCharsets.UTF_8);
        }
    }

    static Result install(File modsRoot, InputStream zipStream) {
        try {
            Map<String, byte[]> entries = new HashMap<>();
            long total = 0;
            try (ZipInputStream zip = new ZipInputStream(zipStream)) {
                ZipEntry entry;
                while ((entry = zip.getNextEntry()) != null) {
                    String name = entry.getName();
                    if (entry.isDirectory() || !name.matches("[A-Za-z0-9_.\\-]{1,80}")) continue; // flat names only
                    byte[] data = readBounded(zip, MAX_ENTRY);
                    total += data.length;
                    if (total > MAX_TOTAL) return new Result(false, "El paquete es demasiado grande.");
                    entries.put(name, data);
                }
            }
            byte[] manifestBytes = entries.get("manifest.json");
            if (manifestBytes == null) return new Result(false, "Falta manifest.json (usa un ZIP extraído por la app).");
            JSONObject manifest = new JSONObject(new String(manifestBytes, StandardCharsets.UTF_8));
            if (!"dragonlr-character-extract".equals(manifest.optString("kind")) || manifest.optInt("format", 0) != 1) {
                return new Result(false, "El manifest no es de un paquete de personaje (kind/format).");
            }
            int slot = manifest.optInt("chara_slot", -1);
            if (slot < 0 || slot > CharacterExtractor.MAX_SLOT) return new Result(false, "Casillero fuera de rango.");
            JSONArray files = manifest.optJSONArray("files");
            if (files == null || files.length() == 0) return new Result(false, "El manifest no lista archivos.");

            File meta = metaFile(modsRoot, slot);
            Map<Integer, Boolean> ours = new HashMap<>(); // ids this tool installed for the slot before
            if (meta.isFile()) {
                JSONObject old = new JSONObject(readSmall(meta));
                JSONArray ids = old.optJSONArray("ids");
                for (int i = 0; ids != null && i < ids.length(); i++) ours.put(ids.getInt(i), true);
            }
            Map<Integer, byte[]> planned = new LinkedHashMap<>();
            for (int i = 0; i < files.length(); i++) {
                JSONObject item = files.getJSONObject(i);
                String name = item.optString("file");
                int id = item.optInt("file_id", -1);
                byte[] data = entries.get(name);
                if (data == null) return new Result(false, "Falta el archivo " + name + " del manifest.");
                String[] role = new String[1];
                long capacity = capacityOf(slot, id, role);
                if (capacity < 0) return new Result(false, "El archivo " + name + " tiene el id 0x" + Integer.toHexString(id).toUpperCase()
                        + " que no pertenece al casillero " + slot + ".");
                if (planned.containsKey(id)) return new Result(false, "Id repetido en el manifest: 0x" + Integer.toHexString(id).toUpperCase());
                long padded = (data.length + SECTOR - 1L) / SECTOR * SECTOR;
                if (padded > capacity) return new Result(false, "El archivo supera el búfer del juego (" + name + ": "
                        + padded + " > " + capacity + " bytes).");
                String error = fileError(role[0], data);
                if (error != null) return new Result(false, "Error de formato en el archivo: " + error + " (" + name + ").");
                File destination = target(modsRoot, id);
                if (destination.exists() && !ours.containsKey(id)) {
                    return new Result(false, "Ya existe un reemplazo de otro mod en " + destination.getName()
                            + " para el archivo " + name + ". Quítalo primero para no pisarlo.");
                }
                planned.put(id, data);
            }
            JSONArray written = new JSONArray();
            for (Map.Entry<Integer, byte[]> entry : planned.entrySet()) {
                File destination = target(modsRoot, entry.getKey());
                File parent = destination.getParentFile();
                if (!parent.isDirectory() && !parent.mkdirs()) throw new IOException("No se pudo crear " + parent.getName());
                File temp = new File(parent, destination.getName() + ".part");
                try (FileOutputStream out = new FileOutputStream(temp)) {
                    out.write(entry.getValue());
                    out.getFD().sync();
                }
                if (destination.exists() && !destination.delete()) { temp.delete(); throw new IOException("No se pudo reemplazar un archivo anterior."); }
                if (!temp.renameTo(destination)) { temp.delete(); throw new IOException("No se pudo publicar un archivo."); }
                written.put(entry.getKey());
            }
            JSONObject record = new JSONObject();
            record.put("slot", slot);
            record.put("name", manifest.optString("name", ""));
            record.put("ids", written);
            File metaDir = meta.getParentFile();
            if (!metaDir.isDirectory() && !metaDir.mkdirs()) throw new IOException("No se pudo crear la carpeta de registro.");
            try (FileOutputStream out = new FileOutputStream(meta)) {
                out.write(record.toString().getBytes(StandardCharsets.UTF_8));
            }
            return new Result(true, "Instalados " + planned.size() + " archivos del casillero " + slot + ".");
        } catch (JSONException error) {
            return new Result(false, "El manifest no es un JSON válido.");
        } catch (IOException | RuntimeException error) {
            return new Result(false, "No se pudo instalar: " + error.getMessage());
        }
    }

    /** Slots that have a replacement installed by this tool. */
    static List<Integer> installedSlots(File modsRoot) {
        List<Integer> slots = new ArrayList<>();
        File[] files = new File(modsRoot, META_DIR).listFiles();
        if (files == null) return slots;
        for (File file : files) {
            String name = file.getName();
            if (name.startsWith("slot_") && name.endsWith(".json")) {
                try { slots.add(Integer.parseInt(name.substring(5, name.length() - 5))); } catch (NumberFormatException ignored) { }
            }
        }
        java.util.Collections.sort(slots);
        return slots;
    }

    /** Removes the files this tool installed for a slot, so the disc's originals are read again. */
    static Result remove(File modsRoot, int slot) {
        File meta = metaFile(modsRoot, slot);
        try {
            JSONObject record = new JSONObject(readSmall(meta));
            JSONArray ids = record.optJSONArray("ids");
            int removed = 0;
            for (int i = 0; ids != null && i < ids.length(); i++) {
                File file = target(modsRoot, ids.getInt(i));
                if (file.isFile() && file.delete()) removed++;
            }
            meta.delete();
            return new Result(true, "Quitados " + removed + " archivos; el casillero " + slot + " vuelve al original.");
        } catch (JSONException | IOException error) {
            return new Result(false, "No se pudo quitar: " + error.getMessage());
        }
    }
}
