# OneKoma Architecture

**Status:** Architecture direction — **all OneKoma capabilities are PROPOSED; no OneKoma implementation exists in this repository.**
**Platforms:** Windows, macOS (desktop only). No Android application.

---

## 1. Role

OneKoma is a standalone production environment for artists and small studios. It prepares, organizes, optimizes, versions and tracks the non-painting parts of creative production, and publishes approved assets to KomaPaint through a stable on-disk contract.

It is **not** a KomaPaint document editor, not a 3D DCC, and not a cloud service.

## 2. Application shape (PROPOSED)

OneKoma is a second executable (`oneKoma`) in the same repository, with its own QML shell and its own data model. It links shared libraries but does not link KomaPaint's canvas/brush/material UI.

```
apps/
  desktop/        # KomaPaint (existing)
  oneKoma/        # OneKoma desktop shell (PROPOSED)
src/
  shared/         # PROPOSED: libraries used by both apps
    identity/     # stable IDs, content hashes, schema versions
    assetcore/    # asset record types, index reader/writer, validation
    project/      # project.json, package format, migrations
    platform/     # file locking, atomic writes, paths, logging
  oneKoma/        # PROPOSED: OneKoma-only domain
    registry/     # SQLite-backed asset/project registry
    references/   # N1 reference management
    assets3d/     # import, inspect, optimize, LOD, versions
    production/   # shots, scenes, tasks, schedules, revisions
    publish/      # writes the KomaPaint-readable projection
    packages/     # portable project import/export
  ... existing KomaPaint modules ...
```

### 2.1 What is shared vs. independent

| Shared library (both apps link) | OneKoma-only | KomaPaint-only |
|---|---|---|
| Stable ID + content-hash utilities | SQLite registry and schema | Canvas, tiles, brushes, materials |
| Asset record/index schema + validation | 3D import/optimization | Layers, selection, transform, region |
| Project package format + migrations | Reference manager UI | Comic/animation document types |
| Atomic file/locking/path utilities | Production tracking | Artist-facing Asset Manager |
| `.koma` reader for metadata/preflight (read-only) | Publish/projection writer | Painting UI and input |
| Export recipe schema (not the codec implementation) | Package import/export UI | Export codecs |

**Rule:** shared libraries must be small, stable, and free of UI. KomaPaint must not link OneKoma's registry, 3D stack, or production modules.

## 3. Storage architecture (PROPOSED; X10/X14)

The NAS, SMB/NFS mounted share, local folder or external disk contains the **actual files**, visible through Explorer/Finder. OneKoma watches and reconciles configured roots in place, without manual uploads; imports can target a chosen shared folder. Each workstation keeps a private SQLite index on local storage, never a multi-host SQLite WAL on NAS. A designated single metadata coordinator publishes immutable project metadata generations and read-only KomaPaint asset projections; other workstations submit durable proposals and independently discover filesystem changes. When disconnected or the coordinator is unavailable, edits are pending and conflicts are explicit; automatic failover is prohibited without enforced fencing. OS/NAS ACLs remain authoritative. Full discovery, authority, locking, provider qualification and recovery contract: [X10/X14](09-storage-and-collaboration.md).

OneKoma Docs provides offline pages, links to actual `.koma` and other production entities, optional workspaces and basic sheets. Advanced departments, workflows and review are staged: [X11/X12](10-onekoma-docs-and-workflows.md). KomaPaint opens projects and owns both `.koma` and `.pkoma`; OneKoma never requires upload or owns creative formats.

## 4. Asset identity and versioning (PROPOSED)

- Every asset has a stable `assetId` (UUID/ULID) and a `versionId` per published version.
- Immutable published snapshots are addressed by hash; working files stay at their normal paths. Equal bytes may share package payloads without merging asset identities. An external change is detected, not silently declared an approved version.
- Metadata records include: type, name, tags, source file name (not absolute path), author, licence note, creation/import time, schema version, thumbnail, and type-specific fields.
- Preserve source files in place and make an immutable snapshot where version history is requested; optimization creates derived versions linked by `derivedFrom`. Do not promise historical snapshots of externally overwritten files.
- KomaPaint references assets by `assetId` + optional pinned `versionId`. Missing payloads are reported, never silently replaced.

## 5. 3D preparation and optimization (PROPOSED — see `06-3d-preparation-and-optimization.md`)

Pipeline: import → inspect → (optional rig) → optimize → preview/compare → approve → publish.

- **Import:** glTF 2.0/GLB is the canonical interchange and runtime format. Assimp (BSD-3-Clause) may be used for OBJ/FBX/DAE/3DS/etc. conversion, with per-format fidelity reports. Blender-specific or proprietary formats are not guaranteed.
- **Inspect:** geometry counts, materials, texture dimensions/formats, UV sets, skin/rig presence, bounding volume, estimated VRAM/RAM, duplicate/unused data, missing textures.
- **Optimize:** mesh simplification and LOD generation (meshoptimizer, MIT), texture resizing/compression, material consolidation, unused-data removal, rig/skin checks. Deterministic and measurable.
- **Approve:** side-by-side preview with geometric error metrics (e.g. normalized deviation), texture memory before/after, and an explicit "visually identical" disclaimer where guarantees are impossible.
- **Publish:** only approved versions appear in KomaPaint's Asset Manager. Originals remain recoverable in OneKoma.

## 6. Reference management (N1 moved here) (PROPOSED)

OneKoma stores reference boards per project: images, links, notes, tags, crops, and associations to assets/shots/documents. It can publish selected references into the project projection so KomaPaint shows them in a simple "Project References" category. KomaPaint does not implement a full reference-board application.

## 7. Revision comparison (N4, narrowed) (PROPOSED)

A simple visual comparison between two versions of an asset/document: side-by-side, wipe, overlay/difference, and a short factual summary (dimensions, layers added/removed if available, file size, date, author note). No project-analysis system, no graph, no AI commentary.

## 8. Delivery preflight and export recipes (N5) (PROPOSED)

Reusable, text-based export recipes (destination, dimensions, scale, format, naming template, page/shot range). Preflight validates missing assets/fonts/links, stale published versions, naming collisions, and estimated output size. KomaPaint executes artwork exports; OneKoma can orchestrate project-level delivery and record the result. The recipe schema is shared; execution stays in the app that owns the content.

## 9. Offline and resource behaviour

- Every OneKoma feature works offline. No activation, account, telemetry, or cloud dependency.
- 3D optimization runs on CPU by default and must be usable on a 4 GB/6 GB-class machine for typical character props. GPU preview is optional and must degrade gracefully.
- Long operations are cancellable, incremental where possible, and never block KomaPaint (separate process).
- Memory/disk budgets are explicit. OneKoma must not create unbounded caches; cache eviction is deterministic and visible.

## 10. Security and integrity (PROPOSED)

- Treat imported models, archives and project packages as untrusted: path traversal rejection, size/ratio limits based on real resources, no embedded script execution, no external process invocation from asset metadata.
- Validate schema versions and hashes on import; quarantine corrupt records rather than deleting them.
- Atomic writes for registry and projection; backups before migrations; migration is reversible until the user confirms.
- Access to a configured shared root is user-authorized; no cloud egress or network credential in project metadata.

## 11. Packaging (PROPOSED)

- Windows: one installer (or a suite installer) containing KomaPaint and OneKoma as separate executables, with KomaPaint associations for `.koma` and `.pkoma`.
- macOS: two `.app` bundles, signed/notarized together, sharing no runtime process.
- Android: KomaPaint APK/AAB only; OneKoma is not built for Android.
- Shared libraries are compiled into each app; no fragile shared-DLL runtime dependency beyond Qt and the OS.