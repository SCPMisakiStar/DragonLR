package com.dragonlr.bt3;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;

import java.util.List;

/**
 * No screen of its own. Runs in the app's main process: waits until the game process (":game") has ended and then
 * starts GameActivity again with the same extras (the game, its log). Used when a setting that the engine reads
 * only at start was changed in the game's settings window and the player chose "Apply now".
 */
public class RelaunchActivity extends Activity {
    private static final long POLL_MS = 100;
    private static final long GIVE_UP_MS = 6000; // start anyway after this: a process that does not end is logged
    private final Handler handler = new Handler(Looper.getMainLooper());
    private long waited;
    private Bundle extras;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        Intent in = getIntent();
        extras = in != null ? in.getExtras() : null;
        handler.post(this::poll);
    }

    private boolean gameProcessAlive() {
        ActivityManager am = (ActivityManager) getSystemService(Context.ACTIVITY_SERVICE);
        List<ActivityManager.RunningAppProcessInfo> list = am != null ? am.getRunningAppProcesses() : null;
        if (list == null) return false;
        String name = getPackageName() + ":game";
        for (ActivityManager.RunningAppProcessInfo p : list) {
            if (name.equals(p.processName)) return true;
        }
        return false;
    }

    private void poll() {
        if (isFinishing()) return;
        if (gameProcessAlive() && waited < GIVE_UP_MS) {
            waited += POLL_MS;
            handler.postDelayed(this::poll, POLL_MS);
            return;
        }
        String path = extras != null ? extras.getString("dragonlr.diagnostic.path") : null;
        if (waited >= GIVE_UP_MS) {
            DiagnosticsManager.recordToPath(path, "El proceso del juego no terminó en " + GIVE_UP_MS + " ms; se inicia de todos modos.");
        } else {
            DiagnosticsManager.recordToPath(path, "Proceso del juego terminado tras " + waited + " ms; iniciando de nuevo.");
        }
        Intent game = new Intent(this, GameActivity.class);
        if (extras != null) game.putExtras(extras);
        startActivity(game);
        overridePendingTransition(0, 0);
        finish();
    }
}
