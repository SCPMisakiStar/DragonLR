# Z Warriors: native model compatibility findings

Branch: Fusion

This note records verified constraints found while tracing DragonLR's native battle-object binding and node/animation code. It is documentation only; it does not change the loader, renderer, or runtime.

## 1. Three different node limits must not be conflated

DragonLR currently exposes three relevant capacities:

- `include/battle/bobj_a.h` defines `BOBJ_NODE_MAX = 71`. The animation track table in `BobjAnim` and the per-layer animation cursor array both use this limit. The sampling and retargeting code in `src/battle/bobj_a.c` iterates model node IDs against this constant. Therefore the normal native animation format only addresses IDs 0..70.
- The actual per-node lookup table is `parts.first[162]` at object offset `0xD6C`, documented by the local `ObjMdlObj` view in `include/sys/gfxm_e.h`. It has exactly 162 pointers for IDs 0..161, matching Z Warriors' `WP_NODES = 162`. `BtlObj_GetNode` indexes this table directly and performs no bounds check.
- The nodes themselves come from the 512-element `BtlObjPoolE0` pool (0xE0 bytes each). `BtlObjMdl_AllocParts` allocates one pool element per mesh record and stores the first element for each node ID in `parts.first`; ordinary mesh records may therefore share a node ID.
- `include/battle/bobj_b.h`'s separate `BOBJ_NODE_MAX = 0x80` is not the pointer-table size. The only limit relevant to ordinary keyframed animation is the 71-entry track/cursor table above.

The Z Warriors node domain matches the native 162-entry lookup table exactly. IDs above 70 still cannot be represented by the current `BobjAnim.track[71]` / cursor arrays; they are used for secondary chains where configured. The bridge must validate every node ID as 0..161 before calling `BtlObj_GetNode`, and must not mistake the 512-element pool capacity or the 0x80 helper constant for the node-ID limit.

## 2. Native node allocation is a linked pool, not a flat mesh array

Each native `BObjNode` occupies 0xE0 bytes and is allocated from the 512-element `BtlObjPoolE0` pool in `src/battle/btl_obj.c`. The node stores its ID, active state, world and parent matrices, local rotation, and previous position. The object maintains:
- a linked node list at object + 0xD60, in bounds/skeleton record order;
- the ID-to-node pointer table at object + 0xD6C.

The native skeleton/bounds records are parent-first and carry a relative `next` byte offset, `pop` stack count, nonzero `last` marker, and node ID. `BtlObjMdl_AllocParts` allocates a pool part for every mesh record and indexes the first part for each of the 162 node IDs; repeated ordinary mesh records can share a node. These records are consumed by pose, bounds, draw-list, and secondary-motion code. A bridge must preserve hierarchy order and stack-pop semantics, not merely copy vertex positions or node IDs.

## 3. The native model binder expects a specific resource-entry layout

`BtlObj_Setup` calls `BtlObjMdl_Create(type, obj, res)`, implemented in `src/sys/gfxm_e_b.c`. Its initialization calls `BtlObj_BindTables` from `src/battle/bobj_a.c`, which obtains resources by fixed entry number from the model file and the third resource file:
- model-file entries 1, 2, 3, 0xC, 0xD, 0x12..0x19, 0x1B, 0x1C, 0x1D..0x24, 0x25..0x28, 0x29..0x2B, 0x2D plus progress offset, 0x35 onward for lip data, and 0xE..0x11 for mouth sets;
- animation-file entries 1..0x19E;
- third-file entries 1..6.

Some entries are optional or conditional, but the binder assumes the native resource container and entry numbering. The Dragon Rage Z Warriors model PAK is a 252-part file (`WARRIOR_PARTS = 252` in `port/src/plat_mods.c`), and Fusion's `PORT_ZW_MODEL_PART_COUNT` is also 252. Its wrapper uses the same general native PAK layout: a part count, a table of count + 1 offsets, and 0x40-aligned payloads. So the wrapper itself is not a separate 57-part format; the important compatibility requirement is preserving the exact 252 native entry indices and the expected payload semantics. A valid 252-entry wrapper alone does not prove that each entry contains the data expected by the native binder.

The model's texture table, eyes/mouth tables, bounds, chain parameters, model animation pointers, and common-table references are all set up through this binding stage. A structurally valid 252-part Z Warriors PAK alone is therefore not a battle-ready native model.

## 4. Fighter rendering uses the original VIF batch chains

The fighter renderer is separate from the stage-object `Vu1Node` renderer. `src/sys/gfxm_d_c.c` contains `BtlObjDraw_DrawModel` / `BtlObjDraw_DrawModelFade`, and `src/sys/vu1_packet.c` supplies VU1 programs 0 and 1. For each model part, `Vu1Pkt_CallProg0/1` DMA-calls the part's VIF chain at record + `0x60`; both programs consume the same chain.

The verified fighter batch contract in `docs/systems/vu1/prog0_prog1.md` is:
- one five-quadword batch header;
- a vertex payload of three quadwords (12 words) per vertex;
- one `MSCNT` command after each batch.

This matches the Z Warriors format parsed by `PortZwModel_InspectMesh`: batch marker `0x6C058000`, five-quadword header, vertex count in header word 13, vertex data beginning at word +22, 12 words per vertex, and a trailing `MSCNT` word. The same VIF chain is consumed by the native fighter renderer, so preserve it byte-for-byte when possible. Do not replace it with the CPU triangle-list output; `PortZwModel_ExpandBatchTriangles` is only a geometry-analysis helper.

The existing loader constructs the native node parts and binds their matrices from these records; the Z Warriors composer must emit the native `ObjMdlFile` / `ObjMdlMesh` layout that the loader already consumes. The stage-only `Vu1Node` / program-8 path is not the fighter renderer.

## 5. Safe integration sequence

1. Keep the 252-entry PAK wrapper and exact native part indices intact; finish and test the Z Warriors mesh/texture parsers independently.
2. Validate node IDs against the 162-entry native lookup table and separately enforce the 71-node native animation limit.
3. Specify the native model-resource entries required by `BtlObj_BindTables`; classify each as required, optional, or synthesized, with format-level tests.
4. Port the Z Warriors composition step so it emits the native `ObjMdlFile` header and parent-first `ObjMdlMesh` records, preserving `next`, `pop`, `last`, node IDs, bounds, and each original +0x60 VIF chain.
5. Connect the generated 252-part model PAK and its animation/voice/effect companions to the existing resource-slot loader. Keep original character IDs for gameplay tables and add file-size and global part-pool preflight before enabling custom fighters.

No runtime integration or APK build is implied by this document.

## 6. Z Warriors chain nodes and DragonLR's 24 secondary-motion slots

The source Z Warriors implementation defines 162 possible node IDs (`WP_NODES = 162`). Its part composer treats IDs below `0x47` as the body skeleton and IDs from `0x47` upward as secondary chains (hair, tails, capes, and accessories). It preserves the body's skeleton order, replaces selected chain subtrees with donor chains, and keeps each chain attached to its original body anchor. This is why the 162-node count should not be interpreted as 162 ordinary animated bones.

DragonLR's native secondary-motion parameter block (`BObjChainParam`, model-file entry `0x17`) has exactly:
- 16 type-A slots, `nodeA[16]`, used by `BObjChainA_Build`;
- 8 type-B slots, `nodeB[8]`, used by `BObjChainB_Build`.

Both builders walk the model's bounds/skeleton records in order and match chain-node IDs against those parameter arrays. The Z Warriors implementation likewise composes the chain-parameter block by copying the donor's parameter data and remapping the donor's original chain ID to the chain's new ID. If no free slot exists, that donor chain cannot receive its copied parameter entry.

Thus, the native design can represent chain node IDs in its 162-entry node lookup table, but native secondary motion is bounded by 24 configured chain slots, not by the 162 possible IDs. The port must:
1. preserve chain hierarchy and each chain's body anchor;
2. assign at most 16 A and 8 B parameter slots;
3. remap parameter entries to the composed output node IDs;
4. validate that every configured chain ID exists in the node table;
5. safely leave excess/unconfigured chains static or omit them, rather than writing past the native parameter arrays.

The source composer and `warrior_chain_params` are useful references for this mapping; their PC-side file and memory access code is not directly reusable on Android.

### Native PAK entry numbering is one-based at the binder boundary

The Z Warriors composer numbers PAK parts from zero, while `BtlObj_BindTables` calls `BObjFile_GetEntry` with one-based entry numbers. The correspondence is corroborated by the exact native/source part identities:
- Z Warriors mesh part 2 is requested by native entry 3 (`mdl->unk00`);
- texture part 11 is requested by native entry 0x0C (`mdl->unk04`);
- chain-parameter part 22 is requested by native entry 0x17 (`mdl->chain`);
- model parameter part 17 is requested by native entry 0x12 (`mdl->unk904`).

This +1 distinction is essential when auditing binder requirements. Do not renumber the 252 zero-based PAK parts to match the one-based `BObjFile_GetEntry` argument; preserve the file's original part indices and apply the one-based conversion only at the binder API boundary.

## 7. High chain IDs were being sign-extended by the native chain link

A further native limitation was found in `BObjLink`: its `node` byte was declared `s8`, and both `BObjChainA_StepAll` and `BObjChainB_StepAll` copied that byte into an `s8 id` before calling `BtlObj_GetNode`. Z Warriors permits chain node IDs up to 161 (`0xA1`), and the native object pointer table has 162 entries, but IDs 128..161 become negative when stored/read as signed 8-bit values. Because `BtlObj_GetNode` performs direct pointer-table arithmetic without a bounds check, this is unsafe.

Fusion now treats `BObjLink.node` as `u8` and widens the two StepAll local IDs to `s32`. This preserves the structure layout (the field remains one byte at +0x21) while retaining the full unsigned node ID. The Z Warriors parser still enforces the stricter model-node maximum of 161, so the wider byte representation does not authorize arbitrary IDs.

This change is source-level only. No Android APK was built, and runtime behavior still needs an in-game test with a character whose secondary-motion chain includes a node ID of 128 or greater.

## 8. Native hierarchy and chain-table limits now enforced by the validator

The native type-B chain builder in `src/battle/bobj_b_b.c` keeps a 32-element `ids` stack and stores the root at index 1. The largest safe zero-based record depth is therefore 30. The general Z Warriors parser still understands depth up to 63 for inspection, but `PortZwPak_ValidateNativeModel` now rejects models deeper than the native stack can safely represent.

The same native builders allocate fixed link stacks of 16 type-A and 8 type-B links. The validator now rejects duplicate chain IDs within or across the A/B parameter tables, and rejects repeated mesh records only when their node ID is configured for secondary motion. Ordinary mesh records may share a node ID because the native allocator keeps the first part for node lookup. This ensures each active chain parameter creates at most one native link and cannot overrun the fixed link arrays.

Regression cases cover high node ID 0xA1, repeated ordinary mesh records, repeated configured chain records, duplicate A/B slots, and a 32-record hierarchy whose final record reaches depth 31. These tests are committed but have not yet been executed in this environment.

## 9. Model-file capacity is a separate Android integration blocker

Dragon Rage's current mod manager marks model files larger than `OLD_MODEL_SIZE = 0xCE000` as large. DragonLR's fixed fighter resource slots allocate each active/spare model buffer at `BTL_RES_MODEL_SIZE = 0xCE000`. The fixed-slot path in `BtlRes_Request` queues reads directly into those preallocated buffers; unlike `BtlRes_PreloadChara`, the ordinary fixed request path does not currently reject a model whose file size exceeds that capacity.

The 252-part writer can produce a file larger than 0xCE000, and its current API does not impose a total output-size ceiling. Therefore, before the creator's output is connected to the fighter loader, Fusion needs an explicit large-model policy: either safely support dynamically sized model buffers through initial load, character reload, swap, and teardown, or reject oversize files before any fixed-buffer read. Merely checking the PAK's internal offsets is not enough to prevent a buffer overrun.

This is not changed in the current work. Do not feed an unbounded generated model PAK into the existing fixed-slot request path until this is resolved.

## 10. The Z Warriors mesh part is already the native fighter model format

The model binding implementation is present in Fusion; `BtlObjMdl_Create` is not an unresolved external. It is implemented in `src/sys/gfxm_e_b.c` and runs this sequence:
1. `BtlObj_BindTables` binds the PAK's model, texture, animation, face, and chain entries.
2. `BtlObjMdl_BindFiles` treats the model entry as an `ObjMdlFile`, sets `mdl->meshes = file + file->meshOfs`, relocates texture data, and rebases the VIF texture references.
3. `BtlObjMdl_AllocParts` walks the mesh records by their `next` byte offsets, allocates one 0xE0 pool part per record, copies its node ID, and stores the first part for each of the 162 node IDs in `parts.first[162]`.
4. The remaining initialization binds flags, transforms, body volumes, face data, shadow data, and animation state.

The local native layouts in `include/sys/gfxm_e.h` match the Z Warriors parser:
- `ObjMdlFile.meshOfs` is at +0x6C, exactly where `PortZwModel_InspectMesh` reads the mesh-list offset.
- `ObjMdlMesh` has `next` at +0x00, `last` at +0x06, `enabled` at +0x08, node ID at +0x0A, and the VIF chain at +0x60.
- The VIF chain uses the same `0x6C058000` five-quadword material block and `0x70000000` end marker consumed by `MdlTex_RebaseChain` in `src/sys/gfxm_e_c.c`.

`MdlTex_RebaseChain` explicitly scans for `0x6C058000` and rewrites the two TEX0 values at word offsets 5/6 and 9/10. This is the same batch structure parsed by Fusion's Z Warriors mesh and texture-key readers. The existing native fighter renderer can therefore consume the original VIF chains; no new VU1 renderer or `Vu1Node` conversion is required.

The remaining integration work is to port the Z Warriors composition step that produces the complete `ObjMdlFile` mesh part, preserve all 252 PAK part indices and their expected payloads, ensure the texture and chain tables are valid, and supply compatible animation/voice/effect files. The existing `PortZwModel_ExpandBatchTriangles` helper remains useful for analysis and tests, but it must not replace the native VIF chains.

## 11. Native mesh-part pool is shared across every battle object

`BtlObjMdl_AllocParts` allocates one element from the global 512-entry `BtlObjPoolE0` pool for every mesh record, including disabled records. The pool is shared by both fighters and any other battle objects using this path; it is not 512 entries per character. The allocator dereferences the returned part without checking for exhaustion.

The Z Warriors parser permits up to 320 mesh records. One model fits that limit, but two large custom models can request more than 512 parts in total, before accounting for other objects. The eventual loader integration must preflight the global free-part count before `BtlObjMdl_AllocParts` runs, or otherwise make allocation failure safe. Do not treat the parser's 320-record limit as proof that two-player loading is safe.

Also, the native model header's bit 31 at +0x0C is `ObjMdlFile.bound`. `BtlObjMdl_BindFiles` only rebases VIF TEX0 addresses on the first bind; a file already marked bound skips that pass. Fusion's native-model texture validator now rejects an already-bound model part so runtime VRAM addresses from a previous load cannot be reused as source-file addresses.

## 12. First composer primitive: node-to-slot and chain ownership classification

Fusion now has a standalone `plat_zw_compose` module with the source-compatible 12-slot node map and the two hierarchy-based chain classifiers:
- `PortZwCompose_SlotForNode` maps the body skeleton IDs to hair/head/face/chest/waist/arms/hands/hips/shins/feet/accessories.
- `PortZwCompose_ResolveBodyNode` resolves the selected geometry origin separately from the skeleton origin, including the creator's explicit-empty-part behavior.
- `PortZwCompose_ExtractSkeleton` extracts the same 11 joint-to-joint segments used by the original fitting algorithm, directly from the parsed pivot-A coordinates.
- `PortZwCompose_GetBoneLine` and `PortZwCompose_FitPart` port the donor bone-axis, length ratio, and torso-girth calculations used to fit a donor's part to the base fighter.
- `PortZwCompose_PrepareBatchFit` builds the donor batch's pivot deltas and primary/parent bone fit state; `PortZwCompose_MoveVertex` applies the original weighted pivot translation, limb-length scaling, parent-bone scaling, and cross-section pull toward the base skeleton. `PortZwCompose_TransformBatchInPlace` applies that transform to the XYZ words of a native VIF batch while preserving its header, normals, UVs, weights, and remaining payload words.
- `PortZwCompose_BuildRecordPlan` now selects the body's retained records, suppresses replaced body chains, inserts donor-owned chain/special-object subtrees beneath their body anchors, and remaps colliding donor chain node IDs while keeping header origin separate from geometry origin. This is a selection/order plan only; it does not yet emit the final mesh bytes or include extra visual layers.
- `PortZwCompose_BuildMeshStream` consumes that plan and emits a native `pmdl` record stream: it copies the chosen native VIF chains, applies output node IDs, rebuilds hierarchy `pop`/terminal fields, disables records with no selected mesh, and drops the body's seam table because its indices are no longer valid after donor substitution. It is an intermediate structural emitter: it does not yet deform donor vertices, merge layers, remap per-batch textures, rebuild bounds, or regenerate seams.
- `PortZwCompose_BuildModelMesh` now orchestrates record-stream emission, reparses the result through `PortZwModel_InspectMesh`, verifies the planned record count, and applies donor fitting/bounds updates before returning the mesh and parsed batch metadata. Texture packing can then follow through `PortZwCompose_PackPlannedMeshTextures`.
- `PortZwCompose_TransformPlannedMesh` now applies donor-to-body fitting to ordinary body slots and anchor-relative translation to imported chains/special objects. It operates on a private mesh copy, transforms only batches belonging to donor-owned records, translates imported chain/special-object pivots with their anchor, recalculates each changed record's native center/extent/radius bounds, and commits only if every batch and bound validates. Layer puff/lifting, seam regeneration, texture remapping, and alpha/paint metadata are still separate stages.
- `PortZwCompose_BuildBatchOrigins` derives each output VIF batch's texture source from the geometry-owning record plan entry. This feeds the existing origin-aware texture pack/remap stage without confusing the body header origin with a donor's mesh origin.
- `PortZwCompose_PackPlannedMeshTextures` now connects that derivation directly to the texture packer and transactional TEX0/header update, so callers do not have to construct the per-batch origin array themselves.
- `PortZwCompose_RemapBatchTextures` rewrites the picture and shading-ramp TEX0 block addresses in parsed VIF batches using an explicit source-origin-and-key to destination-key map. This keeps identical TEX0 block keys from different fighters separate. It checks the VIF signature, parsed keys, offsets, and all required mappings before modifying any batch.
- `PortZwCompose_ChainSlotForRecord` follows parent links to the chain root and its body anchor, classifying head-attached chains as hair except special root 111 (halo), which remains an accessory.
- `PortZwCompose_ChainPartForRecord` determines whether a chain belongs to a replaceable body part (for example, waist tails or chest capes), or should remain an independent hair/accessory chain.
- `PortZwCompose_ShouldKeepBodyChain` and `PortZwCompose_ShouldIncludeDonorChain` port the original rules for suppressing body chains replaced by a selected part and importing only the donor chains owned by a selected slot/layer.

The module validates parent-first indices while walking the hierarchy and does not mutate model data. Regression cases cover the node map, nested chains, special node 111, body-part attachment, explicit-empty donor parts, body-chain suppression, donor-chain ownership, tail-layer filtering, donor record-plan insertion/order, native mesh-stream emission/orchestration, native reparse validation, donor batch fitting, anchor-relative chain/special-object translation and pivot updates, bounds rebuilding, per-batch texture-origin derivation and integrated texture packing, hierarchy field regeneration, chain ID collision remapping, special-object replacement, separate geometry/skeleton origins for empty or missing donor nodes, malformed parent links, extraction of all 11 fitting segments (including missing-segment behavior), donor length/thickness scaling, bone-line fallback behavior, per-batch fit preparation (including parent-bone scaling), weighted pivot movement, even scaling, and cross-section deformation. `PortZwTexture_BuildPacked` now creates a compact native texture file from explicitly selected source-origin/key mappings: it copies pixel and palette payloads, assigns independent picture/palette/ramp block ranges, preserves the remaining entry metadata, and updates destination keys only after a successful build. It enforces the original 0x780 picture-block, 0x100 palette-block, and 0x40 ramp-block budgets and a 128-entry output ceiling. The builder preserves the face texture's fixed pixel/palette addresses, automatically includes the fade texture, and reserves the face ranges before allocating other pictures. Remaining texture work includes body-only trailing entries, generated/tinted ramps, and per-picture alpha-union/paint metadata. The focused host test runner is `sh port/tests/characters/run_zw_tests.sh`; it has been extended with packed-texture fixtures but has not been executed in this environment.


The standalone composer tests cover donor record-plan ordering, body-chain suppression, chain ID collisions, special-object replacement, separate geometry/skeleton origins, and texture-key remapping with atomic failure behavior, native mesh-stream emission, translated chain pivots, rebuilt bounds, and batch-origin derivation. The PAK tests include multi-origin texture fixtures, payload preservation, independent block allocation, fixed-address face preservation, automatic face/fade inclusion, overlap avoidance, missing-source and duplicate-key rejection, block-budget rejection, face-only and fade-only output, and atomic pack-plus-VIF-remap success/failure.


## 13. Visual layers and seam-section rules verified in the source composer

The source composer has more than one geometry contribution per body record. A normal slot can have a primary donor and a separate overlay donor (WP_LAYER + slot); additional overlay origins are also supported through the extended-layer table. These are not interchangeable with the primary donor:

- The primary donor contributes the slot's base geometry, fitted to the body's pivots and bone dimensions.
- A normal overlay contributes geometry on the same body node, receives the same body pivot fitting, and is lifted by WP_PUFF so it sits above the underlying surface.
- Hair overlays are a special case: they are taken as hair-only geometry, are not puffed, and use face-point filtering so facial geometry is not duplicated.
- Extra/tail overlays have their own routing rules. Tail overlays can replace/add chain records on body nodes 4..7 and import only the associated waist/hip-attached tail chains; they must not be treated as ordinary torso clothing layers.
- The source's shading selection is per slot and per layer (two entries per slot). Its modes can inherit the underlying body's/part's ramp, use the overlay's own ramp, or reference skin/outfit shading. The source scans actual batch usage to choose the most-used ramps and glow metadata, rather than assigning one ramp to every record.

Fusion's current PortZwComposeRecordPlanEntry describes one geometry origin and one geometry record per output record. It does not yet represent a second geometry contribution for the same output node, a puff/lift value, hair-only selection, extended overlays, or a per-slot shading policy. Therefore, do not mark visual layers as supported merely because the primary donor record plan and texture packer work. The next safe composition change is an explicit layer-contribution plan (primary plus ordered overlays) that retains each contribution's origin, record index, filtering mode, fit target, lift, and shading policy. The emitter can then append each contribution's native VIF batches to the owning output record without losing per-batch texture origin.

### Seam-section wire layout and invalidation rules

The native model header's +0x70 field points to an optional seam section. Its 16-byte header is four little-endian 32-bit values: seam vertex count, seam triangle count, seam vertex-array offset, and seam triangle-array offset. Each seam vertex is 0x70 bytes; its owning body node ID is a 32-bit value at vertex +0x1C. Each seam triangle is 0x20 bytes: three 32-bit seam-vertex indices at +0x00, with the base-picture TEX0 at +0x10 and shading-ramp TEX0 at +0x18.

The source composer preserves body seams only when their vertices still refer to retained body nodes. If a triangle touches a replaced node, it degenerates the triangle by repeating a valid index; it also remaps the seam's picture and ramp TEX0 addresses through the same origin-aware texture packer. If any required seam picture or ramp cannot be retained, the composer disables the seam section instead of leaving stale references.

Fusion's parser already validates seam offsets, array bounds, finite vertex fields, node ownership, and triangle indices, and records the section metadata in PortZwModelInfo.seams. The mesh-stream emitter now preserves the complete seam section only when every seam vertex still belongs to an unchanged body node in the output plan. It compacts the section into aligned output storage and rewrites its offsets. If even one seam vertex belongs to a replaced donor node, the entire seam section is conservatively disabled rather than copied with stale ownership. The texture remapper now validates and remaps both picture and shading-ramp TEX0 values for every retained seam triangle using the body texture origin, in the same validation-before-mutation transaction as VIF batch remapping.

The seam stage currently uses an intentionally conservative whole-section policy: it preserves all source seam vertices/triangles only when every referenced seam vertex remains attached to an unchanged body node; otherwise it drops the complete section. It does not yet filter individual triangles or rebuild seam vertices for altered nodes. Follow-up work can improve this to per-triangle retention and compact only referenced vertices, while keeping the current all-or-nothing behavior as the safe fallback.

The source composer also has an optional skirt/patch-holes feature that imports neighboring donor triangles around an opened part boundary. This is distinct from the native seam section: skirts are added as ordinary VIF strips to the composed record, while seam triangles weld retained body nodes. They should remain separate features in the port.


## 14. Texture selection fallbacks and packer parity gap

The original source's picture resolver is intentionally more permissive than an exact TEX0-key lookup. It first reuses an already-kept picture from the same source file; if the requested (TBP, CBP) pair is absent, it tries the source picture at the same TBP with that picture's actual palette, then tries the source picture using the requested CBP with that picture's actual TBP. This supports strips whose geometry was retained while their source texture table differs from the current donor's table. It still fails if neither the pixel block nor the palette block can be resolved.

The original ramp resolver first reuses an identical unmodified ramp from the same source, then searches the source ramp table. If no additional ramp slot or ramp VRAM budget remains, it may reuse the closest existing unmodified ramp by comparing all 256 RGBA entries; if there is no candidate, it falls back to the first already-kept ramp rather than emitting an invalid address. Hand-tinted/generated ramps are excluded from that cross-origin similarity match.

Fusion's current PortZwTexture_BuildPacked resolves every requested picture/ramp by exact source origin and exact block key. It correctly rejects missing entries, duplicate mappings, invalid ranges, and block-budget overflow, and its output updates are transactional. It does not yet implement the original same-TBP/same-CBP picture fallback, ramp similarity fallback, same-file origin coalescing, or the source's special texture selection used by skirt triangles. Those fallbacks must be added as explicit resolution policies, not silently applied to every batch: ordinary donor VIF batches should continue to resolve against their actual geometry origin, while generated skirt/seam data can request the source-compatible fallback behavior.

The original packer also tracks face texture placement, fade texture inclusion, glow metadata, texture ownership by slot, and per-slot/per-layer ramp selection. Fusion currently preserves the fixed face address and fade inclusion and packs the selected raw picture/ramp payloads, but it does not yet reproduce the complete paint/alpha/glow metadata union or all body-only trailing texture entries. This remains a prerequisite for visual parity, even after primary geometry and basic TEX0 remapping work.


Fusion implementation update: commits 9fd46bf, f1245ed, 75f031c, 75ed204, a84fd92, 74cba5d, dc4698f, and 230a411 add conditional seam preservation, output-offset rebuilding, body-origin TEX0 remapping for seam triangles, bounds validation, and regression fixtures for retained and invalidated seams. These tests are committed but have not been executed; no APK build was started. The implementation deliberately keeps the conservative whole-section drop when a seam touches replaced geometry.


## 15. Native source-origin banks and first visual-layer emitter support

The source composer has 30 model origins in this exact order: primary slot donors 0..11, per-slot layer donors 12..23, body origin 24, four extended-layer origins 25..28, and the shading-only source 29. Fusion's compose constants now match that layout; the earlier body-origin value 12 was incorrect once per-slot layers were introduced and collided with the first layer donor. Texture remap tables still permit up to 32 origins as a generic capacity, but the composer validates actual model origins against the 30-entry source layout.

Fusion's donor descriptor now accepts a separate per-slot layer model and selection/empty flags. The record planner adds each matching overlay mesh as a second native mesh record with the same body node ID, body skeleton/header origin, and the layer bank's geometry origin. It inserts that record after the complete body-node subtree, not immediately after the primary record, so child-bone parent links remain intact. The normal native mesh parser and renderer can then process the overlay's independent VIF chain and texture references without merging unlike texture origins into one batch stream. The donor geometry is fitted against the corresponding body node by the existing planned-mesh transform stage. Layer batches then receive the source-compatible 0.03-unit normal offset (WP_PUFF), with normalized normals and finite-value checks; bounds are rebuilt after the lift.

This is the first layer-composition increment only. It does not yet apply the source's hair/face batch filtering, four extended layers, tail-layer chain rules, layer-specific shading-ramp modes, glow/outline ownership, or patch-hole skirts. Callers must place each layer model in sources[12 + slot] as well as supplying its metadata through the matching PortZwComposeDonor.layer_model. Do not claim full visual-layer parity until those remaining rules are ported.

Regression fixtures now cover the 30-origin layout, layer sibling ordering after descendants, native node identity, layer-source geometry selection, and the seam-preservation/remapping cases described above. These tests have been committed but not executed in this environment.

The 0.03-unit layer normal lift is implemented by commit 4de9c61 and covered by a regression fixture in commit d3fdc56. The test fixture also now supplies the parsed VIF batch offset required by the transform validator. These host tests remain unexecuted.


## 16. Four extended visual layers and chain ownership

Fusion now exposes `PortZwComposeExtraLayer` and `PortZwCompose_BuildRecordPlanEx` for the four native extended-layer origins (25..28). Each descriptor selects a source model, the body slot it overlays, and whether it is a tail layer. The legacy `PortZwCompose_BuildRecordPlan` remains source-compatible and delegates with no extended layers selected.

Selected extended-layer geometry is emitted as an independent sibling mesh record on each matching body node, using its own source origin and the body's node/skeleton binding. As with ordinary overlays, records are inserted after the complete body subtree. Their VIF texture batches therefore retain an unambiguous source origin for the texture packer. Ordinary per-slot overlays now also import their hair/accessory chain subtrees from the layer model rather than silently omitting them.

Extended-layer chain subtrees are imported under the mapped body anchor. The existing source-compatible chain ownership rules are applied: ordinary extra layers may contribute hair/accessory chains only; a tail layer contributes only the waist/hip chains belonging to the extras chain family. Chain records retain the extended layer's origin so their textures are packed from the correct source model.

A regression fixture covers extended origin 25, mapped chest overlay emission, hierarchy preservation, and reparsing. The full set of four layers, UI selection/configuration, and texture packing with real game assets remain unverified. Host tests have not been executed and no APK build was started.

A follow-up commit, `ae44ab7`, applies the same ownership path to per-slot overlay chains. It imports only chains accepted by `PortZwCompose_ShouldIncludeDonorChain`, preserving the layer origin and body anchor; unrelated chain families are excluded. Regression fixtures now exercise both per-slot and extended-layer hair-chain subtrees, including parent links and source-origin ownership. These fixtures are committed but have not been executed.


## 17. Hair texture classification and face-overlap filtering

The composer now has two source-compatible analysis helpers:

- `PortZwCompose_CollectHairTextureKeys` gathers texture keys used by hair-owned chain records, then removes any key also used by body/face skin records (body nodes below 46 and face node 48). This avoids classifying skin-painted accessories such as antennae as hair.
- `PortZwCompose_FilterOverlayBatches` builds a per-batch keep mask. Mode 1 excludes hair-textured batches; mode 2 keeps only hair-textured batches. An optional face point cloud applies the original nearest-face distance rule: a batch is excluded when its mean nearest-vertex distance is below the supplied threshold (0.25 for the original head-overlay behavior).

The composer also exposes `PortZwCompose_CollectFacePoints`, which extracts the face record (node 48) vertices in source batch order, up to the original 2048-point limit. This gives callers the same point cloud that the original builder uses for the hair-over-face test. All three APIs validate ranges and finite coordinates; output arrays are committed only after successful validation. Regression fixtures cover face-point extraction, skin-key subtraction, hair-only/non-hair selection, face overlap, and failure atomicity.

A record-level writer is now available as `PortZwCompose_RewriteRecordBatches`. It walks the source record's DMA tags, matches each VIF batch to the inspector's absolute batch offsets, copies retained batches, preserves the non-batch VIF tail and trailing record data, recalculates each DMA tag's QWC, and updates the record's vertex count and bounds from retained vertices. It rejects incomplete batch accounting, malformed packet lengths, non-finite positions, QWC overflow, and output growth; the source bytes are never mutated. A synthetic fixture checks both retain-all and remove-all behavior, including QWC and bounds updates.

The selection pipeline is now exposed through `PortZwCompose_FilterAndRewriteOverlayRecord`, which performs hair-key collection, optional face-point extraction, mask generation, and record compaction in one transactional call. `PortZwCompose_BuildOverlayFilters` derives a paired per-entry filter array from the plan, and `PortZwCompose_BuildMeshStreamFiltered` accepts that array and applies the pipeline only to mesh-bearing head entries; mode 1 removes hair-textured batches from the base head/face geometry, while mode 2 keeps hair-textured batches from a hair-origin layer. The primary hair donor uses mode 2 with `face_threshold = 0` (the original primary hair source has no face-distance rejection); the secondary hair overlay uses mode 2 with `face_threshold = 0.25` and its own face model. A face origin of -1 means use the geometry origin. The filtered builder requires each mode-1 base entry to have a matching mode-2 hair layer for the same node, preventing accidental bald results, and each mode-2 entry must have a matching mode-1 base entry to avoid duplicated hair. `PortZwCompose_BuildModelMeshFiltered` carries the same options through mesh inspection and skeleton fitting. The record planner now also imports node 46/47/48 head geometry from both the selected hair donor and its optional hair overlay as sibling mesh layers; these entries use the hair origin banks so mode 2 can keep only their hair-painted strips. Mode 1 is available on the primary head/face geometry and ordinary head/face overlays to remove the hair-painted portions that the dedicated hair layers replace. The original unfiltered builder remains unchanged for callers that do not opt in.

The filtered builder is now wired, but it has not yet been exercised with a full multi-origin source-model fixture or real Dragon Rage character assets. Host tests and APK build have not been run.

The face-point extraction helper and its bounded-output regression fixture were added in commit `ea1e903`. The classification pipeline is now sufficient to prepare the original head-layer decisions, but the batch masks still need to be consumed by a DMA/VIF record writer before the generated mesh can omit those strips. This is deliberately not described as finished rendering integration.

The record compactor was added in commits `f8ee03d` and `9a32f07`; its synthetic DMA/VIF fixtures are in `17d6113` and include cleanup of the math test declarations in `8173631`. These commits do not yet alter the mesh-stream builder's record-copy path.

Filtered assembly entry points were added in commits `e096879`, `76e22f3`, `c7706fd`, `338ae61`, and `52380eb`. The combined classifier/writer path has a synthetic fixture in `c3f5823`; deterministic failure outputs were tightened in `643c114`.

A plan fixture now covers importing head/skull/face geometry from both the primary hair donor and the hair overlay bank, retaining the separate source origins and sibling ordering (`782b603`, with ordering assertions corrected in `6a455bf`). A new synthetic fixture now builds a filtered two-origin head stream: it derives hair texture keys from each source's hair chain, removes hair-painted batches from the base head, retains the donor's hair batch, compacts the first DMA packet, and reparses the emitted stream. The fixture is source-level coverage only and has not yet been compiled or executed.

`PortZwCompose_BuildOverlayFilters` initializes its output transactionally and has a plan fixture covering the primary hair source (mode 2 without face rejection), secondary hair overlay (mode 2 with the 0.25 face threshold), and matching non-hair head sources (mode 1). The fixture also checks sibling parent indices and depth values (`104b529`).

Filtered record rewriting now has regression fixtures for records spanning multiple DMA packets, including the all-kept, partially filtered, and all-filtered cases. The fixtures assert that packet IDs, recalculated QWC values, VIF_END commands, vertex counts, and bounds remain coherent when an earlier packet shrinks and later packets move. A head record with no VIF batches is passed through unchanged instead of being sent to the batch rewriter. These are source-level test cases only; they have not been compiled or executed yet.


## Composed native model PAK assembly

`PortZwPak_BuildComposedModel` is the final container-assembly boundary for the current composition pipeline. It copies all 252 part ranges from a validated base model PAK, substitutes only mesh part 2 and texture part 11, rebuilds the aligned PAK offset table, and runs `PortZwPak_ValidateNativeModel` on the completed bytes before returning them. Thus malformed hierarchy depth, missing material mappings, incompatible chain-node references, or invalid native texture bindings reject the complete output.

This preserves base metadata, chain parameters, and other opaque parts; it does **not** synthesize new chain parameters or animation files. A caller must therefore supply a base PAK whose chain table remains compatible with the composed mesh. The function returns an owned buffer that the caller must free. It is a packaging primitive, not yet the in-game character loader or creator UI.


## 18. Chain motion parameter reconstruction

Fusion now exposes `PortZwChain_BuildComposed` for rebuilding the native 0x350-byte chain-parameter table alongside the composed mesh. The caller supplies an explicit binding for each final chain node: output node ID, source-origin index, and the node ID in that source's chain table.

The builder preserves a body chain only when the final binding explicitly keeps that same body node. Replaced or removed body chains release their old A/B slots. Donor chains are then resolved from their source table and copied into the first free slot in the same A/B family as the original source entry. All node IDs are rewritten to the composed output IDs. The A-slot copy preserves the source's nine float arrays, two short arrays, and six byte arrays; the B-slot copy preserves its two float arrays and associated byte fields. Opaque bytes outside those slot fields remain inherited from the body table.

The operation validates every referenced source table, node range, duplicate output node, and the completed result before publishing an owned output buffer. It follows the original builder's slot-family preference (A before B) and does not silently convert a source A chain into a B chain when its A bank is full.

This is a reusable parameter-table stage, not yet automatic end-to-end wiring: the caller must derive the binding list from the final record plan and provide the raw chain part for every model origin. The existing mesh-plan entries retain source origins and source node IDs needed for that next adapter. Regression coverage checks body-chain retention, release/reuse of a replaced slot, donor parameter copying, output-node remapping, and duplicate-output rejection. Tests have been added but have not been compiled or executed; no APK build was started.

The record-plan adapter `PortZwCompose_BuildChainBindings` now derives those bindings directly from the completed plan, preserving each entry's final node ID, geometry origin, and original source node. The planner already resolves donor chain-node collisions by assigning the next free native node ID while leaving `source_node` unchanged; the adapter carries both identities forward so the chain builder can copy the correct donor motion data. Regression coverage verifies body and donor mappings, remapped node IDs, and atomic rejection of duplicate output IDs.

The final PAK boundary now also has `PortZwPak_BuildComposedModelWithChains`. It packages the composed mesh, packed textures, and rebuilt chain table together by replacing parts 2, 11, and 22 while preserving every other base-model part. The completed PAK is accepted only after the full native mesh/texture/chain validation succeeds. The original `PortZwPak_BuildComposedModel` remains available for callers that intentionally retain the body's original chain table. A regression fixture verifies that the chain override is present in part 22 of the final package.


## 19. Full native creator pipeline

`PortZwCompose_BuildNativeModel` now joins the previously separate native stages into one transactional operation. It takes the validated base/body PAK, origin-indexed mesh/model sources, texture sources, chain sources, a completed record plan, and the texture-remap request. It then derives the hair filters, emits and skeleton-fits the composed mesh, packs and remaps its textures, derives chain bindings from the final plan, rebuilds the chain table, and emits the final PAK with parts 2, 11, and 22 replaced.

The body origin's mesh bytes must exactly match part 2 of the supplied base PAK; this prevents accidentally fitting against one body skeleton and packaging another body's metadata. The body chain table is taken directly from that same PAK rather than trusting a second caller copy. The caller's texture-remap state is copied and committed only after the final PAK passes native validation. All intermediate buffers are released on both success and failure.

Chain reconstruction was also tightened: every planned chain binding must resolve to an actual A- or B-family entry in its declared source table. Missing donor motion data and exhausted destination slots now reject the composition instead of silently producing a mesh with a chain node that has no motion parameters. Regression coverage checks missing-source rejection in addition to the existing A/B-family remap cases.

This completes the native **mesh + texture + chain + PAK assembly path** for an already-built record plan. It does not yet provide the character creator UI, asset browser, save-slot format, companion animation generation, or battle-runtime character registration. The new end-to-end orchestrator and regression tests have not been compiled or executed in this environment.


## 18. Animation companion composition: source behavior and safe port boundary

The original Z Warriors builder's `warrior_anims()` was inspected in
`dfdx047/Tenkaichi3DecompAndroid/port/src/plat_mods.c`. Fusion currently has
`PortZwAnim_Inspect()` and `PortZwPak_ValidateAnimationPayloads()`, which
validate decoded animation records, but it does **not** yet compose a new
animation companion PAK.

The source algorithm is a part-level merge, not a retargeting pass over
individual keyframes:

- The moves fighter supplies the base companion PAK. Its part count must be at
  least `0x19E`; every donor PAK used by the merge must have exactly the same
  part count.
- The source copies the base part pointers/sizes, then replaces selected
  compressed parts with the corresponding donor part bytes. It does not
  decode/re-encode parts merely to transfer them.
- Nine action categories are independently selectable:
  - move: `0x0E..0x25`, `0x28..0x33`, `0x18C`;
  - charge: `0x34..0x36`;
  - melee: `0x37..0x72`, `0x8D..0x93`;
  - ki: `0x7A..0x8C`;
  - grab: `0x94..0x9D`, `0x186..0x18A`, `0x198`;
  - guard: `0xEC..0xFD`;
  - intro, victory and taunt: parts `385`, `387`, and `389` respectively.
- The source then applies explicit overrides, in order: Blast 1 motion slots
  `0x103` and `0x104`; finisher groups
  `{0x41,9}`, `{0x56,6}`, `{0x90,4}`, `{0x199,3}`; standing motions
  `{0,2}`, `{7,1}`, `{0x26,2}`, `{0x18B,1}`; and three technique banks
  of `0x22` parts beginning at `0x105 + 0x22 * slot`. The Ultimate's opening
  pose part `0x16B` has an additional special case.
- The final part table is written with the native PAK count/offset layout and
  0x40-byte alignment. The original PC builder also has a game-buffer size
  ceiling; the Android port must use the actual DragonLR resource-buffer limit,
  not copy a desktop constant blindly.

Important native compatibility constraint: DragonLR's ordinary keyframed
`BobjAnim` has 71 tracks (node IDs 0..70), while Z Warriors model records
address 162 nodes (0..161). The extra node IDs are not ordinary animation
tracks; they are handled by chain/secondary-motion configuration. Animation
composition must therefore retain the moves/base fighter's compatible
skeleton and chain setup. It must not widen or index the 71-track table using
the 162-node model limit.

### Port implementation requirements

1. Add an animation donor specification with explicit source IDs for the
   moves base, nine action categories, two Blast 1 slots, finishers, stance,
   and three technique slots. An unset donor means retain the base part.
2. Inspect every source companion PAK before copying any part. Require equal
   part counts and validate every selected source range against that count.
3. Copy selected packed entries byte-for-byte, preserving empty entries and
   the base entries not selected by a donor.
4. Rebuild the PAK offset table with checked arithmetic and 0x40 alignment;
   enforce the Android animation resource ceiling before allocation/publication.
5. Decode and run `PortZwAnim_Inspect()` over every non-empty output entry
   using caller-owned scratch storage. Publish output only after all entries
   pass; failure must leave output pointers and sizes cleared.
6. Keep the existing base animation/chain pairing unless a later verified
   retargeting path proves that a donor's animation node layout is compatible.
   In particular, do not merge arbitrary animation tracks by array index.
7. Add tests for category boundaries, override precedence, empty entries,
   mismatched part counts, malformed selected donor PAKs, overflow/size-limit
   rejection, and transactional failure.

This section records source-derived requirements only. No animation composer,
animation PAK, runtime loader change, or APK build is claimed by this note.


## 19. Animation PAK compositor implementation

Fusion now exposes `PortZwAnim_BuildComposedPak()` and
`PortZwAnimDonorRange` in `plat_zw_pak.h`. The caller supplies the already
resolved donor companion PAKs, source-part starts, destination-part starts,
and range lengths. This supports native cases where a technique is copied
from a different technique slot (for example, source slot 2 into destination
slot 0), rather than assuming source and destination indices are identical. Ranges are applied in
array order, so later ranges override earlier ranges exactly as the source
builder's special skill/finisher/stance/technique stages override the general
motion categories.

The implementation validates the base companion PAK and every donor PAK,
requires identical entry counts, copies the selected compressed entry bytes
without decoding/re-encoding them, retains all unselected base entries and
empty entries, rebuilds the offset table with 0x40 alignment, and enforces
`PORT_ZW_ANIM_MAX_FILE_SIZE`. It then validates every non-empty output entry
through the existing BPE decoder and `PortZwAnim_Inspect()`. Output pointers,
size and summary are cleared on failure and published only after complete
validation.

A focused fixture test was added for a successful selected-range copy,
byte-for-byte preservation, and rejection of an out-of-range selection.
Tests have not been executed in this environment.

This is the native PAK assembly layer, not yet the complete `WarriorSpec`
adapter: the caller still needs to resolve the nine category donor IDs and
the later special donor IDs into the exact ranges listed in section 18.
Pose editing/retargeting, resource-slot registration, battle-loader integration,
and the UI remain separate work. The base fighter's animation/chain pairing
must be retained until skeleton compatibility is proven.


## 20. Z Warriors animation-category adapter

```c
PortZwAnimWarriorSpec spec;
spec.category_paks[PORT_ZW_ANIM_MOVE] = move_pak;
spec.category_sizes[PORT_ZW_ANIM_MOVE] = move_size;
/* Populate the other category banks as available. */
spec.overrides = selected_special_ranges;
spec.override_count = selected_special_range_count;
PortZwAnim_BuildWarriorPak(base_anim_pak, base_size, &spec,
                           scratch, scratch_size, &out, &out_size, &info);
```

The adapter now translates the original fixed category destinations into generic donor ranges:
- move: 0x0E..0x25, 0x28..0x33, and 0x18C;
- charge: 0x34..0x36;
- melee: 0x37..0x72 and 0x8D..0x93;
- ki: 0x7A..0x8C;
- grab: 0x94..0x9D, 0x186..0x18A, and 0x198;
- guard: 0xEC..0xFD;
- intro, victory, taunt: parts 385, 387, and 389.

Each category bank is optional and copies its selected parts to identical destination indices. The intro, victory and taunt banks each contain two parts (not one).

The adapter now also accepts explicit donor selections for the original special slots:
- Blast 1: each destination slot `0x103 + slot` copies the selected donor slot `0x103 + skill_from`;
- finishers: copies the four native ranges `{0x41,9}`, `{0x56,6}`, `{0x90,4}`, and `{0x199,3}`;
- stance: copies `{0,2}`, `{7,1}`, `{0x26,2}`, and `{0x18B,1}`;
- each technique slot copies 0x22 parts from `0x105 + 0x22 * technique_from` to `0x105 + 0x22 * destination_slot`;
- when technique slot 2 is sourced from technique 2, its opening pose part `0x16B` is copied too.

Additional explicit ranges remain available as final overrides. This preserves the source builder's order: categories, Blast 1 selections, finishers, stance, techniques, then caller-specified overrides. The adapter does not yet perform the source editor's optional pose retarget/repacking of standing motions; that is a separate transformation, not a byte-range copy.

The tests now cover a category-bank destination and a Blast 1 donor-slot remap, in addition to generic source-to-destination override plumbing. Tests have not been run in this environment.


## 21. Z Warriors effects PAK composition

`PortZwEffects_BuildWarriorPak()` now rebuilds the effects companion PAK from a base effects file and two ordered donor layers:
- base move-set selections (`skill_paks`, `technique_paks`) populate destination parts 0/1 and 2/3/4;
- optional appearance/effect overrides (`skill_fx_paks`, `technique_fx_paks`) are applied afterward and replace those same destinations;
- technique cameras normally follow the selected `technique_paks` donor and its `technique_from` slot; an explicit camera donor can override this;
- the optional Ultimate loop camera uses its own donor and source slot, except for rush Ultimates, which retain their native loop camera;
- every other base part, including common effects part 5 and unrelated sub-parts, is preserved byte-for-byte.

Skill donors are validated as PAKs with at least two entries; technique donors require at least five. The rebuilt output keeps the base entry count, uses 0x40-aligned offsets, is capped by the effects-file size limit, and is re-inspected before it is returned. The output is allocated by the function and belongs to the caller.

The camera adapter also handles the native nested layout: common effects part 5 -> sub-part 7 -> four camera entries. It copies each selected technique donor's camera entry into the matching technique slot, and optionally replaces the Ultimate loop camera at entry 2. Rush Ultimates suppress that loop-camera replacement. The common pack and camera pack are rebuilt with 0x40-aligned offsets; unrelated common entries remain preserved. A donor with no common camera table leaves the base camera alone; an existing but missing/empty camera entry clears that slot, matching the source's fallback behavior.

This is not yet full parity with source `warrior_effects()`: separate skill/technique colour tinting, aura tinting, and Technique Lab data edits still need dedicated adapters. Test fixtures cover base skill/technique donor selection, second-stage effect overrides, preservation of base part 5, invalid skill-slot rejection, inherited technique camera entry selection, the Ultimate loop override, and the rush-Ultimate exception. Tests have not been executed.


## 22. Technique Lab parameter application

`PortZwLab_Apply()` applies the source Technique Lab's numeric edits to copies of the two native data blocks:
- model part 23: Blast 2 / Ultimate damage, cost, hit count, shots, size, speed, homing, duration, push, charge, recoil, and unblockable flag;
- model part 24: Blast 1 damage, stock cost, attack/defence/ki-speed/Blast boosts, duration, healing, ki grant, and powered-up flag.

It preserves untouched bytes, updates the guarded-damage and guarded-push companion values proportionally, applies the source's signed-byte clamping and percentage/tenths conversions, validates the input sizes and selected values, and returns independent caller-owned copies. `PortZwPak_BuildModelWithLab()` now performs that final installation directly: it copies all 252 model sections, substitutes the patched parts 23 and 24, rebuilds the PAK, and re-inspects the complete model before returning it. This can be applied after mesh/texture/chain composition, so the Lab edits do not overwrite those independent results.

The `LIKE` option copies the source-defined behavior fields from a supplied donor part 23: the two flag words, hit-reaction/aiming values, guard kind, hit sounds and related rule bytes. The caller supplies `like_super[0..2]`, each containing the donor's raw part-23 bytes, its size, and `like_column[0..2]` (0..2); this keeps fighter-ID and costume resolution outside the binary patcher. LIKE copying happens before explicit numeric Lab edits, so the user's chosen damage, cost, timing and other overrides take precedence. The API still does not parse the editor's character/technique identity string itself. Tests cover numeric edits, proportional guard values, flags, byte boosts, unsupported donor rejection, LIKE column mapping, and applying the Lab to a complete 252-part model PAK; they have not been executed.


### Effect colour and aura tinting

`PortZwEffects_TintWarriorPak()` applies the source Z Warriors hue transformation to the already-composed effects PAK, and `PortZwEffects_BuildWarriorPak()` invokes it automatically when any colour override is configured:
- `skill_colour[0..1]`: Blast 1 effect packs in parts 0 and 1;
- `technique_colour[0..2]`: Blast 2 / Ultimate effect packs in parts 2, 3 and 4;
- `aura_colour`: recursively visits the common-effects pack in part 5 and tints its nested effect packs, including the common aura-related visuals.

The colour transform preserves low-saturation/near-black colours, derives the donor effect's dominant hue from saturated colour keys, and preserves inverse-colour effects by detecting colours on the opposite side of the hue wheel. It handles the three source payload families: float colour-key tables (192/320-byte records), `V000` colour animation keys, and texture palettes (16/256 colours). Palette alpha and unrelated data are left intact. BGR input values are masked to 24 bits.

This is a binary effects-pack transformation only: it does not yet update the character's live aura preset, transformation-aura configuration, or per-player runtime aura state. Tests cover a red-to-blue skill effect palette, recursive green aura tinting in common-effects part 5, and the automatic tint pass through the full effects PAK builder; tests have not been executed.


## 23. The native root node must be present in every composed model

`BtlObjPose_CalcMatrices` walks the model's parent-first bounds list and resolves each `BobjBone.id` through `BtlObj_GetNode`. After the walk it unconditionally resolves node 0 again to write `xf.rootPos`. `BtlObj_GetNode` indexes `parts.first[162]` and does not check for a missing entry. Since `BtlObjMdl_AllocParts` walks `obj->mdl.meshes` in file order, allocates one part per mesh record, and fills `obj->parts.first[node]` with the first record for each node. `BtlObjPose_CalcMatrices` walks that same native mesh-record list parent-first and then resolves node 0 unconditionally. The root therefore must be present and first in the record hierarchy; this is not an assumption that the PAK parser's record list is a separate mesh-only table. `PortZwPak_ValidateNativeModel` requires `PORT_ZW_MODEL_ROOT_NODE` (0) as the first mesh/skeleton record, not merely present later in the list. The pose walk starts at the first record with the object's transform already on the matrix stack; moving node 0 later would make the hierarchy use the wrong parent matrix even if the final root lookup succeeded. The PAK regression fixture checks both a missing root and a root that appears only in a later record. This is a structural preflight only: it does not establish that every animation, hitbox, or chain node required by a particular fighter is present.


## 24. Portable Z Warriors recipe persistence

`port/src/plat_zw_recipe.c` now provides a small host/native-independent `key=value` recipe store for the editor integration. It reads and writes the original `warrior.txt` style without hard-coding the full editor schema yet. Unknown keys and their relative order survive a read/edit/write cycle, duplicate keys retain last-value semantics, and callers can set or remove fields without discarding unrelated recipe data. Parsing is transactional; malformed/oversized fields, embedded NULs, invalid keys, and output buffers that are too small are rejected. The standalone `test_zw_recipe.c` is included in `run_zw_tests.sh`. The recipe module and its focused test were compiled and executed locally with AddressSanitizer and UndefinedBehaviorSanitizer; the complete six-suite runner and GitHub Actions workflow have not yet been run.

This is the persistence layer, not the character editor: it does not yet resolve fighter names to donor resource IDs, invoke the model/animation/effects builders, produce a package, or expose Android UI. Those are the next integration tasks. The host test has been added but has not yet run in GitHub Actions.


## 25. Recipe donors now resolve into the native composer

The recipe module now maps the original twelve `warrior.txt` part keys (`hair` through `accessories`) and their `+` overlay counterparts to the exact `PortZwPartSlot` order used by `PortZwCompose`. `PortZwRecipe_ResolveDonors()` accepts a caller-supplied donor-name resolver, resolves all selected primary and overlay models into a temporary selection, and copies the result to the caller only if every requested donor resolves. This deliberately keeps roster-name/mod-folder lookup and resource loading outside the parser, while providing the missing adapter between a saved recipe and `PortZwCompose_BuildRecordPlanEx()`.

The regression test covers primary hair, a separate hair overlay, an untouched empty slot, invalid slot indices, resolver failure, and transactional output preservation. The workflow runner includes this test. A new push was made to trigger the host workflow, but the GitHub Actions run is not yet visible through the available run lookup; do not treat the complete host suite as passed. No Android build or APK was started.


## 26. Core recipe roles and source-compatible defaults

`PortZwRecipe_ResolveCore()` now exposes the core donor roles as a typed view for the next build coordinator: `body` and `moves` are required; `effects` and `voice` default to `moves`; `stance` defaults to `body`; and `style` remains optional. These defaults match the original Z Warriors builder's documented behavior. The returned strings are borrowed from the recipe object, so the recipe must remain alive and unchanged while they are used. Tests cover required-field errors, defaults, and explicit overrides.


## 27. Extended layers and tail recipe resolution

`PortZwRecipe_BuildExtraLayers()` now resolves the source format's four `extra1`..`extra4` entries against the same inspected-model catalogue used by primary part donors. Each entry accepts the source syntax `slot:fighter` or `slot:fighter, costume N`, with the legacy comma separator accepted for Studio recipes. The twelve ordinary slots map directly to the compositor's slot enum. The thirteenth source slot, `tail`, maps to `PORT_ZW_SLOT_EXTRAS` and sets the compositor's tail-chain filter, which keeps only waist/hip tail chains. Missing, ambiguous, or malformed donors reject the complete four-layer selection without changing the caller's output. Host regression coverage now checks ordinary hair layer, tail layer, empty layers, and invalid-slot rollback.

This adapter does not yet load the donor PAK bytes, create the resource catalogue, compose a final 252-part model, or package an Android-installable creator. The resource-loader/build coordinator remains the blocking integration stage.


## 28. Legacy grouped part keys and explicit empty slots

`PortZwRecipe_BuildDonors()` now expands the original grouped part keys before applying individual slot overrides: `torso` selects chest and waist, `arms` selects upper arms, forearms, and hands, and `legs` selects hips, shins, and feet. The same group names with a leading `+` populate the corresponding overlay bank. An explicit individual key such as `hands=` or `+feet=` takes precedence over its grouped value, matching the original recipe's per-slot assignment behavior.

Part donor values also accept the original `none` sentinel. It is translated into the composer's `selected=1, empty=1` state, so the chosen body part is deliberately removed rather than silently leaving the body geometry in place. The donor build remains transactional: malformed or unresolved non-empty donor names fail without changing any output argument. Host regression cases cover grouped torso/arms, overlay legs, and an individual empty-slot override. This remains a recipe-to-inspected-model adapter; it does not yet discover/load the Android resource files or produce an installable creator.


## 25. Recipe-to-composer resolution and host verification

The recipe layer now resolves more than raw `key=value` text:
- `PortZwRecipe_ValidateCore()` requires a non-empty `body`; `moves` defaults to the body when omitted. `effects` and `voice` default to moves, `stance` defaults to body, and `style` remains optional.
- `PortZwRecipe_ResolveDonors()` resolves the twelve individual creator slots and their `+slot` overlay keys through a caller-provided resource resolver. The caller retains control over how roster names and costumes map to inspected model resources.
- `PortZwRecipe_BuildDonors()` resolves against a typed catalogue, accepts costume suffixes and case-insensitive fighter names, expands the legacy grouped `torso`, `arms`, and `legs` keys, and treats `none` as an explicit empty slot. Individual slot keys take precedence over grouped keys. All outputs are committed only after every requested resource resolves.
- `PortZwRecipe_BuildExtraLayers()` resolves `extra1` through `extra4`, including the tail layer, into the compositor's extended-layer descriptors. Invalid slot names or unresolved models reject the whole operation without partially changing the output.

The host workflow now passes all seven suites: native PAK parsing, mesh composition, character decoding, package loading, identity, runtime resource staging, and recipe persistence/resolution. The recipe suite covers core defaults, grouped slots, explicit empty slots, overlay donors, extra layers, case-insensitive catalogue matching, costume selection, and transactional failure. The result is available in the [Z Warriors host-test workflow](https://github.com/SCPMisakiStar/DragonLR/actions/runs/53065813413).

This verifies the portable parsing and composition foundation only. Android UI, preview rendering, file save/import integration, complete package generation from Android resources, and playable custom-fighter enablement are still outstanding. No APK was produced by this host-test run.

## 29. Extra-layer recipe slot normalization

The recipe adapter now accepts extra-layer target names case-insensitively and trims surrounding spaces or tabs. For example, `extra1= Hair :Raditz, costume 1` resolves to the hair slot, and `extra4= ACCESSORIES , Vegeta` resolves to accessories. The original creator's accepted slot vocabulary remains unchanged: hair, head, face, chest, waist, upperarms, forearms, hands, hips, shins, feet, accessories, and tail.

This normalization applies only to the target-slot token. Donor resolution still requires an exact catalogue identity (fighter-name comparison is ASCII case-insensitive) and an exact costume number. The original Dragon Rage creator also supports `mod/<folder>` references by consulting its Mod Manager registry; Fusion's recipe catalogue does not yet discover those folders. A future Android resource-provider must explicitly resolve that prefix and map its selected base/costume resources into catalogue bindings. Treating a `mod/` string as an ordinary roster name is not sufficient.

The change and regression cases are committed. They have not been reported as passing a complete host test run; no APK was built.

## 30. Original resource-provider contract: roster files versus Mod Manager folders

The original Dragon Rage loader separates a donor's identity from the bytes used to build it. A roster fighter is addressed by its numeric character ID; a mod fighter is registered from the exact folder name after the `mod/` prefix, then resolved through the Mod Manager. The original keeps those mod references in a stable per-build table (base ID 10000, up to 64 entries), rejects a missing/self-referential source, reads the mod's metadata, and obtains its roster template through `target_of()`.

The original file-kind mapping is explicit: model PAK kinds 0..9 use `MODEL_FILE + who * 10 + kind`; the face file uses `FACE_FILE + who`; the two gauge-face kinds use `DATA_FILE + who * 2 + side`. For a mod reference, `warrior_src()` first asks `mod_file()` for that kind and, only when the mod has no override, falls back to the corresponding file of the mod's template fighter. This means a mod donor is not equivalent to loading the template fighter's stock model: individual mod overrides must win, while missing kinds inherit from the template.

Fusion's native `File_LoadSync(id, ...)` and `File_OpenById(id)` are AFS-partition readers. `File_LoadSyncByName(path, ...)` is a separate path-based read route, but neither interface by itself supplies Mod Manager discovery, `target_of()`, per-kind override precedence, or a safe mapping from recipe strings to source paths. The existing custom-package storage interface is also not a substitute for this provider: it reads allow-listed assets from a declared package, not arbitrary stock roster IDs or Mod Manager directories.

Consequently, the next integration layer must expose a provider with two distinct resolution paths:
1. **Roster source:** resolve fighter identity plus costume to the correct stock model/resource IDs, then load through the native file system.
2. **Mod source:** resolve the exact folder through the active Mod Manager registry, reject the currently-built folder, resolve its template fighter, and load each kind from the mod override first or the template's stock resource second.

The provider must return validated, owned byte buffers (or clearly documented borrowed buffers) for model PAK, texture, chain, animation, effects, voice, and other required resource roles. It must not modify the global `File_Request` path or vanilla resource lookup. The current recipe catalogue remains a test seam for already-inspected model metadata; it is not yet this provider, and the Android creator is not installable at this stage.

### Fusion file-layer boundary confirmed

A direct audit of `port/src/plat_file.c` confirms that the current host file layer implements a **path overlay**, not a Mod Manager character registry. `Port_FilePath()` checks `BT3_MODS/<disc-relative-path>` (or `<BT3_DATA>/mods/<disc-relative-path>`) before the extracted stock file, and the AFS reader uses the same general overlay behavior. It does not enumerate named character folders, parse a character's template fighter, or implement the original creator's per-kind `mod_file()` lookup.

The existing `PortCharacterStorage` callback is deliberately package-scoped: `PortCharacterLoader_LoadAssetWithStorage()` first asks `PortCharacters_ResolveAsset()` to authorize a path from a registered package manifest. It must not be widened to arbitrary Mod Manager paths as a shortcut.

This narrows the safe implementation plan: keep stock AFS resource reads on the existing file layer; add a separate, explicit Z Warriors provider for recipe donor references and Mod Manager folder metadata; and let that provider call a constrained file-reading backend for verified paths. Do not change global file overlay precedence or stock `File_Request` behavior. Android folder enumeration, metadata schema, and per-kind mod override mapping still need to be implemented and tested before `mod/<folder>` recipes can be declared supported.

### Original Mod Manager per-kind fallback rules

The original `mod_file()` behavior is narrower than a generic “use template if missing” rule. It first checks the requested mod resource. If absent, damaged model kinds 4..7 fall back to the corresponding undamaged kind 0..3, then to the mod's base model kind 0; model kinds 1..3 fall back directly to kind 0. Other kinds do not use those substitutions in `mod_file()`; the caller's later template-fighter fallback handles them. The provider implementation must preserve this order and distinguish a missing override from a malformed or unreadable override (the latter must fail safely, not silently select a different resource).

For new fighters, `target_of()` selects `tmpl` when available and otherwise `chara`; for ordinary replacement mods it selects `target` when available and otherwise `chara`. This distinction is required for correct base-skeleton fitting and resource fallback. The current Fusion branch has no equivalent registry implementation in the Z Warriors path yet.


## 26. Launcher recipe editor shell

The Android Launcher now exposes `EDITOR Z WARRIORS · RECETAS` from Mods > Personajes. It creates and edits `warrior.txt` files under `gamedata/mods/warrior-recipes/`, uses atomic writes, preserves unknown recipe keys when editing an existing file, and exposes the core fields, all twelve primary part slots, and four extra-layer entries. It is intentionally labelled as a recipe-preparation screen: it does not yet show a 3D preview, resolve the Android resource catalogue into donor model bytes, build the final model/animation/effects package, or enable custom combat. The Java UI has not been exercised in an Android build in this turn; the passing host workflow verifies the native recipe and compositor foundations only.

### Typed donor identity parser added

Fusion now exposes `PortZwRecipe_ParseDonorIdentity()`, a parsing-only boundary that classifies a recipe reference as either a roster fighter or a Mod Manager folder. It preserves the exact folder spelling after `mod/`, parses the optional costume 1..4, and rejects empty folder names, path separators, colon characters, control characters, and dot traversal names. The parser does not enumerate folders, inspect metadata, open files, or claim that a mod donor is loadable; those operations remain the responsibility of the not-yet-implemented provider. Separate `PortZwRecipe_ResolveDonorsTyped()` and `PortZwRecipe_BuildExtraLayersTyped()` callback boundaries now pass the parsed donor kind, exact name, and costume to a future provider, instead of forcing that provider to re-parse an untyped string. The primary-slot resolver handles the `none` sentinel; both APIs commit their output arrays only after every requested reference resolves. The catalogue-backed extra-layer API now delegates through the same typed boundary for compatibility. These are resolver contracts only: they do not themselves provide Mod Manager discovery or resource loading. Tests were added for roster references, costumes, case-insensitive prefix recognition, folder-name preservation, rejected traversal/separator inputs, typed callback dispatch for primary and extra layers, `none`, and transactional failure. These tests have not yet been executed as a complete host suite.


### Typed Z Warriors resource-provider core

Fusion now has a separate `plat_zw_provider` interface for resolving one resource kind from a parsed roster or `mod/` reference. It is intentionally independent of the global file overlay and the package-scoped custom-character loader. Its callbacks separate roster-name lookup, Mod Manager metadata inspection, mod override lookup, and stock roster file lookup.

The resolver applies the original `target_of()` contract: new fighters use `tmpl` when present, otherwise `chara`; replacement mods use `target` when present, otherwise `chara`. It applies an explicit costume to model kinds 0..7, leaves animation/effects and portrait/gauge kinds unchanged, and owns the original mod override fallback order: kinds 4..7 try the requested damaged kind, its undamaged counterpart, then base kind 0; kinds 1..3 try the requested kind, then kind 0. Only after all applicable mod candidates are absent does it fall back to the selected template fighter. An unreadable or invalid override is a hard failure, not a missing-file fallback. Self-reference is rejected, and output paths are only published after a successful resolution.

This is the first executable provider core, not yet the Android filesystem adapter: callbacks still need to be backed by the real Mod Manager folder registry, its `mod.txt` metadata parser, and safe Android file access. In particular, the provider does not yet scan folders or parse `mod.txt` itself. Host tests now include roster mapping, explicit costume selection, mod override precedence, template fallback, malformed-override failure, and self-reference rejection; the full host runner has not yet been executed in this environment.


## 31. Dragon Rage mod metadata compatibility parser

The original Mod Manager's `mod.txt` uses one `key=value` pair per line. The compatibility fields that determine a donor's stock fallback are:
- `mode=new` versus `mode=replace`;
- `target=<roster id>` for replacement mods;
- `template=<roster id>` for new fighters.

The original `target_of()` rule is conditional: a new fighter uses `template` when present and otherwise the fighter inferred from its scanned files (`chara`); a replacement uses `target` when present and otherwise `chara`. Other metadata such as voice, items, portraits, transformations, and author information is not needed to locate model resources and must not be mistaken for donor identity.

Fusion now has `PortZwProvider_ParseModMetadata()`, a bounded parser for this resource-resolution subset. It preserves the exact folder name, defaults target/template/chara to -1, accepts comments and surrounding horizontal whitespace, and rejects invalid mode values, malformed numeric fields, overlong lines, embedded NUL bytes, oversized metadata, and unsafe folder names. The caller still supplies `chara` after scanning/classifying the folder's actual resources; metadata alone cannot infer it.

This parser is not yet an Android folder scanner. The platform adapter must enumerate immediate child directories under `<BT3_DATA>/mods`, read each folder's `mod.txt`, scan resource files under the original bounded depth/budget rules, validate PAK contents and sizes, and provide exact-kind paths to `PortZwProvider`. Until that adapter exists, the new parser and provider remain a host-side compatibility core and no in-game creator availability is claimed.


## 32. Bounded Mod Manager folder registry

A registry layer now sits between the platform's filesystem callbacks and the resource provider. `PortZwProvider_BuildRegistry()` enumerates immediate mod-folder names through a narrow callback contract, reads each optional `mod.txt`, parses its compatibility metadata, and publishes the registry atomically only after the scan completes. `PortZwProvider_FindMod()` performs exact, case-sensitive folder lookup, matching the original mod-reference table's folder identity.

The registry is capped at 256 folders, rejects unsafe names and duplicate folders are ignored. A missing `mod.txt` is allowed (the original loader also starts with replacement/default metadata); an unreadable or malformed metadata file aborts the scan rather than publishing a partially trusted registry. Reaching the cap without an explicit end-of-list is treated as overflow, not as a complete scan.

The callbacks deliberately do not assume POSIX `DIR*` or an Android path implementation. The next platform-specific step is to supply callbacks backed by Android's app-private `gamedata/mods` directory, then implement the original recursive resource scan (depth 4, budget 3000 entries), filename/content classification, archive-number mapping and PAK validation. Until then this is a tested-by-design interface and implementation, not a live Android folder browser; tests have been added but the suite has not yet been executed in this environment.


## 33. Stock archive index mapping

The provider now exposes `PortZwProvider_MapArchiveIndex()` as a pure mapping helper. It accepts the platform's actual `MODEL_FILE`, `FACE_FILE`, `DATA_FILE`, and roster-count constants rather than duplicating game-table values in the portable provider. Given the zero-based archive entry index used by extracted filenames such as `(2002)`, it converts to the game's one-based file ID and maps model entries to fighter/kind 0..9, face entries to kind 10, and the two per-fighter gauge-data entries to kinds 11 and 12. Non-character archive entries return “not mapped”; output parameters are not changed on that path.

This separates archive-number interpretation from directory traversal and content inspection. The remaining scanner must still verify that the resource content agrees with the archive slot (model PAK for kinds 0..7, animation PAK for kind 8, effects PAK for kind 9), reject unrelated face/voice/scene indices, and avoid assigning a file to a fighter based only on its filename. The original content classifier relies on PAK table-of-contents counts (model 200..319 entries, animation 320..1023, effects 1..32) and portrait validation; this repository's native PAK validation should be reused or adapted before accepting a scanned resource.

The archive mapping helper has focused test cases for model, damaged-model, face, gauge-data, and unrelated indices. The complete host test runner remains unexecuted, so these additions are not reported as passing tests.


### Resource filename/content classification

The portable provider now exposes `PortZwProvider_ClassifyResource()`, matching the legacy Mod Manager's filename rules for costume PAKs, damaged-costume PAKs, animation/effect PAKs, face-image CDBT/UNK files, and unknown model PAKs. The caller supplies the result of content inspection rather than allowing a filename alone to prove that a file is a valid model. For an otherwise unlabelled model, the helper selects the first unoccupied clean-costume slot; if all four are occupied, it rejects the candidate. Voice-named PAKs are not classified as model resources.

The provider also exposes `PortZwProvider_InspectPakFile()`, which uses the native PAK table inspector and the original Dragon Rage entry-count bands (200–319 model, 320–1023 animation, 1–32 effects). It verifies that the inspected file size still matches the enumerated size. The new POSIX/Android filesystem adapter uses this inspector for both `.pak` and `.unk` containers, and accepts portraits only when the CDBT header passes the legacy width/payload validation; extensions alone are not proof. Other portrait formats such as the original CDBT representation still require a dedicated decoder/validator.


### Archive-index mapping

Added `PortZwProvider_MapArchiveIndex()` for unpacked archive filenames such as `Name(2002).pak`. It maps the archive's zero-based file number to the roster fighter and resource kind using the original model, face, and character-data ranges. Model slots are accepted only when the inspected content agrees with the slot: model PAK for costumes/damaged costumes, animation kind 8, or effect kind 9. Unrelated archive entries and mismatched file contents are rejected.

The helper currently uses the donor project's 161-entry roster table size. Before it is wired into the scanner, that constant must be reconciled with Fusion's actual roster build/configuration rather than assumed portable across game variants. The scanner still needs bounded recursion, symlink-safe path traversal, content inspection, and first-file-wins collection.


Archive-index mapping exposes two deliberately distinct entry points: `PortZwProvider_MapArchiveIndexWithLayout` accepts the archive offsets and roster count from the active game tables; `PortZwProvider_MapArchiveIndex` is the compatibility helper with the currently documented provisional constants. Face and character-table indices can infer a fighter identity, but only model slots 0–9 are eligible for model-resource collection. The Android scanner must not treat face/gauge or table entries as model PAKs.


### Unified filesystem donor provider

`PortZwProvider_InitFilesystemProviderFromEnv()` now assembles the complete provider from `BT3_MODS`: it builds the immediate mod registry, supplies canonical roster-name lookup, scans one mod folder on demand, rejects multi-fighter batch folders as donors, and caches that folder's resource scan for the subsequent `mod_file` requests. Mod resource paths are rechecked with `lstat` and size comparison before being returned. The same provider exposes the stock archive fallback for model kinds 0–9, face portraits (kind 10), and per-side data (kinds 11–12). The provider is now usable by the native recipe builder without a separate app-specific callback implementation.

### Stock archive path bridge

`PortZwProvider_StockFileFromArchive()` maps `(fighter_id, kind 0..9)` to the global file ID `MODEL_FILE + fighter_id * 10 + kind`. It first asks `Port_FilePath()` for a loose override using the game's PT1/PT2 ID translation; if no loose file exists, it returns an internal `@afs:<global-id>` token. The Android runtime loader recognizes that token, reads the stock PAK through `File_GetSize()`/`File_LoadSync()`, obtains the exact PAK length from its final offset-table entry, copies the data to owned memory, and releases the game-heap buffer with `Heap_Free()`. Host fixtures verify the loose-path mapping, AFS fallback token, invalid kinds and out-of-range roster IDs.

### Resource-set creation and atomic character-package install

`PortZwRuntime_BuildResourceSetFromProvider()` now assembles the complete native resource set: composed model PAK, generated moves/effects PAKs, stance animation, voice/style donor models, body portrait CDBT, base roster ID, and both side-data blobs. Core donor identities now accept either stock roster names or `mod/<folder>` references. AFS reads distinguish PAKs, CDBT portraits, and fixed-size side data; portrait and side-data resources are validated before the set is published.

`PortZwRuntime_InstallRecipePackageFromAndroid()` is the save/install path. It builds the provider from `BT3_MODS`, checks the engine transfer capacities, writes the resource files and `character.json` into a private temporary directory, then atomically renames the directory into `BT3_CHARACTERS` (or `BT3_MODS/characters`). It refreshes the custom-character registry and returns the new runtime ID only if the package is discovered successfully. Voice and the runtime `side_data` role are left empty so the engine can retain stock fallback through `base_character_id`; the two resolved side-data blobs are preserved as auxiliary package assets.

The launcher UI is already wired to the native installer: `ZWarriorsRecipeEditor` calls `ZWarriorsPreviewNative.nativeInstallRecipePackage()`, implemented in `zwarriors_preview_bridge.cpp` and linked into `libmain.so` by `port/android/build.sh`. The bridge supplies a launcher-side `File_LoadSync` shim that reads the game's extracted `pzs3usN` resources under `BT3_DATA`, then invokes `PortZwRuntime_InstallRecipePackageFromAndroidEx()`. The installer returns both the package runtime ID and the resolved moves donor's base fighter ID; the Java screen opens `ZWarriorsPreviewView`, whose GLES3 renderer supports orbit and zoom. Package IDs are stable (`zw-<recipe-slug>`), so regenerating a recipe atomically replaces only a package carrying the Z Warriors creator marker.

The package contains the composed model, generated moves/effects, portrait, stance/voice/style donor assets, and both side-data blobs. It registers the four resources currently consumed by the custom battle runtime; voice and the single side-data role remain empty so stock resources can fall back through `base_character_id`. Host tests cover provider scanning, AFS-path decoding, optional resource roles, registry refresh, package replacement guards, and preview-ID failure transactionality. A successful build using a real game-data installation and an Android device has not yet been exercised, and no APK has been compiled in this work. The in-game battle selection/staging path still needs an on-device validation pass before the generated fighter can be called fully playable.

### End-to-end native recipe composition entry point

Fusion now has `PortZwRuntime_BuildRecipeModel()` in `plat_zw_runtime.c`. It accepts a parsed recipe plus a typed donor-PAK loader callback, resolves and caches the body/part/overlay/extra-layer models, validates each native PAK, extracts the mesh/texture/chain parts and texture picture/ramp counts, constructs the 30-origin source tables, builds the record plan, and calls the existing native mesh/texture/chain composer. The output PAK and texture remap are committed only after the existing composer has produced and validated the final model. It is bounded to 29 unique model donors and the existing 9 MiB per-resource limit. `PortZwRuntime_BuildRecipeModelFromProvider()` adds owned file loading and caching; `PortZwRuntime_BuildRecipeModelFromAndroid()` initializes the real `BT3_MODS` registry and reads stock PAKs through the game's AFS loader. That game-process convenience API uses `File_LoadSync()`, which pumps the CRI main loop, so it must run on the game main thread after AFS partitions are ready. The launcher integration does not call that convenience API: `zwarriors_preview_bridge.cpp` provides a file-backed `File_LoadSync()` shim over extracted `pzs3usN` resources and calls the package installer from the launcher worker thread.

The recipe editor, native package installation, and GLES3 orbit/zoom preview are now connected in the launcher. The generated package is registered as a custom character without replacing stock fighters. The remaining release gate is to validate the installed package through the live game's character-selection and battle resource-staging path on an Android device; the host/native compile checks alone do not establish in-battle playability.

### Android filesystem registry and per-folder scan entry points

The POSIX adapter now also implements the Mod Manager's immediate-folder registry callbacks. `PortZwProvider_InitFilesystemFolderOps()` validates the shared mods root, enumerates real child directories in lexical order, rejects symlink directories and special files, and reads only a regular, non-symlink `mod.txt` bounded by the metadata capacity. Missing metadata retains the legacy default replacement settings. `PortZwProvider_InitFilesystemFolderOpsFromEnv()` obtains the root from `BT3_MODS`, while `PortZwProvider_InitFilesystemModScan()` constructs a safe per-folder scan root and uses the built-in roster resolver and authoritative archive layout constants. These APIs are callable from Android native code, but are not yet wired to the creator screen or invoked by the game bootstrap.

The PAK classifier was adjusted to mirror the original `pak_count()` header bounds and entry-count bands instead of requiring the stricter modern inspector's entire offset table to end exactly at EOF. This is only classification: a candidate must still pass native model/PAK validation before it can be used for preview or gameplay. The scanner also mirrors the original Mod Manager's ignored file extensions, voice exclusions, portrait helper exclusions, and 9 MiB per-resource load ceiling.

### Bounded Mod Manager resource scan

Fusion now contains a platform-neutral recursive scanner entry point, `PortZwProvider_ScanMod`. Its filesystem adapter supplies stable directory enumeration, symlink metadata, file sizes, inspected content kinds, and fighter-name resolution. The core scanner enforces the original four-level recursion limit and a 3,000-entry budget, skips hidden entries and symlinks, rejects unsafe entry names and overlong relative paths, and publishes results only after a complete successful scan. It records at most eight distinct fighter IDs and the first valid resource for each of eleven supported kinds (four clean models, four damaged models, animation, effects, and portrait).

Archive-numbered names are checked against caller-supplied game table offsets and roster count. Model slots must match inspected PAK content (model, animation, or effects); portrait indices require validated portrait content; character-table entries are deliberately ignored as importable files. Non-archive filenames use the existing filename/content classifier and a platform callback to infer the fighter.

Android's native loader establishes `BT3_MODS` before entering the game thread. On the current Android layout it points to the shared external app-storage directory `gamedata/mods` (the same folder used by Lua mods and disc-file replacements), while downloaded Extra modules live separately under `BT3_MODS_PRIVATE`. The Z Warriors Mod Manager scanner must use `BT3_MODS` as its root and must not merge the private Extra-mod directory into the user-imported fighter registry. Fusion now also exposes `PortZwProvider_InitFilesystemScan()`, a POSIX adapter intended for Android's app-private/shared filesystem path. It enumerates each directory in lexical order with `scandir`/`alphasort`, uses `lstat` to reject symlinks and special files, reports regular-file sizes, and delegates fighter-name resolution to a caller-supplied callback. It inspects `.pak` and `.unk` containers through the native PAK inspector and validates CDBT portrait headers using the legacy width/payload bounds; generic PNG/JPEG files are not accepted as game portraits. The adapter root must be the already-configured `BT3_MODS` path; it does not guess or hardcode the Android package path and does not touch `BT3_MODS_PRIVATE`. Its context must outlive the scan operations. The original Dragon Rage source confirms the layout constants `MODEL_FILE=0x590`, `FACE_FILE=0x2f9`, `DATA_FILE=8`, and a 161-entry roster. Fusion now exposes these constants and imports the canonical 161 filename prefixes, with a compile-time count check and a case-insensitive filename-to-roster resolver. Portrait inspection now mirrors the original `portrait_ok()` CDBT header bounds rather than accepting PNG/JPEG signatures. The adapter initializer has tests for valid/missing roots, callback binding, and a real temporary directory containing a CDBT portrait plus a symlink. The adapter is not yet called from the Android game bootstrap, and the full host suite still needs a clean passing run.

## 34. Android shared-mod registry bootstrap and AFS-backed source loading

The Android game-thread entry now initializes the Z Warriors folder registry from the already-established `BT3_MODS` environment variable. It uses the shared `gamedata/mods` tree and deliberately excludes the private Extra-module directory. App-owned `characters` and `warrior-recipes` directories are filtered out so they cannot appear as donor fighters. Root paths are normalized before `lstat`, preventing a trailing slash from bypassing the symlink-root check. The registry is bounded, metadata parsing is transactional, and initialization failure is logged without preventing vanilla game startup. The registry and filesystem context remain alive for later creator operations.

`PortZwProvider_InitFilesystemProviderFromEnv()` builds the full provider on demand. It resolves roster names against the generated 161-entry roster tables, scans a donor mod folder only when that donor is requested, rejects multi-fighter batch folders as a single donor, and resolves missing model overrides through the donor's target/template fighter. Exact loose overrides are preferred; absent loose stock files are represented as global AFS references.

The runtime loader now handles both source forms:
- Loose mod/stock paths are opened with `O_NOFOLLOW`, checked with `fstat`, bounded to the model-buffer limit, and copied into temporary owned memory.
- `@afs:<global-id>` references are read through `File_GetSize` and `File_LoadSync`; the engine-heap buffer is released with `Heap_Free`, and only the exact PAK byte range from the final offset is copied into the temporary composition buffer.

The host test runner now links the provider into the runtime-composition test target and supplies engine-file stubs. Tests cover the Android `BT3_MODS` registry entry point, stock AFS partition translation, loose-path preference, AFS fallback reference generation, and runtime cleanup on malformed archive reads. The latest host workflow run for commit `4101f22` completed successfully, including the parser, composer, provider, and runtime targets. The filesystem registry tests also cover filtering the app-owned directories and rejecting roots supplied with trailing-slash symlink paths.

This confirms the offline donor-resource path and Android registry bootstrap; it does **not** yet mean the generated character is previewed in the launcher or inserted into a live battle. Those remain separate milestones.
## 35. Offline companion-resource composition

`PortZwRuntime_BuildResourceSetFromProvider()` now builds an owned, transactional resource set instead of stopping at the composed model PAK. It first composes the body's native model and part donors, then resolves the moves, effects, stance, voice, and style sources through the same filesystem/AFS provider.

- The animation output starts from the selected moves bank and applies the nine native animation categories, stance bank, finisher bank, Blast 1 donors, and Blast 2/Ultimate donors through `PortZwAnim_BuildWarriorPak()`. The melee/rush category remains owned by the moves fighter, matching the original builder.
- The effects output starts from the selected effects bank and applies Blast 1, Blast 2/Ultimate, effect overrides, and camera donors through `PortZwEffects_BuildWarriorPak()`.
- Stance, voice, and style source PAKs are retained separately in the result. Moves, voice, and style are restricted to roster identities as in the original Z Warriors contract; appearance, stance, effect, and technique donors can use mod folders.
- Animation payloads and effects PAKs are revalidated after composition. The resource-set output and texture remap are committed only if every required source and output passes validation. `PortZwRuntime_FreeResourceSet()` releases all owned buffers.

This is still an offline preparation stage: the voice donor PAK is preserved but its voice/lip entries are not yet transplanted into the composed model; style donor stats and Technique Lab edits are not yet applied by this runtime entry point. The resulting model/animation/effects set is not yet written into an installable fighter folder, previewed, or bound to a live `BtlResSlot`. No battle loader or vanilla character table has been changed.
## 36. Launcher package generation and isolated 3D preview

The Android launcher now exposes the recipe editor from the character catalog. `GENERAR E INSTALAR · VISTA 3D` serializes the current recipe, invokes the native resource builder, installs or atomically updates the stable `zw-<slug>` custom-character package under `BT3_MODS/characters`, refreshes the launcher package registry, and opens a dedicated GLES3 preview view.

The preview renderer receives the installed `model.pak` and the resolved `moves_character_id`; its model is the already-composed native PAK, so the preview's optional donor-composition and paint hooks are intentionally inert. It plays the base MOVES fighter's animation for the showroom. The composed animation/effects banks are stored in the package and consumed by the custom-character runtime; the current showroom does not yet preview every custom technique or camera override.

The launcher stock-resource bridge reads extracted `pzs3us1` files or extracts individual entries from raw `disc/DATA/PZS3US1.AFS` / `PZS3US2.AFS` into a hidden bounded cache under `BT3_MODS/.zwafs-cache`. The preview stage/CHD adapter is intentionally stubbed: character preview works with extracted files or raw AFS archives, but a CHD-only installation is not yet supported by this launcher-side builder. The live game's renderer and vanilla stage path are not modified.

The generated package includes validated model, animation, effects, portrait, and side-data resources. Voice and style source PAKs are preserved as package assets, but voice-audio transplantation and style/stat transfer are still pending. This limitation is shown in the editor. The next verification step is on-device testing of install, preview, character-select discovery, and battle resource staging; no APK is built or published by the validation workflow.