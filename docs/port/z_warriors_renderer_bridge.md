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


## Renderer and model-binding implementation (confirmed in Fusion)

The previously external declarations have now been located in the graphics modules:

- `BtlObjDraw_Draw` is implemented in `src/sys/gfxm_d_b.c` (symbol 0x10FF40).
- The per-object renderer is in `src/sys/gfxm_d_c.c`: `BtlObjDraw_DrawModel`, `ObjDraw_DrawParts`, seam skinning and the fade pass.
- `BtlObjMdl_Create/Destroy` and the model setup steps are in `src/sys/gfxm_e_b.c` (0x113598 / 0x1135F0).
- `MdlTex_RebaseChain` is in `src/sys/gfxm_e_c.c`.

### Native model-file header and mesh records

The full model-file header is `ObjMdlFile` in `include/sys/gfxm_e.h`, with a compatible partial view in `include/sys/gfxm_d_c.h`:

- `meshOfs` at +0x6C points to the variable-length mesh list.
- Each mesh record has `next` (+0x00), `last` (+0x06), `enabled` (+0x08), `node` (+0x0A), renderer flags (+0x0C), two pivot vectors `ofsA/ofsB` (+0x10/+0x20), and its VIF chain at +0x60.
- The renderer treats the same record as `ObjDrawPart`; `flags & 1` selects participation in the distance-fade pass.
- `BtlObjMdl_AllocParts` allocates one pool entry per mesh record, stores the record's node, and walks by `next` until `last`. The native pool contains 512 entries; the per-node first-part lookup has 162 slots.
- `ObjDraw_DrawParts` visits enabled records, obtains the associated pose node, and for normal rendering calls VU1 program 0 with the record's VIF chain, both node matrices and both pivot vectors. The special head node 0x33 is deliberately drawn last. Program 1 reuses the same records for fade; program 2 draws flat parts for shadows.

This is a strong structural match to the Z Warriors source records already parsed by `PortZwModel_InspectMesh`: the shared record prefix, node field, terminal/last field, pivot offsets and VIF-chain start coincide. It is **not yet proof that a finished Z Warriors PAK can be passed directly to `BtlObjMdl_Create`**. The container/header and resource-slot inputs still have to be normalized, and the source node IDs still need a verified mapping to DragonLR's animation/pose nodes. In particular, do not assume that accepting 162 source nodes means all 162 can be indexed safely by the native pose/animation code; DragonLR's animation interface has a separate 71-node limit.

### Texture binding is mutating

`BtlObjMdl_BindFiles` points the object at the model header and mesh list, assigns fixed GS texture/CLUT blocks, claims an alpha-table row, and calls `MdlTex_RebaseChain`. That routine walks every enabled mesh's VIF chain and rewrites both TEX0 references in every recognized texture block. It also relocates the texture-file pointers and updates alpha-slot data. A generated model therefore needs valid texture-entry metadata and valid VIF texture blocks before binding; the binder is not a passive reader. Reusing one mutable model buffer across different texture layouts would be unsafe.

### Full native draw sequence

`BtlObjDraw_Draw` checks global visibility, clears the destination alpha, draws every view's ordered object list, runs the alpha-copy/outline/glow passes, draws the distance-fade lists, draws flat or projected shadows, then restores the GS environment. `BtlObjDraw_DrawModel` uploads model textures, prepares the GS environment and CLUT, selects lighting, uploads VU1 program 0, transforms seam vertices, draws each mesh record, and finally draws the seam triangles. This confirms that a custom fighter must satisfy the native resource, mesh-chain, texture, pose-node, bounds and shadow contracts; a stand-alone mesh submit would omit several required passes.

### Safe integration boundary

The first implementation milestone should remain offline: validate/normalize a generated model-file image and its texture/animation companions, then add tests for the native header, record traversal, node-map bounds, VIF chain termination, texture references and pool limits. Only after those checks should a separate adapter feed a normal `BtlResSlot` and use `BtlObj_CreateChara/BtlObj_Rebind`. Do not hook the live battle loader yet.


## Current Dragon Rage package-version correction

A direct audit of the current `dfdx047/Tenkaichi3DecompAndroid` `main` source shows `WARRIOR_PARTS == 252`, not 57. Its generated warrior model PAK is written with all 252 entries in the standard count + offset table, each part aligned to 0x40. The relevant sections are:

- part 2: the `pmdl` model image and mesh/node records;
- part 11: the texture file used by the model;
- part 25: the optional `BT3WARRI` motion metadata written by the current builder.

The model header and part-record layout in part 2 match the native structures described above: 0x90-byte header, mesh-list offset at +0x6C, seam section at +0x70, record VIF chain at +0x60, and the same pivot/bounds fields. The animation and effects PAKs are separate resources; `BtlObj_RequestCharaModel` requests the model file plus the two animation files in its resource slot.

This exposed a real version mismatch in the first Fusion inspector: it required 57 PAK entries and read the texture table from part 3. Those assumptions did not match the current Dragon Rage `main` builder. Fusion has now been corrected to 252 entries and texture part 11, while retaining part 2 for meshes and part 25 for the current metadata. This corrects package framing and texture lookup only; it does not yet prove that every optional part or animation extension is supported by DragonLR.

The source model's 162 node IDs fit the native 162-entry part lookup and the 169-slot node pointer table. The 71-node animation limit applies only to per-motion tracks; nodes from 0x47 upward are handled by the native secondary-motion chain system using the chain-parameter part. Preserve the source IDs and validate the chain configuration rather than inventing a remap.


## Resource-slot entry mapping and node-table capacity

The resource-slot binding path is now confirmed in `src/battle/bobj_a.c` and `include/battle/bobj_b.h`:

- `BObjFile_GetEntry(file, n)` resolves the zero-based PAK part `n - 1` (the PAK's offset table includes the count word at index 0).
- `BtlObj_BindTables` requests entry 3 for the model, which is PAK part 2; entry `0xC` for the texture file, which is part 11; and entry `0x17` for the secondary-motion chain parameters, which is part 22.
- Entry `0x12` maps to part 17, the fighter parameter block. The `BT3WARRI` extension in part 25 is not read by this native binding path; it remains a custom motion metadata extension and must be consumed separately if needed.
- Animation data is read from resource-slot file 1 (the animation PAK; native binding requests entries 1..0x19E). File 2 is the effects PAK; native binding requests entries 1..5 and optionally 6. The Dragon Rage builder's `warrior_anims` requires at least 0x19E parts and caps the file at 0x160800 bytes; `warrior_effects` requires 5..32 parts and caps the file at 0xCE800 bytes. These match `BTL_RES_ANIM0_SIZE` and `BTL_RES_ANIM1_SIZE` in DragonLR. Voice/lip tracks are instead part of the model PAK's part range 52 onward, bound from file 0.

The node-count distinction is also resolved. `BtlObj` has an ID-to-node pointer table of `0xA9` entries (169 slots) at +0xD6C, while `BtlObjMdl_AllocParts` has a 162-slot first-part table. The current Z Warriors model parser's node domain of 162 IDs (0..161) fits both native tables; the 71-node `BOBJ_NODE_MAX` is only the number of animation tracks per motion, not the size of the model's node table. `BtlObjAnim_SamplePose` only samples tracks for IDs below 71; higher chain nodes retain their rest pose and are handled by the secondary-motion system, whose parameter table is part 22 and whose chain nodes start at 0x47. This means an ID remap is not indicated by the layouts: preserve source node IDs, validate every ID below 162, and verify that the body and donor parts retain the common node convention.

This makes the route materially clearer: the generated 252-part model PAK is already the resource-slot file 0, not a raw mesh that needs a new container. The native binding extracts its model, texture and chain parameter parts by the entry mapping above. The offline model gate now validates the mesh stream, native DMA/VIF terminators, texture packet ranges, material texture bounds, alpha-slot indices, CLUT patch capacity, batch picture/ramp references, chain parameter values, and the presence of every active chain node in the model hierarchy. The remaining offline work is to validate the full animation/effects payload formats and any extra texture streams, then add a PAK-to-`BtlResSlot` adapter behind a separate opt-in boundary. The live loader remains untouched until those checks pass.


## Native bounds validation rule

The source format allows 0x40-byte records for hierarchy-only nodes. These have a zero 16-bit enable field at +0x08, so the native bounds pass skips them. Any enabled mesh record must be at least 0x60 bytes because `BtlObj_UpdateBounds` reads its centre at +0x40 and half-extent at +0x50. It must also contain at least one VIF batch for the renderer. Fusion's mesh inspector now enforces this distinction and rejects enabled records that cannot safely supply native bounds or geometry; empty 0x40-byte hierarchy records remain valid.

The chain parameter mapping is now explicit: the PAK accessor's entry numbers are one-based, so native entry `0x17` resolves to part 22 (`BObjChainParam`). The builder's part-origin selection keeps part 22 from the body donor, which is the correct source for the skeleton's chain setup. Part 17 is the fighter parameter block and is a different resource.


## Companion PAK validation and slot ownership

Fusion now exposes companion validators for the two other native resource-slot files:

- `PortZwPak_InspectAnimationFile`: validates a standard aligned PAK with at least 0x19E (414) entries and a maximum size of 0x160800 bytes. This matches the native animation pointer table and the fixed animation buffer.
- `PortZwPak_InspectEffectsFile`: validates a standard aligned PAK with 5..32 entries and a maximum size of 0xCE800 bytes. This matches the effect tables and the fixed effects buffer.
- The model file's fixed buffer is 0xCE000 bytes. The current Dragon Rage builder does not cap model PAK output at that size, so a future custom loader must either reject larger models when using a fixed slot or allocate a heap-backed slot.

A custom resource set does not need synthetic file IDs. The native API exposes `BtlRes_AllocSlot`, `BtlRes_GetSlot`, `BtlObj_CreateChara` and `BtlObj_Rebind`. A safe adapter can reserve a heap slot, allocate each of the three file buffers with the engine's `Heap_Alloc(size, 0x40, ...)`, copy the validated PAKs, set the file sizes and negative IDs, and let the normal `BtlObjMdl_Create` / `BtlObj_BindTables` path bind them. `BtlRes_Free` releases those buffers through `Heap_Free`. The adapter must roll back partial allocation failures and keep the slot alive for as long as the fighter object references it. This is a design path only; no live loader hook has been added.


## Consolidated offline model gate

`PortZwPak_ValidateNativeModel` now runs the model, texture and chain inspectors together. It additionally checks that every nonzero batch texture key resolves to a picture, every nonzero shading-ramp key resolves to a ramp, and every active chain node (IDs 0x47..0xA1) exists in the model's node records. Unused chain slots may contain 0x00 or 0xFF; the 0xFF sentinel is excluded from active-node and float checks.

The native texture path is also bounded before binding: each nonzero pixel/CLUT word offset and byte size must stay inside the texture part; absent packet offsets remain valid because the native uploader skips them. The model's `texFirst/texCount` range must fit the texture table. Each selected material slot must be below 16, and every non-exempt CLUT must be at least 0xA0 bytes because the engine patches alpha bytes at +0x60..+0x9F. Enabled mesh records must contain valid bounds, at least one VIF batch, a DMA END tag and the native VIF END marker; records shorter than 0x60 bytes remain valid only as disabled hierarchy nodes.


## Seam section contract

The renderer's `ObjSeamSec` at model-header `seamOfs` contains four signed 32-bit fields: vertex count, triangle count, model-relative vertex offset and model-relative triangle offset. Vertices are 0x70 bytes and triangles 0x20 bytes. The renderer skins every seam vertex using its referenced native node and part pivot, then draws each triangle using the first triangle's base TEX0 and shading-ramp TEX0.

The mesh inspector now validates this optional section when `seamOfs != 0`: the section must follow the mesh records; both arrays must be aligned, in bounds and non-overlapping; counts must be positive; each seam node must be a present common-skeleton node below 0x47; all input position/normal/UV floats must be finite; and every triangle index must address a seam vertex. The consolidated native model gate also resolves the seam's base picture and shading ramp against the texture table. A zero `seamOfs` remains valid and means the model has no seam pass.


## Animation companion validation

The native animation loader calls `Bpe_Decode` into one of two fixed 0xC000-byte work layers, then interprets a 0x94-byte `BobjAnim` header with 71 track offsets and a variable event table. The BPE header's packed-size field includes its own eight-byte header; each compressed block stores a signed 16-bit input-byte count.

`PortZwPak_ValidateAnimationPayloads` now safely decodes each non-empty animation entry into caller-owned 0xC000 scratch memory before the native decoder can see it. It bounds the packed and raw sizes, validates each BPE dictionary/block read and expansion stack, and requires the decoded byte count to match the header. `PortZwAnim_Inspect` then validates the event table, 71 track offsets, key/time arrays, event frame ordering, hit-shape offsets and finite shape dimensions. Shared identical track/shape offsets are allowed; partial overlaps and out-of-range pointers are rejected. Empty PAK entries remain valid and are skipped.

This is an offline preflight API only; the live `BtlObjAnim_Load` path has not been modified. The resource-set adapter must run this validation before binding the animation PAK to `BtlResSlot.file[1]`.
