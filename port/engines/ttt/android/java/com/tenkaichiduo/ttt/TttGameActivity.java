package com.tenkaichiduo.ttt;

import android.content.Context;
import android.app.AlertDialog;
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
 * Runs the TTTRecomp engine that ships inside the APK (libtttrecomp.so in the native library folder).
 * SDLActivity dlopens the engine and calls ttt_sdl_main(EBOOT, game dir, recomp.txt, psp_nids.json).
 * Runs in its own process so its SDL state never mixes with the Budokai Tenkaichi 3 game process.
 */
public class TttGameActivity extends SDLActivity {
    /** Everything the engine needs, or null (with the reason in {@code error[0]}) when something is missing. */
    public static String[] resolvePaths(Context context, String[] error) {
        File files = context.getFilesDir();
        File engine = TttEngine.library(context);
        File eboot = new File(files, "ttt/boot/decrypted/EBOOT.ELF");
        File gameDir = new File(files, "ttt/game");
        if (!TttEngine.isAvailable(context)) { error[0] = "Esta versión de la app no incluye el motor de Tag Team (libtttrecomp.so)."; return null; }
        if (!eboot.isFile()) { error[0] = "Falta el EBOOT ELF descifrado (importación manual)."; return null; }
        File[] tables = TttEngine.tables(context);
        if (tables == null) { error[0] = "La app no incluye las tablas del motor (recomp.txt / psp_nids.json)."; return null; }
        File recomp = tables[0];
        File nids = tables[1];
        if (!gameDir.isDirectory() && !gameDir.mkdirs()) { error[0] = "No se pudo crear la carpeta de datos del juego."; return null; }
        return new String[] {engine.getAbsolutePath(), eboot.getAbsolutePath(), gameDir.getAbsolutePath(),
                recomp.getAbsolutePath(), nids.getAbsolutePath()};
    }

    static final String EXTRA_LOG = "ttt.log.path";

    public static boolean start(Context context, String[] error) {
        TttEngine.removeLegacyDownload(context);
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
        return new String[] {paths[1], paths[2], paths[3], paths[4], logPath(), ui[0], ui[1], ui[2], ui[3], ui[4], ui[5], ui[6], ui[7]};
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

    private AlertDialog pauseDialog;
    private Object backCallback;   // OnBackInvokedCallback (API 33+)

    /** Back opens a small menu instead of closing the game: continue, or leave to the launcher without closing the whole app. */
    @Override public void onBackPressed() {
        TttDiagnostics.recordToPath(logPath(), "Botón Atrás pulsado en el juego.");
        showPauseMenu();
    }

    private void showPauseMenu() {
        if (isFinishing() || (pauseDialog != null && pauseDialog.isShowing())) return;
        pauseDialog = new AlertDialog.Builder(this)
                .setTitle("Tenkaichi Tag Team")
                .setMessage("El juego sigue funcionando mientras este menú está abierto.")
                .setPositiveButton("Continuar", null)
                .setNegativeButton("Salir al launcher", (d, w) -> exitToLauncher())
                .create();
        pauseDialog.setOnDismissListener(d -> {
            View decor = getWindow().getDecorView();
            decor.setSystemUiVisibility(decor.getSystemUiVisibility() | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                    | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION);
        });
        pauseDialog.show();
    }

    /**
     * Leaves the game and returns to the launcher. The engine runs in its own process (:ttt), so ending that process
     * does not touch the launcher. SDL is asked to quit first; if the engine has not stopped after a short wait
     * (the game thread can be busy inside the emulated code) the process is ended.
     */
    private void exitToLauncher() {
        TttDiagnostics.recordToPath(logPath(), "Salir al launcher elegido en el menú de pausa.");
        final String log = logPath();
        new Thread(() -> {
            try { Thread.sleep(2500); } catch (InterruptedException ignored) { }
            TttDiagnostics.recordToPath(log, "El motor no terminó solo: se cierra el proceso de Tag Team.");
            android.os.Process.killProcess(android.os.Process.myPid());
        }, "TTT-Exit-Watchdog").start();
        finish();
    }

    @Override protected void onStart() {
        super.onStart();
        if (Build.VERSION.SDK_INT >= 33 && backCallback == null) {
            android.window.OnBackInvokedCallback cb = this::onBackPressed;
            backCallback = cb;
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(android.window.OnBackInvokedDispatcher.PRIORITY_OVERLAY, cb);
        }
    }

    @Override protected void onPause() { TttDiagnostics.recordToPath(logPath(), "TttGameActivity.onPause"); super.onPause(); }
    @Override protected void onResume() { TttDiagnostics.recordToPath(logPath(), "TttGameActivity.onResume"); super.onResume(); }
    @Override protected void onDestroy() {
        TttDiagnostics.recordToPath(logPath(), "TttGameActivity.onDestroy (isFinishing=" + isFinishing() + ")");
        if (Build.VERSION.SDK_INT >= 33 && backCallback != null) {
            getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback((android.window.OnBackInvokedCallback) backCallback);
            backCallback = null;
        }
        if (pauseDialog != null && pauseDialog.isShowing()) pauseDialog.dismiss();
        super.onDestroy();
    }
}
