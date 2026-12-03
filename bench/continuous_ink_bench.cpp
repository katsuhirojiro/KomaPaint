// Opt-in swept coverage versus existing dabs; synthetic CPU only, not latency.
#include "drawing/BrushEngine.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
using namespace komapaint;
int main() {
    for(double size : {2.,8.,64.,200.}) for(bool swept : {false,true}) {
        auto budget=std::make_shared<DocumentMemoryBudget>(SparseTileStore::DefaultPixelBudget,nullptr);
        SparseTileStore store(1024,512); if(!store.setDocumentBudget(budget)) return 1;
        BrushDefinition b; b.size=size; b.pressureOpacity=0; b.spacing=.15;
        const auto start=std::chrono::steady_clock::now();
        InputSample p; p.x=100.25; p.y=256.25;
        if(swept) {
            ContinuousInkStroke stroke(store,b); if(!stroke.begin(p)) return 2;
            for(int i=1;i<=200;++i) { p.x=100.25+3*i; p.y=256.25+40*std::sin(i*.025); if(!stroke.extend(p)) return 3; }
            if(!stroke.end(p)) return 4;
        } else {
            BrushStroke stroke(store,b); if(!stroke.begin(p)) return 2;
            for(int i=1;i<=200;++i) { p.x=100.25+3*i; p.y=256.25+40*std::sin(i*.025); if(!stroke.extend(p)) return 3; }
            if(!stroke.end(p)) return 4;
        }
        const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        std::printf("size=%.0f mode=%s ms=%.3f peak_accounted_bytes=%zu artwork_bytes=%zu\n",size,swept?"swept":"dab",ms,budget->peakBytes(),budget->artworkBytes());
    }
}
