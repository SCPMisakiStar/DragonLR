package com.dragonlr;

import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.view.View;

/**
 * Minimal Android entry point.
 *
 * The launcher intentionally starts as an empty screen. SDL and the game
 * runtime will be connected in later development stages.
 */
public final class MainActivity extends Activity {
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        View emptyScreen = new View(this);
        emptyScreen.setBackgroundColor(Color.BLACK);
        setContentView(emptyScreen);
    }
}
