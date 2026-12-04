// Identical event streams and timing boundaries for dab and experimental sweep.
// CPU microbenchmark, not input-to-display latency or a visual equivalence test.
#include "drawing/BrushEngine.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>
using namespace komapaint;

static std::vector<InputSample> path(int events, int shape) {
    std::vector<InputSample> points;
    for(int i=0;i<=events;++i) {
        InputSample p;
        p.x=-900.25+3*i;
        p.y=shape==0 ? -32.75 : shape==1 ? -32.75+40*std::sin(i*.025)
                                         : -32.75+((i/25)%2 ? 45-(i%25)*1.8 : (i%25)*1.8);
        p.pressure=shape==2 ? .25+.75*(.5+.5*std::sin(i*.07)) : 1.;
        points.push_back(p);
    }
    return points;
}
static std::uint64_t hash(const SparseTileStore& store) {
    auto tiles=store.allocatedTilePoints();
    std::sort(tiles.begin(),tiles.end(),[](auto a,auto b){return a.y==b.y ? a.x<b.x : a.y<b.y;});
    std::uint64_t h=1469598103934665603ULL;
    for(auto tile:tiles) {
        h=(h^std::uint64_t(tile.x))*1099511628211ULL;
        h=(h^std::uint64_t(tile.y))*1099511628211ULL;
        for(auto p:store.tilePixels(tile)) h=(h^p)*1099511628211ULL;
    }
    return h;
}
int main() {
    constexpr int repeats=7;
    for(int shape=0;shape<3;++shape) for(int events : {20,200,600})
      for(double size : {2.,8.,64.,200.}) {
        const auto points=path(events,shape);
        for(bool swept : {false,true}) {
            std::vector<double> samples;
            std::size_t peak=0, artwork=0;
            std::uint64_t output=0;
            for(int repeat=-1;repeat<repeats;++repeat) {
                auto budget=std::make_shared<DocumentMemoryBudget>(SparseTileStore::DefaultPixelBudget,nullptr);
                SparseTileStore store(-1024,-256,2048,512,256); if(!store.setDocumentBudget(budget)) return 1;
                BrushDefinition b; b.size=size; b.pressureOpacity=0; b.spacing=.15; b.pressureSize=shape==2 ? 1 : 0;
                const auto start=std::chrono::steady_clock::now();
                if(swept) {
                    ContinuousInkStroke stroke(store,b); if(!stroke.begin(points.front())) return 2;
                    for(std::size_t i=1;i<points.size();++i) if(!stroke.extend(points[i])) return 3;
                    if(!stroke.end(points.back())) return 4;
                } else {
                    BrushStroke stroke(store,b); if(!stroke.begin(points.front())) return 2;
                    for(std::size_t i=1;i<points.size();++i) if(!stroke.extend(points[i])) return 3;
                    if(!stroke.end(points.back())) return 4;
                }
                const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                if(repeat<0) continue;
                samples.push_back(elapsed); peak=std::max(peak,budget->peakBytes()); artwork=budget->artworkBytes();
                const auto digest=hash(store); if (repeat && digest!=output) return 5; output=digest;
            }
            std::sort(samples.begin(),samples.end());
            std::printf("shape=%s events=%d size=%.0f mode=%s median_ms=%.3f range_ms=%.3f..%.3f peak_bytes=%zu artwork_bytes=%zu hash=%016llx\n",
                shape==0?"straight":shape==1?"curve":"corner-pressure",events,size,swept?"swept":"dab",
                samples[repeats/2],samples.front(),samples.back(),peak,artwork,static_cast<unsigned long long>(output));
        }
      }
}
