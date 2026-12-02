#include "WorkspaceState.h"
#include "LevelsController.h"

#include <QColor>
#include <algorithm>
#include <QDebug>
#include <QDateTime>
#include <QFile>
#include <QStandardPaths>
#include <QTextStream>
#include <QDir>
#include <QTemporaryDir>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSaveFile>
#include <QSet>
#include <memory>
#ifdef Q_OS_WIN
#include <io.h>
#else
#include <unistd.h>
#endif

#include "BrushTipExtraction.h"
#include "FileAssociation.h"
#include "ImageImportService.h"
#include "PlatformFileAccess.h"
#include "ToolCycle.h"
#include "../canvas/TileGeometry.h"
#include "../layers/Layer.h"
#include "../core/Settings.h"
#include "../files/DocumentFile.h"

#include <QBuffer>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QUrl>

#include <QHash>
#include <QRegularExpression>
#include <QStorageInfo>
#include <cmath>
#include <cstdint>
#include <exception>
#include <new>
#include <stdexcept>

namespace komapaint {
namespace {

const QString kIndexName = QStringLiteral("workspace.json");
// Index schema. Version 1 kept one tool/zoom for the whole window; version 2
// records title, snapshot time and view state per project. Both are read.
constexpr int kIndexVersion = 2;

QByteArray fileDigest(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) return {};
    return hash.result().toHex();
}

// A snapshot name is always "<tab uuid>-<snapshot uuid>.koma": a bare file
// name, so an index can never point outside the recovery folder.
bool strictSnapshotName(const QString& name)
{
    static const QRegularExpression pattern(QStringLiteral(
        "^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"
        "-[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\\.koma$"));
    return pattern.match(name).hasMatch();
}

bool bareSnapshotName(const QString& name)
{
    return !name.isEmpty() && QFileInfo(name).fileName() == name && name.endsWith(QStringLiteral(".koma"));
}

struct IndexData {
    QList<QJsonObject> entries;
    QString activeId;
    int version = 0;
};

// Reads and fully validates the workspace index (including its own checksum).
// A valid index is the only authority for which snapshots may be reused or
// removed; an invalid one is never used as a deletion list.
bool readWorkspaceIndex(const QDir& dir, IndexData* out)
{
    QFile file(dir.filePath(kIndexName));
    if (!file.open(QIODevice::ReadOnly)) return false;
    QJsonParseError parse;
    const auto json = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError || !json.isObject()) return false;
    auto root = json.object();
    const auto storedHash = root.take(QStringLiteral("sha256")).toString().toLatin1();
    if (storedHash.size() != 64) return false;
    if (storedHash != QCryptographicHash::hash(QJsonDocument(root).toJson(QJsonDocument::Compact),
                                               QCryptographicHash::Sha256).toHex()) return false;
    const int version = root.value(QStringLiteral("version")).toInt();
    if (version != 1 && version != kIndexVersion) return false;
    const auto projects = root.value(QStringLiteral("projects"));
    if (!projects.isArray()) return false;
    IndexData data;
    data.version = version;
    data.activeId = root.value(QStringLiteral("active")).toString();
    for (const auto& value : projects.toArray()) {
        auto item = value.toObject();
        if (version == 1) {
            // Version 1 stored one tool and zoom for the window; give every
            // project that state so nothing is lost when it is recovered.
            if (!item.contains(QStringLiteral("tool")))
                item.insert(QStringLiteral("tool"), root.value(QStringLiteral("activeTool")));
            if (!item.contains(QStringLiteral("zoom")))
                item.insert(QStringLiteral("zoom"), root.value(QStringLiteral("zoom")));
        }
        data.entries.append(item);
    }
    if (out) *out = std::move(data);
    return true;
}

QString cleanPath(const QString& path)
{
    if (path.isEmpty()) return {};
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();  // empty when the file is missing
    return QDir::cleanPath(canonical.isEmpty() ? info.absoluteFilePath() : canonical);
}

bool samePath(const QString& a, const QString& b)
{
    if (a.isEmpty() || b.isEmpty()) return false;
    // A SAF document URI is already a stable identity; canonicalFilePath()
    // cannot resolve it and must never turn it into a cache path.
    if (platform::FileAccess::isContentUri(a) || platform::FileAccess::isContentUri(b))
        return a == b;
#ifdef Q_OS_WIN
    return cleanPath(a).compare(cleanPath(b), Qt::CaseInsensitive) == 0;
#else
    return cleanPath(a) == cleanPath(b);
#endif
}

QString readableBytes(quint64 bytes)
{
    if (bytes >= 1024ULL * 1024ULL * 1024ULL)
        return QStringLiteral("%1 GB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 1);
    if (bytes >= 1024ULL * 1024ULL)
        return QStringLiteral("%1 MB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 KB").arg(static_cast<double>(bytes) / 1024.0, 0, 'f', 0);
}

}  // namespace

namespace {

// Layer names are persisted in the .koma file. Keep them well under the
// format's 1024-byte name limit without cutting a UTF-8 code point.
QString imageLayerName(const QString& path)
{
    QString base = QFileInfo(path).completeBaseName().trimmed();
    if (base.isEmpty()) base = QStringLiteral("image");
    QString name = QStringLiteral("Imported %1").arg(base);
    while (name.toUtf8().size() > 900 && !name.isEmpty()) name.chop(1);
    return name;
}

QString placementFailure(SparseTileStore::WriteResult result)
{
    switch (result) {
        case SparseTileStore::WriteResult::MemoryLimit:
        case SparseTileStore::WriteResult::DocumentMemoryLimit:
        case SparseTileStore::WriteResult::AllocationFailed:
            return QStringLiteral("There is not enough available memory to place this image. No artwork was changed.");
        case SparseTileStore::WriteResult::TrackingLimit:
            return QStringLiteral("This image touches too many separate tiles for the current drawing session. No artwork was changed.");
        case SparseTileStore::WriteResult::HistoryLimit:
        case SparseTileStore::WriteResult::HistoryAllocationFailed:
            return QStringLiteral("The image could not be recorded in undo history. No artwork was changed.");
        case SparseTileStore::WriteResult::OutOfBounds:
        case SparseTileStore::WriteResult::InvalidPixel:
            return QStringLiteral("The image has invalid bounds for this document. No artwork was changed.");
        case SparseTileStore::WriteResult::Changed:
        case SparseTileStore::WriteResult::Unchanged:
            break;
    }
    return {};
}

// Reads one source pixel and returns the premultiplied ARGB value the sparse
// tile store keeps. The decoders' native layouts are handled directly so the
// import path does not need a second full-resolution QImage just to convert
// RGB32/ARGB32 to RGBA8888.
using SourcePixelReader = std::uint32_t (*)(const QImage&, const uchar*, int);

std::uint32_t premultiplyChannel(std::uint32_t channel, std::uint32_t alpha)
{
    return (channel * alpha + 127U) / 255U;
}

std::uint32_t readRgba8888Straight(const QImage&, const uchar* p, int)
{
    const std::uint32_t alpha = p[3];
    if (alpha == 0) return 0;
    return (alpha << 24)
        | (premultiplyChannel(p[0], alpha) << 16)
        | (premultiplyChannel(p[1], alpha) << 8)
        | premultiplyChannel(p[2], alpha);
}

std::uint32_t readRgba8888Premultiplied(const QImage&, const uchar* p, int)
{
    const std::uint32_t alpha = p[3];
    if (alpha == 0) return 0;
    return (alpha << 24) | (std::uint32_t(p[0]) << 16)
        | (std::uint32_t(p[1]) << 8) | std::uint32_t(p[2]);
}

std::uint32_t readRgbx8888(const QImage&, const uchar* p, int)
{
    return 0xff000000U | (std::uint32_t(p[0]) << 16)
        | (std::uint32_t(p[1]) << 8) | std::uint32_t(p[2]);
}

std::uint32_t readArgb32Straight(const QImage&, const uchar* p, int)
{
    const QRgb value = *reinterpret_cast<const QRgb*>(p);
    const std::uint32_t alpha = qAlpha(value);
    if (alpha == 0) return 0;
    return (alpha << 24)
        | (premultiplyChannel(qRed(value), alpha) << 16)
        | (premultiplyChannel(qGreen(value), alpha) << 8)
        | premultiplyChannel(qBlue(value), alpha);
}

std::uint32_t readArgb32Premultiplied(const QImage&, const uchar* p, int)
{
    const QRgb value = *reinterpret_cast<const QRgb*>(p);
    return qAlpha(value) == 0 ? 0U : std::uint32_t(value);
}

std::uint32_t readRgb32(const QImage&, const uchar* p, int)
{
    const QRgb value = *reinterpret_cast<const QRgb*>(p);
    return 0xff000000U | (std::uint32_t(value) & 0x00ffffffU);
}

std::uint32_t readRgb888(const QImage&, const uchar* p, int)
{
    return 0xff000000U | (std::uint32_t(p[0]) << 16)
        | (std::uint32_t(p[1]) << 8) | std::uint32_t(p[2]);
}

std::uint32_t readGrayscale8(const QImage&, const uchar* p, int)
{
    const std::uint32_t gray = p[0];
    return 0xff000000U | (gray << 16) | (gray << 8) | gray;
}

std::uint32_t readIndexed8(const QImage& image, const uchar* p, int)
{
    const QRgb value = image.color(p[0]);
    const std::uint32_t alpha = qAlpha(value);
    if (alpha == 0) return 0;
    return (alpha << 24)
        | (premultiplyChannel(qRed(value), alpha) << 16)
        | (premultiplyChannel(qGreen(value), alpha) << 8)
        | premultiplyChannel(qBlue(value), alpha);
}

std::uint32_t readAlpha8(const QImage&, const uchar* p, int)
{
    return std::uint32_t(p[0]) << 24;
}

std::uint32_t readBgr888(const QImage&, const uchar* p, int)
{
    return 0xff000000U | (std::uint32_t(p[2]) << 16)
        | (std::uint32_t(p[1]) << 8) | std::uint32_t(p[0]);
}

// Keeps a reference to the decoder's image whenever its layout is directly
// supported. Only unusual layouts (palette, CMYK, 16-bit, ...) take the
// one-time conversion fallback.
struct SourceAccess {
    const QImage* image = nullptr;
    SourcePixelReader read = nullptr;
    QImage converted;
};

bool prepareSourceAccess(const QImage& source, SourceAccess* access, QString* error)
{
    access->image = nullptr;
    access->read = nullptr;
    switch (source.format()) {
    case QImage::Format_RGBA8888:
        access->read = readRgba8888Straight;
        break;
    case QImage::Format_RGBA8888_Premultiplied:
        access->read = readRgba8888Premultiplied;
        break;
    case QImage::Format_RGBX8888:
        access->read = readRgbx8888;
        break;
    case QImage::Format_ARGB32:
        access->read = readArgb32Straight;
        break;
    case QImage::Format_ARGB32_Premultiplied:
        access->read = readArgb32Premultiplied;
        break;
    case QImage::Format_RGB32:
        access->read = readRgb32;
        break;
    case QImage::Format_RGB888:
        access->read = readRgb888;
        break;
    case QImage::Format_Grayscale8:
        access->read = readGrayscale8;
        break;
    case QImage::Format_Indexed8:
        access->read = readIndexed8;
        break;
    case QImage::Format_Alpha8:
        access->read = readAlpha8;
        break;
    case QImage::Format_BGR888:
        access->read = readBgr888;
        break;
    default:
        access->converted = source.convertToFormat(QImage::Format_ARGB32);
        if (access->converted.isNull()) {
            if (error) *error = QStringLiteral("The image could not be converted for import.");
            return false;
        }
        access->image = &access->converted;
        access->read = readArgb32Straight;
        return true;
    }
    access->image = &source;
    return true;
}

// Copies decoded image pixels into a detached layer at topLeft. The layer is
// not in a model yet: a failure here can simply destroy it, leaving the
// existing document and its undo history untouched. Tiles are written one at
// a time; the source image is never duplicated merely to make its byte layout
// match the tile store.
bool writeImageIntoLayer(Layer* layer, const QImage& source, QPoint topLeft, QString* error)
{
    if (!layer || source.isNull()) {
        if (error) *error = QStringLiteral("The image could not be prepared for import.");
        return false;
    }
    SourceAccess access;
    if (!prepareSourceAccess(source, &access, error)) return false;
    const QImage& image = *access.image;
    const auto& geometry = layer->tiles().geometry();
    if (!geometry.isValid()) {
        if (error) *error = QStringLiteral("The layer has no valid canvas to receive the image.");
        return false;
    }
    const TileRect layerRect = geometry.bounds();
    const TileRect imageRect{topLeft.x(), topLeft.y(),
                             std::int64_t(topLeft.x()) + image.width(),
                             std::int64_t(topLeft.y()) + image.height()};
    const TileRect clipped{std::max(layerRect.left, imageRect.left),
                           std::max(layerRect.top, imageRect.top),
                           std::min(layerRect.right, imageRect.right),
                           std::min(layerRect.bottom, imageRect.bottom)};
    if (clipped.empty()) {
        if (error) *error = QStringLiteral("The image would fall entirely outside the document.");
        return false;
    }
    const auto range = geometry.tilesForRect(clipped);
    if (!range) {
        if (error) *error = QStringLiteral("The image has invalid bounds for this document.");
        return false;
    }
    const int tileSize = geometry.tileSize();
    const int bytesPerPixel = (image.depth() + 7) / 8;
    for (std::int64_t ty = range->first.y; ty <= range->last.y; ++ty) {
        for (std::int64_t tx = range->first.x; tx <= range->last.x; ++tx) {
            const TilePoint tile{tx, ty};
            const auto local = geometry.localIntersection(tile, clipped);
            if (!local) continue;
            const std::int64_t tileOriginX = tx * tileSize;
            const std::int64_t tileOriginY = ty * tileSize;
            const TileRect dirtyDoc{tileOriginX + local->left, tileOriginY + local->top,
                                    tileOriginX + local->right, tileOriginY + local->bottom};
            std::uint32_t* pixels = nullptr;
            std::size_t* nonzero = nullptr;
            bool created = false;
            const auto begin = layer->tiles().beginTileEdit(tile, dirtyDoc, pixels, nonzero, created);
            if (begin != SparseTileStore::WriteResult::Changed
                && begin != SparseTileStore::WriteResult::Unchanged) {
                if (error) *error = placementFailure(begin);
                return false;
            }
            if (!pixels) continue;
            std::size_t addedNonzero = 0;
            for (std::int64_t y = local->top; y < local->bottom; ++y) {
                const std::int64_t sourceY = tileOriginY + y - topLeft.y();
                if (sourceY < 0 || sourceY >= image.height()) continue;
                const uchar* sourceLine = image.constScanLine(static_cast<int>(sourceY));
                for (std::int64_t x = local->left; x < local->right; ++x) {
                    const std::int64_t sourceX = tileOriginX + x - topLeft.x();
                    if (sourceX < 0 || sourceX >= image.width()) continue;
                    const std::uint32_t pixel =
                        access.read(image, sourceLine + static_cast<int>(sourceX) * bytesPerPixel,
                                    static_cast<int>(sourceX));
                    if (pixel != 0) ++addedNonzero;
                    pixels[y * tileSize + x] = pixel;
                }
            }
            if (nonzero) *nonzero += addedNonzero;
            layer->tiles().endTileEdit(tile, addedNonzero != 0);
        }
    }
    return true;
}

}  // namespace


WorkspaceState::WorkspaceState(QObject* parent) : QObject(parent)
{
    connect(&m_recoveryTimer, &QTimer::timeout, this, [this] {
        if (strokeActive()) return;
        QString error;
        if (persistInternal({}, {}, &error)) { m_lastTimerRecoveryError.clear(); return; }
        // A background snapshot that keeps failing for the same reason (for
        // example a full disk) is reported once, not every few minutes.
        if (error.isEmpty() || error == m_lastTimerRecoveryError) return;
        m_lastTimerRecoveryError = error;
        emit fileErrorOccurred(error);
    });
    m_brush = new BrushSettings(this);
    m_brush->setBrushEngine(m_brushEngine);
    m_toolSettings = new ToolSettings(this);
    m_inputSettings = new input::TabletInputSettings(this);
    m_performanceSettings = new PerformanceSettings(this);
    m_shortcuts = new ShortcutManager(this);
    connect(m_performanceSettings, &PerformanceSettings::changed, this, [this] {
        const int limit = m_performanceSettings->undoHistoryLimit();
        for (const auto& tab : m_tabs) {
            if (tab.history) tab.history->setMaxCommands(limit);
        }
    });
    // The sub tool library follows the active tool wherever it changes (tool
    // palette, tab switch, session restore) and loads that tool's settings.
    m_subTools = new SubToolLibrary(m_brush, this);
    m_subTools->setToolSettings(m_toolSettings);
    m_subTools->setTool(m_activeTool);
    connect(this, &WorkspaceState::activeToolChanged, m_subTools, &SubToolLibrary::setTool);
    m_emptyLayers = new LayerModel(this, false);
    m_timeline = new TimelineState(this);
    m_colors   = new ColorPalette(this);
    m_mixer    = new PaintMixerController(m_brush, m_colors, this);
    m_creationService = new ProjectCreationService(this);
    // A fresh installation starts with no document and no project tab. The
    // detached empty layer model only keeps existing panel bindings safe.
    m_document = nullptr;
    m_history = nullptr;
    m_levels = new LevelsController(this);
    m_imageImports = new ImageImportService(this);
    connect(m_imageImports, &ImageImportService::loaded, this, &WorkspaceState::handleImageLoaded);
}

void WorkspaceState::bindInputSettings(Settings* settings)
{
    if (m_inputSettings) m_inputSettings->attachSettings(settings);
}

void WorkspaceState::bindAppSettings(Settings* settings)
{
    bindInputSettings(settings);
    if (m_performanceSettings) m_performanceSettings->bindSettings(settings);
    if (m_shortcuts) m_shortcuts->bindSettings(settings);
}

void WorkspaceState::connectLayerDeletion(const CanvasDocument* document, UndoStack* history)
{
    connect(document->layers(), &QAbstractItemModel::rowsAboutToBeRemoved, history, [this, history, document] {
        // Undoing an imported layer deliberately removes it from the model so
        // that its command can re-adopt it. That is history replay, not the
        // user deleting a layer; the rest of the stack must survive. The same
        // applies when an import rolls back its own layer after a failure,
        // and when removeLayer() is itself being recorded as an undoable
        // deletion command.
        if (history->isReplaying() || m_expectedLayerRemoval) return;
        // Cancel an in-progress stroke before the detached layer can become
        // its owner. This must happen even when removeLayer() is recording a
        // deletion command, otherwise recordLayerRemoval() refuses and the
        // stroke would keep a pointer to a deleted layer.
        if (history->strokeActive()) history->cancelStroke();
        if (document->layers() && document->layers()->isLayerRemovalForHistory()) return;
        if (history->canUndo() || history->canRedo()) { history->clear(); emit history->errorOccurred(QStringLiteral("Artwork history was cleared because a layer was deleted.")); }
    });
}

WorkspaceState::Tab WorkspaceState::makeTab(CanvasDocument* document, UndoStack* history, const QString& path) const
{
    if (history && m_performanceSettings) {
        history->setMaxCommands(m_performanceSettings->undoHistoryLimit());
    }
    Tab tab;
    tab.document = document;
    tab.history = history;
    tab.path = path;
    tab.id = QUuid::createUuid();
    tab.savedHash = path.isEmpty() ? QByteArray{} : fileDigest(path);
    const auto* adapter = DocumentRecoveryRegistry::instance().adapterForDocument(*document);
    tab.typeId = adapter ? adapter->typeId() : document->documentType();
    // A new project starts with the tool the user is holding; from then on
    // the tool belongs to the project.
    tab.tool = m_activeTool;
    return tab;
}

int WorkspaceState::tabIndexForPath(const QString& path) const
{
    for (std::size_t i = 0; i < m_tabs.size(); ++i)
        if (samePath(m_tabs[i].path, path)) return static_cast<int>(i);
    return -1;
}

int WorkspaceState::tabIndexForId(const QUuid& id) const
{
    if (id.isNull()) return -1;
    for (std::size_t i = 0; i < m_tabs.size(); ++i)
        if (m_tabs[i].id == id) return static_cast<int>(i);
    return -1;
}

// A project needs a recovery snapshot when it holds work that is in no saved
// file: it was never saved, or it changed since its last save. A saved,
// unchanged project is already safe in its own .koma file.
bool WorkspaceState::tabNeedsSnapshot(const Tab& tab) const
{
    return tab.path.isEmpty() || tab.document->isModified();
}

QVariantList WorkspaceState::projectTabs() const
{
    QVariantList result;
    for (const auto& tab : m_tabs) {
        QVariantMap item;
        item.insert(QStringLiteral("title"), tab.document->title());
        item.insert(QStringLiteral("modified"), tab.document->isModified());
        item.insert(QStringLiteral("id"), tab.id.toString(QUuid::WithoutBraces));
        item.insert(QStringLiteral("path"), tab.path);
        result.append(item);
    }
    return result;
}

// Points the workspace-facing properties at the active tab. Nothing is copied
// between tabs: the properties are views onto the tab that is now active.
void WorkspaceState::applyActiveTab()
{
    if (m_activeTab < 0 || m_activeTab >= static_cast<int>(m_tabs.size())) {
        const bool hadDocument = m_document != nullptr;
        const bool hadFile = !m_currentFile.isEmpty();
        m_document = nullptr;
        m_history = nullptr;
        m_currentFile.clear();
        if (hadDocument) emit documentChanged();
        if (hadFile) emit currentFileChanged();
        emit tabsChanged();
        return;
    }
    const auto& tab = m_tabs[static_cast<std::size_t>(m_activeTab)];
    m_document = tab.document;
    m_history = tab.history;
    m_currentFile = tab.path;
    const bool toolChanged = m_activeTool != tab.tool;
    const bool zoomChanged_ = !qFuzzyCompare(m_zoom, tab.zoom);
    m_activeTool = tab.tool;
    m_zoom = tab.zoom;
    emit documentChanged();
    emit currentFileChanged();
    emit tabsChanged();
    emit selectionChanged();
    if (toolChanged) emit activeToolChanged(m_activeTool);
    if (zoomChanged_) emit zoomChanged(m_zoom);
}

bool WorkspaceState::activateTab(int index)
{
    if (index < 0 || index >= static_cast<int>(m_tabs.size())) return false;
    if (index == m_activeTab) return true;
    if (strokeActive()) {
        emit fileErrorOccurred(QStringLiteral("Finish or cancel the current stroke before switching projects."));
        return false;
    }
    m_activeTab = index;
    applyActiveTab();
    return true;
}

void WorkspaceState::addDocument(CanvasDocument* document, const QString& path,
                                 const std::function<void(Tab&)>& prepare)
{
    document->setParent(this);
    auto* history = new UndoStack(this);
    connectLayerDeletion(document, history);
    if (document->layers()) {
        QPointer<UndoStack> historyGuard(history);
        QPointer<LayerModel> modelGuard(document->layers());
        document->layers()->setOrganizationRecorder(
            [historyGuard, modelGuard](const LayerOrganizationSnapshot& before,
                                       const LayerOrganizationSnapshot& after,
                                       const QString& label) {
                if (historyGuard && modelGuard)
                    historyGuard->recordOrganizationChange(modelGuard, before, after, label);
            });
        document->layers()->setLayerInsertionRecorder(
            [historyGuard, modelGuard](Layer* layer, int row, const QString& label) {
                if (historyGuard && modelGuard)
                    historyGuard->recordLayerInsertion(modelGuard, layer, row, label);
            });
        document->layers()->setLayerRemovalRecorder(
            [historyGuard, modelGuard](Layer* layer, int row, const QString& label) {
                if (!historyGuard || !modelGuard) return false;
                if (historyGuard->recordLayerRemoval(modelGuard, layer, row, label)) return true;
                // The layer is already detached. Keeping commands that may
                // refer to it would leave stale history, so clear the stack.
                historyGuard->clear();
                return false;
            });
    }
    connect(document, &CanvasDocument::titleChanged, this, &WorkspaceState::tabsChanged);
    connect(document, &CanvasDocument::modifiedChanged, this, &WorkspaceState::tabsChanged);
    connect(document, &CanvasDocument::selectionChanged, this, [this, document] {
        if (m_document == document) emit selectionChanged();
    });
    Tab tab = makeTab(document, history, path);
    if (prepare) prepare(tab);
    m_tabs.push_back(tab);
    activateTab(static_cast<int>(m_tabs.size()) - 1);
    saveSession();
}

bool WorkspaceState::closeTab(int index, bool discard)
{
    if (index < 0 || index >= static_cast<int>(m_tabs.size()) || strokeActive()) return false;
    const auto tab = m_tabs[static_cast<std::size_t>(index)];
    if (tab.history->strokeActive() || (tab.document->isModified() && !discard)) return false;
    const int previousActive = m_activeTab;
    m_tabs.erase(m_tabs.begin() + index);
    tab.history->deleteLater(); tab.document->deleteLater();
    bool activated = false;
    if (m_tabs.empty()) {
        m_activeTab = -1;
        applyActiveTab();
        activated = true;
    } else {
        int next = previousActive;
        if (next < 0) next = 0;
        else if (index < next) --next;
        else if (index == next) next = std::min(index, static_cast<int>(m_tabs.size()) - 1);
        m_activeTab = -1;
        activated = activateTab(next);
    }
    // The project is closed: it was saved, or the user explicitly chose not
    // to keep its changes. Its recovery snapshot is now obsolete. A failure
    // here only leaves an extra recovery entry behind, never loses work.
    QString ignored;
    dropRecoveryEntriesForTabs({tab.id.toString(QUuid::WithoutBraces)}, &ignored);
    saveSession();
    return activated;
}

static QString localPathFromQml(const QString& input)
{
    // Local files, file:// URLs and Android content:// document URIs all reach
    // the workspace; only remote schemes are rejected here.
    return platform::FileAccess::normalizedPath(input);
}

void WorkspaceState::associateWithKomaFiles()
{
#if defined(Q_OS_WIN)
    const QString exePath = FileAssociation::currentExecutablePath();
    if (exePath.isEmpty()) {
        emit fileAssociationCompleted(QStringLiteral("Could not determine where KomaPaint is installed."), false);
        return;
    }
    QString error;
    if (FileAssociation::registerAssociation(exePath, &error)) {
        emit fileAssociationCompleted(QStringLiteral("Double-clicking a .koma file will now open it in this KomaPaint."), true);
        return;
    }
    emit fileAssociationCompleted(error, false);
#else
    emit fileAssociationCompleted(QStringLiteral("The .koma file association is only supported on Windows."), false);
#endif
}

void WorkspaceState::replaceDocument(CanvasDocument* next)
{
    addDocument(next, {}, [this](Tab& tab) {
        // Global defaults are consulted when a project is created. Once the
        // tab exists, its tool is stored and restored independently.
        tab.tool = m_defaultTool;
    });
}

bool WorkspaceState::newDocument(int width, int height, bool transparent, const QColor& background)
{
    if (strokeActive()) return false;
    if (!CanvasDocument::validSize(QSize(width, height)) || !background.isValid()
        || background.alpha() != 255) return false;
    auto* next = new CanvasDocument(this);
    next->setSize(QSize(width, height));
    next->setBackgroundColor(background);
    next->setTransparentBackground(transparent);
    next->setModified(false);
    replaceDocument(next);
    return true;
}

bool WorkspaceState::newProject(const QString& name, int width, int height, bool transparent,
                                const QString& backgroundColor, qreal dpi)
{
    qDebug() << "[NewProject] WorkspaceState::newProject() called:"
             << "name=" << name << "width=" << width << "height=" << height
             << "transparent=" << transparent << "bgColor=" << backgroundColor << "dpi=" << dpi;

    if (strokeActive()) {
        m_creationError = QStringLiteral("Finish or cancel the current stroke before creating a project.");
        emit creationErrorChanged();
        return false;
    }

    // Delegates validation and construction to the creation service so the
    // current project is never left in a partially-constructed state.
    auto* doc = m_creationService->createDocument(name, width, height, transparent,
                                                  backgroundColor, dpi);
    if (!doc) {
        m_creationError = m_creationService->creationError();
        qDebug() << "[NewProject] REJECTED:" << m_creationError;
        emit creationErrorChanged();
        return false;
    }

    qDebug() << "[NewProject] CanvasDocument created:" << doc
             << "size=" << doc->width() << "x" << doc->height()
             << "dpi=" << doc->dpi() << "transparent=" << doc->hasTransparentBackground();

    m_creationError = QString();
    emit creationErrorChanged();

    doc->setParent(this);
    replaceDocument(doc);
    qDebug() << "[NewProject] replaceDocument done, returning true";
    return true;
}

bool WorkspaceState::saveToPath(const QString& pathOrUrl)
{
    if (!m_document || !m_history || m_activeTab < 0) {
        emit fileErrorOccurred(QStringLiteral("There is no open project to save."));
        return false;
    }
    if (strokeActive()) { emit fileErrorOccurred(QStringLiteral("Finish or cancel the current stroke before saving.")); return false; }
    QString path;
    if (pathOrUrl.isEmpty()) {
        // Bare save: reuse the current file if there is one.
        path = m_currentFile;
        if (path.isEmpty()) { emit fileErrorOccurred(QStringLiteral("No filename was given.")); return false; }
    } else {
        path = localPathFromQml(pathOrUrl);
        if (path.isEmpty()) { emit fileErrorOccurred(QStringLiteral("\"%1\" is not a local file path or document URI.").arg(pathOrUrl)); return false; }
    }
    const bool contentTarget = platform::FileAccess::isContentUri(path);
    // Store an absolute path so recovery can re-associate the tab after a
    // restart from a different working directory. SAF URIs are already
    // absolute identities and must not be passed through QFileInfo.
    if (!contentTarget) path = QFileInfo(path).absoluteFilePath();
    // Two tabs must never be bound to one file: saving one would silently
    // replace what the other believes is on disk.
    const int other = tabIndexForPath(path);
    if (other >= 0 && other != m_activeTab) {
        emit fileErrorOccurred(QStringLiteral("\"%1\" is open in another tab. Choose a different name, or close that tab first.")
                                   .arg(platform::FileAccess::displayName(path)));
        return false;
    }
    QString error;
    if (contentTarget) {
        // SAF documents cannot be replaced atomically. Build the complete
        // .koma in a private temporary file first, then publish its bytes to
        // the provider-selected document. A serialization failure never
        // touches the user's existing document.
        QTemporaryDir staging;
        if (!staging.isValid()) { emit fileErrorOccurred(QStringLiteral("The project could not be prepared for saving.")); return false; }
        const QString staged = staging.filePath(QStringLiteral("project.koma"));
        if (!DocumentFile::save(*m_document, staged, &error)
            || !platform::FileAccess::copyToContentUri(staged, path, &error)) {
            emit fileErrorOccurred(error);
            return false;
        }
    } else if (!DocumentFile::save(*m_document, path, &error)) {
        emit fileErrorOccurred(error);
        return false;
    }
    if (contentTarget) platform::FileAccess::preserveAccess(path);
    const bool changed = m_currentFile != path;
    m_currentFile = path;
    auto& tab = m_tabs[static_cast<std::size_t>(m_activeTab)];
    tab.path = path;
    tab.savedHash = fileDigest(path);
    if (m_document->title().isEmpty() || m_document->title() == QStringLiteral("Untitled"))
        m_document->setTitle(QFileInfo(platform::FileAccess::displayName(path)).completeBaseName());
    m_document->setModified(false);
    if (changed) emit currentFileChanged();
    emit tabsChanged();
    // The save succeeded, so this project's recovery snapshot is obsolete.
    // It was kept until this point on purpose.
    QString ignored;
    dropRecoveryEntriesForTabs({tab.id.toString(QUuid::WithoutBraces)}, &ignored);
    saveSession();
    return true;
}

bool WorkspaceState::openFromPath(const QString& pathOrUrl)
{
    if (strokeActive()) { emit fileErrorOccurred(QStringLiteral("Finish or cancel the current stroke before opening a file.")); return false; }
    const QString requested = localPathFromQml(pathOrUrl);
    if (requested.isEmpty()) { emit fileErrorOccurred(QStringLiteral("No readable filename was given.")); return false; }
    const bool contentSource = platform::FileAccess::isContentUri(requested);
    if (contentSource) platform::FileAccess::preserveAccess(requested);
    const QString path = contentSource ? requested : QFileInfo(requested).absoluteFilePath();
    // A file that is already open is shown, not opened a second time.
    const int existing = tabIndexForPath(path);
    if (existing >= 0) return activateTab(existing);
    QString error;
    const QString readPath = contentSource
        ? platform::FileAccess::materializeForRead(requested, &error) : path;
    if (readPath.isEmpty()) { emit fileErrorOccurred(error); return false; }
    CanvasDocument* next = DocumentFile::open(readPath, &error);
    if (!next) { emit fileErrorOccurred(error); return false; }
    // Keep the SAF URI as the project identity so Save writes back to the same
    // provider document; the cache copy is only the read-side staging file.
    addDocument(next, path);
    return true;
}

bool WorkspaceState::openPath(const QString& pathOrUrl)
{
    const QString requested = localPathFromQml(pathOrUrl);
    if (requested.isEmpty()) {
        emit fileErrorOccurred(QStringLiteral("No readable filename was given."));
        return false;
    }
    const QString path = platform::FileAccess::isContentUri(requested)
        ? requested : QFileInfo(requested).absoluteFilePath();
    if (platform::FileAccess::isContentUri(path))
        platform::FileAccess::preserveAccess(path);
    // Providers may supply an opaque name and a generic MIME. Sniff the
    // fixed native signature as well; this is identification only, the native
    // reader still verifies version, checksum and the full document.
    if (platform::FileAccess::suffix(path) == QStringLiteral("koma")
        || platform::FileAccess::mimeType(path) == QStringLiteral("application/x-komapaint"))
        return openFromPath(path);
    QFile probe(path);
    if (probe.open(QIODevice::ReadOnly) && DocumentFile::hasNativeHeader(probe.read(9)))
        return openFromPath(path);
    // Let the import path materialize a SAF URI once, with a user-facing error
    // if the provider cannot provide the bytes.
    if (platform::FileAccess::isContentUri(path)
        || isSupportedImageFile(path)) {
        return openImageFilesAsDocuments(QVariantList{QVariant(path)});
    }
    emit fileErrorOccurred(QStringLiteral("\"%1\" is neither a KomaPaint project nor an image this build can read. Supported image formats: %2.")
                               .arg(platform::FileAccess::displayName(path), supportedImageFormatsText()));
    return false;
}

bool WorkspaceState::isSupportedImageFile(const QString& pathOrUrl) const
{
    const QString requested = localPathFromQml(pathOrUrl);
    if (requested.isEmpty()) return false;
    const QFileInfo info(requested);
    if (!info.exists() || !info.isFile() || !info.isReadable()) return false;
    QImageReader reader(requested);
    reader.setDecideFormatFromContent(true);
    return reader.canRead();
}

QString WorkspaceState::supportedImageFormatsText() const
{
    return ImageImportService::supportedFormatsText();
}

QString WorkspaceState::supportedImageFileFilter() const
{
    QStringList patterns;
    for (const QString& extension : ImageImportService::supportedImageExtensions())
        patterns.append(QStringLiteral("*.%1").arg(extension));
    if (patterns.isEmpty()) patterns << QStringLiteral("*.png") << QStringLiteral("*.jpg")
                                    << QStringLiteral("*.jpeg") << QStringLiteral("*.bmp");
    return QStringLiteral("Images (%1)").arg(patterns.join(QLatin1Char(' ')));
}

void WorkspaceState::enqueueImageImport(const QString& path, const QString& displayName,
                                        bool openAsDocument, CanvasDocument* document,
                                        UndoStack* history, bool hasCenter,
                                        qreal centerX, qreal centerY)
{
    if (!m_imageImports) return;
    PendingImageImport pending;
    pending.path = QFileInfo(path).absoluteFilePath();
    pending.displayName = displayName.isEmpty() ? QFileInfo(path).fileName() : displayName;
    pending.document = document;
    pending.history = history;
    pending.openAsDocument = openAsDocument;
    pending.hasCenter = hasCenter;
    pending.centerX = centerX;
    pending.centerY = centerY;
    pending.requestId = m_imageImports->enqueue(pending.path);
    m_pendingImageImports.insert(pending.requestId, pending);
}

bool WorkspaceState::importImageFiles(const QVariantList& urls, qreal centerX, qreal centerY)
{
    if (!m_document || !m_history) {
        emit fileErrorOccurred(QStringLiteral("There is no illustration open to import into. Open or create one first."));
        return false;
    }
    if (strokeActive()) {
        emit fileErrorOccurred(QStringLiteral("Finish or cancel the current stroke before importing an image."));
        return false;
    }
    if (urls.isEmpty()) {
        emit fileErrorOccurred(QStringLiteral("No image files were given."));
        return false;
    }
    if (m_pendingImageImports.isEmpty()) {
        m_imageImportErrors.clear();
        m_imageImportsSucceeded = 0;
        m_imageImportsFailed = 0;
        m_imageImportsExtended = 0;
        m_imageImportsOpening = false;
        m_imageImportErrors.clear();
    }
    const bool hasCenter = centerX >= 0.0 && centerY >= 0.0;
    int accepted = 0;
    for (const QVariant& value : urls) {
        const QString requested = localPathFromQml(value.toString());
        if (requested.isEmpty()) {
            ++m_imageImportsFailed;
            m_imageImportErrors.append(QStringLiteral("\"%1\" is not a local image file or document URI.").arg(value.toString()));
            continue;
        }
        QString readError;
        const QString path = platform::FileAccess::materializeForRead(requested, &readError);
        if (path.isEmpty()) {
            ++m_imageImportsFailed;
            m_imageImportErrors.append(readError.isEmpty()
                ? QStringLiteral("\"%1\" could not be read.").arg(value.toString()) : readError);
            continue;
        }
        if (!isSupportedImageFile(path)) {
            // The reader's own error is more specific when the file exists but
            // its plugin is missing; isSupportedImageFile keeps the drop path
            // responsive, so report the supported list here.
            ++m_imageImportsFailed;
            m_imageImportErrors.append(QStringLiteral("\"%1\" is not an image this KomaPaint build can read. Supported formats: %2.")
                                           .arg(platform::FileAccess::displayName(requested), supportedImageFormatsText()));
            continue;
        }
        enqueueImageImport(path, platform::FileAccess::displayName(requested), false,
                           m_document, m_history, hasCenter, centerX, centerY);
        ++accepted;
    }
    if (!accepted) {
        finishImageImportIfIdle();
        return false;
    }
    m_imageImportStatus = accepted == 1
        ? QStringLiteral("Importing image...")
        : QStringLiteral("Importing %1 images...").arg(accepted);
    emit imageImportStateChanged();
    return true;
}

bool WorkspaceState::openImageFilesAsDocuments(const QVariantList& urls)
{
    if (urls.isEmpty()) {
        emit fileErrorOccurred(QStringLiteral("No image files were given."));
        return false;
    }
    if (strokeActive()) {
        emit fileErrorOccurred(QStringLiteral("Finish or cancel the current stroke before opening an image as a new illustration."));
        return false;
    }
    if (m_pendingImageImports.isEmpty()) {
        m_imageImportErrors.clear();
        m_imageImportsSucceeded = 0;
        m_imageImportsFailed = 0;
        m_imageImportsExtended = 0;
        m_imageImportsOpening = true;
    } else {
        // Mixed operations are possible only if a second drop arrives while
        // the first is decoding. Summarise generically below.
        m_imageImportsOpening = false;
    }
    int accepted = 0;
    for (const QVariant& value : urls) {
        const QString requested = localPathFromQml(value.toString());
        if (requested.isEmpty()) {
            ++m_imageImportsFailed;
            m_imageImportErrors.append(QStringLiteral("\"%1\" is not a local image file or document URI.").arg(value.toString()));
            continue;
        }
        QString readError;
        const QString path = platform::FileAccess::materializeForRead(requested, &readError);
        if (path.isEmpty()) {
            ++m_imageImportsFailed;
            m_imageImportErrors.append(readError.isEmpty()
                ? QStringLiteral("\"%1\" could not be read.").arg(value.toString()) : readError);
            continue;
        }
        if (!isSupportedImageFile(path)) {
            ++m_imageImportsFailed;
            m_imageImportErrors.append(QStringLiteral("\"%1\" is not an image this KomaPaint build can read. Supported formats: %2.")
                                           .arg(platform::FileAccess::displayName(requested), supportedImageFormatsText()));
            continue;
        }
        // Opening an image as a new illustration still has to fit the
        // document model's maximum canvas. Importing into an existing
        // illustration does not: that path keeps the source resolution in a
        // layer whose storage may extend beyond the canvas.
        enqueueImageImport(path, platform::FileAccess::displayName(requested), true,
                           nullptr, nullptr, false, 0.0, 0.0);
        ++accepted;
    }
    if (!accepted) {
        finishImageImportIfIdle();
        return false;
    }
    m_imageImportStatus = accepted == 1
        ? QStringLiteral("Opening image...")
        : QStringLiteral("Opening %1 images...").arg(accepted);
    emit imageImportStateChanged();
    return true;
}

bool WorkspaceState::openDroppedFiles(const QVariantList& urls)
{
    if (urls.isEmpty()) return false;
    if (strokeActive()) {
        emit fileErrorOccurred(QStringLiteral("Finish or cancel the current stroke before opening dropped files."));
        return false;
    }
    QStringList projects;
    QStringList images;
    QStringList unsupported;
    for (const QVariant& value : urls) {
        const QString path = localPathFromQml(value.toString());
        if (path.isEmpty()) {
            unsupported.append(value.toString());
            continue;
        }
        if (platform::FileAccess::suffix(path) == QStringLiteral("koma")
            || platform::FileAccess::mimeType(path) == QStringLiteral("application/x-komapaint")) {
            projects.append(path);
        } else if (platform::FileAccess::isContentUri(path) || isSupportedImageFile(path)) {
            // A SAF image URI is validated after materialization by the import
            // path; its provider metadata is not a local QFileInfo.
            images.append(path);
        } else {
            unsupported.append(platform::FileAccess::displayName(path));
        }
    }
    bool opened = false;
    for (const QString& project : projects) opened = openFromPath(project) || opened;
    if (!images.isEmpty()) {
        QVariantList imageValues;
        imageValues.reserve(images.size());
        for (const QString& image : images) imageValues.append(image);
        opened = openImageFilesAsDocuments(imageValues) || opened;
    }
    if (!unsupported.isEmpty()) {
        emit fileErrorOccurred(QStringLiteral("These dropped files are not KomaPaint projects or supported images: %1. Supported image formats: %2.")
                                   .arg(unsupported.join(QStringLiteral(", ")), supportedImageFormatsText()));
    }
    return opened;
}

void WorkspaceState::handleImageLoaded(quint64 requestId, const QString& path,
                                       const QImage& image, const QString& error)
{
    const auto found = m_pendingImageImports.find(requestId);
    if (found == m_pendingImageImports.end()) {
        if (m_imageImports) m_imageImports->imageHandled(requestId);
        return;
    }
    PendingImageImport pending = found.value();
    m_pendingImageImports.erase(found);
    Q_UNUSED(path);   // the local path may be a cache copy; displayName is the source

    QString failure = error;
    if (failure.isEmpty() && image.isNull())
        failure = QStringLiteral("\"%1\" could not be decoded.").arg(pending.displayName);
    if (!failure.isEmpty()) {
        ++m_imageImportsFailed;
        m_imageImportErrors.append(failure);
    } else {
        QString operationError;
        bool ok = false;
        try {
            ok = pending.openAsDocument
                ? openLoadedImageAsDocument(pending, image, &operationError)
                : importLoadedImage(pending, image, &operationError);
        } catch (const std::bad_alloc&) {
            ok = false;
            operationError = QStringLiteral("There is not enough available memory to place \"%1\". No artwork was changed.")
                                 .arg(pending.displayName);
        } catch (const std::length_error&) {
            ok = false;
            operationError = QStringLiteral("\"%1\" is too large to place in this illustration. No artwork was changed.")
                                 .arg(pending.displayName);
        } catch (const std::exception& exception) {
            ok = false;
            operationError = QStringLiteral("\"%1\" could not be imported: %2")
                                 .arg(pending.displayName, QString::fromUtf8(exception.what()));
        }
        if (!ok) {
            ++m_imageImportsFailed;
            m_imageImportErrors.append(operationError.isEmpty()
                ? QStringLiteral("\"%1\" could not be imported.").arg(pending.displayName)
                : operationError);
        } else {
            ++m_imageImportsSucceeded;
        }
    }

    // Decode the next dropped file only after this image has been placed (or
    // rejected), so a multi-file import never holds two full decoded images.
    if (m_imageImports) m_imageImports->imageHandled(requestId);

    if (m_pendingImageImports.isEmpty()) {
        finishImageImportIfIdle();
        return;
    }
    m_imageImportStatus = m_imageImportsOpening
        ? QStringLiteral("Opening %1 image(s) still...").arg(m_pendingImageImports.size())
        : QStringLiteral("Importing %1 image(s) still...").arg(m_pendingImageImports.size());
    emit imageImportStateChanged();
}

bool WorkspaceState::importLoadedImage(const PendingImageImport& pending, const QImage& source,
                                       QString* error)
{
    CanvasDocument* document = pending.document.data();
    UndoStack* history = pending.history.data();
    if (!document || !history) {
        if (error) *error = QStringLiteral("The illustration was closed before \"%1\" finished loading. The file on disk was not changed.")
                                .arg(pending.displayName);
        return false;
    }
    const bool tabAlive = std::any_of(m_tabs.begin(), m_tabs.end(), [document](const Tab& tab) {
        return tab.document == document;
    });
    if (!tabAlive) {
        if (error) *error = QStringLiteral("The illustration was closed before \"%1\" finished loading. The file on disk was not changed.")
                                .arg(pending.displayName);
        return false;
    }
    if (history->strokeActive()) {
        if (error) *error = QStringLiteral("Finish or cancel the current stroke before importing \"%1\".")
                                .arg(pending.displayName);
        return false;
    }
    if (!document->layers()) {
        if (error) *error = QStringLiteral("The illustration has no layer list to receive \"%1\".").arg(pending.displayName);
        return false;
    }
    const QSize documentSize = document->size();
    if (!CanvasDocument::validSize(documentSize)) {
        if (error) *error = QStringLiteral("The illustration has an invalid canvas size.");
        return false;
    }

    // Keep every source pixel at its original resolution. When the image is
    // larger than the canvas, the layer's storage rectangle grows to hold the
    // whole image; the document canvas and the view show the usual canvas
    // rectangle, and no resampling happens. This is the same layer/storage
    // model used by the file format, so the pixels survive save/reopen.
    TileRect storage = document->layers()->storageBounds();
    storage.left = std::min(storage.left, std::int64_t{0});
    storage.top = std::min(storage.top, std::int64_t{0});
    storage.right = std::max(storage.right, static_cast<std::int64_t>(documentSize.width()));
    storage.bottom = std::max(storage.bottom, static_cast<std::int64_t>(documentSize.height()));
    const int maxX = std::max(0, documentSize.width() - source.width());
    const int maxY = std::max(0, documentSize.height() - source.height());
    QPoint topLeft(maxX / 2, maxY / 2);
    if (pending.hasCenter && maxX > 0 && maxY > 0) {
        const double wantedX = std::clamp(pending.centerX - source.width() / 2.0,
                                          0.0, static_cast<double>(maxX));
        const double wantedY = std::clamp(pending.centerY - source.height() / 2.0,
                                          0.0, static_cast<double>(maxY));
        topLeft = QPoint(int(std::lround(wantedX)), int(std::lround(wantedY)));
    }

    storage.right = std::max(storage.right,
                             std::int64_t(topLeft.x()) + std::int64_t(source.width()));
    storage.bottom = std::max(storage.bottom,
                              std::int64_t(topLeft.y()) + std::int64_t(source.height()));
    auto layer = std::make_unique<Layer>(imageLayerName(pending.displayName));
    layer->tiles().setDocumentBudget(document->layers()->documentBudget());
    layer->materialTiles().setDocumentBudget(document->layers()->documentBudget());
    if (!layer->tiles().resizeEmpty(storage)
        || !layer->materialTiles().resizeEmpty(storage)) {
        if (error) *error = QStringLiteral("\"%1\" has layer bounds this document cannot represent. No artwork was changed.")
                                .arg(pending.displayName);
        return false;
    }
    QString writeError;
    if (!writeImageIntoLayer(layer.get(), source, topLeft, &writeError)) {
        if (error) *error = writeError;
        return false;
    }

    auto* model = document->layers();
    if (!model->expandStorage(storage)) {
        if (error) *error = QStringLiteral("\"%1\" could not be placed at its original resolution in this document. No artwork was changed.")
                                .arg(pending.displayName);
        return false;
    }
    const int active = model->activeLayerIndex();
    int row = active >= 0 ? std::min(active, model->rowCount()) : 0;
    quint64 groupId = 0;
    if (const Layer* activeLayer = model->layerAt(active)) {
        const quint64 candidate = activeLayer->groupId();
        // A normal folder receives the import at the active row. A reference
        // folder cannot: the imported artwork must remain editable, so the new
        // layer goes to the root and is appended where it cannot split a
        // folder's contiguous block.
        if (candidate != 0 && !model->groupEffectivelyReference(candidate)) {
            groupId = candidate;
            // Insert after the folder's last descendant; an empty nested folder
            // resolves to its nearest non-empty ancestor instead of the
            // document end, which would split the ancestor's block.
            row = model->insertionRowForGroup(candidate);
        } else if (candidate != 0) {
            row = model->rowCount();
        }
    }
    layer->setGroupId(groupId);
    Layer* adopted = layer.get();
    if (!model->insertLayer(row, adopted)) {
        if (error) *error = QStringLiteral("\"%1\" could not be added to the layer list. No artwork was changed.")
                                .arg(pending.displayName);
        return false;
    }
    layer.release();
    if (!history->recordLayerInsertion(model, adopted, row, QStringLiteral("Import image"))) {
        // Roll back our own insertion without letting the normal layer-deletion
        // guard clear the rest of the artist's history. The image was never
        // made visible, so the document is unchanged.
        m_expectedLayerRemoval = true;
        Layer* detached = model->takeLayer(model->rowOf(adopted));
        m_expectedLayerRemoval = false;
        delete detached;
        if (error) *error = QStringLiteral("\"%1\" could not be recorded in undo history, so it was not imported. No artwork was changed.")
                                .arg(pending.displayName);
        return false;
    }
    if (source.width() > documentSize.width() || source.height() > documentSize.height())
        ++m_imageImportsExtended;
    return true;
}

bool WorkspaceState::openLoadedImageAsDocument(const PendingImageImport& pending, const QImage& image, QString* error)
{
    if (strokeActive()) {
        if (error) *error = QStringLiteral("Finish or cancel the current stroke before opening \"%1\" as a new illustration.")
                                .arg(pending.displayName);
        return false;
    }
    if (!CanvasDocument::validSize(image.size())) {
        if (error) *error = QStringLiteral("\"%1\" is %2 x %3 pixels, which is larger than KomaPaint's maximum canvas for a standalone illustration. Use File > Import > Image to place it at original resolution in an existing illustration.")
                                .arg(pending.displayName)
                                .arg(image.width())
                                .arg(image.height());
        return false;
    }
    auto document = std::make_unique<CanvasDocument>(this);
    document->setSize(image.size());
    document->setTransparentBackground(true);
    document->setTitle(QFileInfo(pending.displayName).completeBaseName());
    auto* layer = document->layers()->layerAt(0);
    if (!layer) {
        if (error) *error = QStringLiteral("\"%1\" could not be opened because the new illustration has no layer.")
                                .arg(pending.displayName);
        return false;
    }
    layer->setName(imageLayerName(pending.displayName));
    QString writeError;
    if (!writeImageIntoLayer(layer, image, QPoint(0, 0), &writeError)) {
        if (error) *error = writeError;
        return false;
    }
    document->setModified(true);
    addDocument(document.release(), {});
    return true;
}

void WorkspaceState::finishImageImportIfIdle()
{
    if (!m_pendingImageImports.isEmpty()) return;
    QString summary;
    if (m_imageImportsSucceeded > 0) {
        if (m_imageImportsOpening) {
            summary = m_imageImportsSucceeded == 1
                ? QStringLiteral("Opened the image as a new illustration.")
                : QStringLiteral("Opened %1 images as new illustrations.").arg(m_imageImportsSucceeded);
        } else {
            summary = m_imageImportsSucceeded == 1
                ? QStringLiteral("Imported the image as a new layer.")
                : QStringLiteral("Imported %1 images as new layers.").arg(m_imageImportsSucceeded);
        }
        if (m_imageImportsExtended > 0) {
            summary += m_imageImportsExtended == 1
                ? QStringLiteral(" It was kept at its original resolution; the layer extends beyond the canvas.")
                : QStringLiteral(" %1 were kept at their original resolution; those layers extend beyond the canvas.").arg(m_imageImportsExtended);
        }
    }
    if (!m_imageImportErrors.isEmpty())
        emit fileErrorOccurred(m_imageImportErrors.join(QStringLiteral("\n\n")));
    if (!summary.isEmpty()) emit imageImportFinished(summary);
    m_imageImportStatus.clear();
    m_imageImportErrors.clear();
    m_imageImportsSucceeded = 0;
    m_imageImportsFailed = 0;
    m_imageImportsExtended = 0;
    m_imageImportsOpening = false;
    emit imageImportStateChanged();
}

// ------------------------------------------------------------ view state

void WorkspaceState::storeActiveView(qreal zoom, qreal centerX, qreal centerY)
{
    if (m_activeTab < 0 || m_activeTab >= static_cast<int>(m_tabs.size())) return;
    if (!std::isfinite(zoom) || !std::isfinite(centerX) || !std::isfinite(centerY)) return;
    auto& tab = m_tabs[static_cast<std::size_t>(m_activeTab)];
    tab.viewCenter = QPointF(centerX, centerY);
    tab.hasView = true;
    setZoom(zoom);
}

bool WorkspaceState::activeViewStored() const
{
    return m_activeTab >= 0 && m_activeTab < static_cast<int>(m_tabs.size())
        && m_tabs[static_cast<std::size_t>(m_activeTab)].hasView;
}

QPointF WorkspaceState::activeViewCenter() const
{
    return activeViewStored() ? m_tabs[static_cast<std::size_t>(m_activeTab)].viewCenter : QPointF();
}

bool WorkspaceState::cycleToolGroup(const QString& actionId)
{
    const QStringList group = toolcycle::groupForAction(actionId);
    if (group.isEmpty()) return false;
    // A family of one palette tool lives in its sub-tools: Smart Fill is a fill
    // preset, so pressing G again walks the configured fill group.
    if (group.size() == 1 && group.contains(m_activeTool) && m_subTools
            && m_subTools->cycleExecutableFamily(toolcycle::executablesForAction(actionId))) {
        return true;
    }
    setActiveTool(toolcycle::nextTool(group, m_activeTool));
    return true;
}

void WorkspaceState::setActiveTool(const QString& tool)
{
    // Keep legacy/session tool identifiers intact. The palette prevents users
    // selecting unavailable tools; accepting a stored identifier avoids
    // rewriting older session data or breaking programmatic integrations.
    if (tool.isEmpty() || m_activeTool == tool) return;
    m_activeTool = tool;
    if (m_activeTab >= 0 && m_activeTab < static_cast<int>(m_tabs.size()))
        m_tabs[static_cast<std::size_t>(m_activeTab)].tool = tool;
    emit activeToolChanged(m_activeTool);
}

void WorkspaceState::setCanvasViewport(QObject* viewport)
{
    if (m_canvasViewport == viewport) return;
    m_canvasViewport = viewport;
    emit canvasViewportChanged();
}

void WorkspaceState::setDefaultTool(const QString& tool)
{
    const bool supported = m_subTools->usesSubTools(tool) || tool == QStringLiteral("zoom")
        || tool == QStringLiteral("hand") || tool == QStringLiteral("eyedropper");
    if (!supported || m_defaultTool == tool) return;
    m_defaultTool = tool;
    if (m_tabs.empty()) setActiveTool(tool);
    emit defaultToolChanged(m_defaultTool);
}

void WorkspaceState::setBrushEngine(const QString& engine)
{
    const QString normalized = BrushSettings::normalizeBrushEngine(engine);
    if (normalized == QStringLiteral("realistic") && !m_realisticEngineEnabled) {
        emit realisticEngineLocked();
        return;
    }
    if (m_brushEngine == normalized && m_brush->brushEngine() == normalized) return;
    m_brushEngine = normalized;
    m_brush->setBrushEngine(normalized);
    emit brushEngineChanged(m_brushEngine);
}

void WorkspaceState::setRealisticEngineEnabled(bool enabled)
{
    if (!enabled && isRealisticEngine()) {
        emit realisticDisableBlocked();
        return;
    }
    if (m_realisticEngineEnabled == enabled) return;
    m_realisticEngineEnabled = enabled;
    emit realisticEngineEnabledChanged(m_realisticEngineEnabled);
}

void WorkspaceState::openBrushEngineSettings()
{
    emit openBrushEngineSettingsRequested();
}

void WorkspaceState::setZoom(qreal z)
{
    if (!std::isfinite(z)) return;
    z = qBound(6.25, z, 6400.0);
    if (m_activeTab >= 0 && m_activeTab < static_cast<int>(m_tabs.size()))
        m_tabs[static_cast<std::size_t>(m_activeTab)].zoom = z;
    if (qFuzzyCompare(z, m_zoom)) return;
    m_zoom = z;
    emit zoomChanged(z);
}

// --------------------------------------------------------------- recovery

bool WorkspaceState::initializeRecovery(const QString& directory)
{
    if (directory.isEmpty() || !QDir().mkpath(directory)) return false;
    auto lock = std::make_unique<QLockFile>(QDir(directory).filePath(QStringLiteral("workspace.lock")));
    if (!lock->tryLock(0)) return false;
    m_recoveryDirectory = directory;
    m_recoveryLock = std::move(lock);
    loadPendingRecovery();
    emit recoveryAvailableChanged();
    emit recoveryEntriesChanged();
    return true;
}

void WorkspaceState::loadPendingRecovery()
{
    m_pendingRecovery.clear();
    m_recoveryActiveId.clear();
    const QDir dir(m_recoveryDirectory);
    // A temporary file left by an interrupted write was never committed and
    // is never valid data. QSaveFile names them "<target>.XXXXXX".
    for (const auto& info : dir.entryInfoList({QStringLiteral("*.koma.*"), kIndexName + QStringLiteral(".*")}, QDir::Files))
        QFile::remove(info.absoluteFilePath());

    auto originalStateFor = [](const QString& path, const QByteArray& origin) {
        if (path.isEmpty()) return QString();
        if (!QFile::exists(path)) return QStringLiteral("missing");
        return origin.size() == 64 && fileDigest(path) == origin ? QStringLiteral("unchanged") : QStringLiteral("changed");
    };

    IndexData index;
    if (readWorkspaceIndex(dir, &index)) {
        // A valid index is the newest committed recovery state. Snapshots it
        // does not reference are leftovers from an interrupted pass or from a
        // completed index replacement; they are safe to remove now.
        QSet<QString> referenced;
        for (const auto& item : index.entries) referenced.insert(item.value(QStringLiteral("snapshot")).toString());
        for (const auto& info : dir.entryInfoList({QStringLiteral("*.koma")}, QDir::Files))
            if (!referenced.contains(info.fileName())) QFile::remove(info.absoluteFilePath());
        m_recoveryActiveId = index.activeId;
        int counter = 0;
        for (const auto& item : index.entries) {
            RecoveryEntry entry;
            entry.json = item;
            entry.key = item.value(QStringLiteral("snapshot")).toString();
            if (entry.key.isEmpty()) entry.key = QStringLiteral("entry-%1").arg(counter);
            ++counter;
            entry.tabId = QUuid(item.value(QStringLiteral("id")).toString());
            entry.typeId = item.value(QStringLiteral("type")).toString();
            entry.path = item.value(QStringLiteral("path")).toString();
            entry.title = item.value(QStringLiteral("title")).toString();
            if (entry.title.isEmpty())
                entry.title = entry.path.isEmpty() ? QStringLiteral("Unsaved project")
                                                   : QFileInfo(platform::FileAccess::displayName(entry.path)).completeBaseName();
            const QFileInfo snapshot(dir.filePath(entry.key));
            entry.snapshotTime = QDateTime::fromString(item.value(QStringLiteral("savedAt")).toString(), Qt::ISODate);
            if (!entry.snapshotTime.isValid() && snapshot.exists()) entry.snapshotTime = snapshot.lastModified();
            entry.originalState = originalStateFor(entry.path, item.value(QStringLiteral("originSha256")).toString().toLatin1());
            if (bareSnapshotName(entry.key) && snapshot.exists()) entry.status = QStringLiteral("ready");
            else { entry.status = QStringLiteral("damaged"); entry.message = QStringLiteral("The recovery snapshot file is missing."); }
            m_pendingRecovery.push_back(entry);
        }
        return;
    }

    // No usable index (damaged, or the very first index was never written).
    // Nothing is deleted. Every complete snapshot file in the folder is
    // offered on its own, so a damaged index cannot hide recoverable work.
    // The original file's location is unknown here, so these always recover
    // as separate, unsaved projects.
    const auto files = dir.entryInfoList({QStringLiteral("*.koma")}, QDir::Files, QDir::Time | QDir::Reversed);
    for (const auto& info : files) {
        const QString name = info.fileName();
        if (!strictSnapshotName(name)) continue;
        RecoveryEntry entry;
        entry.key = name;
        entry.tabId = QUuid(name.left(36));
        entry.snapshotTime = info.lastModified();
        entry.status = QStringLiteral("damaged");
        entry.message = QStringLiteral("This recovery snapshot is incomplete or damaged.");
        entry.title = QStringLiteral("Unsaved project");
        for (const auto& typeId : DocumentRecoveryRegistry::instance().typeIds()) {
            const auto* adapter = DocumentRecoveryRegistry::instance().adapterForType(typeId);
            QString error;
            std::unique_ptr<CanvasDocument> document;
            try { document.reset(adapter->open(info.absoluteFilePath(), &error)); }
            catch (const std::bad_alloc&) { document.reset(); }
            if (!document || !adapter->supports(*document)) continue;
            entry.typeId = typeId;
            if (!document->title().isEmpty()) entry.title = document->title();
            entry.status = QStringLiteral("ready");
            entry.message = QStringLiteral("The recovery index was damaged, so the original file location is unknown.");
            break;
        }
        QJsonObject item;
        item.insert(QStringLiteral("id"), entry.tabId.toString(QUuid::WithoutBraces));
        item.insert(QStringLiteral("type"), entry.typeId);
        item.insert(QStringLiteral("snapshot"), name);
        item.insert(QStringLiteral("sha256"), QString::fromLatin1(fileDigest(info.absoluteFilePath())));
        item.insert(QStringLiteral("path"), QString());
        item.insert(QStringLiteral("originSha256"), QString());
        item.insert(QStringLiteral("modified"), true);
        item.insert(QStringLiteral("title"), entry.title);
        item.insert(QStringLiteral("savedAt"), entry.snapshotTime.toUTC().toString(Qt::ISODate));
        entry.json = item;
        m_pendingRecovery.push_back(entry);
    }
}

QVariantList WorkspaceState::recoveryEntries() const
{
    QVariantList result;
    for (const auto& entry : m_pendingRecovery) {
        QVariantMap item;
        item.insert(QStringLiteral("key"), entry.key);
        item.insert(QStringLiteral("title"), entry.title);
        item.insert(QStringLiteral("saved"), !entry.path.isEmpty());
        item.insert(QStringLiteral("originalPath"), QDir::toNativeSeparators(entry.path));
        item.insert(QStringLiteral("fileName"), entry.path.isEmpty() ? QString() : platform::FileAccess::displayName(entry.path));
        item.insert(QStringLiteral("originalState"), entry.originalState);
        item.insert(QStringLiteral("snapshotTime"), entry.snapshotTime.isValid()
                        ? entry.snapshotTime.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm")) : QString());
        item.insert(QStringLiteral("status"), entry.status);
        item.insert(QStringLiteral("message"), entry.message);
        result.append(item);
    }
    return result;
}

void WorkspaceState::setRecoveryInterval(int minutes)
{
    m_recoveryTimer.stop();
    if (!m_recoveryLock) return;
    if (minutes == 5 || minutes == 10 || minutes == 15 || minutes == 30 || minutes == 60)
        m_recoveryTimer.start(minutes * 60000);
}

qint64 WorkspaceState::recoveryStorageAvailable() const
{
    if (m_storageProbe) return m_storageProbe();
    const QStorageInfo storage(m_recoveryDirectory);
    return storage.isValid() && storage.isReady() ? storage.bytesAvailable() : -1;
}

bool WorkspaceState::commitRecoveryIndex(const QList<QJsonObject>& entries, const QString& activeId, QString* error)
{
    auto fail = [error](const QString& message) { if (error) *error = message; return false; };
    QJsonArray projects;
    for (const auto& item : entries) projects.append(item);
    QJsonObject manifest;
    manifest.insert(QStringLiteral("version"), kIndexVersion);
    manifest.insert(QStringLiteral("active"), activeId);
    manifest.insert(QStringLiteral("projects"), projects);
    const auto manifestHash = QCryptographicHash::hash(QJsonDocument(manifest).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex();
    manifest.insert(QStringLiteral("sha256"), QString::fromLatin1(manifestHash));
    const auto bytes = QJsonDocument(manifest).toJson(QJsonDocument::Compact);
    QSaveFile file(QDir(m_recoveryDirectory).filePath(kIndexName));
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.flush())
        return fail(QStringLiteral("Could not write the workspace recovery index."));
#ifdef Q_OS_WIN
    if (_commit(file.handle()) != 0) return fail(QStringLiteral("Could not synchronize the workspace recovery index."));
#else
    if (::fsync(file.handle()) != 0) return fail(QStringLiteral("Could not synchronize the workspace recovery index."));
#endif
    if (m_recoveryFailureForTests == 2) return fail(QStringLiteral("Recovery index replacement failed (injected)."));
    if (!file.commit()) return fail(QStringLiteral("Could not replace the workspace recovery index."));
    return true;
}

bool WorkspaceState::persistWorkspace(const QStringList& discardIds, const QStringList& excludeIds)
{
    QString error;
    if (persistInternal(discardIds, excludeIds, &error)) return true;
    if (!error.isEmpty()) emit fileErrorOccurred(error);
    return false;
}

bool WorkspaceState::persistInternal(const QStringList& discardIds, const QStringList& excludeIds, QString* error)
{
    auto setError = [error](const QString& message) { if (error) *error = message; };
    if (!m_recoveryLock) {
        setError(QStringLiteral("The workspace recovery location is unavailable. The previous recovery state has not been changed."));
        return false;
    }
    if (strokeActive()) {
        setError(QStringLiteral("Finish or cancel the current stroke before saving recovery snapshots."));
        return false;
    }
    const QDir dir(m_recoveryDirectory);
    IndexData old;
    const bool hadValidIndex = readWorkspaceIndex(dir, &old);
    // Entries still waiting for a recovery decision are carried forward
    // untouched; the entries of live tabs are the ones this pass replaces.
    QSet<QString> pendingKeys;
    for (const auto& entry : m_pendingRecovery) pendingKeys.insert(entry.key);
    QHash<QString, QJsonObject> previousByTab;
    if (hadValidIndex) {
        for (const auto& item : old.entries) {
            if (pendingKeys.contains(item.value(QStringLiteral("snapshot")).toString())) continue;
            previousByTab.insert(item.value(QStringLiteral("id")).toString(), item);
        }
    }

    QStringList created;
    QStringList failures;
    QList<QJsonObject> entries;
    QString activeId;
    for (std::size_t i = 0; i < m_tabs.size(); ++i) {
        const auto& tab = m_tabs[i];
        const auto id = tab.id.toString(QUuid::WithoutBraces);
        // Explicitly given up by the user (Don't Save) or leaving the
        // workspace: no entry, and its old snapshot is removed after commit.
        if (discardIds.contains(id) || excludeIds.contains(id)) continue;
        if (!tabNeedsSnapshot(tab)) continue;
        const QString title = tab.document->title();
        // Each project is independent: when this one cannot be written, its
        // previous valid snapshot stays in the index and the others go on.
        auto keepPrevious = [&](const QString& reason) {
            failures.append(QStringLiteral("\"%1\": %2").arg(title, reason));
            const auto found = previousByTab.constFind(id);
            if (found == previousByTab.constEnd()) return;
            const auto name = found->value(QStringLiteral("snapshot")).toString();
            if (!bareSnapshotName(name) || !QFile::exists(dir.filePath(name))) return;
            entries.append(*found);
            if (static_cast<int>(i) == m_activeTab) activeId = id;
        };
        const auto* adapter = DocumentRecoveryRegistry::instance().adapterForType(tab.typeId);
        if (!adapter) {
            keepPrevious(QStringLiteral("the document type \"%1\" has no recovery serializer in this build.").arg(tab.typeId));
            continue;
        }
        // Do not start a snapshot that cannot fit: filling the disk would
        // also take away the room the user needs for a real Save.
        const quint64 needed = adapter->estimatedSnapshotBytes(*tab.document);
        const qint64 available = recoveryStorageAvailable();
        if (needed > 0 && available >= 0 && needed > static_cast<quint64>(available)) {
            keepPrevious(QStringLiteral("not enough free disk space for a recovery snapshot (about %1 needed, %2 free).")
                             .arg(readableBytes(needed), readableBytes(static_cast<quint64>(available))));
            continue;
        }
        if (m_recoveryFailureForTests == 1) {
            keepPrevious(QStringLiteral("recovery snapshot write failed (injected)."));
            continue;
        }
        const auto name = id + QLatin1Char('-') + QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".koma");
        const auto path = dir.filePath(name);
        QString detail;
        bool written = false;
        QByteArray digest;
        try {
            written = adapter->save(*tab.document, path, &detail);
            if (written) {
                // A snapshot only counts once it has been read back whole.
                digest = fileDigest(path);
                std::unique_ptr<CanvasDocument> verified(adapter->open(path, &detail));
                written = !digest.isEmpty() && verified && verified->documentType() == tab.typeId
                    && adapter->supports(*verified);
                if (!written && detail.isEmpty()) detail = QStringLiteral("the snapshot could not be validated.");
            }
        } catch (const std::bad_alloc&) {
            written = false;
            detail = QStringLiteral("not enough memory to write the recovery snapshot.");
        }
        if (!written) {
            QFile::remove(path);
            keepPrevious(QStringLiteral("could not write a recovery snapshot: ") + detail);
            continue;
        }
        created.append(path);
        QJsonObject item;
        item.insert(QStringLiteral("id"), id);
        item.insert(QStringLiteral("type"), tab.typeId);
        item.insert(QStringLiteral("snapshot"), name);
        item.insert(QStringLiteral("sha256"), QString::fromLatin1(digest));
        item.insert(QStringLiteral("path"), tab.path);
        item.insert(QStringLiteral("originSha256"), QString::fromLatin1(tab.savedHash));
        item.insert(QStringLiteral("modified"), tab.document->isModified());
        item.insert(QStringLiteral("title"), title);
        item.insert(QStringLiteral("savedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        item.insert(QStringLiteral("tool"), tab.tool);
        item.insert(QStringLiteral("zoom"), tab.zoom);
        item.insert(QStringLiteral("hasView"), tab.hasView);
        item.insert(QStringLiteral("centerX"), tab.viewCenter.x());
        item.insert(QStringLiteral("centerY"), tab.viewCenter.y());
        entries.append(item);
        if (static_cast<int>(i) == m_activeTab) activeId = id;
    }
    for (const auto& entry : m_pendingRecovery) entries.append(entry.json);

    const bool unchanged = hadValidIndex && created.isEmpty() && entries == old.entries && activeId == old.activeId;
    if (!unchanged) {
        QString commitError;
        if (!commitRecoveryIndex(entries, activeId, &commitError)) {
            for (const auto& path : created) QFile::remove(path);
            setError(commitError + QStringLiteral(" The previous recovery state was retained."));
            return false;
        }
        // Remove only files named by the previous committed index, only after
        // the new index is committed, and only when the new index no longer
        // refers to them. A damaged previous index is never a deletion list.
        if (hadValidIndex) {
            QSet<QString> kept;
            for (const auto& item : entries) kept.insert(item.value(QStringLiteral("snapshot")).toString());
            for (const auto& item : old.entries) {
                const auto name = item.value(QStringLiteral("snapshot")).toString();
                if (bareSnapshotName(name) && !kept.contains(name)) QFile::remove(dir.filePath(name));
            }
        }
    }
    saveSession();
    if (!failures.isEmpty()) {
        setError(QStringLiteral("Recovery snapshots could not be updated for:\n%1\nEarlier recovery data for these projects was kept. Your project files were not changed.")
                     .arg(failures.join(QLatin1Char('\n'))));
        return false;
    }
    return true;
}

bool WorkspaceState::dropRecoveryEntriesForTabs(const QStringList& tabIds, QString* error)
{
    if (!m_recoveryLock || tabIds.isEmpty()) return true;
    const QDir dir(m_recoveryDirectory);
    IndexData old;
    if (!readWorkspaceIndex(dir, &old)) return true;  // nothing this build may delete
    QSet<QString> pendingKeys;
    for (const auto& entry : m_pendingRecovery) pendingKeys.insert(entry.key);
    QList<QJsonObject> kept;
    QStringList obsolete;
    for (const auto& item : old.entries) {
        const auto name = item.value(QStringLiteral("snapshot")).toString();
        if (!pendingKeys.contains(name) && tabIds.contains(item.value(QStringLiteral("id")).toString()))
            obsolete.append(name);
        else
            kept.append(item);
    }
    if (obsolete.isEmpty()) return true;
    const QString activeId = tabIds.contains(old.activeId) ? QString() : old.activeId;
    if (!commitRecoveryIndex(kept, activeId, error)) return false;
    for (const auto& name : obsolete)
        if (bareSnapshotName(name)) QFile::remove(dir.filePath(name));
    return true;
}

bool WorkspaceState::recoverEntryInternal(const QString& key, QString* error, QString* notice)
{
    auto setError = [error](const QString& message) { if (error) *error = message; };
    if (!m_recoveryLock) { setError(QStringLiteral("The workspace recovery location is unavailable.")); return false; }
    if (strokeActive()) { setError(QStringLiteral("Finish or cancel the current stroke before recovering a project.")); return false; }
    auto found = std::find_if(m_pendingRecovery.begin(), m_pendingRecovery.end(),
                              [&key](const RecoveryEntry& entry) { return entry.key == key; });
    if (found == m_pendingRecovery.end()) { setError(QStringLiteral("That recovery entry no longer exists.")); return false; }
    const QString label = found->title;
    // A failed entry is marked, reported and kept. It never blocks the rest.
    auto damaged = [&](const QString& reason) {
        found->status = QStringLiteral("damaged");
        found->message = reason;
        emit recoveryEntriesChanged();
        setError(QStringLiteral("\"%1\" could not be recovered: %2 Its recovery data was kept.").arg(label, reason));
        return false;
    };
    const QJsonObject item = found->json;
    const QUuid id(item.value(QStringLiteral("id")).toString());
    const auto name = item.value(QStringLiteral("snapshot")).toString();
    const auto digest = item.value(QStringLiteral("sha256")).toString().toLatin1();
    const auto typeId = item.value(QStringLiteral("type")).toString();
    const auto* adapter = DocumentRecoveryRegistry::instance().adapterForType(typeId);
    if (!adapter)
        return damaged(QStringLiteral("it uses a document type this version of KomaPaint does not know."));
    if (id.isNull() || !bareSnapshotName(name) || !name.startsWith(id.toString(QUuid::WithoutBraces) + QLatin1Char('-'))
        || digest.size() != 64)
        return damaged(QStringLiteral("its recovery record has an invalid identity."));
    const QDir dir(m_recoveryDirectory);
    const QString snapshotPath = dir.filePath(name);
    if (!QFile::exists(snapshotPath)) return damaged(QStringLiteral("the recovery snapshot file is missing."));
    if (fileDigest(snapshotPath) != digest)
        return damaged(QStringLiteral("the recovery snapshot failed its checksum (it is incomplete or was changed)."));
    QString detail;
    std::unique_ptr<CanvasDocument> document;
    try { document.reset(adapter->open(snapshotPath, &detail)); }
    catch (const std::bad_alloc&) {
        // Not damage: the data is intact, there is just no room right now.
        setError(QStringLiteral("There is not enough memory to recover \"%1\" right now. Its recovery data was kept; close other projects and try again.").arg(label));
        return false;
    }
    if (!document) return damaged(QStringLiteral("the recovery snapshot could not be read (%1).").arg(detail));
    if (!adapter->supports(*document) || document->documentType() != typeId)
        return damaged(QStringLiteral("the recovery snapshot does not match its recorded document type."));

    // Decide whether the recovered work may stay attached to its file. The
    // original is never written here; attaching only means a later, explicit
    // Save by the user goes to that file.
    QString path = item.value(QStringLiteral("path")).toString();
    const auto origin = item.value(QStringLiteral("originSha256")).toString().toLatin1();
    bool modified = item.value(QStringLiteral("modified")).toBool(true);
    QString detachedBecause;
    if (!path.isEmpty()) {
        if (!QFile::exists(path)) detachedBecause = QStringLiteral("its original file \"%1\" is missing").arg(platform::FileAccess::displayName(path));
        else if (origin.size() != 64 || fileDigest(path) != origin)
            detachedBecause = QStringLiteral("its original file \"%1\" has changed since the snapshot was taken").arg(platform::FileAccess::displayName(path));
        else if (tabIndexForPath(path) >= 0)
            detachedBecause = QStringLiteral("its original file \"%1\" is already open in another tab").arg(platform::FileAccess::displayName(path));
    }
    if (!detachedBecause.isEmpty()) {
        path.clear();
        if (!document->title().endsWith(QStringLiteral("(recovered)")))
            document->setTitle(document->title() + QStringLiteral(" (recovered)"));
        if (notice)
            *notice = QStringLiteral("\"%1\" was recovered as a separate project because %2. Use Save As to keep it; the original file was not changed.")
                          .arg(label, detachedBecause);
    }
    // Work that has no file of its own exists nowhere else: it must ask to
    // be saved before it can be closed.
    if (path.isEmpty()) modified = true;
    document->setModified(modified);

    const bool idFree = tabIndexForId(id) < 0;
    const bool batch = m_sessionBatch;
    m_sessionBatch = true;
    addDocument(document.release(), path, [&](Tab& tab) {
        if (idFree) tab.id = id;
        tab.savedHash = path.isEmpty() ? QByteArray{} : origin;
        const auto tool = item.value(QStringLiteral("tool")).toString();
        if (!tool.isEmpty()) tab.tool = tool;
        const double zoom = item.value(QStringLiteral("zoom")).toDouble();
        if (std::isfinite(zoom) && zoom >= 6.25 && zoom <= 6400.0) tab.zoom = zoom;
        const double cx = item.value(QStringLiteral("centerX")).toDouble();
        const double cy = item.value(QStringLiteral("centerY")).toDouble();
        if (item.value(QStringLiteral("hasView")).toBool() && std::isfinite(cx) && std::isfinite(cy)) {
            tab.hasView = true;
            tab.viewCenter = QPointF(cx, cy);
        }
    });
    m_sessionBatch = batch;

    // The snapshot file stays on disk and in the index until the next
    // snapshot pass or Save replaces it, so a crash right now loses nothing.
    m_pendingRecovery.erase(std::find_if(m_pendingRecovery.begin(), m_pendingRecovery.end(),
                                         [&key](const RecoveryEntry& entry) { return entry.key == key; }));
    emit recoveryEntriesChanged();
    if (m_pendingRecovery.empty()) emit recoveryAvailableChanged();
    emit tabsChanged();
    return true;
}

bool WorkspaceState::recoverEntry(const QString& key)
{
    QString error;
    QString notice;
    const bool ok = recoverEntryInternal(key, &error, &notice);
    if (ok) saveSession();
    if (!ok && !error.isEmpty()) emit fileErrorOccurred(error);
    else if (!notice.isEmpty()) emit fileErrorOccurred(notice);
    return ok;
}

bool WorkspaceState::restoreWorkspace()
{
    if (!m_recoveryLock || m_pendingRecovery.empty() || strokeActive()) return false;
    QStringList keys;
    for (const auto& entry : m_pendingRecovery) keys.append(entry.key);
    const QUuid active(m_recoveryActiveId);
    QStringList problems;
    QStringList notices;
    int recovered = 0;
    for (const auto& key : keys) {
        QString error;
        QString notice;
        if (recoverEntryInternal(key, &error, &notice)) {
            ++recovered;
            if (!notice.isEmpty()) notices.append(notice);
        } else if (!error.isEmpty()) {
            problems.append(error);
        }
    }
    if (recovered > 0) {
        const int index = tabIndexForId(active);
        if (index >= 0) activateTab(index);
        saveSession();
    }
    const QStringList messages = problems + notices;
    if (!messages.isEmpty()) emit fileErrorOccurred(messages.join(QStringLiteral("\n\n")));
    return problems.isEmpty();
}

bool WorkspaceState::discardEntry(const QString& key)
{
    if (!m_recoveryLock) return false;
    const auto found = std::find_if(m_pendingRecovery.begin(), m_pendingRecovery.end(),
                                    [&key](const RecoveryEntry& entry) { return entry.key == key; });
    if (found == m_pendingRecovery.end()) return false;
    const QDir dir(m_recoveryDirectory);
    // The index stops referring to the snapshot before the file is removed,
    // so a failure in between can only leave an unreferenced file, which the
    // next start cleans up - never an entry pointing at nothing.
    QList<QJsonObject> kept;
    QString activeId;
    IndexData old;
    if (readWorkspaceIndex(dir, &old)) {
        for (const auto& item : old.entries)
            if (item.value(QStringLiteral("snapshot")).toString() != key) kept.append(item);
        activeId = old.activeId;
    } else {
        for (const auto& entry : m_pendingRecovery)
            if (entry.key != key) kept.append(entry.json);
    }
    QString error;
    if (!commitRecoveryIndex(kept, activeId, &error)) {
        emit fileErrorOccurred(QStringLiteral("The recovery entry could not be discarded (%1). It has been kept.").arg(error));
        return false;
    }
    if (bareSnapshotName(key)) QFile::remove(dir.filePath(key));
    m_pendingRecovery.erase(found);
    emit recoveryEntriesChanged();
    if (m_pendingRecovery.empty()) emit recoveryAvailableChanged();
    return true;
}

bool WorkspaceState::discardRecovery()
{
    if (!m_recoveryLock || m_pendingRecovery.empty()) return false;
    const QDir dir(m_recoveryDirectory);
    QSet<QString> pendingKeys;
    for (const auto& entry : m_pendingRecovery) pendingKeys.insert(entry.key);
    QList<QJsonObject> kept;
    QString activeId;
    IndexData old;
    if (readWorkspaceIndex(dir, &old)) {
        for (const auto& item : old.entries)
            if (!pendingKeys.contains(item.value(QStringLiteral("snapshot")).toString())) kept.append(item);
        activeId = old.activeId;
    }
    QString error;
    if (!commitRecoveryIndex(kept, activeId, &error)) {
        emit fileErrorOccurred(QStringLiteral("The recovery data could not be discarded (%1). It has been kept.").arg(error));
        return false;
    }
    for (const auto& key : pendingKeys)
        if (bareSnapshotName(key)) QFile::remove(dir.filePath(key));
    m_pendingRecovery.clear();
    emit recoveryEntriesChanged();
    emit recoveryAvailableChanged();
    return true;
}

// ---------------------------------------------------------------- session

bool WorkspaceState::initializeSession(const QString& filePath)
{
    if (filePath.isEmpty()) return false;
    m_sessionPath = QFileInfo(filePath).absoluteFilePath();
    if (m_subTools) {
        m_subTools->initializePersistence(
            QFileInfo(m_sessionPath).dir().filePath(QStringLiteral("brush-library.json")));
    }
    if (m_mixer) {
        m_mixer->initializePersistence(
            QFileInfo(m_sessionPath).dir().filePath(QStringLiteral("mixtures.json")));
    }
    m_session = {};
    QString error;
    const auto result = SessionStore::load(m_sessionPath, &m_session, &error);
    m_sessionLoaded = result == SessionStore::LoadResult::Loaded;
    if (result == SessionStore::LoadResult::Invalid)
        qWarning("[KomaPaint] The previous session could not be read (%s); starting with an empty session.", qUtf8Printable(error));
    m_sessionRestorePending = true;
    return true;
}

bool WorkspaceState::restoreSession()
{
    if (m_sessionPath.isEmpty() || !m_sessionRestorePending) return false;
    if (strokeActive()) return false;
    m_sessionRestorePending = false;
    if (!m_sessionLoaded) { saveSession(); return true; }

    // Projects with a recovery entry waiting are not reopened from disk
    // here: the user decides in the recovery dialog whether the recovered
    // version or nothing is opened.
    QSet<QString> waiting;
    for (const auto& entry : m_pendingRecovery) waiting.insert(entry.tabId.toString(QUuid::WithoutBraces));
    // A file given on the command line was opened before this runs and
    // stays the active project.
    const QUuid keepActive = m_activeTab >= 0 && m_activeTab < static_cast<int>(m_tabs.size())
        ? m_tabs[static_cast<std::size_t>(m_activeTab)].id : QUuid();

    QStringList problems;
    m_sessionBatch = true;
    for (const auto& stored : m_session.documents) {
        if (waiting.contains(stored.id)) continue;
        if (tabIndexForPath(stored.path) >= 0) continue;
        const QString label = stored.title.isEmpty() ? platform::FileAccess::displayName(stored.path) : stored.title;
        QString error;
        CanvasDocument* next = nullptr;
        const QString readPath = platform::FileAccess::materializeForRead(stored.path, &error);
        try { if (!readPath.isEmpty()) next = DocumentFile::open(readPath, &error); }
        catch (const std::bad_alloc&) { next = nullptr; error = QStringLiteral("there is not enough memory to open it right now."); }
        if (!next) {
            // One project failing never stops the others.
            problems.append(QStringLiteral("\"%1\" (%2): %3").arg(label, QDir::toNativeSeparators(stored.path), error));
            continue;
        }
        const QUuid id(stored.id);
        const bool idFree = !id.isNull() && tabIndexForId(id) < 0;
        addDocument(next, stored.path, [&](Tab& tab) {
            if (idFree) tab.id = id;
            if (!stored.tool.isEmpty()) tab.tool = stored.tool;
            if (stored.hasView && stored.zoom >= 6.25 && stored.zoom <= 6400.0) {
                tab.zoom = stored.zoom;
                tab.hasView = true;
                tab.viewCenter = stored.center;
            }
        });
    }
    m_sessionBatch = false;
    int activate = tabIndexForId(keepActive);
    if (activate < 0) activate = tabIndexForId(QUuid(m_session.activeId));
    if (activate >= 0) activateTab(activate);
    saveSession();
    if (!problems.isEmpty()) {
        emit fileErrorOccurred(QStringLiteral("Some projects from your last session could not be reopened:\n%1\n\nNothing was deleted. Any recovery data for these projects is still kept.")
                                   .arg(problems.join(QLatin1Char('\n'))));
    }
    return problems.isEmpty();
}

bool WorkspaceState::saveSession()
{
    if (m_sessionPath.isEmpty() || m_sessionRestorePending || m_sessionBatch) return false;
    SessionData data;
    data.ui = m_session.ui;
    // Only projects that have a file can be reopened by path. Unsaved work
    // is the business of recovery, never of the session.
    for (const auto& tab : m_tabs) {
        if (tab.path.isEmpty()) continue;
        SessionDocument doc;
        doc.id = tab.id.toString(QUuid::WithoutBraces);
        doc.path = tab.path;
        doc.title = tab.document->title();
        doc.tool = tab.tool;
        doc.zoom = tab.zoom;
        doc.hasView = tab.hasView;
        doc.center = tab.viewCenter;
        data.documents.push_back(doc);
    }
    if (m_activeTab >= 0 && m_activeTab < static_cast<int>(m_tabs.size()))
        data.activeId = m_tabs[static_cast<std::size_t>(m_activeTab)].id.toString(QUuid::WithoutBraces);
    QString error;
    if (!SessionStore::save(m_sessionPath, data, &error)) {
        qWarning("[KomaPaint] The session could not be saved: %s", qUtf8Printable(error));
        return false;
    }
    m_session = std::move(data);
    m_sessionLoaded = true;
    return true;
}

QVariant WorkspaceState::sessionValue(const QString& key, const QVariant& fallback) const
{
    const auto found = m_session.ui.constFind(key);
    return found == m_session.ui.constEnd() ? fallback : found.value();
}

void WorkspaceState::setSessionValue(const QString& key, const QVariant& value)
{
    if (key.isEmpty()) return;
    const auto found = m_session.ui.constFind(key);
    if (found != m_session.ui.constEnd() && found.value() == value) return;
    m_session.ui.insert(key, value);
    saveSession();
}

void WorkspaceState::prepareForBackground()
{
    if (m_history && m_history->strokeActive()) {
        // A suspended activity may never deliver the final release sample.
        // Committing preserves the samples already painted instead of losing
        // them or replaying against a detached layer.
        m_history->commitStroke();
    }
    if (m_recoveryLock) {
        QString error;
        if (!persistInternal({}, {}, &error) && !error.isEmpty())
            qWarning("[KomaPaint] Recovery could not be written before backgrounding: %s",
                     qUtf8Printable(error));
    }
    saveSession();
}

void WorkspaceState::finishShutdown(const QStringList& discardIds)
{
    QStringList discard = discardIds;
    // A new project that was never saved and never changed holds no work;
    // it is not offered for recovery after a normal exit.
    for (const auto& tab : m_tabs)
        if (tab.path.isEmpty() && !tab.document->isModified())
            discard.append(tab.id.toString(QUuid::WithoutBraces));
    QString error;
    if (m_recoveryLock && !strokeActive() && !persistInternal(discard, {}, &error) && !error.isEmpty())
        qWarning("[KomaPaint] Recovery data could not be finalized at shutdown: %s", qUtf8Printable(error));
    saveSession();
}

void WorkspaceState::zoomIn()  { setZoom(m_zoom * 1.25); }
void WorkspaceState::zoomOut() { setZoom(m_zoom / 1.25); }
void WorkspaceState::resetZoom() { setZoom(100.0); }
// Fitting depends on the viewport, which only the canvas knows; the canvas
// answers this request by computing the zoom that shows the whole document and
// storing it back through setZoom().
void WorkspaceState::zoomFit()    { emit fitRequested(); }

QString WorkspaceState::diagnosticLogPath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return dir + QStringLiteral("/KomaPaint/NewProjectDiagnostic.log");
}

void WorkspaceState::writeDiagnosticLog(const QString& message)
{
    const QString path = diagnosticLogPath();
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) return;
    const QString timestamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss.zzz"));
    QTextStream out(&file);
    out << timestamp << QStringLiteral("  ") << message << Qt::endl;
    file.close();
}

void WorkspaceState::clearDiagnosticLog()
{
    QFile file(diagnosticLogPath());
    if (file.exists()) file.remove();
}

bool WorkspaceState::beginLevels()
{
    if (!m_document || !m_history) {
        return m_levels->beginDocument(nullptr, nullptr, nullptr);
    }
    Layer* layer = m_document->layers()->layerAt(m_document->layers()->activeLayerIndex());
    return m_levels->beginDocument(m_document, layer, m_history);
}

QVariantMap WorkspaceState::brushTipSourceInfo() const
{
    QVariantMap info;
    if (!m_document) {
        info.insert(QStringLiteral("reason"), QStringLiteral("Open an illustration first."));
        return info;
    }
    std::vector<int> rows;
    if (m_document->layers()) {
        for (const auto& value : m_document->layers()->selectedLayerRows()) rows.push_back(value.toInt());
    }
    const auto available = brushtip::availability(*m_document, rows);
    info.insert(QStringLiteral("hasDocument"), true);
    info.insert(QStringLiteral("hasSelection"), available.hasSelection);
    info.insert(QStringLiteral("currentLayer"), available.currentLayer);
    info.insert(QStringLiteral("selectedLayers"), available.selectedLayers && available.selectedLayerCount > 1);
    info.insert(QStringLiteral("mergedVisible"), available.mergedVisible);
    info.insert(QStringLiteral("selectedLayerCount"), available.selectedLayerCount);
    info.insert(QStringLiteral("currentLayerName"), available.currentLayerName);
    info.insert(QStringLiteral("reason"), available.reason);
    info.insert(QStringLiteral("title"), m_document->title());
    return info;
}

QVariantMap WorkspaceState::createBrushTipSource(const QString& source, bool useSelection,
                                                 const QString& coverage) const
{
    QVariantMap result;
    if (!m_document) {
        result.insert(QStringLiteral("error"), QStringLiteral("Open an illustration first."));
        return result;
    }
    brushtip::Request request;
    if (!brushtip::parseSource(source, &request.source)) {
        result.insert(QStringLiteral("error"), QStringLiteral("That artwork source is not available."));
        return result;
    }
    if (!brushtip::parseCoverage(coverage, &request.coverage)) {
        result.insert(QStringLiteral("error"), QStringLiteral("That tip style is not available."));
        return result;
    }
    request.useSelection = useSelection;
    if (m_document->layers()) {
        for (const auto& value : m_document->layers()->selectedLayerRows())
            request.layerRows.push_back(value.toInt());
    }
    auto extracted = brushtip::extract(*m_document, request);
    if (!extracted.ok()) {
        result.insert(QStringLiteral("error"), extracted.error);
        return result;
    }
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !extracted.image.save(&buffer, "PNG")) {
        result.insert(QStringLiteral("error"), QStringLiteral("There is not enough memory to encode the brush tip."));
        return result;
    }
    result.insert(QStringLiteral("ok"), true);
    result.insert(QStringLiteral("png"), QString::fromLatin1(png.toBase64()));
    result.insert(QStringLiteral("width"), extracted.image.width());
    result.insert(QStringLiteral("height"), extracted.image.height());
    result.insert(QStringLiteral("name"), QStringLiteral("Brush tip from %1").arg(m_document->title()));
    result.insert(QStringLiteral("source"), brushtip::sourceName(request.source));
    result.insert(QStringLiteral("coverage"), brushtip::coverageName(request.coverage));
    result.insert(QStringLiteral("usedSelection"), request.useSelection && m_document->hasSelection());
    result.insert(QStringLiteral("sourceX"), extracted.sourceRect.x());
    result.insert(QStringLiteral("sourceY"), extracted.sourceRect.y());
    result.insert(QStringLiteral("sourceWidth"), extracted.sourceRect.width());
    result.insert(QStringLiteral("sourceHeight"), extracted.sourceRect.height());
    return result;
}

}  // namespace komapaint
