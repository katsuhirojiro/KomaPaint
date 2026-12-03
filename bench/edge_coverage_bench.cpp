// Straight-stroke production dab raster versus a sampled swept-disc reference.
// The reference is a different painting model, not an asserted replacement.
#include "drawing/BrushEngine.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
using namespace komapaint;

static int sweptAlpha(int x, int y, double diameter)
{
    constexpr int samples = 8;
    constexpr double startX=20.25, endX=220.25, centreY=64.25;
    const double radius=diameter/2;
    int inside=0;
    for(int sy=0;sy<samples;++sy) for(int sx=0;sx<samples;++sx) {
        const double px=x+(sx+.5)/samples, py=y+(sy+.5)/samples;
        const double nearest=std::clamp(px,startX,endX);
        inside += std::hypot(px-nearest,py-centreY) <= radius;
    }
    return (inside*255+samples*samples/2)/(samples*samples);
}
int main()
{
    for(double size : {2.,4.,8.,16.,64.}) for(double spacing : {.15,.3,.5}) {
        SparseTileStore surface(256,128), swept(256,128);
        BrushDefinition b; b.size=size; b.spacing=spacing; b.pressureOpacity=0; b.hardness=1;
        BrushStroke line(surface,b); InputSample p; p.x=20.25; p.y=64.25;
        if (!line.begin(p)) return 1;
        ContinuousInkStroke continuous(swept,b);
        if (!continuous.begin(p)) return 1;
        p.x=220.25; if (!line.end(p) || !continuous.end(p)) return 1;
        long long alphaError=0, sweptError=0;
        for(int y=0;y<128;++y) for(int x=0;x<256;++x) {
            const int alpha=surface.pixel({x,y}).value_or(0)>>24;
            const auto reference=sweptAlpha(x,y,size);
            alphaError += std::abs(alpha-reference);
            sweptError += std::abs(int(swept.pixel({x,y}).value_or(0)>>24)-reference);
        }
        std::printf("size=%.0f spacing=%.2f reference8_dab_error=%lld reference8_swept4_error=%lld",size,spacing,alphaError,sweptError);
        for(int y=30;y<100;++y) {
            int minimum=255,maximum=0;
            for(int x=30;x<210;++x) {
                const int alpha=surface.pixel({x,y}).value_or(0)>>24;
                minimum=std::min(minimum,alpha); maximum=std::max(maximum,alpha);
            }
            if(maximum && minimum!=255) std::printf(" y%+d=%d..%d",y-64,minimum,maximum);
        }
        std::puts("");
    }
}
