# KomaPaint unified native format (`.koma`)

This document specifies the on-disk format used by *Save* / *Open*. The
implementation lives in `src/files/DocumentFile.{h,cpp}` and is covered by
`tests/unit/TestDocumentFile.cpp`.

`.koma` is KomaPaint's **single unified native project format**. Today it
carries individual illustrations; the container is deliberately designed so
future KomaPaint versions can additionally carry individual comic pages,
multi-page comic projects and shared assets/resources — without breaking
existing files and without inventing a competing extension.

Design goals, in order:

1. **Never lose artwork.** Saves are atomic; a failed save leaves the
   previous file byte-for-byte identical. A failed or corrupted open never
   touches the live document.
2. **No lock-in to implementation details.** The format does not store the
   tile size, the tile-allocation strategy, or any in-memory layout detail.
   Artwork is stored as document-space rectangles of premultiplied pixels;
   the loader re-tiles them into whatever tile geometry the running build
   uses.
3. **Strict, predictable validation.** A file that fails any check is
   rejected before any document is constructed. Unknown or reserved data is
   never skipped or discarded — so a newer file is never silently
   "understood" by an older build and never corrupted by a re-save.
4. **Versioned and extensible.** The container version is an explicit
   field; unknown versions are rejected, never guessed at. The container is
   a project envelope: a header, one or more typed document payloads, an
   (currently empty) shared asset section and an end-of-file checksum.

## Versions at a glance

| Version | Status | Description |
| ------- | ------ | ----------- |
| 1 | legacy, read-only | Flat illustration layout: magic + version + illustration body + CRC. Written by KomaPaint ≤ the format milestone. |
| 2 | read/write | Unified project envelope: magic + version + one typed document + asset section + CRC. Used when all layers have default blend and label. |
| 3 | read/write | Same envelope, with per-layer blend mode and colour label bytes. Required when either value is non-default. |
| 4 | read/write | Adds a per-layer sparse material composition table and material-pixel records (six per-cell values). |
| 5 | read/write | Adds persistent drying and settling state to material-pixel records (eight per-cell values). Written when material-painted content exists. |
| 6 | read/write | Adds the document substrate profile at the end of the illustration payload. Written when custom surface settings or material content exists. |
| 7 | read/write | Adds per-layer storage width/height before the tile-rectangle count. Written when any layer storage is larger than the document canvas, so a full-resolution import is not resampled or clipped. |
| 8 | read/write | Adds the signed per-layer storage origin after width/height. Tile-rectangle and material-pixel coordinates are signed, so artwork may extend left and above the canvas as well as right and below. Written whenever any layer origin is non-zero. |
| 9 | read/write | Adds an extension section after the shared-asset count. The known `LGRP` block stores nested layer folders and explicit reference-layer flags. Unknown blocks are retained byte-for-byte and written back on save. Written whenever folders, reference layers, or preserved extension data exist. |

**Extension rule.** Only `.koma` is ever used. The extension is purely a
convention for the operating system and the file dialogs — serialization
never inspects or depends on the filename extension. A KomaPaint file is
identified by its magic bytes and container version, not by its name.

## Byte layout (version 2)

All integers are little-endian. All floating-point values are IEEE-754
doubles. Strings are UTF-8 with a `quint32` byte-length prefix.

```
offset  size    field
0       9       magic: "KOMAPAINT"
9       2       container version (quint16) = 2
11      4       document count (quint32), currently must be 1 (max 8)
...     ...     document record(s), in order:
                quint8  document kind (1 = illustration; 2 = comic page,
                        reserved; 3 = comic project, reserved)
                quint64 payload length in bytes (quint64)
                payload bytes          (exactly payload length)
...     4       shared asset count (quint32) — must be 0 in version 2
...     4       CRC-32 (IEEE) of every byte before this field
```

An **illustration document payload** is byte-identical to the version 1
document body:

Offsets within the payload:

```
offset  size    field
0       4       width  (quint32), 1..32768
4       4       height (quint32), 1..32768
8       8       dpi (double), finite, > 0, <= 1 000 000
16      1       transparent background flag (quint8): 0 or 1
17      4       background colour (quint32 ARGB); alpha must be 0xFF
21      4+n     title: quint32 byte length (<= 4096) + UTF-8 bytes
...     4       active layer index (quint32, < layer count)
...     4       layer count (quint32), 1..512
...     ...     per layer, in panel order:
                quint32 name length (<= 1024) + UTF-8 name bytes
                quint8  visible (0/1)
                quint8  locked (0/1)
                double  opacity, finite, 0.0..1.0
                v3+:   quint8 blend mode, quint8 colour label
                v7+:   quint32 storage width, quint32 storage height
                quint32 tile-rectangle count (<= 262144)
                per tile rectangle:
                    quint64 left, quint64 top   (document pixels)
                    quint32 width, quint32 height (1..4096)
                    width*height*4 bytes          premultiplied ARGB,
                                                  little-endian per pixel
```

A tile rectangle is one allocated (non-transparent) internal tile clipped to
the layer storage bounds (which are the document bounds in versions before 7).
Rectangles are never all-zero, never out of bounds, and their pixels satisfy
the premultiplied invariant (`r <= a`, `g <= a`, `b <= a`).

### Version 3 layer metadata

Version 3 uses the version 2 envelope and illustration layout, except that
**each layer** has two `quint8` fields immediately after opacity and before
its rectangle count: blend mode (`0` Normal, `1` Multiply, `2` Screen,
`3` Overlay), then colour label (`0` none, `1..7` palette index). Values
outside these ranges are invalid. Version 1 and 2 layers load as Normal with
no label. A document using either non-default value is written as version 3;
otherwise it is written as version 2. Older builds reject version 3 rather than
silently discarding metadata.

### Version 7 layer extents

Version 7 adds two `quint32` fields per layer immediately before the
tile-rectangle count: the layer's storage width and height. They are at least
the document dimensions. Tile-rectangle bounds and material-pixel coordinates
are validated against this layer extent, not only against the canvas.

Version 8 keeps those fields and adds two `quint64` fields holding the signed
storage origin (`qint64` in memory). Tile rectangles and material pixels are
stored as signed document coordinates, still validated against the layer's
`[origin, origin + extent)` rectangle. A version 7 file loads with origin zero.
KomaPaint writes origins rounded down to a multiple of the 256-pixel tile size,
so a tile buffer's first pixel is the real tile corner; files with an unaligned
origin still load because the loader rounds it down the same way.

All layers in a document written by KomaPaint share one storage rectangle. The
loader normalises a file with mixed rectangles to their union, because the
compositor uses a single tile grid. The canvas dimensions in the document
header remain the artist-visible canvas; storage may extend in any direction
and is never used to silently grow the canvas. On import, KomaPaint grows every
layer's storage to hold an image at original resolution rather than resampling
it.

### Version 9 extension section and layer folders

Version 9 keeps the version 8 illustration payload unchanged. After the
shared-asset count it adds:

```
quint32 extensionCount                 (at most 64)
repeat extensionCount times:
    4 bytes tag                        (ASCII, exactly four bytes)
    quint32 flags                      (0 for tags defined here)
    quint64 payloadLength
    payloadLength bytes
```

The known tag `LGRP` payload is:

```
quint32 groupCount
repeat groupCount times:
    quint64 id                         (non-zero, unique)
    quint64 parentId                   (0 = root)
    quint32 order                      (sibling order for empty folders)
    quint8  visible                    (0 or 1)
    quint8  reference                  (0 or 1)
    UTF-8 name                         (quint32 byte length + bytes)
quint32 layerCount                     (must equal the payload layer count)
repeat layerCount times:
    quint64 groupId                    (0 = root)
    quint8  explicitReference          (0 or 1)
```

Folder ids and parent links are validated (unique, existing parent, no
cycles) before the document is built. A folder's layers must occupy one
contiguous block of flat layer rows; a file that interleaves a folder's layers
with unrelated layers is rejected. Nested depth and folder count are limited
only by the file-size and extension-count bounds, not by a fixed UI depth.
Deleting a folder reparents its children; it never deletes artwork. A
reference folder makes every descendant effectively read-only without
changing each layer's explicit reference flag.

A second `LGRP` block, or an `LGRP` block with non-zero `flags`, is rejected as
corrupt rather than merged. Unknown extension blocks are preserved exactly,
including `flags` and payload, and written after the regenerated `LGRP` block. Opening and resaving a newer
file therefore cannot discard data this build does not understand. Version 8
files have no extension section and load exactly as before.

### Version 4 material data

Version 4 retains the version 3 envelope, layer metadata and digital ARGB
rectangles. After each layer's digital rectangles it stores a composition table
and a sparse list of material pixels. Version 5 retains this layout and extends
each pixel record with two floats for material lifecycle state. Digital pixels and material cells remain
separate document planes: RGB is never used to reconstruct a paint composition.

The per-layer material records are independent of in-memory tile size:

```
quint64 composition count (includes empty sentinel at ID 0)
per composition, in stable local ID order:
    UTF-8 medium ID
    quint64 pigment component count
    per component:
        UTF-8 pigment ID (empty only for an explicitly unidentified RGB residual)
        quint32 residual ARGB (opaque RGB only for unidentified residuals; zero for named IDs)
        double normalized pigment mass fraction
quint64 material pixel count
per material pixel, sorted by document y then x:
    quint64 document x, quint64 document y
    quint64 composition ID (nonzero, indexing this layer's table)
    v4: six IEEE-754 floats: pigment mass, water, binder, filler, wetness, consistency
    v5: those six floats, then drying progress and settling fraction
```

The material pixel coordinates are document-space integers. Reopening may
retile them using the current build's sparse tile size without changing their
composition. The composition table is immutable during a store lifetime and
shared by cells through IDs. The per-cell values retain distinct pigment, water,
binder and filler quantities plus wetness/consistency; v5 also persists drying
progress and pigment settling so save/open does not reset a wet or dried film.
A v4 cell is loaded with drying inferred as `1 - wetness` and zero settling.
Rendered display pixels are disposable outputs and are not serialized as a
substitute for these records. Versions 1-3 contain no material plane and
migrate losslessly as digital-only layers.

### Version 1 (legacy) layout

```
offset  size    field
0       9       magic: "KOMAPAINT"
9       2       format version (quint16) = 1
11      ...     illustration document payload (as above) starts immediately
...     4       CRC-32 (IEEE) of every byte before this field
```

## Compatibility and migration

* **Opening.** This build reads version 1 through 9 files
  transparently. Version 1 files were produced by earlier KomaPaint builds
  and use the same extension, the same magic and the same illustration
  payload; opening them is lossless and changes nothing on disk.
* **Saving.** Default digital-only layer metadata is written as version 2;
  non-default blend or label metadata requires version 3; material-painted
  content requires version 5; a layer storage extent larger than the canvas
  requires version 7; folders, reference layers or preserved extension blocks
  require version 9. Saving an older file migrates it to the required
  version **in place** —
  the file is never renamed or left in a half-written state (see *Save
  safety* below), and the artwork round-trips exactly.
* **No competing extensions.** There is no legacy/temporary extension to
  support: `.koma` has been the only native extension since the first
  persisted build. Older files are the version 1 files described here.
* **Unknown versions.** A file with a version other than 1 through 9 is
  rejected with a clear error before any construction happens. A file that
  uses reserved document kinds (comic page / comic project) or declares a
  non-empty shared asset section is rejected as *"uses features this
  version of KomaPaint does not support yet"* — never silently partially
  loaded, so an illustration-only build cannot destroy a newer project file
  on re-save.
* **Multiple documents.** Version 2 files declaring more than one document
  (i.e. multi-page comic projects) are rejected with *"multi-document
  projects are not supported yet"*. The envelope accommodates them; this
  milestone does not implement them.

Serialization never depends on the filename extension, so renaming a
`.koma` file does not corrupt it, and opening is driven by content, not by
the name in the file dialog.

## Save safety

`DocumentFile::save` first serializes the whole project in memory; any
failure there means the destination is never opened. Values that cannot be
represented or read back (including overlong or invalid-Unicode names and
out-of-range layer counts) fail the save rather than being silently truncated. It then writes to a
temporary file in the destination directory (`QSaveFile`, direct-write
fallback disabled), flushes and closes it, and only then atomically
replaces the target. If any step fails, the target file is never opened
for writing, so the previous save — or the original file — survives a
disk-full or interrupted save.

## Open safety

`DocumentFile::open` reads the whole file, checks the CRC-32 **before**
parsing, fully validates the envelope (document count, kinds, payload
lengths, asset section) and then every field and every pixel of the
illustration payload(s), and only then builds a detached `CanvasDocument`
(re-tiling rectangles onto the current tile geometry). The new document is
swapped in by the workspace only on complete success. Any failure deletes
the detached document and reports a user-readable error; the live
document, its tiles and its history are untouched.

Validated limits: file <= 2 GiB, 1..8 documents declared (exactly 1
accepted), 1..512 layers per illustration, <= 262144 rectangles per layer,
rectangles inside the document, tile allocation admitted by the shared
`DocumentMemoryBudget` and the real allocation (there is no fixed
per-layer pixel ceiling; a store's optional pixel budget is unlimited by
default), opacity in [0,1], DPI finite and positive, UTF-8 strings
well-formed and length-capped, background alpha opaque, payload lengths
exact, no trailing bytes, checksum first.

## Future direction (not implemented)

The version 2 envelope reserves:

* **Document kinds 2 and 3** for comic pages and comic projects.
* **Multiple documents per file** for multi-page projects.
* **A shared asset section** (count > 0) for resources shared across pages
  or illustrations.

None of these exist yet. When implemented, they will appear under a new
container version (or an explicitly extended version 2 rule), and this
build will keep opening version 1 and version 2 illustration files
unchanged. Comic layouts, timelines, animation and publishing workflows
are out of scope for the current milestone.

## What is intentionally absent

* Comic pages, multi-page projects and shared assets (reserved only).
* Layer folders are persisted through the version 9 `LGRP` extension block,
  not by changing the version 8 layer record layout.
* Undo history (never serialized).
* Layer selection state is kept (`active layer index`); masks and groups do
  not exist yet and therefore cannot appear.
* Thumbnails, previews and workspace/recovery metadata are not stored in the
  project file. Recovery snapshots are managed separately by the workspace.
