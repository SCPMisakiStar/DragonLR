package com.dragonlr.bt3;

import android.content.SharedPreferences;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** Persistence and structural comparison for user-accepted character package baselines. */
final class CharacterIntegrityStore {
    private CharacterIntegrityStore() { }

    static JSONObject loadBaseline(SharedPreferences preferences, String key) {
        String saved = preferences.getString(key, null);
        if (saved == null) return null;
        try {
            return new JSONObject(saved);
        } catch (JSONException ignored) {
            return null;
        }
    }

    static void saveBaseline(SharedPreferences preferences, String key, String snapshot) {
        preferences.edit().putString(key, snapshot).apply();
    }

    /**
     * Returns the number of differing assets, or -1 when the saved baseline
     * does not describe the same package version and ordered asset structure.
     */
    static int compareBaseline(JSONObject previous, String snapshot,
                               String packageId, String version) {
        JSONArray oldEntries = previous.optJSONArray("assets");
        JSONArray newEntries = null;
        try {
            newEntries = new JSONObject(snapshot).optJSONArray("assets");
        } catch (JSONException ignored) {
            // Treat an unreadable snapshot as a structural mismatch.
        }
        if (previous.optInt("schema", -1) != 1
                || !packageId.equals(previous.optString("package_id", ""))
                || !version.equals(previous.optString("package_version", ""))
                || oldEntries == null || newEntries == null
                || oldEntries.length() != newEntries.length()) {
            return -1;
        }

        int changed = 0;
        for (int index = 0; index < newEntries.length(); index++) {
            JSONObject now = newEntries.optJSONObject(index);
            JSONObject before = oldEntries.optJSONObject(index);
            if (now == null || before == null
                    || !now.optString("path", "").equals(before.optString("path", ""))
                    || now.optLong("size_bytes", -1L) != before.optLong("size_bytes", -2L)
                    || !now.optString("sha256", "").equals(before.optString("sha256", "!"))) {
                changed++;
            }
        }
        return changed;
    }
}
