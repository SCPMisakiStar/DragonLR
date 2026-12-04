package com.dragonlr.bt3;

import android.content.Context;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.List;
import java.util.ArrayList;

/** Downloads and atomically installs the optional Dragon Environment Lua module. */
final class DragonEnvironmentDownloader {
    private static final String RAW_BASE_URL =
            "https://raw.githubusercontent.com/SCPMisakiStar/DragonLR-Content/";
    private static final String TAGS_URL =
            "https://api.github.com/repos/SCPMisakiStar/DragonLR-Content/git/matching-refs/tags/";
    private static final String RELEASES_URL =
            "https://api.github.com/repos/SCPMisakiStar/DragonLR-Content/branches?per_page=100";
    private static final int CONNECT_TIMEOUT_MS = 15000;
    private static final int READ_TIMEOUT_MS = 30000;
    private static final long MAX_FILE_BYTES = 32L * 1024L * 1024L;
    private static final long MAX_TOTAL_BYTES = 64L * 1024L * 1024L;

    interface Listener {
        void onProgress(String fileName, long downloaded, long total);
        void onComplete(String version);
        void onError(String message);
    }

    private DragonEnvironmentDownloader() { }

    static boolean isInstalled(Context context) {
        File target = targetDirectory(context);
        return target != null && (new File(target, "mod.lua").isFile()
                || new File(target, "mod.lua.disabled").isFile());
    }

    static String installedVersion(Context context) {
        File target = targetDirectory(context);
        if (target == null) return "";
        File marker = new File(target, ".dragonlr-version");
        if (!marker.isFile()) return "instalación local";
        try (FileInputStream input = new FileInputStream(marker)) {
            byte[] bytes = new byte[(int) Math.min(marker.length(), 64)];
            int count = input.read(bytes);
            return count > 0 ? new String(bytes, 0, count, StandardCharsets.UTF_8).trim() : "instalación local";
        } catch (Exception ignored) {
            return "instalación local";
        }
    }

    static List<String> availableVersions() throws Exception {
        List<String> versions = new ArrayList<>();
        appendRefs(TAGS_URL, "ref", "refs/tags/", versions);
        appendRefs(RELEASES_URL, "name", "release-", versions);

        // Keep the moving development build available alongside immutable releases.
        if (!versions.contains("main")) versions.add("main");
        java.util.Collections.sort(versions, (left, right) -> {
            if ("main".equals(left)) return -1;
            if ("main".equals(right)) return 1;
            return right.compareTo(left);
        });
        return versions;
    }

    private static void appendRefs(String address, String field, String prefix,
                                   List<String> versions) {
        HttpURLConnection connection = null;
        try {
            connection = open(address);
            try (InputStream input = connection.getInputStream();
                 ByteArrayOutputStream output = new ByteArrayOutputStream()) {
                byte[] buffer = new byte[8192];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (output.size() + count > 256 * 1024) {
                        throw new Exception("La lista de versiones es demasiado grande.");
                    }
                    output.write(buffer, 0, count);
                }
                JSONArray refs = new JSONArray(new String(output.toByteArray(), StandardCharsets.UTF_8));
                for (int i = 0; i < refs.length(); i++) {
                    String value = refs.getJSONObject(i).optString(field, "");
                    if (value.startsWith(prefix)) {
                        String ref = "name".equals(field) ? value : value.substring(prefix.length());
                        if (!ref.isEmpty() && !versions.contains(ref)) versions.add(ref);
                    }
                }
            }
        } catch (Exception ignored) {
            // A failed release-source lookup must not hide versions from the other source.
        } finally {
            if (connection != null) connection.disconnect();
        }
    }

    static String versionLabel(String ref) throws Exception {
        String manifestUrl = RAW_BASE_URL + encodePathSegment(ref)
                + "/mods/DragonEnvironment/manifest.json";
        JSONObject manifest = new JSONObject(readText(manifestUrl, 256 * 1024));
        String version = manifest.optString("version", ref);
        if ("main".equals(ref)) return "v" + version + " (actual)";
        if (ref.startsWith("release-")) return "v" + version + " (conservada)";
        return ref + "  ·  v" + version;
    }

    static boolean uninstall(Context context) {
        File target = targetDirectory(context);
        if (target == null || !target.exists()) return true;
        deleteRecursively(target);
        return !target.exists();
    }

    static void downloadAndInstall(Context context, Listener listener) {
        downloadAndInstall(context, "main", listener);
    }

    static void downloadAndInstall(Context context, String ref, Listener listener) {
        File target = targetDirectory(context);
        if (target == null) {
            listener.onError("Android no pudo acceder al almacenamiento de la aplicación.");
            return;
        }
        File parent = target.getParentFile();
        if (parent == null || (!parent.isDirectory() && !parent.mkdirs())) {
            listener.onError("No se pudo preparar la carpeta de mods.");
            return;
        }
        File staging = new File(parent, ".DragonEnvironment.download");
        File backup = new File(parent, ".DragonEnvironment.backup");
        try {
            deleteRecursively(staging);
            if (!staging.mkdirs()) throw new Exception("No se pudo crear la carpeta temporal.");

            String manifestUrl = RAW_BASE_URL + encodePathSegment(ref)
                    + "/mods/DragonEnvironment/manifest.json";
            String fileBaseUrl = RAW_BASE_URL + encodePathSegment(ref)
                    + "/mods/DragonEnvironment/";
            JSONObject manifest = new JSONObject(readText(manifestUrl, 256 * 1024));
            String version = manifest.getString("version");
            JSONArray files = manifest.getJSONArray("files");
            if (files.length() < 1 || files.length() > 64) {
                throw new Exception("El manifiesto contiene una cantidad de archivos no válida.");
            }

            long total = 0L;
            for (int i = 0; i < files.length(); i++) {
                JSONObject item = files.getJSONObject(i);
                long size = item.getLong("size");
                if (size <= 0 || size > MAX_FILE_BYTES) throw new Exception("Tamaño de archivo no permitido.");
                total += size;
                if (total > MAX_TOTAL_BYTES) throw new Exception("El paquete supera el límite de descarga.");
                validateRelativePath(item.getString("path"));
                if (!item.getString("sha1").matches("[0-9a-fA-F]{40}")) {
                    throw new Exception("El manifiesto contiene una huella inválida.");
                }
            }

            long completed = 0L;
            byte[] buffer = new byte[64 * 1024];
            for (int i = 0; i < files.length(); i++) {
                JSONObject item = files.getJSONObject(i);
                String relative = item.getString("path");
                long expectedSize = item.getLong("size");
                String expectedSha1 = item.getString("sha1").toLowerCase(java.util.Locale.ROOT);
                File output = safeChild(staging, relative);
                File outputParent = output.getParentFile();
                if (outputParent == null || (!outputParent.isDirectory() && !outputParent.mkdirs())) {
                    throw new Exception("No se pudo crear la carpeta de " + relative);
                }

                HttpURLConnection connection = open(fileBaseUrl + encodeRelativePath(relative));
                try (InputStream input = connection.getInputStream();
                     FileOutputStream stream = new FileOutputStream(output)) {
                    MessageDigest digest = MessageDigest.getInstance("SHA-1");
                    digest.update(("blob " + expectedSize + "\0").getBytes(StandardCharsets.US_ASCII));
                    long written = 0L;
                    int count;
                    while ((count = input.read(buffer)) != -1) {
                        written += count;
                        if (written > expectedSize || written > MAX_FILE_BYTES) {
                            throw new Exception("El archivo descargado supera el tamaño anunciado: " + relative);
                        }
                        stream.write(buffer, 0, count);
                        digest.update(buffer, 0, count);
                        listener.onProgress(relative, completed + written, total);
                    }
                    stream.getFD().sync();
                    if (written != expectedSize) throw new Exception("Descarga incompleta: " + relative);
                    if (!toHex(digest.digest()).equals(expectedSha1)) {
                        throw new Exception("La verificación SHA-1 falló: " + relative);
                    }
                } finally {
                    connection.disconnect();
                }
                completed += expectedSize;
                listener.onProgress(relative, completed, total);
            }

            File marker = new File(staging, ".dragonlr-version");
            try (FileOutputStream output = new FileOutputStream(marker)) {
                output.write(version.getBytes(StandardCharsets.UTF_8));
                output.getFD().sync();
            }

            // Preserve a user's disabled state when replacing an existing installation.
            boolean wasDisabled = new File(target, "mod.lua.disabled").isFile()
                    && !new File(target, "mod.lua").isFile();
            File stagedLua = new File(staging, "mod.lua");
            if (wasDisabled && stagedLua.isFile()
                    && !stagedLua.renameTo(new File(staging, "mod.lua.disabled"))) {
                throw new Exception("No se pudo conservar el estado desactivado del módulo.");
            }

            deleteRecursively(backup);
            if (target.exists() && !target.renameTo(backup)) {
                throw new Exception("No se pudo respaldar la versión anterior.");
            }
            if (!staging.renameTo(target)) {
                if (backup.exists()) backup.renameTo(target);
                throw new Exception("No se pudo activar la nueva versión descargada.");
            }
            deleteRecursively(backup);
            listener.onComplete(version);
        } catch (Exception error) {
            deleteRecursively(staging);
            String message = error.getMessage();
            listener.onError(message == null ? "Error al descargar Dragon Environment." : message);
        }
    }

    private static File targetDirectory(Context context) {
        File root = context.getExternalFilesDir(null);
        return root == null ? null : new File(new File(new File(root, "gamedata"), "mods"),
                "Extra/DragonEnvironment");
    }

    private static String encodePathSegment(String value) throws Exception {
        return java.net.URLEncoder.encode(value, "UTF-8").replace("+", "%20");
    }

    private static String encodeRelativePath(String value) throws Exception {
        String[] parts = value.split("/");
        StringBuilder encoded = new StringBuilder();
        for (String part : parts) {
            if (encoded.length() > 0) encoded.append('/');
            encoded.append(encodePathSegment(part));
        }
        return encoded.toString();
    }

    private static HttpURLConnection open(String address) throws Exception {
        HttpURLConnection connection = (HttpURLConnection) new URL(address).openConnection();
        connection.setConnectTimeout(CONNECT_TIMEOUT_MS);
        connection.setReadTimeout(READ_TIMEOUT_MS);
        connection.setInstanceFollowRedirects(true);
        connection.setRequestProperty("User-Agent", "DragonLR-Launcher");
        connection.connect();
        int code = connection.getResponseCode();
        if (code < 200 || code >= 300) {
            connection.disconnect();
            throw new Exception("El servidor respondió HTTP " + code + ".");
        }
        return connection;
    }

    private static String readText(String address, int limit) throws Exception {
        HttpURLConnection connection = open(address);
        try (InputStream input = connection.getInputStream();
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[8192];
            int count;
            while ((count = input.read(buffer)) != -1) {
                if (output.size() + count > limit) throw new Exception("El manifiesto es demasiado grande.");
                output.write(buffer, 0, count);
            }
            return new String(output.toByteArray(), StandardCharsets.UTF_8);
        } finally {
            connection.disconnect();
        }
    }

    private static void validateRelativePath(String path) throws Exception {
        if (path == null || path.isEmpty() || path.startsWith("/") || path.indexOf('\\') >= 0) {
            throw new Exception("El manifiesto contiene una ruta no válida.");
        }
        String[] parts = path.split("/");
        for (String part : parts) {
            if (part.isEmpty() || part.equals(".") || part.equals("..")) {
                throw new Exception("El manifiesto contiene una ruta no permitida.");
            }
        }
    }

    private static File safeChild(File base, String relative) throws Exception {
        File canonicalBase = base.getCanonicalFile();
        File child = new File(canonicalBase, relative).getCanonicalFile();
        if (!child.getPath().startsWith(canonicalBase.getPath() + File.separator)) {
            throw new Exception("La ruta descargada sale de su carpeta temporal.");
        }
        return child;
    }

    private static String toHex(byte[] bytes) {
        StringBuilder result = new StringBuilder(bytes.length * 2);
        for (byte value : bytes) result.append(String.format(java.util.Locale.ROOT, "%02x", value & 0xff));
        return result.toString();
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
