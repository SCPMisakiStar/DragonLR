package com.dragonlr.bt3;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;
import android.os.Debug;
import android.os.Handler;
import android.os.Looper;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

final class DiagnosticsManager {
    private static final String PREFS = "dragonlr_diagnostics";
    private static final String PREF_ACTIVE_LOG = "active_log_path";
    private static final String PREF_LOG_EXPIRY_PREFIX = "log_expiry_";
    private static final long LOG_RETENTION_MS = 30L * 24L * 60L * 60L * 1000L;
    private static final Handler LOG_EXPIRY_HANDLER = new Handler(Looper.getMainLooper());
    private static File activeLog;

    private DiagnosticsManager() { }

    static synchronized File startSession(Context context) {
        if (activeLog != null && activeLog.isFile()) return activeLog;
        cleanupExpiredLogs(context);
        SharedPreferences prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        String savedPath = prefs.getString(PREF_ACTIVE_LOG, null);
        if (savedPath != null) {
            File saved = new File(savedPath);
            if (saved.isFile()) {
                activeLog = saved;
                append(activeLog, "\n=== NUEVA EJECUCION DE DRAGONLR ===\nInicio: " + dateNow() + "\n");
                return activeLog;
            }
        }
        File dir = logDirectory(context);
        if (!dir.exists() && !dir.mkdirs()) return null;
        activeLog = new File(dir, "dragonlr_diagnostics.txt");
        append(activeLog, (activeLog.length() == 0 ? "DRAGONLR - REGISTRO UNIFICADO\n" : "")
                + "Inicio: " + dateNow() + "\n\n" + deviceInfo(context) + "\n" + appInfo(context)
                + "\n=== NUEVA EJECUCION ===\n");
        prefs.edit().putString(PREF_ACTIVE_LOG, activeLog.getAbsolutePath()).apply();
        return activeLog;
    }
    static synchronized void finishSession(String reason) {
        if (activeLog == null) return;
        append(activeLog, "\nFin: " + dateNow() + "\nResultado: " + reason + "\n");
        activeLog = null;
    }

    static synchronized void record(String message) {
        if (activeLog != null) append(activeLog, "[" + dateNow() + "] " + message + "\n");
    }

    static synchronized String activeLogPath(Context context) {
        File log = startSession(context);
        return log == null ? "" : log.getAbsolutePath();
    }

    static void recordToPath(String path, String message) {
        if (path == null || path.length() == 0) return;
        append(new File(path), "[" + dateNow() + "] " + message + "\n");
    }

    static synchronized void installCrashHandler(Context context) {
        final Thread.UncaughtExceptionHandler previous = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, error) -> {
            if (activeLog == null || !activeLog.isFile()) startSession(context);
            StringBuilder report = new StringBuilder("\n=== CRASH JAVA ===\n")
                    .append("Fecha: ").append(dateNow()).append("\n")
                    .append("Hilo: ").append(thread.getName()).append("\n")
                    .append(error.toString()).append("\n");
            Throwable cause = error;
            int depth = 0;
            while (cause != null && depth++ < 8) {
                if (cause != error) report.append("Causa: ").append(cause).append("\n");
                for (StackTraceElement item : cause.getStackTrace()) {
                    report.append(" at ").append(item).append("\n");
                }
                cause = cause.getCause();
            }
            append(activeLog, report.toString());
            if (previous != null) previous.uncaughtException(thread, error);
        });
    }

    static synchronized File createInstallerLog(Context context) throws IOException {
        if (activeLog == null || !activeLog.isFile()) startSession(context);
        if (activeLog == null) throw new IOException("No se pudo crear el registro de sesión.");
        append(activeLog, "\n=== DIAGNOSTICO DE INSTALACION ISO ===\nInicio: " + dateNow()
                + "\n=== ETAPAS DEL INSTALADOR NATIVO ===\n");
        return activeLog;
    }

    // Native :game output is appended directly to the unified session log.
    static synchronized void importNativeLog(Context context) { }


    /**
     * Legacy diagnostic files expire after 30 days; the unified log is retained indefinitely.
     * The callback rechecks the timestamp, so writes made after scheduling extend
     * the retention period automatically.
     */
    private static void scheduleLogExpiry(Context context, File log) {
        if (context == null || log == null) return;
        String key = PREF_LOG_EXPIRY_PREFIX + log.getName();
        long expiry = log.lastModified() + LOG_RETENTION_MS;
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                .edit().putLong(key, expiry).apply();
        LOG_EXPIRY_HANDLER.postDelayed(() -> {
            if (!log.isFile()) {
                context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                        .edit().remove(key).apply();
                return;
            }
            long latestExpiry = log.lastModified() + LOG_RETENTION_MS;
            context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                    .edit().putLong(key, latestExpiry).apply();
            long remaining = latestExpiry - System.currentTimeMillis();
            if (remaining <= 0L) {
                if (log.isFile()) log.delete();
                context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                        .edit().remove(key).apply();
            } else {
                scheduleLogExpiry(context, log);
            }
        }, Math.max(0L, expiry - System.currentTimeMillis()));
    }

    private static void cleanupExpiredLogs(Context context) {
        if (context == null) return;
        File dir = logDirectory(context);
        File[] files = dir.listFiles((folder, name) -> name.endsWith(".txt"));
        if (files == null) return;
        SharedPreferences prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        String activePath = prefs.getString(PREF_ACTIVE_LOG, null);
        long now = System.currentTimeMillis();
        for (File file : files) {
            // The unified diagnostic file is deliberately persistent: never expire it.
            if (activePath != null && file.getAbsolutePath().equals(activePath)) continue;
            String key = PREF_LOG_EXPIRY_PREFIX + file.getName();
            long expiry = prefs.getLong(key, 0L);
            // Always use the latest modification time, not the original creation time.
            long inactivityExpiry = file.lastModified() + LOG_RETENTION_MS;
            if (expiry == 0L || inactivityExpiry > expiry) expiry = inactivityExpiry;
            if (expiry <= now) {
                if (file.isFile()) file.delete();
                prefs.edit().remove(key).apply();
            } else if (!prefs.contains(key) || prefs.getLong(key, 0L) != expiry) {
                prefs.edit().putLong(key, expiry).apply();
            }
        }
    }

    static File logDirectory(Context context) {
        return new File(context.getExternalFilesDir(null), "logs");
    }

    static String deviceInfo(Context context) {
        android.app.ActivityManager manager =
                (android.app.ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        android.app.ActivityManager.MemoryInfo memory = new android.app.ActivityManager.MemoryInfo();
        if (manager != null) manager.getMemoryInfo(memory);
        String cpu = Build.SUPPORTED_ABIS != null && Build.SUPPORTED_ABIS.length > 0
                ? join(Build.SUPPORTED_ABIS) : "No disponible";
        return "=== INFORMACION DEL DISPOSITIVO ===\n"
                + "Fabricante: " + Build.MANUFACTURER + "\n"
                + "Modelo: " + Build.MODEL + "\n"
                + "Dispositivo: " + Build.DEVICE + "\n"
                + "CPU / ABI: " + cpu + "\n"
                + "GPU: No disponible desde el contexto actual\n"
                + "RAM total: " + formatBytes(memory.totalMem) + "\n"
                + "RAM disponible: " + formatBytes(memory.availMem) + "\n"
                + "Android: " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")\n";
    }

    static String appInfo(Context context) {
        String version = "Desconocida";
        try {
            android.content.pm.PackageInfo info =
                    context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
            version = info.versionName != null ? info.versionName : String.valueOf(info.versionCode);
        } catch (Exception ignored) { }
        return "=== INFORMACION DE DRAGONLR ===\n"
                + "Paquete: " + context.getPackageName() + "\n"
                + "Version: " + version + "\n";
    }

    static File[] listLogs(Context context) {
        cleanupExpiredLogs(context);
        File dir = logDirectory(context);
        File[] files = dir.listFiles((folder, name) -> name.endsWith(".txt"));
        if (files == null) return new File[0];
        java.util.Arrays.sort(files, (a, b) -> Long.compare(b.lastModified(), a.lastModified()));
        return files;
    }

    static String read(File file) throws IOException {
        java.io.ByteArrayOutputStream output = new java.io.ByteArrayOutputStream();
        try (FileInputStream input = new FileInputStream(file)) {
            byte[] buffer = new byte[8192];
            int count;
            while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
        }
        return output.toString("UTF-8");
    }

    private static void append(File file, String value) {
        try (FileOutputStream output = new FileOutputStream(file, true)) {
            output.write(value.getBytes("UTF-8"));
            output.flush();
        } catch (Exception ignored) { }
    }

    private static String dateNow() {
        return new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.getDefault()).format(new Date());
    }

    private static String formatBytes(long bytes) {
        return String.format(Locale.getDefault(), "%.2f GB", bytes / 1073741824.0);
    }

    private static String join(String[] values) {
        StringBuilder result = new StringBuilder();
        for (String value : values) {
            if (result.length() > 0) result.append(", ");
            result.append(value);
        }
        return result.toString();
    }
}
