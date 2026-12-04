#include "drawing/BrushEngine.h"
#include <cmath>
#include <cstdio>
#include <memory>
#include <random>
using namespace komapaint;
int main() {
    std::mt19937_64 random(0x55cd0287);
    auto uniform=[&](double lo,double hi) { return lo+(hi-lo)*std::generate_canonical<double,53>(random); };
    for(int trial=0;trial<80;++trial) {
        BrushDefinition brush; brush.size=trial%5==0 ? 64 : uniform(1,40);
        brush.pressureOpacity=0; brush.pressureSize=trial%3 ? 1 : 0; brush.color=0xff705038;
        SparseTileStore scalar(-96,-96,192,192,16,SparseTileStore::DefaultPixelBudget);
        SparseTileStore spans(-96,-96,192,192,32,SparseTileStore::DefaultPixelBudget);
        // Include a nontransparent background to test coverage compositing.
        if (scalar.setPixel({-32,0},0xff123456)!=SparseTileStore::WriteResult::Changed ||
            spans.setPixel({-32,0},0xff123456)!=SparseTileStore::WriteResult::Changed) return 1;
        ContinuousInkStroke a(scalar,brush), b(spans,brush,ContinuousInkStroke::CoverageAlgorithm::Scanline);
        InputSample p{uniform(-70,70),uniform(-70,70),uniform(.1,1.)};
        if(!a.begin(p)||!b.begin(p)) return 2;
        for(int step=0;step<6;++step) {
            if(step!=1) { p.x=uniform(-100,100); p.y=uniform(-100,100); }
            p.pressure=uniform(.1,1.);
            if(!(step==5 ? a.end(p) : a.extend(p)) || !(step==5 ? b.end(p) : b.extend(p))) return 3;
            for(int y=-96;y<96;++y) for(int x=-96;x<96;++x)
                if(scalar.pixel({x,y})!=spans.pixel({x,y})) {
                    std::printf("stroke mismatch trial=%d step=%d pixel=%d,%d\n",trial,step,x,y); return 4;
                }
        }
    }
    auto budget=std::make_shared<DocumentMemoryBudget>(0,nullptr);
    SparseTileStore limited(128,128); if(!limited.setDocumentBudget(budget)) return 5;
    BrushDefinition brush; brush.size=8; brush.pressureOpacity=0;
    { ContinuousInkStroke s(limited,brush,ContinuousInkStroke::CoverageAlgorithm::Scanline);
      if(s.begin({10.25,10.75}) || s.failureReason()!=SparseTileStore::WriteResult::DocumentMemoryLimit) return 6; }
    if(budget->usedBytes()!=0 || limited.allocatedTiles()!=0) return 7;
    std::puts("span and scalar incremental stroke output match; allocation failure preserved");
}
