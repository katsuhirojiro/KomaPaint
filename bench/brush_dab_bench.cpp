// Production rasterizer microbenchmark. Timing covers the actual dab, including
// tile writes and invalidation, not the comparison/measurement scan. These are
// CPU wall times only, not input-to-display or device latency.
#include "drawing/BrushEngine.h"
#include "brush/BrushModel.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <vector>
using namespace komapaint;
using Clock = std::chrono::steady_clock;
static std::atomic<bool> countAlloc{false};
static std::atomic<std::size_t> allocations{0};
void* operator new(std::size_t n) { if (countAlloc.load(std::memory_order_relaxed)) ++allocations; if (void* p=std::malloc(n?n:1)) return p; throw std::bad_alloc(); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
static void changed(void* ctx, TilePoint) noexcept { ++*static_cast<std::size_t*>(ctx); }
static double pct(std::vector<double> values, double p) { std::sort(values.begin(), values.end()); return values[static_cast<std::size_t>((values.size()-1)*p)]; }
int main() {
    brush::BrushResource grain; grain.width=4; grain.height=4; grain.kind=brush::ResourceKind::Grayscale8;
    grain.setPixels({0,64,192,255,220,96,32,170,70,250,50,130,40,200,100,240});
    for (int size : {12,60,200,400}) for (int mode=0;mode<4;++mode) {
        SparseTileStore store(1024,1024); std::size_t notifications=0;
        store.setChangeCallback(changed,&notifications);
        BrushDefinition b; b.size=size; b.color=0xff3366cc; b.pressureOpacity=0;
        if (mode==1) b.hardness=.2;
        if (mode==2) b.opacity=.4;
        if (mode==3) { TextureGate gate; gate.image=&grain; gate.strength=.8; gate.rotationRadians=.37;
            b.textureGates=std::make_shared<const std::vector<TextureGate>>(std::vector<TextureGate>{gate}); }
        std::vector<double> times; times.reserve(120);
        std::vector<std::uint32_t> before(1024*1024);
        std::size_t modified=0; allocations=0;
        for(int i=0;i<120;++i) {
            // Closely overlapping dabs trace a small continuous figure-eight.
            const double angle=i*.12;
            InputSample p; p.x=512+size*.22*std::sin(angle); p.y=512+size*.22*std::sin(angle*2);
            const int loX=std::max(0,int(std::floor(p.x-size*.5-2)));
            const int hiX=std::min(1024,int(std::ceil(p.x+size*.5+2)));
            const int loY=std::max(0,int(std::floor(p.y-size*.5-2)));
            const int hiY=std::min(1024,int(std::ceil(p.y+size*.5+2)));
            for(int y=loY;y<hiY;++y) for(int x=loX;x<hiX;++x) before[std::size_t(y)*1024+x]=store.pixel({x,y}).value_or(0);
            countAlloc=true; auto start=Clock::now(); auto result=BrushRasterizer::dab(store,b,p); auto end=Clock::now(); countAlloc=false;
            if(result!=SparseTileStore::WriteResult::Changed && result!=SparseTileStore::WriteResult::Unchanged) return 2;
            times.push_back(std::chrono::duration<double,std::micro>(end-start).count());
            for(int y=loY;y<hiY;++y) for(int x=loX;x<hiX;++x) modified+=before[std::size_t(y)*1024+x]!=store.pixel({x,y}).value_or(0);
        }
        std::uint64_t hash=1469598103934665603ULL;
        for(int y=0;y<1024;++y) for(int x=0;x<1024;++x) {hash^=store.pixel({x,y}).value_or(0); hash*=1099511628211ULL;}
        std::printf("size=%d mode=%s p50=%.1fus p95=%.1fus changed-px/dab=%.0f footprint-px=%.0f invalidations=%zu allocs=%zu hash=%016llx\n",size,
            mode==0?"hard":mode==1?"soft":mode==2?"opacity40":"image-texture",pct(times,.5),pct(times,.95),double(modified)/120,
            3.141592653589793*size*size*.25,notifications,allocations.load(),static_cast<unsigned long long>(hash));
    }
}
