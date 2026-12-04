// Identical physical material workloads for before/after pickup comparisons.
// Digests cover all cell quantities, compositions and brush reservoir, not
// just pixels. Timings exclude hashing and are not UI or device latency.
#include "material/MaterialEngine.h"
#include "material/MaterialTileStore.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <string>
#include <vector>
using namespace komapaint; using namespace komapaint::material;
using Clock=std::chrono::steady_clock;
struct Hash {
    std::uint64_t value=1469598103934665603ULL;
    void add(std::uint64_t x){value=(value^x)*1099511628211ULL;}
    void text(const std::string& s){add(s.size());for(unsigned char c:s)add(c);}
    void real(double d){add(std::bit_cast<std::uint64_t>(d));}
    void f(float v){add(std::bit_cast<std::uint32_t>(v));}
    void batch(const PaintBatch& b){text(b.mediumId);add(b.pigments.size());for(const auto& p:b.pigments){text(p.pigmentId);add(p.residualArgb);real(p.mass);}real(b.water);real(b.binder);real(b.filler);real(b.wetness);real(b.consistency);real(b.drying);real(b.settling);}
};
int main(int argc, char** argv){
    PigmentLibrary pigments; MaterialEngine engine(pigments); auto presets=defaultBrushDefinitions();
    auto it=std::find_if(presets.begin(),presets.end(),[](const auto& b){return b.id=="watercolour-wash";});if(it==presets.end())return 2;
    auto brush=*it; brush.size=argc>1?std::strtod(argv[1],nullptr):36;
    brush.nominalSize=brush.size; brush.aspect=argc>2?std::strtod(argv[2],nullptr):brush.aspect;
    if(!brush.valid()) return 2;
    for(int round=0;round<7;++round){
        MaterialTileStore store(-128,-128,256,256,64);BrushReservoir reservoir(brush.effectiveReservoirCapacity());reservoir.reload(brush);
        auto t=Clock::now();
        for(int k=0;k<8;++k){
            MaterialStroke stroke(store,brush,reservoir,engine,watercolourProfile(),coldPressedPaper());
            const double y=-32+k*7; if(!stroke.begin({-70.,y,{.8,.25,.2,0.}}))return 3;
            for(int i=1;i<13;++i)if(!stroke.extend({-70.+i*10.,y+4*std::sin(i*.5),{.7+.01*i,.3,.2,.1}}))return 4;
            if(!stroke.end({60.,y,{.75,.2,.1,0.}}))return 5;
        }
        const auto end=Clock::now();auto stats=engine.advanceWetMaterial(store,.25,coldPressedPaper());if(stats.failed)return 6;
        Hash hash;hash.batch(reservoir.batch());hash.add(store.dirtyVersion());
        const auto& compositions=store.compositions();hash.add(compositions.size());
        for(const auto& c:compositions){hash.text(c.mediumId);hash.add(c.pigments.size());for(const auto& p:c.pigments){hash.text(p.pigmentId);hash.add(p.residualArgb);hash.real(p.mass);}}
        auto tiles=store.allocatedTilePoints();std::sort(tiles.begin(),tiles.end(),[](auto a,auto b){return a.y==b.y?a.x<b.x:a.y<b.y;});
        for(auto t:tiles){hash.add(t.x);hash.add(t.y);for(const auto& e:store.tileEntries(t)){const auto& c=e.cell;hash.add(e.localIndex);hash.add(c.compositionId);hash.f(c.pigmentMass);hash.f(c.water);hash.f(c.binder);hash.f(c.filler);hash.f(c.wetness);hash.f(c.consistency);hash.f(c.drying);hash.f(c.settling);}}
        std::printf("round=%d stroke_ms=%.3f tiles=%zu bytes=%zu hash=%016llx\n",round,std::chrono::duration<double,std::milli>(end-t).count(),tiles.size(),store.allocatedBytes(),static_cast<unsigned long long>(hash.value));
    }
}
