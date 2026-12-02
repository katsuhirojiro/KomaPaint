# KomaPaint + OneKoma — Product Vision and Application Boundaries

**Status:** Architecture direction (product-owner decision, 2026-12-02)
**Applies to:** KomaPaint and OneKoma
**Supersedes:** Any earlier document that treats OneKoma as a KomaPaint module, panel, or DBMS feature.

---

## 1. The decision

KomaPaint and OneKoma are **two separate applications** with one shared project and asset ecosystem.

| | **KomaPaint** | **OneKoma** |
|---|---|---|
| Purpose | Create artwork | Prepare, organize, optimize and track creative production |
| Users | Illustrators, comic/manga artists, animators, concept/background artists | The same artists, plus leads, producers, technical artists and small studios |
| Platforms | Windows, macOS, Android | **Windows, macOS only** |
| Runs without the other app? | **Yes — always** | Yes, but its value is highest with KomaPaint |
| Owns | Authoritative artwork, brushes, materials, documents, creative tools | Project records, asset registry, references, versions, 3D preparation, production metadata |
| Must never own | Production database, 3D optimization pipeline, studio tracking | Artistic creation tools, generative artwork, authoritative paint strokes |

OneKoma is distributed alongside KomaPaint as a companion desktop application. It is not a KomaPaint panel, not a plugin, and not a renamed document format.

## 2. Why two applications

The previous single-application plan put a production database (OneKoma) inside a painting application. That creates three problems:

1. **Scope coupling.** A painting release would be blocked by production-management features, and vice versa.
2. **Platform conflict.** OneKoma is desktop-only; KomaPaint must remain excellent on Android. A single binary cannot express that cleanly.
3. **User-model conflict.** Artists want a calm creative tool. Production infrastructure is valuable but must not turn the painting UI into an enterprise application.

Two applications let KomaPaint stay focused and let OneKoma become a real production environment. The cost is that we must design a genuine integration contract instead of in-process calls. That contract is the subject of `04-shared-asset-and-project-infrastructure.md`.

## 3. Product responsibilities

### 3.1 KomaPaint (verified existing + planned)

**Verified existing (source at `0e983a2`):** sparse-tile canvas, CPU compositor, digital/realistic brush engines, material simulation, Brush Studio, layers/folders/references, selection/transform/levels, `.koma` save/open, recovery, docking, Android/desktop shells.

**Planned (not implemented):** export, merge/flatten/duplicate layers, selection-undo UI, editable text, user palettes, comic subsystem, animation subsystem, artist-facing **Asset Manager**.

KomaPaint's Asset Manager must feel as approachable as Clip Studio Paint's Material palette: categories, tags, search, thumbnails, drag-to-use, and clear "where did this come from" information. It must work when OneKoma is not installed, using a local asset library. When OneKoma is present, the same UI can show project assets prepared by OneKoma.

### 3.2 OneKoma (all proposed; no implementation exists)

OneKoma consolidates workflows that artists and small studios currently spread across file explorers, spreadsheets, PureRef, ShotGrid/ftrack, Perforce, Blender/DCC tools, texture utilities and ad-hoc scripts:

- Project creation, structure, documentation and templates.
- Asset registry, metadata, tags, search, thumbnails, collections.
- Reference management (the former N1 concept lives here).
- 3D asset import, inspection, preparation, optimization and versioned publishing.
- Shot/scene organization and production tracking.
- Version/revision records and simple visual revision comparison (N4).
- Delivery validation and reusable export recipes (N5).
- Portable project package import/export for Android ↔ desktop continuity.

OneKoma is **not** a 3D DCC, not a video editor, not a render farm, and not a cloud service. Where a workflow needs a specialist tool (rigging, retopology, sculpting, compositing), OneKoma should integrate through open formats rather than reimplement it.

## 4. Non-negotiable boundaries

1. **KomaPaint independence.** No KomaPaint feature may require OneKoma to be installed, running, or reachable. Shared libraries must be linked into KomaPaint, not provided by a OneKoma process.
2. **No fragile paths.** Integration must not depend on hard-coded absolute paths. Assets are addressed by stable IDs and resolved through a project-relative store with explicit missing-asset handling.
3. **Artist-facing simplicity.** KomaPaint users see assets, not databases or graphs. OneKoma users see projects, assets, shots and versions, not SQL.
4. **CPU-authoritative artwork.** Unchanged. OneKoma never becomes the owner of paint strokes.
5. **Offline-first, no accounts, no mandatory cloud, no subscriptions, no feature tiers.**
6. **AI policy (binding):**
   - KomaPaint: no generative AI, no AI-assisted drawing/painting, no AI-generated artistic content, no AI participation in artistic creation.
   - OneKoma: AI may be evaluated only for non-artistic technical tasks (e.g. technical 3D analysis). Deterministic, inspectable algorithms are preferred. AI must never be mandatory, cloud-dependent, or a hidden production dependency. No generative-art backdoor into KomaPaint.
7. **No arbitrary creative limits** in KomaPaint. OneKoma may surface resource costs, but must never silently discard source assets.
8. **No silent destructive optimization.** Originals are immutable; optimized versions are separate, inspectable, and reversible.

## 5. What this changes in existing plans

| Earlier idea | New status |
|---|---|
| OneKoma as Phase F module inside KomaPaint | **Replaced** by separate desktop application (Phases S1/S2/F) |
| N1 Project Reference Shelf in KomaPaint | **Moved to OneKoma**; KomaPaint gets simple access to project references |
| N2 Artwork Structure X-Ray | **Rejected**; removed from active proposals |
| N3 Asset Relationship Graph (artist-facing) | **Rejected**; internal dependency records remain, hidden behind Asset Manager |
| N4 Revision Explainer | Retained for design, narrowed to simple visual comparison |
| N5 Delivery Preflight & Export Recipes | Retained for design |
| X1–X9 foundations | Proceed to detailed design, re-scoped for two applications (see `04-...`) |
| N6–N20 | Retained as ranked proposals; not auto-approved, not in initial scope |

## 6. Evidence labels used in this document set

Every statement in the two-app architecture documents is one of:

- **VERIFIED-EXISTING** — present in source at the cited commit.
- **PROPOSED** — new capability requiring approval and implementation.
- **RESEARCH** — finding from external documentation or credible discussions, cited.
- **UNRESOLVED** — technical decision not yet made.
- **ASSUMPTION** — requires validation with users or prototypes.

No document in this set is evidence that a feature works.

## 7. 2026-12-02 expansion

NAS and mounted storage remain actual accessible files; OneKoma discovers them without uploads and supplies offline Docs linked to real entities. KomaPaint owns `.koma` and `.pkoma`. Read [storage](09-storage-and-collaboration.md), [Docs](10-onekoma-docs-and-workflows.md) and [X1–X14](11-decision-register-x1-x14.md). The prior `.komaproj` proposal is rejected. No mandatory cloud, application accounts or subscriptions.
