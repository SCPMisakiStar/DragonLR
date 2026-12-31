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
