// The drop targets through the real MainWindow: a canvas drop imports into the
// active illustration, while a drop on the window background with no document
// opens a separate illustration. File > Import > Image is present and enabled.
#include <QtTest/QtTest>

#include <QCoreApplication>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QSGRendererInterface>
#include <QTemporaryDir>
#include <QUrl>

#include <algorithm>
#include <memory>

#include "app/CanvasViewport.h"
#include "app/DockModel.h"
#include "app/LevelsPreviewItem.h"
#include "app/MixerSurfaceItem.h"
#include "app/PanelManager.h"
#include "app/WorkspaceState.h"
#include "canvas/CanvasDocument.h"
#include "core/ApplicationConfig.h"
#include "core/NewProjectSettings.h"
#include "core/Settings.h"
#include "layers/Layer.h"
#include "layers/LayerModel.h"

using namespace komapaint;

class TestImageImportUi : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void canvasDropImportsIntoTheDocument();
    void windowDropWithoutDocumentOpensIllustration();
    void importMenuIsAvailableWithDocument();
};

namespace {

struct WindowHarness {
    WorkspaceState workspace;
    NewProjectSettings project;
    ApplicationConfig config;
    Settings settings{QStringLiteral("KomaPaintTests"), QStringLiteral("ImageImportUi")};
    PanelManager panels;
    QQmlEngine engine;
    std::unique_ptr<QObject> root;
    QQuickWindow* window = nullptr;

    WindowHarness()
    {
        settings.setWindowMaximized(false);
        settings.setWindowSize(QSize(1100, 760));
        engine.addImportPath(QStringLiteral("qrc:/"));
        engine.rootContext()->setContextProperty(QStringLiteral("Workspace"), &workspace);
        engine.rootContext()->setContextProperty(QStringLiteral("NewProject"), &project);
        engine.rootContext()->setContextProperty(QStringLiteral("Settings"), &settings);
        engine.rootContext()->setContextProperty(QStringLiteral("App"), &config);
        engine.rootContext()->setContextProperty(QStringLiteral("Panels"), &panels);
        engine.rootContext()->setContextProperty(QStringLiteral("Dock"), panels.dockModel());
    }

    bool load()
    {
        QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/workspaces/MainWindow.qml")));
        root.reset(component.create());
        if (!root) { qWarning() << component.errorString(); return false; }
        window = qobject_cast<QQuickWindow*>(root.get());
        if (!window) return false;
        window->show();
        return QTest::qWaitForWindowExposed(window);
    }
};

QString writePng(const QTemporaryDir& dir, const QString& name)
{
    QImage image(8, 6, QImage::Format_RGBA8888);
    image.fill(QColor(220, 40, 40, 255));
    const QString path = dir.filePath(name);
    return image.save(path, "PNG") ? path : QString();
}

bool sendDrop(QQuickWindow* window, const QPoint& pos, const QUrl& url)
{
    QMimeData mime;
    mime.setUrls({url});
    QDragEnterEvent enter(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &enter);
    QDragMoveEvent move(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &move);
    QDropEvent drop(QPointF(pos), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &drop);
    return enter.isAccepted() || drop.isAccepted();
}

}  // namespace

void TestImageImportUi::initTestCase()
{
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    qmlRegisterType<CanvasViewport>("KomaPaint", 1, 0, "CanvasViewport");
    qmlRegisterType<MixerSurfaceItem>("KomaPaint", 1, 0, "MixerSurfaceItem");
    qmlRegisterType<LevelsPreviewItem>("KomaPaint", 1, 0, "LevelsPreview");
}

void TestImageImportUi::canvasDropImportsIntoTheDocument()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = writePng(dir, QStringLiteral("dropped.png"));
    QVERIFY(!path.isEmpty());

    WindowHarness harness;
    QVERIFY(harness.workspace.newDocument(64, 48, true, Qt::white));
    QVERIFY(harness.load());
    auto* canvas = harness.root->findChild<QQuickItem*>(QStringLiteral("canvasViewport"));
    QVERIFY(canvas);
    QVERIFY(canvas->width() > 0 && canvas->height() > 0);
    const QPoint scenePos = canvas->mapToScene(QPointF(canvas->width() / 2, canvas->height() / 2)).toPoint();

    QSignalSpy finished(&harness.workspace, &WorkspaceState::imageImportFinished);
    QSignalSpy failures(&harness.workspace, &WorkspaceState::fileErrorOccurred);
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(path)});
    QDragEnterEvent enter(scenePos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(harness.window, &enter);
    auto* overlay = harness.root->findChild<QObject*>(QStringLiteral("canvasImageDropOverlay"));
    QVERIFY(overlay);
    QTRY_VERIFY_WITH_TIMEOUT(overlay->property("visible").toBool(), 2000);
    QDragMoveEvent move(scenePos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(harness.window, &move);
    QDropEvent drop(QPointF(scenePos), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(harness.window, &drop);
    QVERIFY(enter.isAccepted() || drop.isAccepted());
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1, 5000);
    QCOMPARE(failures.count(), 0);
    QCOMPARE(harness.workspace.layers()->rowCount(), 2);
    auto* imported = harness.workspace.layers()->layerAt(0);
    QVERIFY(imported);
    QCOMPARE(imported->name(), QStringLiteral("Imported dropped"));
    // Dropped at the canvas centre; the 8x6 image is centred there. The
    // event position is in scene coordinates, so allow the one-pixel rounding
    // involved in mapping back through the current zoom.
    int minX = 1000, minY = 1000, maxX = -1, maxY = -1;
    for (int y = 0; y < 48; ++y) {
        for (int x = 0; x < 64; ++x) {
            if (imported->tiles().pixel({x, y}).value() == 0xffdc2828U) {
                minX = std::min(minX, x);
                minY = std::min(minY, y);
                maxX = std::max(maxX, x);
                maxY = std::max(maxY, y);
            }
        }
    }
    const QString bounds = QStringLiteral("red bounds: %1,%2..%3,%4").arg(minX).arg(minY).arg(maxX).arg(maxY);
    QVERIFY2(qAbs(minX - 28) <= 2, qPrintable(bounds));
    QVERIFY2(qAbs(minY - 21) <= 2, qPrintable(bounds));
    QVERIFY2(qAbs(maxX - 35) <= 2, qPrintable(bounds));
    QVERIFY2(qAbs(maxY - 26) <= 2, qPrintable(bounds));
}

void TestImageImportUi::windowDropWithoutDocumentOpensIllustration()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = writePng(dir, QStringLiteral("background.png"));
    QVERIFY(!path.isEmpty());

    WindowHarness harness;
    QVERIFY(!harness.workspace.document());
    QVERIFY(harness.load());
    QSignalSpy finished(&harness.workspace, &WorkspaceState::imageImportFinished);
    // A point near the top-left of the window, away from the canvas item.
    QVERIFY(sendDrop(harness.window, QPoint(8, 8), QUrl::fromLocalFile(path)));
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1, 5000);
    QVERIFY(harness.workspace.document());
    QCOMPARE(harness.workspace.document()->width(), 8);
    QCOMPARE(harness.workspace.document()->height(), 6);
    QCOMPARE(harness.workspace.layers()->rowCount(), 1);
    QVERIFY(harness.workspace.currentFile().isEmpty());
}

void TestImageImportUi::importMenuIsAvailableWithDocument()
{
    WindowHarness harness;
    QVERIFY(harness.workspace.newDocument(32, 32, true, Qt::white));
    QVERIFY(harness.load());
    auto* menu = harness.root->findChild<QObject*>(QStringLiteral("importMenu"));
    auto* item = harness.root->findChild<QObject*>(QStringLiteral("importImageMenuItem"));
    QVERIFY(menu);
    QVERIFY(item);
    QVERIFY(menu->property("enabled").toBool());
    QVERIFY(item->property("enabled").toBool());
}

QTEST_MAIN(TestImageImportUi)
#include "TestImageImportUi.moc"
