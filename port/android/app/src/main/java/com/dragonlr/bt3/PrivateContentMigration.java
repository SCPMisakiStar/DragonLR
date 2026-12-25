package com.dragonlr.bt3;

import android.content.Context;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.concurrent.locks.ReentrantLock;

/**
 * Moves what the launcher downloaded in earlier versions (Extra modules with a .dragonlr-version marker, map packs
 * with a .dragonlr-pack-*.json marker) from the shared folders into the app's private storage. Nothing the player
 * put there by hand is touched: only folders and files the launcher's own markers name.
 */
final class PrivateContentMigration {
    private static final ReentrantLock LOCK = new ReentrantLock();

    private PrivateContentMigration() {}

    /** Returns a short description of what moved ("" when nothing). Safe to call more than once. */
    static String run(Context context) {
        if (!LOCK.tryLock()) return "";
        try {
            AndroidStoragePaths paths = new AndroidStoragePaths(context);
            StringBuilder report = new StringBuilder();
            int modules = moveExtraModules(paths);
            if (modules > 0) report.append(modules).append(" módulo(s) Extra");
            int maps = moveStagePacks(paths.legacyExternalStagesDirectory(), paths.privateStagesDirectory())
                    + moveStagePacks(paths.externalStagesDirectory(), paths.privateStagesDirectory());
            if (maps > 0) report.append(report.length() > 0 ? ", " : "").append(maps).append(" mapa(s)");
            return report.toString();
        } catch (Exception ignored) {
            return "";
        } finally {
            LOCK.unlock();
        }
    }

    private static int moveExtraModules(AndroidStoragePaths paths) {
        File mods = paths.externalModsDirectory();
        File source = mods == null ? null : new File(mods, "Extra");
        File[] children = source == null ? null : source.listFiles();
        if (children == null) return 0;
        File targetRoot = paths.privateExtraModsDirectory();
        int moved = 0;
        for (File child : children) {
            if (!child.isDirectory() || !new File(child, ".dragonlr-version").isFile()) continue;
            File target = new File(targetRoot, child.getName());
            if (target.exists()) { // already there: the private one wins, the shared copy is only a duplicate
                deleteTree(child);
                continue;
            }
            if (!targetRoot.isDirectory() && !targetRoot.mkdirs()) return moved;
            if (moveTree(child, target)) moved++;
        }
        return moved;
    }

    private static int moveStagePacks(File source, File target) {
        File[] markers = source == null ? null : source.listFiles(
                (dir, name) -> name.startsWith(".dragonlr-pack-") && name.endsWith(".json"));
        if (markers == null || markers.length == 0) return 0;
        if (!target.isDirectory() && !target.mkdirs()) return 0;
        int moved = 0;
        for (File marker : markers) {
            try {
                JSONArray files = new JSONObject(read(marker)).getJSONArray("files");
                boolean complete = true;
                for (int i = 0; i < files.length(); i++) {
                    String name = new File(files.getString(i)).getName();
                    if (!name.toLowerCase(Locale.ROOT).endsWith(".unk")) continue;
                    File from = new File(source, name);
                    if (!from.isFile()) continue;
                    File to = new File(target, name);
                    if (to.exists() && !to.delete()) { complete = false; continue; }
                    if (moveTree(from, to)) moved++; else complete = false;
                }
                // The marker moves last: a pack that did not finish is tried again next time.
                if (complete && !moveTree(marker, new File(target, marker.getName()))) continue;
            } catch (Exception ignored) {
                // An unreadable marker: leave the pack where it is.
            }
        }
        return moved;
    }

    private static String read(File file) throws Exception {
        try (InputStream in = new FileInputStream(file)) {
            byte[] bytes = new byte[(int) Math.min(file.length(), 1 << 20)];
            int total = 0, count;
            while (total < bytes.length && (count = in.read(bytes, total, bytes.length - total)) > 0) total += count;
            return new String(bytes, 0, total, StandardCharsets.UTF_8);
        }
    }

    /** Rename when both are on the same storage, otherwise copy and delete the source only if the copy worked. */
    private static boolean moveTree(File from, File to) {
        if (from.renameTo(to)) return true;
        if (!copyTree(from, to)) {
            deleteTree(to);
            return false;
        }
        deleteTree(from);
        return true;
    }

    private static boolean copyTree(File from, File to) {
        if (from.isDirectory()) {
            if (!to.isDirectory() && !to.mkdirs()) return false;
            File[] children = from.listFiles();
            if (children == null) return false;
            for (File child : children) {
                if (!copyTree(child, new File(to, child.getName()))) return false;
            }
            return true;
        }
        File parent = to.getParentFile();
        if (parent != null && !parent.isDirectory() && !parent.mkdirs()) return false;
        try (InputStream in = new FileInputStream(from); FileOutputStream out = new FileOutputStream(to)) {
            byte[] buffer = new byte[1 << 16];
            int count;
            while ((count = in.read(buffer)) > 0) out.write(buffer, 0, count);
            out.getFD().sync();
            return to.length() == from.length();
        } catch (Exception error) {
            return false;
        }
    }

    private static void deleteTree(File file) {
        File[] children = file.isDirectory() ? file.listFiles() : null;
        if (children != null) for (File child : children) deleteTree(child);
        file.delete();
    }
}
