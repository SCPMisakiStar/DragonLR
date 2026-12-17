package com.dragonlr.bt3;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** Validates the native character-catalog envelope before the Android UI consumes it. */
final class CharacterCatalogValidator {
    private static final int SCHEMA = 1;
    private static final int MAX_PACKAGES = 32;
    private static final int MAX_ASSETS = 128;
    private static final long CUSTOM_ID_MASK = 0x80000000L;

    static final class PackageEntry {
        final String name;
        final String packageId;
        final String version;
        final String directory;
        final long runtimeId;
        final int baseCharacterId;
        final int assetCount;
        final JSONArray assets;

        PackageEntry(String name, String packageId, String version, String directory,
                     long runtimeId, int baseCharacterId, JSONArray assets) {
            this.name = name;
            this.packageId = packageId;
            this.version = version;
            this.directory = directory;
            this.runtimeId = runtimeId;
            this.baseCharacterId = baseCharacterId;
            this.assets = assets;
            this.assetCount = assets.length();
        }
    }

    private CharacterCatalogValidator() { }

    static List<PackageEntry> parse(String json) throws JSONException {
        JSONObject root = new JSONObject(json);
        if (root.optInt("schema", -1) != SCHEMA) {
            throw new JSONException("Unsupported catalog schema");
        }
        JSONArray source = root.optJSONArray("packages");
        if (source == null || source.length() > MAX_PACKAGES) {
            throw new JSONException("Invalid package list");
        }

        List<PackageEntry> result = new ArrayList<>(source.length());
        Set<String> packageIds = new HashSet<>();
        Set<Long> runtimeIds = new HashSet<>();
        for (int index = 0; index < source.length(); index++) {
            JSONObject item = source.optJSONObject(index);
            if (item == null) continue;
            PackageEntry entry = parsePackage(item);
            if (entry == null || !packageIds.add(entry.packageId)
                    || !runtimeIds.add(entry.runtimeId)) continue;
            result.add(entry);
        }
        return result;
    }

    private static PackageEntry parsePackage(JSONObject item) {
        String name = item.optString("name", "");
        String id = item.optString("id", "");
        String version = item.optString("version", "");
        String directory = item.optString("directory", "");
        long runtimeId = item.optLong("runtime_id", 0L);
        int baseId = item.optInt("base_character_id", -1);
        int declaredCount = item.optInt("assets_count", -1);
        JSONArray assets = item.optJSONArray("assets");

        if (name.trim().isEmpty() || version.trim().isEmpty() || directory.trim().isEmpty()
                || !validPackageId(id) || runtimeId < 0L
                || (runtimeId & CUSTOM_ID_MASK) == 0L
                || baseId < 0 || baseId > 0xA0
                || assets == null || assets.length() == 0 || assets.length() > MAX_ASSETS
                || declaredCount != assets.length()) return null;

        Set<String> paths = new HashSet<>();
        for (int index = 0; index < assets.length(); index++) {
            JSONObject asset = assets.optJSONObject(index);
            if (asset == null) return null;
            String path = asset.optString("path", "");
            long size = asset.optLong("size_bytes", -1L);
            if (!validRelativePath(path) || size <= 0L || !paths.add(path)) return null;
        }
        return new PackageEntry(name, id, version, directory, runtimeId, baseId, assets);
    }

    private static boolean validPackageId(String id) {
        if (id.length() < 2 || id.length() > 64
                || !isLowerAlphaNumeric(id.charAt(0))) return false;
        for (int index = 0; index < id.length(); index++) {
            char c = id.charAt(index);
            if (!isLowerAlphaNumeric(c) && c != '.' && c != '_' && c != '-') return false;
        }
        return true;
    }

    private static boolean isLowerAlphaNumeric(char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    }

    private static boolean validRelativePath(String path) {
        if (path.isEmpty() || path.startsWith("/") || path.indexOf('\\') >= 0
                || path.indexOf(':') >= 0) return false;
        String[] parts = path.split("/", -1);
        for (String part : parts) {
            if (part.isEmpty() || ".".equals(part) || "..".equals(part)) return false;
        }
        return true;
    }
}
