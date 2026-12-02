# ADR-005 — glTF/GLB Canonical 3D Pipeline With Non-Destructive Optimization

**Status:** Proposed
**Context:** OneKoma must import 3D models, prepare/optimize them, and publish production-ready assets to KomaPaint. Originals must remain recoverable; optimization must be measurable; modest hardware matters.

## Decision

- Use glTF 2.0/GLB as the canonical runtime format. Preserve the original import as an immutable `source` version.
- Use Assimp (BSD-3-Clause) for non-glTF import where fidelity is acceptable, always with a conversion report.
- Use meshoptimizer (MIT) for simplification/LOD/vertex/index optimization.
- Optimization creates derived versions linked by `derivedFrom`. Only artist-approved versions are published to KomaPaint.
- Every optimization reports measured geometry error, texture/decoded-memory changes, material/rig changes, and fixed-preview comparisons. Never claim guaranteed visual identity.
- KomaPaint consumes approved runtime assets/LODs only; it does not run the optimization pipeline.

## Consequences

- Positive: open royalty-free runtime format, measurable resource savings, non-destructive workflow, clear KomaPaint boundary.
- Negative: FBX/Blender fidelity gaps; need a fixture corpus and honest reports; LOD/rig validation effort.
- Deferred: auto-rigging. Research tools (RigNet GPLv3/commercial; UniRig MIT code with separate checkpoint/data terms) are not initial dependencies and would require a separate feasibility/licensing/AI-policy review.

## Alternatives rejected

- Direct `.blend`/proprietary parsing as a core promise: fragile and out of scope; ask for glTF/FBX export.
- Destructive in-place optimization: violates recoverability.
- GPU-only optimization: excludes modest hardware and complicates determinism.