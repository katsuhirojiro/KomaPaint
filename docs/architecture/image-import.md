# Image import and drag-and-drop

KomaPaint separates two operations that are easy to confuse:

| Gesture | Result |
| --- | --- |
| **File → Open…**, or dropping a file on the window background when no illustration is open | A new, independent illustration document. The source image is never written to. Saving uses **Save As** and writes a `.koma` file. |
| **File → Import → Image…**, or dropping an image on the canvas | A new raster layer in the current illustration. Existing layers are untouched. Undo removes the imported layer; redo restores it. |

Dropping on the canvas with no illustration open creates a new illustration, because there is no current layer stack to import into.

## Pipeline

1. `WorkspaceState::importImageFiles()` / `openImageFilesAsDocuments()` validate the
   path and queue the file in `ImageImportService`.
2. `ImageImportService` decodes one file at a time on a single worker thread
   using `QImageReader` (`autoTransform` and content-based format detection
   enabled). The next file is decoded only after the previous image has been
   placed, so a multi-file drop cannot hold two full-resolution images at once.
   Files are processed in the order they were dropped, so the resulting layer
   order is predictable.
3. The decoder's native 8-bit layout (ARGB32, RGB32, RGBA8888/RGBX8888,
   RGB888/BGR888, grayscale, indexed or alpha) is consumed directly at its
   **original** resolution. Only unusual layouts take a conversion fallback.
   KomaPaint never resamples an import just because the image is larger than
   the document canvas.
4. On the GUI thread the prepared pixels are written through
   `SparseTileStore::beginTileEdit()` / `endTileEdit()` into a detached
   `Layer`. Premultiplied ARGB is stored, so alpha survives save/reopen and
   compositing.
5. The layer is inserted above the active layer and recorded with
   `UndoStack::recordLayerInsertion()`. Undo detaches it without deleting its
   pixels; redo re-adopts the same layer. That is why a single undo of an import
   removes the whole imported layer rather than clearing it pixel by pixel.

## Placement and resolution

* An image that fits inside the document is placed 1:1 and centred. A canvas
  drop uses the drop point as the image centre and clamps the image fully inside
  the canvas, so dropping near an edge does not crop it by accident.
* An image larger than the document is **not** scaled. Every layer in the
  document grows a common *storage rectangle* to include the full image, while
  the document canvas (`CanvasDocument::size()`) and the view remain unchanged.
  The import is placed at the canvas origin along the oversized axis (or
  centred when that axis fits). The success toast states that the layer keeps
  its original resolution and extends beyond the canvas.
* The storage rectangle is what the tile stores, compositor and `.koma` v7 file
  use. It is not the canvas: the viewport paints only the canvas rectangle, so
  overflowing pixels are retained and saved but are not currently reachable by
  painting or transform tools. The artist can later crop, resize or transform
  the document deliberately; KomaPaint does not throw the source pixels away
  on import.
* Opening an image as a separate document preserves its dimensions exactly.
  Images larger than `CanvasDocument::MaxDimension` (32768 pixels per side)
  cannot become a standalone document and are rejected with an explanation;
  importing into an existing illustration has no such canvas limit and keeps
  the original resolution.

## Safety and formats

* Formats are whatever the deployed Qt build can decode: normally PNG, JPEG,
  BMP, GIF, WebP and TIFF. The UI and error messages read the real
  `QImageReader::supportedImageFormats()` list; a missing plugin is an honest
  error rather than a false success.
* Corrupt files, missing files and unreadable files are rejected before any
  document or history change. There is no decode-time file-size quota, no fixed
  per-layer pixel ceiling and no automatic downscaling; the shared
  `DocumentMemoryBudget`, the system's available memory and genuine allocation
  failure decide admission. An 8193 x 8193 opaque import (1089 sparse tiles,
  about 272 MiB of pixels) is covered by both the unit test and the packaged
  self-test.
* The source file is only read. Import never writes to it and never replaces a
  document.
* Decoding runs off the GUI thread. Tile application still runs on the GUI
  thread because the document memory budget is document-thread state; large
  imports therefore decode asynchronously but can still spend time transferring
  pixels into tiles.

## Verification

* `test_image_import` covers pixels, alpha, placement, layer insertion,
  undo/redo, save/reopen, multiple files, Levels, Brush Tip extraction, common
  decoders, corrupt files, and that an oversized import keeps every source
  pixel at original resolution without changing the canvas.
* `test_image_import_ui` loads the real `MainWindow.qml` and sends synthetic
  drag-enter/drop events to the canvas and to the window background.
* The Windows package verification (`KOMAPAINT_VERIFY_PACKAGED`) imports a real
  PNG in the extracted package, checks its pixels and undo/redo, imports a
  200 x 150 PNG into a 128 x 128 canvas and checks that the off-canvas source
  pixels are still present, then streams an 8193 x 8193 BMP and checks all 1089
  sparse tiles, corner pixels and undo/redo. It also reports the decoders in
  that packaged Qt.
