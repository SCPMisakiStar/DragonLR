package com.tenkaichiduo.ttt;

import android.content.Context;
import android.content.SharedPreferences;

/** Settings of Tenkaichi Tag Team (screen mode and on-screen controls); the engine receives them as arguments. */
public final class TttSettings {
    private static final String PREFS = "ttt_settings";
    private static final String KEY_STRETCH = "screen_stretch";
    private static final String KEY_TOUCH = "touch_enabled";
    private static final String KEY_ALPHA = "touch_alpha";
    private static final String KEY_SIZE = "touch_size";
    private static final String KEY_MUSIC = "music_volume";
    private static final String KEY_JIT = "jit_enabled";
    private static final String KEY_VULKAN = "gfx_vulkan";
    private static final String KEY_LANG = "game_language";
    private static final String KEY_FILTER = "image_filter";
    static final String[] LANGUAGES = {"", "es", "en"};
    static final String[] FILTERS = {"auto", "linear", "nearest"};
    static final int[] ALPHAS = {25, 40, 55, 70, 85, 100};
    static final int[] SIZES = {80, 90, 100, 115, 130};
    static final int[] MUSIC = {0, 25, 50, 75, 100};

    private TttSettings() { }

    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences(PREFS, Context.MODE_PRIVATE); }

    public static boolean stretch(Context c) { return prefs(c).getBoolean(KEY_STRETCH, true); }
    public static boolean touch(Context c) { return prefs(c).getBoolean(KEY_TOUCH, true); }
    public static int alpha(Context c) { return prefs(c).getInt(KEY_ALPHA, 55); }
    public static int size(Context c) { return prefs(c).getInt(KEY_SIZE, 100); }
    public static boolean jit(Context c) { return prefs(c).getBoolean(KEY_JIT, false); }
    public static boolean vulkan(Context c) { return prefs(c).getBoolean(KEY_VULKAN, false); }
    public static int music(Context c) { return prefs(c).getInt(KEY_MUSIC, 100); }

    public static void toggleStretch(Context c) { prefs(c).edit().putBoolean(KEY_STRETCH, !stretch(c)).apply(); }
    public static void toggleTouch(Context c) { prefs(c).edit().putBoolean(KEY_TOUCH, !touch(c)).apply(); }
    public static void cycleAlpha(Context c) { prefs(c).edit().putInt(KEY_ALPHA, next(ALPHAS, alpha(c))).apply(); }
    public static void cycleSize(Context c) { prefs(c).edit().putInt(KEY_SIZE, next(SIZES, size(c))).apply(); }

    /** "" = the game's own saved language (English by default), "es" Spanish, "en" English. */
    public static String language(Context c) { return prefs(c).getString(KEY_LANG, ""); }
    /** "auto" = crisp only for whole-number scales, "linear" = smooth, "nearest" = sharp pixels. */
    public static String filter(Context c) { return prefs(c).getString(KEY_FILTER, "auto"); }
    public static void cycleLanguage(Context c) { prefs(c).edit().putString(KEY_LANG, nextString(LANGUAGES, language(c))).apply(); }
    public static void cycleFilter(Context c) { prefs(c).edit().putString(KEY_FILTER, nextString(FILTERS, filter(c))).apply(); }

    public static void toggleVulkan(Context c) { prefs(c).edit().putBoolean(KEY_VULKAN, !vulkan(c)).apply(); }
    public static void toggleJit(Context c) { prefs(c).edit().putBoolean(KEY_JIT, !jit(c)).apply(); }
    public static void cycleMusic(Context c) { prefs(c).edit().putInt(KEY_MUSIC, next(MUSIC, music(c))).apply(); }

    private static String nextString(String[] values, String current) {
        for (int i = 0; i < values.length; i++) if (values[i].equals(current)) return values[(i + 1) % values.length];
        return values[0];
    }

    private static int next(int[] values, int current) {
        for (int i = 0; i < values.length; i++) if (values[i] == current) return values[(i + 1) % values.length];
        return values[0];
    }

    /** Engine arguments [6..13]: screen mode, touch opacity (0 = controls off), touch size in percent, music volume 0..100, JIT 0/1, graphics API gles/vulkan, game language ("" / es / en), image filter auto/linear/nearest. */
    static String[] engineArgs(Context c) {
        return new String[] {stretch(c) ? "stretch" : "fit", String.valueOf(touch(c) ? alpha(c) : 0), String.valueOf(size(c)), String.valueOf(music(c)), jit(c) ? "1" : "0", vulkan(c) ? "vulkan" : "gles", language(c), filter(c)};
    }

    public static String screenLabel(Context c) { return "Pantalla: " + (stretch(c) ? "Estirar (llena toda la pantalla)" : "Proporcional (con barras)"); }
    public static String touchLabel(Context c) { return "Controles táctiles: " + (touch(c) ? "SÍ" : "NO"); }
    public static String alphaLabel(Context c) { return "Opacidad de los controles: " + alpha(c) + "%"; }
    public static String musicLabel(Context c) { return "Volumen de la música: " + music(c) + "%"; }
    public static String jitLabel(Context c) { return "Compilador JIT (experimental): " + (jit(c) ? "SÍ" : "NO"); }
    public static String apiLabel(Context c) { return "API gráfica: " + (vulkan(c) ? "Vulkan (experimental)" : "GLES"); }
    public static String languageLabel(Context c) {
        String l = language(c);
        return "Idioma del juego: " + (l.equals("es") ? "Español" : l.equals("en") ? "English" : "Automático (el del juego)");
    }
    public static String filterLabel(Context c) {
        String f = filter(c);
        return "Filtro de imagen: " + (f.equals("linear") ? "Suave" : f.equals("nearest") ? "Píxeles nítidos" : "Automático");
    }
    public static String sizeLabel(Context c) { return "Tamaño de los controles: " + size(c) + "%"; }
}
