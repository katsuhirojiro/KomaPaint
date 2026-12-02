> **2026-12-02 review note:** See the [new audit index](../../audit/README.md) for the current branch baseline, corrected CI evidence, explicit review limits, and the proposed staged roadmap. This earlier report is preserved design context, not proof of implementation or approval.

# KomaPaint + OneKoma — Two-Application Architecture Report

**Date:** 2026-12-02
**Status:** Proposed architecture for review. No application source, build configuration, tests, or behaviour have been changed.
**Repository:** `katsuhirojiro/KomaPaint`
**Branch:** `arena/5a5c9850-komapaint`
**Baseline:** `0e983a2c4a1bb479e0f8bfdfcb4b17c5d59f8582`
**Architecture baseline:** `4c773574cdb2b31b3c3d804ef0f58f592ee651d0`
**Earlier editable Google Doc (historical; not revised):** https://docs.google.com/document/d/1eCFOM5nPYhCAgICmdAs46WpHl2OVqDm6Lq6hjj50mvs/edit

> This revision supersedes the earlier report and is proposed for project-lead approval. The companion Google Doc was created before this revision and is historical until explicitly updated; repository documents are authoritative for this revision. This report is the master summary. Detailed specifications live in the repository paths listed in §16. The earlier differentiator Google Doc remains the research/history companion. Nothing here is implemented or approved unless explicitly marked Accepted.

---

## 1. Product decision

KomaPaint and OneKoma are **two separate applications**, not one application with an internal module.

- **KomaPaint** remains the primary creative application for painting, brushes/materials, comics and 2D animation. Platforms: Windows, macOS, Android.
- **OneKoma** is a companion desktop production application for Windows and macOS, distributed alongside KomaPaint. It is not a KomaPaint panel, plugin or embedded module.
- **Android has no OneKoma app.** Android participates through portable project folders/packages.
- KomaPaint must work completely when OneKoma is absent, closed, uninstalled or never installed.
- OneKoma enhances the ecosystem but must not become a painting dependency or merely a new UI over KomaPaint's document system.
- No massive rewrite is authorized. Existing KomaPaint modules remain the foundation.

## 2. Responsibilities and boundaries

| Area | KomaPaint | OneKoma |
|---|---|---|
| Painting, brushes, materials, layers | Owns | No painting engine |
| Comics, 2D animation | Owns document types and UI | May track shots/scenes/versions, not painting |
| Asset Manager | Artist-friendly local library; reads approved OneKoma projection | Full catalog, references, versions, publishing |
| Project/reference management | Simple "Project references" category | Owns (N1 moved here) |
| 3D preparation/optimization | Consumes approved runtime assets only | Owns import, inspection, preparation, rigging, optimization, approval |
| Portable project transfer | Exports/imports `.pkoma` | Exports/imports `.pkoma`; manages larger projects |
| Local storage | Own `.koma` documents and local asset metadata | Private SQLite registry; publishes read-only projection |
| Offline operation | Fully offline | Fully offline |
| Platform | Windows/macOS/Android | Windows/macOS only |

**Non-negotiable boundaries:** KomaPaint never opens OneKoma's SQLite database, never writes OneKoma-managed directories, never requires a OneKoma process, and never silently replaces pinned assets. OneKoma never owns the painting canvas and never silently discards source assets.

## 3. KomaPaint architecture

**Verified existing at baseline:** sparse-tile canvas, CPU compositor, digital/realistic brush engines, material simulation, Brush Studio, layers/folders/references, selection/transform/levels, `.koma` save/open, recovery, docking, Android/desktop shells. Export, merge/flatten/duplicate layers, selection-undo UI, editable text, user palettes, comic and animation remain incomplete/placeholders.

**Proposed modules:** `assetbridge/` (read-only projection consumer), `documents/` (type registry), `comic/`, extended `animation/`, `shared/` (IDs, hashing, package schema). Existing `canvas`, `drawing`, `brush`, `material`, `region`, `layers`, `history`, `files` remain.

**Asset Manager:** artists see Import, My assets, Brushes, Materials, References, Project library, Recent, Favourites, search, tags and thumbnails. They never see databases, SQL, dependency graphs or internal paths. Drag-to-use is the primary interaction. Missing assets show a clear placeholder and recovery action; painting remains possible.

## 4. OneKoma architecture

No OneKoma implementation exists. Proposed desktop shell, project/catalog/references, Docs, storage providers and local SQLite indices. Files remain at ordinary user-selected local, USB, SMB or NFS paths, including NAS, accessible through Explorer/Finder. Automatic scoped discovery indexes external saves without upload. OneKoma imports write to the user's chosen storage directory. Basic Docs supplies pages, nested pages, rich text, tables, sheets, checklists, images, templates and typed links to actual projects, `.koma`, assets and versions; advanced departments and workflows are staged. Solo users need no artificial departments. See [Docs/workflows](10-onekoma-docs-and-workflows.md).

## 5. Shared storage, discovery and consistency

Each workstation watches configured roots as hints and periodically reconciles scoped directories; events can be missed. Reconnection, permission failures and stale status are explicit; indexing incomplete files requires validation and retry. NAS files are authoritative for payloads. Each OneKoma has a local-only SQLite index; it is never shared over NAS. A designated single publisher commits immutable metadata/projection generations; peers submit durable proposals and index independently. No cloud required. Unavailable publisher leaves metadata changes visibly pending. No automatic failover without enforced fencing: a lock file or lease alone does not prevent an old paused writer. See [X10/X14](09-storage-and-collaboration.md).

KomaPaint reads an approved read-only projection, never OneKoma's database or service. Mutable working files are not automatically immutable approved versions; snapshots must actually be captured. NAS is not simultaneous editing. Advisory reservations plus a qualified exclusive lock across base-hash check and replacement can guard cooperative saves; otherwise save conflict copies. Preserve both versions, never silently overwrite. External tools may bypass reservations and must be detected during reconciliation. Credentials stay in OS credential stores, never package metadata; ACLs protect both files and metadata. Independent backups and restoration drills are required.

## 6. Native `.koma`, portable `.pkoma`, shared-folder access

KomaPaint owns `.koma` creative documents and `.pkoma` portable packages; OneKoma may organize them but owns neither format. `.koma` covers illustration, comic, animation and future types (only existing capabilities are implemented today). OS associations open `.koma` in KomaPaint and `.pkoma` in its package workflow. KomaPaint creates and imports packages independently; supported NAS project folders open directly without manual package extraction.

A `.pkoma` contains multiple native documents, linked assets, references, stable IDs, version and relationship metadata, schema version and hashes. Identical asset bytes deduplicate without merging identities. ZIP64 is the leading candidate **for prototype**, not a final choice; folders, TAR and custom chunks are compared in [X13](05-mobile-desktop-transfer.md). Export/import streams under bounded memory, checks integrity and path safety, handles duplicate projects explicitly and stages changes. Atomic replace is conditional on provider semantics; Android SAF and non-atomic destinations need explicit recovery and cannot be promised atomic. Hashes detect corruption, not authenticity.

## 7. 3D preparation and optimization

**Status:** no 3D pipeline exists. The proposed path is non-destructive and measurable.

1. **Import:** GLB/glTF 2.0 is the canonical runtime format; Assimp (BSD-3-Clause) handles OBJ/FBX/DAE/3DS/PLY/STL where fidelity is acceptable. Original files are preserved as immutable source versions. Proprietary DCC formats are not guaranteed.
2. **Inspect:** geometry, materials/textures, rigging/skinning, memory/performance report, with actionable warnings.
3. **Prepare:** units/up-axis, pivots, material mapping, LOD planning, manual/deterministic rig fixes. Auto-rigging is deferred.
4. **Optimize:** meshoptimizer (MIT) simplification/LOD/vertex/index optimization; texture resizing/compression; material consolidation; unused-data removal. Deterministic recipes.
5. **Preview and approve:** fixed-camera before/after comparisons, measured geometric error, texture/decoded-memory changes, material/rig changes. Never claim guaranteed visual identity.
6. **Publish:** only artist-approved versions appear in KomaPaint. Originals remain recoverable. KomaPaint never runs the optimization pipeline.

**Renderer:** Qt Quick 3D is GPLv3/commercial, not LGPL. Adoption is blocked until the project licence is decided (ADR-006). Qt 3D is deprecated and not a safe foundation.

## 8. AI policy (binding)

- **KomaPaint:** no generative AI, no AI image generation, no AI-assisted drawing/painting, no AI-generated artistic content, and no AI participation in artistic creation.
- **OneKoma:** may evaluate optional, local, non-artistic technical assistance such as 3D analysis/optimization. Deterministic, inspectable algorithms are preferred and default.
- AI must never be mandatory, cloud-dependent, hidden, or a backdoor for generative artwork in KomaPaint. Model/checkpoint licences require individual review. Research auto-rigging tools (RigNet GPLv3/commercial; UniRig MIT code with separate checkpoint/data terms) are not initial dependencies.

## 9. Differentiator pipeline dispositions

| Proposal | Disposition |
|---|---|
| N1 Project Reference Shelf | **Moves to OneKoma**; simple reference access from KomaPaint Asset Manager |
| N2 Artwork Structure X-Ray | **Rejected**; remove from active proposals |
| N3 Asset Relationship Graph | **Rejected as artist-facing feature**; relationships remain internal infrastructure only |
| N4 Revision Explainer | Retained for simple, practical design (visual revision comparison) |
| N5 Delivery Preflight & Export Recipes | Retained for simple, practical design |
| X1–X14 | Design only; X10 storage, X11 Docs, X12 workflow, X13 formats, X14 collaboration. See [register](11-decision-register-x1-x14.md) |
| N6–N20 | Ranked proposals only; not automatic implementation scope |

The existing differentiator Google Doc (`1xc0Cco5T0tCWtyv7dMPsc-GZGHyC2YLRyKYKjQ0bllE`) has been appended with the binding two-application direction and these dispositions.

## 10. Revised development roadmap

**Order:** A → B → C → S1 → D → E → S2 → F.

| Phase | Owner | Purpose / gate |
|---|---|---|
| A | KomaPaint | Illustration completion: export, layer ops, selection undo, palettes, text, local Asset Manager v1, stable IDs |
| B | Both | Release engineering, signed builds, diagnostics, performance harness, licence resolution, shared project/projection/package schemas v1, Android↔desktop prototype |
| C | KomaPaint | Brush/material hardening and version records |
| S1 | OneKoma + shared | Storage connections and discovery, projects/catalog, basic Docs, references and projection; **no 3D** |
| D | KomaPaint | Real 2D animation: scene/cel/exposure, X-sheet/timeline, onion skin, playback/audio, export |
| E | KomaPaint | Comic/manga: pages, panels, balloons, print/export, N5 preflight/recipes |
| S2 | OneKoma | 3D import/inspect/prepare/optimize/approve/publish; requires renderer/licensing gate |
| F | OneKoma | Production suite: shots/scenes/versions/review/tracking/schedules |

**Independence:** KomaPaint D/E must not wait for OneKoma. S1 begins only after shared identity, storage and package schemas are stable and Phase B gates are substantially complete. Illustration completion and release engineering remain the first priorities.

**Performance/testing:** reference devices are a 4 GB Celeron laptop (R1), 6 GB Redmi Tab SE (R2), and a mid-range desktop (R3). Gates include ASan/UBSan unit tests, end-to-end workflows, Windows/macOS/Android CI at one commit, physical pen/tablet runs, memory/performance budgets, recovery/power-loss/full-disk tests, offline/network-isolation audit, and legal/distribution checks. No build or tests ran in this sandbox because CMake/Qt SDK are unavailable; no current-HEAD CI is inferred.

## 11. Technology and licensing

| Technology | Licence | Disposition |
|---|---|---|
| Qt Essentials (Core/Gui/Qml/Quick) | LGPLv3 | Existing; comply with relinking/notices/source obligations |
| Qt Quick 3D | GPLv3 or commercial | **Blocked pending ADR-006** |
| Qt 3D | LGPLv3 | Deprecated; not a forward-looking default |
| SQLite | Public domain | Adopt for OneKoma registry only |
| meshoptimizer | MIT | Adopt for OneKoma 3D optimization |
| Assimp | BSD-3-Clause | Adopt for import/conversion with fidelity reports |
| RigNet / UniRig / RigAnything | GPL/commercial; MIT code with separate checkpoints; research | Deferred; optional technical assistance only after feasibility/licensing/AI review |

The repository's draft proprietary `LICENSE` is already in tension with Qt LGPL obligations. This must be resolved in Phase B before a 3D renderer is selected.

## 12. ADR register

- ADR-001 Two applications — **Accepted**
- ADR-002 Published projection, not live database — Proposed
- ADR-003 Stable IDs and content-addressed payloads — Proposed
- ADR-004 Portable project package with manifest validation — Proposed
- ADR-005 glTF/GLB canonical 3D pipeline, non-destructive optimization — Proposed
- ADR-006 3D renderer blocked on project licence decision — Proposed blocker
- ADR-007 OneKoma local SQLite registry with WAL and locking — Proposed
- ADR-008 N1/N2/N3 dispositions — **Accepted**
- ADR-009 AI policy — **Accepted**

## 13. Unresolved decisions

- ZIP64/container and library selection, compatibility and Android provider atomicity.
- Single-publisher metadata consistency, safe takeover and optional future LAN coordinator; qualified SMB/NFS locking and ACL-scoped projections.
- Docs structured-block/editor format and conflict resolution; scope of initial sheet features.
- Final project licence and 3D renderer path (proprietary custom renderer, GPLv3, or commercial Qt).
- UUID vs ULID; projection index sharding; blob garbage-collection UX.
- ZIP/ZIP64/split packages, delta packages and default reference inclusion; `.pkoma` name is fixed.
- Worker-process isolation for untrusted 3D imports and whether OneKoma can be fully self-contained on R1/R2.
- Exact Android background/export limits and resumable transfer design.
- Automatic rigging: deferred pending separate feasibility, licensing and AI-policy review.
- Whether/when to add optional localhost IPC; not required for asset access.
- Studio adapter design (server-mediated access) and realistic consolidation boundaries.

## 14. Validation performed

- Verified source/build/test structure: one KomaPaint executable; no OneKoma target or shared-project target.
- Verified no application source, build configuration or tests changed; git status contains documentation only.
- Cross-document scan for required topics (responsibilities, communication, Asset Manager, 3D, transfer, storage, offline, low-end, security/integrity, licensing, testing/performance, packaging/installation, studio expansion, AI policy, N2/N3 rejection).
- Relative-link and referenced-path validation across the new document set; no broken links in the new documents. One intentionally cited absent historical file remains in the old roadmap as a known missing baseline document.
- Checked obsolete package naming and provider assumptions; historical references are identified as rejected or superseded.
- No application builds, tests, NAS experiments, platform runs or CI execution were performed for this documentation task.

## 15. Recommended first implementation phase

**Phase A — KomaPaint illustration completion**, after approving the shared identity/record/package designs. First vertical slice: `ExportService` (PNG/JPEG/TIFF/WebP, tile-streaming, metadata, cancellation, tests), then undoable layer operations, selection-undo routing, palettes, editable text and local Asset Manager v1. OneKoma implementation should not begin until Phase B shared schemas and release/legal gates are stable.

## 16. Repository files and sources

**Master report:** `docs/architecture/two-app/ARCHITECTURE_REPORT.md`
**Architecture:** `docs/architecture/two-app/README.md`, `01`–`12` documents; [studio research](12-studio-research.md)
**ADRs:** `docs/adr/README.md`, `ADR-001`–`ADR-009`
**Roadmap:** `docs/roadmap/two-application-implementation-roadmap.md`
**KomaPaint gap baseline:** `docs/roadmap/product-gap-analysis-and-development-design.md`

**Research sources (2026-12-02):**

- meshoptimizer (MIT): https://github.com/zeux/meshoptimizer
- Assimp (BSD-3-Clause): https://github.com/assimp/assimp
- glTF 2.0: https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html
- Qt Quick 3D (GPLv3/commercial): https://doc.qt.io/qt-6/qtquick3d-index.html
- Qt 3D deprecation discussion: https://somcosoftware.com/en/blog/exploring-3d-in-qt
- SQLite/WAL: https://www.sqlite.org/ and https://freebsdsoftware.org/blog/sqlite-freebsd-review.html
- RigNet: https://zhan-xu.github.io/rig-net/
- UniRig: https://github.com/VAST-AI-Research/UniRig
- RigAnything: https://arxiv.org/html/2502.09615v1
- Clip Studio Assets guidance: https://tips.clip-studio.com/en-us/articles/1553 and https://tips.clip-studio.com/en-us/articles/536

Research findings are not proof of market demand, optimization ratios, visual equivalence, or platform support. Those require prototypes, measurements and artist validation.