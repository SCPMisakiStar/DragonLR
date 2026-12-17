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

    static File copy(ContentResolver resolver, File libraryDirectory,
            Uri source, String originalName) throws Exception {
        if (libraryDirectory == null) {
            throw new java.io.IOException("No se pudo acceder al almacenamiento de la aplicación.");
        }

        File library = libraryDirectory;
        if (!library.isDirectory() && !library.mkdirs()) {
            throw new java.io.IOException("No se pudo crear la biblioteca.");
        }

        String safeName = originalName.replaceAll("[^A-Za-z0-9._-]", "_");
        if (!safeName.toLowerCase().endsWith(".iso")) safeName += ".iso";
        String prefix = System.currentTimeMillis() + "_";
        File destination = new File(library, prefix + safeName);
        int suffix = 1;
        while (!destination.createNewFile()) {
            destination = new File(library, prefix + suffix + "_" + safeName);
            suffix++;
        }

        try {
            try (InputStream input = resolver.openInputStream(source);
                 FileOutputStream output = new FileOutputStream(destination)) {
                if (input == null) throw new java.io.IOException("No se pudo abrir el archivo.");
                byte[] buffer = new byte[65536];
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
