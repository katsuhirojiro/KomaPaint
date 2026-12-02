# Architecture Decision Records

Decisions are dated 2026-12-02. `Accepted` means the product owner fixed the direction; `Proposed` means the design still needs implementation-time validation. No ADR authorizes an application rewrite.

| ADR | Title | Status |
|---|---|---|
| ADR-001 | KomaPaint and OneKoma are separate applications | Accepted |
| ADR-002 | Integrate through a published asset projection, not OneKoma's live database | Proposed |
| ADR-003 | Stable IDs and content-addressed asset payloads | Proposed |
| ADR-004 | Portable project package with manifest validation | Proposed |
| ADR-005 | glTF/GLB canonical 3D pipeline with non-destructive optimization | Proposed |
| ADR-006 | 3D renderer choice is blocked on the project licence decision | Proposed (blocker) |
| ADR-007 | OneKoma uses a local SQLite registry with WAL and explicit locking | Proposed |
| ADR-008 | Disposition of N1, N2, N3 and related proposals | Accepted |
| ADR-009 | AI policy for KomaPaint and OneKoma | Accepted |

Architecture documents: `docs/architecture/two-app/README.md`.
Roadmap: `docs/roadmap/two-application-implementation-roadmap.md`.