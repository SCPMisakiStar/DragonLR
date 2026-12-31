# Runtime design: selectable character packages

Status: source investigation and implementation plan. This document does not claim that custom fighters are playable yet.

Branch reviewed: `bt3-android` (after Claude's commit `ce0de28`).

## Findings from the current runtime

### 1. Character select is a fixed-size data path

- `include/menu/menu_d.h` defines `MChrCell` as an ID plus up to seven form IDs.
- The visible grid has seven columns. `CharSel.grid` is allocated inline as `[2][MCHR_CELL_MAX]`, where `MCHR_CELL_MAX == 165`.
- The original menu resource section 42 supplies the master character-cell list. `CharSel_Init` passes it to `ChrGrid_Build` in `src/menu/menu_c_e.c`.
- Section 45 supplies exactly 165 character-chip texture lists; `CharSel_SetRowChips` indexes it as `chipPack[id + 1]`.
- The character portrait is requested as file ID `CHARSEL_FACE_FILE + chara`, where `CHARSEL_FACE_FILE == 0x2F9`.
- The name and form labels come from packed menu text sections 43 and 44.
- `ChrGrid_Build` is not currently an ordinary C implementation: `src/battle/view_a_e.c` keeps a disabled, incomplete C reconstruction under `#if 0` and uses `INCLUDE_ASM` for the live function. Changing its input contract or replacing it casually risks breaking the original menu logic.
- `ChrGrid_IsSelectable` currently treats IDs at or above the locked marker as unselectable except for the built-in custom-character marker.

The existing marker IDs are not available for custom fighters: `0xA1` random, `0xA2` locked, `0xA3` saved-custom entry, and `0xA4` empty. They must not be repurposed.

### 2. Battle loading is based on arithmetic file IDs

The game does not ask for character assets by package name. It derives archive file IDs from numeric character, costume and animation IDs.

| Resource | Current formula / location |
|---|---|
| Select portrait | `0x2F9 + chara` |
| Normal costume model | `0x590 + chara * 10 + costume` |
| Alternate model variant | `0x594 + chara * 10 + costume` |
| Animation resources | `0x598 + animChara * 10`, `0x599 + unk1C * 10` |
| Character voice bank | `0xBDA + voiceChara` (or alternate bank base `0xC7B`) |
| Per-side character data | `8 + chara * 2 + side` |
| Character parameters | `gBtlChars->paramTbl[chara]` |

Relevant code:
- `src/battle/btl_obj.c:BtlObj_RequestCharaModel`
- `src/battle/battle_load.c:BtlLoad_StepChara`
- `src/battle/battle_load.c:BtlLoad_StepInitial`
- `src/battle/btl_char_member.c:BtlMember_LoadParams`
- `include/battle/btl_char_member.h:BtlMemberRoster`

The loader reads model/animation resources into fixed resource slots, loads the voice bank, and loads the per-side character data block. A new numeric ID therefore needs coordinated mappings for all of these files; redirecting only the model is insufficient.

### 3. A new ID would index other runtime tables

`BtlMember_LoadParams` directly reads `gBtlChars->paramTbl[m->chara]`. Other battle code also indexes character-indexed tables for abilities, blast stocks, transformations, aura and action data. The battle setup stores the numeric character ID and the runtime member keeps it as `m->chara`.

A package cannot safely choose an arbitrary ID and rely on the model loader alone. The engine needs a validated runtime identity with explicit mappings to:
- a compatible base fighter's existing gameplay/action tables, or a newly registered set of tables;
- the package's model, animation, voice, portrait and per-side data resources;
- the correct parameter record and supported costume/form range.

For the first playable milestone, using a base fighter's existing action/state implementation is safer than inventing new native combat behavior. Package-specific abilities and mechanics must be declared as supported capabilities, not silently accepted as arbitrary scripts.

### 4. Existing file overrides are not a character package loader

The port's file layer in `port/src/plat_file.c` supports replacement files under the mods root and explicit file aliases. Added stages have a dedicated manifest/alias implementation in `port/src/plat_stages.c`. That stage path demonstrates how a missing archive ID can be served from an external file, but it is stage-specific and does not register character identities, menu cells, names, portraits or battle tables.

The Android Launcher currently imports Lua, texture, model, voice, stage and music files. The character package category is not yet wired as a distinct runtime feature. Merely copying a folder into `gamedata/mods` does not register it with the game.

Lua mods (`port/src/gs/mods.c`) are deliberately read-only with respect to game state. They can inspect fight state and draw HUD/camera overlays, but they cannot add combat moves or change fighter state. They are not a substitute for a native character runtime API.

## Required architecture

### A. Package contract

Keep a package as one root directory selected in the Launcher, not as a collection of unrelated file selections. A package should contain one manifest and all resources belonging to that fighter. The manifest should have a schema version and stable package ID, display name, package version, declared base fighter, costumes/forms, and explicit resource entries.

The package's abilities and mechanics belong inside that same character package. They should be represented as validated data definitions referencing supported engine capabilities. Do not allow arbitrary native code or unrestricted Lua to run as a character mechanic.

Proposed layout (names are a design, not a currently supported runtime format):

```text
character-package/
  character.json
  assets/
    portraits/
    models/
    textures/
    animations/
    voices/
    effects/
  gameplay/
    parameters.json
    abilities.json
    techniques.json
    mechanics.json
    transformations.json
```

The validator must reject path traversal, absolute paths, duplicate entries, missing files, unsupported schema versions, invalid base IDs, unsupported capabilities, and resources exceeding limits established from the actual engine buffers. It must not report a package as playable merely because its files are present.

### B. Runtime registry and identity mapping

Add a native character registry initialized before character-select setup. It should:
1. scan enabled package roots deterministically;
2. validate manifests and every referenced file;
3. assign stable runtime IDs from a reserved custom-ID range that does not overlap stock IDs or menu markers;
4. map each custom ID to a base gameplay ID plus package resource descriptors;
5. reject duplicate package IDs, duplicate runtime IDs, missing resources and incompatible packages;
6. publish an immutable registry snapshot for menu and battle code.

Do not store package IDs as pointers into temporary JSON buffers. Keep owned, bounded strings and validated file paths.

### C. Character-select integration

Do not increase `MCHR_CELL_MAX` or append cells until the complete menu resource path is accounted for. The menu grid, chip textures, names, form names, portraits, row-chip selection, cursor movement, save/restore and battle hand-off all need to agree.

The existing `ChrGrid_Build` is assembly-backed, so the safer integration point to investigate is after the stock grid is built: construct a bounded extended grid in a separate port-owned buffer, preserve all stock cells and markers, then update all consumers that currently assume the original 165-entry chip pack. Custom cells need their own chip/name/portrait providers; they must not index stock packed resources with an out-of-range custom ID.

The selection hand-off must preserve the custom runtime ID in battle setup while the base gameplay ID is resolved only where the engine needs stock action/parameter tables.

### D. Battle resource resolution

Introduce one resolver used by all character resource requests. It should resolve the runtime ID and resource role (portrait, model, animation A/B, voice bank, side data, effects) to a validated package file. Keep stock arithmetic formulas unchanged for stock IDs.

The resolver must cover both initial loading and later character changes. In particular, update/route both `BtlObj_RequestCharaModel` and `BtlLoad_StepChara`; otherwise the first load may work while transformations, team switches or character changes load stock files.

Every read must verify file existence and size before handing a buffer to existing relocation/resource code. Failure must abort the custom fighter load and restore a valid stock/base fighter rather than leaving partially initialized battle state.

### E. Gameplay capability boundary

A custom character can initially inherit a base fighter's native action/state tables. Package data can safely override only fields for which the engine has a known validated runtime interface (for example supported parameters or ability bits).

New techniques, animation event logic, hit/collision behavior, transformations and bespoke mechanics require native engine hooks and deterministic update semantics. They cannot be implemented by adding JSON entries alone. Each capability should be versioned and explicitly allow-listed. Until online/replay synchronization is implemented, custom fighters should be disabled in network/replay modes or require identical package IDs and versions on all peers.

## Implementation sequence

1. **Character registry and package validator:** define the manifest schema, safe file scanning, deterministic ordering, limits, and runtime/base ID mapping. No gameplay claim yet.
2. **One base-backed custom character in local versus:** add one menu cell with package-owned icon/name/portrait; route its model, animation, voice and side data; inherit base gameplay tables. Verify select -> battle -> character switch -> return to menu.
3. **Package gameplay data:** add validated parameter and supported ability overrides with explicit bounds and tests.
4. **Native mechanics extension points:** implement only concrete engine hooks required by a real package example; keep deterministic behavior and rollback safety.
5. **Persistence and compatibility:** save data, replay, online package matching, launcher activation/deactivation and uninstall cleanup.
6. **Android integration and performance:** import a package by selecting its root folder, keep the package folder intact, scan once at startup, cache validated metadata, and avoid per-frame filesystem/JSON work.

## Acceptance criteria for the first playable milestone

- A folder selected in the Launcher remains one package with its nested structure intact.
- The package appears as one additional selectable character, without replacing or hiding any stock fighter.
- Its own icon, name and portrait are shown.
- The correct package model and animations load in a local battle.
- Voice and per-side character data resolve from the same package.
- Character changes/team switches do not fall back to the wrong stock files.
- Invalid/missing/oversized files fail safely and leave the stock roster usable.
- Stock character selection and battles remain unchanged when no character packages are installed.

Until all of these pass on a real Android build and in-game test, the feature must be labelled experimental/incomplete.


## Implemented foundation on `bt3-android`

The first native registry stage is now present:

- `port/src/plat_characters.c` scans `BT3_MODS/characters` (Android resolves this to the shared `gamedata/mods/characters` folder). `BT3_CHARACTERS` can override the scan directory for tests.
- `port/include/plat_characters.h` exposes an immutable metadata view through `PortCharacters_Count`, `PortCharacters_Get` and `PortCharacters_Find`.
- `PortCharacters_Init` runs before the game's menu flow from the port's `Progress_Main` wrapper.
- The scanner is deterministic, capped at 32 packages and validates schema, package ID, base roster ID, required metadata, duplicate assets, relative paths, symlinks, regular-file status, individual asset size (128 MiB) and total package assets (512 MiB).
- Package IDs are mapped to a stable 32-bit hash in a separate custom namespace. This value is an opaque registry identity and must never be passed to the stock character tables.
- Only manifests with `package_type: "fighter"` are registered. Replacement packages remain handled by the existing replacement system.
- The Launcher now has a **Personajes** category. It imports only the selected root folder into `gamedata/mods/characters/<folder>`, preserving its internal directory structure.

Current manifest contract for this registry stage:

```json
{
  "schema": 2,
  "package_type": "fighter",
  "id": "example-fighter",
  "name": "Example Fighter",
  "version": "1.0.0",
  "base_character_id": 12,
  "assets": [
    "assets/portrait.bin",
    "assets/model.bin",
    "assets/animation-a.bin",
    "assets/animation-b.bin",
    "assets/voice.bin",
    "assets/side-data.bin"
  ],
  "resources": {
    "portrait": "assets/portrait.bin",
    "model": "assets/model.bin",
    "animation_a": "assets/animation-a.bin",
    "animation_b": "assets/animation-b.bin",
    "voice": "assets/voice.bin",
    "side_data": "assets/side-data.bin"
  }
}
```

The asset paths above are illustrative: the registry verifies their existence and bounds, but does not yet interpret or load those resource formats. The Launcher list currently reports package folders and manifest presence; the native registry performs the actual validation at game startup.

**Not implemented yet:** custom character-select cells, battle resource redirection, custom portraits/name rendering, gameplay parameter overrides, new techniques or mechanics, persistence, and online/replay compatibility. A registered metadata entry is not yet a playable character.


## Typed character resource contract

Schema note: typed fighter resource roles are introduced in manifest schema 2. Older schema 1
metadata-only packages must be updated with the six `resources` mappings before this runtime
registry will accept them as fighter packages.

Fighter manifests now require a `resources` object with six explicit roles:
`portrait`, `model`, `animation_a`, `animation_b`, `voice`, and `side_data`.
Each role must point to a safe package-relative file that is also present in `assets`.
Both the authoring validator and native registry reject missing role mappings, undeclared
resource paths, and files that fail the existing path/type/size checks.

The role-size checks now use the destination capacities found in the live loaders. Since
`File_Request` transfers complete 2048-byte sectors, validation rounds each file up to
the next sector before comparing it with the destination buffer:

| Role | Destination capacity |
|---|---:|
| `portrait` | `0x16800` bytes |
| `model` | `0xCE000` bytes |
| `animation_a` | `0x160800` bytes |
| `animation_b` | `0xCE800` bytes |
| `voice` | `0x90800` bytes |
| `side_data` | `0x1000` bytes |

An oversized resource is rejected by both validators before it can be considered eligible for
loader integration. These are buffer-safety limits, not proof that a file uses the correct
PS2 resource format.

### Isolated custom resource staging layer

A separate API now exists in `port/include/plat_character_loader.h`, implemented by
`port/src/plat_character_loader.c`. It exposes typed entry points for portrait, model,
animation A, animation B, voice and side data. Each call resolves a package role, opens the
resolved file, checks that the opened file is regular, enforces the role's sector-rounded
capacity, reads the complete file into a zero-padded owned buffer, and returns its exact and
padded sizes. The caller must release the buffer with `PortCharacterLoader_Release`.

This layer is intentionally independent: it does not call or modify the stock `File_Request`,
`BtlRes`, portrait unpacker, animation system or sound-bank loader. The normal loaders retain
their original IDs and native behavior. The new functions currently stage raw package bytes only;
they do not yet decode the PS2 resource formats or attach the resulting resources to a fighter.
A standalone sanitizer test is provided at
`port/tests/characters/test_character_loader.c`.

The next integration step must build a separate custom-fighter runtime that owns these staged
resources and invokes verified format-specific decoders. It must not redirect stock loader calls.

The native API `PortCharacters_ResolveResource(runtime_id, role, out, capacity)` resolves
a typed role and revalidates its manifest entry and file before returning a bounded path.
`PortCharacters_ResolveAsset` remains available for other explicitly declared files.

**Important boundary:** this commit formalizes and validates the resource contract; it does
not yet route the engine's numeric file requests through those package paths. The current
portrait loader still requests `0x2F9 + chara`; battle model and animation requests still
use the stock arithmetic IDs; voice and side-data requests still use their stock IDs.
No PS2 resource format is converted, no engine buffer is resized, and no custom fighter is
selectable or playable yet. The next integration requires carrying a custom runtime identity
from a new menu cell into each battle side, then making the four loaders consume the typed
resource resolver without changing stock-ID behavior.


### Verified-format decoder added

`port/src/plat_character_decode.c` adds a bounded decoder for the game's BPE container, with explicit input/output bounds, bounded expansion stack, exact output-size verification and malformed/truncated stream rejection. Portrait resources use the same BPE container consumed by the stock `Sprite_Unpack` path. `PortCharacterLoader_DecodePortrait` now stages the package portrait, decodes it into a caller-owned buffer (the known stock portrait destination is `0x20800` bytes), and releases the compressed staging buffer on both success and failure.

A focused test fixture is provided in `port/tests/characters/test_character_decode.c`. It checks a valid literal BPE stream, output bytes/size, portrait output-capacity rejection and truncated-header rejection.

**Scope remains deliberately limited:** this is a real decoder for the portrait's BPE wrapper, not a model/animation/voice decoder. The model and animation payloads contain engine-specific relocated structures, and the sound resource must be attached through a separate bank lifecycle. Passing their raw bytes to stock model or audio functions would not make them valid. The custom portrait decoder is now callable by the future menu adapter, but custom cells and in-game portrait rendering are not wired yet. No fighter should be advertised as playable until the menu hand-off and all battle resources are integrated.


## Native battle-resource staging

The per-side runtime bridge now exposes `PortCharacterRuntime_StageBattleResources()`. It loads the bound package's three native battle resources and validates all of them before touching any destination:
- model PAK: native mesh, texture table, chain table, material bindings, and native hierarchy limits;
- animation A: every non-empty compressed animation entry is decoded and inspected with caller-provided scratch storage;
- animation B / effects: the effects companion PAK is structurally inspected.

The caller supplies the engine-owned destination buffers and their actual capacities. The adapter rejects overlapping buffers, undersized destinations, invalid PAKs, and missing package resources. It copies sector-rounded bytes only after all three resources pass validation, then publishes the unpadded file sizes. Failure leaves every destination byte and output size unchanged.

On the Android battle path, `BtlLoad_StepInitial` stages the resources after the initial stock file requests complete. `BtlLoad_StepChara` stages into the spare model buffer and the active slot's two companion buffers after a character reload completes but before `BtlRes_CommitReload2` and `BtlObj_Rebind`. The hook is conditional: a package must already be bound to that side, and its declared `base_character_id` must match the fighter being loaded. If staging or validation fails, the stock-loaded resources remain untouched and the normal vanilla load continues.

This is the first battle-loader connection, not a complete custom-character selection flow. No launcher/character-select UI currently creates the per-side binding, custom voice-bank replacement is not connected, and no in-game validation has been performed. The runtime test now checks that invalid model payloads are rejected without partially overwriting any of the three target buffers; tests have not been executed.


## Implementation update — native battle staging (Fusion)

The registry, per-side runtime binding, package loader, native Z Warriors PAK composers, and a first battle-resource staging bridge now exist in source. `PortCharacterRuntime_StageBattleResources()` validates the package's model, animation companion PAK and effects PAK as a set, then copies them into caller-owned engine buffers transactionally. `BtlLoad_StepInitial` and `BtlLoad_StepChara` call that bridge after stock file reads complete; the character-change path stages into the spare model buffer and only the matching slot's pending reload is eligible.

This does not yet satisfy step 2 above. There is no character-select cell or Launcher binding flow that calls `PortCharacterRuntime_BindIndex()`, so the battle hooks remain dormant unless another port-owned caller binds a package first. The current package voice and per-side data roles also remain inherited from the base fighter. A custom package therefore cannot yet be selected end-to-end from the UI, and no playable-character claim is made. The new runtime test covers failure atomicity for invalid native resources, but the tests and Android battle path have not been executed.


## Fusion update — character-select hand-off

The current Fusion tree already contains a port-owned installed-fighter overlay in `src/menu/menu_c_e.c`: it enumerates installed packages, navigates the list independently for each side, loads package portraits, and binds the chosen package through `PortCharacterRuntime_BindIndex()`. It also returns to the original stock grid when the player cancels. This corrects older status text in this document that said the menu adapter did not exist.

A hand-off defect was found and fixed: confirming an installed package previously marked the side as done but left `CharSelSide.picked` holding the stock-grid choice. The battle setup later uses `picked` as the character ID, so the package's declared `base_character_id` was not guaranteed to be the ID passed to the native battle tables. The selection path now writes the package's validated base ID into `picked`, resets the costume to the base costume, and clears stock item-set overrides. The custom package identity remains separately bound to the side for resource staging.

The battle loader already has conditional staging hooks in both `BtlLoad_StepInitial` and `BtlLoad_StepChara`. However, the menu intentionally keeps custom combat disabled at the stage-confirm step. That gate remains in place because the package-to-engine model/animation lifecycle has not yet been exercised in an Android battle, and a successful PAK parse alone does not prove the model can be safely created, animated, transformed, and destroyed by the renderer. The UI warning now describes this as a validation gate rather than claiming no loader hook exists.

No test or Android build has been run in this session. The next safe milestone is to validate the complete model-object lifecycle and verify that every custom resource fits the exact fixed-slot capacities before enabling the gate.


## Fusion update — binding lifetime and battle hand-off

The installed-fighter selection path now writes the package's validated `base_character_id` into `CharSelSide.picked` when the player confirms a package. This is required because `CharSel_Run` later passes `picked` to `BattleSetup_SetMember`; the package's high-bit runtime ID remains in `PortCharacterRuntime` and is never used to index stock gameplay tables. The custom selection also resets the costume to the base costume and clears stock item-set overrides.

A second lifecycle defect was fixed. `CharSel_Term` previously cleared both package bindings unconditionally, but `BattleSetup_Finish` only schedules the battle setup; the initial resource requests happen afterward. Successful selection now retains its two per-side bindings through the menu-to-battle transition. A cancelled selection explicitly clears them, and `BtlObj_Term` clears both bindings when the battle object/resource subsystem is torn down. A new character-select initialization also clears stale state defensively.

These changes repair the identity and lifetime hand-off, but they do not enable custom combat. The stage-confirm safety gate remains active until Android runtime validation proves the native model object can be created, updated, drawn, rebound, transformed and destroyed with the composed resources. The battle loader's staging hooks still fall back to the stock resources if package validation fails. No native tests, Android build, or in-game test has been run.


## Fusion update — resource-slot identity and staging guards

The battle staging adapter now also checks the stock resource IDs in the destination slot before copying a package. The model file ID must resolve to the requested base character (including its model variant), and the two companion IDs must be exactly that base character's animation/effects pair. This prevents a valid package binding from being applied to a stale or unrelated slot during a reload.

The runtime staging test now also covers a destination that is one byte smaller than the 2048-byte sector transfer requirement and scratch storage that aliases an engine destination. Both must fail before any destination is modified. The positive staging test uses controlled validator stubs; the actual native PAK parser tests remain separate.

The fixed buffer capacities were cross-checked against `BtlRes_Init`:
- model: `0xCE000`;
- animation companion A: `0x160800`;
- animation/effects companion B: `0xCE800`.

The battle bridge passes those exact capacities to the staging API. The runtime loader's package-role limits use the same values and account for 2048-byte sector rounding. These checks reduce the risk of overflowing the preallocated fighter slots, but they do not establish renderer compatibility.

The model lifecycle remains the unresolved boundary. `BtlObj_Setup` calls `BtlObjMdl_Destroy`, then `BtlObjMdl_Create`, then initializes chain state; the actual implementations of those model create/destroy routines are not present in the source files available in this repository snapshot. Until that engine boundary can be inspected or exercised on Android, custom battle entry remains gated. No tests or APK build have been run.


## Fusion update — native model-object lifecycle trace

A further pass through `include/battle/btl_obj.h`, `src/battle/btl_obj.c` and
`src/battle/battle_load.c` establishes the exact C-side hand-off around the opaque model
routines:

1. Initial loading finishes the three stock requests and creates the fighter object from the
   selected `BtlResSlot`.
2. `BtlObj_Setup` first calls `BtlObjMdl_Destroy(obj)`, then
   `BtlObjMdl_Create(type, obj, res)`, assigns the active/object IDs and derives
   `obj->chara` from `(res->file[0].id - 0x590) / 10`, then calls
   `BtlObj_InitChains(obj)`.
3. A character change follows the same setup path through `BtlObj_Rebind`, after
   `BtlRes_CommitReload2` has promoted the spare model buffer into the slot.
4. The C-side object layout consumes fields written by the opaque create routine:
   `obj->mdl.model` at object offset `0x40`, `obj->mdl.bounds` at `0x44`,
   and `obj->mdl.anims` at `0xB0`. Bounds update dereferences the model bounds
   chain and resolves each bound's node through `BtlObj_GetNode`; animation and pose
   passes also operate on the created object. The renderer-facing draw state is therefore
   not simply a pointer to the PAK bytes.

This confirms why retaining the stock resource file IDs is essential even when package bytes
replace the contents: the engine derives its base character table identity from the model
slot's ID. The current staging bridge changes the buffers and their exact sizes, not those IDs.
That preserves the intended base-fighter identity for stock parameter, action and chain lookup.

The fixed slot layout was also rechecked in `include/battle/btl_obj.h`: each slot has three
`BtlResFile` records (model, animation A, effects/animation B), followed by flags and its
slot number. The two fixed fighter slots and spare reload records are part of the same
`BtlResWork`; character changes are explicitly committed before the object is rebound.
The current adapter's three destinations correspond to those three file records.

**Remaining unknown:** the bodies of `BtlObjMdl_Create` and `BtlObjMdl_Destroy` are
external engine routines, not C definitions in the inspected source. Their internal parsing,
relocation, material/texture binding, node allocation, failure behavior and cleanup semantics
cannot be proven from the call sites. The source also does not establish whether every
composed model variant's hierarchy and animation table satisfy those routines' assumptions.
No safe C-side shim can be written around these unknowns without either the routine
implementation/disassembly or an instrumented Android run.

**Next validation target:** inspect the engine symbols/disassembly for those two routines and
the associated model draw/animation entry points; then compare their expected model header,
node/bounds tables, material references and ownership rules against the composed PAK output.
Until that comparison is complete, the stage-confirm safety gate must remain enabled. No
tests, Android build or in-game validation have been performed.


## Fusion update — engine symbol map and model contract

The repository's matching symbol maps provide a more precise boundary for the opaque model
implementation. In `config/symbols/btl_obj.txt`, the setup call sites are mapped to
`BtlObj_Setup = 0x249A28`; its model teardown and construction calls resolve to the
external engine routines at `0x1135F0` and `0x113598` respectively. Those addresses are
not implemented in the decompiled C modules in this tree. This is stronger evidence than
simply failing to find a C function name: the project itself treats these as external engine
entry points.

The decompiled object-side contract is nevertheless concrete:

- `BtlObjMdl` is embedded at object offset `0x18`; the created model header pointer is
  read at `obj + 0x40`, the bounds-list pointer at `obj + 0x44`, and the animation
  table pointer at `obj + 0xB0`.
- The model header fields read by C include flags at `+0x0C`, fade distances at
  `+0x10/+0x14`, alpha-row index at `+0x28`, and 16 material alpha values at
  `+0x2C`.
- Bounds are a linked sequence of 0x60-byte records. Each record carries its next byte
  offset, enabled flag, node index, center and extent. The update path transforms its
  eight corners using the node matrix.
- The object node lookup is `obj + 0xD6C + node * sizeof(BtlObjPart)`; each node
  carries a matrix at `+0x10`. The engine-side symbol notes describe 162 model node IDs,
  while the ordinary animation player has a separate 71-track limit. These are distinct
  domains and must not be conflated.
- `BtlObj_BindTables` binds the three resource files into the object. The companion
  animation/effects files are therefore part of model initialization, not optional loose
  attachments. `BtlObj_InitFlags` also derives object flags from model header data.

The symbol map also identifies the external model setup/clear functions by their raw addresses,
but it does not provide their instruction bodies or their allocation/relocation semantics.
The renderer's actual geometry draw implementation remains outside the decompiled C files.
Consequently, current native PAK validation can prove structural consistency of the package
format we parse, but cannot yet prove that the external constructor accepts every field and
pointer layout emitted by our composer.

**New compatibility checklist:** before custom combat can be enabled, compare the composed
model header and bounds list against the 0x30-byte header and 0x60-byte bound records consumed
by the object code; validate every bound node against the engine's node table; verify all
16 material-alpha references and the three file-table bindings; then instrument the external
constructor/teardown and draw path to confirm allocation ownership and no stale pointers after
rebind. The stage-confirm safety gate remains mandatory until those checks are performed.
No runtime test, Android build or APK compilation was run for this documentation update.


## Fusion update — initial load and in-battle rebind coverage

The two staging call sites in `src/battle/battle_load.c` were traced separately:

- **Initial battle load:** after all file requests complete, the loader obtains each side's
  active `BtlResSlot` and stages model, animation and effects into its three fixed buffers.
  It does this before the member resources are relocated and before `BattleSetup_Finish`
  proceeds to the battle transition.
- **In-battle character change:** after the reload is ready, the loader checks that
  `BtlResWork.pending` matches the target slot number. It stages the new model into
  `work->next`, while using the slot's animation and effects buffers. Only then does it
  call `BtlRes_CommitReload2` and `BtlObj_Rebind`.

This establishes that the custom package replacement is performed before the engine binds
the initial model and before it rebinds a changed character. The reload guard prevents writing
into a spare model buffer for an unrelated or stale pending request. The resource IDs are
checked against the target base character on both paths.

The staging adapter supplies the actual fixed-buffer capacities from the engine declarations:
model `0xCE000`, animation `0x160800`, effects `0xCE800`. It validates each package's
sector-rounded transfer size against those capacities before copying any of the three files;
the engine-visible file sizes are updated only after the complete three-resource transaction
succeeds. This avoids exposing a partially replaced resource set.

**Coverage boundary:** this proves the C-side placement and ordering of the replacement on the
two fighter-load paths. It does not prove the external model constructor's internal allocation,
relocation, texture upload or draw behavior. Reserve/preload fighter slots are not rewritten by
this hook; they remain stock resources until that fighter becomes the active target and the
normal reload path stages it. No change to the safety gate is justified yet.

No runtime tests, Android build or APK compilation were run for this trace.


## Fusion update — model node, bounds and texture-binding contract

A further comparison of the native C-side consumers with the package validator confirms:

- The native object setup calls the external `BtlObjMdl_Destroy` then `BtlObjMdl_Create`, sets the fighter identity from the resource file ID, and immediately calls `BtlObj_InitChains`. There is no C implementation of the constructor in this tree, so its internal allocations and relocation behavior remain unknown.
- The battle bounds pass walks a linked list of `BtlObjBound` records until a record's `last` flag is set. For each enabled bound it indexes the object node table by the bound's node ID, checks whether that node's geometry is shown, transforms the bound center and all eight extent corners by that node's matrix, and unions the corners into the fighter AABB.
- The node table has 162 possible model node IDs. This is distinct from the ordinary animation player's 71 keyframe tracks; the latter must not be used as the bound/node array limit.
- The current mesh inspector already checks node IDs <162, hierarchy stack/pop consistency, native hierarchy depth <=30, finite pivots, finite non-negative enabled-bound extents/radius, and that enabled geometry records contain both a bounds payload and at least one valid VIF batch.
- The native texture-binding validator checks that the model is not already marked as runtime-bound, validates the texture table, verifies the model's first/count texture range, constrains alpha slots to 0..15, and checks the CLUT payload is large enough for the native alpha-slot patch. The composed-model validator also resolves every batch picture/ramp key and seam material key against the final texture table.
- The native chain validator ensures active chain nodes exist, avoids duplicate active chain-node ownership, validates the chain parameter floats, and ensures the hierarchy depth is safe for the native chain builder.

### Remaining native-model risks

These checks establish structural consistency, not full engine compatibility. In particular:

1. The external constructor's interpretation of the model header, bounds list construction, material upload, and memory ownership is not visible in the decompiled C.
2. A valid node ID and finite bound do not prove the corresponding node matrix is initialized or that the native renderer accepts every emitted VIF/DMA packet.
3. The draw routine and model lifecycle are still external engine entry points; no end-to-end preview or battle render has been executed.
4. The current validator does not prove animation pose compatibility for all 162 model nodes. The standard animation system has its separate 71-track limit, while secondary motion is driven by the chain tables.

Accordingly, the existing custom-fighter battle gate remains required. The next implementation step should be a native-runtime instrumentation/validation path for model creation, bound-list traversal, texture binding and draw submission, rather than weakening the gate based on file parsing alone.

No runtime tests, Android build or APK compilation were run for this documentation update.


## Fusion update — exact resource-table requirements from the native binder

The implementation of `BtlObj_BindTables` is available in `src/battle/bobj_a.c`, so the file-table contract can now be stated more precisely than the earlier symbol-only investigation.

### Model resource (file[0])

The binder reads model-file entries at these indices:

- Core model data: 1, 2, 3, 0x0C.
- Face data: 4..0x0D, 0x0E..0x11, plus the 100 lip entries starting at 0x35 or 0x99 depending on the save-language flag.
- Secondary motion and related tables: 0x1D..0x24, 0x25..0x28, 0x29..0x2B.
- Model parameters and other tables: 0x12..0x19, 0x1B, 0x1C, 0x16, and a progress-dependent entry beginning at 0x2D.

The current Z Warriors model PAK keeps all 252 model parts and replaces only the intended mesh, texture and chain parts. This is important: rebuilding a model from only its visible geometry would discard entries that the engine binds for face, animation events, motion chains and character metadata.

### Animation resource (file[1])

The binder iterates `i = 0..0x19D` and calls `BObjFile_GetEntry(file, i + 1)`. The highest requested entry index is therefore `0x19E`, and the PAK must contain at least **0x19E parts**. The resource buffer begins at the PAK file image (whose first word is the part count), so the native lookup argument 1 maps to PAK part 0.

**Correction to the earlier planning note:** it said the companion animation PAK needs at least 0x19E entries. The native loop's highest argument is 0x19E; with the file-header count word at buffer index 0, this maps to PAK part 0x19D and requires 0x19E parts. This is an important boundary to enforce in the animation composer/validator before a package can be considered ready.

The binder also treats empty offset-table entries as NULL; it does not itself prove that every animation slot contains usable motion data. The existing animation payload validator must continue checking each non-empty payload, while the creator must preserve required stock fallback entries where a selected donor has no replacement.

### Effects resource (file[2])

When present, the binder reads entries 1..5 and entry 6. The effects PAK's native requests 1..5 map to PAK parts 0..4, so the required base minimum is five parts. Part 5 is optional and is only consumed by the extended camera/common-pack path. The presence of a file alone is not enough; the individual entry ranges must also be valid.

### Integration consequence

The next static hardening step is to make these minimum table counts explicit at the resource-composition boundary, especially the animation count correction above. Until that is in place and verified against real base/donor PAKs, the current staging validator's structural success must not be interpreted as proof that every animation/effects lookup is safe.

No runtime tests, Android build or APK compilation were run for this investigation.


## Fusion update — enforce the native file-table minimums

The static checks now enforce the exact lower bounds discovered in the native binder:

- Animation companion: minimum **0x19E parts**, because the binder requests one-based file arguments 1 through 0x19E.
- Effects companion: minimum **5 parts**, matching the source creator's base effects requirement; the sixth part is optional and is only used by the extended camera/common-pack path.

The constants are used by the common companion-file inspector, so the check applies both when validating a staged custom fighter and when composing a Warrior animation/effects package. Test fixtures were adjusted to use the newly established minimum counts and to keep the camera-effects base package valid.

Changes:
- `PORT_ZW_ANIM_MIN_PART_COUNT` is **0x19E**; the later 0x19F increase was based on a mistaken zero-based interpretation.
- `PORT_ZW_EFFECT_MIN_PART_COUNT` is **5**; the later increase to 7 was based on the same indexing mistake.
- Native effects base fixture with an optional part 5 uses six parts; the minimum validator fixture uses five parts; the five/six-entry donor fixtures remain valid as donor inputs because the donor-part reader validates their requested indices independently.

Commits:
- [2503ff1 — animation table minimum](https://github.com/SCPMisakiStar/DragonLR/commit/2503ff11d63ff6a22c607d79267fba6cb357ad07)
- [dbb5b1b — effects table minimum](https://github.com/SCPMisakiStar/DragonLR/commit/dbb5b1b0e9e42b846528830f8fa6e5978d609fd3)
- [3963d44 — updated PAK fixtures](https://github.com/SCPMisakiStar/DragonLR/commit/3963d442d5d60fe3a8d7e402eea3edc5c7a96523)

The test source has been updated but the test executable has not been run in this environment. No Android build or APK compilation was started.


## Fusion update — expanded model binder index map and one unresolved boundary

A second pass over the complete `BtlObj_BindTables` body mapped the model-file lookups precisely:

- Fixed model entries: 1, 2, 3, 0x0C, 0x0D, 0x12–0x19 (with gaps as explicitly read), 0x1B, 0x1C, 0x16, 0x17.
- Secondary-motion tables: 0x1D–0x24, 0x25–0x28, and 0x29–0x2B.
- Face textures: 4–0x0B, 0x0E–0x11.
- Lip entries: 100 lookups beginning at 0x35 when the save-language flag is clear, or 0x99 when it is set.
- Progress-dependent model entry: `gProgress->unk00 + 0x2D).
- Effects entries: 1–5 and 6, when file[2] exists.
- Animation entries: 1–0x19E, when file[1] exists.

The model composer requires exactly 252 PAK parts (indices 0–251), matching the original Z Warriors source's `WARRIOR_PARTS 252` definition. The native resource buffer includes the PAK count word before the offset array, so the binder's argument 0xFC maps to zero-based PAK part 0xFB (251), the final valid part. The common lip-table routine later supplies the 100 lip pointers from the shared resource as well. Therefore the alternate-language lookup does not require expanding the model PAK to 253 parts. The progress-dependent lookup still needs its runtime range checked against the actual PAK.



## Fusion update — lip-table ownership and model PAK boundary re-evaluation

The native binder audit found an additional detail that changes how the earlier 252-entry concern should be interpreted:

- `BtlObj_BindTables` initially assigns the 100 `mdl->lip[]` pointers from the character model resource, using indices beginning at `0x35` or `0x99`.
- The same source file also defines `BtlObj_BindCommonTables`. That routine fills all 100 `mdl->lip[]` pointers from the shared common resource (`gCommonRes->file3`), using a language-dependent offset into that common file's offset table.
- `BtlObj_CopyLipTables` can copy all 100 pointers from another object.

Therefore, the high-language model-file lip lookup reaching arithmetic index `0xFC` is **not yet proof** that the model PAK must contain 253 entries. The common-table routine may replace the model lip pointers, but the exact call order and whether every fighter takes that path must be established before treating those model-file lip lookups as dead or harmless. The function body is present; its caller/order has not yet been located in the available C sources.

The 252-part model PAK invariant remains unchanged. Next checks are to trace the model-creation path that invokes `BtlObj_BindTables`, determine when `BtlObj_BindCommonTables` runs relative to it, and verify whether the common lip table is guaranteed to be available for both language modes. The progress-dependent model lookup at `gProgress->unk00 + 0x2D` remains a separate range requirement.

This pass was source inspection/documentation only. No code behavior was changed, no tests were run, and no Android build or APK compilation was started.


## Fusion correction — native PAK lookup argument is one-based

The previous note claiming that `BObjFile_GetEntry` receives a zero-based PAK part index was incorrect. The function body indexes `file->buf[n]` and `file->buf[n + 1]`; however, the resource loader assigns `file->buf` directly from `File_Request3`, which returns the PAK file image beginning with its part-count word. Thus argument `n = 1` addresses the first offset pair after the count word and maps to PAK part 0. The PAK inspector's own `PortPak_GetEntry` API is zero-based, so its equivalent index is `n - 1`.

This interpretation also matches the original Z Warriors creator in `dfdx047/Tenkaichi3DecompAndroid/port/src/plat_mods.c`:
- `warrior_anims()` rejects animation PAKs only when `base.n < 0x19E`, matching the native binder's highest argument `0x19E`.
- `warrior_effects()` accepts a base effects PAK with five parts. It only accesses part 5 when the file has at least six parts, making that extra part optional.

The earlier changes to the companion minimums were therefore over-restrictive and have been corrected:
- `PORT_ZW_ANIM_MIN_PART_COUNT` restored to `0x19E`.
- `PORT_ZW_EFFECT_MIN_PART_COUNT` restored to `5`.
- The effects fixture that explicitly contains part 5 now uses six total parts rather than seven.

The 252-part model invariant is consistent with the same mapping: native argument `0xFC` maps to zero-based PAK part `0xFB` (251), the final part in a 252-part model. No model part-count change is needed for the alternate-language lip lookup.

The source-level changes and fixtures are committed, but tests have **not** been executed in this environment. No Android build or APK compilation was started.


## Host-test entry point for the current character pipeline

The standalone host runner at `port/tests/characters/run_zw_tests.sh` now executes six suites in sequence:

1. `test_zw_pak`: native model/texture/chain PAK parsing, animation/effects minimums, native texture-binding checks, and package composition.
2. `test_zw_compose`: mesh hierarchy, skeleton fitting, texture remapping, overlay filtering, and composed mesh stream behavior.
3. `test_character_decode`: bounded BPE decoder behavior.
4. `test_character_loader`: package resource and asset loading, path/storage handling, and release behavior.
5. `test_character_identity`: separation of package runtime IDs from stock gameplay IDs.
6. `test_character_runtime`: package binding lifecycle and transactional battle-resource staging. This sixth suite deliberately stubs the three native payload validators so it tests the runtime copy/rollback boundary independently; the real native validators are exercised by the first suite.

Run it from the repository root with:

```sh
sh port/tests/characters/run_zw_tests.sh
```

A successful run prints `Z Warriors parser, composer, decoder, loader, identity, and runtime staging tests passed.` This host test suite does not prove the external engine renderer/model-create path and does not authorize opening custom-fighter battles. The in-game combat gate remains closed until that native lifecycle is verified.

The runner was extended in this pass, but it could not be executed in the current environment because the repository checkout is not mounted locally and outbound Git access is unavailable. No test pass is claimed.
