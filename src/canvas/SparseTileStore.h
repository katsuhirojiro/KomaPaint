#pragma once
#include "TileGeometry.h"
#include "DirtyTileTracker.h"
#include "DocumentMemoryBudget.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>
#include <limits>

namespace komapaint {

// CPU-owned premultiplied ARGB pixels. Missing tiles are transparent.
// This low-level store is not an editing transaction or undo mechanism.
class SparseTileStore {
public:
    enum class WriteResult { Changed, Unchanged, OutOfBounds, InvalidPixel, MemoryLimit, DocumentMemoryLimit, TrackingLimit, HistoryLimit, HistoryAllocationFailed, AllocationFailed };
    // A store has no fixed per-layer pixel quota. Admission is controlled by
    // the owning DocumentMemoryBudget (shared by every layer and adaptive to
    // the system's available memory) and, ultimately, by real allocation
    // failure. A fixed 256 MiB per-layer ceiling used to reject valid large
    // imports even when the machine had plenty of memory.
    static constexpr std::size_t DefaultPixelBudget = std::numeric_limits<std::size_t>::max();
    SparseTileStore(std::int64_t width, std::int64_t height,
                    int tileSize = TileGeometry::DefaultTileSize,
                    std::size_t pixelBudget = DefaultPixelBudget);
    // Storage may start left of or above document zero. Tile indices are
    // signed and anchored at document zero, so growing the rectangle never
    // renumbers existing tiles.
    SparseTileStore(std::int64_t left, std::int64_t top, std::int64_t width,
                    std::int64_t height, int tileSize = TileGeometry::DefaultTileSize,
                    std::size_t pixelBudget = DefaultPixelBudget);
    ~SparseTileStore();
    SparseTileStore(const SparseTileStore&) = delete;
    SparseTileStore& operator=(const SparseTileStore&) = delete;
    struct TileSnapshot { TilePoint tile; std::vector<std::uint32_t> pixels; }; // empty pixels = absent
    enum class CaptureResult { Ready, Limit, DocumentLimit, AllocationFailed };
    using BeforeChange = CaptureResult (*)(void*, TilePoint, bool, std::span<const std::uint32_t>) noexcept;
    void setBeforeChange(BeforeChange callback, void* context) noexcept { m_beforeChange = callback; m_beforeContext = context; }
    // A recorded stroke keeps emptied tile nodes alive so its already-captured
    // before images can be restored without allocating.
    bool beginRecordedStroke() noexcept;
    bool recordedStrokeFailed() const noexcept { return m_recordedFailure; }
    bool rollbackRecordedStroke(const std::vector<TileSnapshot>& before) noexcept;
    void commitRecordedStroke() noexcept;
    // All snapshots are applied atomically, or no pixels change.
    WriteResult restoreTiles(const std::vector<TileSnapshot>& snapshots, bool notify = true);
    std::size_t tileBytes() const { return m_tileBytes; }
    std::size_t pixelBudget() const { return m_pixelBudget; }
    // Attach only before artwork or a stroke exists. Standalone stores may
    // continue without a document budget.
    bool setDocumentBudget(std::shared_ptr<DocumentMemoryBudget> budget) noexcept;
    std::shared_ptr<DocumentMemoryBudget> documentBudget() const noexcept { return m_documentBudget; }
    using ChangeCallback = void (*)(void*, TilePoint) noexcept;
    void setChangeCallback(ChangeCallback callback, void* context) noexcept { m_callback = callback; m_callbackContext = context; }
    bool notifyingChange() const noexcept { return m_notifying; }
    bool isValid() const { return m_geometry.isValid() && m_tileSizeValid; }
    const TileGeometry& geometry() const { return m_geometry; }
    const DirtyTileTracker::Regions& dirtyRegions() const { return m_dirty.regions(); }
    std::uint64_t dirtyVersion() const { return m_dirty.version(); }
    bool acknowledgeDirty(TilePoint tile, std::uint64_t version) noexcept { return m_dirty.acknowledge(tile, version); }
    // View remains valid only until the next store mutation. Empty means absent.
    std::span<const std::uint32_t> tilePixels(TilePoint tile) const noexcept;
    std::size_t allocatedTiles() const { return m_tiles.size(); }
    std::size_t allocatedPixelBytes() const { return m_tiles.size() * m_tileBytes; }
    // All non-empty tiles ever allocated have nonzero content; returns their
    // points so callers (serialization) can enumerate artwork without probing.
    std::vector<TilePoint> allocatedTilePoints() const;
    std::optional<std::uint32_t> pixel(TilePoint point) const;
    // Coalesce change notifications for one bounded dab; pixel storage and dirty
    // tracking still update immediately. Must be paired on the owning thread.
    void beginBatch() noexcept;
    void endBatch() noexcept;
    WriteResult setPixel(TilePoint point, std::uint32_t argbPremultiplied);
    // Tile-level batch mutation helpers: perform reservation, before-change
    // capture, and dirty marking once per touched tile instead of per pixel.
    WriteResult beginTileEdit(TilePoint tile, TileRect dirtyDocRect,
                              std::uint32_t*& outPixels, std::size_t*& outNonzero,
                              bool& outCreated) noexcept;
    void endTileEdit(TilePoint tile, bool anyChanged) noexcept;
    // Resizing is deliberately restricted until a real crop/resize operation exists.
    bool resizeEmpty(std::int64_t width, std::int64_t height);
    bool resizeEmpty(TileRect bounds);
    // Grow the storage rectangle in any direction without moving a pixel.
    // Used by image import and transforms so artwork can live left of, above,
    // right of or below the document canvas. Never shrinks and never resamples.
    bool expandStorage(std::int64_t width, std::int64_t height);
    bool expandStorage(TileRect bounds);
private:
    WriteResult setPixelImpl(TilePoint point, std::uint32_t value);
    bool m_recordedStroke = false;
    bool m_recordedFailure = false;
    // Captured before any stroke writes; restored by move without allocation.
    std::optional<DirtyTileTracker> m_recordedDirty;
    struct Hash { std::size_t operator()(const TilePoint& p) const noexcept; };
    struct Tile { std::vector<std::uint32_t> pixels; std::size_t nonzero = 0; };
    unsigned m_batchDepth = 0;
    bool m_batchChanged = false;
    TilePoint m_batchFirst{}, m_batchLast{};
    BeforeChange m_beforeChange = nullptr;
    void* m_beforeContext = nullptr;
    bool m_notifying = false;
    ChangeCallback m_callback = nullptr;
    void* m_callbackContext = nullptr;
    TileGeometry m_geometry;
    DirtyTileTracker m_dirty;
    bool m_tileSizeValid;
    std::size_t m_tileBytes;
    std::size_t m_pixelBudget;
    std::shared_ptr<DocumentMemoryBudget> m_documentBudget;
    std::unordered_map<TilePoint, Tile, Hash> m_tiles;
};
} // namespace komapaint
