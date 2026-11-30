# Part 1 verification report

Date: 2026-11-18
Branch: `arena/64f169fc-komapaint`
Base: `18d4a07` (of `arena/765d9584-komapaint`)
Feature tip before verification: `5a6e360`
Verification fixes: `8b8253a`, `e085276`
Working tree: clean

## CI result

| Item | Result |
|---|---|
| Workflow | Windows Build |
| Run | [46477323508](https://github.com/katsuhirojiro/KomaPaint/actions/runs/46477323508) |
| Head SHA | `e0852765c27121744157aed62fd71f3990514230` |
| Conclusion | **success** |
| Test executables | 64, **0 failures** |
| GUI/package checks | passed (launch, draw/erase/select/fill/undo, save/reopen, image import, raster transform, Brush Studio, deployed ZIP) |

Relevant executable totals from the run:

| Executable | Passed | Failed |
|---|---:|---:|
| `test_canvas_viewport` | 18 | 0 |
| `test_document_file` | 23 | 0 |
| `test_layers` | 23 | 0 |
| `test_levels_controller` | 8 | 0 |
| `test_transform_session` | 18 | 0 |
| `test_material_document` | 6 | 0 |
| `test_image_import` | 10 | 0 |
| `test_brush_ui` | 38 | 0 |

All 64 executables passed. The report file itself is a documentation-only follow-up; the implementation verified by the run above is exactly `e085276`.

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

## Defects fixed

1. **`RegionEngine` active-row leak** (`8b8253a`): selected/exclude modes included the active row even when it was not selected. This violated the exact-selection requirement.
2. **Levels reference re-check** (`8b8253a`): `LevelsController` could write adjusted pixels after a layer gained reference protection while the dialog was open.
3. **Transform reference re-check** (`8b8253a`): `TransformSession::commit` could write transformed pixels after a captured layer gained reference protection.
4. **Empty nested folder insertion** (`8b8253a`): `LayerModel::setLayerGroup` appended a layer to the document end when its target folder was an empty nested folder, breaking the parent's contiguous block.
5. **Empty nested parent move** (`e085276`): `LayerModel::setGroupParent` placed a moved folder at the document end when the new parent was an empty nested folder, leaving it outside its ancestor's block.
6. **Image import into a folder** (`8b8253a`): import used the active row rather than the folder's insertion row, which could split a folder block. Since `insertLayers`/undo replay use the same row semantics, this was a latent save-integrity defect.
7. **Material save version** (`8b8253a`): `DocumentFile::save` hard-assigned `FormatVersion` (9) whenever material tiles existed, bypassing the `std::max` promotion pattern. A material-only document now writes the minimum version that can carry its data (v6) instead of unnecessarily claiming v9. `TestMaterialDocument` asserts v6.

## Remaining limitations

1. **Undo/redo can replay pixel edits recorded before a layer became a reference layer.** Reference status is not part of stroke history; undo/redo follows the same semantics as unlocking after an edit. The requested editing paths are protected, but reference status is not a retroactive shield against history replay. This is not changed in this pass because it would alter established undo semantics.
2. **Reference-status changes and layer organization are not undoable.** This is the pre-existing layer-organization limitation, not new to this pass.
3. **Legacy v2–v8 coverage uses synthesized minimal files**, because the repository contains no historical binary `.koma` fixtures. The version-gated parser branches are exercised, but not a corpus captured from older application builds.
4. **Deleting a reference folder is refused, not reparented.** The user must clear the folder's reference status (an explicit change) before deleting it.
5. **No new QML interaction test for the nested-folder move menu.** The operation and its `canMoveGroup` gating are covered at model level; the existing QML suite passed but does not click the new menu entry.

## Conclusion

Part 1 passes the seven requested verification items. The fixes are committed separately from the feature stack. The working tree is clean and the implementation tip `e085276` is green on the complete Windows CI suite. Part 2 can proceed.
