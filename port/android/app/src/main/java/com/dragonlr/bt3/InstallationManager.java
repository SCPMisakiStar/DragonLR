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
    private final Context context;

    InstallationManager(Context context) {
        this.context = context.getApplicationContext();
    }

    File gameDataDirectory(JSONObject entry) {
        if (entry == null) return null;
        String folder = entry.optString("folder", "");
        File internal = new File(new File(context.getFilesDir(), "gamedata"), folder);
        if (new File(internal, ".installed").isFile()) return internal;
        File external = context.getExternalFilesDir(null);
        return external == null ? null : new File(new File(external, "gamedata"), folder);
    }

    boolean isInstalled(String folder) {
        if (new File(new File(new File(context.getFilesDir(), "gamedata"), folder),
                ".installed").isFile()) return true;
        File shared = context.getExternalFilesDir(null);
        return shared != null
                && new File(new File(new File(shared, "gamedata"), folder), ".installed").isFile();
    }

    String nextInstallFolder(JSONArray entries) {
        int next = 1;
        for (int i = 0; i < entries.length(); i++) {
            JSONObject entry = entries.optJSONObject(i);
            if (entry == null) continue;
            String folder = entry.optString("folder", "");
            if (folder.startsWith("iso ")) {
                try {
                    next = Math.max(next, Integer.parseInt(folder.substring(4)) + 1);
                } catch (NumberFormatException ignored) {
                }
            }
        }
        File internal = new File(context.getFilesDir(), "gamedata");
        File externalBase = context.getExternalFilesDir(null);
        File shared = externalBase == null ? null : new File(externalBase, "gamedata");
        while (new File(internal, "iso " + next).exists()
                || (shared != null && new File(shared, "iso " + next).exists())) {
            next++;
        }
        return "iso " + next;
    }

    // Call only while no native extraction is running.
    void deleteUnfinishedInstalls() {
        File[] folders = new File(context.getFilesDir(), "gamedata").listFiles();
        if (folders == null) return;
        for (File folder : folders) {
            if (folder.isDirectory() && folder.getName().startsWith("iso ")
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
