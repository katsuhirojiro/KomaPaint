#pragma once

#include <cstdint>
#include <limits>
#include <optional>

namespace komapaint {

// Integer document pixels and half-open rectangles. Explicit edges avoid
// overflow from forming x + width for untrusted or out-of-document geometry.
struct TilePoint {
    std::int64_t x = 0;
    std::int64_t y = 0;
    bool operator==(const TilePoint&) const = default;
};
struct TileRect {
    std::int64_t left = 0;
    std::int64_t top = 0;
    std::int64_t right = 0;
    std::int64_t bottom = 0;
    bool operator==(const TileRect&) const = default;
    bool empty() const noexcept { return left >= right || top >= bottom; }
    // A half-open span can be wider than int64_t even when both edges are
    // valid. Accessors saturate; storage admission must reject such spans.
    static std::int64_t span(std::int64_t end, std::int64_t start) noexcept {
        constexpr auto max=std::numeric_limits<std::int64_t>::max();
        constexpr auto min=std::numeric_limits<std::int64_t>::min();
        if (start < 0 && end > max + start) return max;
        if (start > 0 && end < min + start) return min;
        return end - start;
    }
    std::int64_t width() const noexcept { return span(right,left); }
    std::int64_t height() const noexcept { return span(bottom,top); }
    bool representableDimensions() const noexcept {
        constexpr auto max=std::numeric_limits<std::int64_t>::max();
        return !empty() && !(left < 0 && right > max + left)
                        && !(top < 0 && bottom > max + top);
    }
};
struct TileAddress {
    TilePoint tile;
    TilePoint local;
    bool operator==(const TileAddress&) const = default;
};
// Both endpoints are inclusive tile indices, unlike pixel rectangles.
struct TileRange {
    TilePoint first;
    TilePoint last;
    bool operator==(const TileRange&) const = default;
};

// Limit a floating-point pixel edge to an integer interval without casting
// an out-of-range coordinate. The inclusive endpoints are already integral.
inline std::int64_t clampPixelEdge(double value, std::int64_t lo, std::int64_t hi) noexcept {
    if (!(value > static_cast<double>(lo))) return lo;
    if (value >= static_cast<double>(hi)) return hi;
    return static_cast<std::int64_t>(value);
}

// Tile grid over a storage rectangle in document coordinates. Storage may
// start left of or above the document (negative coordinates), so tile indices
// are signed. Tile indices are anchored at document zero and never renumbered
// when the storage rectangle grows: this keeps undo snapshots and serialized
// tile coordinates stable while artwork moves in any direction. A requested
// origin is rounded down to the tile grid, so a tile buffer's local zero is
// always the real tile top-left; the requested right/bottom edges stay exact.
class TileGeometry {
public:
    static constexpr int DefaultTileSize = 256;

    // Invalid dimensions or tile size produce an invalid grid, not undefined arithmetic.
    TileGeometry(std::int64_t width, std::int64_t height, int tileSize = DefaultTileSize);
    TileGeometry(std::int64_t left, std::int64_t top, std::int64_t width, std::int64_t height,
                 int tileSize = DefaultTileSize);
    bool isValid() const { return m_valid; }
    int tileSize() const { return m_tileSize; }
    std::int64_t left() const { return m_left; }
    std::int64_t top() const { return m_top; }
    std::int64_t right() const {
        if (m_width > 0 && m_left > std::numeric_limits<std::int64_t>::max() - m_width)
            return std::numeric_limits<std::int64_t>::max();
        if (m_width < 0 && m_left < std::numeric_limits<std::int64_t>::min() - m_width)
            return std::numeric_limits<std::int64_t>::min();
        return m_left + m_width;
    }
    std::int64_t bottom() const {
        if (m_height > 0 && m_top > std::numeric_limits<std::int64_t>::max() - m_height)
            return std::numeric_limits<std::int64_t>::max();
        if (m_height < 0 && m_top < std::numeric_limits<std::int64_t>::min() - m_height)
            return std::numeric_limits<std::int64_t>::min();
        return m_top + m_height;
    }
    std::int64_t width() const { return m_width; }
    std::int64_t height() const { return m_height; }
    TileRect bounds() const { return {m_left, m_top, right(), bottom()}; }
    bool contains(TileRect rect) const noexcept;
    std::optional<TileAddress> address(TilePoint pixel) const;
    std::optional<TileRect> clip(TileRect rect) const;
    // Round a fractional footprint outwards, clipping in floating point
    // before any conversion to integer pixels.
    std::optional<TileRect> rasterBounds(double left, double top, double right, double bottom) const;
    std::optional<TileRange> tilesForRect(TileRect rect) const;
    // Returns the tile's document-space bounds clipped to the storage rectangle.
    std::optional<TileRect> tileBounds(TilePoint tile) const;
    // Intersects a document rectangle with a tile and returns tile-local edges.
    std::optional<TileRect> localIntersection(TilePoint tile, TileRect rect) const;

private:
    std::int64_t m_left;
    std::int64_t m_top;
    std::int64_t m_width;
    std::int64_t m_height;
    int m_tileSize;
    bool m_valid;
};

} // namespace komapaint
