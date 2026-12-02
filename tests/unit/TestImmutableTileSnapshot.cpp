#include "canvas/ImmutableTileSnapshot.h"
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <new>
#include <thread>
#include <type_traits>

#ifdef _MSC_VER
// MSVC's std::map move allocates a sentinel and can throw. Capture must be
// able to catch that failure, including when moving into its optional result.
static_assert(!std::is_nothrow_move_constructible_v<komapaint::ImmutableTileSnapshot>);
#endif

// This executable owns its allocation-failure injection; never enable while
// a worker is running. Tests run checks even in Release builds.
static int failAfter = -1;
void* operator new(std::size_t n) {
    if (failAfter == 0) { failAfter = -1; throw std::bad_alloc(); }
    if (failAfter > 0) --failAfter;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::cerr << "FAIL line " << __LINE__ << ": " << #__VA_ARGS__ << '\n'; std::exit(1); } } while (false)
using namespace komapaint;

int main()
{
    using R = SparseTileStore::WriteResult;
    CHECK(!ImmutableTileSnapshot::capture(SparseTileStore(0, 0)));
    std::optional<ImmutableTileSnapshot> detached;
    {
        SparseTileStore store(-8, -8, 24, 24, 4);
        CHECK(store.setPixel({-8, -8}, 0xffff0000U) == R::Changed);
        CHECK(store.setPixel({-1, -1}, 0xff00ff00U) == R::Changed);
        CHECK(store.setPixel({4, 4}, 0xff0000ffU) == R::Changed);
        const auto version = store.dirtyVersion();
        detached = ImmutableTileSnapshot::capture(store);
        CHECK(detached && detached->sourceVersion() == version);
        CHECK(detached->allocatedTiles() == 3);
        CHECK(detached->pixel({-8, -8}) == 0xffff0000U);
        CHECK(detached->pixel({-1, -1}) == 0xff00ff00U);
        CHECK(detached->pixel({4, 4}) == 0xff0000ffU);
        CHECK(detached->pixel({8, 8}) == 0U);
        CHECK(!detached->pixel({16, 0}));
        CHECK(store.setPixel({-1, -1}, 0xffffffffU) == R::Changed);
        CHECK(store.setPixel({4, 4}, 0U) == R::Changed);
        CHECK(store.expandStorage(TileRect{-12, -12, 20, 20}));
        CHECK(detached->pixel({-1, -1}) == 0xff00ff00U);
        CHECK(detached->pixel({4, 4}) == 0xff0000ffU);
        CHECK(detached->geometry().bounds() == (TileRect{-8, -8, 16, 16}));
    }
    // Source is already destroyed; the worker only holds detached const data.
    std::atomic<bool> good{true};
    std::thread worker([&] {
        const auto& snapshot = *detached;
        for (int i = 0; i < 10000; ++i)
            if (snapshot.pixel({-1, -1}) != 0xff00ff00U || snapshot.pixel({4, 4}) != 0xff0000ffU)
                good.store(false);
    });
    worker.join();
    CHECK(good.load());

    // Mutations of a different, live store on its owner thread cannot affect
    // the detached copy being read concurrently by a worker.
    SparseTileStore live(8, 8, 4);
    CHECK(live.setPixel({0, 0}, 0xff112233U) == R::Changed);
    auto copy = ImmutableTileSnapshot::capture(live);
    CHECK(copy);
    std::thread reader([&] {
        const auto& snapshot = *copy;
        for (int i = 0; i < 10000; ++i)
            if (snapshot.pixel({0, 0}) != 0xff112233U) good.store(false);
    });
    for (int i = 0; i < 1000; ++i)
        CHECK(live.setPixel({0, 0}, (i & 1) ? 0xff000000U : 0xffffffffU) == R::Changed);
    reader.join();
    CHECK(good.load());

    int failures = 0, successes = 0;
    for (int n = 0; n < 25; ++n) {
        SparseTileStore store(8, 8, 4);
        auto budget = std::make_shared<DocumentMemoryBudget>();
        CHECK(store.setDocumentBudget(budget));
        CHECK(store.setPixel({0, 0}, 0xff123456U) == R::Changed);
        CHECK(store.setPixel({4, 4}, 0xffabcdefU) == R::Changed);
        auto version = store.dirtyVersion();
        auto artwork = budget->artworkBytes();
        failAfter = n;
        auto snapshot = ImmutableTileSnapshot::capture(store);
        failAfter = -1;
        if (snapshot) ++successes; else ++failures;
        CHECK(store.dirtyVersion() == version);
        CHECK(store.pixel({0, 0}) == 0xff123456U);
        CHECK(store.pixel({4, 4}) == 0xffabcdefU);
        CHECK(budget->artworkBytes() == artwork && budget->stagingBytes() == 0);
    }
    CHECK(failures >= 3 && successes > 0);
    std::cout << "Immutable tile snapshot tests passed; failed captures=" << failures << '\n';
}
