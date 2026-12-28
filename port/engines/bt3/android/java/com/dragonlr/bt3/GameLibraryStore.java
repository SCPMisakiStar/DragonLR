package com.dragonlr.bt3;

import android.content.Context;
import android.content.SharedPreferences;

import org.json.JSONArray;

/**
 * Owns the launcher's persistent ISO-library preferences.
 *
 * The stored JSON schema and preference keys are intentionally kept compatible
 * with existing installations.
 */
final class GameLibraryStore {
    private static final String PREFERENCES = "dragonlr_iso_library";
    private static final String ENTRIES_KEY = "entries";
    private static final String SELECTED_FOLDER_KEY = "selected_folder";

    /** Held across every read-modify-write of the entries, which more than one thread performs. */
    static final Object LOCK = new Object();

    private final SharedPreferences preferences;

    GameLibraryStore(Context context) {
        preferences = context.getSharedPreferences(PREFERENCES, Context.MODE_PRIVATE);
    }

    JSONArray readEntries() {
        try {
            return new JSONArray(preferences.getString(ENTRIES_KEY, "[]"));
        } catch (Exception ignored) {
            return new JSONArray();
        }
    }

    String selectedFolder() {
        String folder = preferences.getString(SELECTED_FOLDER_KEY, "");
        return folder == null ? "" : folder;
    }

    void saveEntries(JSONArray entries) {
        preferences.edit().putString(ENTRIES_KEY, entries.toString()).apply();
    }

    void selectFolder(String folder) {
        preferences.edit().putString(SELECTED_FOLDER_KEY, folder).apply();
    }

    /** Writes synchronously; call from a worker thread. */
    boolean saveEntriesAndSelect(JSONArray entries, String folder) {
        return preferences.edit()
                .putString(ENTRIES_KEY, entries.toString())
                .putString(SELECTED_FOLDER_KEY, folder)
                .commit();
    }

    boolean removeFolder(JSONArray remainingEntries, String removedFolder) {
        SharedPreferences.Editor editor = preferences.edit()
                .putString(ENTRIES_KEY, remainingEntries.toString());
        if (removedFolder != null && removedFolder.equals(selectedFolder())) {
            editor.remove(SELECTED_FOLDER_KEY);
        }
        return editor.commit();
    }
}
