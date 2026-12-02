# OneKoma 3D Preparation and Optimization Architecture

**Status:** PROPOSED. No 3D pipeline is implemented in this repository.
**Objective:** Turn imported 3D models into production-ready, resource-efficient assets that KomaPaint can use, without destroying originals or promising impossible fidelity.

---

## 1. Why this matters

Artists import dense models (sculpts, photogrammetry, marketplace downloads) that are far more expensive than their on-canvas appearance requires. On a 4 GB laptop or 6 GB tablet, one such model can exhaust memory and stall painting. Existing DCC tools can optimize, but the workflow is manual, technical, and disconnected from the painting application. OneKoma's differentiator is a **guided, measurable, non-destructive preparation pipeline** whose approved output appears directly in KomaPaint's Asset Manager.

## 2. Scope boundaries

**In scope (PROPOSED):**

- Import and conversion to a canonical runtime format (glTF 2.0/GLB).
- Inspection of geometry, materials, textures, UVs, rigs and estimated resource cost.
- Deterministic optimization: LOD generation, mesh simplification, texture resizing/compression, material consolidation, unused-data removal.
- Rig presence detection, rig/skin validation, and basic rig optimization (e.g. unused bones, excessive influences) where technically safe.
- Posing of prepared rigged characters for reference use in KomaPaint (later phase, after a feasibility gate).
- Versioned, non-destructive outputs with measurable before/after reports.
- Publishing approved versions to KomaPaint.

**Out of scope (do not reimplement):**

- Sculpting, retopology, UV unwrapping as a full DCC, texture painting as a full DCC, rigging as a full DCC, animation/compositing/rendering suite.
- Automatic "AI rigging" as a required feature. Research (RigNet, UniRig, RigAnything) shows neural auto-rigging exists, but it is model-heavy, quality-variable, and in some cases GPL/commercial or checkpoint-licensed. It may be evaluated later as an **optional, non-artistic technical assistant** under the OneKoma AI policy, never as a mandatory or hidden dependency.

## 3. Canonical format: glTF 2.0 / GLB (RESEARCH)

glTF 2.0 is a Khronos royalty-free runtime format supporting meshes, PBR materials, skins (joints + inverse bind matrices), morph targets, and node-transform animation. It is a delivery format, not a DCC editing format. OneKoma should:

- Use GLB as the canonical stored runtime asset.
- Preserve the original imported file as an immutable `source` version.
- Record conversion fidelity: unsupported features, missing textures, material approximations, axis/unit conversions, and rig transfer limitations.

## 4. Import and conversion (PROPOSED)

| Source | Approach | Notes |
|---|---|---|
| `.glb`, `.gltf` | Native parse | Preferred path |
| `.obj`, `.fbx`, `.dae`, `.3ds`, `.ply`, `.stl` | Assimp (BSD-3-Clause) → glTF/GLB | Per-format fidelity report; FBX support is imperfect in open libraries |
| `.blend` | Do not parse directly in v1 | Ask user to export glTF/FBX from Blender; document the workflow |
| Proprietary/other | Best-effort via Assimp if supported | Never claim universal support |

Import must be sandboxed against malicious files: bounded allocations, no embedded script execution, no external references fetched over the network, and texture paths resolved only inside the import root or explicit user-approved locations.

## 5. Inspection report (PROPOSED)

For each imported asset, OneKoma produces a deterministic, inspectable report:

- Geometry: triangle/vertex counts, mesh/primitive counts, degenerate triangles, duplicate vertices, bounding box, units/up-axis.
- Materials: count, shader model, texture references, missing textures, estimated material consolidation opportunities.
- Textures: dimensions, format, channels, mip presence, estimated decoded memory (`width × height × bytes/pixel`), color-space tags.
- Rig: presence of skins/joints, joint count, influences per vertex, unused joints, non-normalized weights, extreme transforms.
- Cost estimate: approximate GPU vertex/index memory, texture memory, draw-call estimate, and a "suitable for KomaPaint on R1/R2" assessment with explicit assumptions.
- Provenance: source file name, hash, import settings, converter versions.

## 6. Optimization techniques (PROPOSED)

### 6.1 Geometry and LOD

- Use **meshoptimizer (MIT)** for vertex-cache optimization, vertex-fetch optimization, mesh simplification, and LOD generation.
- Generate a small, fixed LOD ladder (e.g. LOD0 approved full, LOD1 ~50%, LOD2 ~25%, LOD3 ~10%) with per-LOD normalized geometric error from the simplifier.
- Preserve attribute seams/borders where possible. Where the simplifier cannot meet a target due to topology/seams, report the actual result rather than forcing a ratio.
- Offer a "sloppy" mode only as an explicit advanced option with a quality warning.
- Never overwrite the source. LODs are derived versions linked by `derivedFrom`.

### 6.2 Textures

- Downscale oversized textures to a user-selected maximum dimension, preserving aspect and color space.
- Generate mipmaps where the runtime benefits.
- Re-encode to a runtime-appropriate format supported by Qt/KomaPaint's renderer; record whether compression is lossless or lossy.
- Report decoded memory before/after, not just file size. A 4k RGBA texture is ~64 MB decoded regardless of PNG size.
- Never silently strip normal/ORM/alpha channels. Channel-packing changes require an explicit material-mapping report.

### 6.3 Materials

- Merge duplicate/equivalent materials where safe; report the mapping.
- Convert unsupported shader models to a documented PBR approximation; list lost features.
- Keep material consolidation conservative: visual change is possible and must be previewed.

### 6.4 Rig and skin

- Validate joint hierarchy, inverse bind matrices, weight normalization, and influence counts.
- Remove unused joints only on a derived version and only if no animation references them.
- Reduce excessive influences per vertex only with a measured deformation-error preview on a standard pose set.
- Do not claim automatic rigging in the initial release. A later feasibility gate may evaluate template-based humanoid rigging and optional research tools, subject to licensing and the OneKoma AI policy.

### 6.5 Caching

- Cache decoded thumbnails, inspection results and optimized outputs by content hash + settings.
- Cache is disposable, bounded, and visible. Eviction never deletes source or approved versions.

## 7. Measurable optimization (PROPOSED)

Every optimization produces a report:

| Metric | Before | After | Method |
|---|---|---|---|
| Triangles / vertices | | | exact counts |
| Normalized geometric deviation | n/a | | meshoptimizer error metric, scaled to object space |
| Texture decoded memory | | | exact from dimensions/format |
| Estimated total GPU/CPU memory | | | documented formula |
| Material/draw-call estimate | | | exact counts + documented assumptions |
| Rig influences / joints | | | exact counts |
| Visual comparison | | | fixed-camera turntable/pose previews + difference images |

**Honesty rule:** never claim "visually identical". Claim "within measured geometric error X" and "no detected difference in the supplied preview set", with the preview set attached. Artists approve based on evidence.

## 8. Approval and publishing workflow (PROPOSED)

1. Import → source version stored immutably.
2. Inspect → report generated.
3. Optimize → derived version(s) with metrics and previews.
4. Artist compares original/optimized (side-by-side, wipe, wireframe, fixed poses) and approves or rejects.
5. Approved version is published to the project projection.
6. KomaPaint Asset Manager shows the asset with an `Optimised` badge and the approved version. The original remains accessible in its selected storage location; any explicitly captured immutable source snapshot remains recoverable.
7. Re-optimization creates a new version; existing KomaPaint documents keep their pinned version until the artist updates.

## 9. KomaPaint consumption (PROPOSED)

KomaPaint's 3D support is a consumer, not an editor:

- Place an approved model as a reference/posing object in the illustration/comic/animation workflow (scope depends on Phase D/E and renderer capability).
- Choose LOD automatically by on-canvas size and device memory budget; the artist can override.
- Never load the original dense source when an approved LOD exists.
- If no approved version exists, show the source cost and ask the artist before inserting.
- On Android, only runtime-compatible GLB + approved LODs are packaged; OneKoma-only source/optimization data is excluded.

## 10. Technology and licensing evaluation (RESEARCH)

| Technology | Role | License | Assessment |
|---|---|---|---|
| **glTF 2.0 / GLB** | Canonical runtime asset | Khronos royalty-free spec | Recommended |
| **meshoptimizer** | Simplify, LOD, vertex/index optimization | MIT | Recommended; attribution required in notices |
| **Assimp** | Multi-format import/conversion | BSD-3-Clause (static linking allowed) | Recommended for import; fidelity varies by format |
| **Qt Quick 3D** | 3D preview/rendering in Qt Quick | **GPLv3 or commercial only** (not LGPL) | **Blocked for the current proprietary-draft/LGPL-compatible distribution unless the project adopts GPLv3 or buys commercial Qt.** Do not add without an explicit licensing decision (ADR-006) |
| **Qt 3D** | Alternative 3D module | LGPL-3.0 | Deprecated and not shipped in Qt 6.8+ per Qt ecosystem reporting; not a safe foundation |
| **Custom QRhi/OpenGL/Vulkan/Metal renderer** | 3D preview/consumption | Qt LGPL-compatible if built on Qt essentials | Viable but high effort; evaluate after licensing decision |
| **SQLite** | OneKoma registry | Public domain | Recommended |
| **RigNet / UniRig / RigAnything** | Optional auto-rigging research | RigNet GPLv3/commercial; UniRig code MIT but checkpoints/data have separate terms; RigAnything research | Defer; optional technical assistant only, not a dependency |
| **Draco** | Mesh compression | Apache-2.0 | Optional later; adds decode complexity |
| **xatlas** | UV atlas generation | MIT | Optional later; only if material consolidation needs re-atlasing |

**Critical licensing finding:** Qt Quick 3D is GPLv3/commercial, unlike Qt Essentials (LGPLv3). KomaPaint's current draft licence is proprietary source-available and already conflicts with Qt LGPL obligations (a known blocker). Adding Qt Quick 3D would force a GPLv3 or commercial decision. This must be resolved before any 3D UI implementation. See `09-technology-and-licensing-evaluation.md` and ADR-006.

## 11. Performance requirements (targets, not claims)

- Inspection of a 1M-triangle model completes in < 10 s on R1 with < 512 MB extra RAM.
- LOD generation for a 1M-triangle model completes in < 60 s on R1, cancellable, with bounded memory.
- Texture optimization streams tiles/mips; a 16k texture does not require multiple full-size copies.
- KomaPaint insertion of an approved asset uses the selected LOD and stays within the document memory budget; it never loads all LODs simultaneously.
- Optimization never runs in the KomaPaint process.

## 12. Acceptance criteria (future)

1. Import a dense fixture model; source hash is preserved and recoverable.
2. Generate LODs with measured triangle counts and geometric error; no target is faked.
3. Texture memory reduction is reported from actual dimensions/formats.
4. Approve LOD2; only LOD2 appears in KomaPaint; original remains in OneKoma.
5. A document pinned to an older approved version does not change when a new version is published.
6. Missing/corrupt payloads are reported; no crash, no silent substitution.
7. The entire pipeline runs offline on R1/R2 without a discrete GPU.

## 13. Open decisions (UNRESOLVED)

- 3D rendering path for KomaPaint and OneKoma (licensing-dependent).
- Whether KomaPaint needs real-time 3D posing in Phase D/E or only rendered reference snapshots first.
- Canonical texture compression formats per platform.
- Whether auto-rigging is ever in scope, and under which licence/optional-package model.
- Whether optimization runs as a separate worker process for crash isolation.
- How to validate visual fidelity for rigged/deforming meshes (pose-set definition).