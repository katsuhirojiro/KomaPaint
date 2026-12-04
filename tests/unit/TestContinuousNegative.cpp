// Exact negative-coordinate input from TestStrokeFidelity, isolated for MSVC /O2.
#include "drawing/BrushEngine.h"
#include <cstdio>
using namespace komapaint;
int main() {
    BrushDefinition b; b.size=8; b.spacing=.3; b.pressureOpacity=0; b.color=0xff183060;
    SparseTileStore negative(-64,-64,128,128,16,SparseTileStore::DefaultPixelBudget);
    SparseTileStore translated(128,128,32);
    const InputSample a{-73.25,-40.75}, z{50.25,42.75};
    const InputSample ta{a.x+64,a.y+64}, tz{z.x+64,z.y+64};
    { ContinuousInkStroke s(negative,b); if(!s.begin(a)||!s.end(z)) return 1; }
    { ContinuousInkStroke s(translated,b); if(!s.begin(ta)||!s.end(tz)) return 2; }
    for(int y=-64;y<64;++y) for(int x=-64;x<64;++x)
        if(negative.pixel({x,y})!=translated.pixel({x+64,y+64})) {
            std::printf("mismatch %d,%d\n",x,y); return 3;
        }
    std::puts("negative fractional stroke matches translated raster");
}
