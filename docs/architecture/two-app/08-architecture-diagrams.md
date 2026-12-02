# Architecture Diagrams — Proposed

## Storage and discovery

```text
Animator KomaPaint ----save----> NAS / Studio/Projects/Series_A/.../Hana_Walk.koma
Explorer/Finder ----------------> real shared files <---------------- Explorer/Finder
                                     |                ^
        workstation A                |                |     workstation B
     OneKoma local SQLite <--- watch hints + scoped reconciliation ---> OneKoma local SQLite
                                     |                     |
                designated publisher |<--- unique proposals from peers
                                     v
             shared immutable metadata generations + pointer + version snapshots
                                     |
                      approved read-only asset projection
                                     v
            KomaPaint Asset Manager (no OneKoma or service required)
```

Actual files remain on the NAS; a scan requires configured scope, connectivity and permissions. Watch events may be missed; reconciliation repairs the index. Each SQLite DB is local, not a shared NAS WAL. KomaPaint can open a supported project folder directly. ACLs apply throughout.

## Publication and save safety

```text
peer draft(base generation) -> proposal inbox -> single designated publisher
                                             -> validate + conflict detection
                                             -> immutable objects + manifest
                                             -> qualified atomic pointer replace
                                             -> peers refresh; old generation retained

shared .koma edit -> advisory reservation -> qualified lock + base hash check
                  -> safe temp replace OR conflict copy if guarantees unavailable
```

Unqualified network semantics fail closed. No automatic split-brain takeover; coordinator-down changes remain pending. A NAS does not guarantee simultaneous native-document editing.

## Transfer and Docs

```text
KomaPaint Android <--- .pkoma, validated + staged ---> KomaPaint desktop
        |                                             |
        +-- .koma documents, asset versions, relationships, hashes --+
                KomaPaint owns both formats, OneKoma optional

OneKoma Docs: Hana page -> documentId -> real Hana_Walk.koma -> KomaPaint
                        -> asset/version -> approved snapshot
                        -> shot/task -> review/handoff (later stages)
```

ZIP64 is a candidate; SAF/provider writes do not always support atomic replacement. Import failure never silently overwrites an existing project.

## Delivery dependencies

```text
A illustration -> B release/legal + shared identity/storage/package designs -> C material
                                                       |                     |
                                                       +-> S1 OneKoma basic storage + Docs
D KomaPaint animation and E comic remain independent of OneKoma
S2 OneKoma 3D (licence gated); F advanced production/collaboration (staged)
```

Refer to the [roadmap](../../roadmap/two-application-implementation-roadmap.md) for ordering and qualified parallelism.
