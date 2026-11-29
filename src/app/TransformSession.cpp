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

bool TransformSession::begin(CanvasDocument* document, UndoStack* history, QString* error)
{
    if (isActive() && m_previewActive) restoreSource(nullptr);
    clear();
    if (!document || !document->layers()) {
        setError(error, QStringLiteral("No active document."));
        return false;
    }
    auto* layer = document->layers()->layerAt(document->layers()->activeLayerIndex());
    if (!layer || !layer->isVisible() || layer->isLocked()) {
        setError(error, QStringLiteral("Select a visible, unlocked raster layer to transform."));
        return false;
    }
    if (layer->materialTiles().allocatedTiles() > 0) {
        setError(error, QStringLiteral("This layer contains realistic paint, which the transform tool cannot move yet. Use a raster layer."));
        return false;
    }

    m_document = document;
    m_history = history;
    m_layer = layer;
    m_documentWasModified = document->isModified();
    m_sourceBounds = computeSourceBounds();
    if (m_sourceBounds.empty()) {
        clear();
        setError(error, QStringLiteral("The active layer has no visible pixels to transform."));
        return false;
    }
    m_state = transform::TransformState(transform::Rect{
        static_cast<double>(m_sourceBounds.x), static_cast<double>(m_sourceBounds.y),
        static_cast<double>(m_sourceBounds.width), static_cast<double>(m_sourceBounds.height)});
    emit activeChanged();
    emit stateChanged();
    return true;
}

void TransformSession::clear()
{
    m_document = nullptr;
    m_history = nullptr;
    m_layer = nullptr;
    m_sourceBounds = {};
    m_destinationAtCommit = {};
    m_coverage.clear();
    m_sourceImage = QImage();
    m_sourceTiles.clear();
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
    if (!m_document || !m_layer) return result;
    const auto& store = m_layer->tiles();
    const auto& geometry = store.geometry();
    if (!geometry.isValid()) return result;

    std::int64_t left = 0, top = 0, right = 0, bottom = 0;
    bool hasCandidate = false;
    if (m_document->hasSelection()) {
        const auto b = m_document->selection().bounds();
        if (b.empty()) return result;
        left = std::max<std::int64_t>(0, b.x);
        top = std::max<std::int64_t>(0, b.y);
        right = std::min<std::int64_t>(geometry.width(), b.x + b.width);
        bottom = std::min<std::int64_t>(geometry.height(), b.y + b.height);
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
    if (!hasCandidate) return result;

    auto range = geometry.tilesForRect(TileRect{left, top, right, bottom});
    if (!range) return result;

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
    if (maxX < minX || maxY < minY) return result;
    result = {minX, minY, maxX - minX + 1, maxY - minY + 1};
    return result;
}

std::uint8_t TransformSession::coverageAt(std::int64_t x, std::int64_t y) const
{
    if (!m_document || !m_document->hasSelection()) return 255;
    if (!insideDocument(x, y)) return 0;
    return m_document->selection().at(x, y);
}

bool TransformSession::insideDocument(std::int64_t x, std::int64_t y) const
{
    return m_document && x >= 0 && y >= 0 && x < m_document->width() && y < m_document->height();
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

bool TransformSession::captureSource(QString* error)
{
    if (!m_document || !m_layer || m_sourceBounds.empty()) return false;
    if (m_sourceBounds.width > INT_MAX || m_sourceBounds.height > INT_MAX) {
        setError(error, QStringLiteral("This content is too large for a single transform preview on this platform."));
        return false;
    }
    const int width = static_cast<int>(m_sourceBounds.width);
    const int height = static_cast<int>(m_sourceBounds.height);
    QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) {
        setError(error, QStringLiteral("Not enough memory to capture the transform source."));
        return false;
    }
    image.fill(0);
    m_coverage.clear();
    const bool hasSelection = m_document->hasSelection();
    if (hasSelection) {
        m_coverage.resize(static_cast<std::size_t>(m_sourceBounds.width * m_sourceBounds.height));
    }

    const auto& store = m_layer->tiles();
    const auto& geometry = store.geometry();
    const int tileSize = geometry.tileSize();
    auto range = geometry.tilesForRect(TileRect{m_sourceBounds.x, m_sourceBounds.y,
                                                m_sourceBounds.x + m_sourceBounds.width,
                                                m_sourceBounds.y + m_sourceBounds.height});
    if (!range) {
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
                    const std::uint8_t cov = coverageAt(x, y);
                    const auto lx = static_cast<std::size_t>(x - m_sourceBounds.x);
                    const auto ly = static_cast<std::size_t>(y - m_sourceBounds.y);
                    if (hasSelection) m_coverage[ly * static_cast<std::size_t>(m_sourceBounds.width) + lx] = cov;
                    if (old == 0U || cov == 0) continue;
                    dst[lx] = scalePremultiplied(old, cov);
                }
            }
        }
    }

    // Snapshot every touched tile before any preview clearing. Empty snapshots
    // deliberately mean "tile absent", matching SparseTileStore::restoreTiles.
    m_sourceTiles.clear();
    m_sourceTiles.reserve(static_cast<std::size_t>(
        (range->last.x - range->first.x + 1) * (range->last.y - range->first.y + 1)));
    for (std::int64_t ty = range->first.y; ty <= range->last.y; ++ty) {
        for (std::int64_t tx = range->first.x; tx <= range->last.x; ++tx) {
            SparseTileStore::TileSnapshot snapshot;
            snapshot.tile = TilePoint{tx, ty};
            const auto pixels = store.tilePixels(snapshot.tile);
            snapshot.pixels.assign(pixels.begin(), pixels.end());
            m_sourceTiles.push_back(std::move(snapshot));
        }
    }
    m_sourceImage = std::move(image);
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
    if (!m_document || !m_layer || m_sourceTiles.empty()) {
        m_previewActive = false;
        return false;
    }
    const auto result = m_layer->tiles().restoreTiles(m_sourceTiles);
    if (result != SparseTileStore::WriteResult::Changed
        && result != SparseTileStore::WriteResult::Unchanged) {
        setError(error, QStringLiteral("Could not restore the original pixels."));
        return false;
    }
    m_previewActive = false;
    emit previewChanged();
    emit stateChanged();
    return true;
}

bool TransformSession::clearSourceContribution(QString* error)
{
    if (!m_document || !m_layer || m_sourceImage.isNull() || m_sourceBounds.empty()) return false;
    auto& store = m_layer->tiles();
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
                    m_sourceImage.constScanLine(static_cast<int>(y - m_sourceBounds.y)));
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
    const QSize current = m_document->layers()->storageSize();
    const std::int64_t right = destination.x + destination.width;
    const std::int64_t bottom = destination.y + destination.height;
    if (right > INT_MAX || bottom > INT_MAX) {
        setError(error, QStringLiteral("The transformed content is too large for the layer storage on this platform."));
        return false;
    }
    const int width = std::max(current.width(), static_cast<int>(right));
    const int height = std::max(current.height(), static_cast<int>(bottom));
    if (width == current.width() && height == current.height()) return true;
    if (!m_document->layers()->expandStorage(QSize(width, height))) {
        setError(error, QStringLiteral("Could not grow the layer storage for the transformed content."));
        return false;
    }
    return true;
}

bool TransformSession::renderDestination(QString* error)
{
    if (!m_document || !m_layer || m_sourceImage.isNull()) return false;
    auto& store = m_layer->tiles();
    const auto& geometry = store.geometry();
    auto range = geometry.tilesForRect(TileRect{m_destinationAtCommit.x, m_destinationAtCommit.y,
                                                m_destinationAtCommit.x + m_destinationAtCommit.width,
                                                m_destinationAtCommit.y + m_destinationAtCommit.height});
    if (!range) return true; // Entirely outside storage; nothing can be written.

    const transform::Matrix matrix = m_state.matrix();
    QTransform mapping(matrix.a, matrix.b, matrix.c, matrix.d, matrix.e, matrix.f);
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
                QTransform local = mapping;
                local.setMatrix(local.m11(), local.m12(), local.m21(), local.m22(),
                                local.dx() - tb->left, local.dy() - tb->top);
                painter.setTransform(local);
                painter.drawImage(QPointF(static_cast<qreal>(m_sourceBounds.x),
                                          static_cast<qreal>(m_sourceBounds.y)),
                                  m_sourceImage);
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
    return ok;
}

bool TransformSession::updateSelectionAfterCommit(QString* error)
{
    if (!m_document || !m_document->hasSelection() || m_coverage.empty()) return true;
    const std::int64_t docW = m_document->width();
    const std::int64_t docH = m_document->height();
    if (docW <= 0 || docH <= 0) return true;
    const transform::Matrix inverse = m_state.matrix().inverted();
    if (!inverse.invertible()) {
        setError(error, QStringLiteral("The transform has no invertible mapping."));
        return false;
    }
    region::SelectionMask next(docW, docH);
    const auto b = m_destinationAtCommit;
    const std::int64_t x0 = std::max<std::int64_t>(0, b.x);
    const std::int64_t y0 = std::max<std::int64_t>(0, b.y);
    const std::int64_t x1 = std::min<std::int64_t>(docW, b.x + b.width);
    const std::int64_t y1 = std::min<std::int64_t>(docH, b.y + b.height);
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

    const PixelBounds destination = destinationBounds();
    if (destination.empty()) {
        setError(error, QStringLiteral("The transform produced an empty destination."));
        return false;
    }
    if (destination.x < 0 || destination.y < 0) {
        setError(error, QStringLiteral("This transform needs space to the left of or above the canvas, which this build does not store yet. Move the content right or down, or press Escape."));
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
        if (!m_history->beginStroke(m_layer, QStringLiteral("Transform"))) {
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
    m_sourceTiles.clear();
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
    if (out) *out = message;
    emit errorOccurred(message);
}

} // namespace komapaint
