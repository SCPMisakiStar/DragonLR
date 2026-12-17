package com.dragonlr.bt3;

import android.content.ContentResolver;
import android.net.Uri;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;

/**
 * Owns the temporary ISO copy created before native extraction.
 *
 * The destination remains in the app's existing external-files/library directory;
 * the copy is synced before it is handed to the extraction flow.
 */
final class IsoImportService {
    private IsoImportService() {
    }

    static File copy(ContentResolver resolver, File externalFilesDirectory,
            Uri source, String originalName) throws Exception {
        if (externalFilesDirectory == null) {
            throw new java.io.IOException("No se pudo acceder al almacenamiento de la aplicación.");
        }

        File library = new File(externalFilesDirectory, "library");
        if (!library.exists() && !library.mkdirs()) {
            throw new java.io.IOException("No se pudo crear la biblioteca.");
        }

        String safeName = originalName.replaceAll("[^A-Za-z0-9._-]", "_");
        if (!safeName.toLowerCase().endsWith(".iso")) safeName += ".iso";
        File destination = new File(library, System.currentTimeMillis() + "_" + safeName);
        try {
            try (InputStream input = resolver.openInputStream(source);
                 FileOutputStream output = new FileOutputStream(destination)) {
                if (input == null) throw new java.io.IOException("No se pudo abrir el archivo.");
                byte[] buffer = new byte[1024 * 1024];
                int count;
                while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
                output.getFD().sync();
            }
            return destination;
        } catch (Exception error) {
            destination.delete();
            throw error;
        }
    }
}
