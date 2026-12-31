# Z Warriors renderer bridge investigation

Status: source investigation only. No custom mesh is submitted to the battle renderer yet.

Branch: `Fusion`.

## Confirmed DragonLR rendering path

The battle frame is not rendered through a generic model API. The native path is:

1. `Battle_Update` updates the battle objects and builds per-view visibility lists with
   `BtlObj_UpdateVisibility(view)` and `BtlObj_FinishVisibility(split)`.
2. `Battle_Draw` / `Battle_DrawSplit` draw the stage and pre-effects, then call
   `BtlObjDraw_Draw()` for the fighter/object pass.
3. The normal battle environment and sorted translucent ordering table are emitted afterwards
   through `Gfx_AddDefaultEnv()` and `Ot_Draw()`.
4. The renderer uses the PS2 GS/GIF DMA packet path (see `include/sys/dma.h`,
   `src/sys/gfx.c`, and `src/sys/gfx_ot.c`). It is not safe to inject arbitrary
   geometry packets outside the engine's state, visibility, depth, and ordering passes.

The opaque fighter/object pass is therefore the intended integration point. The custom model
must participate in the existing object draw list rather than draw itself as an unrelated overlay.

## Native object contract

The current object structures in `include/battle/btl_obj.h` show:

- A `BtlObj` owns a `BtlObjMdl` at offset `0x18`.
- `BtlObjMdl.model` and `BtlObjMdl.bounds` are the native model and skeleton/bounds pointers.
- Each object has a per-view draw state, world bounds, and a body scale.
- `BtlObjDrawList` stores up to `BTL_OBJ_MAX` object pointers for a view.
- A resource slot contains one model file and two animation files; `BtlObj_Create` and
  `BtlObj_Rebind` construct/rebind objects from that slot.
- The battle engine's object update computes pose matrices and bounds before the draw pass.
  The animation and pose code in `src/battle/bobj_a.c` operates on the native node hierarchy.

This means a valid integration has to produce or adapt the native model block, node/bounds
records, material/texture references, and animation tables. A vertex/index array alone is not
a complete fighter model for this engine.

## Z Warriors data already decoded in Fusion

The Z Warriors adapter currently validates the 57-part PAK, reads the `BT3WARRI` motion
metadata, inspects the `pmdl` record hierarchy and DMA/VIF batches, decodes the 48-byte
vertex records, reads texture entries, and resolves picture/ramp block keys.

The batch-to-triangle helper is only a CPU-side topology conversion utility. It does not
perform skinning, node transform application, material upload, GS packet emission, or native
object registration.

## Important compatibility boundary

The Z Warriors mesh record format has its own node identifiers and hierarchy. The stock
battle object animation interface exposes a 71-node animation track table
(`BOBJ_NODE_MAX == 71`), while the Z Warriors parser currently validates up to 162 source
nodes. These counts describe different format limits and must not be treated as directly
interchangeable. A source-node to native-node mapping (or a validated compatible skeleton
conversion) is required before using the stock pose/animation pipeline.

Do not truncate node IDs, index the stock animation table with an unchecked Z Warriors node,
or reinterpret source hierarchy records as `BobjBone` records without a conversion layer.

## Next implementation milestone

Before changing `BtlObjMdl_Create`, `BtlObjDraw_Draw`, or the battle loader:

1. Recover the exact native model-block and `BtlObjBound` layouts consumed by the renderer.
2. Trace the implementation of `BtlObjDraw_Draw` and the model draw routines it calls.
3. Determine which Z Warriors source nodes map to the selected base fighter's native skeleton.
4. Build a standalone converter/validator that emits a native-compatible model block and rejects
   unsupported node/material/animation combinations.
5. Only then add a guarded package-to-object adapter, retaining the stock draw path for every
   unbound character.

No battle renderer or character-loader integration is claimed by this document.


## Native bounds and model header layout (confirmed in `include/battle/btl_obj.h`)

The native bounds record is a fixed 0x60-byte structure linked by a byte offset:

- `next` at +0x00; `last` at +0x06; `enabled` at +0x08.
- Native node index at +0x0A.
- Four `Vec4` values at +0x10, +0x20, +0x30, and +0x40; the final two are the transformed box centre and half-extent.
- The record therefore carries a native node reference and a box, not a Z Warriors source-node identifier that can be copied without mapping.

The portion of `BtlObjModel` read by the object module is a 0x3C-byte header:

- flags at +0x0C; fade distances at +0x10 and +0x14.
- alpha-table row at +0x28; sixteen base material alpha values at +0x2C.

This is only the header contract visible in `btl_obj.h`; it does not describe the model's geometry/material payload or prove that a Z Warriors model can be converted by writing this header.

The native per-view draw list is `BtlObjDrawList`: twelve `BtlObj *` entries followed by a count at +0x30 (size 0x34). `BtlObjVis` stores two such lists, the associated view pointers, view count, and flags (size 0x7C). These structures confirm the registration/visibility boundary, but not the internal draw packet format.

The object header declares `BtlObj_InitDraw`, `BtlObj_TermDraw`, `BtlObj_BeginDraw`, and `BtlObj_UploadAlphaTable`. The inspected `src/battle/btl_obj.c` delegates model binding to external `BtlObjMdl_Create/Destroy` routines and does not contain a `BtlObjDraw_Draw` definition. The exact renderer implementation and native model payload layout therefore remain open research items; no custom renderer bridge should be implemented from these declarations alone.


## Correction and confirmed battle draw path

The bounds record contains **five** `Vec4` fields, not four: `unk10` at +0x10, `unk20` at +0x20, `unk30` at +0x30, `center` at +0x40, and `extent` at +0x50. The world-bounds routine computes `center - unk10`, transforms that point by the referenced native node matrix, then transforms the eight corners formed from `extent`. The earlier summary of the record omitted the +0x50 field; this section is authoritative.

The fighter object is not just the 0x3C-byte model header: `BtlObj` is a 0x1670-byte runtime object. Its model block begins at +0x18; the header pointer is at object +0x40 and the bounds pointer at +0x44. The animation table pointer is at object +0xB0. The node matrices are exposed through `BtlObjPart` records and `BtlObj_GetNode`. The actual backing model payload and the implementation that populates these pointers are still external to the inspected `btl_obj.c`.

The battle loop confirms the intended integration sequence:

1. `BtlObj_UpdateAll` advances animation/pose, calculates node matrices, updates bounds, face state, shadows and alpha.
2. `BtlObj_UpdateVisibility(view)` evaluates each object's view state and creates the ordered `BtlObjDrawList` for that view.
3. `BtlObj_FinishVisibility(split)` combines view flags and uploads the alpha table.
4. `Battle_Draw` / `Battle_DrawSplit` call the external `BtlObjDraw_Draw` as the fighter pass, after pre-effects and before the following effects pass. In split screen this fighter pass is called once for the frame while the current view context is controlled by the battle renderer; stage and scene passes are handled separately per view.

This narrows the bridge requirement: a Z Warriors character must become a valid native `BtlObj` resource with compatible node matrices, bounds, materials and animation bindings, and must be present in the normal object list. Drawing an independent mesh outside `BtlObjDraw_Draw` would bypass the native visibility, ordering, alpha and effects integration. The exact implementation of `BtlObjDraw_Draw` and `BtlObjMdl_Create` remains unresolved; no runtime patch is justified yet.
