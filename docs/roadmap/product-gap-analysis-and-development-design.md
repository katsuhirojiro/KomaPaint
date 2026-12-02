# KomaPaint — Product Gap Analysis and Development Design

**Document status:** Proposed development direction (not an implementation order by itself)
**Prepared:** 2026-12-02
**Repository baseline:** `0e983a2c4a1bb479e0f8bfdfcb4b17c5d59f8582` (branch `arena/5a5c9850-komapaint`)
**Evidence method:** Direct inspection of C++20/QML source, CMake targets, tests, CI workflows and existing architecture/platform documents in this checkout.
**Companion document:** `docs/DEVELOPMENT_HANDOVER.md`, `docs/platform/platform-support-matrix.md`, `docs/investigations/professional-software-design-research.md`.

> **MAJOR DIRECTION CHANGE (2026-12-02):** KomaPaint and OneKoma are now **two separate applications**. OneKoma is a Windows/macOS companion production application, not a KomaPaint module. The two-application architecture is defined in `docs/architecture/two-app/` and `docs/adr/`, and the revised phase order is in `docs/roadmap/two-application-implementation-roadmap.md`. This document remains the KomaPaint product-gap baseline; its earlier single-application Phase F (OneKoma inside KomaPaint) is superseded. N2 (Artwork Structure X-Ray) and N3 (artist-facing Asset Relationship Graph) are **rejected**. N1 (Reference Shelf) moves to OneKoma. N4/N5 are retained for design. N6–N20 remain ranked proposals only.

> **Storage and formats update:** `.koma` and `.pkoma` are owned by KomaPaint; NAS is actual shared file storage, indexed in place, and OneKoma Docs is a core planned system. See [X10–X14](../architecture/two-app/11-decision-register-x1-x14.md). All technical mechanisms remain proposed.

> This document supersedes assumptions in the incoming handover where the repository disagrees with it. In particular, this checkout has a flattened two-commit history (`9a289a3`, `0e983a2`); the previously reported audit commit `1b5f2ed` and `docs/release/product-status-and-beta-readiness.md` are **not present** in this checkout and must be re-established rather than cited as current files. All findings below were re-verified against the present source.

---

## 1. Executive summary

KomaPaint has a genuine, unusually deep **painting and material-simulation foundation** and a credible **single-codebase platform layer**. It does not yet have a complete professional illustration workflow, and its two named expansion areas — **Comic/Manga Production and 2D Animation** — are effectively unimplemented beyond placeholders and extensibility seams. The former OneKoma/DBMS area is now a **separate companion application** (OneKoma) with its own architecture and roadmap, not a KomaPaint product area.

The central development risk is no longer "can the engine paint?". It is **workflow incompleteness and unsequenced scope**:

1. A user cannot get finished artwork out of the application in any interchange format (no export).
2. Routine layer operations expected of any professional tool are absent (merge, flatten, duplicate).
3. Two of the three advertised non-illustration project types are disabled in the New Project dialog; the third (Animation) is disabled too, and its menu entries and panels are non-functional.
4. The product's differentiating ambition (traditional material simulation, cross-discipline continuity, OneKoma) is not yet converted into a dependency-ordered plan.

**Recommended direction:** stop adding isolated capability. Complete one honest, end-to-end **Illustration Beta** workflow first, then build Comic and Animation as real document types on the existing extension seams, and introduce OneKoma as a separate companion only after the shared foundations are ready. Differentiating features (Section 9) should be layered onto that spine, not developed in parallel with it.

**Two-application roadmap (supersedes the single-application order below where they conflict):**
`A illustration → B release/shared formats → C brush/material hardening → S1 OneKoma foundation → D animation → E comic → S2 OneKoma 3D → F production suite`. See `docs/roadmap/two-application-implementation-roadmap.md`.

---

## 2. Verified current state

### 2.1 Technology and architecture (verified)

| Area | Verified fact | Evidence |
|---|---|---|
| Language / standard | C++20, `CXX_EXTENSIONS OFF` | `CMakeLists.txt` |
| Framework | Qt 6 (Core, Gui, Qml, Quick, QuickControls2; Widgets optional/non-Android) | `CMakeLists.txt` |
| UI | Qt Quick / QML, compiled into `resources/qml.qrc` | `resources/qml.qrc`, `src/app/CMakeLists.txt` |
| Build | CMake ≥ 3.21, Ninja recommended | `CMakeLists.txt`, `docs/development/building.md` |
| Native document | `.koma`, versioned envelope with forward-compatible extension blocks | `src/files/DocumentFile.cpp`, `src/canvas/DocumentExtension.h` |
| Native brush | `.kb` | `src/brush/BrushFile.cpp`, `BrushFormat.cpp` |
| Canvas storage | Sparse tiles, CPU-authoritative, off-canvas extents | `src/canvas/SparseTileStore.*`, `CanvasDocument.*` |
| Rendering | CPU tile compositor; GPU is a Qt Quick display cache | `src/canvas/CpuTileCompositor.*` |
| History | Command-based `UndoStack`, tile/material/selection snapshots | `src/history/UndoStack.*`, `CanvasDocument::pushSelectionSnapshot()` |
| Document ceiling | `CanvasDocument::MaxDimension = 32768` per axis | `src/canvas/CanvasDocument.h:48` |
| Tests | 57 test source files; Qt-free and Qt/QML suites | `tests/unit/` |
| Platforms | Windows, macOS arm64/x86_64, Android arm64/x86_64 | `.github/workflows/`, platform matrix |

**Architecture principle status:** CPU-authoritative artwork, sparse tiles, document-owned layers, and versioned `.koma` are real in source. The 32768 px per-axis ceiling is a **format/implementation constant**, not an artist-facing arbitrary layer/history/brush cap; it should be reviewed explicitly (Section 8.4) rather than described as "no limits".

### 2.2 What is implemented well (verified)

- Sparse tile store, dirty tracking, CPU compositor, off-canvas growth, tile allocation-failure handling.
- Digital brush engine, stroke stabilizer, speed dynamics, pressure/tilt input path (including WinTab backend).
- Material engine: 12-band spectral K–M mixing, pigment/filler/binder/water cells, wet evolution, substrate interaction, reservoir reload, gouache/watercolour presets, material-tile persistence and undo pinning.
- Brush Studio: native `.kb`, `.sut`/`.abr` compatibility work, tip extraction/editing, texture studio, dynamics/randomization/speed sections, exposure controls, install/select.
- Layers: nested folders, reference layers/folders, reference protection policy, selection masks, transforms, levels, image import, off-canvas artwork.
- Region/boundary intelligence: Smart Fill, magic wand, enclose-and-fill, smart eraser, fill leftovers, reference-aware modes (with caveats in Section 4).
- Workspace: tabs, docking tree, floating panels, saved layouts, settings, shortcuts, recovery/session adapters, New Project validation pipeline.
- Cross-platform adapters: SAF file access, lifecycle snapshots, memory-availability probes, Android emulator smoke evidence.

### 2.3 What the handover got right but this checkout cannot re-confirm

The previous audit's *findings* largely match current source (Section 4), but its commit hash, CI run IDs and document path are historical. Treat all CI evidence as **last reported**, not current-HEAD proof, until a new run is recorded.

---

## 3. Product-area completeness (explicit)

| Product area | Honest status | What exists | What does not exist |
|---|---|---|---|
| **Painting & Illustration** | **Substantial alpha; incomplete workflow** | Canvas, tiles, brushes, materials, layers, selection, transform, levels, import, `.koma` save/open, recovery, undo | Export, merge/flatten/duplicate layers, complete selection-undo UI, text workflow maturity, colour management, full tool set |
| **Brush Studio & Materials** | **Substantial; differentiating** | `.kb`, material simulation, tip/texture editors, dynamics, presets | Measured artist validation, performance budgets on low-end hardware, complete medium/surface UI, brush-library management at scale |
| **Comic & Manga Production** | **Not implemented** | Disabled project-type tiles and icons; a comment in `DocumentRecovery.h` describing a future adapter; a "Comic Dialogue" text preset | Multi-page documents, pages, panels/frames, gutters, bubbles, lettering workflow, templates, bleed/margins, print setup, multi-page export |
| **2D Animation** | **Not implemented (placeholder only)** | `TimelineState` (frame count/current frame/fps/playing flags only), a timeline rail that scrubs a number, disabled Animation menu items, disabled project-type tile | Frames/cels/exposures, animation layers, onion skin, playback, X-sheet, camera, scenes, audio, export |
| **OneKoma / DBMS** | **Separate companion application — not implemented** | Nothing named OneKoma in source; `.koma` extension blocks and recovery registry are *technical seams*, not a DBMS | OneKoma is now a separate Windows/macOS application; see `docs/architecture/two-app/03-oneKoma-architecture.md` |

**Explicit determinations requested by the handover:**

- **Animation:** `TimelineState` stores four integers/booleans. `TestTimeline.cpp` verifies only clamping and stop/reset. `TimelinePanel.qml` renders a numbered rail where only frame 0 has a content marker. `MainWindow.qml` Animation menu items are all `enabled: false`. `DockWorkspace.qml` shows "Not part of this build" for panels without a view. There is no frame, cel, exposure, onion-skin, playback-timer, or image-sequence code anywhere in `src/`.
- **Comic/Manga:** the only comic-specific strings are disabled New Project tiles, icon assets, and one text preset. No page/panel/gutter/bleed/bubble data model exists. `NewProjectSettings::m_mode` is hard-coded `"Illustration"`.
- **OneKoma:** no DBMS, table, record, query, relationship, or production-tracking code exists. `.koma` is a single-illustration envelope; `DocumentExtensionBlock` preserves unknown blocks but does not constitute a document database.

---

## 4. Gap inventory (re-verified)

### 4.1 Release-blocking workflow gaps

| ID | Gap | Current evidence | Impact |
|---|---|---|---|
| G-01 | **No image export** | `File > Export...` is `enabled: false` (`MainWindow.qml`); no PNG/JPEG/TIFF/WebP/PSD writer path for the composite | Users cannot deliver artwork; blocks every product area |
| G-02 | **No layer merge / flatten / duplicate** | No such operations in `LayerModel`, `WorkspaceState`, or `LayersPanel.qml` | Core professional layer workflow impossible |
| G-03 | Selection undo is recorded but not consistently surfaced | `CanvasDocument` has selection snapshots; Edit menu has Select All/Deselect/Invert only, no selection-history commands | Users cannot recover selection mistakes predictably |
| G-04 | Text tool is a minimal raster stamp | `CanvasToolExecutor.cpp` draws wrapped text into a layer; no editable text layer, font UI workflow, or text object model | Blocks lettering and comic balloons |
| G-05 | 13 hard-coded palette swatches | `PalettePanel.qml` literal array | No user palettes, pigment palettes, or production colour assets |
| G-06 | Recovery/diagnostics incomplete | Recovery exists, but no support bundle, crash symbolication, or diagnostic report workflow | Real-world failures are hard to support |
| G-07 | Licensing unresolved | `LICENSE` is "Proprietary Source-Available (Draft, Phase 1)" while Qt is LGPL and third-party notices exist | Distribution/legal blocker |
| G-08 | No signed/notarized distribution; no physical tablet validation; no measured low-end performance | Platform matrix explicitly says Blocked/Not claimed | Public beta cannot be claimed responsibly |

### 4.2 Incomplete or misleading surfaces

- Animation menu: `New Frame`, `Onion Skin`, `Playback...` all disabled.
- Timeline and Exposure Sheet panels: Timeline is a numeric scrubber; Exposure Sheet has no QML component (`DockModel::panelTable()` advertises `xsheet`, but `DockWorkspace` falls back to "Not part of this build"). The same is true for the `history` panel entry.
- `AssetsPanel.qml` is a literal "No assets yet" placeholder.
- Two settings surfaces exist (`KomaSettingsDialog`, `PreferencesDialog`); the latter needs an explicit completeness audit.
- About dialog claims multi-layer transform and text are unimplemented; multi-layer transform code exists and text exists in minimal form. The copy is stale.
- `RecentFiles`, `HistoryJournal`, and `ModuleInfo` are compiled but have no production consumers outside their own files/tests. They are dead-weight APIs, not user features.
- `bench_memory` does not report memory figures on Windows (per prior audit; re-check when benchmarks next run).

### 4.3 Integration and architecture risks

- Reference-resolver scopes: verify which of the six are reachable from UI before claiming full reference-aware behaviour.
- Selection snapshots exist in `CanvasDocument` and several call sites, but there is no user-facing selection-history surface or verified command routing from every selection tool.
- The 32768 px axis cap is documented as a constant; it is not an arbitrary layer/history cap, but it **is** a canvas-dimension ceiling and must be reconciled with "no artificial creative limits".
- `TimelineState` is wired into `Workspace` and tests; it creates an illusion of animation support. Either gate it behind an explicit "preview/placeholder" label or replace it with a real scene model in Phase D.
- Two UI generations of design research exist (monochrome direction in `professional-software-design-research.md` §§12–15 vs. earlier "ink and ember"). A single approved UI direction is a prerequisite for comic/animation surfaces.
- **Integration risk (new):** KomaPaint must not open OneKoma's registry or depend on OneKoma being installed. All cross-application behaviour is mediated by the published asset projection and the portable project package (`docs/architecture/two-app/04-shared-asset-and-project-infrastructure.md`, `docs/architecture/two-app/05-mobile-desktop-transfer.md`). OneKoma's schema evolution must not break KomaPaint.
- **3D/renderer risk (new):** Qt Quick 3D is GPLv3/commercial, not LGPL. No 3D UI dependency may be added until the project licence decision (Phase B) and ADR-006 are resolved.

---

## 5. Development design principles

1. **Complete vertical workflows before adding surfaces.** A disabled menu item is acceptable; a half-working document type is not.
2. **One document model per product type.** Illustration, Comic, and Animation must be distinct `CanvasDocument` specializations with their own recovery adapters (`DocumentRecoveryRegistry` already supports this) and `.koma` extension blocks. Do not overload the illustration layer stack with pages or cels.
3. **Preserve CPU authority.** Animation cels, comic panels, and OneKoma records must be CPU-side authoritative data; GPU resources remain caches.
4. **No arbitrary caps.** Any limit must be derived from real allocation/format constraints, surfaced honestly, and never silently discard artwork or history.
5. **Shared core, platform adapters.** New modules must follow the existing `src/<module>` + CMake alias pattern and keep Qt Widgets off Android.
6. **Artist-facing language.** Prefer "Tip Shape", "Paper", "Pigment", "Panel", "Balloon", "Exposure" over internal jargon. Complexity belongs behind progressive disclosure.
7. **Honesty in UI.** Placeholder panels must say so; unavailable project types must remain disabled until their document type passes acceptance tests.
8. **Offline-first and no production AI.** Differentiating features must be deterministic, local, inspectable algorithms. No cloud dependency, account, telemetry beyond necessary crash/bug reporting.

---

## 6. Target architecture (proposed)

### 6.1 Module map (two applications)

```
src/
  shared/       shared value types: asset IDs, hashing, projection, package schema
  core/         settings, project types, shared value types
  canvas/       illustration document, tiles, compositor, memory budget
  drawing/      stroke execution, stabilizer, tool ids
  brush/        brush model, .kb format, evaluation
  material/     spectral pigments, wet simulation, reservoirs
  region/       selection, fill, boundary intelligence
  layers/       layer tree, references, (future) merge/flatten/duplicate
  files/        .koma envelope, import/export codecs, recent files
  history/      undo stack, journal, codecs
  documents/    NEW: document-type registry, illustration/comic/animation bases
  comic/        NEW: pages, panels, frames, balloons, lettering, print/export
  animation/    EXTEND: scene, cels, exposures, xsheet, onion skin, playback
  assetbridge/  NEW: read-only OneKoma projection consumer for KomaPaint
  app/          KomaPaint workspace, QML controllers, platform adapters
oneKoma/
  core/         NEW: OneKoma project/asset/reference/version/shot models
  assets/       NEW: registry, catalog, tags, search, publishing
  threed/       NEW: import, inspect, prepare, rig, optimize, preview (Phase S2)
  app/          NEW: OneKoma desktop shell and QML
```

OneKoma is a separate executable (`apps/oneKoma/` or equivalent), not a `src/oneKoma` feature library inside KomaPaint. Shared libraries carry identity/projection/package contracts only.

### 6.2 Document-type contract

Every product type must implement:

- A `CanvasDocument`-compatible authoritative model (or a composition of documents for multi-page/scene types).
- A `DocumentRecoveryAdapter` registered with `DocumentRecoveryRegistry`.
- A versioned `.koma` payload with extension blocks for forward compatibility.
- A `WorkspaceState::newProject` creation path with `NewProjectSettings.mode`.
- Undo/redo commands for every mutation.
- Export through a shared `ExportService` (Section 7, Phase A).

### 6.3 Export architecture (first new service)

Introduce `src/files/ExportService` (or `src/app/ExportController` + Qt-free codec core):

- Input: a read-only composite snapshot (CPU tile store + document metadata).
- Formats, in order: PNG (8/16-bit, alpha), JPEG, TIFF, WebP; then PSD (layers) as a separate milestone; PDF for comic print later.
- Requirements: colour-space tag honesty, DPI metadata, crop-to-canvas vs. include-off-canvas option, tile-by-tile encoding to avoid a second full-canvas allocation on low-RAM devices, cancellation, and progress.
- No export may mutate the document or history.

### 6.4 Animation model (Phase D)

Replace `TimelineState` with:

- `AnimationScene` (fps, frame range, resolution, background).
- `AnimationLayer` (cel track).
- `Cel` (references a sparse raster store or a shared drawing/level).
- `Exposure` (frame range → cel/drawing; holds, blanks, linked exposures).
- `XSheetModel` and `TimelineModel` as two views over the same scene (per the OpenToonz/Harmony lesson in the existing research).
- Onion-skin compositor inputs (previous/next cel thumbnails, tinted, non-authoritative).
- Playback clock (`QTimer`/vsync-driven) that never edits artwork.
- Export: image sequence first; FFmpeg/GIF only as optional later adapters.

### 6.5 Comic model (Phase E)

- `ComicDocument`: ordered pages, each page a `CanvasDocument`-like surface with print metadata (trim size, bleed, margins, DPI).
- `Panel`/`Frame`: vector-ish boundary objects (rect/polygon/custom path), gutters, reading order.
- `Balloon` and `TextObject`: editable text with font, size, alignment, tail/pointer, and balloon shape; non-destructive until explicitly rasterized.
- Templates: page layouts, panel grids, manga reading direction.
- Export: multi-page PDF/PNG/TIFF with bleed/crop marks; per-page and whole-book.

### 6.6 OneKoma model (separate application, Phase S1+)

- **Separate OneKoma desktop application** for Windows/macOS, distributed alongside KomaPaint. No Android OneKoma app. KomaPaint remains fully functional without it.
- Local embedded store: SQLite (public domain) with WAL for OneKoma's private registry; KomaPaint never opens it. OneKoma publishes a versioned read-only projection (ADR-002/003/007).
- Entities: Project, Document, Scene, Shot, Asset, AssetVersion, Reference, Task, Note, Tag, Relation (internal only), ExportRecipe.
- Full-text search over text fields; links to `.koma` files by stable ID, not fragile absolute paths alone.
- 3D: GLB/glTF canonical runtime, original preserved, Assimp import, meshoptimizer optimization, measured approval (ADR-005); renderer blocked on licence decision (ADR-006).
- Portable transfer: `.pkoma` manifest with hashes, schema versioning, staged import with provider-qualified atomicity and recovery (ADR-004).
- No mandatory cloud; future studio storage is an adapter, not the core.
- AI policy: OneKoma may evaluate optional, local, non-artistic technical assistance only; deterministic algorithms preferred. KomaPaint has no AI in the creative path (ADR-009).

---

## 7. Phased development plan

Each phase has a **definition of done**. Do not start a later phase's UI until the prior phase's acceptance tests pass.

### Phase A — Illustration workflow completion (Beta spine)

1. Export service: PNG/JPEG/TIFF/WebP, tile-by-tile, metadata, cancellation, tests.
2. Layer merge down, merge visible, flatten, duplicate layer/folder; all undoable.
3. Selection workflow: route all selection tools through `pushSelectionSnapshot`; expose selection undo/redo in Edit menu and shortcuts; test every tool.
4. Palette system: user palettes, add/remove/rename swatches, import/export GPL/ASE/ACO later; connect to pigment/material presets.
5. Text tool v1: editable text objects, font/size/colour, commit/cancel, undo, export; keep rasterization explicit.
6. Remove or implement dead surfaces: `RecentFiles` integration, History panel, `panelTable()` entries without QML; update About dialog.
7. Preferences consolidation and audit.

**Done when:** a new user can create → paint → select/transform → manage layers → save → reopen → export PNG/JPEG, with undo covering every step, on Windows and one low-RAM target.

### Phase B — Release engineering and trust

1. Resolve license with Qt LGPL compliance review; update `LICENSE`, `THIRD_PARTY_NOTICES.md`, packaging.
2. Crash/bug reporting and a support-diagnostics bundle (logs, GPU/Qt info, memory, sanitized settings).
3. Measured performance baselines on the 4 GB Celeron and 6 GB Android tablet; publish `docs/architecture/performance-baseline.md` updates.
4. Physical tablet validation matrix (Windows pen, Android stylus).
5. Signed Windows installer, signed/notarized macOS app, release-signed Android APK/AAB; store metadata/icons.
6. Current-HEAD CI evidence table replacing historical claims.

**Done when:** an external artist can install, paint, export, recover from a forced crash, and send a diagnostic bundle without developer help.

### Phase C — Brush/material differentiation hardening

1. Artist verification protocol for watercolour/gouache against real media references.
2. Medium/surface selection UI; reservoir and paint-mixer workflow completion.
3. Low-end performance budgets for material simulation; graceful quality scaling that never changes saved artwork semantics.
4. `.kb` format stability/versioning and compatibility test corpus for `.sut`/`.abr`.

### Phase D — 2D Animation (real subsystem)

Order: scene model → cel/exposure model → X-sheet/timeline views → onion skin → playback → camera → audio sync → export. Ship only when a 24-frame shot can be drawn, retimed, played, and exported as an image sequence with undo throughout.

### Phase E — Comic & Manga Production

Order: multi-page document → page navigator → panel frames/gutters → balloons/lettering (depends on Phase A text) → templates/reading order → bleed/print settings → multi-page export/PDF. Ship only when a 4-page comic can be created, lettered, reordered, and exported print-ready.

### Phase F — Studio Production Suite (OneKoma S2/F)

OneKoma is delivered as a **separate application** in phases S1 (foundation/reference/asset bridge) and S2 (3D preparation), followed by Phase F production modules. KomaPaint's Phase F is only the integration work: Asset Manager projection categories, approved 3D asset placement, and project package import/export.

Order: shared identity/storage/format schemas → OneKoma shell and in-place storage discovery → catalog, basic Docs, references and publishing → KomaPaint Asset Manager integration → 3D preparation (licence-gated renderer) and advanced shots/versions/review. S1 must discover external NAS saves without uploads and KomaPaint must work with OneKoma closed.

---

## 8. Cross-cutting requirements

### 8.1 Memory and performance
- All new operations (export, merge, flatten, animation cels, comic pages) must stream tiles; never require two full-canvas copies.
- Respect `DocumentMemoryBudget` and `MemoryAvailability`; degrade caches, not artwork.
- Benchmark targets must include the Celeron/4 GB and Redmi Tab SE/6 GB class devices.

### 8.2 File format
- `.koma` version negotiation must remain backward compatible; new document types get distinct type IDs and extension blocks.
- Unknown extension blocks must continue to round-trip.
- Add golden-file tests for every version and every new document type.

### 8.3 Undo/history
- Every new mutation is a command. No direct model mutation from QML.
- Long operations (export, flatten, multi-page export) must not corrupt or clear history; they may be non-undoable only if read-only.

### 8.4 Limits policy
- Publish a limits register distinguishing: format constants (32768 px), resource-derived limits (RAM/disk), and prohibited arbitrary caps (layers, history, brushes, frames).
- Any format constant needs a documented migration path before 1.0.

### 8.5 Accessibility and input
- Keyboard-only operation for all new UI; visible focus; no colour-only state.
- Tablet/stylus paths tested for animation exposure editing and comic panel/balloon manipulation.

---

## 9. Differentiation strategy (summary)

The full feature pipeline is maintained in the companion Google Doc **"KomaPaint — Differentiator & Innovation Pipeline"** (created 2026-12-02; research-backed expansion added the same day):
`https://docs.google.com/document/d/1xc0Cco5T0tCWtyv7dMPsc-GZGHyC2YLRyKYKjQ0bllE/edit`

The repository-level design implication is:

- Differentiate on **material truth** (spectral pigments, wet physics, paper/substrate), **cross-discipline continuity** (one artwork lineage from illustration → comic → animation), **artist-owned local data** (no account/cloud/AI), and **low-end respect**.
- Do not compete on checklist parity with CSP/Krita/Photoshop. Each differentiator must map to a phase above and must not bypass the Beta spine.
- The expansion adds 20 ranked proposals (N1–N20), a workflow-level competitive matrix, verified market findings with sources, studio-readiness strategy, measurable product standards, and an expanded Phase A–F plan. It also adds **cross-phase foundations X1–X9** that must be designed before the phases that consume them; these are summarized below because they change this document's architecture and sequencing.

### 9.1 Cross-phase foundations (new, from the research expansion)

| ID | Foundation | Design by | Required by |
|---|---|---|---|
| X1 | Stable identity + asset registry | Phase A | N1/N4/N5/N7/N8/N13/N15, Phases D/E/S1+ |
| X2 | Relationship/dependency store (internal only; N3 UI rejected) | Phase A (schema) | N5/N12, OneKoma |
| X3 | Document-type & scene model contract | Phase A (design), D/E (implement) | Animation cels/exposures, comic pages |
| X4 | Export & delivery service | Phase A | N5, Phases D/E/S1+ |
| X5 | Editable text & font model | Phase A | Phase E balloons, N10/N14 |
| X6 | Version/snapshot/storage budget | Phase B | N4/N13/N20, OneKoma |
| X7 | Deterministic analysis toolkit | Phase A | N5/N16, 3D inspection, preflight |
| X8 | Task-lens UI framework | Phase A (design) | N9 and OneKoma workspaces |
| X9 | Telemetry-free measurement harness | Phase B | All performance gates |

These are now **two-application foundations**: X1/X2/X4/X6/X9 are shared or OneKoma-owned; X3/X5/X8 are KomaPaint-owned; see `docs/roadmap/two-application-implementation-roadmap.md` for full ownership.

### 9.2 Proposal dispositions under the two-application architecture (ADR-008)

- **N1 Project Reference Shelf → OneKoma.** Project references/reference boards belong in OneKoma. KomaPaint may show "Project references" as a simple Asset Manager category with drag-to-canvas. No standalone KomaPaint reference-board application.
- **N2 Artwork Structure X-Ray → Rejected.** It must not appear in active proposals. Deterministic analysis remains only where it directly serves a concrete feature (preflight, 3D inspection) without an "X-Ray" product surface.
- **N3 Project-Wide Asset Relationship Graph → Rejected as an artist-facing feature.** Internal relationship/dependency records remain necessary infrastructure in OneKoma and the shared projection for version checks, missing-asset recovery and preflight. They are hidden behind a conventional Asset Manager; artists are not shown a graph or asked to manage dependencies.
- **N4 Revision Explainer → Retained for further simple design.** Narrowed to visual before/after comparison, reference-linked revisions, notes/status and revert-as-new-version. No visual dependency graph.
- **N5 Delivery Preflight & Export Recipes → Retained for further simple design.** Plain export checklist, missing-file/font/crop/resolution/colour/naming checks, saved recipes; advanced checks remain inside OneKoma.
- **X1–X9 → Proceed to detailed design**, reassessed for ownership: KomaPaint, OneKoma, or shared (Section 9.1).
- **N6–N20 → Ranked proposals only**, not automatic implementation scope. Evaluate individually against the two-application architecture.

### 9.3 Explicitly rejected or deferred

Asset marketplace, generative-AI features, AI-assisted painting, native 3D/DCC suite, real-time cloud co-editing, social network, universal proprietary-format fidelity, GPU-only simulation, one-click automatic animation restructuring, free cloud backup, a bespoke scripting language before a constrained recipe format, **N2 Artwork Structure X-Ray**, and **artist-facing N3 relationship graphs**. See the Google Doc for reasons and the D-tier register.

### 9.4 AI policy (binding, ADR-009)

KomaPaint permits no generative AI or AI-assisted drawing/painting. OneKoma may evaluate optional, local, non-artistic technical assistance (e.g. 3D analysis/optimization), with deterministic inspectable algorithms preferred; AI must never be mandatory, cloud-dependent, hidden, or a backdoor for generative artwork in KomaPaint.

### 9.5 Measurable standards (targets, not current claims)

The Google Doc defines benchmark targets for stroke latency, memory, large-document opening, export memory, recovery reliability, material reproducibility, portability, search, preflight and cross-platform consistency, using reference devices R1 (4 GB Celeron), R2 (6 GB Android tablet), R3 (mid-range desktop) and datasets D1–D5. These targets must be ratified before Phase B and measured with the X9 harness. No target permits silent loss of artwork, history, frames or material state.

---

## 10. Verification and release gates

| Gate | Required evidence |
|---|---|
| G0 — Source truth | This document's findings re-checked at the target commit |
| G1 — Unit | All Qt-free suites pass under ASan/UBSan; Qt/QML suites pass in CI |
| G2 — Workflow | Scripted end-to-end illustration/comic/animation acceptance tests pass |
| G3 — Platform | Windows, macOS arm64/x86_64, Android emulator smoke pass at the same commit |
| G4 — Hardware | Physical Windows pen device and Android tablet runs recorded |
| G5 — Performance | Measured budgets on 4 GB/6 GB target hardware; no arbitrary caps introduced |
| G6 — Recovery | Forced-termination, power-loss simulation, full-disk and corrupt-file tests pass |
| G7 — Legal/distribution | License resolved, notices complete, signed/notarized artifacts produced |

**Current gate position:** G1 is historically reported green at earlier commits, not re-run in this sandbox (no CMake/Qt SDK; only `g++` is available). G2–G7 are open. A public beta claim is not supportable yet.

---

## 11. Immediate next actions (ordered)

1. Re-establish the missing audit document and CI evidence at the current HEAD; do not cite `1b5f2ed` as present.
2. Approve the two-application phase order (A → B → C → S1 → D → E → S2 → F) from `docs/roadmap/two-application-implementation-roadmap.md`; the older single-application order in this document is superseded where they conflict.
3. Approve one UI visual direction from the existing research before building new comic/animation/OneKoma surfaces.
4. Approve or amend foundations X1–X9 and ADR-001..009 **before** implementing dependent features; stable identity (X1/ADR-003) is the highest-risk foundational choice.
5. Accept the fixed dispositions: N1→OneKoma, N2 rejected, N3 artist-facing graph rejected (internal relationships only), N4/N5 retained for simple design, X1–X9 reassessed, N6–N20 unscheduled.
6. Resolve the project licence at the Phase B legal gate; this also unblocks the 3D renderer decision (ADR-006).
7. Implement Phase A as a sequence of small, tested vertical slices, beginning with `ExportService`, only after the above approvals. Do not begin OneKoma implementation before the shared identity/projection foundations exist.
8. Validate hypotheses H1–H6 with working artists and 2–3 small teams before committing to Phase D/E/S2/F UI; do not treat forum anecdotes as proof of demand.

---

## Appendix A — Source evidence index

- Animation placeholder: `src/animation/TimelineState.*`, `ui/panels/TimelinePanel.qml`, `tests/unit/TestTimeline.cpp`, `ui/workspaces/MainWindow.qml` (Animation menu), `ui/docking/DockWorkspace.qml` (fallback).
- Comic placeholders: `ui/components/NewProjectDialog.qml` (disabled project types), `src/core/NewProjectSettings.h` (`m_mode = "Illustration"`), `src/app/DocumentRecovery.h` (future adapter comment).
- No export: `ui/workspaces/MainWindow.qml` (`Export...` disabled), `src/files/`, `src/app/WorkspaceState.*`.
- No merge/flatten/duplicate: `src/layers/LayerModel.*`, `ui/panels/LayersPanel.qml`.
- Hard-coded palette: `ui/panels/PalettePanel.qml`.
- Placeholder assets: `ui/panels/AssetsPanel.qml`.
- Dead APIs: `src/files/RecentFiles.*`, `src/history/HistoryJournal.*`, `src/core/ModuleInfo.h`.
- Panel/view mismatch: `src/app/DockModel.cpp::panelTable()` vs. `ui/docking/DockWorkspace.qml`.
- Limits: `src/canvas/CanvasDocument.h:48` (`MaxDimension = 32768`).
- License: `LICENSE`, `THIRD_PARTY_NOTICES.md`.

## Appendix B — Documents reviewed

`docs/DEVELOPMENT_HANDOVER.md`, `docs/WORKSPACE_CHANGE_INVENTORY.md`, `docs/platform/*`, `docs/architecture/*` (including `file-format.md`, `region-boundary-intelligence.md`, `brush-studio-feature-matrix.md`, `performance-baseline.md`, `workspace-recovery.md`, `docking.md`), `docs/investigations/new-project-pipeline.md`, `docs/investigations/professional-software-design-research.md`, `docs/development/building.md`, `README.md`, `LICENSE`, `THIRD_PARTY_NOTICES.md`.