# Cinematic Stage Transition — standalone system specification

Status: architecture draft; no gameplay implementation yet.
Branch: `yermos-map-rework`
Scope: universal support for compatible active stages. Yermos is the first validation stage only.

## 1. Core decision

Build this feature as a new, self-contained cinematic system from zero. It must not reuse, call, extend, or alter the game's native stage-transition flow. The native transition remains untouched and continues to own ordinary stage changes.

The new system owns only the special physical-hit-to-cinematic sequence. It must not take over stage selection, normal map loading, or ordinary battle transitions.

## 2. Hard isolation rules

- Do not call `BtlStage_RequestChange()`, `BtlLoad_RequestStageChange()`, `BtlLoad_BeginStageSwap()`, `BtlLoad_EndStageSwap()`, or `BtlLoad_StepStageChange()` from this feature.
- Do not modify the native transition's conditions, state, callbacks, resources, or lifecycle.
- Do not add Sky to `stages/maps.txt`, the stage grid, or any selectable/playable stage manifest.
- Do not initialize Sky with `StgModel_InitStage()` or `BtlStage_Init()`; those operate on global active-stage state.
- Do not change damage, health, hitboxes, hit reactions, normal movement, or the ordinary battle simulation to produce the cinematic.
- Any shared engine utility considered for reuse (for example, a fade primitive or camera/effect facility) must be proven not to invoke or mutate the native stage-transition lifecycle. Shared low-level rendering utilities are not permission to share transition state.

## 3. New system boundaries

The new subsystem should have its own namespace, state, and lifecycle. Proposed conceptual modules:

1. **CinematicTrigger** — receives a confirmed eligible physical-hit event and requests a trigger evaluation.
2. **BarrierQuery** — queries the active stage's already-loaded collision geometry at a safe update point; copies transient query results immediately.
3. **TriggerPolicy** — combines hit classification, eligible-barrier classification, proximity band, wall-contact rejection, and one-shot guards.
4. **CinematicSequence** — owns choreography timing, character animation requests, camera framing, and visual effects.
5. **CinematicVisualScene** — presents Sky through a separately researched render-only path, without replacing the active battle stage or its collision/navigation state.
6. **CinematicExit** — restores temporary camera/visual/control state and returns cleanly to ordinary battle flow without requesting a native stage change.

These are logical boundaries, not a claim that source files or APIs already exist. Names and file placement should be finalized after repository structure review.

## 4. Trigger contract

A trigger is accepted only when all conditions are true:

- The event is a confirmed successful physical fighter hit, after the engine's hit/trade checks.
- The attack is classified as an allowed physical strike; ki projectiles and effect/projectile collision routes are excluded.
- The active stage is ready and its collision query can safely run.
- The hit occurs within the configured valid proximity band of an eligible cinematic barrier.
- The fighter is near the barrier but is not already touching, embedded in, or being pushed out of it.
- The cinematic state machine is idle/armed and all match-state guards pass.

A failed condition must leave normal gameplay unchanged. Trigger evaluation itself must not apply damage, alter hit records, or force a reaction.

## 5. Universal stage and barrier policy

The shared detector must not depend on Yermos IDs, names, filenames, fixed world coordinates, or Yermos-specific distance constants.

Use the active stage's loaded collision geometry as the source of spatial truth. The existing segment-trace facility is a candidate data source, but its shared mutable query state means calls must occur at a safe update point and results must be copied immediately.

A solid polygon is not automatically a cinematic barrier. The system still needs a reliable way to distinguish eligible barrier geometry from ordinary arena walls, boundaries, props, and destructible objects. If generic geometry classification is insufficient, use optional data-driven per-stage metadata/configuration while keeping the trigger algorithm shared and stage-agnostic.

Validate on Yermos first, then on at least one other compatible stage. Do not claim universal support based only on Yermos.

## 6. Cinematic sequence contract

The intended high-level sequence is:

1. Accept one valid trigger.
2. Run the agreed physical-hit choreography without changing normal damage semantics.
3. Play the visual knockdown/fall beat.
4. Apply the cinematic fade/occlusion.
5. Present the Sky cinematic visual scene using a safe render-only implementation.
6. Continue the cinematic beat in that visual scene.
7. Close the cinematic visual scene and restore camera, presentation, and battle control state.
8. Return to normal battle flow without invoking the native stage-transition system.

Exact timing, animation assets, camera values, fade ownership, and render-only Sky loading remain implementation research items; do not invent APIs or assume the asset is already renderable.

## 7. Independent state machine

The new subsystem must own a private state machine, conceptually:

- `DISABLED`
- `ARMED`
- `TRIGGER_PENDING`
- `CHOREOGRAPHY`
- `KNOCKDOWN`
- `FADE_OUT`
- `SKY_PRESENTATION`
- `FADE_IN_OR_REVEAL`
- `CLEANUP`
- `COOLDOWN`

Transitions must be explicit and guarded. A match end, pause, invalid fighter, stage unload, failed visual-scene setup, or other interruption must route through cleanup. No state or flag from the native stage-transition controller may be borrowed.

## 8. Implementation sequence

1. Inspect repository conventions and choose isolated source/header locations for the new subsystem.
2. Map the confirmed physical-hit event and classify eligible physical attacks without modifying hit resolution.
3. Build a read-only-in-intent barrier query adapter around the active-stage collision API, respecting its shared query globals and safe-call timing.
4. Define the eligible-barrier policy and runtime-derived proximity bands; add diagnostics before enabling the trigger.
5. Implement and test the independent state machine with the visual scene stubbed out.
6. Research and implement a render-only Sky path that does not initialize or replace the active BtlStage.
7. Integrate choreography, camera, fade, and cleanup one piece at a time.
8. Validate Yermos, then another compatible stage; run Android CI and conduct real in-game tests.

## 9. Acceptance criteria

- Ordinary native map transitions behave exactly as before.
- The cinematic system never invokes the native stage-transition functions.
- The trigger is physical-hit-only and rejects ki/projectile hits.
- A hit near an eligible barrier can trigger; a hit while already touching the barrier cannot.
- Normal damage, health, hitboxes, and battle behavior remain unchanged.
- Sky is never selectable or playable and does not replace active stage collision/navigation.
- The sequence is one-shot, interruption-safe, and restores normal battle control.
- The detector is validated on more than one compatible stage.

## 10. Current blockers

- Exact physical-hit event classification and safe notification point still require source-level verification.
- Generic eligible-barrier classification is not solved.
- Runtime proximity sampling and thresholds require live geometry validation.
- A separate render-only Sky loading/drawing path has not yet been found.
- Fade/camera/effect utilities must be audited for hidden coupling to native transition state before reuse.

No gameplay source files are changed by this specification.