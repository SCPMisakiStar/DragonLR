package com.dragonlr.bt3;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.Set;

/**
 * Owns the temporary ISO copy created before native extraction.
 *
 * The destination remains in the app's existing external-files/library directory.
 * A completed, synced copy is atomically renamed to its visible ISO filename.
 */
final class IsoImportService {
    interface ProgressListener {
        void onProgress(long copiedBytes, long totalBytes);
    }

    private IsoImportService() {
    }

    static synchronized File copy(ContentResolver resolver, File libraryDirectory,
            Uri source, String originalName, Set<String> referencedNames,
            ProgressListener listener) throws Exception {
        if (libraryDirectory == null) {
            throw new java.io.IOException("No se pudo acceder al almacenamiento de la aplicación.");
        }

        File library = libraryDirectory;
        if (!library.isDirectory() && !library.mkdirs() && !library.isDirectory()) {
            throw new java.io.IOException("No se pudo crear la biblioteca.");
        }

        removeAbandonedCopies(library, referencedNames);

        if (originalName == null || originalName.trim().isEmpty()) {
            throw new java.io.IOException("El nombre del archivo ISO no es válido.");
        }
        long size = sourceSize(resolver, source);
        if (size > 0 && library.getUsableSpace() < size) {
            throw new java.io.IOException("No hay espacio libre suficiente para copiar la ISO ("
                    + (size >> 20) + " MB).");
        }
        String safeName = originalName.replaceAll("[^A-Za-z0-9._-]", "_");
        if (!safeName.toLowerCase(java.util.Locale.ROOT).endsWith(".iso")) safeName += ".iso";
        String prefix = System.currentTimeMillis() + "_";
        File destination = null;
        File temporary = null;
        for (int suffix = 0; suffix < 10000; suffix++) {
            String candidateName = prefix + (suffix == 0 ? "" : suffix + "_") + safeName;
            File candidate = new File(library, candidateName);
            File part = new File(library, candidateName + ".part");
            if (!candidate.exists() && part.createNewFile()) {
                destination = candidate;
                temporary = part;
                break;
            }
        }
        if (destination == null || temporary == null) {
            throw new java.io.IOException("No se pudo reservar un nombre temporal para la ISO.");
        }

        boolean published = false;
        try {
            try (InputStream input = resolver.openInputStream(source);
                 FileOutputStream output = new FileOutputStream(temporary)) {
                if (input == null) throw new java.io.IOException("No se pudo abrir el archivo.");
                byte[] buffer = new byte[65536];
                int count;
                long copied = 0;
                long lastReportedBytes = 0;
                int lastReportedPercent = -1;
                if (listener != null) listener.onProgress(0, size);
                while ((count = input.read(buffer)) != -1) {
                    output.write(buffer, 0, count);
                    copied += count;
                    if (listener != null) {
                        int percent = size > 0 ? (int) Math.min(100, copied * 100L / size) : -1;
                        if ((percent >= 0 && percent != lastReportedPercent)
                                || copied - lastReportedBytes >= 1024L * 1024L) {
                            listener.onProgress(copied, size);
                            lastReportedBytes = copied;
                            lastReportedPercent = percent;
                        }
                    }
                }
                if (listener != null) listener.onProgress(copied, size);
                output.getFD().sync();
            }
            if (destination.exists() || !temporary.renameTo(destination)) {
                throw new java.io.IOException("No se pudo finalizar la copia de la ISO.");
            }
            published = true;
            return destination;
        } finally {
            // Also clean up if allocation or another Error aborts the copy.
            if (!published) temporary.delete();
        }
    }
    /** The provider's declared size, or -1 when it does not report one. */
    private static long sourceSize(ContentResolver resolver, Uri source) {
        try (Cursor cursor = resolver.query(source,
                new String[] { OpenableColumns.SIZE }, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) return cursor.getLong(0);
        } catch (Exception ignored) {
        }
        return -1;
    }

    /**
     * Runs under the import request guard, so no copy or extraction is using the library.
     * A completed copy that no library entry references was left by an interrupted install;
     * the timestamp prefix limits removal to files this class created.
     */
    private static void removeAbandonedCopies(File library, Set<String> referencedNames) {
        File[] files = library.listFiles();
        if (files == null) return;
        for (File file : files) {
            String name = file.getName();
            if (!file.isFile()) continue;
            boolean partial = name.endsWith(".iso.part");
            boolean orphan = name.matches("[0-9]{13}_.*") && name.toLowerCase(java.util.Locale.ROOT).endsWith(".iso")
                    && !referencedNames.contains(name);
            if ((partial || orphan) && file.delete()) {
                DiagnosticsManager.record("Copia ISO abandonada eliminada: " + name);
            }
        }
    }
}
