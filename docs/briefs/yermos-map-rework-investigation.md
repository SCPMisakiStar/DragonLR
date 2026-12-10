# Yermos map-change rework — architecture investigation

Branch: `yermos-map-rework`  
Base: `Optimization`  
Investigation baseline: `bfdbcea313507b77d57bb99a2b496cf8c850c6a2`

This note records verified engine behavior before implementing the cinematic map-change feature. It deliberately does not copy code from the retired `yermos-pilot` branch.

## Scope and invariants

- Rebuild only the Yermos-triggered map-change/cinematic flow.
- Keep the normal battle simulation, damage, hitboxes, health, and ordinary stage behavior unchanged.
- The trigger must ultimately be a qualifying **physical hit**, not a ki projectile/technique.
- Preserve the intended two valid proximity bands near the barrier; do not activate while the fighter is actually touching/inside the barrier or from the intermediate/far region.
- Sky is a cinematic-only visual location. It must not be registered as a selectable/playable stage.
- The fighters must retain valid battle simulation and navigation state throughout the cinematic.

## Verified engine findings

### 1. The normal stage-change job is destructive to the active stage

In `src/battle/battle_load.c`:

- `BtlLoad_BeginStageSwap()` calls `EftStage_ResetAll()`, `BtlStage_Term()`, and `StgFx_SetDisabled(1)`.
- `BtlLoad_EndStageSwap()` calls `StgModel_InitStage()`, `BtlChars_OnStageLoaded()`, `StgNav_Rebind()`, `EftStage_Recreate()`, and `StgFx_Reset()`.
- `BtlLoad_StepStageChange()` loads the transition resource, begins the swap, starts `EftBurst`, requests the new stage model and sound bank, waits for the transition and fade slot 2, then ends the swap.

This is the ordinary stage replacement lifecycle, not a harmless visual overlay. Calling it to show Sky would terminate Yermos' active stage systems and rebind navigation to the replacement stage. Therefore it is not an acceptable implementation for a cinematic-only Sky scene.

### 2. The port's added-stage manifest is for playable stages

`docs/port/adding_stages.md` and `port/src/plat_stages.c` show that entries in `stages/maps.txt` become extra stage IDs, are appended to the stage grid, and receive stage-model file aliases for battle loading. This mechanism is explicitly for maps offered in stage selection and loaded as battle stages.

Consequently, Sky must not be added to this manifest or exposed through the stage grid. A cinematic-only Sky resource path must be separate from the selectable-stage manifest.

### 3. There is already a dedicated full-screen fade facility

`include/sys/fade.h` documents three fade slots:

- slot 0: black, drawn over the finished frame;
- slot 1: white, drawn over the finished frame;
- slot 2: white, drawn inside the battle scene and used by the stage-change transition.

`Fade_Start`, `Fade_IsDone`, and `Fade_Reset` provide the lifecycle needed for a controlled fade. This should be reused rather than introducing another screen-covering implementation, after confirming which slot is safe for the cinematic's timing.

### 4. Existing stage-change detection is not a generic strong-physical-hit detector

`BtlScene_CheckStageChange()` in `src/battle/btl_scene.c` scans the `EftHit` blast-record list. The current stock logic looks for specific active records and technique-finish conditions, with special record/task flags; it also accepts an explicit `BtlScene_RequestStageChange()` flag. A qualifying result calls `BtlStage_RequestChange()`.

This path is associated with technique/finish behavior and should not be repurposed by assuming every record is a normal physical hit. The physical-hit trigger must be located in the fighter hit-resolution path, with evidence for the attack type and successful contact.

### 5. Fighter hit resolution has a separate subsystem

`src/battle/btl_char_hit.c` documents the normal attack-record data and the functions that resolve hits, reactions, guard outcomes, and damage. It identifies attack flags and damage application through `BtlMember_Damage`. This is the correct area to continue tracing for a physical-hit event, but the exact safe hook and the engine's post-contact state still need to be verified before editing.

## Implementation direction

1. Trace the exact successful physical-hit path and identify a stable event point after contact is confirmed. Distinguish physical attacks from technique/projectile hit records using the engine's own data, not a guessed numeric type.
2. Trace Yermos' stage identity, barrier geometry/collision representation, coordinate space, and stage lifecycle. Derive both proximity bands from verified world-space data.
3. Design a one-shot cinematic state machine with explicit states (armed, trigger accepted, choreography, fade-out, destination visual, fade-in, cleanup). Add guards against retriggering, pause, match end, character swaps, and invalid stage state.
4. Investigate whether the Sky asset can be loaded/drawn as a separate visual scene while Yermos remains the active simulation stage. Do not call the normal stage-swap teardown for this.
5. Reuse existing animation/effect/camera systems only after tracing their task ownership and cleanup. Keep visual-only effects separate from hit/damage resolution.
6. Implement in small commits and run the repository's Android CI workflow after each coherent stage. CI success is compile/integration evidence, not proof of in-game behavior; the final trigger and transition still require a real gameplay test.

## Not yet established

- The exact stage ID/name and barrier representation for the Yermos asset in this branch.
- The exact hit-resolution function/callback that best exposes confirmed physical contact without changing gameplay.
- The Sky asset's current repository path and a safe independent visual-loading/rendering route.
- The intended exact distance thresholds for the two valid bands. These must be calibrated against the actual barrier geometry rather than guessed from fighter radius.

No gameplay source files were changed during this investigation. This commit adds only this architecture note.
