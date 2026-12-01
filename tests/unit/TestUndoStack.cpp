#include <QtTest/QtTest>
#include "history/UndoStack.h"
#include "layers/Layer.h"
#include "layers/LayerModel.h"
#include "canvas/CanvasDocument.h"
#include "drawing/BrushEngine.h"
#include <limits>
using namespace komapaint;
static bool simulatedPressure = false;
static bool testMemoryCheck(std::size_t) noexcept { return !simulatedPressure; }
class TestUndoStack : public QObject {
    Q_OBJECT
private slots:
    void exactStrokesAndLayers();
    void cancellationAndLimits();
    void failedStrokePreservesRedoAndTileState();
    void sharedHistoryBudget();
    void replayBudgetFailureAndRetry();
    void replayRejectsReentry();
    void compactRejectsIncompatibleReplay();
    void pressureFailureAndRecovery();
    void strokeRejectsNotificationReentry();
    void layerRemovedDuringReplay();
    void ownerDestroyedDuringCallbacks();
    void accountingLifetimes();
    void unchangedTilesReleaseHistoryCharge();
    void unlimitedByDefault();
    void historyTrimsOldestWhenMemoryRunsOut();
    void multiLayerStrokeIsOneCommand();
    void replayRefusesReferenceLayer();
    void multiLayerReplayRefusesReferenceAtomically();
    void inheritedFolderReferenceBlocksReplay();
    void organizationReferenceAndLayerLifetimeAreUndoable();
};
static std::vector<std::uint32_t> snapshot(const SparseTileStore& s, TilePoint p) {
    auto pixels = s.tilePixels(p); return {pixels.begin(), pixels.end()};
}
static bool draw(UndoStack& history, Layer& layer, std::uint32_t color, double x, double y) {
    if (!history.beginStroke(&layer)) return false;
    BrushDefinition def; def.size = 12; def.opacity = 0.5; def.color = color;
    BrushStroke stroke(layer.tiles(), def);
    if (!stroke.begin({x, y, 1}) || !stroke.end({x + 20, y, 1})) { history.commitStroke(); return false; }
    return history.commitStroke();
}
void TestUndoStack::exactStrokesAndLayers() {
    UndoStack history; Layer a, b;
    QVERIFY(a.tiles().resizeEmpty(520, 300)); QVERIFY(b.tiles().resizeEmpty(520, 300));
    // Include transparent, partially transparent and unrelated artwork.
    QCOMPARE(a.tiles().setPixel({255, 3}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(a.tiles().setPixel({400, 40}, 0xff123456U), SparseTileStore::WriteResult::Changed);
    auto initial0 = snapshot(a.tiles(), {0, 0});
    auto initial1 = snapshot(a.tiles(), {1, 0});
    auto unrelated = snapshot(a.tiles(), {1, 0});
    QVERIFY(draw(history, a, 0xffff0000U, 250, 3));
    auto first0 = snapshot(a.tiles(), {0, 0}); auto first1 = snapshot(a.tiles(), {1, 0});
    QVERIFY(draw(history, a, 0xff0000ffU, 250, 3));
    auto second0 = snapshot(a.tiles(), {0, 0}); auto second1 = snapshot(a.tiles(), {1, 0});
    QVERIFY(draw(history, b, 0xff00ff00U, 250, 3));
    auto bpaint = snapshot(b.tiles(), {0, 0});
    history.undo(); QVERIFY(snapshot(b.tiles(), {0, 0}).empty());
    QVERIFY(snapshot(a.tiles(), {0, 0}) == second0);
    history.undo(); QVERIFY(snapshot(a.tiles(), {0, 0}) == first0); QVERIFY(snapshot(a.tiles(), {1, 0}) == first1);
    history.undo(); QVERIFY(snapshot(a.tiles(), {0, 0}) == initial0); QVERIFY(snapshot(a.tiles(), {1, 0}) == initial1);
    QVERIFY(!history.canUndo());
    history.redo(); QVERIFY(snapshot(a.tiles(), {0, 0}) == first0);
    history.redo(); QVERIFY(snapshot(a.tiles(), {0, 0}) == second0); QVERIFY(snapshot(a.tiles(), {1, 0}) == second1);
    history.redo(); QVERIFY(snapshot(b.tiles(), {0, 0}) == bpaint);
    QVERIFY(!history.canRedo());
    history.undo(); QVERIFY(history.canRedo());
    QVERIFY(draw(history, a, 0xff00ff00U, 250, 3)); QVERIFY(!history.canRedo());
    QCOMPARE(a.tiles().pixel({400, 40}).value(), 0xff123456U);
    QVERIFY(!unrelated.empty());
}
void TestUndoStack::cancellationAndLimits() {
    UndoStack history; Layer layer;
    auto budget = std::make_shared<DocumentMemoryBudget>();
    QVERIFY(layer.tiles().setDocumentBudget(budget));
    QVERIFY(history.beginStroke(&layer));
    QVERIFY(history.commitStroke()); QVERIFY(!history.canUndo());
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(layer.tiles().setPixel({0, 0}, 0x80800000U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.cancelStroke());
    QCOMPARE(layer.tiles().pixel({0, 0}).value(), 0U);
    QCOMPARE(layer.tiles().allocatedTiles(), size_t(0));
    QVERIFY(!history.canUndo());
    QVERIFY(budget->setLimit(1));
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(layer.tiles().setPixel({1, 1}, 0xffffffffU), SparseTileStore::WriteResult::DocumentMemoryLimit);
    QCOMPARE(layer.tiles().allocatedTiles(), size_t(0));
    QVERIFY(!history.commitStroke()); QVERIFY(!history.canUndo());
    QCOMPARE(history.memoryBytes(), qulonglong(0));
    QVERIFY(budget->setLimit(2 * layer.tiles().tileBytes()));
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(layer.tiles().setPixel({1, 1}, 0x80800000U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(layer.tiles().setPixel({257, 1}, 0xffffffffU), SparseTileStore::WriteResult::DocumentMemoryLimit);
    QVERIFY(!history.commitStroke()); QVERIFY(!history.canUndo());
    QCOMPARE(layer.tiles().pixel({1, 1}).value(), 0U);
    QCOMPARE(layer.tiles().allocatedTiles(), size_t(0));
    QVERIFY(budget->setLimit(std::numeric_limits<std::size_t>::max()));
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(layer.tiles().setPixel({1, 1}, 0x80800000U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.commitStroke()); QVERIFY(history.canUndo());
    history.undo(); QCOMPARE(layer.tiles().pixel({1, 1}).value(), 0U);
    history.redo(); QCOMPARE(layer.tiles().pixel({1, 1}).value(), 0x80800000U);
}
void TestUndoStack::failedStrokePreservesRedoAndTileState()
{
    UndoStack history;
    Layer layer;
    auto& store = layer.tiles();
    auto budget = std::make_shared<DocumentMemoryBudget>();
    QVERIFY(store.setDocumentBudget(budget));
    QCOMPARE(store.setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    const auto initial = snapshot(store, {0, 0});
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(store.setPixel({1, 1}, 0xffaabbccU), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.commitStroke());
    const auto painted = snapshot(store, {0, 0});
    history.undo();
    QVERIFY(history.canRedo());
    QVERIFY(snapshot(store, {0, 0}) == initial);
    const auto dirtyBefore = store.dirtyRegions();
    const auto versionBefore = store.dirtyVersion();
    QVERIFY(budget->setLimit(budget->usedBytes() + 2 * store.tileBytes()));
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(store.setPixel({1, 1}, 0U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(store.setPixel({257, 1}, 0xff000000U), SparseTileStore::WriteResult::DocumentMemoryLimit);
    QVERIFY(!history.commitStroke());
    QVERIFY(snapshot(store, {0, 0}) == initial);
    QVERIFY(snapshot(store, {1, 0}).empty());
    QCOMPARE(store.allocatedTiles(), size_t(1));
    QVERIFY(store.dirtyRegions() == dirtyBefore);
    QCOMPARE(store.dirtyVersion(), versionBefore);
    QVERIFY(history.canRedo());
    QVERIFY(budget->setLimit(std::numeric_limits<std::size_t>::max()));
    history.redo();
    QVERIFY(snapshot(store, {0, 0}) == painted);
    history.undo();
    QVERIFY(snapshot(store, {0, 0}) == initial);
}
void TestUndoStack::sharedHistoryBudget()
{
    UndoStack history;
    Layer layer;
    auto budget = std::make_shared<DocumentMemoryBudget>();
    auto& store = layer.tiles();
    QVERIFY(store.setDocumentBudget(budget));
    const auto tile = store.tileBytes();
    QCOMPARE(store.setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    QVERIFY(budget->setLimit(2 * tile));
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(store.setPixel({1, 1}, 0xff123456U), SparseTileStore::WriteResult::DocumentMemoryLimit);
    QVERIFY(!history.commitStroke());
    QCOMPARE(store.pixel({1, 1}).value(), 0x80402010U);
    QCOMPARE(budget->historyBytes(), size_t(0));
    QVERIFY(budget->setLimit(3 * tile));
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(store.setPixel({1, 1}, 0xff123456U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(budget->historyBytes(), 2 * tile);
    QVERIFY(history.commitStroke());
    QCOMPARE(budget->historyBytes(), 2 * tile);
    history.clear();
    QCOMPARE(budget->historyBytes(), size_t(0));
    QCOMPARE(budget->artworkBytes(), tile);
}

void TestUndoStack::replayBudgetFailureAndRetry()
{
    UndoStack history;
    Layer a, b;
    auto budget = std::make_shared<DocumentMemoryBudget>();
    auto& store = a.tiles();
    QVERIFY(store.setDocumentBudget(budget));
    QVERIFY(b.tiles().setDocumentBudget(budget));
    QCOMPARE(store.setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(store.setPixel({257, 1}, 0xff123456U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(b.tiles().setPixel({1, 1}, 0xffabcdefU), SparseTileStore::WriteResult::Changed);
    const auto initial0 = snapshot(store, {0, 0});
    const auto initial1 = snapshot(store, {1, 0});
    const auto other = snapshot(b.tiles(), {0, 0});
    QVERIFY(history.beginStroke(&a));
    QCOMPARE(store.setPixel({1, 1}, 0xff010203U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(store.setPixel({257, 1}, 0U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(store.setPixel({513, 1}, 0x80800000U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.commitStroke());
    const auto painted0 = snapshot(store, {0, 0});
    const auto painted2 = snapshot(store, {2, 0});
    const auto used = budget->usedBytes();
    QVERIFY(budget->setLimit(used));
    QSignalSpy errors(&history, &UndoStack::errorOccurred);
    history.undo(); history.undo();
    QCOMPARE(errors.size(), 2);
    QVERIFY(history.canUndo()); QVERIFY(!history.canRedo());
    QVERIFY(snapshot(store, {0, 0}) == painted0);
    QVERIFY(snapshot(store, {1, 0}).empty());
    QVERIFY(snapshot(store, {2, 0}) == painted2);
    QVERIFY(snapshot(b.tiles(), {0, 0}) == other);
    QCOMPARE(budget->usedBytes(), used); QCOMPARE(budget->stagingBytes(), size_t(0));
    QVERIFY(budget->setLimit(used + 8 * store.tileBytes()));
    history.undo();
    QVERIFY(!history.canUndo()); QVERIFY(history.canRedo());
    QVERIFY(snapshot(store, {0, 0}) == initial0);
    QVERIFY(snapshot(store, {1, 0}) == initial1);
    QVERIFY(snapshot(store, {2, 0}).empty());
    QVERIFY(snapshot(b.tiles(), {0, 0}) == other);
    const auto undoUsed = budget->usedBytes();
    QVERIFY(budget->setLimit(undoUsed));
    history.redo(); history.redo();
    QCOMPARE(errors.size(), 4);
    QVERIFY(!history.canUndo()); QVERIFY(history.canRedo());
    QVERIFY(snapshot(store, {0, 0}) == initial0);
    QVERIFY(snapshot(store, {1, 0}) == initial1);
    QVERIFY(snapshot(store, {2, 0}).empty());
    QCOMPARE(budget->usedBytes(), undoUsed); QCOMPARE(budget->stagingBytes(), size_t(0));
    QVERIFY(budget->setLimit(undoUsed + 8 * store.tileBytes()));
    history.redo();
    QVERIFY(history.canUndo()); QVERIFY(!history.canRedo());
    QVERIFY(snapshot(store, {0, 0}) == painted0);
    QVERIFY(snapshot(store, {1, 0}).empty());
    QVERIFY(snapshot(store, {2, 0}) == painted2);
    QVERIFY(snapshot(b.tiles(), {0, 0}) == other);
}
void TestUndoStack::replayRejectsReentry()
{
    UndoStack history;
    Layer layer;
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(layer.tiles().setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.commitStroke());
    int callbacks = 0;
    connect(&layer, &Layer::artworkChanged, &history, [&] {
        ++callbacks;
        history.undo();
        history.redo();
        history.clear();
        QVERIFY(!history.beginStroke(&layer));
    });
    history.undo();
    QCOMPARE(callbacks, 1);
    QVERIFY(!history.canUndo()); QVERIFY(history.canRedo());
    QCOMPARE(layer.tiles().pixel({1, 1}).value(), 0U);
    history.redo();
    QCOMPARE(callbacks, 2);
    QVERIFY(history.canUndo()); QVERIFY(!history.canRedo());
    QCOMPARE(layer.tiles().pixel({1, 1}).value(), 0x80402010U);
}





void TestUndoStack::pressureFailureAndRecovery()
{
    auto budget = std::make_shared<DocumentMemoryBudget>(std::numeric_limits<std::size_t>::max(), testMemoryCheck);
    Layer layer; UndoStack history;
    auto& store = layer.tiles();
    QVERIFY(store.setDocumentBudget(budget));
    QCOMPARE(store.setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(store.setPixel({1, 1}, 0xff123456U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.commitStroke());
    history.undo();
    QVERIFY(history.canRedo());
    const auto dirty = store.dirtyRegions();
    const auto version = store.dirtyVersion();
    const auto used = budget->usedBytes();
    for (int i = 0; i < 2; ++i) {
        QVERIFY(history.beginStroke(&layer));
        QCOMPARE(store.setPixel({1, 1}, 0U), SparseTileStore::WriteResult::Changed);
        simulatedPressure = true;
        const auto result = store.setPixel({257, 1}, 0xffabcdefU);
        simulatedPressure = false;
        QCOMPARE(result, SparseTileStore::WriteResult::DocumentMemoryLimit);
        QVERIFY(!history.commitStroke());
        QCOMPARE(store.pixel({1, 1}).value(), 0x80402010U);
        QCOMPARE(store.allocatedTiles(), size_t(1));
        QVERIFY(store.dirtyRegions() == dirty); QCOMPARE(store.dirtyVersion(), version);
        QCOMPARE(budget->usedBytes(), used); QVERIFY(history.canRedo());
    }
    simulatedPressure = true;
    history.redo();
    simulatedPressure = false;
    QVERIFY(history.canRedo()); QCOMPARE(store.pixel({1, 1}).value(), 0x80402010U);
    QCOMPARE(budget->usedBytes(), used); QCOMPARE(budget->stagingBytes(), size_t(0));
    history.redo();
    QVERIFY(history.canUndo()); QVERIFY(!history.canRedo());
    QCOMPARE(store.pixel({1, 1}).value(), 0xff123456U);
    // If pressure appears only at optional compaction, keep the fully
    // admitted raw record, rather than rejecting or losing the stroke.
    history.clear();
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(store.setPixel({1, 1}, 0x80800000U), SparseTileStore::WriteResult::Changed);
    simulatedPressure = true;
    const bool committed = history.commitStroke();
    simulatedPressure = false;
    QVERIFY(committed); QVERIFY(history.canUndo());
    QCOMPARE(budget->historyBytes(), 2 * store.tileBytes());
    history.undo(); QCOMPARE(store.pixel({1, 1}).value(), 0xff123456U);
    history.redo(); QCOMPARE(store.pixel({1, 1}).value(), 0x80800000U);
}

void TestUndoStack::compactRejectsIncompatibleReplay()
{
    Layer layer; UndoStack history;
    auto& store = layer.tiles();
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(store.setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.commitStroke());
    QVERIFY(history.memoryBytes() < store.tileBytes()); // compact representation
    QCOMPARE(store.setPixel({1, 1}, 0xff123456U), SparseTileStore::WriteResult::Changed);
    const auto dirty = store.dirtyRegions();
    const auto version = store.dirtyVersion();
    const auto bytes = history.memoryBytes();
    QSignalSpy errors(&history, &UndoStack::errorOccurred);
    history.undo(); history.undo();
    QCOMPARE(errors.size(), 2);
    QCOMPARE(store.pixel({1, 1}).value(), 0xff123456U);
    QCOMPARE(store.allocatedTiles(), size_t(1));
    QVERIFY(store.dirtyRegions() == dirty); QCOMPARE(store.dirtyVersion(), version);
    QVERIFY(history.canUndo()); QVERIFY(!history.canRedo());
    QCOMPARE(history.memoryBytes(), bytes);
    QCOMPARE(store.setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    history.undo(); QVERIFY(history.canRedo());
    QCOMPARE(store.allocatedTiles(), size_t(0));
    history.redo(); QCOMPARE(store.pixel({1, 1}).value(), 0x80402010U);
}

void TestUndoStack::strokeRejectsNotificationReentry()
{
    Layer layer; UndoStack history;
    QVERIFY(history.beginStroke(&layer));
    int calls = 0;
    connect(&layer, &Layer::artworkChanged, &history, [&] {
        ++calls;
        QVERIFY(!history.cancelStroke());
        QVERIFY(!history.commitStroke());
        history.clear();
        QVERIFY(history.strokeActive());
    });
    QCOMPARE(layer.tiles().setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(calls, 1);
    QVERIFY(history.strokeActive());
    QVERIFY(history.commitStroke());
    QVERIFY(history.canUndo());
}

void TestUndoStack::layerRemovedDuringReplay()
{
    for (bool redo : {false, true}) {
        LayerModel model;
        model.addLayer();
        Layer* layer = model.layerAt(1);
        Layer* other = model.layerAt(0);
        auto budget = model.documentBudget();
        UndoStack history;
        QCOMPARE(other->tiles().setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
        QVERIFY(history.beginStroke(layer));
        QCOMPARE(layer->tiles().setPixel({1, 1}, 0xff123456U), SparseTileStore::WriteResult::Changed);
        QCOMPARE(layer->tiles().setPixel({257, 1}, 0x80800000U), SparseTileStore::WriteResult::Changed);
        QVERIFY(history.commitStroke());
        if (redo) history.undo();
        QPointer<Layer> observed = layer;
        int callbacks = 0;
        connect(layer, &Layer::artworkChanged, &history, [&] {
            ++callbacks;
            model.removeLayer(1);
        });
        if (redo) history.redo(); else history.undo();
        QVERIFY(!observed);
        QCOMPARE(callbacks, 1); // do not access the deleted store for the next tile
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(other->tiles().pixel({1, 1}).value(), 0x80402010U);
        QCOMPARE(budget->artworkBytes(), other->tiles().tileBytes());
        QCOMPARE(budget->stagingBytes(), size_t(0));
        const auto historyBytes = history.memoryBytes();
        QSignalSpy errors(&history, &UndoStack::errorOccurred);
        if (redo) { QVERIFY(history.canUndo()); history.undo(); }
        else { QVERIFY(history.canRedo()); history.redo(); }
        QCOMPARE(errors.size(), 1);
        QCOMPARE(history.memoryBytes(), historyBytes); // missing target does not erase history
        if (redo) QVERIFY(history.canUndo()); else QVERIFY(history.canRedo());
        history.clear();
        QCOMPARE(budget->historyBytes(), size_t(0));
    }
}


void TestUndoStack::ownerDestroyedDuringCallbacks()
{
    using R = SparseTileStore::WriteResult;
    for (bool redo : {false, true}) {
        Layer layer;
        auto* history = new UndoStack;
        QVERIFY(history->beginStroke(&layer));
        QCOMPARE(layer.tiles().setPixel({1, 1}, 0x80402010U), R::Changed);
        QCOMPARE(layer.tiles().setPixel({257, 1}, 0xff123456U), R::Changed);
        QVERIFY(history->commitStroke());
        if (redo) history->undo();
        QPointer<UndoStack> observed(history);
        connect(&layer, &Layer::artworkChanged, &layer, [&] { delete history; });
        if (redo) history->redo(); else history->undo();
        QVERIFY(!observed);
        QCOMPARE(layer.tiles().pixel({1, 1}).value(), redo ? 0x80402010U : 0U);
        QCOMPARE(layer.tiles().pixel({257, 1}).value(), redo ? 0xff123456U : 0U);
    }
    {
        auto* doc = new CanvasDocument;
        Layer* layer = doc->layers()->layerAt(0);
        UndoStack history;
        QVERIFY(history.beginStroke(layer));
        QCOMPARE(layer->tiles().setPixel({1, 1}, 0x80402010U), R::Changed);
        QCOMPARE(layer->tiles().setPixel({257, 1}, 0xff123456U), R::Changed);
        QVERIFY(history.commitStroke());
        QPointer<CanvasDocument> observed(doc);
        connect(layer, &Layer::artworkChanged, &history, [&] { delete doc; });
        history.undo();
        QVERIFY(!observed);
        QVERIFY(history.canRedo());
        QSignalSpy errors(&history, &UndoStack::errorOccurred);
        history.redo();
        QCOMPARE(errors.size(), 1);
        QVERIFY(history.canRedo());
    }
    {
        Layer layer;
        auto* history = new UndoStack;
        QVERIFY(history->beginStroke(&layer));
        QCOMPARE(layer.tiles().setPixel({1, 1}, 0x80402010U), R::Changed);
        QPointer<UndoStack> observed(history);
        connect(history, &UndoStack::strokeRolledBack, &layer, [history] { delete history; });
        history->clear();
        QVERIFY(!observed);
        QCOMPARE(layer.tiles().pixel({1, 1}).value(), 0U);
    }
}

void TestUndoStack::accountingLifetimes()
{
    auto budget = std::make_shared<DocumentMemoryBudget>();
    const std::size_t tile = 256U * 256U * 4U;
    {
        Layer layer;
        QVERIFY(layer.tiles().setDocumentBudget(budget));
        {
            UndoStack history;
            QVERIFY(history.beginStroke(&layer));
            QCOMPARE(layer.tiles().setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
            QVERIFY(history.commitStroke());
            QCOMPARE(budget->artworkBytes(), tile);
            QVERIFY(budget->historyBytes() > 0 && budget->historyBytes() < tile);
            const auto retained = budget->historyBytes();
            history.undo();
            QCOMPARE(budget->artworkBytes(), size_t(0));
            QCOMPARE(budget->historyBytes(), retained);
            history.redo();
            QCOMPARE(budget->artworkBytes(), tile);
            QCOMPARE(budget->stagingBytes(), size_t(0));
        }
        QCOMPARE(budget->historyBytes(), size_t(0));
        QCOMPARE(budget->artworkBytes(), tile);
    }
    QCOMPARE(budget->usedBytes(), size_t(0));
    QVERIFY(budget->peakBytes() >= 2 * tile);
}


void TestUndoStack::unchangedTilesReleaseHistoryCharge()
{
    Layer layer; UndoStack history;
    auto budget = std::make_shared<DocumentMemoryBudget>();
    auto& store = layer.tiles();
    QVERIFY(store.setDocumentBudget(budget));
    const auto tile = store.tileBytes();
    QCOMPARE(store.setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.beginStroke(&layer));
    QCOMPARE(store.setPixel({1, 1}, 0xff123456U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(store.setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(store.setPixel({257, 1}, 0x80800000U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(budget->historyBytes(), 3 * tile);
    QVERIFY(history.commitStroke());
    QVERIFY(budget->historyBytes() > 0 && budget->historyBytes() < tile);
    QVERIFY(history.memoryBytes() < qulonglong(2 * tile + 512));
    history.undo();
    QCOMPARE(store.pixel({1, 1}).value(), 0x80402010U);
    QCOMPARE(store.pixel({257, 1}).value(), 0U);
    history.redo();
    QCOMPARE(store.pixel({257, 1}).value(), 0x80800000U);
    history.clear();
    QCOMPARE(budget->historyBytes(), size_t(0));
}


// A new document keeps every step: there is no step quota at all.
void TestUndoStack::unlimitedByDefault()
{
    Layer layer;
    UndoStack history;
    QVERIFY(layer.tiles().resizeEmpty(520, 300));
    QCOMPARE(history.maxCommands(), 0); // 0 == unlimited
    // Far more strokes than the old 200-step ceiling, on a small brush so the
    // test stays fast.
    for (int i = 0; i < 205; ++i) {
        if (!draw(history, layer, 0xff000000U | static_cast<std::uint32_t>(i), 8, 8)) {
            QFAIL("history refused a stroke while memory was available");
        }
    }
    int steps = 0;
    while (history.canUndo()) { history.undo(); ++steps; }
    QCOMPARE(steps, 205);
}

// Memory pressure must cost old steps, never the stroke being drawn.
void TestUndoStack::historyTrimsOldestWhenMemoryRunsOut()
{
    UndoStack history;
    Layer layer;
    auto budget = std::make_shared<DocumentMemoryBudget>();
    auto& store = layer.tiles();
    QVERIFY(store.resizeEmpty(520, 300));
    QVERIFY(store.setDocumentBudget(budget));
    QVERIFY(draw(history, layer, 0xff112233U, 8, 8));
    QVERIFY(draw(history, layer, 0xff445566U, 8, 8));
    QVERIFY(draw(history, layer, 0xff778899U, 8, 8));
    const auto tile = store.tileBytes();
    const auto painted = snapshot(store, {0, 0});
    const auto retained = budget->historyBytes();
    QVERIFY(retained > 0);

    // The budget allows exactly the old history plus nothing more: the next
    // tile capture fits only once every older command has been released.
    const auto used = budget->usedBytes();
    QVERIFY(2 * tile >= retained);
    QVERIFY(budget->setLimit(used + 2 * tile - retained));

    QSignalSpy trimmed(&history, &UndoStack::historyTrimmed);
    QVERIFY2(draw(history, layer, 0xffaabbccU, 8, 8),
             "painting must continue by dropping old steps, not fail");
    QCOMPARE(trimmed.size(), 1);
    QVERIFY(trimmed.first().at(0).toInt() >= 1);

    // The artwork is what survived; only the ability to walk back was reduced.
    QVERIFY(snapshot(store, {0, 0}) != painted);
    // Replay staging needs its own headroom, exactly as an ordinary undo does.
    QVERIFY(budget->setLimit(budget->usedBytes() + 8 * tile));
    history.undo();
    QVERIFY(snapshot(store, {0, 0}) == painted);
    QCOMPARE(budget->stagingBytes(), size_t(0));
}

void TestUndoStack::replayRefusesReferenceLayer()
{
    LayerModel model;
    UndoStack history;
    auto* layer = model.layerAt(0);
    QVERIFY(layer);
    QVERIFY(history.beginStroke(layer, QStringLiteral("Paint")));
    QCOMPARE(layer->tiles().setPixel({1, 1}, 0xff123456U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.commitStroke());
    model.setLayerReference(0, true);
    QSignalSpy errors(&history, &UndoStack::errorOccurred);
    history.undo();
    QCOMPARE(errors.size(), 1);
    QCOMPARE(layer->tiles().pixel({1, 1}).value(), 0xff123456U);
    QVERIFY(history.canUndo());
    QVERIFY(!history.canRedo());
    // Clearing protection explicitly makes the retained command usable again.
    model.setLayerReference(0, false);
    history.undo();
    QCOMPARE(layer->tiles().pixel({1, 1}).value_or(0U), 0U);
    QVERIFY(!history.canUndo());
    QVERIFY(history.canRedo());
}

void TestUndoStack::inheritedFolderReferenceBlocksReplay()
{
    LayerModel model;
    UndoStack history;
    auto* layer = model.layerAt(0);
    QVERIFY(layer);
    QVERIFY(history.beginStroke(layer, QStringLiteral("Paint")));
    QCOMPARE(layer->tiles().setPixel({1, 1}, 0xff123456U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.commitStroke());

    const quint64 folder = model.addGroup(QStringLiteral("Reference folder"));
    model.setLayerGroup(0, folder);
    model.setGroupReference(folder, true);
    QVERIFY(model.isLayerEffectivelyReference(0));
    QSignalSpy errors(&history, &UndoStack::errorOccurred);
    history.undo();
    QCOMPARE(errors.size(), 1);
    QCOMPARE(layer->tiles().pixel({1, 1}).value(), 0xff123456U);
    QVERIFY(history.canUndo());

    model.setGroupReference(folder, false);
    history.undo();
    QCOMPARE(layer->tiles().pixel({1, 1}).value_or(0U), 0U);
}

void TestUndoStack::multiLayerReplayRefusesReferenceAtomically()
{
    LayerModel model;
    UndoStack history;
    model.addLayer();
    auto* a = model.layerAt(0);
    auto* b = model.layerAt(1);
    QVERIFY(a && b);
    std::vector<Layer*> layers{a, b};
    QVERIFY(history.beginStroke(layers, QStringLiteral("Transform")));
    QCOMPARE(a->tiles().setPixel({1, 1}, 0xff112233U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(b->tiles().setPixel({1, 1}, 0xff445566U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.commitStroke());
    model.setLayerReference(0, true);
    QSignalSpy errors(&history, &UndoStack::errorOccurred);
    history.undo();
    QCOMPARE(errors.size(), 1);
    // Neither layer may be partially restored.
    QCOMPARE(a->tiles().pixel({1, 1}).value(), 0xff112233U);
    QCOMPARE(b->tiles().pixel({1, 1}).value(), 0xff445566U);
    QVERIFY(history.canUndo());
    model.setLayerReference(0, false);
    history.undo();
    QCOMPARE(a->tiles().pixel({1, 1}).value_or(0U), 0U);
    QCOMPARE(b->tiles().pixel({1, 1}).value_or(0U), 0U);
}

void TestUndoStack::organizationReferenceAndLayerLifetimeAreUndoable()
{
    LayerModel model;
    UndoStack history;
    auto recorder = [&model, &history](const LayerOrganizationSnapshot& before,
                                       const LayerOrganizationSnapshot& after,
                                       const QString& label) {
        history.recordOrganizationChange(&model, before, after, label);
    };
    model.setOrganizationRecorder(recorder);
    model.setLayerInsertionRecorder([&model, &history](Layer* layer, int row, const QString& label) {
        history.recordLayerInsertion(&model, layer, row, label);
    });
    model.setLayerRemovalRecorder([&model, &history](Layer* layer, int row, const QString& label) {
        return history.recordLayerRemoval(&model, layer, row, label);
    });

    const quint64 folder = model.addGroup(QStringLiteral("References"));
    QVERIFY(folder != 0);
    QVERIFY(history.canUndo());
    QCOMPARE(history.undoText(), QStringLiteral("New folder"));
    history.undo();
    QVERIFY(model.groups().isEmpty());
    history.redo();
    QCOMPARE(model.groups().size(), 1);

    model.setLayerReference(0, true);
    QCOMPARE(history.undoText(), QStringLiteral("Reference layer"));
    history.undo();
    QVERIFY(!model.layerAt(0)->isReference());
    history.redo();
    QVERIFY(model.layerAt(0)->isReference());
    model.setLayerReference(0, false);

    model.setLayerGroup(0, folder);
    QVERIFY(model.layerAt(0)->groupId() == folder);
    history.undo();
    QVERIFY(model.layerAt(0)->groupId() == 0);
    history.redo();
    QVERIFY(model.layerAt(0)->groupId() == folder);

    model.addLayer();
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(history.undoText(), QStringLiteral("Add layer"));
    history.undo();
    QCOMPARE(model.rowCount(), 1);
    history.redo();
    QCOMPARE(model.rowCount(), 2);

    model.layerAt(0)->tiles().setPixel({2, 2}, 0xffabcdefU);
    model.removeLayer(0);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(history.undoText(), QStringLiteral("Delete layer"));
    history.undo();
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.layerAt(0)->tiles().pixel({2, 2}).value(), 0xffabcdefU);
    history.redo();
    QCOMPARE(model.rowCount(), 1);
    QVERIFY(model.organizationValid());
}

void TestUndoStack::multiLayerStrokeIsOneCommand() {
    UndoStack history;
    Layer a, b;
    QVERIFY(a.tiles().resizeEmpty(64, 64));
    QVERIFY(b.tiles().resizeEmpty(64, 64));
    QCOMPARE(a.tiles().setPixel({1, 1}, 0xffff0000U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(b.tiles().setPixel({1, 1}, 0xff0000ffU), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.beginStroke(std::vector<Layer*>{&a, &b}, QStringLiteral("Transform")));
    QCOMPARE(a.tiles().setPixel({2, 2}, 0xff00ff00U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(b.tiles().setPixel({3, 3}, 0xffffff00U), SparseTileStore::WriteResult::Changed);
    QVERIFY(history.commitStroke());
    QCOMPARE(history.undoText(), QStringLiteral("Transform"));
    history.undo();
    QCOMPARE(a.tiles().pixel({2, 2}).value_or(1U), 0U);
    QCOMPARE(b.tiles().pixel({3, 3}).value_or(1U), 0U);
    QCOMPARE(a.tiles().pixel({1, 1}).value_or(0U), 0xffff0000U);
    QCOMPARE(b.tiles().pixel({1, 1}).value_or(0U), 0xff0000ffU);
    history.redo();
    QCOMPARE(a.tiles().pixel({2, 2}).value_or(0U), 0xff00ff00U);
    QCOMPARE(b.tiles().pixel({3, 3}).value_or(0U), 0xffffff00U);
    QVERIFY(history.canUndo());
    QVERIFY(!history.canRedo());
}


QTEST_APPLESS_MAIN(TestUndoStack)
#include "TestUndoStack.moc"
