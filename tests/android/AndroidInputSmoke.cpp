#include "AndroidInputSmoke.h"
#include "app/CanvasViewport.h"
#include "app/BrushSettings.h"
#include "canvas/CanvasDocument.h"
#include "input/TabletInputSettings.h"
#include "history/UndoStack.h"
#include "layers/Layer.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QJniObject>
#include <QPointingDevice>
#include <QQuickWindow>
#include <QTimer>
#include <QTabletEvent>
#include <QTouchEvent>
#include <QtCore/qcoreapplication_platform.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace komapaint {
namespace {
struct Frame { QEvent::Type type; QPointF pos; ulong timestamp; qreal pressure; qreal tiltX = 0; qreal tiltY = 0; };
class Capture final : public QObject {
public:
    QList<Frame> frames;
    QList<Frame> windowFrames;
    QList<Frame> penFrames;
    QList<Frame> windowPenFrames;
    QObject* window = nullptr;
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::TabletPress || event->type() == QEvent::TabletMove || event->type() == QEvent::TabletRelease) {
            auto* tablet = static_cast<QTabletEvent*>(event);
            auto& output = watched == window ? windowPenFrames : penFrames;
            output.append({event->type(), tablet->position(), tablet->timestamp(), tablet->pressure(), tablet->xTilt(), tablet->yTilt()});
            return false;
        }
        if (event->type() != QEvent::TouchBegin && event->type() != QEvent::TouchUpdate &&
            event->type() != QEvent::TouchEnd && event->type() != QEvent::TouchCancel) return false;
        auto* touch = static_cast<QTouchEvent*>(event);
        auto& output = watched == window ? windowFrames : frames;
        if (event->type() == QEvent::TouchCancel) output.append({event->type(), {}, touch->timestamp(), 0});
        else if (!touch->points().isEmpty()) {
            const auto& point = touch->points().first();
            output.append({event->type(), point.position(), touch->timestamp(), point.pressure()});
        }
        return false;
    }
};
}

// Emulator-only synthetic viewport test. This measures the CPU path to the
// composited frame, not real pen delivery or display scanout.
static QString verifySmallSolidViewport()
{
    struct Restore { QByteArray old=qgetenv("KOMAPAINT_SMALL_SOLID_COVERAGE");
        bool present=qEnvironmentVariableIsSet("KOMAPAINT_SMALL_SOLID_COVERAGE");
        ~Restore() { if(present) qputenv("KOMAPAINT_SMALL_SOLID_COVERAGE",old); else qunsetenv("KOMAPAINT_SMALL_SOLID_COVERAGE"); } } restore;
    qputenv("KOMAPAINT_SMALL_SOLID_COVERAGE","1");
    CanvasDocument doc; doc.setSize(QSize(160,128)); doc.setTransparentBackground(true);
    UndoStack history; CanvasViewport view; view.setWidth(320); view.setHeight(256);
    view.setHistory(&history); view.setDocument(&doc); view.refreshNow();
    BrushSettings brush; brush.setSize(2); brush.setHardness(100); brush.setOpacity(100); brush.setFlow(100);
    brush.setPressureOpacity(0); brush.setPressureSize(0); brush.setPressureFlow(0);
    const QPointF a=view.documentToViewport(20.25,30.25), z=view.documentToViewport(100.25,30.25);
    auto* layer=doc.layers()->layerAt(0);
    if (!view.beginStroke(a.x(),a.y(),1,&brush,Qt::black)) return QStringLiteral("Small solid stroke did not begin");
    QElapsedTimer timer; timer.start(); view.continueStroke(z.x(),z.y(),1); view.refreshNow();
    const auto micros=timer.nsecsElapsed()/1000;
    const auto pixel=layer->tiles().pixel({40,31}).value_or(0);
    if ((pixel>>24)!=64) return QStringLiteral("Small solid coverage mismatch: %1").arg(pixel>>24);
    const QImage live=view.frameSnapshot(); view.endStroke(z.x(),z.y(),1); view.refreshNow();
    if (view.frameSnapshot()!=live || !history.canUndo()) return QStringLiteral("Small solid live/commit mismatch");
    history.undo(); if (layer->tiles().pixel({40,31}).value_or(0)!=0) return QStringLiteral("Small solid undo mismatch");
    history.redo(); if (layer->tiles().pixel({40,31}).value_or(0)!=pixel) return QStringLiteral("Small solid redo mismatch");
    if (!view.beginStroke(a.x(),a.y(),1,&brush,Qt::red)) return QStringLiteral("Small solid cancel stroke did not begin");
    view.continueStroke(z.x(),z.y(),1); view.cancelStroke();
    if (layer->tiles().pixel({40,31}).value_or(0)!=pixel) return QStringLiteral("Small solid cancel mismatch");
    brush.setSize(4);
    const QPointF ma=view.documentToViewport(20.25,100.25), mz=view.documentToViewport(100.25,100.25);
    if (!view.beginStroke(ma.x(),ma.y(),1,&brush,Qt::black)) return QStringLiteral("Four-pixel stroke did not begin");
    view.endStroke(mz.x(),mz.y(),1);
    if ((layer->tiles().pixel({40,102}).value_or(0)>>24)!=64) return QStringLiteral("Four-pixel coverage mismatch");
    history.undo(); if (layer->tiles().pixel({40,102}).value_or(0)!=0) return QStringLiteral("Four-pixel undo mismatch");
    brush.setSize(2);
    brush.setPressureSize(100);
    const QPointF low=view.documentToViewport(20.25,60.25), high=view.documentToViewport(100.25,60.25);
    if (!view.beginStroke(low.x(),low.y(),0,&brush,Qt::black)) return QStringLiteral("Pressure-size stroke did not begin");
    view.continueStroke(high.x(),high.y(),1); view.endStroke(high.x(),high.y(),1);
    if (layer->tiles().pixel({25,61}).value_or(0)!=0 || !(layer->tiles().pixel({95,61}).value_or(0)>>24))
        return QStringLiteral("Pressure-size geometry mismatch");
    history.undo(); if (layer->tiles().pixel({95,61}).value_or(0)!=0) return QStringLiteral("Pressure-size undo mismatch");
    brush.setPressureSize(0);
    qInfo("Android emulator small solid software event-to-frame %lld us", static_cast<long long>(micros));
    // Paired repeated timings: same input and refresh cadence, both renderers.
    // This is still software event-to-frame time, not device input-to-photon.
    for (int zoom : {100,200}) for (int diameter : {2,4}) for (int mode : {0,1}) {
        if(mode) qputenv("KOMAPAINT_SMALL_SOLID_COVERAGE","1"); else qunsetenv("KOMAPAINT_SMALL_SOLID_COVERAGE");
        brush.setSize(diameter);
        CanvasDocument canvas; canvas.setSize(QSize(160,128)); canvas.setTransparentBackground(true);
        UndoStack undo; CanvasViewport viewport; viewport.setWidth(320); viewport.setHeight(256);
        viewport.setHistory(&undo); viewport.setDocument(&canvas); viewport.setZoom(zoom); viewport.refreshNow();
        const auto point=[&](int i) { return viewport.documentToViewport(20.25+3*i,60.25+8*std::sin(.42*i)); };
        auto p=point(0); if(!viewport.beginStroke(p.x(),p.y(),1,&brush,Qt::black)) return QStringLiteral("Latency stroke did not begin");
        QList<qint64> times; int visible=0;
        for(int i=1;i<=30;++i) {
            p=point(i); QElapsedTimer t; t.start(); viewport.continueStroke(p.x(),p.y(),1); viewport.refreshNow();
            times.append(t.nsecsElapsed());
            const auto d=viewport.viewportToDocument(p.x(),p.y());
            visible+=((canvas.layers()->layerAt(0)->tiles().pixel({qint64(std::floor(d.x())),qint64(std::floor(d.y()))}).value_or(0)>>24)!=0);
        }
        viewport.endStroke(p.x(),p.y(),1); if(visible!=30 || !undo.canUndo()) return QStringLiteral("Latency stroke lost a sample");
        std::sort(times.begin(),times.end());
        qInfo("Android emulator paired software event-to-frame zoom=%d candidate=%d size=%d p50_us=%lld p95_us=%lld visible=%d",
              zoom,mode,diameter,static_cast<long long>(times[14]/1000),static_cast<long long>(times[28]/1000),visible);
    }
    return {};
}

// Synthetic input through the same viewport arbiter and production Digital
// stroke path on Android. This supplements the MotionEvent-history checks; it
// is not evidence of physical tablet/stylus sampling or presentation latency.
static QString verifyCausalCurveViewport()
{
    struct Restore { QByteArray old=qgetenv("KOMAPAINT_CAUSAL_CURVES");
        bool present=qEnvironmentVariableIsSet("KOMAPAINT_CAUSAL_CURVES");
        ~Restore() { if(present) qputenv("KOMAPAINT_CAUSAL_CURVES",old); else qunsetenv("KOMAPAINT_CAUSAL_CURVES"); } } restore;
    for(auto type : {input::PointerType::Touch,input::PointerType::Pen}) {
        auto paint=[&](int stride, bool candidate) -> std::vector<std::uint32_t> {
            if(candidate) qputenv("KOMAPAINT_CAUSAL_CURVES","1"); else qunsetenv("KOMAPAINT_CAUSAL_CURVES");
            CanvasDocument doc; doc.setSize(QSize(256,256)); doc.setTransparentBackground(true);
            UndoStack history; BrushSettings brush; brush.setSize(16); brush.setHardness(100);
            brush.setOpacity(100); brush.setFlow(100); brush.setPressureSize(type==input::PointerType::Pen ? 100 : 0);
            brush.setPressureOpacity(type==input::PointerType::Pen ? 100 : 0); brush.setPressureFlow(0);
            CanvasViewport view; view.setWidth(400); view.setHeight(400); view.setDocument(&doc);
            view.setHistory(&history); view.setBrushSettings(&brush); view.setActiveTool(QStringLiteral("brush"));
            auto cfg=view.pointerArbiter().config(); cfg.touchMode=input::TouchCanvasMode::AllowAll;
            view.pointerArbiter().setConfig(cfg); view.setZoom(42); view.setViewRotation(3); view.refreshNow();
            input::RawPointerEvent raw; raw.deviceId=1; raw.pointerId=1; raw.pointerType=type;
            raw.backend=type==input::PointerType::Pen ? input::InputBackend::AndroidStylus : input::InputBackend::QtNative;
            raw.capabilities.hasPressure=type==input::PointerType::Pen;
            for(int i=0;i<=128;i+=stride) {
                const double a=6.283185307179586*i/128.;
                const auto p=view.documentToViewport(128+80*std::cos(a),128+80*std::sin(a));
                raw.viewX=p.x(); raw.viewY=p.y(); raw.timestampNs=1000000000ULL+quint64(i)*10000000ULL;
                raw.phase=i==0 ? input::PointerPhase::Down : i==128 ? input::PointerPhase::Up : input::PointerPhase::Move;
                raw.buttons=i==128 ? input::NoButton : input::PrimaryButton;
                raw.pressure=raw.capabilities.hasPressure ? .6+.3*std::sin(a) : 1;
                view.injectRawPointerEvent(raw);
            }
            if(!history.canUndo() || view.pointerArbiter().strokeActive()) return {};
            std::vector<std::uint32_t> pixels; pixels.reserve(256*256);
            const auto& store=doc.layers()->layerAt(0)->tiles();
            for(int y=0;y<256;++y) for(int x=0;x<256;++x) pixels.push_back(store.pixel({x,y}).value_or(0));
            return pixels;
        };
        const auto ref=paint(1,false),old=paint(8,false),candidate=paint(8,true);
        if(ref.empty() || old.size()!=ref.size() || candidate.size()!=ref.size())
            return QStringLiteral("Causal-curve viewport input or transaction failed");
        qint64 oldError=0,newError=0;
        for(std::size_t i=0;i<ref.size();++i) {
            const int a=int(ref[i]>>24); oldError+=std::abs(a-int(old[i]>>24));
            newError+=std::abs(a-int(candidate[i]>>24));
        }
        qInfo("Android emulator causal circle pointer=%s old=%lld candidate=%lld",
              type==input::PointerType::Touch ? "finger" : "stylus",
              static_cast<long long>(oldError),static_cast<long long>(newError));
        if(newError>=oldError) return QStringLiteral("Causal-curve viewport did not improve sampled circle");
    }
    return {};
}

QString verifyAndroidMotionHistory(QQuickWindow* window, CanvasViewport* canvas)
{
    if (!window || !canvas || !canvas->document()) return QStringLiteral("Missing Android test canvas");
#if defined(KOMAPAINT_ANDROID_TEST_CAUSAL_DEFAULT)
    if (qEnvironmentVariableIntValue("KOMAPAINT_CAUSAL_CURVES") != 1)
        return QStringLiteral("Android test candidate did not enable causal curves on normal launch");
#endif
    if (const QString failure=verifySmallSolidViewport(); !failure.isEmpty()) return failure;
    if (const QString failure=verifyCausalCurveViewport(); !failure.isEmpty()) return failure;
    auto* settings = qobject_cast<input::TabletInputSettings*>(canvas->inputSettings());
    if (!settings) return QStringLiteral("Missing tablet settings");
    const QString oldMode = settings->touchMode();
    settings->setTouchMode(QStringLiteral("allow_all"));
    canvas->setActiveTool(QStringLiteral("brush"));
    Capture capture;
    QList<quint64> acceptedTabletTimes;
    QList<int> tabletDecisions;
    QObject::connect(canvas, &CanvasViewport::androidTabletSampleProcessed, &capture,
                     [&](quint64 time, int decision) {
                         acceptedTabletTimes.append(time);
                         tabletDecisions.append(decision);
                     });
    capture.window = window;
    window->installEventFilter(&capture);
    canvas->installEventFilter(&capture);
    const QPointF start(canvas->width() / 2.0 - 30.25, canvas->height() / 2.0 - 20.125);
    const QPointF scene = canvas->mapToScene(start);
    const qreal scale = window->devicePixelRatio();
    QJniObject target(reinterpret_cast<jobject>(window->winId()));
    if (!target.isValid()) return QStringLiteral("Android QtWindow is unavailable");
    auto future = QNativeInterface::QAndroidApplication::runOnAndroidMainThread([target, scene, scale]() -> QVariant {
        const jboolean ok = QJniObject::callStaticMethod<jboolean>(
            "org/qtproject/qt/android/KomaAndroidMotionTest", "send",
            "(Landroid/view/View;FFF)Z", target.object(), jfloat(scene.x() * scale),
            jfloat(scene.y() * scale), jfloat(scale));
        return QVariant(bool(ok));
    });
    QFutureWatcher<QVariant> watcher;
    QEventLoop wait;
    QTimer timeout; timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &wait, &QEventLoop::quit);
    QObject::connect(&watcher, &QFutureWatcher<QVariant>::finished, &wait, &QEventLoop::quit);
    watcher.setFuture(future); timeout.start(8000); wait.exec();
    if (!watcher.isFinished() || !watcher.result().toBool()) {
        settings->setTouchMode(oldMode);
        return QStringLiteral("Could not send synthetic Android MotionEvents");
    }
    QEventLoop drain;
    QTimer::singleShot(300, &drain, &QEventLoop::quit);
    drain.exec();
    settings->setTouchMode(oldMode);
    if (capture.frames.size() != 7) {
        auto describe = [](const QList<Frame>& frames) {
            QStringList out;
            for (const auto& f : frames)
                out << QStringLiteral("%1@%2(%3,%4)").arg(int(f.type)).arg(f.timestamp).arg(f.pos.x()).arg(f.pos.y());
            return out.join(u' ');
        };
        return QStringLiteral("Expected 7 canvas touch events, got %1: [%2]; window events=%3: [%4]; scene=%5,%6 dpr=%7")
            .arg(capture.frames.size()).arg(describe(capture.frames)).arg(capture.windowFrames.size())
            .arg(describe(capture.windowFrames)).arg(scene.x()).arg(scene.y()).arg(scale);
    }
    const QPointF expected[] = {start, start + QPointF(10.25, 0), start + QPointF(10.25, 18.75),
                                start + QPointF(25.5, 18.75), start + QPointF(30.5, 18.75)};
    const qreal pressure[] = {0.3, 0.4, 0.6, 0.8, 0.0};
    for (int i = 0; i < 5; ++i) {
        if (std::hypot(capture.frames[i].pos.x() - expected[i].x(),
                       capture.frames[i].pos.y() - expected[i].y()) > 0.2)
            return QStringLiteral("Touch coordinate mismatch at %1: %2,%3 expected %4,%5")
                .arg(i).arg(capture.frames[i].pos.x()).arg(capture.frames[i].pos.y())
                .arg(expected[i].x()).arg(expected[i].y());
        if (i > 0 && capture.frames[i].timestamp - capture.frames[i - 1].timestamp != 8)
            return QStringLiteral("Incorrect Android historical timestamps at frame %1").arg(i);
        if (i < 4 && std::abs(capture.frames[i].pressure - pressure[i]) > 0.02)
            return QStringLiteral("Incorrect Android historical pressure at frame %1").arg(i);
    }
    if (capture.frames[0].type != QEvent::TouchBegin || capture.frames[4].type != QEvent::TouchEnd ||
        capture.frames[5].type != QEvent::TouchBegin || capture.frames[6].type != QEvent::TouchCancel ||
        canvas->pointerArbiter().strokeActive())
        return QStringLiteral("Touch lifecycle or cancellation was not preserved");
    if (capture.penFrames.size() != 5) {
        QStringList out;
        for (const auto& frame : capture.windowPenFrames)
            out << QStringLiteral("%1@%2(%3,%4)").arg(int(frame.type)).arg(frame.timestamp).arg(frame.pos.x()).arg(frame.pos.y());
        return QStringLiteral("Expected 5 canvas stylus events, got %1; window pen events=%2: [%3]")
            .arg(capture.penFrames.size()).arg(capture.windowPenFrames.size()).arg(out.join(u' '));
    }
    for (int i = 0; i < 5; ++i) {
        const auto penExpected = expected[i] + QPointF(0, 35);
        if (std::hypot(capture.penFrames[i].pos.x() - penExpected.x(),
                       capture.penFrames[i].pos.y() - penExpected.y()) > 0.2)
            return QStringLiteral("Stylus coordinate mismatch at %1").arg(i);
        if (i > 0 && capture.penFrames[i].timestamp - capture.penFrames[i - 1].timestamp != 8)
            return QStringLiteral("Incorrect stylus historical timestamps at frame %1").arg(i);
        if (i < 4 && std::abs(capture.penFrames[i].pressure - pressure[i]) > 0.02)
            return QStringLiteral("Incorrect stylus historical pressure at frame %1").arg(i);
        if (std::abs(capture.penFrames[i].tiltX - 19.0) > 1.0 ||
            std::abs(capture.penFrames[i].tiltY + 23.0) > 1.0)
            return QStringLiteral("Incorrect stylus tilt at frame %1: %2,%3")
                .arg(i).arg(capture.penFrames[i].tiltX).arg(capture.penFrames[i].tiltY);
    }
    if (capture.penFrames.first().type != QEvent::TabletPress || capture.penFrames.last().type != QEvent::TabletRelease)
        return QStringLiteral("Stylus lifecycle was not preserved");
    if (acceptedTabletTimes.size() != 5)
        return QStringLiteral("Expected 5 processed tablet samples, got %1").arg(acceptedTabletTimes.size());
    for (int i = 0; i < 5; ++i) {
        if (tabletDecisions[i] != int(input::ArbiterDecision::Accept) ||
            acceptedTabletTimes[i] != quint64(capture.penFrames[i].timestamp) * 1000000ULL)
            return QStringLiteral("Tablet arbiter sample %1 rejected or timestamp changed: decision=%2 actual=%3 expected=%4")
                .arg(i).arg(tabletDecisions[i]).arg(acceptedTabletTimes[i])
                .arg(quint64(capture.penFrames[i].timestamp) * 1000000ULL);
    }
    auto* document = qobject_cast<CanvasDocument*>(canvas->document());
    const QPointF turn = canvas->viewportToDocument(expected[2].x(), expected[2].y());
    const auto pixel = document->layers()->layerAt(0)->tiles().pixel({qint64(std::floor(turn.x())), qint64(std::floor(turn.y()))});
    if (!pixel || (*pixel >> 24) == 0)
        return QStringLiteral("Historical corner was not rasterized");

    auto* history = qobject_cast<UndoStack*>(canvas->history());
    if (!history) return QStringLiteral("Missing canvas undo stack");
    // Test both devices with a distinct untouched area and compare history
    // bytes and actual pixels, then require the next stroke to commit.
    const bool oldPalm = settings->palmRejection();
    settings->setTouchMode(QStringLiteral("allow_all"));
    settings->setPalmRejection(false);
    auto sendGesture = [&](const QPointF& position, int tool, bool cancel) {
        const QPointF where = canvas->mapToScene(position);
        auto result = QNativeInterface::QAndroidApplication::runOnAndroidMainThread([=]() -> QVariant {
            return bool(QJniObject::callStaticMethod<jboolean>(
                "org/qtproject/qt/android/KomaAndroidMotionTest", "gesture",
                "(Landroid/view/View;FFFIZ)Z", target.object(), jfloat(where.x() * scale),
                jfloat(where.y() * scale), jfloat(scale), jint(tool), jboolean(cancel)));
        });
        QFutureWatcher<QVariant> done;
        QEventLoop loop;
        QTimer limit; limit.setSingleShot(true);
        QObject::connect(&limit, &QTimer::timeout, &loop, &QEventLoop::quit);
        QObject::connect(&done, &QFutureWatcher<QVariant>::finished, &loop, &QEventLoop::quit);
        done.setFuture(result); limit.start(8000); loop.exec();
        if (!done.isFinished() || !done.result().toBool()) return false;
        QEventLoop flush; QTimer::singleShot(150, &flush, &QEventLoop::quit); flush.exec();
        return true;
    };
    QString error;
    int rollbacks = 0;
    QObject::connect(history, &UndoStack::strokeRolledBack, &capture, [&] { ++rollbacks; });
    for (int tool : {2, 1}) { // MotionEvent TOOL_TYPE_STYLUS, TOOL_TYPE_FINGER
        const QPointF point = start + QPointF(-75, tool == 2 ? 70 : 120);
        const QPointF at = canvas->viewportToDocument(point.x(), point.y());
        const TilePoint documentPoint{qint64(std::floor(at.x())), qint64(std::floor(at.y()))};
        auto& tiles = document->layers()->layerAt(0)->tiles();
        const auto before = tiles.pixel(documentPoint);
        const auto bytes = history->memoryBytes();
        const int rollbackCount = rollbacks;
        if (!sendGesture(point, tool, true) || rollbacks != rollbackCount + 1 ||
            history->strokeActive() || canvas->pointerArbiter().strokeActive() ||
            history->memoryBytes() != bytes || tiles.pixel(documentPoint) != before) {
            error = QStringLiteral("Cancellation failed for Android tool %1 (rollbacks=%2, active=%3, history=%4/%5)")
                .arg(tool).arg(rollbacks - rollbackCount).arg(history->strokeActive())
                .arg(history->memoryBytes()).arg(bytes);
            break;
        }
        const auto frameStart = capture.frames.size();
        const bool sent = sendGesture(point, tool, false);
        if (!sent || history->strokeActive() ||
            canvas->pointerArbiter().strokeActive() || tiles.pixel(documentPoint) == before ||
            history->memoryBytes() <= bytes) {
            QStringList events;
            for (qsizetype i = frameStart; i < capture.frames.size(); ++i)
                events << QString::number(int(capture.frames[i].type));
            const auto& telemetry = canvas->pointerArbiter().telemetry();
            error = QStringLiteral("Gesture after cancellation failed for Android tool %1: sent=%2 histActive=%3 arbActive=%4 pixelSame=%5 bytes=%6/%7 events=%8 lastType=%9 phase=%10")
                .arg(tool).arg(sent).arg(history->strokeActive()).arg(canvas->pointerArbiter().strokeActive())
                .arg(tiles.pixel(documentPoint) == before).arg(history->memoryBytes()).arg(bytes)
                .arg(events.join(u',' )).arg(int(telemetry.lastSample().pointerType)).arg(int(telemetry.lastSample().phase));
            break;
        }
    }
    if (error.isEmpty()) {
        const QPointF point = start + QPointF(65, 85);
        const QPointF where = canvas->mapToScene(point);
        const QPointF doc = canvas->viewportToDocument(point.x(), point.y());
        const TilePoint at{qint64(std::floor(doc.x())), qint64(std::floor(doc.y()))};
        auto& tiles=document->layers()->layerAt(0)->tiles();
        const auto before=tiles.pixel(at); const auto bytes=history->memoryBytes();
        const int rollbackCount=rollbacks, firstPen=capture.penFrames.size(), firstTouch=capture.frames.size();
        auto future=QNativeInterface::QAndroidApplication::runOnAndroidMainThread([=]() -> QVariant {
            return bool(QJniObject::callStaticMethod<jboolean>(
                "org/qtproject/qt/android/KomaAndroidMotionTest", "canceledPenWithFinger",
                "(Landroid/view/View;FFF)Z", target.object(), jfloat(where.x()*scale),
                jfloat(where.y()*scale), jfloat(scale)));
        });
        QFutureWatcher<QVariant> done; QEventLoop loop; QTimer limit; limit.setSingleShot(true);
        QObject::connect(&limit, &QTimer::timeout, &loop, &QEventLoop::quit);
        QObject::connect(&done, &QFutureWatcher<QVariant>::finished, &loop, &QEventLoop::quit);
        done.setFuture(future); limit.start(8000); loop.exec();
        QEventLoop flush; QTimer::singleShot(150, &flush, &QEventLoop::quit); flush.exec();
        if (!done.isFinished() || !done.result().toBool() || rollbacks!=rollbackCount+1 ||
            history->strokeActive() || canvas->pointerArbiter().strokeActive() ||
            history->memoryBytes()!=bytes || tiles.pixel(at)!=before ||
            capture.penFrames.size()-firstPen!=3 || capture.frames.size()-firstTouch<2)
            error=QStringLiteral("Canceled pen pointer-up with remaining finger failed: rollbacks=%1 pen=%2 touch=%3")
                .arg(rollbacks-rollbackCount).arg(capture.penFrames.size()-firstPen).arg(capture.frames.size()-firstTouch);
    }
    if (error.isEmpty()) {
        const int firstPen = capture.penFrames.size();
        const int firstTouch = capture.frames.size();
        const int firstAccepted = acceptedTabletTimes.size();
        const auto bytes = history->memoryBytes();
        const QPointF mixedPoint = start + QPointF(-75, -70);
        const QPointF where = canvas->mapToScene(mixedPoint);
        auto mixed = QNativeInterface::QAndroidApplication::runOnAndroidMainThread([=]() -> QVariant {
            return bool(QJniObject::callStaticMethod<jboolean>(
                "org/qtproject/qt/android/KomaAndroidMotionTest", "mixed",
                "(Landroid/view/View;FFF)Z", target.object(), jfloat(where.x() * scale),
                jfloat(where.y() * scale), jfloat(scale)));
        });
        QFutureWatcher<QVariant> done; QEventLoop loop; QTimer limit; limit.setSingleShot(true);
        QObject::connect(&limit, &QTimer::timeout, &loop, &QEventLoop::quit);
        QObject::connect(&done, &QFutureWatcher<QVariant>::finished, &loop, &QEventLoop::quit);
        done.setFuture(mixed); limit.start(8000); loop.exec();
        QEventLoop flush; QTimer::singleShot(150, &flush, &QEventLoop::quit); flush.exec();
        if (!done.isFinished() || !done.result().toBool() || capture.penFrames.size() - firstPen != 5 ||
            acceptedTabletTimes.size() - firstAccepted != 5 || capture.frames.size() - firstTouch < 2 ||
            history->strokeActive() || canvas->pointerArbiter().strokeActive() || history->memoryBytes() <= bytes) {
            error = QStringLiteral("Mixed pen/finger lifecycle failed: pen=%1 arbiter=%2 touch=%3 history=%4/%5")
                .arg(capture.penFrames.size()-firstPen).arg(acceptedTabletTimes.size()-firstAccepted)
                .arg(capture.frames.size()-firstTouch).arg(history->memoryBytes()).arg(bytes);
        } else {
            for (int i = 0; i < 5; ++i)
                if (tabletDecisions[firstAccepted+i] != int(input::ArbiterDecision::Accept) ||
                    acceptedTabletTimes[firstAccepted+i] != quint64(capture.penFrames[firstPen+i].timestamp) * 1000000ULL)
                    error = QStringLiteral("Mixed pen/finger sample %1 rejected or reordered").arg(i);
        }
    }
    if (error.isEmpty()) {
        const QPointF point = start + QPointF(-75, -120);
        const QPointF where = canvas->mapToScene(point);
        auto interrupt = [&](bool startGesture) {
            auto future = QNativeInterface::QAndroidApplication::runOnAndroidMainThread([=]() -> QVariant {
                return bool(QJniObject::callStaticMethod<jboolean>(
                    "org/qtproject/qt/android/KomaAndroidMotionTest", "interrupted",
                    "(Landroid/view/View;FFFZ)Z", target.object(), jfloat(where.x()*scale),
                    jfloat(where.y()*scale), jfloat(scale), jboolean(startGesture)));
            });
            QFutureWatcher<QVariant> done; QEventLoop loop; QTimer limit; limit.setSingleShot(true);
            QObject::connect(&limit, &QTimer::timeout, &loop, &QEventLoop::quit);
            QObject::connect(&done, &QFutureWatcher<QVariant>::finished, &loop, &QEventLoop::quit);
            done.setFuture(future); limit.start(8000); loop.exec();
            QEventLoop flush; QTimer::singleShot(150, &flush, &QEventLoop::quit); flush.exec();
            return done.isFinished() && done.result().toBool();
        };
        const auto bytes = history->memoryBytes();
        const int beforeRollback = rollbacks;
        if (!interrupt(true) || !history->strokeActive()) {
            error = QStringLiteral("Could not start pen stroke for window deactivation");
        } else {
            window->hide();
            QEventLoop hidden; QTimer::singleShot(250, &hidden, &QEventLoop::quit); hidden.exec();
            if (history->strokeActive() || canvas->pointerArbiter().strokeActive() ||
                history->memoryBytes() != bytes || rollbacks != beforeRollback + 1)
                error = QStringLiteral("Window deactivation did not cancel the active pen stroke");
            // Finish the platform lifecycle while hidden, then verify a new stroke.
            if (!interrupt(false) && error.isEmpty()) error = QStringLiteral("Could not release interrupted Android pen");
            window->show(); window->requestActivate();
            QEventLoop shown; QTimer::singleShot(250, &shown, &QEventLoop::quit); shown.exec();
            if (error.isEmpty() && (!sendGesture(point, 2, false) || history->strokeActive() || history->memoryBytes() <= bytes))
                error = QStringLiteral("Pen stroke after window deactivation failed");
        }
    }
    settings->setTouchMode(oldMode);
    settings->setPalmRejection(oldPalm);
    return error;
}
} // namespace komapaint
