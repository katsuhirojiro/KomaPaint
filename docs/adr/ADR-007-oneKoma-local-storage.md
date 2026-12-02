# ADR-007 — OneKoma Uses a Local SQLite Registry With WAL and Explicit Locking

**Status:** Proposed
**Context:** OneKoma needs a queryable local store for assets, references, versions and production records. It must be offline, portable, and safe when KomaPaint reads published output concurrently.

## Decision

- Each workstation uses OneKoma-private SQLite (WAL only on local filesystem) for search/cache and durable pending work; KomaPaint never opens it.
- Shared NAS contains actual files and versioned shared metadata; no shared multi-host SQLite. One designated publisher serializes generations, with independent workstation discovery and queued proposals.
- A lock file or lease cannot safely fence a paused prior writer; no automatic takeover. Manual verified shutdown/isolated takeover or later optional service with enforced fencing is required.
- Migrations are versioned and backed up. See [storage design](../architecture/two-app/09-storage-and-collaboration.md).

## Consequences

- Positive: zero-config, single-file, cross-platform binary format, excellent read performance, no server.
- Negative: single writer; WAL does not work on network filesystems; need explicit backup/migration discipline.
- Testing: lock contention, stale locks, crash during migration, disk-full behaviour.

## Alternatives rejected

- JSON-files-only registry: poor query/scale behaviour for 10k+ assets and relationships.
- Embedded server database (PostgreSQL etc.): operational burden and overkill for a desktop companion.
- Cloud database: violates offline/local-first requirements.