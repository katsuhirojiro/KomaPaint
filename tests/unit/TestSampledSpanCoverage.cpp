#include "drawing/SampledSpanCoverage.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <limits>
using komapaint::drawing::SampledSpanCoverage;
int main() {
    std::mt19937_64 rng(0x21ca074d);
    auto rand=[&](double lo,double hi) { return lo+(hi-lo)*std::generate_canonical<double,53>(rng); };
    for (int trial=0;trial<2400;++trial) {
        const double x=rand(-35,35), y=rand(-35,35), r0=rand(.05,30), r1=rand(.05,30);
        double dx=rand(-35,35),dy=rand(-35,35);
        if(trial%7==0) dx=0;
        if(trial%11==0) dy=0;
        if(trial%17==0) dx=dy=0;
        SampledSpanCoverage geom(x,y,r0,dx,dy,r1-r0);
        for (int row=-36;row<36;++row) {
            SampledSpanCoverage::Row spans(geom,row,-72,72);
            for(int col=-72;col<72;++col) {
                std::uint16_t runMask=0; std::int64_t end=0;
                if (spans.run(col,72,runMask,end)) {
                    if (end<=col || end>72 || spans.mask(col)!=runMask || spans.mask(end-1)!=runMask) return 2;
                }
                std::uint16_t expected=0;
                for(int sy=0;sy<4;++sy) for(int sx=0;sx<4;++sx)
                    if(geom.contains(col,row,sx,sy)) expected |= std::uint16_t(1u<<(sy*4+sx));
                const auto actual=spans.mask(col);
                if(expected!=actual) {
                    std::printf("mismatch trial=%d x=%g y=%g r=%g dx=%g dy=%g dr=%g pixel=%d,%d expected=%x actual=%x\n",trial,x,y,r0,dx,dy,r1-r0,col,row,expected,actual);
                    return 1;
                }
            }
        }
    }
    // Huge valid document coordinates bypass quarter-index multiplication and
    // stay on scalar coverage rather than overflowing temporary span indices.
    const auto min=std::numeric_limits<std::int64_t>::min();
    const auto max=std::numeric_limits<std::int64_t>::max();
    for (auto base : {min,max-8}) {
        SampledSpanCoverage geom{double(base),double(base),4,0,0,0};
        SampledSpanCoverage::Row row(geom,base,base,base+4);
        for(auto x=base;x<base+4;++x) {
            std::uint16_t reference=0;
            for(int sy=0;sy<4;++sy) for(int sx=0;sx<4;++sx)
                if(geom.contains(x,base,sx,sy)) reference|=std::uint16_t(1u<<(sy*4+sx));
            if (row.mask(x)!=reference) return 3;
        }
    }
    std::puts("sampled span coverage matches scalar geometry");
}
