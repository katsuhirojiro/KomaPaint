# ADR-001 — KomaPaint and OneKoma Are Separate Applications

**Status:** Accepted (product-owner decision, 2026-12-02)
**Context:** Earlier plans treated OneKoma as a Phase F module/DBMS inside KomaPaint. The product owner clarified that OneKoma is a companion desktop production application, Windows/macOS only, distributed alongside KomaPaint. Android participates via portable packages.

## Decision

Build two executables from one repository:

- `KomaPaint` — creative application (Windows, macOS, Android). Independent of OneKoma.
- `OneKoma` — production application (Windows, macOS). Optional companion.

Shared infrastructure is a set of small static libraries linked into each app. There is no runtime dependency from KomaPaint to a OneKoma process, installation, or database.

## Consequences

- Positive: independent release cadence, clear platform boundaries, KomaPaint stays focused, OneKoma can be genuinely production-oriented.
- Negative: integration must be designed as a file/schema contract, not in-process calls; more packaging/testing work; risk of duplicated concepts if shared libraries are not disciplined.
- Required: stable asset identity, published projection, portable package format, and clear ownership rules (see ADR-002/003/004).

## Alternatives rejected

- OneKoma as a KomaPaint panel/module: couples scopes and platforms; contradicts product decision.
- OneKoma as a mandatory background service: violates KomaPaint independence and offline simplicity.
- Cloud-mediated integration: violates local-first/no-account requirements.