# Professional benchmark, verification standards and decision register

## Assessment: 18 quality dimensions

Scale: **foundation** = some relevant code, **partial** = substantial pieces with missing end-to-end capability, **absent**, **unverified** = not enough evidence. This is a qualitative gap assessment, not an objective market ranking or a claim we tested competitor products. Details and source anchors in [inventory](01-repository-audit.md).

| Dimension | KomaPaint now | Professional gap / gate |
|---|---|---|
| 1 Creative reliability | partial | fault injection, physical recovery and real-world pilot; zero unresolved data-loss defects |
| 2 Brush responsiveness | foundation | repeatable calibrated input-to-photon distribution and device matrix |
| 3 Brush engine breadth | partial | controls must actually map to renderer, preset migration and artist trials |
| 4 Realistic material | foundation | wet/dry/rewet reference corpus and persistence, not claims of physics |
| 5 Layers/compositing | partial | proven blend/alpha/groups, merge/masks and off-canvas consistency |
| 6 Selection/transforms | partial | universal undo, multi-layer, geometric fidelity and edge behavior |
| 7 Illustration productivity | partial | editable text, clipboard, guides, canvas sizing and clear shortcuts |
| 8 Color fidelity | unverified | working profiles, display/output transforms, reference tolerances |
| 9 Import/interchange | partial | layered formats, profiles and meaningful external round trips |
| 10 Export/delivery | absent in UI | codecs, color and streaming publication; safe failures |
| 11 Comic/manga production | absent | pages, panel/balloons, print/web delivery and editing |
| 12 Animation | UI only | cel/exposure, playback/onion, audio/camera and output |
| 13 Asset/library | partial | general stable assets and version pinning; brush-only library is narrower |
| 14 Recovery/history | partial | transactional mutation, connected journal decision and verified crash recovery |
| 15 Large workloads/memory | unverified | sparse/streaming under R1–R3, safe failure, avoid arbitrary artist caps |
| 16 Platform and hardware | partial | actual pen, touch, DPI, lifecycle and providers across supported OS |
| 17 UX/accessibility | unverified | keyboard/screen-reader, tablet layout, localization and task completion |
| 18 Security/licensing/release | unverified | adversarial parsers, dependency compliance, signing/updates and support |

## External benchmark — workflows, not parity claims

- [Krita brush engines](https://docs.krita.org/en/reference_manual/brushes/brush_engines.html) and [animation timeline](https://docs.krita.org/en/reference_manual/dockers/animation_timeline.html): multiple engines, timelines and reusable exposures. Benchmark brush setup, frame reuse and RAM, not just counts.
- [Clip Studio comic](https://help.clip-studio.com/en-us/manual_en/540_comic/Creating_comics_and_webtoons.htm) and [animation](https://help.clip-studio.com/en-us/manual_en/600_animation/Animating_in_Clip_Studio_Paint.htm): comic creation and cel/timeline workflows. Test page-to-export and animator edit loops; product-tier limits must be checked for the edition being compared.
- [Photoshop layer export](https://helpx.adobe.com/photoshop/desktop/save-and-export/export-files-to-different-formats/export-layers-as-files.html): layer-file delivery and profile options. Compare color/alpha/profile fidelity with golden files, not brand marketing.
- [Procreate Brush Studio](https://help.procreate.com/procreate/handbook/brushes/brush-studio) and [animation](https://help.procreate.com/procreate/handbook/animation/animation-interface): rich stylus control, layer/group animation workflow; compare touch, latency, discoverability and model constraints rather than claiming feature equivalence.
- [OpenToonz Xsheet](https://opentoonz.readthedocs.io/en/latest/working_in_xsheet.html) and [Toon Boom exposure](https://docs.toonboom.com/help/harmony-21/premium/timing/about-exposure.html): exposure/reuse, shot timing and production editing. Validate actual reusable drawings, not frame-count UI.
- [Corel Painter 2023 guide](https://product.corel.com/help/Painter/540111162/Corel-Painter-en/Corel-Painter-2023-Quick-Start-Guide.pdf) and [Watercolor layer help](https://product.corel.com/help/Painter/540111162/Corel-Painter-en/Corel-Painter-Watercolor-Layer.html): brush compatibility, mixer and artist-controlled wet/dry layers. These describe workflows, not verified simulation internals or independently tested results.
- [Rebelle 7 manual](https://www.escapemotions.com/products/rebelle/documents/Rebelle_Manual_v.7.0.pdf): wetness, drying and rewet controls as artist-facing workflows; it does not establish internal simulation physics. Hands-on comparative testing remains outstanding.

Benchmark test scenes: A 4096×4096 illustration with 30 mixed layers and 500 long textured strokes; B 12-page comic with balloons, bleed and 600-dpi output where device storage permits; C 10-second 24-fps animation with reused cels, 6 layers and audio. These are representative benchmarks, **not** feature limits. Capture source assets, document versions, exact device/OS, settings, actions and export outputs; measure percentiles, peak resident memory, disk I/O, startup, undo and recoverability. Do not invent parity, timings or competitor results. Obtain licenses/rights to any external reference projects.

## Acceptance standards and evidence

- **Unit** tests cover local algorithms and invariants; **integration** tests cross real interfaces and formats; **platform execution** identifies OS/device/provider, hardware and build; **manual** follows reproducible steps with results; **production** means actual representative artist usage with consent and issue follow-up. Separate CI, simulator/emulator and physical device evidence. No single category substitutes for the others.
- For each feature publish requirements, input fixtures, expected outputs/tolerances, current version, test command/log and artifact links, platform coverage, unresolved defects, recovery/rollback steps and reviewer/date. New failures in existing safety scenarios block exit. A passing build without scenario evidence is not product acceptance.
- Resource tiers for planning, not capability promises: R1 low-end 4 GB RAM Android/tablet, R2 8 GB mainstream laptop/tablet, R3 16+ GB workstation. OS available memory is lower than installed RAM. Before a stage starts, establish a workload-specific budget for peak RSS, tile cache, startup, latency percentiles and storage; record measurement method, baseline and target. In low memory, evict/recompute/spill or refuse further work with clear explanation while preserving existing unsaved state. No fixed stroke/layer/frame/brush/pigment/texture/undo caps as product policy; hostile-input bounds and finite hardware must be explicitly justified and surfaced rather than silently truncate.
- Correctness: save/restore and undo preserve expected content, version and reference IDs; unsupported operations never silently modify source; all failure paths preserve latest known good work. Fuzz untrusted import/package parsers and test disk full, kill, power interruption, permissions, out-of-memory, lifecycle suspension and external modifications. On provider filesystems without atomic publish guarantees, report uncertainty and keep verified prior copies; no universal atomicity claim.
- Artistic realism requires representative artists, authorized reference media, documented comparison protocol and deterministic settings; usability requires measured tasks and accessibility checks. User satisfaction is not a substitute for data integrity.

## Architectural challenge and recommendations

1. Current application-centric `WorkspaceState` and `CanvasViewport` deserve responsibility mapping and incremental extraction around document commands, transactions, file access and render adapters; no rewrite solely for architectural purity. Maintain deterministic core tests.
2. CPU sparse tile architecture is a plausible foundation; real workload measurements decide acceleration/caching, not speculative GPU dependencies. Material and visual projection must have consistent transactions and explicit conversion when layers merge.
3. Native file limits (2 GiB, 512 layers, 8 docs; 32768 dimensions) conflict with the desired product policy; security and resource controls remain essential. Investigate format-width constraints, migrate safely, measure bounded streaming and require explicit approval before changing limits.
4. Existing timeline cannot grow by merely incrementing frame count: add stable scene/cel identities and exposure as references before scheduling playback. Illustration conversion must be opt-in with chosen static/moving layers, no automatic split.
5. A cache is not a shared database or backup; OneKoma has optional services and local caches, and must not force cloud, accounts or a KomaPaint dependency. See [failure protocol](03-onekoma-formats-and-nas.md).
6. Qt module and proprietary draft license interaction, dynamic relinking/notices, deployed codecs, native platform SDK and third-party assets need legal review for each actual build. The repository `LICENSE` is draft proprietary and `THIRD_PARTY_NOTICES.md` is not proof a distribution complies. No licence conclusions substitute for counsel.

## Decisions / risks / unresolved approvals

| ID | Recommendation / decision to resolve | Risk and approval |
|---|---|---|
| X1 | stable document and asset IDs separate from digests | duplicate IDs / forks; lead approves schema and migration |
| X2 | internal relationship model, no exposed graph | missing dependencies and cycles; lead approves semantics |
| X3 | versioned creative document type and scene/cel contracts | v9 currently illustration only; preserve originals |
| X4 | delivery and export recipes owned by KomaPaint | codecs, color and patent/licensing require review |
| X5 | editable text and font references/fallback | font rights, missing glyphs and cross-platform reflow |
| X6 | versions/snapshots with measured storage budgets | retention vs loss; no unannounced deletion |
| X7 | deterministic inspectable technical processing | no AI creation, verify reproducibility |
| X8 | task-lens UI and optional departments | avoid mandatory project management |
| X9 | telemetry-free local measurement | protect privacy; opt-in diagnostics with redaction |
| X10–X14 | storage/discovery, shared metadata coordination, Docs collaboration, portable package and interoperability options | design decisions only; do not assume proposal is approved or implemented; exact original mapping in [register](../architecture/two-app/11-decision-register-x1-x14.md) governs |
| R0 | Android SAF direct destination truncation in current code | investigate failure after truncate and design provider-safe backup/publication; high severity, not reproduced |
| R1 | data loss in format migration/failure | source-preserving migration, backups, kill/fault tests; release blocker |
| R2 | stale NAS publisher overwrites collaborator | enforced fencing or containment only; never claim locks are sufficient |
| R3 | resource exhaustion / security-bounds versus artistic limits | measured spill/streaming and explicit safe failure |
| R4 | unfinished features represented by UI | label accurately and verify complete route |
| R5 | uncontrolled feature scope / dependency deadlock | independent KomaPaint path and staged gates |
| R6 | rights and distribution | document component/codec/font licenses and obtain counsel |
| R7 | unsupported physical platforms | require device matrix, label unverified capabilities |

Consult and preserve [existing decision register](../architecture/two-app/11-decision-register-x1-x14.md) for N1–N20 and exact X10–X14 definitions. Current report does not approve a product decision; N1 names OneKoma, N2 and artist-facing graph N3 were rejected, N4/N5 need further design, N6–N20 are rankings only.
