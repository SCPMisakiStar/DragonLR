package com.dragonlr;

import org.libsdl.app.SDLActivity;

/**
 * SDL3 host activity for the native Budokai 3 HD runtime.
 * MainActivity copies the selected ISO into SDL's private pref directory
 * and passes its absolute path through the launch intent.
 */
public final class GameActivity extends SDLActivity {
    // SDLActivity loads SDL3 and the native libmain.so produced by CMake.
}
