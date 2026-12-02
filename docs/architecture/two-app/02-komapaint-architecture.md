# KomaPaint Architecture (Two-Application Model)

**Status:** Architecture direction
**Baseline:** Source at `0e983a2` (verified). No OneKoma code or shared-project target exists in this checkout.

---

## 1. Role

KomaPaint is the creative application. It owns authoritative artwork and the artist-facing experience. It must remain fully functional with OneKoma absent.

## 2. Current architecture (VERIFIED-EXISTING)

```
apps/desktop/main.cpp
  └─ KomaPaintApp (src/app)
      ├─ QML UI (ui/, resources/qml.qrc)
      ├─ WorkspaceState / DocumentRecovery / SessionStore
      ├─ CanvasViewport ── CanvasDocument ── SparseTileStore (CPU authoritative)
      │                         ├─ LayerModel / LayerTreeModel
      │                         ├─ UndoStack (history)
      │                         └─ DocumentFile (.koma v1..v9)
      ├─ BrushEngine / MaterialEngine / RegionEngine
      ├─ BrushStudioModel / SubToolLibrary / BrushLibraryStore
      └─ PlatformFileAccess / MemoryAvailability / ShortcutManager / DockModel
```

Modules are static libraries aggregated as `komapaint::core` etc. (`src/CMakeLists.txt`). The desktop executable links `komapaint::app`. Android uses the same source with `QT_QML_ROOT_PATH` and SAF adapters.

## 3. Target KomaPaint module boundaries (PROPOSED)

KomaPaint keeps its existing modules and adds only what is needed for creative workflows and asset consumption:

| Module | Responsibility | Status |
|---|---|---|
| `canvas`, `drawing`, `brush`, `material`, `region`, `layers`, `history`, `files` | Existing creative core | VERIFIED-EXISTING |
| `documents` | Document-type registry (illustration/comic/animation), recovery adapters, `.koma` type IDs | PROPOSED |
| `assets` (extend existing empty `src/assets`) | Local asset library, asset records, thumbnails, tags, search, import/export of asset packs | PROPOSED |
| `assetbridge` | Read-only consumer of OneKoma-published asset projections and project references; resolves IDs to local files; never requires OneKoma process | PROPOSED |
| `export` | Tile-streaming image export and delivery recipes | PROPOSED |
| `text` | Editable text objects and font registry | PROPOSED |
| `comic` | Pages, panels, balloons, print/webtoon delivery | PROPOSED (Phase E) |
| `animation` (extend) | Scene/cels/exposures/X-sheet/onion skin/playback | PROPOSED (Phase D) |

**Not in KomaPaint:** project database, shot tracking, 3D import/optimization, production scheduling, revision database. Those belong to OneKoma.

## 4. Asset Manager in KomaPaint (PROPOSED)

The Asset Manager is a KomaPaint-native panel backed by the `assets` module. It has two sources, presented as one library:

1. **Local library** — always available. Brushes, substrates, palettes, textures, reference images, templates, and (later) 3D assets the user imports directly.
2. **Project library** — available when a OneKoma project is associated. A read-only projection of approved assets published by OneKoma, plus project references (N1 moved here).

Artist-facing requirements:

- Categories, tags, search, sort, thumbnail size, favourites, recent.
- Drag-to-canvas / drag-to-tool-slot / right-click "Use in document".
- Clear badges: `Local`, `Project`, `Missing`, `Update available`, `Optimised`.
- No database terminology, no dependency graph, no SQL, no "sync" jargon. A single status line explains availability.
- Works offline. OneKoma need not be running: KomaPaint reads a published projection and resolves available payloads from configured storage; inaccessible shared payloads are reported offline.

## 5. How KomaPaint consumes OneKoma output (PROPOSED)

KomaPaint opens native `.koma`, `.pkoma` through its import workflow, and supported mounted project folders directly without manual extraction and without OneKoma. It reads approved asset projections and resolves eligible shared files using logical root mappings with permissions; it never opens OneKoma's private SQLite or requires its service. Unavailable, corrupt, unauthorized and pinned-missing assets are surfaced without silent replacement. Local libraries remain usable offline. See [format](05-mobile-desktop-transfer.md) and [storage/consistency](09-storage-and-collaboration.md).

## 6. Independence requirements (binding)

- KomaPaint links shared libraries at build time; it does not discover a OneKoma installation at runtime.
- Removing OneKoma must not remove KomaPaint's ability to open `.koma` files or use locally imported assets.
- Project documents must remain valid `.koma` files even if the project folder is copied without OneKoma data.
- KomaPaint must never write to OneKoma's private database or working directory.

## 7. Platform notes

- **Windows/macOS:** full Asset Manager, local library, project library, optional "Open in OneKoma" handoff via a documented command-line/URI contract (PROPOSED).
- **Android:** same asset model, SAF-based project folder access, portable package import/export. No OneKoma dependency. 3D asset use on Android is limited to what the KomaPaint renderer supports; heavy 3D preparation is desktop-only.

## 8. Testing implications

- Unit tests for asset record parsing, ID resolution, missing/corrupt projection handling, and path traversal rejection.
- Integration test: publish a fixture projection, open KomaPaint with OneKoma absent, verify assets appear and are usable.
- Integration test: remove OneKoma-managed payloads; KomaPaint must report missing assets and keep documents usable.
- Cross-platform golden tests for any asset-derived rendering.