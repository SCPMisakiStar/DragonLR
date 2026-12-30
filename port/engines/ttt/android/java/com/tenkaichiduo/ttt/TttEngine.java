package com.tenkaichiduo.ttt;

import android.content.Context;
import android.content.pm.PackageInfo;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * The TTTRecomp engine that ships inside the APK: libtttrecomp.so (built by port/android/build.sh from the pinned engine source,
 * linked against the same libSDL3.so as the rest of the app) and its two tables, recomp.txt and psp_nids.json, kept as assets.
 * It contains no game data: the EBOOT and the ISO are always the user's own files (see TttBootFileStore).
 */
public final class TttEngine {
    static final String LIBRARY = "libtttrecomp.so";
    private static final String ASSET_DIR = "ttt";
    private static final String[] TABLES = {"recomp.txt", "psp_nids.json"};

    private TttEngine() { }

    /** The engine library inside the app's native library folder (extracted at install time). */
    public static File library(Context context) {
        return new File(context.getApplicationInfo().nativeLibraryDir, LIBRARY);
    }

    public static boolean isAvailable(Context context) {
        File lib = library(context);
        return lib.isFile() && lib.length() > 0;
    }

    /** Frees the space of the engine that older app versions downloaded into app-private storage (it is no longer used). */
    public static void removeLegacyDownload(Context context) {
        deleteRecursively(new File(context.getFilesDir(), "tttrecomp-engine"));
    }

    private static void deleteRecursively(File file) {
        if (file == null || !file.exists()) return;
        File[] children = file.listFiles();
        if (children != null) for (File child : children) deleteRecursively(child);
        file.delete();
    }

    /** "integrado" plus the app version, which is what the engine was built with. */
    public static String version(Context context) {
        String app = "?";
        try {
            PackageInfo info = context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
            if (info.versionName != null) app = info.versionName;
        } catch (Exception ignored) { }
        return "integrado en la app " + app;
    }

    /**
     * The two tables, copied from the APK assets to app-private storage when missing or of a different size
     * (the engine reads them as plain files). Returns {recomp.txt, psp_nids.json}, or null when one cannot be prepared.
     */
    public static File[] tables(Context context) {
        File dir = new File(context.getFilesDir(), "ttt/tables");
        if (!dir.isDirectory() && !dir.mkdirs()) return null;
        File[] out = new File[TABLES.length];
        for (int i = 0; i < TABLES.length; i++) {
            File target = new File(dir, TABLES[i]);
            try {
                long expected = assetSize(context, ASSET_DIR + "/" + TABLES[i]);
                if (expected < 0) return null;
                if (!target.isFile() || target.length() != expected) copyAsset(context, ASSET_DIR + "/" + TABLES[i], target);
            } catch (Exception error) {
                return null;
            }
            out[i] = target;
        }
        return out;
    }

    private static long assetSize(Context context, String name) throws Exception {
        try (InputStream in = context.getAssets().open(name)) {
            long total = 0;
            byte[] buffer = new byte[65536];
            for (int n; (n = in.read(buffer)) > 0; ) total += n;
            return total;
        } catch (java.io.FileNotFoundException missing) {
            return -1;
        }
    }

    private static void copyAsset(Context context, String name, File target) throws Exception {
        File temp = new File(target.getParentFile(), target.getName() + ".tmp");
        try (InputStream in = context.getAssets().open(name); OutputStream out = new FileOutputStream(temp)) {
            byte[] buffer = new byte[65536];
            for (int n; (n = in.read(buffer)) > 0; ) out.write(buffer, 0, n);
        }
        if (target.exists() && !target.delete()) throw new java.io.IOException("No se pudo reemplazar " + target.getName());
        if (!temp.renameTo(target)) throw new java.io.IOException("No se pudo guardar " + target.getName());
    }
}
