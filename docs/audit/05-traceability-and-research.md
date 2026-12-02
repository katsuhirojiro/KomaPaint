# Traceability, research and review boundaries

This supplements the [feature inventory](01-repository-audit.md) and supplies a reviewable map rather than presenting test-file presence as verified feature behavior. All file paths are at baseline `0e983a2`; named test assertions are examples inspected in source. Only Windows CI configured test-step success is known from the cited run; no claim is made that individual tests were mapped to archived log lines, or that physical devices were exercised. No manual or local unit execution occurred for this report.

## Module/interface inventory

| Module | Real interface / integration | Evidence candidates | Residual review |
|---|---|---|---|
| `core` | `NewProjectSettings`, project type and color/geometry inputs | `TestNewProject`, `TestDocumentCreation` | types and checked arithmetic across UI / file paths |
| `canvas` | `CanvasDocument`, `SparseTileStore`, `CpuTileCompositor`, dirty tile tracking, budget | `TestCanvas`, `TestSparseTileStore`, `TestCpuTileCompositor`, `TestDocumentMemoryBudget` | cross-tile edge cases, color/alpha standards and actual process memory |
| `layers` | `Layer`, `LayerModel` groups, IDs, visibility and storage | `TestLayers`, `TestDocumentFile` | complete blend operations, clip/mask behaviors and undo transaction completeness |
| `drawing` | `BrushEngine`, document adapter, stabilizer | `TestBrushEngine`, `TestBrushDocumentEngine`, `TestStrokeStabilizer` | actual sampling/performance and hardware-calibrated artist perception |
| `brush` | `BrushModel`, evaluator, parameter definitions and `.kb` brush files | `TestBrushModel`, `TestBrushEvaluator`, `TestBrushFormat`, `TestDigitalCapabilities` | authorable-versus-rendered parameter grid, third-party assets and format compatibility |
| `material` | `MaterialEngine`, `MaterialTileStore`, presets, `PaintMixerModel` | `TestMaterialEngine`, `TestMaterialDocument`, `TestPaintMixer` | drying and rewet physical/reference validation, memory and corruption stress |
| `input` | `PointerInput`, Qt and WinTab adapters, calibration and speed dynamics | `TestPointerInput`, `TestSpeedDynamics`, `TestInputPerformanceBenchmark` | live pen drivers, sensor capability, latency, palm rejection and Android lifecycle |
| `region` | masks, region algorithms | `TestSelectionMask`, `TestRegionEngine` | per-action undo, selection across canvas geometry and large sparse regions |
| `transform` | transform geometry plus app `TransformSession` | `TestTransform`, `TestTransformSession`, `TestTransformViewport` | multi-layer and material transformations, pixel equivalence and tool undo |
| `adjustments` | levels math and `LevelsController`/dialog | `TestAdjustments`, `TestLevelsController`, `TestLevelsUi` | color-managed correctness, selection and reversibility under failure |
| `history` | `UndoStack`, tile codec and separately unconnected `HistoryJournal` | `TestUndoStack`, `TestHistoryAudit`, `TestHistoryJournal`, `TestHistoryAllocationFailure` | atomic integration of all operations, bounded storage and restart semantics |
| `files` | `DocumentFile`, `RecentFiles` | `TestDocumentFile`, `TestRecentFiles` | memory and provider semantics, compatibility, fuzz coverage and limits |
| `color` | `ColorPalette`, mixer controller/store and JS mixing | `TestPaintMixer`, `TestPaintMixerApp` | actual color management, ICC, persistence and cross-device rendering |
| `animation` | `TimelineState` counters and flags | `TestTimeline` checks default/clamp/stop | no content/exposure/playback implementation to qualify |
| `assets` | interface-only CMake target | no general asset runtime/test established | general identity, search, version pins, catalogs and migration missing |
| `app` | `WorkspaceState`, `CanvasViewport`, `ProjectCreationService`, platform access, recovery, UI models | `TestWorkspaceUi`, `TestWorkspaceRecovery`, `TestCanvasViewport`, `TestProjectWorkflow`, `TestImageImportUi` | integrated route semantics, ownership and end-to-end faults; SAF truncate risk |
| `ui` | QML workspace, panels, controls, docking, Brush Studio | `TestDockUi`, `TestBrushUi`, `TestLevelsUi`, `TestRecoveryUi` | screenshot test is not usability/accessibility or every enabled route |
| apps/resources/packaging | Qt application entry, QML resources, Android manifest, platform deployment scripts | Windows and platform workflows | signatures, installer/uninstall upgrades, real devices and legal notices |
| benchmarks/tools | `bench` workloads, `tools` packaging/verification | Windows benchmark-smoke workflow step | reproducibility, workload definitions, real device distributions; no metrics inferred |

### Evidence chains to complete before release

1. **Paint + save + reopen:** simulate device input → pointer normalization → brush evaluator → material/raster tiles → layer composite → history → `DocumentFile::save` → `open`; compare visible output *and* unrendered material/off-canvas state. Check v2–v9 chosen by content. Fault both building in-memory payload and publishing. Follow with physical pen replay and file transfer on each platform.
2. **Image import:** QML import → `ImageImportService` → placement/selection → layer + history → `.koma` → reopen; current test names cover PNG, alpha, undo/reopen and enlarged layer but do not establish profile/layered PSD/SAF fidelity. Probe missing codec and malformed file.
3. **Selection/transform:** pointer region → mask → tool execution → layer mutation/history → cancel/undo/save/open. Establish which selection changes are deliberately non-undoable; `WorkspaceState.h` comments specifically identify incomplete selection undo. Test no modifications to other selected/unselected layers.
4. **Material:** preset → current surface/substrate → wet/dry simulation → tiles → undo → save/open; `TestMaterialDocument` provides candidate fixtures. Add artist-approved medium reference and long-running simulation, then allocation failure and off-canvas transformation.
5. **Recovery:** timer → recovery adapter → disk index → crash/restart → recovered copy; distinguish saved document, recovery snapshot and undo history. Physical process kill, permission revocation, disk full and power loss must be assessed separately from simulated corruption.
6. **Android SAF:** picker URI → temporary native file → `copyToContentUri` truncates destination → flush; simulate failure at every step against several providers, with retained work and prior copy. Do not state source-preservation is guaranteed for the current provider path.
7. **Future package/NAS:** no implementation exists. Trace generation, checksums, reference resolution, conflicts, enforced fencing/containment and failure recovery only after contracts are approved and code exists.

## Research sources and limits

Sources are official product documentation and specifications, not evidence of hands-on feature testing. Version/date and licensing must be reconfirmed at implementation. No competitive performance data was measured.

| Research area | Primary source and what it supports | Decision consequence |
|---|---|---|
| brush systems | [Krita brush engines](https://docs.krita.org/en/reference_manual/brushes/brush_engines.html), [Procreate Brush Studio](https://help.procreate.com/procreate/handbook/brushes/brush-studio) | test parameter-to-pixel behavior and stylus control, not just preset counts |
| physical media | [Corel Painter 2023 guide](https://product.corel.com/help/Painter/540111162/Corel-Painter-en/Corel-Painter-2023-Quick-Start-Guide.pdf), [Painter watercolor](https://product.corel.com/help/Painter/540111162/Corel-Painter-en/Corel-Painter-Watercolor-Layer.html), [Rebelle 7 manual](https://www.escapemotions.com/products/rebelle/documents/Rebelle_Manual_v.7.0.pdf) | validate artist-controlled wet/dry/mix workflows; no unsupported claims about internal physics |
| comic/animation | [Clip Studio comic](https://help.clip-studio.com/en-us/manual_en/540_comic/Creating_comics_and_webtoons.htm), [Clip Studio animation](https://help.clip-studio.com/en-us/manual_en/600_animation/Animating_in_Clip_Studio_Paint.htm), [OpenToonz Xsheet](https://opentoonz.readthedocs.io/en/latest/working_in_xsheet.html), [Toon Boom exposure](https://docs.toonboom.com/help/harmony-21/premium/timing/about-exposure.html) | design pages and exposed/reusable drawings, not just a frame rail |
| interoperability | [Photoshop layer export](https://helpx.adobe.com/photoshop/desktop/save-and-export/export-files-to-different-formats/export-layers-as-files.html), [ZIP APPNOTE](https://pkware.cachefly.net/webdocs/APPNOTE/APPNOTE-6.3.7.TXT) | profile-aware outputs, ZIP64 as unapproved candidate with strict validation |
| local storage | [SQLite WAL](https://www.sqlite.org/wal.html) | avoid network-shared SQLite WAL; local cache only |
| notifications | [Microsoft ReadDirectoryChangesW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-readdirectorychangesw), [Apple FSEvents](https://developer.apple.com/library/archive/documentation/Darwin/Conceptual/FSEvents_ProgGuide/UsingtheFSEventsFramework/UsingtheFSEventsFramework.html) | notification overflow/coalescing requires enumeration and reconciliation |
| Android storage | [DocumentsContract](https://developer.android.com/reference/android/provider/DocumentsContract), [provider capability flags](https://developer.android.com/guide/topics/providers/create-document-provider) | URI access and rename/move are provider-specific, atomic publication not implied |
| rich documents | [Qt rich text](https://doc.qt.io/qt-6/richtext.html), [Notion offline](https://www.notion.com/help/use-pages-offline) | Qt has a defined supported subset; offline availability/conflicts need explicit local-first semantics |
| studio workflow | [Autodesk entity tracking](https://help.autodesk.com/cloudhelp/ENU/SG-Producer/files/pr-project-tracking/SG_Producer_pr_project_tracking_pr_entities_html.html), [Perforce binary typemap](https://help.perforce.com/helix-core/cloud/current/Content/Cloud/admin-set-up-typemap.html) | distinguish metadata/task tracking from actual shared files; binary locking needs enforcement |
| dependencies | [Qt licensing](https://doc.qt.io/qt-6/licensing.html), [SQLite copyright](https://sqlite.org/copyright.html), [OpenUSD license](https://github.com/PixarAnimationStudios/OpenUSD/blob/release/LICENSE.txt), [meshoptimizer](https://github.com/zeux/meshoptimizer), [Assimp](https://github.com/assimp/assimp) | decide exact versions/build flags and obtain legal review; no dependency selected or added |

## Documentation consistency and project approval

The previous architecture and ADRs are preserved as pre-existing untracked workspace documents. Earlier plans describe an export-first illustration phase; the current roadmap recommends evidence/data protection before export, a proposed sequencing refinement, not an approval or retroactive edit to those plans. Prior Docs design initially uses whole-page/row conflict handling; automatic merging in the new design is strictly conditional future work and not promised in O02/O03. Previous documents sometimes use “binding” for previously directed constraints: interpret that as user direction, not authority to implement new technical decisions. In case of mismatch, the current inventory supplies newer baseline evidence and the original X1–X14 mapping remains controlling. No claim of completed source, security, license or physical-platform audit follows from this document.
