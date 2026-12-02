# ADR-004 — Portable Project Package With Manifest Validation

**Status:** Proposed
**Context:** Android has KomaPaint but no OneKoma. Users must move complete projects to desktop and back. Copying a folder is insufficient: paths, versions, missing files and corruption must be handled.

## Decision

The project lead rejected the earlier `.komaproj` proposal and requires `.pkoma` as the portable package, owned by KomaPaint alongside native `.koma`. Multiple documents, assets, references, versions and relationships must survive deduplicated transfer. ZIP64 is a candidate, not a finalized container. Import/export and activation are transactional only where provider semantics permit; SAF and non-atomic providers require staging, explicit status and recovery. KomaPaint can import/export without OneKoma and open qualified shared folders directly. See [X13](../architecture/two-app/05-mobile-desktop-transfer.md).

## Consequences

- Positive: reliable Android↔desktop continuity, backup/handoff/archive format, integrity guarantees, dedupe on re-import.
- Negative: export/import cost for large projects; need streaming and cancellation; schema governance required.
- Open: ZIP64/split packages, delta packages, default inclusion of references, HTML index.

## Alternatives rejected

- Raw folder copy: no integrity, version or missing-file semantics.
- Cloud sync as the transfer mechanism: violates no-mandatory-cloud and offline requirements.
- OneKoma-only backup format: excludes Android users.