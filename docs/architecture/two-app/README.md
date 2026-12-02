# KomaPaint + OneKoma — Two-Application Architecture

**Status:** Proposed architecture, 2026-12-02. No application code has been changed.
**Binding decisions:** ADR-001 (two applications), ADR-008 (proposal dispositions), ADR-009 (AI policy).

## Master report

- [Two-application architecture report](ARCHITECTURE_REPORT.md) — consolidated summary, decisions, roadmap and validation limitations. An earlier, unrevised version is available as an [editable Google Doc](https://docs.google.com/document/d/1eCFOM5nPYhCAgICmdAs46WpHl2OVqDm6Lq6hjj50mvs/edit).

## Reading order

1. `01-product-vision-and-application-boundaries.md` — product responsibilities and non-negotiable boundaries.
2. `02-komapaint-architecture.md` — KomaPaint modules, standalone Asset Manager, independent operation.
3. `03-oneKoma-architecture.md` — OneKoma shell, registry, references, publishing, production scope, packaging.
4. `04-shared-asset-and-project-infrastructure.md` — IDs, projection, communication, compatibility, locking, integrity.
5. `05-mobile-desktop-transfer.md` — `.pkoma` package, Android↔desktop workflows, validation/recovery.
6. `06-3d-preparation-and-optimization.md` — import, inspection, preparation/rigging, measurable optimization, approval, publishing.
7. `07-technology-and-licensing-evaluation.md` — dependency shortlist and licence constraints.
8. `08-architecture-diagrams.md` — context, discovery, consistency and transfer diagrams.
9. `09-storage-and-collaboration.md` — X10/X14 storage, discovery, consistency and conflicts.
10. `10-onekoma-docs-and-workflows.md` — X11/X12 Docs, links, departments and handoffs.
11. `11-decision-register-x1-x14.md` — revised decision register.
12. `12-studio-research.md` — primary sources, alternatives and licensing research.

## Related

- `docs/adr/` — ADR-001 through ADR-009.
- `docs/roadmap/two-application-implementation-roadmap.md` — dependency-ordered phases.
- `docs/roadmap/product-gap-analysis-and-development-design.md` — KomaPaint gap baseline (two-app direction noted).
- Differentiator pipeline: Google Doc `1xc0Cco5T0tCWtyv7dMPsc-GZGHyC2YLRyKYKjQ0bllE`.

## Evidence convention

`VERIFIED-EXISTING`, `PROPOSED`, `RESEARCH-FINDING`, `UNRESOLVED`, `ASSUMPTION`. Nothing in this directory should be read as implemented or approved unless it says so explicitly.