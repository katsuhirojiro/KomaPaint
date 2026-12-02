# Shared Asset and Project Infrastructure

**Status:** Architecture direction. This is the integration contract between KomaPaint and OneKoma.
**Requirement:** KomaPaint must operate independently; OneKoma must enhance, not gate, the ecosystem.

---

## 1. Design goals

1. Stable asset identity independent of absolute paths.
2. OneKoma can prepare/version/optimize assets; KomaPaint can consume approved versions through a familiar Asset Manager.
3. Offline, local-first, no accounts, no mandatory cloud.
4. Portable across Windows, macOS and Android via a validated project package.
5. Backward compatible and migratable, with explicit version negotiation.
6. Safe concurrent access: no corrupted project when both apps run.
7. No fragile dependency on OneKoma's private database.

## 2. The integration surface: a published projection, not a live database

**Decision (PROPOSED, ADR-002):** OneKoma owns a private registry (SQLite). KomaPaint never opens it. OneKoma publishes a versioned, read-only **asset projection** into the project folder. KomaPaint reads that projection through `assetbridge`.

Why:

- KomaPaint can be installed and used without OneKoma.
- OneKoma can change its internal schema without breaking KomaPaint.
- The projection is inspectable JSON + files, which suits portable packages, backups, and debugging.
- Atomic replacement gives KomaPaint a consistent snapshot.

Trade-off: the projection can be stale until OneKoma publishes. The UI shows `Update available`; the artist chooses when to update. This is deliberate: a painting session must not change assets underneath the artist.

## 3. Project layout (PROPOSED)

A configured local or NAS project may retain its existing `Characters/Hana/Animation/Hana_Walk.koma` layout. Artists can use Explorer/Finder. A project metadata root contains `project.json` and versioned immutable OneKoma metadata/Docs generations, asset projection manifests and optional immutable version snapshots; it does not relocate ordinary working files. Every path is a logical `storageId` plus root-relative path. Each host maps the root locally; package metadata contains portable paths, never credentials or host-specific absolute paths. OneKoma SQLite databases and disposable caches live on each workstation's local application data, not on the share. Real snapshots exist only after explicit capture; mutable files are not implicitly immutable.

Publication is generation-based: immutable objects and complete manifest, then a single tested atomic current-pointer update. On unqualified providers publication is disabled/read-only; no multi-file transaction is assumed. See [storage](09-storage-and-collaboration.md).

## 4. Identity model (PROPOSED — replaces earlier X1 assumption of one global registry)

| Entity | Identity | Notes |
|---|---|---|
| Project | `projectId` (UUID) | Stable across moves/renames |
| Asset | `assetId` (UUID) | Stable across versions and renames |
| Asset version | `versionId` (UUID) + content hash | Immutable payload |
| Document | `documentId` in `.koma` header | Existing format gains an optional ID block |
| Reference | `referenceId` (UUID) | OneKoma-managed |
| Export recipe | `recipeId` + schema version | Text file, shareable |
| Shot/scene/task | OneKoma-internal IDs | Not required by KomaPaint |

Earlier X1 assumed one registry for everything. In the two-app model, identity is a **shared value type**, not a shared database. Each app stores what it needs; the projection carries the subset KomaPaint needs.

## 5. Asset record schema (PROPOSED)

A record carries schema, assetId, type, display name, tags, `storageId` and relative working path, approvedVersionId, explicit immutable version IDs/hashes and optional thumbnails and licence notes. A mutable external file is indexed in place; its hash is observation, not proof of an immutable source version. Each approved/pinned version resolves to an actual immutable snapshot; identity is independent of content hash and multiple records may share identical bytes. Unknown supported fields are preserved. The precise wire schema is unresolved.

## 6. Communication and synchronization (PROPOSED)

Each OneKoma workstation watches/scans configured roots and maintains a local SQLite cache; remote changes converge after successful reconciliation, without cloud. A designated single publisher serializes shared metadata and projection generations, while peers queue unique revision-based proposals. The shared folder holds actual payloads; `.pkoma` is portable transfer; optional usage reports/deep links never gate access. Optional local-network coordination service is a future alternative, not mandatory for KomaPaint or solo operation. See [X10/X14](09-storage-and-collaboration.md).

## 7. Missing assets and recovery (PROPOSED)

- Every reference is `assetId` (+ optional `versionId`) + expected content hash.
- On open, KomaPaint verifies presence and hash. States: `OK`, `Missing`, `Modified`, `Version unavailable`, `Projection corrupt`.
- Missing assets never block document opening. The document renders with a placeholder and a clear badge. Painting remains possible.
- Recovery options: locate a file with matching hash, re-import from a package, restore from OneKoma's immutable source version, or relink to a different asset with an explicit user command.
- OneKoma can run a project-wide missing/modified report and repair from source versions or packages.

## 8. Backward compatibility (PROPOSED)

- `project.json`, `index.json`, records, recipes and packages all carry schema versions.
- Readers accept older minor versions; unknown fields are preserved; newer major versions are refused with an actionable message, not a crash.
- Migrations run on a copy or after a backup, are logged, and are reversible until the user confirms.
- `.koma` remains independently versioned. Adding an optional document-ID block must not break existing readers.
- KomaPaint must always be able to open a `.koma` file extracted from a project without any project metadata.

## 9. Concurrency and locking (PROPOSED)

Multi-workstation NAS use is required, but uncontrolled simultaneous `.koma` editing is not supported. Coordinator reservations are advisory; do not imply Explorer or other applications honor them. Guarded shared overwrite requires a qualified exclusive lock held across hash recheck and atomic replacement. If unavailable, write a conflict copy instead. Local SQLite is never shared across hosts. Single-publisher generation protocol, durable proposals, no unsafe stale-owner takeover, explicit recovery and conflicts are specified in [X10/X14](09-storage-and-collaboration.md).

## 10. Portable project packages (summary; full spec in `05-mobile-desktop-transfer.md`)

A `.pkoma` is a portable file package containing multiple native `.koma` documents, linked assets/versions, references, relationships and a versioned manifest; KomaPaint owns both formats. ZIP64 is a candidate, not finalized. A supported live folder on a mounted share may also be opened directly without package extraction. Provider-dependent atomicity, Android SAF, conflict and migration rules are in [X13](05-mobile-desktop-transfer.md).

## 11. Security and integrity

- Reject absolute paths, `..` traversal, drive letters, UNC paths, symlinks escaping the project, and device files in packages/records.
- Verify hashes on import and on demand. Do not execute scripts, macros, or external commands from metadata.
- Treat 3D/archive parsers as attack surface: fuzz them, bound allocations by real available memory, and isolate crashes where practical.
- No mandatory network listeners or cloud egress. Shared-folder access is explicitly configured; optional local service has its own security gate.

## 12. Open decisions (UNRESOLVED)

1. UUID vs ULID for IDs (portability vs. sortability).
2. Whether `assets/index.json` is one file or sharded for 10k+ assets.
3. Whether KomaPaint may write a local `local/` cache inside the project or only in app-data.
4. Exact `.koma` document-ID extension block and version bump.
5. Whether references are packaged by default or opt-in (size/privacy).
6. Whether a localhost IPC channel is worth the security/complexity cost for v1.
7. Qualified provider semantics and optional local-service fencing; shared NAS files and discovery are core requirements, not deferred.