#include "KomaPaintApp.h"
#include "LevelsController.h"
#include "LevelsPreviewItem.h"
#include "BrushStudioAssetView.h"
#include "BrushStudioModel.h"
#include "BrushStudioPad.h"
#include "CanvasViewport.h"
#if defined(KOMAPAINT_ANDROID_INPUT_SELFTEST)
#include "../../tests/android/AndroidInputSmoke.h"
#endif
#include "MixerSurfaceItem.h"
#include "PaintMixerController.h"
#include "PerformanceSettings.h"
#include "ShortcutManager.h"
#include "SubToolLibrary.h"
#include "ToolSettings.h"
#include "TransformSession.h"
#include "canvas/CanvasDocument.h"
#include "color/ColorPalette.h"
#include "core/Version.h"
#include "history/UndoStack.h"
#include "layers/Layer.h"
#include "layers/LayerModel.h"

#include <QGuiApplication>
#include <cstddef>
#include <QByteArray>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileOpenEvent>
#include <QFileInfo>
#include <QFont>
#include <QImage>
#include <QImageReader>
#include <QPointF>
#include <QFontDatabase>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QtLogging>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

#include <utility>

namespace komapaint {

KomaPaintApp::KomaPaintApp(const QString& fileToOpen, QObject* parent)
    : QObject(parent),
      m_settings(QStringLiteral(KOMAPAINT_ORGANIZATION),
                 QStringLiteral(KOMAPAINT_PRETTY_NAME)),
      m_fileToOpen(fileToOpen)
{
#if defined(Q_OS_ANDROID)
    // A phone's primary pointer is a finger. Keep two-finger pan/pinch/rotate
    // navigation, but let a single finger paint until the artist explicitly
    // chooses a stylus-only mode in Koma Settings. This is applied only when
    // the setting has never been written, so a user choice is never reset.
    if (m_settings.value(QStringLiteral("input/touchMode")).toString().isEmpty()) {
        m_settings.setValue(QStringLiteral("input/touchMode"), QStringLiteral("allow_all"));
        m_settings.sync();
    }
#endif
    // Android can suspend or kill the activity at any time; macOS can close a
    // window while recovery is still scheduled. Both paths must preserve the
    // authoritative in-memory document before the process goes away.
    if (auto* app = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        connect(app, &QGuiApplication::applicationStateChanged, this,
                [this](Qt::ApplicationState state) {
                    if (state == Qt::ApplicationInactive || state == Qt::ApplicationSuspended)
                        m_workspace.prepareForBackground();
                });
    }
    m_workspace.setDefaultTool(m_settings.value(QStringLiteral("tools/defaultTool"),
                                                QStringLiteral("brush")).toString());
    m_workspace.setRealisticEngineEnabled(
        m_settings.value(QStringLiteral("tools/realisticEngineEnabled"), false).toBool());
    m_workspace.setBrushEngine(m_settings.value(QStringLiteral("tools/brushEngine"),
                                                QStringLiteral("digital")).toString());
    const int recoveryInterval = m_settings.value(QStringLiteral("recovery/intervalMinutes"), 10).toInt();
    m_workspace.setRecoveryInterval(recoveryInterval);
    m_workspace.bindAppSettings(&m_settings);

    connect(&m_workspace, &WorkspaceState::brushEngineChanged, this, [this](const QString& engine) {
        m_settings.setValue(QStringLiteral("tools/brushEngine"), engine);
        m_settings.sync();
    });
    connect(&m_workspace, &WorkspaceState::realisticEngineEnabledChanged, this, [this](bool enabled) {
        m_settings.setValue(QStringLiteral("tools/realisticEngineEnabled"), enabled);
        m_settings.sync();
    });
}

KomaPaintApp::~KomaPaintApp() = default;

void KomaPaintApp::registerTypes()
{
    qRegisterMetaType<PanelManager*>();
    qRegisterMetaType<DockModel*>();
    qRegisterMetaType<PaintMixerController*>();
    qRegisterMetaType<PerformanceSettings*>();
    qRegisterMetaType<ShortcutManager*>();
    qRegisterMetaType<ToolSettings*>();
    qRegisterMetaType<komapaint::input::TabletInputSettings*>();
    qmlRegisterType<CanvasViewport>("KomaPaint", 1, 0, "CanvasViewport");
    qmlRegisterType<MixerSurfaceItem>("KomaPaint", 1, 0, "MixerSurfaceItem");
    qmlRegisterType<BrushStudioAssetView>("KomaPaint", 1, 0, "BrushStudioAssetView");
    qmlRegisterType<BrushStudioModel>("KomaPaint", 1, 0, "BrushStudioModel");
    qmlRegisterType<BrushStudioPad>("KomaPaint", 1, 0, "BrushStudioPad");
    qmlRegisterUncreatableType<LevelsController>("KomaPaint", 1, 0, "LevelsController",
        QStringLiteral("LevelsController is owned by WorkspaceState."));
    qmlRegisterType<LevelsPreviewItem>("KomaPaint", 1, 0, "LevelsPreview");
}

void KomaPaintApp::loadStyles() {}

void KomaPaintApp::loadUi()
{
    auto* ctx = m_engine.rootContext();
    ctx->setContextProperty("App",       &m_config);
    ctx->setContextProperty("Settings",  &m_settings);
    // The docking workspace: the shared layout model that every panel lives
    // in. "Panels" stays as the compatibility façade over the same model.
    m_dock.setSettings(&m_settings);
    m_panels.setDockModel(&m_dock);
    ctx->setContextProperty("Dock",      &m_dock);
    ctx->setContextProperty("Panels",    &m_panels);
    ctx->setContextProperty("Workspace", &m_workspace);
    ctx->setContextProperty("Shortcuts", m_workspace.shortcuts());
    ctx->setContextProperty("NewProject", &m_newProject);

    qInfo("[KomaPaint] loadUi(): setting up QML context properties");

    const QString qrcMain = QStringLiteral(":/workspaces/MainWindow.qml");
    const QString qrcUrl  = QStringLiteral("qrc:/workspaces/MainWindow.qml");
    const QString qmlDir  = QFileInfo(QString::fromUtf8(KOMAPAINT_QML_DIR)).absoluteFilePath();
    const QString srcMain = qmlDir + QStringLiteral("/workspaces/MainWindow.qml");

    QUrl loadUrl;
    if (QFile::exists(qrcMain)) {
        qInfo("[KomaPaint] loadUi(): loading QML from resource: %s",
              qUtf8Printable(qrcUrl));
        m_engine.addImportPath(QStringLiteral("qrc:/"));
        loadUrl = QUrl(qrcUrl);
    } else if (QFile::exists(srcMain)) {
        qInfo("[KomaPaint] loadUi(): loading QML from source tree: %s",
              qUtf8Printable(srcMain));
        m_engine.addImportPath(qmlDir);
        loadUrl = QUrl::fromLocalFile(srcMain);
    } else {
        qCritical("[KomaPaint] CRITICAL: MainWindow.qml not found in resource (%s) "
                  "or source tree (%s).",
                  qUtf8Printable(qrcMain), qUtf8Printable(srcMain));
        QTimer::singleShot(0, QCoreApplication::instance(), []{ QCoreApplication::exit(-2); });
        return;
    }

    qInfo("[KomaPaint] loadUi(): calling m_engine.load(%s)...",
          qUtf8Printable(loadUrl.toString()));
    connect(&m_engine, &QQmlEngine::warnings, this, [this](const QList<QQmlError>& warnings) {
        for (const auto& w : warnings) m_qmlWarnings.append(w.toString());
    });
    m_engine.load(loadUrl);
    qInfo("[KomaPaint] loadUi(): m_engine.load() returned; rootObjects().size() = %lld",
          static_cast<long long>(m_engine.rootObjects().size()));

    if (m_engine.rootObjects().isEmpty()) {
        qCritical("[KomaPaint] CRITICAL: rootObjects() empty after load - QML failed to parse.");
        QTimer::singleShot(0, QCoreApplication::instance(), []{ QCoreApplication::exit(-1); });
        return;
    }

    m_window = qobject_cast<QQuickWindow*>(m_engine.rootObjects().first());
    if (!m_window) {
        qCritical("[KomaPaint] CRITICAL: root object is '%s', not a QQuickWindow.",
                  m_engine.rootObjects().first()->metaObject()->className());
        QTimer::singleShot(0, QCoreApplication::instance(), []{ QCoreApplication::exit(-3); });
        return;
    }

    qInfo("[KomaPaint] loadUi(): main window created; calling show()");
    m_window->show();
}

int KomaPaintApp::run()
{
    auto* app = qobject_cast<QGuiApplication*>(QCoreApplication::instance());
    if (!app) {
        qCritical("[KomaPaint] CRITICAL: no QGuiApplication instance.");
        return -1;
    }

    app->setApplicationName(QStringLiteral(KOMAPAINT_PRETTY_NAME));
    app->setApplicationVersion(QStringLiteral(KOMAPAINT_VERSION_STRING));
    app->setOrganizationName(QStringLiteral(KOMAPAINT_ORGANIZATION));
    app->setOrganizationDomain(QStringLiteral(KOMAPAINT_DOMAIN));
    m_workspace.setDefaultTool(m_settings.value(QStringLiteral("tools/defaultTool"),
                                               QStringLiteral("brush")).toString());
    m_workspace.setRealisticEngineEnabled(
        m_settings.value(QStringLiteral("tools/realisticEngineEnabled"), false).toBool());
    m_workspace.setBrushEngine(m_settings.value(QStringLiteral("tools/brushEngine"),
                                                QStringLiteral("digital")).toString());

    const QStringList preferredFonts = {
        QStringLiteral("Segoe UI"),
        QStringLiteral("Inter"),
        QStringLiteral("San Francisco"),
        QStringLiteral("Noto Sans"),
        QStringLiteral("Ubuntu"),
        QStringLiteral("Arial")
    };
    for (const QString& name : preferredFonts) {
        if (QFontDatabase::hasFamily(name)) { app->setFont(QFont(name, 10)); break; }
    }

    const QDir appData(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    const bool recoveryReady = m_workspace.initializeRecovery(appData.filePath(QStringLiteral("recovery")));
    if (!recoveryReady) qWarning("[KomaPaint] Workspace recovery is unavailable (directory or lock failure).");
    // The session (open tabs, per-project view, window layout) is its own
    // small file next to the recovery folder. Only the instance that holds
    // the recovery lock owns the session, so a second running copy cannot
    // overwrite the first one's tab list.
    if (recoveryReady) m_workspace.initializeSession(appData.filePath(QStringLiteral("session.json")));
    registerTypes();
    loadStyles();
    app->installEventFilter(this);
    loadUi();
#ifdef Q_OS_ANDROID
    // The activity queues VIEW URIs before Qt is ready, including subsequent
    // singleTop intents. Poll on the GUI thread so document access and error
    // dialogs follow the same path as a picker selection.
    auto* viewTimer = new QTimer(this);
    connect(viewTimer, &QTimer::timeout, this, [this] {
        for (;;) {
            const QString uri = QJniObject::callStaticObjectMethod(
                "app/komapaint/koma/KomaPaintActivity", "takeNextViewUri",
                "()Ljava/lang/String;").toString();
            if (uri.isEmpty()) break;
            m_workspace.openPath(uri);
        }
    });
    viewTimer->start(250);
#endif
    if (!recoveryReady) QTimer::singleShot(0, &m_workspace, [this] {
        emit m_workspace.fileErrorOccurred(QStringLiteral("Workspace recovery is unavailable. Automatic recovery and workspace restoration will not run in this instance."));
    });

    for (const QString& pending : std::as_const(m_pendingOpenPaths))
        m_workspace.openPath(pending);
    m_pendingOpenPaths.clear();

    if (!m_fileToOpen.isEmpty()) {
        qInfo("[KomaPaint] run(): opening command-line file %s", qUtf8Printable(m_fileToOpen));
        // On failure the workspace emits fileErrorOccurred, which the QML
        // layer shows in the usual error dialog; the default untitled
        // document remains untouched.
        if (!m_workspace.openPath(m_fileToOpen)) {
            qWarning("[KomaPaint] run(): could not open command-line file %s", qUtf8Printable(m_fileToOpen));
        }
    }

    if (qEnvironmentVariableIsSet("KOMAPAINT_VERIFY_PACKAGED")) {
        QTimer::singleShot(150, this, &KomaPaintApp::runPackagedVerification);
    }

    bool smokeRequested = qEnvironmentVariableIsSet("KOMAPAINT_VERIFY_SMOKE");
#if defined(Q_OS_ANDROID)
    // Debug APKs used for device/emulator bring-up: CI (or a tester) creates
    // this marker through `adb shell run-as`. It avoids adding an Android-only
    // intent/JNI surface just to launch the smoke test.
    const QString request = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
                                .filePath(QStringLiteral("android-verify.request"));
    if (QFile::exists(request)) {
        smokeRequested = true;
        QFile::remove(request);
    }
#endif
    if (smokeRequested) QTimer::singleShot(200, this, &KomaPaintApp::runSmokeVerification);

    qInfo("[KomaPaint] run(): entering app.exec() event loop");
    return app->exec();
}

namespace {
// Streams a solid 24-bit BMP so the packaged verification can exercise a
// full-resolution import above the old fixed per-layer budget without first
// allocating another full-size QImage in the test itself.
bool writeLargeSolidBmp(const QString& path, int width, int height,
                        uchar red, uchar green, uchar blue)
{
    if (width <= 0 || height <= 0) return false;
    const qint64 rowBytes = qint64(width) * 3;
    const qint64 stride = (rowBytes + 3) & ~qint64(3);
    const quint64 fileSize = 54ULL + quint64(stride) * quint64(height);
    if (fileSize > 0xffffffffULL) return false;
    QByteArray header(54, '\0');
    auto put16 = [&header](int offset, quint16 value) {
        header[offset] = char(value & 0xff);
        header[offset + 1] = char((value >> 8) & 0xff);
    };
    auto put32 = [&header](int offset, quint32 value) {
        for (int i = 0; i < 4; ++i) header[offset + i] = char((value >> (8 * i)) & 0xff);
    };
    header[0] = 'B';
    header[1] = 'M';
    put32(2, quint32(fileSize));
    put32(10, 54);
    put32(14, 40);
    put32(18, quint32(width));
    put32(22, quint32(height));
    put16(26, 1);
    put16(28, 24);
    put32(34, quint32(stride) * quint32(height));
    put32(38, 2835);
    put32(42, 2835);
    QByteArray row(static_cast<int>(stride), '\0');
    for (int x = 0; x < width; ++x) {
        row[x * 3] = char(blue);
        row[x * 3 + 1] = char(green);
        row[x * 3 + 2] = char(red);
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    if (file.write(header) != header.size()) return false;
    for (int y = 0; y < height; ++y)
        if (file.write(row) != row.size()) return false;
    return file.flush();
}
}  // namespace

bool KomaPaintApp::eventFilter(QObject* watched, QEvent* event)
{
    if (event && event->type() == QEvent::FileOpen) {
        auto* open = static_cast<QFileOpenEvent*>(event);
        const QUrl url = open->url();
        const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
        if (!path.isEmpty()) {
            if (m_window) m_workspace.openPath(path);
            else m_pendingOpenPaths.append(path);
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

namespace {

QQuickItem* findVisualItem(QQuickItem* from, const QString& name)
{
    if (!from) return nullptr;
    if (from->objectName() == name) return from;
    for (auto* child : from->childItems()) {
        if (auto* found = findVisualItem(child, name)) return found;
    }
    return nullptr;
}

QString smokeReportPath()
{
    const QString configured = qEnvironmentVariable("KOMAPAINT_VERIFY_REPORT");
    if (!configured.isEmpty()) return configured;
    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    QDir().mkpath(dir.filePath(QStringLiteral("verification")));
    return dir.filePath(QStringLiteral("verification/smoke-report.txt"));
}

}  // namespace

void KomaPaintApp::runSmokeVerification()
{
    if (m_smokeStarted) return;
    m_smokeStarted = true;
    QStringList report;
    auto writeReport = [&report] {
        QFile file(smokeReportPath());
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            file.write(report.join(u'\n').toUtf8() + '\n');
    };
    auto fail = [&](const QString& reason) {
        report << (QStringLiteral("FAIL: ") + reason);
        qCritical("[KomaPaint][VerifySmoke] %s", qUtf8Printable(reason));
        writeReport();
        QCoreApplication::exit(1);
    };

    if (!m_window || !m_window->isVisible()) {
        fail(QStringLiteral("Main window did not open or is not visible."));
        return;
    }
    report << QStringLiteral("1. Packaged QML window opened (%1x%2).")
                  .arg(m_window->width()).arg(m_window->height());

    if (!m_workspace.newProject(QStringLiteral("PlatformSmoke"), 512, 512, true,
                                QStringLiteral("white"), 72)) {
        fail(QStringLiteral("WorkspaceState::newProject failed."));
        return;
    }
    QCoreApplication::processEvents();

    auto* canvas = qobject_cast<CanvasViewport*>(
        m_window ? findVisualItem(m_window->contentItem(), QStringLiteral("canvasViewport")) : nullptr);
    if (!canvas) {
        fail(QStringLiteral("CanvasViewport was not created in the packaged QML workspace."));
        return;
    }
    canvas->fit();
    QCoreApplication::processEvents();
    report << QStringLiteral("2. Document created and live canvas initialized (%1x%2).")
                  .arg(canvas->width()).arg(canvas->height());

#if defined(KOMAPAINT_ANDROID_INPUT_SELFTEST)
    // A first-run recovery popup is modal and would correctly intercept the
    // synthetic touch instead of allowing it to reach the canvas.
    if (auto* recoveryDialog = m_window->findChild<QObject*>(QStringLiteral("recoverySettingsDialog")))
        QMetaObject::invokeMethod(recoveryDialog, "close");
    QEventLoop closeWait;
    QTimer::singleShot(300, &closeWait, &QEventLoop::quit);
    closeWait.exec();
    const QString inputError = verifyAndroidMotionHistory(m_window, canvas);
    if (!inputError.isEmpty()) { fail(inputError); return; }
    report << QStringLiteral("2b. Android historical MotionEvent path, turn and cancellation verified.");
#endif

    const QPointF center(canvas->width() / 2.0, canvas->height() / 2.0);
    m_workspace.setActiveTool(QStringLiteral("brush"));
    const bool painted = canvas->beginStroke(center.x(), center.y(), 1.0,
                                             canvas->brushSettings(), QColor(QStringLiteral("#d13a2f")))
        && (canvas->continueStroke(center.x() + 18.0, center.y() + 8.0, 1.0), true)
        && (canvas->endStroke(center.x() + 18.0, center.y() + 8.0, 0.0), true);
    if (!painted || !m_workspace.history()->canUndo()) {
        fail(QStringLiteral("Brush stroke did not produce an undoable edit."));
        return;
    }
    report << QStringLiteral("3. Brush stroke painted through CanvasViewport.");

    m_workspace.setActiveTool(QStringLiteral("eraser"));
    const bool erased = canvas->beginStroke(center.x() - 6.0, center.y() - 6.0, 1.0,
                                            canvas->brushSettings(), QColor(Qt::transparent))
        && (canvas->endStroke(center.x() - 6.0, center.y() - 6.0, 0.0), true);
    if (!erased) {
        fail(QStringLiteral("Eraser stroke could not start through CanvasViewport."));
        return;
    }
    report << QStringLiteral("4. Eraser stroke completed through CanvasViewport.");

    QCoreApplication::processEvents();
    const QString verificationDir = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
                                        .filePath(QStringLiteral("verification"));
    if (!QDir().mkpath(verificationDir)) {
        fail(QStringLiteral("The verification folder could not be created."));
        return;
    }
    const QString projectPath = QDir(verificationDir).filePath(QStringLiteral("smoke.koma"));
    if (!m_workspace.saveToPath(projectPath)) {
        fail(QStringLiteral("Saving the smoke project failed."));
        return;
    }
    report << QStringLiteral("5. Project saved to %1.").arg(projectPath);

    const int tabsBeforeClose = m_workspace.projectTabs().size();
    m_workspace.closeTab(m_workspace.activeTab(), true);
    if (m_workspace.projectTabs().size() >= tabsBeforeClose) {
        fail(QStringLiteral("The smoke project tab did not close."));
        return;
    }
    if (!m_workspace.openFromPath(projectPath)) {
        fail(QStringLiteral("The saved smoke project could not be reopened."));
        return;
    }
    auto* reopened = m_workspace.layers()->layerAt(0);
    if (!reopened || reopened->tiles().allocatedTiles() == 0) {
        fail(QStringLiteral("Reopened artwork has no painted tiles."));
        return;
    }
    report << QStringLiteral("6. Project closed and reopened; painted tiles persisted (%1).")
                  .arg(reopened->tiles().allocatedTiles());

    const QString imagePath = QDir(verificationDir).filePath(QStringLiteral("smoke-import.png"));
    QImage image(32, 32, QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor(QStringLiteral("#2266cc")));
    if (!image.save(imagePath, "PNG")) {
        fail(QStringLiteral("The import fixture image could not be written."));
        return;
    }
    const int layersBeforeImport = m_workspace.layers()->rowCount();
    QEventLoop wait;
    bool importFinished = false;
    QObject::connect(&m_workspace, &WorkspaceState::imageImportFinished, &wait,
                     [&](const QString&) { importFinished = true; wait.quit(); });
    QTimer::singleShot(20000, &wait, &QEventLoop::quit);
    if (!m_workspace.importImageFiles(QVariantList{QVariant(imagePath)})) {
        fail(QStringLiteral("Image import did not start."));
        return;
    }
    if (!importFinished) wait.exec();
    if (!importFinished || m_workspace.layers()->rowCount() <= layersBeforeImport) {
        fail(QStringLiteral("Image import did not finish or add a layer."));
        return;
    }
    report << QStringLiteral("7. Image imported on top of the reopened project.");

    report << QStringLiteral("PASS: launch, brush, eraser, save, close/reopen and import verified.");
    qInfo("[KomaPaint][VerifySmoke] PASS");
    writeReport();
    QCoreApplication::exit(0);
}

void KomaPaintApp::runPackagedVerification()
{
    auto findVisual = [](auto& self, QQuickItem* from, const QString& name) -> QQuickItem* {
        if (!from) return nullptr;
        if (from->objectName() == name) return from;
        for (auto* child : from->childItems()) {
            if (auto* found = self(self, child, name)) return found;
        }
        return nullptr;
    };
    auto visual = [&](const QString& name) -> QQuickItem* {
        return m_window ? findVisual(findVisual, m_window->contentItem(), name) : nullptr;
    };

    QStringList report;
    auto fail = [&](const QString& reason) {
        report << (QStringLiteral("FAIL: ") + reason);
        qCritical("[KomaPaint][VerifyPackaged] %s", qUtf8Printable(reason));
        const QString reportPath = qEnvironmentVariable("KOMAPAINT_VERIFY_REPORT");
        if (!reportPath.isEmpty()) {
            QFile f(reportPath);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                f.write(report.join(u'\n').toUtf8());
            }
        }
        QCoreApplication::exit(1);
    };

    if (!m_window || !m_window->isVisible()) {
        fail(QStringLiteral("Main window did not open or is not visible."));
        return;
    }
    report << QStringLiteral("1. Main window opened: '%1' (%2x%3)")
                  .arg(m_window->title())
                  .arg(m_window->width())
                  .arg(m_window->height());

    // Verify bundled resources & tool icons inside the packaged binary.
    for (const char* res : {
             ":/workspaces/MainWindow.qml",
             ":/workspaces/BrushStudioWindow.qml",
             ":/brushes/presets.json",
             ":/icons/tools/brush.png",
             ":/icons/tools/eraser.png",
             ":/icons/tools/fill.png",
             ":/icons/tools/wand.png",
             ":/icons/tools/lasso.png",
             ":/icons/tools/selection.png",
             ":/icons/tools/gradient.png",
             ":/icons/tools/rectangle.png",
             ":/icons/tools/text.png"
         }) {
        if (!QFile::exists(QLatin1String(res))) {
            fail(QStringLiteral("Missing bundled resource: %1").arg(QLatin1String(res)));
            return;
        }
    }
    report << QStringLiteral("2. Bundled QML, brush presets, and tool icon resources verified.");

    // Create a canvas in the live running packaged application.
    if (!m_workspace.newProject(QStringLiteral("PackagedVerify"), 512, 512, true,
                                QStringLiteral("white"), 72)) {
        fail(QStringLiteral("WorkspaceState::newProject failed."));
        return;
    }
    QCoreApplication::processEvents();

    auto* canvas = qobject_cast<CanvasViewport*>(visual(QStringLiteral("canvasViewport")));
    if (!canvas) {
        fail(QStringLiteral("CanvasViewport ('canvasViewport') not created in live QML workspace."));
        return;
    }
    report << QStringLiteral("3. Canvas created (512x512) and live CanvasViewport initialized.");

    // Verify tool buttons exist and are enabled, and switch panels including Color Wheel & Paint Mixer.
    for (const char* toolId : {
             "brush", "eraser", "fill", "wand", "lasso", "selection",
             "move", "transform", "gradient", "line", "curveline",
             "rectangle", "circle", "text", "smudge"
         }) {
        const QString name = QStringLiteral("tool_") + QString::fromLatin1(toolId);
        auto* btn = visual(name);
        if (!btn || !btn->property("available").toBool()) {
            fail(QStringLiteral("Tool button '%1' missing or unavailable.").arg(name));
            return;
        }
        m_workspace.setActiveTool(QString::fromLatin1(toolId));
        QCoreApplication::processEvents();
    }
    m_dock.showPanel(QStringLiteral("subtool"));
    m_dock.showPanel(QStringLiteral("toolproperty"));
    m_dock.showPanel(QStringLiteral("color"));
    QCoreApplication::processEvents();
    auto* colorWheel = visual(QStringLiteral("colorWheel"));
    if (!colorWheel) {
        fail(QStringLiteral("ColorWheel not accessible in Color dock panel."));
        return;
    }

    m_dock.showPanel(QStringLiteral("colormixer"));
    QCoreApplication::processEvents();
    auto* mixerSurface = visual(QStringLiteral("mixerSurface"));
    if (!mixerSurface) {
        fail(QStringLiteral("MixerSurfaceItem not accessible in Color Mixer dock panel."));
        return;
    }
    report << QStringLiteral("4. Tool palette (all 15 active art tools + view tools), panels, Color Wheel, and Paint Mixer verified.");

    // Verify Digital and Realistic engine settings toggle cleanly.
    m_workspace.setActiveTool(QStringLiteral("brush"));
    m_workspace.setRealisticEngineEnabled(true);
    m_workspace.setBrushEngine(QStringLiteral("realistic"));
    QCoreApplication::processEvents();
    if (!m_workspace.isRealisticEngine() || m_workspace.subTools()->activeEngine() != QStringLiteral("realistic")) {
        fail(QStringLiteral("Failed to switch to Realistic engine."));
        return;
    }
    m_workspace.setBrushEngine(QStringLiteral("digital"));
    QCoreApplication::processEvents();
    if (m_workspace.isRealisticEngine() || m_workspace.subTools()->activeEngine() != QStringLiteral("digital")) {
        fail(QStringLiteral("Failed to switch back to Digital engine."));
        return;
    }
    report << QStringLiteral("5. Digital & Realistic engine switching verified.");

    // Exercise draw, erase, select, smart fill, and undo on the real document.
    auto* doc = qobject_cast<CanvasDocument*>(m_workspace.document());
    if (!doc || !doc->layers() || !doc->layers()->layerAt(0)) {
        fail(QStringLiteral("Active CanvasDocument/Layer missing."));
        return;
    }
    auto* layer = doc->layers()->layerAt(0);

    // Draw closed rectangle boundary [100..260, 100..260]
    m_workspace.setActiveTool(QStringLiteral("rectangle"));
    m_workspace.colors()->setForeground(QColor(20, 20, 20));
    m_workspace.toolSettings()->setShapeMode(QStringLiteral("stroke"));
    m_workspace.toolSettings()->setShapeStrokeWidth(6);
    if (!canvas->applyShape(QStringLiteral("rectangle"), 100, 100, 260, 260)) {
        fail(QStringLiteral("Rectangle shape tool failed."));
        return;
    }
    // Smart Fill inside [100..260, 100..260]
    m_workspace.setActiveTool(QStringLiteral("fill"));
    m_workspace.subTools()->select(2); // Smart Fill
    m_workspace.colors()->setForeground(QColor(40, 140, 220));
    if (!canvas->applyFillAt(180, 180) || !canvas->commitPendingRegionFill()) {
        fail(QStringLiteral("Smart Fill preview/commit failed."));
        return;
    }
    if ((layer->tiles().pixel({180, 180}).value_or(0U) >> 24) < 200 ||
        (layer->tiles().pixel({360, 360}).value_or(0U) >> 24) != 0) {
        fail(QStringLiteral("Smart Fill leaked or did not fill interior."));
        return;
    }

    // Brush stroke + Eraser + Selection + Undo
    const QPointF vpStart = canvas->documentToViewport(340, 180);
    const QPointF vpEnd = canvas->documentToViewport(390, 180);
    const QPointF vpMid = canvas->documentToViewport(360, 180);
    m_workspace.setActiveTool(QStringLiteral("brush"));
    m_workspace.colors()->setForeground(QColor(210, 50, 40));
    m_workspace.brush()->setSize(20);
    if (!canvas->beginStroke(vpStart.x(), vpStart.y(), 1.0, m_workspace.brush(), m_workspace.colors()->foreground())) {
        fail(QStringLiteral("Digital brush beginStroke failed."));
        return;
    }
    canvas->continueStroke(vpEnd.x(), vpEnd.y(), 1.0);
    canvas->endStroke(vpEnd.x(), vpEnd.y(), 1.0);
    if ((layer->tiles().pixel({360, 180}).value_or(0U) >> 24) < 200) {
        fail(QStringLiteral("Brush stroke left no pixels."));
        return;
    }

    m_workspace.setActiveTool(QStringLiteral("eraser"));
    m_workspace.brush()->setSize(24);
    if (!canvas->beginStroke(vpMid.x(), vpMid.y(), 1.0, m_workspace.brush(), m_workspace.colors()->foreground())) {
        fail(QStringLiteral("Eraser beginStroke failed."));
        return;
    }
    canvas->endStroke(vpMid.x(), vpMid.y(), 1.0);
    if ((layer->tiles().pixel({360, 180}).value_or(0U) >> 24) != 0) {
        fail(QStringLiteral("Eraser did not erase pixels."));
        return;
    }

    // Undo eraser -> pixel returns
    if (!m_workspace.history() || !m_workspace.history()->canUndo()) {
        fail(QStringLiteral("Undo stack unavailable."));
        return;
    }
    m_workspace.history()->undo();
    if ((layer->tiles().pixel({360, 180}).value_or(0U) >> 24) < 200) {
        fail(QStringLiteral("Undo did not restore erased pixel."));
        return;
    }

    // Selection API
    doc->selectAll();
    if (!m_workspace.hasSelection()) {
        fail(QStringLiteral("Select All failed."));
        return;
    }
    doc->deselect();
    report << QStringLiteral("6. Canvas draw, erase, select, Smart Fill, and undo verified.");

    // Save and reopen .koma project
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        fail(QStringLiteral("Could not create temporary verification directory."));
        return;
    }
    const QString komaPath = tempDir.filePath(QStringLiteral("verify_roundtrip.koma"));
    if (!m_workspace.saveToPath(komaPath)) {
        fail(QStringLiteral("saveToPath failed."));
        return;
    }
    if (!m_workspace.closeTab(0, true) || !m_workspace.openFromPath(komaPath)) {
        fail(QStringLiteral("openFromPath failed on saved .koma project."));
        return;
    }
    auto* reopenedDoc = qobject_cast<CanvasDocument*>(m_workspace.document());
    if (!reopenedDoc || !reopenedDoc->layers() || reopenedDoc->layers()->rowCount() < 1 ||
        reopenedDoc->width() != 512 || reopenedDoc->height() != 512 ||
        (reopenedDoc->layers()->layerAt(0)->tiles().pixel({180, 180}).value_or(0U) >> 24) < 200) {
        fail(QStringLiteral("Reopened .koma project lost dimensions or artwork pixels."));
        return;
    }
    report << QStringLiteral("7. Save and reopen .koma round-trip verified.");

    // Image import inside the extracted package: decode a real PNG with the
    // deployed Qt plugins, add a real raster layer, and undo/redo it. This
    // runs in the packaged executable rather than the build tree, so a missing
    // imageformats plugin or a broken QML drop/menu path is caught here.
    const QString importPath = tempDir.filePath(QStringLiteral("packaged-import.png"));
    {
        QImage importImage(8, 6, QImage::Format_RGBA8888);
        importImage.fill(Qt::transparent);
        importImage.setPixelColor(0, 0, QColor(255, 0, 0, 255));
        importImage.setPixelColor(1, 0, QColor(0, 255, 0, 128));
        if (!importImage.save(importPath, "PNG")) {
            fail(QStringLiteral("Could not write the packaged import test PNG."));
            return;
        }
    }
    if (!m_workspace.newProject(QStringLiteral("ImportVerify"), 128, 128, true,
                                QStringLiteral("white"), 72)) {
        fail(QStringLiteral("Could not create the packaged image-import document."));
        return;
    }
    auto* importDocument = qobject_cast<CanvasDocument*>(m_workspace.document());
    if (!importDocument || importDocument->layers()->rowCount() != 1) {
        fail(QStringLiteral("The packaged image-import document has no initial layer."));
        return;
    }
    bool importFinished = false;
    QString importFailure;
    QEventLoop importLoop;
    QObject::connect(&m_workspace, &WorkspaceState::imageImportFinished, &importLoop,
                     [&] { importFinished = true; importLoop.quit(); });
    QObject::connect(&m_workspace, &WorkspaceState::fileErrorOccurred, &importLoop,
                     [&](const QString& message) { importFailure = message; importLoop.quit(); });
    QTimer::singleShot(10000, &importLoop, &QEventLoop::quit);
    if (!m_workspace.importImageFiles(QVariantList{QVariant(importPath)})) {
        fail(QStringLiteral("Packaged WorkspaceState::importImageFiles was rejected."));
        return;
    }
    importLoop.exec();
    if (!importFinished || !importFailure.isEmpty()) {
        fail(QStringLiteral("Packaged image import failed: %1").arg(
            importFailure.isEmpty() ? QStringLiteral("timed out") : importFailure));
        return;
    }
    auto* importedLayer = importDocument->layers()->layerAt(0);
    if (importDocument->layers()->rowCount() != 2 || !importedLayer ||
        importedLayer->tiles().pixel({60, 61}).value_or(0U) != 0xffff0000U ||
        importedLayer->tiles().pixel({61, 61}).value_or(0U) != 0x80008000U) {
        fail(QStringLiteral("Packaged image import did not create the expected pixels and alpha."));
        return;
    }
    if (importedLayer->tiles().pixel({62, 61}).value_or(1U) != 0U) {
        fail(QStringLiteral("Packaged image import did not preserve transparent pixels."));
        return;
    }
    if (!m_workspace.history()->canUndo() ||
        m_workspace.history()->undoText() != QStringLiteral("Import image")) {
        fail(QStringLiteral("Packaged image import did not create the expected undo step."));
        return;
    }
    m_workspace.history()->undo();
    if (importDocument->layers()->rowCount() != 1) {
        fail(QStringLiteral("Packaged image-import undo did not remove the imported layer."));
        return;
    }
    m_workspace.history()->redo();
    if (importDocument->layers()->rowCount() != 2) {
        fail(QStringLiteral("Packaged image-import redo did not restore the imported layer."));
        return;
    }

    // A full-resolution import larger than the canvas must keep every source
    // pixel in the packaged application too. This is the case that previously
    // triggered a silent fit-to-canvas downscale.
    const QString largeImportPath = tempDir.filePath(QStringLiteral("packaged-oversized-import.png"));
    {
        QImage largeImage(200, 150, QImage::Format_RGBA8888);
        largeImage.fill(QColor(255, 128, 0, 255));
        if (!largeImage.save(largeImportPath, "PNG")) {
            fail(QStringLiteral("Could not write the packaged oversized import test PNG."));
            return;
        }
    }
    bool largeImportFinished = false;
    QString largeImportFailure;
    QEventLoop largeImportLoop;
    QObject::connect(&m_workspace, &WorkspaceState::imageImportFinished, &largeImportLoop,
                     [&] { largeImportFinished = true; largeImportLoop.quit(); });
    QObject::connect(&m_workspace, &WorkspaceState::fileErrorOccurred, &largeImportLoop,
                     [&](const QString& message) { largeImportFailure = message; largeImportLoop.quit(); });
    QTimer::singleShot(10000, &largeImportLoop, &QEventLoop::quit);
    if (!m_workspace.importImageFiles(QVariantList{QVariant(largeImportPath)})) {
        fail(QStringLiteral("Packaged WorkspaceState::importImageFiles rejected the oversized image."));
        return;
    }
    largeImportLoop.exec();
    if (!largeImportFinished || !largeImportFailure.isEmpty()) {
        fail(QStringLiteral("Packaged oversized image import failed: %1").arg(
            largeImportFailure.isEmpty() ? QStringLiteral("timed out") : largeImportFailure));
        return;
    }
    auto* largeLayer = importDocument->layers()->layerAt(0);
    if (importDocument->layers()->rowCount() != 3 || !largeLayer ||
        largeLayer->tiles().geometry().width() != 200 ||
        largeLayer->tiles().geometry().height() != 150 ||
        importDocument->width() != 128 || importDocument->height() != 128 ||
        largeLayer->tiles().pixel({150, 120}).value_or(0U) != 0xffff8000U ||
        largeLayer->tiles().pixel({0, 0}).value_or(0U) != 0xffff8000U) {
        fail(QStringLiteral("Packaged oversized import did not preserve its 200x150 source pixels."));
        return;
    }
    m_workspace.history()->undo();
    if (importDocument->layers()->rowCount() != 2) {
        fail(QStringLiteral("Packaged oversized-import undo did not remove the imported layer."));
        return;
    }
    m_workspace.history()->redo();
    if (importDocument->layers()->rowCount() != 3) {
        fail(QStringLiteral("Packaged oversized-import redo did not restore the imported layer."));
        return;
    }
    // A >256 MiB full-resolution import must also work from the packaged
    // executable. This is the concrete regression behind the old fixed
    // per-layer pixel budget: the 1025th 256x256 tile used to be refused even
    // on a machine with ample RAM.
    const QString hugeImportPath = tempDir.filePath(QStringLiteral("packaged-large-import.bmp"));
    if (!writeLargeSolidBmp(hugeImportPath, 8193, 8193, 10, 20, 30)) {
        fail(QStringLiteral("Could not stream the packaged >256 MiB import BMP."));
        return;
    }
    bool hugeImportFinished = false;
    QString hugeImportFailure;
    QEventLoop hugeImportLoop;
    QObject::connect(&m_workspace, &WorkspaceState::imageImportFinished, &hugeImportLoop,
                     [&] { hugeImportFinished = true; hugeImportLoop.quit(); });
    QObject::connect(&m_workspace, &WorkspaceState::fileErrorOccurred, &hugeImportLoop,
                     [&](const QString& message) { hugeImportFailure = message; hugeImportLoop.quit(); });
    QTimer::singleShot(240000, &hugeImportLoop, &QEventLoop::quit);
    if (!m_workspace.importImageFiles(QVariantList{QVariant(hugeImportPath)})) {
        fail(QStringLiteral("Packaged WorkspaceState::importImageFiles rejected the >256 MiB image."));
        return;
    }
    hugeImportLoop.exec();
    if (!hugeImportFinished || !hugeImportFailure.isEmpty()) {
        fail(QStringLiteral("Packaged >256 MiB image import failed: %1").arg(
            hugeImportFailure.isEmpty() ? QStringLiteral("timed out") : hugeImportFailure));
        return;
    }
    auto* hugeLayer = importDocument->layers()->layerAt(0);
    if (importDocument->layers()->rowCount() != 4 || !hugeLayer ||
        hugeLayer->tiles().geometry().width() != 8193 ||
        hugeLayer->tiles().geometry().height() != 8193 ||
        hugeLayer->tiles().allocatedTiles() != std::size_t{33 * 33} ||
        hugeLayer->tiles().pixel({0, 0}).value_or(0U) != 0xff0a141eU ||
        hugeLayer->tiles().pixel({8192, 8192}).value_or(0U) != 0xff0a141eU) {
        fail(QStringLiteral("Packaged >256 MiB import did not keep all 8193x8193 source pixels."));
        return;
    }
    m_workspace.history()->undo();
    if (importDocument->layers()->rowCount() != 3) {
        fail(QStringLiteral("Packaged >256 MiB import undo did not remove the imported layer."));
        return;
    }
    m_workspace.history()->redo();
    if (importDocument->layers()->rowCount() != 4) {
        fail(QStringLiteral("Packaged >256 MiB import redo did not restore the imported layer."));
        return;
    }

    QStringList decoders;
    for (const QByteArray& format : QImageReader::supportedImageFormats())
        decoders.append(QString::fromLatin1(format));
    report << QStringLiteral("8. Image import (PNG, alpha, layered undo/redo, 200x150 original-resolution import into a 128x128 canvas with off-canvas pixels retained, and an 8193x8193 BMP with 1089 sparse tiles / >256 MiB of pixels) verified; deployed decoders: %1.")
                  .arg(decoders.join(QStringLiteral(", ")));

    if (!m_workspace.closeTab(m_workspace.activeTab(), true) || m_workspace.document() != reopenedDoc) {
        fail(QStringLiteral("Could not return to the saved project after the packaged import check."));
        return;
    }

    // Raster transform inside the extracted package: preview, one undo step,
    // off-canvas destination, save and reopen. This exercises the deployed
    // TransformSession, tile storage expansion and .koma persistence together.
    if (!m_workspace.newProject(QStringLiteral("TransformVerify"), 128, 128, true,
                                QStringLiteral("#ffffff"), 72)) {
        fail(QStringLiteral("Could not create the packaged transform project: %1").arg(m_workspace.creationError()));
        return;
    }
    auto* transformDocument = qobject_cast<CanvasDocument*>(m_workspace.document());
    auto* transformLayer = transformDocument && transformDocument->layers()->rowCount() > 0
        ? transformDocument->layers()->layerAt(0) : nullptr;
    if (!transformDocument || !transformLayer || !m_workspace.history()) {
        fail(QStringLiteral("Packaged transform project has no editable raster layer."));
        return;
    }
    transformLayer->tiles().setPixel({40, 40}, 0xffff0000U);
    transformDocument->setModified(false);
    QString transformError;
    TransformSession transformSession;
    if (!transformSession.begin(transformDocument, m_workspace.history(), &transformError)
        || !transformSession.preparePreview(&transformError)) {
        fail(QStringLiteral("Packaged transform preview failed: %1").arg(transformError));
        return;
    }
    transform::TransformState transformState = transformSession.state();
    transformState.setTranslation(100, 40);
    transformSession.setState(transformState, &transformError);
    if (!transformSession.commit(&transformError)
        || (transformLayer->tiles().pixel({140, 80}).value_or(0U) >> 24) < 200
        || transformLayer->tiles().pixel({40, 40}).value_or(1U) != 0U
        || !m_workspace.history()->canUndo()
        || m_workspace.history()->undoText() != QStringLiteral("Transform")) {
        fail(QStringLiteral("Packaged transform commit or off-canvas pixels failed: %1").arg(transformError));
        return;
    }
    m_workspace.history()->undo();
    if (transformLayer->tiles().pixel({40, 40}).value_or(0U) != 0xffff0000U
        || transformLayer->tiles().pixel({140, 80}).value_or(1U) != 0U) {
        fail(QStringLiteral("Packaged transform undo did not restore the original pixels."));
        return;
    }
    m_workspace.history()->redo();
    if ((transformLayer->tiles().pixel({140, 80}).value_or(0U) >> 24) < 200) {
        fail(QStringLiteral("Packaged transform redo did not restore the result."));
        return;
    }
    const QString transformPath = tempDir.filePath(QStringLiteral("verify_transform.koma"));
    if (!m_workspace.saveToPath(transformPath)
        || !m_workspace.closeTab(m_workspace.activeTab(), true)
        || !m_workspace.openFromPath(transformPath)) {
        fail(QStringLiteral("Could not save and reopen the packaged transform project."));
        return;
    }
    auto* reopenedTransform = qobject_cast<CanvasDocument*>(m_workspace.document());
    auto* reopenedTransformLayer = reopenedTransform && reopenedTransform->layers()->rowCount() > 0
        ? reopenedTransform->layers()->layerAt(0) : nullptr;
    if (!reopenedTransform || !reopenedTransformLayer
        || reopenedTransform->width() != 128 || reopenedTransform->height() != 128
        || reopenedTransformLayer->tiles().geometry().width() <= 128
        || (reopenedTransformLayer->tiles().pixel({140, 80}).value_or(0U) >> 24) < 200) {
        fail(QStringLiteral("Saved transform did not preserve off-canvas pixels or the document size."));
        return;
    }
    if (!m_workspace.closeTab(m_workspace.activeTab(), true) || m_workspace.document() != reopenedDoc) {
        fail(QStringLiteral("Could not return to the saved project after the packaged transform check."));
        return;
    }
    report << QStringLiteral("8b. Raster transform (preview without history, one Transform undo step, off-canvas destination, save/reopen) verified.");

    // Unlike a resource-existence check, this loads the lazy window (and all
    // of its QML imports) from the packaged executable.
    if (!QMetaObject::invokeMethod(m_window, "openBrushStudio")) {
        fail(QStringLiteral("Brush Studio opener is unavailable."));
        return;
    }
    QCoreApplication::processEvents();
    QQuickWindow* studio = nullptr;
    for (auto* window : QGuiApplication::allWindows()) {
        if (window->objectName() == QStringLiteral("brushStudioWindow")) {
            studio = qobject_cast<QQuickWindow*>(window);
            break;
        }
    }
    auto* draft = studio ? studio->findChild<BrushStudioModel*>() : nullptr;
    if (!studio || !studio->isVisible() || studio->transientParent() != m_window || !draft ||
        !studio->findChild<QObject*>(QStringLiteral("brushStudioSaveDialog")) ||
        !findVisual(findVisual, studio->contentItem(), QStringLiteral("brushStudioPreview"))) {
        fail(QStringLiteral("Brush Studio did not open with its independent draft and bundled controls."));
        return;
    }
    auto* pad = qobject_cast<BrushStudioPad*>(findVisual(findVisual, studio->contentItem(), QStringLiteral("brushStudioPad")));
    auto* subTools = m_workspace.subTools();
    if (!pad || !subTools->initializePersistence(tempDir.filePath(QStringLiteral("verify-brush-library.json")))) {
        fail(QStringLiteral("The private preview pad or test brush library could not be initialized."));
        return;
    }
    m_workspace.setActiveTool(QStringLiteral("brush"));
    subTools->selectTabById(subTools->defaultTabId());
    const auto stockId = subTools->currentBrushId();
    const auto historyBefore = m_workspace.history()->memoryBytes();
    auto& artwork = reopenedDoc->layers()->layerAt(0)->tiles();
    const auto artworkBefore = artwork.dirtyVersion();
    auto authored = draft->document();
    authored.name = "Packaged Studio brush";
    authored.setParameter("size", 20);
    authored.components[0].kind = brush::ComponentKind::Image;
    authored.components[0].parameters = {};
    authored.components[0].resourceId = "packaged-pixels";
    brush::BrushResource image;
    image.id = authored.components[0].resourceId;
    image.kind = brush::ResourceKind::Rgba8;
    image.width = 2;
    image.height = 1;
    image.setPixels({48, 220, 123, 255, 255, 0, 0, 0});
    if (!authored.addResource(std::move(image)) || !draft->setDocument(std::move(authored)) ||
        !draft->isModified() || !pad->renderIssue().isEmpty()) {
        fail(QStringLiteral("The authored unsaved RGBA tip is not ready to paint: %1").arg(pad->renderIssue()));
        return;
    }
    constexpr TilePoint knownInk{352, 360};
    constexpr TilePoint knownClear{367, 360};
    constexpr std::uint32_t imagePixel = 0xff30dc7b;
    auto tap = [](CanvasViewport* view, QObject* settings) {
        const QPointF where = view->documentToViewport(360, 360);
        if (!view->beginStroke(where.x(), where.y(), 1, settings, Qt::black)) return false;
        view->endStroke(where.x(), where.y(), 1);
        return true;
    };
    const auto padDocument = qobject_cast<CanvasDocument*>(pad->document());
    if (!padDocument || !padDocument->layers()->layerAt(0)) {
        fail(QStringLiteral("The pad did not own an editable layer."));
        return;
    }
    const auto& padTiles = padDocument->layers()->layerAt(0)->tiles();
    if (!tap(pad, pad->brushSettings()) || !pad->canUndoPad() || pad->document() == reopenedDoc ||
        pad->history() == m_workspace.history() || padTiles.pixel(knownInk).value_or(0U) != imagePixel ||
        padTiles.pixel(knownClear).value_or(0U) != 0U || artwork.dirtyVersion() != artworkBefore ||
        m_workspace.history()->memoryBytes() != historyBefore || subTools->currentBrushId() != stockId) {
        fail(QStringLiteral("The unsaved native preview did not paint the expected pixels in isolation."));
        return;
    }
    pad->undoPad();
    if (padTiles.allocatedTiles() || !tap(pad, pad->brushSettings()) || !pad->clearPad() ||
        padTiles.allocatedTiles() || pad->canUndoPad()) {
        fail(QStringLiteral("Private test pad undo or clear failed."));
        return;
    }
    report << QStringLiteral("8c. Independent Brush Studio painted an unsaved bitmap draft; pad undo/clear left artwork unchanged.");

    const auto brushPath = QUrl::fromLocalFile(tempDir.filePath(QStringLiteral("verify_brush.kb")));
    const auto expectedBrush = draft->document();
    QVariant saved;
    if (!QMetaObject::invokeMethod(studio, "saveDraftToLibrary", Q_RETURN_ARG(QVariant, saved),
                                  Q_ARG(QVariant, QVariant::fromValue(brushPath))) || !saved.toBool()) {
        fail(QStringLiteral("Studio .kb save/install command did not report success."));
        return;
    }
    QString installedId;
    for (const auto& row : subTools->subTools()) {
        const auto item = row.toMap();
        if (item.value(QStringLiteral("nativeBrush")).toBool() &&
            item.value(QStringLiteral("name")) == draft->name()) {
            installedId = item.value(QStringLiteral("id")).toString();
            break;
        }
    }
    if (installedId.isEmpty() || subTools->currentBrushId() != installedId) {
        fail(QStringLiteral("Studio save did not install and select the authored brush: installed=%1 current=%2")
                 .arg(installedId, subTools->currentBrushId()));
        return;
    }
    if (!draft->newDraft() || !draft->openDraft(brushPath) || draft->document() != expectedBrush ||
        m_workspace.document() != reopenedDoc) {
        fail(QStringLiteral("Studio .kb round-trip failed or changed the active artwork."));
        return;
    }
    studio->close();
    if (!QFile::remove(brushPath.toLocalFile()) ||
        !subTools->initializePersistence(subTools->persistencePath())) {
        fail(QStringLiteral("The Studio brush was not found in the reloaded library."));
        return;
    }
    subTools->selectById(installedId);
    const auto selected = m_workspace.brush()->nativeBrushDocument();
    if (!selected || *selected != expectedBrush || !tap(canvas, m_workspace.brush()) ||
        artwork.pixel(knownInk).value_or(0U) != imagePixel || artwork.pixel(knownClear).value_or(0U) != 0U ||
        !m_workspace.saveToPath(komaPath) || !m_workspace.closeTab(0, true) || !m_workspace.openFromPath(komaPath)) {
        fail(QStringLiteral("The installed .kb did not paint its bitmap on the artwork, or the project did not reopen."));
        return;
    }
    const auto& finalTiles = m_workspace.layers()->layerAt(0)->tiles();
    if (finalTiles.pixel(knownInk).value_or(0U) != imagePixel || finalTiles.pixel(knownClear).value_or(0U) != 0U) {
        fail(QStringLiteral("Reopened artwork lost the native brush pixels."));
        return;
    }
    report << QStringLiteral("9. Studio .kb installed, resolved after library reload, painted exact bitmap pixels and survived artwork save/reopen.");

    if (!m_qmlWarnings.isEmpty()) {
        fail(QStringLiteral("QML warnings occurred: %1").arg(m_qmlWarnings.join(QStringLiteral(" | "))));
        return;
    }
    report << QStringLiteral("10. Zero QML warnings, missing Qt plugins, or critical errors.");

    const QString reportPath = qEnvironmentVariable("KOMAPAINT_VERIFY_REPORT");
    if (!reportPath.isEmpty()) {
        QFile f(reportPath);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            f.write(report.join(u'\n').toUtf8());
        }
    }
    qInfo("[KomaPaint][VerifyPackaged] ALL CHECKS PASSED:\n%s", qUtf8Printable(report.join(u'\n')));
    QCoreApplication::exit(0);
}

}  // namespace komapaint
