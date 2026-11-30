# Region and Boundary Intelligence: audit, architecture and delivery contract

Status: **Part 0 complete — architecture for review. No production implementation
has started.**

Audited tree: `56d2c31` (`arena/64f169fc-komapaint`).

This document is the gate for the programme. Parts 1–11 begin only after the
architecture is reviewed and approved. It deliberately contains no partial
implementation, no speculative benchmark numbers and no claim that an
unimplemented feature already works.

The programme adds two related but distinct local systems:

* **Region Intelligence (RI)** — finds and reuses the same answer to “which
  pixels belong to this paint region?” for Magic Wand, Smart Fill, Enclose and
  Fill, and Fill Leftovers.
* **Boundary Intelligence (BI)** — measures, follows and preserves the local
  edge between ink, paint and transparency. Smart Eraser and the anti-halo stage
  are built on BI, not on a reversed region flood fill.

Everything is computed locally on the device. There is no model, cloud service,
network request, temporary flattened reference image or permanent composite.

---

## 0. Executive decisions for review

These are the consequential choices. The rest of the document justifies them.

1. **Replace the internals of `RegionEngine`; do not extend the current dense
   window algorithm.** Keep the useful public concepts, but the dense window,
   the 1024 px silent cap, dense `RegionResult` and the magic-wand wrapper cannot
   satisfy parity, sparse processing or off-canvas requirements.
2. **One canonical region solution.** Magic Wand and Smart Fill call the same
   solver with the same request. The wand converts the solution to a selection;
   fill converts the same solution to paint. Neither tool gets a second region
   algorithm.
3. **Sparse from the first line of the new core.** Work, result, cache,
   uncertainty and boundary data are tile maps. A dense rectangle is never a
   fallback.
4. **Reference metadata becomes real.** A reference flag, reference folders,
   multi-layer selection and label-colour scopes are first-class layer data and
   are persisted. Reference layers are read-only to every edit path. Colour
   labels remain a separate organisational tag.
5. **Reference folders need a layer-group prerequisite.** KomaPaint currently
   has no folders at all. Part 1 therefore adds a persistent group registry
   while keeping the paint layer order flat. This is the largest prerequisite in
   the programme and needs explicit approval.
6. **BI is independent of RI.** The eraser must not be expressed as an inverted
   fill. RI may consume BI boundary evidence; BI never needs a solved region.
7. **Off-canvas is first-class.** Region and boundary work runs over the union
   of the document and stored artwork extents, with signed coordinates and
   negative tile indices. Removing the current document-bounds early-outs is a
   required part of the work, not a later enhancement.
8. **No quality fallback.** If analysis cannot be completed, the operation makes
   no change and explains why. It never reduces tile coverage, region extent or
   edge quality silently.
9. **No invented performance claims.** Part 11 adds measurements. Until those
   numbers exist, this document states complexity and memory accounting, not
   throughput.
10. **One logical undo per action.** A fill, enclose-fill, eraser stroke or
    selection change is one history entry, including a fill that creates a new
    layer. Cancellation rolls the action back completely.

Open questions requiring approval are collected in section 12.

---

## 1. Existing architecture and reusable systems

### 1.1 What already works

The repository already has a solid storage and editing foundation:

* `SparseTileStore` stores premultiplied ARGB in sparse tiles, supports absent
  tiles as transparent, signed storage rectangles, batching, per-tile
  before-change capture, dirty tracking and a document memory budget.
* `MaterialTileStore` stores sparse pigment/material cells, exposes per-tile
  rendering callbacks, has dirty tracking, composition epochs and history
  snapshots.
* `CpuTileCompositor` composites layers with source-over and Multiply, Screen
  and Overlay, including per-tile material overrides. It does not need a
  document-sized canvas.
* `Layer` already owns both stores, visibility, lock, opacity, blend mode,
  colour label and dirty-tile notifications. `LayerModel` supports active and
  multi-row selection and can expand storage.
* `DocumentFile` v8 persists layer colour labels, blend mode, signed storage
  origins and signed tile/material coordinates. It validates before allocating.
* `SelectionMask` is sparse and signed, with half-open bounds, shape/polygon
  operations, expansion/contraction, feathering and snapshots.
* `UndoStack` captures only touched tiles, supports multi-layer strokes and
  layer insertion, compacts history and trims old commands under memory
  pressure.
* `DirtyTileTracker` records pending tile rectangles and versions independently
  of rendering.
* `CanvasViewport` already composes only dirty view rectangles, uses a view
  transform that works with fractional zoom and rotation, and can display
  overlays outside the document rectangle after the transform work.
* Tool parameters are already persisted in `ToolSettings` and exposed to QML,
  including tolerance, gap closing, boundary sensitivity, area scaling,
  anti-aliasing, preview, reference mode and selection operation.
* The Windows CI already builds all Qt targets, runs every test executable,
  deploys a ZIP with `windeployqt`, launches it from a clean PATH and runs a
  packaged functional verification.

These are genuine assets. The new systems should sit on them rather than
duplicating storage, undo or compositing.

### 1.2 The current region implementation

`src/region/RegionEngine.*` is a useful prototype and a good source of behaviour
tests. It is not the foundation for the requested programme.

Reusable ideas:

* a tile cache with ARGB, gradient, edge strength and stroke score,
* a `ReferenceSet` that describes participating layers and a signature,
* `RegionStatus` (`Enclosed`, `PartiallyEnclosed`, `AmbiguousLeak`, `Empty`),
* confidence and an uncertainty mask,
* gap endpoint inference in Smart Fill,
* magnetic-lasso snapping as a separate path.

Problems that force replacement:

| Area | Current behaviour | Consequence |
|---|---|---|
| Work buffers | Dense `winW × winH` vectors for visited, barrier, boundary, uncertainty, gradients and queue | Memory grows with region bounding box; full-canvas operations allocate tens of megabytes |
| Large documents | On documents over 2048², the window is capped to 2048² around the seed (`RegionEngine.cpp` ~640 and ~821) | Silent truncation of real regions; violates “no arbitrary region ceiling” |
| Result | `RegionResult` is a dense bounding-box coverage/confidence/uncertainty buffer (`RegionEngine.h` ~54) | A sparse region with a large bbox still allocates its bbox; not the required sparse result |
| Magic Wand | `computeMagicWand` copies parameters into `FillParams` and calls `computeConventionalFill` (`RegionEngine.cpp` ~1135) | Wand and Smart Fill are different algorithms; required parity is impossible |
| Boundary sensitivity | Wand accepts it but the conventional path does not use it | UI promises a control that the wand ignores |
| Gap closing | Conventional fill uses a global dilate/erode of ink; Smart Fill uses endpoint bridging | Two different gap semantics; global morphology distorts unrelated areas |
| Area scaling | A per-step min/max with an engine limit of 16 (`scaleCoverageMask`) | No exact radius, no real Round/Rectangle/To-darkest modes, and coverage/barrier meaning is mixed |
| Off-canvas | `pixelAt`/`edgeAt` reject negative coordinates; `RegionCache` uses truncating integer division; tile construction clamps to `[0, docWidth/Height]` | Negative tiles are unreachable and would index incorrectly if enabled |
| Cache revision | Per-tile hash mixes the whole store's `dirtyVersion()` | Editing one pixel invalidates every analysis tile for that layer |
| Cancellation | No cancellation token or progress state | A large fill freezes the document thread until it finishes |
| Residency | `RegionCache` has no byte bound or LRU eviction | Cache growth is unbounded by document size/usage |
| Anti-halo | One-pixel soft fringe with a heuristic alpha; “color bleeding” is a mask expansion | Halo prevention is not based on measured edge coverage or layer order |
| Enclosure, leftovers, smart eraser | Absent | Their controls must not be presented as working today |

`tests/unit/TestRegionEngine.cpp` covers sparse selection operations,
conventional-versus-smart gap behaviour, coloured multi-layer boundaries, cache
invalidation on one edited tile, protected-region sampling, magnetic snapping and
the 256 px store tile size. It does not cover wand/fill parity, off-canvas
analysis, negative tiles, enclosure, leftovers, smart erasing, cancellation,
selection history or measured performance. Those gaps define the new test plan
in section 10.

The current “Boundary-Aware Cleanup” eraser is also not the requested Smart
Eraser. On the first click it solves an entire protected region (through Smart
Fill), then the brush erases outside that solved region. It requires one click
per protected area and has no local boundary following, no uncertain-pixel
preservation during a stroke, and no stated guarantee for reference pixels. It
is useful evidence that the document/pixel-mask plumbing works, but it is not
the new eraser.

### 1.3 Reference and layer metadata today

* `ReferenceMode` has four values: current layer, all visible, selected layers
  and an “exclude selected” variant.
* `CanvasToolExecutor::buildReferenceSet` marks `selected` only for the active
  layer, not the multi-row selection.
* The QML reference chooser writes `"selected_and_below"` even though
  `ToolSettings::setReferenceMode` accepts `"current"`, `"visible"`,
  `"selected"` and `"exclude"`. The setter rejects the QML value, so the “Sel”
  choice does not select the selected-layer mode.
* The reference chooser also reads `"selected_and_below"`, a value the setter
  never stores.
* At the Part 0 audit, `Layer` had no reference flag and a repository-wide
  search for reference-layer concepts found only the region modes and
  incidental text. **Part 1 has since implemented `Layer::isReference` and
  `LayerModel::isLayerEffectivelyReference`** (inheritance from folders
  included); this section records the audit, not the current capability.
* At the Part 0 audit, `LayerModel` was a flat list with no folder node and the
  Layers panel’s folder button was deliberately disabled. **Part 1 has since
  added the `LayerGroup` registry and a folder-aware `LayerTreeModel` display
  proxy**, while keeping `LayerModel`’s flat rows as the paint/history order.
* Colour labels are real: eight labels, a swatch menu, multi-selection outline
  and persistence in `DocumentFile` v3+.
* At the audit, `.koma` v8 preserved colour labels and signed extents but could
  not preserve reference status or folders. **Part 1 adds v9**, with the
  compatibility and extension-preservation contract described in §3.5.

### 1.4 Selection, history and cancellation

* `SelectionMask` has already been migrated to signed sparse tiles and is a good
  output target for the wand. Existing rectangle/lasso/transform code uses it.
* Selection history now exists: `CanvasDocument::pushSelectionSnapshot`,
  `undoSelection` and `redoSelection` keep compact `SelectionMask::Snapshot`
  entries separate from `UndoStack`. Magic Wand can therefore push one
  selection snapshot per wand gesture without inventing a second history.
  Pixel tools still own `UndoStack` transactions; selection history never
  rewrites layer pixels, and a pixel undo never rewrites the selection.
* `UndoStack::beginStroke(const std::vector<Layer*>&)` supports one command
  spanning several target layers, which is exactly what Smart Eraser needs for
  a multi-layer selected target.
* `recordLayerInsertion` records a whole-layer insertion, but there is no
  compound “insert layer + paint it” command. A fill-to-new-layer needs one.
* Cancellation currently exists for some transform previews but not for region
  operations.

### 1.5 Dirty tracking and invalidation

`DirtyTileTracker` reports which tiles changed since a captured version. This is
correct for repainting. It is not sufficient as a content cache key:

* the version is global to the store,
* acknowledging dirty state is done by renderers,
* it does not distinguish a tile's content revision from unrelated tiles.

The new caches need per-tile content revisions in `SparseTileStore` and
`MaterialTileStore`, in addition to the existing dirty tracker. Section 6
specifies this.

### 1.6 Android readiness

The architecture is prepared for Android in these ways:

* the new analysis core is plain C++ with no Qt GUI dependency;
* all work is tile-based and allocation-aware; no document-sized buffers are
  required;
* cancellation, memory-pressure failure and clean rollback are part of the
  design;
* touch uses the same controls, with long-press exposing a control's
  explanation where hover does not exist;
* the layer/folder/reference model is in the document format, not desktop-only
  settings;
* no desktop-only thread count, file path or window API is assumed by the core.

This is architectural preparation only. Physical Android verification is not
claimed and no Android package is part of the eleven delivery steps.

### 1.7 Reuse decision

| Foundation | Decision |
|---|---|
| `SparseTileStore`, `MaterialTileStore` | Reuse; add per-tile content revision |
| `CpuTileCompositor` | Reuse for on-demand reference tiles |
| `SelectionMask` | Reuse as wand output and clipping/boundary input |
| `Layer`, `LayerModel` | Extend with reference metadata/groups; preserve flat paint order |
| `UndoStack` | Reuse tile capture; add compound region command and selection command |
| `DirtyTileTracker` | Reuse for repaint; do not use as the only cache key |
| `RegionCache` concepts | Reuse the tile feature idea; replace cache and feature layout |
| `RegionEngine` algorithms | Mine for behaviour tests; replace dense solver |
| `RegionResult` | Replace with sparse `RegionSolution` |
| Boundary-Aware Cleanup | Keep until Part 9, then replace its click-to-lock path with Smart Eraser |
| Colour labels | Reuse; add label scopes to reference policy |

---

## 2. Feature comparison with CSP, Krita and Photoshop

The comparison is based on the official documentation listed in section 13. It
compares concepts, not interface layout. KomaPaint will not copy another
application's panel or slider arrangement.

Legend: **Yes** = documented first-class behaviour; **Partial** = possible with
another tool, a workaround or a narrower variant; **No** = not documented as a
dedicated feature; **Today** = current KomaPaint state; **Planned** = this
programme after approval.

| Capability | CSP | Krita | Photoshop | KomaPaint today | KomaPaint planned |
|---|---|---|---|---|---|
| Reference-layer flag independent of colour label | Yes, lighthouse icon, supports layers/folders | No dedicated flag; colour-label scopes | Sample All Layers / Sample Size | No | Yes |
| Reference folders | Yes | No dedicated reference-folder flag; colour-label scopes | No | No folders | Yes |
| Colour-label layer scopes | Not the primary mechanism | Yes, per-label references | No | Labels exist but are not used by tools | Yes |
| Multi-layer reference selection | Yes | Yes via colour labels | All visible or current | Active layer only, QML mismatch | Yes |
| Exclusions | Draft, text, editing, paper, locked; hidden excluded | Labels used as inclusion | No equivalent set | No | Yes: editing layer, locked layers, hidden layers and explicit layers/groups |
| Include hidden layers | Hidden never referenced by default | Not a documented fill reference scope | No | No | Optional, off by default |
| Gap closing | Yes, pixel amount | Yes, 5.3 Close Gap | No; relies on selection/refine workflow | Global dilate/erode + separate endpoint path | Yes, local boundary bridging |
| Area scaling | Yes; Round, Rectangle, To darkest pixel | Grow selection, positive/negative | Expand/contract selection | Fixed ±16 heuristic | Yes, exact radius and modes |
| Fill narrow areas | Partial (advanced/leftover workflows) | Partial (enclose/fill region options) | No dedicated fill control | No | Yes |
| Target colour modes | Extensive target-colour modes | Fill modes and enclose “what to fill” | Fill/selection colour workflows | No | Yes, explicit target classifier |
| Enclose and fill | Yes | Yes | No direct equivalent | No | Yes |
| Fill leftovers | Leftover pen and Remove Dust | No exact dedicated equivalent documented | No dedicated equivalent | No | Yes |
| Boundary-following eraser | Partial: anti-overflow drawing / do-not-cross reference lines; no dedicated boundary-following eraser documented | Not a dedicated boundary-following eraser | Magic Eraser is colour-based, not boundary-following | Click-to-lock protected region, no local following | Yes |
| Wand and fill share one region result | Partial: auto-select shares reference/fill settings, not a guaranteed identical result | Partial: separate selection and fill tools with related options | No; Magic Wand is separate from fill | No; wand wraps conventional fill | Yes, contractually identical |
| Anti-aliased edge preservation / halo prevention | Yes, anti-aliasing and scaling | Yes, anti-alias/grow/feather | Yes, anti-alias/refine edge | Simple one-pixel fringe | Yes, edge-coverage aware |
| Cancellable long fill | Yes, ESC | Interactive tool, cancellation not documented as ESC | Progress/cancel varies by operation | No | Yes |
| Off-canvas artwork in region analysis | Canvas tooling is canvas-oriented | Canvas tooling is canvas-oriented | Canvas tooling is canvas-oriented | Storage supports it; tools clamp to document | Yes, signed extent |
| Fully local, no AI/cloud requirement | Yes for these tools | Yes | Some features use cloud/AI; the compared basics are local | Yes | Yes |

What the comparison means in practice:

* CSP's strongest relevant ideas are **reference metadata**, **target colour**,
  **area-scaling modes** and **anti-overflow drawing settings**. We adopt the
  capabilities, not the dialogs, and we do not claim that CSP ships an eraser
  with the exact local-following contract required here.
* Krita's strongest relevant ideas are **colour-label references**, **fill
  modes**, **close gap** and **enclose and fill**. Krita's enclose tool also
  fills multiple enclosed regions at once.
* Photoshop's strongest relevant ideas are **sample all layers**, **contiguous**
  and **anti-aliased** selection, and a colour-based Magic Eraser. Its magic
  eraser is explicitly not a boundary-following cleanup tool, so it is not the
  model for our Smart Eraser.
* No compared application provides the exact contract requested here for
  off-canvas region analysis, identical wand/fill solutions and local
  boundary-following erasure with reference artwork proven unchanged. Those are
  KomaPaint requirements, not copied features.

---

## 3. Proposed architecture

### 3.1 Module map

```
QML tool panels
  ToolSettings (persisted, artist-facing values)
        |
        v
RegionToolController / EraserController (src/app)
  - resolves target layers and reference policy
  - builds one canonical RegionRequest
  - owns preview, cancellation, progress and commit
        |
        +---------------------------+---------------------------+
        |                           |                           |
        v                           v                           v
ReferenceResolver             RegionIntelligence          BoundaryIntelligence
(src/imaging)                 (src/region)                (src/boundary)
  layers, folders,              sparse region discovery     boundary evidence
  labels, visibility,           gap/narrow/scale            contour traces
  target classification         canonical solution          cross-sections
        |                           |                           |
        +-------------+-------------+-------------+-------------+
                      |                           |
                      v                           v
              AnalysisImage services       LocalBoundaryFollower
              (src/imaging)                (Smart Eraser)
                      |
        +-------------+-------------+
        |             |             |
 CompositeTile   AnalysisTileCache  RegionSolutionCache
 Provider        (bounded LRU)      (bounded LRU)
        |
 CpuTileCompositor + SparseTileStore/MaterialTileStore
```

Rules:

* `src/imaging` has no tool knowledge.
* `src/region` does not write layers or selections.
* `src/boundary` does not solve a region and has no undo responsibility.
* `src/app` is the only layer that resolves the document, chooses targets,
  applies paint or selection and creates one history entry.
* QML never calls the solver directly and never receives full-canvas buffers.

### 3.2 Shared foundations (`src/imaging`)

#### Canvas extent

```cpp
struct CanvasExtent {
    PixelBounds document;   // [0, docWidth) x [0, docHeight), signed type
    PixelBounds storage;    // union of all layer storage rectangles
    PixelBounds analysis;   // document union storage; the finite known world
    bool contains(std::int64_t x, std::int64_t y) const noexcept;
};
```

`analysis` is the finite world because it is the extent of known pixels. This is
not a creative size limit: it grows with document and layer storage and is not
truncated to the canvas. Empty space beyond every stored rectangle contains no
artwork and cannot be a meaningful paint result. Open-region handling is in
section 8.

The background colour exists only inside `document`. Off-canvas empty pixels
composite as transparent, even when the document has an opaque paper background.
This makes off-canvas fill behaviour physically truthful.

#### Reference policy

```cpp
enum class ReferenceScope {
    CurrentLayer,
    AllVisible,
    SelectedLayers,
    ReferenceLayers,
    ReferenceFolder,
    ColorLabels
};

struct ReferencePolicy {
    ReferenceScope scope = ReferenceScope::AllVisible;
    bool includeHidden = false;
    bool excludeEditingLayer = false;
    bool excludeLockedLayers = false;
    std::vector<LayerId> selectedLayers;
    std::vector<GroupId> referenceFolderIds;
    std::uint8_t labelMask = 0;       // bit per colour label
    std::vector<LayerId> excludedLayers;
    std::vector<GroupId> excludedGroups;
    SelectionBinding selection = SelectionBinding::None;
    bool canvasBorderIsBoundary = true;
};
```

`ReferenceResolver` returns an ordered, immutable list of participating leaf
layers with effective visibility. Effective visibility is the layer's own
visible flag AND every ancestor group's visible flag. Reference status on a
group applies to descendants. `includeHidden = true` lets a hidden layer or a
descendant of a hidden group contribute to analysis while remaining invisible on
canvas; it does not make hidden artwork visible. A cycle or a missing parent is a
document error, not a silently ignored folder.

The resolver is data-only. It never composites a full document.

#### On-demand tile provider

`CompositeTileProvider` produces one 64×64 premultiplied ARGB tile:

1. resolve participating leaves for the requested tile;
2. for each leaf, obtain digital pixels or call the existing material
   `renderMaterialTile` callback;
3. compose through `CpuTileCompositor` in the document's z-order;
4. apply document paper only if the tile intersects the document rectangle;
5. return a disposable tile plus a per-participant revision stamp.

There is no permanent flattened reference image. The composite cache is
disposable, bounded and never saved.

#### Per-tile revisions

`SparseTileStore` and `MaterialTileStore` gain:

```cpp
std::uint64_t tileRevision(TilePoint) const noexcept;
std::uint64_t contentGeneration() const noexcept;
```

The tile revision changes only when that tile's content actually changes,
including undo/redo restores and material composition changes. A missing tile
has revision zero. This is separate from the existing global dirty version,
which remains for repaint scheduling.

`Layer` additionally exposes:

```cpp
std::uint64_t styleGeneration() const;      // opacity, blend, visibility
std::uint64_t referenceGeneration() const;  // reference flag, group, label
std::uint64_t structureGeneration() const;  // order, parent, kind
```

#### Analysis tile

```cpp
struct AnalysisTile {
    TilePoint key;
    std::array<std::uint32_t, 64 * 64> argb;      // 16 KiB
    std::array<std::uint8_t, 64 * 64> gradMag;    // 4 KiB
    std::array<std::uint8_t, 64 * 64> gradDir;    // 4 KiB
    std::array<std::uint8_t, 64 * 64> inkAlpha;   // 4 KiB
    std::array<std::uint8_t, 64 * 64> flags;      // 4 KiB
    TileRevisionStamp source;
};
```

The tile has a one-pixel halo when gradients are computed; the halo comes from
neighbouring source tiles, not from a larger dense buffer. `inkAlpha` is the
estimated opacity contribution of boundary ink, not just source alpha; it is
computed by BI and cached as a derived channel.

`AnalysisTileCache` is a byte-capped LRU. When the cap is reached, the least
recently used tile is evicted. Eviction affects speed only; it never changes the
analysis result.

#### Sparse result primitives

```cpp
using SparseCoverage = std::map<TilePoint, CoverageTile, TilePointLess>;
using SparseBinary   = std::map<TilePoint, std::bitset<4096>, TilePointLess>;

struct CoverageTile { std::array<std::uint8_t, 4096> value; };
struct EdgeTile {
    std::array<std::uint8_t, 4096> coverage;   // final anti-aliased fill weight
    std::array<std::uint8_t, 4096> inkAlpha;   // boundary ink above/below target
    std::array<std::uint8_t, 4096> confidence;
};
```

No helper may quietly replace these with a dense rectangle. Tests instantiate a
result whose bounding box is much larger than its occupied tiles and assert that
the allocated tile count stays proportional to occupied/edge tiles.

#### Cancellation and progress

```cpp
class OperationContext {
public:
    bool cancelled() const noexcept;
    void requestCancel() noexcept;
    void setProgress(std::uint64_t done, std::uint64_t total);
    bool shouldYield() const noexcept; // document-thread time slice
};
```

The context is passed by reference to RI and BI. No global mutable cancellation
flag is used. Cancellation checks occur between runs/tiles/contour segments, not
inside an indivisible tile write.

### 3.3 Region Intelligence (`src/region`)

#### Canonical request

```cpp
struct RegionRequest {
    ReferencePolicy references;
    std::vector<Seed> seeds;             // 1 for wand/fill, many for enclose
    PixelBounds operationExtent;         // enclose path bbox or full analysis extent
    TargetColorPolicy targetColor;
    SelectionBinding selection;
    SelectionEffect selectionEffect;     // Clip, Boundary, ClipAndBoundary
    RegionTuning tuning;
    OperationContext* context;
};

struct RegionTuning {
    int colorMargin = 34;               // artist-facing "Color margin"
    bool perceptualColor = true;
    bool alphaAware = true;
    int closeGapPx = 10;
    int fillNarrowPx = 0;
    int areaScalePx = 0;
    AreaScaleMode scaleMode = AreaScaleMode::Round;
    bool antiAlias = true;
    bool adaptiveEdgeGrowth = false;
    int boundarySensitivity = 65;
    bool stopAtDarkest = true;
    bool stopAtMoreOpaque = true;
    bool edgeCoveragePreservation = true;
    bool gradientSimilarity = false;
    bool transparentBoundary = true;
    bool localRegionRecovery = false;
    bool contiguous = true;
    bool canvasBorder = true;
    bool includeSemiTransparentAsTransparent = false;
};
```

The tuned values are stored once. Wand and fill map their controls to the same
`RegionTuning`; per-tool defaults may differ, but a given visible setting produces
one `RegionRequest`.

#### Canonical solution

```cpp
struct RegionSolution {
    SolutionId id;                       // stable hash + input verification
    SourceStamp source;                  // validated before apply
    PixelBounds bounds;                  // signed, informational only
    SparseCoverage coverage;             // one byte per covered pixel
    SparseBinary uncertain;              // never guessed as fully filled
    SparseBinary boundaryBand;           // BI band used for edge treatment
    std::vector<RegionPart> parts;       // connected components, multi-region
    RegionStatus status;
    double confidence;                   // diagnostic, not a promise
    std::uint64_t bridgedGapCount;
    std::uint64_t filledPixels;
    std::uint64_t allocatedBytes;
};
```

`coverage` is the region answer. `parts` supports Enclose and Fill, where many
disjoint enclosed regions are found inside one lasso. `uncertain` is explicit;
pixels in it are not painted unless the user confirms a preview.

#### Discovery algorithm

1. Validate the request and clamp only to the finite `CanvasExtent`; never to the
   document rectangle.
2. Resolve the reference tile provider and target classifier.
3. Seed `RegionPart` discovery at seed pixels or at each eligible pixel inside
   the enclose path. Seeding is deterministic and stable in document order.
4. Run a **scanline flood traversal** with a run stack and tile-local visited
   bitsets. Background connectivity is 4-connected; boundary contours are
   traced 8-connected. Runs, not individual pixels, are the queue items.
5. Build the barrier from BI evidence plus selection and canvas-border rules:
   * `strong` ink ridge or opaque boundary stops traversal;
   * `weak` boundary is recorded as uncertain and may be crossed only under
     explicit gap/recovery settings;
   * target-colour rejection is a separate predicate, not a barrier.
6. Apply gap bridging during boundary construction, before traversal, so the
   region and its boundary agree.
7. Apply fill-narrow handling to discovered components, using boundary distance
   and local cross-sections. Narrow handling never disconnects the main region.
8. Compute exact signed distance on the sparse coverage for area scaling; apply
   the requested mode; keep barriers unchanged.
9. Apply selection clip/boundary and canvas-border semantics.
10. Compute edge treatment only after the topological answer is fixed. This
    ensures edge growth cannot alter which region was found.
11. Pack into sparse tiles; drop empty tiles; verify the source stamp is still
    current; cache the solution.

#### Scanline traversal details

For each row segment, find the maximal horizontal run whose pixels satisfy the
target predicate and are not blocked. Queue runs with two bits of direction
context (left/right) to avoid duplicate work. Each tile holds a visited bitset,
an uncertain bitset and a barrier bitset. Neighbour rows are inspected only
inside the current run's interval plus one pixel on both sides. Diagonal leaks
are therefore impossible in a 4-connected fill, while contour tracing can still
represent diagonal ink connectivity.

This is O(number of runs + covered pixels), not O(bounding rectangle). A region
of 10×100000 pixels uses 10 run rows rather than a 100000-wide buffer.

#### Barrier and boundary evidence

BI supplies per-pixel evidence with confidence:

* gradient magnitude and orientation,
* ink-ridge strength across 3/5/9-pixel scales,
* local ink opacity and darkness,
* boundary contrast relative to both sides,
* transparency evidence,
* whether the pixel is on the edge of the finite known extent.

`boundarySensitivity` maps to the hysteresis threshold for accepting a ridge. It
is not a hidden tolerance multiplier and never changes the colour predicate
silently.

#### Gap closing

The solver builds boundary segments from BI contours, then:

1. detects endpoints where a contour terminates and the local tangent is
   stable;
2. pairs endpoints only when their tangents face each other, the gap is within
   the user's pixel setting, and the connecting segment does not cross strong
   ink from an unrelated contour;
3. prefers a bridge that follows weak residual ink over an empty bridge;
4. records every bridge in `uncertain` and reduces confidence;
5. never bridges a deliberately wide opening merely to make a region closed.

The UI value is a pixel distance. The engine must apply the requested value
exactly; the existing internal 32 px clamp is removed. The UI range may be
bounded for usability, but a value outside it is rejected, not silently changed.

#### Target colour classifier

`TargetColorPolicy` classifies the pixel that would receive paint:

* any colour,
* transparent (including semi-transparent under an explicit option),
* opaque/non-transparent,
* a specified colour with the same perceptual margin,
* enclosed only, including/excluding transparency,
* surrounded-by-colour or surrounded-by-transparency for enclose workflows.

Boundary detection always uses the reference policy. Target classification uses
the destination layer and, where the mode explicitly says “surrounded by”, the
reference neighbours. These two concepts are separate; changing the target
colour must not silently raise the colour margin used for boundaries.

#### Area scaling

Area scaling is not a loop of one-pixel dilations. The solver computes a signed
Euclidean distance map within sparse tiles, then thresholds at the requested
radius:

* **Round** — Euclidean distance, round corners.
* **Rectangle** — Chebyshev/box distance, rectangle corners.
* **To darkest pixel** — for positive growth, stop where BI reports the local
  darkest/most opaque ridge; never cross it, even if the requested radius is
  larger.
* Negative values contract the coverage; contraction never eats into a boundary
  that would create fragments without reporting them.

Tiles are processed with a one-tile halo and deterministic ownership of border
pixels, so tiled distance results match a single-tile reference. The old ±16
engine clamp is removed; the UI may expose a sensible range, but an unsupported
request is rejected explicitly.

#### Fill narrow areas

Narrow areas are found from the boundary distance profile, not by globally
closing the barrier:

* a narrow channel has two facing boundary walls within the requested width;
* the channel must be connected to the main region or enclosed by the enclose
  path;
* filling the channel must not cross the darkest ridge;
* uncertain channel pixels remain uncertain.

This is what prevents the “almost filled but a thin transparent line remains”
result without masking real gaps.

#### Advanced edge and region controls

Each advanced control has one defined effect. None of them is a hidden tolerance
multiplier.

* **Adaptive Edge Growth** grows the fill only into the measured anti-aliased
  fringe. The growth budget at each boundary pixel comes from the cross-section
  profile, not from a global radius. It stops outright at the darkest or more
  opaque ridge and never crosses a strong contour.
* **Gradient Similarity** adds an optional term to the perceptual colour
  predicate: local gradient orientation and magnitude must be compatible with
  the seed's local surface. It helps soft/textured regions and is off by
  default. It cannot override a strong boundary and does not change the
  boundary sensitivity threshold.
* **Transparent Boundary Recognition** decides whether transparency is a wall,
  a traversable area, or a boundary only where it is enclosed by ink. The
  default treats fully transparent paper as traversable unless it is enclosed;
  semi-transparent anti-aliasing is preserved as edge coverage. The explicit
  “treat semi-transparent as transparent” target option is separate from this
  boundary rule.
* **Local Region Recovery** performs one bounded local re-evaluation when a
  region is trapped by a weak bridge or a low-confidence ridge. It may re-open
  only weak evidence and only if doing so cannot cross a strong, independently
  verified contour. It never grows the search to the whole canvas and never
  changes a certain ink wall. If evidence remains ambiguous, the pixels stay
  uncertain.
* **Selection as Boundary** is a hard traversal wall in addition to the ink
  boundary. It is never bridged by gap closing. `Clip` multiplies the final
  application mask by the selection; `Boundary` stops the region at the
  selection's support; `ClipAndBoundary` does both. Feathering affects the final
  mask weight, not whether the traversal may cross the selection edge.

#### Anti-aliasing and edge coverage

The topological mask is binary. The final paint mask is reconstructed at the
boundary:

* BI samples a cross-section normal to the contour.
* It estimates the ink alpha and the outer fringe on both sides.
* If the boundary layer is **above** the target layer, fill may extend under the
  fringe and opaque core; the ink remains visible and no light halo appears.
* If the boundary layer is **below** the target layer, or the boundary is on the
  target layer, fill stops at the outer edge and the target pixel is weighted by
  the target's own coverage. Painting over reference ink is never allowed.
* For a target layer above line art, the fill mask cannot hide the reference;
  the operation reports that the target is above its reference and applies the
  conservative outer-edge mask.

This z-order rule is the core of halo prevention. It does not require a
permanent composite and it respects “reference layers never modified”.

#### Uncertainty and confidence

`Enclosed`, `PartiallyEnclosed`, `AmbiguousLeak` and `Empty` remain useful
statuses, augmented with per-part status. Confidence is diagnostic. It must not
be shown as a precise quality percentage in the main tool panel; a quiet status
such as “Some edges need review” is more truthful. Hover or an info popover may
explain the reason.

### 3.4 Boundary Intelligence (`src/boundary`)

BI answers local questions and never enumerates a paint region.

```cpp
struct BoundarySample {
    bool valid;
    double strength;       // [0,1]
    double confidence;     // [0,1]
    double normalX, normalY;
    double tangentX, tangentY;
    double inkAlpha;       // estimated opacity of the boundary ink
    double darkestSide;    // which side the darkest ridge lies on
    double moreOpaqueSide;
    double outerFringe;
    bool uncertain;
};

class BoundaryField {
public:
    BoundarySample sample(std::int64_t x, std::int64_t y) const;
    std::vector<BoundaryTrace> traces(PixelBounds) const;
    bool crossSection(std::int64_t x, std::int64_t y, double nx, double ny,
                      BoundaryProfile* out) const;
};
```

Pipeline:

1. Build an `AnalysisTile` via the shared provider.
2. Compute Sobel gradients, then smooth orientation with a small structure
   tensor. Direction is stable on anti-aliased curves.
3. Extract ink ridges at multiple scales using local dark/opaque contrast.
   Thin 1 px lines and soft 3 px pencil lines both produce evidence; a texture
   alone does not become a closed wall.
4. Trace subpixel contours with marching squares. Traces carry tangent, strength
   and uncertainty.
5. Detect endpoints, branch points and contour collisions. Endpoints feed RI gap
   closing; branches are treated as ambiguous, not merged destructively.
6. Sample normal cross-sections to estimate fringe, darkest pixel and most
   opaque pixel. This is used by fill edge treatment and Smart Eraser.
7. Expose `uncertain` wherever evidence is weak, two boundaries overlap, or the
   contour is incomplete.

BI has no tolerance slider. Its sensitivity is expressed through the existing
Boundary Sensitivity control and per-tool policy.

#### Local boundary following

`LocalBoundaryFollower` is stateful only for one stroke:

* It maintains active contour tracks under the brush and their normals.
* Each dab intersects the brush footprint with the target layer's pixels.
* A strong reference contour is a one-way stop: the stroke may approach it and
  clean the side it started on, but it does not erase through it.
* In the fringe band, erasing is weighted by measured ink alpha so the
  anti-aliased edge is not left with a coloured rim.
* If the local side is ambiguous, the affected pixels are preserved and marked
  uncertain; the tool does not guess.
* If no boundary is found near a dab, the dab may clean only the target's own
  excess where the local target support is unambiguous; otherwise it reports
  “No boundary here” rather than inventing one.
* It never invokes the region solver and never performs a canvas-wide fill.

“One-way stop” is the key difference from the current protected-region click:
the user can sweep across an overflow and the stroke stops at the ink, without
first locking every interior region.

### 3.5 Layer, folder and reference model

#### Layer metadata

`Layer` gains:

```cpp
Q_PROPERTY(bool reference READ isReference WRITE setReference NOTIFY referenceChanged)
Q_PROPERTY(qulonglong groupId READ groupId WRITE setGroupId NOTIFY groupIdChanged)
```

The explicit flag lives on `Layer`; inherited status and the editability
predicate live on `LayerModel` so there is one authority for folder ancestry:

```cpp
bool Layer::isReference() const;                 // explicit only
bool LayerModel::groupEffectivelyReference(quint64 groupId) const;
bool LayerModel::isLayerEffectivelyReference(int row) const;
bool LayerModel::isLayerEditable(int row) const; // visible && !locked && !reference
```

Reference is not lock. A reference layer keeps its own visibility and can be
selected for sampling; it cannot be painted, erased, filled, transformed,
level-adjusted, cleared or deleted by an edit command. The UI offers an explicit
reference toggle on the layer and folder rows; turning the flag/folder off is
the only way to release protection, and moving out of a reference folder keeps
the layer explicitly referenced rather than silently unreferencing it.

Colour label and reference status are displayed separately: a colour swatch and
a lighthouse-like reference marker. Their menus are separate.

#### Groups

`LayerGroup` persists:

```cpp
struct LayerGroup {
    GroupId id;
    GroupId parent = 0;          // 0 = root
    QString name;
    bool visible = true;
    bool isReference = false;
    std::uint32_t order = 0;
};
```

`Layer` stores `groupId`. `LayerGroup::order` orders folder headers among
siblings in the panel only; paint z-order remains the flat layer order. Paint
layers therefore remain in one flat z-order owned by `LayerModel`, which means the
compositor, transform and brush paths do not need a second rendering tree. The Layers panel reconstructs folder headers and indents
from the group table. Effective visibility and reference status walk ancestors.
Cycle detection rejects a corrupt group graph in a file rather than hanging.

This is deliberately a **group registry alongside the flat paint order**, not a
full hierarchical compositing model. Moving a folder moves its descendants as a
contiguous run in the flat paint order; moving a layer out of a folder changes its
group id and position together. Deleting a non-empty folder moves its children to
the parent and preserves their relative order. Groups do not clip, mask or have
their own blend mode in this programme. Reference folders and visibility
semantics work; advanced group compositing is out of scope.

#### File format v9

Version 9 keeps the version 8 layer-record layout unchanged. It appends an
extension table after the shared-asset count:

```
u32 extensionCount
each: 4-byte tag, u32 flags, u64 length, length bytes
```

The known `LGRP` block stores the folder table and the per-layer organisation:

```
u32 groupCount
each: u64 id, u64 parentId, u32 order, u8 visible, u8 reference, UTF-8 name
u32 layerCount
each: u64 groupId, u8 explicitReference
```

This choice keeps the v8 parser and every existing pixel/material record
unambiguous. Unknown extension tags, their `flags` and their payloads are
retained verbatim in `CanvasDocument::opaqueExtensions()` and written back
after the regenerated `LGRP` block, so opening and resaving a newer project
cannot discard data this build does not understand.

Validation:

* group ids are unique and nonzero, names are valid UTF-8 within the existing
  name cap;
* parent ids exist or are root, and cycles are rejected;
* layer group ids exist or are root;
* a folder’s layers occupy one contiguous run of flat layer rows (a corrupt or
  interleaved assignment is rejected rather than silently reordered);
* unknown extension tags are preserved but never interpreted;
* v8 and earlier open with no groups and reference off;
* v9 is written only when folders, reference flags or preserved extension data
  exist; a build that cannot read v9 therefore never creates one by accident.

The exact byte order is documented in `docs/architecture/file-format.md`.
The format stays strict and atomic. A failed save does not replace the previous
file; organisation is validated before the destination is opened.

### 3.6 UI contract

The tools must feel like painting tools, not a diagnostic console.

Primary controls (visible without expansion):

* **Reference** — a compact summary such as “Visible layers” with a clear
  chooser.
* **Color margin** — artist language for tolerance.
* **Close gap** — pixel distance.
* **Target color** — what may receive paint.
* **Connected pixels only** — on by default.
* **Preview** — optional for Smart Fill and Enclose.

**More settings** (one quiet disclosure, keyboard and touch accessible) holds:

* Fill narrow areas;
* Area scaling with Round / Rectangle / To darkest pixel;
* Anti-aliasing;
* Adaptive edge growth;
* Boundary sensitivity;
* Stop at darkest pixel;
* Stop at more opaque pixel;
* Edge coverage preservation;
* Gradient similarity;
* Transparent boundary recognition;
* Local region recovery;
* Selection as boundary;
* Refer to canvas border;
* exclusions (editing layer, locked layers, hidden layers, explicit layers or
  folders);
* selected label colours;
* reference folder choice.

“Refer multiple layers” is represented by the reference scope itself. There is
no second checkbox that can contradict the scope: choosing “Current layer” is the
off state, and any other scope makes the exclusion controls available.

The advanced controls are not all visible by default. Each has:

* a short artist sentence, not an algorithm name alone;
* a tooltip on hover and keyboard focus;
* a touch equivalent (long press / info button);
* a reset that restores the tool default, not a global value.

Preview is a quiet tint over affected pixels. Uncertain pixels use a neutral
outline or hatch, not a bright warning colour. The preview renderer consumes the
sparse solution tile by tile; it must never allocate a `QImage` the size of the
solution's bounding box. The panel does not display raw confidence percentages,
cache hit rates, tile counts or a technical dashboard.

The existing `boundary_eraser` executable tool is replaced in behaviour, not
duplicated under a new name: Tools > Eraser > Boundary-aware becomes the Smart
Eraser. The old click-to-lock HUD is removed when Part 9 lands.

### 3.7 Accepted engineering approaches

* scanline flood fill with run stacks;
* tile-local bitsets and sparse tile maps;
* Sobel/structure-tensor gradients and marching-squares contours;
* exact Euclidean distance transform (Felzenszwalb–Huttenlocher style) for
  area scaling and narrow detection;
* hysteresis thresholding for ridge acceptance;
* deterministic union/ordering for multi-region enclose results;
* bounded LRU caches keyed by content revisions;
* time-sliced work on the document thread, not concurrent mutation of stores;
* measurable adaptive tile sizes only if benchmarks justify them (64 px remains
  the default to match the existing storage tile size).

Rejected approaches:

* dense per-window arrays and silent window caps;
* a permanent flattened reference composite;
* canvas-wide morphological closing as “close gap”;
* a reversed flood fill as Smart Eraser;
* tolerance increases as a remedy for missed pixels;
* a second wand-specific region solver;
* AI inpainting, cloud processing or fabricated edge recovery;
* deleting uncertain pixels to make results look clean.

---

## 4. Data flow for each tool

### 4.1 Magic Wand

```
pointer
  -> resolve selected target layers and reference policy
  -> build RegionRequest with wand controls
  -> RegionIntelligence::solve
  -> same RegionSolution used by Smart Fill for those inputs
  -> convert coverage to SelectionMask (signed, sparse)
  -> apply replace/add/subtract/intersect
  -> record one selection history entry (Part 5)
  -> repaint selection outline
```

Rules:

* The wand never constructs `FillParams` and never calls conventional fill.
* Feather is a selection post-process applied to the solution, not a second
  region discovery.
* Add/subtract/intersect use the existing `SelectionMask` operations.
* A selection outside the document is legal and is preserved.
* Status is shown quietly: enclosed, partly enclosed, no eligible pixels.
* No reference layer is modified. No fill target is resolved.

### 4.2 Smart Fill

```
pointer
  -> resolve one editable, visible, unlocked, non-reference target layer
     (or create a new layer as part of the same compound command)
  -> build the same RegionRequest
  -> RegionIntelligence::solve
  -> preview (optional) or commit
  -> BoundaryIntelligence edge treatment for the commit mask
  -> begin one undo transaction
  -> write target tiles in tile batches
  -> validate source stamp immediately before the first write
  -> commit one history entry
```

The target is never a reference layer. In “new layer” mode the active layer may
be a reference layer because only a newly inserted editable layer is written; the
active reference is never modified. If the target becomes hidden or locked
between analysis and commit, the operation aborts and makes no changes.

Preview does not write pixels. It owns the solution and an overlay. If references
or the selection change, the preview is invalidated and recomputed or closed.

Fill target “new layer” creates the layer and paints it in one compound undo
step. Existing `recordLayerInsertion` is not enough by itself; the compound
command is specified in section 7.

### 4.3 Enclose and Fill

```
drag a closed enclose path (lasso/freehand, optional shape)
  -> rasterise the path into the operation extent
  -> solve all eligible enclosed parts inside the path in one request
  -> filter parts by target colour
  -> preview parts and uncertain boundaries
  -> commit selected/eligible parts as one fill command
```

Properties:

* multiple enclosed regions in one gesture;
* regions that leak to the outside of the path are not fabricated;
* the path itself is a boundary, not a permanent selection unless the user
  explicitly creates a selection;
* no full-canvas flatten;
* one gesture is one undo entry;
* a large path with many parts is processed in deterministic tile order and can
  be cancelled before commit.

### 4.4 Smart Eraser

```
stroke begin
  -> resolve selected editable target layers (multi-layer allowed)
  -> resolve reference policy for boundary evidence
  -> reject any reference layer in the target set
  -> BoundaryIntelligence builds local tiles along the stroke
  -> LocalBoundaryFollower maintains contour tracks and target-side state
  -> each dab:
       - find local boundary tracks and cross-sections
       - compute erase weight for target pixels
       - preserve ink core and measured anti-aliased fringe
       - preserve uncertain pixels; report ambiguity
       - stop at a strong contour; do not cross it
  -> write erase weights through the normal tile/history path
stroke end
  -> commit one logical history entry
```

Guarantees:

* reference layer pixels are bit-for-bit unchanged; this is asserted in tests;
* only explicitly selected target layers are touched;
* no global region flood fill and no “click to lock this interior” step;
* no modification of the line art to make the eraser work;
* one logical undo per stroke;
* anti-aliased edges are preserved using measured ink alpha, not by blurring;
* an absent or ambiguous boundary means no destructive guess.

The eraser does not claim to recover information that the source pixels do not
contain. If a line is soft, broken or absent, the tool may preserve more pixels
than the artist expects; it says so quietly rather than sharpening the edge
destructively.

### 4.5 Fill Leftovers

```
stroke over a small transparent/translucent leftover
  -> local target/other-layer sampling in the brush corridor
  -> detect a bounded hole with BI boundary evidence
  -> estimate surrounding colour / use chosen fill colour
  -> fill only the hole, preserving line and boundary fringe
  -> one stroke = one history entry
```

Rules:

* local, not canvas-wide;
* uses reference policy for boundaries but never requires a solved global
  region;
* does not fill a large open transparent area;
* if the surrounding colour is not consistent, it offers a neutral colour or
  asks the user to choose rather than inventing a blend;
* no AI colour suggestion;
* hole detection uses local closure and BI confidence, not a tolerance bump.

### 4.6 Anti-halo / adaptive edge stage (not a tool)

This stage runs inside Smart Fill, Enclose and Fill, and any region commit. It
takes the fixed coverage plus BI cross-sections:

1. determine boundary layer order relative to target;
2. compute edge coverage under/outside ink;
3. apply adaptive growth only into AA fringe, never across a darkest/more-opaque
   ridge;
4. preserve target pixels above reference ink;
5. mark uncertain fringe as not filled unless preview confirms;
6. remove no genuine thin region to make the result visually tidy;
7. reject isolated application specks that have no interior connection and no
   boundary support, while preserving genuine thin regions and reporting any
   uncertain remnant.

Stray-pixel prevention happens in the application mask only. The canonical
region solution is not edited to make the preview look cleaner, so the solution
used for wand parity is unchanged. The stage produces an application mask for
fill only.

### 4.7 Preview and commit lifecycle

States:

```
Idle -> Analysing -> Ready(Preview) -> Committing -> Idle
                  \-> Ambiguous(Preview/Blocked)
                  \-> Cancelled -> Idle
                  \-> Failed -> Idle
```

* Analysing has no target writes.
* Ready owns a validated `SourceStamp`.
* Committing revalidates target policy and source stamp immediately before the
  first write.
* Cancellation before commit discards the solution.
* Cancellation during commit rolls back captured tiles.
* Closing the document cancels and discards.
* The UI never leaves a preview overlay pointing at a freed solution.

---

## 5. Memory and CPU budget

### 5.1 Invariants

1. No allocation is proportional to the document's full pixel count merely
   because a tool is active.
2. A sparse region whose occupied tiles are few has a small result, regardless
   of its bounding box.
3. No full-canvas composite exists at any time.
4. A cache cap changes speed, never the answer.
5. Allocation failure is reported and the operation makes no change; it is not
   a reason to truncate the region.
6. No fixed document-size or region-size threshold changes behaviour.
7. The analysis extent is the finite union of the document and storage extents,
   not an arbitrary cap.

### 5.2 Per-tile accounting

At 64×64 pixels:

| Item | Bytes |
|---|---:|
| Composited ARGB tile | 16,384 |
| Gradient magnitude | 4,096 |
| Gradient direction | 4,096 |
| Ink/edge alpha | 4,096 |
| Flags (uncertain/ink/valid) | 4,096 |
| **Analysis tile total** | **32,768 (32 KiB)** |
| Coverage tile | 4,096 (4 KiB) |
| Uncertain bitset tile | 512 |
| Boundary/confidence tile (only boundary tiles) | 8,192 |
| Edge application tile (boundary tiles only) | 12,288 |

The default analysis cache is a **byte-capped LRU**, not a tile-count cap. The
cap is chosen from available memory and the document budget, with a conservative
desktop default and a smaller adaptive default on Android. A representative
desktop cap may be expressed in megabytes in configuration, but the architecture
does not claim a measured high-water mark until Part 11 measures it.

Cache memory is accounted in `DocumentMemoryBudget` under a dedicated
`RegionAnalysis` category (added in Part 2). If the category cannot reserve a
tile, the provider computes the tile directly and discards it after use; this is
slower and produces the identical result.

### 5.3 Result accounting

A full-canvas result is not allocated for a small region. For a region that does
cover a whole N×N document:

* coverage: 1 byte per covered pixel = N² bytes;
* uncertainty: 1 bit per pixel = N²/8 bytes;
* boundary band: only boundary tiles, roughly perimeter × band width;
* the solution stores no ARGB copy of the reference.

Examples are analytical, not measured:

| Document | Full coverage bytes | Uncertainty bitset | Boundary tiles (12 KiB each, full tile) |
|---|---:|---:|---:|
| 2048² | 4.0 MiB | 0.5 MiB | ~128 tiles = 1.5 MiB |
| 4096² | 16.0 MiB | 2.0 MiB | ~256 tiles = 3.0 MiB |
| 8192² | 64.0 MiB | 8.0 MiB | ~512 tiles = 6.0 MiB |

These are not permission to allocate a dense bbox for a sparse result; they
describe the unavoidable bytes if the region itself is that large. If the result
cannot be allocated, the operation fails cleanly.

### 5.4 CPU complexity

| Stage | Cost |
|---|---|
| Reference tile composite | O(tile area × participating visible layers), only requested tiles |
| Gradient/ridge extraction | O(analysis tile area) per tile |
| Region traversal | O(number of runs + covered pixels), not bbox area |
| Contour tracing | O(boundary length) |
| Gap endpoint matching | O(endpoint count × local candidate window), bounded by endpoint density |
| Area scaling | O(affected tile area + halo) |
| Narrow detection | O(boundary band + distance in affected tiles) |
| Wand conversion | O(runs), not brushed pixels |
| Fill application | O(coverage pixels + boundary band) |
| Smart Eraser dab | O(dab area + local boundary track length) |
| Fill Leftovers dab | O(dab corridor area) |

No table lists milliseconds. Part 11 will publish measured p50/p95 and peak
memory by scenario before any performance claim is made.

### 5.5 Time slicing and responsiveness

Region work runs on the document thread with cooperative time slicing:

* an analysis pass checks the cancellation/progress context between runs and
  tiles;
* a slice yields after a small fixed work amount so pointer and paint events can
  be serviced;
* no worker thread mutates `SparseTileStore` or `MaterialTileStore`;
* a future worker implementation must operate on immutable snapshots and must
  not change results;
* Smart Eraser dabs are necessarily interactive; its local work is bounded by
  the brush corridor and a small boundary cache.

No claim of “near-zero CPU” is made. Large enclosed areas still require work
proportional to the covered pixels and their boundary.

### 5.6 Memory-pressure behaviour

| Situation | Behaviour |
|---|---|
| Analysis cache cap reached | Evict LRU; recompute on demand; same result |
| Cache reservation denied | Compute tile directly; same result |
| Result allocation denied | Abort with “Not enough memory to finish this area”; no target writes |
| History capture denied | Refuse the operation before pixels change, or allow existing history trimming policy and report it; never commit unundoable artwork silently |
| Android background/low memory | Pause/cancel analysis, release caches, no partial target write |
| Preview holds a large result | Preview is the result; it is released on close/cancel; it is not duplicated per tool |

### 5.7 Benchmark method

Part 11 adds a deterministic benchmark executable that emits lines like:

```
MEASURE region_wand_4k_ms <measured value>
MEASURE region_smartfill_4k_ms <measured value>
MEASURE region_peak_rss_mb <measured value>
MEASURE region_cache_hit_pct <measured value>
```

It records:

* median and p95 over repeated runs;
* cold and warm cache;
* sparse 10×100000, dense 2048², dense 4096² and an 8192² sparse document;
* fill/wand/eraser/leftovers/enclose;
* CPU and peak working set on the Windows CI runner;
* cache bypass versus cache hit, to prove identical results.

Absolute thresholds are set only after the first measured baseline; relative
regression gates may then be added. No number is written into product copy before
it has been measured.

---

## 6. Cache invalidation

### 6.1 Layers of caching

| Cache | Key | Purpose |
|---|---|---|
| Reference tile composite | policy signature + participating layer per-tile revisions + z-order/style generation + document background | Avoid recompositing the same reference tile |
| Analysis descriptors | composite tile key + analysis version + tile halo neighbours | Gradients, ink, flags |
| Region solution | canonical request + source stamp + selection stamp + algorithm version | Reuse the exact answer for wand/fill/preview |
| Boundary strip | analysis key + local bounds + boundary settings | Smart Eraser / edge stage |
| Distance result | coverage key + scale mode + radius + barrier key | Avoid recomputing scaling |

All are in-memory, disposable and document-scoped. None is persisted in `.koma`.

### 6.2 Revision model

Each participating leaf contributes a `TileRevisionStamp`:

```cpp
struct TileRevisionStamp {
    LayerId layer;
    TilePoint tile;
    std::uint64_t contentRevision;
    std::uint64_t materialRevision;
    std::uint64_t compositionEpoch;
};
```

The composite key also includes:

* effective visibility,
* opacity and blend mode,
* z-order,
* reference flag/group id/colour label when they affect policy membership,
* document background mode/colour for tiles intersecting the document,
* analysis algorithm version.

The region key additionally includes:

* all canonical tuning values,
* target colour policy and target layer,
* selected layer/folder/label sets,
* selection snapshot/version if used,
* canvas-border policy,
* operation extent for enclose.

### 6.3 Invalidation table

| Change | Invalidate |
|---|---|
| One tile of one reference layer changes | Composite and analysis for that tile and analysis tiles whose halo uses it; region solutions intersecting those tiles |
| Target layer changes outside its reference role | Application cache only; region solution only if target colour or current-layer reference uses it |
| Layer opacity/blend/visibility changes | Composite/analysis for all tiles of that layer and all overlapping composites; region solutions using it |
| Layer reorder | All composite/analysis caches for the document |
| Reference flag changes | Policy membership and all analysis/region solutions using that policy |
| Group visibility/reference change | Affected subtree’s composites and all solutions using folder scope |
| Group move/delete | All document composites/analysis and all region solutions, because z-order changes |
| Colour label changes | Solutions using label scopes |
| Selection changes | Solutions where selection is clip/boundary; selection output is recomputed |
| Canvas border/background changes | All solutions/preview that used it |
| Undo/redo | Tile revisions change through restore; affected caches invalidate naturally |
| Document close/switch | Destroy document-scoped caches |
| Algorithm change | Version component invalidates all derived caches |

There is no “clear everything on any edit” shortcut and no “trust the whole-store
dirty version” shortcut.

### 6.4 Fine-grained dirty hooks

`SparseTileStore`/`MaterialTileStore` notify caches with the exact tile on an
actual content change. A store may also expose a compact list of changed tiles
for an operation, but the cache must not require the renderer to acknowledge
dirty regions before it can be correct.

Undo restore must bump the restored tile's content revision, otherwise a redo
could show a stale analysis. Restoring identical pixels should still produce a
new revision because the cache cannot assume history equality without hashing.

### 6.5 Stale-result protection

A `RegionSolution` carries a `SourceStamp` snapshot of all tiles it used. Before
apply:

1. re-resolve target and reference policy;
2. verify target is still editable and non-reference;
3. compare every source tile revision and structural generation;
4. if anything changed, do not apply; optionally re-solve once and obtain a new
   solution;
5. if the user changed the document during preview, close the stale preview.

This prevents a preview from painting over unrelated newer marks.

### 6.6 Cache memory and eviction

* Composite/analysis/solution caches are LRU by bytes.
* A region solution may be pinned while its preview is open; closing/cancelling
  unpins it.
* Evicting a pinned entry is not allowed; if memory is insufficient the preview
  is closed with a clear message rather than degrading the region.
* The cache never stores an unbounded list of full solutions for every click.
* Cache statistics are for tests and diagnostics, not the artist UI.

---

## 7. Undo, redo and cancellation

### 7.1 Transaction model

Every mutating action uses one of:

1. **Stroke transaction** — `UndoStack::beginStroke` over one or more target
   layers; existing tile-before capture.
2. **Selection transaction** — a compact before/after snapshot (or sparse tile
   delta) of `SelectionMask`.
3. **Compound region transaction** — optional layer insertion + one or more
   target-layer strokes + selection change, presented as one command.

The compound command is required because fill-to-new-layer must not produce two
undo steps. Its command record contains:

* the inserted layer ownership/adoption state,
* tile captures for every target layer,
* the selection snapshot when a wand operation changes selection,
* a human label such as “Smart Fill” or “Enclose and Fill”.

Undo restores all parts in reverse order; redo reapplies them without
re-running the solver. A redo must not depend on caches or on the old preview.

### 7.2 Tool-specific history guarantees

| Action | One undo entry contains |
|---|---|
| Magic Wand | Selection before/after; no pixel change |
| Smart Fill (existing layer) | All target tile captures |
| Smart Fill (new layer) | Layer insertion + target tile captures |
| Enclose and Fill | All parts and target tiles in one command; if new layer, the insert too |
| Smart Eraser | All target-layer tile captures across the whole stroke, including multi-layer target |
| Fill Leftovers | All target tile captures across the stroke |
| Cancel preview | Nothing |
| Cancel during write | Rolled-back captures; nothing |

Reference layers cannot appear in any target capture. A test asserts that no
reference layer's content revision changes during these actions.

### 7.3 Cancellation points

* before request validation (no work);
* between tile analyses;
* between scanline runs;
* between contour segments;
* between enclose parts;
* during preview (close);
* immediately before first target write;
* between tile batches during write;
* between dabs in a stroke.

Cancellation during write is allowed to roll back. Once the final tile is
written and the history command commits, cancellation is no longer accepted; the
UI disables the cancel affordance at that point.

### 7.4 Cancellation semantics

| State | Result |
|---|---|
| Analysing + cancel | `Cancelled`; no target/selection change; caches may remain |
| Preview + cancel/Esc | Preview closes; no change |
| Write + cancel | Rollback all captured tiles and layer insertion; no change |
| Document close | Cancel and discard; no commit |
| Reference/target changes mid-analysis | Abort as stale; no apply; do not silently continue with old data |
| Application shutdown | No new disk write; in-memory uncommitted pixels are not promised durable |

The last row matters on Android: the architecture does not claim crash-safe
recovery of an in-flight region operation.

### 7.5 History memory pressure

The existing `UndoStack` may trim old commands when history cannot admit a new
capture. That is preferable to losing the current artwork, but it must not
silently make a region operation unundoable. The compound command:

* reserves history before changing pixels where possible;
* if it cannot, either refuses before the first write or follows the existing
  trimming policy and reports the trimming notice;
* never leaves a half-inserted layer or half-filled selection.

Part 11 verifies this with a constrained history budget.

### 7.6 Redo and caches

Undo/redo restores tiles and bumps revisions. Derived caches invalidate; the
solution cache is not assumed valid. A redo does not re-run intelligent analysis,
so a redo is deterministic and cannot change the artwork if the document has
diverged. If the user edits after undo, the redo branch is cleared according to
existing history rules.

---

## 8. Off-canvas artwork and signed coordinates

### 8.1 Coordinate contract

* Document pixels use signed 64-bit coordinates; x grows right, y grows down.
* Rectangles are half-open `[left, right) × [top, bottom)`.
* Tiles are 64 px for analysis and retain the store's existing tile size for
  painting; tile indices use mathematical floor division, including negatives.
* A tile-local coordinate is computed with positive modulo:

```cpp
tileX = floorDiv(x, tileSize);
localX = floorMod(x, tileSize);
```

* `SelectionMask` already follows this contract and must remain the selection
  output.
* Layer storage origins remain signed and never renumber existing tiles.

### 8.2 Analysis extent

The finite analysis world is:

```
analysis = documentRect ∪ (union of every participating/reference layer storage rect)
```

For target writes, include the target layer storage rect so an off-canvas
destination is not silently clipped. For a fill with `canvasBorder = true`, the
document border is a barrier; fill stops there even if storage extends beyond.
For a fill with `canvasBorder = false`, fill may extend into stored artwork
outside the canvas, bounded by actual boundaries or the finite analysis extent.

This rule replaces:

* `CanvasViewport::applyFillAt`, `applyMagicWandAt` and
  `sampleProtectedRegionAt` rejecting negative or oversized coordinates;
* `RegionCache::pixelAt/edgeAt` returning 0 outside the document;
* `RegionCache::computeTileRevision` and `buildTile` clamping to document
  dimensions;
* `CanvasToolExecutor::buildReferenceSet` providing only document width/height.

### 8.3 Background semantics

Paper/background exists only inside the document rectangle. Outside it, an empty
pixel is transparent. A visible layer may still have stored pixels there, and a
reference policy may include them. This allows an imported oversized image or a
transformed layer to be analysed correctly without pretending the paper extends
to infinity.

### 8.4 Four directions and negative tiles

The design must be symmetrical:

| Direction | Example | Required result |
|---|---|---|
| Left | artwork `[-300, 100)` | Wand at x = -50 selects it; fill stays within its boundary |
| Right | artwork `[docWidth-50, docWidth+300)` | wand/fill works beyond canvas; save/reopen preserves |
| Top | artwork `y = -200` | analysis tile has negative `tileY`; gradients use the correct halo |
| Bottom | artwork below canvas | same, with storage expansion if needed |

Tests must cover all four and not just a `top-left` case.

### 8.5 Applying an off-canvas fill

1. Solve in signed coordinates.
2. If the result extends beyond the target store's current rectangle, request a
   storage expansion. Existing `LayerModel::expandStorage` grows all layers and
   never resamples; it is acceptable but should be expanded only to the union
   needed by the result.
3. Record the expansion as part of the operation's history where the existing
   format supports it; otherwise perform it before the paint transaction and
   treat it as a non-destructive capacity change (no pixels are lost).
4. Write only target tiles; never touch reference tiles.
5. Save v9 with the target's signed origin/extent.

A storage expansion is not a quality change. It must not clip the region to the
old extent. If expansion cannot be allocated, the operation fails atomically.

### 8.6 Viewport and UX

* Selection outlines and previews outside the canvas are drawn by the viewport,
  not clipped by a document-sized QImage.
* Panning to off-canvas artwork works in the same coordinate system as the
  transform tool.
* A small quiet badge states “Outside canvas” when the pointer is off-canvas;
  it is informational, not a warning dialog.
* Canvas border behaviour is a control, so artists can choose between filling
  only the page and cleaning stored artwork beyond it.

### 8.7 Persistence and compatibility

* v8 stores signed origins and extents; v9 adds the `LGRP` extension block for
  folders and reference flags, plus verbatim retention of unknown blocks.
* A v8 file opens with reference off and root group. A v9 file cannot be read
  by an older build; the older build rejects it explicitly rather than
  discarding fields.
* Colour labels and reference status survive save/reopen. Undoing a pixel edit
  does not alter layer metadata; metadata changes are separate actions.
* Reference folders with cycles or missing parents are rejected on load.
* Unknown extension blocks (including their flags) survive load/resave and are
  covered by a round-trip test.

---

## 9. Failure cases and fallbacks

The principle is conservative truthfulness: make no destructive guess and make
no silent quality reduction.

| Case | Behaviour |
|---|---|
| Open contour reaches the analysis edge | `AmbiguousLeak`; no paint in instant mode; a preview may show it and require explicit confirmation |
| Accidental gap within setting | Bridge with uncertainty; report partly enclosed; no full-confidence claim |
| Gap wider than setting | Do not fabricate a wall; region leaks or stops at a real boundary |
| Faint/soft line below sensitivity | Treat as uncertain; preserve pixels at the boundary rather than filling through |
| Boundary is actually transparent | Follow `transparentBoundary`; if off, transparency is not a wall and the leak status is reported |
| Two contours overlap/branch | Preserve boundary uncertainty; do not merge branches silently |
| Selection is empty | No eligible region; no write |
| Selection excludes the seed | Clear “The seed is outside the selection” message; no write |
| Target colour excludes the seed | Clear message naming the target mode; no fill |
| Target is reference | Refuse with “This layer is a reference layer. Turn off reference to edit it.” |
| Target is locked/hidden | Refuse; do not auto-unlock or auto-show |
| No selected target layer | Refuse; do not fall back to a different layer silently |
| Reference policy selects no layers | Refuse with a policy message; do not substitute “all visible” |
| Only hidden layers selected and hidden excluded | No eligible content; explain and offer the include-hidden control |
| Reference folder has a cycle/missing parent | Reject file load; never hang or skip |
| Material tile render fails | Abort analysis with a clear error; do not treat the tile as transparent |
| Dirty/history tile tracking limit reached | Batch the operation. If the underlying store still cannot represent it, abort atomically with a clear report. The region is never shrunk; a tracker limit is treated as an implementation defect to remove, not a quality setting. |
| Memory allocation fails | Abort before writes; preserve document; suggest closing large documents or freeing history |
| Analysis cache full | Evict and recompute; identical result |
| Cancellation | Roll back before commit; no partial fill/erase |
| Stale preview | Invalidate and require recomputation; never paint a stale solution |
| Target changed during preview | Abort and explain; do not auto-retarget |
| Undo history cannot admit the command | Prefer refusing before the first write; if existing trimming applies, report it and keep atomicity |
| Save fails after an operation | The operation remains an in-memory edit; save error is reported separately; no document is replaced |
| Open-region fill with canvas border off | Fill only within finite analysis extent; if the whole known extent would be filled, require confirmation and report leak |
| Off-canvas storage expansion fails | Abort; no partial off-canvas pixels |
| Smart Eraser finds no boundary | Preserve uncertain area and report “No boundary here”; do not erase based on colour alone |
| Smart Eraser stroke crosses a strong contour | Stop at the contour; pixels on the far side are preserved |
| Smart Eraser local evidence is ambiguous | Preserve pixels; show quiet uncertainty; never destructively guess |
| Fill Leftovers surrounding colour inconsistent | Do not invent a blend; offer chosen colour / skip |
| Enclose and Fill finds no enclosed part | Report; no selection or paint |
| Old build opens a v9 file | Explicit version error, no partial load |
| Android low-memory/background | Cancel, release caches, no partial write; architecture only, not a tested platform claim |

What is explicitly forbidden as a fallback:

* raising tolerance until something fills;
* expanding the region mask without boundary evidence;
* shrinking the result to fit a cache/window;
* replacing a failed material/reference layer with transparent;
* silently ignoring a lock/reference flag;
* committing a partial fill because cancellation happened mid-write;
* presenting a confidence percentage as a guarantee.

---

## 10. Testing matrix

### 10.1 Test levels

1. **Pure C++ core tests** (Qt-free where possible): geometry, revisions,
   scanline traversal, BI contours, distance transform, sparse result,
   reference policy resolution.
2. **Document integration tests**: target/reference resolution, apply masks,
   undo, save/reopen, dirty notification.
3. **QML UI tests**: progressive disclosure, null-safe bindings, reference
   chooser, colour label vs reference status, tooltips/accessibility, no stale
   property values.
4. **Parity tests**: identical region solution for wand and fill.
5. **Immutability tests**: snapshot hashes of all reference tiles and every
   reference layer property before/after Smart Eraser and fills.
6. **Format tests**: v8 compatibility, v9 round-trip, group cycles, unknown
   flags, signed extents, truncated/hostile data.
7. **Performance/memory harness**: measured, annotated, not invented.
8. **Windows packaged functional check**: extend the existing packaged smoke
   with region scenarios that run from the extracted ZIP with a clean PATH.

### 10.2 Mandatory regression matrix (20 core scenarios)

Each scenario has a synthetic source where possible and at least one realistic
`.koma` fixture. Assertions include the sparse tile count so a dense regression
is caught even when pixels are correct.

| # | Scenario | Expected |
|---|---|---|
| 1 | Closed line-art box, transparent interior, seed inside | one enclosed part; fill exactly inside; no outside pixel; wand and fill agree |
| 2 | 3 px accidental gap, close gap = 0 | leak/ambiguous; no destructive fill |
| 3 | 3 px accidental gap, close gap = 6 | bridged; status partly enclosed; uncertain fringe preserved; same solution for wand/fill |
| 4 | Deliberate 40 px opening | not bridged; ambiguous leak; no fabricated wall |
| 5 | Anti-aliased 0.3/0.6 alpha line, fill layer below line | no light halo; line pixels bit-for-bit unchanged; edge coverage preserves AA |
| 6 | Anti-aliased line, fill layer above line | fill never paints over reference ink; conservative outer-edge mask |
| 7 | Variable-width line with Stop at darkest/more opaque on | growth stops before crossing the thin part of the line; off mode behaviour is documented and bounded |
| 8 | Narrow 2 px channel, Fill narrow areas on | channel filled only when it is locally enclosed; no leak |
| 9 | Area scaling negative/positive with Round and Rectangle | exact requested radius, correct corner shape; no barrier/coverage mixing |
| 10 | Current-layer reference | only that layer contributes; other visible line art ignored |
| 11 | All-visible references | multi-layer composite boundaries; hidden layer excluded |
| 12 | Multi-layer selected reference | exactly the selected leaves contribute; active layer alone is not the selection |
| 13 | Reference layers | only reference leaves contribute; hidden reference excluded by default; include-hidden option works |
| 14 | Reference folder | descendants contribute; sibling folder excluded; group visibility respected |
| 15 | Colour-label scopes | exact labels contribute; unrelated labels excluded; labels still distinct from reference marker |
| 16 | Exclusions / locked / editing layer | excluded leaves absent from composite; no reference pixel changes |
| 17 | Wand/fill parity | same seed, same controls, same selection → identical canonical coverage tile-for-tile |
| 18 | Off-canvas left | negative x selection/fill; correct contour; save/reopen preserves; no document clamp |
| 19 | Off-canvas right | beyond `docWidth`; cache tiles correct; target storage expanded when needed |
| 20 | Off-canvas top and bottom | negative `tileY` and below-canvas `tileY`; all four directions covered; negative tiles survive save/reopen |

### 10.3 Additional required scenarios

| # | Scenario | Expected |
|---|---|---|
| 21 | Save/reopen v8 → v9 → v8-compatible fields | reference off/root for v8; v9 round-trip preserves reference/group/label/extent; v8 build rejects v9 cleanly |
| 22 | Smart Eraser reference immutability | snapshot every reference tile and property before/after; byte-identical; target layers only |
| 23 | Smart Eraser stroke crossing a line | erases on the start side, stops at the strong contour, preserves AA fringe, one undo |
| 24 | Smart Eraser ambiguous/no boundary | uncertain pixels preserved; no destructive erase; clear status |
| 25 | Enclose and Fill multi-region | all eligible parts inside the lasso, none outside; one undo; preview works |
| 26 | Fill Leftovers | only bounded small holes filled; surrounding colour honoured; open area untouched |
| 27 | Undo/redo/cancel | one logical entry for fill/eraser/selection; cancel during analysis and write leaves no partial data; redo deterministic |
| 28 | History/memory pressure | constrained budget refuses/rolls back atomically; no reference change; report trimming |
| 29 | Material layer reference | material tile callback composited correctly; wand/fill boundary parity |
| 30 | Huge sparse document | 8192² (and larger) region with few tiles; no fixed 2048 cap; total tiles proportional to result, not bbox |
| 31 | Selection as boundary + canvas border | both stop/allow modes correct; off-canvas interaction consistent |
| 32 | Reference policy changes during preview | stale preview invalidated; no paint with old policy |
| 33 | QML progressive disclosure | advanced controls hidden until “More settings”; keyboard focus and touch info accessible; no null-binding warnings |
| 34 | Packaged Windows run | extracted ZIP launches with no Qt on PATH; region smoke opens fixture, runs wand/fill/eraser, verifies report |

### 10.4 Assertions that must not be weakened

* Reference layer pixel snapshots are bit-identical after every region and
  boundary tool.
* Wand/fill canonical coverage is identical, not merely “similar”.
* No target writes occur on cancel or failure.
* No operation changes a selection unless it is a selection tool or the user
  explicitly chose a selection operation.
* Hidden layers are excluded unless explicitly included.
* A reference layer cannot be chosen as a fill/erase target.
* Off-canvas tests exercise all four directions and negative tile indices.
* Cache-hit and cache-bypass runs produce identical output.
* No test uses “increase tolerance” to make a missed-pixel case pass.

### 10.5 CI and packaging

Each of Parts 1–11:

1. builds Release on the existing Windows x64 MSVC/Qt job;
2. runs every `test_*.exe`, including new Qt-free cores;
3. runs QML tests with null-guarded models;
4. publishes `MEASURE` lines as CI notices;
5. deploys the ZIP with `windeployqt`;
6. runs the existing packaged launch and functional verification.

Part 11 extends the packaged functional report with a region script (open
fixture, run parity and eraser checks, report results) so “works in the packaged
app” is an evidence-backed claim, not a build-only claim. Android is not built
or physically verified in this programme; its constraints are covered by
architecture and allocation tests, not by an Android device claim.

---

## 11. Phases and dependencies

The commit order is fixed. Each part is a focused commit (tests, docs and CI
sharing the same part), pushed and green before the next part begins. A part may
contain internal sub-steps, but it must not mix unrelated features.

```
Part 1 Reference/folder metadata
  └─> Part 2 Shared sampling + caches
        ├─> Part 3 Region Intelligence core
        │     ├─> Part 5 Magic Wand
        │     ├─> Part 6 Smart Fill
        │     │     └─> Part 7 Adaptive boundary/halo
        │     ├─> Part 8 Enclose and Fill
        │     └─> Part 10 Fill Leftovers (also needs BI)
        └─> Part 4 Boundary Intelligence core
              ├─> Part 7 Adaptive boundary/halo
              ├─> Part 9 Smart Eraser
              └─> Part 10 Fill Leftovers
                        └─> Part 11 Performance/regression/packaged verification
```

### Part 1 — Reference and layer-label infrastructure

**Status:** implemented in this branch; the Windows MSVC 2022 / Qt 6.8.3
build, all 64 unit-test executables, packaging and smoke checks are green.
Awaiting review. Actual
files: `Layer.{h,cpp}`, `LayerModel.{h,cpp}`, new `LayerGroup.h`, new
`LayerTreeModel.{h,cpp}`, `DocumentFile.{h,cpp}`, `CanvasDocument.h`, every
pixel-editing entry point, `LayersPanel.qml`, `TestLayers`, `TestDocumentFile`,
`TestCanvasViewport`, `TestBrushUi`, and both architecture documents. The
remaining bullets below are the approved scope and are all present.

**Deliverable**

* `Layer::isReference`, reference-aware read-only guards in every edit path;
* `LayerGroup` registry, `Layer::groupId`, visibility/reference inheritance,
  cycle validation;
* `ReferencePolicy`/`ReferenceResolver` data layer (no region use yet);
* multi-row selected-layer resolution;
* `.koma` v9 with reference flags/groups, v8 compatibility;
* Layers panel reference marker, separate colour swatch, folder creation/rename/
  move/reference controls; deleting a non-empty folder moves its children to the
  parent rather than deleting artwork;
* remove the broken `selected_and_below` QML mapping.

**Files**: `src/layers/Layer.*`, `LayerModel.*`, `LayerGroup.h`,
`LayerTreeModel.*`, `ReferencePolicy.*`, `src/files/DocumentFile.*`,
`src/canvas/DocumentExtension.h`, `src/app/CanvasToolExecutor.*`,
`CanvasViewport.*`, `LevelsController.*`, `TransformSession.*`,
`WorkspaceState.*`, Layers panel QML, format and UI tests.

**Acceptance**: metadata round-trip, reference layers cannot be painted even by
a normal brush, v8 fixtures open, v9 rejects cycles, selected multi-layer set is
exact.

**Risk**: largest step. It changes layer metadata and formatting before any
region feature. If reference folders are not approved, this scope must be
reduced and the “reference folders” requirement cannot be claimed.

### Part 2 — Shared sampling and tile-cache services

**Deliverable**

* `CanvasExtent`, per-tile content revisions in both stores;
* `CompositeTileProvider` using `CpuTileCompositor` and material callbacks;
* `AnalysisTileCache` with byte-bounded LRU and cache-bypass path;
* `SparseCoverage`/`SparseBinary`/`EdgeTile` primitives;
* `OperationContext` cancellation/progress;
* `DocumentMemoryBudget::RegionAnalysis` category;
* Qt-free tests for revisions, eviction, cache bypass identity and negative
  tiles.

**Dependencies**: Part 1 for policy/reference data.

**Acceptance**: one changed tile invalidates only overlapping analysis tiles;
cache bypass gives identical descriptors; no full-canvas composite; signed tile
keys work.

### Part 3 — Region Intelligence core

**Deliverable**

* canonical `RegionRequest`/`RegionSolution`/`RegionPart`;
* scanline solver with sparse runs and bitsets;
* barrier construction from BI evidence interface (a stub/fake for early tests);
* target-colour classifier;
* gap bridging endpoint graph, fill-narrow, exact distance scaling modes;
* selection clip/boundary, canvas-border semantics;
* source stamp and solution cache;
* parity contract test between two tool-request builders.

**Dependencies**: Part 2; BI interface for boundary evidence (Part 4 can land
first internally, but commit order keeps Part 3 before 4, so Part 3 uses a
documented boundary-evidence adapter with synthetic tests, then Part 4 supplies
the real implementation).

**Acceptance**: closed enclosure, gap/no-gap, sparse large bbox, negative tiles,
exact scaling, target modes, no 2048 cap.

### Part 4 — Boundary Intelligence core

**Deliverable**

* analysis channels, structure-tensor orientation, multi-scale ridge evidence;
* marching-squares traces/endpoints/branches;
* cross-section profile (fringe, darkest, more opaque);
* `BoundaryField` and local `LocalBoundaryFollower` prototype;
* uncertainty semantics;
* synthetic tests for AA lines, soft lines, gaps, crossings, negative tiles.

**Dependencies**: Part 2; integrates with Part 3 barrier adapter.

**Acceptance**: contour positions stable under translation and tile boundaries;
AA edge profiles match analytic fixtures; ambiguous crossings are uncertain, not
merged.

### Part 5 — Magic Wand

**Deliverable**

* wand controller uses canonical RI request and solution;
* selection conversion, add/subtract/intersect, feather/clip;
* selection undo command;
* off-canvas wand and selection outline;
* parity tests with the Smart Fill request builder (before the user-facing fill
  is switched, the core parity test is already authoritative).

**Dependencies**: Parts 1–4.

**Acceptance**: wand no longer calls conventional fill; all 20 core scenarios
that apply; selected-layer scopes correct; negative selection saved by the
document? Selection is not part of `.koma` yet — if it remains non-persistent,
tests must not claim selection persistence. (Existing selection persistence is
not assumed; this is a separate scope question.)

### Part 6 — Smart Fill

**Deliverable**

* fill controller uses the same canonical request/solution;
* fill target resolution, preview, abort/stale check;
* one-command apply for existing layer and new layer;
* conventional fill reimplemented through the same region engine with its
  defaults (no second algorithm);
* verification that fill target/reference cannot be a reference layer.

**Dependencies**: Parts 1–5.

**Acceptance**: parity is exact; one logical undo; preview safe; no initial
dense matrix; no target writes on cancellation; halo stage may be conservative
until Part 7.

### Part 7 — Adaptive boundary and halo handling

**Deliverable**

* edge-growth/stop-at-darkest/more-opaque/edge coverage/gradient similarity/
  transparent boundary/local region recovery;
* z-aware under/over fill rule;
* edge application tiles and AA preservation;
* halo/stray-pixel fixtures;
* UI “More settings” exposure for these controls.

**Dependencies**: Parts 3, 4, 6.

**Acceptance**: no halo at AA edges; reference pixels unchanged; uncertain
fringe preserved; growth cannot cross a dark ridge; no destructive retry.

### Part 8 — Enclose and Fill

**Deliverable**

* enclose path capture (freehand and shape variants supported by the existing
  selection infrastructure);
* multi-part request and preview;
* target-colour filters and multi-region application;
* one compound undo;
* UI with progressive disclosure.

**Dependencies**: Parts 3, 6, 7.

**Acceptance**: all enclosed eligible parts inside the path; none outside;
open/ambiguous parts reported; no flatten; one undo.

### Part 9 — Smart Eraser

**Deliverable**

* replace the click-to-lock protected-region behaviour with local boundary
  following;
* per-stroke contour tracks, one-way stop, fringe weights, uncertainty
  preservation;
* multi-target-layer support via existing vector stroke;
* reference-immutability tests (byte-for-byte);
* UI rename and quiet status.

**Dependencies**: Part 4; Parts 1–2 for reference and tile providers.

**Acceptance**: no flood fill path; reference layers unchanged; only target
layers; one logical undo; ambiguous boundaries preserve; edge sensitivity
works.

### Part 10 — Fill Leftovers

**Deliverable**

* local hole detection and surrounding colour analysis;
* stroke integration, one undo, optional fill-colour mode;
* no global fill and no large open-area fill;
* UI under fill tools with a clear “leftover” explanation.

**Dependencies**: Parts 3, 4, 7; Part 9 for the local stroke infrastructure (or a
shared local-stroke service extracted in Part 9).

**Acceptance**: small gaps filled, open areas untouched, line/fringe preserved,
reference unchanged.

### Part 11 — Performance, regression and packaged verification

**Deliverable**

* deterministic benchmark harness and measured baseline;
* full 20 + additional scenario matrix;
* QML accessibility/touch validation;
* Windows CI green with all tests;
* packaged ZIP functional region verification;
* final documentation with measured numbers, known limitations and explicit
  Android status;
* no unrelated features (mesh warp remains out of scope).

**Dependencies**: Parts 1–10.

**Acceptance**: all tests green on Windows x64; packaged smoke and functional
report include region scenarios; measured memory/CPU published; no invented
claims; no silent quality fallback discovered in review.

---

## 12. Approval checklist and unresolved decisions

The following choices need explicit review before Part 1 begins:

1. **Reference folders prerequisite.** Approve adding the persistent group
   registry and `.koma` v9 in Part 1. Without it, “reference folders” cannot be
   promised honestly. The design deliberately keeps paint order flat and does
   not add group clipping/blending.
2. **Replace, not extend, the current region internals.** Approve the new sparse
   core and retirement of the dense window/`RegionResult` as the tool path.
3. **File format bump.** Approve v9 and the rule that older builds reject v9
   rather than ignore reference/group data.
4. **Selection undo.** Approve adding a compact selection history command so a
   wand action is undoable. If not approved, the UI must state that wand
   selection is outside undo; the recommended choice is to add it.
5. **Smart Eraser replacement.** Approve retiring the click-to-lock
   “Boundary-Aware Cleanup” HUD when Part 9 lands, rather than maintaining two
   conceptually different cleanup tools.
6. **Execution model.** Approve cooperative document-thread time slicing with
   cancellation for this programme, leaving immutable-snapshot worker execution
   as a later optimisation rather than a correctness dependency.
7. **Open-region policy.** Approve that with “Refer to canvas border” off, fill
   may extend into stored artwork up to the finite analysis extent, and an
   entire-known-extent fill requires confirmation rather than silently filling
   the world.
8. **Reference read-only breadth.** Approve that reference layers are read-only
   for all edit paths (brush, eraser, fill, transform, clear), not only for the
   new tools. A reference layer must be explicitly unreferenced before editing.

If these are approved, Part 1 proceeds in the fixed order above. If any is
rejected, the affected promise is removed from the design rather than
implemented as a hidden approximation.

---

## 13. Sources consulted

Official product documentation used for the comparison (fetched during Part 0):

* CLIP STUDIO PAINT — Fill Tool:  
  <https://help.clip-studio.com/en-us/manual_en/420_fill/Fill_Tool.htm>
* CLIP STUDIO PAINT — Advanced Fill:  
  <https://help.clip-studio.com/en-us/manual_en/420_fill/Advanced_Fill.htm>
* CLIP STUDIO PAINT — Reference settings:  
  <https://help.clip-studio.com/en-us/manual_en/810_subtools/R.htm>
* CLIP STUDIO PAINT — Reference layers:  
  <https://help.clip-studio.com/en-us/manual_en/180_layers/Reference_layers.htm>
* CLIP STUDIO PAINT — Remove Dust / Fill leftover:  
  <https://help.clip-studio.com/en-us/manual_en/390_filters/Remove_Dust_Tool.htm>
* Krita — Fill Tool:  
  <https://docs.krita.org/en/reference_manual/tools/fill.html>
* Krita — Contiguous Selection Tool:  
  <https://docs.krita.org/en/reference_manual/tools/contiguous_select.html>
* Krita — Similar Color Selection Tool:  
  <https://docs.krita.org/en/reference_manual/tools/similar_select.html>
* Krita — Enclose and Fill Tool:  
  <https://docs.krita.org/en/reference_manual/tools/enclose_and_fill.html>
* Adobe Photoshop — Magic Wand tool:  
  <https://helpx.adobe.com/photoshop/using/tool-techniques/magic-wand-tool.html>
* Adobe Photoshop — Magic Eraser (colour-based, contiguous/sample-all-layers):  
  <https://helpx.adobe.com/ie/photoshop/desktop/repair-retouch/clean-restore-images/change-similar-pixels-with-the-magic-eraser-tool.html>

Efficient image-processing approaches used in this design are standard local
algorithms: scanline flood traversal, sparse run/tile bitsets, Sobel and
structure-tensor gradients, marching-squares contour extraction, hysteresis
thresholding, exact Euclidean distance transform, connected-component labelling
and bounded LRU caching. They are implemented locally and require no model,
network service or permanent flattened image.

---

## 14. Definition of done for this programme

After Part 11, all of the following must be true and tested:

* Magic Wand and Smart Fill return identical canonical regions for identical
  controls and seeds.
* The region core has no dense window, no 1024 px cap, no full-canvas duplicate
  and no arbitrary region pixel limit.
* Reference layers and reference folders work; reference pixels are proven
  bit-for-bit unchanged by every region/boundary tool.
* Colour labels and reference status are visibly and semantically distinct.
* Magic Wand, Smart Fill, Enclose and Fill, Smart Eraser and Fill Leftovers all
  operate correctly off-canvas in all four directions.
* Smart Eraser follows local boundaries, does not reverse-flood a region, honors
  ambiguous pixels, preserves AA edges, touches only selected target layers and
  produces one undo per stroke.
* Fill halo and stray-pixel fixtures pass without a tolerance workaround.
* Cancellation and failure leave no partial pixels or half-inserted layers.
* `.koma` v9 round-trips reference/group metadata; v8 remains readable.
* Tests cover the 20 core scenarios and the additional required cases.
* Windows x64 CI is green, including packaged functional verification.
* Measured memory/CPU numbers are published; no invented performance claim
  remains.
* Android readiness is architectural and explicitly unverified on hardware.

Until that evidence exists, this document is a contract, not a claim of
completion.
