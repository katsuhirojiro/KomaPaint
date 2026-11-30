#include <QtTest/QtTest>
#include "app/CanvasViewport.h"
#include "app/WorkspaceState.h"
#include "canvas/CanvasDocument.h"
#include "history/UndoStack.h"
#include "layers/Layer.h"
#include "layers/LayerModel.h"

#include <vector>

using namespace komapaint;

class TestTransformViewport : public QObject {
    Q_OBJECT
private slots:
    void dragInsideMovesAndCommitsOnce();
    void escapeCancelsAndRestores();
    void offCanvasContentIsPaintedOutsideTheDocument();
    void dragIntoNegativeStorageCommitsAndPaints();
    void fourOffCanvasDirectionsRenderAtAnyZoomAndPan();
    void selectedLayersShareOneViewportBoundary();
};

namespace {
input::RawPointerEvent mouseEvent(const QPointF& view, input::PointerPhase phase,
                                 std::uint64_t& timestamp)
{
    input::RawPointerEvent raw;
    raw.deviceId = 1;
    raw.pointerId = 1;
    raw.timestampNs = timestamp;
    timestamp += 8'000'000;
    raw.pointerType = input::PointerType::Mouse;
    raw.backend = input::InputBackend::QtNative;
    raw.phase = phase;
    raw.viewX = view.x();
    raw.viewY = view.y();
    raw.buttons = phase == input::PointerPhase::Up ? 0U : 1U;
    raw.pressure = 1.0;
    return raw;
}
}

void TestTransformViewport::dragInsideMovesAndCommitsOnce()
{
    CanvasDocument doc;
    doc.setSize(QSize(128, 128));
    auto* layer = doc.layers()->layerAt(0);
    for (int y = 40; y < 70; ++y)
        for (int x = 40; x < 80; ++x)
            layer->tiles().setPixel({x, y}, 0xffff0000U);
    UndoStack history;
    CanvasViewport view;
    view.setWidth(400);
    view.setHeight(400);
    view.setDocument(&doc);
    view.setHistory(&history);
    view.fit();
    view.setActiveTool(QStringLiteral("transform"));
    QVERIFY(view.transformActive());
    QCOMPARE(view.transformWidth(), 40);
    QCOMPARE(view.transformHeight(), 30);

    std::uint64_t ts = 1;
    const QPointF start = view.documentToViewport(70, 50);
    const QPointF finish = view.documentToViewport(90, 100);
    view.injectRawPointerEvent(mouseEvent(start, input::PointerPhase::Down, ts));
    view.injectRawPointerEvent(mouseEvent(finish, input::PointerPhase::Move, ts));
    view.injectRawPointerEvent(mouseEvent(finish, input::PointerPhase::Up, ts));
    QVERIFY(view.transformPreviewing());
    QVERIFY(view.transformCanCommit());
    QVERIFY(!history.canUndo());
    QVERIFY(view.commitTransform());
    QVERIFY(history.canUndo());
    QCOMPARE(history.undoText(), QStringLiteral("Transform"));
    QCOMPARE(layer->tiles().pixel({60, 90}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({40, 40}).value_or(0U), 0U);
    history.undo();
    QCOMPARE(layer->tiles().pixel({40, 40}).value_or(0U), 0xffff0000U);
    QCOMPARE(layer->tiles().pixel({60, 90}).value_or(0U), 0U);
}

void TestTransformViewport::escapeCancelsAndRestores()
{
    CanvasDocument doc;
    doc.setSize(QSize(128, 128));
    auto* layer = doc.layers()->layerAt(0);
    for (int y = 20; y < 40; ++y)
        for (int x = 20; x < 50; ++x)
            layer->tiles().setPixel({x, y}, 0xff00ff00U);
    CanvasViewport view;
    view.setWidth(400);
    view.setHeight(400);
    view.setDocument(&doc);
    view.fit();
    view.setActiveTool(QStringLiteral("transform"));
    QVERIFY(view.transformActive());
    std::uint64_t ts = 1;
    const QPointF start = view.documentToViewport(42, 33);
    const QPointF finish = view.documentToViewport(72, 43);
    view.injectRawPointerEvent(mouseEvent(start, input::PointerPhase::Down, ts));
    view.injectRawPointerEvent(mouseEvent(finish, input::PointerPhase::Move, ts));
    view.injectRawPointerEvent(mouseEvent(finish, input::PointerPhase::Up, ts));
    QVERIFY(view.transformPreviewing());
    view.cancelTransform();
    QCOMPARE(layer->tiles().pixel({20, 20}).value_or(0U), 0xff00ff00U);
    QCOMPARE(layer->tiles().pixel({50, 30}).value_or(1U), 0U);
    QVERIFY(!view.transformPreviewing());
}

void TestTransformViewport::offCanvasContentIsPaintedOutsideTheDocument()
{
    CanvasDocument doc;
    doc.setSize(QSize(64, 64));
    auto* layer = doc.layers()->layerAt(0);
    for (int y = 10; y < 50; ++y)
        for (int x = 10; x < 50; ++x)
            layer->tiles().setPixel({x, y}, 0xffff0000U);
    CanvasViewport view;
    view.setWidth(400);
    view.setHeight(400);
    view.setDocument(&doc);
    view.fit();
    view.setZoom(300);
    view.setActiveTool(QStringLiteral("transform"));
    QVERIFY(view.transformActive());
    std::uint64_t ts = 1;
    view.injectRawPointerEvent(mouseEvent(view.documentToViewport(25, 25), input::PointerPhase::Down, ts));
    view.injectRawPointerEvent(mouseEvent(view.documentToViewport(70, 25), input::PointerPhase::Move, ts));
    view.injectRawPointerEvent(mouseEvent(view.documentToViewport(70, 25), input::PointerPhase::Up, ts));
    QVERIFY(view.commitTransform());
    QVERIFY(layer->tiles().geometry().width() > 64);
    view.refreshNow();
    const QPointF outside = view.documentToViewport(70, 15);
    const QColor pixel = view.frameSnapshot().pixelColor(qRound(outside.x()), qRound(outside.y()));
    QCOMPARE(pixel, QColor(Qt::red));
    QCOMPARE(doc.width(), 64);
}

void TestTransformViewport::fourOffCanvasDirectionsRenderAtAnyZoomAndPan()
{
    CanvasDocument doc;
    doc.setSize(QSize(64, 64));
    QVERIFY(doc.layers()->expandStorage(TileRect{-96, -96, 256, 256}));
    auto* layer = doc.layers()->layerAt(0);
    layer->tiles().setPixel({-80, -80}, 0xffff0000U); // top-left
    layer->tiles().setPixel({140, -80}, 0xff00ff00U); // top-right
    layer->tiles().setPixel({-80, 140}, 0xff0000ffU); // bottom-left
    layer->tiles().setPixel({140, 140}, 0xffffff00U); // bottom-right
    CanvasViewport view;
    view.setWidth(300);
    view.setHeight(300);
    view.setHistory(nullptr);
    view.setDocument(&doc);
    view.fit();
    view.setZoom(400);
    const auto checkAt = [&](int x, int y, QColor expected) {
        const QPointF p = view.documentToViewport(x, y);
        view.panBy(150.0 - p.x(), 150.0 - p.y());
        view.refreshNow();
        const QColor pixel = view.frameSnapshot().pixelColor(150, 150);
        QCOMPARE(pixel, expected);
    };
    checkAt(-80, -80, QColor(Qt::red));
    checkAt(140, -80, QColor(Qt::green));
    checkAt(-80, 140, QColor(Qt::blue));
    checkAt(140, 140, QColor(Qt::yellow));
    QCOMPARE(doc.width(), 64);
    QCOMPARE(doc.height(), 64);
}

void TestTransformViewport::dragIntoNegativeStorageCommitsAndPaints()
{
    CanvasDocument doc;
    doc.setSize(QSize(64, 64));
    auto* layer = doc.layers()->layerAt(0);
    for (int y = 10; y < 50; ++y)
        for (int x = 10; x < 50; ++x)
            layer->tiles().setPixel({x, y}, 0xffff0000U);
    CanvasViewport view;
    view.setWidth(400);
    view.setHeight(400);
    view.setDocument(&doc);
    view.setHistory(nullptr);
    view.fit();
    view.setZoom(200);
    view.setActiveTool(QStringLiteral("transform"));
    QVERIFY(view.transformActive());
    std::uint64_t ts = 1;
    // Start away from the pivot at the box centre, which is a separate handle.
    view.injectRawPointerEvent(mouseEvent(view.documentToViewport(40, 25), input::PointerPhase::Down, ts));
    view.injectRawPointerEvent(mouseEvent(view.documentToViewport(-30, -45), input::PointerPhase::Move, ts));
    view.injectRawPointerEvent(mouseEvent(view.documentToViewport(-30, -45), input::PointerPhase::Up, ts));
    QVERIFY(view.transformPreviewing());
    QVERIFY(view.commitTransform());
    QVERIFY(layer->tiles().geometry().left() < 0);
    QVERIFY(layer->tiles().geometry().top() < 0);
    QCOMPARE(layer->tiles().pixel({-30, -45}).value_or(0U), 0xffff0000U);
    view.refreshNow();
    const QPointF outside = view.documentToViewport(-30, -45);
    const QColor pixel = view.frameSnapshot().pixelColor(qRound(outside.x()), qRound(outside.y()));
    QCOMPARE(pixel, QColor(Qt::red));
    QCOMPARE(doc.width(), 64);
    QCOMPARE(doc.height(), 64);
}

QTEST_MAIN(TestTransformViewport)
#include "TestTransformViewport.moc"


void TestTransformViewport::selectedLayersShareOneViewportBoundary()
{
    CanvasDocument doc;
    doc.setSize(QSize(64, 64));
    doc.layers()->addLayer();
    Layer* top = doc.layers()->layerAt(0);
    Layer* bottom = doc.layers()->layerAt(1);
    bottom->tiles().setPixel({10, 10}, 0xffff0000U);
    top->tiles().setPixel({50, 50}, 0xff0000ffU);
    doc.layers()->setSelectedLayerRows({0, 1});
    UndoStack history;
    CanvasViewport view;
    view.setWidth(400);
    view.setHeight(400);
    view.setHistory(&history);
    view.setDocument(&doc);
    view.fit();
    view.setZoom(200);
    view.setActiveTool(QStringLiteral("transform"));
    QVERIFY(view.transformActive());
    QCOMPARE(view.transformLayerCount(), 2);
    std::uint64_t ts = 1;
    // Away from the shared pivot and the edge/corner handles.
    view.injectRawPointerEvent(mouseEvent(view.documentToViewport(20, 20), input::PointerPhase::Down, ts));
    view.injectRawPointerEvent(mouseEvent(view.documentToViewport(25, 25), input::PointerPhase::Move, ts));
    view.injectRawPointerEvent(mouseEvent(view.documentToViewport(25, 25), input::PointerPhase::Up, ts));
    QVERIFY(view.commitTransform());
    QCOMPARE(bottom->tiles().pixel({15, 15}).value_or(0U), 0xffff0000U);
    QCOMPARE(top->tiles().pixel({55, 55}).value_or(0U), 0xff0000ffU);
    QCOMPARE(history.undoText(), QStringLiteral("Transform"));
    history.undo();
    QCOMPARE(bottom->tiles().pixel({10, 10}).value_or(0U), 0xffff0000U);
    QCOMPARE(top->tiles().pixel({50, 50}).value_or(0U), 0xff0000ffU);
}
