#include "TransformSession.h"

#include "../canvas/CanvasDocument.h"
#include "../history/UndoStack.h"
#include "../layers/Layer.h"
#include "../layers/LayerModel.h"
#include "../region/SelectionMask.h"

#include <QPainter>
#include <QTransform>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>

namespace komapaint {
namespace {

unsigned scaleChannel(unsigned value, unsigned coverage) noexcept
{
    return (value * coverage + 127U) / 255U;
}

std::uint32_t scalePremultiplied(std::uint32_t pixel, unsigned coverage) noexcept
{
    if (pixel == 0U || coverage == 0U) return 0U;
    if (coverage == 255U) return pixel;
    const unsigned a = scaleChannel((pixel >> 24) & 255U, coverage);
    if (a == 0U) return 0U;
    const unsigned r = std::min(a, scaleChannel((pixel >> 16) & 255U, coverage));
    const unsigned g = std::min(a, scaleChannel((pixel >> 8) & 255U, coverage));
    const unsigned b = std::min(a, scaleChannel(pixel & 255U, coverage));
    return (a << 24) | (r << 16) | (g << 8) | b;
}

// The captured source contribution is exactly this scaled pixel; subtracting
// it leaves the unselected remainder without a second rounding policy.
std::uint32_t subtractPremultiplied(std::uint32_t whole, std::uint32_t part) noexcept
{
    if (part == 0U) return whole;
    if (part >= whole) return 0U;
    const unsigned a = ((whole >> 24) & 255U) - ((part >> 24) & 255U);
    if (a == 0U) return 0U;
    const unsigned r = std::min(a, ((whole >> 16) & 255U) - ((part >> 16) & 255U));
    const unsigned g = std::min(a, ((whole >> 8) & 255U) - ((part >> 8) & 255U));
    const unsigned b = std::min(a, (whole & 255U) - (part & 255U));
    return (a << 24) | (r << 16) | (g << 8) | b;
}

std::uint32_t sourceOverPremultiplied(std::uint32_t dst, std::uint32_t src) noexcept
{
    const unsigned sa = (src >> 24) & 255U;
    if (sa == 0U) return dst;
    if (sa == 255U || dst == 0U) return src;
    const unsigned inv = 255U - sa;
    const unsigned da = (dst >> 24) & 255U;
    auto add = [inv](unsigned s, unsigned d) { return std::min(255U, s + (d * inv + 127U) / 255U); };
    const unsigned a = add(sa, da);
    const unsigned r = std::min(a, add((src >> 16) & 255U, (dst >> 16) & 255U));
    const unsigned g = std::min(a, add((src >> 8) & 255U, (dst >> 8) & 255U));
    const unsigned b = std::min(a, add(src & 255U, dst & 255U));
    return (a << 24) | (r << 16) | (g << 8) | b;
}

std::uint8_t sampleCoverageBilinear(const std::vector<std::uint8_t>& data,
                                    std::int64_t width, std::int64_t height,
                                    double x, double y) noexcept
{
    if (data.empty() || width <= 0 || height <= 0) return 0;
    if (x < -0.5 || y < -0.5 || x > static_cast<double>(width) - 0.5 || y > static_cast<double>(height) - 0.5)
        return 0;
    const double cx = std::clamp(x, 0.0, static_cast<double>(width - 1));
    const double cy = std::clamp(y, 0.0, static_cast<double>(height - 1));
    const auto x0 = static_cast<std::int64_t>(std::floor(cx));
    const auto y0 = static_cast<std::int64_t>(std::floor(cy));
    const auto x1 = std::min(width - 1, x0 + 1);
    const auto y1 = std::min(height - 1, y0 + 1);
    const double fx = cx - static_cast<double>(x0);
    const double fy = cy - static_cast<double>(y0);
    auto at = [&](std::int64_t px, std::int64_t py) -> double {
        return static_cast<double>(data[static_cast<std::size_t>(py * width + px)]);
    };
    const double top = at(x0, y0) * (1.0 - fx) + at(x1, y0) * fx;
    const double bottom = at(x0, y1) * (1.0 - fx) + at(x1, y1) * fx;
    return static_cast<std::uint8_t>(std::clamp(std::lround(top * (1.0 - fy) + bottom * fy), 0L, 255L));
}

} // namespace

TransformSession::TransformSession(QObject* parent) : QObject(parent) {}

TransformSession::~TransformSession() = default;

bool TransformSession::begin(CanvasDocument* document, UndoStack* history, QString* error,
                             bool includeHidden)
{
    if (isActive() && m_previewActive) restoreSource(nullptr);
    clear();
    if (!document || !document->layers()) {
        setError(error, QStringLiteral("No active document."));
        return false;
    }
    m_document = document;
    m_history = history;
    if (!collectLayers(includeHidden, error)) {
        clear();
        return false;
    }
    m_documentWasModified = document->isModified();
    m_sourceBounds = computeSourceBounds();
    if (m_sourceBounds.empty()) {
        clear();
        setError(error, QStringLiteral("The selected layers have no visible pixels to transform."));
        return false;
    }
    m_state = transform::TransformState(transform::Rect{
        static_cast<double>(m_sourceBounds.x), static_cast<double>(m_sourceBounds.y),
        static_cast<double>(m_sourceBounds.width), static_cast<double>(m_sourceBounds.height)});
    emit activeChanged();
    emit stateChanged();
    return true;
}

bool TransformSession::collectLayers(bool includeHidden, QString* error)
{
    if (!m_document || !m_document->layers()) return false;
    auto* model = m_document->layers();
    const QVariantList rows = model->selectedLayerRows();
    QList<int> candidates;
    for (const auto& value : rows) {
        bool ok = false;
        const int row = value.toInt(&ok);
        if (ok) candidates.append(row);
    }
    if (candidates.isEmpty() && model->activeLayerIndex() >= 0)
        candidates.append(model->activeLayerIndex());
    for (int row : candidates) {
        Layer* layer = model->layerAt(row);
        if (!layer) continue;
        if (!model->isLayerEffectivelyVisible(row) && !includeHidden) continue; // hidden layers stay untouched
        if (layer->isLocked()) {
            setError(error, QStringLiteral("Layer \"%1\" is locked. Unlock it or deselect it before transforming.").arg(layer->name()));
            return false;
        }
        if (model->isLayerEffectivelyReference(row)) {
            setError(error, QStringLiteral("Layer \"%1\" is a reference layer. Reference pixels are never changed; turn off its reference status or deselect it before transforming.").arg(layer->name()));
            return false;
        }
        if (layer->materialTiles().allocatedTiles() > 0) {
            setError(error, QStringLiteral("Layer \"%1\" contains realistic paint, which the transform tool cannot move yet. It was left unchanged; use a raster layer.").arg(layer->name()));
            return false;
        }
        if (!m_layers.empty() && m_layers.back() == layer) continue;
        m_layers.push_back(layer);
    }
    if (m_layers.empty()) {
        setError(error, QStringLiteral("Select at least one visible, unlocked raster layer to transform."));
        return false;
    }
    m_layer = m_layers.front();
    return true;
}

QString TransformSession::layerName(int index) const
{
    if (index < 0 || index >= static_cast<int>(m_layers.size())) return {};
    Layer* layer = m_layers[static_cast<std::size_t>(index)];
    return layer ? layer->name() : QString();
}

QImage TransformSession::sourceImageAt(int index) const
{
    if (index < 0 || index >= static_cast<int>(m_captures.size())) return {};
    return m_captures[static_cast<std::size_t>(index)].image;
}

void TransformSession::clear()
{
    m_document = nullptr;
    m_history = nullptr;
    m_layer = nullptr;
    m_layers.clear();
    m_captures.clear();
    m_sourceBounds = {};
    m_destinationAtCommit = {};
    m_coverage.clear();
    m_sourceImage = QImage();
    m_previewActive = false;
    m_documentWasModified = false;
    m_selectionSnapshotPushed = false;
    emit activeChanged();
    emit previewChanged();
    emit stateChanged();
}

TransformSession::PixelBounds TransformSession::computeSourceBounds() const
{
    PixelBounds result;
    if (!m_document || m_layers.empty()) return result;

    std::int64_t unionLeft = 0, unionTop = 0, unionRight = 0, unionBottom = 0;
    bool hasUnion = false;
    for (const auto& layerPtr : m_layers) {
        Layer* layer = layerPtr;
        if (!layer) continue;
        const auto& store = layer->tiles();
        const auto& geometry = store.geometry();
        if (!geometry.isValid()) continue;

        std::int64_t left = 0, top = 0, right = 0, bottom = 0;
        bool hasCandidate = false;
        if (m_document->hasSelection()) {
            const auto b = m_document->selection().bounds();
            if (b.empty()) continue;
            left = std::max(geometry.left(), b.x);
            top = std::max(geometry.top(), b.y);
            right = std::min(geometry.right(), b.x + b.width);
            bottom = std::min(geometry.bottom(), b.y + b.height);
            hasCandidate = left < right && top < bottom;
        } else {
            for (const TilePoint tile : store.allocatedTilePoints()) {
                const auto b = geometry.tileBounds(tile);
                if (!b) continue;
                if (!hasCandidate) {
                    left = b->left; top = b->top; right = b->right; bottom = b->bottom;
                    hasCandidate = true;
                } else {
                    left = std::min(left, b->left);
                    top = std::min(top, b->top);
                    right = std::max(right, b->right);
                    bottom = std::max(bottom, b->bottom);
                }
            }
        }
        if (!hasCandidate) continue;

        auto range = geometry.tilesForRect(TileRect{left, top, right, bottom});
        if (!range) continue;

        std::int64_t minX = right, minY = bottom, maxX = left - 1, maxY = top - 1;
        for (std::int64_t ty = range->first.y; ty <= range->last.y; ++ty) {
            for (std::int64_t tx = range->first.x; tx <= range->last.x; ++tx) {
                const auto b = geometry.tileBounds(TilePoint{tx, ty});
                if (!b) continue;
                const auto pixels = store.tilePixels(TilePoint{tx, ty});
                if (pixels.empty()) continue;
                const int tileSize = geometry.tileSize();
                const std::int64_t x0 = std::max(b->left, left);
                const std::int64_t y0 = std::max(b->top, top);
                const std::int64_t x1 = std::min(b->right, right);
                const std::int64_t y1 = std::min(b->bottom, bottom);
                for (std::int64_t y = y0; y < y1; ++y) {
                    const auto* row = pixels.data() + static_cast<std::size_t>(y - b->top) * static_cast<std::size_t>(tileSize);
                    for (std::int64_t x = x0; x < x1; ++x) {
                        if (row[x - b->left] == 0U) continue;
                        if (coverageAt(x, y) == 0) continue;
                        minX = std::min(minX, x);
                        minY = std::min(minY, y);
                        maxX = std::max(maxX, x);
                        maxY = std::max(maxY, y);
                    }
                }
            }
        }
        if (maxX < minX || maxY < minY) continue;
        if (!hasUnion) {
            unionLeft = minX; unionTop = minY;
            unionRight = maxX + 1; unionBottom = maxY + 1;
            hasUnion = true;
        } else {
            unionLeft = std::min(unionLeft, minX);
            unionTop = std::min(unionTop, minY);
            unionRight = std::max(unionRight, maxX + 1);
            unionBottom = std::max(unionBottom, maxY + 1);
        }
    } // layer
    if (!hasUnion) return result;
    result = {unionLeft, unionTop, unionRight - unionLeft, unionBottom - unionTop};
    return result;
}

std::uint8_t TransformSession::coverageAt(std::int64_t x, std::int64_t y) const
{
    if (!m_document || !m_document->hasSelection()) return 255;
    return m_document->selection().at(x, y);
}

transform::Rect TransformSession::sourceRect() const
{
    return {static_cast<double>(m_sourceBounds.x), static_cast<double>(m_sourceBounds.y),
            static_cast<double>(m_sourceBounds.width), static_cast<double>(m_sourceBounds.height)};
}

QRectF TransformSession::sourceBounds() const
{
    return QRectF(static_cast<qreal>(m_sourceBounds.x), static_cast<qreal>(m_sourceBounds.y),
                  static_cast<qreal>(m_sourceBounds.width), static_cast<qreal>(m_sourceBounds.height));
}

int TransformSession::x() const { return static_cast<int>(std::floor(m_state.contentBounds().x)); }
int TransformSession::y() const { return static_cast<int>(std::floor(m_state.contentBounds().y)); }
int TransformSession::width() const { return static_cast<int>(std::lround(std::abs(m_state.source().width * m_state.scaleX()))); }
int TransformSession::height() const { return static_cast<int>(std::lround(std::abs(m_state.source().height * m_state.scaleY()))); }
int TransformSession::rotation() const { return static_cast<int>(std::lround(m_state.rotationDegrees())); }
int TransformSession::pivotX() const { return static_cast<int>(std::lround(m_state.pivot().x)); }
int TransformSession::pivotY() const { return static_cast<int>(std::lround(m_state.pivot().y)); }

bool TransformSession::targetsEditable(QString* message) const
{
    const auto fail = [message](const QString& text) {
        if (message) *message = text;
        return false;
    };
    if (!m_document || m_layers.empty())
        return fail(QStringLiteral("The document or its layers are no longer available."));
    for (const auto& layerPtr : m_layers) {
        Layer* layer = layerPtr;
        if (!layer)
            return fail(QStringLiteral("A transformed layer was removed during the transform."));
        const int row = m_document->layers()->rowOf(layer);
        if (row < 0)
            return fail(QStringLiteral("A transformed layer was removed during the transform."));
        if (layer->isLocked())
            return fail(QStringLiteral("\"%1\" is locked. Unlock it before committing the transform.")
                            .arg(layer->name()));
        if (m_document->layers()->isLayerEffectivelyReference(row))
            return fail(QStringLiteral("\"%1\" is a reference layer. Turn off its reference status or deselect it before transforming.")
                            .arg(layer->name()));
    }
    return true;
}

bool TransformSession::captureSource(QString* error)
{
    if (!m_document || m_layers.empty() || m_sourceBounds.empty()) return false;
    if (m_sourceBounds.width > INT_MAX || m_sourceBounds.height > INT_MAX) {
        setError(error, QStringLiteral("This content is too large for a single transform preview on this platform."));
        return false;
    }
    const int width = static_cast<int>(m_sourceBounds.width);
    const int height = static_cast<int>(m_sourceBounds.height);
    m_captures.clear();
    m_captures.reserve(m_layers.size());
    m_coverage.clear();
    const bool hasSelection = m_document->hasSelection();
    if (hasSelection) {
        try {
            m_coverage.resize(static_cast<std::size_t>(m_sourceBounds.width * m_sourceBounds.height), 0);
        } catch (const std::bad_alloc&) {
            setError(error, QStringLiteral("Not enough memory to capture the transform source."));
            return false;
        }
        for (std::int64_t ly = 0; ly < m_sourceBounds.height; ++ly) {
            const std::int64_t gy = m_sourceBounds.y + ly;
            for (std::int64_t lx = 0; lx < m_sourceBounds.width; ++lx) {
                m_coverage[static_cast<std::size_t>(ly * m_sourceBounds.width + lx)] =
                    m_document->selection().at(m_sourceBounds.x + lx, gy);
            }
        }
    }

    for (const auto& layerPtr : m_layers) {
        Layer* layer = layerPtr;
        if (!layer) {
            m_captures.clear();
            setError(error, QStringLiteral("A selected layer was removed during the transform."));
            return false;
        }
        QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
        if (image.isNull()) {
            m_captures.clear();
            setError(error, QStringLiteral("Not enough memory to capture the transform source."));
            return false;
        }
        image.fill(0);
        const auto& store = layer->tiles();
        const auto& geometry = store.geometry();
        const int tileSize = geometry.tileSize();
        auto range = geometry.tilesForRect(TileRect{m_sourceBounds.x, m_sourceBounds.y,
                                                    m_sourceBounds.x + m_sourceBounds.width,
                                                    m_sourceBounds.y + m_sourceBounds.height});
        if (!range) {
            m_captures.clear();
            setError(error, QStringLiteral("The transform source is outside the layer storage."));
            return false;
        }
        for (std::int64_t ty = range->first.y; ty <= range->last.y; ++ty) {
            for (std::int64_t tx = range->first.x; tx <= range->last.x; ++tx) {
                const auto tb = geometry.tileBounds(TilePoint{tx, ty});
                if (!tb) continue;
                const auto pixels = store.tilePixels(TilePoint{tx, ty});
                if (pixels.empty()) continue;
                const std::int64_t x0 = std::max(tb->left, m_sourceBounds.x);
                const std::int64_t y0 = std::max(tb->top, m_sourceBounds.y);
                const std::int64_t x1 = std::min(tb->right, m_sourceBounds.x + m_sourceBounds.width);
                const std::int64_t y1 = std::min(tb->bottom, m_sourceBounds.y + m_sourceBounds.height);
                for (std::int64_t y = y0; y < y1; ++y) {
                    auto* dst = reinterpret_cast<std::uint32_t*>(image.scanLine(static_cast<int>(y - m_sourceBounds.y)));
                    const auto* srcRow = pixels.data() + static_cast<std::size_t>(y - tb->top) * static_cast<std::size_t>(tileSize);
                    for (std::int64_t x = x0; x < x1; ++x) {
                        const std::uint32_t old = srcRow[x - tb->left];
                        if (old == 0U) continue;
                        const std::uint8_t cov = coverageAt(x, y);
                        if (cov == 0) continue;
                        const auto lx = static_cast<std::size_t>(x - m_sourceBounds.x);
                        dst[lx] = scalePremultiplied(old, cov);
                    }
                }
            }
        }

        LayerCapture capture;
        capture.layer = layer;
        capture.image = std::move(image);
        // Snapshot every touched tile before any preview clearing. Empty
        // snapshots deliberately mean "tile absent" so cancel restores the
        // exact original store, including tiles this layer never had.
        capture.tiles.reserve(static_cast<std::size_t>(
            (range->last.x - range->first.x + 1) * (range->last.y - range->first.y + 1)));
        for (std::int64_t ty = range->first.y; ty <= range->last.y; ++ty) {
            for (std::int64_t tx = range->first.x; tx <= range->last.x; ++tx) {
                SparseTileStore::TileSnapshot snapshot;
                snapshot.tile = TilePoint{tx, ty};
                const auto pixels = store.tilePixels(snapshot.tile);
                snapshot.pixels.assign(pixels.begin(), pixels.end());
                capture.tiles.push_back(std::move(snapshot));
            }
        }
        if (m_captures.empty()) m_sourceImage = capture.image;
        m_captures.push_back(std::move(capture));
    }
    if (m_captures.empty()) {
        setError(error, QStringLiteral("The selected layers have no visible pixels to transform."));
        return false;
    }
    if (hasSelection) {
        // Selection boundaries follow the combined artwork: transparent gaps
        // between selected layers must not become selected by the transform.
        for (std::int64_t y = 0; y < m_sourceBounds.height; ++y) {
            auto* covRow = m_coverage.data() + static_cast<std::size_t>(y * m_sourceBounds.width);
            for (std::int64_t x = 0; x < m_sourceBounds.width; ++x) {
                if (covRow[static_cast<std::size_t>(x)] == 0) continue;
                bool anyPixel = false;
                for (const auto& capture : m_captures) {
                    const auto* row = reinterpret_cast<const std::uint32_t*>(
                        capture.image.constScanLine(static_cast<int>(y)));
                    if (row[static_cast<std::size_t>(x)] != 0U) { anyPixel = true; break; }
                }
                if (!anyPixel) covRow[static_cast<std::size_t>(x)] = 0;
            }
        }
    }
    return true;
}

bool TransformSession::preparePreview(QString* error)
{
    if (!isActive()) return false;
    if (m_previewActive) return true;
    if (!captureSource(error)) return false;
    if (!clearSourceContribution(error)) {
        restoreSource(nullptr);
        return false;
    }
    m_previewActive = true;
    m_document->setModified(true);
    emit previewChanged();
    emit stateChanged();
    return true;
}

bool TransformSession::restoreSource(QString* error)
{
    if (!m_document || m_captures.empty()) {
        m_previewActive = false;
        return false;
    }
    bool any = false;
    for (auto& capture : m_captures) {
        Layer* layer = capture.layer;
        if (!layer || capture.tiles.empty()) continue;
        const auto result = layer->tiles().restoreTiles(capture.tiles);
        if (result != SparseTileStore::WriteResult::Changed
            && result != SparseTileStore::WriteResult::Unchanged) {
            setError(error, QStringLiteral("Could not restore the original pixels."));
            return false;
        }
        any = true;
    }
    if (!any) {
        m_previewActive = false;
        return true;
    }
    m_previewActive = false;
    emit previewChanged();
    emit stateChanged();
    return true;
}

bool TransformSession::clearSourceContribution(QString* error)
{
    if (!m_document || m_captures.empty() || m_sourceBounds.empty()) return false;
    for (auto& capture : m_captures) {
        Layer* layer = capture.layer;
        if (!layer || capture.image.isNull()) continue;
        auto& store = layer->tiles();
        const auto& geometry = store.geometry();
        auto range = geometry.tilesForRect(TileRect{m_sourceBounds.x, m_sourceBounds.y,
                                                    m_sourceBounds.x + m_sourceBounds.width,
                                                    m_sourceBounds.y + m_sourceBounds.height});
        if (!range) {
            setError(error, QStringLiteral("The transform source is outside the layer storage."));
            return false;
        }
        store.beginBatch();
        bool ok = true;
        for (std::int64_t ty = range->first.y; ty <= range->last.y && ok; ++ty) {
            for (std::int64_t tx = range->first.x; tx <= range->last.x && ok; ++tx) {
                const TilePoint tile{tx, ty};
                if (store.tilePixels(tile).empty()) continue;
                const auto tb = geometry.tileBounds(tile);
                if (!tb) continue;
                const std::int64_t x0 = std::max(tb->left, m_sourceBounds.x);
                const std::int64_t y0 = std::max(tb->top, m_sourceBounds.y);
                const std::int64_t x1 = std::min(tb->right, m_sourceBounds.x + m_sourceBounds.width);
                const std::int64_t y1 = std::min(tb->bottom, m_sourceBounds.y + m_sourceBounds.height);
                if (x0 >= x1 || y0 >= y1) continue;
                std::uint32_t* pixels = nullptr;
                std::size_t* nonzero = nullptr;
                bool created = false;
                const auto begin = store.beginTileEdit(tile, TileRect{x0, y0, x1, y1}, pixels, nonzero, created);
                if (begin != SparseTileStore::WriteResult::Changed) {
                    setError(error, QStringLiteral("Could not prepare the transform preview."));
                    ok = false;
                    break;
                }
                bool changed = false;
                for (std::int64_t y = y0; y < y1; ++y) {
                    const auto* src = reinterpret_cast<const std::uint32_t*>(
                        capture.image.constScanLine(static_cast<int>(y - m_sourceBounds.y)));
                    const std::size_t row = static_cast<std::size_t>(y - tb->top) * static_cast<std::size_t>(geometry.tileSize());
                    for (std::int64_t x = x0; x < x1; ++x) {
                        const std::uint32_t old = pixels[row + static_cast<std::size_t>(x - tb->left)];
                        if (old == 0U) continue;
                        const std::uint32_t part = src[static_cast<std::size_t>(x - m_sourceBounds.x)];
                        const std::uint32_t next = subtractPremultiplied(old, part);
                        if (next == old) continue;
                        pixels[row + static_cast<std::size_t>(x - tb->left)] = next;
                        changed = true;
                    }
                }
                if (changed && nonzero) {
                    std::size_t count = 0;
                    for (std::size_t i = 0; i < static_cast<std::size_t>(geometry.tileSize()) * static_cast<std::size_t>(geometry.tileSize()); ++i)
                        if (pixels[i] != 0U) ++count;
                    *nonzero = count;
                }
                store.endTileEdit(tile, changed);
            }
        }
        store.endBatch();
        if (!ok) {
            restoreSource(nullptr);
            return false;
        }
    }
    return true;
}

TransformSession::PixelBounds TransformSession::destinationBounds(double* rotationDegrees) const
{
    if (!m_state.isValid()) return {};
    if (rotationDegrees) *rotationDegrees = m_state.rotationDegrees();
    const auto corners = m_state.corners();
    double minX = corners[0].x, maxX = corners[0].x;
    double minY = corners[0].y, maxY = corners[0].y;
    for (const auto& p : corners) {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    if (!std::isfinite(minX) || !std::isfinite(minY) || !std::isfinite(maxX) || !std::isfinite(maxY))
        return {};
    // One pixel of padding keeps antialiased edges inside the destination.
    const auto left = static_cast<std::int64_t>(std::floor(minX)) - 1;
    const auto top = static_cast<std::int64_t>(std::floor(minY)) - 1;
    const auto right = static_cast<std::int64_t>(std::ceil(maxX)) + 1;
    const auto bottom = static_cast<std::int64_t>(std::ceil(maxY)) + 1;
    if (right <= left || bottom <= top) return {};
    return {left, top, right - left, bottom - top};
}

bool TransformSession::expandStorageForDestination(const PixelBounds& destination, QString* error)
{
    if (!m_document || !m_document->layers()) return false;
    const TileRect current = m_document->layers()->storageBounds();
    const std::int64_t right = destination.x + destination.width;
    const std::int64_t bottom = destination.y + destination.height;
    if (right > INT_MAX || bottom > INT_MAX || destination.x < INT_MIN || destination.y < INT_MIN) {
        setError(error, QStringLiteral("The transformed content is too large for the layer storage on this platform."));
        return false;
    }
    TileRect wanted = current;
    wanted.left = std::min(wanted.left, destination.x);
    wanted.top = std::min(wanted.top, destination.y);
    wanted.right = std::max(wanted.right, right);
    wanted.bottom = std::max(wanted.bottom, bottom);
    if (wanted == current) return true;
    if (!m_document->layers()->expandStorage(wanted)) {
        setError(error, QStringLiteral("Could not grow the layer storage for the transformed content."));
        return false;
    }
    return true;
}

bool TransformSession::renderDestination(QString* error)
{
    if (!m_document || m_captures.empty()) return false;
    const transform::Matrix matrix = m_state.matrix();
    QTransform mapping(matrix.a, matrix.b, matrix.c, matrix.d, matrix.e, matrix.f);
    for (auto& capture : m_captures) {
        Layer* layer = capture.layer;
        if (!layer || capture.image.isNull()) continue;
        auto& store = layer->tiles();
        const auto& geometry = store.geometry();
        auto range = geometry.tilesForRect(TileRect{m_destinationAtCommit.x, m_destinationAtCommit.y,
                                                    m_destinationAtCommit.x + m_destinationAtCommit.width,
                                                    m_destinationAtCommit.y + m_destinationAtCommit.height});
        if (!range) continue; // Entirely outside storage; nothing can be written.

        store.beginBatch();
        bool ok = true;
        for (std::int64_t ty = range->first.y; ty <= range->last.y && ok; ++ty) {
            for (std::int64_t tx = range->first.x; tx <= range->last.x && ok; ++tx) {
                const TilePoint tile{tx, ty};
                const auto tb = geometry.tileBounds(tile);
                if (!tb) continue;
                const int tw = static_cast<int>(tb->right - tb->left);
                const int th = static_cast<int>(tb->bottom - tb->top);
                if (tw <= 0 || th <= 0) continue;

                QImage tileImage(tw, th, QImage::Format_ARGB32_Premultiplied);
                if (tileImage.isNull()) {
                    setError(error, QStringLiteral("Not enough memory to render the transformed content."));
                    ok = false;
                    break;
                }
                tileImage.fill(0);
                {
                    QPainter painter(&tileImage);
                    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
                    painter.setClipRect(0, 0, tw, th);
                    const QTransform local(mapping.m11(), mapping.m12(), mapping.m21(), mapping.m22(),
                                           mapping.dx() - tb->left, mapping.dy() - tb->top);
                    painter.setTransform(local);
                    painter.drawImage(QPointF(static_cast<qreal>(m_sourceBounds.x),
                                              static_cast<qreal>(m_sourceBounds.y)),
                                      capture.image);
                }

                std::uint32_t* pixels = nullptr;
                std::size_t* nonzero = nullptr;
                bool created = false;
                const auto begin = store.beginTileEdit(tile, TileRect{tb->left, tb->top, tb->right, tb->bottom},
                                                       pixels, nonzero, created);
                if (begin != SparseTileStore::WriteResult::Changed) {
                    setError(error, QStringLiteral("Could not write the transformed pixels into this layer."));
                    ok = false;
                    break;
                }
                bool changed = false;
                for (int y = 0; y < th; ++y) {
                    const auto* src = reinterpret_cast<const std::uint32_t*>(tileImage.constScanLine(y));
                    const std::size_t row = static_cast<std::size_t>(tb->top + y - tb->top) * static_cast<std::size_t>(geometry.tileSize());
                    for (int x = 0; x < tw; ++x) {
                        const std::uint32_t incoming = src[x];
                        if (incoming == 0U) continue;
                        auto& dst = pixels[row + static_cast<std::size_t>(tb->left + x - tb->left)];
                        const std::uint32_t next = sourceOverPremultiplied(dst, incoming);
                        if (next == dst) continue;
                        dst = next;
                        changed = true;
                    }
                }
                if (changed && nonzero) {
                    std::size_t count = 0;
                    for (std::size_t i = 0; i < static_cast<std::size_t>(geometry.tileSize()) * static_cast<std::size_t>(geometry.tileSize()); ++i)
                        if (pixels[i] != 0U) ++count;
                    *nonzero = count;
                }
                store.endTileEdit(tile, changed);
            }
        }
        store.endBatch();
        if (!ok) return false;
    }
    return true;
}

bool TransformSession::updateSelectionAfterCommit(QString* error)
{
    if (!m_document || !m_document->hasSelection() || m_coverage.empty()) return true;
    const TileRect storage = m_document->layers()->storageBounds();
    if (storage.empty()) return true;
    const transform::Matrix inverse = m_state.matrix().inverted();
    if (!inverse.invertible()) {
        setError(error, QStringLiteral("The transform has no invertible mapping."));
        return false;
    }
    region::SelectionMask next(storage.left, storage.top, storage.width(), storage.height());
    const auto b = m_destinationAtCommit;
    const std::int64_t x0 = std::max(storage.left, b.x);
    const std::int64_t y0 = std::max(storage.top, b.y);
    const std::int64_t x1 = std::min(storage.right, b.x + b.width);
    const std::int64_t y1 = std::min(storage.bottom, b.y + b.height);
    for (std::int64_t y = y0; y < y1; ++y) {
        for (std::int64_t x = x0; x < x1; ++x) {
            const transform::Point source = inverse.map({static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5});
            const double lx = source.x - static_cast<double>(m_sourceBounds.x) - 0.5;
            const double ly = source.y - static_cast<double>(m_sourceBounds.y) - 0.5;
            const std::uint8_t cov = sampleCoverageBilinear(m_coverage, m_sourceBounds.width,
                                                            m_sourceBounds.height, lx, ly);
            if (cov != 0) next.setPixel(x, y, cov);
        }
    }
    m_document->pushSelectionSnapshot();
    m_document->selection().restore(next.snapshot());
    m_document->notifySelectionChanged();
    m_selectionSnapshotPushed = true;
    return true;
}

bool TransformSession::commit(QString* error)
{
    if (!isActive()) return false;
    if (!m_previewActive || m_state.isIdentity()) {
        // No pixels were displaced: end cleanly without touching history.
        if (m_previewActive) restoreSource(nullptr);
        clear();
        return true;
    }

    QString guardReason;
    if (!targetsEditable(&guardReason)) {
        restoreSource(nullptr);
        if (m_document) m_document->setModified(m_documentWasModified);
        setError(error, guardReason);
        clear();
        return false;
    }

    const PixelBounds destination = destinationBounds();
    if (destination.empty()) {
        setError(error, QStringLiteral("The transform produced an empty destination."));
        return false;
    }
    // Restore first so the undo command captures the true original tiles.
    if (!restoreSource(error)) return false;
    if (!expandStorageForDestination(destination, error)) {
        m_previewActive = false;
        return false;
    }

    const bool needsSelection = m_document->hasSelection() && !m_coverage.empty();
    if (m_history) {
        std::vector<Layer*> targets;
        targets.reserve(m_layers.size());
        for (const auto& layer : m_layers)
            if (layer) targets.push_back(layer);
        if (!m_history->beginStroke(targets, QStringLiteral("Transform"))) {
            setError(error, QStringLiteral("Could not start undo history for this transform."));
            return false;
        }
    }
    m_destinationAtCommit = destination;
    if (!clearSourceContribution(error) || !renderDestination(error)) {
        if (m_history && m_history->strokeActive()) m_history->cancelStroke();
        m_previewActive = false;
        emit previewChanged();
        return false;
    }
    if (m_history && !m_history->commitStroke()) {
        if (m_history->strokeActive()) m_history->cancelStroke();
        setError(error, QStringLiteral("Could not commit the transform to undo history."));
        m_previewActive = false;
        emit previewChanged();
        return false;
    }

    if (needsSelection) {
        if (!updateSelectionAfterCommit(error)) return false;
    }
    m_document->setModified(true);
    m_sourceImage = QImage();
    m_coverage.clear();
    clear();
    return true;
}

void TransformSession::cancel()
{
    if (!m_document) {
        clear();
        return;
    }
    restoreSource(nullptr);
    if (m_document) m_document->setModified(m_documentWasModified);
    clear();
}

void TransformSession::setState(const transform::TransformState& state, QString* error)
{
    if (!isActive() || !state.isValid()) return;
    if (!m_previewActive && !state.isIdentity()) {
        if (!preparePreview(error)) return;
    }
    m_state = state;
    emit stateChanged();
    emit previewChanged();
}

void TransformSession::setBoxPosition(double x, double y, QString* error)
{
    transform::TransformState next = m_state;
    next.setBoxPosition({x, y});
    setState(next, error);
}

void TransformSession::setBoxSize(double width, double height, QString* error)
{
    transform::TransformState next = m_state;
    next.setBoxSize(width, height);
    setState(next, error);
}

void TransformSession::setRotation(double degrees, QString* error)
{
    transform::TransformState next = m_state;
    next.setRotationDegrees(degrees);
    setState(next, error);
}

void TransformSession::setPivot(double x, double y, QString* error)
{
    transform::TransformState next = m_state;
    next.setPivotPreservingMapping({x, y});
    setState(next, error);
}

void TransformSession::flipHorizontal(QString* error)
{
    transform::TransformState next = m_state;
    next.flipHorizontal();
    setState(next, error);
}

void TransformSession::flipVertical(QString* error)
{
    transform::TransformState next = m_state;
    next.flipVertical();
    setState(next, error);
}

void TransformSession::reset(QString* error)
{
    transform::TransformState next = m_state;
    next.reset();
    setState(next, error);
}

void TransformSession::setError(QString* out, const QString& message)
{
    m_lastError = message;
    if (!out) return;
    *out = message;
    emit errorOccurred(message);
}

} // namespace komapaint
