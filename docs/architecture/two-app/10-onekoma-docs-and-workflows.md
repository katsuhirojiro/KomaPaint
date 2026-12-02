# X11/X12 — OneKoma Docs and Production Workflows

**Status: proposed.** OneKoma is desktop only; no Docs or production system exists today. Basic offline Docs is part of the proposed S1 scope, not a commitment to a Notion clone.

## 1. User experience and model

A solo project opens with a simple Home page and no mandatory departments, schedules or team accounts. Optional workspaces group nested pages and views; access control comes from storage/service ACLs, not the workspace name. Pages support rich text, headings, lists, checkboxes, tables, image/reference collections, links, reusable templates, project wiki, meeting/production/technical notes. Templates are versioned starting points copied on creation, freely editable thereafter; no imposed methodology.

Typed references identify project/document/asset/version/shot/task by `(projectId, entityType, entityId, optional versionId)` with optional presentation label/thumbnail. Clicking a `.koma` link resolves storageId + relative path, verifies identity/version where possible and asks OS to open the real `.koma` in KomaPaint; a preview is not the document. Missing, offline, permission denied, stale and ambiguous links are visible, with explicit relink. No arbitrary embedded executable, external link auto-fetch, or script execution. A Hana character page can show profile, approved designs, real `.koma` links, related animation shots, revision records, notes, checklists and approval history.

## 2. Storage and editing alternatives

| Option | Benefits | Limitations / decision |
|---|---|---|
| Versioned structured blocks in portable JSON plus typed links; SQLite is an index | Inspectable, offline, preserves unknown blocks, references and identity | Need own editor and migrations; **preferred prototype**, not finalized |
| Markdown plus front matter | Human readable, interoperable | Round trips tables, embedded entities and rich styling poorly; import/export, not sole source |
| HTML/Qt QTextDocument | Existing Qt rich-text engine supports HTML subset/Markdown | Serialization is lossy for richer/custom blocks, sanitize HTML; evaluate rendering/editor only |
| Central database-only model | Efficient views/relations | Not portable, requires shared service and backup discipline; reject for baseline authority |

Shared project stores immutable Docs page revisions/structured rows in project metadata generations; local SQLite indexes are rebuildable. Local offline edits are durable drafts with base revision and pending state, never evicted as cache. First version uses whole-page or row optimistic compare at coordinator, with explicit side-by-side conflict copies and no silent merge. Advanced simultaneous block editing/CRDT is a future research topic, not promised. Versions, assets, images and history have explicit retention, export and backup; imported data is sanitized and untrusted. Search is paged and incrementally indexed, and offline pages are explicitly pinned/verified before disconnection. No cloud, external account or network service required for solo use.

## 3. Sheets versus tables

Inline rich-text tables are for layout, small notes and checklists. Structured sheets are **typed entity rows** (text, number, date, checkbox, enum, typed entity link) with paged local SQLite views over canonical records. Use assets, characters, episodes, shots, revisions, inventory, schedules and tasks; filtering/sorting and CSV import/export, not a full spreadsheet with arbitrary formulas/macros. Views never become a second authoritative copy. A row edit creates a versioned operation through the shared publisher; conflicting changes are presented, not last-writer-wins. A disconnected workstation can browse verified local rows, draft changes and see pending status.

## 4. Department and handoff workflow

Optional templates: Story/Direction (scripts, story outlines, profiles, storyboards, episodes); Concept/Character (sheets, costume, expressions, colours, approvals); Background (locations, perspectives, lighting, checklists); Animation (shots, timing/exposure notes, reviews, cleanup); Compositing/Finishing (instructions, effects, colour checks, delivery). Also project, character, environment, episode, shot, review and delivery checklists; users create and modify templates.

Proposed entity model: project → optional episode/sequence → shot; asset/character/location; task (owner, department, due date, status, linked entity); review (immutable version ID/hash, reviewer, decision, note, time); handoff (from/to, status, linked approved version and checklist). A review never mutates its approved snapshot; new work creates a new version and requires fresh approval. Basic notes/references ship in S1; advanced roles, shot tracking, handoff boards, review and scheduling are staged after S1. Tasks, views and revision links are not mandatory for solo users. This is an aid, not a guarantee of team throughput or a live co-editing system.

## 5. Validation

Offline create/edit/restore; templates without departments; nested pages and rich text round-trip including unknown blocks; linked Hana page opens real document after a move/relink; unavailable and permission-denied links; structured row edits and collision resolution; export/import of linked docs under least privilege; concurrent edits and recovery; untrusted HTML/links; bounded indexing and 10k-row paging on R1. Measure real workloads before performance claims.
