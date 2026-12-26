package com.dragonlr.bt3;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Performs recursive Storage Access Framework imports without owning launcher UI state. */
final class ModSafImportService {
    interface NameNormalizer {
        String normalize(Uri documentUri, String displayName, int section) throws Exception;
    }

    interface SongImporter {
        void importSong(Uri documentUri, String displayName, File destination,
                        ModFileStore.ImportBudget budget) throws Exception;
    }

    static final class ImportException extends IOException {
        final int importedCount;

        ImportException(String message, int importedCount, Exception cause) {
            super(message, cause);
            this.importedCount = importedCount;
        }
    }

    private ModSafImportService() { }

    static int importFolder(ContentResolver resolver, Uri treeUri, File destination, int section,
                            NameNormalizer normalizer, SongImporter songImporter) throws Exception {
        synchronized (ModFileStore.class) {
            if (resolver == null || treeUri == null || destination == null
                    || normalizer == null || songImporter == null) {
                throw new IOException("No se pudo preparar la importación de la carpeta.");
            }
            if (!destination.exists() && !destination.mkdirs()) {
                throw new IOException("No se pudo crear la carpeta de destino.");
            }

            ModFileStore.removeAbandonedStaging(destination);

            String rootId = DocumentsContract.getTreeDocumentId(treeUri);
            Uri rootDocument = DocumentsContract.buildDocumentUriUsingTree(treeUri, rootId);
            String targetName = queryDocumentName(resolver, rootDocument);
            File staging = ModFileStore.createUniqueDirectory(destination, ".saf-import-");

            int[] imported = {0};
            int[] visited = {0};
            byte[] copyBuffer = new byte[65536];
            ModFileStore.ImportBudget budget = new ModFileStore.ImportBudget();
            try {
                if (section == 5) {
                    // Flatten nested .unk files, then translate the selected folder's manifest
                    // to the collision-safe filenames that were actually installed.
                    Map<String, String> importedNames = new HashMap<>();
                    copyStageDirectory(resolver, treeUri, rootId, staging, 0, imported, visited,
                            copyBuffer, budget, importedNames);
                    if (imported[0] == 0) {
                        throw new IOException("La carpeta no contiene archivos .unk.");
                    }
                    List<String> manifestEntries = new ArrayList<>();
                    readStageManifest(resolver, treeUri, rootId, importedNames, manifestEntries);
                    File[] stagedFiles = staging.listFiles();
                    if (stagedFiles == null) throw new IOException("No se pudieron preparar los escenarios.");
                    File[] installedFiles = new File[stagedFiles.length];
                    Map<String, String> installedNames = new HashMap<>();
                    int installedCount = 0;
                    try {
                        for (File stagedFile : stagedFiles) {
                            File target = ModFileStore.uniqueDestination(destination, stagedFile.getName());
                            if (!stagedFile.renameTo(target)) {
                                throw new IOException("No se pudo instalar " + stagedFile.getName());
                            }
                            installedFiles[installedCount++] = target;
                            installedNames.put(stagedFile.getName(), target.getName());
                        }
                        List<String> installedManifestEntries = new ArrayList<>();
                        for (String entry : manifestEntries) {
                            int separator = entry.indexOf('|');
                            String installedName = installedNames.get(entry.substring(0, separator));
                            if (installedName != null) {
                                installedManifestEntries.add(installedName + entry.substring(separator));
                            }
                        }
                        appendStageManifest(destination, installedManifestEntries);
                    } catch (Exception error) {
                        for (int i = 0; i < installedCount; i++) {
                            ModFileStore.deleteRecursively(installedFiles[i]);
                        }
                        throw error;
                    }
                    return imported[0];
                }
                copyDirectory(resolver, treeUri, rootId, staging, section, 0, imported, visited,
                        normalizer, songImporter, copyBuffer, budget);
                if (imported[0] == 0) {
                    throw new IOException("La carpeta no contiene archivos compatibles para esta sección.");
                }

                File target = ModFileStore.uniqueDestination(destination, targetName);
                if (!staging.renameTo(target)) {
                    throw new IOException("No se pudo instalar la carpeta del mod.");
                }
                return imported[0];
            } catch (Exception error) {
                throw new ImportException(error.getMessage() == null
                        ? "Error al leer la carpeta." : error.getMessage(), 0, error);
            } finally {
                // Only the private staging directory is removed; a published target is never traversed.
                ModFileStore.deleteRecursively(staging);
            }
        }
    }

    private static String safeChildName(String name) throws IOException {
        if (name == null || name.isEmpty() || name.indexOf(0) >= 0) {
            throw new IOException("La carpeta contiene un nombre de recurso no válido.");
        }
        String leaf = new File(name).getName();
        if (leaf.isEmpty() || leaf.equals(".") || leaf.equals("..")) {
            throw new IOException("La carpeta contiene un nombre de recurso no válido.");
        }
        return leaf;
    }

    private static void copyStageDirectory(ContentResolver resolver, Uri treeUri, String documentId,
                                           File destination, int depth, int[] imported, int[] visited,
                                           byte[] copyBuffer, ModFileStore.ImportBudget budget,
                                           Map<String, String> importedNames) throws Exception {
        if (depth > 20) {
            throw new IOException("La carpeta supera el límite de seguridad de importación.");
        }
        Uri childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, documentId);
        try (Cursor cursor = resolver.query(childrenUri,
                new String[] { DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                        DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                        DocumentsContract.Document.COLUMN_MIME_TYPE }, null, null, null)) {
            if (cursor == null) throw new IOException("No se pudo leer el contenido de la carpeta.");
            while (cursor.moveToNext()) {
                String childId = cursor.getString(0);
                String name = cursor.getString(1);
                String mime = cursor.getString(2);
                if (name == null || name.isEmpty() || name.equals(".") || name.equals("..")) continue;
                if (++visited[0] > 5000) {
                    throw new IOException("La carpeta supera el límite de seguridad de importación.");
                }
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(mime)) {
                    copyStageDirectory(resolver, treeUri, childId, destination, depth + 1,
                            imported, visited, copyBuffer, budget, importedNames);
                    continue;
                }
                if (!name.toLowerCase(java.util.Locale.ROOT).endsWith(".unk")) continue;
                String childName = safeChildName(name);
                File output = new File(destination, childName);
                if (output.exists()) output = ModFileStore.uniqueDestination(destination, childName);
                importedNames.putIfAbsent(childName, output.getName());
                Uri fileUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, childId);
                try (InputStream input = resolver.openInputStream(fileUri)) {
                    if (input == null) throw new IOException("No se pudo leer " + childName);
                    ModFileStore.copyStream(input, output, copyBuffer, budget);
                }
                imported[0]++;
            }
        }
    }

    private static void readStageManifest(ContentResolver resolver, Uri treeUri, String rootId,
                                           Map<String, String> importedNames,
                                           List<String> entries) throws Exception {
        Uri childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, rootId);
        try (Cursor cursor = resolver.query(childrenUri,
                new String[] { DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                        DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                        DocumentsContract.Document.COLUMN_MIME_TYPE }, null, null, null)) {
            if (cursor == null) throw new IOException("No se pudo leer el contenido de la carpeta.");
            while (cursor.moveToNext()) {
                String name = cursor.getString(1);
                String mime = cursor.getString(2);
                if (!"maps.txt".equalsIgnoreCase(name)
                        || DocumentsContract.Document.MIME_TYPE_DIR.equals(mime)) continue;
                Uri fileUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, cursor.getString(0));
                try (InputStream input = resolver.openInputStream(fileUri);
                     BufferedReader reader = input == null ? null : new BufferedReader(
                             new InputStreamReader(input, StandardCharsets.UTF_8))) {
                    if (reader == null) throw new IOException("No se pudo leer maps.txt.");
                    String line;
                    while ((line = reader.readLine()) != null) {
                        String trimmed = line.trim();
                        if (trimmed.isEmpty() || trimmed.startsWith("#")) continue;
                        int separator = line.indexOf('|');
                        if (separator < 1) continue;
                        String sourceName = line.substring(0, separator).trim();
                        String displayName = line.substring(separator + 1).trim();
                        if (sourceName.isEmpty() || displayName.isEmpty()
                                || displayName.indexOf('|') >= 0) continue;
                        String importedName = importedNames.get(new File(sourceName).getName());
                        if (importedName != null && importedName.toLowerCase(java.util.Locale.ROOT)
                                .endsWith(".unk")) {
                            entries.add(importedName + "|" + displayName);
                        }
                    }
                }
                return;
            }
        }
    }

    private static void appendStageManifest(File destination, List<String> entries) throws IOException {
        if (entries.isEmpty()) return;
        File manifest = new File(destination, "maps.txt");
        Set<String> existingFiles = new HashSet<>();
        StringBuilder content = new StringBuilder();
        if (manifest.isFile()) {
            try (BufferedReader reader = new BufferedReader(new InputStreamReader(
                    new FileInputStream(manifest), StandardCharsets.UTF_8))) {
                String line;
                while ((line = reader.readLine()) != null) {
                    content.append(line).append('\n');
                    int separator = line.indexOf('|');
                    if (separator > 0) existingFiles.add(line.substring(0, separator).trim());
                }
            }
        }
        for (String entry : entries) {
            int separator = entry.indexOf('|');
            String fileName = entry.substring(0, separator);
            if (existingFiles.add(fileName)) content.append(entry).append('\n');
        }
        File temporary = File.createTempFile(".maps-import-", ".tmp", destination);
        File backup = null;
        try {
            try (OutputStreamWriter writer = new OutputStreamWriter(
                    new FileOutputStream(temporary), StandardCharsets.UTF_8)) {
                writer.write(content.toString());
            }
            if (manifest.exists()) {
                backup = File.createTempFile(".maps-backup-", ".tmp", destination);
                if (!backup.delete() || !manifest.renameTo(backup)) {
                    throw new IOException("No se pudo preparar la actualización de maps.txt.");
                }
            }
            if (!temporary.renameTo(manifest)) {
                if (backup != null) backup.renameTo(manifest);
                throw new IOException("No se pudo actualizar maps.txt.");
            }
            if (backup != null) ModFileStore.deleteRecursively(backup);
        } finally {
            ModFileStore.deleteRecursively(temporary);
            if (backup != null && backup.exists() && manifest.exists()) {
                ModFileStore.deleteRecursively(backup);
            }
        }
    }

    private static void copyDirectory(ContentResolver resolver, Uri treeUri, String documentId,
                                      File destination, int section, int depth, int[] imported, int[] visited,
                                      NameNormalizer normalizer, SongImporter songImporter,
                                      byte[] copyBuffer, ModFileStore.ImportBudget budget) throws Exception {
        if (depth > 20) {
            throw new IOException("La carpeta supera el límite de seguridad de importación.");
        }
        Uri childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, documentId);
        try (Cursor cursor = resolver.query(childrenUri,
                new String[] { DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                        DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                        DocumentsContract.Document.COLUMN_MIME_TYPE }, null, null, null)) {
            if (cursor == null) throw new IOException("No se pudo leer el contenido de la carpeta.");
            while (cursor.moveToNext()) {
                String childId = cursor.getString(0);
                String name = cursor.getString(1);
                String mime = cursor.getString(2);
                if (name == null || name.isEmpty() || name.equals(".") || name.equals("..")) continue;
                if (++visited[0] > 5000) {
                    throw new IOException("La carpeta supera el límite de seguridad de importación.");
                }
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(mime)) {
                    String childName = safeChildName(name);
                    File child = new File(destination, childName);
                    if (child.exists()) {
                        child = ModFileStore.uniqueDestination(destination, childName);
                    }
                    if (!child.mkdirs()) throw new IOException("No se pudo crear " + childName);
                    copyDirectory(resolver, treeUri, childId, child, section, depth + 1,
                            imported, visited, normalizer, songImporter, copyBuffer, budget);
                } else {
                    Uri fileUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, childId);
                    String normalizedName = normalizer.normalize(fileUri, name, section);
                    String childName = safeChildName(normalizedName);
                    File child = new File(destination, childName);
                    if (section == 6 && childName.toLowerCase(java.util.Locale.ROOT).endsWith(".m4a")) {
                        songImporter.importSong(fileUri, childName, destination, budget);
                        imported[0]++;
                        continue;
                    }
                    if (child.exists()) child = ModFileStore.uniqueDestination(destination, childName);
                    try (InputStream input = resolver.openInputStream(fileUri)) {
                        if (input == null) throw new IOException("No se pudo leer " + childName);
                        ModFileStore.copyStream(input, child, copyBuffer, budget);
                    }
                    imported[0]++;
                }
            }
        }
    }

    private static String queryDocumentName(ContentResolver resolver, Uri documentUri) {
        try (Cursor cursor = resolver.query(documentUri,
                new String[] { DocumentsContract.Document.COLUMN_DISPLAY_NAME }, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                String name = cursor.getString(0);
                if (name != null && !name.trim().isEmpty()) return new File(name).getName();
            }
        } catch (Exception ignored) { }
        return "Mod importado";
    }
}
