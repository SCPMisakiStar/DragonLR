package com.tenkaichiduo.ttt;

import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

import java.io.File;

/**
 * Runs the downloaded TTTRecomp engine (libtttrecomp.so, kept in app-private storage, not in the APK).
 * SDLActivity dlopens the engine and calls ttt_sdl_main(EBOOT, game dir, recomp.txt, psp_nids.json).
 * Runs in its own process so its SDL state never mixes with the Budokai Tenkaichi 3 game process.
 */
public class TttGameActivity extends SDLActivity {
    private static final String ENGINE_DIR = "tttrecomp-engine/current";

    /** Everything the engine needs, or null (with the reason in {@code error[0]}) when something is missing. */
    public static String[] resolvePaths(Context context, String[] error) {
        File files = context.getFilesDir();
        File engine = new File(files, ENGINE_DIR + "/lib/libtttrecomp.so");
        File eboot = new File(files, "ttt/boot/decrypted/EBOOT.ELF");
        File recomp = new File(files, ENGINE_DIR + "/share/tttrecomp/recomp.txt");
        File nids = new File(files, ENGINE_DIR + "/share/tttrecomp/psp_nids.json");
        File gameDir = new File(files, "ttt/game");
        if (!TttEngineInstaller.isInstalled(context)) { error[0] = "El motor TTTRecomp no está instalado."; return null; }
        if (!eboot.isFile()) { error[0] = "Falta el EBOOT ELF descifrado (importación manual)."; return null; }
        if (!recomp.isFile() || !nids.isFile()) { error[0] = "El paquete del motor no incluye las tablas (recomp.txt / psp_nids.json). Actualiza el motor."; return null; }
        if (!gameDir.isDirectory() && !gameDir.mkdirs()) { error[0] = "No se pudo crear la carpeta de datos del juego."; return null; }
        return new String[] {engine.getAbsolutePath(), eboot.getAbsolutePath(), gameDir.getAbsolutePath(),
                recomp.getAbsolutePath(), nids.getAbsolutePath()};
    }

    static final String EXTRA_LOG = "ttt.log.path";

    public static boolean start(Context context, String[] error) {
        if (resolvePaths(context, error) == null) return false;
        java.io.File log = TttDiagnostics.beginRun(context);
        String logPath = log != null ? log.getAbsolutePath() : "";
        TttDiagnostics.recordToPath(logPath, "Launcher: iniciando TttGameActivity.");
        context.startActivity(new Intent(context, TttGameActivity.class).putExtra(EXTRA_LOG, logPath));
        return true;
    }

    private String logPath() {
        Intent intent = getIntent();
        String path = intent != null ? intent.getStringExtra(EXTRA_LOG) : null;
        return path != null ? path : "";
    }

    @Override protected String[] getLibraries() { return new String[] {"SDL3"}; }

    @Override protected String getMainSharedObject() {
        String[] error = new String[1];
        String[] paths = resolvePaths(this, error);
        return paths != null ? paths[0] : "libtttrecomp-missing.so";
    }

    @Override protected String getMainFunction() { return "ttt_sdl_main"; }

    @Override protected String[] getArguments() {
        String[] error = new String[1];
        String[] paths = resolvePaths(this, error);
        if (paths == null) return new String[0];
        String[] ui = TttSettings.engineArgs(this);
        return new String[] {paths[1], paths[2], paths[3], paths[4], logPath(), ui[0], ui[1], ui[2], ui[3], ui[4], ui[5]};
    }

    @Override public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override protected void onCreate(Bundle state) {
        TttDiagnostics.installCrashHandler(getIntent() != null ? getIntent().getStringExtra(EXTRA_LOG) : null);
        TttDiagnostics.recordToPath(getIntent() != null ? getIntent().getStringExtra(EXTRA_LOG) : null,
                "TttGameActivity.onCreate (proceso " + android.os.Process.myPid() + "); motor: " + getMainSharedObject());
        super.onCreate(state);
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        Window window = getWindow();
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON | WindowManager.LayoutParams.FLAG_FULLSCREEN);
        window.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams p = window.getAttributes();
            p.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            window.setAttributes(p);
        }
    }

    @Override protected void onPause() { TttDiagnostics.recordToPath(logPath(), "TttGameActivity.onPause"); super.onPause(); }
    @Override protected void onResume() { TttDiagnostics.recordToPath(logPath(), "TttGameActivity.onResume"); super.onResume(); }
    @Override protected void onDestroy() {
        TttDiagnostics.recordToPath(logPath(), "TttGameActivity.onDestroy (isFinishing=" + isFinishing() + ")");
        super.onDestroy();
    }
}
