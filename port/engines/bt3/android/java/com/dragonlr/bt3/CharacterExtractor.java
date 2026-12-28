package com.dragonlr.bt3;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/**
 * Copies the files that make up one fighter out of the game data the launcher already extracted from the disc
 * (loose files {@code pzs3us1/<id-1>.bin}), into one ZIP with a manifest. Nothing is converted or altered: these are
 * the game's own files, for studying or for replacing them with your own versions on this device.
 *
 * File ids follow docs/systems/files_and_assets.md: model {@code 0x590 + chara*10 + k} (k 0-3 costumes, 4-7 the
 * variants, 8-9 the two animation files), parameters {@code 8 + chara*2 + side}, voice bank {@code 0xBDA + chara} and
 * {@code 0xC7B + chara}. The streamed voice lines are not included: their id mapping is not verified.
 */
final class CharacterExtractor {
    static final int MAX_SLOT = 0xA0;
    private static final int FIRST_MODEL = 0x590;
    private static final int PART1_LAST = 0xD47;
    private static final int PART2_FIRST = 0xD48;

    /** Roster names by slot (the game's own order of the character-select grid), English as in the game. */
    private static final String[] NAMES = {
        "Goku (Early)",
        "Kid Gohan",
        "Piccolo (Early)",
        "Vegeta (Scouter)",
        "Krillin",
        "Yamcha",
        "Trunks (Sword)",
        "Goku (Mid)",
        "Teen Gohan",
        "Piccolo (End)",
        "Vegeta",
        "Tien",
        "Chiaotzu",
        "Trunks",
        "Goku (End)",
        "Gohan",
        "Ultimate Gohan",
        "Vegeta (second form)",
        "Vegeta (End)",
        "Goten",
        "Kid Trunks",
        "Goku (GT)",
        "Future Gohan",
        "Videl",
        "Hercule",
        "Vegeta (second form)",
        "Uub",
        "Pan",
        "Master Roshi",
        "Yajirobe",
        "Nail",
        "Supreme Kai",
        "Raditz",
        "Nappa",
        "Saibamen",
        "Captain Ginyu",
        "Recoome",
        "Burter",
        "Jeice",
        "Guldo",
        "Zarbon",
        "Dodoria",
        "Frieza",
        "Mecha Frieza",
        "Appule",
        "Cui",
        "Frieza Soldier",
        "King Cold",
        "King Vegeta",
        "Cell",
        "Cell Jr.",
        "Dr. Gero",
        "Android #19",
        "Android #18",
        "Android #17",
        "Android #16",
        "Majin Buu",
        "Majin Buu (Pure Evil)",
        "Super Buu",
        "Kid Buu",
        "Babidi",
        "Spopovich",
        "Demon King Dabura",
        "Bardock",
        "Fasha",
        "Garlic Jr.",
        "Dr. Wheelo",
        "Turles",
        "Slug",
        "Salza",
        "Cooler",
        "Meta-Cooler",
        "Android 13",
        "Broly",
        "Zangya",
        "Bojack",
        "Janemba",
        "Pikkon",
        "Tapion",
        "Hirudegarn",
        "Baby Vegeta",
        "Super 17",
        "Nuova Shenron",
        "Syn Shenron",
        "Demon King Piccolo",
        "Tambourine",
        "Pilaf Machine",
        "Devilman",
        "General Blue",
        "General Tao",
        "Cyborg Tao",
        "Kid Goku",
        "Chi-Chi",
        "Grandpa Gohan",
        "Nam",
        "Android #8",
        "Arale",
        "Random",
        "Password Character"
    };

    private CharacterExtractor() { }

    /** The character's name for a slot, or null when the roster has none for it. */
    static String nameOf(int slot) {
        return slot >= 0 && slot < NAMES.length ? NAMES[slot] : null;
    }

    /** The loose file of a global file id, or null for an id the layout does not cover. */
    static File fileOf(File gameData, int id) {
        if (id <= 0) return new File(gameData, String.format("pzs3us0/%05d.bin", Math.max(0, -id)));
        if (id <= PART1_LAST) return new File(gameData, String.format("pzs3us1/%05d.bin", id - 1));
        return new File(gameData, String.format("pzs3us2/%05d.bin", id - PART2_FIRST));
    }

    private static final class Entry {
        final String role;
        final int id;
        Entry(String role, int id) { this.role = role; this.id = id; }
    }

    private static List<Entry> entries(int slot) {
        List<Entry> list = new ArrayList<>();
        for (int k = 0; k < 10; k++) {
            String role = k < 4 ? "model_costume" + k : k < 8 ? "model_variant" + (k - 4) : "animation" + (k - 8);
            list.add(new Entry(role, FIRST_MODEL + slot * 10 + k));
        }
        list.add(new Entry("parameters_side0", 8 + slot * 2));
        list.add(new Entry("parameters_side1", 8 + slot * 2 + 1));
        list.add(new Entry("voice_bank", 0xBDA + slot));
        list.add(new Entry("voice_bank_alt", 0xC7B + slot));
        return list;
    }

    /** Slots whose first costume model file exists and is not empty. */
    static List<Integer> findSlots(File gameData) {
        List<Integer> slots = new ArrayList<>();
        if (gameData == null) return slots;
        for (int slot = 0; slot <= MAX_SLOT; slot++) {
            File model = fileOf(gameData, FIRST_MODEL + slot * 10);
            if (model.isFile() && model.length() > 0) slots.add(slot);
        }
        return slots;
    }

    /**
     * Whether entry 2 of the model pack starts with "pmdl" (information for the manifest only). A character pack is a
     * u32 entry count, then count+1 u32 offsets (the last is the file size); the model is the third entry. The magic is
     * far past the first 16 KB, so the pack's own table has to be followed.
     */
    private static boolean hasModelMagic(File file) {
        try (java.io.RandomAccessFile input = new java.io.RandomAccessFile(file, "r")) {
            if (input.length() < 16) return false;
            byte[] head = new byte[16]; // count at +0, then the offsets: entry 2's is at +4 + 2 * 4 = +12
            input.readFully(head);
            long count = u32(head, 0);
            long entry = u32(head, 12);
            if (count < 3 || count > 4096 || entry + 4 > input.length()) return false;
            input.seek(entry);
            byte[] magic = new byte[4];
            input.readFully(magic);
            return magic[0] == 'p' && magic[1] == 'm' && magic[2] == 'd' && magic[3] == 'l';
        } catch (IOException ignored) {
            return false;
        }
    }

    private static long u32(byte[] data, int at) {
        return (data[at] & 0xFFL) | (data[at + 1] & 0xFFL) << 8 | (data[at + 2] & 0xFFL) << 16 | (data[at + 3] & 0xFFL) << 24;
    }

    /** Writes {@code <outDir>/personaje_NN.zip} and returns it. */
    static File extract(File gameData, int slot, File outDir) throws IOException {
        if (slot < 0 || slot > MAX_SLOT) throw new IOException("Personaje fuera de rango.");
        if (!outDir.isDirectory() && !outDir.mkdirs()) throw new IOException("No se pudo crear la carpeta de salida.");
        File zip = new File(outDir, String.format("personaje_%03d.zip", slot));
        File temp = new File(outDir, zip.getName() + ".part");
        JSONArray files = new JSONArray();
        int copied = 0;
        long bytes = 0;
        try (ZipOutputStream out = new ZipOutputStream(new FileOutputStream(temp))) {
            byte[] buffer = new byte[64 * 1024];
            for (Entry entry : entries(slot)) {
                File source = fileOf(gameData, entry.id);
                if (!source.isFile() || source.length() == 0) continue;
                String name = entry.role + String.format("_id%04X.bin", entry.id);
                out.putNextEntry(new ZipEntry(name));
                try (InputStream input = new FileInputStream(source)) {
                    int count;
                    while ((count = input.read(buffer)) != -1) out.write(buffer, 0, count);
                }
                out.closeEntry();
                copied++;
                bytes += source.length();
                try {
                    JSONObject item = new JSONObject();
                    item.put("file", name);
                    item.put("role", entry.role);
                    item.put("file_id", entry.id);
                    item.put("size", source.length());
                    if (entry.role.startsWith("model_")) item.put("pmdl_found", hasModelMagic(source));
                    files.put(item);
                } catch (JSONException ignored) { }
            }
            if (copied == 0) throw new IOException("No se encontraron archivos de este personaje.");
            JSONObject manifest = new JSONObject();
            try {
                manifest.put("format", 1);
                manifest.put("kind", "dragonlr-character-extract");
                manifest.put("chara_slot", slot);
                if (nameOf(slot) != null) manifest.put("name", nameOf(slot));
                manifest.put("note", "Archivos originales del juego, sin modificar. Ids segun docs/systems/files_and_assets.md.");
                manifest.put("files", files);
            } catch (JSONException error) {
                throw new IOException(error.getMessage());
            }
            out.putNextEntry(new ZipEntry("manifest.json"));
            out.write(manifest.toString(2).getBytes(StandardCharsets.UTF_8));
            out.closeEntry();
        } catch (JSONException error) {
            temp.delete();
            throw new IOException(error.getMessage());
        } catch (IOException error) {
            temp.delete();
            throw error;
        }
        if (zip.exists() && !zip.delete()) {
            temp.delete();
            throw new IOException("No se pudo reemplazar la extracción anterior.");
        }
        if (!temp.renameTo(zip)) {
            temp.delete();
            throw new IOException("No se pudo guardar el ZIP.");
        }
        return zip;
    }
}
