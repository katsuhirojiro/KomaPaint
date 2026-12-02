# KomaPaint + OneKoma — Two-Application Implementation Roadmap

**Status:** Proposed roadmap for approval. Replaces the single-application phase ordering in `product-gap-analysis-and-development-design.md` while preserving its illustration/release priorities.
**Date:** 2026-12-02
**Baseline:** KomaPaint source at `0e983a2`; OneKoma has no implementation.

---

## 1. Principles

1. KomaPaint must become a complete, trustworthy illustration tool before the ecosystem expands.
2. OneKoma is a separate desktop application. It is not a KomaPaint panel.
3. Shared infrastructure is designed once, implemented incrementally, and kept small.
4. No phase may make KomaPaint depend on OneKoma.
5. No massive rewrite. Existing KomaPaint modules remain the foundation.
6. Every phase has exit gates. Disabled/placeholder surfaces stay honest.
7. N2 and N3 are rejected. N1 belongs to OneKoma. N4/N5 are approved for design only. N6–N20 are ranked proposals, not committed scope.

## 2. Workstreams and ownership

| Workstream | Owner | Examples |
|---|---|---|
| KomaPaint creative core | KomaPaint | Export, layers, text, palettes, Asset Manager, comic, animation |
| Shared infrastructure | Both (shared libs) | Identity, asset records, project/package format, atomic IO, recipes schema |
| OneKoma production | OneKoma | Registry, references, 3D prep, shots, versions, production tracking |
| Release/platform | Both | Signing, installers, CI, diagnostics, performance harness |

## 3. Dependency graph (what must exist first)

```text
Phase A (KomaPaint illustration completion)
  ├─ ExportService ───────────────┐
  ├─ Editable text/font model ────┤
  ├─ Asset identity + records ────┤  (shared design, minimal implementation)
  └─ Asset Manager v1 (local) ────┤
                                  ▼
Phase B (release + shared formats) ── project.json + package schema + projection schema
  ├─ Signed builds / diagnostics / benchmarks
  ├─ Portable package prototype (Android↔desktop, KomaPaint-only)
  └─ Licence resolution (blocks 3D renderer choice)
                                  ▼
Phase C (KomaPaint materials) ── material/brush version records (shared)
                                  ▼
Phase S1 (OneKoma foundation) ── storage connections + discovery + project catalog + Docs + references + projection
  └─ KomaPaint Asset Manager reads OneKoma projection (integration milestone)
                                  ▼
Phase D (KomaPaint animation) ── scene/cel/exposure model; consumes approved assets
                                  ▼
Phase E (KomaPaint comic) ── pages/panels/balloons; N5 preflight/export recipes
                                  ▼
Phase S2 (OneKoma 3D) ── import/inspect/optimize/approve/publish (requires licence decision)
                                  ▼
Phase F (OneKoma production suite) ── shots/scenes/versions/revisions/tracking/schedules
```

**Parallelism allowed:** Phase C can overlap late Phase B if material work does not depend on OneKoma. Phase S1 can begin only after the shared identity, storage, projection and package schemas are approved and stable. Phase D/E must not wait for OneKoma; they use local assets and the KomaPaint Asset Manager.

## 4. Phase A — KomaPaint illustration workflow completion

**Objective:** create → paint → organize → select/transform → manage layers → save/reopen → export, with undo everywhere, on Windows and one low-RAM target.

**Required:** export (PNG/JPEG/TIFF/WebP, tile-streaming); merge down/visible, flatten, duplicate; selection-undo routing + UI; user palettes; editable text v1 + font registry; tags/smart layer filters (N6 basic, optional); local Asset Manager v1 (import, categories, tags, search, thumbnails, drag-to-use); stable IDs in `.koma` and asset records (shared design); removal/implementation of dead surfaces; About/Preferences corrections; limits register.

**Architecture prerequisites:** approve shared identity/record/package designs (this document set); approve X1-revised (identity as shared value types, not one global DB), X4 export, X5 text, X7 deterministic analysis, X8 task lenses (design only).

**Deliverables:** export service + tests; layer commands; palette store; text objects; local asset library; asset record parser/validator; current-HEAD CI evidence.

**Exit gate:** end-to-end illustration workflow test; 16k×16k export within published extra-memory budget; every new mutation undoable; no new arbitrary caps; KomaPaint works with OneKoma absent (trivially true, but test the asset boundary with a fixture projection).

**Deferred:** OneKoma app, 3D, PSD write, PDF, full relationship features.

## 5. Phase B — Release engineering, trust, and shared formats

**Objective:** external artists can install, paint, export, recover, and transfer projects without developer help; the two-app contract is stable enough to build on.

**Required:** licence/Qt compliance resolution (blocks 3D renderer); signed Windows/macOS/Android artifacts; diagnostics bundle; performance harness (X9); physical tablet matrix; recovery/power-loss/full-disk tests; `project.json`, storage identity, asset projection, `.koma` identity and `.pkoma` schemas v1; KomaPaint-only portable export/import prototype (Android↔desktop); accessibility tokens and geometry tests.

**Exit gate:** G3–G7 substantially complete; offline/network-isolation audit passes; package round-trip fixture passes; no unexpected network connections; licence decision recorded in ADR-001/006.

**Deferred:** OneKoma UI, 3D pipeline, store launch.

## 6. Phase C — KomaPaint brush and material hardening

**Objective:** traditional-media output is convincing, reproducible, and usable on modest hardware.

**Required:** 1.1–1.8 from the pipeline; material/brush version records compatible with OneKoma's future registry; low/high quality convergence; `.kb` stability and compatibility corpus; artist validation protocol.

**Exit gate:** deterministic replay within tolerance; blinded artist review published; no regression in A/B gates.

## 7. Phase S1 — OneKoma foundation (first OneKoma release)

**Objective:** first useful OneKoma release: project management, in-place catalog and storage connections, automatic discovery, basic OneKoma Docs, references and projection integration. **No 3D.**

**Prerequisites:** Phase B identity/storage/projection/package schema and legal gates stable; approved X10–X14 design and qualified storage provider tests. D/E do not depend on S1.

**Required:** Windows/macOS shell; local SQLite index; configured local/USB/SMB/NFS roots; watcher hints and bounded reconciliation across workstations; single-publisher metadata generations and queued proposals; explicit offline/conflict states; simple offline Docs with nested pages and links to real `.koma`/assets, basic sheets and templates; N1 references; project catalog/search; KomaPaint projection; independent `.pkoma` workflow; backup/migration. No mandatory upload, service, account or cloud.

**Exit gate:** external NAS save becomes discoverable on two configured workstations without upload after qualified reconciliation; Finder/Explorer still open files; OneKoma imports to chosen NAS destination; approved version reaches KomaPaint when OneKoma is closed; project opens directly and KomaPaint works with OneKoma absent; package round trips preserve shared identities; dropped notifications, disconnected coordinator, conflicts, failure injection and permissions are handled visibly. No guarantee for unqualified providers.

**Deferred:** 3D, advanced department/shot tracking and simultaneous editing; optional coordinated local service and enforced team reservations require a later approval gate.

## 8. Phase D — KomaPaint 2D animation

**Objective:** a 24-frame, multi-cel shot can be drawn, retimed, played and exported as an image sequence with undo throughout, on desktop and tablet.

**Required:** X3 scene/cel/exposure model; timeline + X-sheet; onion skin; playback + audio scrub; holds/cycles/linked cels; N11 exposure productivity (ranked proposal, approved individually); layer-to-cel advisory (simple, deterministic, no N2 X-Ray); linked backgrounds via asset IDs; image-sequence export + recipes; low-RAM frame cache.

**Exit gate:** 10,000-frame scene opens without loading all frames; 3-cel shot plays at target fps on R2; every exposure edit undoable; no animation placeholders remain; KomaPaint still independent of OneKoma.

## 9. Phase E — KomaPaint comic and manga production

**Objective:** a 4-page comic and a 60-panel vertical episode can be created, lettered, revised and delivered without leaving KomaPaint.

**Required:** multi-page ComicDocument; page navigator; panels/frames/gutters/reading order/bleed/templates; balloons + editable text; N10 dialogue table (ranked proposal, approved individually); N5 preflight + export recipes (webtoon slices, print PDF/PNG/TIFF); panel-aware painting; composition rigs (N7, optional); font registry; naming rules (N17, optional).

**Exit gate:** 60-panel episode exports compliant slices with zero manual renaming; preflight catches seeded faults; print output includes bleed/crop marks; measured assembly-time reduction in creator pilots.

## 10. Phase S2 — OneKoma 3D preparation and optimization

**Objective:** imported models become measurable, approved, resource-efficient KomaPaint assets without destroying originals.

**Prerequisites:** ADR-006 renderer/licensing decision; S1 registry/projection; worker-process isolation decision; fixture corpus.

**Required:** glTF/GLB canonical import; Assimp conversion for OBJ/FBX/DAE/etc. with fidelity reports; inspection report; meshoptimizer LOD/simplification; texture resize/mip/memory optimization; conservative material consolidation; rig/skin validation; non-destructive versions; visual comparison + metrics; approval/publish to KomaPaint; KomaPaint LOD-aware placement.

**Exit gate:** dense fixture → approved LOD with measured error/memory; original recoverable; KomaPaint uses only the approved LOD; offline on R1/R2; no "visually identical" claims; auto-rigging remains out of scope unless separately approved after a feasibility gate.

## 11. Phase F — OneKoma production suite

**Objective:** a solo creator or 2–20 person team can manage projects, scenes, shots, assets, notes, tasks, revisions and deliveries locally.

**Required:** shot/scene model; production tracking; N4 simple visual revision comparison; N5 project-level preflight/delivery records; version sets and review pins (N13, if approved); schedules/status boards; delivery checklists; JSON/CSV export; portable bundles; optional department workspaces and handoffs; evaluate optional LAN coordination service, not a dependency.

**Exit gate:** 10,000 assets/50,000 relations query under 200 ms on R1; missing/stale detection complete on fixtures; project bundle moves machines with zero broken links; 2–3 team pilots show reduced handoff rework; no application account or internet required; a NAS requires a local network.

**Deferred:** real-time multi-user co-editing, cloud DAM, per-seat licensing, Android OneKoma.

## 12. Cross-phase performance and integrity requirements

- KomaPaint: stroke latency, canvas responsiveness, export memory, recovery reliability, and material reproducibility targets from the Differentiator Pipeline remain in force.
- OneKoma: inspection/optimization time and memory targets in `06-3d-preparation-and-optimization.md`; registry/search targets in Phase F; package import memory/cancellation targets in `05-mobile-desktop-transfer.md`.
- Neither app may silently discard artwork, source assets, versions, or history. Performance modes are visible and reversible.
- All long operations are cancellable and recoverable; atomic replacement is asserted only on qualified providers, with staged fallback and explicit limitations elsewhere.

## 13. Testing matrix

| Area | Tests |
|---|---|
| Shared schemas | Golden JSON fixtures; version negotiation; unknown-field preservation; path traversal rejection |
| Projection | Atomic publish under fault injection; KomaPaint read-only behaviour; OneKoma-absent operation |
| Packages | Round-trip Android/Windows/macOS; corrupt/newer/older packages; low-disk/cancel; dedupe |
| 3D | Fixture corpus with known triangle/texture metrics; LOD error bounds; texture memory accounting; malformed files/fuzzing |
| KomaPaint | Existing Qt-free suites + Qt/QML CI; export/layer/text/asset tests; comic/animation acceptance tests |
| OneKoma | Storage discovery, missed events, reconnection, local registry migration, fenced ownership, explicit conflicts, Docs links, scoped ACLs, offline audit |
| Platforms | Windows/macOS/Android CI at one commit; physical R1/R2 device runs before beta claims |

## 14. What is explicitly not in the initial scope

N2 X-Ray, N3 artist-facing graph, generative AI, cloud collaboration, asset marketplace, full DCC reimplementation, auto-rigging as a committed feature, Android OneKoma, real-time multi-user editing, and any feature that makes KomaPaint require OneKoma.