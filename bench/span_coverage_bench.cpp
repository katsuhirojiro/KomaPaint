// Coverage-only comparison; not a complete stroke or device latency benchmark.
#include "drawing/SampledSpanCoverage.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>
using komapaint::drawing::SampledSpanCoverage;
int main() {
    for(int diameter : {2,8,64,200}) {
        std::uint64_t hashes[2]{};
        std::vector<double> elapsed[2];
        for(int rep=-1;rep<7;++rep) for(int order=0;order<2;++order) {
                const int mode=(order+rep+1)%2;
                std::uint64_t h=0;
                const auto start=std::chrono::steady_clock::now();
                for(int seg=0;seg<200;++seg) {
                    SampledSpanCoverage geometry(-10.25+seg*3,5.75,diameter*.5,3,1.25,0);
                    const auto l=std::int64_t(-15+seg*3-diameter/2), r=std::int64_t(-5+seg*3+diameter/2);
                    for(int y=-diameter/2-2;y<diameter/2+14;++y) {
                        if(mode) {
                            SampledSpanCoverage::Row row(geometry,y,l,r);
                            for(auto x=l;x<r;++x) h=(h*33)^row.mask(x);
                        } else {
                            for(auto x=l;x<r;++x) {
                                std::uint16_t mask=0;
                                for(int sy=0;sy<4;++sy) for(int sx=0;sx<4;++sx)
                                    if(geometry.contains(x,y,sx,sy)) mask|=std::uint16_t(1u<<(sy*4+sx));
                                h=(h*33)^mask;
                            }
                        }
                    }
                }
                const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                if(rep>=0) { if(rep && hashes[mode]!=h) return 1; hashes[mode]=h; elapsed[mode].push_back(ms); }
        }
        if(hashes[0]!=hashes[1]) return 2;
        for(int mode=0;mode<2;++mode) {
            auto& samples=elapsed[mode]; std::sort(samples.begin(),samples.end());
            std::printf("diameter=%d coverage=%s median_ms=%.3f range_ms=%.3f..%.3f hash=%016llx\n",diameter,mode?"span":"scalar",samples[3],samples.front(),samples.back(),(unsigned long long)hashes[mode]);
        }
    }
}
