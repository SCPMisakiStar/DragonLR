package com.dragonlr.bt3;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;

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
                    // Stage archives are discovered directly under stages/, so flatten nested folders
                    // and publish only .unk files into that directory.
                    copyStageDirectory(resolver, treeUri, rootId, staging, 0, imported, visited, copyBuffer, budget);
                    if (imported[0] == 0) {
                        throw new IOException("La carpeta no contiene archivos .unk.");
                    }
                    File[] stagedFiles = staging.listFiles();
                    if (stagedFiles == null) throw new IOException("No se pudieron preparar los escenarios.");
                    File[] installedFiles = new File[stagedFiles.length];
                    int installedCount = 0;
                    try {
                        for (File stagedFile : stagedFiles) {
                            File target = ModFileStore.uniqueDestination(destination, stagedFile.getName());
                            if (!stagedFile.renameTo(target)) {
                                throw new IOException("No se pudo instalar " + stagedFile.getName());
                            }
                            installedFiles[installedCount++] = target;
                        }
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
                    copyStageDirectory(resolver, treeUri, childId, destination, depth + 1,
                            imported, visited, copyBuffer, budget);
                    continue;
                }
                if (!name.toLowerCase(java.util.Locale.ROOT).endsWith(".unk")) continue;
                String childName = safeChildName(name);
                File output = new File(destination, childName);
                if (output.exists()) output = ModFileStore.uniqueDestination(destination, childName);
                Uri fileUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, childId);
                try (InputStream input = resolver.openInputStream(fileUri)) {
                    if (input == null) throw new IOException("No se pudo leer " + childName);
                    ModFileStore.copyStream(input, output, copyBuffer, budget);
                }
                imported[0]++;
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
