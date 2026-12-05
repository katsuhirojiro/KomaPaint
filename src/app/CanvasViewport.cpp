#include "CanvasViewport.h"
#include "BrushSettings.h"
#include "PerformanceSettings.h"
#include "ToolSettings.h"
#include "TransformSession.h"
#include "../input/QtPointerAdapter.h"
#include "../input/TabletInputSettings.h"
#include "../history/UndoStack.h"
#include "../canvas/CanvasDocument.h"
#include "../layers/Layer.h"
#include "../layers/LayerModel.h"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QLineF>
#include <QPolygonF>
#include <QPainterPath>
#include <QMutexLocker>
#include <QPainter>
#include <QQuickWindow>
#include <QRegion>
#include <QTabletEvent>
#include <QTimer>
#include <QTouchEvent>
#if defined(Q_OS_ANDROID) && defined(KOMAPAINT_ANDROID_HISTORY_INPUT)
#include <QtQuick/private/qquickpointerhandler_p.h>
#endif
#include <QtMath>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <new>
#include <stdexcept>
#include <utility>

namespace komapaint {
namespace {

#if defined(Q_OS_ANDROID) && defined(KOMAPAINT_ANDROID_HISTORY_INPUT)
// Qt Quick dispatches tablet events to pointer handlers, not QQuickItem::event.
// This handler participates in Qt's normal picking and exclusive-grab path;
// it forwards the very same localized event once to the existing canvas path.
class CanvasTabletHandler final : public QQuickPointerHandler {
public:
    explicit CanvasTabletHandler(CanvasViewport* canvas) : QQuickPointerHandler(canvas), m_canvas(canvas) {}
protected:
    bool wantsPointerEvent(QPointerEvent* event) override {
        if (!QQuickPointerHandler::wantsPointerEvent(event) || event->pointCount() != 1)
            return false;
        const auto type = event->type();
        return (type == QEvent::TabletPress || type == QEvent::TabletMove || type == QEvent::TabletRelease)
            && wantsEventPoint(event, event->point(0));
    }
    void handlePointerEventImpl(QPointerEvent* event) override {
        auto& point = event->point(0);
        if (event->type() == QEvent::TabletPress && !setExclusiveGrab(event, point))
            return;
        if (event->exclusiveGrabber(point) != this)
            return;
        QCoreApplication::sendEvent(m_canvas, event);
        point.setAccepted(true);
        event->accept();
    }
    void onGrabChanged(QQuickPointerHandler* grabber, QPointingDevice::GrabTransition transition,
                       QPointerEvent* event, QEventPoint& point) override {
        QQuickPointerHandler::onGrabChanged(grabber, transition, event, point);
        if (grabber == this && transition == QPointingDevice::CancelGrabExclusive &&
            m_canvas->pointerArbiter().strokeActive() &&
            (m_canvas->pointerArbiter().activePointerType() == input::PointerType::Pen ||
             m_canvas->pointerArbiter().activePointerType() == input::PointerType::Eraser))
            m_canvas->cancelPointerGesture();
    }
private:
    CanvasViewport* m_canvas;
};
#endif

constexpr double kPi = 3.14159265358979323846;

std::uint64_t steadyNowNs() noexcept
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

const material::MaterialEngine& canvasMaterialEngine()
{
    static const material::PigmentLibrary pigments;
    static const material::MaterialEngine engine(pigments);
    return engine;
}

bool materialBatchFromMap(const QVariantMap& value, material::PaintBatch* output)
{
    if (!output) return false;
    const QString mediumName = value.value(QStringLiteral("mediumId")).toString();
    const QByteArray mediumBytes = mediumName.toUtf8();
    material::PaintBatch batch;
    batch.mediumId.assign(mediumBytes.constData(), static_cast<std::size_t>(mediumBytes.size()));
    if (!material::findMediumProfile(batch.mediumId)) return false;
    const QVariantList components = value.value(QStringLiteral("pigments")).toList();
    for (const QVariant& item : components) {
        const QVariantMap component = item.toMap();
        const QString pigmentName = component.value(QStringLiteral("pigmentId")).toString();
        const QByteArray pigmentBytes = pigmentName.toUtf8();
        const std::string pigmentId(pigmentBytes.constData(), static_cast<std::size_t>(pigmentBytes.size()));
        bool massOk = false;
        const double mass = component.value(QStringLiteral("mass")).toDouble(&massOk);
        if (!massOk || !std::isfinite(mass) || mass <= 0.0) return false;
        if (pigmentId.empty()) {
            bool colourOk = false;
            const auto colour = static_cast<std::uint32_t>(
                component.value(QStringLiteral("residualArgb")).toULongLong(&colourOk));
            if (!colourOk || (colour >> 24U) != 0xffU || !batch.addResidual(colour, mass)) return false;
        } else {
            if (!canvasMaterialEngine().pigments().find(pigmentId)
                || !batch.addPigment(pigmentId, mass)) return false;
        }
    }
    bool waterOk = false, binderOk = false, fillerOk = false;
    batch.water = value.value(QStringLiteral("water")).toDouble(&waterOk);
    batch.binder = value.value(QStringLiteral("binder")).toDouble(&binderOk);
    batch.filler = value.value(QStringLiteral("filler")).toDouble(&fillerOk);
    if (!waterOk || !binderOk || !fillerOk) return false;
    bool stateOk = true;
    if (value.contains(QStringLiteral("drying"))) batch.drying = value.value(QStringLiteral("drying")).toDouble(&stateOk);
    if (!stateOk) return false;
    if (value.contains(QStringLiteral("settling"))) batch.settling = value.value(QStringLiteral("settling")).toDouble(&stateOk);
    if (!stateOk) return false;
    const double total = batch.totalMass();
    batch.wetness = total > 0.0 ? std::clamp(batch.water / total, 0.0, 1.0) : 0.0;
    batch.consistency = total > 0.0
        ? std::clamp((batch.pigmentMass() + batch.binder + batch.filler) / total, 0.0, 1.0) : 0.0;
    if (!batch.valid() || total <= 0.0) return false;
    *output = std::move(batch);
    return true;
}

const material::MaterialRenderer& canvasMaterialRenderer()
{
    static const material::MaterialRenderer renderer(canvasMaterialEngine());
    return renderer;
}

bool prepareMaterialRenderLayers(const std::vector<CompositeLayer>& layers, TilePoint tile,
                                 const material::SurfaceProfile& surface,
                                 std::vector<std::vector<std::uint32_t>>& scratchBuffers,
                                 std::vector<std::span<const std::uint32_t>>& overrides)
{
    try {
        const std::size_t count = layers.size();
        if (scratchBuffers.size() < count) scratchBuffers.resize(count);
        overrides.assign(count, {});
        for (std::size_t i = 0; i < count; ++i) {
            const auto& compositeLayer = layers[i];
            if (!compositeLayer.visible || compositeLayer.opacity == 0.0) continue;
            Layer* source = compositeLayer.materialSource;
            if (!source || source->materialTiles().tileEntries(tile).empty()) continue;
            if (!canvasMaterialRenderer().renderTile(source->materialTiles(), tile,
                    source->tiles().tilePixels(tile), material::gouacheProfile(),
                    surface, &scratchBuffers[i])) return false;
            overrides[i] = scratchBuffers[i];
        }
        return true;
    } catch (const std::bad_alloc&) { return false; }
      catch (const std::length_error&) { return false; }
}

QPointF rotateAround(QPointF pt, QPointF center, qreal degrees) noexcept
{
    if (degrees == 0.0) return pt;
    const qreal rad = degrees * (kPi / 180.0);
    const qreal c = std::cos(rad);
    const qreal s = std::sin(rad);
    const qreal dx = pt.x() - center.x();
    const qreal dy = pt.y() - center.y();
    return QPointF(center.x() + dx * c - dy * s, center.y() + dx * s + dy * c);
}

QString barrelActionId(input::BarrelAction action)
{
    switch (action) {
    case input::BarrelAction::RightClick: return QStringLiteral("right_click");
    case input::BarrelAction::MiddlePan: return QStringLiteral("pan");
    case input::BarrelAction::Eyedropper: return QStringLiteral("eyedropper");
    case input::BarrelAction::EraserToggle: return QStringLiteral("eraser");
    case input::BarrelAction::Undo: return QStringLiteral("undo");
    case input::BarrelAction::None: default: return QStringLiteral("none");
    }
}

} // namespace

CanvasViewport::CanvasViewport(QQuickItem* parent) : QQuickPaintedItem(parent)
{
    setOpaquePainting(true);
    setAntialiasing(false);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptTouchEvents(true);
    setAcceptHoverEvents(true);
#if defined(Q_OS_ANDROID) && defined(KOMAPAINT_ANDROID_HISTORY_INPUT)
    new CanvasTabletHandler(this);
#endif

    m_touchScratch.reserve(16);

    m_transform = std::make_unique<TransformSession>(this);
    connect(m_transform.get(), &TransformSession::activeChanged, this, [this] {
        update();
        emit transformChanged();
    });
    connect(m_transform.get(), &TransformSession::previewChanged, this, [this] {
        update();
        emit transformChanged();
    });
    connect(m_transform.get(), &TransformSession::stateChanged, this, [this] {
        update();
        emit transformChanged();
    });
    connect(m_transform.get(), &TransformSession::errorOccurred, this, [this](const QString& message) {
        emit transformError(message);
    });

    m_materialClock.start();
    m_materialTimer = new QTimer(this);
    m_materialTimer->setInterval(200);
    connect(m_materialTimer, &QTimer::timeout, this, &CanvasViewport::tickMaterialSimulation);

    m_antsTimer = new QTimer(this);
    m_antsTimer->setInterval(120);
    connect(m_antsTimer, &QTimer::timeout, this, [this] {
        if (m_document && m_document->hasSelection()) {
            m_antsPhase = (m_antsPhase + 1) % 16;
            const auto b = m_document->selection().bounds();
            if (b.empty()) {
                m_antsTimer->stop();
                return;
            }
            if (qFuzzyIsNull(m_viewRotation)) {
                const QPointF p0 = documentToViewport(b.x, b.y);
                const QPointF p1 = documentToViewport(b.x + b.width, b.y + b.height);
                const QRectF vpDirty = QRectF(p0, p1).normalized().adjusted(-4.0, -4.0, 4.0, 4.0)
                                       .intersected(QRectF(0.0, 0.0, width(), height()));
                if (!vpDirty.isEmpty()) update(vpDirty.toAlignedRect());
            } else {
                update();
            }
        } else {
            m_antsTimer->stop();
        }
    });

    m_diagnosticsTimer = new QTimer(this);
    m_diagnosticsTimer->setInterval(120);
    connect(m_diagnosticsTimer, &QTimer::timeout, this, [this] {
        m_arbiter.checkStaleStroke(steadyNowNs());
        if ((m_stroke || m_materialStroke) && !m_arbiter.strokeActive()) {
            recoverOpenStroke(true);
        }
        if (m_inputSettings && m_arbiter.telemetry().hasLastSample()) {
            const auto& sample = m_arbiter.telemetry().lastSample();
            const bool wtActive = m_winTab && m_winTab->isContextOpen();
            if (sample.timestampNs != m_lastDiagSampleTs || wtActive != m_lastDiagWinTab) {
                m_lastDiagSampleTs = sample.timestampNs;
                m_lastDiagWinTab = wtActive;
                m_inputSettings->updateLiveDiagnostics(sample, m_arbiter.telemetry(), wtActive);
            }
        }
    });
    m_diagnosticsTimer->start();

    m_winTab = std::make_unique<input::WinTabBackend>(this);
    m_winTab->setPacketCallback([this](const input::RawPointerEvent& raw) {
        injectRawPointerEvent(raw);
    });
    m_winTab->setProximityCallback([this](std::uint64_t deviceId, bool enter, std::uint64_t tsNs) {
        m_arbiter.setProximity(deviceId, enter, input::InputBackend::WinTab, tsNs);
        if (!enter) {
            if (m_arbiter.strokeActive() && m_arbiter.activeBackend() == input::InputBackend::WinTab) {
                recoverOpenStroke(true);
            }
            m_cursorStylusInProximity = false;
            clearCursorState();
        } else {
            m_cursorStylusInProximity = true;
            emit cursorStateChanged();
        }
    });

    for (const auto& dev : input::QtPointerAdapter::enumerateDevices()) {
        m_arbiter.registerDevice(dev);
    }
}

CanvasViewport::~CanvasViewport()
{
    if (m_winTab) m_winTab->detachWindow();
    if (m_transform && m_transform->isPreviewing()) m_transform->cancel();
    clearCache();
}

void CanvasViewport::clearCache() noexcept
{
    m_cache.clear();
    if (m_cacheBudget) m_cacheBudget->release(DocumentMemoryBudget::Category::CompositeCache, m_cacheBytes);
    m_cacheBytes = 0;
}

void CanvasViewport::eraseCacheTile(TilePoint tile) noexcept
{
    auto it = m_cache.find(tile);
    if (it == m_cache.end()) return;
    const auto bytes = it->second.bytes;
    m_cache.erase(it);
    m_cacheBytes -= bytes;
    if (m_cacheBudget) m_cacheBudget->release(DocumentMemoryBudget::Category::CompositeCache, bytes);
}

QObject* CanvasViewport::history() const { return m_history.data(); }
void CanvasViewport::setHistory(QObject* object)
{
    auto* next = qobject_cast<UndoStack*>(object);
    if (m_history == next) return;
    cancelStroke();
    if (m_history) disconnect(m_history, nullptr, this, nullptr);
    m_history = next;
    if (m_history) connect(m_history, &UndoStack::strokeRolledBack, this, [this] {
        if (!m_strokeLayer) return;
        m_stroke.reset();
        m_materialStroke.reset();
        m_materialReservoir.reset();
        m_strokeLayer = nullptr;
        m_arbiter.markStrokeEndedExternally();
        if (m_document) m_document->setModified(m_modifiedBeforeStroke);
        m_invalidation.reset(); clearCache();
        invalidateAll();
    });
    emit historyChanged();
}

QObject* CanvasViewport::inputSettings() const { return m_inputSettings.data(); }
void CanvasViewport::setInputSettings(QObject* settings)
{
    auto* next = qobject_cast<input::TabletInputSettings*>(settings);
    if (m_inputSettings == next) return;
    if (m_inputSettings) disconnect(m_inputSettings, nullptr, this, nullptr);
    m_inputSettings = next;
    if (m_inputSettings) {
        connect(m_inputSettings, &input::TabletInputSettings::configChanged,
                this, &CanvasViewport::syncInputConfig);
        syncInputConfig();
    }
    emit inputSettingsChanged();
}

QObject* CanvasViewport::performanceSettings() const { return m_performanceSettings.data(); }
void CanvasViewport::setPerformanceSettings(QObject* settings)
{
    auto* next = qobject_cast<PerformanceSettings*>(settings);
    if (m_performanceSettings == next) return;
    if (m_performanceSettings) disconnect(m_performanceSettings, nullptr, this, nullptr);
    m_performanceSettings = next;
    if (m_performanceSettings) {
        connect(m_performanceSettings, &PerformanceSettings::changed,
                this, &CanvasViewport::syncPerformanceConfig);
        syncPerformanceConfig();
    }
    emit performanceSettingsChanged();
}

void CanvasViewport::syncPerformanceConfig()
{
    if (!m_performanceSettings) return;
    m_cacheLimitBytes = static_cast<std::size_t>(
        std::max(64, m_performanceSettings->tileCacheLimitMB())) * 1024ULL * 1024ULL;
    while (!m_cache.empty() && m_cacheBytes > m_cacheLimitBytes) {
        auto victim = std::min_element(m_cache.begin(), m_cache.end(),
            [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
        eraseCacheTile(victim->first);
    }
    m_wetSimEnabled = m_performanceSettings->wetSimEnabled();
    if (m_materialTimer) {
        m_materialTimer->setInterval(std::clamp(m_performanceSettings->wetSimIntervalMs(), 100, 1000));
    }
    refreshMaterialSimulation();
}

QObject* CanvasViewport::brushSettings() const { return m_brushSettings.data(); }
void CanvasViewport::setBrushSettings(QObject* settings)
{
    auto* next = qobject_cast<BrushSettings*>(settings);
    if (m_brushSettings == next) return;
    m_brushSettings = next;
    emit brushSettingsChanged();
}

QObject* CanvasViewport::toolSettings() const { return m_toolSettings.data(); }
void CanvasViewport::setToolSettings(QObject* settings)
{
    auto* next = qobject_cast<ToolSettings*>(settings);
    if (m_toolSettings == next) return;
    if (m_toolSettings) disconnect(m_toolSettings, nullptr, this, nullptr);
    m_toolSettings = next;
    if (m_toolSettings) {
        connect(m_toolSettings, &ToolSettings::changed, this, [this] {
            if (!activeToolUsesStrokeEngine()) {
                update();
            }
        });
    }
    emit toolSettingsChanged();
}

void CanvasViewport::setBrushColor(const QColor& color)
{
    if (!color.isValid() || m_brushColor == color) return;
    m_brushColor = color;
    emit brushColorChanged();
}

void CanvasViewport::setActiveTool(const QString& tool)
{
    if (m_activeTool == tool) return;
    if (m_activeTool == QStringLiteral("transform") && m_transform && m_transform->isActive()) {
        if (!finishTransform(true) && m_transform) m_transform->cancel();
    }
    m_activeTool = tool;
    m_toolDragActive = false;
    m_lassoPolygonalActive = false;
    m_lassoPoints.clear();
    m_lassoPreviewSegment.clear();
    m_curveBendStage = false;
    m_transformDragging = false;
    m_transformDragHandle = transform::Handle::None;
    dismissTextInput();
    if (tool == QStringLiteral("transform")) beginTransformSession();
    emit activeToolChanged();
    update();
}

void CanvasViewport::syncInputConfig()
{
    if (!m_inputSettings) return;
    m_arbiter.setConfig(m_inputSettings->toInputConfig());
    syncWinTabAttachment();
}

void CanvasViewport::syncWinTabAttachment()
{
    if (!m_winTab) return;
    bool enableWinTab = false;
    if (m_inputSettings) {
        const QString mode = m_inputSettings->windowsTabletMode();
        enableWinTab = (mode == QStringLiteral("wintab") || mode == QStringLiteral("auto"));
    } else {
        enableWinTab = true;
    }
    m_winTab->setEnabled(enableWinTab);
    if (enableWinTab && window()) {
        m_winTab->attachWindow(window());
    } else if (!enableWinTab) {
        m_winTab->detachWindow();
    }
}

QObject* CanvasViewport::document() const { return m_document.data(); }
void CanvasViewport::setDocument(QObject* object)
{
    auto* doc = qobject_cast<CanvasDocument*>(object);
    if (m_document == doc) return;
    if (m_document) {
        disconnect(m_document, nullptr, this, nullptr);
        disconnect(m_document->layers(), nullptr, this, nullptr);
        for (int i = 0; i < m_document->layers()->rowCount(); ++i)
            disconnect(m_document->layers()->layerAt(i), nullptr, this, nullptr);
    }
    if (m_materialTimer) m_materialTimer->stop();
    if (m_transform && m_transform->isActive()) m_transform->cancel();
    cancelStroke();
    cancelPendingRegionFill();
    clearProtectedRegion();
    dismissTextInput();
    m_toolDragActive = false;
    m_lassoPolygonalActive = false;
    m_lassoPoints.clear();
    m_lassoPreviewSegment.clear();
    m_curveBendStage = false;
    m_materialReservoir.reset();
    m_document = doc;
    if (m_document) {
        // The layer panel can extend or change the selected set while the
        // transform tool is already active. Restarting the session is safe: a
        // preview is cancelled (sources restored) before the new boundary is
        // measured, so no half-built multi-layer operation survives.
        connect(m_document->layers(), &LayerModel::layerSelectionChanged, this, [this] {
            if (!m_transform || m_activeTool != QStringLiteral("transform")) return;
            if (m_transform->isActive()) {
                if (m_transform->isPreviewing()) m_transform->cancel();
                else m_transform->clear();
                beginTransformSession(false);
            }
        });
    }
    m_invalidation.reset();
    clearCache();
    m_cacheBudget = doc ? doc->layers()->documentBudget() : nullptr;
    m_originInitialized = false;
    m_pendingView = false;

    if (doc) {
        connect(doc, &CanvasDocument::backgroundChanged, this, &CanvasViewport::invalidateAll);
        connect(doc, &CanvasDocument::surfaceChanged, this, [this] {
            m_invalidation.reset(); clearCache(); invalidateAll();
        });
        connect(doc, &CanvasDocument::sizeChanged, this, [this] {
            m_invalidation.reset(); clearCache(); invalidateAll();
        });
        connect(doc, &CanvasDocument::selectionChanged, this, [this] {
            rebuildSelectionOverlayCache();
            if (m_antsTimer) {
                if (m_document && m_document->hasSelection()) {
                    if (!m_antsTimer->isActive()) m_antsTimer->start();
                } else {
                    m_antsTimer->stop();
                }
            }
            update();
        });
        connect(doc, &QObject::destroyed, this, [this] { m_document = nullptr; m_invalidation.reset(); clearCache(); m_cacheBudget.reset(); invalidateAll(); });
        auto* model = doc->layers();
        connect(model, &QAbstractItemModel::dataChanged, this, &CanvasViewport::invalidateAll);
        connect(model, &QAbstractItemModel::rowsInserted, this, [this] { reconnectLayers(); invalidateAll(); });
        connect(model, &QAbstractItemModel::rowsRemoved, this, [this] { reconnectLayers(); invalidateAll(); });
        connect(model, &QAbstractItemModel::rowsMoved, this, [this] { reconnectLayers(); invalidateAll(); });
        connect(model, &QAbstractItemModel::modelReset, this, [this] { reconnectLayers(); invalidateAll(); });
        connect(model, &LayerModel::storageChanged, this, [this] {
            m_invalidation.reset(); clearCache(); invalidateAll();
        });
        reconnectLayers();
    }
    emit documentChanged();
    rebuildSelectionOverlayCache();
    if (m_antsTimer) {
        if (doc && doc->hasSelection()) m_antsTimer->start();
        else m_antsTimer->stop();
    }
    invalidateAll();
    refreshMaterialSimulation();
}

void CanvasViewport::reconnectLayers()
{
    if (!m_document) return;
    for (int i = 0; i < m_document->layers()->rowCount(); ++i) {
        auto* layer = m_document->layers()->layerAt(i);
        disconnect(layer, &Layer::artworkChanged, this, &CanvasViewport::changedTile);
        connect(layer, &Layer::artworkChanged, this, &CanvasViewport::changedTile);
    }
}

void CanvasViewport::invalidateAll() { schedule(QRectF(0, 0, width(), height())); }

void CanvasViewport::refreshMaterialSimulation()
{
    if (!m_materialTimer) return;
    if (!m_wetSimEnabled) {
        m_materialTimer->stop();
        return;
    }
    bool active = false;
    if (m_document) {
        const auto* model = m_document->layers();
        for (int row = 0; row < model->rowCount(); ++row) {
            if (!model->layerAt(row)->materialTiles().activeTilePoints().empty()) {
                active = true;
                break;
            }
        }
    }
    if (!active) {
        m_materialTimer->stop();
        return;
    }
    m_lastMaterialTick = m_materialClock.elapsed();
    if (!m_materialTimer->isActive()) m_materialTimer->start();
}

void CanvasViewport::tickMaterialSimulation()
{
    if (!m_wetSimEnabled || !m_document || m_materialStroke) {
        m_lastMaterialTick = m_materialClock.elapsed();
        if (!m_document || !m_wetSimEnabled) m_materialTimer->stop();
        return;
    }
    const qint64 now = m_materialClock.elapsed();
    const double elapsed = std::clamp(double(now - m_lastMaterialTick) / 1000.0, 0.0, 5.0);
    m_lastMaterialTick = now;
    bool active = false;
    auto* model = m_document->layers();
    const auto& surface = m_document->surfaceProfile();
    for (int row = 0; row < model->rowCount(); ++row) {
        auto* layer = model->layerAt(row);
        if (layer->materialTiles().activeTilePoints().empty()) continue;
        active = true;
        const auto result = canvasMaterialEngine().advanceWetMaterial(
            layer->materialTiles(), elapsed, surface);
        if (result.failed)
            qWarning() << "[CanvasViewport] wet material update stopped early on layer" << row;
    }
    if (!active) m_materialTimer->stop();
}

void CanvasViewport::setDeskColour(const QColor& colour)
{
    if (!colour.isValid() || m_deskColour == colour) return;
    m_deskColour = colour;
    emit canvasColoursChanged();
    invalidateAll();
}

void CanvasViewport::setCheckerLight(const QColor& colour)
{
    if (!colour.isValid() || m_checkerLight == colour) return;
    m_checkerLight = colour;
    emit canvasColoursChanged();
    invalidateAll();
}

void CanvasViewport::setCheckerDark(const QColor& colour)
{
    if (!colour.isValid() || m_checkerDark == colour) return;
    m_checkerDark = colour;
    emit canvasColoursChanged();
    invalidateAll();
}

void CanvasViewport::schedule(const QRectF& region)
{
    m_pending = m_pending.united(region.intersected(QRectF(0, 0, width(), height())));
    if (m_scheduled) return;
    m_scheduled = true;
    QTimer::singleShot(0, this, [this] { refreshNow(); });
}

void CanvasViewport::changedTile(qint64 x, qint64 y)
{
    if (!m_document) return;
    eraseCacheTile({x, y});
    const qreal side = m_document->layers()->layerAt(0)->tiles().geometry().tileSize();
    if (m_viewRotation == 0.0) {
        const qreal scale = m_zoom / 100;
        QRectF rect(m_origin.x() + x * side * scale, m_origin.y() + y * side * scale, side * scale, side * scale);
        schedule(rect.adjusted(-2, -2, 2, 2));
    } else {
        const QPointF p0 = documentToViewport(x * side, y * side);
        const QPointF p1 = documentToViewport((x + 1) * side, y * side);
        const QPointF p2 = documentToViewport(x * side, (y + 1) * side);
        const QPointF p3 = documentToViewport((x + 1) * side, (y + 1) * side);
        const qreal minX = std::min({p0.x(), p1.x(), p2.x(), p3.x()});
        const qreal maxX = std::max({p0.x(), p1.x(), p2.x(), p3.x()});
        const qreal minY = std::min({p0.y(), p1.y(), p2.y(), p3.y()});
        const qreal maxY = std::max({p0.y(), p1.y(), p2.y(), p3.y()});
        schedule(QRectF(minX - 2, minY - 2, (maxX - minX) + 4, (maxY - minY) + 4));
    }
}

void CanvasViewport::setZoom(qreal zoom)
{
    if (!std::isfinite(zoom)) return;
    zoom = qBound(6.25, zoom, 6400.0);
    if (qFuzzyCompare(m_zoom, zoom)) return;
    QPointF center(width() / 2, height() / 2);
    const QPointF point = viewportToDocument(center.x(), center.y());
    m_zoom = zoom;
    if (m_viewRotation == 0.0) {
        m_origin = center - point * (zoom / 100);
    } else {
        m_origin = center - point * (zoom / 100);
    }
    emit zoomChanged(); emit viewChanged(); invalidateAll();
}

void CanvasViewport::setViewRotation(qreal degrees)
{
    if (!std::isfinite(degrees)) return;
    qreal norm = std::fmod(degrees, 360.0);
    if (norm > 180.0) norm -= 360.0;
    if (norm <= -180.0) norm += 360.0;
    if (std::abs(norm) < 0.05) norm = 0.0;
    if (qFuzzyCompare(m_viewRotation + 1000.0, norm + 1000.0)) return;
    m_viewRotation = norm;
    emit viewRotationChanged();
    emit viewChanged();
    invalidateAll();
}

void CanvasViewport::resetRotation()
{
    setViewRotation(0.0);
}

void CanvasViewport::zoomAt(qreal x, qreal y, qreal factor)
{
    if (!std::isfinite(factor) || factor <= 0) return;
    const auto next = qBound(6.25, m_zoom * factor, 6400.0);
    if (qFuzzyCompare(next, m_zoom)) return;
    const QPointF doc = viewportToDocument(x, y);
    const QPointF center(width() / 2, height() / 2);
    const QPointF unrotated = m_viewRotation == 0.0
        ? QPointF(x, y)
        : rotateAround(QPointF(x, y), center, -m_viewRotation);
    m_zoom = next;
    m_origin = unrotated - doc * (next / 100);
    emit zoomChanged(); emit zoomRequested(next); emit viewChanged(); invalidateAll();
}

void CanvasViewport::panBy(qreal dx, qreal dy)
{
    if (!std::isfinite(dx) || !std::isfinite(dy)) return;
    QPointF delta(dx, dy);
    if (m_viewRotation != 0.0) {
        delta = rotateAround(delta, QPointF(0, 0), -m_viewRotation);
    }
    m_origin.setX(qBound(-1.0e9, m_origin.x() + delta.x(), 1.0e9));
    m_origin.setY(qBound(-1.0e9, m_origin.y() + delta.y(), 1.0e9));
    emit viewChanged();
    invalidateAll();
}

QPointF CanvasViewport::viewportToDocument(qreal x, qreal y) const
{
    const QPointF pt = m_viewRotation == 0.0
        ? QPointF(x, y)
        : rotateAround(QPointF(x, y), QPointF(width() / 2, height() / 2), -m_viewRotation);
    return (pt - m_origin) / (m_zoom / 100);
}

QPointF CanvasViewport::documentToViewport(qreal x, qreal y) const
{
    const QPointF unrotated = m_origin + QPointF(x, y) * (m_zoom / 100);
    return m_viewRotation == 0.0
        ? unrotated
        : rotateAround(unrotated, QPointF(width() / 2, height() / 2), m_viewRotation);
}

void CanvasViewport::fit()
{
    if (!m_document || width() <= 0 || height() <= 0) return;

    m_zoom = qBound(6.25, 100 * std::min(width() / m_document->width(), height() / m_document->height()), 6400.0);
    m_origin = QPointF((width() - m_document->width() * m_zoom / 100) / 2, (height() - m_document->height() * m_zoom / 100) / 2);
    m_originInitialized = true;
    m_pendingView = false;
    emit zoomChanged(); emit zoomRequested(m_zoom); emit viewChanged(); invalidateAll();
}

QPointF CanvasViewport::viewCenter() const
{
    if (m_pendingView) return m_pendingCenter;
    return viewportToDocument(width() / 2, height() / 2);
}

void CanvasViewport::restoreView(qreal zoom, qreal centerX, qreal centerY)
{
    if (!std::isfinite(zoom) || !std::isfinite(centerX) || !std::isfinite(centerY)) return;
    zoom = qBound(6.25, zoom, 6400.0);
    const bool zoomDiffers = !qFuzzyCompare(m_zoom, zoom);
    m_zoom = zoom;
    if (width() > 0 && height() > 0) {
        m_origin = QPointF(width() / 2, height() / 2) - QPointF(centerX, centerY) * (zoom / 100);
        m_originInitialized = true;
        m_pendingView = false;
    } else {
        m_pendingView = true;
        m_pendingCenter = QPointF(centerX, centerY);
    }
    if (zoomDiffers) emit zoomChanged();
    emit viewChanged();
    invalidateAll();
}

void CanvasViewport::geometryChange(const QRectF& now, const QRectF& old)
{
    QQuickPaintedItem::geometryChange(now, old);
    if (now.size() == old.size()) return;
    if (m_pendingView && now.width() > 0 && now.height() > 0) {
        m_origin = QPointF(now.width() / 2, now.height() / 2) - m_pendingCenter * (m_zoom / 100);
        m_originInitialized = true;
        m_pendingView = false;
    } else if (m_originInitialized) {
        m_origin += QPointF((now.width() - old.width()) / 2, (now.height() - old.height()) / 2);
    }
    emit viewChanged();
    invalidateAll();
}

void CanvasViewport::itemChange(ItemChange change, const ItemChangeData& value)
{
    QQuickPaintedItem::itemChange(change, value);
    if (change == ItemSceneChange) {
        if (value.window) {
            connect(value.window, &QQuickWindow::screenChanged, this, [this](QScreen*) {
                if (qEnvironmentVariableIntValue("KOMAPAINT_NATIVE_DPR_FRAME") == 1)
                    invalidateAll();
            });
            connect(value.window, &QQuickWindow::activeChanged, this, [this] {
                if (window() && !window()->isActive()) {
                    if (m_arbiter.handleFocusLost()) {
#if defined(Q_OS_ANDROID) && defined(KOMAPAINT_ANDROID_HISTORY_INPUT)
                        // Losing the Android window interrupts the gesture; it
                        // is not a successful release and must not commit.
                        cancelStroke();
#else
                        recoverOpenStroke(true);
#endif
                    }
                    m_barrelPanActive = false;
                    m_barrelEyedropperActive = false;
                    m_touchNavActive = false;
                    clearCursorState();
                }
            });
            syncWinTabAttachment();
        } else if (m_winTab) {
            m_winTab->detachWindow();
        }
        // A frame made before the item entered a window used logical pixels.
        // Rebuild it when the actual display scale becomes available.
        if (qEnvironmentVariableIntValue("KOMAPAINT_NATIVE_DPR_FRAME") == 1)
            invalidateAll();
    }
}

std::vector<CompositeLayer> CanvasViewport::layers() const
{
    std::vector<CompositeLayer> result;
    if (!m_document) return result;
    auto* model = m_document->layers();
    result.reserve(static_cast<std::size_t>(model->rowCount()));
    for (int i = 0; i < model->rowCount(); ++i) {
        auto* l = model->layerAt(i);
        result.push_back({&l->tiles(), model->isLayerEffectivelyVisible(i), l->opacity(),
                          static_cast<BlendMode>(l->blendMode()), l});
    }
    return result;
}

QImage CanvasViewport::composedTile(TilePoint tile, const std::vector<CompositeLayer>& list, std::uint32_t background)
{
    auto found = m_cache.find(tile);
    if (found != m_cache.end()) { found->second.used = ++m_clock; return found->second.image; }
    if (list.empty()) return {};
    const auto surface = m_document ? m_document->surfaceProfile() : material::coldPressedPaper();
    if (!prepareMaterialRenderLayers(list, tile, surface, m_materialScratchBuffers, m_materialOverrides))
        return {};
    std::int64_t tileWidth = 0;
    std::int64_t tileHeight = 0;
    if (!CpuTileCompositor::composeInto(list[0].store->geometry(), tile, list, background,
                                        m_materialOverrides, m_composeTilePixels, tileWidth, tileHeight))
        return {};
    QImage image(static_cast<int>(tileWidth), static_cast<int>(tileHeight), QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) return {};
    const std::size_t rowBytes = static_cast<std::size_t>(image.width()) * sizeof(std::uint32_t);
    for (int row = 0; row < image.height(); ++row)
        std::memcpy(image.scanLine(row),
                    m_composeTilePixels.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(image.width()),
                    rowBytes);
    ++m_compositeCount;
    const auto bytes = static_cast<std::size_t>(image.sizeInBytes());
    while (!m_cache.empty() && (bytes > m_cacheLimitBytes || m_cacheBytes > m_cacheLimitBytes - bytes)) {
        auto victim = std::min_element(m_cache.begin(), m_cache.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
        eraseCacheTile(victim->first);
    }
    if (bytes <= m_cacheLimitBytes && (!m_cacheBudget || m_cacheBudget->reserve(DocumentMemoryBudget::Category::CompositeCache, bytes))) {
        try {
            m_cache.emplace(tile, CacheEntry{image, bytes, ++m_clock});
            m_cacheBytes += bytes;
        } catch (...) {
            if (m_cacheBudget) m_cacheBudget->release(DocumentMemoryBudget::Category::CompositeCache, bytes);
            throw;
        }
    }
    return image;
}

void CanvasViewport::reportStrokeFailure(SparseTileStore::WriteResult reason, bool rolledBack,
                                         std::size_t tileBytes, std::size_t tileBudget)
{
    using R = SparseTileStore::WriteResult;
    QString detail;
    switch (reason) {
    case R::HistoryLimit: detail = QStringLiteral("Undo history could not record this stroke."); break;
    case R::HistoryAllocationFailed: detail = QStringLiteral("Memory allocation for undo history failed."); break;
    case R::MemoryLimit:
        detail = QStringLiteral("This layer's pixel storage limit was reached (%1 of %2 MiB).")
            .arg(tileBytes / (1024.0 * 1024.0), 0, 'f', 1)
            .arg(tileBudget / (1024.0 * 1024.0), 0, 'f', 1);
        break;
    case R::DocumentMemoryLimit: detail = QStringLiteral("Not enough available memory for the document or undo history. Free memory and try again."); break;
    case R::TrackingLimit: detail = QStringLiteral("Tile change tracking capacity was reached."); break;
    case R::AllocationFailed: detail = QStringLiteral("Memory allocation for artwork or tile tracking failed."); break;
    case R::InvalidPixel: detail = QStringLiteral("The brush received invalid settings or input."); break;
    case R::OutOfBounds: detail = QStringLiteral("The canvas tile store is invalid or the paint position is out of bounds."); break;
    default: detail = QStringLiteral("The brush could not continue for an unknown reason."); break;
    }
    detail += rolledBack
        ? QStringLiteral(" The stroke was cancelled and its paint was rolled back.")
        : QStringLiteral(" The stroke could not be rolled back; its history transaction remains active.");
    emit strokeError(detail);
}

bool CanvasViewport::activeToolIsPaintable() const
{
    return m_activeTool != QStringLiteral("hand") &&
           m_activeTool != QStringLiteral("zoom") &&
           m_activeTool != QStringLiteral("eyedropper");
}

void CanvasViewport::updateCursorState(const input::PointerSample& sample, bool visible)
{
    const bool hoverEnabled = !m_inputSettings || m_inputSettings->hoverOutlineEnabled();
    const bool tiltEnabled = !m_inputSettings || m_inputSettings->tiltCursorEnabled();
    const bool nextVisible = visible && hoverEnabled;
    const QPointF nextPos(sample.viewX, sample.viewY);
    const qreal nextTiltX = tiltEnabled && sample.capabilities.hasTilt ? sample.tiltX : 0.0;
    const qreal nextTiltY = tiltEnabled && sample.capabilities.hasTilt ? sample.tiltY : 0.0;
    const qreal nextRot = sample.capabilities.hasRotation ? sample.rotationRadians * (180.0 / kPi) : 0.0;
    const bool nextHasTilt = tiltEnabled && sample.capabilities.hasTilt;
    const bool nextEraser = sample.eraserActive;
    const bool nextProx = sample.inProximity;

    if (m_cursorVisible == nextVisible && m_cursorPos == nextPos &&
        qFuzzyCompare(m_cursorTiltX + 100.0, nextTiltX + 100.0) &&
        qFuzzyCompare(m_cursorTiltY + 100.0, nextTiltY + 100.0) &&
        qFuzzyCompare(m_cursorRotationDeg + 400.0, nextRot + 400.0) &&
        m_cursorHasTilt == nextHasTilt &&
        m_cursorEraserActive == nextEraser &&
        m_cursorStylusInProximity == nextProx) {
        return;
    }
    m_cursorVisible = nextVisible;
    m_cursorPos = nextPos;
    m_cursorTiltX = nextTiltX;
    m_cursorTiltY = nextTiltY;
    m_cursorRotationDeg = nextRot;
    m_cursorHasTilt = nextHasTilt;
    m_cursorEraserActive = nextEraser;
    m_cursorStylusInProximity = nextProx;
    emit cursorStateChanged();
}

void CanvasViewport::clearCursorState()
{
    if (!m_cursorVisible && !m_cursorEraserActive && !m_cursorStylusInProximity) return;
    m_cursorVisible = false;
    m_cursorEraserActive = false;
    m_cursorStylusInProximity = false;
    emit cursorStateChanged();
}

bool CanvasViewport::beginStrokeSample(const input::PointerSample& sample, BrushSettings* brush,
                                       const QColor& color, bool eraseOverride)
{
    clearStrokeObjects();
    if (!m_document || !m_history || !brush || !color.isValid())
        return false;

    auto* model = m_document->layers();
    const int activeRow = model->activeLayerIndex();
    auto* layer = model->layerAt(activeRow);

    if (!layer || !model->isLayerEditable(activeRow)) {
        if (layer && model->isLayerEffectivelyReference(activeRow))
            emit strokeError(QStringLiteral("Layer \"%1\" is a reference layer. Reference pixels are never changed; turn off its reference status to paint on it.").arg(layer->name()));
        else
            emit strokeError(QStringLiteral("Select a visible, unlocked layer to paint."));
        return false;
    }
    if (!brush->nativeBrushIssue().isEmpty()) {
        emit strokeError(brush->nativeBrushIssue());
        return false;
    }
    auto document = brush->nativeBrushDocument();
    const bool native = bool(document);
    if (!native && !brush->isRealisticEngine() && brush->traditionalMedia()) {
        emit strokeError(QStringLiteral("This brush uses physical materials and requires the Realistic brush engine. "
                                        "Switch to Realistic in Settings → Brush Engine, or select a Digital brush preset."));
        return false;
    }
    const bool effectiveErase = eraseOverride || (!native && brush->erase());
    m_modifiedBeforeStroke = m_document->isModified();

    m_strokeMaskContext = {};
    m_strokeMaskContext.selection = &m_document->selection();
    m_strokeMaskContext.hasSelection = m_document->selection().hasSelection();
    m_strokeMaskContext.protectInterior = effectiveErase && isBoundaryEraserActive() && m_hasProtectedRegion;
    m_strokeMaskContext.protectedRegion = m_strokeMaskContext.protectInterior ? &m_protectedRegion : nullptr;
    const bool useMaskCallback = m_strokeMaskContext.hasSelection || m_strokeMaskContext.protectInterior;

    StrokeRuntime runtime;
    runtime.color = color.rgba();
    runtime.erase = effectiveErase;
    runtime.speed = m_inputSettings ? m_inputSettings->speedDynamicsConfig()
                                    : input::SpeedDynamicsConfig{};
    // A native selection is already a validated immutable definition. Only
    // legacy presets are migrated; a missing native selection never gets here.
    if (!document) {
        try {
            auto migrated = brush::BrushDocument::fromLegacy(brush->toLegacyBrush(), "live-brush", "Brush");
            migrated.seed = 20260101u;
            document = std::make_shared<const brush::BrushDocument>(std::move(migrated));
        } catch (const std::bad_alloc&) {
            emit strokeError(QStringLiteral("Not enough memory to start a stroke."));
            return false;
        }
    }

    // A native document owns its own stabiliser setting; the legacy quick
    // control only applies when the draft leaves it at zero.
    const double nativeStabilization = document
        ? std::clamp(document->parameters.value("stabilization", 0.0), 0.0, 100.0) : 0.0;
    const int effectiveStab = nativeStabilization > 0.0
        ? qRound(nativeStabilization)
        : (brush->stabilization() > 0
               ? brush->stabilization()
               : (m_inputSettings ? m_inputSettings->stabilizationDefault() : 0));

    if (brush->isRealisticEngine()) {
        if (!m_history->beginMaterialStroke(layer)) {
            emit strokeError(QStringLiteral("Could not start material stroke history; no paint was applied."));
            return false;
        }
        try {
            auto presets = material::defaultBrushDefinitions();
            material::PaintBatch mixerPaint;
            bool mixerPaintLoaded = false;
            if (!effectiveErase && !brush->materialMixture().isEmpty()) {
                if (!materialBatchFromMap(brush->materialMixture(), &mixerPaint)) {
                    m_history->cancelStroke();
                    emit strokeError(QStringLiteral("The mixer batch has an invalid medium or pigment composition."));
                    return false;
                }
                mixerPaintLoaded = true;
            }
            const QByteArray requestedPreset = brush->materialPresetId().toUtf8();
            const std::string requestedMedium = brush->mediumId().toStdString();
            auto preset = std::find_if(presets.begin(), presets.end(),
                [mixerPaintLoaded, &mixerPaint, &requestedPreset](const auto& item) {
                    if (!mixerPaintLoaded) return item.id == requestedPreset.constData();
                    return item.id == requestedPreset.constData()
                        && item.mediumId == mixerPaint.mediumId
                        && !item.initialPaint.pigments.empty();
                });
            if (mixerPaintLoaded && preset == presets.end()) {
                preset = std::find_if(presets.begin(), presets.end(),
                    [&mixerPaint](const auto& item) {
                        return item.mediumId == mixerPaint.mediumId
                            && item.tip == material::TipGeometry::Round
                            && !item.initialPaint.pigments.empty();
                    });
            }
            if (!mixerPaintLoaded && preset != presets.end()
                && preset->mediumId != requestedMedium) {
                const std::string fallbackId = requestedMedium == "watercolour"
                    ? "watercolour-round" : "gouache-round";
                auto mediumMatch = std::find_if(presets.begin(), presets.end(),
                    [&fallbackId](const auto& item) { return item.id == fallbackId; });
                if (mediumMatch != presets.end()) preset = mediumMatch;
            }
            if (preset == presets.end()) {
                preset = std::find_if(presets.begin(), presets.end(), [&requestedMedium](const auto& item) {
                    return item.mediumId == requestedMedium && item.tip == material::TipGeometry::Round;
                });
            }
            if (preset == presets.end()) {
                preset = std::find_if(presets.begin(), presets.end(), [](const auto& item) {
                    return item.id == "gouache-round";
                });
            }
            if (preset == presets.end()) {
                m_history->cancelStroke();
                emit strokeError(QStringLiteral("The default material brush is unavailable."));
                return false;
            }
            material::BrushDefinition definition = *preset;
            if (mixerPaintLoaded) {
                definition.initialPaint = std::move(mixerPaint);
                definition.mediumId = definition.initialPaint.mediumId;
            }
            const material::MediumProfile* selectedMedium = material::findMediumProfile(definition.mediumId);
            if (!selectedMedium) {
                m_history->cancelStroke();
                emit strokeError(QStringLiteral("The selected material medium is unavailable."));
                return false;
            }
            // The document and the flat record both resolve through the adapter,
            // so the physical numbers below live in one place.
            definition = drawing::materialDefinition(definition, *document, runtime);
            if (useMaskCallback) {
                definition.pixelMask = &evaluatePixelMask;
                definition.pixelMaskContext = &m_strokeMaskContext;
            }
            if (!effectiveErase && !mixerPaintLoaded) {
                drawing::assignInitialPaint(&definition, *document, color.rgba(),
                                            double(color.alphaF()));
            }
            const bool mixtureUpdated = mixerPaintLoaded
                && brush->mixtureRevision() != m_loadedMixtureRevision;
            if (!m_materialReservoir || !brush->persistentReservoir() || mixtureUpdated
                || m_materialReservoir->capacity() != definition.reservoirCapacity) {
                m_materialReservoir = std::make_unique<material::BrushReservoir>(definition.reservoirCapacity);
                if (!effectiveErase && !m_materialReservoir->reload(definition)) {
                    m_materialReservoir.reset();
                    m_history->cancelStroke();
                    emit strokeError(QStringLiteral("The selected colour could not be loaded into the material brush."));
                    return false;
                }
                if (mixerPaintLoaded) m_loadedMixtureRevision = brush->mixtureRevision();
            }
            m_materialStroke = std::make_unique<material::MaterialStroke>(layer->materialTiles(),
                std::move(definition), *m_materialReservoir, canvasMaterialEngine(),
                *selectedMedium, m_document->surfaceProfile(), effectiveErase);
            m_strokeLayer = layer;
            m_strokeInput.begin(sample, effectiveStab, true);
            const material::BrushInput mInput{
                sample.pressure,
                sample.speedNormalized,
                sample.capabilities.hasTilt ? sample.tiltMagnitude : 0.0,
                sample.capabilities.hasRotation ? sample.rotationRadians : 0.0
            };
            if (!m_materialStroke->begin({sample.docX, sample.docY, mInput})) {
                const auto reason = m_materialStroke->failureReason();
                const bool rolledBack = m_history->cancelStroke();
                m_materialStroke.reset();
                m_materialReservoir.reset();
                m_strokeLayer = nullptr;
                reportStrokeFailure(reason, rolledBack, layer->materialTiles().allocatedBytes(), 0);
                return false;
            }
            m_lastStrokeSample = sample;
            m_hasLastStrokeSample = true;
            return true;
        } catch (const std::bad_alloc&) {
            m_materialStroke.reset();
            m_materialReservoir.reset();
            m_strokeLayer = nullptr;
            const bool rolledBack = m_history->cancelStroke();
            reportStrokeFailure(SparseTileStore::WriteResult::AllocationFailed, rolledBack, 0, 0);
            return false;
        } catch (const std::length_error&) {
            m_materialStroke.reset();
            m_materialReservoir.reset();
            m_strokeLayer = nullptr;
            const bool rolledBack = m_history->cancelStroke();
            reportStrokeFailure(SparseTileStore::WriteResult::AllocationFailed, rolledBack, 0, 0);
            return false;
        }
    }

    if (!m_history->beginStroke(layer)) {
        emit strokeError(QStringLiteral("Could not start stroke history; no paint was applied."));
        return false;
    }
    // One conversion, in the adapter: the document becomes the record the
    // engine reads. An inline copy of these formulae used to live here, and two
    // copies of a brush is how a brush stops matching itself.
    BrushDefinition definition = drawing::digitalDefinition(*document, runtime);
    // Opt-in comparison route; unsupported and native brushes retain the
    // established trajectory. The default remains the old renderer.
    definition.reconstructConsistentCurves = !native &&
        qEnvironmentVariableIntValue("KOMAPAINT_CAUSAL_CURVES") == 1;
    // The opt-in candidate refines its own arcs; the original trajectory and
    // the non-candidate brush routes remain available for rollback.
    definition.adaptiveCurveSubdivision = definition.reconstructConsistentCurves &&
        (!qEnvironmentVariableIsSet("KOMAPAINT_ADAPTIVE_CURVES") ||
         qEnvironmentVariableIntValue("KOMAPAINT_ADAPTIVE_CURVES") == 1);
    if (useMaskCallback) {
        definition.pixelMask = &evaluatePixelMask;
        definition.pixelMaskContext = &m_strokeMaskContext;
    }

    // For a brush that is one tip and no components this is the single dab it
    // always was -- the pixels are proved identical by
    // test_brush_document_engine -- and a brush the Studio has given components
    // paints all of them.
    try {
        m_stroke = std::make_unique<drawing::DocumentStroke>(
            layer->tiles(), std::move(document), definition, ++m_strokeSerial, native,
#if defined(KOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK)
            qEnvironmentVariableIntValue("KOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK") == 1,
            qEnvironmentVariableIntValue("KOMAPAINT_EXPERIMENTAL_CONTINUOUS_SPANS") == 1
                ? ContinuousInkStroke::CoverageAlgorithm::Scanline : ContinuousInkStroke::CoverageAlgorithm::Scalar
#else
            false, ContinuousInkStroke::CoverageAlgorithm::Scalar
#endif
            , qEnvironmentVariableIntValue("KOMAPAINT_SMALL_SOLID_COVERAGE") == 1);
    }
    catch (const std::bad_alloc&) {
        m_history->cancelStroke();
        emit strokeError(QStringLiteral("Not enough memory to start a stroke."));
        return false;
    }
    catch (const std::length_error&) {
        m_history->cancelStroke();
        emit strokeError(QStringLiteral("Not enough memory to start a stroke."));
        return false;
    }

    m_strokeLayer = layer;
    const auto canonical = m_strokeInput.begin(sample, effectiveStab);
    const InputSample& initSample = canonical.brush;
    if (!m_stroke->begin(initSample)) {
        const auto reason = m_stroke->failureReason();
        const auto tileBytes = layer->tiles().allocatedPixelBytes();
        const auto tileBudget = layer->tiles().pixelBudget();
        const bool rolledBack = m_history->cancelStroke();
        m_stroke.reset();
        m_strokeLayer = nullptr;
        reportStrokeFailure(reason, rolledBack, tileBytes, tileBudget);
        return false;
    }
    m_lastStrokeSample = sample;
    m_hasLastStrokeSample = true;
    return true;
}

void CanvasViewport::continueStrokeSample(const input::PointerSample& sample)
{
    if ((!m_stroke && !m_materialStroke) || !m_strokeLayer || !m_document) { cancelStroke(); return; }
    const int activeRow = m_document->layers()->activeLayerIndex();
    if (m_strokeLayer->isLocked() || !m_document->layers()->isLayerEffectivelyVisible(activeRow)
        || m_document->layers()->isLayerEffectivelyReference(activeRow)
        || m_document->layers()->layerAt(activeRow) != m_strokeLayer) {
        cancelStroke(); return;
    }
    const auto canonical = m_strokeInput.move(sample);
    const InputSample& filtered = canonical.brush;
    const double tiltMag = filtered.hasTilt
        ? std::clamp(std::hypot(filtered.tiltX, filtered.tiltY) / 90.0, 0.0, 1.0)
        : 0.0;
    const bool extended = m_materialStroke
        ? m_materialStroke->extend({filtered.x, filtered.y,
            {filtered.pressure, sample.speedNormalized, tiltMag,
             filtered.hasRotation ? filtered.rotationRadians : 0.0}})
        : m_stroke->extend(filtered);
    if (!extended) {
        const auto reason = m_materialStroke ? m_materialStroke->failureReason() : m_stroke->failureReason();
        const auto tileBytes = m_materialStroke ? m_strokeLayer->materialTiles().allocatedBytes()
                                               : m_strokeLayer->tiles().allocatedPixelBytes();
        const auto tileBudget = m_materialStroke ? 0 : m_strokeLayer->tiles().pixelBudget();
        const bool rolledBack = m_history && m_history->cancelStroke();
        m_stroke.reset();
        m_materialStroke.reset();
        m_strokeLayer = nullptr;
        m_arbiter.markStrokeEndedExternally();
        reportStrokeFailure(reason, rolledBack, tileBytes, tileBudget);
        return;
    }
    m_lastStrokeSample = sample;
    m_hasLastStrokeSample = true;
}

void CanvasViewport::endStrokeSample(const input::PointerSample& sample)
{
    if ((!m_stroke && !m_materialStroke) || !m_strokeLayer || !m_document) { cancelStroke(); return; }
    const int activeRow = m_document->layers()->activeLayerIndex();
    if (m_strokeLayer->isLocked() || !m_document->layers()->isLayerEffectivelyVisible(activeRow)
        || m_document->layers()->isLayerEffectivelyReference(activeRow)
        || m_document->layers()->layerAt(activeRow) != m_strokeLayer) {
        cancelStroke(); return;
    }
    const bool materialStroke = bool(m_materialStroke);
    const auto canonical = m_strokeInput.end(sample);
    const InputSample& endSample = canonical.brush;
    const bool ok = materialStroke
        ? m_materialStroke->end({sample.docX, sample.docY,
            {sample.pressure, sample.speedNormalized,
             sample.capabilities.hasTilt ? sample.tiltMagnitude : 0.0,
             sample.capabilities.hasRotation ? sample.rotationRadians : 0.0}})
        : m_stroke->end(endSample);
    const auto reason = materialStroke ? m_materialStroke->failureReason() : m_stroke->failureReason();
    const auto tileBytes = materialStroke ? m_strokeLayer->materialTiles().allocatedBytes()
                                         : m_strokeLayer->tiles().allocatedPixelBytes();
    const auto tileBudget = materialStroke ? 0 : m_strokeLayer->tiles().pixelBudget();
    if (!ok) {
        const bool rolledBack = m_history && m_history->cancelStroke();
        reportStrokeFailure(reason, rolledBack, tileBytes, tileBudget);
        m_stroke.reset();
        m_materialStroke.reset();
        m_materialReservoir.reset();
        m_strokeLayer = nullptr;
        m_hasLastStrokeSample = false;
        refreshMaterialSimulation();
        return;
    }
    m_stroke.reset();
    m_materialStroke.reset();
    if (m_history && !m_history->commitStroke()) {
        if (m_history->strokeActive()) m_history->cancelStroke();
        if (m_strokeLayer && m_document) m_document->setModified(m_modifiedBeforeStroke);
        m_strokeLayer = nullptr;
        emit strokeError(QStringLiteral("Could not commit stroke history."));
    } else {
        if (materialStroke && m_strokeLayer)
            m_strokeLayer->materialTiles().reclaimUnreferenced();
        m_strokeLayer = nullptr;
    }
    m_hasLastStrokeSample = false;
    refreshMaterialSimulation();
}

void CanvasViewport::recoverOpenStroke(bool commit)
{
    if (!m_stroke && !m_materialStroke) return;
    if (commit && m_hasLastStrokeSample) {
        input::PointerSample endS = m_lastStrokeSample;
        endS.phase = input::PointerPhase::Up;
        endStrokeSample(endS);
    } else {
        cancelStroke();
    }
}

bool CanvasViewport::beginStroke(qreal x, qreal y, qreal pressure, QObject* settings, const QColor& color)
{
    m_arbiter.markStrokeEndedExternally();
    auto* brush = qobject_cast<BrushSettings*>(settings);
    const QPointF docPt = viewportToDocument(x, y);
    input::PointerSample s;
    s.viewX = x;
    s.viewY = y;
    s.docX = docPt.x();
    s.docY = docPt.y();
    s.pressure = std::clamp(double(pressure), 0.0, 1.0);
    s.rawPressure = s.pressure;
    s.tipContact = true;
    return beginStrokeSample(s, brush, color, false);
}

void CanvasViewport::continueStroke(qreal x, qreal y, qreal pressure)
{
    const QPointF docPt = viewportToDocument(x, y);
    input::PointerSample s;
    s.viewX = x;
    s.viewY = y;
    s.docX = docPt.x();
    s.docY = docPt.y();
    s.pressure = std::clamp(double(pressure), 0.0, 1.0);
    s.rawPressure = s.pressure;
    s.tipContact = true;
    continueStrokeSample(s);
}

void CanvasViewport::endStroke(qreal x, qreal y, qreal pressure)
{
    const QPointF docPt = viewportToDocument(x, y);
    input::PointerSample s;
    s.viewX = x;
    s.viewY = y;
    s.docX = docPt.x();
    s.docY = docPt.y();
    s.pressure = std::clamp(double(pressure), 0.0, 1.0);
    s.rawPressure = s.pressure;
    s.tipContact = false;
    endStrokeSample(s);
}

void CanvasViewport::clearStrokeObjects()
{
    if (m_history && m_history->strokeActive()) m_history->cancelStroke();
    m_stroke.reset();
    m_materialStroke.reset();
    m_strokeLayer = nullptr;
    m_hasLastStrokeSample = false;
}

void CanvasViewport::cancelPointerGesture()
{
    m_arbiter.handleFocusLost(); // clear proximity and button state as well as the stroke
    cancelStroke();
    m_touchNavActive = false;
    m_touchAnchors = {};
    m_barrelPanActive = false;
    m_barrelEyedropperActive = false;
}

void CanvasViewport::cancelStroke()
{
    clearStrokeObjects();
    m_arbiter.markStrokeEndedExternally();
}

void CanvasViewport::processArbiterResult(const input::ProcessResult& res)
{
    if (res.decision != input::ArbiterDecision::Accept) return;

    const input::PointerSample& sample = res.sample;
    if (sample.phase == input::PointerPhase::Leave) {
        clearCursorState();
    } else {
        updateCursorState(sample, true);
    }

    if (res.shouldCancelPreviousStroke) {
        m_barrelPanActive = false;
        m_barrelEyedropperActive = false;
        cancelStroke();
        return;
    }

    if (res.shouldEndPreviousStroke) {
        recoverOpenStroke(true);
    }

    // Handle triggered barrel actions
    if (res.triggeredBarrelAction != input::BarrelAction::None) {
        switch (res.triggeredBarrelAction) {
        case input::BarrelAction::MiddlePan:
            m_barrelPanActive = true;
            m_lastPanPos = QPointF(sample.viewX, sample.viewY);
            break;
        case input::BarrelAction::Eyedropper: {
            m_barrelEyedropperActive = true;
            const QVariant picked = colorAt(sample.viewX, sample.viewY);
            if (picked.isValid()) emit eyedropperPicked(picked.value<QColor>());
            break;
        }
        case input::BarrelAction::Undo:
            if (!m_stroke && !m_materialStroke && m_history && m_history->canUndo()) {
                m_history->undo();
            }
            emit barrelActionRequested(QStringLiteral("undo"));
            break;
        case input::BarrelAction::RightClick:
            emit barrelActionRequested(QStringLiteral("right_click"));
            break;
        case input::BarrelAction::EraserToggle:
        case input::BarrelAction::None:
            break;
        }
    }

    if (m_barrelPanActive) {
        const QPointF nowPos(sample.viewX, sample.viewY);
        const QPointF delta = nowPos - m_lastPanPos;
        m_lastPanPos = nowPos;
        if (sample.phase == input::PointerPhase::Move && !delta.isNull()) {
            panBy(delta.x(), delta.y());
        }
        if ((sample.buttons & (input::SecondaryButton | input::MiddleButton)) == 0 ||
            sample.phase == input::PointerPhase::Up || sample.phase == input::PointerPhase::Leave) {
            m_barrelPanActive = false;
        }
        if (!res.shouldBeginStroke && !res.shouldExtendStroke && !res.shouldEndStroke) return;
    }

    if (m_barrelEyedropperActive) {
        if (sample.phase == input::PointerPhase::Move) {
            const QVariant picked = colorAt(sample.viewX, sample.viewY);
            if (picked.isValid()) emit eyedropperPicked(picked.value<QColor>());
        }
        if ((sample.buttons & (input::SecondaryButton | input::MiddleButton)) == 0 ||
            sample.phase == input::PointerPhase::Up || sample.phase == input::PointerPhase::Leave) {
            m_barrelEyedropperActive = false;
        }
        if (!res.shouldBeginStroke && !res.shouldExtendStroke && !res.shouldEndStroke) return;
    }

    if (m_activeTool == QStringLiteral("transform") && m_transform) {
        handleTransformPointer(sample);
        return;
    }

    if (res.shouldBeginStroke) {
        if (m_document && m_brushSettings && activeToolIsPaintable()) {
            if (!activeToolUsesStrokeEngine()) {
                handleInteractiveToolSample(sample);
                return;
            }
            if (isBoundaryEraserActive() &&
                (!m_hasProtectedRegion || (QGuiApplication::keyboardModifiers() & Qt::AltModifier))) {
                m_arbiter.markStrokeEndedExternally();
                sampleProtectedRegionAt(sample.docX, sample.docY);
                return;
            }
            if (!beginStrokeSample(sample, m_brushSettings.data(), m_brushColor, sample.eraserActive)) {
                m_arbiter.markStrokeEndedExternally();
            }
        } else {
            m_arbiter.markStrokeEndedExternally();
        }
    } else if (res.shouldExtendStroke) {
        if (!activeToolUsesStrokeEngine()) {
            handleInteractiveToolSample(sample);
            return;
        }
        if (m_stroke || m_materialStroke) {
            continueStrokeSample(sample);
        }
    } else if (res.shouldEndStroke) {
        if (!activeToolUsesStrokeEngine()) {
            handleInteractiveToolSample(sample);
            return;
        }
        if (m_stroke || m_materialStroke) {
            endStrokeSample(sample);
        }
    } else if (sample.phase == input::PointerPhase::Hover && !activeToolUsesStrokeEngine()) {
        if (m_lassoPolygonalActive || m_curveBendStage) {
            handleInteractiveToolSample(sample);
        }
    }
}

void CanvasViewport::injectRawPointerEvent(const input::RawPointerEvent& raw)
{
    const QPointF docPt = viewportToDocument(raw.viewX, raw.viewY);
    const auto res = m_arbiter.process(raw, docPt.x(), docPt.y());
    processArbiterResult(res);
}

void CanvasViewport::handleTabletEvent(QTabletEvent* e)
{
    if (!e) return;
#if defined(Q_OS_ANDROID) && defined(KOMAPAINT_ANDROID_HISTORY_INPUT)
    // The paired Android plugin encodes ACTION_CANCEL in z on the Qt release.
    // Qt still sees a release and clears its grab; the stroke must roll back.
    if (e->type() == QEvent::TabletRelease && e->z() == -1) {
        if (m_arbiter.strokeActive() &&
            (m_arbiter.activePointerType() == input::PointerType::Pen ||
             m_arbiter.activePointerType() == input::PointerType::Eraser))
            cancelPointerGesture();
        e->accept();
        return;
    }
#endif
    if (!activeToolIsPaintable() &&
        e->type() != QEvent::TabletEnterProximity &&
        e->type() != QEvent::TabletLeaveProximity) {
        e->ignore();
        return;
    }
    const auto raw = input::QtPointerAdapter::fromTabletEvent(e);
    if (e->type() == QEvent::TabletEnterProximity || e->type() == QEvent::TabletLeaveProximity) {
        m_arbiter.setProximity(raw.deviceId, e->type() == QEvent::TabletEnterProximity,
                               raw.backend, raw.timestampNs);
    }
    const QPointF docPt = viewportToDocument(raw.viewX, raw.viewY);
    const auto res = m_arbiter.process(raw, docPt.x(), docPt.y());
#if defined(KOMAPAINT_ANDROID_INPUT_SELFTEST)
    emit androidTabletSampleProcessed(res.sample.timestampNs, int(res.decision));
#endif
    if (res.decision == input::ArbiterDecision::Accept) {
        e->accept();
        processArbiterResult(res);
    } else {
        e->accept(); // still consume duplicate protocol so Qt won't synthesize mouse
    }
}

bool CanvasViewport::event(QEvent* e)
{
    if (!e) return false;
    switch (e->type()) {
    case QEvent::TabletPress:
    case QEvent::TabletMove:
    case QEvent::TabletRelease:
    case QEvent::TabletEnterProximity:
    case QEvent::TabletLeaveProximity:
        handleTabletEvent(static_cast<QTabletEvent*>(e));
        return e->isAccepted();
    default:
        break;
    }
    return QQuickPaintedItem::event(e);
}

void CanvasViewport::mousePressEvent(QMouseEvent* e)
{
    if (!e) return;
    if (e->button() == Qt::RightButton && activeToolIsPaintable()) {
        const auto raw = input::QtPointerAdapter::fromMouseEvent(e, input::PointerPhase::Hover);
        if (!raw.synthesizedMouse && !m_arbiter.stylusRecentlyActive(raw.timestampNs)) {
            emit barrelActionRequested(QStringLiteral("right_click"));
        }
        e->accept();
        return;
    }
    if (e->button() != Qt::LeftButton || !activeToolIsPaintable()) {
        e->ignore();
        return;
    }
    const auto raw = input::QtPointerAdapter::fromMouseEvent(e, input::PointerPhase::Down);
    const QPointF docPt = viewportToDocument(raw.viewX, raw.viewY);
    const auto res = m_arbiter.process(raw, docPt.x(), docPt.y());
    e->accept();
    processArbiterResult(res);
}

void CanvasViewport::mouseMoveEvent(QMouseEvent* e)
{
    if (!e) return;
    if (!activeToolIsPaintable() && !m_stroke && !m_materialStroke) {
        e->ignore();
        return;
    }
    const auto raw = input::QtPointerAdapter::fromMouseEvent(e, input::PointerPhase::Move);
    const QPointF docPt = viewportToDocument(raw.viewX, raw.viewY);
    const auto res = m_arbiter.process(raw, docPt.x(), docPt.y());
    e->accept();
    processArbiterResult(res);
}

void CanvasViewport::mouseReleaseEvent(QMouseEvent* e)
{
    if (!e) return;
    if (e->button() != Qt::LeftButton && !m_stroke && !m_materialStroke) {
        e->ignore();
        return;
    }
    const auto raw = input::QtPointerAdapter::fromMouseEvent(e, input::PointerPhase::Up);
    const QPointF docPt = viewportToDocument(raw.viewX, raw.viewY);
    const auto res = m_arbiter.process(raw, docPt.x(), docPt.y());
    e->accept();
    processArbiterResult(res);
}

void CanvasViewport::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (!e) return;
    if (m_activeTool == QStringLiteral("lasso") && m_lassoPolygonalActive) {
        finalizePolygonLasso();
        e->accept();
        return;
    }
    QQuickPaintedItem::mouseDoubleClickEvent(e);
}

void CanvasViewport::mouseUngrabEvent()
{
#if defined(Q_OS_ANDROID) && defined(KOMAPAINT_ANDROID_HISTORY_INPUT)
    if (m_arbiter.strokeActive() && m_arbiter.activePointerType() != input::PointerType::Mouse)
        return;
#endif
    if (m_arbiter.handleFocusLost()) {
        recoverOpenStroke(true);
    }
}

void CanvasViewport::hoverEnterEvent(QHoverEvent* e)
{
    if (!e) return;
    const auto raw = input::QtPointerAdapter::fromHoverEvent(e, input::PointerPhase::Enter);
    const QPointF docPt = viewportToDocument(raw.viewX, raw.viewY);
    const auto res = m_arbiter.process(raw, docPt.x(), docPt.y());
    if (res.decision == input::ArbiterDecision::Accept) updateCursorState(res.sample, true);
    e->accept();
}

void CanvasViewport::hoverMoveEvent(QHoverEvent* e)
{
    if (!e) return;
    const auto raw = input::QtPointerAdapter::fromHoverEvent(e, input::PointerPhase::Hover);
    const QPointF docPt = viewportToDocument(raw.viewX, raw.viewY);
    const auto res = m_arbiter.process(raw, docPt.x(), docPt.y());
    if (m_activeTool == QStringLiteral("transform") && m_transform) {
        updateTransformCursor(docPt, &res.sample);
        e->accept();
        return;
    }
    if (res.decision == input::ArbiterDecision::Accept) {
        updateCursorState(res.sample, true);
        if (m_lassoPolygonalActive || m_curveBendStage) {
            handleInteractiveToolSample(res.sample);
        }
    }
    e->accept();
}

void CanvasViewport::hoverLeaveEvent(QHoverEvent* e)
{
    if (!e) return;
    const auto raw = input::QtPointerAdapter::fromHoverEvent(e, input::PointerPhase::Leave);
    const QPointF docPt = viewportToDocument(raw.viewX, raw.viewY);
    m_arbiter.process(raw, docPt.x(), docPt.y());
    clearCursorState();
    if (m_transformHover != transform::Handle::None) {
        m_transformHover = transform::Handle::None;
        update();
    }
    if (m_activeTool == QStringLiteral("transform")) unsetCursor();
    e->accept();
}

void CanvasViewport::handleTouchNavigation(const QTouchEvent* e)
{
    if (!e) return;
    const auto& pts = e->points();
    std::array<TouchAnchor, 8> nextAnchors{};
    int activeCount = 0;
    for (const QEventPoint& pt : pts) {
        if (pt.state() == QEventPoint::State::Released) continue;
        if (activeCount < 8) {
            nextAnchors[static_cast<std::size_t>(activeCount++)] = {true, pt.id(), pt.position()};
        }
    }

    if (activeCount >= 2) {
        // A second finger always means navigation; never leave a transform drag
        // latched while the view is being panned or pinched.
        if (m_transformDragging) {
            m_transformDragging = false;
            m_transformDragHandle = transform::Handle::None;
        }
        // Match first two active anchors with previous frame for pan + pinch + rotate.
        const TouchAnchor& aNow = nextAnchors[0];
        const TouchAnchor& bNow = nextAnchors[1];
        const TouchAnchor* aPrev = nullptr;
        const TouchAnchor* bPrev = nullptr;
        for (const auto& prev : m_touchAnchors) {
            if (!prev.active) continue;
            if (prev.id == aNow.id) aPrev = &prev;
            else if (prev.id == bNow.id) bPrev = &prev;
        }
        if (aPrev && bPrev) {
            const QPointF prevCenter = (aPrev->pos + bPrev->pos) * 0.5;
            const QPointF nowCenter = (aNow.pos + bNow.pos) * 0.5;
            const QPointF panDelta = nowCenter - prevCenter;
            if (!panDelta.isNull()) panBy(panDelta.x(), panDelta.y());

            const QPointF prevVec = bPrev->pos - aPrev->pos;
            const QPointF nowVec = bNow.pos - aNow.pos;
            const qreal prevDist = std::hypot(prevVec.x(), prevVec.y());
            const qreal nowDist = std::hypot(nowVec.x(), nowVec.y());
            const bool allowPinch = !m_inputSettings || m_inputSettings->touchPinchZoom();
            if (allowPinch && prevDist > 4.0 && nowDist > 4.0) {
                const qreal ratio = nowDist / prevDist;
                if (std::abs(ratio - 1.0) > 0.001) {
                    zoomAt(nowCenter.x(), nowCenter.y(), ratio);
                }
            }
            const bool allowRot = !m_inputSettings || m_inputSettings->touchRotate();
            if (allowRot && prevDist > 8.0 && nowDist > 8.0) {
                const qreal a0 = std::atan2(prevVec.y(), prevVec.x());
                const qreal a1 = std::atan2(nowVec.y(), nowVec.x());
                qreal dRad = a1 - a0;
                while (dRad > kPi) dRad -= 2.0 * kPi;
                while (dRad < -kPi) dRad += 2.0 * kPi;
                const qreal dDeg = dRad * (180.0 / kPi);
                if (std::abs(dDeg) > 0.05) {
                    setViewRotation(m_viewRotation + dDeg);
                }
            }
        }
        m_touchNavActive = true;
    } else if (activeCount == 1 &&
               m_arbiter.config().touchMode == input::TouchCanvasMode::StylusOnlyWithFingerNavigation) {
        const TouchAnchor& now = nextAnchors[0];
        for (const auto& prev : m_touchAnchors) {
            if (prev.active && prev.id == now.id) {
                const QPointF delta = now.pos - prev.pos;
                if (!delta.isNull()) panBy(delta.x(), delta.y());
                break;
            }
        }
        m_touchNavActive = true;
    } else {
        m_touchNavActive = false;
    }

    m_touchAnchors = nextAnchors;
}

void CanvasViewport::keyPressEvent(QKeyEvent* e)
{
    if (!e) return;
    if (m_transform && m_transform->isActive() && m_activeTool == QStringLiteral("transform")) {
        if (e->key() == Qt::Key_Escape) {
            cancelTransform();
            e->accept();
            return;
        }
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
            commitTransform();
            e->accept();
            return;
        }
    }
    QQuickPaintedItem::keyPressEvent(e);
}

void CanvasViewport::touchEvent(QTouchEvent* e)
{
    if (!e) return;
    // TouchCancel commonly carries no points. Do not leave a finger stroke or
    // navigation grab latched just because there is no sample to adapt. A
    // separate active pen must not be cancelled by an unrelated finger.
    if (e->type() == QEvent::TouchCancel) {
        m_touchNavActive = false;
        m_touchAnchors = {};
        if (m_arbiter.strokeActive() && m_arbiter.activePointerType() == input::PointerType::Touch)
            cancelStroke();
        e->accept();
        return;
    }
    // A separate finger must never end, navigate over, or commit an active
    // pen gesture, even if palm rejection is disabled. Qt still receives and
    // tracks the touch lifecycle; we just consume it until the pen finishes.
    if (m_arbiter.strokeActive() &&
        (m_arbiter.activePointerType() == input::PointerType::Pen ||
         m_arbiter.activePointerType() == input::PointerType::Eraser)) {
        for (qsizetype i = 0; i < e->pointCount(); ++i) e->point(i).setAccepted(true);
        e->accept();
        return;
    }
    input::QtPointerAdapter::fromTouchEvent(e, m_touchScratch);
    if (m_touchScratch.empty()) {
        e->ignore();
        return;
    }

    // Check whether an active stylus is riding through QTouchEvent (e.g. Android active stylus).
    bool hasStylusPoint = false;
    for (const auto& r : m_touchScratch) {
        if (r.pointerType == input::PointerType::Pen || r.pointerType == input::PointerType::Eraser) {
            hasStylusPoint = true;
            break;
        }
    }

    if (hasStylusPoint) {
        for (const auto& r : m_touchScratch) {
            if (r.pointerType == input::PointerType::Pen || r.pointerType == input::PointerType::Eraser) {
                injectRawPointerEvent(r);
            }
        }
        for (qsizetype i = 0; i < e->pointCount(); ++i) {
            e->point(i).setAccepted(true);
        }
        e->accept();
        return;
    }

    if (m_arbiter.config().touchMode == input::TouchCanvasMode::StylusOnlyDisableTouch) {
        e->ignore();
        return;
    }

    if (m_arbiter.config().palmRejection && m_arbiter.stylusRecentlyActive(m_touchScratch.front().timestampNs)) {
        m_arbiter.process(m_touchScratch.front(), 0.0, 0.0); // records palm rejection telemetry
        e->ignore();
        return;
    }

    // One finger on the transform tool manipulates the box; two fingers always
    // navigate. This keeps the default "finger = navigation" mode intact for
    // painting tools without making transform impossible on a tablet.
    if (m_activeTool == QStringLiteral("transform") && m_touchScratch.size() == 1) {
        const auto& raw = m_touchScratch.front();
        const QPointF docPt = viewportToDocument(raw.viewX, raw.viewY);
        const auto res = m_arbiter.process(raw, docPt.x(), docPt.y());
        processArbiterResult(res);
        for (qsizetype i = 0; i < e->pointCount(); ++i) e->point(i).setAccepted(true);
        e->accept();
        return;
    }

    if (m_touchScratch.size() >= 2 ||
        m_arbiter.config().touchMode == input::TouchCanvasMode::StylusOnlyWithFingerNavigation) {
        if (m_stroke || m_materialStroke) {
            recoverOpenStroke(false);
        }
        handleTouchNavigation(e);
        for (qsizetype i = 0; i < e->pointCount(); ++i) {
            e->point(i).setAccepted(true);
        }
        e->accept();
        return;
    }

    // Single-finger painting when AllowAll mode is enabled.
    const auto& raw = m_touchScratch.front();
    const QPointF docPt = viewportToDocument(raw.viewX, raw.viewY);
    const auto res = m_arbiter.process(raw, docPt.x(), docPt.y());
    processArbiterResult(res);
    for (qsizetype i = 0; i < e->pointCount(); ++i) {
        e->point(i).setAccepted(true);
    }
    e->accept();
}

void CanvasViewport::touchUngrabEvent()
{
    m_touchNavActive = false;
    m_touchAnchors = {};
    if (m_arbiter.strokeActive() && m_arbiter.activePointerType() == input::PointerType::Touch)
        cancelStroke();
}

QVariant CanvasViewport::colorAt(qreal x, qreal y) const
{
    if (!m_document) return {};
    const QPointF point = viewportToDocument(x, y);
    if (!std::isfinite(point.x()) || !std::isfinite(point.y())) return {};
    if (point.x() < 0 || point.y() < 0 || point.x() >= m_document->width() || point.y() >= m_document->height()) return {};
    const auto list = layers();
    if (list.empty()) return {};
    const auto& geometry = list.front().store->geometry();
    const auto address = geometry.address({static_cast<std::int64_t>(std::floor(point.x())),
                                           static_cast<std::int64_t>(std::floor(point.y()))});
    if (!address) return {};
    const auto background = m_document->hasTransparentBackground() ? 0U : m_document->backgroundColor().rgba();
    std::vector<std::vector<std::uint32_t>> scratchBuffers;
    std::vector<std::span<const std::uint32_t>> overrides;
    if (!prepareMaterialRenderLayers(list, address->tile, m_document->surfaceProfile(), scratchBuffers, overrides))
        return {};
    std::vector<std::uint32_t> pixels;
    std::int64_t tileWidth = 0;
    std::int64_t tileHeight = 0;
    if (!CpuTileCompositor::composeInto(geometry, address->tile, list, background, overrides,
                                        pixels, tileWidth, tileHeight))
        return {};
    const auto index = static_cast<std::size_t>(address->local.y) * static_cast<std::size_t>(tileWidth)
                     + static_cast<std::size_t>(address->local.x);
    if (index >= pixels.size()) return {};
    const std::uint32_t pixel = pixels[index];   // premultiplied ARGB
    const unsigned alpha = (pixel >> 24) & 255U;
    if (alpha == 0) return {};
    auto channel = [&](unsigned shift) { return static_cast<int>(std::min(255U, (((pixel >> shift) & 255U) * 255U + alpha / 2) / alpha)); };
    return QColor(channel(16), channel(8), channel(0));
}

void CanvasViewport::paint(QPainter* painter)
{
    {
        QMutexLocker lock(&m_frameMutex);
        painter->drawImage(QPointF(0, 0), m_frame);
    }
    paintOverlays(painter);
}

QImage CanvasViewport::frameSnapshot() const { QMutexLocker lock(&m_frameMutex); return m_frame; }

void CanvasViewport::refreshNow()
{
    m_scheduled = false;
    QRectF dirty = m_pending;
    m_pending = {};
    const QSize logicalSize(qCeil(width()), qCeil(height()));
    if (logicalSize.width() <= 0 || logicalSize.height() <= 0) return;
    constexpr qint64 maxFramePixels = 32LL * 1024 * 1024;
    if (static_cast<qint64>(logicalSize.width()) * logicalSize.height() > maxFramePixels) {
        qWarning("Canvas viewport too large to allocate safely"); return;
    }
    // This is a viewport-sized frame, not a supersampled canvas or artwork.
    // The default logical-pixel frame remains the rollback route. If the
    // native-size frame exceeds the existing allocation guard, retain the
    // logical frame rather than failing or discarding any artwork.
    qreal frameDpr = 1.0;
    if (qEnvironmentVariableIntValue("KOMAPAINT_NATIVE_DPR_FRAME") == 1 && window()) {
        const qreal requested = window()->effectiveDevicePixelRatio();
        if (std::isfinite(requested) && requested > 1.0 &&
            width() * requested <= maxFramePixels && height() * requested <= maxFramePixels &&
            std::ceil(width() * requested) * std::ceil(height() * requested) <= maxFramePixels)
            frameDpr = requested;
    }
    QSize frameSize(qCeil(width() * frameDpr), qCeil(height() * frameDpr));
    try {
        QMutexLocker lock(&m_frameMutex);
        if (m_frame.size() != frameSize || m_frame.devicePixelRatio() != frameDpr) {
            QImage next(frameSize, QImage::Format_ARGB32_Premultiplied);
            if (next.isNull() && frameDpr != 1.0) {
                frameDpr = 1.0;
                frameSize = logicalSize;
                next = QImage(frameSize, QImage::Format_ARGB32_Premultiplied);
            }
            if (next.isNull()) { qWarning("Canvas viewport allocation failed"); return; }
            next.setDevicePixelRatio(frameDpr);
            m_frame = std::move(next);
            dirty = QRectF(0, 0, width(), height());
        }
        if (dirty.isEmpty()) return;
        if (m_document && !m_originInitialized) {
            m_origin = QPointF((width() - m_document->width() * m_zoom / 100) / 2,
                               (height() - m_document->height() * m_zoom / 100) / 2);
            m_originInitialized = true;
            dirty = QRectF(0, 0, width(), height());
            QMetaObject::invokeMethod(this, &CanvasViewport::viewChanged, Qt::QueuedConnection);
        }
        QPainter painter(&m_frame);
        painter.setClipRect(dirty);
        painter.fillRect(dirty, m_deskColour);
        if (m_document) {
            auto list = layers();
            const auto background = m_document->hasTransparentBackground() ? 0U : m_document->backgroundColor().rgba();
            auto plan = m_invalidation.prepare(list, background);
            if (plan.invalidateAll) clearCache();
            if (!m_invalidation.accept(plan, list, background)) return;
            for (const auto& tile : plan.tiles) {
                eraseCacheTile(tile);
            }
            const qreal scale = m_zoom / 100;
            painter.save();
            if (m_viewRotation != 0.0) {
                const QPointF center(width() / 2, height() / 2);
                painter.translate(center);
                painter.rotate(m_viewRotation);
                painter.translate(-center);
                painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            }
            painter.translate(m_origin);
            painter.scale(scale, scale);
            const QRectF documentRect(0, 0, m_document->width(), m_document->height());
            painter.setClipRect(documentRect, Qt::IntersectClip);
            if (m_checkerBrush.style() == Qt::NoBrush
                || m_cachedCheckerLight != m_checkerLight
                || m_cachedCheckerDark != m_checkerDark) {
                QImage checks(16, 16, QImage::Format_RGB32);
                checks.fill(m_checkerLight);
                { QPainter cp(&checks); cp.fillRect(0, 0, 8, 8, m_checkerDark); cp.fillRect(8, 8, 8, 8, m_checkerDark); }
                m_checkerBrush = QBrush(checks);
                m_cachedCheckerLight = m_checkerLight;
                m_cachedCheckerDark = m_checkerDark;
            }
            painter.fillRect(documentRect, m_checkerBrush);
            if (!list.empty()) {
                const auto& geometry = list.front().store->geometry();
                const QPointF c0 = viewportToDocument(dirty.left(), dirty.top());
                const QPointF c1 = viewportToDocument(dirty.right(), dirty.top());
                const QPointF c2 = viewportToDocument(dirty.left(), dirty.bottom());
                const QPointF c3 = viewportToDocument(dirty.right(), dirty.bottom());
                const qreal minDocX = std::min({c0.x(), c1.x(), c2.x(), c3.x()});
                const qreal maxDocX = std::max({c0.x(), c1.x(), c2.x(), c3.x()});
                const qreal minDocY = std::min({c0.y(), c1.y(), c2.y(), c3.y()});
                const qreal maxDocY = std::max({c0.y(), c1.y(), c2.y(), c3.y()});
                TileRect requested{
                    static_cast<std::int64_t>(std::floor(qBound<qreal>(0, minDocX, m_document->width()))),
                    static_cast<std::int64_t>(std::floor(qBound<qreal>(0, minDocY, m_document->height()))),
                    static_cast<std::int64_t>(std::ceil(qBound<qreal>(0, maxDocX, m_document->width()))),
                    static_cast<std::int64_t>(std::ceil(qBound<qreal>(0, maxDocY, m_document->height())))
                };
                auto range = geometry.tilesForRect(requested);
                if (range) {
                    for (auto y = range->first.y; y <= range->last.y; ++y) {
                        for (auto x = range->first.x; x <= range->last.x; ++x) {
                            TilePoint tile{x, y};
                            QImage image = composedTile(tile, list, background);
                            if (image.isNull()) { qWarning("Canvas tile composition failed"); continue; }
                            auto bounds = geometry.tileBounds(tile);
                            painter.drawImage(QPointF(bounds->left, bounds->top), image);
                            if (plan.tiles.find(tile) != plan.tiles.end() && !m_invalidation.acknowledge(plan, tile, list, background)) {
                                qWarning("Canvas tile changed before acknowledgment");
                                eraseCacheTile(tile);
                            }
                        }
                    }
                }
            }
            painter.restore();

            // ---- Off-canvas artwork -------------------------------------
            // Imported or transformed pixels may live in the per-layer storage
            // beyond the document rectangle. They are shown over the desk, but
            // the checkerboard and the document background stay inside the
            // canvas. The canvas boundary is drawn last and never moves: the
            // document size is not silently enlarged.
            const TileRect storage = m_document->layers()->storageBounds();
            const QRectF documentBounds(0, 0, m_document->width(), m_document->height());
            const bool hasOverflow = storage.left < 0 || storage.top < 0
                                  || storage.right > m_document->width()
                                  || storage.bottom > m_document->height();
            if (hasOverflow && !list.empty()) {
                const QRectF storageRect(storage.left, storage.top, storage.width(), storage.height());
                QRectF storageDirty = dirty;
                const auto& compositeGeometry = list.front().store->geometry();
                painter.save();
                if (m_viewRotation != 0.0) {
                    const QPointF centre(width() / 2, height() / 2);
                    painter.translate(centre);
                    painter.rotate(m_viewRotation);
                    painter.translate(-centre);
                    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
                }
                painter.translate(m_origin);
                painter.scale(scale, scale);
                painter.setClipRect(storageRect, Qt::IntersectClip);
                const QRegion outside = QRegion(storageRect.toAlignedRect())
                                      - QRegion(documentBounds.toAlignedRect());
                painter.setClipRegion(outside, Qt::IntersectClip);

                const QPointF s0 = viewportToDocument(storageDirty.left(), storageDirty.top());
                const QPointF s1 = viewportToDocument(storageDirty.right(), storageDirty.top());
                const QPointF s2 = viewportToDocument(storageDirty.left(), storageDirty.bottom());
                const QPointF s3 = viewportToDocument(storageDirty.right(), storageDirty.bottom());
                const double minDocX = std::min({s0.x(), s1.x(), s2.x(), s3.x()});
                const double maxDocX = std::max({s0.x(), s1.x(), s2.x(), s3.x()});
                const double minDocY = std::min({s0.y(), s1.y(), s2.y(), s3.y()});
                const double maxDocY = std::max({s0.y(), s1.y(), s2.y(), s3.y()});
                TileRect requested{
                    static_cast<std::int64_t>(std::floor(qBound<qreal>(storage.left, minDocX, storage.right))),
                    static_cast<std::int64_t>(std::floor(qBound<qreal>(storage.top, minDocY, storage.bottom))),
                    static_cast<std::int64_t>(std::ceil(qBound<qreal>(storage.left, maxDocX, storage.right))),
                    static_cast<std::int64_t>(std::ceil(qBound<qreal>(storage.top, maxDocY, storage.bottom)))
                };
                auto overflowRange = compositeGeometry.tilesForRect(requested);
                if (overflowRange) {
                    for (auto ty = overflowRange->first.y; ty <= overflowRange->last.y; ++ty) {
                        for (auto tx = overflowRange->first.x; tx <= overflowRange->last.x; ++tx) {
                            const TilePoint tile{tx, ty};
                            const auto bounds = compositeGeometry.tileBounds(tile);
                            if (!bounds) continue;
                            // Compose with a transparent background so only
                            // artwork, never the document colour, appears on
                            // the desk. The clip selects the part outside the
                            // canvas for tiles straddling the edge.
                            auto composed = CpuTileCompositor::compose(compositeGeometry, tile, list, 0U);
                            if (!composed) continue;
                            QImage image(static_cast<int>(composed->width), static_cast<int>(composed->height),
                                         QImage::Format_ARGB32_Premultiplied);
                            if (image.isNull()) continue;
                            const std::size_t rowBytes = static_cast<std::size_t>(image.width()) * sizeof(std::uint32_t);
                            for (int row = 0; row < image.height(); ++row)
                                std::memcpy(image.scanLine(row),
                                            composed->pixels.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(image.width()),
                                            rowBytes);
                            painter.drawImage(QPointF(bounds->left, bounds->top), image);
                            ++m_compositeCount;
                        }
                    }
                }
                painter.restore();
            }

            // Canvas boundary, drawn in view space so it stays 1 px. It is
            // always visible, whether or not artwork extends beyond it, so
            // the document edge never becomes ambiguous while panning.
            const QPointF topLeft = documentToViewport(0, 0);
            const QPointF bottomRight = documentToViewport(m_document->width(), m_document->height());
            // Sit just outside the document so the outline never paints over
            // the outermost row/column of artwork.
            const QRectF viewRect = QRectF(topLeft, bottomRight).normalized().adjusted(-1.0, -1.0, 1.0, 1.0);
            QPen boundaryUnder(QColor(16, 18, 22, 140), 2.0);
            boundaryUnder.setCosmetic(true);
            painter.setPen(boundaryUnder);
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(viewRect);
            QPen boundary(QColor(226, 229, 233, 190), 1.0);
            boundary.setCosmetic(true);
            painter.setPen(boundary);
            painter.drawRect(viewRect);

        }
        painter.end();
    } catch (const std::bad_alloc&) { qWarning("Canvas viewport allocation failed"); return; }
    update(dirty.toAlignedRect());
}

bool CanvasViewport::activeToolUsesStrokeEngine() const
{
    return m_activeTool == QStringLiteral("pen")
        || m_activeTool == QStringLiteral("pencil")
        || m_activeTool == QStringLiteral("brush")
        || m_activeTool == QStringLiteral("airbrush")
        || m_activeTool == QStringLiteral("eraser")
        || m_activeTool == QStringLiteral("smudge");
}

bool CanvasViewport::isBoundaryEraserActive() const
{
    return m_activeTool == QStringLiteral("eraser")
        && m_toolSettings
        && m_toolSettings->executableTool() == QStringLiteral("boundary_eraser");
}

QPointF CanvasViewport::textInputViewPos() const
{
    return documentToViewport(m_textInputDocPos.x(), m_textInputDocPos.y());
}

namespace {

QImage buildRegionOverlayImage(const region::RegionResult& res, QColor fillCol, QColor uncertainCol)
{
    if (res.empty()) return {};
    const int w = static_cast<int>(res.bounds.width);
    const int h = static_cast<int>(res.bounds.height);
    if (w <= 0 || h <= 0 || w * h > 4096 * 4096) return {};
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    for (int y = 0; y < h; ++y) {
        auto* row = reinterpret_cast<std::uint32_t*>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const std::size_t idx = static_cast<std::size_t>(y * w + x);
            const std::uint8_t cov = idx < res.coverage.size() ? res.coverage[idx] : 0;
            const std::uint8_t unc = idx < res.uncertainMask.size() ? res.uncertainMask[idx] : 0;
            if (unc > 0) {
                const unsigned a = static_cast<unsigned>(std::clamp((unc * uncertainCol.alpha()) / 255, 0, 255));
                const unsigned r = (uncertainCol.red() * a + 127) / 255;
                const unsigned g = (uncertainCol.green() * a + 127) / 255;
                const unsigned b = (uncertainCol.blue() * a + 127) / 255;
                row[x] = (a << 24) | (r << 16) | (g << 8) | b;
            } else if (cov > 0) {
                const unsigned a = static_cast<unsigned>(std::clamp((cov * fillCol.alpha()) / 255, 0, 255));
                const unsigned r = (fillCol.red() * a + 127) / 255;
                const unsigned g = (fillCol.green() * a + 127) / 255;
                const unsigned b = (fillCol.blue() * a + 127) / 255;
                row[x] = (a << 24) | (r << 16) | (g << 8) | b;
            }
        }
    }
    return img;
}

region::SelectionOp selectionOpFromToolSettings(const ToolSettings* ts)
{
    const QString op = ts ? ts->selectionOp() : QStringLiteral("replace");
    const auto mods = QGuiApplication::keyboardModifiers();
    if (mods & Qt::ShiftModifier) return region::SelectionOp::Add;
    if (mods & Qt::AltModifier) return region::SelectionOp::Subtract;
    if (op == QStringLiteral("add")) return region::SelectionOp::Add;
    if (op == QStringLiteral("subtract")) return region::SelectionOp::Subtract;
    if (op == QStringLiteral("intersect")) return region::SelectionOp::Intersect;
    return region::SelectionOp::Replace;
}

int referenceModeToInt(const ToolSettings* ts)
{
    if (!ts) return 1;
    const QString m = ts->referenceMode();
    if (m == QStringLiteral("current")) return 0;
    if (m == QStringLiteral("selected")) return 2;
    if (m == QStringLiteral("exclude")) return 3;
    return 1; // "visible"
}

} // namespace

bool CanvasViewport::applyFillAt(qreal docX, qreal docY)
{
    if (!m_document) return false;
    const std::int64_t sx = static_cast<std::int64_t>(std::floor(docX));
    const std::int64_t sy = static_cast<std::int64_t>(std::floor(docY));
    if (sx < 0 || sy < 0 || sx >= m_document->width() || sy >= m_document->height()) return false;

    const int refMode = referenceModeToInt(m_toolSettings.data());
    const auto refs = CanvasToolExecutor::buildReferenceSet(m_document.data(), refMode);
    const region::SelectionMask* sel = m_document->selection().hasSelection() ? &m_document->selection() : nullptr;

    const bool isSmart = m_toolSettings && m_toolSettings->executableTool() == QStringLiteral("smart_fill");
    region::RegionResult result;
    if (isSmart) {
        region::SmartFillParams sp;
        sp.tolerance = m_toolSettings ? m_toolSettings->tolerance() : 34;
        sp.boundarySensitivity = m_toolSettings ? m_toolSettings->boundarySensitivity() : 65;
        sp.gapTolerance = m_toolSettings ? m_toolSettings->gapClosing() : 10;
        sp.areaScaling = m_toolSettings ? m_toolSettings->areaScaling() : 1;
        sp.edgeQuality = m_toolSettings ? m_toolSettings->edgeQuality() : 85;
        sp.perceptualColor = !m_toolSettings || m_toolSettings->perceptualColor();
        sp.alphaAware = !m_toolSettings || m_toolSettings->alphaAware();
        sp.antialiasing = !m_toolSettings || m_toolSettings->antialiasing();
        sp.colorBleeding = !m_toolSettings || m_toolSettings->colorBleeding();
        sp.contiguous = !m_toolSettings || m_toolSettings->contiguous();
        result = m_regionEngine.computeSmartFill(refs, sx, sy, sp, sel);
    } else {
        region::FillParams fp;
        fp.tolerance = m_toolSettings ? m_toolSettings->tolerance() : 28;
        fp.perceptualColor = !m_toolSettings || m_toolSettings->perceptualColor();
        fp.alphaAware = !m_toolSettings || m_toolSettings->alphaAware();
        fp.gapClosing = m_toolSettings ? m_toolSettings->gapClosing() : 0;
        fp.areaScaling = m_toolSettings ? m_toolSettings->areaScaling() : 1;
        fp.antialiasing = !m_toolSettings || m_toolSettings->antialiasing();
        fp.colorBleeding = !m_toolSettings || m_toolSettings->colorBleeding();
        fp.contiguous = !m_toolSettings || m_toolSettings->contiguous();
        result = m_regionEngine.computeConventionalFill(refs, sx, sy, fp, sel);
    }

    if (result.empty()) return false;

    const bool preview = isSmart && m_toolSettings && m_toolSettings->previewBeforeCommit();
    if (preview) {
        m_pendingRegion = std::move(result);
        m_hasPendingRegion = true;
        const int pct = static_cast<int>(std::lround(m_pendingRegion.confidence * 100.0));
        if (m_pendingRegion.status == region::RegionStatus::AmbiguousLeak) {
            m_regionPreviewStatus = QStringLiteral("Ambiguous / open contour (%1%) — adjust gap or sensitivity").arg(pct);
        } else if (m_pendingRegion.status == region::RegionStatus::PartiallyEnclosed) {
            m_regionPreviewStatus = QStringLiteral("Partially enclosed (%1% · %2 gap px bridged)").arg(pct).arg(m_pendingRegion.uncertainPixels);
        } else {
            m_regionPreviewStatus = QStringLiteral("Enclosed region (%1%)").arg(pct);
        }
        m_pendingRegionOverlay = buildRegionOverlayImage(
            m_pendingRegion,
            QColor(m_brushColor.red(), m_brushColor.green(), m_brushColor.blue(), 130),
            QColor(245, 166, 35, 220));
        emit regionPreviewChanged();
        update();
        return true;
    }

    QString err;
    if (!CanvasToolExecutor::applyRegionFill(m_document.data(), m_history.data(),
                                             m_brushSettings.data(), m_brushColor, result, &err)) {
        if (!err.isEmpty()) emit strokeError(err);
        return false;
    }
    return true;
}

bool CanvasViewport::commitPendingRegionFill()
{
    if (!m_hasPendingRegion || !m_document) return false;
    QString err;
    const bool ok = CanvasToolExecutor::applyRegionFill(
        m_document.data(), m_history.data(), m_brushSettings.data(), m_brushColor, m_pendingRegion, &err);
    if (!ok && !err.isEmpty()) emit strokeError(err);
    cancelPendingRegionFill();
    return ok;
}

void CanvasViewport::cancelPendingRegionFill()
{
    if (!m_hasPendingRegion && m_pendingRegionOverlay.isNull()) return;
    m_hasPendingRegion = false;
    m_pendingRegion = {};
    m_regionPreviewStatus.clear();
    m_pendingRegionOverlay = {};
    emit regionPreviewChanged();
    update();
}

bool CanvasViewport::applyMagicWandAt(qreal docX, qreal docY, int opOverride)
{
    if (!m_document) return false;
    const std::int64_t sx = static_cast<std::int64_t>(std::floor(docX));
    const std::int64_t sy = static_cast<std::int64_t>(std::floor(docY));
    if (sx < 0 || sy < 0 || sx >= m_document->width() || sy >= m_document->height()) return false;

    const int refMode = referenceModeToInt(m_toolSettings.data());
    const auto refs = CanvasToolExecutor::buildReferenceSet(m_document.data(), refMode);

    region::MagicWandParams wp;
    wp.tolerance = m_toolSettings ? m_toolSettings->tolerance() : 26;
    wp.perceptualColor = !m_toolSettings || m_toolSettings->perceptualColor();
    wp.alphaAware = !m_toolSettings || m_toolSettings->alphaAware();
    wp.gapClosing = m_toolSettings ? m_toolSettings->gapClosing() : 0;
    wp.boundarySensitivity = m_toolSettings ? m_toolSettings->boundarySensitivity() : 65;
    wp.areaScaling = m_toolSettings ? m_toolSettings->areaScaling() : 0;
    wp.feather = m_toolSettings ? m_toolSettings->feather() : 0;
    wp.antialiasing = !m_toolSettings || m_toolSettings->antialiasing();
    wp.contiguous = !m_toolSettings || m_toolSettings->contiguous();

    const region::RegionResult res = m_regionEngine.computeMagicWand(refs, sx, sy, wp, nullptr);
    const auto op = (opOverride >= 0 && opOverride <= 3)
        ? static_cast<region::SelectionOp>(opOverride)
        : selectionOpFromToolSettings(m_toolSettings.data());

    m_document->pushSelectionSnapshot();
    if (res.empty()) {
        if (op == region::SelectionOp::Replace) {
            m_document->selection().clear();
        }
    } else {
        m_document->selection().applyRectMask(
            res.bounds.x, res.bounds.y, res.bounds.width, res.bounds.height, res.coverage, op);
    }
    m_document->notifySelectionChanged();
    return !res.empty();
}

bool CanvasViewport::sampleProtectedRegionAt(qreal docX, qreal docY)
{
    if (!m_document) return false;
    const std::int64_t sx = static_cast<std::int64_t>(std::floor(docX));
    const std::int64_t sy = static_cast<std::int64_t>(std::floor(docY));
    if (sx < 0 || sy < 0 || sx >= m_document->width() || sy >= m_document->height()) return false;

    const int refMode = referenceModeToInt(m_toolSettings.data());
    const auto refs = CanvasToolExecutor::buildReferenceSet(m_document.data(), refMode);
    const region::SelectionMask* sel = m_document->selection().hasSelection() ? &m_document->selection() : nullptr;

    region::ProtectedRegionParams pp;
    pp.boundarySensitivity = m_toolSettings ? m_toolSettings->boundarySensitivity() : 65;
    pp.gapTolerance = m_toolSettings ? m_toolSettings->gapClosing() : 8;
    pp.tolerance = m_toolSettings ? m_toolSettings->tolerance() : 36;
    pp.conservativeBoundary = !m_toolSettings || m_toolSettings->conservativeBoundary();
    pp.rimProtectionPx = pp.conservativeBoundary ? 1 : 0;

    region::RegionResult res = m_regionEngine.computeProtectedRegion(refs, sx, sy, pp, sel);
    if (res.empty()) {
        clearProtectedRegion();
        return false;
    }

    m_protectedRegion = std::move(res);
    m_hasProtectedRegion = true;
    const int pct = static_cast<int>(std::lround(m_protectedRegion.confidence * 100.0));
    m_protectedRegionStatus = (m_protectedRegion.status == region::RegionStatus::AmbiguousLeak)
        ? QStringLiteral("Conservative protection (%1% · partial contour)").arg(pct)
        : QStringLiteral("Protected region locked (%1%) — drag outside to erase").arg(pct);
    m_protectedRegionOverlay = buildRegionOverlayImage(
        m_protectedRegion,
        QColor(52, 211, 153, 82),
        QColor(245, 166, 35, 165));
    emit protectedRegionChanged();
    update();
    return true;
}

void CanvasViewport::clearProtectedRegion()
{
    if (!m_hasProtectedRegion && m_protectedRegionOverlay.isNull()) return;
    m_hasProtectedRegion = false;
    m_protectedRegion = {};
    m_protectedRegionStatus.clear();
    m_protectedRegionOverlay = {};
    emit protectedRegionChanged();
    update();
}

bool CanvasViewport::applyGradient(qreal x0, qreal y0, qreal x1, qreal y1)
{
    if (!m_document) return false;
    const QString gType = m_toolSettings ? m_toolSettings->gradientType() : QStringLiteral("linear");
    QString err;
    const bool ok = CanvasToolExecutor::applyGradient(
        m_document.data(), m_history.data(), m_brushSettings.data(), m_brushColor,
        x0, y0, x1, y1, gType, &err);
    if (!ok && !err.isEmpty()) emit strokeError(err);
    return ok;
}

bool CanvasViewport::applyShape(const QString& shapeType, qreal x0, qreal y0, qreal x1, qreal y1,
                                qreal ctrlX, qreal ctrlY)
{
    if (!m_document) return false;
    const QString sMode = m_toolSettings ? m_toolSettings->shapeMode() : QStringLiteral("stroke");
    const int sWidth = m_toolSettings ? m_toolSettings->shapeStrokeWidth() : 4;
    QString err;
    const bool ok = CanvasToolExecutor::applyShape(
        m_document.data(), m_history.data(), m_brushSettings.data(), m_brushColor,
        shapeType, sMode, sWidth, x0, y0, x1, y1, ctrlX, ctrlY, &err);
    if (!ok && !err.isEmpty()) emit strokeError(err);
    return ok;
}

bool CanvasViewport::applyTextAt(qreal docX, qreal docY, const QString& text)
{
    if (!m_document) return false;
    const int fSize = m_toolSettings ? m_toolSettings->fontSize() : 28;
    QString err;
    const bool ok = CanvasToolExecutor::applyText(
        m_document.data(), m_history.data(), m_brushSettings.data(), m_brushColor,
        docX, docY, text, fSize, &err);
    if (!ok && !err.isEmpty()) emit strokeError(err);
    dismissTextInput();
    return ok;
}

void CanvasViewport::dismissTextInput()
{
    if (!m_textInputRequested) return;
    m_textInputRequested = false;
    emit textInputStateChanged();
}

bool CanvasViewport::clearSelectedContent()
{
    if (!m_document) return false;
    QString err;
    const bool ok = CanvasToolExecutor::clearSelectionContent(
        m_document.data(), m_history.data(), m_brushSettings.data(), &err);
    if (!ok && !err.isEmpty()) emit strokeError(err);
    return ok;
}

bool CanvasViewport::applyMoveDelta(qreal dx, qreal dy)
{
    if (!m_document) return false;
    QString err;
    const bool ok = CanvasToolExecutor::moveOrTransform(
        m_document.data(), m_history.data(), m_brushSettings.data(),
        dx, dy, 1.0, 1.0, 0.0, &err);
    if (!ok && !err.isEmpty()) emit strokeError(err);
    return ok;
}

bool CanvasViewport::applyTransformRect(qreal scaleX, qreal scaleY, qreal rotationDeg,
                                        qreal translateX, qreal translateY)
{
    if (!m_document) return false;
    QString err;
    const bool ok = CanvasToolExecutor::moveOrTransform(
        m_document.data(), m_history.data(), m_brushSettings.data(),
        translateX, translateY, scaleX, scaleY, rotationDeg, &err);
    if (!ok && !err.isEmpty()) emit strokeError(err);
    return ok;
}

void CanvasViewport::finalizePolygonLasso()
{
    if (!m_document || m_lassoPoints.size() < 3) {
        m_lassoPoints.clear();
        m_lassoPreviewSegment.clear();
        m_lassoPolygonalActive = false;
        update();
        return;
    }
    const bool aa = !m_toolSettings || m_toolSettings->antialiasing();
    const int feather = m_toolSettings ? m_toolSettings->feather() : 0;
    const auto op = selectionOpFromToolSettings(m_toolSettings.data());
    m_document->pushSelectionSnapshot();
    m_document->selection().applyPolygon(m_lassoPoints, aa, feather, op);
    m_document->notifySelectionChanged();
    m_lassoPoints.clear();
    m_lassoPreviewSegment.clear();
    m_lassoPolygonalActive = false;
    update();
}

void CanvasViewport::handleInteractiveToolSample(const input::PointerSample& sample)
{
    if (!m_document) return;
    const QPointF docPt(sample.docX, sample.docY);

    if (m_activeTool == QStringLiteral("fill")) {
        if (sample.phase == input::PointerPhase::Up) {
            applyFillAt(sample.docX, sample.docY);
        }
        return;
    }

    if (m_activeTool == QStringLiteral("wand")) {
        if (sample.phase == input::PointerPhase::Down) {
            applyMagicWandAt(sample.docX, sample.docY);
        }
        return;
    }

    if (m_activeTool == QStringLiteral("text")) {
        if (sample.phase == input::PointerPhase::Down) {
            m_textInputDocPos = docPt;
            m_textInputRequested = true;
            emit textInputStateChanged();
        }
        return;
    }

    if (m_activeTool == QStringLiteral("lasso")) {
        const QString mode = m_toolSettings ? m_toolSettings->lassoMode() : QStringLiteral("freehand");
        if (mode == QStringLiteral("freehand")) {
            if (sample.phase == input::PointerPhase::Down) {
                m_toolDragActive = true;
                m_lassoPoints.clear();
                m_lassoPoints.push_back({sample.docX, sample.docY});
                update();
            } else if (sample.phase == input::PointerPhase::Move && m_toolDragActive) {
                const auto& back = m_lassoPoints.back();
                if (std::hypot(sample.docX - back.x, sample.docY - back.y) >= 2.0) {
                    m_lassoPoints.push_back({sample.docX, sample.docY});
                    update();
                }
            } else if (sample.phase == input::PointerPhase::Up && m_toolDragActive) {
                m_toolDragActive = false;
                finalizePolygonLasso();
            }
            return;
        }

        // Polygonal or Magnetic Lasso
        if (sample.phase == input::PointerPhase::Down) {
            if (!m_lassoPolygonalActive) {
                m_lassoPolygonalActive = true;
                m_lassoPoints.clear();
                m_lassoPreviewSegment.clear();
                m_lassoPoints.push_back({sample.docX, sample.docY});
            } else {
                const auto& first = m_lassoPoints.front();
                const double distToStart = std::hypot(sample.docX - first.x, sample.docY - first.y);
                if (m_lassoPoints.size() >= 3 && distToStart <= 8.0 / std::max(0.25, m_zoom / 100.0)) {
                    finalizePolygonLasso();
                    return;
                }
                if (mode == QStringLiteral("magnetic")) {
                    const int strength = m_toolSettings ? m_toolSettings->magneticStrength() : 65;
                    const auto refs = CanvasToolExecutor::buildReferenceSet(
                        m_document.data(), referenceModeToInt(m_toolSettings.data()));
                    const auto seg = m_regionEngine.snapMagneticPath(
                        refs, m_lassoPoints.back(), {sample.docX, sample.docY}, strength);
                    for (std::size_t i = 1; i < seg.size(); ++i) m_lassoPoints.push_back(seg[i]);
                } else {
                    m_lassoPoints.push_back({sample.docX, sample.docY});
                }
                m_lassoPreviewSegment.clear();
            }
            update();
        } else if ((sample.phase == input::PointerPhase::Hover || sample.phase == input::PointerPhase::Move) &&
                   m_lassoPolygonalActive && !m_lassoPoints.empty()) {
            if (mode == QStringLiteral("magnetic")) {
                const int strength = m_toolSettings ? m_toolSettings->magneticStrength() : 65;
                const auto refs = CanvasToolExecutor::buildReferenceSet(
                    m_document.data(), referenceModeToInt(m_toolSettings.data()));
                m_lassoPreviewSegment = m_regionEngine.snapMagneticPath(
                    refs, m_lassoPoints.back(), {sample.docX, sample.docY}, strength);
            } else {
                m_lassoPreviewSegment = {m_lassoPoints.back(), {sample.docX, sample.docY}};
            }
            update();
        }
        return;
    }

    if (m_activeTool == QStringLiteral("curveline")) {
        if (!m_curveBendStage) {
            if (sample.phase == input::PointerPhase::Down) {
                m_toolDragActive = true;
                m_toolDragStartDoc = docPt;
                m_toolDragEndDoc = docPt;
                update();
            } else if (sample.phase == input::PointerPhase::Move && m_toolDragActive) {
                m_toolDragEndDoc = docPt;
                update();
            } else if (sample.phase == input::PointerPhase::Up && m_toolDragActive) {
                m_toolDragActive = false;
                m_toolDragEndDoc = docPt;
                m_curveCtrlDoc = (m_toolDragStartDoc + m_toolDragEndDoc) * 0.5;
                m_curveBendStage = true;
                update();
            }
        } else {
            if (sample.phase == input::PointerPhase::Hover || sample.phase == input::PointerPhase::Move) {
                m_curveCtrlDoc = docPt;
                update();
            } else if (sample.phase == input::PointerPhase::Down) {
                m_curveCtrlDoc = docPt;
                m_curveBendStage = false;
                applyShape(QStringLiteral("curveline"),
                           m_toolDragStartDoc.x(), m_toolDragStartDoc.y(),
                           m_toolDragEndDoc.x(), m_toolDragEndDoc.y(),
                           m_curveCtrlDoc.x(), m_curveCtrlDoc.y());
                update();
            }
        }
        return;
    }

    // Drag-to-commit tools: selection, gradient, line, rectangle, circle, move, transform
    if (sample.phase == input::PointerPhase::Down) {
        m_toolDragActive = true;
        m_toolDragStartDoc = docPt;
        m_toolDragEndDoc = docPt;
        update();
    } else if (sample.phase == input::PointerPhase::Move && m_toolDragActive) {
        m_toolDragEndDoc = docPt;
        update();
    } else if (sample.phase == input::PointerPhase::Up && m_toolDragActive) {
        m_toolDragActive = false;
        m_toolDragEndDoc = docPt;

        if (m_activeTool == QStringLiteral("selection")) {
            const auto shape = (m_toolSettings && m_toolSettings->selectionShape() == QStringLiteral("ellipse"))
                ? region::SelectionShape::Ellipse : region::SelectionShape::Rectangle;
            const bool aa = !m_toolSettings || m_toolSettings->antialiasing();
            const int feather = m_toolSettings ? m_toolSettings->feather() : 0;
            const auto op = selectionOpFromToolSettings(m_toolSettings.data());
            m_document->pushSelectionSnapshot();
            m_document->selection().applyShape(
                shape, m_toolDragStartDoc.x(), m_toolDragStartDoc.y(),
                m_toolDragEndDoc.x(), m_toolDragEndDoc.y(), aa, feather, op);
            m_document->notifySelectionChanged();
        } else if (m_activeTool == QStringLiteral("gradient")) {
            applyGradient(m_toolDragStartDoc.x(), m_toolDragStartDoc.y(),
                          m_toolDragEndDoc.x(), m_toolDragEndDoc.y());
        } else if (m_activeTool == QStringLiteral("line") ||
                   m_activeTool == QStringLiteral("rectangle") ||
                   m_activeTool == QStringLiteral("circle")) {
            applyShape(m_activeTool,
                       m_toolDragStartDoc.x(), m_toolDragStartDoc.y(),
                       m_toolDragEndDoc.x(), m_toolDragEndDoc.y());
        } else if (m_activeTool == QStringLiteral("move")) {
            applyMoveDelta(m_toolDragEndDoc.x() - m_toolDragStartDoc.x(),
                           m_toolDragEndDoc.y() - m_toolDragStartDoc.y());
        } else if (m_activeTool == QStringLiteral("transform")) {
            const QPointF delta = m_toolDragEndDoc - m_toolDragStartDoc;
            applyTransformRect(1.0, 1.0, 0.0, delta.x(), delta.y());
        }
        update();
    }
}

void CanvasViewport::rebuildSelectionOverlayCache()
{
    if (!m_document || !m_document->hasSelection()) {
        m_selectionOutlineOverlay = {};
        m_cachedSelectionRevision = 0;
        return;
    }
    const auto& sel = m_document->selection();
    if (sel.revision() == m_cachedSelectionRevision && !m_selectionOutlineOverlay.isNull()) return;
    m_cachedSelectionRevision = sel.revision();

    // Render crisp boundary pixels in tight selection bounds (capped safely for huge docs).
    const auto b = sel.bounds();
    if (b.empty() || b.width * b.height > 4096LL * 4096LL) {
        m_selectionOutlineOverlay = {};
        return;
    }
    QImage img(static_cast<int>(b.width), static_cast<int>(b.height), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    for (std::int64_t ly = 0; ly < b.height; ++ly) {
        const std::int64_t gy = b.y + ly;
        auto* row = reinterpret_cast<std::uint32_t*>(img.scanLine(static_cast<int>(ly)));
        for (std::int64_t lx = 0; lx < b.width; ++lx) {
            const std::int64_t gx = b.x + lx;
            if (sel.at(gx, gy) < 128) continue;
            const bool edge = sel.at(gx - 1, gy) < 128 || sel.at(gx + 1, gy) < 128
                           || sel.at(gx, gy - 1) < 128 || sel.at(gx, gy + 1) < 128;
            if (edge) {
                row[lx] = (((gx + gy) & 4) == 0) ? 0xFFFFFFFFU : 0xFF101010U;
            }
        }
    }
    m_selectionOutlineOverlay = std::move(img);
}

void CanvasViewport::paintOverlays(QPainter* painter)
{
    if (!painter || !m_document) return;
    const qreal scale = m_zoom / 100.0;

    painter->save();
    if (m_viewRotation != 0.0) {
        const QPointF center(width() / 2.0, height() / 2.0);
        painter->translate(center);
        painter->rotate(m_viewRotation);
        painter->translate(-center);
    }
    painter->translate(m_origin);
    painter->scale(scale, scale);

    // 1. Non-destructive Boundary-Aware Eraser Protected Region overlay
    if (m_hasProtectedRegion && !m_protectedRegionOverlay.isNull()) {
        painter->drawImage(QPointF(m_protectedRegion.bounds.x, m_protectedRegion.bounds.y),
                           m_protectedRegionOverlay);
    }

    // 2. Non-destructive Smart Fill preview overlay
    if (m_hasPendingRegion && !m_pendingRegionOverlay.isNull()) {
        painter->drawImage(QPointF(m_pendingRegion.bounds.x, m_pendingRegion.bounds.y),
                           m_pendingRegionOverlay);
    }

    // 3. Selection Marching Ants boundary. While the transform tool owns the
    // canvas the transform boundary is the truthful selection outline.
    if (m_document->hasSelection() && m_activeTool != QStringLiteral("transform")) {
        const auto b = m_document->selection().bounds();
        if (!m_selectionOutlineOverlay.isNull()) {
            painter->drawImage(QPointF(b.x, b.y), m_selectionOutlineOverlay);
        }
        if (!b.empty()) {
            QPen antPen(Qt::black, 1.0 / std::max(0.25, scale), Qt::DashLine);
            antPen.setDashOffset(static_cast<qreal>(m_antsPhase) * 0.5);
            painter->setPen(antPen);
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(QRectF(b.x, b.y, b.width, b.height));
        }
    }

    // 4. Active drag/lasso/shape/gradient guides
    const qreal invScale = 1.0 / std::max(0.25, scale);
    QPen guidePen(QColor(40, 150, 255), 1.5 * invScale, Qt::DashLine);
    painter->setPen(guidePen);
    painter->setBrush(Qt::NoBrush);

    if (m_toolDragActive) {
        if (m_activeTool == QStringLiteral("selection")) {
            const QRectF r = QRectF(m_toolDragStartDoc, m_toolDragEndDoc).normalized();
            if (m_toolSettings && m_toolSettings->selectionShape() == QStringLiteral("ellipse"))
                painter->drawEllipse(r);
            else
                painter->drawRect(r);
        } else if (m_activeTool == QStringLiteral("gradient") || m_activeTool == QStringLiteral("line")) {
            painter->drawLine(m_toolDragStartDoc, m_toolDragEndDoc);
        } else if (m_activeTool == QStringLiteral("rectangle")) {
            painter->drawRect(QRectF(m_toolDragStartDoc, m_toolDragEndDoc).normalized());
        } else if (m_activeTool == QStringLiteral("circle")) {
            painter->drawEllipse(QRectF(m_toolDragStartDoc, m_toolDragEndDoc).normalized());
        } else if (m_activeTool == QStringLiteral("move") || m_activeTool == QStringLiteral("transform")) {
            painter->drawLine(m_toolDragStartDoc, m_toolDragEndDoc);
        }
    }

    if (m_curveBendStage) {
        QPainterPath p(m_toolDragStartDoc);
        p.quadTo(m_curveCtrlDoc, m_toolDragEndDoc);
        painter->drawPath(p);
    }

    if (!m_lassoPoints.empty()) {
        QPolygonF poly;
        poly.reserve(static_cast<int>(m_lassoPoints.size() + m_lassoPreviewSegment.size()));
        for (const auto& pt : m_lassoPoints) poly << QPointF(pt.x, pt.y);
        for (std::size_t i = 1; i < m_lassoPreviewSegment.size(); ++i) {
            poly << QPointF(m_lassoPreviewSegment[i].x, m_lassoPreviewSegment[i].y);
        }
        painter->drawPolyline(poly);
    }

    painter->restore();
    paintTransformOverlay(painter);
}

bool CanvasViewport::transformActive() const
{
    return m_transform && m_transform->isActive();
}

bool CanvasViewport::transformPreviewing() const
{
    return m_transform && m_transform->isPreviewing();
}

bool CanvasViewport::transformCanCommit() const
{
    return m_transform && m_transform->canCommit();
}

QRectF CanvasViewport::transformSourceBounds() const
{
    if (!m_transform || !m_transform->isActive()) return {};
    return m_transform->sourceBounds();
}

int CanvasViewport::transformX() const { return m_transform && m_transform->isActive() ? m_transform->x() : 0; }
int CanvasViewport::transformY() const { return m_transform && m_transform->isActive() ? m_transform->y() : 0; }
int CanvasViewport::transformWidth() const { return m_transform && m_transform->isActive() ? m_transform->width() : 0; }
int CanvasViewport::transformHeight() const { return m_transform && m_transform->isActive() ? m_transform->height() : 0; }
int CanvasViewport::transformRotation() const { return m_transform && m_transform->isActive() ? m_transform->rotation() : 0; }
int CanvasViewport::transformPivotX() const { return m_transform && m_transform->isActive() ? m_transform->pivotX() : 0; }
int CanvasViewport::transformPivotY() const { return m_transform && m_transform->isActive() ? m_transform->pivotY() : 0; }
int CanvasViewport::transformLayerCount() const { return m_transform && m_transform->isActive() ? m_transform->layerCount() : 0; }
void CanvasViewport::setTransformIncludeHidden(bool include)
{
    if (m_transformIncludeHidden == include) return;
    m_transformIncludeHidden = include;
    if (m_transform && m_transform->isActive()) {
        if (m_transform->isPreviewing()) m_transform->cancel();
        else m_transform->clear();
        beginTransformSession(false);
    }
    emit transformChanged();
}
QString CanvasViewport::transformLayerSummary() const
{
    if (!m_transform || !m_transform->isActive()) return {};
    QString summary;
    for (int i = 0; i < m_transform->layerCount(); ++i) {
        if (i > 0) summary += QStringLiteral(", ");
        summary += m_transform->layerName(i);
    }
    return summary;
}

void CanvasViewport::beginTransformSession(bool reportErrors)
{
    if (!m_transform || !m_document || m_activeTool != QStringLiteral("transform")) return;
    if (m_transform->isActive()) return;
    QString error;
    if (!m_transform->begin(m_document, m_history.data(), reportErrors ? &error : nullptr,
                            m_transformIncludeHidden)) {
        if (reportErrors) emit transformError(error);
    }
    update();
    emit transformChanged();
}

bool CanvasViewport::beginTransform()
{
    if (!m_transform || !m_document) return false;
    if (m_activeTool != QStringLiteral("transform")) setActiveTool(QStringLiteral("transform"));
    if (m_transform->isActive()) return true;
    QString error;
    if (!m_transform->begin(m_document, m_history.data(), &error, m_transformIncludeHidden)) {
        emit transformError(error);
        return false;
    }
    update();
    emit transformChanged();
    return true;
}

bool CanvasViewport::finishTransform(bool commit)
{
    if (!m_transform || !m_transform->isActive()) return true;
    if (!commit) {
        m_transform->cancel();
        m_transformDragging = false;
        m_transformDragHandle = transform::Handle::None;
        emit transformChanged();
        update();
        return true;
    }
    if (m_transform->isPreviewing() || !m_transform->state().isIdentity()) {
        QString error;
        if (!m_transform->commit(&error)) {
            if (!error.isEmpty()) emit transformError(error);
            return false;
        }
    } else {
        m_transform->clear();
    }
    m_transformDragging = false;
    m_transformDragHandle = transform::Handle::None;
    emit transformChanged();
    update();
    return true;
}

bool CanvasViewport::commitTransform()
{
    if (!m_transform || !m_transform->isActive()) return false;
    if (!finishTransform(true)) return false;
    // The next click with the transform tool starts a fresh session around the
    // result. Keeping the old box alive here would make an immediate undo show
    // a boundary that no longer describes the pixels.
    return true;
}

void CanvasViewport::cancelTransform()
{
    if (!m_transform) return;
    finishTransform(false);
    m_transformHover = transform::Handle::None;
    unsetCursor();
    update();
}

void CanvasViewport::resetTransform()
{
    if (!m_transform || !m_transform->isActive()) return;
    QString error;
    m_transform->reset(&error);
    if (!error.isEmpty()) emit transformError(error);
}

void CanvasViewport::flipTransformHorizontal()
{
    if (!m_transform || !m_transform->isActive()) return;
    QString error;
    m_transform->flipHorizontal(&error);
    if (!error.isEmpty()) emit transformError(error);
}

void CanvasViewport::flipTransformVertical()
{
    if (!m_transform || !m_transform->isActive()) return;
    QString error;
    m_transform->flipVertical(&error);
    if (!error.isEmpty()) emit transformError(error);
}

void CanvasViewport::setTransformPosition(int x, int y)
{
    if (!m_transform || !m_transform->isActive()) return;
    QString error;
    m_transform->setBoxPosition(x, y, &error);
    if (!error.isEmpty()) emit transformError(error);
}

void CanvasViewport::setTransformSize(int width, int height)
{
    if (!m_transform || !m_transform->isActive() || width <= 0 || height <= 0) return;
    QString error;
    m_transform->setBoxSize(width, height, &error);
    if (!error.isEmpty()) emit transformError(error);
}

void CanvasViewport::setTransformRotation(int degrees)
{
    if (!m_transform || !m_transform->isActive()) return;
    QString error;
    m_transform->setRotation(degrees, &error);
    if (!error.isEmpty()) emit transformError(error);
}

void CanvasViewport::setTransformPivot(int x, int y)
{
    if (!m_transform || !m_transform->isActive()) return;
    QString error;
    m_transform->setPivot(x, y, &error);
    if (!error.isEmpty()) emit transformError(error);
}

transform::Handle CanvasViewport::transformHitTest(const QPointF& docPt,
                                                   const input::PointerSample& sample) const
{
    if (!m_transform || !m_transform->isActive() || !m_transform->hasContent()) return transform::Handle::None;
    const qreal scale = std::max<qreal>(0.05, m_zoom / 100.0);
    const qreal radiusPx = sample.pointerType == input::PointerType::Touch ? 18.0 : 7.0;
    const qreal radiusDoc = radiusPx / scale;
    const QPointF view = documentToViewport(docPt.x(), docPt.y());
    auto nearPoint = [&](const QPointF& doc) {
        const QPointF p = documentToViewport(doc.x(), doc.y());
        return QLineF(view, p).length() <= radiusPx;
    };

    const auto& state = m_transform->state();
    // Edges and corners win over the pivot when a small box makes their hit
    // areas overlap; the pivot is still reachable at the centre.
    const std::array<transform::Handle, 4> corners{transform::Handle::TopLeft, transform::Handle::TopRight,
                                                   transform::Handle::BottomRight, transform::Handle::BottomLeft};
    for (const auto handle : corners) {
        const auto p = state.corner(handle);
        if (nearPoint(QPointF(p.x, p.y))) return handle;
    }
    const std::array<transform::Handle, 4> edges{transform::Handle::Top, transform::Handle::Right,
                                                 transform::Handle::Bottom, transform::Handle::Left};
    for (const auto handle : edges) {
        const auto p = state.edgeMidpoint(handle);
        if (nearPoint(QPointF(p.x, p.y))) return handle;
    }
    const auto rotationPoint = state.rotationHandle(26.0 / scale);
    if (nearPoint(QPointF(rotationPoint.x, rotationPoint.y))) return transform::Handle::Rotation;
    if (nearPoint(QPointF(state.pivot().x, state.pivot().y))) return transform::Handle::Pivot;

    const auto local = state.inverseMapPoint({docPt.x(), docPt.y()});
    const auto& source = state.source();
    if (local.x >= source.x && local.x <= source.x + source.width &&
        local.y >= source.y && local.y <= source.y + source.height) {
        return transform::Handle::Move;
    }
    // A generous touch target just outside the boundary still moves the box,
    // which matters on tablets where the finger covers the edge.
    if (radiusDoc > 0.0) {
        const double margin = 10.0 / scale;
        if (local.x >= source.x - margin && local.x <= source.x + source.width + margin &&
            local.y >= source.y - margin && local.y <= source.y + source.height + margin) {
            return transform::Handle::Move;
        }
    }
    return transform::Handle::None;
}

void CanvasViewport::updateTransformCursor(const QPointF& docPt, const input::PointerSample* sample)
{
    if (!m_transform || !m_transform->isActive()) {
        unsetCursor();
        return;
    }
    input::PointerSample fallback;
    const auto handle = transformHitTest(docPt, sample ? *sample : fallback);
    if (handle != m_transformHover) {
        m_transformHover = handle;
        update();
    }
    Qt::CursorShape shape = Qt::ArrowCursor;
    switch (handle) {
    case transform::Handle::Move:
        shape = Qt::SizeAllCursor;
        break;
    case transform::Handle::Rotation:
        shape = Qt::PointingHandCursor;
        break;
    case transform::Handle::Pivot:
        shape = Qt::CrossCursor;
        break;
    case transform::Handle::TopLeft:
    case transform::Handle::TopRight:
    case transform::Handle::BottomRight:
    case transform::Handle::BottomLeft:
    case transform::Handle::Top:
    case transform::Handle::Right:
    case transform::Handle::Bottom:
    case transform::Handle::Left: {
        // Follow the rotated local axes so a rotated box still shows a
        // meaningful resize cursor.
        const auto corners = m_transform->state().corners();
        const double angle = std::atan2(corners[1].y - corners[0].y,
                                        corners[1].x - corners[0].x) * (180.0 / kPi);
        double normalised = std::fmod(angle, 180.0);
        if (normalised < 0.0) normalised += 180.0;
        if (handle == transform::Handle::Top || handle == transform::Handle::Bottom)
            shape = Qt::SizeVerCursor;
        else if (handle == transform::Handle::Left || handle == transform::Handle::Right)
            shape = Qt::SizeHorCursor;
        else if (normalised < 22.5 || normalised >= 157.5)
            shape = Qt::SizeHorCursor;
        else if (normalised < 67.5)
            shape = Qt::SizeFDiagCursor;
        else if (normalised < 112.5)
            shape = Qt::SizeVerCursor;
        else
            shape = Qt::SizeBDiagCursor;
        break;
    }
    case transform::Handle::None:
    default:
        shape = Qt::ArrowCursor;
        break;
    }
    if (cursor().shape() != shape) setCursor(shape);
}

void CanvasViewport::handleTransformPointer(const input::PointerSample& sample)
{
    if (!m_transform) return;
    const QPointF docPt(sample.docX, sample.docY);
    if (sample.phase == input::PointerPhase::Cancel || sample.phase == input::PointerPhase::Leave) {
        m_transformDragging = false;
        m_transformDragHandle = transform::Handle::None;
        return;
    }
    if (!m_transform->isActive()) {
        if (sample.phase != input::PointerPhase::Down) return;
        beginTransformSession(false);
        if (!m_transform->isActive()) return;
    }

    if (sample.phase == input::PointerPhase::Down) {
        forceActiveFocus();
        const auto handle = transformHitTest(docPt, sample);
        if (handle == transform::Handle::None) {
            if (m_transform->isPreviewing() || !m_transform->state().isIdentity()) {
                finishTransform(true);
            } else {
                m_transform->clear();
                emit transformChanged();
            }
            return;
        }
        QString error;
        if (!m_transform->preparePreview(&error)) {
            if (!error.isEmpty()) emit transformError(error);
            return;
        }
        m_transformDragHandle = handle;
        m_transformDragStart = m_transform->state();
        m_transformDragStartPointer = docPt;
        m_transformDragging = true;
        updateTransformCursor(docPt, &sample);
        return;
    }

    if ((sample.phase == input::PointerPhase::Move || sample.phase == input::PointerPhase::Up)
        && m_transformDragging) {
        transform::DragModifiers modifiers;
        const Qt::KeyboardModifiers keys = QGuiApplication::keyboardModifiers();
        modifiers.proportional = keys.testFlag(Qt::ShiftModifier);
        modifiers.snapRotation = keys.testFlag(Qt::ShiftModifier);
        const transform::Point dragStart{m_transformDragStartPointer.x(), m_transformDragStartPointer.y()};
        const transform::Point dragNow{docPt.x(), docPt.y()};
        const auto next = transform::TransformState::dragged(
            m_transformDragStart, m_transformDragHandle, dragStart, dragNow, modifiers);
        QString error;
        m_transform->setState(next, &error);
        if (!error.isEmpty()) emit transformError(error);
        if (sample.phase == input::PointerPhase::Up) {
            m_transformDragging = false;
            m_transformDragHandle = transform::Handle::None;
        }
    }
}

void CanvasViewport::paintTransformOverlay(QPainter* painter)
{
    if (!painter || !m_transform || !m_transform->isActive() || !m_transform->hasContent()) return;
    if (m_activeTool != QStringLiteral("transform")) return;

    const qreal scale = std::max<qreal>(0.05, m_zoom / 100.0);
    const auto& state = m_transform->state();

    // Non-destructive preview: every captured layer source is drawn through the
    // shared matrix. Nothing is written to the layers before commit.
    if (m_transform->isPreviewing() && m_transform->sourceCount() > 0) {
        const transform::Matrix matrix = state.matrix();
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        if (m_viewRotation != 0.0) {
            const QPointF centre(width() / 2.0, height() / 2.0);
            painter->translate(centre);
            painter->rotate(m_viewRotation);
            painter->translate(-centre);
        }
        painter->translate(m_origin);
        painter->scale(scale, scale);
        painter->setTransform(QTransform(matrix.a, matrix.b, matrix.c, matrix.d,
                                         matrix.e, matrix.f), true);
        const QRectF source = m_transform->sourceBounds();
        // Captures are stored top-first; painting bottom-first keeps the
        // selected layers' own stacking order in the preview.
        for (int i = m_transform->sourceCount() - 1; i >= 0; --i) {
            const QImage image = m_transform->sourceImageAt(i);
            if (!image.isNull()) painter->drawImage(source.topLeft(), image);
        }
        painter->restore();
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const auto cornersDoc = state.corners();
    std::array<QPointF, 4> corners;
    for (std::size_t i = 0; i < corners.size(); ++i)
        corners[i] = documentToViewport(cornersDoc[i].x, cornersDoc[i].y);
    QPolygonF box;
    for (const auto& p : corners) box << p;

    // Neutral boundary: a soft dark underlay keeps it legible on bright paper,
    // the light grey line keeps it legible on the dark desk. No accent colour.
    QPen under(QColor(18, 20, 24, 120), 2.4);
    under.setCosmetic(true);
    painter->setPen(under);
    painter->setBrush(Qt::NoBrush);
    painter->drawPolygon(box);
    QPen edge(QColor(154, 164, 176, 235), 1.0);
    edge.setCosmetic(true);
    painter->setPen(edge);
    painter->drawPolygon(box);

    const QPointF topMid((corners[0] + corners[1]) * 0.5);
    QPointF axis = corners[1] - corners[0];
    const qreal axisLength = std::hypot(axis.x(), axis.y());
    if (axisLength > 1.0e-6) axis /= axisLength;
    else axis = QPointF(1, 0);
    const QPointF up(axis.y(), -axis.x());
    const QPointF rotation = topMid + up * 26.0;

    QPen stem(QColor(154, 164, 176, 170), 1.0, Qt::DashLine);
    stem.setCosmetic(true);
    painter->setPen(stem);
    painter->drawLine(topMid, rotation);

    auto drawHandle = [&](const QPointF& centre, qreal radius, bool hovered) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(10, 12, 15, 90));
        painter->drawEllipse(centre, radius + 1.1, radius + 1.1);
        painter->setBrush(hovered ? QColor(255, 255, 255) : QColor(247, 247, 247));
        QPen outline(QColor(30, 33, 38, 235), 1.0);
        outline.setCosmetic(true);
        painter->setPen(outline);
        painter->drawEllipse(centre, radius, radius);
    };

    const std::array<transform::Handle, 4> cornerHandles{transform::Handle::TopLeft,
        transform::Handle::TopRight, transform::Handle::BottomRight, transform::Handle::BottomLeft};
    for (const auto handle : cornerHandles) {
        const auto p = state.corner(handle);
        drawHandle(documentToViewport(p.x, p.y), 4.2, m_transformHover == handle);
    }
    const std::array<transform::Handle, 4> edgeHandles{transform::Handle::Top, transform::Handle::Right,
        transform::Handle::Bottom, transform::Handle::Left};
    for (const auto handle : edgeHandles) {
        const auto p = state.edgeMidpoint(handle);
        drawHandle(documentToViewport(p.x, p.y), 3.8, m_transformHover == handle);
    }
    drawHandle(rotation, 4.6, m_transformHover == transform::Handle::Rotation);

    // Pivot: a quiet ring with a cross, distinct from the resize handles.
    const QPointF pivot = documentToViewport(state.pivot().x, state.pivot().y);
    painter->setBrush(Qt::NoBrush);
    QPen pivotUnder(QColor(12, 14, 18, 130), 3.2);
    pivotUnder.setCosmetic(true);
    painter->setPen(pivotUnder);
    painter->drawEllipse(pivot, 5.4, 5.4);
    QPen pivotPen(QColor(245, 245, 245, 245), 1.2);
    pivotPen.setCosmetic(true);
    painter->setPen(pivotPen);
    painter->drawEllipse(pivot, 5.0, 5.0);
    painter->drawLine(pivot + QPointF(-7, 0), pivot + QPointF(7, 0));
    painter->drawLine(pivot + QPointF(0, -7), pivot + QPointF(0, 7));

    painter->restore();
}

} // namespace komapaint
