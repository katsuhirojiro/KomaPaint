# Transform system: audit and design

Status: phase 1 (audit and design). The implementation is split into the phases
listed at the end; this document is the contract they follow.

The transform system is application-wide. It is not an import helper: the same
model transforms an imported raster, a painted raster layer, or the pixels
covered by a selection. The user interface stays deliberately quiet — a thin
neutral boundary, near-white handles and one pivot marker over the artwork.

## Why a separate module

`docs/architecture/adjustments.md` already draws the line between colour and
geometry: adjustments change channel values in place, transforms decide where
pixels land and therefore need resampling, matrices and a preview that is
different from the committed pixels.

The transform core therefore lives in `src/transform/` and is pure C++ (no Qt,
no document, no tiles). It owns only:

* an invertible affine matrix,
* the user-editable parameters (translation, scale, rotation, pivot),
* the oriented bounding box and its handle positions,
* drag mathematics for move, edge scale, corner scale, proportional scale,
  rotation and pivot movement.

Everything that touches documents, layers, tiles, selections, undo or QML lives
above it in `src/app/TransformSession.*` and `src/app/CanvasViewport.*`.
There is one transform model shared by every content type; there is no second
engine for imported images and no per-layer copy.

## Existing code audited

### Viewport coordinates

`CanvasViewport` keeps a single invertible view transform:

* document pixel origin is top-left, x right, y down; rectangles are
  half-open `[left, right) × [top, bottom)`;
* `m_origin` is the document origin in view pixels, `m_zoom` is a percentage
  (`scale = zoom / 100`), `m_viewRotation` rotates the whole view around the
  viewport centre;
* `documentToViewport(x, y)` and `viewportToDocument(x, y)` are the only
  conversions used by input, overlays and the compositor. They are exact
  inverses, including at view rotation and fractional zoom.

The transform overlay must draw and hit-test in **view pixels**, then convert
to document pixels through these functions. Handles and hit radii are constant
in screen pixels, so they stay usable at 6 % and 6400 % zoom.

### Frame rendering and dirty regions

`CanvasViewport::refreshNow()` composes only the dirty view rectangle, requests
only the visible tiles from `CpuTileCompositor`, and honours each layer's
`DirtyTileTracker`. There is no full-document recomposition and no
document-sized QML image. `paintOverlays()` draws guides afterwards in document
space with the same view transform. That is the right place for the transform
boundary and handles: they are view decoration, never artwork.

The frame is currently clipped to the document rectangle. Pixels outside the
document are stored (`.koma` v7 per-layer storage extents) but not painted, so an
imported oversized image is invisible and unreachable outside the canvas. This
is a known limitation of the import cycle and phase 4 fixes it without changing
the document size.

### Layer and tile storage geometry

* `Layer` owns a `SparseTileStore` (`src/canvas/SparseTileStore.*`) and a
  `material::MaterialTileStore`.
* Tiles are 256 × 256 premultiplied ARGB by default, stored sparsely; a missing
  tile is transparent. Storage is document-sized in the normal case.
* `LayerModel::expandStorage(QSize)` grows **all** layers and both stores
  together, because `CpuTileCompositor` requires identical geometry for every
  contributing layer. It only grows to the right and bottom; it never moves a
  pixel and never shrinks.
* Image import uses this to keep an image at original resolution in a layer
  larger than the document (see `docs/architecture/image-import.md`).
* Negative storage coordinates have no representation yet. This is the one
  structural limitation the transform system must face explicitly; it is
  addressed in phase 4, not hidden behind clipping.

### Selection

`region::SelectionMask` is a sparse, document-sized 8-bit coverage mask in
64 × 64 tiles. It supports feathered coverage, snapshots and restore. A
selection is not a layer and carries no pixels.

Transform rules derived from that:

* a transform of the selection captures pixels on the **active layer** only;
* coverage multiplies the captured alpha, so a feathered selection moves a
  feathered contribution and leaves the unselected part behind;
* after commit the selection mask follows the transformed coverage (sampled
  through the inverse matrix), so later operations apply at the new place;
* pixels outside the selection are never touched;
* selection history is a separate snapshot stack from pixel history in the
  current code base. Phase 5 makes the combined transform a single visible
  undo step; phase 2–3 must not pretend it already is.

### Undo and redo

`UndoStack::beginStroke(layer, label)` captures each touched tile once, before
its first write, and `commitStroke()` stores before/after states as one
command. It also holds a memory budget and can compact history. That is exactly
the unit a committed transform needs: **one command, one label, one undo.**

A preview must not enter this history. The design therefore separates preview
from commit:

1. capture source tiles and pixels;
2. clear the source contribution on the layer (no history transaction);
3. draw the preview from the captured source through the current matrix;
4. on cancel restore the captured tiles exactly;
5. on commit restore the captured tiles first, expand storage, start one
   `beginStroke`, perform clear + destination write, and `commitStroke`.

Restoring before commit is deliberate: it guarantees the undo command captures
the true original tiles and that a failed commit leaves either the original or
the transaction rollback state, never a half-applied preview.

### Project serialization

`DocumentFile` writes layer order, metadata, per-layer storage extents and sparse
tiles. A committed transform is ordinary layer pixels; it needs no new file
format version. Saved results therefore survive save/reopen through the existing
v7 path. The source pixels of an imported file are never rewritten.

### Existing transform code

`CanvasToolExecutor::moveOrTransform()` already moves/scales/rotates pixels
around the source centre and moves the selection mask with them. It is
canvas-clamped, has a 4096² source cap, cannot rotate around a pivot, cannot
flip, and has no preview. It remains as the implementation of the simple Move
tool only. The new transform tool does not call it, and no second copy of that
code is introduced.

`ui/workspaces/MainWindow.qml` binds `tool.transform` and the help text still
said transform was unimplemented. The text is corrected in phase 2. There was no
box, handle, pivot, numeric field, preview or transform undo command before this
work.

## Design

### Shared model

`transform::TransformState`:

```
source bounds (x, y, width, height)
pivot (document pixels, default source centre)
translation (dx, dy)
scale (sx, sy; negative values are flips)
rotation (degrees, clockwise on screen)
```

The matrix is

```
M = T(translation) · T(pivot) · R(rotation) · S(scale) · T(-pivot)
```

so scale and rotation happen around the pivot, and translation moves the
result. `M` is invertible for every non-zero scale. Moving the pivot keeps the
current mapping fixed by adjusting the translation; rotation and scale then use
the new origin.

The oriented box is the image of the source rectangle. Handles are its four
corners, four edge midpoints, one rotation handle above the top edge and the
pivot marker. Corner scale uses the opposite corner as a fixed anchor and the
two rotated local axes, so it behaves correctly at any rotation. Shift makes a
corner drag proportional. Edge drags change one axis. Rotation snaps to 15°
with Shift. Hit-testing is in view pixels with a larger radius for touch.

### Preview

The captured source is one premultiplied `QImage` of the content bounds, with
selection coverage folded into alpha. The viewport draws that image through the
Qt transform of the matrix. No destination buffer is allocated and no pixel is
resampled twice: every frame samples the **original** capture. This is why
dragging a corner back and forth cannot degrade the artwork.

The source contribution is cleared from the layer once at preview start, so the
artist sees the object move instead of a duplicate; the unselected remainder of
a feathered selection stays. Cancel restores the captured tiles. The preview
path never begins a history command.

### Commit

`TransformSession::commit()`:

1. compute integer destination bounds from the mapped corners (outward rounded);
2. reject a destination that would need negative storage (phase 2–3 limitation,
   explicit error, no silent crop);
3. restore the captured source tiles;
4. expand the layer storage right/bottom if the destination needs it;
5. begin one undo transaction;
6. clear the source contribution and write the transformed capture tile by
   tile, source-over, into the destination;
7. commit the transaction;
8. transform the selection coverage within the document.

Destination tiles are rendered one at a time into a tile-sized premultiplied
image; the full destination is never allocated. Failure at any step rolls the
transaction back and leaves the original pixels.

### Off-canvas

Phase 4 extends the viewport's frame to the union of the document and the
per-layer storage extent. Artwork outside the document is composited over the
desk with a transparent background and drawn **outside** the document rectangle
only; the checkerboard and document background stay inside the document. A thin
neutral outline marks the canvas boundary, which never changes size. The
transform boundary follows the content bounds, not the canvas rectangle.

The structural part is enabling positions above/left of the document origin.
Storage geometry is signed, and one representation is shared by rendering,
painting, save/reopen and transform commit — it is not bolted onto the
transform tool only.

The selection mask now has the same signed domain. Its addressable rectangle
tracks the union of layer storage (grown only, never resampled), so rectangle,
lasso, ellipse and polygon selections work on artwork outside the canvas and the
marching ants follow the actual selected content. Brush strokes clip to layer
storage, not the document rectangle, so existing off-canvas pixels can be
painted over. The canvas boundary is always drawn, whether or not artwork
overflows it, so the document edge stays unambiguous at every pan position.

### Interaction contract

| Input | Result |
| --- | --- |
| drag inside the box | move |
| drag a corner | free scale; Shift proportional |
| drag an edge | scale one axis |
| drag the rotation handle | rotate around pivot; Shift snaps 15° |
| drag the pivot marker | move the rotation/scale origin; artwork stays put |
| Escape | cancel, restore exactly |
| Enter | commit |
| click outside the box | commit, predictably |
| switch tool while previewing | commit; choosing another tool is not a silent discard |
| two-finger pan/pinch | navigation, never a transform |
| middle-drag / hand tool | navigation, never a transform |

Mouse, pen and touch share the same hit test. Touch radii are larger; corner and
edge cursors are the standard resize cursors, rotation and pivot use explicit
neutral cursors. Nothing starts a transform on hover, on proximity or while
navigating.

### UI

On the canvas: only the boundary, eight small round near-white handles, one
rotation handle and a pivot marker. Boundary `#96A0AB` (light grey-blue), 1 px;
handle fill near-white with a dark 1 px outline; no accent colour, no labels, no
floating menu, no toolbar over the artwork.

Numeric controls (position, size, rotation, flips, reset, confirm, cancel) live
in the existing Tool Properties dock panel when the transform tool is active —
not on the canvas. They are optional; the canvas gesture is complete without
them.

## Delivery phases

1. **Audit and design** — this document.
2. **Core** — `src/transform/` maths, source capture, preview clearing, box,
   handles, move/scale/rotate, commit, undo, Escape/Enter, mouse/pen/touch.
3. **Pivot, flips, numeric** — pivot drag, H/V flip, numeric position/size/
   rotation, reset, proportional modifier, cursor feedback.
4. **Off-canvas** — signed storage origin, overflow rendering in all four
   directions, imported oversized images, file format v8, save/reopen,
   fully-off-canvas moves (complete: signed storage, compositor, viewport,
   persistence and undo are covered by tests; navigation polish follows).
5. **Selection and multi-layer** — feathered selection commits as one undo step,
   selected-layer relative transforms (complete: shared boundary, per-layer
   capture and replay, hidden-layer opt-in, locked/material refusal, save and
   reopen).
6. **Advanced** — skew, perspective, corner distortion, mesh warp; only after
   the core is reliable.
7. **Hardening** — undo/redo/persistence/performance/regression and the human
   test package.

Phase 6 is not started before phases 2–5 are reliable. Every phase has its own
commit and CI run.


## Multi-layer operation

The layer panel's selected set is the transform target. The active row remains
the anchor used by the property panel; every other selected visible raster layer
joins the same `TransformSession`. One source rectangle spans the combined
artwork, one matrix is applied to every layer image, and one destination pass
writes each layer's own tiles. Preview clears each captured contribution and
draws the captured images bottom-to-top through the matrix; the layers are only
modified on commit.

`UndoStack::beginStroke(std::vector<Layer*>, label)` records one command with a
per-tile owner. Commit, cancel, undo and redo address each layer's own store, so
a multi-layer transform is a single logical history step. The single-layer path
keeps its allocation-free rollback and replay behaviour; multi-layer capture
reserves all history vectors before publishing snapshots, and hidden selected
layers are simply not captured unless the artist enables *Include hidden
layers*.

Unsupported participants are refused with an explanation: locked layers stop
the operation before any pixel changes, and layers containing realistic paint
are left untouched because the raster transform cannot preserve their material
data. Empty selected layers cost no artwork and are harmless. No layer count or
artwork dimension is capped by the transform itself.
