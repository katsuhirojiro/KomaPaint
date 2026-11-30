#include <QtTest/QtTest>
#include "app/TransformSession.h"
#include "canvas/CanvasDocument.h"
#include "files/DocumentFile.h"
#include "history/UndoStack.h"
#include "layers/Layer.h"
#include "layers/LayerModel.h"
#include "region/SelectionMask.h"

#include <QTemporaryDir>
#include <cmath>
#include <memory>
#include <vector>

using namespace komapaint;

class TestTransformSession : public QObject {
    Q_OBJECT
private slots:
    void movePreviewCommitUndoRedo();
    void cancelRestoresExactly();
    void identityCommitDoesNotAddHistory();
    void scalePreservesAlpha();
    void selectionMovesOnlySelectedPixels();
    void offCanvasSelectionTransformsOutsideDocument();
    void negativeDestinationExpandsStorageLeftAndUp();
    void offCanvasRightCommitExpandsStorage();
    void rotationCommitKeepsSourcePivot();
    void selectedLayersTransformTogetherAndUndoEverywhere();
    void hiddenLayerIgnoredUnlessRequested();
    void multiLayerTransformPersistsAcrossSaveReopen();
    void multiLayerCancelRestoresEveryLayer();
    void lockedSelectedLayerIsRefusedWithoutChangingAnything();
    void referenceToggleDuringPreviewRefusesCommit();
    void multiLayerSelectionMovesOnlySelectedArtwork();
};

namespace {
void setup(CanvasDocument& doc, Layer*& layer, QSize size = QSize(64, 64))
{
    doc.setSize(size);
    doc.layers()->setActiveLayerIndex(0);
    layer = doc.layers()->layerAt(0);
    QVERIFY(layer);
    doc.setModified(false);
}
std::vector<std::uint32_t> snapshotLayer(Layer* layer)
{
    std::vector<std::uint32_t> out;
    for (const auto tile : layer->tiles().allocatedTilePoints()) {
        const auto b = layer->tiles().geometry().tileBounds(tile);
        if (!b) continue;
        const auto pixels = layer->tiles().tilePixels(tile);
        out.insert(out.end(), pixels.begin(), pixels.end());
    }
    return out;
}
}

void TestTransformSession::movePreviewCommitUndoRedo()
{
    CanvasDocument doc;
    Layer* layer = nullptr;
    setup(doc, layer);
    UndoStack history;
    QCOMPARE(layer->tiles().setPixel({10, 10}, 0xffff0000U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(layer->tiles().setPixel({11, 10}, 0x80000080U), SparseTileStore::WriteResult::Changed);
    doc.setModified(false);

    TransformSession session;
    QString error;
    QVERIFY2(session.begin(&doc, &history, &error), qPrintable(error));
    QVERIFY(session.hasContent());
    QCOMPARE(session.sourceBounds(), QRectF(10, 10, 2, 1));

    QVERIFY2(session.preparePreview(&error), qPrintable(error));
    QVERIFY(!history.canUndo());
    QCOMPARE(layer->tiles().pixel({10, 10}).value_or(1U), 0U);

    transform::TransformState next = session.state();
    next.setTranslation(20, 5);
    session.setState(next);
    QVERIFY(session.canCommit());
    QVERIFY2(session.commit(&error), qPrintable(error));

    QCOMPARE(layer->tiles().pixel({30, 15}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({31, 15}).value_or(0U), 0x80000080U);
    QVERIFY(layer->tiles().pixel({10, 10}).value_or(1U) == 0U);
    QVERIFY(history.canUndo());
    QCOMPARE(history.undoText(), QStringLiteral("Transform"));

    history.undo();
    QCOMPARE(layer->tiles().pixel({10, 10}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({11, 10}).value_or(0U), 0x80000080U);
    QVERIFY(layer->tiles().pixel({30, 15}).value_or(1U) == 0U);
    history.redo();
    QCOMPARE(layer->tiles().pixel({30, 15}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({10, 10}).value_or(1U), 0U);
}

void TestTransformSession::cancelRestoresExactly()
{
    CanvasDocument doc;
    Layer* layer = nullptr;
    setup(doc, layer);
    layer->tiles().setPixel({5, 5}, 0xffff8000U);
    layer->tiles().setPixel({6, 5}, 0x40102030U);
    layer->tiles().setPixel({40, 40}, 0xff00ff00U);
    const auto before = snapshotLayer(layer);
    doc.setModified(false);
    const bool wasModified = doc.isModified();

    TransformSession session;
    QVERIFY(session.begin(&doc, nullptr));
    QVERIFY(session.preparePreview());
    transform::TransformState next = session.state();
    next.setRotationDegrees(43);
    next.setScale(1.7, 0.8);
    session.setState(next);
    session.cancel();

    QCOMPARE(snapshotLayer(layer), before);
    QCOMPARE(doc.isModified(), wasModified);
    QVERIFY(!session.isActive());
}

void TestTransformSession::identityCommitDoesNotAddHistory()
{
    CanvasDocument doc;
    Layer* layer = nullptr;
    setup(doc, layer);
    layer->tiles().setPixel({1, 1}, 0xffffffffU);
    UndoStack history;
    TransformSession session;
    QVERIFY(session.begin(&doc, &history));
    QVERIFY(session.preparePreview());
    QVERIFY(session.commit());
    QVERIFY(!history.canUndo());
    QCOMPARE(layer->tiles().pixel({1, 1}).value_or(0U), 0xffffffffU);
}

void TestTransformSession::scalePreservesAlpha()
{
    CanvasDocument doc;
    Layer* layer = nullptr;
    setup(doc, layer);
    for (int y = 10; y < 14; ++y)
        for (int x = 10; x < 14; ++x)
            layer->tiles().setPixel({x, y}, 0x80800000U);
    const auto before = layer->tiles().pixel({10, 10}).value_or(0U);
    TransformSession session;
    QVERIFY(session.begin(&doc, nullptr));
    QVERIFY(session.preparePreview());
    transform::TransformState next = session.state();
    next.setScale(0.5, 0.5);
    session.setState(next);
    QVERIFY(session.commit());
    const auto centre = layer->tiles().pixel({12, 12}).value_or(0U);
    QVERIFY((centre >> 24) > 0U);
    QVERIFY((centre >> 24) <= ((before >> 24) & 255U));
    QVERIFY(((centre >> 16) & 255U) <= (centre >> 24));
    // The original content was cleared once, not left behind as a duplicate.
    QCOMPARE(layer->tiles().pixel({10, 10}).value_or(0U), 0U);
}

void TestTransformSession::selectionMovesOnlySelectedPixels()
{
    CanvasDocument doc;
    Layer* layer = nullptr;
    setup(doc, layer, QSize(48, 48));
    for (int y = 10; y < 20; ++y)
        for (int x = 10; x < 20; ++x)
            layer->tiles().setPixel({x, y}, 0xffff0000U);
    layer->tiles().setPixel({30, 30}, 0xff00ff00U);
    doc.selection().applyRectMask(10, 10, 10, 10, std::vector<std::uint8_t>(100, 255),
                                  region::SelectionOp::Replace);
    doc.notifySelectionChanged();
    QVERIFY(doc.hasSelection());

    TransformSession session;
    QVERIFY(session.begin(&doc, nullptr));
    QVERIFY(session.preparePreview());
    transform::TransformState next = session.state();
    next.setTranslation(15, 0);
    session.setState(next);
    QVERIFY(session.commit());

    QCOMPARE(layer->tiles().pixel({25, 10}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({10, 10}).value_or(0U), 0U);
    // Outside the selection is untouched, including the green pixel.
    QCOMPARE(layer->tiles().pixel({30, 30}).value_or(0U), 0xff00ff00U);
    QVERIFY(doc.hasSelection());
    const auto b = doc.selection().bounds();
    QVERIFY(b.x >= 24 && b.x <= 26);
    QVERIFY(b.width >= 9 && b.width <= 11);
}

void TestTransformSession::offCanvasSelectionTransformsOutsideDocument()
{
    CanvasDocument doc;
    Layer* layer = nullptr;
    setup(doc, layer, QSize(64, 64));
    QVERIFY(doc.layers()->expandStorage(TileRect{-64, -64, 128, 128}));
    // Storage origins snap down to a tile multiple; the mask follows storage.
    QVERIFY(doc.selection().left() <= -64);
    QVERIFY(doc.selection().top() <= -64);
    layer->tiles().setPixel({-10, -10}, 0xffff0000U);
    doc.selection().applyRectMask(-20, -20, 20, 20,
                                  std::vector<std::uint8_t>(400, 255),
                                  region::SelectionOp::Replace);
    doc.notifySelectionChanged();
    QVERIFY(doc.hasSelection());

    TransformSession session;
    QVERIFY(session.begin(&doc, nullptr));
    QVERIFY(session.preparePreview());
    transform::TransformState next = session.state();
    next.setTranslation(40, 40);
    session.setState(next);
    QVERIFY(session.commit());

    QCOMPARE(layer->tiles().pixel({30, 30}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({-10, -10}).value_or(0U), 0U);
    QVERIFY(doc.hasSelection());
    const auto b = doc.selection().bounds();
    // The selection follows the one pixel of selected content, not the whole
    // rectangle used to select it.
    QVERIFY(b.x >= 28 && b.x <= 31);
    QVERIFY(b.width >= 1 && b.width <= 3);
    QCOMPARE(doc.width(), 64);
}

void TestTransformSession::negativeDestinationExpandsStorageLeftAndUp()
{
    CanvasDocument doc;
    Layer* layer = nullptr;
    setup(doc, layer);
    UndoStack history;
    layer->tiles().setPixel({20, 20}, 0xffff0000U);
    layer->tiles().setPixel({21, 21}, 0xff00ff00U);
    TransformSession session;
    QString error;
    QVERIFY(session.begin(&doc, &history, &error));
    QVERIFY(session.preparePreview(&error));
    transform::TransformState next = session.state();
    // Crosses well over one tile boundary in both negative directions.
    next.setTranslation(-300, -270);
    session.setState(next);
    QVERIFY2(session.commit(&error), qPrintable(error));
    // The storage origin snaps down to the tile grid; the artwork coordinate
    // itself stays exactly where the transform put it.
    QCOMPARE(static_cast<qint64>(layer->tiles().geometry().left()), qint64{-512});
    QCOMPARE(static_cast<qint64>(layer->tiles().geometry().top()), qint64{-256});
    QCOMPARE(static_cast<qint64>(layer->tiles().geometry().width()), qint64{576});
    QCOMPARE(static_cast<qint64>(layer->tiles().geometry().height()), qint64{320});
    QCOMPARE(layer->tiles().pixel({-280, -250}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({-279, -249}).value_or(0U), 0xff00ff00U);
    QCOMPARE(layer->tiles().pixel({20, 20}).value_or(1U), 0U);
    QCOMPARE(doc.width(), 64);
    QCOMPARE(doc.height(), 64);
    QCOMPARE(static_cast<qint64>(doc.layers()->storageBounds().left), qint64{-512});
    QCOMPARE(static_cast<qint64>(doc.layers()->storageBounds().top), qint64{-256});

    history.undo();
    QCOMPARE(layer->tiles().pixel({20, 20}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({21, 21}).value_or(0U), 0xff00ff00U);
    QCOMPARE(layer->tiles().pixel({-280, -250}).value_or(1U), 0U);
    history.redo();
    QCOMPARE(layer->tiles().pixel({-280, -250}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({20, 20}).value_or(1U), 0U);

    // Artwork that lives completely outside the document can be picked up and
    // moved back without any loss of its pixel coordinates or resolution.
    TransformSession back;
    QVERIFY2(back.begin(&doc, &history, &error), qPrintable(error));
    QCOMPARE(back.x(), -280);
    QCOMPARE(back.y(), -250);
    back.setBoxPosition(20, 20, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(back.commit(&error), qPrintable(error));
    QCOMPARE(layer->tiles().pixel({20, 20}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({21, 21}).value_or(0U), 0xff00ff00U);
    QCOMPARE(layer->tiles().pixel({-280, -250}).value_or(1U), 0U);
    QCOMPARE(doc.width(), 64);
    QCOMPARE(doc.height(), 64);
}

void TestTransformSession::offCanvasRightCommitExpandsStorage()
{
    CanvasDocument doc;
    Layer* layer = nullptr;
    setup(doc, layer);
    layer->tiles().setPixel({60, 60}, 0xffff0000U);
    TransformSession session;
    QVERIFY(session.begin(&doc, nullptr));
    QVERIFY(session.preparePreview());
    transform::TransformState next = session.state();
    next.setTranslation(100, 100);
    session.setState(next);
    QVERIFY(session.commit());
    QVERIFY(layer->tiles().geometry().width() > 64);
    QVERIFY(layer->tiles().geometry().height() > 64);
    QCOMPARE(layer->tiles().pixel({160, 160}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({60, 60}).value_or(0U), 0U);
    QCOMPARE(doc.width(), 64);
    QCOMPARE(doc.height(), 64);
}

void TestTransformSession::rotationCommitKeepsSourcePivot()
{
    CanvasDocument doc;
    Layer* layer = nullptr;
    setup(doc, layer, QSize(80, 80));
    for (int y = 30; y < 40; ++y)
        for (int x = 30; x < 40; ++x)
            layer->tiles().setPixel({x, y}, 0xffff0000U);
    TransformSession session;
    QVERIFY(session.begin(&doc, nullptr));
    QVERIFY(session.preparePreview());
    const auto pivot = session.state().pivot();
    transform::TransformState next = session.state();
    next.setRotationDegrees(90);
    session.setState(next);
    QVERIFY(session.commit());
    // A 90 degree rotation around the source centre leaves the centre occupied.
    QVERIFY(layer->tiles().pixel({static_cast<std::int64_t>(std::lround(pivot.x)),
                                  static_cast<std::int64_t>(std::lround(pivot.y))}).value_or(0U) != 0U);
    QCOMPARE(layer->tiles().pixel({25, 25}).value_or(0U), 0U);
}

QTEST_MAIN(TestTransformSession)
#include "TestTransformSession.moc"


void TestTransformSession::selectedLayersTransformTogetherAndUndoEverywhere()
{
    CanvasDocument doc;
    Layer* bottom = nullptr;
    setup(doc, bottom, QSize(64, 64));
    doc.layers()->addLayer();
    Layer* top = doc.layers()->layerAt(1);
    QVERIFY(top);
    bottom->setName(QStringLiteral("Ink"));
    top->setName(QStringLiteral("Colour"));
    top->setOpacity(0.5);
    top->setBlendMode(2);
    bottom->tiles().setPixel({10, 10}, 0xffff0000U);
    top->tiles().setPixel({30, 30}, 0xff00ff00U);
    doc.layers()->setSelectedLayerRows({0, 1});
    UndoStack history;
    TransformSession session;
    QVERIFY(session.begin(&doc, &history, nullptr));
    QCOMPARE(session.layerCount(), 2);
    QVERIFY(session.preparePreview());
    transform::TransformState next = session.state();
    next.setTranslation(5, 5);
    session.setState(next);
    QVERIFY(session.commit());

    QCOMPARE(bottom->tiles().pixel({15, 15}).value_or(0U), 0xffff0000U);
    QCOMPARE(top->tiles().pixel({35, 35}).value_or(0U), 0xff00ff00U);
    QCOMPARE(bottom->tiles().pixel({10, 10}).value_or(0U), 0U);
    QCOMPARE(top->tiles().pixel({30, 30}).value_or(0U), 0U);
    QCOMPARE(bottom->name(), QStringLiteral("Ink"));
    QCOMPARE(top->name(), QStringLiteral("Colour"));
    QCOMPARE(top->opacity(), 0.5);
    QCOMPARE(top->blendMode(), 2);
    QCOMPARE(history.undoText(), QStringLiteral("Transform"));

    history.undo();
    QCOMPARE(bottom->tiles().pixel({10, 10}).value_or(0U), 0xffff0000U);
    QCOMPARE(top->tiles().pixel({30, 30}).value_or(0U), 0xff00ff00U);
    QCOMPARE(bottom->tiles().pixel({15, 15}).value_or(0U), 0U);
    QCOMPARE(top->tiles().pixel({35, 35}).value_or(0U), 0U);
    history.redo();
    QCOMPARE(bottom->tiles().pixel({15, 15}).value_or(0U), 0xffff0000U);
    QCOMPARE(top->tiles().pixel({35, 35}).value_or(0U), 0xff00ff00U);
    QCOMPARE(doc.layers()->rowCount(), 2);
}

void TestTransformSession::hiddenLayerIgnoredUnlessRequested()
{
    CanvasDocument doc;
    Layer* bottom = nullptr;
    setup(doc, bottom, QSize(64, 64));
    doc.layers()->addLayer();
    Layer* top = doc.layers()->layerAt(1);
    bottom->tiles().setPixel({10, 10}, 0xffff0000U);
    top->tiles().setPixel({30, 30}, 0xff00ff00U);
    top->setVisible(false);
    doc.layers()->setSelectedLayerRows({0, 1});

    TransformSession session;
    QVERIFY(session.begin(&doc, nullptr, nullptr));
    QCOMPARE(session.layerCount(), 1);
    QVERIFY(session.preparePreview());
    transform::TransformState next = session.state();
    next.setTranslation(5, 5);
    session.setState(next);
    QVERIFY(session.commit());
    QCOMPARE(bottom->tiles().pixel({15, 15}).value_or(0U), 0xffff0000U);
    QCOMPARE(top->tiles().pixel({30, 30}).value_or(0U), 0xff00ff00U);

    doc.layers()->setSelectedLayerRows({0, 1});
    TransformSession hiddenSession;
    QVERIFY(hiddenSession.begin(&doc, nullptr, nullptr, true));
    QCOMPARE(hiddenSession.layerCount(), 2);
}


void TestTransformSession::multiLayerTransformPersistsAcrossSaveReopen()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("multi-transform.kb"));
    {
        CanvasDocument doc;
        Layer* bottom = nullptr;
        setup(doc, bottom, QSize(64, 64));
        doc.layers()->addLayer();
        Layer* top = doc.layers()->layerAt(1);
        bottom->setName(QStringLiteral("Ink"));
        top->setName(QStringLiteral("Colour"));
        top->setOpacity(0.5);
        top->setBlendMode(2);
        bottom->tiles().setPixel({10, 10}, 0xffff0000U);
        top->tiles().setPixel({30, 30}, 0x80008000U);
        doc.layers()->setSelectedLayerRows({0, 1});
        TransformSession session;
        QVERIFY(session.begin(&doc, nullptr, nullptr));
        QVERIFY(session.preparePreview());
        transform::TransformState next = session.state();
        next.setTranslation(-20, -10);
        session.setState(next);
        QVERIFY(session.commit());
        QVERIFY(bottom->tiles().geometry().left() < 0);
        QString error;
        QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    }
    QString error;
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded, qPrintable(error));
    QCOMPARE(loaded->layers()->rowCount(), 2);
    Layer* loadedTop = nullptr;
    Layer* loadedBottom = nullptr;
    for (int row = 0; row < loaded->layers()->rowCount(); ++row) {
        Layer* layer = loaded->layers()->layerAt(row);
        if (!layer) continue;
        if (layer->name() == QStringLiteral("Colour")) loadedTop = layer;
        else if (layer->name() == QStringLiteral("Ink")) loadedBottom = layer;
    }
    QVERIFY(loadedTop && loadedBottom);
    QCOMPARE(loadedTop->opacity(), 0.5);
    QCOMPARE(loadedTop->blendMode(), 2);
    QCOMPARE(loadedTop->tiles().pixel({10, 20}).value_or(0U), 0x80008000U);
    QCOMPARE(loadedBottom->tiles().pixel({-10, 0}).value_or(0U), 0xffff0000U);
    QCOMPARE(loaded->width(), 64);
}


void TestTransformSession::multiLayerCancelRestoresEveryLayer()
{
    CanvasDocument doc;
    Layer* bottom = nullptr;
    setup(doc, bottom, QSize(64, 64));
    doc.layers()->addLayer();
    Layer* top = doc.layers()->layerAt(1);
    bottom->tiles().setPixel({12, 12}, 0xffff0000U);
    top->tiles().setPixel({32, 32}, 0x80008000U);
    doc.layers()->setSelectedLayerRows({0, 1});
    doc.setModified(false);
    TransformSession session;
    QVERIFY(session.begin(&doc, nullptr, nullptr));
    QVERIFY(session.preparePreview());
    transform::TransformState next = session.state();
    next.setRotationDegrees(30.0);
    next.setTranslation(7, -3);
    session.setState(next);
    session.cancel();
    QCOMPARE(bottom->tiles().pixel({12, 12}).value_or(0U), 0xffff0000U);
    QCOMPARE(top->tiles().pixel({32, 32}).value_or(0U), 0x80008000U);
    QCOMPARE(bottom->tiles().allocatedTiles(), std::size_t(1));
    QCOMPARE(top->tiles().allocatedTiles(), std::size_t(1));
    QCOMPARE(doc.isModified(), false);
}

void TestTransformSession::lockedSelectedLayerIsRefusedWithoutChangingAnything()
{
    CanvasDocument doc;
    Layer* bottom = nullptr;
    setup(doc, bottom, QSize(64, 64));
    doc.layers()->addLayer();
    Layer* top = doc.layers()->layerAt(1);
    bottom->tiles().setPixel({10, 10}, 0xffff0000U);
    top->tiles().setPixel({30, 30}, 0xff00ff00U);
    top->setLocked(true);
    doc.layers()->setSelectedLayerRows({0, 1});
    TransformSession session;
    QString error;
    QVERIFY(!session.begin(&doc, nullptr, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!session.isActive());
    QCOMPARE(bottom->tiles().pixel({10, 10}).value_or(0U), 0xffff0000U);
    QCOMPARE(top->tiles().pixel({30, 30}).value_or(0U), 0xff00ff00U);
}


void TestTransformSession::referenceToggleDuringPreviewRefusesCommit()
{
    CanvasDocument doc;
    Layer* layer = nullptr;
    setup(doc, layer);
    QCOMPARE(layer->tiles().setPixel({10, 10}, 0xffff0000U), SparseTileStore::WriteResult::Changed);
    doc.setModified(false);

    UndoStack history;
    TransformSession session;
    QString error;
    QVERIFY2(session.begin(&doc, &history, &error), qPrintable(error));
    QVERIFY(session.preparePreview(&error));
    transform::TransformState next = session.state();
    next.setTranslation(20, 5);
    session.setState(next);

    // The layer becomes a reference after the session began. Commit must
    // restore the captured source instead of writing transformed pixels.
    doc.layers()->setLayerReference(0, true);
    QVERIFY(!session.commit(&error));
    QVERIFY2(error.contains(QStringLiteral("reference"), Qt::CaseInsensitive), qPrintable(error));
    QCOMPARE(layer->tiles().pixel({10, 10}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({30, 15}).value_or(1U), 0U);
    QVERIFY(!history.canUndo());
    QVERIFY(!doc.isModified());
    QVERIFY(!session.isActive());
}

void TestTransformSession::multiLayerSelectionMovesOnlySelectedArtwork()
{
    CanvasDocument doc;
    Layer* bottom = nullptr;
    setup(doc, bottom, QSize(64, 64));
    doc.layers()->addLayer();
    Layer* top = doc.layers()->layerAt(1);
    bottom->tiles().setPixel({10, 10}, 0xffff0000U);
    bottom->tiles().setPixel({50, 50}, 0xff00ff00U);
    top->tiles().setPixel({30, 30}, 0xff0000ffU);
    top->tiles().setPixel({55, 55}, 0xffffff00U);
    doc.selection().applyRectMask(0, 0, 40, 40,
                                  std::vector<std::uint8_t>(1600, 255),
                                  region::SelectionOp::Replace);
    doc.notifySelectionChanged();
    doc.layers()->setSelectedLayerRows({0, 1});
    TransformSession session;
    QVERIFY(session.begin(&doc, nullptr, nullptr));
    QVERIFY(session.preparePreview());
    transform::TransformState next = session.state();
    next.setTranslation(5, 5);
    session.setState(next);
    QVERIFY(session.commit());
    QCOMPARE(bottom->tiles().pixel({15, 15}).value_or(0U), 0xffff0000U);
    QCOMPARE(top->tiles().pixel({35, 35}).value_or(0U), 0xff0000ffU);
    QCOMPARE(bottom->tiles().pixel({10, 10}).value_or(0U), 0U);
    QCOMPARE(top->tiles().pixel({30, 30}).value_or(0U), 0U);
    QCOMPARE(bottom->tiles().pixel({50, 50}).value_or(0U), 0xff00ff00U);
    QCOMPARE(top->tiles().pixel({55, 55}).value_or(0U), 0xffffff00U);
    QVERIFY(doc.hasSelection());
}
