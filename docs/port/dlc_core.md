# Native DLC core — package format v1

The first native framework layer lives in `port/src/dlc_core.c` and `port/include/dlc_core.h`.

## Package layout

Place each package in its own directory under `gamedata/mods/dlc/` (or set `BT3_DLC` to another root):

```text
gamedata/
  mods/
    dlc/
      example.fighter/
        dlc.json
        assets/
          preview.png
```

Example `dlc.json`:

```json
{
  "schema": 1,
  "id": "example.fighter",
  "name": "Example Fighter Pack",
  "version": "1.0.0",
  "dependencies": []
}
```

IDs are lowercase and unique. Dependencies refer to other package IDs in the same registry. The registry rejects malformed manifests, duplicate IDs, missing dependencies at activation time, dependency cycles, unsafe asset paths, and symlinks.

## Runtime API

- `DlcCore_Init/Refresh`: discover packages.
- `DlcCore_Find/Get/Count`: inspect the registry.
- `DlcCore_Enable`: activate a package and its dependencies.
- `DlcCore_Disable`: refuse to disable a dependency while an enabled package requires it.
- `DlcCore_ResolveAsset`: resolve a regular file inside an enabled package.

The core does not execute package code, expose arbitrary filesystem access, or register a character in the battle engine yet. Character/combat integration is the next layer.
