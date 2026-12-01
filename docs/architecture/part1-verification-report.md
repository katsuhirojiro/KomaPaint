# Part 1 verification report

Date: 2026-11-18 (follow-on verification refresh)
Branch: `arena/64f169fc-komapaint`
Base: `18d4a07` (of `arena/765d9584-komapaint`)
Feature tip before verification: `5a6e360`
Verification fixes: `8b8253a`, `e085276`
Follow-on fixes: `925c91d`, `7b55f67`
Working tree: clean

## CI result

| Item | Result |
|---|---|
| Workflow | Windows Build |
| Run | [46673342090](https://github.com/katsuhirojiro/KomaPaint/actions/runs/46673342090) |
| Head SHA | `7b55f67a150134ffeefec113b5af27b93f832997` |
| Conclusion | **success** |
| Test executables | 64, **0 failures** |
| GUI/package checks | passed (launch, draw/erase/select/fill/undo, save/reopen, image import, raster transform, Brush Studio, deployed ZIP) |
| Packaged import stress | `8193x8193` BMP, 1089 sparse tiles, >256 MiB of pixels: passed |

Relevant executable totals from the run:

| Executable | Passed | Failed |
|---|---:|---:|
| `test_canvas_viewport` | 18 | 0 |
| `test_document_file` | 23 | 0 |
| `test_layers` | 23 | 0 |
| `test_levels_controller` | 8 | 0 |
| `test_transform_session` | 18 | 0 |
| `test_material_document` | 6 | 0 |
| `test_image_import` | 12 | 0 |
| `test_project_workflow` | 6 | 0 |
| `test_undostack` | 22 | 0 |
| `test_workspace_session` | 24 | 0 |
| `test_brush_ui` | 38 | 0 |

All 64 executables passed. The report file itself is a documentation-only follow-up; the implementation verified by the run above is exactly `7b55f67`. The packaged application report includes line 8's `8193x8193` BMP import and 1089 sparse tiles, plus 8b (raster transform) and 8c (Brush Studio).

## Item-by-item result

### 1. Nested folder moves, ordering, visibility and reference inheritance — passed

Existing tests cover nesting, visibility following ancestors, cycle rejection and 200-level depth. Verification added:

- `TestLayers::emptyNestedFolderInsertsInsideAncestorBlock`
- `TestLayers::reorderingNestedFoldersKeepsFlatOrderValid`
- `TestLayers::movingFolderUnderEmptyNestedParentStaysInsideAncestorBlock`

Each test asserts `LayerModel::organizationValid()` after the move. Two real ordering defects were found and fixed (see “Defects fixed”, items 4 and 5): a layer inserted into an empty nested folder could be appended to the end of the document, and a non-empty folder moved under an empty nested parent could be placed outside its ancestor's block. Both produced an order that the save-side contiguity invariant rejects, so the layer/folder could be lost on the next save.

### 2. Non-adjacent multi-layer selection uses exactly the selected reference layers — passed

`TestCanvasViewport::regionReferenceSetUsesExactSelection` now uses five layers with selected rows `{0, 4}` and active row `2`, deliberately leaving the active row out of the selection. It checks the `ReferenceSet` flags and then runs `region::RegionCache::pixelAt()` in both selected and exclude modes:

- selected pixel from row 0 and row 4 is present;
- the active row 2 pixel is absent under “selected layers”;
- under “exclude selected”, only the unselected active row is present.

This test exposed a defect: `RegionEngine` treated the active row as selected in both modes. Fixed in `RegionEngine::layerIncluded`. `CanvasToolExecutor::buildReferenceSet` now falls back to the active row only when the explicit selection is empty.

### 3. `.koma` v9 save/reopen preserves hierarchy, reference flags, visibility and unknown extensions — passed

`TestDocumentFile::v9NestedHierarchyAndReferenceFlagsRoundTrip` (new) saves and reopens:

- an outer folder and a nested inner folder;
- two layers in the inner folder and one root layer;
- an explicit reference flag on the root layer;
- an inherited reference flag from the outer folder;
- an inherited invisible state on the inner folder;
- flat row order.

It then re-saves the reopened document and checks the hierarchy, reference state and visibility again. `TestDocumentFile::v9FoldersReferencesAndUnknownExtensionsRoundTrip` (existing) continues to verify that unknown extension blocks survive a v9 save/reopen and that `LGRP` is emitted with the extension table.

### 4. v1–v8 compatibility — passed

Existing v1 tests still pass. No historical binary fixtures exist in the repository, so verification added `TestDocumentFile::legacyVersions2Through8Open`, which synthesizes a minimal well-formed illustration at each envelope version 2–8 using `FileBuilder`. It exercises the version-gated fields in their real positions:

- v3 blend/label metadata;
- v4 material composition sentinel;
- v5/v6 56-byte material records;
- v6 substrate table;
- v7 layer extent;
- v8 layer origin.

Every version opens, keeps the 4×4 canvas and one visible layer, and (for v6+) preserves the substrate id.

### 5. Reference protection on every editing path — passed after fixes

| Editing path | Guard | Verification |
|---|---|---|
| Brush / eraser | `CanvasViewport::beginStrokeSample`; re-checked in `continueStrokeSample` and `endStrokeSample` | Existing `brushInputAndLayerRules`; continues/ends cancel if the layer becomes protected |
| Region fill | `CanvasToolExecutor::activeEditableLayer` | New `referenceProtectsAllExecutorPaths` |
| Gradient | same | New `referenceProtectsAllExecutorPaths` |
| Shape | same | New `referenceProtectsAllExecutorPaths` |
| Text | same | New `referenceProtectsAllExecutorPaths` |
| Clear selection | same | Existing `brushInputAndLayerRules` |
| Move/transform tool | same; `TransformSession::begin`/`collectLayers` also filter | New `referenceProtectsAllExecutorPaths`; `TestTransformSession::lockedSelectedLayerIsRefusedWithoutChangingAnything` |
| Levels | `beginDocument` plus new `targetEditable()` re-check before every preview write and Apply | New `referenceToggleDuringPreviewRestoresAndRefusesApply` |
| Transform session | `collectLayers` plus new `targetsEditable()` re-check at commit | New `referenceToggleDuringPreviewRefusesCommit` |
| Delete layer | `LayerModel::removeLayer` / `canRemoveLayer` | Existing `folderReferencePropagatesAndProtectsLayers` |
| Delete folder | `LayerModel::canRemoveGroup` refuses an effectively reference folder | Existing folder test |
| Image import | `WorkspaceState::importLoadedImage` sends the new layer to the root when the active folder is reference | Code audit; existing import suite passed |
| Layer move / group change | `setLayerGroup` / `setGroupParent` set an explicit flag when leaving a reference ancestor | New `leavingReferenceFolderKeepsProtectionAtEveryLevel` |

No editing path in the requested audit list remains unprotected. The two session-dialog gaps (Levels and Transform) were real: both checked reference status only when the session began, so toggling reference while the dialog was open could still write adjusted/transformed pixels. Both now re-check immediately before writing and restore the captured originals when they refuse.

### 6. Leaving a reference folder cannot make contents editable — passed

`TestLayers::leavingReferenceFolderKeepsProtectionAtEveryLevel` covers both cases:

- a layer moved directly out of a nested reference folder receives an explicit layer reference flag;
- a nested folder moved out of a reference ancestor receives an explicit folder reference flag, and clearing the old ancestor does not release it;
- only clearing the explicit layer/folder status releases editing.

`removeGroup` continues to reject reference folders outright, so deleting the protection container is not an escape hatch.

### 7. Regression tests and Windows CI — passed

The complete Windows workflow was run from a clean tree at `e085276`; see the CI table above. All 64 test executables passed, including the 38-test QML `test_brush_ui` suite and the packaged-application launch checks.

### 8. Follow-on: memory-adaptive import, reference replay and undoable layer edits — passed

**Large image import.** The previous admission policy capped a layer store at 256 MiB (1024 tiles of 256x256), so the 1025th tile of an `8193x8193` opaque image was rejected with "There is not enough memory to place this image." even when the machine had free RAM. The root cause was measured directly against `SparseTileStore(8193, 8193)` and the default budget. `SparseTileStore` now defaults to `SIZE_MAX` for the per-store ceiling and charges every allocation through the shared `DocumentMemoryBudget`, which also consults available system memory and real allocation failure. Import keeps the decoder-native 8-bit layout, streams tile-by-tile through `writeImageIntoLayer()`, and decodes one file at a time so two large imports cannot peak together. `DocumentFile` loading preflights its sparse tile-coordinate set without a fixed cap, bounding each insert by the store limit, an overflow check and available memory. Verification:

- `TestSparseTileStore` allocates all 1089 tiles of the `8193x8193` store (~272 MiB) and checks the freed budget;
- `TestImageImport::largeOpaqueImageIsNotRejectedByAFixedLayerBudget`;
- `TestDocumentFile::openLoadsSparseTileArtworkWithoutAFixedLayerCap` (1025 non-contiguous one-pixel tiles);
- packaged report line 8 imports the `8193x8193` BMP with 1089 sparse tiles and checks pixels, undo and redo.

**Reference replay shield.** `UndoStack::replayBlockedByReference()` checks the target layers immediately before a pixel command is applied. A command recorded before a layer became an effective reference layer can no longer mutate it through undo or redo; organization commands remain replayable because they do not touch pixels. For a layer deletion only the redo (which would detach the layer) is blocked; undo restores artwork. Covered by `TestUndoStack::replayRefusesReferenceLayer`, `inheritedFolderReferenceBlocksReplay` and `multiLayerReplayRefusesReferenceAtomically`.

**Undoable layer organisation and deletion.** Insertions, deletions, folder creation and moves, and explicit layer-reference changes now record commands. Organisation snapshots carry raw layer pointers and are validated on restore (same layer set, unique ids, existing parents, cycle guard); no pixels are copied. A deletion command adopts the detached layer, so undo re-inserts it at its stored row with its pixels and redo detaches it again; if recording is refused the layer is already detached, so history is cleared rather than left dangling. Deleting a layer during a live stroke cancels the stroke before the model detaches the layer. Covered by `TestUndoStack::organizationReferenceAndLayerLifetimeAreUndoable`, `TestProjectWorkflow::referenceAndLayerOrganizationAreUndoable` and `TestProjectWorkflow::deletingLayerDuringStrokeCannotLeaveHistoryDangling`.

## Defects fixed

1. **`RegionEngine` active-row leak** (`8b8253a`): selected/exclude modes included the active row even when it was not selected. This violated the exact-selection requirement.
2. **Levels reference re-check** (`8b8253a`): `LevelsController` could write adjusted pixels after a layer gained reference protection while the dialog was open.
3. **Transform reference re-check** (`8b8253a`): `TransformSession::commit` could write transformed pixels after a captured layer gained reference protection.
4. **Empty nested folder insertion** (`8b8253a`): `LayerModel::setLayerGroup` appended a layer to the document end when its target folder was an empty nested folder, breaking the parent's contiguous block.
5. **Empty nested parent move** (`e085276`): `LayerModel::setGroupParent` placed a moved folder at the document end when the new parent was an empty nested folder, leaving it outside its ancestor's block.
6. **Image import into a folder** (`8b8253a`): import used the active row rather than the folder's insertion row, which could split a folder block. Since `insertLayers`/undo replay use the same row semantics, this was a latent save-integrity defect.
7. **Material save version** (`8b8253a`): `DocumentFile::save` hard-assigned `FormatVersion` (9) whenever material tiles existed, bypassing the `std::max` promotion pattern. A material-only document now writes the minimum version that can carry its data (v6) instead of unnecessarily claiming v9. `TestMaterialDocument` asserts v6.
8. **Fixed 256 MiB per-layer admission ceiling** (`925c91d`): large fully opaque imports were refused despite available memory. Admission is now memory-adaptive and the packaged `8193x8193` import verifies it.
9. **Reference layers could be mutated by history replay** (`925c91d`): undo/redo now re-checks effective reference status at replay time.
10. **Layer insertion, deletion, folder and reference edits were not undoable** (`925c91d`): all now produce history commands, and deletion adopts the detached layer so its pixels survive undo.
11. **Deleting a layer during a stroke left history pointing at the detached layer** (`925c91d`): layer-removal handling cancels the stroke first, so no command can replay against deleted artwork.

## Remaining limitations

1. **Reference protection is a replay-time gate, not a per-pixel historical record.** A pixel command recorded before a layer became an effective reference layer is blocked at replay, not partially applied. Undo stays blocked until the protection is cleared; this is intentional so a reference layer cannot be mutated indirectly through history.
2. **Multi-file import is serialised.** Only one image decodes at a time and the next starts after `imageHandled()`; this is a deliberate memory-safety trade-off, not parallel throughput.
3. **Very large imports remain bounded by available memory.** Sparse tiles avoid allocating empty regions, but a fully opaque `8193x8193` image needs about 272 MiB of tile pixels (1089 tiles). There is no arbitrary-size guarantee; allocation failure is reported as an import error without corrupting the document.
4. **Legacy v2–v8 coverage uses synthesized minimal files**, because the repository contains no historical binary `.koma` fixtures. The version-gated parser branches are exercised, but not a corpus captured from older application builds.
5. **Deleting a reference folder is refused, not reparented.** The user must clear the folder's reference status (an explicit change) before deleting it.
6. **No new QML interaction test for the nested-folder move menu.** The operation and its `canMoveGroup` gating are covered at model level; the existing QML suite passed but does not click the new menu entry.

## Conclusion

Part 1 passes the seven requested verification items. The follow-on work closes the first two limitations from the earlier revision: reference layers are now shielded from history replay, and layer organisation, insertion and deletion are undoable. The fixes are committed separately from the feature stack. The working tree is clean and the implementation tip `7b55f67` is green on the complete Windows CI suite, including the packaged `8193x8193` import. Part 2 can proceed.
