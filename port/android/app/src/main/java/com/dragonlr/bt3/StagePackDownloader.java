package com.dragonlr.bt3;

import android.content.Context;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.locks.ReentrantLock;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * Downloads packs of stage files (.unk) that are too big for the content repository: the catalog.json of
 * TenkaichiDuo-Content lists them under "stagePacks", each with one or more ZIP archives hosted anywhere that gives a
 * direct link (Hugging Face datasets, for example). An archive is downloaded to the cache with resume (HTTP Range),
 * checked (size and SHA-256 when the catalog gives them; every ZIP entry is checked by its CRC when it is unpacked),
 * and only the .unk files in it are installed, flat, into the stages folder next to the game. Nothing else in the
 * archive is written. The files a pack installed are listed in a marker so it can be removed alone.
 */
final class StagePackDownloader {
    private static final String CATALOG_URL =
            "https://raw.githubusercontent.com/SCPMisakiStar/TenkaichiDuo-Content/main/catalog.json";
    private static final int CONNECT_TIMEOUT_MS = 15000;
    private static final int READ_TIMEOUT_MS = 30000;
    private static final int ATTEMPTS = 4;
    private static final long MAX_ARCHIVE_BYTES = 2L * 1024L * 1024L * 1024L;
    private static final long MAX_ENTRY_BYTES = 768L * 1024L * 1024L;
    private static final long MAX_UNPACKED_BYTES = 3L * 1024L * 1024L * 1024L;
    private static final ReentrantLock INSTALL_LOCK = new ReentrantLock();

    interface Listener {
        /** done and total in bytes of the whole pack; phase names what is going on. */
        void onProgress(String phase, long done, long total);
        void onComplete(String version, int stages);
        void onError(String message);
    }

    static final class Archive {
        final String name, url, sha256;
        final long approxBytes;
        Archive(String name, String url, long approxBytes, String sha256) {
            this.name = name;
            this.url = url;
            this.approxBytes = approxBytes;
            this.sha256 = sha256;
        }
    }

    static final class Pack {
        final String id, title, description, version;
        final List<Archive> archives;
        Pack(String id, String title, String description, String version, List<Archive> archives) {
            this.id = id;
            this.title = title;
            this.description = description;
            this.version = version;
            this.archives = archives;
        }
        long approxBytes() {
            long total = 0L;
            for (Archive archive : archives) total += archive.approxBytes;
            return total;
        }
    }

    private StagePackDownloader() { }

    /** The "stagePacks" of catalog.json on main (up to 16). Throws when the catalog cannot be read. */
    static List<Pack> fetchPacks() throws Exception {
        JSONObject catalog = new JSONObject(readText(CATALOG_URL, 256 * 1024));
        JSONArray array = catalog.optJSONArray("stagePacks");
        List<Pack> packs = new ArrayList<>();
        if (array == null) return packs;
        for (int i = 0; i < array.length() && packs.size() < 16; i++) {
            JSONObject item = array.getJSONObject(i);
            String id = item.getString("id");
            if (!id.matches("[A-Za-z0-9_-]{1,64}")) continue;
            JSONArray files = item.getJSONArray("archives");
            List<Archive> archives = new ArrayList<>();
            for (int k = 0; k < files.length() && k < 16; k++) {
                JSONObject file = files.getJSONObject(k);
                String url = file.getString("url");
                String sha = file.optString("sha256", "").toLowerCase(Locale.ROOT);
                if (!url.startsWith("https://")) continue;
                if (!sha.isEmpty() && !sha.matches("[0-9a-f]{64}")) continue;
                archives.add(new Archive(file.optString("name", "archivo " + (k + 1)), url,
                        Math.max(0L, file.optLong("approxBytes", 0L)), sha));
            }
            if (archives.isEmpty()) continue;
            packs.add(new Pack(id, item.optString("title", id), item.optString("description", ""),
                    item.optString("version", "1"), archives));
        }
        return packs;
    }

    private static File marker(File stagesDir, String id) {
        return new File(stagesDir, ".dragonlr-pack-" + id + ".json");
    }

    static boolean isInstalled(File stagesDir, String id) {
        return stagesDir != null && marker(stagesDir, id).isFile();
    }

    /** "version · N mapas" of an installed pack, "" when it is not installed. */
    static String installedLabel(File stagesDir, String id) {
        if (!isInstalled(stagesDir, id)) return "";
        try {
            JSONObject json = new JSONObject(readFile(marker(stagesDir, id)));
            return "v" + json.optString("version", "?") + " · " + json.optJSONArray("files").length() + " mapas";
        } catch (Exception ignored) {
            return "instalado";
        }
    }

    static boolean uninstall(File stagesDir, String id) {
        if (stagesDir == null || !INSTALL_LOCK.tryLock()) return false;
        try {
            File marker = marker(stagesDir, id);
            if (!marker.isFile()) return true;
            JSONArray files = new JSONObject(readFile(marker)).getJSONArray("files");
            for (int i = 0; i < files.length(); i++) {
                String name = new File(files.getString(i)).getName();
                if (name.toLowerCase(Locale.ROOT).endsWith(".unk")) new File(stagesDir, name).delete();
            }
            return marker.delete();
        } catch (Exception error) {
            return false;
        } finally {
            INSTALL_LOCK.unlock();
        }
    }

    static void install(Context context, File stagesDir, Pack pack, Listener listener) {
        INSTALL_LOCK.lock();
        try {
            installLocked(context, stagesDir, pack, listener);
        } finally {
            INSTALL_LOCK.unlock();
        }
    }

    private static void installLocked(Context context, File stagesDir, Pack pack, Listener listener) {
        File cache = new File(context.getCacheDir(), "stagepack");
        File temp = stagesDir == null ? null : new File(stagesDir, ".packtmp-" + pack.id);
        try {
            if (stagesDir == null || (!stagesDir.isDirectory() && !stagesDir.mkdirs())) {
                throw new Exception("No se pudo acceder a la carpeta de escenarios.");
            }
            if (!cache.isDirectory() && !cache.mkdirs()) throw new Exception("No se pudo preparar la caché de descarga.");
            deleteRecursively(temp);
            if (!temp.mkdirs()) throw new Exception("No se pudo crear la carpeta temporal en escenarios.");

            long expected = pack.approxBytes();
            // Room for the archive in the cache and for its files in the stages folder (a stage .unk does not shrink much in a ZIP).
            if (expected > 0 && (cache.getUsableSpace() < expected + (64L << 20) || stagesDir.getUsableSpace() < expected + (64L << 20))) {
                throw new Exception("No hay espacio libre suficiente: hacen falta unos "
                        + (2 * expected / (1024 * 1024) + 128) + " MB entre la caché y los escenarios.");
            }

            long doneBefore = 0L;
            List<String> installedNames = new ArrayList<>();
            for (int index = 0; index < pack.archives.size(); index++) {
                Archive archive = pack.archives.get(index);
                File zip = new File(cache, pack.id + "-" + index + ".zip.part");
                download(archive, zip, doneBefore, expected, listener);
                listener.onProgress("Comprobando " + archive.name, doneBefore + zip.length(), expected);
                if (!archive.sha256.isEmpty() && !sha256(zip).equals(archive.sha256)) {
                    zip.delete();
                    throw new Exception("La huella SHA-256 de " + archive.name + " no coincide. Se borró la descarga; inténtalo de nuevo.");
                }
                try {
                    unpack(zip, temp, archive.name, installedNames, listener);
                } catch (Exception error) {
                    zip.delete(); // a damaged download must not be "resumed" as complete next time
                    throw error;
                }
                doneBefore += Math.max(zip.length(), archive.approxBytes);
                zip.delete();
            }
            if (installedNames.isEmpty()) throw new Exception("Los archivos descargados no contienen mapas .unk.");

            // Move into place: a file with the same name is replaced.
            for (String name : installedNames) {
                File target = new File(stagesDir, name);
                if (target.exists() && !target.delete()) throw new Exception("No se pudo reemplazar " + name);
                if (!new File(temp, name).renameTo(target)) throw new Exception("No se pudo instalar " + name);
            }
            JSONObject json = new JSONObject();
            json.put("version", pack.version);
            json.put("files", new JSONArray(installedNames));
            try (FileOutputStream out = new FileOutputStream(marker(stagesDir, pack.id))) {
                out.write(json.toString().getBytes(StandardCharsets.UTF_8));
                out.getFD().sync();
            }
            listener.onComplete(pack.version, installedNames.size());
        } catch (Exception error) {
            String message = error.getMessage();
            listener.onError(message == null ? "Error al instalar el paquete de mapas." : message);
        } finally {
            deleteRecursively(temp);
        }
    }

    /** Downloads archive.url to file, resuming what is already there; retries after a dropped connection. */
    private static void download(Archive archive, File file, long doneBefore, long expected, Listener listener) throws Exception {
        Exception last = null;
        for (int attempt = 1; attempt <= ATTEMPTS; attempt++) {
            long have = file.isFile() ? file.length() : 0L;
            HttpURLConnection connection = null;
            try {
                connection = open(archive.url, have);
                int code = connection.getResponseCode();
                if (code == 416) { // already complete
                    return;
                }
                if (code != 200 && code != 206) throw new IOException("El servidor respondió HTTP " + code + ".");
                if (code == 200) have = 0L; // the server ignored Range: from the start
                long length = connection.getContentLengthLong();
                long totalFile = length > 0 ? have + length : 0L;
                if (totalFile > MAX_ARCHIVE_BYTES) throw new Exception("El archivo es demasiado grande.");
                byte[] buffer = new byte[128 * 1024];
                try (InputStream input = connection.getInputStream();
                     RandomAccessFile out = new RandomAccessFile(file, "rw")) {
                    out.seek(have);
                    if (have == 0L) out.setLength(0L);
                    long written = have;
                    int count;
                    while ((count = input.read(buffer)) != -1) {
                        out.write(buffer, 0, count);
                        written += count;
                        if (written > MAX_ARCHIVE_BYTES) throw new Exception("El archivo supera el tamaño permitido.");
                        listener.onProgress("Descargando " + archive.name, doneBefore + written,
                                Math.max(expected, doneBefore + written));
                    }
                    out.getFD().sync();
                    if (totalFile > 0 && written != totalFile) throw new IOException("Descarga incompleta.");
                }
                return;
            } catch (IOException error) {
                last = error; // a dropped connection: the next attempt resumes from the bytes already saved
                try { Thread.sleep(1500L * attempt); } catch (InterruptedException e) { Thread.currentThread().interrupt(); throw error; }
            } finally {
                if (connection != null) connection.disconnect();
            }
        }
        throw new Exception("No se pudo descargar " + archive.name + ": " + (last == null ? "" : last.getMessage()));
    }

    /** Extracts the .unk files of the ZIP into dir, by file name only; every entry is read to its end, so the CRC is checked. */
    private static void unpack(File zip, File dir, String label, List<String> names, Listener listener) throws Exception {
        long total = 0L;
        try (ZipFile file = new ZipFile(zip)) {
            long all = 0L;
            for (Enumeration<? extends ZipEntry> e = file.entries(); e.hasMoreElements(); ) {
                ZipEntry entry = e.nextElement();
                if (!entry.isDirectory() && entry.getName().toLowerCase(Locale.ROOT).endsWith(".unk")) {
                    all += Math.max(0L, entry.getSize());
                }
            }
            if (all > MAX_UNPACKED_BYTES) throw new Exception("El contenido del archivo es demasiado grande.");
            if (dir.getUsableSpace() < all + (32L << 20)) throw new Exception("No hay espacio libre para descomprimir los mapas.");
            byte[] buffer = new byte[128 * 1024];
            for (Enumeration<? extends ZipEntry> e = file.entries(); e.hasMoreElements(); ) {
                ZipEntry entry = e.nextElement();
                String entryName = entry.getName();
                if (entry.isDirectory() || !entryName.toLowerCase(Locale.ROOT).endsWith(".unk")) continue;
                String base = entryName.substring(entryName.lastIndexOf('/') + 1);
                if (base.isEmpty() || base.startsWith(".") || !base.matches("[^/\\\\:*?\"<>|\\u0000]{1,120}")) {
                    throw new Exception("Nombre de archivo no permitido dentro del ZIP.");
                }
                if (entry.getSize() > MAX_ENTRY_BYTES) throw new Exception("Un mapa del ZIP es demasiado grande: " + base);
                long written = 0L;
                try (InputStream input = file.getInputStream(entry);
                     FileOutputStream out = new FileOutputStream(new File(dir, base))) {
                    int count;
                    while ((count = input.read(buffer)) != -1) {
                        written += count;
                        total += count;
                        if (written > MAX_ENTRY_BYTES || total > MAX_UNPACKED_BYTES) throw new Exception("Un mapa del ZIP supera el tamaño permitido.");
                        out.write(buffer, 0, count);
                    }
                    out.getFD().sync();
                } // a bad CRC makes the stream throw ZipException before this point
                if (!names.contains(base)) names.add(base);
                listener.onProgress("Instalando " + base, 0L, 0L);
            }
        }
    }

    private static HttpURLConnection open(String address, long from) throws Exception {
        HttpURLConnection connection = (HttpURLConnection) new URL(address).openConnection();
        connection.setConnectTimeout(CONNECT_TIMEOUT_MS);
        connection.setReadTimeout(READ_TIMEOUT_MS);
        connection.setInstanceFollowRedirects(true);
        connection.setRequestProperty("User-Agent", "DragonLR-Launcher");
        if (from > 0L) connection.setRequestProperty("Range", "bytes=" + from + "-");
        connection.connect();
        return connection;
    }

    private static String readText(String address, int limit) throws Exception {
        HttpURLConnection connection = open(address, 0L);
        try {
            int code = connection.getResponseCode();
            if (code < 200 || code >= 300) throw new Exception("El servidor respondió HTTP " + code + ".");
            try (InputStream input = connection.getInputStream(); ByteArrayOutputStream output = new ByteArrayOutputStream()) {
                byte[] buffer = new byte[8192];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (output.size() + count > limit) throw new Exception("El catálogo es demasiado grande.");
                    output.write(buffer, 0, count);
                }
                return new String(output.toByteArray(), StandardCharsets.UTF_8);
            }
        } finally {
            connection.disconnect();
        }
    }

    private static String readFile(File file) throws IOException {
        try (FileInputStream input = new FileInputStream(file); ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[4096];
            int count;
            while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
            return new String(output.toByteArray(), StandardCharsets.UTF_8);
        }
    }

    private static String sha256(File file) throws Exception {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        try (FileInputStream input = new FileInputStream(file)) {
            byte[] buffer = new byte[128 * 1024];
            int count;
            while ((count = input.read(buffer)) != -1) digest.update(buffer, 0, count);
        }
        StringBuilder hex = new StringBuilder();
        for (byte value : digest.digest()) hex.append(String.format(Locale.ROOT, "%02x", value & 0xff));
        return hex.toString();
    }

    private static void deleteRecursively(File file) {
        if (file == null || !file.exists()) return;
        if (file.isDirectory()) {
            File[] children = file.listFiles();
            if (children != null) for (File child : children) deleteRecursively(child);
        }
        file.delete();
    }
}
