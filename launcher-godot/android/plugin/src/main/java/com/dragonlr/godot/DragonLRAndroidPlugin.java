package com.dragonlr.godot;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.util.AtomicFile;
import org.json.JSONArray;
import org.json.JSONObject;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.GodotPlugin;
import org.godotengine.godot.plugin.UsedByGodot;
import androidx.annotation.NonNull;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.List;

/** Native bridge. The Godot host APK must package DragonLR's SDL activity and libraries. */
public final class DragonLRAndroidPlugin extends GodotPlugin {
    private static final String GAME_ACTIVITY = "com.dragonlr.bt3.GameActivity";
    private static final String EXTRA_INSTALL_FOLDER = "dragonlr.iso.install";
    private static final String EXTRA_DIAGNOSTIC_PATH = "dragonlr.diagnostic.path";

    public DragonLRAndroidPlugin(Godot godot) { super(godot); }

    @NonNull @Override public String getPluginName() { return "DragonLRAndroid"; }

    @NonNull @Override public List<String> getPluginMethods() {
        return Arrays.asList("isReady", "writeControllerTheme", "getLibraryEntries", "getSelectedFolder", "isInstallReady", "launchGame");
    }

    @UsedByGodot public boolean isReady() {
        Activity activity = getActivity();
        if (activity == null) return false;
        try {
            activity.getPackageManager().getActivityInfo(
                new android.content.ComponentName(activity, GAME_ACTIVITY), 0);
            return true;
        } catch (Exception ignored) { return false; }
    }

    /** Stores visual data only; SDL button and axis assignments remain native and fixed. */
    @UsedByGodot public boolean writeControllerTheme(String jsonText) {
        Activity activity = getActivity();
        if (activity == null || jsonText == null || jsonText.length() > 256 * 1024) return false;
        try {
            JSONObject root = new JSONObject(jsonText);
            if (!"dragonlr-controller-theme".equals(root.optString("format"))) return false;
            if (root.optInt("version", -1) != 2) return false;
            JSONObject theme = root.optJSONObject("theme");
            JSONArray layout = root.optJSONArray("layout");
            if (theme == null || layout == null) return false;
            AtomicFile target = new AtomicFile(new File(activity.getFilesDir(), "controller_theme.json"));
            FileOutputStream output = null;
            try {
                output = target.startWrite();
                output.write(root.toString().getBytes(StandardCharsets.UTF_8));
                output.flush();
                target.finishWrite(output);
                return true;
            } catch (Exception error) {
                if (output != null) target.failWrite(output);
                return false;
            }
        } catch (Exception ignored) { return false; }
    }

    @UsedByGodot public String getLibraryEntries() {
        Activity activity = getActivity();
        if (activity == null) return "[]";
        return activity.getSharedPreferences("dragonlr_iso_library", Context.MODE_PRIVATE)
            .getString("entries", "[]");
    }

    @UsedByGodot public String getSelectedFolder() {
        Activity activity = getActivity();
        if (activity == null) return "";
        return activity.getSharedPreferences("dragonlr_iso_library", Context.MODE_PRIVATE)
            .getString("selected_folder", "");
    }

    @UsedByGodot public boolean isInstallReady(String folder) {
        Activity activity = getActivity();
        if (activity == null || folder == null || folder.isEmpty()
            || folder.contains("/") || folder.contains("\\") || folder.equals(".") || folder.equals("..")) return false;
        File privateMarker = new File(new File(new File(activity.getFilesDir(), "gamedata"), folder), ".installed");
        if (privateMarker.isFile()) return true;
        File external = activity.getExternalFilesDir(null);
        return external != null && new File(new File(new File(external, "gamedata"), folder), ".installed").isFile();
    }

    @UsedByGodot public boolean launchGame(String folder) {
        Activity activity = getActivity();
        if (activity == null || !isInstallReady(folder)) return false;
        try {
            Class<?> gameClass = Class.forName(GAME_ACTIVITY);
            Intent game = new Intent(activity, gameClass);
            game.putExtra(EXTRA_INSTALL_FOLDER, folder);
            game.putExtra(EXTRA_DIAGNOSTIC_PATH,
                new File(activity.getFilesDir(), "dragonlr-diagnostics.log").getAbsolutePath());
            activity.startActivity(game);
            return true;
        } catch (Exception ignored) { return false; }
    }
}
