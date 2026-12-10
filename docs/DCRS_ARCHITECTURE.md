# DragonLR Cinematic Rift System (DCRS)

## Purpose

DCRS is a new, independent cinematic stage-transition mechanic for DragonLR. It is inspired by the intended presentation of the earlier experiment, but it is a separate implementation with its own lifecycle, state, trigger policy, choreography, and resource ownership.

## Non-negotiable boundaries

- Do not modify, call, or depend on the previous experimental transition mechanic.
- Do not invoke the game's native stage-transition request or loader/swap sequence.
- Do not change normal hit damage, hitboxes, collision, or ordinary fighter reactions to create the cinematic.
- Sky is a cinematic-only passage space. It is not a selectable or playable battle stage.
- Keep all DCRS runtime state private to DCRS; do not store its state in the previous mechanic.
- Yermos is the first validation stage, but its original game data must not be extracted or altered.

## Initial gameplay contract

The planned trigger is a confirmed strong physical melee hit while the defender is near, but not already touching, a stage boundary. Ki projectiles and ranged attacks are excluded. The trigger must be rejected if the hit is not confirmed, either fighter is in an incompatible state, or a cinematic is already active.

Once accepted, DCRS owns the cinematic sequence and its cleanup. Visual effects may be reused only as presentation; they must not apply additional damage or gameplay hit detection. The camera should frame both fighters from a slightly distant side view.

## Proposed lifecycle

1. **Idle** — no cinematic is active.
2. **Candidate** — observe a qualifying physical hit and validate boundary proximity.
3. **Lock** — snapshot participants and relevant stage context; prevent duplicate activation.
4. **Presentation** — run the impact and transition choreography without additional damage.
5. **Sky passage** — present the fighters in the dedicated cinematic-only Sky space.
6. **Destination handoff** — DCRS selects and loads the destination using its own implementation, not the native stage-transition mechanic.
7. **Arrival** — continue the cinematic in the destination stage.
8. **Restore** — restore camera, fighter control, and owned resources; return to Idle.

Failure or cancellation from any active state must converge on a safe cleanup path.

## Technical constraints discovered in the repository

- The battle stage is represented through global active-stage state (gBtlStage). The normal stage initialization path relocates and binds stage data, initializes model animations and rigid bodies, and resets the active stage.
- The existing stage model draw path reads the active stage's model, visibility, and texture state. It also advances texture animation while drawing. Therefore, simply calling the existing stage initialization or draw path for Sky would risk replacing or mutating the live battle stage.
- The DCRS implementation must establish an isolated resource/rendering strategy before attempting to display a second stage. It must not call the native stage swap functions as a shortcut.
- The repository build generator only links C files named by C subsegments in config/SLUS_216.78.yaml. Any new runtime C module must be deliberately added to the build layout and symbol/link configuration as required.
- The Android workflow currently runs on pushes to main and Optimization, or by manual dispatch. A push to the DCRS branch alone will not automatically run that workflow.

## Sky asset status

The authorized Sky asset is now present at `gamedata/cinematics/sky/sky.unk` on `dcrs-independent` (2,667,456 bytes; blob `db4def9fb3b28d19e298f8a1dfd87367483e1594`). Its path is outside the stage folder scanned by the selectable-stage registry. The file's internal format and renderability have not yet been validated. Do not substitute a playable-stage registration.

## Implementation phases

1. **Repository integration map** — identify safe battle update/draw hooks, fighter hit-confirmation data, camera ownership, resource-loading interfaces, and the build/link layout.
2. **DCRS skeleton** — add a private controller and explicit state machine with safe initialization, update, cancellation, and cleanup. No stage switching yet.
3. **Trigger validation** — connect only confirmed strong physical melee hits and boundary proximity; test rejection cases.
4. **Cinematic presentation** — camera, hit reaction presentation, and visual-only effects.
5. **Sky rendering** — implement and validate an isolated cinematic resource/render path using the authorized Sky asset.
6. **Independent destination handoff** — implement DCRS-owned destination loading and arrival, with failure recovery.
7. **Regression and device validation** — verify normal combat, existing transitions, cleanup, and Android builds.

## Safety rule for implementation

Do not implement a phase by bypassing an unresolved dependency from a later phase. In particular, do not fake Sky by registering it as a playable stage, and do not fake a custom handoff by invoking the game's native stage-transition system.


## Repository investigation — confirmed integration points

### Confirmed hit event

- `BtlChars_UpdateMain()` runs the fighter simulation and calls `BtlChars_UpdateCollision()` before returning.
- `BtlChars_UpdateCollision()` calls `BtlColl_Update()` only when neither fighter is frozen; otherwise it only updates frozen collision state.
- The fighter melee-hit pipeline has a useful confirmed-contact record: `HitChr.status.target`. The hit resolver first sets a pending target, then `BtlHit_ResolveTrades()` removes the target on equal-priority trades, and `BtlHit_ApplyHit()` returns immediately if the target is negative. This means DCRS should observe only a surviving target after the collision resolver, not raw hitbox overlap or a pre-resolution candidate.
- The same fighter hit structure exposes the attack id, attack flags, damage/reaction parameters and defender reaction record. These need to be inspected together to distinguish a qualifying strong physical strike from guards, evades, non-flinch contacts and non-qualifying attacks. Do not use a guessed numeric damage threshold until the attack-record scale is validated.
- Projectile/energy hits use a separate collision record with `BTL_HIT_BLAST`; fighter technique strikes use `BTL_HIT_TECH`. DCRS's first trigger path should be sourced from the fighter melee-hit result, not the blast record.
- A safe initial observation point is immediately after `BtlChars_UpdateMain()` returns in `Battle_Update()`, with a DCRS hook that only snapshots a confirmed event and does not alter the hit pipeline. The exact point must be validated against the complete collision call order before implementation.

### Boundary detection

- The active stage exposes a cylindrical horizontal limit through `BtlStage_GetInnerRadius()`, plus vertical top and bottom limits. The inner radius is the stage bounds radius minus 100 units; it is a gameplay clamp, not a per-wall distance query.
- `BtlCam_TraceStage()` performs a segment/sphere trace against stage collision geometry via `StgCol_TraceSphere()`, using nearby stage zones. This is a more promising geometry-aware primitive for estimating proximity to a physical barrier than treating the radius clamp as the wall itself.
- DCRS must probe a short distance outward from the defender's position and require a valid collision hit within a configured near-boundary window. It must not trigger merely because the fighter is touching or penetrating the boundary. The camera helper's fixed 2-unit trace radius and camera-oriented semantics must be accounted for; it should not be adopted as-is without validating scale and query side effects.

### Runtime integration

- `Battle_Update()` calls `BtlChars_UpdateMain()` before the effect scene, stage update and camera update. DCRS can observe the completed fighter collision result at this boundary, then update its own state later in the frame.
- Camera views are rebuilt every frame by `BtlCam_UpdateView()`, and scripted/demo camera overrides are resolved in `BtlCam_UpdateOverride()`. A DCRS camera therefore needs an explicit ownership/priority strategy rather than simply writing a view once.
- No DCRS gameplay code has been added yet. These are research findings, not a tested integration.

### Sky asset placement

- Do not put Sky in `stages/` or `gamedata/stages/`: `PortStages_Init()` scans every `.unk` in that directory and registers it as an extra selectable stage.
- The intended isolated asset path for DCRS is `gamedata/cinematics/sky/sky.unk`. This path is not currently registered by the stage menu. A DCRS-specific loader will need to read it explicitly.
- The repository currently has no Sky asset in any branch checked during this investigation. The binary is needed before the isolated Sky resource loader and rendering path can be implemented and validated.


## Repository investigation — Sky file and loading boundary

### Asset registration and path

- Verified on the current branch: `gamedata/cinematics/sky/sky.unk` exists, is 2,667,456 bytes, and has blob SHA `db4def9fb3b28d19e298f8a1dfd87367483e1594`.
- `PortStages_Init()` obtains its external-stage directory through `PortExtras_Dir("stages", "BT3_STAGES", ...)` and scans that directory for `.unk` files. The separate `gamedata/cinematics/sky/` path is not scanned by that registration routine. Keep Sky there; do not add a manifest entry.
- The standard battle-stage loader does not load arbitrary cinematic paths. It requests a numeric game file id through `File_Request3()`, allocates the active battle stage buffer, and eventually binds that buffer as the global active stage.
- The port's host-file cache exposes `Port_FileSize(rel)` and `Port_FileReadAt(rel, offset, buf, bytes)`. These resolve a relative path under the data root (including the usual mod/original lookup) and read bytes from a cached host file. They are low-level byte access, not a `.unk` parser or renderer. A DCRS-specific wrapper could be researched around them, but it must validate sizes, short reads, alignment, lifetime, and cleanup; it must not feed Sky into the live battle-stage buffer.
- `ADXF_Open()` is not a suitable generic Sky loader: it maps names to the disc data path `disc/DATA/` and applies archive-oriented handling. Do not route the cinematic file through the stage manifest or pretend it is an archive entry.

### Why the normal stage path cannot be reused

- `BtlStage_Init(stage, arg)` assigns the global `gBtlStage`, relocates the supplied stage data, binds its sections, binds stage model animations, initializes stage rigid bodies, and resets destructible objects and animation state.
- `BtlStage_Term()` tears down stage rigid bodies and clears the global stage pointer and model animation bindings.
- `BtlStage_Update()` advances active-stage timers, destructible objects, and model animations. Stage readers and renderers access global active-stage state.
- Therefore, initializing Sky through `BtlStage_Init()`, `StgModel_InitStage()`, or the normal battle loader would not create an independent second scene: it would mutate or replace systems owned by the live arena. This is explicitly prohibited for DCRS.
- A valid render-only implementation still needs source-level research into the `.unk` layout, relocation tables, model/texture references, draw packet construction, and the lifetime of any texture/animation state. No safe independent renderer has been established yet.

### Current result

The asset is correctly placed and isolated from playable-stage discovery. The repository provides a possible low-level file-byte access route, but it does not currently expose a confirmed independent `.unk` scene loader. No runtime source code has been changed and no Sky load/render test has been run.

### Additional renderer findings

- `StgModel_Draw()` reads the active stage through the global `gBtlStage` for its model, visibility tree, material groups, animated objects, and debris. Its helper functions also read that same global rather than accepting an independent stage context.
- The draw path advances animated material texture frames while drawing visible meshes. Therefore, rendering Sky by temporarily swapping `gBtlStage` around the existing draw call would still introduce global-state hazards and would not establish independent animation ownership.
- `StgModel_Cull()` also reads the active global stage and writes its visibility buffer. A second scene would need separate culling/visibility state as well as separate model and texture state.
- This narrows the safe options to a genuinely context-based renderer (refactor or parallel draw path that accepts an explicit cinematic-stage context) or a separately rendered/preprocessed representation. Neither has been implemented or validated; do not use a temporary global-pointer swap as a shortcut.

## Finalized cinematic gameplay specification

### Main cinematic sequence

1. A qualifying hit sends the defender (PJ2) toward the arena boundary.
2. The boundary breaks in slow motion; playback returns to normal speed as PJ2 is launched upward through the opening.
3. The camera returns to PJ1. PJ1 sees the opening, flies through it, and pursues PJ2.
4. Camera switches to PJ2's perspective: the arena recedes while PJ1 approaches.
5. Near the encounter, camera moves to a slightly distant lateral view showing both fighters. PJ2 decelerates and PJ1 catches up.
6. The aerial interaction begins.
7. After the interaction resolves, the winning or draw branch plays.
8. The losing fighter (or both fighters in a draw) falls toward the selected destination.
9. Camera follows the fall, then returns to the normal battle framing with the winner airborne and loser grounded, or both fighters grounded and downed in a draw.

### Shared-sequence aerial QTE

- The QTE has a fixed sequence length (the exact count is a tuning value to define before UI implementation).
- Generate the random sequence exactly once per encounter.
- Both players receive the exact same buttons in the exact same order; never generate separate sequences per player.
- Each correct input awards one hit/point to that player.
- An incorrect input awards zero and does not subtract previously earned points.
- Compare both players' correct-input totals when the shared sequence ends.
- Highest total wins. Equal totals resolve as a draw.
- The QTE must evaluate both players against the same sequence and equivalent timing windows; do not bias either side by evaluation order.

### Winner branch

1. Winner performs the decisive cinematic kick.
2. The kick launches the loser and applies the explicitly intended gameplay health reduction.
3. Winner gets a follow-up sequence of up to three interactive strikes.
4. If a strike is missed, the follow-up ends and the loser falls.
5. If all three are completed, play the full follow-up choreography before the fall.
6. Resolve the destination and continue with the loser falling into it; return to battle with winner airborne and loser grounded.

The exact damage policy for the three follow-up strikes remains unspecified. Do not assume they apply damage until explicitly decided.

### Draw branch

- Do not play the winner's kick or the three-strike follow-up.
- Both fighters perform a simultaneous punch/clash.
- Both are launched/fall toward the destination.
- Both land grounded and in a downed state; resume battle with both grounded.

### Implementation invariants

- The QTE sequence is generated once and shared; the per-player score counters are independent.
- Errors never subtract score.
- The draw is a first-class result, not a winner fallback.
- Cinematic-only animation and visual effects must not accidentally invoke damage or hit detection.
- Only the explicitly specified winner's decisive kick is currently authorized to reduce health; three follow-up strike damage remains undecided.
- Keep the original native stage transition and the previous experimental transition untouched.
- Sky remains a cinematic-only passage; never register it as a playable stage.

## Development status

- Specification: finalized through the shared aerial QTE and winner/draw outcomes.
- Repository integration research: in progress.
- Runtime implementation: not yet started. The source build uses a fixed matching-code segment layout; adding a C module requires a verified link/injection strategy rather than simply adding a source file or changing the battle loop.
- First runtime milestone: isolated DCRS controller/state machine and deterministic shared-sequence QTE logic, with no stage handoff or Sky rendering until their separate dependencies are validated.

### QTE input integration findings

- `BtlChars_UpdateInput()` runs before `BtlChars_UpdateMain()` and calls `BtlInput_Update()` for each fighter. This is the frame stage where remapped, replay-aware per-fighter button state becomes available.
- `BtlCharInput` exposes `pressed` (newly pressed battle-button bits) and `held`. The battle-button bits already account for the user's key configuration; DCRS should consume this normalized input rather than raw pad bits.
- CPU fighters use the injected-input path, which is also converted into the same `BtlCharInput` record. This offers one consistent input representation for human and CPU participants.
- `BtlInput_IsPressed(chr, mask)` is already used by the fighter manager and may be a safer accessor than reading structure fields directly; its exact semantics and callable signature must be confirmed before use.
- The shared QTE sequence should map to normalized battle actions, not hard-coded physical controller labels, so customized controls remain valid.
- This identifies a candidate input observation point, not a finished integration. Input must be captured before cinematic control changes or freezes can make normal fighter input neutral/stale. The eventual controller must define whether the QTE runs through the ordinary per-frame input pipeline or a dedicated raw-input capture path.


## Repository investigation — original aerial teleport-and-strike clash

### Confirmed mechanic

The original game already contains the aerial vanish/reappear exchange that DCRS needs to reuse. It is the **Clash C** sequence, implemented by:

- `src/battle/btl_char_hit.c` — `BtlHit_CheckClash()` detects the clash condition and raises fighter flag `0x62` on both fighters for a mixed clash (flags `0x47/0x48`); it also applies the initial hit-stop and clash effects.
- `src/battle/btl_char_action.c` — `BtlAct_CheckForced()` converts flag `0x62` into action request `0xFB`.
- `src/battle/btl_act_e.c` — action `0xFB` (`BtlAct_ClashVanishHandler`) plays the vanish animation and requests action `0xFC`; action `0xFC` (`BtlAct_ClashExchangeHandler`) handles each aerial exchange, its input window, strike animation, and result flags.
- `src/battle/btl_char_flag_clash.c` — `BtlClash_Update()` detects both fighters in action `0xFB` and starts Clash C state 9; `BtlClash_UpdateC()` manages path selection, camera cuts, exchange count, and winner/loser flags.
- `src/battle/btl_char_mgr.c` — the normal fighter-manager frame loop calls `BtlClash_Update()` after the fighter passes and collision update. DCRS should let this normal owner advance the sequence; it should not call the update function itself.

### How the built-in sequence behaves

1. Both fighters enter action `0xFB`, which plays vanish animation `0xF6`. After the animation completes, the action advances to `0xFC`.
2. Each action `0xFC` exchange chooses one of four normalized battle-button inputs. The choice is stored once in shared roster state `gBtlChars->clashC.pick`, so both fighters are evaluated against the same selected input for that exchange.
3. The fighters perform alternating strike animations (`0x4C`, `0x3B`, `0x4F`, `0x40`) and request placement on a stage path. The clash controller chooses stage paths/points and updates the camera to follow the path.
4. The input window uses `BtlInput_IsPressed()`, not raw pad reads. The expected bit is `0x08000000 << pick`, within the `0x78000000` input group.
5. When both fighters reach the exchange marker, the controller advances the exchange and chooses the next shared button/path point. It uses each fighter's recorded input frame and the clash counters to decide who receives credit.
6. Once at least seven exchanges have occurred and the counters differ, the controller raises `0xC7` on the winner and `0xC8` on the loser. The winner enters animation `0x175`; the loser enters animation `0x176`.

### Important differences from the DCRS design contract

- **There is no discovered standalone script/GSC command that starts Clash C.** The native entry path is event-driven: both fighters receive flag `0x62`, their ordinary forced-action processing requests `0xFB`, and the normal `BtlClash_Update()` detects both `0xFB` actions and starts state 9. A DCRS-owned start wrapper could request this through the same fighter flags/actions, but it must be validated in runtime before being treated as a safe callable interface.
- The ordinary flag `0x62` is normally raised by a mixed `0x47/0x48` clash in collision processing. DCRS must only synthesize this entry condition after its cinematic setup is complete and after verifying that both fighters are in compatible states. Do not synthesize the collision itself or call the clash updater directly.
- The built-in mechanic does **not** have a fixed seven-input hard stop or a native draw result. Seven exchanges are the earliest point at which a non-tied counter can resolve; if the counters remain equal, it continues selecting exchanges until they differ or the sequence is interrupted.
- The two players share the same button choice for each exchange, but the existing credit logic is not a symmetric independent-score comparison: at the exchange marker it credits one fighter according to the recorded input-frame values. DCRS must preserve this behavior if it reuses the mechanic unchanged.
- The loser animation `0x176` applies health damage at its halfway point using the opponent's clash counter multiplied by 600. Therefore, Clash C is not purely visual and its native result includes gameplay damage. This is separate from the later DCRS Sky follow-up choreography.
- Clash C uses the active stage's path table and camera path cuts. It is not yet proven that Sky can safely be substituted as the active stage for this phase. The safer current integration concept is to run the original Clash C on the current battle stage, then hand off to the Sky-only visual follow-up after the built-in winner/loser result has completed.

### DCRS integration decision

- Reuse the original Clash C actions, input windows, shared per-exchange button selection, path movement, camera, and winner/loser resolution rather than reimplementing them.
- DCRS should detect the confirmed end of Clash C and then take ownership of the next visual phase: winner's kick continuation, Sky visual travel, up to three follow-up strikes, and destination transition.
- Do not overwrite the built-in Clash C counters, button selection, action handlers, or damage calculation as part of the initial integration.
- Before adding runtime code, validate the flag/action entry sequence and the exact point at which the native clash state returns to zero. Also confirm how to distinguish a normal Clash C from one started by DCRS, so the DCRS continuation cannot run after an unrelated clash.
- No runtime code has been changed and no in-game test has been run for this integration.


## Dynamic cinematic architecture — roster-independent choreography

### Requirement

DCRS must support the full playable roster (180+ characters) without requiring a separately pre-recorded cinematic for every character or pair. The cinematic is therefore authored as a **runtime choreography/timeline**, not as a baked video or a character-specific animation clip.

### Proposed model

- Store one sequence of semantic events: approach, turn toward opponent, vanish, reappear, strike, recoil, fall, camera move, effect cue, fade, and stage handoff.
- At runtime, bind the two participating fighter instances to the sequence. All positions, facing, timing, and camera targets are calculated from their current transforms and the active choreography phase.
- Use the game's existing character action/motion system for character animation. Prefer existing generic battle motions and the native Clash C motion set where appropriate; do not assume every character has every motion until the character motion tables are audited.
- Keep movement and animation separate: a semantic event requests a compatible motion while DCRS controls world-space target, facing, offsets, and timing. This prevents a motion clip from dictating the entire scene.
- Resolve semantic motions through a per-character capability/mapping layer. If a character lacks a preferred motion, use a defined fallback from a small generic set (for example, a standard attack/recoil/air-fall action) rather than requiring a new cinematic asset.
- Camera instructions target fighter transforms and relative offsets, not character-specific camera coordinates. Use a DCRS camera owner/priority during the scripted interval and restore normal camera ownership at the end.
- Effects are event cues attached to timeline moments and world-space anchors. They are not baked into the character animation.
- The Sky continuation after the built-in Clash C is visual-only: use controlled transforms, compatible existing motions, and effect cues; it must not run additional hit detection or damage.

### Authoring workflow target

The user should be able to author/edit a single choreography description (event order, relative positions, timing, motion semantic, camera framing, and effect cue) without writing C code or creating 180 character variants. Runtime code interprets that description for whichever two fighter models are active.

A later visual authoring tool may expose these fields as a timeline/editor. Until such a tool exists, the data format and runtime interpreter must be designed so that the same single sequence can be edited without touching the battle engine.

### Compatibility checks still required

1. Audit how character-specific motion IDs are mapped/resolved and whether common action/motion IDs used by Clash C are guaranteed across all roster entries.
2. Identify existing generic air, strike, recoil, fall, and landing actions that work across the roster, including alternate forms and special character skeletons.
3. Define fallback behavior for missing motions and verify skeleton/animation compatibility; do not silently play an invalid motion ID.
4. Confirm which motion events can be requested while Clash C has control of both fighters, and which must wait until its native actions have exited.
5. Verify DCRS movement/camera ownership against the per-frame character and camera update order.
6. Test representative characters with different body proportions and animation sets before claiming full roster compatibility.

### Scope boundary

This is a design and research milestone only. No character-specific cinematic assets, timeline interpreter, camera controller, or runtime choreography code has been added yet. The original Clash C remains the only confirmed reusable interactive sequence at this point.


## Roster compatibility clarification — shared Clash C animation sequence

The project owner confirms that all playable characters share the same original Clash C vanish/teleport/strike sequence. Character-specific differences are limited to size/proportions, hitboxes, and attack type. This removes the need to author per-character variants of the native Clash C sequence.

### Updated DCRS requirements

- Reuse the native shared Clash C motion/action sequence for every roster character; do not create a character-by-character animation mapping for this phase.
- DCRS choreography should use the live character instances and read their actual runtime dimensions/pose data when calculating spacing, relative offsets, camera framing, and contact alignment.
- Preserve native character hitboxes and attack definitions for the original interactive Clash C. Do not replace them with generic DCRS hitboxes.
- For the later Sky-only visual choreography, use character-relative transforms and visual effect cues. Any apparent contact must be aligned to the characters' runtime proportions, but must not create unintended gameplay damage.
- Keep attack-type differences in the native combat phase. The cinematic controller must not normalize or overwrite the characters' attack definitions.
- Remove the previously proposed requirement for a per-character semantic motion fallback table for the shared Clash C sequence. A separate audit may still be needed for the *additional* Sky-only follow-up motions if those motions are not part of the shared native sequence.

### Remaining technical validation

The shared animation sequence is established by the project owner's roster knowledge. Runtime integration still needs code-level validation of how character scale/proportions and hitbox data are exposed, and whether the native Clash C path/camera calculations already account for them. No runtime code or animation assets were changed in this documentation update.


## Port-specific research: how to author and play DCRS choreography

Research was performed against the current `dcrs-independent` port sources and the established timeline/sequencer patterns used by other engines. The external engines are references for the workflow, not dependencies to import.

### What the port already provides

- The port has Lua script mods (`port/src/gs/mods.c`, `port/src/mods_game.c`) with `on_frame`, `on_hud`, and `on_camera` callbacks. The existing API exposes a read-only snapshot of fighter position/yaw and match data, HUD drawing, and a camera pose override.
- The existing mod API is deliberately prevented from changing gameplay state. Its camera hook changes only the view copy that is drawn; the fighter's camera state and gameplay transforms are not changed. It also does not run during some native cuts, and camera modifications are disabled during resimulation/synchronization checks.
- Lua mods have no file, OS, package, or debug libraries. They are not a suitable implementation host for a gameplay-affecting cinematic timeline or for directly controlling fighter actions.
- The native game already has action/motion APIs such as `BtlAct_Request`, `BtlAnim_Play`, `BtlAnim_Request`, `BtlAnim_GetProgress`, and movement helpers. Clash C itself uses these native action and animation paths.
- The native battle update and camera lifecycle are deterministic and already integrated with the game loop. A DCRS runtime must join those native update points, rather than trying to drive fighter motion from the existing cosmetic Lua callback.
- Added stages are discovered by scanning the configured external stages directory for `.unk` files and registering aliases. Sky is intentionally outside that scan, so it must remain a separate cinematic resource path rather than being placed in the playable-stage directory.

### Recommended architecture for this port

1. **Visual authoring tool (outside the game at first):** a small timeline editor lets the creator arrange camera shots, character-relative movement, motion requests, effect cues, waits, fades, and branch markers. The creator edits named events and numeric timing/offset controls, not C source or raw engine addresses.
2. **One portable DCRS sequence asset:** the editor exports a versioned data file into a dedicated cinematic directory (for example, `gamedata/cinematics/dcrs/`). The file describes events relative to the two current fighter instances, not fixed character IDs or absolute world coordinates. The exact serialization format remains to be selected after checking the port's existing parser and asset conventions.
3. **Native C timeline interpreter:** a DCRS-owned runtime loads and validates the asset, advances it from the deterministic battle update, and dispatches allow-listed native operations. It must not let a data file call arbitrary functions or write arbitrary game memory.
4. **Runtime actor binding:** at sequence start, bind actor A/B to the two active fighter objects. Resolve relative forward/side/up offsets from their current transforms. Read the real fighter dimensions/height and retain native collision/hitbox data where gameplay is intended. The user's confirmed shared Clash C sequence means no 180-character motion variants are required for that phase.
5. **Camera ownership:** add an explicit DCRS camera owner/priority in the native camera path. The existing Lua camera hook is a useful precedent for camera-only edits, but not sufficient for the full sequence. Restore the previous camera mode and view ownership on every exit path.
6. **Effect and Sky presentation:** timeline events request existing visual effects through validated native effect interfaces. Sky must be rendered as a separate cinematic scene/resource, not registered as a selectable stage and not installed into global active-stage state unless a safe isolated rendering path is proven.
7. **Preview and iteration:** first preview timeline timing, tracks, relative transforms and camera blocking in the editor using simple stand-in actors. Later add an in-game preview mode using the actual fighter models and the same runtime interpreter. This avoids building a separate preview implementation that disagrees with the shipped game.

### Why not implement this as a Lua mod

The existing Lua mod system is explicitly read-only with respect to combat. It can observe positions and alter the drawn camera, but it cannot safely request fighter actions, set fighter transforms, trigger native effects, or manage a stage handoff. Expanding it to do those things would weaken its isolation and risk rollback/network determinism. DCRS should instead be a native feature with a visual editor that only produces validated data.

### External workflow references

- Unreal Sequencer demonstrates a multi-track, real-time cinematic authoring workflow with camera cuts, actor animation, transforms, and event tracks: https://dev.epicgames.com/documentation/en-us/unreal-engine/cinematics-and-movie-making-in-unreal-engine
- UNIGINE Sequencer demonstrates keyframing world objects, camera shots, character animation, audio, and named code events in one editor timeline: https://developer.unigine.com/en/docs/latest/editor2/tools/sequencer/
- Godot's cutscene guide describes the useful split between timeline-driven presentation and a director/state machine for branching or conditional events: https://github.com/WesleySalzer/GameCodex/blob/main/packages/server/docs/godot-arch/guides/G58_cutscene_and_cinematic_systems.md

These references support the editor/runtime separation and multi-track timeline pattern. They do not imply that DragonLR can directly load Unreal, Unity, UNIGINE, or Godot sequence assets.

### Open questions before implementation

- Identify the safest exact battle-update hook for advancing DCRS after fighter simulation and before camera construction, including resimulation behavior.
- Verify native character scale/height and collision extents available to a DCRS actor-binding layer.
- Audit which native motion IDs are shared across the roster for the *new Sky follow-up choreography*; the user's confirmation covers the original Clash C sequence.
- Inspect Sky's `.unk` structure and the renderer's stage-global dependencies before choosing a separate-scene draw path.
- Choose and test a bounded sequence-file parser, versioning, error handling, and editor export format.
- Define cleanup for interruption, KO, round end, pause, online mode, rollback, and failed stage handoff.

### Scope status

This is a research and architecture update only. No timeline interpreter, editor, camera owner, Sky renderer, fighter-control hook, or gameplay code has been implemented or tested in-game.
