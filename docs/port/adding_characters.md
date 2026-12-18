# Character mods: package validation and runtime status

This document describes the first, deliberately limited step toward adding characters. It separates
three different capabilities that must not be confused:

1. **Replacement / reskin:** replace files belonging to an existing roster entry.
2. **Variant of an existing fighter:** use an existing roster entry with compatible forms, costume
   and animation data.
3. **New selectable fighter:** allocate a new runtime identity and register it through the character
   select, battle setup, loader, parameter tables, animation/action data, portraits, names, voice,
   unlocks and save/replay paths.

The current port has file replacement and Lua script mods. It does **not** yet have a complete
runtime registration path for category 3. A package that passes the validator below is not thereby
selectable in the game.


## What the source currently establishes

- 'include/menu/menu_d.h' defines 'MChrCell.id' as an existing character ID '0x00..0xA0', followed by
  menu markers: random '0xA1', locked '0xA2', custom '0xA3', empty '0xA4'. Those marker values are not
  free character slots.
- The character grid is seven columns and 'MCHR_CELL_MAX' is 165 cells. Saved custom characters are
  save-data records; they are not an extensible roster of new models.
- 'src/menu/menu_c_e.c' owns the character-select flow, portrait requests and the hand-off to
  'BattleSetup_SetMember'.
- 'src/battle/battle_load.c' loads battle resources and creates/reloads character models. Its current
  added-stage support is a separate, special-case mechanism and cannot be copied as a generic character
  loader.
- 'include/battle/btl_char_member.h' describes per-fighter member data and parameter lookups. A new
  roster identity must be valid for these tables and for the other character-indexed data used by the
  battle runtime.
- 'docs/systems/fighter.md' and 'docs/systems/files_and_assets.md' are the working maps of the runtime
  fighter object and file system. Their still-unverified areas must be resolved before defining a
  binary character-asset format.

## First package contract

A character package is a directory with 'character.json' and its files:

~~~text
my_character/
  character.json
  assets/
    portrait.bin
    model.bin
~~~

Example manifest (file names are illustrative; the validator does not claim these are the game's
final native asset slots):

~~~json
{
  "schema": 1,
  "id": "community.example_fighter",
  "name": "Example Fighter",
  "version": "1.0.0",
  "package_type": "replacement",
  "base_character_id": 12,
  "assets": [
    "assets/portrait.bin",
    "assets/model.bin"
  ]
}
~~~

Fields:

| Field | Meaning |
|---|---|
| 'schema' | Manifest schema version; currently '1' |
| 'id' | Stable package identifier |
| 'name', 'version' | Display name and package version |
| 'package_type' | Must be 'replacement' for this first step |
| 'base_character_id' | Existing roster entry, from '0x00' through '0xA0'; this is not a new ID |
| 'assets' | Non-empty list of files relative to the package directory |

The validator rejects missing files, duplicate paths, absolute paths, parent-directory traversal and
symlinks that resolve outside the package. It checks metadata and file presence only; it does not parse
PS2 model/animation formats, check asset compatibility, install files or modify the game.

Run it from the repository root:

~~~sh
python3 port/tools/validate_character_mod.py path/to/my_character
~~~

A successful result means **package structure valid**, not **gameplay support confirmed**.


## Runtime work still required for genuinely new characters

The implementation must be traced and extended in this order:

1. Character identity and ID allocation: establish safe ranges in every character-indexed table;
   do not reuse the menu marker IDs or silently alias an existing character.
2. Character-select integration: grid cells, forms, portraits, names, costume selection and unlock state.
3. Battle setup and loading: map the new identity to all model, texture, skeleton, animation, voice and
   effect resources without colliding with existing AFS file IDs.
4. Runtime tables: parameter records, action/state tables, move lists, AI, collision and effect data.
5. Persistence: saved teams, unlocks and replay serialization must either understand the new identity
   or reject incompatible data safely.
6. Online compatibility: require matching package IDs and versions on both peers, or disable custom
   fighters in online/replay contexts until deterministic synchronization is implemented.

A character loader must validate every referenced file and size before allocating or passing data to
the game's resource relocation routines. Unsupported or malformed packages must fail closed and leave
the stock roster untouched.

## Scope of this first implementation

The package validator is an authoring-time foundation only. The next runtime milestone is to prove one
existing-character replacement end to end, including menu portrait and in-battle model, before attempting
a genuinely new roster ID. That gives us a controlled way to learn the asset formats and loader contracts
without claiming that a new fighter is already supported.
