#include "TileGeometry.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace komapaint {
namespace {

// Floor division is the tile grid's only coordinate rule: -1 belongs to tile
// -1 at local index tileSize-1, not tile 0 at local index -1.
std::int64_t floorDiv(std::int64_t value, std::int64_t divisor) noexcept
{
    // divisor is positive. This form is valid even at INT64_MIN.
    return value >= 0 ? value / divisor : -1 - (-(value + 1) / divisor);
}

std::int64_t saturatingAdd(std::int64_t a, std::int64_t b) noexcept
{
    if (b > 0 && a > std::numeric_limits<std::int64_t>::max() - b)
        return std::numeric_limits<std::int64_t>::max();
    if (b < 0 && a < std::numeric_limits<std::int64_t>::min() - b)
        return std::numeric_limits<std::int64_t>::min();
    return a + b;
}

std::int64_t floorMod(std::int64_t value, std::int64_t divisor) noexcept
{
    const std::int64_t remainder = value % divisor;
    return remainder < 0 ? remainder + divisor : remainder;
}

} // namespace

TileGeometry::TileGeometry(std::int64_t width, std::int64_t height, int tileSize)
    : TileGeometry(0, 0, width, height, tileSize) {}

TileGeometry::TileGeometry(std::int64_t left, std::int64_t top, std::int64_t width,
                           std::int64_t height, int tileSize)
    : m_tileSize(tileSize), m_valid(false)
{
    if (width <= 0 || height <= 0 || tileSize <= 0) {
        m_left = left; m_top = top; m_width = width; m_height = height;
        return;
    }
    // A storage rectangle may start at any document coordinate, but a tile
    // buffer always represents a full tile anchored at a multiple of the tile
    // size. Snap the origin down so local index zero really is the tile's
    // top-left pixel; otherwise every left/top-clipped tile would need a
    // per-consumer offset. The requested pixels and right/bottom edges are
    // preserved exactly; the extra margin on the left/top is empty storage.
    const std::int64_t padX = floorMod(left, tileSize);
    const std::int64_t padY = floorMod(top, tileSize);
    // A snapped origin below INT64_MIN cannot represent a complete tile.
    if (left < std::numeric_limits<std::int64_t>::min() + padX ||
        top < std::numeric_limits<std::int64_t>::min() + padY) {
        m_left = left; m_top = top; m_width = width; m_height = height;
        return;
    }
    m_left = left - padX;
    m_top = top - padY;
    if (width > std::numeric_limits<std::int64_t>::max() - padX
        || height > std::numeric_limits<std::int64_t>::max() - padY) {
        m_width = width; m_height = height;
        return;
    }
    m_width = width + padX;
    m_height = height + padY;
    m_valid = true;
}

bool TileGeometry::contains(TileRect rect) const noexcept
{
    return m_valid && !rect.empty() && rect.left >= m_left && rect.top >= m_top
        && rect.right <= right() && rect.bottom <= bottom();
}

std::optional<TileAddress> TileGeometry::address(TilePoint pixel) const
{
    if (!m_valid || pixel.x < m_left || pixel.y < m_top || pixel.x >= right() || pixel.y >= bottom())
        return std::nullopt;
    return TileAddress{{floorDiv(pixel.x, m_tileSize), floorDiv(pixel.y, m_tileSize)},
                       {floorMod(pixel.x, m_tileSize), floorMod(pixel.y, m_tileSize)}};
}

std::optional<TileRect> TileGeometry::clip(TileRect rect) const
{
    if (!m_valid || rect.empty()) return std::nullopt;
    TileRect clipped{std::max(m_left, rect.left), std::max(m_top, rect.top),
                     std::min(right(), rect.right), std::min(bottom(), rect.bottom)};
    if (clipped.empty()) return std::nullopt;
    return clipped;
}

std::optional<TileRect> TileGeometry::rasterBounds(double left, double top, double rightEdge,
                                                   double bottomEdge) const
{
    if (!m_valid || !(left < rightEdge) || !(top < bottomEdge)) return std::nullopt;
    const TileRect bounds{clampPixelEdge(std::floor(left), m_left, right()),
                          clampPixelEdge(std::floor(top), m_top, bottom()),
                          clampPixelEdge(std::ceil(rightEdge), m_left, right()),
                          clampPixelEdge(std::ceil(bottomEdge), m_top, bottom())};
    if (bounds.empty()) return std::nullopt;
    return bounds;
}

std::optional<TileRange> TileGeometry::tilesForRect(TileRect rect) const
{
    auto c = clip(rect);
    if (!c) return std::nullopt;
    return TileRange{{floorDiv(c->left, m_tileSize), floorDiv(c->top, m_tileSize)},
                     {floorDiv(c->right - 1, m_tileSize), floorDiv(c->bottom - 1, m_tileSize)}};
}

std::optional<TileRect> TileGeometry::tileBounds(TilePoint tile) const
{
    if (!m_valid) return std::nullopt;
    const auto size = static_cast<std::int64_t>(m_tileSize);
    // tile is caller-supplied, not necessarily one obtained from address().
    if (tile.x > std::numeric_limits<std::int64_t>::max() / size ||
        tile.x < std::numeric_limits<std::int64_t>::min() / size ||
        tile.y > std::numeric_limits<std::int64_t>::max() / size ||
        tile.y < std::numeric_limits<std::int64_t>::min() / size) return std::nullopt;
    const std::int64_t x = tile.x * size;
    const std::int64_t y = tile.y * size;
    const TileRect tileRect{x, y, saturatingAdd(x, m_tileSize), saturatingAdd(y, m_tileSize)};
    return clip(tileRect);
}

std::optional<TileRect> TileGeometry::localIntersection(TilePoint tile, TileRect rect) const
{
    const auto b = tileBounds(tile);
    const auto c = clip(rect);
    if (!b || !c) return std::nullopt;
    const auto left = std::max(b->left, c->left);
    const auto top = std::max(b->top, c->top);
    const auto right = std::min(b->right, c->right);
    const auto bottom = std::min(b->bottom, c->bottom);
    if (left >= right || top >= bottom) return std::nullopt;
    const std::int64_t tileOriginX = tile.x * static_cast<std::int64_t>(m_tileSize);
    const std::int64_t tileOriginY = tile.y * static_cast<std::int64_t>(m_tileSize);
    return TileRect{left - tileOriginX, top - tileOriginY, right - tileOriginX, bottom - tileOriginY};
}

} // namespace komapaint
