#pragma once

#include "DirtyTileTracker.h"
#include "SparseTileStore.h"

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace komapaint {

// Detached copy of a digital tile store. Capture must be called on the store's
// owning thread, with no concurrent mutation. After capture, const reads may be
// made on other threads while this object remains alive and unmodified.
//
// This does NOT snapshot material, layer metadata, selections or a document,
// and sourceVersion is not a complete document revision token. It is therefore
// not sufficient on its own to validate or commit an asynchronous operation.
// Tile pixel allocations are not yet charged to DocumentMemoryBudget; callers
// must not use this for unbounded production snapshots without resource
// accounting and an owner-thread lifetime policy.
class ImmutableTileSnapshot {
public:
    ImmutableTileSnapshot(const ImmutableTileSnapshot&) = delete;
    ImmutableTileSnapshot& operator=(const ImmutableTileSnapshot&) = delete;
    // Some standard libraries allocate a sentinel when moving a map. Let a
    // bad_alloc propagate to capture's failure handler rather than terminate.
    ImmutableTileSnapshot(ImmutableTileSnapshot&&) = default;
    ImmutableTileSnapshot& operator=(ImmutableTileSnapshot&&) = default;
    static std::optional<ImmutableTileSnapshot> capture(const SparseTileStore& source) noexcept;

    const TileGeometry& geometry() const noexcept { return m_geometry; }
    std::uint64_t sourceVersion() const noexcept { return m_sourceVersion; }
    std::size_t allocatedTiles() const noexcept { return m_tiles.size(); }
    std::span<const std::uint32_t> tilePixels(TilePoint tile) const noexcept;
    std::optional<std::uint32_t> pixel(TilePoint point) const noexcept;

private:
    explicit ImmutableTileSnapshot(const TileGeometry& geometry, std::uint64_t version)
        : m_geometry(geometry), m_sourceVersion(version) {}
    TileGeometry m_geometry;
    std::uint64_t m_sourceVersion;
    std::map<TilePoint, std::vector<std::uint32_t>, TilePointLess> m_tiles;
};

} // namespace komapaint
