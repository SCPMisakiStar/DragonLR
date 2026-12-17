package com.dragonlr.bt3;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * Provides queries and entry-level operations for the launcher's ISO library.
 * Persistence and preference compatibility remain owned by GameLibraryStore.
 */
final class GameLibraryCatalog {
    private final GameLibraryStore store;

    GameLibraryCatalog(GameLibraryStore store) {
        this.store = store;
    }

    JSONArray readEntries() {
        return store.readEntries();
    }

    JSONObject selectedEntry() {
        String selectedFolder = store.selectedFolder();
        JSONArray entries = store.readEntries();
        for (int i = 0; i < entries.length(); i++) {
            JSONObject entry = entries.optJSONObject(i);
            if (entry != null && selectedFolder.equals(entry.optString("folder", ""))) {
                return entry;
            }
        }
        return null;
    }

    void addInstalledEntry(String name, String folder) throws JSONException {
        JSONArray entries = store.readEntries();
        JSONObject entry = new JSONObject();
        entry.put("name", name);
        entry.put("folder", folder);
        entries.put(entry);
        store.saveEntriesAndSelect(entries, folder);
    }

    JSONArray withoutFolder(String folder) {
        JSONArray entries = store.readEntries();
        JSONArray remaining = new JSONArray();
        for (int i = 0; i < entries.length(); i++) {
            JSONObject entry = entries.optJSONObject(i);
            if (entry != null && !folder.equals(entry.optString("folder", ""))) {
                remaining.put(entry);
            }
        }
        return remaining;
    }
}
