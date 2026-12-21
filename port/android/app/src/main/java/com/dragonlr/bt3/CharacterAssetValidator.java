package com.dragonlr.bt3;

import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** Validates character asset metadata independently of its source serialization format. */
final class CharacterAssetValidator {
    private static final int MAX_ASSETS = 128;

    private CharacterAssetValidator() { }

    static boolean isValidCount(int count) {
        return count > 0 && count <= MAX_ASSETS;
    }

    static boolean isValid(List<CharacterAssetMetadata> assets) {
        if (assets == null || !isValidCount(assets.size())) return false;

        Set<String> paths = new HashSet<>();
        for (CharacterAssetMetadata asset : assets) {
            if (asset == null || !validRelativePath(asset.path)
                    || asset.sizeBytes <= 0L || !paths.add(asset.path)) {
                return false;
            }
        }
        return true;
    }

    private static boolean validRelativePath(String path) {
        if (path == null || path.isEmpty() || path.startsWith("/")
                || path.indexOf('\\') >= 0 || path.indexOf(':') >= 0) return false;
        String[] parts = path.split("/", -1);
        for (String part : parts) {
            if (part.isEmpty() || ".".equals(part) || "..".equals(part)) return false;
        }
        return true;
    }
}
