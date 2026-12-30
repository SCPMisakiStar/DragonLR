package com.tenkaichiduo.ttt;

import android.content.Context;
import android.os.Build;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.text.SimpleDateFormat;
import java.util.Arrays;
import java.util.Date;
import java.util.Locale;

/**
 * Logs of Tenkaichi Tag Team: their own folder (logs_ttt/), apart from the Budokai Tenkaichi 3 logs
 * (logs/, DiagnosticsManager). One file per start: the launcher writes the preparation, TttGameActivity
 * its life cycle and Java crashes, and the engine (native) its output, fatal signals and exit code.
 */
public final class TttDiagnostics {
    private static final int KEEP_LOGS = 12;
    private static File current;
    private static boolean currentHasRun;

    private TttDiagnostics() { }

    public static File logDirectory(Context context) {
        return new File(context.getExternalFilesDir(null), "logs_ttt");
    }

    /** A new log for a start; the header says what device, app, engine and files are involved. */
    public static synchronized File newSession(Context context) {
        File dir = logDirectory(context);
        if (!dir.exists() && !dir.mkdirs()) return null;
        prune(dir);
        String stamp = new SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(new Date());
        File file = new File(dir, "ttt_" + stamp + ".txt");
        for (int n = 2; file.exists() && n < 100; n++) file = new File(dir, "ttt_" + stamp + "_" + n + ".txt");
        String version = TttEngine.isAvailable(context) ? TttEngine.version(context) : null;
        append(file, "DRAGONLR - REGISTRO DE TENKAICHI TAG TEAM\nInicio: " + now() + "\n\n"
                + deviceInfo(context) + "\n" + appInfo(context)
                + "\n=== MOTOR Y ARCHIVOS ===\n"
                + "Motor TTTRecomp: " + (version == null ? "no encontrado en la app" : version) + "\n"
                + TttBootFileStore.status(context) + "\n\n=== EJECUCION ===\n");
        current = file;
        currentHasRun = false;
        return file;
    }

    /**
     * The log for an engine start. Preparation lines already written in this launcher run (imports, downloads)
     * stay in it; a second start gets a fresh file, so browsing the menu never fills the folder with empty logs.
     */
    public static synchronized File beginRun(Context context) {
        File file = (current != null && current.isFile() && !currentHasRun) ? current : newSession(context);
        currentHasRun = true;
        return file;
    }

    /** Appends to the log of the latest start, creating one if the launcher has none yet. */
    public static void record(Context context, String message) {
        File target;
        synchronized (TttDiagnostics.class) {
            if (current == null || !current.isFile()) newSession(context);
            target = current;
        }
        if (target != null && message != null) append(target, "[" + now() + "] " + message + "\n");
    }

    public static void recordToPath(String path, String message) {
        if (path != null && path.length() > 0 && message != null) append(new File(path), "[" + now() + "] " + message + "\n");
    }

    /** In the :ttt process: Java crashes go to the log of this start before the process dies. */
    public static void installCrashHandler(final String path) {
        if (path == null || path.length() == 0) return;
        final Thread.UncaughtExceptionHandler previous = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, error) -> {
            StringBuilder report = new StringBuilder("\n=== CRASH JAVA ===\nHilo: ").append(thread.getName()).append("\n");
            Throwable cause = error;
            for (int depth = 0; cause != null && depth < 8; depth++, cause = cause.getCause()) {
                report.append(depth == 0 ? "" : "Causa: ").append(cause).append("\n");
                for (StackTraceElement item : cause.getStackTrace()) report.append(" at ").append(item).append("\n");
            }
            append(new File(path), report.toString());
            if (previous != null) previous.uncaughtException(thread, error);
        });
    }

    public static File[] listLogs(Context context) {
        File[] files = logDirectory(context).listFiles((dir, name) -> name.endsWith(".txt"));
        if (files == null) return new File[0];
        Arrays.sort(files, (a, b) -> Long.compare(b.lastModified(), a.lastModified()));
        return files;
    }

    public static int clearAll(Context context) {
        int removed = 0;
        for (File file : listLogs(context)) if (file.delete()) removed++;
        return removed;
    }

    public static String read(File file) throws IOException {
        java.io.ByteArrayOutputStream output = new java.io.ByteArrayOutputStream();
        try (FileInputStream input = new FileInputStream(file)) {
            byte[] buffer = new byte[8192];
            int count;
            while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
        }
        return output.toString("UTF-8");
    }

    private static void prune(File dir) {
        File[] files = dir.listFiles((d, name) -> name.endsWith(".txt"));
        if (files == null || files.length < KEEP_LOGS) return;
        Arrays.sort(files, (a, b) -> Long.compare(a.lastModified(), b.lastModified()));
        for (int i = 0; i <= files.length - KEEP_LOGS; i++) files[i].delete();
    }

    private static void append(File file, String value) {
        try (FileOutputStream output = new FileOutputStream(file, true)) {
            output.write(value.getBytes("UTF-8"));
            output.flush();
        } catch (Exception ignored) { }
    }

    /** TTT diagnostics are self-contained and must not depend on BT3's package-private logger. */
    private static String deviceInfo(Context context) {
        android.app.ActivityManager manager =
                (android.app.ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        android.app.ActivityManager.MemoryInfo memory = new android.app.ActivityManager.MemoryInfo();
        if (manager != null) manager.getMemoryInfo(memory);
        String[] abis = Build.SUPPORTED_ABIS;
        String cpu = abis != null && abis.length > 0 ? android.text.TextUtils.join(", ", abis) : "No disponible";
        return "=== INFORMACION DEL DISPOSITIVO ===\\n"
                + "Fabricante: " + Build.MANUFACTURER + "\\n"
                + "Modelo: " + Build.MODEL + "\\n"
                + "Dispositivo: " + Build.DEVICE + "\\n"
                + "CPU / ABI: " + cpu + "\\n"
                + "RAM total: " + formatBytes(memory.totalMem) + "\\n"
                + "RAM disponible: " + formatBytes(memory.availMem) + "\\n"
                + "Android: " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")\\n";
    }

    private static String appInfo(Context context) {
        String version = "Desconocida";
        try {
            android.content.pm.PackageInfo info =
                    context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
            version = info.versionName != null ? info.versionName : String.valueOf(info.versionCode);
        } catch (Exception ignored) { }
        return "=== INFORMACION DE DRAGONLR ===\\n"
                + "Paquete: " + context.getPackageName() + "\\n"
                + "Version: " + version + "\\n";
    }

    private static String formatBytes(long bytes) {
        return String.format(Locale.getDefault(), "%.2f GB", bytes / 1073741824.0);
    }

    private static String now() {
        return new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.getDefault()).format(new Date());
    }
}
