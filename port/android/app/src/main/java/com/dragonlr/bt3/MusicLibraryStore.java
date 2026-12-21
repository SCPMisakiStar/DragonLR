package com.dragonlr.bt3;

import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.sqlite.SQLiteDatabase;
import android.database.sqlite.SQLiteOpenHelper;
import android.net.Uri;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Persistent metadata library for music selected from online providers.
 *
 * The database lives in the app's private databases directory, shared by
 * LauncherActivity and GameActivity (which runs in the :game process).
 * Audio payloads and expiring playback URLs are deliberately not stored here.
 */
final class MusicLibraryStore implements AutoCloseable {
    static final int RIGHTS_PENDING = 0;
    static final int RIGHTS_VERIFIED = 1;
    static final int RIGHTS_BLOCKED = 2;

    private static final String DATABASE_NAME = "dragonlr_music_library.db";
    private static final int DATABASE_VERSION = 1;

    private final DatabaseHelper helper;

    MusicLibraryStore(Context context) {
        helper = new DatabaseHelper(context.getApplicationContext());
    }

    /** Opens the shared database without loading the full library into memory. */
    synchronized void open() {
        helper.getReadableDatabase();
    }

    /**
     * Adds a provider track or refreshes its descriptive metadata.
     * Existing enabled state, first-added timestamp and rights decision survive refreshes.
     */
    synchronized String addOrUpdate(TrackMetadata metadata) {
        if (metadata == null) throw new IllegalArgumentException("La canción no puede ser nula.");

        String provider = normalizeProvider(metadata.provider);
        String providerTrackId = required(metadata.providerTrackId, 256, "ID del proveedor");
        String title = required(metadata.title, 512, "Título");
        String artist = optional(metadata.artist, 512);
        String album = optional(metadata.album, 512);
        String artworkUri = optionalHttpsUri(metadata.artworkUri, 2048, "portada");
        String licenseUri = optionalHttpsUri(metadata.licenseUri, 2048, "licencia");
        String attribution = optional(metadata.attribution, 2048);
        long durationMs = Math.max(0L, metadata.durationMs);
        long now = System.currentTimeMillis();
        String id = provider + ":" + providerTrackId;

        SQLiteDatabase db = helper.getWritableDatabase();
        db.beginTransaction();
        try {
            boolean exists;
            try (Cursor cursor = db.query(TABLE, new String[] {COL_ID},
                    COL_PROVIDER + "=? AND " + COL_PROVIDER_TRACK_ID + "=?",
                    new String[] {provider, providerTrackId}, null, null, null)) {
                exists = cursor.moveToFirst();
            }

            ContentValues values = new ContentValues();
            values.put(COL_ID, id);
            values.put(COL_PROVIDER, provider);
            values.put(COL_PROVIDER_TRACK_ID, providerTrackId);
            values.put(COL_TITLE, title);
            values.put(COL_ARTIST, artist);
            values.put(COL_ALBUM, album);
            values.put(COL_ARTWORK_URI, artworkUri);
            values.put(COL_DURATION_MS, durationMs);
            values.put(COL_LICENSE_URI, licenseUri);
            values.put(COL_ATTRIBUTION, attribution);
            values.put(COL_UPDATED_AT, now);

            if (exists) {
                /* Update metadata in place: never REPLACE the row and reset its identity/state. */
                db.update(TABLE, values, COL_PROVIDER + "=? AND " + COL_PROVIDER_TRACK_ID + "=?",
                        new String[] {provider, providerTrackId});
            } else {
                values.put(COL_ADDED_AT, now);
                values.put(COL_ENABLED, 1);
                values.put(COL_RIGHTS, RIGHTS_PENDING);
                db.insertOrThrow(TABLE, null, values);
            }
            db.setTransactionSuccessful();
        } finally {
            db.endTransaction();
        }
        return id;
    }

    synchronized Track get(String id) {
        if (id == null || id.length() == 0) return null;
        try (Cursor cursor = helper.getReadableDatabase().query(TABLE, PROJECTION,
                COL_ID + "=?", new String[] {id}, null, null, null, "1")) {
            return cursor.moveToFirst() ? readTrack(cursor) : null;
        }
    }

    synchronized List<Track> list(boolean enabledOnly) {
        List<Track> tracks = new ArrayList<>();
        String selection = enabledOnly ? COL_ENABLED + "=1" : null;
        try (Cursor cursor = helper.getReadableDatabase().query(TABLE, PROJECTION,
                selection, null, null, null, COL_ADDED_AT + " DESC, " + COL_TITLE + " COLLATE NOCASE ASC")) {
            while (cursor.moveToNext()) tracks.add(readTrack(cursor));
        }
        return tracks;
    }

    /** Tracks eligible for the future in-game catalog must have verified playback rights. */
    synchronized List<Track> listPlayable() {
        List<Track> tracks = new ArrayList<>();
        String selection = COL_ENABLED + "=1 AND " + COL_RIGHTS + "=" + RIGHTS_VERIFIED;
        try (Cursor cursor = helper.getReadableDatabase().query(TABLE, PROJECTION,
                selection, null, null, null, COL_ADDED_AT + " DESC, " + COL_TITLE + " COLLATE NOCASE ASC")) {
            while (cursor.moveToNext()) tracks.add(readTrack(cursor));
        }
        return tracks;
    }

    synchronized boolean setEnabled(String id, boolean enabled) {
        if (id == null || id.length() == 0) return false;
        ContentValues values = new ContentValues();
        values.put(COL_ENABLED, enabled ? 1 : 0);
        values.put(COL_UPDATED_AT, System.currentTimeMillis());
        return helper.getWritableDatabase().update(TABLE, values, COL_ID + "=?",
                new String[] {id}) == 1;
    }

    /**
     * Rights status is deliberately separate from provider availability.
     * A successful search or stream resolution must never mark a track licensed.
     */
    synchronized boolean setRightsStatus(String id, int status) {
        if (id == null || id.length() == 0) return false;
        if (status != RIGHTS_PENDING && status != RIGHTS_VERIFIED && status != RIGHTS_BLOCKED) {
            throw new IllegalArgumentException("Estado de derechos no válido.");
        }
        ContentValues values = new ContentValues();
        values.put(COL_RIGHTS, status);
        values.put(COL_UPDATED_AT, System.currentTimeMillis());
        return helper.getWritableDatabase().update(TABLE, values, COL_ID + "=?",
                new String[] {id}) == 1;
    }

    synchronized boolean remove(String id) {
        if (id == null || id.length() == 0) return false;
        return helper.getWritableDatabase().delete(TABLE, COL_ID + "=?",
                new String[] {id}) == 1;
    }

    @Override
    public synchronized void close() {
        helper.close();
    }

    private static Track readTrack(Cursor cursor) {
        return new Track(
                cursor.getString(0), cursor.getString(1), cursor.getString(2),
                cursor.getString(3), cursor.getString(4), cursor.getString(5),
                cursor.getString(6), cursor.getLong(7), cursor.getString(8),
                cursor.getString(9), cursor.getLong(10), cursor.getLong(11),
                cursor.getInt(12) != 0, cursor.getInt(13));
    }

    private static String normalizeProvider(String value) {
        String provider = required(value, 40, "Proveedor").toLowerCase(Locale.ROOT);
        if (!provider.matches("[a-z0-9._-]+")) {
            throw new IllegalArgumentException("Identificador de proveedor no válido.");
        }
        return provider;
    }

    private static String required(String value, int max, String label) {
        String result = value == null ? "" : value.trim();
        if (result.length() == 0 || result.length() > max) {
            throw new IllegalArgumentException(label + " no válido.");
        }
        return result;
    }

    private static String optional(String value, int max) {
        if (value == null) return null;
        String result = value.trim();
        if (result.length() == 0) return null;
        if (result.length() > max) throw new IllegalArgumentException("Metadato demasiado largo.");
        return result;
    }

    private static String optionalHttpsUri(String value, int max, String label) {
        String result = optional(value, max);
        if (result == null) return null;
        Uri uri = Uri.parse(result);
        if (!"https".equalsIgnoreCase(uri.getScheme()) || uri.getHost() == null) {
            throw new IllegalArgumentException("La dirección de " + label + " debe usar HTTPS.");
        }
        return result;
    }

    static final class TrackMetadata {
        final String provider;
        final String providerTrackId;
        final String title;
        final String artist;
        final String album;
        final String artworkUri;
        final long durationMs;
        final String licenseUri;
        final String attribution;

        TrackMetadata(String provider, String providerTrackId, String title, String artist,
                      String album, String artworkUri, long durationMs,
                      String licenseUri, String attribution) {
            this.provider = provider;
            this.providerTrackId = providerTrackId;
            this.title = title;
            this.artist = artist;
            this.album = album;
            this.artworkUri = artworkUri;
            this.durationMs = durationMs;
            this.licenseUri = licenseUri;
            this.attribution = attribution;
        }
    }

    static final class Track {
        final String id;
        final String provider;
        final String providerTrackId;
        final String title;
        final String artist;
        final String album;
        final String artworkUri;
        final long durationMs;
        final String licenseUri;
        final String attribution;
        final long addedAt;
        final long updatedAt;
        final boolean enabled;
        final int rightsStatus;

        Track(String id, String provider, String providerTrackId, String title, String artist,
              String album, String artworkUri, long durationMs, String licenseUri,
              String attribution, long addedAt, long updatedAt, boolean enabled, int rightsStatus) {
            this.id = id;
            this.provider = provider;
            this.providerTrackId = providerTrackId;
            this.title = title;
            this.artist = artist;
            this.album = album;
            this.artworkUri = artworkUri;
            this.durationMs = durationMs;
            this.licenseUri = licenseUri;
            this.attribution = attribution;
            this.addedAt = addedAt;
            this.updatedAt = updatedAt;
            this.enabled = enabled;
            this.rightsStatus = rightsStatus;
        }
    }

    private static final String TABLE = "music_tracks";
    private static final String COL_ID = "track_id";
    private static final String COL_PROVIDER = "provider";
    private static final String COL_PROVIDER_TRACK_ID = "provider_track_id";
    private static final String COL_TITLE = "title";
    private static final String COL_ARTIST = "artist";
    private static final String COL_ALBUM = "album";
    private static final String COL_ARTWORK_URI = "artwork_uri";
    private static final String COL_DURATION_MS = "duration_ms";
    private static final String COL_LICENSE_URI = "license_uri";
    private static final String COL_ATTRIBUTION = "attribution";
    private static final String COL_ADDED_AT = "added_at";
    private static final String COL_UPDATED_AT = "updated_at";
    private static final String COL_ENABLED = "enabled";
    private static final String COL_RIGHTS = "rights_status";

    private static final String[] PROJECTION = {
            COL_ID, COL_PROVIDER, COL_PROVIDER_TRACK_ID, COL_TITLE, COL_ARTIST,
            COL_ALBUM, COL_ARTWORK_URI, COL_DURATION_MS, COL_LICENSE_URI,
            COL_ATTRIBUTION, COL_ADDED_AT, COL_UPDATED_AT, COL_ENABLED, COL_RIGHTS
    };

    private static final class DatabaseHelper extends SQLiteOpenHelper {
        DatabaseHelper(Context context) {
            super(context, DATABASE_NAME, null, DATABASE_VERSION);
            setWriteAheadLoggingEnabled(true);
        }

        @Override
        public void onConfigure(SQLiteDatabase db) {
            super.onConfigure(db);
            db.setForeignKeyConstraintsEnabled(true);
        }

        @Override
        public void onCreate(SQLiteDatabase db) {
            db.execSQL("CREATE TABLE " + TABLE + " ("
                    + COL_ID + " TEXT PRIMARY KEY NOT NULL,"
                    + COL_PROVIDER + " TEXT NOT NULL,"
                    + COL_PROVIDER_TRACK_ID + " TEXT NOT NULL,"
                    + COL_TITLE + " TEXT NOT NULL,"
                    + COL_ARTIST + " TEXT,"
                    + COL_ALBUM + " TEXT,"
                    + COL_ARTWORK_URI + " TEXT,"
                    + COL_DURATION_MS + " INTEGER NOT NULL DEFAULT 0,"
                    + COL_LICENSE_URI + " TEXT,"
                    + COL_ATTRIBUTION + " TEXT,"
                    + COL_ADDED_AT + " INTEGER NOT NULL,"
                    + COL_UPDATED_AT + " INTEGER NOT NULL,"
                    + COL_ENABLED + " INTEGER NOT NULL DEFAULT 1,"
                    + COL_RIGHTS + " INTEGER NOT NULL DEFAULT " + RIGHTS_PENDING + ","
                    + "UNIQUE(" + COL_PROVIDER + ", " + COL_PROVIDER_TRACK_ID + ")"
                    + ")");
            db.execSQL("CREATE INDEX music_tracks_enabled_added "
                    + "ON " + TABLE + "(" + COL_ENABLED + ", " + COL_ADDED_AT + ")");
        }

        @Override
        public void onUpgrade(SQLiteDatabase db, int oldVersion, int newVersion) {
            if (oldVersion < 1) onCreate(db);
        }
    }
}
