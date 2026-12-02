# Full product audit — review draft

Baseline `0e983a2c4a1bb479e0f8bfdfcb4b17c5d59f8582`, branch `arena/5a5c9850-komapaint`. Documentation and research only; **no roadmap stage is authorized or started**. The prior architecture directories were untracked when this branch was opened; they are included as preserved design context, not asserted to have been present in baseline history. No application source, build configuration, tests or dependencies were changed for this review.

## Executive answers

KomaPaint is an early alpha with substantial real brush, raster, material, layers, import, save/recovery, input and workspace code, but export is disabled and true comic/animation production is absent. Code and CI provide a useful foundation, not evidence of professional production readiness. Existing illustration persistence is `.koma` v9, currently subject to explicit limits; `.pkoma`, OneKoma, shared asset identities and NAS collaboration are proposals, not delivered features. A standalone KomaPaint remains architecturally viable; using local SQLite only for OneKoma cache and shared ordinary files as payload authority reduces coupling, but safe concurrent publishing needs enforced fencing or conservative containment. A stage-based path is proposed, with foundational persistence and data safety first, independently scheduled comic and animation tracks, and a separate companion roadmap. None may start without lead approval.

## Read in order

1. [Repository audit and evidence inventory](01-repository-audit.md) — scope, code status and CI specifics.
2. [KomaPaint roadmap](02-komapaint-roadmap.md) — 24 independently gated stages and dependencies.
3. [OneKoma, formats and NAS](03-onekoma-formats-and-nas.md) — workspace, typed Docs/Sheets, package, transfer, concurrency/failures, separate companion plan.
4. [Benchmarks, acceptance and decisions](04-verification-and-decisions.md) — 18 quality dimensions, primary sources, performance tiers, decision/risk register.
5. [Traceability, research and review boundaries](05-traceability-and-research.md) — per-module coverage, integration chains and primary sources.
6. [Preserved earlier architecture index](../architecture/two-app/README.md), [master report](../architecture/two-app/ARCHITECTURE_REPORT.md), [ADRs](../adr/) and [earlier roadmaps](../roadmap/). In case of contradictory evidence about current implementation or CI, the current audit is more recent; earlier documents are design context, not proof.

## Limits and decisions before work

Local CMake/Qt execution and physical-device testing were not possible in this environment. Inspected GitHub Actions success is explicitly qualified in the inventory, including an Android emulator job skipped on that run. This draft inventories all paths but is not an exhaustive semantic code, security, legal or artistic-quality review; deeper validation is required. Competitor documentation was researched, not independently hands-on benchmarked; Hands-on competitor testing and comprehensive existing-test-to-feature mapping remain open. A source-level Android SAF truncation risk needs priority investigation. The lead must approve format and identity contracts, recovery/security/resource policies, UI priorities, cross-platform targets, NAS enforcement/containment, licenses, milestones and acceptance thresholds. No decision in this draft silently overrides the existing X/N registers.
