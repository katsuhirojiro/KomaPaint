# X13 — Native Documents and Portable Project Packages

**Status: names and ownership are binding; technical mechanisms below are proposed, not implemented.** `.komaproj` is rejected, not an alias or supported legacy format. KomaPaint owns both formats, regardless of who manages storage. OneKoma may inspect metadata and organize packages but is not the authority on creative content. See [storage](09-storage-and-collaboration.md).

## 1. Native `.koma`

One native KomaPaint creative document, independently openable in KomaPaint: illustration, comic, animation or future supported types. Existing repository `.koma` is real; support for the new types, stable document IDs and changes below are future designs, not existing capabilities. A versioned document header/type and optional persistent `documentId` identify the native document. KomaPaint owns reading, writing, compatibility and migrations; OneKoma never rewrites artwork. Legacy documents without IDs need a tested migration/copy path, not a claim that old readers understand new data. Windows file association/registry and macOS bundle document type/Launch Services should open `.koma` in KomaPaint, honor user association choices and recover gracefully if missing. Android uses user-selected content URIs/intents, not desktop paths.

## 2. Portable `.pkoma`

A **file package**, transferable across devices, containing several `.koma` files, required linked resources/assets, references, project metadata, identity, relevant version records and relationships. KomaPaint can create/open/import it with OneKoma absent. Windows/macOS association opens KomaPaint's package inspection/import workflow, not OneKoma. A package is not a replacement for an ordinary folder on NAS. OneKoma may organize a `.pkoma` but does not own its format.

### Alternatives and candidate

| Container | Strengths | Risks |
|---|---|---|
| ZIP64 archive with stored/deflate entries | Cross-platform tooling; large sizes and entry counts; streaming write data descriptors | Central directory and seek/SAF variability; archive bomb and duplicate-name risks; validate exact library and ZIP subset |
| Plain project folder | Direct shared filesystem operation, partial access and incremental changes | Not one portable file; atomic copy and mixed-provider consistency are difficult |
| TAR/PAX | Streaming and large-file metadata | Random access harder, less familiar Windows UI; no built-in indexed random access |
| Custom chunked container | Resume/dedupe flexibility | Bespoke parser, tooling, security and maintenance costs |

**Recommendation for prototyping, not final selection:** `.pkoma` as ZIP64 subset using stored/deflate, SHA-256 manifest, streaming I/O and no archive-level encryption initially. User-requested encryption/other formats require separate review. A managed folder is a live project, not a second `.pkoma` container. Validate actual >4 GiB entries, >65k entries, Unicode, random access, stream-only providers, disk-full and Android under R2 before approving ZIP64/library. Source: [PKWARE APPNOTE](https://pkware.cachefly.net/webdocs/APPNOTE/APPNOTE-6.3.7.TXT).

### Proposed manifest and layout

`manifest.json` has format major/minor, minimum reader features, projectId, unique packageId, export generation/date, and a list of typed entries with portable path, length and SHA-256. `project.json` maps documentId and assetId/versionId to entries; relationships link stable IDs and versions (e.g. Hana reused by illustration, comic and animation). `documents/<documentId>.koma`; `payloads/sha256/<hash>` stores each identical immutable asset payload once; optional references/metadata and OneKoma-neutral records have their own explicit inclusion flags. Different assets can reference the same bytes without conflating identities. Every manifest entry and relationship is validated. Thumbnails/derived caches are optional; credentials, mount paths, ACL secrets, local caches and unselected personal information are excluded. Include the referenced pinned versions or report unavailable and ask whether to proceed incomplete; do not silently substitute newer versions. Manifest hashes detect corruption, not sender authenticity; signing/encryption are separate decisions.

## 3. Export and import

**Export:** select project and document set, resolve linked versions and show missing/restricted resources; capture a consistent logical snapshot under qualified locks, immutable versions or explicit quiescence check. If sources change while reading, abort/retry rather than claim a coherent snapshot. Deduplicate payloads by hash streaming in bounded buffers. Write to a unique temp sibling on a qualified filesystem, flush, verify manifest and archive, then atomic same-filesystem replace where supported; never overwrite a target without explicit choice. Cancellation and crash leave source untouched and temp recognizable for safe cleanup. Resume is optional only if the journal, source fingerprints and verified chunk state remain valid; otherwise discard temp and restart, never claim resumability. Estimate space for archive plus staging; report failure without destroying old output.

**Import:** inspect before activating. Reject unknown major, unsafe paths (absolute, `..`, drive/UNC), duplicate normalized names/case or Unicode collisions, symlinks/hardlinks/devices, malformed entries, unreasonable entry count/expanded size/compression ratios, unsupported compression and executable payloads. Validate lengths/hashes while streaming to quarantined staging; enforce disk/memory quotas and recheck paths against symlink races. Validate document and relationship closure; report missing/incompatible assets before user confirmation. Older versions migrate on a copy with backup and an import report; known minor unknown fields are preserved where safely possible, unsupported required features are read-only/refused; newer major never overwritten. A hash mismatch rejects/quarantines, never silently repairs.

Duplicate `projectId`: offer **open existing**, **import as independent copy** with fresh project ID and explicit ID remapping/relationship rewrite, or **review controlled merge** with conflict copies; never overwrite automatically. Identical hash deduplication is distinct from identity merge. Versions, references and approved pins must survive copy remapping. Commit staging to final using qualified same-volume atomic activation; otherwise keep a recoverable journal and inactive destination until verification, explicitly warn that atomicity cannot be guaranteed. Crash recovery inspects state and allows cleanup/retry; a disconnected destination cannot be reported as committed.

## 4. Shared storage and Android

Open a supported, accessible project **folder directly** from a mounted share in KomaPaint, without first exporting or extracting a package; asset resolution and KomaPaint operation do not require OneKoma. File access, permissions, reservation and offline limits are in [X10/X14](09-storage-and-collaboration.md). `.pkoma` itself opens the package workflow; direct read-only preview may be researched, not a promise of editing in place.

Android SAF uses `ACTION_OPEN_DOCUMENT`, `ACTION_CREATE_DOCUMENT` / user-granted tree URIs; persist grants where supported. Providers may be remote, non-seekable, not offer rename or expose atomic replace; opaque URI IDs are not OS paths. Stage locally with bounded streaming and available-space checks, or use an explicitly verified provider transaction; on unsupported providers no atomic destination replacement can be promised. For interrupted export preserve the prior destination where possible, present failure and the unverified partial, and never call it complete. If safe replace cannot be guaranteed, require a new destination or warn and provide recovery. Do not assume a URI grant or provider survives reconnect; reauthorize explicitly. Android participates only through KomaPaint.

## 5. Acceptance / open questions

Round-trip illustration+comic+animation sharing one asset with identity/relationships/hashes preserved; export without OneKoma; duplicate identity and hash distinctions; >4 GiB and >65k entries; low-memory streaming on R2; offline/unplug/full-disk/cancel/fault injection; corrupted manifests/bombs/path attacks; old/new schema; association on Windows/macOS; Android SAF seekable/nonseekable/non-atomic providers; direct NAS folder open. Final container/library, required extension block, package inclusion defaults, size/resource limits, chunk resume, portable project merge, signature and qualified provider semantics need approval after tests. No claim these features currently exist.
