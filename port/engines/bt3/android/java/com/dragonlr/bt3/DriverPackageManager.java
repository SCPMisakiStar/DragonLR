package com.dragonlr.bt3;

import android.content.Context;
import android.os.Build;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.ByteArrayOutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;
import java.util.Locale;
import java.util.Enumeration;
import java.util.HashSet;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * Downloads SHA-256-verified Android Vulkan driver packs into app-private storage.
 *
 * Verified packages are installed only under app-private files/. The launcher passes the
 * selected package paths to the native SDL/libadrenotools loader for the next game process.
 */
public final class DriverPackageManager {
    public interface Callback {
        void onComplete(File file, String message);
    }

    public static final class PackageInfo {
        public final String id;
        public final String name;
        public final String version;
        public final String fileName;
        public final String sha256;
        public final String downloadUrl;
        public final long size;
        public final String notes;

        PackageInfo(String id, String name, String version, String fileName,
                    String sha256, String downloadUrl, long size, String notes) {
            this.id = id;
            this.name = name;
            this.version = version;
            this.fileName = fileName;
            this.sha256 = sha256;
            this.downloadUrl = downloadUrl;
            this.size = size;
            this.notes = notes;
        }
    }

    /** A driver installed under app-private files/, ready for the native Vulkan loader. */
    public static final class LaunchConfig {
        public final String id;
        public final String directory;
        public final String libraryName;
        public final String hookLibraryDirectory;
        public final String redirectDirectory;

        LaunchConfig(String id, String directory, String libraryName,
                     String hookLibraryDirectory, String redirectDirectory) {
            this.id = id;
            this.directory = directory;
            this.libraryName = libraryName;
            this.hookLibraryDirectory = hookLibraryDirectory;
            this.redirectDirectory = redirectDirectory;
        }
    }

    private static final String API_MALISX2 =
            "https://api.github.com/repos/bmdhacks/malisx2/releases/latest";
    private static final String API_TURNIP_STABLE =
            "https://api.github.com/repos/TomerGamerTV/adreno-vulkan-drivers/releases/latest";
    private static final String API_TURNIP_AIO =
            "https://api.github.com/repos/The412Banner/Banners-Turnip/releases/latest";
    private static final long MAX_PACKAGE_BYTES = 64L * 1024L * 1024L;
    private static final String PREFS_DRIVER_SELECTION = "dragonlr_gpu_driver";
    private static final String PREF_SELECTED_DRIVER = "selected_driver";

    private DriverPackageManager() { }

    /** The system driver is the permanent default and recovery path. */
    public static String getSelectedDriverId(Context context) {
        String selected = context.getApplicationContext()
                .getSharedPreferences(PREFS_DRIVER_SELECTION, Context.MODE_PRIVATE)
                .getString(PREF_SELECTED_DRIVER, "system");
        if (selected == null || selected.trim().isEmpty() || "system".equals(selected)) return "system";
        return selected.matches("[A-Za-z0-9._-]{1,120}") && !selected.contains("..")
                ? selected : "system";
    }

    /** Selects Android's own graphics stack; no vendor library is copied or replaced. */
    public static void selectSystemDriver(Context context) {
        context.getApplicationContext()
                .getSharedPreferences(PREFS_DRIVER_SELECTION, Context.MODE_PRIVATE)
                .edit().putString(PREF_SELECTED_DRIVER, "system").apply();
    }

    public static void downloadLatest(Context context, String packageId, Callback callback) {
        final Context app = context.getApplicationContext();
        new Thread(() -> {
            File result = null;
            String message;
            try {
                PackageInfo info = resolveLatest(packageId);
                result = downloadAndVerify(app, info);
                message = info.name + " " + info.version + " descargado y verificado.";
            } catch (Exception error) {
                message = "No se pudo descargar el controlador: " +
                        (error.getMessage() == null ? error.getClass().getSimpleName() : error.getMessage());
            }
            if (callback != null) callback.onComplete(result, message);
        }, "dragonlr-driver-download").start();
    }

    private static PackageInfo resolveLatest(String packageId) throws Exception {
        if ("malisx2".equals(packageId)) {
            return resolveReleaseAsset(API_MALISX2, "malisx2-", ".zip", null,
                    "MaliSX2 · Arm Mali", "Mali");
        }
        if ("turnip-stable".equals(packageId)) {
            return resolveReleaseAsset(API_TURNIP_STABLE, "turnip-", ".zip", "turnip-main-",
                    "Mesa Turnip · Adreno", "Adreno");
        }
        if ("turnip-aio".equals(packageId)) {
            return resolveReleaseAsset(API_TURNIP_AIO, "Turnip-", "-Banners-AIO.zip", null,
                    "Mesa Turnip AIO · Adreno experimental", "Adreno");
        }
        throw new IllegalArgumentException("Paquete de controlador desconocido.");
    }

    private static PackageInfo resolveReleaseAsset(String apiUrl, String requiredPrefix,
                                                    String requiredSuffix, String excludedPrefix,
                                                    String displayName, String family) throws Exception {
        JSONObject release = getJson(apiUrl);
        JSONArray assets = release.optJSONArray("assets");
        if (assets == null) throw new Exception("GitHub no publicó archivos para esta versión.");

        JSONObject selected = null;
        for (int i = 0; i < assets.length(); i++) {
            JSONObject asset = assets.optJSONObject(i);
            if (asset == null) continue;
            String name = asset.optString("name", "");
            if (!name.startsWith(requiredPrefix) || !name.endsWith(requiredSuffix)) continue;
            if (name.endsWith(".sha256") || name.endsWith(".tar.gz")) continue;
            if (excludedPrefix != null && name.startsWith(excludedPrefix)) continue;
            if (!"application/zip".equalsIgnoreCase(asset.optString("content_type", ""))) continue;
            selected = asset;
            break;
        }
        if (selected == null) throw new Exception("No se encontró un ZIP Android compatible en la última publicación.");

        String digest = selected.optString("digest", "");
        if (digest.startsWith("sha256:")) digest = digest.substring(7);
        if (!digest.matches("(?i)[0-9a-f]{64}")) {
            throw new Exception("La publicación no proporciona un SHA-256 válido; descarga cancelada.");
        }
        String url = selected.optString("browser_download_url", "");
        if (!url.startsWith("https://github.com/")) {
            throw new Exception("La URL del paquete no pertenece a GitHub.");
        }
        long size = selected.optLong("size", -1);
        if (size <= 0 || size > MAX_PACKAGE_BYTES) {
            throw new Exception("El tamaño del paquete no es válido o supera el límite de seguridad.");
        }
        String version = release.optString("tag_name", release.optString("name", "latest"));
        String name = selected.optString("name", "");
        if (!name.matches("[A-Za-z0-9._-]+\\.zip") || name.contains("..")) {
            throw new Exception("El nombre del paquete publicado no es seguro.");
        }
        String notes = release.optString("body", "");
        if (notes.length() > 1600) notes = notes.substring(0, 1600);
        return new PackageInfo(family.toLowerCase(Locale.ROOT) + "-" + safeId(version) + "-" +
                safeId(name), displayName, version, name, digest.toLowerCase(Locale.ROOT),
                url, size, notes);
    }

    private static JSONObject getJson(String address) throws Exception {
        HttpURLConnection connection = (HttpURLConnection) new URL(address).openConnection();
        connection.setRequestMethod("GET");
        connection.setConnectTimeout(15000);
        connection.setReadTimeout(20000);
        connection.setInstanceFollowRedirects(true);
        connection.setRequestProperty("Accept", "application/vnd.github+json");
        connection.setRequestProperty("User-Agent", "DragonLR-DriverManager/1.0");
        try {
            int status = connection.getResponseCode();
            if (status != HttpURLConnection.HTTP_OK) throw new Exception("GitHub respondió HTTP " + status + ".");
            try (InputStream input = new BufferedInputStream(connection.getInputStream());
                 ByteArrayOutputStream output = new ByteArrayOutputStream()) {
                byte[] buffer = new byte[8192];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (output.size() + count > 2 * 1024 * 1024) throw new Exception("Respuesta de catálogo demasiado grande.");
                    output.write(buffer, 0, count);
                }
                return new JSONObject(new String(output.toByteArray(), "UTF-8"));
            }
        } finally {
            connection.disconnect();
        }
    }

    private static File downloadAndVerify(Context context, PackageInfo info) throws Exception {
        File directory = new File(context.getFilesDir(), "gpu-drivers/downloads");
        if (!directory.exists() && !directory.mkdirs()) throw new Exception("No se pudo crear el almacenamiento privado de drivers.");
        File destination = new File(directory, info.fileName);
        if (destination.exists() && destination.length() == info.size &&
                info.sha256.equalsIgnoreCase(sha256(destination))) {
            try {
                validateAdrenoToolsArchive(destination);
                return destination;
            } catch (Exception invalidCachedPackage) {
                if (!destination.delete()) {
                    throw new Exception("El paquete guardado no supera la validación y no se pudo retirar.");
                }
                File staleMetadata = new File(destination.getAbsolutePath() + ".json");
                if (staleMetadata.exists()) staleMetadata.delete();
            }
        }

        File temporary = new File(directory, info.fileName + ".part");
        HttpURLConnection connection = (HttpURLConnection) new URL(info.downloadUrl).openConnection();
        connection.setRequestMethod("GET");
        connection.setConnectTimeout(20000);
        connection.setReadTimeout(30000);
        connection.setInstanceFollowRedirects(true);
        connection.setRequestProperty("User-Agent", "DragonLR-DriverManager/1.0");
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        long total = 0;
        try {
            int status = connection.getResponseCode();
            String finalHost = connection.getURL().getHost();
            if (!"github.com".equalsIgnoreCase(finalHost) &&
                    !"release-assets.githubusercontent.com".equalsIgnoreCase(finalHost)) {
                throw new Exception("La descarga fue redirigida a un servidor no autorizado.");
            }
            if (status != HttpURLConnection.HTTP_OK) throw new Exception("Descarga HTTP " + status + ".");
            try (InputStream input = new BufferedInputStream(connection.getInputStream());
                 FileOutputStream file = new FileOutputStream(temporary);
                 BufferedOutputStream output = new BufferedOutputStream(file)) {
                byte[] buffer = new byte[64 * 1024];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    total += count;
                    if (total > info.size || total > MAX_PACKAGE_BYTES) {
                        throw new Exception("La descarga excedió el tamaño publicado.");
                    }
                    digest.update(buffer, 0, count);
                    output.write(buffer, 0, count);
                }
                output.flush();
                file.getFD().sync();
            }
        } catch (Exception error) {
            temporary.delete();
            throw error;
        } finally {
            connection.disconnect();
        }

        String actual = toHex(digest.digest());
        if (total != info.size || !actual.equalsIgnoreCase(info.sha256)) {
            temporary.delete();
            throw new Exception("El tamaño o SHA-256 no coincide con la publicación. Archivo rechazado.");
        }
        try {
            validateAdrenoToolsArchive(temporary);
        } catch (Exception invalidPackage) {
            temporary.delete();
            throw new Exception("El ZIP no es un paquete Vulkan Android válido: " +
                    (invalidPackage.getMessage() == null ? "estructura no compatible" : invalidPackage.getMessage()));
        }
        if (destination.exists() && !destination.delete()) {
            temporary.delete();
            throw new Exception("No se pudo sustituir la versión descargada anteriormente.");
        }
        if (!temporary.renameTo(destination)) {
            temporary.delete();
            throw new Exception("No se pudo guardar el paquete verificado.");
        }
        JSONObject metadata = new JSONObject();
        metadata.put("id", info.id);
        metadata.put("name", info.name);
        metadata.put("version", info.version);
        metadata.put("file", info.fileName);
        metadata.put("sha256", info.sha256);
        metadata.put("download_url", info.downloadUrl);
        metadata.put("size", info.size);
        metadata.put("notes", info.notes);
        File sidecar = new File(destination.getAbsolutePath() + ".json");
        try (FileOutputStream output = new FileOutputStream(sidecar)) {
            output.write(metadata.toString(2).getBytes("UTF-8"));
            output.getFD().sync();
        }
        return destination;
    }

    /**
     * Validate the AdrenoTools package contract before accepting a downloaded archive.
     * No files are extracted here. Only root-level package files are accepted so the
     * declared library can later be loaded directly from the private driver directory.
     */
    private static void validateAdrenoToolsArchive(File archive) throws Exception {
        try (ZipFile zip = new ZipFile(archive)) {
            Set<String> names = new HashSet<>();
            ZipEntry metadataEntry = null;
            int entryCount = 0;
            long uncompressedTotal = 0;
            Enumeration<? extends ZipEntry> entries = zip.entries();
            while (entries.hasMoreElements()) {
                ZipEntry entry = entries.nextElement();
                entryCount++;
                if (entryCount > 32) throw new Exception("demasiados archivos en el paquete");
                String name = entry.getName();
                if (name == null || name.isEmpty() || name.startsWith("/") ||
                        name.indexOf((char) 92) >= 0 || name.contains("/") ||
                        ".".equals(name) || "..".equals(name) || name.contains("..")) {
                    throw new Exception("ruta interna no segura o estructura anidada");
                }
                if (!names.add(name)) throw new Exception("archivo duplicado dentro del ZIP");
                if (entry.isDirectory()) throw new Exception("no se permiten carpetas dentro del ZIP");
                long size = entry.getSize();
                if (size < 0 || size > 128L * 1024L * 1024L) {
                    throw new Exception("tamaño interno de archivo no válido");
                }
                uncompressedTotal += size;
                if (uncompressedTotal > 192L * 1024L * 1024L) {
                    throw new Exception("el contenido descomprimido supera el límite de seguridad");
                }
                if ("meta.json".equals(name)) metadataEntry = entry;
            }
            if (metadataEntry == null) throw new Exception("falta meta.json");
            if (metadataEntry.getSize() <= 0 || metadataEntry.getSize() > 64L * 1024L) {
                throw new Exception("meta.json tiene un tamaño no válido");
            }

            JSONObject metadata;
            try (InputStream input = zip.getInputStream(metadataEntry);
                 ByteArrayOutputStream output = new ByteArrayOutputStream()) {
                byte[] buffer = new byte[4096];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (output.size() + count > 64 * 1024) throw new Exception("meta.json demasiado grande");
                    output.write(buffer, 0, count);
                }
                metadata = new JSONObject(new String(output.toByteArray(), "UTF-8"));
            }
            if (metadata.optInt("schemaVersion", -1) != 1) {
                throw new Exception("versión de esquema AdrenoTools no compatible");
            }
            String libraryName = metadata.optString("libraryName", "");
            if (!libraryName.matches("[A-Za-z0-9._+-]+\\.so") ||
                    libraryName.contains("..") || !names.contains(libraryName)) {
                throw new Exception("libraryName no coincide con un archivo seguro del paquete");
            }
            int minApi = metadata.optInt("minApi", 0);
            if (minApi > 0 && Build.VERSION.SDK_INT < minApi) {
                throw new Exception("el paquete requiere Android API " + minApi);
            }
            ZipEntry library = zip.getEntry(libraryName);
            if (library == null || library.isDirectory() || library.getSize() < 64) {
                throw new Exception("biblioteca Vulkan ausente o demasiado pequeña");
            }
            try (InputStream input = zip.getInputStream(library)) {
                byte[] header = new byte[64];
                int read = 0;
                while (read < header.length) {
                    int count = input.read(header, read, header.length - read);
                    if (count < 0) break;
                    read += count;
                }
                if (read < 64 || header[0] != 0x7f || header[1] != 'E' ||
                        header[2] != 'L' || header[3] != 'F' ||
                        header[4] != 2 || header[5] != 1 ||
                        (header[18] & 0xff) != 183 || header[19] != 0) {
                    throw new Exception("la biblioteca no es ELF64 little-endian ARM64");
                }
            }
        }
    }

    /** Installs a previously verified MaliSX2 pack transactionally into internal app storage. */
    public static LaunchConfig installDownloaded(Context context, File archive) throws Exception {
        if (archive == null || !archive.isFile()) throw new Exception("El ZIP descargado ya no existe.");
        File sidecar = new File(archive.getAbsolutePath() + ".json");
        JSONObject packageInfo;
        try (InputStream input = new BufferedInputStream(new java.io.FileInputStream(sidecar));
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[4096];
            int count;
            while ((count = input.read(buffer)) != -1) {
                if (output.size() + count > 64 * 1024) throw new Exception("Metadatos del paquete demasiado grandes.");
                output.write(buffer, 0, count);
            }
            packageInfo = new JSONObject(new String(output.toByteArray(), "UTF-8"));
        }
        String expectedSha = packageInfo.optString("sha256", "");
        long expectedSize = packageInfo.optLong("size", -1);
        if (expectedSha.length() != 64 || expectedSize != archive.length() ||
                !expectedSha.equalsIgnoreCase(sha256(archive))) {
            throw new Exception("El ZIP ya no coincide con el SHA-256 verificado; instalación cancelada.");
        }
        validateAdrenoToolsArchive(archive);

        File temporary = null;
        try (ZipFile zip = new ZipFile(archive)) {
            ZipEntry metadataEntry = zip.getEntry("meta.json");
            if (metadataEntry == null) throw new Exception("Falta meta.json.");
            JSONObject driverMetadata;
            try (InputStream input = zip.getInputStream(metadataEntry);
                 ByteArrayOutputStream output = new ByteArrayOutputStream()) {
                byte[] buffer = new byte[4096];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (output.size() + count > 64 * 1024) throw new Exception("meta.json demasiado grande.");
                    output.write(buffer, 0, count);
                }
                driverMetadata = new JSONObject(new String(output.toByteArray(), "UTF-8"));
            }
            String libraryName = driverMetadata.optString("libraryName", "");
            if (!libraryName.toLowerCase(Locale.ROOT).contains("malisx2")) {
                throw new Exception("Este instalador solo admite paquetes MaliSX2 por ahora.");
            }
            String id = safeId(packageInfo.optString("id", "malisx2-" +
                    packageInfo.optString("version", "unknown")));
            if (!id.matches("[A-Za-z0-9._-]{1,120}") || id.contains("..")) {
                throw new Exception("Identificador de paquete no válido.");
            }

            File root = new File(context.getFilesDir(), "gpu-drivers/installed");
            if (!root.isDirectory() && !root.mkdirs()) throw new Exception("No se pudo crear el almacenamiento privado.");
            temporary = new File(root, "." + id + ".installing");
            deleteRecursively(temporary);
            if (!temporary.mkdirs()) throw new Exception("No se pudo preparar la instalación temporal.");

            Enumeration<? extends ZipEntry> entries = zip.entries();
            while (entries.hasMoreElements()) {
                ZipEntry entry = entries.nextElement();
                if (entry.isDirectory()) throw new Exception("El ZIP contiene una carpeta inesperada.");
                String name = entry.getName();
                if (name == null || !name.matches("[A-Za-z0-9._+-]+") ||
                        name.contains("..") || name.indexOf((char) 92) >= 0) {
                    throw new Exception("Nombre de archivo interno no seguro.");
                }
                File outputFile = new File(temporary, name);
                if (!outputFile.getCanonicalFile().getParentFile().equals(temporary.getCanonicalFile())) {
                    throw new Exception("La ruta de extracción sale del directorio privado.");
                }
                long written = 0;
                try (InputStream input = new BufferedInputStream(zip.getInputStream(entry));
                     FileOutputStream file = new FileOutputStream(outputFile);
                     BufferedOutputStream output = new BufferedOutputStream(file)) {
                    byte[] buffer = new byte[32 * 1024];
                    int count;
                    while ((count = input.read(buffer)) != -1) {
                        written += count;
                        if (written > entry.getSize() || written > 128L * 1024L * 1024L) {
                            throw new Exception("Un archivo excedió el tamaño declarado en el ZIP.");
                        }
                        output.write(buffer, 0, count);
                    }
                    output.flush();
                    file.getFD().sync();
                }
                if (written != entry.getSize()) throw new Exception("Extracción incompleta de " + name + ".");
            }

            File library = new File(temporary, libraryName);
            if (!library.isFile() || library.length() < 64) {
                throw new Exception("No se extrajo la biblioteca Vulkan principal.");
            }
            File cacheDirectory = new File(temporary, "cache");
            if (!cacheDirectory.mkdirs() && !cacheDirectory.isDirectory()) {
                throw new Exception("No se pudo preparar la caché privada del driver.");
            }
            File packageCopy = new File(temporary, "dragonlr-package.json");
            try (FileOutputStream output = new FileOutputStream(packageCopy)) {
                output.write(packageInfo.toString(2).getBytes("UTF-8"));
                output.getFD().sync();
            }

            File destination = new File(root, id);
            File previous = new File(root, "." + id + ".previous");
            deleteRecursively(previous);
            if (destination.exists() && !destination.renameTo(previous)) {
                throw new Exception("No se pudo reservar la instalación anterior para actualizarla.");
            }
            if (!temporary.renameTo(destination)) {
                if (previous.exists()) previous.renameTo(destination);
                throw new Exception("No se pudo finalizar la instalación.");
            }
            temporary = null;
            deleteRecursively(previous);
            context.getApplicationContext().getSharedPreferences(
                    PREFS_DRIVER_SELECTION, Context.MODE_PRIVATE)
                    .edit().putString(PREF_SELECTED_DRIVER, id).commit();
            return new LaunchConfig(id, destination.getAbsolutePath() + File.separator,
                    libraryName, context.getApplicationInfo().nativeLibraryDir,
                    new File(destination, "cache").getAbsolutePath() + File.separator);
        } finally {
            if (temporary != null) deleteRecursively(temporary);
        }
    }

    /** Returns null for the system profile or when the saved custom package is unavailable. */
    public static LaunchConfig getSelectedLaunchConfig(Context context) {
        String id = getSelectedDriverId(context);
        if ("system".equals(id)) return null;
        try {
            File root = new File(context.getFilesDir(), "gpu-drivers/installed");
            File directory = new File(root, id);
            if (!directory.getCanonicalPath().startsWith(root.getCanonicalPath() + File.separator)) return null;
            File metadataFile = new File(directory, "meta.json");
            if (!metadataFile.isFile() || metadataFile.length() <= 0 || metadataFile.length() > 64 * 1024) return null;
            JSONObject metadata;
            try (InputStream input = new BufferedInputStream(new java.io.FileInputStream(metadataFile));
                 ByteArrayOutputStream output = new ByteArrayOutputStream()) {
                byte[] buffer = new byte[4096];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (output.size() + count > 64 * 1024) return null;
                    output.write(buffer, 0, count);
                }
                metadata = new JSONObject(new String(output.toByteArray(), "UTF-8"));
            }
            String libraryName = metadata.optString("libraryName", "");
            if (!libraryName.matches("[A-Za-z0-9._+-]+\\.so") ||
                    !libraryName.toLowerCase(Locale.ROOT).contains("malisx2") ||
                    libraryName.contains("..")) return null;
            File library = new File(directory, libraryName);
            if (!library.isFile() || library.length() < 64) return null;
            String hookDirectory = context.getApplicationInfo().nativeLibraryDir;
            if (!new File(hookDirectory, "libhook_impl.so").isFile() ||
                    !new File(hookDirectory, "libmain_hook.so").isFile() ||
                    !new File(hookDirectory, "libfile_redirect_hook.so").isFile()) return null;
            File cacheDirectory = new File(directory, "cache");
            if (!cacheDirectory.isDirectory() && !cacheDirectory.mkdirs()) return null;
            return new LaunchConfig(id, directory.getAbsolutePath() + File.separator,
                    libraryName, hookDirectory, cacheDirectory.getAbsolutePath() + File.separator);
        } catch (Exception ignored) {
            return null;
        }
    }

    private static void deleteRecursively(File file) {
        if (file == null || !file.exists()) return;
        File[] children = file.listFiles();
        if (children != null) for (File child : children) deleteRecursively(child);
        file.delete();
    }

    public static List<File> listDownloaded(Context context) {
        File directory = new File(context.getFilesDir(), "gpu-drivers/downloads");
        File[] files = directory.listFiles((dir, name) -> name.endsWith(".zip") && !name.endsWith(".part"));
        List<File> result = new ArrayList<>();
        if (files != null) {
            Collections.addAll(result, files);
            Collections.sort(result, Comparator.comparing(File::getName));
        }
        return result;
    }

    public static String getPackageDetails(File file) {
        File sidecar = new File(file.getAbsolutePath() + ".json");
        if (!sidecar.isFile()) return file.getName() + "\nPaquete local sin metadatos de verificación.";
        try (InputStream input = new BufferedInputStream(new java.io.FileInputStream(sidecar));
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[4096];
            int count;
            while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
            JSONObject data = new JSONObject(new String(output.toByteArray(), "UTF-8"));
            return data.optString("name", file.getName()) + "\n" +
                    data.optString("version", "") + "\nSHA-256: " +
                    data.optString("sha256", "no disponible") + "\n" +
                    "Tamaño: " + file.length() + " bytes\n" +
                    "Estado: descargado y verificado; todavía no activado.";
        } catch (Exception ignored) {
            return file.getName() + "\nNo se pudieron leer los metadatos.";
        }
    }

    public static boolean deleteDownloaded(File file) {
        if (file == null || !file.isFile()) return false;
        File sidecar = new File(file.getAbsolutePath() + ".json");
        boolean deleted = file.delete();
        if (sidecar.exists()) sidecar.delete();
        return deleted;
    }

    private static String sha256(File file) throws Exception {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        try (InputStream input = new BufferedInputStream(new java.io.FileInputStream(file))) {
            byte[] buffer = new byte[64 * 1024];
            int count;
            while ((count = input.read(buffer)) != -1) digest.update(buffer, 0, count);
        }
        return toHex(digest.digest());
    }

    private static String toHex(byte[] bytes) {
        StringBuilder out = new StringBuilder(bytes.length * 2);
        for (byte value : bytes) out.append(String.format(Locale.ROOT, "%02x", value & 0xff));
        return out.toString();
    }

    private static String safeId(String value) {
        return value == null ? "unknown" : value.replaceAll("[^A-Za-z0-9._-]", "_");
    }
}
