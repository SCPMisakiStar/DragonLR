package com.dragonlr.bt3;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** Builds the existing schema-1 local integrity snapshot from validated asset hashes. */
final class CharacterIntegritySnapshot {
    static final class Result {
        final String json;
        final String error;

        Result(String json, String error) {
            this.json = json;
            this.error = error;
        }
    }

    private CharacterIntegritySnapshot() { }

    static Result create(String packageId, String version, JSONArray packageAssets,
                         String[] assetHashes) {
        JSONObject current = new JSONObject();
        JSONArray entries = new JSONArray();
        String failure = null;
        try {
            current.put("schema", 1);
            current.put("package_id", packageId);
            current.put("package_version", version);
            current.put("assets", entries);
            for (int index = 0; index < packageAssets.length(); index++) {
                JSONObject asset = packageAssets.optJSONObject(index);
                if (asset == null) {
                    failure = "Metadatos incompletos; no se creó ninguna referencia.";
                    break;
                }
                String digest = assetHashes != null && index < assetHashes.length
                        ? assetHashes[index] : null;
                if (digest == null) {
                    failure = "Un recurso falta, cambió de tamaño o no pudo leerse.";
                    break;
                }
                JSONObject entry = new JSONObject();
                entry.put("path", asset.optString("path", ""));
                entry.put("size_bytes", asset.optLong("size_bytes", -1L));
                entry.put("sha256", digest);
                entries.put(entry);
            }
        } catch (JSONException error) {
            failure = "No se pudo preparar la referencia local.";
        }
        return new Result(current.toString(), failure);
    }
}
