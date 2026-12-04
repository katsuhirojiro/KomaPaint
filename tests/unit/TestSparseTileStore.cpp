#include "canvas/SparseTileStore.h"
#include <cstdlib>
#include <limits>
#include <iostream>
using namespace komapaint;
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::cerr << "FAIL line " << __LINE__ << ": " << #__VA_ARGS__ << '\n'; std::exit(1); } } while (false)
int main()
{
    using R = SparseTileStore::WriteResult;
    SparseTileStore store(9, 5, 4, 128); // two 4x4 tiles
    CHECK(store.isValid()); CHECK(store.allocatedTiles() == 0);
    CHECK(store.pixel({8, 4}) == 0U); CHECK(!store.pixel({9, 4}));
    CHECK(store.setPixel({0, 0}, 0) == R::Unchanged); CHECK(store.allocatedTiles() == 0);
    CHECK(store.setPixel({-1, 0}, 0xff000000U) == R::OutOfBounds);
    CHECK(store.setPixel({0, 0}, 0x00112233U) == R::InvalidPixel);
    CHECK(store.setPixel({0, 0}, 0x80800000U) == R::Changed);
    CHECK(store.pixel({0, 0}) == 0x80800000U);
    CHECK(store.setPixel({0, 0}, 0x80800000U) == R::Unchanged);
    CHECK(store.setPixel({3, 3}, 0xff010203U) == R::Changed);
    CHECK(store.setPixel({3, 3}, 0xffaabbccU) == R::Changed);
    CHECK(store.setPixel({0, 0}, 0xff000000U) == R::Changed);
    CHECK(store.pixel({3, 3}) == 0xffaabbccU);
    CHECK(store.setPixel({4, 3}, 0xffffffffU) == R::Changed);
    CHECK(store.allocatedTiles() == 2); CHECK(store.allocatedPixelBytes() == 128);
    CHECK(store.setPixel({8, 4}, 0xffffffffU) == R::MemoryLimit);
    CHECK(store.pixel({8, 4}) == 0U); CHECK(!store.resizeEmpty(3, 3));
    CHECK(store.setPixel({0, 0}, 0) == R::Changed); CHECK(store.allocatedTiles() == 2);
    CHECK(store.pixel({3, 3}) == 0xffaabbccU);
    CHECK(store.setPixel({3, 3}, 0) == R::Changed); CHECK(store.allocatedTiles() == 1);
    CHECK(store.setPixel({8, 4}, 0xffffffffU) == R::Changed);
    CHECK(store.pixel({4, 3}) == 0xffffffffU);
    CHECK(store.setPixel({4, 3}, 0) == R::Changed);
    CHECK(store.setPixel({8, 4}, 0) == R::Changed);
    CHECK(store.allocatedTiles() == 0); CHECK(!store.resizeEmpty(2, 3));
    while (!store.dirtyRegions().empty()) { CHECK(store.acknowledgeDirty(store.dirtyRegions().begin()->first, store.dirtyVersion())); }
    CHECK(store.resizeEmpty(2, 3));
    CHECK(!store.pixel({2, 0})); CHECK(store.pixel({1, 2}) == 0U);
    // A full-resolution 8193 x 8193 image needs 33 x 33 opaque tiles (about
    // 272 MiB). The old fixed 256 MiB per-store ceiling rejected the 1025th
    // tile here even though the process had memory available.
    {
        SparseTileStore large(8193, 8193);
        CHECK(large.pixelBudget() == std::numeric_limits<std::size_t>::max());
        int allocated = 0;
        for (int ty = 0; ty < 33; ++ty) {
            for (int tx = 0; tx < 33; ++tx) {
                CHECK(large.setPixel({tx * 256, ty * 256}, 0xffffffffU) == R::Changed);
                ++allocated;
            }
        }
        CHECK(allocated == 1089);
        CHECK(large.allocatedTiles() == 1089);
        CHECK(large.allocatedPixelBytes() == 1089 * 256 * 256 * 4);
    }

    CHECK(!SparseTileStore(1, 1, 0).isValid());
    CHECK(!SparseTileStore(1, 1, 4097).isValid());
    // Signed storage: pixels left of and above document zero land in negative
    // tile indices and survive outward growth in every direction.
    SparseTileStore signedStore(-8, -8, 16, 16, 4, 4096);
    CHECK(signedStore.isValid());
    CHECK(signedStore.geometry().left() == -8);
    CHECK(signedStore.setPixel({-8, -8}, 0xffff0000U) == R::Changed);
    CHECK(signedStore.setPixel({-1, -1}, 0xff00ff00U) == R::Changed);
    CHECK(signedStore.setPixel({0, 0}, 0xff0000ffU) == R::Changed);
    CHECK(signedStore.allocatedTiles() == 3);
    CHECK(signedStore.pixel({-8, -8}) == 0xffff0000U);
    CHECK(signedStore.pixel({-1, -1}) == 0xff00ff00U);
    CHECK(signedStore.pixel({0, 0}) == 0xff0000ffU);
    CHECK(!signedStore.pixel({-9, 0}));
    CHECK(signedStore.expandStorage(TileRect{-16, -16, 24, 24}));
    CHECK(signedStore.geometry().left() == -16 && signedStore.geometry().top() == -16);
    CHECK(signedStore.pixel({-16, -16}) == 0U);
    CHECK(signedStore.setPixel({-16, 3}, 0xffffffffU) == R::Changed);
    CHECK(signedStore.pixel({-1, -1}) == 0xff00ff00U);
    CHECK(!signedStore.expandStorage(TileRect{-8, -8, 16, 16}));
    const auto savedBounds=signedStore.geometry().bounds();
    const auto min=std::numeric_limits<std::int64_t>::min(), max=std::numeric_limits<std::int64_t>::max();
    CHECK(!signedStore.expandStorage(TileRect{min,min,max,max}));
    CHECK(signedStore.geometry().bounds()==savedBounds);
    SparseTileStore a(4, 4, 4), b(4, 4, 4);
    CHECK(a.setPixel({0, 0}, 0xffffffffU) == R::Changed); CHECK(b.pixel({0, 0}) == 0U);
    std::cout << "Sparse tile storage tests passed\n";
}
