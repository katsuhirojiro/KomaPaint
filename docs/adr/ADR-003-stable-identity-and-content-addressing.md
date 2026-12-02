# ADR-003 — Stable IDs and Content-Addressed Asset Payloads

**Status:** Proposed
**Context:** The earlier X1 proposal assumed a single global asset registry. The two-app model needs identity without a shared runtime database and without fragile absolute paths.

## Decision

- Assets, versions, projects, references, recipes and documents carry stable IDs (UUID or ULID — final choice open).
- Working asset files remain in their original storage locations. Explicit immutable snapshots and package payloads may be content-addressed; hash deduplication never merges identities.
- Metadata references payloads by project-relative path + hash. Absolute paths are forbidden in portable metadata.
- KomaPaint references `assetId` with optional pinned `versionId`; missing/mismatched payloads are reported, never silently substituted.
- Identity is a shared value-type library, not a shared database. Each app stores its own records.

## Consequences

- Positive: dedupe, integrity verification, safe copying, version pinning, missing-asset detection, portable packages.
- Negative: need garbage collection policy for unreferenced blobs; IDs must be added to `.koma` via a backward-compatible extension block.
- Open: UUID vs ULID; index sharding; GC UX.

## Alternatives rejected

- Path-based identity: breaks on move/rename and across devices.
- One global registry shared by both apps: recreates coupling and violates OneKoma-optional design.