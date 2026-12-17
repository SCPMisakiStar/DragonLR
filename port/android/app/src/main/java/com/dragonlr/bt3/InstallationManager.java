package com.dragonlr.bt3;

import android.content.Context;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.IOException;

/**
 * Owns Android installation paths, validation and cleanup.
 * Existing internal and legacy app-external installation locations remain supported.
 */
final class InstallationManager {
    private final AndroidStoragePaths paths;

    InstallationManager(Context context) {
        this.paths = new AndroidStoragePaths(context);
    }

    private static boolean isValidInstallFolder(String folder) {
        if (folder == null || !folder.startsWith("iso ") || folder.length() <= 4) return false;
        for (int i = 4; i < folder.length(); i++) {
            char value = folder.charAt(i);
            if (value < '0' || value > '9') return false;
        }
        return true;
    }

    File gameDataDirectory(JSONObject entry) {
        if (entry == null) return null;
        String folder = entry.optString("folder", "");
        if (!isValidInstallFolder(folder)) return null;
        File internal = new File(paths.internalGameDataDirectory(), folder);
        if (new File(internal, ".installed").isFile()) return internal;
        File external = paths.externalFilesDirectory();
        return external == null ? null : new File(paths.externalGameDataDirectory(), folder);
    }

    File internalInstallDirectory(String folder) {
        if (!isValidInstallFolder(folder)) {
            throw new IllegalArgumentException("Nombre de instalación no válido.");
        }
        return new File(paths.internalGameDataDirectory(), folder);
    }

    boolean isInstalled(String folder) {
        if (!isValidInstallFolder(folder)) return false;
        if (new File(new File(paths.internalGameDataDirectory(), folder),
                ".installed").isFile()) return true;
        File shared = paths.externalGameDataDirectory();
        return shared != null
                && new File(new File(shared, folder), ".installed").isFile();
    }

    String nextInstallFolder(JSONArray entries) {
        int next = 1;
        for (int i = 0; i < entries.length(); i++) {
            JSONObject entry = entries.optJSONObject(i);
            if (entry == null) continue;
            String folder = entry.optString("folder", "");
            if (isValidInstallFolder(folder)) {
                try {
                    int number = Integer.parseInt(folder.substring(4));
                    if (number < Integer.MAX_VALUE) next = Math.max(next, number + 1);
                } catch (NumberFormatException ignored) {
                }
            }
        }
        File internal = paths.internalGameDataDirectory();
        File shared = paths.externalGameDataDirectory();
        while (new File(internal, "iso " + next).exists()
                || (shared != null && new File(shared, "iso " + next).exists())) {
            if (next == Integer.MAX_VALUE) {
                throw new IllegalStateException("No quedan nombres de instalación disponibles.");
            }
            next++;
        }
        return "iso " + next;
    }

    // Call only while no native extraction is running.
    void deleteUnfinishedInstalls() {
        File[] folders = paths.internalGameDataDirectory().listFiles();
        if (folders == null) return;
        for (File folder : folders) {
            if (folder.isDirectory() && isValidInstallFolder(folder.getName())
                    && !new File(folder, ".installed").isFile()) {
                deleteRecursively(folder);
            }
        }
    }

    boolean deleteLibraryInstallDirectory(File root, File target) throws IOException {
        if (root == null || target == null || !target.exists()) return true;
        File canonicalRoot = root.getCanonicalFile();
        File canonicalTarget = target.getCanonicalFile();
        if (!canonicalRoot.equals(canonicalTarget.getParentFile())) {
            throw new IOException("La ruta de instalación no pertenece a gamedata.");
        }
        if (!isValidInstallFolder(canonicalTarget.getName())) {
            throw new IOException("El nombre de la instalación no es válido.");
        }
        return deleteRecursivelyChecked(canonicalTarget);
    }

    private static boolean deleteRecursivelyChecked(File file) {
        if (file == null || !file.exists()) return true;
        if (file.isDirectory()) {
            File[] children = file.listFiles();
            if (children == null) return false;
            for (File child : children) {
                if (!deleteRecursivelyChecked(child)) return false;
            }
        }
        return file.delete();
    }

    private static void deleteRecursively(File file) {
        if (file == null || !file.exists()) return;
        if (file.isDirectory()) {
            File[] children = file.listFiles();
            if (children != null) {
                for (File child : children) deleteRecursively(child);
            }
        }
        file.delete();
    }
}
