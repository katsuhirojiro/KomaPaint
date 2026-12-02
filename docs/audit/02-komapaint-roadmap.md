# KomaPaint staged roadmap — proposed, NOT authorized for implementation

24 stages are sized around separate outcomes; ordering is a dependency graph, not a mandate to implement sequentially. Evidence categories, platform constraints and lead approvals are in [standards](04-verification-and-decisions.md). Each stage requires existing baseline tests to remain green and a documented delta. No arbitrary artist-facing caps: prove resource budgets and safety controls rather than silently discarding work.

## K01 — Reproducible evidence and release safety

1. **Purpose:** establish a truthful evidence baseline.
2. **Current baseline:** CI workflows and unit suites exist; Android emulator skipped in inspected run.
3. **Missing/defective:** no physical stylus/device or complete cross-platform trace.
4. **Scope:** freeze platform/toolchain matrix; run existing suites and documented manual smoke; defect triage.
5. **Dependencies:** none.
6. **Architecture decisions:** supported device matrix and evidence retention.
7. **User-visible result:** artists receive honest capability labels.
8. **Technical deliverables:** repeatable build scripts/configuration, reports and defect register.
9. **Integration:** exercise current application unmodified before changing features.
10. **Performance:** baseline startup, memory and stroke latency on R1/R2/R3; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** CI parity and physical pen/device smoke; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** all promised platforms have traceable build and defined test evidence; gaps block claims.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** hardware availability; false confidence from green builds.
16. **Out of scope:** new features or visual redesign.

## K02 — Crash-safe document persistence

1. **Purpose:** protect artwork before expansion.
2. **Current baseline:** DocumentFile v9 and QSaveFile/recovery paths exist.
3. **Missing/defective:** limits, partial write and migration behavior need fault evidence.
4. **Scope:** golden files, atomic save/backup rules, checksum/version checks, interrupted saves and the Android content-URI truncate/copy path.
5. **Dependencies:** 1.
6. **Architecture decisions:** format compatibility and resource limits versus arbitrary caps.
7. **User-visible result:** save and reopen with actionable recovery.
8. **Technical deliverables:** versioned persistence contract, fault-safe writer/reader.
9. **Integration:** layers, off-canvas, material tiles and tabs.
10. **Performance:** stream large tiles within measured peak memory; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** truncation, corrupt input, full disk, power loss, SAF provider failure after destination truncation and old-version fixture; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** seeded faults never silently corrupt source; old versions pass documented round trips.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** storage-provider semantics.
16. **Out of scope:** comic, animation and package format.

## K03 — Unified undo and transaction integrity

1. **Purpose:** make mutations recoverable as a coherent workflow.
2. **Current baseline:** UndoStack and partial selection snapshot exist.
3. **Missing/defective:** selection routing and disconnected history journal leave gaps.
4. **Scope:** transaction API; route selection, layer, brush, import and transform edits through consistent undo.
5. **Dependencies:** 2.
6. **Architecture decisions:** journal role and history retention policy.
7. **User-visible result:** predictable undo/redo after complex operations.
8. **Technical deliverables:** transaction boundaries, history metadata and failure reporting.
9. **Integration:** workspace, selection, layers, brush, import, transforms.
10. **Performance:** disk/memory budgets with visible non-destructive pressure behavior; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** mixed-operation undo/redo, allocation fail, redo invalidation, no partial mutation; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** round-trip every supported mutation and reject failures safely.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** history growth and ordering.
16. **Out of scope:** persistent undo across sessions unless separately approved.

## K04 — Streaming illustration export

1. **Purpose:** provide finished artwork to external tools.
2. **Current baseline:** raster import exists; Export menu disabled.
3. **Missing/defective:** no evidence of user export path.
4. **Scope:** PNG first then qualified JPEG/TIFF/WebP options, alpha and metadata, tile-streaming and safe output.
5. **Dependencies:** 2,3.
6. **Architecture decisions:** formats, profiles, codec licences and cancellation semantics.
7. **User-visible result:** export visible artwork to supported formats.
8. **Technical deliverables:** export service, picker, codec adapters, error messages.
9. **Integration:** CPU compositor, color pipeline, Android SAF.
10. **Performance:** bounded extra memory at large canvas sizes; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** golden pixels, transparent edges, cancel/disk-full, reopen in reference tools; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** lossless output matches compositor and never destroys destination on failure.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** color/alpha mismatches and plugin licensing.
16. **Out of scope:** layered PSD write and video.

## K05 — Layer operations and compositor correctness

1. **Purpose:** complete day-to-day layer editing.
2. **Current baseline:** raster layers/groups/blends and UI exist.
3. **Missing/defective:** duplicate disabled; merge/flatten/masks/clipping need trace.
4. **Scope:** duplicate, merge down/visible and flatten; validate blend semantics and group handling.
5. **Dependencies:** 3,4.
6. **Architecture decisions:** mask/clipping semantics and destructive action confirmation.
7. **User-visible result:** organize and finish a layered painting.
8. **Technical deliverables:** undoable commands and compositor reference fixtures.
9. **Integration:** history, off-canvas storage, material conversion rules.
10. **Performance:** stream tiles rather than full-canvas buffers; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** golden compositing, undo, off-canvas and mixed-group tests; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** operations round-trip losslessly or warn before destructive conversion.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** material state loss during merge.
16. **Out of scope:** full non-destructive adjustment layers.

## K06 — Selection and raster transforms

1. **Purpose:** make accurate edits safe.
2. **Current baseline:** RegionEngine, SelectionMask and TransformSession exist.
3. **Missing/defective:** selection undo routing and multi-layer transforms incomplete.
4. **Scope:** freehand/polygon/wand refinement; modify/invert; translate, rotate, scale and multi-layer commit.
5. **Dependencies:** 3,5.
6. **Architecture decisions:** selection persistence and transform interpolation.
7. **User-visible result:** edit selected artwork predictably.
8. **Technical deliverables:** selection commands and multi-layer transform transaction.
9. **Integration:** layer selection, history, off-canvas and compositing.
10. **Performance:** operate on active sparse bounds; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** zoom/edge/undo/golden interpolation and Android touch tests; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** selected transforms undo exactly and unselected pixels remain unchanged.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** loss of material state and sampling artifacts.
16. **Out of scope:** mesh and perspective warp.

## K07 — Canvas sizing and navigation

1. **Purpose:** make document geometry production-ready.
2. **Current baseline:** new project sizing and viewport zoom exist.
3. **Missing/defective:** image size, canvas size, rotate disabled; bounds limits unresolved.
4. **Scope:** canvas resize/crop/rotate/mirror as explicit operations and navigation gestures.
5. **Dependencies:** 2,3,5.
6. **Architecture decisions:** off-canvas retention, resampling and dimension safety limits.
7. **User-visible result:** resize or crop without accidental loss.
8. **Technical deliverables:** geometry commands, previews and retention policy.
9. **Integration:** selection, layers, materials, save and history.
10. **Performance:** sparse remap and bounded resample; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** oversized edges, undo, DPI, color and file round trips; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** pixel and material coordinates preserve documented semantics.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** resampling quality and memory.
16. **Out of scope:** advanced perspective ruler.

## K08 — Color management foundation

1. **Purpose:** make screen and export color predictable.
2. **Current baseline:** ColorPalette, color UI and SpectralMix exist.
3. **Missing/defective:** ICC profiles, precision and proofing lack verified complete path.
4. **Scope:** document working profile, conversions, display transform and profile-aware import/export.
5. **Dependencies:** 4.
6. **Architecture decisions:** color engine and embedded ICC dependency licensing.
7. **User-visible result:** consistent colors across supported screens and files.
8. **Technical deliverables:** profile-aware color service and document metadata.
9. **Integration:** picker, compositor, import/export, material model.
10. **Performance:** tile processing and cached transforms within measured budget; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** ICC reference vectors, alpha, wide-gamut and cross-device visual checks; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** known reference colors convert within approved tolerances.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** device-specific profiles and lossy legacy conversions.
16. **Out of scope:** CMYK proofing until validated.

## K09 — Input fidelity and stroke stability

1. **Purpose:** make pen behavior predictable.
2. **Current baseline:** Qt/WinTab adapters, calibration, speed tracker and stabilizer exist.
3. **Missing/defective:** real device behavior and sampling invariance unproven.
4. **Scope:** pressure/tilt/rotation/device capability calibration, timestamp resampling, smoothing and zoom invariance.
5. **Dependencies:** 1,3.
6. **Architecture decisions:** reference device and coordinate/pressure contracts.
7. **User-visible result:** consistent pencil and pen feel.
8. **Technical deliverables:** input telemetry-free diagnostic traces and replay fixtures.
9. **Integration:** viewport, brush evaluators, platform events.
10. **Performance:** measure latency and throughput on R1/R2/R3; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** record/replay, pen lift, pressure/tilt and physical tablet manual matrix; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** approved latency targets and repeatable strokes on qualified devices.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** driver variation and Android stylus signals.
16. **Out of scope:** new brush engine.

## K10 — Digital brushes and presets

1. **Purpose:** make digital brush settings truthful.
2. **Current baseline:** brush evaluator, native brush format and engine exist.
3. **Missing/defective:** unsupported authored settings and preset portability need reconciliation.
4. **Scope:** capability matrix, pressure/spacing/scatter/texture support and preset import/export.
5. **Dependencies:** 9.
6. **Architecture decisions:** unsupported-setting and preset version policy.
7. **User-visible result:** reliable pencil, ink and airbrush presets.
8. **Technical deliverables:** mapped parameters, brush format migrations and authoring diagnostics.
9. **Integration:** Brush Studio, input and undo.
10. **Performance:** long stroke and large tip bounded resource tests; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** replay, migration, pixel fixtures and artist comparisons; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** each shipped control maps to rendered behavior or reports limitation.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** visual drift when migrating presets.
16. **Out of scope:** material simulation rewrite.

## K11 — Realistic medium validation

1. **Purpose:** make material simulation convincing and stable.
2. **Current baseline:** MaterialEngine, material tiles, wetness and mixer exist.
3. **Missing/defective:** physical behavior and visual fidelity not production verified.
4. **Scope:** reproducible medium fixtures for pencil, gouache, watercolor; drying/rewetting and substrate behavior; targeted fixes.
5. **Dependencies:** 3,9,10.
6. **Architecture decisions:** artist-reviewed reference protocol and determinism tolerance.
7. **User-visible result:** controllable media with understandable wet behavior.
8. **Technical deliverables:** verified material-state transitions and diagnostics.
9. **Integration:** compositor, undo, save/reopen and off-canvas.
10. **Performance:** time/peak memory budgets and graceful degradation; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** wet-on-wet, dry, rewet, save/reopen, fault and artist blind review; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** reference corpus passes approved visual and invariance thresholds.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** simulation complexity and regressions.
16. **Out of scope:** claim physically exact reproduction.

## K12 — Brush Studio and library workflow

1. **Purpose:** make authoring usable and portable.
2. **Current baseline:** BrushStudioModel, pad and BrushLibraryStore exist.
3. **Missing/defective:** rendered parameter support and organization need end-to-end proof.
4. **Scope:** preset create, edit, preview, organize, import/export and migration warnings.
5. **Dependencies:** 10,11.
6. **Architecture decisions:** preset capability schema and unsupported controls.
7. **User-visible result:** author and reuse brushes confidently.
8. **Technical deliverables:** Studio editing/preview parity and library versioning.
9. **Integration:** engine capability, undo and disk persistence.
10. **Performance:** lazy thumbnails, bounded preset library memory; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** UI-to-render parity, restart, migration and missing-tip tests; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** every exposed setting round trips and affects matching output.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** preview/production mismatch.
16. **Out of scope:** cloud brush marketplace.

## K13 — Illustration tools and guides

1. **Purpose:** close essential drawing tool gaps.
2. **Current baseline:** tool palette, region, transform and levels exist.
3. **Missing/defective:** clipboard, text, rulers/guides and some tools absent or disabled.
4. **Scope:** clipboard, editable text/font basics, rulers, guides and artist-approved perspective assistance.
5. **Dependencies:** 3,6,7.
6. **Architecture decisions:** text/font storage and fallback; guide coordinate model.
7. **User-visible result:** letter, align and build scenes without leaving application.
8. **Technical deliverables:** clipboard, editable text model and guides.
9. **Integration:** layers, selection, zoom, import/export and undo.
10. **Performance:** stream pasted data; bounded font and preview caches; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** font fallback, clipboard safety, snapping/zoom and undo; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** text stays editable through save/reopen; supported guides predictable.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** font portability and Unicode.
16. **Out of scope:** comic balloon semantics.

## K14 — Workspace and accessibility

1. **Purpose:** make controls coherent on desktop and tablets.
2. **Current baseline:** dock model, panels, shortcut manager and preferences exist.
3. **Missing/defective:** responsive, accessible and workflow quality unverified.
4. **Scope:** customizable workspace, discoverable shortcuts, accessible controls, tablet layout and persistent preferences.
5. **Dependencies:** 1,9,12.
6. **Architecture decisions:** interaction and accessibility target.
7. **User-visible result:** faster consistent navigation on each form factor.
8. **Technical deliverables:** workspace profiles, action registry and accessibility labels.
9. **Integration:** dock, tools, Brush Studio and input.
10. **Performance:** no foreground lag from layout updates; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** screen reader/keyboard, DPI, touch and reset/reopen scenarios; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** artist trials meet agreed task metrics and no inaccessible critical operation.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** platform screen-reader behavior.
16. **Out of scope:** cosmetic redesign alone.

## K15 — Asset identity and local manager

1. **Purpose:** organize reusable resources independently.
2. **Current baseline:** brush library exists; general assets target is interface.
3. **Missing/defective:** no shared stable IDs or general local Asset Manager.
4. **Scope:** approve identity/schema then local import, tags, search, thumbnails, pin and relink.
5. **Dependencies:** 2,4,12.
6. **Architecture decisions:** X1/X10/X13 storage boundaries and identity migration.
7. **User-visible result:** find and reuse local assets without OneKoma.
8. **Technical deliverables:** standalone catalog, resolver and asset version records.
9. **Integration:** documents, brush library, export and recovery.
10. **Performance:** bounded index, lazy thumbnails and disk cache quotas; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** duplicate ID/hash, missing/relink and offline tests; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** KomaPaint works without OneKoma and pinned bytes do not change silently.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** path collisions and data leakage.
16. **Out of scope:** NAS metadata service.

## K16 — Native project formats and portable package

1. **Purpose:** preserve mixed project relationships.
2. **Current baseline:** illustration .koma v9 exists; .pkoma not implemented.
3. **Missing/defective:** comic/animation schema, stable IDs and portability absent.
4. **Scope:** approved .koma types and .pkoma manifest, archive prototype, migration and import/export.
5. **Dependencies:** 2,4,15.
6. **Architecture decisions:** X13 container, schema, IDs, compatibility, security.
7. **User-visible result:** transfer a project across supported devices.
8. **Technical deliverables:** streaming package reader/writer and safe recovery.
9. **Integration:** KomaPaint document types and standalone asset resolver.
10. **Performance:** R2 bounded memory and >4GiB qualified device/storage tests; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** golden graph dedupe, malicious paths, failures, platform transfers; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** all test graphs preserve IDs/relations, missing assets surfaced and sources intact.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** SAF non-atomic providers and legacy caps.
16. **Out of scope:** OneKoma dependency or silent merges.

## K17 — Comic document and page management

1. **Purpose:** establish native multi-page work.
2. **Current baseline:** comic project types not implemented.
3. **Missing/defective:** no page model or page ordering.
4. **Scope:** multi-page .koma model, page manager, bleed/margins and templates.
5. **Dependencies:** 2,3,7,16.
6. **Architecture decisions:** page storage, history, migration and print units.
7. **User-visible result:** create and arrange a comic project offline.
8. **Technical deliverables:** page objects and lazy page editor.
9. **Integration:** canvas, project identity and history.
10. **Performance:** load active page only with bounded thumbnails; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** save/reopen, page move/undo, large page count and Android; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** multi-page work round trips without lost page content.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** huge projects and version migration.
16. **Out of scope:** balloons or automatic layout.

## K18 — Comic panels and lettering

1. **Purpose:** complete page composition workflow.
2. **Current baseline:** no native panel/balloon model.
3. **Missing/defective:** layout and lettering require new editable objects.
4. **Scope:** panel frames/gutters, reading order, editable balloons and dialogue typography.
5. **Dependencies:** 13,17.
6. **Architecture decisions:** panel containment and font fallback semantics.
7. **User-visible result:** make and letter a comic page.
8. **Technical deliverables:** panel/balloon objects and layout commands.
9. **Integration:** layers, page templates, text, undo and export.
10. **Performance:** render visible pages only; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** font/Unicode, panel geometry, undo and print safe-area fixtures; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** artist can create a readable multi-panel page entirely offline.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** font licensing and international typography.
16. **Out of scope:** production team scheduling.

## K19 — Comic delivery and preflight

1. **Purpose:** deliver print and digital comics.
2. **Current baseline:** export foundation is planned; no comic delivery.
3. **Missing/defective:** page batches, bleed and slice planning absent.
4. **Scope:** print export and webtoon slices with configurable preflight and recipes.
5. **Dependencies:** 4,8,18.
6. **Architecture decisions:** PDF/library licensing and color/bleed profiles.
7. **User-visible result:** produce print and web-compliant files.
8. **Technical deliverables:** page-aware delivery pipeline and actionable reports.
9. **Integration:** page geometry, profiles and optional OneKoma records.
10. **Performance:** stream page-by-page; no all-pages allocation; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** bleed/crop fixtures, slicing edge cases, large project and fault tests; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** representative comic exports match stated sizes without manual renaming.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** printer validation and codecs.
16. **Out of scope:** OneKoma mandatory tracking.

## K20 — Animation scene, cels and exposure

1. **Purpose:** build real animation document semantics.
2. **Current baseline:** TimelineState is only UI state.
3. **Missing/defective:** no cels, exposure or actual frame playback.
4. **Scope:** scene, layer/cel IDs, exposure/holds and timeline/X-sheet editing.
5. **Dependencies:** 2,3,16.
6. **Architecture decisions:** cel identity, sparse timeline and file migration.
7. **User-visible result:** draw and retime a short shot.
8. **Technical deliverables:** animation document model and undoable timeline.
9. **Integration:** canvas brushes, asset links and history.
10. **Performance:** do not load all frames; paged timelines; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** timing model, exposure undo, save/reopen and 10k-frame sparse fixture; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** editing and reopening preserve exposures and cel identity.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** memory and edit transaction complexity.
16. **Out of scope:** camera, audio and video codecs.

## K21 — Animation playback and onion skin

1. **Purpose:** make motion reviewable.
2. **Current baseline:** timeline rail does not play frames.
3. **Missing/defective:** playback and onion skin absent.
4. **Scope:** frame-rate clock, onion skin, caches and playback controls.
5. **Dependencies:** 20.
6. **Architecture decisions:** display frame dropping and deterministic playback contract.
7. **User-visible result:** review a scene in motion.
8. **Technical deliverables:** playback scheduler and bounded frame cache.
9. **Integration:** cel model, composite, desktop/tablet interaction.
10. **Performance:** measure target fps on R2 under stated workload; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** timing, dropped-frame behavior, onion rendering and cache eviction; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** measured fps within agreed tolerance and no timeline corruption.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** tablet throttling.
16. **Out of scope:** audio sync or 3D.

## K22 — Animation camera, audio and delivery

1. **Purpose:** finish animation as an output workflow.
2. **Current baseline:** no production playback/export yet.
3. **Missing/defective:** camera/audio/image sequence absent.
4. **Scope:** camera keys, sound import/scrub and image-sequence export; video only after licensing review.
5. **Dependencies:** 4,20,21.
6. **Architecture decisions:** audio, codecs and timing compatibility.
7. **User-visible result:** produce and review an animated shot.
8. **Technical deliverables:** camera tracks, audio sync and render jobs.
9. **Integration:** scene model, color/export and history.
10. **Performance:** bounded render/cache and explicit disk estimate; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** frame-exact timing, audio sync, cancel/resume and output fixtures; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** shot exports correct frame count and deterministic render for specified inputs.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** codec patents and memory.
16. **Out of scope:** automatic in-between generation.

## K23 — Illustration-to-animation continuity

1. **Purpose:** make reuse artist controlled.
2. **Current baseline:** illustration and animation are separate/incomplete.
3. **Missing/defective:** no documented user-controlled transition.
4. **Scope:** explicit wizard selecting static/moving layers, copy/link choices and reversible conversion.
5. **Dependencies:** 15,20.
6. **Architecture decisions:** identity, link versus snapshot and version policy.
7. **User-visible result:** turn illustration elements into chosen animation cels.
8. **Technical deliverables:** conversion commands and relationship records.
9. **Integration:** layers, asset manager, cels and undo.
10. **Performance:** incremental copy and lazy assets; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** shared/pinned links, save/reopen, undo and source untouched; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** artist can choose each moving/static part; no silent splitting.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** ambiguous layering and dependency staleness.
16. **Out of scope:** AI reconstruction.

## K24 — Professional beta and release qualification

1. **Purpose:** verify product in real workflows.
2. **Current baseline:** build and some automated evidence exist.
3. **Missing/defective:** integrated usability, legal and physical device evidence missing.
4. **Scope:** artist pilots, accessibility, localization, signing, recovery and release practices.
5. **Dependencies:** 4,5,6,8,9,12,14,16,19,22,23.
6. **Architecture decisions:** supported features, distribution licence and support policy.
7. **User-visible result:** installable honest beta with recovery guidance.
8. **Technical deliverables:** signed packages, release notes, known limitations and evidence bundle.
9. **Integration:** all shipped pathways.
10. **Performance:** publish R1/R2/R3 metrics and stress results; thresholds must be agreed before implementation, measured against baseline.
11. **Platforms:** Windows/macOS and Android where feature is shipped; explicitly qualify OS, hardware and provider rather than assuming parity.
12. **Tests:** full regression, physical devices, security fuzz and restoration drills; add unit, integration, regression and manual coverage as appropriate.
13. **Acceptance:** all critical criteria pass with independent artifact evidence and no unresolved data-loss blockers.
14. **Exit gate:** review the evidence package in [standards](04-verification-and-decisions.md), demonstrate acceptance on applicable platforms and close or explicitly defer non-critical defects; unresolved data-loss blockers fail.
15. **Risks:** release pressure and hardware gaps.
16. **Out of scope:** claim feature parity with mature competitors.

## Dependencies / critical path

K01 → K02 → K03 → K04/K05/K06/K07; K04 → K08 and K15 → K16; K09 → K10 → K11 → K12; K13 + K17 → K18 → K19; K16 → K20 → K21 → K22; K15 + K20 → K23; K24 follows selected release scope. K14 can proceed independently after K01, subject to K09/K12 integration. K17–K19 and K20–K23 run in parallel after shared foundations, without OneKoma. All edges mean an agreed usable interface, not necessarily waiting for unrelated work. Critical path to illustration beta is K01–K02–K03–K04/K05/K06 and input/brush/workspace gates; comic and animation paths are separate extensions. Exact scheduling and pilot scope remain lead decisions.
