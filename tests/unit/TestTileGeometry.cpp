#include "canvas/TileGeometry.h"
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace komapaint;
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::cerr << "FAIL line " << __LINE__ << ": " << #__VA_ARGS__ << '\n'; std::exit(1); } } while (false)

int main()
{
    TileGeometry g(600, 513);
    CHECK(g.isValid());
    CHECK(g.tileSize() == 256);
    CHECK((g.address({0, 0}) == TileAddress{{0, 0}, {0, 0}}));
    CHECK((g.address({255, 255}) == TileAddress{{0, 0}, {255, 255}}));
    CHECK((g.address({256, 256}) == TileAddress{{1, 1}, {0, 0}}));
    CHECK((g.address({599, 512}) == TileAddress{{2, 2}, {87, 0}}));
    CHECK(!g.address({-1, 0})); CHECK(!g.address({0, -1}));
    CHECK(!g.address({600, 0})); CHECK(!g.address({0, 513}));
    CHECK((g.clip({-100, -10, 10, 20}) == TileRect{0, 0, 10, 20}));
    CHECK(!g.clip({-10, 0, 0, 1})); CHECK(!g.clip({1, 1, 1, 4}));
    CHECK(!g.clip({10, 10, 9, 20})); CHECK(!g.clip({600, 0, 700, 1}));
    CHECK((g.tilesForRect({0, 0, 256, 256}) == TileRange{{0, 0}, {0, 0}}));
    CHECK((g.tilesForRect({255, 255, 257, 257}) == TileRange{{0, 0}, {1, 1}}));
    CHECK((g.tilesForRect({-5, -5, 700, 700}) == TileRange{{0, 0}, {2, 2}}));
    CHECK(!g.tilesForRect({0, 0, 0, 1}));
    CHECK((g.tileBounds({2, 2}) == TileRect{512, 512, 600, 513}));
    CHECK(!g.tileBounds({3, 0})); CHECK(!g.tileBounds({-1, 0}));
    CHECK((g.localIntersection({1, 0}, {255, 2, 260, 300}) == TileRect{0, 2, 4, 256}));
    CHECK(!g.localIntersection({1, 0}, {0, 0, 256, 256}));
    TileGeometry small(9, 5, 4);
    CHECK((small.address({8, 4}) == TileAddress{{2, 1}, {0, 0}}));
    CHECK((small.tileBounds({2, 1}) == TileRect{8, 4, 9, 5}));
    CHECK(!TileGeometry(0, 5).isValid()); CHECK(!TileGeometry(1, 1, 0).isValid());
    CHECK(!TileGeometry(-1, 5).tilesForRect({0, 0, 1, 1}));
    const auto max = std::numeric_limits<std::int64_t>::max();
    const auto min = std::numeric_limits<std::int64_t>::min();
    const TileRect huge{min,min,max,max};
    CHECK(huge.width()==max && huge.height()==max && !huge.representableDimensions());
    const TileRect inverted{max,max,min,min};
    CHECK(inverted.width()==min && inverted.height()==min && !inverted.representableDimensions());
    TileGeometry large(max, max, 256);
    CHECK((large.clip({min, min, max, max}) == TileRect{0, 0, max, max}));
    auto last = large.address({max - 1, max - 1});
    CHECK(last.has_value());
    auto bounds = large.tileBounds(last->tile);
    CHECK(bounds && bounds->right == max && bounds->bottom == max);
    CHECK(!large.tileBounds({max, max}));
    CHECK(!large.tileBounds({min, 0}));
    CHECK(!large.localIntersection({max, 0}, {0, 0, 1, 1}));
    CHECK(!TileGeometry(min, 0, 10, 10, 3).isValid());
    TileGeometry extreme(min, min, 128, 128, 32);
    CHECK(extreme.isValid());
    CHECK((extreme.address({min, min}) == TileAddress{{min/32, min/32}, {0, 0}}));
    CHECK((extreme.address({min+31, min+32}) == TileAddress{{min/32, min/32+1}, {31, 0}}));
    CHECK(extreme.tileBounds({min/32, min/32}).has_value());
    for (int size : {3, 16, 32, 256}) {
        TileGeometry family(-1024, -1024, 2048, 2048, size);
        for (int x = -1024; x < 1024; ++x) {
            auto a = family.address({x,x});
            CHECK(a && a->local.x >= 0 && a->local.x < size);
            CHECK(a->tile.x * size + a->local.x == x);
            auto tb=family.tileBounds(a->tile);
            CHECK(tb && x>=tb->left && x<tb->right);
        }
    }
    // Signed-origin storage: negative document pixels belong to negative tiles
    // with floor semantics, and growing in any direction keeps tile numbers.
    TileGeometry signedGrid(-300, -200, 800, 600);
    CHECK(signedGrid.isValid());
    // Origins snap down to a tile boundary so a tile buffer's local zero is
    // the real tile top-left; the requested pixels and right/bottom edges do
    // not move.
    CHECK(signedGrid.left() == -512 && signedGrid.top() == -256);
    CHECK(signedGrid.right() == 500 && signedGrid.bottom() == 400);
    CHECK((signedGrid.address({-300, -200}) == TileAddress{{-2, -1}, {212, 56}}));
    CHECK((signedGrid.address({-1, -1}) == TileAddress{{-1, -1}, {255, 255}}));
    CHECK((signedGrid.address({0, 0}) == TileAddress{{0, 0}, {0, 0}}));
    CHECK((signedGrid.address({255, 255}) == TileAddress{{0, 0}, {255, 255}}));
    CHECK(!signedGrid.address({-513, 0})); CHECK(!signedGrid.address({500, 0}));
    CHECK((signedGrid.tileBounds({-2, -1}) == TileRect{-512, -256, -256, 0}));
    CHECK((signedGrid.tileBounds({-1, -1}) == TileRect{-256, -256, 0, 0}));
    CHECK((signedGrid.tilesForRect({-520, -260, 520, 260}) == TileRange{{-2, -1}, {1, 1}}));
    CHECK(signedGrid.contains({-300, -200, 500, 400}));
    CHECK(!signedGrid.contains({-513, -256, 0, 0}));
    const auto raster = signedGrid.rasterBounds(-300.7, -200.2, -299.1, -199.8);
    CHECK(raster && *raster == TileRect{-301, -201, -299, -199});
    std::cout << "Tile geometry tests passed\n";
}
