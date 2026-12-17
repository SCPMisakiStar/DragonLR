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
}
