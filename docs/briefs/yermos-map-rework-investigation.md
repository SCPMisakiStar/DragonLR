# Yermos map-change rework — architecture investigation

Branch: `yermos-map-rework`  
Base: `Optimization`  
Investigation baseline: `bfdbcea313507b77d57bb99a2b496cf8c850c6a2`

This note records verified engine behavior before implementing the cinematic map-change feature. It deliberately does not copy code from the retired `yermos-pilot` branch.

## Scope and invariants

- Rebuild a stage-agnostic cinematic map-change system. Yermos is only the first validation stage because it is first in the stage list; it is not the feature's scope.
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
2. Trace the active stage's barrier geometry/collision representation, coordinate space, and stage lifecycle. Derive proximity bands from verified runtime geometry; do not hard-code Yermos-specific IDs, names, coordinates, or thresholds.
3. Design a one-shot cinematic state machine with explicit states (armed, trigger accepted, choreography, fade-out, destination visual, fade-in, cleanup). Add guards against retriggering, pause, match end, character swaps, and invalid stage state.
4. Investigate whether the Sky asset can be loaded/drawn as a separate visual scene while Yermos remains the active simulation stage. Do not call the normal stage-swap teardown for this.
5. Reuse existing animation/effect/camera systems only after tracing their task ownership and cleanup. Keep visual-only effects separate from hit/damage resolution.
6. Implement in small commits and run the repository's Android CI workflow after each coherent stage. CI success is compile/integration evidence, not proof of in-game behavior; the final trigger and transition still require a real gameplay test.

## Not yet established

- A robust, stage-agnostic method to distinguish intended cinematic barriers from ordinary arena walls and other solid geometry.
- The exact hit-resolution function/callback that best exposes confirmed physical contact without changing gameplay.
- The Sky asset's current repository path and a safe independent visual-loading/rendering route.
- The intended exact distance thresholds for the two valid bands. These must be calibrated against the actual barrier geometry rather than guessed from fighter radius.

No gameplay source files were changed during this investigation. This commit adds only this architecture note.


## Second pass: confirmed hit path and real stage collision

### 6. Best candidate hook for a confirmed fighter strike

The frame contract in `include/battle/btl_char_hit.h` and implementation in `src/battle/btl_char_hit.c` establish this sequence:

1. `BtlHit_TestHit()` runs after the fighter's model hit volumes are prepared. It requires either active fighter hit volumes (`work->unk18020 & 0x0F000000`) or the fighter's proximity-contact flag.
2. It checks void, dodge, armour, repel, guard, and throw-break conditions.
3. Only if those checks do not consume the hit does it assign `chr->status.target`.
4. `BtlHit_ResolveTrades()` removes losing or equal-priority simultaneous hits.
5. `BtlHit_ApplyHit()` processes only a remaining non-negative target.

This makes `BtlHit_ApplyHit()`, after its target/trade checks and before the normal damage application, the strongest candidate for a one-shot cinematic notification. The notification must not call `BtlMember_Damage`, modify the reaction, or alter the hit record.

### 7. Ki/projectile contact is a separate route

The effect collision frame is `EftDet_Update()` in `src/battle/eft_det_a.c`. Its separate passes include stage and fighter checks; `EftDet_HitFighter()` routes a projectile/effect hit through `BtlColl_TryGuard()` or `BtlColl_Hit()`. This is distinct from the fighter model-hit-volume path in `BtlHit_TestHit()` / `BtlHit_ApplyHit()`.

That distinction provides a defensible first filter against ordinary ki projectiles: the Yermos cinematic trigger should subscribe only to the fighter-hit path, not the generic `EftHit` / `EftDet` records. Special rush/throw actions still need classification against their actual attack records before the final trigger is written.

### 8. The stage collision system exposes real polygons and hit positions

A candidate barrier on any compatible active stage should be measured against that stage's loaded collision mesh, not approximated from the fighter radius.

Verified in `src/battle/eft_det_b.c` and `include/battle/eft_det_b.h`:

- Each stage zone owns a static collision mesh plus collision meshes for destructible objects.
- `StgCol_TraceSegment()` traces a segment through the actual stage zones and stores the nearest solid polygon hit, its position, and its plane.
- `StgColPoly.nrm` stores the polygon plane normal and distance.
- Polygons marked `STGCOL_POLY_NO_SOLID` are skipped by the solid collision query.
- Fighter stage-contact word bit `STGCOL_HIT_WALL` (0x20) is raised when the body sphere is pushed out of stage geometry; the polygon that caused the push is stored in the contact block.

The zone rectangles in `StgZone` are culling/path-finding regions, not the barrier itself. The stage's radius is a broad circular clamp, not a measurement of the barrier. A stage-agnostic proximity test can use segment traces and polygon normals to find candidate wall geometry and calculate fighter-to-wall distance; it must also reject a fighter already in wall contact. Exact sampling direction, height, and distance bands must be calibrated from the active stage's runtime geometry.

### 9. Stage loading is global, so a second BtlStage cannot safely be initialized

`StgModel_InitStage()` in `src/battle/stg_d_b.c` calls `BtlStage_Init(stage, stage)`. `BtlStage_Init()` in `src/battle/stg_a.c` assigns the global `gBtlStage`, relocates the stage data, calls `ColMesh_SetBase()`, binds the stage data and paths, binds animations, initializes rigid bodies, and resets the stage.

The render path `StgModel_Draw()` uses the current stage-model globals. Therefore simply loading Sky through `StgModel_InitStage()` / `BtlStage_Init()` would replace global stage and collision state, not create an independent visual layer. A safe Sky renderer requires a genuinely separate visual context or a dedicated render-only loader; neither has been established in the current source. Do not initialize Sky as a second live BtlStage.

### 10. Existing stage-to-stage transition target is data-driven and not Sky-specific

`BtlStage_RequestChange()` calls `BtlLoad_RequestStageChange(BtlStage_GetChangeTarget())`. The latter reads the loaded stage's `changeKind`: kind 1 maps to stage id `0xF`, kind 2 maps to stage id `3`, otherwise no target. This is the stock battle stage-change mechanism and still invokes the destructive stage replacement lifecycle documented above. It is not a safe way to present Sky as a cinematic-only visual.

## Asset evidence and remaining prerequisite

The user's Library contains `Sky.unk` (2,667,456 bytes). The 2026-12-09 Android session log reports `recurso cinematográfico Sky.unk instalado`; this confirms installation was logged, not that the file was loaded or rendered. No Yermos stage model/collision file was found in the repository tree or the available Library file listing. Yermos is therefore still represented only by the user's installed game data, which this repository inspection cannot read.

Do not ask the user to extract or upload Yermos' internal game files: the user has clarified that those resources are not directly accessible. The next viable route is to inspect the already-loaded Yermos geometry through the engine's runtime collision API. Until the game is running and candidate barrier polygons can be observed through that API on each validation stage, barrier classification, sampling height, and distance bands remain uncalibrated.

## Current implementation decision

- Keep the trigger on the confirmed fighter-hit path, after trade resolution.
- Use the stage collision mesh for barrier-distance measurement; reject actual wall-contact frames.
- Keep Sky out of the added-stage manifest and do not call the global stage initializer for Sky.
- Do not change gameplay source yet: the Yermos collision data and a safe independent Sky render path are still unresolved. This is an intentional stop before speculative code.


## Third pass: runtime collision access without extracting Yermos

### 11. The active stage geometry can be queried in memory

A closer read of `src/battle/eft_det_b.c`, `include/battle/eft_det_b.h`, and `src/battle/stg_a.c` confirms that the segment-trace API does not require a caller to open or parse the stage asset:

- `StgCol_TraceSegment(StgColSeg *seg)` first checks `BtlStage_IsReady()`, then finds the zones containing the segment endpoints using `BtlStage_FindZoneNear()`.
- It walks the active `gBtlStage->zones` graph, queries each zone's already-bound static mesh and active destructible-object meshes, and tests their solid triangles.
- On a hit it fills `gStgColHit` with the hit position, polygon header, and destructible-object index (`-1` for static geometry). `StgCol_GetHit()` returns that result block; `StgCol_GetHitPos()` returns the position.
- `StgColPoly.nrm` supplies the plane normal and plane distance, while the polygon's vertices can be retrieved through the collision-mesh helpers inside the existing collision implementation.

This is the key correction to the previous asset prerequisite: **Yermos' internal file does not need to be extracted for the detector to query its collision after the game has loaded Yermos.** The runtime already has the bound collision mesh. The detector can operate against that live data, provided it runs only while the active stage is ready.

### 12. Runtime query constraints

The API is usable, but not a pure read-only isolated query:

- `StgCol_TraceSegment()` clears and writes shared globals `gStgColHit` and `gStgColCtx`.
- It clears per-zone traversal marks and updates global zone-visit/miss counters.
- It sets the global collision query mode to “all”.
- The result is therefore transient and shared. A caller must copy the hit position, plane, and object index immediately before another stage query can overwrite them.
- The call must be placed at a safe point in the battle update, not recursively inside another collision callback or while another system is in the middle of a stage trace.
- A miss is meaningful only if `BtlStage_IsReady()` was true; otherwise the API returns 0 without a valid geometric conclusion.

The trace reports the nearest solid polygon intersected by the supplied segment, not an abstract “barrier” classification. The detector still needs to classify candidate wall planes using their normals and local geometry, sample at a consistent fighter-relative height, and distinguish an intended cinematic barrier from ordinary arena walls or destructible props on any supported stage.

### 13. Updated detector design

The most defensible implementation sequence is now:

1. At the selected cinematic trigger point, verify that the active stage is ready. Do not gate the feature on a Yermos stage ID or name. Stage identity may be used only for optional diagnostics or stage-specific configuration if later proven necessary.
2. Build short, fighter-relative segments aimed toward the nearby stage geometry. Query with `StgCol_TraceSegment()`; immediately copy the returned hit data.
3. Reject misses, non-wall planes, destructible-object hits unless explicitly intended, and any frame where the fighter's stage-contact state says it is already touching the wall.
4. Use the hit point and plane to compute signed/shortest distance and determine whether the fighter is in the intended near-but-not-contacting band. Keep thresholds derived/configurable per stage geometry until validated in live runtime; do not use Yermos-specific constants.
5. Combine that geometric gate with the confirmed physical-hit event after trade resolution. Do not trigger from the projectile/effect collision path.
6. Add a short debounce/cooldown and a one-shot cinematic state guard so multiple traces or repeated hit frames cannot start duplicate sequences.

The query direction and number of samples should be kept small and deterministic. A single trace can miss a wall if its segment does not cross the polygon; multiple samples around the fighter's body height may be needed, but their count and offsets must be selected from actual in-game measurements, not invented constants.

### 14. Remaining blockers, narrowed

- Validate the detector on Yermos first, then on additional compatible stages. Stage identity must not be a required activation gate.
- Confirm that intended barriers are represented by solid polygons in each active collision mesh and distinguish them from ordinary arena geometry and destructible props.
- Measure or derive valid proximity bands and sampling height from each stage's runtime geometry, without hard-coded Yermos coordinates or thresholds.
- Establish a separate render-only Sky loading/drawing path. The global `BtlStage_Init()` path remains disallowed because it replaces the active stage state.

No gameplay code has been changed in this pass. This update records a runtime-only route to inspect Yermos collision without requesting inaccessible game files.


## 15. Scope correction: universal stage support

The feature is **not exclusive to Yermos**. Yermos is the first test environment only because it is first in the stage list. The intended implementation is a reusable cinematic trigger that can operate on any compatible active stage.

Architecture rules:

- Never require a Yermos stage ID, internal name, asset filename, fixed coordinates, or Yermos-specific distance constants to activate the mechanic.
- Query the collision geometry already loaded for the active stage. Derive candidate wall planes, distances, and sampling positions from runtime geometry and fighter-relative measurements.
- Do not treat every solid wall as a cinematic barrier. A general classification rule is still required to distinguish designated/eligible barrier geometry from ordinary arena boundaries, props, and destructible objects. If the engine cannot identify this distinction generically, use an explicit per-stage configuration/metadata layer as an optional data-driven extension—not a Yermos-only code path.
- Keep stage-specific exceptions or tuning data separate from the shared trigger logic. The shared logic must remain stage-agnostic.
- Validate first on Yermos, then on at least one other compatible stage before claiming the system is universal. A successful Yermos test alone proves only the first integration case.
- Preserve the existing invariants: trigger only from a confirmed qualifying physical fighter hit near, but not while touching, an eligible barrier; exclude ki/projectile hits; do not modify normal damage, health, hitboxes, or battle behavior; and keep Sky cinematic-only through a separate render-only path.

This section supersedes earlier investigation wording that treated locating Yermos' stage ID or measuring only Yermos geometry as prerequisites for the feature itself. Those details may assist first-stage debugging, but they must not become activation requirements or constrain the architecture. The active-stage collision query findings above remain applicable as the proposed generic geometry access path.

The branch name `yermos-map-rework` is retained as the current working-branch label; it does not define the feature's supported stage scope.


## Architecture handoff: standalone implementation is authoritative

This file is retained as historical engine research only. It is not the implementation specification. The authoritative design for new work is `docs/briefs/cinematic-stage-transition-architecture.md`.

The cinematic feature must now be implemented as a new independent subsystem from zero. It must not call, reuse, extend, or modify the native stage-transition controller or its lifecycle. The native transition remains unchanged. Existing findings in this investigation may be used only as low-level technical evidence after each candidate API is checked for hidden coupling; in particular, the ordinary stage-swap functions and global stage initializer remain prohibited for the cinematic path.

Do not treat earlier mentions of adapting/reusing the native transition flow as implementation direction. Any shared low-level utility (fade, camera, effects) requires an isolation audit before use. Sky still requires a separate render-only path.
