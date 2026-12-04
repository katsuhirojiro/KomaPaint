// Exact negative-coordinate input from TestStrokeFidelity, isolated for MSVC /O2.
#include "drawing/BrushEngine.h"
#include <cstdio>
#include <utility>
using namespace komapaint;
// Diagnostic only: does the old arithmetic fail in isolation? This does not
// prove how the former expression behaved in the original inlined context.
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__)
__attribute__((noinline))
#endif
static std::int64_t oldChunkIndex(std::int64_t p) {
    auto q=p/32; if (p%32<0) --q; return q;
}
int main() {
    for (const auto& c : {std::pair<std::int64_t,std::int64_t>{-65,-3}, {-64,-2}, {-63,-2},
                          {-33,-2}, {-32,-1}, {-31,-1}, {-1,-1}, {0,0}, {32,1}}) {
        if (oldChunkIndex(c.first)!=c.second) {
            std::printf("old arithmetic isolated mismatch %lld expected %lld got %lld\n",
                        (long long)c.first,(long long)c.second,(long long)oldChunkIndex(c.first)); return 8;
        }
    }
    std::puts("old arithmetic isolated values correct; original inlined context remains unresolved");
    BrushDefinition b; b.size=8; b.spacing=.3; b.pressureOpacity=0; b.color=0xff183060;
    SparseTileStore negative(-64,-64,128,128,16,SparseTileStore::DefaultPixelBudget);
    SparseTileStore translated(128,128,32);
    const InputSample a{-73.25,-40.75}, z{50.25,42.75};
    const InputSample ta{a.x+64,a.y+64}, tz{z.x+64,z.y+64};
    { ContinuousInkStroke s(negative,b); if(!s.begin(a)) { std::printf("negative begin failure %d\n",int(s.failureReason())); return 1; }
      if(!s.end(z)) { std::printf("negative end failure %d\n",int(s.failureReason())); return 1; } }
    { ContinuousInkStroke s(translated,b); if(!s.begin(ta)) { std::printf("translated begin failure %d\n",int(s.failureReason())); return 2; }
      if(!s.end(tz)) { std::printf("translated end failure %d\n",int(s.failureReason())); return 2; } }
    for(int y=-64;y<64;++y) for(int x=-64;x<64;++x)
        if(negative.pixel({x,y})!=translated.pixel({x+64,y+64})) {
            std::printf("mismatch %d,%d\n",x,y); return 3;
        }
    for (int x : {-64,-63,-33,-32,-31,-1,0,31,32,33,63}) {
        for (int y : {-64,-33,-32,-1,0,31,32,63}) {
            SparseTileStore probe(-64,-64,128,128,16,SparseTileStore::DefaultPixelBudget);
            ContinuousInkStroke stroke(probe,b); InputSample p; p.x=x; p.y=y;
            if (!stroke.begin(p) || !stroke.end(p)) { std::printf("boundary failure %d,%d reason %d\n",x,y,int(stroke.failureReason())); return 4; }
        }
    }
    // A stationary pointer may still grow because pressure changes. A repeated
    // identical sample must be inert, but the enlarged endpoint must draw.
    {
        BrushDefinition pressure=b; pressure.size=64; pressure.pressureSize=1;
        SparseTileStore store(-64,-64,128,128,32,SparseTileStore::DefaultPixelBudget);
        ContinuousInkStroke stroke(store,pressure);
        InputSample low{-.25,-.75}; low.pressure=.2;
        InputSample high=low; high.pressure=1;
        if (!stroke.begin(low)) return 9;
        const auto before=store.pixel({20,0});
        if (!stroke.extend(low) || store.pixel({20,0})!=before || !stroke.extend(high)) return 10;
        if (store.pixel({20,0}).value_or(0)==before.value_or(0) || !stroke.end(high)) return 11;
    }
    // Large, clipped stroke crosses both negative and positive tile/chunk
    // boundaries. A translated independent store must have the same output.
    for (double size : {2.0, 64.0, 200.0}) {
        BrushDefinition large=b; large.size=size;
        SparseTileStore left(-128,-128,256,256,32,SparseTileStore::DefaultPixelBudget), right(256,256,64);
        const InputSample p{-125.25,-80.75}, q{101.25,91.25};
        const InputSample pp{p.x+128,p.y+128}, qq{q.x+128,q.y+128};
        { ContinuousInkStroke s(left,large); if(!s.begin(p)||!s.end(q)) return 5; }
        { ContinuousInkStroke s(right,large); if(!s.begin(pp)||!s.end(qq)) return 6; }
        for(int y=-128;y<128;++y) for(int x=-128;x<128;++x)
            if(left.pixel({x,y})!=right.pixel({x+128,y+128})) {
                std::printf("large %.0f mismatch %d,%d\n",size,x,y); return 7;
            }
    }
    std::puts("negative fractional stroke and signed chunk boundaries passed");
}
