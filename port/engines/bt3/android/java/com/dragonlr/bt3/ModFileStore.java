package com.dragonlr.bt3;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;

/** File-system operations shared by Android mod and resource imports. */
final class ModFileStore {
    private static final long MAX_IMPORT_FILE_BYTES = 1024L * 1024L * 1024L;
    private static final long MAX_IMPORT_TOTAL_BYTES = 2L * 1024L * 1024L * 1024L;
    private static final long MIN_FREE_SPACE_BYTES = 128L * 1024L * 1024L;

    private ModFileStore() { }

    /** Shared budget for one user-initiated import, including decoded audio and nested packages. */
    static final class ImportBudget {
        private long totalBytes;
        private long currentFileBytes;

        void beginFile() {
            currentFileBytes = 0L;
        }

        void consume(long bytes, File storageLocation) throws IOException {
            if (bytes < 0 || storageLocation == null) {
                throw new IOException("No se pudo verificar el almacenamiento de la importación.");
            }
            if (bytes > MAX_IMPORT_FILE_BYTES - currentFileBytes) {
                throw new IOException("Un archivo supera el límite de importación de 1 GiB.");
            }
            if (bytes > MAX_IMPORT_TOTAL_BYTES - totalBytes) {
                throw new IOException("La importación supera el límite total de 2 GiB.");
            }
            long usable = storageLocation.getUsableSpace();
            if (usable < MIN_FREE_SPACE_BYTES || bytes > usable - MIN_FREE_SPACE_BYTES) {
                throw new IOException("No hay espacio libre suficiente para continuar la importación (se reservan 128 MiB).");
            }
            currentFileBytes += bytes;
            totalBytes += bytes;
        }
    }

    static File uniqueDestination(File directory, String name) throws IOException {
        String safe = new File(name).getName();
        if (safe.isEmpty() || safe.equals(".") || safe.equals("..")) {
            throw new IOException("Nombre de archivo no válido.");
        }
        File candidate = new File(directory, safe);
        if (!candidate.exists()) return candidate;
        int dot = safe.lastIndexOf('.');
        String base = dot > 0 ? safe.substring(0, dot) : safe;
        String extension = dot > 0 ? safe.substring(dot) : "";
        int suffix = 2;
        do {
            candidate = new File(directory, base + " (" + suffix++ + ")" + extension);
        } while (candidate.exists());
        return candidate;
    }

    static File createUniqueDirectory(File parent, String prefix) throws IOException {
        if (parent == null || prefix == null || prefix.isEmpty()
                || !new File(prefix).getName().equals(prefix)
                || prefix.equals(".") || prefix.equals("..")) {
            throw new IOException("Nombre de carpeta temporal no válido.");
        }
        String base = prefix + System.nanoTime();
        for (int suffix = 1; suffix <= 10000; suffix++) {
            File candidate = new File(parent, suffix == 1 ? base : base + "-" + suffix);
            if (candidate.mkdir()) return candidate;
            if (!candidate.exists()) {
                throw new IOException("No se pudo reservar la carpeta temporal.");
            }
        }
        throw new IOException("No se pudo reservar un nombre temporal único.");
    }

    /**
     * Removes staging directories left in an import destination by a process that died mid-import.
     * Call only while holding the ModFileStore class lock, which every creator of them holds.
     */
    static void removeAbandonedStaging(File destination) {
        File[] children = destination == null ? null : destination.listFiles();
        if (children == null) return;
        for (File child : children) {
            String name = child.getName();
            if (child.isDirectory() && (name.startsWith(".saf-import-")
                    || name.startsWith(".pak-import-") || name.startsWith(".lua-import-"))) {
                deleteRecursively(child);
            }
        }
    }

    static void copyStream(InputStream input, File destination) throws IOException {
        copyStream(input, destination, new byte[65536]);
    }

    /**
     * Publishes imported files only after the complete contents have been synced.
     * The temporary sibling keeps the final path absent while the copy is in progress.
     */
    static void copyStream(InputStream input, File destination, byte[] buffer) throws IOException {
        copyStream(input, destination, buffer, null);
    }

    static void copyStream(InputStream input, File destination, byte[] buffer, ImportBudget budget) throws IOException {
        if (input == null) throw new IllegalArgumentException("Flujo de entrada no válido.");
        if (destination == null) throw new IllegalArgumentException("Destino no válido.");
        if (buffer == null || buffer.length == 0) throw new IllegalArgumentException("Búfer de copia no válido.");
        File parent = destination.getParentFile();
        if (parent == null || !parent.isDirectory()) {
            throw new IOException("La carpeta de destino no existe.");
        }
        if (destination.exists()) {
            throw new IOException("El archivo de destino ya existe.");
        }

        File staged = File.createTempFile(".dragonlr-", ".part", parent);
        boolean published = false;
        try {
            try (FileOutputStream output = new FileOutputStream(staged)) {
                int count;
                if (budget != null) budget.beginFile();
                while ((count = input.read(buffer)) != -1) {
                    if (budget != null) budget.consume(count, parent);
                    output.write(buffer, 0, count);
                }
                output.getFD().sync();
            }
            if (destination.exists() || !staged.renameTo(destination)) {
                throw new IOException("No se pudo publicar el archivo importado.");
            }
            published = true;
        } finally {
            if (!published) staged.delete();
        }
    }

    static void deleteRecursively(File file) {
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
