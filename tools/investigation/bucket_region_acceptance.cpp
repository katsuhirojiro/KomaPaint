// Known-failing baseline diagnostic, deliberately not registered in CI yet.
// This tests region computation only, not a complete Bucket transaction.
#include "region/RegionEngine.h"
#include <cstdint>
#include <iostream>

using namespace komapaint;
using namespace komapaint::region;

namespace {
int failures = 0;
void check(bool ok, const char* name) {
    std::cout << (ok ? "PASS " : "FAIL ") << name << '\n';
    if (!ok) ++failures;
}
ReferenceSet refsFor(SparseTileStore& store, int w, int h) {
    ReferenceSet refs;
    refs.docWidth = w; refs.docHeight = h;
    refs.layersTopFirst.push_back({&store, &store, {}, store.dirtyVersion(), 1.0,
                                  BlendMode::Normal, true, true, true});
    return refs;
}
FillParams exactParams() {
    FillParams p;
    p.tolerance = 0; p.areaScaling = 0;
    p.antialiasing = false; p.colorBleeding = false;
    return p;
}
}
int main() {
    {
        constexpr int n = 2550;
        SparseTileStore store(n, n, 256);
        auto refs = refsFor(store, n, n);
        RegionEngine engine;
        const auto result = engine.computeConventionalFill(refs, n / 2, n / 2, exactParams());
        check(result.filledPixels == static_cast<std::size_t>(n) * n &&
              result.bounds.x == 0 && result.bounds.y == 0 &&
              result.bounds.width == n && result.bounds.height == n &&
              result.coverageAt(0, 0) == 255 && result.coverageAt(n - 1, n - 1) == 255,
              "2550-square blank region reaches all canvas edges");
    }
    {
        constexpr int w = 600, h = 300;
        SparseTileStore store(w, h, 256);
        auto refs = refsFor(store, w, h);
        RegionEngine engine;
        const auto p = exactParams();
        auto result = engine.computeConventionalFill(refs, 255, 127, p);
        check(result.filledPixels == w * h && result.coverageAt(256, 128) == 255 &&
              result.coverageAt(599, 299) == 255, "uniform region crosses 64 and 256 tile boundaries");
        auto repeated = engine.computeConventionalFill(refs, 255, 127, p);
        check(repeated.coverage == result.coverage && repeated.filledPixels == result.filledPixels,
              "repeated region analysis is consistent");
        check(engine.computeConventionalFill(refs, -1, 0, p).empty() &&
              engine.computeConventionalFill(refs, w, 0, p).empty() &&
              engine.computeConventionalFill(refs, 0, h, p).empty(), "out-of-bounds seeds rejected");
        SelectionMask selection(w, h);
        check(engine.computeConventionalFill(refs, 10, 10, p, &selection).filledPixels == w * h,
              "empty selection means unrestricted fill");
        selection.applyShape(SelectionShape::Rectangle, 250, 100, 270, 120, false, 0, SelectionOp::Replace);
        auto selected = engine.computeConventionalFill(refs, 255, 110, p, &selection);
        check(selected.coverageAt(255, 110) == 255 && selected.coverageAt(256, 110) == 255 &&
              selected.coverageAt(249, 110) == 0 &&
              engine.computeConventionalFill(refs, 10, 10, p, &selection).empty(),
              "active selection clips region and rejects seed outside selection");
    }
    {
        constexpr int w = 300, h = 200;
        SparseTileStore paint(w, h, 256), barrier(w, h, 256);
        for (int y = 0; y < h; ++y) barrier.setPixel({128, y}, 0xff000000U);
        auto refs = refsFor(paint, w, h);
        refs.layersTopFirst.insert(refs.layersTopFirst.begin(),
            {&barrier, &barrier, {}, barrier.dirtyVersion(), 1.0, BlendMode::Normal, true, false, false});
        RegionEngine engine;
        auto result = engine.computeConventionalFill(refs, 64, 100, exactParams());
        check(result.filledPixels == 128 * h && result.coverageAt(0, 0) == 255 &&
              result.coverageAt(127, 199) == 255 && result.coverageAt(128, 100) == 0 &&
              result.coverageAt(129, 100) == 0, "visible layer barrier reaches document edges");
        refs.mode = ReferenceMode::CurrentLayer;
        result = engine.computeConventionalFill(refs, 64, 100, exactParams());
        check(result.filledPixels == w * h && result.coverageAt(299, 199) == 255,
              "current layer mode excludes other layer");
    }
    std::cout << failures << " check(s) failed\n";
    return failures ? 1 : 0;
}
