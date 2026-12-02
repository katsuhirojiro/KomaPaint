#include "ImmutableTileSnapshot.h"

#include <new>
#include <stdexcept>
#include <utility>

namespace komapaint {

std::optional<ImmutableTileSnapshot> ImmutableTileSnapshot::capture(const SparseTileStore& source) noexcept
{
    if (!source.isValid()) return std::nullopt;
    try {
        ImmutableTileSnapshot result(source.geometry(), source.dirtyVersion());
        for (const auto point : source.allocatedTilePoints()) {
            const auto pixels = source.tilePixels(point);
            if (!pixels.empty())
                result.m_tiles.emplace(point, std::vector<std::uint32_t>(pixels.begin(), pixels.end()));
        }
        return std::optional<ImmutableTileSnapshot>{std::move(result)};
    } catch (const std::bad_alloc&) {
        return std::nullopt;
    } catch (const std::length_error&) {
        return std::nullopt;
    }
}

std::span<const std::uint32_t> ImmutableTileSnapshot::tilePixels(TilePoint tile) const noexcept
{
    const auto it = m_tiles.find(tile);
    return it == m_tiles.end() ? std::span<const std::uint32_t>{} : std::span<const std::uint32_t>{it->second};
}

std::optional<std::uint32_t> ImmutableTileSnapshot::pixel(TilePoint point) const noexcept
{
    const auto address = m_geometry.address(point);
    if (!address) return std::nullopt;
    const auto pixels = tilePixels(address->tile);
    if (pixels.empty()) return std::uint32_t{0};
    const auto index = static_cast<std::size_t>(address->local.y) * static_cast<std::size_t>(m_geometry.tileSize())
                     + static_cast<std::size_t>(address->local.x);
    return pixels[index];
}

} // namespace komapaint
