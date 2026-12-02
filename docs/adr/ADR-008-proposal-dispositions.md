# ADR-008 — Disposition of N1, N2, N3 and Related Proposals

**Status:** Accepted (product-owner decision, 2026-12-02)
**Context:** The Differentiator & Innovation Pipeline previously proposed N1 (Reference Shelf), N2 (Artwork Structure X-Ray) and N3 (Asset Relationship Graph) as KomaPaint-facing systems. The product owner clarified the two-application architecture and rejected artist-facing complexity.

## Decision

- **N1 Project Reference Shelf:** moved to OneKoma as project/reference management. KomaPaint may show project references through simple Asset Manager categories; no standalone KomaPaint reference-board application.
- **N2 Artwork Structure X-Ray:** **rejected**. Removed from active proposals. Do not implement or re-propose it as an artist-facing system. Deterministic analysis may exist only where it serves a concrete feature (preflight, 3D inspection) without an "X-Ray" product surface.
- **N3 Asset Relationship Graph:** **rejected as an artist-facing feature**. Internal dependency records remain necessary for integration, versioning, missing-asset recovery and preflight, but are hidden behind a conventional Asset Manager.
- **N4 Revision Explainer:** retained for design, narrowed to simple visual revision comparison.
- **N5 Delivery Preflight & Export Recipes:** retained for design.
- **N6–N20:** retained as ranked proposals for individual evaluation; not committed scope.

## Consequences

- Documents must remove N2/N3 from active proposal lists and mark them rejected wherever mentioned.
- Internal relationship storage is an implementation detail of OneKoma/shared infrastructure, not a user-facing graph.
- The two-app architecture is the context for all future differentiator evaluation.