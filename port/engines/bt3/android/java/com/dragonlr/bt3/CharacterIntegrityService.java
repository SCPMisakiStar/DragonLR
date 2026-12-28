package com.dragonlr.bt3;

import java.io.File;
import java.io.FileInputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.concurrent.atomic.AtomicBoolean;

/** Read-only SHA-256 verification helpers for custom character package assets. */
final class CharacterIntegrityService {
    private CharacterIntegrityService() { }

    static String sha256PackageAsset(String packageDirectory, String relativePath, long expectedSize,
                                       java.util.concurrent.atomic.AtomicBoolean cancelled, byte[] buffer) {
        if (cancelled.get() || relativePath == null || relativePath.isEmpty()
                || expectedSize < 0L || buffer == null || buffer.length == 0) return null;
        try {
            File root = new File(packageDirectory).getCanonicalFile();
            File target = new File(root, relativePath).getCanonicalFile();
            String rootPath = root.getPath();
            String targetPath = target.getPath();
            if (!targetPath.startsWith(rootPath + File.separator)
                    || !target.isFile() || target.length() != expectedSize) return null;
            MessageDigest digest = MessageDigest.getInstance("SHA-256");
            long total = 0L;
            try (InputStream input = new FileInputStream(target)) {
                int count;
                while (!cancelled.get() && (count = input.read(buffer)) != -1) {
                    total += count;
                    if (total > expectedSize) return null;
                    digest.update(buffer, 0, count);
                }
            }
            if (cancelled.get() || total != expectedSize || target.length() != expectedSize) return null;
            byte[] bytes = digest.digest();
            char[] hex = "0123456789abcdef".toCharArray();
            StringBuilder result = new StringBuilder(bytes.length * 2);
            for (byte value : bytes) {
                int v = value & 0xff;
                result.append(hex[v >>> 4]).append(hex[v & 0x0f]);
            }
            return result.toString();
        } catch (Exception ignored) {
            return null;
        }
    }

    static String characterBaselineKey(String packageDirectory, String packageId, String version) {
        try {
            MessageDigest digest = MessageDigest.getInstance("SHA-256");
            String identity = new File(packageDirectory).getCanonicalPath()
                    + "\n" + packageId + "\n" + version;
            byte[] bytes = digest.digest(identity.getBytes(StandardCharsets.UTF_8));
            StringBuilder key = new StringBuilder("package_");
            char[] hex = "0123456789abcdef".toCharArray();
            for (byte value : bytes) {
                int v = value & 0xff;
                key.append(hex[v >>> 4]).append(hex[v & 0x0f]);
            }
            return key.toString();
        } catch (Exception error) {
            return "package_invalid_identity";
        }
    }

}
