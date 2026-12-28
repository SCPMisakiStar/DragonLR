package com.tenkaichiduo.ttt;

import android.content.Context;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.security.MessageDigest;
import java.util.Locale;

/**
 * Stores user-selected TTT boot files privately. It does not decrypt, patch,
 * execute, or distribute game code.
 */
public final class TttBootFileStore {
    private static final long MAX_BYTES = 64L * 1024L * 1024L;

    public static final class Result {
        public final boolean ok;
        public final String message;
        public Result(boolean ok, String message) { this.ok = ok; this.message = message; }
    }

    private TttBootFileStore() {}

    public static Result importFile(Context context, InputStream input, boolean decryptedElf, String displayName) {
        if (input == null) return new Result(false, "No se pudo abrir el archivo seleccionado.");
        File directory = new File(context.getFilesDir(),
                decryptedElf ? "ttt/boot/decrypted" : "ttt/boot/original");
        if (!directory.exists() && !directory.mkdirs()) {
            return new Result(false, "No se pudo crear el almacenamiento privado de TTT.");
        }
        File destination = new File(directory, decryptedElf ? "EBOOT.ELF" : "EBOOT.BIN");
        File temporary = new File(directory, destination.getName() + ".tmp");
        long total = 0;
        byte[] header = new byte[52];
        int headerBytes = 0;
        try (InputStream source = input; FileOutputStream output = new FileOutputStream(temporary)) {
            byte[] buffer = new byte[64 * 1024];
            int count;
            while ((count = source.read(buffer)) != -1) {
                total += count;
                if (total > MAX_BYTES) throw new java.io.IOException("El archivo supera el límite de 64 MiB.");
                if (headerBytes < header.length) {
                    int take = Math.min(count, header.length - headerBytes);
                    System.arraycopy(buffer, 0, header, headerBytes, take);
                    headerBytes += take;
                }
                output.write(buffer, 0, count);
            }
            output.getFD().sync();
            if (total < 4) throw new java.io.IOException("El archivo está vacío o es demasiado pequeño.");
            if (decryptedElf && !isMipsElf32Le(header, headerBytes)) {
                throw new java.io.IOException("El archivo no parece un ELF MIPS de 32 bits little-endian. El archivo se rechazó.");
            }
            // Replace atomically and preserve the previous valid selection if
            // the final rename fails (important on low-storage Android devices).
            File backup = new File(directory, destination.getName() + ".previous");
            if (backup.exists() && !backup.delete()) {
                throw new java.io.IOException("No se pudo limpiar la copia anterior.");
            }
            boolean hadPrevious = destination.exists();
            if (hadPrevious && !destination.renameTo(backup)) {
                throw new java.io.IOException("No se pudo proteger el archivo anterior.");
            }
            if (!temporary.renameTo(destination)) {
                if (hadPrevious) backup.renameTo(destination);
                throw new java.io.IOException("No se pudo guardar el archivo.");
            }
            if (backup.exists()) backup.delete();
            return new Result(true, (decryptedElf ? "ELF descifrado" : "EBOOT original")
                    + " guardado en almacenamiento privado (" + total + " bytes, SHA-256 "
                    + sha256(destination) + "). Nombre de origen: "
                    + (displayName == null ? "desconocido" : displayName) + ".");
        } catch (Exception error) {
            temporary.delete();
            return new Result(false, "No se pudo importar el archivo: " + error.getMessage());
        }
    }


    public static Result importGameIso(Context context, InputStream input, String displayName) {
        if (input == null) return new Result(false, "No se pudo abrir la ISO seleccionada.");
        File directory = new File(context.getFilesDir(), "ttt/game");
        if (!directory.exists() && !directory.mkdirs()) {
            return new Result(false, "No se pudo crear el almacenamiento privado del juego.");
        }
        File destination = new File(directory, "game.iso");
        File temporary = new File(directory, "game.iso.tmp");
        File backup = new File(directory, "game.iso.previous");
        long total = 0;
        try (InputStream source = input; FileOutputStream output = new FileOutputStream(temporary)) {
            byte[] buffer = new byte[1024 * 1024];
            int count;
            while ((count = source.read(buffer)) != -1) {
                total += count;
                if (total > 4L * 1024L * 1024L * 1024L) {
                    throw new java.io.IOException("La ISO supera el límite de 4 GiB.");
                }
                output.write(buffer, 0, count);
            }
            output.getFD().sync();
            if (total < 32776L) throw new java.io.IOException("La imagen es demasiado pequeña para ser una ISO de PSP.");
            try (java.io.RandomAccessFile check = new java.io.RandomAccessFile(temporary, "r")) {
                check.seek(16L * 2048L);
                int type = check.readUnsignedByte();
                byte[] signature = new byte[5];
                check.readFully(signature);
                int version = check.readUnsignedByte();
                if (type != 1 || signature[0] != 'C' || signature[1] != 'D'
                        || signature[2] != '0' || signature[3] != '0'
                        || signature[4] != '1' || version != 1) {
                    throw new java.io.IOException("No se encontró el descriptor ISO-9660 esperado en el sector 16.");
                }
            }
            if (backup.exists() && !backup.delete()) {
                throw new java.io.IOException("No se pudo limpiar la copia anterior de la ISO.");
            }
            boolean hadPrevious = destination.exists();
            if (hadPrevious && !destination.renameTo(backup)) {
                throw new java.io.IOException("No se pudo proteger la ISO anterior.");
            }
            if (!temporary.renameTo(destination)) {
                if (hadPrevious) backup.renameTo(destination);
                throw new java.io.IOException("No se pudo activar la nueva ISO.");
            }
            if (backup.exists()) backup.delete();
            return new Result(true, "ISO de juego guardada (" + total + " bytes, SHA-256 "
                    + sha256(destination) + "). Origen: "
                    + (displayName == null ? "desconocido" : displayName) + ".");
        } catch (Exception error) {
            temporary.delete();
            return new Result(false, "No se pudo importar la ISO: " + error.getMessage());
        }
    }

    private static boolean isMipsElf32Le(byte[] h, int n) {
        if (n < 52) return false;
        int type = (h[16] & 0xff) | ((h[17] & 0xff) << 8);
        int headerSize = (h[40] & 0xff) | ((h[41] & 0xff) << 8);
        long version = (h[20] & 0xffL) | ((h[21] & 0xffL) << 8)
                | ((h[22] & 0xffL) << 16) | ((h[23] & 0xffL) << 24);
        return (h[0] & 0xff) == 0x7f && h[1] == 'E' && h[2] == 'L' && h[3] == 'F'
                && h[4] == 1 && h[5] == 1 && h[6] == 1
                && (type == 2 || type == 3)
                && (h[18] & 0xff) == 8 && h[19] == 0
                && version == 1 && headerSize == 52;
    }

    private static String sha256(File file) throws Exception {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        try (InputStream input = new FileInputStream(file)) {
            byte[] buffer = new byte[64 * 1024];
            int count;
            while ((count = input.read(buffer)) != -1) digest.update(buffer, 0, count);
        }
        StringBuilder out = new StringBuilder();
        for (byte b : digest.digest()) out.append(String.format(Locale.ROOT, "%02x", b & 0xff));
        return out.toString();
    }

    /** Deletes the imported ISO and EBOOT files (the engine package is not touched). Returns true when none remain. */
    public static boolean clear(Context context) {
        File root = new File(context.getFilesDir(), "ttt");
        deleteTree(root);
        return !root.exists();
    }

    private static void deleteTree(File file) {
        if (file == null || !file.exists()) return;
        File[] children = file.listFiles();
        if (children != null) for (File child : children) deleteTree(child);
        file.delete();
    }

    public static boolean hasIso(Context context) { return new File(context.getFilesDir(), "ttt/game/game.iso").isFile(); }
    public static boolean hasElf(Context context) { return new File(context.getFilesDir(), "ttt/boot/decrypted/EBOOT.ELF").isFile(); }

    public static String status(Context context) {
        File original = new File(context.getFilesDir(), "ttt/boot/original/EBOOT.BIN");
        File decrypted = new File(context.getFilesDir(), "ttt/boot/decrypted/EBOOT.ELF");
        File iso = new File(context.getFilesDir(), "ttt/game/game.iso");
        return "ISO de juego: " + (iso.isFile() ? iso.length() + " bytes importados" : "no seleccionada")
                + "\nEBOOT original: " + (original.isFile() ? original.length() + " bytes importados" : "no seleccionado")
                + "\nELF MIPS descifrado: " + (decrypted.isFile() ? decrypted.length() + " bytes importados" : "no seleccionado");
    }
}
