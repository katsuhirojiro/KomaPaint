#include <QtTest/QtTest>
#include "app/CanvasViewport.h"
#include "app/CanvasToolExecutor.h"
#include "app/MixerSurfaceItem.h"
#include "app/WorkspaceState.h"
#include "app/DockModel.h"
#include "app/PanelManager.h"
#include "core/ApplicationConfig.h"
#include "core/Settings.h"
#include "core/NewProjectSettings.h"
#include "input/TabletInputSettings.h"
#include <QQmlEngine>
#include <QQmlContext>
#include <QQmlComponent>
#include <QQuickWindow>
#include <QPainter>
#include <QElapsedTimer>
#include <QPointingDevice>
#include <QTouchEvent>
#include <QSGRendererInterface>
#include <algorithm>
#include "canvas/CanvasDocument.h"
#include "files/DocumentFile.h"
#include "layers/Layer.h"
#include "region/RegionEngine.h"
#include <QTemporaryDir>
#include <QtMath>
#include <cmath>

using namespace komapaint;
namespace {

// Panels live inside the docking workspace, which creates them from Loaders, so
// they are found through the visual tree rather than through QObject parents.
QQuickItem* findVisual(QQuickItem* from, const QString& name)
{
    if (!from) return nullptr;
    if (from->objectName() == name) return from;
    for (auto* child : from->childItems())
        if (auto* found = findVisual(child, name)) return found;
    return nullptr;
}

}  // namespace

class TestCanvasViewport : public QObject {
    Q_OBJECT
private slots:
    void navigationAndVisibleTiles();
    void previewSamplingClassification();
    void experimentalInkTransaction_data();
    void experimentalInkTransaction();
    void smallSolidProductionTransaction();
    void smallSolidInputToFrame();
    void smallSolidZoomReference();
    void causalCurveViewport();
    void adaptiveCurveViewportComparison();
    void previewDisplayScaleClassification();
    void nativeDprFrameReference();
    void dirtyAndLayers();
    void blendModeChangesInvalidateComposite();
    void brushInputAndLayerRules();
    void regionReferenceSetUsesExactSelection();
    void referenceProtectsAllExecutorPaths();
    void traditionalMediaStrokeRendersAndUsesMaterialHistory();
    void brushEngineBoundaryAndNonDestructiveSwitching();
    void watercolourCleanWaterAndPaintLiftingInViewport();
    void strokeFailureDiagnostics();
    void largestBrushStrokesAndPressure_data();
    void largestBrushStrokesAndPressure();
    void compositeCacheAccounting();
    void qmlMouseStroke();
    void touchCancellationDoesNotLeaveStrokeOrCancelPen();
    void speedSettingsReachViewportRasterizer();
    void speedDynamicsSettingsRoundTrip();
    void actualWindowShortcuts();
};
// Compare the production frame with independently drawn references at a
// fractional zoom. This classifies display resampling separately from tile ink;
// it does not imply which stage caused any physical-device report.
void TestCanvasViewport::previewSamplingClassification()
{
    CanvasDocument doc; doc.setSize(QSize(128,128)); doc.setTransparentBackground(false);
    CanvasViewport view; view.setWidth(360); view.setHeight(360); view.setDocument(&doc);
    view.refreshNow(); view.setZoom(225); view.refreshNow();
    QImage source(128,128,QImage::Format_ARGB32_Premultiplied); source.fill(Qt::white);
    auto* layer=doc.layers()->layerAt(0);
    for (int x=18;x<110;++x) {
        const int y=35+(x-18)/2;
        for(int k=0;k<2;++k) {
            source.setPixel(x,y+k,0xff000000U);
            QCOMPARE(layer->tiles().setPixel({x,y+k},0xff000000U), SparseTileStore::WriteResult::Changed);
        }
    }
    for (qreal zoom : {125., 150., 225., 325.}) {
        view.setZoom(zoom);
        for (QPointF pan : {QPointF(0,0), QPointF(.25,.5)}) {
            view.panBy(pan.x(),pan.y()); view.refreshNow();
            const QPointF origin=view.documentToViewport(0,0);
            const qreal scale=zoom/100.;
            const auto reference=[&](bool smooth) {
                QImage out(360,360,QImage::Format_ARGB32_Premultiplied); out.fill(Qt::white);
                QPainter p(&out); p.setRenderHint(QPainter::SmoothPixmapTransform,smooth);
                p.translate(origin); p.scale(scale,scale); p.drawImage(QPointF(0,0),source);
                p.end(); return out;
            };
            const QImage nearest=reference(false), filtered=reference(true), frame=view.frameSnapshot();
            int differentToNearest=0, filteringDifferences=0;
            const QRectF interior(origin+QPointF(25,25)*scale, QSizeF(75*scale,75*scale));
            const QRect area=interior.toAlignedRect().intersected(frame.rect());
            for(int y=area.top();y<=area.bottom();++y) for(int x=area.left();x<=area.right();++x) {
                differentToNearest += frame.pixel(x,y) != nearest.pixel(x,y);
                filteringDifferences += nearest.pixel(x,y) != filtered.pixel(x,y);
            }
            qInfo() << "preview zoom" << zoom << "pan" << pan << "nearest mismatch" << differentToNearest << "filter differences" << filteringDifferences;
            QCOMPARE(differentToNearest,0);
            QVERIFY(filteringDifferences > 0);
            // Navigation/presentation must never mutate the authoritative raster.
            for(int x=18;x<110;++x) QCOMPARE(layer->tiles().pixel({x,35+(x-18)/2}).value(),0xff000000U);
            view.panBy(-pan.x(),-pan.y());
        }
    }
}

// This exercises a real Quick window at the process's QT_SCALE_FACTOR, in
// addition to the logical frame test. Offscreen software output is not a
// physical display or evidence of the Redmi scene graph's sampling policy.
void TestCanvasViewport::previewDisplayScaleClassification()
{
    CanvasDocument doc; doc.setSize(QSize(128,128)); doc.setTransparentBackground(false);
    auto* layer=doc.layers()->layerAt(0);
    for(int x=18;x<110;++x) {
        const int y=35+(x-18)/2;
        QCOMPARE(layer->tiles().setPixel({x,y},0xff000000U),SparseTileStore::WriteResult::Changed);
    }
    QQuickWindow window; window.resize(360,360);
    auto* view=new CanvasViewport(window.contentItem()); view->setWidth(360); view->setHeight(360);
    view->setDocument(&doc); view->setZoom(225); view->panBy(.25,.5); view->refreshNow();
    window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window)); QTest::qWait(80);
    const QImage grab=window.grabWindow(); QVERIFY(!grab.isNull());
    const qreal dpr=window.devicePixelRatio(); QVERIFY(dpr>=1);
    const QImage frame=view->frameSnapshot(); QVERIFY(!frame.isNull());
    int nearestDifferences=0, filteredDifferences=0, compareCount=0;
    const QImage nearest=frame.scaled(grab.size(),Qt::IgnoreAspectRatio,Qt::FastTransformation);
    const QImage filtered=frame.scaled(grab.size(),Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    const QPointF origin=view->documentToViewport(0,0);
    const QRectF logical(origin+QPointF(25,25)*2.25,QSizeF(75*2.25,75*2.25));
    const QRect area=QRectF(logical.x()*dpr,logical.y()*dpr,logical.width()*dpr,logical.height()*dpr)
        .toAlignedRect().intersected(grab.rect());
    for(int y=area.top();y<=area.bottom();++y) for(int x=area.left();x<=area.right();++x) {
        nearestDifferences+=grab.pixel(x,y)!=nearest.pixel(x,y);
        filteredDifferences+=grab.pixel(x,y)!=filtered.pixel(x,y); ++compareCount;
    }
    QVERIFY(compareCount>0);
    qInfo() << "display scale" << dpr << "nearest mismatches" << nearestDifferences
            << "filtered mismatches" << filteredDifferences << "samples" << compareCount;
    for(int x=18;x<110;++x) QCOMPARE(layer->tiles().pixel({x,35+(x-18)/2}).value(),0xff000000U);
}

// Compare the actual opt-in viewport frame with independently transformed
// document pixels at physical display resolution. This isolates the extra
// logical-frame resampling stage; it does not reconstruct missing subpixels.
void TestCanvasViewport::nativeDprFrameReference()
{
    struct RestoreEnv {
        QByteArray old=qgetenv("KOMAPAINT_NATIVE_DPR_FRAME");
        bool existed=qEnvironmentVariableIsSet("KOMAPAINT_NATIVE_DPR_FRAME");
        ~RestoreEnv() { if(existed) qputenv("KOMAPAINT_NATIVE_DPR_FRAME",old);
                        else qunsetenv("KOMAPAINT_NATIVE_DPR_FRAME"); }
    } restore;
    qunsetenv("KOMAPAINT_NATIVE_DPR_FRAME");
    CanvasDocument doc; doc.setSize(QSize(128,128)); doc.setTransparentBackground(false);
    auto* layer=doc.layers()->layerAt(0);
    QImage source(128,128,QImage::Format_ARGB32_Premultiplied); source.fill(Qt::white);
    for(int x=18;x<110;++x) {
        const int y=35+(x-18)/2;
        source.setPixel(x,y,0xff000000U);
        QCOMPARE(layer->tiles().setPixel({x,y},0xff000000U),SparseTileStore::WriteResult::Changed);
    }
    QQuickWindow window; window.resize(360,360);
    auto* view=new CanvasViewport(window.contentItem()); view->setWidth(360); view->setHeight(360);
    view->setDocument(&doc); window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
    const qreal dpr=window.effectiveDevicePixelRatio();
    if (dpr <= 1.0) QSKIP("Native-scale comparison requires a device pixel ratio above one");
    bool strictlyBetter=false;
    for(int zoom : {100,175,300}) {
        view->setZoom(zoom); view->panBy(.25,.5); view->refreshNow();
        const QImage old=view->frameSnapshot();
        QCOMPARE(old.devicePixelRatio(),qreal(1));
        qputenv("KOMAPAINT_NATIVE_DPR_FRAME","1"); view->refreshNow();
        const QImage frame=view->frameSnapshot();
        QCOMPARE(frame.devicePixelRatio(),dpr);
        QCOMPARE(frame.size(),QSize(qCeil(360*dpr),qCeil(360*dpr)));
        QImage reference(frame.size(),QImage::Format_ARGB32_Premultiplied);
        reference.setDevicePixelRatio(dpr); reference.fill(Qt::white);
        QPainter painter(&reference);
        const QPointF origin=view->documentToViewport(0,0);
        const qreal scale=zoom/100.;
        painter.translate(origin); painter.scale(scale,scale); painter.drawImage(QPointF(0,0),source);
        painter.end();
        const QImage enlarged=old.scaled(frame.size(),Qt::IgnoreAspectRatio,Qt::FastTransformation);
        const QRect area=QRectF((origin.x()+25*scale)*dpr,(origin.y()+25*scale)*dpr,
                               75*scale*dpr,75*scale*dpr).toAlignedRect().intersected(frame.rect());
        int oldErrors=0,nativeErrors=0;
        for(int y=area.top();y<=area.bottom();++y) for(int x=area.left();x<=area.right();++x) {
            oldErrors += enlarged.pixel(x,y)!=reference.pixel(x,y);
            nativeErrors += frame.pixel(x,y)!=reference.pixel(x,y);
        }
        qInfo() << "MEASURE native_dpr_frame" << "dpr" << dpr << "zoom" << zoom
                << "old_pixel_mismatches" << oldErrors << "native_pixel_mismatches" << nativeErrors
                << "old_bytes" << old.sizeInBytes() << "native_bytes" << frame.sizeInBytes();
        QCOMPARE(nativeErrors,0);
        QVERIFY(nativeErrors<=oldErrors); strictlyBetter |= nativeErrors<oldErrors;
        // Verify the Quick window actually presents this physical-resolution
        // frame, not just that the offscreen backing image is correct.
        QTest::qWait(80);
        const QImage displayed=window.grabWindow(); QVERIFY(!displayed.isNull());
        QCOMPARE(displayed.size(),frame.size());
        int displayErrors=0;
        for(int y=area.top();y<=area.bottom();++y) for(int x=area.left();x<=area.right();++x)
            displayErrors += displayed.pixel(x,y)!=reference.pixel(x,y);
        qInfo() << "MEASURE native_dpr_visible" << "dpr" << dpr << "zoom" << zoom
                << "pixel_mismatches" << displayErrors;
        QCOMPARE(displayErrors,0);
        qunsetenv("KOMAPAINT_NATIVE_DPR_FRAME"); view->panBy(-.25,-.5);
    }
    QVERIFY(strictlyBetter);
    // A bounded paired CPU measurement of the same full-frame pan refresh.
    // This excludes scene-graph presentation and is not input-to-photon latency.
    view->setZoom(175);
    for (int mode : {0,1}) {
        if (mode) qputenv("KOMAPAINT_NATIVE_DPR_FRAME","1");
        else qunsetenv("KOMAPAINT_NATIVE_DPR_FRAME");
        view->refreshNow();
        std::vector<qint64> elapsed; elapsed.reserve(30);
        for (int i=0;i<35;++i) {
            QElapsedTimer timer; timer.start();
            view->panBy((i&1) ? -.125 : .125, 0); view->refreshNow();
            if(i>=5) elapsed.push_back(timer.nsecsElapsed()/1000);
        }
        std::sort(elapsed.begin(),elapsed.end());
        qInfo() << "MEASURE native_dpr_cpu" << "dpr" << dpr << "native" << mode
                << "refresh_p50_us" << elapsed[elapsed.size()/2]
                << "refresh_p95_us" << elapsed[(elapsed.size()*95-1)/100];
    }
    for(int x=18;x<110;++x) QCOMPARE(layer->tiles().pixel({x,35+(x-18)/2}).value(),0xff000000U);
}

void TestCanvasViewport::experimentalInkTransaction_data()
{
    QTest::addColumn<bool>("useSpans");
    QTest::newRow("scalar") << false;
    QTest::newRow("spans") << true;
}

void TestCanvasViewport::experimentalInkTransaction()
{
#ifndef KOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK
    QSKIP("Continuous ink is excluded from production builds");
#endif
    QFETCH(bool,useSpans);
    // Environment opt-ins are development-only and scoped on test failure.
    struct Env { const char* name; QByteArray previous; bool present;
        explicit Env(const char* n):name(n),previous(qgetenv(n)),present(qEnvironmentVariableIsSet(n)) {}
        ~Env() { if(present) qputenv(name,previous); else qunsetenv(name); } };
    Env ink("KOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK"), spans("KOMAPAINT_EXPERIMENTAL_CONTINUOUS_SPANS");
    qputenv("KOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK","1");
    qputenv("KOMAPAINT_EXPERIMENTAL_CONTINUOUS_SPANS",useSpans?"1":"0");
    CanvasDocument doc; doc.setSize(QSize(160,128)); doc.setTransparentBackground(true);
    UndoStack history; CanvasViewport view; view.setWidth(320); view.setHeight(256);
    view.setHistory(&history); view.setDocument(&doc); view.refreshNow();
    BrushSettings brush; brush.setSize(8); brush.setHardness(100); brush.setOpacity(100);
    brush.setFlow(100); brush.setPressureOpacity(0); brush.setPressureSize(0); brush.setPressureFlow(0);
    auto* layer=doc.layers()->layerAt(0);
    const QPointF a=view.documentToViewport(20.25,30.25), z=view.documentToViewport(100.25,30.25);
    QVERIFY(view.beginStroke(a.x(),a.y(),1,&brush,Qt::black));
    view.continueStroke(z.x(),z.y(),1);
    const auto during=layer->tiles().pixel({40,34}).value();
    QCOMPARE(during >> 24, 64U); // sampled swept-disc edge, not legacy dab accumulation
    view.refreshNow(); const QImage liveFrame=view.frameSnapshot();
    view.endStroke(z.x(),z.y(),1);
    QCOMPARE(layer->tiles().pixel({40,34}).value(),during);
    view.refreshNow(); QCOMPARE(view.frameSnapshot(),liveFrame);
    QVERIFY(history.canUndo()); history.undo();
    QCOMPARE(layer->tiles().pixel({40,34}).value(),0U);
    QVERIFY(history.canRedo()); history.redo();
    QCOMPARE(layer->tiles().pixel({40,34}).value(),during);
    QVERIFY(view.beginStroke(a.x(),a.y(),1,&brush,Qt::red));
    view.continueStroke(z.x(),z.y(),1); view.cancelStroke();
    QCOMPARE(layer->tiles().pixel({40,34}).value(),during);

    // Fail admission after some pixels have been written. The viewport must
    // roll back the entire stroke and preserve the preceding undoable artwork.
    auto budget=doc.layers()->documentBudget(); const auto oldLimit=budget->limit();
    QSignalSpy errors(&view,&CanvasViewport::strokeError);
    const QPointF p=view.documentToViewport(20.25,90.25), q=view.documentToViewport(100.25,90.25);
    QVERIFY(view.beginStroke(p.x(),p.y(),1,&brush,Qt::red));
    QVERIFY(budget->setLimit(budget->usedBytes()));
    view.continueStroke(q.x(),q.y(),1);
    QVERIFY(budget->setLimit(oldLimit));
    QCOMPARE(errors.size(),1);
    QCOMPARE(layer->tiles().pixel({20,90}).value(),0U);
    QCOMPARE(layer->tiles().pixel({40,34}).value(),during);
    QVERIFY(history.canUndo()); history.undo();
    QCOMPARE(layer->tiles().pixel({40,34}).value(),0U);
}

void TestCanvasViewport::smallSolidProductionTransaction()
{
    struct Env { QByteArray old=qgetenv("KOMAPAINT_SMALL_SOLID_COVERAGE"); bool present=qEnvironmentVariableIsSet("KOMAPAINT_SMALL_SOLID_COVERAGE");
        ~Env() { if(present) qputenv("KOMAPAINT_SMALL_SOLID_COVERAGE",old); else qunsetenv("KOMAPAINT_SMALL_SOLID_COVERAGE"); } } env;
    qputenv("KOMAPAINT_SMALL_SOLID_COVERAGE","1");
    CanvasDocument doc; doc.setSize(QSize(160,128)); doc.setTransparentBackground(true);
    UndoStack history; CanvasViewport view; view.setWidth(320); view.setHeight(256);
    view.setHistory(&history); view.setDocument(&doc); view.refreshNow();
    BrushSettings brush; brush.setSize(2); brush.setHardness(100); brush.setOpacity(100);
    brush.setFlow(100); brush.setPressureOpacity(0); brush.setPressureSize(0); brush.setPressureFlow(0);
    auto* layer=doc.layers()->layerAt(0);
    const QPointF a=view.documentToViewport(20.25,30.25), z=view.documentToViewport(100.25,30.25);
    QVERIFY(view.beginStroke(a.x(),a.y(),1,&brush,Qt::black));
    view.continueStroke(z.x(),z.y(),1);
    const auto during=layer->tiles().pixel({40,31}).value();
    QCOMPARE(during >> 24, 64U);
    view.refreshNow(); const QImage live=view.frameSnapshot();
    view.endStroke(z.x(),z.y(),1); view.refreshNow(); QCOMPARE(view.frameSnapshot(),live);
    QVERIFY(history.canUndo()); history.undo(); QCOMPARE(layer->tiles().pixel({40,31}).value(),0U);
    QVERIFY(history.canRedo()); history.redo(); QCOMPARE(layer->tiles().pixel({40,31}).value(),during);
    QVERIFY(view.beginStroke(a.x(),a.y(),1,&brush,Qt::red)); view.continueStroke(z.x(),z.y(),1);
    view.cancelStroke(); QCOMPARE(layer->tiles().pixel({40,31}).value(),during);
    brush.setSize(4);
    const QPointF m=view.documentToViewport(20.25,90.25), n=view.documentToViewport(100.25,90.25);
    QVERIFY(view.beginStroke(m.x(),m.y(),1,&brush,Qt::black)); view.endStroke(n.x(),n.y(),1);
    QCOMPARE(layer->tiles().pixel({40,92}).value() >> 24,64U);
    QVERIFY(history.canUndo()); history.undo(); QCOMPARE(layer->tiles().pixel({40,92}).value(),0U);
    brush.setSize(2);
    qunsetenv("KOMAPAINT_SMALL_SOLID_COVERAGE");
    const QPointF b=view.documentToViewport(20.25,60.25), c=view.documentToViewport(100.25,60.25);
    QVERIFY(view.beginStroke(b.x(),b.y(),1,&brush,Qt::black)); view.endStroke(c.x(),c.y(),1);
    QVERIFY((layer->tiles().pixel({40,61}).value() >> 24) != 64U);
    // Pressure size/opacity remains on the legacy route: identical input,
    // including a pressure transition and sharp corner, must give identical
    // pixels whether the candidate is enabled or disabled.
    CanvasDocument refDoc, optDoc; refDoc.setSize(QSize(128,128)); optDoc.setSize(QSize(128,128));
    refDoc.setTransparentBackground(true); optDoc.setTransparentBackground(true);
    UndoStack refHistory,optHistory; CanvasViewport refView,optView;
    refView.setWidth(256); refView.setHeight(256); refView.setDocument(&refDoc); refView.setHistory(&refHistory); refView.refreshNow();
    optView.setWidth(256); optView.setHeight(256); optView.setDocument(&optDoc); optView.setHistory(&optHistory); optView.refreshNow();
    brush.setPressureSize(100); brush.setPressureOpacity(50);
    auto drawPressure=[&](CanvasViewport& v) {
        const QPointF p=v.documentToViewport(20.25,20.25),q=v.documentToViewport(70.25,20.25),r=v.documentToViewport(70.25,70.25);
        if(!v.beginStroke(p.x(),p.y(),.2,&brush,Qt::black)) return false;
        v.continueStroke(q.x(),q.y(),.9); v.endStroke(r.x(),r.y(),.4); return true;
    };
    qunsetenv("KOMAPAINT_SMALL_SOLID_COVERAGE"); QVERIFY(drawPressure(refView));
    qputenv("KOMAPAINT_SMALL_SOLID_COVERAGE","1"); QVERIFY(drawPressure(optView));
    for(int y=0;y<128;++y) for(int x=0;x<128;++x)
        QCOMPARE(refDoc.layers()->layerAt(0)->tiles().pixel({x,y}).value_or(0), optDoc.layers()->layerAt(0)->tiles().pixel({x,y}).value_or(0));
    // Linear pressure-to-size with fixed opacity takes the candidate path;
    // check the growing tip through the actual viewport transaction.
    CanvasDocument sizeDoc; sizeDoc.setSize(QSize(128,128)); sizeDoc.setTransparentBackground(true);
    UndoStack sizeHistory; CanvasViewport sizeView; sizeView.setWidth(256); sizeView.setHeight(256);
    sizeView.setHistory(&sizeHistory); sizeView.setDocument(&sizeDoc); sizeView.refreshNow();
    brush.setPressureSize(100); brush.setPressureOpacity(0);
    const QPointF p=sizeView.documentToViewport(20.25,30.25), q=sizeView.documentToViewport(100.25,30.25);
    QVERIFY(sizeView.beginStroke(p.x(),p.y(),0,&brush,Qt::black));
    sizeView.continueStroke(q.x(),q.y(),1); sizeView.refreshNow();
    auto* sizeLayer=sizeDoc.layers()->layerAt(0);
    QCOMPARE(sizeLayer->tiles().pixel({25,31}).value_or(0),0U);
    QVERIFY((sizeLayer->tiles().pixel({95,31}).value_or(0)>>24)>0);
    const auto thick=sizeLayer->tiles().pixel({95,31}).value_or(0);
    sizeView.endStroke(q.x(),q.y(),1); QVERIFY(sizeHistory.canUndo()); sizeHistory.undo();
    QCOMPARE(sizeLayer->tiles().pixel({95,31}).value_or(0),0U);
    sizeHistory.redo(); QCOMPARE(sizeLayer->tiles().pixel({95,31}).value_or(0),thick);
    // A high-resolution coverage allocation can fail after the first piece.
    // The production history transaction must roll back all partial paint.
    brush.setPressureSize(0);
    const QPointF failA=view.documentToViewport(20.25,115.25), failZ=view.documentToViewport(100.25,115.25);
    auto budget=doc.layers()->documentBudget(); const auto oldLimit=budget->limit();
    QSignalSpy errors(&view,&CanvasViewport::strokeError);
    QVERIFY(view.beginStroke(failA.x(),failA.y(),1,&brush,Qt::red));
    QVERIFY(budget->setLimit(budget->usedBytes())); view.continueStroke(failZ.x(),failZ.y(),1);
    QVERIFY(budget->setLimit(oldLimit));
    QCOMPARE(errors.size(),1); QCOMPARE(layer->tiles().pixel({20,115}).value_or(0),0U);
    QCOMPARE(layer->tiles().pixel({40,31}).value_or(0),during);
}

// Same dense and sparse recorded circle, through the actual viewport stroke,
// history and compositor. This is synthetic input, not physical stylus proof.
void TestCanvasViewport::causalCurveViewport()
{
    struct Env { QByteArray old=qgetenv("KOMAPAINT_CAUSAL_CURVES");
        bool present=qEnvironmentVariableIsSet("KOMAPAINT_CAUSAL_CURVES");
        ~Env() { if(present) qputenv("KOMAPAINT_CAUSAL_CURVES",old); else qunsetenv("KOMAPAINT_CAUSAL_CURVES"); } } env;
    QTemporaryDir temp; QVERIFY(temp.isValid());
    for(int zoom : {26,42,100,175,300}) for(auto pointerType : {input::PointerType::Touch,input::PointerType::Pen}) {
        auto paint=[&](int stride, bool candidate, QImage& frame, std::vector<std::uint32_t>& pixels) -> bool {
            if(candidate) qputenv("KOMAPAINT_CAUSAL_CURVES","1"); else qunsetenv("KOMAPAINT_CAUSAL_CURVES");
            CanvasDocument doc; doc.setSize(QSize(256,256)); doc.setTransparentBackground(false);
            UndoStack history; CanvasViewport view; view.setWidth(800); view.setHeight(800);
            view.setHistory(&history); view.setDocument(&doc); view.setZoom(zoom);
            if(zoom==26) view.setViewRotation(11);
            if(zoom==42) view.setViewRotation(3);
            view.refreshNow();
            BrushSettings brush; brush.setSize(16); brush.setHardness(100); brush.setOpacity(100); brush.setFlow(100);
            brush.setPressureSize(pointerType==input::PointerType::Pen ? 100 : 0);
            brush.setPressureOpacity(pointerType==input::PointerType::Pen ? 100 : 0);
            brush.setPressureFlow(0);
            view.setBrushSettings(&brush); view.setActiveTool(QStringLiteral("brush"));
            auto config=view.pointerArbiter().config(); config.touchMode=input::TouchCanvasMode::AllowAll;
            view.pointerArbiter().setConfig(config);
            auto position=[&](int i) { const double angle=6.283185307179586*i/128.;
                return view.documentToViewport(128+80*std::cos(angle),128+80*std::sin(angle)); };
            input::RawPointerEvent raw; raw.deviceId=1; raw.pointerId=1; raw.pointerType=pointerType;
            raw.backend=pointerType==input::PointerType::Pen ? input::InputBackend::AndroidStylus : input::InputBackend::QtNative;
            raw.capabilities.hasPressure=pointerType==input::PointerType::Pen;
            auto send=[&](int i,input::PointerPhase phase) {
                const auto p=position(i); raw.viewX=p.x(); raw.viewY=p.y(); raw.phase=phase;
                raw.timestampNs=1000000000ULL+quint64(i)*10000000ULL;
                raw.pressure=raw.capabilities.hasPressure ? .6+.3*std::sin(6.283185307179586*i/128.) : 1;
                raw.buttons=phase==input::PointerPhase::Up ? input::NoButton : input::PrimaryButton;
                view.injectRawPointerEvent(raw);
            };
            send(0,input::PointerPhase::Down);
            if(!view.pointerArbiter().strokeActive()) return false;
            std::vector<qint64> times;
            for(int i=stride;i<128;i+=stride) {
                QElapsedTimer timer; timer.start(); send(i,input::PointerPhase::Move);
                if(stride==8) { view.refreshNow(); times.push_back(timer.nsecsElapsed()/1000); }
            }
            send(128,input::PointerPhase::Up); view.refreshNow();
            if(!history.canUndo()) return false;
            auto* layer=doc.layers()->layerAt(0);
            if(!times.empty()) {
                std::sort(times.begin(),times.end());
                qInfo() << "MEASURE causal_curve_cpu" << "zoom" << zoom
                        << "input" << (pointerType==input::PointerType::Pen ? "stylus" : "finger")
                        << "candidate" << candidate << "p95_us" << times[(times.size()*95-1)/100]
                        << "tile_bytes" << layer->tiles().allocatedPixelBytes() << "history_bytes" << history.memoryBytes();
            }
            for(int y=0;y<256;++y) for(int x=0;x<256;++x) pixels.push_back(layer->tiles().pixel({x,y}).value_or(0));
            frame=view.frameSnapshot();
            if(candidate && zoom==42 && pointerType==input::PointerType::Touch) {
                history.undo();
                for(int y=0;y<256;++y) for(int x=0;x<256;++x) if(layer->tiles().pixel({x,y}).value_or(0)!=0) return false;
                history.redo();
                for(int y=0;y<256;++y) for(int x=0;x<256;++x)
                    if(layer->tiles().pixel({x,y}).value_or(0)!=pixels[std::size_t(y)*256+x]) return false;
                const auto a=position(0), b=position(32);
                if(!view.beginStroke(a.x(),a.y(),1,&brush,Qt::red)) return false;
                view.continueStroke(b.x(),b.y(),1); view.cancelStroke();
                for(int y=0;y<256;++y) for(int x=0;x<256;++x)
                    if(layer->tiles().pixel({x,y}).value_or(0)!=pixels[std::size_t(y)*256+x]) return false;
                QString error; const QString path=temp.filePath("curve.koma");
                if(!DocumentFile::save(doc,path,&error)) return false;
                std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path,&error));
                if(!loaded) return false;
                for(int y=0;y<256;++y) for(int x=0;x<256;++x)
                    if(loaded->layers()->layerAt(0)->tiles().pixel({x,y}).value_or(0)!=pixels[std::size_t(y)*256+x]) return false;
            }
            return true;
        };
        QImage ref,old,candidate; std::vector<std::uint32_t> refPixels,oldPixels,newPixels;
        QVERIFY(paint(1,false,ref,refPixels)); QVERIFY(paint(8,false,old,oldPixels)); QVERIFY(paint(8,true,candidate,newPixels));
        qint64 oldDoc=0,newDoc=0,oldScreen=0,newScreen=0;
        for(std::size_t i=0;i<refPixels.size();++i) {
            const int a=int(refPixels[i]>>24);
            oldDoc+=std::abs(a-int(oldPixels[i]>>24)); newDoc+=std::abs(a-int(newPixels[i]>>24));
        }
        for(int y=0;y<ref.height();++y) for(int x=0;x<ref.width();++x) {
            const int a=qRed(ref.pixel(x,y));
            oldScreen+=std::abs(a-qRed(old.pixel(x,y))); newScreen+=std::abs(a-qRed(candidate.pixel(x,y)));
        }
        qInfo() << "MEASURE causal_curve_viewport" << "zoom" << zoom
                << "input" << (pointerType==input::PointerType::Pen ? "stylus" : "finger") << "old_doc" << oldDoc << "new_doc" << newDoc
                << "old_screen" << oldScreen << "new_screen" << newScreen;
        QVERIFY(newDoc<oldDoc); QVERIFY(newScreen<oldScreen);
    }
}

// Matched input, brush, document and viewport settings. Synthetic geometry,
// not evidence about physical Redmi sampling or input-to-display latency.
void TestCanvasViewport::adaptiveCurveViewportComparison()
{
    struct RestoreEnv {
        QByteArray causal=qgetenv("KOMAPAINT_CAUSAL_CURVES"), adaptive=qgetenv("KOMAPAINT_ADAPTIVE_CURVES");
        bool hadCausal=qEnvironmentVariableIsSet("KOMAPAINT_CAUSAL_CURVES");
        bool hadAdaptive=qEnvironmentVariableIsSet("KOMAPAINT_ADAPTIVE_CURVES");
        ~RestoreEnv() {
            if(hadCausal) qputenv("KOMAPAINT_CAUSAL_CURVES",causal); else qunsetenv("KOMAPAINT_CAUSAL_CURVES");
            if(hadAdaptive) qputenv("KOMAPAINT_ADAPTIVE_CURVES",adaptive); else qunsetenv("KOMAPAINT_ADAPTIVE_CURVES");
        }
    } env;
    for(int sparseStride : {8,16}) for(auto type : {input::PointerType::Touch,input::PointerType::Pen}) {
        auto paint=[&](int stride, bool causal, bool adaptive, QImage& frame, std::vector<quint8>& alpha) {
            qputenv("KOMAPAINT_CAUSAL_CURVES",causal ? "1" : "0");
            qputenv("KOMAPAINT_ADAPTIVE_CURVES",adaptive ? "1" : "0");
            CanvasDocument doc; doc.setSize(QSize(5000,3300)); doc.setTransparentBackground(false);
            UndoStack history; BrushSettings brush; brush.setSize(16); brush.setHardness(100);
            brush.setOpacity(100); brush.setFlow(100); brush.setPressureSize(0); brush.setPressureOpacity(0); brush.setPressureFlow(0);
            CanvasViewport view; view.setWidth(800); view.setHeight(800); view.setDocument(&doc);
            view.setHistory(&history); view.setBrushSettings(&brush); view.setActiveTool(QStringLiteral("brush"));
            auto cfg=view.pointerArbiter().config(); cfg.touchMode=input::TouchCanvasMode::AllowAll;
            view.pointerArbiter().setConfig(cfg); view.setZoom(26); view.setViewRotation(11); view.refreshNow();
            input::RawPointerEvent raw; raw.deviceId=1; raw.pointerId=1; raw.pointerType=type;
            raw.backend=type==input::PointerType::Pen ? input::InputBackend::AndroidStylus : input::InputBackend::QtNative;
            raw.capabilities.hasPressure=type==input::PointerType::Pen; raw.pressure=1;
            for(int i=0;i<=512;i+=stride) {
                const double a=6.283185307179586*i/512.;
                const auto pt=view.documentToViewport(2500+900*std::cos(a),1650+750*std::sin(a));
                raw.viewX=pt.x(); raw.viewY=pt.y(); raw.timestampNs=1000000000ULL+quint64(i)*1000000ULL;
                raw.phase=i==0 ? input::PointerPhase::Down : i==512 ? input::PointerPhase::Up : input::PointerPhase::Move;
                raw.buttons=i==512 ? input::NoButton : input::PrimaryButton;
                view.injectRawPointerEvent(raw);
            }
            if(!history.canUndo() || view.pointerArbiter().strokeActive()) return false;
            const auto& store=doc.layers()->layerAt(0)->tiles();
            alpha.reserve(1900*1600);
            for(int y=850;y<2450;++y) for(int x=1550;x<3450;++x)
                alpha.push_back(quint8(store.pixel({x,y}).value_or(0)>>24));
            view.refreshNow(); frame=view.frameSnapshot();
            return !frame.isNull();
        };
        QImage reference,fixed,adaptive; std::vector<quint8> ref,four,refined;
        QVERIFY(paint(1,false,false,reference,ref));
        QVERIFY(paint(sparseStride,true,false,fixed,four));
        QVERIFY(paint(sparseStride,true,true,adaptive,refined));
        qint64 fixedDoc=0,adaptiveDoc=0,fixedScreen=0,adaptiveScreen=0;
        QCOMPARE(ref.size(),four.size()); QCOMPARE(ref.size(),refined.size());
        for(std::size_t i=0;i<ref.size();++i) {
            fixedDoc+=std::abs(int(ref[i])-int(four[i]));
            adaptiveDoc+=std::abs(int(ref[i])-int(refined[i]));
        }
        QCOMPARE(reference.size(),fixed.size()); QCOMPARE(reference.size(),adaptive.size());
        for(int y=0;y<reference.height();++y) for(int x=0;x<reference.width();++x) {
            const int a=qRed(reference.pixel(x,y));
            fixedScreen+=std::abs(a-qRed(fixed.pixel(x,y)));
            adaptiveScreen+=std::abs(a-qRed(adaptive.pixel(x,y)));
        }
        qInfo() << "MEASURE adaptive_curve_viewport" << (type==input::PointerType::Pen ? "stylus" : "finger")
                << "stride" << sparseStride << "fixed_doc" << fixedDoc << "adaptive_doc" << adaptiveDoc
                << "fixed_screen" << fixedScreen << "adaptive_screen" << adaptiveScreen;
        if(sparseStride==16) QVERIFY(adaptiveDoc<fixedDoc);
        else QCOMPARE(adaptiveDoc,fixedDoc);
    }
}

// Software event-to-composited-frame timing, not physical input-to-photon.
void TestCanvasViewport::smallSolidInputToFrame()
{
    struct Env { QByteArray old=qgetenv("KOMAPAINT_SMALL_SOLID_COVERAGE"); bool present=qEnvironmentVariableIsSet("KOMAPAINT_SMALL_SOLID_COVERAGE");
        ~Env() { if(present) qputenv("KOMAPAINT_SMALL_SOLID_COVERAGE",old); else qunsetenv("KOMAPAINT_SMALL_SOLID_COVERAGE"); } } env;
    for (int zoom : {100, 175, 300}) for (int diameter : {2,4}) for (int mode : {0,1}) {
        if (mode) qputenv("KOMAPAINT_SMALL_SOLID_COVERAGE","1"); else qunsetenv("KOMAPAINT_SMALL_SOLID_COVERAGE");
        CanvasDocument doc; doc.setSize(QSize(160,128)); doc.setTransparentBackground(true);
        UndoStack history; CanvasViewport view; view.setWidth(480); view.setHeight(384);
        view.setHistory(&history); view.setDocument(&doc); view.setZoom(zoom); view.refreshNow();
        BrushSettings brush; brush.setSize(diameter); brush.setHardness(100); brush.setOpacity(100); brush.setFlow(100);
        brush.setPressureOpacity(0); brush.setPressureSize(0); brush.setPressureFlow(0);
        const auto point=[&](int i) { return view.documentToViewport(20.25+i*2, 60.25+9*std::sin(i*.36)); };
        QPointF a=point(0); QVERIFY(view.beginStroke(a.x(),a.y(),1,&brush,Qt::black));
        QList<qint64> times; int live=0;
        for(int i=1;i<=50;++i) {
            QPointF p=point(i); QElapsedTimer t; t.start();
            view.continueStroke(p.x(),p.y(),1); view.refreshNow();
            times.append(t.nsecsElapsed());
            QPointF docPoint=view.viewportToDocument(p.x(),p.y());
            live+=((doc.layers()->layerAt(0)->tiles().pixel({qint64(std::floor(docPoint.x())),qint64(std::floor(docPoint.y()))}).value_or(0)>>24)!=0);
        }
        QPointF z=point(50); view.endStroke(z.x(),z.y(),1); QVERIFY(history.canUndo());
        std::sort(times.begin(),times.end());
        qInfo() << "MEASURE small_solid software_event_to_frame" << "zoom" << zoom << "candidate" << mode
                << "size" << diameter << "p50_us" << times[24]/1000.0 << "p95_us" << times[47]/1000.0 << "visible_samples" << live;
        QCOMPARE(live,50);
    }
}

// Compare the actual composited viewport against a continuous screen-space
// disc oracle. Zoom resampling remains part of the measurement, not a claim
// that screen pixels or a synthetic frame are a physical display.
void TestCanvasViewport::smallSolidZoomReference()
{
    struct Env { QByteArray old=qgetenv("KOMAPAINT_SMALL_SOLID_COVERAGE"); bool present=qEnvironmentVariableIsSet("KOMAPAINT_SMALL_SOLID_COVERAGE");
        ~Env() { if(present) qputenv("KOMAPAINT_SMALL_SOLID_COVERAGE",old); else qunsetenv("KOMAPAINT_SMALL_SOLID_COVERAGE"); } } env;
    for(int zoom : {100,175,300}) {
        QImage frames[2], source[2], filtered[2]; QPointF origins[2];
        for(int mode : {0,1}) {
            if(mode) qputenv("KOMAPAINT_SMALL_SOLID_COVERAGE","1"); else qunsetenv("KOMAPAINT_SMALL_SOLID_COVERAGE");
            CanvasDocument doc; doc.setSize(QSize(128,128)); doc.setTransparentBackground(false); doc.setBackgroundColor(Qt::white);
            UndoStack history; CanvasViewport view; view.setWidth(384); view.setHeight(384);
            view.setHistory(&history); view.setDocument(&doc); view.setZoom(zoom); view.refreshNow();
            BrushSettings brush; brush.setSize(2); brush.setHardness(100); brush.setOpacity(100); brush.setFlow(100);
            brush.setPressureOpacity(0); brush.setPressureSize(0); brush.setPressureFlow(0);
            const auto a=view.documentToViewport(20.25,25.25),z=view.documentToViewport(105.25,80.25);
            QVERIFY(view.beginStroke(a.x(),a.y(),1,&brush,Qt::black)); view.endStroke(z.x(),z.y(),1); view.refreshNow();
            origins[mode]=view.documentToViewport(0,0); frames[mode]=view.frameSnapshot();
            QVERIFY(!frames[mode].isNull());
            source[mode]=QImage(128,128,QImage::Format_RGB32); source[mode].fill(Qt::white);
            for(int y=0;y<128;++y) for(int x=0;x<128;++x) {
                const auto pixel=doc.layers()->layerAt(0)->tiles().pixel({x,y}).value_or(0);
                const int white=255-int(pixel>>24); source[mode].setPixel(x,y,qRgb(white,white,white));
            }
        }
        QCOMPARE(origins[0],origins[1]);
        const double scale=zoom/100.,dx=85.,dy=55.,den=dx*dx+dy*dy;
        // Hypothetical whole-image filtering is measured, not enabled: it may
        // blur unrelated raster, textured, and pixel-art content.
        for(int mode : {0,1}) {
            filtered[mode]=QImage(384,384,QImage::Format_RGB32); filtered[mode].fill(Qt::white);
            QPainter painter(&filtered[mode]); painter.setRenderHint(QPainter::SmoothPixmapTransform,true);
            painter.translate(origins[mode]); painter.scale(scale,scale); painter.drawImage(QPointF(0,0),source[mode]);
        }
        long long error[2]={}, filteredError[2]={}; int pixels=0;
        const QRect area=QRectF(origins[0]+QPointF(17,22)*scale,QSizeF(91*scale,62*scale))
            .toAlignedRect().intersected(frames[0].rect());
        for(int y=area.top();y<=area.bottom();++y) for(int x=area.left();x<=area.right();++x) {
            int hits=0; for(int sy=0;sy<8;++sy) for(int sx=0;sx<8;++sx) {
                const double px=(x+(sx+.5)/8-origins[0].x())/scale-20.25;
                const double py=(y+(sy+.5)/8-origins[0].y())/scale-25.25;
                const double t=std::clamp((px*dx+py*dy)/den,0.,1.);
                hits+=(px-t*dx)*(px-t*dx)+(py-t*dy)*(py-t*dy)<=1.;
            }
            const int reference=255-(hits*255+32)/64;
            for(int mode : {0,1}) {
                error[mode]+=std::abs(qRed(frames[mode].pixel(x,y))-reference);
                filteredError[mode]+=std::abs(qRed(filtered[mode].pixel(x,y))-reference);
            }
            ++pixels;
        }
        QVERIFY(pixels>0);
        qInfo() << "MEASURE small_solid zoom_reference" << "zoom" << zoom << "old_error" << error[0]
                << "candidate_error" << error[1] << "filtered_old" << filteredError[0]
                << "filtered_candidate" << filteredError[1] << "pixels" << pixels;
    }
}

void TestCanvasViewport::navigationAndVisibleTiles()
{
    CanvasDocument doc;
    doc.setSize(QSize(6000, 4000));
    doc.setTransparentBackground(false);
    CanvasViewport view;
    view.setWidth(512); view.setHeight(400); view.setDocument(&doc);
    view.refreshNow();
    auto first = view.compositeCount();
    QVERIFY(first > 0 && first < 20); // visible tiles only, not the whole document
    QCOMPARE(view.frameSnapshot().size(), QSize(512, 400));
    auto point = view.viewportToDocument(100, 70);
    auto outside = view.viewportToDocument(-1000, -1000);
    QVERIFY(outside.x() < point.x() && outside.y() < point.y());
    auto roundtrip = view.documentToViewport(point.x(), point.y());
    QVERIFY(std::abs(roundtrip.x() - 100) < 0.001);
    QVERIFY(std::abs(roundtrip.y() - 70) < 0.001);
    view.zoomAt(100, 70, 1.5);
    auto afterZoom = view.viewportToDocument(100, 70);
    QVERIFY(std::abs(afterZoom.x() - point.x()) < 0.001);
    QVERIFY(std::abs(afterZoom.y() - point.y()) < 0.001);
    view.refreshNow();
    auto count = view.compositeCount();
    view.panBy(5, 5); view.refreshNow();
    QVERIFY(view.compositeCount() - count < 10); // cached tiles survive navigation
    auto origin = view.documentToViewport(0, 0);
    view.panBy(10 - origin.x(), 10 - origin.y()); view.refreshNow();
    auto frame = view.frameSnapshot();
    QCOMPARE(frame.pixelColor(11, 11), QColor(Qt::white));
    QCOMPARE(frame.pixelColor(0, 0), QColor("#4a4d52"));
    view.fit(); view.refreshNow();
    QVERIFY(view.zoom() >= 6.25 && view.zoom() < 10);
    QVERIFY(!view.frameSnapshot().isNull());
}
void TestCanvasViewport::dirtyAndLayers()
{
    CanvasDocument doc;
    doc.setSize(QSize(600, 400));
    doc.setTransparentBackground(false);
    CanvasViewport view;
    view.setWidth(320); view.setHeight(240); view.setDocument(&doc);
    view.refreshNow();
    auto* lower = doc.layers()->layerAt(0);
    auto where = view.documentToViewport(300, 200);
    QCOMPARE(lower->tiles().setPixel({300, 200}, 0xffff0000U), SparseTileStore::WriteResult::Changed);
    auto count = view.compositeCount();
    view.refreshNow();
    QCOMPARE(view.compositeCount() - count, std::size_t(1));
    QCOMPARE(view.frameSnapshot().pixelColor(qRound(where.x()), qRound(where.y())), QColor(Qt::red));
    count = view.compositeCount();
    view.refreshNow(); QCOMPARE(view.compositeCount(), count);
    // The newest row is displayed below row 0, matching the panel order.
    doc.layers()->addLayer();
    auto* upper = doc.layers()->layerAt(0);
    auto* bottom = doc.layers()->layerAt(1);
    QCOMPARE(bottom->tiles().setPixel({300, 200}, 0xff0000ffU), SparseTileStore::WriteResult::Changed);
    view.refreshNow();
    QCOMPARE(view.frameSnapshot().pixelColor(qRound(where.x()), qRound(where.y())), QColor(Qt::red));
    upper->setVisible(false); view.refreshNow();
    QCOMPARE(view.frameSnapshot().pixelColor(qRound(where.x()), qRound(where.y())), QColor(Qt::blue));
    upper->setVisible(true); upper->setOpacity(0.5); view.refreshNow();
    auto mixed = view.frameSnapshot().pixelColor(qRound(where.x()), qRound(where.y()));
    QVERIFY(mixed.red() >= 127 && mixed.blue() >= 126);
    doc.layers()->moveLayer(0, 1); view.refreshNow();
    QCOMPARE(view.frameSnapshot().pixelColor(qRound(where.x()), qRound(where.y())), QColor(Qt::blue));
    doc.setBackgroundColor(Qt::green); view.refreshNow();
    auto blank = view.documentToViewport(280, 180);
    QCOMPARE(view.frameSnapshot().pixelColor(qRound(blank.x()), qRound(blank.y())), QColor(Qt::green));
    doc.setTransparentBackground(true); view.refreshNow();
    auto check1 = view.documentToViewport(280, 180);
    auto check2 = view.documentToViewport(288, 180);
    const auto frame = view.frameSnapshot();
    QVERIFY(frame.pixelColor(qRound(check1.x()), qRound(check1.y())) !=
            frame.pixelColor(qRound(check2.x()), qRound(check2.y())));
    // Move the entire first tile offscreen before editing it.
    view.panBy(-140, 0); view.refreshNow();
    // Offscreen edits stay dirty until brought into view.
    QCOMPARE(bottom->tiles().setPixel({0, 0}, 0xff00ff00U), SparseTileStore::WriteResult::Changed);
    view.refreshNow(); QVERIFY(!bottom->tiles().dirtyRegions().empty());
    auto origin = view.documentToViewport(0, 0);
    view.panBy(10 - origin.x(), 10 - origin.y()); view.refreshNow();
    QVERIFY(bottom->tiles().dirtyRegions().empty());
    QCOMPARE(view.frameSnapshot().pixelColor(10, 10), QColor(Qt::green));
}
void TestCanvasViewport::regionReferenceSetUsesExactSelection()
{
    CanvasDocument doc;
    doc.setSize(QSize(64, 64));
    doc.setTransparentBackground(true);
    doc.layers()->addLayer();
    doc.layers()->addLayer();
    doc.layers()->addLayer();
    doc.layers()->addLayer();
    QCOMPARE(doc.layers()->rowCount(), 5);
    QCOMPARE(doc.layers()->layerAt(0)->tiles().setPixel({1, 1}, 0xffff0000U),
             SparseTileStore::WriteResult::Changed);
    QCOMPARE(doc.layers()->layerAt(2)->tiles().setPixel({2, 2}, 0xff00ff00U),
             SparseTileStore::WriteResult::Changed);
    QCOMPARE(doc.layers()->layerAt(4)->tiles().setPixel({3, 3}, 0xff0000ffU),
             SparseTileStore::WriteResult::Changed);
    // Active row 2 is deliberately NOT part of the non-adjacent selection.
    doc.layers()->setActiveLayerIndex(2);
    doc.layers()->setSelectedLayerRows({0, 4});

    const auto selected = CanvasToolExecutor::buildReferenceSet(&doc, 2);
    QCOMPARE(selected.mode, region::ReferenceMode::SelectedLayers);
    QCOMPARE(selected.layersTopFirst.size(), std::size_t{5});
    for (std::size_t i = 0; i < selected.layersTopFirst.size(); ++i) {
        QCOMPARE(selected.layersTopFirst[i].selected, i == 0 || i == 4);
        QCOMPARE(selected.layersTopFirst[i].active, i == 2);
    }

    // The same exact selection is reported under the exclude mode; the region
    // engine subtracts those rows rather than guessing at a row range.
    const auto excluded = CanvasToolExecutor::buildReferenceSet(&doc, 3);
    QCOMPARE(excluded.mode, region::ReferenceMode::ExcludeSelected);
    for (std::size_t i = 0; i < excluded.layersTopFirst.size(); ++i)
        QCOMPARE(excluded.layersTopFirst[i].selected, i == 0 || i == 4);

    // End-to-end: an unselected active row must not leak into either mode.
    region::RegionCache cache;
    QCOMPARE(cache.pixelAt(selected, 1, 1), 0xffff0000U);
    QCOMPARE(cache.pixelAt(selected, 3, 3), 0xff0000ffU);
    QCOMPARE(cache.pixelAt(selected, 2, 2), 0U);
    QCOMPARE(cache.pixelAt(excluded, 2, 2), 0xff00ff00U);
    QCOMPARE(cache.pixelAt(excluded, 1, 1), 0U);
    QCOMPARE(cache.pixelAt(excluded, 3, 3), 0U);
}

void TestCanvasViewport::referenceProtectsAllExecutorPaths()
{
    CanvasDocument doc;
    doc.setSize(QSize(32, 32));
    doc.setTransparentBackground(true);
    auto* layer = doc.layers()->layerAt(0);
    QVERIFY(layer);
    QCOMPARE(layer->tiles().setPixel({5, 5}, 0xff204060U), SparseTileStore::WriteResult::Changed);
    layer->setReference(true);
    BrushSettings brush;
    brush.setSize(4);
    UndoStack history;

    const auto refused = [&](const QString& label, const QString& error) {
        QVERIFY2(!error.isEmpty(), qPrintable(label + QStringLiteral(" reported no reason")));
        QVERIFY2(error.contains(QStringLiteral("reference"), Qt::CaseInsensitive),
                 qPrintable(label + QStringLiteral(": ") + error));
        QCOMPARE(layer->tiles().pixel({5, 5}).value(), 0xff204060U);
        QCOMPARE(layer->tiles().allocatedTiles(), std::size_t{1});
        QVERIFY(!history.canUndo());
    };

    QString error;
    region::RegionResult region;
    region.bounds = region::PixelBounds{5, 5, 1, 1};
    region.coverage = {255};
    region.filledPixels = 1;
    QVERIFY(!CanvasToolExecutor::applyRegionFill(&doc, &history, &brush, Qt::red, region, &error));
    refused(QStringLiteral("fill"), error);

    error.clear();
    QVERIFY(!CanvasToolExecutor::applyGradient(&doc, &history, &brush, Qt::red,
                                               0, 0, 10, 10, QStringLiteral("linear"), &error));
    refused(QStringLiteral("gradient"), error);

    error.clear();
    QVERIFY(!CanvasToolExecutor::applyShape(&doc, &history, &brush, Qt::red,
                                            QStringLiteral("rectangle"), QStringLiteral("fill"),
                                            2, 2, 2, 12, 12, 0, 0, &error));
    refused(QStringLiteral("shape"), error);

    error.clear();
    QVERIFY(!CanvasToolExecutor::applyText(&doc, &history, &brush, Qt::red,
                                           2, 12, QStringLiteral("Protected"), 8, &error));
    refused(QStringLiteral("text"), error);

    error.clear();
    QVERIFY(!CanvasToolExecutor::moveOrTransform(&doc, &history, &brush, 4, 0, 1, 1, 0, &error));
    refused(QStringLiteral("transform"), error);
}

void TestCanvasViewport::blendModeChangesInvalidateComposite()
{
    CanvasDocument doc;
    doc.setSize(QSize(64, 64));
    doc.setTransparentBackground(true);
    doc.layers()->addLayer();
    Layer* top = doc.layers()->layerAt(0);
    Layer* bottom = doc.layers()->layerAt(1);
    QCOMPARE(top->tiles().setPixel({32, 32}, 0xffff0000U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(bottom->tiles().setPixel({32, 32}, 0xff0000ffU), SparseTileStore::WriteResult::Changed);
    CanvasViewport view;
    view.setWidth(128); view.setHeight(128); view.setDocument(&doc);
    view.refreshNow();
    const QPointF point = view.documentToViewport(32, 32);
    const int x = qRound(point.x()), y = qRound(point.y());
    QCOMPARE(view.frameSnapshot().pixelColor(x, y), QColor(Qt::red));
    const auto count = view.compositeCount();
    top->setBlendMode(1); // Multiply red and blue: black.
    QVERIFY(doc.isModified());
    view.refreshNow();
    QVERIFY(view.compositeCount() > count);
    QCOMPARE(view.frameSnapshot().pixelColor(x, y), QColor(Qt::black));
    top->setBlendMode(2); // Screen red and blue: magenta.
    view.refreshNow();
    QCOMPARE(view.frameSnapshot().pixelColor(x, y), QColor(Qt::magenta));
}
void TestCanvasViewport::brushInputAndLayerRules()
{
    CanvasDocument doc; doc.setSize(QSize(600, 400));
    UndoStack history;
    CanvasViewport view; view.setHistory(&history); view.setWidth(320); view.setHeight(240); view.setDocument(&doc); view.refreshNow();
    BrushSettings brush; brush.setSize(8);
    auto* layer = doc.layers()->layerAt(0);
    auto point = view.documentToViewport(300, 200);
    QVERIFY(view.beginStroke(point.x(), point.y(), 1, &brush, Qt::red));
    view.continueStroke(point.x() + 50, point.y(), 1);
    view.endStroke(point.x() + 50, point.y(), 1);
    QVERIFY(doc.isModified());
    QVERIFY(layer->tiles().pixel({300, 200}).value() != 0);
    QVERIFY(layer->tiles().pixel({349, 200}).value() != 0);
    auto count = layer->tiles().allocatedTiles();
    layer->setLocked(true);
    QVERIFY(!view.beginStroke(point.x(), point.y(), 1, &brush, Qt::blue));
    QCOMPARE(layer->tiles().allocatedTiles(), count);
    layer->setLocked(false); layer->setVisible(false);
    QVERIFY(!view.beginStroke(point.x(), point.y(), 1, &brush, Qt::blue));
    layer->setVisible(true);
    // Reference status protects every edit path, not only the brush.
    const quint32 beforeReference = layer->tiles().pixel({300, 200}).value();
    layer->setReference(true);
    QVERIFY(!view.beginStroke(point.x(), point.y(), 1, &brush, Qt::blue));
    QCOMPARE(layer->tiles().pixel({300, 200}).value(), beforeReference);
    doc.selectAll();
    QString referenceError;
    QVERIFY(!CanvasToolExecutor::clearSelectionContent(&doc, &history, &brush, &referenceError));
    QVERIFY(referenceError.contains(QStringLiteral("reference"), Qt::CaseInsensitive));
    QCOMPARE(layer->tiles().pixel({300, 200}).value(), beforeReference);
    doc.deselect();
    layer->setReference(false);
    view.zoomAt(point.x(), point.y(), 2);
    auto target = view.documentToViewport(310, 210);
    QVERIFY(view.beginStroke(target.x(), target.y(), 0.5, &brush, Qt::blue));
    view.endStroke(target.x(), target.y(), 0.5);
    QVERIFY((layer->tiles().pixel({310, 210}).value() >> 24) > 0);
    auto beforeCancel = layer->tiles().pixel({325, 220}).value();
    auto cancelPoint = view.documentToViewport(325, 220);
    QVERIFY(view.beginStroke(cancelPoint.x(), cancelPoint.y(), 1, &brush, Qt::green));
    view.cancelStroke();
    QCOMPARE(layer->tiles().pixel({325, 220}).value(), beforeCancel);
}
void TestCanvasViewport::traditionalMediaStrokeRendersAndUsesMaterialHistory()
{
    CanvasDocument document;
    document.setSize(QSize(256, 256));
    UndoStack history;
    CanvasViewport view;
    view.setWidth(320);
    view.setHeight(280);
    view.setHistory(&history);
    view.setDocument(&document);
    view.refreshNow();

    BrushSettings brush;
    brush.setBrushEngine(QStringLiteral("realistic"));
    brush.setTraditionalMedia(true);
    brush.setSize(18);
    const QPointF point = view.documentToViewport(100, 100);
    QVERIFY(view.beginStroke(point.x(), point.y(), 1.0, &brush, QColor(220, 35, 20)));
    view.endStroke(point.x(), point.y(), 1.0);
    QVERIFY(!history.strokeActive());
    QVERIFY(document.isModified());

    Layer* layer = document.layers()->layerAt(0);
    QVERIFY(layer);
    const auto cell = layer->materialTiles().cellAt({100, 100});
    QVERIFY(cell && !cell->empty());
    QCOMPARE(layer->tiles().pixel({100, 100}).value(), 0U);
    view.refreshNow();
    const auto sampled = view.colorAt(point.x(), point.y());
    QVERIFY(sampled.isValid());
    const QColor rendered = sampled.value<QColor>();
    QVERIFY(rendered.red() > rendered.green());
    QVERIFY(rendered.red() > rendered.blue());

    QVERIFY(history.canUndo());
    history.undo();
    const auto undone = layer->materialTiles().cellAt({100, 100});
    QVERIFY(!undone || undone->empty());
    QVERIFY(history.canRedo());
    history.redo();
    const auto redone = layer->materialTiles().cellAt({100, 100});
    QVERIFY(redone && !redone->empty());
    QCOMPARE(layer->tiles().pixel({100, 100}).value(), 0U);

    const auto materialBeforeErase = layer->materialTiles().batchAt({100, 100});
    QVERIFY(materialBeforeErase && materialBeforeErase->pigmentMass() > 0.0);
    brush.setErase(true);
    QVERIFY(view.beginStroke(point.x(), point.y(), 1.0, &brush, QColor(220, 35, 20)));
    view.endStroke(point.x(), point.y(), 1.0);
    const auto materialAfterErase = layer->materialTiles().batchAt({100, 100});
    QVERIFY(materialAfterErase && materialAfterErase->pigmentMass() < materialBeforeErase->pigmentMass());
    history.undo();
    const auto materialAfterUndo = layer->materialTiles().batchAt({100, 100});
    QVERIFY(materialAfterUndo);
    QVERIFY(std::abs(materialAfterUndo->pigmentMass() - materialBeforeErase->pigmentMass()) < 1e-6);

    BrushSettings mixerBrush;
    mixerBrush.setBrushEngine(QStringLiteral("realistic"));
    mixerBrush.setTraditionalMedia(true);
    QVariantList components;
    components.push_back(QVariantMap{{QStringLiteral("pigmentId"), QStringLiteral("PY3")},
                                     {QStringLiteral("mass"), 0.25}});
    components.push_back(QVariantMap{{QStringLiteral("pigmentId"), QStringLiteral("PB15")},
                                     {QStringLiteral("mass"), 0.75}});
    const QVariantMap mixture{{QStringLiteral("mediumId"), QStringLiteral("watercolour")},
                              {QStringLiteral("pigments"), components},
                              {QStringLiteral("water"), 2.0},
                              {QStringLiteral("binder"), 0.12},
                              {QStringLiteral("filler"), 0.0},
                              {QStringLiteral("drying"), 0.0},
                              {QStringLiteral("settling"), 0.0}};
    QVERIFY(mixerBrush.loadMaterialMixture(mixture));
    QCOMPARE(mixerBrush.materialMixture(), mixture);
    const QPointF mixturePoint = view.documentToViewport(160, 160);
    QVERIFY(view.beginStroke(mixturePoint.x(), mixturePoint.y(), 1.0, &mixerBrush, QColor(Qt::green)));
    view.endStroke(mixturePoint.x(), mixturePoint.y(), 1.0);
    const auto loadedPaint = layer->materialTiles().batchAt({160, 160});
    QVERIFY(loadedPaint);
    QCOMPARE(loadedPaint->mediumId, std::string("watercolour"));
    QVERIFY(loadedPaint->pigments.size() == 2);
    const auto namedA = std::find_if(loadedPaint->pigments.begin(), loadedPaint->pigments.end(),
        [](const auto& pigment) { return pigment.pigmentId == "PY3"; });
    const auto namedB = std::find_if(loadedPaint->pigments.begin(), loadedPaint->pigments.end(),
        [](const auto& pigment) { return pigment.pigmentId == "PB15"; });
    QVERIFY(namedA != loadedPaint->pigments.end() && namedB != loadedPaint->pigments.end());
    if (namedA != loadedPaint->pigments.end() && namedB != loadedPaint->pigments.end())
        QVERIFY(std::abs(namedA->mass / namedB->mass - 1.0 / 3.0) < 1e-5);

    // By default, persistentReservoir is false so each new stroke starts with
    // a clean, freshly reloaded mixture rather than carrying picked-up paint.
    QVERIFY(!mixerBrush.persistentReservoir());
    QVariantList prComponents;
    prComponents.push_back(QVariantMap{{QStringLiteral("pigmentId"), QStringLiteral("PR122")},
                                       {QStringLiteral("mass"), 1.0}});
    const QVariantMap prMixture{{QStringLiteral("mediumId"), QStringLiteral("watercolour")},
                                {QStringLiteral("pigments"), prComponents},
                                {QStringLiteral("water"), 2.0},
                                {QStringLiteral("binder"), 0.12},
                                {QStringLiteral("filler"), 0.0}};
    QVERIFY(mixerBrush.loadMaterialMixture(prMixture));
    const QPointF p1 = view.documentToViewport(160, 160);
    QVERIFY(view.beginStroke(p1.x(), p1.y(), 1.0, &mixerBrush, QColor(Qt::magenta)));
    view.endStroke(p1.x(), p1.y(), 1.0);
    const QPointF p2 = view.documentToViewport(240, 240);
    QVERIFY(view.beginStroke(p2.x(), p2.y(), 1.0, &mixerBrush, QColor(Qt::magenta)));
    view.endStroke(p2.x(), p2.y(), 1.0);
    const auto cleanSecondStroke = layer->materialTiles().batchAt({240, 240});
    QVERIFY(cleanSecondStroke && cleanSecondStroke->pigments.size() == 1);
    QCOMPARE(cleanSecondStroke->pigments.front().pigmentId, std::string("PR122"));

    // Gouache Round settings (concentration, water, paint body, filler) control
    // actual stored PaintBatch composition and cover opaquely without touching Digital tiles.
    BrushSettings gouacheSettings;
    gouacheSettings.setBrushEngine(QStringLiteral("realistic"));
    gouacheSettings.setTraditionalMedia(true);
    gouacheSettings.setSize(18);
    gouacheSettings.setHardness(72);
    gouacheSettings.setPaintBody(85);
    gouacheSettings.setWaterAmount(15);
    gouacheSettings.setPigmentConcentration(90);
    const QPointF gStart = view.documentToViewport(40, 40);
    const QPointF gEnd = view.documentToViewport(80, 40);
    QVERIFY(view.beginStroke(gStart.x(), gStart.y(), 1.0, &gouacheSettings, QColor(215, 165, 25)));
    view.continueStroke(gEnd.x(), gEnd.y(), 1.0);
    view.endStroke(gEnd.x(), gEnd.y(), 1.0);
    const auto gouacheCell = layer->materialTiles().batchAt({60, 40});
    QVERIFY(gouacheCell && gouacheCell->mediumId == "gouache");
    QVERIFY(gouacheCell->filler > 0.0);
    QVERIFY(gouacheCell->pigmentMass() > gouacheCell->water);

    gouacheSettings.setWaterAmount(95);
    gouacheSettings.setPaintBody(10);
    const QPointF wPt = view.documentToViewport(40, 80);
    QVERIFY(view.beginStroke(wPt.x(), wPt.y(), 1.0, &gouacheSettings, QColor(215, 165, 25)));
    view.endStroke(wPt.x(), wPt.y(), 1.0);
    const auto dilutedCell = layer->materialTiles().batchAt({40, 80});
    QVERIFY(dilutedCell && dilutedCell->water / dilutedCell->totalMass() > gouacheCell->water / gouacheCell->totalMass());
}

void TestCanvasViewport::strokeFailureDiagnostics()
{
    CanvasDocument doc;
    doc.setSize(QSize(600, 400));
    doc.setModified(false); // setup is the saved baseline for rollback
    UndoStack history;
    CanvasViewport view;
    view.setWidth(500); view.setHeight(300);
    view.setHistory(&history); view.setDocument(&doc); view.refreshNow();
    BrushSettings brush;
    brush.setSize(8);
    QSignalSpy errors(&view, &CanvasViewport::strokeError);
    const auto first = view.documentToViewport(100, 100);
    const auto second = view.documentToViewport(300, 100);
    const auto originalFrame = view.frameSnapshot();
    auto budget = doc.layers()->documentBudget();
    QVERIFY(budget->setLimit(budget->usedBytes() + 2 * doc.layers()->layerAt(0)->tiles().tileBytes()));
    QVERIFY(view.beginStroke(first.x(), first.y(), 1, &brush, Qt::red));
    view.refreshNow(); // acknowledge dirties and populate cache during the stroke
    QVERIFY(view.frameSnapshot().pixelColor(qRound(first.x()), qRound(first.y())) !=
            originalFrame.pixelColor(qRound(first.x()), qRound(first.y())));
    view.continueStroke(second.x(), second.y(), 1);
    QCOMPARE(errors.size(), 1);
    const auto message = errors.takeFirst().at(0).toString();
    QVERIFY2(message.contains(QStringLiteral("available memory")), qPrintable(message));
    QVERIFY(!history.canUndo());
    QVERIFY(message.contains(QStringLiteral("rolled back")));
    auto& store = doc.layers()->layerAt(0)->tiles();
    QCOMPARE(store.pixel({100, 100}).value(), 0U);
    QCOMPARE(store.pixel({300, 100}).value(), 0U);
    QCOMPARE(store.allocatedTiles(), std::size_t(0));
    QVERIFY(!doc.isModified());
    view.refreshNow();
    QCOMPARE(view.frameSnapshot().pixelColor(qRound(first.x()), qRound(first.y())),
             originalFrame.pixelColor(qRound(first.x()), qRound(first.y())));
}

void TestCanvasViewport::largestBrushStrokesAndPressure_data()
{
    QTest::addColumn<bool>("realistic");
    QTest::newRow("digital") << false;
    QTest::newRow("realistic") << true;
}

void TestCanvasViewport::largestBrushStrokesAndPressure()
{
    QFETCH(bool, realistic);
    CanvasDocument doc;
    doc.setSize(QSize(64, 48));
    UndoStack history;
    CanvasViewport view;
    view.setWidth(200); view.setHeight(150);
    view.setHistory(&history); view.setDocument(&doc); view.refreshNow();
    auto* layer = doc.layers()->layerAt(0);
    const TilePoint far{63, 47};
    const auto painted = [&] {
        if (!realistic) return layer->tiles().pixel(far).value() != 0U;
        const auto* cell = layer->materialTiles().findCell(far);
        return cell && !cell->empty();
    };
    BrushSettings brush;
    brush.setBrushEngine(realistic ? QStringLiteral("realistic") : QStringLiteral("digital"));
    brush.setSize(BrushSettings::MaxSize);
    QSignalSpy errors(&view, &CanvasViewport::strokeError);
    const QPointF center = view.documentToViewport(32, 24);
    QVERIFY(view.beginStroke(center.x(), center.y(), 1, &brush, Qt::red));
    view.endStroke(center.x(), center.y(), 1);
    QCOMPARE(errors.size(), 0);
    QVERIFY(painted());
    QVERIFY(history.canUndo());
    history.undo();
    QVERIFY(!painted());
    QVERIFY(history.canRedo());

    // Reserve enough to open a history transaction but not to hold the
    // material scratch or the next Digital tile plus its history. It must not
    // create paint, discard a redo, or change the saved dirty flag.
    doc.setModified(false);
    auto budget = doc.layers()->documentBudget();
    const auto previousLimit = budget->limit();
    QVERIFY(budget->setLimit(budget->usedBytes() + 4096));
    QVERIFY(!view.beginStroke(center.x(), center.y(), 1, &brush, Qt::green));
    QCOMPARE(errors.size(), 1);
    const auto error = errors.takeFirst().at(0).toString();
    QVERIFY2(error.contains(QStringLiteral("available memory")), qPrintable(error));
    QVERIFY(error.contains(QStringLiteral("rolled back")));
    QVERIFY(!painted());
    QVERIFY(!doc.isModified());
    QVERIFY(history.canRedo());
    QVERIFY(!history.strokeActive());
    QCOMPARE(budget->stagingBytes(), std::size_t(0));
    QVERIFY(budget->setLimit(previousLimit));
    history.redo();
    QVERIFY(painted());
}

void TestCanvasViewport::compositeCacheAccounting()
{
    CanvasDocument doc;
    doc.setSize(QSize(600, 400));
    auto budget = doc.layers()->documentBudget();
    {
        CanvasViewport view;
        view.setWidth(320); view.setHeight(240); view.setDocument(&doc); view.refreshNow();
        QVERIFY(budget->cacheBytes() > 0);
        const auto before = budget->cacheBytes();
        QVERIFY(budget->usedBytes() >= before);
        view.setDocument(nullptr);
        QCOMPARE(budget->cacheBytes(), size_t(0));
        view.setDocument(&doc); view.refreshNow();
        QVERIFY(budget->cacheBytes() > 0);
    }
    QCOMPARE(budget->cacheBytes(), size_t(0));
}

void TestCanvasViewport::qmlMouseStroke()
{
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    qmlRegisterType<CanvasViewport>("KomaPaint", 1, 0, "CanvasViewport");
    qmlRegisterType<MixerSurfaceItem>("KomaPaint", 1, 0, "MixerSurfaceItem");
    WorkspaceState workspace;
    QVERIFY(workspace.newDocument(256, 256, false, QColor(Qt::white)));
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/"));
    engine.rootContext()->setContextProperty(QStringLiteral("Workspace"), &workspace);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/components/CanvasWorkspace.qml")));
    if (component.isError()) qWarning() << component.errors();
    QObject* root = component.create();
    QVERIFY2(root, qPrintable(component.errorString()));
    auto* item = qobject_cast<QQuickItem*>(root);
    QVERIFY(item);
    QQuickWindow window; window.resize(320, 240);
    item->setParentItem(window.contentItem()); item->setWidth(320); item->setHeight(240);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* canvas = root->findChild<CanvasViewport*>(QStringLiteral("canvasViewport"));
    QVERIFY(canvas);
    QTest::qWait(30); canvas->refreshNow();
    auto point = canvas->viewportToDocument(100, 100);
    QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, QPoint(100, 100));
    QTest::mouseMove(&window, QPoint(150, 100), 20);
    QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, QPoint(150, 100));
    QCoreApplication::processEvents();
    QVERIFY(workspace.document()->isModified());
    auto& tiles = workspace.layers()->layerAt(0)->tiles();
    QVERIFY(tiles.pixel({static_cast<int>(point.x()), static_cast<int>(point.y())}).value() != 0);
    QVERIFY(tiles.pixel({static_cast<int>(point.x()) + 25, static_cast<int>(point.y())}).value() != 0);
    QVERIFY(tiles.pixel({static_cast<int>(point.x()) + 49, static_cast<int>(point.y())}).value() != 0);
    const auto after = tiles.pixel({static_cast<int>(point.x()) + 25, static_cast<int>(point.y())}).value();
    QVERIFY(workspace.history()->canUndo());
    workspace.history()->undo(); canvas->refreshNow();
    QCOMPARE(tiles.pixel({static_cast<int>(point.x()) + 25, static_cast<int>(point.y())}).value(), 0U);
    workspace.history()->redo(); canvas->refreshNow();
    QCOMPARE(tiles.pixel({static_cast<int>(point.x()) + 25, static_cast<int>(point.y())}).value(), after);
    delete root;
}

void TestCanvasViewport::touchCancellationDoesNotLeaveStrokeOrCancelPen()
{
    CanvasDocument doc;
    doc.setSize(QSize(256, 256));
    UndoStack history;
    BrushSettings brush;
    CanvasViewport view;
    view.setWidth(256); view.setHeight(256);
    view.setDocument(&doc); view.setHistory(&history); view.setBrushSettings(&brush);
    view.setActiveTool(QStringLiteral("brush"));
    auto config = view.pointerArbiter().config();
    config.touchMode = input::TouchCanvasMode::AllowAll;
    view.pointerArbiter().setConfig(config);
    const auto p = view.documentToViewport(128, 128);
    input::RawPointerEvent down;
    down.deviceId = 7; down.pointerId = 7;
    down.timestampNs = 1000000000ULL;
    down.phase = input::PointerPhase::Down;
    down.pointerType = input::PointerType::Touch;
    down.backend = input::InputBackend::QtNative;
    down.viewX = p.x(); down.viewY = p.y(); down.buttons = input::PrimaryButton;
    view.injectRawPointerEvent(down);
    QVERIFY(view.pointerArbiter().strokeActive());
    QVERIFY(history.strokeActive());
    auto* layer = doc.layers()->layerAt(0);
    QVERIFY(layer->tiles().pixel({128, 128}).value_or(0) != 0);
    QPointingDevice device(QStringLiteral("touch"), 1, QInputDevice::DeviceType::TouchScreen,
                           QPointingDevice::PointerType::Finger,
                           QInputDevice::Capability::Position, 10, 0);
    QTouchEvent cancel(QEvent::TouchCancel, &device, Qt::NoModifier, QList<QEventPoint>{});
    QCoreApplication::sendEvent(&view, &cancel);
    QVERIFY(!view.pointerArbiter().strokeActive());
    QVERIFY(!history.strokeActive());
    QCOMPARE(layer->tiles().pixel({128, 128}).value_or(0), 0U);

    // An unrelated finger cancellation must not discard an active pen stroke.
    down.deviceId = 8; down.pointerId = 8; down.timestampNs += 1000000;
    down.pointerType = input::PointerType::Pen;
    down.backend = input::InputBackend::AndroidStylus;
    down.capabilities.hasPressure = true; down.pressure = 0.8;
    view.injectRawPointerEvent(down);
    QVERIFY(view.pointerArbiter().strokeActive());
    QTouchEvent unrelated(QEvent::TouchCancel, &device, Qt::NoModifier, QList<QEventPoint>{});
    QCoreApplication::sendEvent(&view, &unrelated);
    QVERIFY(view.pointerArbiter().strokeActive());
    QVERIFY(history.strokeActive());
    view.cancelStroke();
}

void TestCanvasViewport::speedSettingsReachViewportRasterizer()
{
    struct Painted { quint64 hash = 1469598103934665603ULL; quint64 alpha = 0; bool committed = false; };
    auto paint = [](int property, int master, input::PointerType type, double pressure) {
        CanvasDocument doc; doc.setSize(QSize(256, 128));
        UndoStack history;
        BrushSettings brush;
        brush.setSize(20); brush.setOpacity(80); brush.setFlow(80); brush.setSpacing(45);
        brush.setPressureSize(70);
        input::TabletInputSettings settings;
        settings.setTouchMode(QStringLiteral("allow_all"));
        settings.setSpeedDynamics(master);
        settings.setSpeedAffectsSize(property == 0);
        settings.setSpeedAffectsOpacity(property == 1);
        settings.setSpeedAffectsFlow(property == 2);
        settings.setSpeedAffectsSpacing(property == 3);
        CanvasViewport view;
        view.setWidth(256); view.setHeight(128); view.setDocument(&doc);
        view.setHistory(&history); view.setBrushSettings(&brush); view.setInputSettings(&settings);
        view.setActiveTool(QStringLiteral("brush"));
        input::RawPointerEvent raw;
        raw.deviceId = 1; raw.pointerId = 1; raw.pointerType = type;
        raw.backend = type == input::PointerType::Pen ? input::InputBackend::AndroidStylus : input::InputBackend::QtNative;
        raw.capabilities.hasPressure = type == input::PointerType::Pen;
        raw.pressure = pressure;
        for (int i = 0; i <= 10; ++i) {
            const QPointF at = view.documentToViewport(32 + i * 18, 64);
            raw.viewX = at.x(); raw.viewY = at.y();
            raw.timestampNs = 1000000000ULL + quint64(i) * 10000000ULL;
            raw.phase = i == 0 ? input::PointerPhase::Down : (i == 10 ? input::PointerPhase::Up : input::PointerPhase::Move);
            raw.buttons = i == 10 ? input::NoButton : input::PrimaryButton;
            view.injectRawPointerEvent(raw);
        }
        Painted out; out.committed = history.canUndo();
        auto& tiles = doc.layers()->layerAt(0)->tiles();
        for (int y = 0; y < 128; ++y) for (int x = 0; x < 256; ++x) {
            const auto pixel = tiles.pixel({x, y}).value_or(0);
            out.hash = (out.hash ^ pixel) * 1099511628211ULL;
            out.alpha += pixel >> 24;
        }
        return out;
    };
    for (auto type : {input::PointerType::Mouse, input::PointerType::Touch, input::PointerType::Pen}) {
        for (int property = 0; property < 4; ++property) {
            const auto neutral = paint(property, 0, type, 0.8);
            const auto negative = paint(property, -100, type, 0.8);
            const auto positive = paint(property, 100, type, 0.8);
            QVERIFY(neutral.committed && negative.committed && positive.committed);
            QVERIFY(neutral.alpha > 0);
            QVERIFY2(negative.hash != positive.hash, qPrintable(QStringLiteral("property %1 pointer %2").arg(property).arg(int(type))));
            QVERIFY(neutral.hash != negative.hash || neutral.hash != positive.hash);
        }
        QCOMPARE(paint(-1, -100, type, 0.8).hash, paint(-1, 100, type, 0.8).hash);
    }
    // Pressure remains effective when speed is enabled on the same pen path.
    const auto light = paint(0, -100, input::PointerType::Pen, 0.25);
    const auto heavy = paint(0, -100, input::PointerType::Pen, 0.9);
    QVERIFY(light.committed && heavy.committed && heavy.alpha > light.alpha);
}

void TestCanvasViewport::actualWindowShortcuts()
{
    WorkspaceState workspace;
    // Nothing is open at start-up now, and the docks (including the canvas)
    // only become visible for an open project. Create the document the way the
    // New Project dialog does, before the window is built.
    QVERIFY(workspace.newDocument(1200, 900, false, QColor(Qt::white)));
    ApplicationConfig config;
    Settings settings(QStringLiteral("KomaPaintTests"), QStringLiteral("UndoWindow"));
    PanelManager panels;
    // The title field belongs to the Properties tab, which shares a dock group
    // with Color and is not the active tab in the default layout.
    panels.dockModel()->setActive(QStringLiteral("properties"));
    NewProjectSettings newProject;
    QQmlEngine engine; engine.addImportPath(QStringLiteral("qrc:/"));
    engine.rootContext()->setContextProperty(QStringLiteral("Workspace"), &workspace);
    engine.rootContext()->setContextProperty(QStringLiteral("Settings"), &settings);
    engine.rootContext()->setContextProperty(QStringLiteral("App"), &config);
    engine.rootContext()->setContextProperty(QStringLiteral("Panels"), &panels);
    engine.rootContext()->setContextProperty(QStringLiteral("Dock"), panels.dockModel());
    engine.rootContext()->setContextProperty(QStringLiteral("NewProject"), &newProject);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/workspaces/MainWindow.qml")));
    QObject* object = component.create();
    QVERIFY2(object, qPrintable(component.errorString()));
    auto* window = qobject_cast<QQuickWindow*>(object); QVERIFY(window);
    window->show(); QVERIFY(QTest::qWaitForWindowExposed(window));
    auto* canvas = object->findChild<CanvasViewport*>(QStringLiteral("canvasViewport")); QVERIFY(canvas);
    QTRY_VERIFY(canvas->document() == static_cast<QObject*>(workspace.document()));
    QTest::qWait(30); canvas->refreshNow();
    const auto location = canvas->mapToScene(QPointF(100, 100)).toPoint();
    const auto docPoint = canvas->viewportToDocument(100, 100);
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, location);
    QTest::mouseMove(window, location + QPoint(25, 0), 10);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, location + QPoint(25, 0));
    QCoreApplication::processEvents();
    auto& tiles = workspace.layers()->layerAt(0)->tiles();
    const TilePoint pixel{static_cast<int>(docPoint.x()) + 10, static_cast<int>(docPoint.y())};
    const auto painted = tiles.pixel(pixel).value(); QVERIFY(painted != 0);
    canvas->refreshNow();
    const auto visiblePaint = canvas->frameSnapshot().pixelColor(110, 100);
    QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(tiles.pixel(pixel).value(), 0U);
    canvas->refreshNow();
    QVERIFY(canvas->frameSnapshot().pixelColor(110, 100) != visiblePaint);
    QTest::keyClick(window, Qt::Key_Y, Qt::ControlModifier);
    QCOMPARE(tiles.pixel(pixel).value(), painted);
    canvas->refreshNow();
    QCOMPARE(canvas->frameSnapshot().pixelColor(110, 100), visiblePaint);
    const auto secondLocation = location + QPoint(0, 30);
    const TilePoint secondPixel{pixel.x, pixel.y + 30};
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, secondLocation);
    QTest::mouseMove(window, secondLocation + QPoint(25, 0), 10);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, secondLocation + QPoint(25, 0));
    QCoreApplication::processEvents();
    QVERIFY(tiles.pixel(secondPixel).value() != 0);
    QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(tiles.pixel(secondPixel).value(), 0U);
    QCOMPARE(tiles.pixel(pixel).value(), painted);
    QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(tiles.pixel(pixel).value(), 0U);
    QTest::keyClick(window, Qt::Key_Y, Qt::ControlModifier);
    QCOMPARE(tiles.pixel(pixel).value(), painted);
    QTest::keyClick(window, Qt::Key_Y, Qt::ControlModifier);
    QVERIFY(tiles.pixel(secondPixel).value() != 0);
    QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
    const auto thirdLocation = location + QPoint(0, 60);
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, thirdLocation);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, thirdLocation);
    QCoreApplication::processEvents();
    QVERIFY(!workspace.history()->canRedo());
    QCOMPARE(tiles.pixel(secondPixel).value(), 0U);
    auto* title = findVisual(window->contentItem(), QStringLiteral("documentTitleField")); QVERIFY(title);
    title->forceActiveFocus(); QTest::qWait(20);
    QTest::keyClick(window, Qt::Key_X);
    QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(tiles.pixel(pixel).value(), painted); // text undo must not undo artwork
    delete object;
}

void TestCanvasViewport::brushEngineBoundaryAndNonDestructiveSwitching()
{
    CanvasDocument doc;
    doc.setSize(QSize(256, 256));
    doc.setSurfaceId(QStringLiteral("cold-press"));
    UndoStack history;
    CanvasViewport view;
    view.setWidth(256);
    view.setHeight(256);
    view.setHistory(&history);
    view.setDocument(&doc);
    view.refreshNow();

    BrushSettings brush;
    // Digital is the default Brush Engine.
    QCOMPARE(brush.brushEngine(), QStringLiteral("digital"));
    QVERIFY(!brush.isRealisticEngine());

    // Digital stroke uses digital tiles and allocates zero material tiles,
    // even when a Paint Mixer mixture is loaded on BrushSettings.
    QVariantList components;
    components.push_back(QVariantMap{{QStringLiteral("pigmentId"), QStringLiteral("PY3")},
                                     {QStringLiteral("mass"), 0.5}});
    components.push_back(QVariantMap{{QStringLiteral("pigmentId"), QStringLiteral("PB15")},
                                     {QStringLiteral("mass"), 0.5}});
    const QVariantMap mixture{{QStringLiteral("mediumId"), QStringLiteral("gouache")},
                              {QStringLiteral("pigments"), components},
                              {QStringLiteral("water"), 0.4},
                              {QStringLiteral("binder"), 0.2},
                              {QStringLiteral("filler"), 0.1},
                              {QStringLiteral("drying"), 0.0},
                              {QStringLiteral("settling"), 0.0}};
    QVERIFY(brush.loadMaterialMixture(mixture));
    QCOMPARE(brush.brushEngine(), QStringLiteral("digital"));

    brush.setSize(18);
    const QPointF digitalPt = view.documentToViewport(50, 50);
    QVERIFY(view.beginStroke(digitalPt.x(), digitalPt.y(), 1.0, &brush, QColor(30, 80, 210)));
    view.endStroke(digitalPt.x(), digitalPt.y(), 1.0);

    Layer* layer = doc.layers()->layerAt(0);
    QVERIFY(layer);
    QVERIFY(layer->tiles().allocatedTiles() > 0);
    QCOMPARE(layer->materialTiles().allocatedTiles(), std::size_t(0));
    QVERIFY(!brush.materialMixture().isEmpty());

    // Attempting a Realistic-only brush preset in Digital mode fails cleanly with explanation.
    QSignalSpy errors(&view, &CanvasViewport::strokeError);
    brush.setTraditionalMedia(true);
    QVERIFY(brush.isBlockedByDigitalEngine());
    const QPointF blockedPt = view.documentToViewport(120, 120);
    QVERIFY(!view.beginStroke(blockedPt.x(), blockedPt.y(), 1.0, &brush, Qt::red));
    QCOMPARE(errors.size(), 1);
    QVERIFY(errors.takeFirst().at(0).toString().contains(QStringLiteral("Realistic")));
    QCOMPARE(layer->materialTiles().allocatedTiles(), std::size_t(0));

    // Switch to Realistic engine: existing digital artwork stays intact, and
    // new strokes use the material engine and preserved Paint Mixer mixture.
    brush.setBrushEngine(QStringLiteral("realistic"));
    QVERIFY(brush.isRealisticEngine());
    QVERIFY(!brush.isBlockedByDigitalEngine());
    const QPointF realisticPt = view.documentToViewport(160, 160);
    QVERIFY(view.beginStroke(realisticPt.x(), realisticPt.y(), 1.0, &brush, Qt::black));
    view.endStroke(realisticPt.x(), realisticPt.y(), 1.0);
    QVERIFY(layer->materialTiles().allocatedTiles() > 0);
    const auto matBatch = layer->materialTiles().batchAt({160, 160});
    QVERIFY(matBatch && matBatch->pigments.size() == 2);
    QVERIFY((layer->tiles().pixel({50, 50}).value() >> 24) > 0);

    // Switch back to Digital engine: material layers remain uncorrupted, keep
    // pigment identities, render accurately in Digital mode, and preserve undo/substrate.
    brush.setBrushEngine(QStringLiteral("digital"));
    brush.setTraditionalMedia(false);
    QCOMPARE(doc.surfaceId(), QStringLiteral("cold-press"));
    QVERIFY(!brush.materialMixture().isEmpty());
    const auto afterSwitchBatch = layer->materialTiles().batchAt({160, 160});
    QVERIFY(afterSwitchBatch && afterSwitchBatch->pigments.size() == 2);
    view.refreshNow();
    const QVariant renderedMat = view.colorAt(realisticPt.x(), realisticPt.y());
    QVERIFY(renderedMat.isValid());
    const QColor matColor = renderedMat.value<QColor>();
    QVERIFY(matColor.green() > matColor.red());

    // A new Digital stroke on a second region does not disturb material artwork or history.
    const QPointF secondDigitalPt = view.documentToViewport(210, 60);
    QVERIFY(view.beginStroke(secondDigitalPt.x(), secondDigitalPt.y(), 1.0, &brush, QColor(200, 40, 40)));
    view.endStroke(secondDigitalPt.x(), secondDigitalPt.y(), 1.0);
    QVERIFY((layer->tiles().pixel({210, 60}).value() >> 24) > 0);
    QVERIFY(layer->materialTiles().batchAt({160, 160}).has_value());

    // Undo in Digital mode cleanly undoes the Digital stroke without touching material artwork.
    QVERIFY(history.canUndo());
    history.undo();
    QCOMPARE(layer->tiles().pixel({210, 60}).value(), 0U);
    QVERIFY(layer->materialTiles().batchAt({160, 160}).has_value());

    // .koma save/open preserves both Digital and Realistic strokes on the layer.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString komaPath = dir.filePath(QStringLiteral("mixed_engines.koma"));
    QString err;
    QVERIFY2(DocumentFile::save(doc, komaPath, &err), qPrintable(err));
    auto reopened = std::unique_ptr<CanvasDocument>(DocumentFile::open(komaPath, &err));
    QVERIFY2(reopened != nullptr, qPrintable(err));
    Layer* reopenedLayer = reopened->layers()->layerAt(0);
    QVERIFY(reopenedLayer);
    QVERIFY((reopenedLayer->tiles().pixel({50, 50}).value() >> 24) > 0);
    const auto reopenedMat = reopenedLayer->materialTiles().batchAt({160, 160});
    QVERIFY(reopenedMat && reopenedMat->pigments.size() == 2);
}

void TestCanvasViewport::watercolourCleanWaterAndPaintLiftingInViewport()
{
    CanvasDocument doc;
    doc.setSize(QSize(256, 256));
    doc.setSurfaceId(QStringLiteral("cold-press"));
    UndoStack history;
    BrushSettings brush;
    brush.setBrushEngine(QStringLiteral("realistic"));
    brush.setTraditionalMedia(true);
    brush.setMediumId(QStringLiteral("watercolour"));
    brush.setMaterialPresetId(QStringLiteral("watercolour-round"));
    brush.setSize(20);
    brush.setWaterAmount(78);
    brush.setPigmentConcentration(50);

    CanvasViewport viewport;
    viewport.setWidth(256);
    viewport.setHeight(256);
    viewport.setHistory(&history);
    viewport.setDocument(&doc);
    viewport.refreshNow();

    const QPointF p0 = viewport.documentToViewport(60.0, 128.0);
    const QPointF p1 = viewport.documentToViewport(128.0, 128.0);
    const QPointF p2 = viewport.documentToViewport(196.0, 128.0);
    const QColor wcColor(QStringLiteral("#1f5da8"));
    QVERIFY(viewport.beginStroke(p0.x(), p0.y(), 0.85, &brush, wcColor));
    viewport.continueStroke(p1.x(), p1.y(), 0.85);
    viewport.continueStroke(p2.x(), p2.y(), 0.85);
    viewport.endStroke(p2.x(), p2.y(), 0.85);

    Layer* layer = doc.layers()->layerAt(0);
    QVERIFY(layer);
    const auto paintedBatch = layer->materialTiles().batchAt({128, 128});
    QVERIFY(paintedBatch && paintedBatch->mediumId == "watercolour");
    const double initialPigment = paintedBatch->pigmentMass();
    QVERIFY(initialPigment > 0.0);

    // Clean Water never introduces primary color pigment even when brush color is red.
    brush.setMaterialPresetId(QStringLiteral("clean-water"));
    brush.setSize(20);
    const QPointF w0 = viewport.documentToViewport(60.0, 60.0);
    QVERIFY(viewport.beginStroke(w0.x(), w0.y(), 0.8, &brush, QColor(QStringLiteral("#e6192e"))));
    viewport.endStroke(w0.x(), w0.y(), 0.8);
    const auto cleanSpot = layer->materialTiles().batchAt({60, 60});
    QVERIFY(cleanSpot && cleanSpot->water > 0.0);
    QCOMPARE(cleanSpot->pigmentMass(), 0.0);

    // Paint Lifting reduces existing pigment mass cleanly without erasing via digital plane.
    brush.setMaterialPresetId(QStringLiteral("paint-lifting"));
    brush.setPickup(72);
    const QPointF l0 = viewport.documentToViewport(128.0, 118.0);
    const QPointF l1 = viewport.documentToViewport(128.0, 138.0);
    QVERIFY(viewport.beginStroke(l0.x(), l0.y(), 0.85, &brush, wcColor));
    viewport.continueStroke(l1.x(), l1.y(), 0.85);
    viewport.endStroke(l1.x(), l1.y(), 0.85);
    const auto liftedSpot = layer->materialTiles().batchAt({128, 128});
    QVERIFY(liftedSpot && liftedSpot->pigmentMass() < initialPigment);
    QCOMPARE(layer->tiles().allocatedTiles(), std::size_t(0));
}

void TestCanvasViewport::speedDynamicsSettingsRoundTrip()
{
    Settings settings(QStringLiteral("KomaPaintTests"), QStringLiteral("SpeedDynamicsSettings"));
    input::TabletInputSettings speedSettings;
    speedSettings.attachSettings(&settings);
    speedSettings.applyVariantMap(speedSettings.defaultVariantMap());

    QCOMPARE(speedSettings.speedDynamics(), 0);
    QVERIFY(speedSettings.speedDynamicsSummary().contains(QStringLiteral("neutral")));
    QVERIFY(speedSettings.speedDynamicsConfig().master == 0.0);

    speedSettings.setSpeedDynamics(-73);
    speedSettings.setSpeedAffectsSize(true);
    speedSettings.setSpeedAffectsOpacity(false);
    speedSettings.setSpeedAffectsFlow(true);
    speedSettings.setSpeedAffectsSpacing(false);
    speedSettings.setSpeedInvertFlow(true);
    QCOMPARE(speedSettings.speedDynamics(), -73);
    const auto config = speedSettings.speedDynamicsConfig();
    QVERIFY(std::abs(config.master + 0.73) < 1e-12);
    QVERIFY(config.sizeEnabled);
    QVERIFY(!config.opacityEnabled);
    QVERIFY(config.flowEnabled);
    QVERIFY(config.flowInverted);
    QVERIFY(!config.spacingEnabled);
    QVERIFY(speedSettings.speedDynamicsSummary().contains(QStringLiteral("Slower")));
    QVERIFY(speedSettings.speedDynamicsSummary().contains(QStringLiteral("size")));
    QVERIFY(speedSettings.speedDynamicsSummary().contains(QStringLiteral("opposite")));
    QVERIFY(speedSettings.speedDynamicsSummary().contains(QStringLiteral("pressure")));

    // Values are bounded rather than accepted blindly.
    speedSettings.setSpeedDynamics(500);
    QCOMPARE(speedSettings.speedDynamics(), 100);
    speedSettings.setSpeedDynamics(-500);
    QCOMPARE(speedSettings.speedDynamics(), -100);

    const QVariantMap saved = speedSettings.toVariantMap();
    speedSettings.restoreDefaults();
    QCOMPARE(speedSettings.speedDynamics(), 0);
    QVERIFY(speedSettings.speedAffectsSize());
    QVERIFY(!speedSettings.speedAffectsFlow());
    QVERIFY(speedSettings.applyVariantMap(saved));
    QCOMPARE(speedSettings.speedDynamics(), -100);
    QVERIFY(speedSettings.speedAffectsFlow());
    QVERIFY(speedSettings.speedInvertFlow());
}

QTEST_MAIN(TestCanvasViewport)
#include "TestCanvasViewport.moc"
