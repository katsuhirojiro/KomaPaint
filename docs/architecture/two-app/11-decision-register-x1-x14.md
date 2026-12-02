# Design Register X1–X14

**Status:** design proposals, not implementation approvals. Binding product decisions are in ADR-001/008/009 and `.koma`/`.pkoma` naming and storage requirements. See roadmap for staged gates. X1–X9 remain as specified in the [gap baseline](../../roadmap/product-gap-analysis-and-development-design.md); this table rescope does not grant blanket implementation approval.

| Decision | Revised ownership and boundaries | Next decision / dependency |
|---|---|---|
| X1 identity / registry | Shared IDs, scoped logical paths, hashes; OneKoma local SQLite index, shared committed metadata; not global DB | X10/X13 identity collisions and version retention |
| X2 internal relationship/dependency store | Internal typed links across projects/assets/documents/versions/tasks; no N3 artist-facing graph | X10 consistency, X11 links and X13 packaging |
| X3 document-type and scene model contract | KomaPaint owns illustration/comic/animation types and scene/cel models; OneKoma may link shots | Independent of OneKoma; X12 and X13 |
| X4 export pipeline | KomaPaint owns creative export, OneKoma coordinates delivery | X13 streaming package and N5 |
| X5 editable text/fonts | KomaPaint creative text; OneKoma Docs is separate editor | Licensing/fonts and Docs round-trip |
| X6 version/snapshot/storage budget | Native file recovery in KomaPaint; shared metadata generations and snapshots in OneKoma | X10/X14 safe saves and conflicts |
| X7 deterministic analysis | Inspectable processing in owning app; no AI creative content | X12 reviews, X10 permissions |
| X8 task lenses/workspaces | Artist-simple KomaPaint task lenses; optional OneKoma Docs department views | X11/X12, no forced departments |
| X9 performance/diagnostics | Both apps; budgets, scoped scans and streaming on R1/R2/R3 | X10/X13 qualification and measurements |
| X10 storage provider | Actual files on local/USB/SMB/NFS; independent clients scan, coordinator publishes metadata | [Storage design](09-storage-and-collaboration.md); failover and provider gates |
| X11 OneKoma Docs | Offline nested pages, typed entity links, sheets, templates; versioned shared authority | [Docs](10-onekoma-docs-and-workflows.md); editor/format prototype |
| X12 production workflow | Optional departments, tasks, reviews, handoffs; solo-first | [Docs/workflows](10-onekoma-docs-and-workflows.md); stage beyond S1 |
| X13 native and portable formats | KomaPaint owns `.koma` and `.pkoma`; packages dedupe and retain identity | [Format spec](05-mobile-desktop-transfer.md); container/SAF validation |
| X14 collaboration/versioning | Advisory reservations, verified guarded save or conflict copy; no simultaneous `.koma` editing | [Storage design](09-storage-and-collaboration.md); fencing/qualification |

X numbers are labels, not execution order. Where the historic gap baseline uses a different description, preserve its underlying proposal and use this table only for two-app/storage boundary updates; resolve nomenclature in design review.
