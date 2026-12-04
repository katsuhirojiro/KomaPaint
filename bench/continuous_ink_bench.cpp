// Identical event streams and timing boundaries for dab and experimental sweep.
// CPU microbenchmark, not input-to-display latency or a visual equivalence test.
#include "drawing/BrushEngine.h"
#include "brush/BrushModel.h"
#include <algorithm>
#include <array>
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
        p.pressure=shape>=2 ? .25+.75*(.5+.5*std::sin(i*.07)) : 1.;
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
    brush::BrushResource grain; grain.width=4; grain.height=4; grain.kind=brush::ResourceKind::Grayscale8;
    grain.setPixels({0,64,192,255,220,96,32,170,70,250,50,130,40,200,100,240});
    for(int shape=0;shape<4;++shape) for(int events : {20,200,600})
      for(double size : {2.,8.,64.,200.}) {
        const auto points=path(events,shape);
        struct Result { std::vector<double> samples; std::size_t peak=0, artwork=0; std::uint64_t output=0; };
        std::array<Result,3> result;
        // Rotate renderer order for every sample rather than running all of one
        // implementation first. Input and setup remain identical per renderer.
        for(int repeat=-1;repeat<repeats;++repeat) for(int order=0;order<3;++order) {
            const int mode=(order+repeat+1)%3;
            if (shape==3 && mode!=0) continue;
            auto budget=std::make_shared<DocumentMemoryBudget>(SparseTileStore::DefaultPixelBudget,nullptr);
            SparseTileStore store(-1024,-256,2048,512,256); if(!store.setDocumentBudget(budget)) return 1;
            BrushDefinition b; b.size=size; b.pressureOpacity=0; b.spacing=.15; b.pressureSize=shape>=2 ? 1 : 0;
            if(shape==3) { TextureGate gate; gate.image=&grain; gate.strength=.8; gate.rotationRadians=.37;
                b.textureGates=std::make_shared<const std::vector<TextureGate>>(std::vector<TextureGate>{gate}); }
            const auto start=std::chrono::steady_clock::now();
            if(mode) {
                ContinuousInkStroke stroke(store,b,mode==2 ? ContinuousInkStroke::CoverageAlgorithm::Scanline : ContinuousInkStroke::CoverageAlgorithm::Scalar);
                if(!stroke.begin(points.front())) return 2;
                for(std::size_t i=1;i<points.size();++i) if(!stroke.extend(points[i])) return 3;
                if(!stroke.end(points.back())) return 4;
            } else {
                BrushStroke stroke(store,b); if(!stroke.begin(points.front())) return 2;
                for(std::size_t i=1;i<points.size();++i) if(!stroke.extend(points[i])) return 3;
                if(!stroke.end(points.back())) return 4;
            }
            const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            if(repeat<0) continue;
            auto& r=result[mode]; r.samples.push_back(elapsed);
            r.peak=std::max(r.peak,budget->peakBytes()); r.artwork=budget->artworkBytes();
            const auto digest=hash(store); if (repeat && digest!=r.output) return 5; r.output=digest;
        }
        if(shape!=3 && result[1].output!=result[2].output) { std::fprintf(stderr,"sweep/span output mismatch\n"); return 6; }
        for(int mode=0;mode<3;++mode) {
            const char* shapeName=shape==0?"straight":shape==1?"curve":shape==2?"corner-pressure":"corner-texture";
            const char* modeName=mode==0?"dab":mode==1?"swept":"span";
            if(shape==3 && mode) { std::printf("shape=%s events=%d size=%.0f mode=%s unsupported=1\n",shapeName,events,size,modeName); continue; }
            auto& r=result[mode]; std::sort(r.samples.begin(),r.samples.end());
            std::printf("shape=%s events=%d size=%.0f mode=%s median_ms=%.3f range_ms=%.3f..%.3f peak_bytes=%zu artwork_bytes=%zu hash=%016llx\n",
                shapeName,events,size,modeName,r.samples[repeats/2],r.samples.front(),r.samples.back(),r.peak,r.artwork,static_cast<unsigned long long>(r.output));
        }
      }
}
