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

    /** File names of the ISO copies that legacy entries still point at. */
    java.util.Set<String> referencedIsoNames() {
        java.util.Set<String> names = new java.util.HashSet<>();
        JSONArray entries = store.readEntries();
        for (int i = 0; i < entries.length(); i++) {
            JSONObject entry = entries.optJSONObject(i);
            String path = entry == null ? "" : entry.optString("path", "");
            if (!path.isEmpty()) names.add(new java.io.File(path).getName());
        }
        return names;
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
        JSONObject entry = new JSONObject();
        entry.put("name", name);
        entry.put("folder", folder);
        synchronized (GameLibraryStore.LOCK) {
            JSONArray entries = store.readEntries();
            entries.put(entry);
            if (!store.saveEntriesAndSelect(entries, folder)) {
                throw new IllegalStateException("No se pudo guardar la biblioteca.");
            }
        }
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
