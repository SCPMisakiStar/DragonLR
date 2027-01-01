package com.dragonlr.bt3;

import java.io.File;
import org.json.JSONArray;

/**
 * Owns the native ISO extraction lifecycle and its progress protocol.
 * Calls must run on a worker thread; native extraction remains process-wide.
 */
final class IsoExtractionService {
    interface ProgressListener {
        void onProgress(int percent);
        default void onPhase(String phase) { }
    }

    static final class Result {
        final boolean success;
        final String error;
        final String installFolder;
        final boolean sourceReleased;

        Result(boolean success, String error, String installFolder) {
            this(success, error, installFolder, true);
        }

        Result(boolean success, String error, String installFolder, boolean sourceReleased) {
            this.success = success;
            this.error = error;
            this.installFolder = installFolder;
            this.sourceReleased = sourceReleased;
        }
    }

    private static native boolean nativeStartExtraction(
            String root, String iso, String installName, String diagnosticPath, boolean flexible, boolean tlot, boolean tlotAlternate, boolean tlotIgnoreZeroOffsets, boolean repair);
    private static native String nativePollExtraction();
    private static native boolean nativeExtractionRunning();
    private static native boolean nativeJoinExtraction();

    private static volatile boolean requestActive;

    private IsoExtractionService() {
    }

    static synchronized boolean tryBeginRequest() {
        if (requestActive || nativeExtractionRunning()) return false;
        requestActive = true;
        return true;
    }

    static synchronized void endRequest() {
        requestActive = false;
    }

    static boolean isRunning() {
        return requestActive || nativeExtractionRunning();
    }

    static synchronized Result extractNext(InstallationManager installations, JSONArray entries,
            File nativeRoot, File iso, String diagnosticPath, boolean flexible, boolean tlot, boolean tlotAlternate, boolean tlotIgnoreZeroOffsets, ProgressListener listener) {
        if (nativeExtractionRunning()) {
            throw new IllegalStateException("Ya hay una extracción ISO en ejecución.");
        }
        installations.deleteUnfinishedInstalls();
        String folder = installations.nextInstallFolder(entries);
        File installDirectory = installations.internalInstallDirectory(folder);
        Result result = extract(nativeRoot, installDirectory, iso, folder, diagnosticPath, flexible, tlot, tlotAlternate, tlotIgnoreZeroOffsets, false, listener);
        return new Result(result.success, result.error, folder, result.sourceReleased);
    }

    static Result repair(File installDirectory, File iso, String diagnosticPath, ProgressListener listener) {
        if (installDirectory == null || iso == null) {
            return new Result(false, "No se pudo localizar la instalación seleccionada.", "");
        }
        File gameDataRoot = installDirectory.getParentFile();
        File nativeRoot = gameDataRoot == null ? null : gameDataRoot.getParentFile();
        if (nativeRoot == null || !installDirectory.isDirectory()
                || !new File(installDirectory, ".installed").isFile()) {
            return new Result(false, "La instalación seleccionada no está completa o no es válida.", installDirectory.getName());
        }
        String folder = installDirectory.getName();
        return extract(nativeRoot, installDirectory, iso, folder, diagnosticPath, false, false, false, false, true, listener);
    }

    private static Result extract(File nativeRoot, File installDirectory, File iso, String folder,
            String diagnosticPath, boolean flexible, boolean tlot, boolean tlotAlternate, boolean tlotIgnoreZeroOffsets, boolean repair, ProgressListener listener) {
        if (!nativeStartExtraction(nativeRoot.getAbsolutePath(), iso.getAbsolutePath(), folder, diagnosticPath, flexible, tlot, tlotAlternate, tlotIgnoreZeroOffsets, repair)) {
            // A failed start does not transfer ownership of the imported ISO or prove the install directory is safe to remove.
            return new Result(false, "No se pudo iniciar el proceso nativo de extracción.", folder);
        }

        boolean success = false;
        String failure = "";
        while (nativeExtractionRunning()) {
            String line;
            while ((line = nativePollExtraction()) != null) {
                if (line.startsWith("@note ")) {
                    int percentAt = line.indexOf('%');
                    if (percentAt > 0) {
                        int start = percentAt - 1;
                        while (start >= 0 && Character.isDigit(line.charAt(start))) start--;
                        try {
                            int percent = Integer.parseInt(line.substring(start + 1, percentAt));
                            if (listener != null) {
                                listener.onProgress(Math.max(0, Math.min(100, percent)));
                            }
                        } catch (NumberFormatException ignored) {
                        }
                    }
                } else if (line.startsWith("@done")) {
                    success = true;
                } else if (line.startsWith("@phase ")) {
                    if (listener != null) listener.onPhase(line.substring(7));
                } else if (line.startsWith("@stopped ")) {
                    failure = line.substring(9).replace("\\n", " ");
                }
            }
            try {
                Thread.sleep(60);
            } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
                break;
            }
        }

        String line;
        while ((line = nativePollExtraction()) != null) {
            if (line.startsWith("@done")) success = true;
            else if (line.startsWith("@stopped ")) failure = line.substring(9).replace("\\n", " ");
            else if (line.startsWith("@phase ") && listener != null) listener.onPhase(line.substring(7));
        }
        if (!nativeJoinExtraction()) {
            // The worker's termination could not be confirmed; preserve its files and source ISO.
            return new Result(false, "No se pudo confirmar la finalización del proceso nativo.", folder, false);
        }

        if (!success && !repair) {
            // Keep potentially large recursive cleanup off the UI thread.
            deleteRecursively(installDirectory);
            iso.delete();
        }
        return new Result(success, failure, folder);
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
