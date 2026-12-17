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

            String rootId = DocumentsContract.getTreeDocumentId(treeUri);
            Uri rootDocument = DocumentsContract.buildDocumentUriUsingTree(treeUri, rootId);
            String targetName = queryDocumentName(resolver, rootDocument);
            File staging = new File(destination, ".saf-import-" + System.nanoTime());
            if (!staging.mkdirs()) {
                throw new IOException("No se pudo crear el área temporal de la carpeta.");
            }

            int[] imported = {0};
            byte[] copyBuffer = new byte[65536];
            try {
                copyDirectory(resolver, treeUri, rootId, staging, section, 0, imported,
                        normalizer, songImporter, copyBuffer);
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
                        ? "Error al leer la carpeta." : error.getMessage(), imported[0], error);
            } finally {
                // Only the private staging directory is removed; a published target is never traversed.
                ModFileStore.deleteRecursively(staging);
            }
        }
    }

    private static void copyDirectory(ContentResolver resolver, Uri treeUri, String documentId,
                                      File destination, int section, int depth, int[] imported,
                                      NameNormalizer normalizer, SongImporter songImporter,
                                      byte[] copyBuffer) throws Exception {
        if (depth > 20 || imported[0] >= 5000) {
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
                File child = new File(destination, new File(name).getName());
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(mime)) {
                    if (child.exists()) {
                        child = ModFileStore.uniqueDestination(destination, child.getName());
                    }
                    if (!child.mkdirs()) throw new IOException("No se pudo crear " + name);
                    copyDirectory(resolver, treeUri, childId, child, section, depth + 1,
                            imported, normalizer, songImporter, copyBuffer);
                } else {
                    // Do not filter extensions: mod folders may contain manifests and auxiliary resources.
                    Uri fileUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, childId);
                    name = normalizer.normalize(fileUri, name, section);
                    child = new File(destination, new File(name).getName());
                    if (section == 6 && name.toLowerCase(java.util.Locale.ROOT).endsWith(".m4a")) {
                        songImporter.importSong(fileUri, name, destination);
                        imported[0]++;
                        continue;
                    }
                    if (child.exists()) child = ModFileStore.uniqueDestination(destination, name);
                    try (InputStream input = resolver.openInputStream(fileUri)) {
                        if (input == null) throw new IOException("No se pudo leer " + name);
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
