// Opt-in swept coverage versus existing dabs; synthetic CPU only, not latency.
#include "drawing/BrushEngine.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
using namespace komapaint;
int main() {
    for(int events : {20,200,600}) for(double size : {2.,8.,64.,200.}) for(bool swept : {false,true}) {
        std::vector<double> samples;
        std::size_t peak=0, artwork=0;
        for(int repeat=0;repeat<7;++repeat) {
            auto budget=std::make_shared<DocumentMemoryBudget>(SparseTileStore::DefaultPixelBudget,nullptr);
            SparseTileStore store(2048,512); if(!store.setDocumentBudget(budget)) return 1;
            BrushDefinition b; b.size=size; b.pressureOpacity=0; b.spacing=.15;
            const auto start=std::chrono::steady_clock::now();
            InputSample p; p.x=100.25; p.y=256.25;
            if(swept) {
                ContinuousInkStroke stroke(store,b); if(!stroke.begin(p)) return 2;
                for(int i=1;i<=events;++i) { p.x=100.25+3*i; p.y=256.25+40*std::sin(i*.025); if(!stroke.extend(p)) return 3; }
                if(!stroke.end(p)) return 4;
            } else {
                BrushStroke stroke(store,b); if(!stroke.begin(p)) return 2;
                for(int i=1;i<=events;++i) { p.x=100.25+3*i; p.y=256.25+40*std::sin(i*.025); if(!stroke.extend(p)) return 3; }
                if(!stroke.end(p)) return 4;
            }
            samples.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
            peak=std::max(peak,budget->peakBytes()); artwork=budget->artworkBytes();
        }
        std::sort(samples.begin(),samples.end());
        std::printf("events=%d size=%.0f mode=%s median_ms=%.3f range_ms=%.3f..%.3f peak_accounted_bytes=%zu artwork_bytes=%zu\n",events,size,swept?"swept":"dab",samples[3],samples.front(),samples.back(),peak,artwork);
    }
}
