package com.tenkaichiduo.ttt;

import android.content.Context;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.net.HttpURLConnection;
import java.net.URL;
import java.security.MessageDigest;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Installs the optional TTTRecomp Android runtime from a pinned GitHub Release.
 * The engine is deliberately kept outside the APK in app-private storage.
 */
public final class TttEngineInstaller {
    private static final String RELEASE_API =
            "https://api.github.com/repos/SCPMisakiStar/DragonLR/releases/tags/tttrecomp-android-arm64";
    private static final String ASSET_NAME = "tttrecomp-android-arm64.zip";
    private static final String PACKAGE_FORMAT = "tttrecomp-android-engine";
    private static final String ABI = "arm64-v8a";
    private static final int CONNECT_TIMEOUT_MS = 15000;
    private static final int READ_TIMEOUT_MS = 60000;
    private static final long MAX_PACKAGE_BYTES = 512L * 1024L * 1024L;

    public static final class Result {
        public final boolean ok;
        public final String message;
        public Result(boolean ok, String message) { this.ok = ok; this.message = message; }
    }

    private TttEngineInstaller() { }

    public static boolean isInstalled(Context context) {
        File current = new File(context.getFilesDir(), "tttrecomp-engine/current");
        File manifest = new File(current, "manifest.json");
        File library = new File(current, "lib/libtttrecomp.so");
        if (!manifest.isFile() || !library.isFile() || !isArm64ElfSharedObject(library)) return false;
        try {
            JSONObject data = new JSONObject(readText(manifest));
            return PACKAGE_FORMAT.equals(data.optString("format"))
                    && ABI.equals(data.optString("abi"));
        } catch (Exception ignored) {
            return false;
        }
    }

    public static Result install(Context context) {
        File root = new File(context.getFilesDir(), "tttrecomp-engine");
        File stage = new File(root, ".staging");
        File archive = new File(root, "download.tmp");
        File backup = new File(root, ".previous");
        HttpURLConnection connection = null;
        try {
            if (!root.exists() && !root.mkdirs()) throw new Exception("No se pudo crear el almacenamiento privado.");
            deleteRecursively(stage);
            if (!stage.mkdirs()) throw new Exception("No se pudo preparar la instalación.");

            connection = (HttpURLConnection) new URL(RELEASE_API).openConnection();
            connection.setConnectTimeout(CONNECT_TIMEOUT_MS);
            connection.setReadTimeout(READ_TIMEOUT_MS);
            connection.setRequestProperty("Accept", "application/vnd.github+json");
            connection.setRequestProperty("X-GitHub-Api-Version", "2022-11-28");
            int status = connection.getResponseCode();
            if (status == 404) throw new Exception("Todavía no existe el Release Android ARM64 de TTTRecomp.");
            if (status < 200 || status >= 300) throw new Exception("GitHub respondió HTTP " + status + ".");
            JSONObject release = new JSONObject(readText(connection.getInputStream()));
            JSONArray assets = release.optJSONArray("assets");
            String downloadUrl = null;
            String expectedSha256 = null;
            if (assets != null) {
                for (int i = 0; i < assets.length(); i++) {
                    JSONObject asset = assets.optJSONObject(i);
                    if (asset == null || !ASSET_NAME.equals(asset.optString("name"))) continue;
                    downloadUrl = asset.optString("browser_download_url", null);
                    String digest = asset.optString("digest", "");
                    if (digest.startsWith("sha256:")) expectedSha256 = digest.substring(7).toLowerCase(Locale.ROOT);
                    break;
                }
            }
            if (downloadUrl == null) throw new Exception("El Release no contiene " + ASSET_NAME + ".");
            if (expectedSha256 == null || !expectedSha256.matches("[0-9a-f]{64}")) {
                throw new Exception("El Release no publica un SHA-256 verificable para el paquete.");
            }

            connection.disconnect();
            connection = (HttpURLConnection) new URL(downloadUrl).openConnection();
            connection.setConnectTimeout(CONNECT_TIMEOUT_MS);
            connection.setReadTimeout(READ_TIMEOUT_MS);
            connection.setInstanceFollowRedirects(true);
            if (connection.getResponseCode() != HttpURLConnection.HTTP_OK) {
                throw new Exception("No se pudo descargar el paquete del Release.");
            }
            long length = connection.getContentLengthLong();
            if (length > MAX_PACKAGE_BYTES) throw new Exception("El paquete supera el límite de tamaño permitido.");
            copyBounded(connection.getInputStream(), archive, MAX_PACKAGE_BYTES);
            String actualSha256 = sha256(archive);
            if (!expectedSha256.equals(actualSha256)) throw new Exception("La verificación SHA-256 del paquete falló.");

            extractSafely(archive, stage);
            File manifestFile = new File(stage, "manifest.json");
            File libraryFile = new File(stage, "lib/libtttrecomp.so");
            if (!manifestFile.isFile() || !libraryFile.isFile()) {
                throw new Exception("El paquete no contiene el runtime Android y su manifiesto.");
            }
            JSONObject manifest = new JSONObject(readText(manifestFile));
            if (!PACKAGE_FORMAT.equals(manifest.optString("format"))
                    || !ABI.equals(manifest.optString("abi"))) {
                throw new Exception("El paquete no corresponde al formato Android ARM64 esperado.");
            }
            if (!isArm64ElfSharedObject(libraryFile)) {
                throw new Exception("La biblioteca del motor no es un ELF compartido Android ARM64 válido.");
            }

            deleteRecursively(backup);
            File current = new File(root, "current");
            if (current.exists() && !current.renameTo(backup)) {
                throw new Exception("No se pudo preparar la actualización del motor.");
            }
            if (!stage.renameTo(current)) {
                if (backup.exists()) backup.renameTo(current);
                throw new Exception("No se pudo activar la instalación nueva.");
            }
            deleteRecursively(backup);
            return new Result(true, "TTTRecomp " + manifest.optString("version", "Android") + " instalado correctamente.");
        } catch (Exception error) {
            deleteRecursively(stage);
            return new Result(false, error.getMessage() == null ? "Error instalando TTTRecomp." : error.getMessage());
        } finally {
            if (connection != null) connection.disconnect();
            if (archive.exists()) archive.delete();
        }
    }

    private static void copyBounded(InputStream input, File destination, long maxBytes) throws Exception {
        try (InputStream in = new BufferedInputStream(input); FileOutputStream out = new FileOutputStream(destination)) {
            byte[] buffer = new byte[64 * 1024];
            long total = 0;
            int n;
            while ((n = in.read(buffer)) != -1) {
                total += n;
                if (total > maxBytes) throw new Exception("La descarga supera el límite de tamaño permitido.");
                out.write(buffer, 0, n);
            }
            out.getFD().sync();
        }
    }

    private static void extractSafely(File archive, File destination) throws Exception {
        String root = destination.getCanonicalPath() + File.separator;
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(new FileInputStream(archive)))) {
            ZipEntry entry;
            byte[] buffer = new byte[32 * 1024];
            long expanded = 0;
            int entryCount = 0;
            while ((entry = zip.getNextEntry()) != null) {
                if (++entryCount > 4096) throw new Exception("El paquete contiene demasiadas entradas.");
                File output = new File(destination, entry.getName());
                String canonical = output.getCanonicalPath();
                if (!canonical.startsWith(root)) throw new Exception("El paquete contiene una ruta no válida.");
                if (entry.isDirectory()) {
                    if (!output.mkdirs() && !output.isDirectory()) throw new Exception("No se pudo crear una carpeta del paquete.");
                } else {
                    File parent = output.getParentFile();
                    if (parent != null && !parent.mkdirs() && !parent.isDirectory()) throw new Exception("No se pudo crear una carpeta del paquete.");
                    try (FileOutputStream out = new FileOutputStream(output)) {
                        int n;
                        while ((n = zip.read(buffer)) != -1) {
                            expanded += n;
                            if (expanded > MAX_PACKAGE_BYTES) throw new Exception("El contenido expandido supera el límite permitido.");
                            out.write(buffer, 0, n);
                        }
                    }
                }
                zip.closeEntry();
            }
        }
    }

    private static boolean isArm64ElfSharedObject(File file) {
        byte[] header = new byte[64];
        try (InputStream input = new FileInputStream(file)) {
            int offset = 0;
            while (offset < header.length) {
                int count = input.read(header, offset, header.length - offset);
                if (count < 0) break;
                offset += count;
            }
            if (offset < header.length) return false;
            int type = (header[16] & 0xff) | ((header[17] & 0xff) << 8);
            int machine = (header[18] & 0xff) | ((header[19] & 0xff) << 8);
            long version = (header[20] & 0xffL) | ((header[21] & 0xffL) << 8)
                    | ((header[22] & 0xffL) << 16) | ((header[23] & 0xffL) << 24);
            return (header[0] & 0xff) == 0x7f && header[1] == 'E'
                    && header[2] == 'L' && header[3] == 'F'
                    && header[4] == 2 && header[5] == 1 && header[6] == 1
                    && type == 3 && machine == 183 && version == 1;
        } catch (Exception ignored) {
            return false;
        }
    }

    private static String sha256(File file) throws Exception {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        try (InputStream input = new FileInputStream(file)) {
            byte[] buffer = new byte[64 * 1024];
            int n;
            while ((n = input.read(buffer)) != -1) digest.update(buffer, 0, n);
        }
        StringBuilder result = new StringBuilder();
        for (byte value : digest.digest()) result.append(String.format(Locale.ROOT, "%02x", value & 0xff));
        return result.toString();
    }

    private static String readText(InputStream input) throws Exception {
        StringBuilder result = new StringBuilder();
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(input, "UTF-8"))) {
            String line;
            while ((line = reader.readLine()) != null) result.append(line).append('\n');
        }
        return result.toString();
    }

    private static String readText(File file) throws Exception {
        try (InputStream input = new FileInputStream(file)) { return readText(input); }
    }

    /** Deletes the installed engine (the downloaded package only; imported game files are not touched). */
    public static boolean remove(Context context) {
        File root = new File(context.getFilesDir(), "tttrecomp-engine");
        deleteRecursively(root);
        return !root.exists();
    }

    /** Version string from the installed package's manifest, or null when no engine is installed. */
    public static String installedVersion(Context context) {
        if (!isInstalled(context)) return null;
        try {
            return new JSONObject(readText(new File(context.getFilesDir(), "tttrecomp-engine/current/manifest.json")))
                    .optString("version", "?");
        } catch (Exception ignored) {
            return "?";
        }
    }

    private static void deleteRecursively(File file) {
        if (file == null || !file.exists()) return;
        File[] children = file.listFiles();
        if (children != null) for (File child : children) deleteRecursively(child);
        file.delete();
    }
}
