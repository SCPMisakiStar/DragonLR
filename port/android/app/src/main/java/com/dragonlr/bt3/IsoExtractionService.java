package com.dragonlr.bt3;

import java.io.File;

/**
 * Owns the native ISO extraction lifecycle and its progress protocol.
 * Calls must run on a worker thread; native extraction remains process-wide.
 */
final class IsoExtractionService {
    interface ProgressListener {
        void onProgress(int percent);
    }

    static final class Result {
        final boolean success;
        final String error;

        Result(boolean success, String error) {
            this.success = success;
            this.error = error;
        }
    }

    private static native void nativeStartExtraction(
            String root, String iso, String installName, String diagnosticPath);
    private static native String nativePollExtraction();
    private static native boolean nativeExtractionRunning();
    private static native void nativeJoinExtraction();

    private IsoExtractionService() {
    }

    static boolean isRunning() {
        return nativeExtractionRunning();
    }

    static Result extract(File nativeRoot, File installDirectory, File iso, String folder,
            String diagnosticPath, ProgressListener listener) {
        nativeStartExtraction(nativeRoot.getAbsolutePath(), iso.getAbsolutePath(), folder, diagnosticPath);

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
        }
        nativeJoinExtraction();

        if (!success) {
            // Keep potentially large recursive cleanup off the UI thread.
            deleteRecursively(installDirectory);
            iso.delete();
        }
        return new Result(success, failure);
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
