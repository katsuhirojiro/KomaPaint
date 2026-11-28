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
2. `ImageImportService` decodes on a single worker thread using `QImageReader`
   (`autoTransform` and content-based format detection enabled). Multiple files
   are processed in the order they were dropped, so the resulting layer order is
   predictable.
3. The decoded image is converted to straight RGBA8. An oversized image is
   decoded at the fitted size where the Qt image plugin supports it.
4. On the GUI thread the prepared pixels are written through
   `SparseTileStore::beginTileEdit()` / `endTileEdit()` into a detached
   `Layer`. Premultiplied ARGB is stored, so alpha survives save/reopen and
   compositing.
5. The layer is inserted above the active layer and recorded with
   `UndoStack::recordLayerInsertion()`. Undo detaches it without deleting its
   pixels; redo re-adopts the same layer. That is why a single undo of an import
   removes the whole imported layer rather than clearing it pixel by pixel.

## Placement

* An image that fits inside the document is placed 1:1 and centred. A canvas
  drop uses the drop point as the image centre and clamps the image fully inside
  the canvas, so dropping near an edge does not crop it by accident.
* An image larger than the document is scaled down with smooth filtering and
  centred; the complete image is retained rather than cropped. The success toast
  says that the image was scaled to fit. This is a deliberate trade-off: a
  document-sized layer cannot store pixels outside the canvas.
* Opening an image as a separate document preserves its dimensions exactly.
  Images larger than `CanvasDocument::MaxDimension` (32768 pixels per side)
  cannot become a document and are rejected before decoding.

## Safety and formats

* Formats are whatever the deployed Qt build can decode: normally PNG, JPEG,
  BMP, GIF, WebP and TIFF. The UI and error messages read the real
  `QImageReader::supportedImageFormats()` list; a missing plugin is an honest
  error rather than a false success.
* Corrupt files, missing files and unreadable files are rejected before any
  document or history change. There is no decode-time file-size quota; genuine
  allocation failure is caught and reported.
* The source file is only read. Import never writes to it and never replaces a
  document.
* Decoding runs off the GUI thread. Tile application still runs on the GUI
  thread because the document memory budget is document-thread state; large
  imports therefore decode asynchronously but can still spend time transferring
  pixels into tiles.

## Verification

* `test_image_import` covers pixels, alpha, placement, layer insertion,
  undo/redo, save/reopen, multiple files, Levels, Brush Tip extraction, common
  decoders, and corrupt files.
* `test_image_import_ui` loads the real `MainWindow.qml` and sends synthetic
  drag-enter/drop events to the canvas and to the window background.
* The Windows package verification (`KOMAPAINT_VERIFY_PACKAGED`) imports a real
  PNG in the extracted package, checks its pixels and undo/redo, and reports the
  decoders present in that packaged Qt.
