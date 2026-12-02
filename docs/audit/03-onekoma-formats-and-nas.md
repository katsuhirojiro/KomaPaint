# Companion architecture, formats and storage — proposals for approval

These are design proposals, not implemented capabilities. Existing [two-app architecture](../architecture/two-app/README.md), [collaboration design](../architecture/two-app/09-storage-and-collaboration.md) and [Docs workflows](../architecture/two-app/10-onekoma-docs-and-workflows.md) are preserved and remain useful; this document adds explicit failure and acceptance tests. KomaPaint owns `.koma` and `.pkoma`, remains independently operable on Windows, macOS and Android, and never opens OneKoma SQLite. OneKoma is a separate optional Windows/macOS workspace, not an Android application. No cloud, accounts, paid subscription or artistic AI is required.

## Workspace and Docs

OneKoma opens a chosen ordinary folder, local volume or SMB/NFS NAS share. Default navigation is Projects, Documents, Sheets, Assets and Activity, with optional user-defined departments/roles; projects, folders and stable internal relationships stay out of the artist's way. Provide a global search, recent work, pinned items, templates, backlinks and visible offline/sync state. Paths and references are facts with stable IDs, not artist-facing node graphs. Collaboration is not simultaneous pixel editing; native documents can be opened directly in KomaPaint or Finder/Explorer. A work reservation signals intent but cannot block outside tools.

Docs: structured blocks (paragraph, heading, list/checklist, image, embedded link/reference, table and quote), versioned durable document/block IDs, ordering, text, style subset, attachment references, authorship and revision metadata. Explicitly distinguish an initial Qt `QTextDocument` prototype (limited HTML/Markdown subset) from a full block editor; no claim a rich editor already exists. Assets remain externally stored files; embedding references means object ID + version or a relative path and status, not an invisible replacement. Avoid arbitrary document size caps; large content requires paging, resource budgets, validation and friendly refusal with source preserved.

Typed sheets are actual schema + records, not a spreadsheet skin: text, rich text, number, date/time with timezone, boolean, enum/multi-enum, person-label, status, relation, asset/file, computed/rollup and optional formula. Define null, validation and conversion, field IDs and display names, unique record IDs, views (table, filtered list/board/calendar only when semantics support it), sort/filter/group, saved view, import/export and permissions scope. Computations must be deterministic and sandboxed, with cycles surfaced; no arbitrary executable code in files. Type changes use preview + migration/rollback; preserve unconvertible original data with visible errors. Formulas/rollups may initially be restricted rather than silently miscompute.

Example workflows: (1) solo illustrator creates offline project, brief and sheet, paints a native `.koma`, OneKoma discovers it, shows a stale thumbnail until generation finishes, pins an asset revision and later exports `.pkoma` independently in KomaPaint. (2) comic editor records pages and review states, links a page ID/version rather than replacing it, attaches comments and exports a view; an artist working outside OneKoma still writes ordinary files. (3) animation team references a shot sheet, scene and audio version, reserves a scene, works offline, then sees divergence and selects keep-both/rebase after reconnect; no silent last-writer wins. Permissions and audit records cannot prevent writes by external applications.

### Local-first semantics

The payload files and immutable versioned shared metadata generations live in NAS folders; SQLite is a **local rebuildable projection/cache only**, never a shared authoritative WAL DB. Each client stores local durable intents with IDs, base generation, preconditions and immutable content references. Local edits immediately appear with pending state; reconnect scans and rebases on observed generation. Different Doc blocks/records may be automatically merged only when operations commute and preconditions are satisfied; conflicts preserve both alternatives, show the base and require user choice. Concurrent edits of the same binary `.koma` never auto-merge. Local cache loss must not lose unacknowledged proposals: journal/export them separately and back up before rebuilding.

## File contracts

| Topic | `.koma` | `.pkoma` |
|---|---|---|
| Owner | KomaPaint native creative document, current v9 supports illustration only | Proposed KomaPaint portable bundle for several documents and dependencies; not implemented |
| Unit | illustration now; comic/animation only after versioned schemas | project manifest plus immutable payloads and relationships |
| Identity | new stable document/page/cel IDs need migration | project ID, bundle ID, document IDs, object IDs and pinned revision digests |
| Editing | native document, independently of OneKoma | import/extract into user-selected location; preserve source archive |
| Intent | optimized working representation, unknown extension handling | transfer, archive, interchange and explicit dependency resolution |

Candidate ZIP64 is not selected: evaluate random access, streaming, ZIP bombs, entry sizes, >4 GiB, duplicate names, case-fold collisions, separators, symlinks, traversal and malformed compression before approval. Manifest proposal: `schema_version`, `project_id`, `package_id`, creation/version metadata, documents `[id, kind, relative_entry, sha256, bytes, revision]`, assets `[id, entry or external_uri, sha256, bytes, pinned_revision, license_metadata]`, relations `[from_id, role, to_id, optional_version]`, optional display metadata and extension namespace. Document identity and content digest serve different purposes: an edit retains object ID but creates a new revision; digest verifies bytes, not authorship/trust. Relative entries must be canonical, unique and confined inside extraction root; absolute paths and traversal are rejected. All untrusted content is bounded by independently chosen security policies and available resources, not arbitrary creative limits.

Export writes temporary output where supported, flushes, verifies manifest and every payload, and only then publishes; source projects and prior package are not deleted. Import first validates and shows conflicts, missing assets and collision choices, extracts into a staging location, checks bytes and references, then commits only where provider semantics permit; otherwise use copy-and-verify plus explicit partial recovery. Never silently overwrite an existing project. Old `.koma` v1/v9 fixtures migrate via explicit copy preserving original, emit conversion report and test lossless downgrade only where supported. Unknown newer content is either preserved with a proved safe round trip or rejected with actionable notice; unsupported kinds cannot be silently reinterpreted as illustration.

### Transfer verification matrix

| Direction | Test | Required proof |
|---|---|---|
| Windows → macOS, reverse | Unicode/case collisions, linked resources and relative paths | ID/hash/reference equality; clear conflicts and source unchanged |
| desktop → Android SAF and back | granted URI permission, provider restart, no rename support, interrupted extraction | complete verified copy or retained original + recoverable staging, no assumption of atomic rename |
| Android local → desktop | large media and offline external references | all embedded hashes verified, missing external assets flagged |
| older `.koma` → current | v1/v9 test fixtures with unknown blocks and off-canvas data | original remains intact; supported data equal, unsafe downgrade rejected |
| package → multiple same-ID destinations | same ID same hash, same ID divergent hash, broken relationships | explicit dedupe, keep-both or conflict resolution with complete relationship mapping |
| adversarial archive | traversal, symlinks, duplicate entries, decompression bomb, huge declared sizes | reject safely, no writes outside staging and no destructive replacement |

## NAS consistency protocol and failure matrix

Discovery is watcher-as-hint plus scheduled bounded reconciliation, full startup/reconnect scan and periodic verification; use generation fingerprints to avoid expensive rehash where safe. Start monitoring before initial scan, reconcile missed/drop notifications. Scanner ignores known temp/staging files, waits for stable reads and verifies hashes before marking a candidate ready; it never deletes content because of one transient missing listing. Cross-machine SQLite WAL is not safe ([SQLite WAL](https://www.sqlite.org/wal.html)). Ordinary Finder/Explorer access remains available.

Publish operations must establish a single writer for shared metadata **with enforceable fencing**: choose a supported external coordinator/transactional service with monotonically increasing fencing token that the storage write gate actually validates, or a provider-specific atomic conditional-write primitive with tested semantics. An advisory lock file/lease or clock expiration is not fencing: a paused writer can resume. Without a proven gate, use per-client append-only proposal files under unique names, never overwrite a canonical pointer, and refuse automatic multi-writer promotion; a designated human/manual single-writer reconciliation publishes immutable generation, verifies it, and retains conflicts. This containment is degraded availability, not distributed consensus. No forced stale-lease takeover. Ordinary external changes bypass advisory reservations and are detected by reconciliation with conflict copies.

| Failure | Detection | Safe response / evidence |
|---|---|---|
| dropped/coalesced watcher event or queue overflow | event gap/overflow or periodic discrepancy | bounded rescan and content verification; watcher not authority; benchmark large tree |
| file created before writer finishes | unstable size/mtime, sharing error, failed hash/read | hold pending, retry and rescan; never index partial as final |
| network partition/reconnect | IO failures and different base generation | retain durable local intents; reconcile and surface concurrent edits, no silent overwrite |
| client pause beyond reservation expiry | elapsed lease not proof writer stopped | no automatic takeover absent enforced fencing; contain proposals |
| coordinator failover/split brain | multiple leaders or stale token rejected at actual write gate | fail closed; preserve proposals, require repair. If gate cannot reject stale publisher, do not claim fencing |
| write interrupted between immutable payload and head | orphan generation or missing/invalid head | validate hashes, retain prior verified generation, recover or leave orphan for explicit review |
| inconsistent directory listings/rename/cache | generation incomplete, repeated scans disagree | retry; do not interpret absence as delete until supported durable evidence and retention period |
| external rename/move | same identity/digest seen at new path | update path only on unambiguous identity; ask when duplicates exist |
| external overwrite | hash changed versus pinned version | retain prior stored revision when available, show divergence; cannot undo an outside overwrite without backup |
| permissions/credential change | read/write failures | read-only state, actionable errors, retain pending intents locally; do not leak access tokens |
| duplicate IDs/corrupt metadata | ID collision or checksum/schema failure | quarantine candidate, never replace good generation; explicit repair |
| NAS full / quota / unplug | short write, fsync/copy/verification failure | leave prior generation untouched where provider guarantees allow; retain staging and local intent; report uncertainty |
| ransomware/accidental deletion | changed/absent files | catalog is not backup; require versioned offline/immutable backups and tested restore |

Security: trust boundaries are local user, NAS ACL, optional coordinator and untrusted imported data. Validate schemas/size arithmetic, escape rendered text, restrict external links, sandbox codecs/formulas, encrypt transport where available, redact local paths in logs, and do not claim privacy/security of external storage. ACL/retention, backup, schema governance and service operating costs require administrator decisions. Qt LGPL/GPL module obligations and archive/media/font dependencies require per-distribution legal review; consult [Qt licensing](https://doc.qt.io/qt-6/licensing.html).

## Separate OneKoma roadmap (no blocking KomaPaint)

1. **O01 specification and tests:** approve shared IDs/version/reference interfaces with K15/K16; prototype scans against test NAS. Exit: schema, failure model, reproducible fixtures and cost/security review. No shared production storage.
2. **O02 local workspace and Docs:** block model, local editing, attachments, offline journal and export; test crash/restore and external-file discovery. Exit: local-only workstation pilot with no creative document dependency.
3. **O03 typed Sheets and relations:** typed schema, validation, views and migrations; deterministic formula subset. Exit: import, conflict, invalid-field and large-table tests.
4. **O04 NAS discovery/cache:** watcher hints, bounded reconciliation, local projection rebuild, accessible normal paths, identity collisions. Exit: dropped event and interrupted-write simulations; identify supported NAS semantics.
5. **O05 durable collaboration:** implement only an approved coordination option or containment, intents, conflict UI, access checks and restore; prove stale publisher behavior, partition and external overwrite handling. Exit: adversarial two-client test suite and human recovery drills.
6. **O06 integration/review:** KomaPaint-owned packages, references, artist reviews and non-mandatory tracking; validate version-pinning and offline handoff. Exit: both applications work alone and together without SQLite coupling.
7. **O07 production qualification:** Windows/macOS physical workflow, accessibility, backup, security/licensing, admin runbooks and pilot; exit with documented support matrix and audited evidence. No Android OneKoma.

Dependencies: O01 requires approved cross-app interfaces, not KomaPaint release; O02/O03 can proceed locally after O01; O04 after storage specification; O05 after O04 and a justified enforcement/containment decision; O06 after K15/K16 contracts, not vice versa; O07 after selected pilot scope. Lead must approve each phase separately. No phase has started.
