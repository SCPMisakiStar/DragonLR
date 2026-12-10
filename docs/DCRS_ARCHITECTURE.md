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

The current dcrs-independent branch tree does not contain a file identified as sky.unk or another obvious Sky stage asset. The cinematic asset must be located or added from the authorized project source before a rendering implementation can be validated. Do not substitute a playable-stage registration.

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
