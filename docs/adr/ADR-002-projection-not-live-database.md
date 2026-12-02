# ADR-002 — Integrate Through a Published Asset Projection, Not OneKoma's Live Database

**Status:** Proposed
**Context:** KomaPaint needs OneKoma-prepared assets (including 3D) in its Asset Manager. KomaPaint must work when OneKoma is absent. OneKoma's internal schema will evolve.

## Decision

Each OneKoma workstation owns a local SQLite index; a designated single publisher commits immutable shared metadata/projection generations on the configured project storage. Files remain at their ordinary local/NAS paths; only explicitly captured versions are immutable. KomaPaint reads the versioned projection, never SQLite, and can work without OneKoma. A complete manifest/pointer publication is conditional on qualified provider semantics; no multi-file atomic transaction is implied. See [X10/X14](../architecture/two-app/09-storage-and-collaboration.md).

KomaPaint never opens OneKoma's SQLite database and never writes OneKoma-managed directories.

## Consequences

- Positive: KomaPaint independence; schema evolution isolated; projection is inspectable, portable, backup-friendly; atomic snapshots avoid partial reads.
- Negative: projection can be stale until publish; requires an explicit publish/approve step; duplicates some metadata on disk.
- Mitigation: `Update available` badges and artist-controlled update; dedupe payloads by content hash.

## Alternatives rejected

- KomaPaint reading OneKoma SQLite directly: couples schemas, locking and installation; violates independence.
- Mandatory localhost IPC/service: adds security and lifecycle complexity; not needed for asset access. May be added later for optional convenience commands.
- Shared network database: violates offline/local-first and modest-hardware goals.