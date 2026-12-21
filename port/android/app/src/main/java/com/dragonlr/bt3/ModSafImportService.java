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
        void importSong(Uri documentUri, String displayName, File destination) throws Exception;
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
            try {
                copyDirectory(resolver, treeUri, rootId, staging, section, 0, imported, visited,
                        normalizer, songImporter, copyBuffer);
                if (imported[0] == 0) {
                    throw new IOException("La carpeta no contiene archivos compatibles para esta sección.");
                }

                if (section == 5) {
                    publishStageFiles(staging, destination);
                    return imported[0];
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

    private static void publishStageFiles(File staging, File destination) throws IOException {
        File[] files = staging.listFiles();
        if (files == null) throw new IOException("No se pudieron enumerar los escenarios importados.");
        File[] published = new File[files.length];
        int count = 0;
        try {
            for (File file : files) {
                if (!file.isFile() || !file.getName().toLowerCase(java.util.Locale.ROOT).endsWith(".unk")) continue;
                File target = ModFileStore.uniqueDestination(destination, file.getName());
                if (!file.renameTo(target)) {
                    throw new IOException("No se pudo instalar el escenario " + file.getName() + ".");
                }
                published[count++] = target;
            }
            if (count == 0) throw new IOException("La carpeta no contiene archivos .unk.");
        } catch (IOException error) {
            for (int i = 0; i < count; i++) published[i].delete();
            throw error;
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

    private static void copyDirectory(ContentResolver resolver, Uri treeUri, String documentId,
                                      File destination, int section, int depth, int[] imported, int[] visited,
                                      NameNormalizer normalizer, SongImporter songImporter,
                                      byte[] copyBuffer) throws Exception {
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
                    if (section == 5) {
                        // Stage packs are scanned as flat .unk files, so preserve no SAF subdirectories.
                        copyDirectory(resolver, treeUri, childId, destination, section, depth + 1,
                                imported, visited, normalizer, songImporter, copyBuffer);
                    } else {
                        String childName = safeChildName(name);
                        File child = new File(destination, childName);
                        if (child.exists()) {
                            child = ModFileStore.uniqueDestination(destination, childName);
                        }
                        if (!child.mkdirs()) throw new IOException("No se pudo crear " + childName);
                        copyDirectory(resolver, treeUri, childId, child, section, depth + 1,
                                imported, visited, normalizer, songImporter, copyBuffer);
                    }
                } else {
                    if (section == 5 && !name.toLowerCase(java.util.Locale.ROOT).endsWith(".unk")) continue;
                    Uri fileUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, childId);
                    String normalizedName = normalizer.normalize(fileUri, name, section);
                    String childName = safeChildName(normalizedName);
                    File child = new File(destination, childName);
                    if (section == 6 && childName.toLowerCase(java.util.Locale.ROOT).endsWith(".m4a")) {
                        songImporter.importSong(fileUri, childName, destination);
                        imported[0]++;
                        continue;
                    }
                    if (child.exists()) child = ModFileStore.uniqueDestination(destination, childName);
                    try (InputStream input = resolver.openInputStream(fileUri)) {
                        if (input == null) throw new IOException("No se pudo leer " + childName);
                        ModFileStore.copyStream(input, child, copyBuffer);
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
