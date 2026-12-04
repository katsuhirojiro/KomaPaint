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
