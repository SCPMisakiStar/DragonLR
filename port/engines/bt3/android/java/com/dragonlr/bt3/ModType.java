package com.dragonlr.bt3;

import java.util.Locale;
import java.util.function.Predicate;

/**
 * The launcher's mod categories: one entry holds what is specific to a category, so that a new one
 * starts here. It also needs a menu option, a panel description and whatever loads it in the engine.
 *
 * The section numbers, folders and accepted files are what existing installations already use.
 */
enum ModType {
    LUA(1, "MODS LUA", "Mods Lua", Root.MODS, "lua",
            name -> name.endsWith(".lua")),
    TEXTURES(2, "TEXTURAS", "Texturas", Root.MODS, "replacements", name -> true),
    MODELS(3, "MODELOS", "Modelos", Root.MODS, "replacements", name -> true),
    VOICES(4, "VOCES", "Voces", Root.MODS, "replacements", name -> true),
    STAGES(5, "ESCENARIOS", "Escenarios", Root.STAGES, "stages",
            name -> name.endsWith(".unk") || name.equals("maps.txt")),
    MUSIC(6, "MÚSICAS", "Músicas", Root.SONGS, "songs",
            name -> name.endsWith(".mp3") || name.endsWith(".wav") || name.endsWith(".flac")
                    || name.endsWith(".adx") || name.endsWith(".m4a")),
    CHARACTERS(7, "PERSONAJES", "Personajes", Root.CHARACTERS, null,
            name -> name.endsWith(".pak")),
    /** Modules installed by the launcher itself; loose files are not imported into it. */
    EXTRA(8, "EXTRAS", "Extra", Root.EXTRA, null, name -> false);

    /** Where a category's files live; the launcher maps each to a directory. */
    enum Root { MODS, STAGES, SONGS, CHARACTERS, EXTRA }

    final int section;
    final String heading;
    final String label;
    final Root root;
    /** Folder under .dragonlr-disabled, or null when single files cannot be disabled. */
    final String disabledFolder;
    private final Predicate<String> accepts;

    ModType(int section, String heading, String label, Root root, String disabledFolder,
            Predicate<String> accepts) {
        this.section = section;
        this.heading = heading;
        this.label = label;
        this.root = root;
        this.disabledFolder = disabledFolder;
        this.accepts = accepts;
    }

    boolean accepts(String fileName) {
        return accepts.test(fileName.toLowerCase(Locale.ROOT));
    }

    /** The category shown as that section of the mods menu, or null. */
    static ModType of(int section) {
        for (ModType type : values()) {
            if (type.section == section) return type;
        }
        return null;
    }
}
