package com.dragonlr.bt3;

import android.content.Context;

import java.io.File;

/** Resolves the app's established Android storage locations without changing their layout. */
final class AndroidStoragePaths {
    private final Context context;

    AndroidStoragePaths(Context context) {
        this.context = context.getApplicationContext();
    }

    File internalFilesDirectory() {
        return context.getFilesDir();
    }

    File externalFilesDirectory() {
        return context.getExternalFilesDir(null);
    }

    File internalGameDataDirectory() {
        return new File(internalFilesDirectory(), "gamedata");
    }

    File externalGameDataDirectory() {
        File external = externalFilesDirectory();
        return external == null ? null : new File(external, "gamedata");
    }

    File externalLibraryDirectory() {
        File external = externalFilesDirectory();
        return external == null ? null : new File(external, "library");
    }

    File externalModsDirectory() {
        File gameData = externalGameDataDirectory();
        return gameData == null ? null : new File(gameData, "mods");
    }

    File externalSongsDirectory() {
        File external = externalFilesDirectory();
        return external == null ? null : new File(external, "songs");
    }

    File externalStagesDirectory() {
        File external = externalFilesDirectory();
        return external == null ? null : new File(external, "stages");
    }

    /** Downloaded content (Extra modules, map packs): private to the app, out of reach of file managers. */
    File privateContentDirectory() {
        return new File(internalFilesDirectory(), "content");
    }

    File privateExtraModsDirectory() {
        return new File(new File(privateContentDirectory(), "mods"), "Extra");
    }

    File privateStagesDirectory() {
        return new File(privateContentDirectory(), "stages");
    }

    File legacyExternalStagesDirectory() {
        File gameData = externalGameDataDirectory();
        return gameData == null ? null : new File(gameData, "stages");
    }
}
