#include "AndroidInputSmoke.h"
#include "app/CanvasViewport.h"
#include "canvas/CanvasDocument.h"
#include "input/TabletInputSettings.h"
#include "layers/Layer.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFutureWatcher>
#include <QJniObject>
#include <QPointingDevice>
#include <QQuickWindow>
#include <QTimer>
#include <QTabletEvent>
#include <QTouchEvent>
#include <QtCore/qcoreapplication_platform.h>
#include <cmath>

namespace komapaint {
namespace {
struct Frame { QEvent::Type type; QPointF pos; ulong timestamp; qreal pressure; };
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
            output.append({event->type(), tablet->position(), tablet->timestamp(), tablet->pressure()});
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

QString verifyAndroidMotionHistory(QQuickWindow* window, CanvasViewport* canvas)
{
    if (!window || !canvas || !canvas->document()) return QStringLiteral("Missing Android test canvas");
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
    return {};
}
} // namespace komapaint
