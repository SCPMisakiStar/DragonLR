package com.dragonlr.bt3;

import android.content.ContentResolver;
import android.net.Uri;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** Imports ZIP-container .pak character packages without changing their on-disk structure. */
final class ModPakImportService {
    private ModPakImportService() { }

    static void importCharacter(ContentResolver resolver, Uri uri, String archiveName, File destination) throws Exception {
        importCharacter(resolver, uri, archiveName, destination, new ModFileStore.ImportBudget());
    }

    static void importCharacter(ContentResolver resolver, Uri uri, String archiveName, File destination,
                                ModFileStore.ImportBudget budget) throws Exception {
        synchronized (ModFileStore.class) {
        File staging = ModFileStore.createUniqueDirectory(destination, ".pak-import-");
        try {
            int entries = 0;
            long totalBytes = 0L;
            byte[] buffer = new byte[65536];
            InputStream raw = resolver.openInputStream(uri);
            if (raw == null) throw new java.io.IOException("No se pudo abrir " + archiveName);
            try (ZipInputStream zip = new ZipInputStream(raw)) {
                ZipEntry entry;
                while ((entry = zip.getNextEntry()) != null) {
                    if (++entries > 4096) throw new java.io.IOException("El .pak supera el límite de 4096 elementos.");
                    String entryName = entry.getName();
                    if (entryName == null || entryName.isEmpty()
                            || entryName.indexOf(0) >= 0) {
                        throw new java.io.IOException("El .pak contiene una ruta vacía o no válida.");
                    }
                    String normalized = entryName.replace('\\', '/');
                    if (normalized.startsWith("/") || normalized.matches("^[A-Za-z]:.*")) {
                        throw new java.io.IOException("El .pak contiene una ruta absoluta.");
                    }
                    String[] parts = normalized.split("/");
                    for (String part : parts) {
                        if (part.equals("..") || part.equals(".")) {
                            throw new java.io.IOException("El .pak intenta salir de su carpeta.");
                        }
                    }
                    File output = new File(staging, normalized);
                    if (output.exists() && !entry.isDirectory()) {
                        throw new java.io.IOException("El .pak contiene rutas duplicadas.");
                    }
                    String rootPath = staging.getCanonicalPath() + File.separator;
                    String outputPath = output.getCanonicalPath();
                    if (!outputPath.startsWith(rootPath) && !outputPath.equals(staging.getCanonicalPath())) {
                        throw new java.io.IOException("Ruta insegura dentro del .pak.");
                    }
                    if (entry.isDirectory()) {
                        if (!output.isDirectory() && !output.mkdirs()) {
                            throw new java.io.IOException("No se pudo crear una carpeta del .pak.");
                        }
                    } else {
                        File parent = output.getParentFile();
                        if (parent == null || (!parent.isDirectory() && !parent.mkdirs())) {
                            throw new java.io.IOException("No se pudo crear la carpeta de un recurso.");
                        }
                        long fileBytes = 0L;
                        budget.beginFile();
                        if (!output.createNewFile()) {
                            throw new java.io.IOException("El .pak intenta sobrescribir un recurso existente.");
                        }
                        boolean complete = false;
                        try {
                            try (FileOutputStream stream = new FileOutputStream(output)) {
                                int read;
                                while ((read = zip.read(buffer)) != -1) {
                                    fileBytes += read;
                                    totalBytes += read;
                                    budget.consume(read, staging);
                                    if (fileBytes > 128L * 1024L * 1024L
                                            || totalBytes > 512L * 1024L * 1024L) {
                                        throw new java.io.IOException("El .pak supera los límites de extracción (128 MB por archivo / 512 MB total).");
                                    }
                                    stream.write(buffer, 0, read);
                                }
                                stream.getFD().sync();
                            }
                            complete = true;
                        } finally {
                            if (!complete) output.delete();
                        }
                    }
                    zip.closeEntry();
                }
            } catch (java.util.zip.ZipException invalidArchive) {
                throw new java.io.IOException("Este .pak no es un contenedor ZIP compatible. Su formato requiere un extractor específico.");
            }

            File packageRoot = null;
            if (new File(staging, "character.json").isFile()) {
                packageRoot = staging;
            } else {
                File[] children = staging.listFiles();
                if (children != null) {
                    for (File child : children) {
                        if (child.isDirectory() && new File(child, "character.json").isFile()) {
                            if (packageRoot != null) {
                                throw new java.io.IOException("El .pak contiene más de un paquete de personaje.");
                            }
                            packageRoot = child;
                        }
                    }
                }
            }
            if (packageRoot == null) {
                throw new java.io.IOException("El .pak no contiene character.json en la raíz ni en una única carpeta raíz.");
            }

            String baseName = archiveName.replaceFirst("(?i)\\.pak$", "");
            File target = ModFileStore.uniqueDestination(destination, baseName);
            if (!packageRoot.renameTo(target)) {
                throw new java.io.IOException("No se pudo instalar el paquete extraído.");
            }
        } finally {
            ModFileStore.deleteRecursively(staging);
        }
        }
    }

}