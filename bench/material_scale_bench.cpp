// Production Realistic material stroke and render sweep; not device latency.
#include "material/MaterialEngine.h"
#include "material/MaterialTileStore.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>
using namespace komapaint;
using namespace komapaint::material;
using Clock = std::chrono::steady_clock;
int main() {
    PigmentLibrary pigments; MaterialEngine engine(pigments);
    auto presets = defaultBrushDefinitions();
    const BrushDefinition* base = nullptr;
    for (const auto& b : presets) if (b.id == "watercolour-wash") base = &b;
    if (!base) return 1;
    for (int size : {12,60,200}) for (int shape=0;shape<2;++shape)
        for (int speed=0;speed<2;++speed) for (int texture=0;texture<2;++texture) {
            BrushDefinition brush=*base; brush.size=size; brush.nominalSize=size;
            brush.textureStrength = texture ? .7 : 0.;
            MaterialTileStore store(512,512,64);
            BrushReservoir reservoir(brush.effectiveReservoirCapacity());
            if (!reservoir.reload(brush)) return 2;
            MaterialStroke stroke(store,brush,reservoir,engine,watercolourProfile(),coldPressedPaper());
            auto point = [&](int i) {
                double t=double(i)/24;
                double x=80+350*t;
                double y=shape==0 ? (i<12 ? 180.0 : 180.0+((i-12)*10.0))
                                  : 230+60*std::sin(t*6.283185307179586);
                return MaterialSample{x,y,{.75,speed ? .85 : .1,.1,0}};
            };
            auto start=Clock::now();
            if (!stroke.begin(point(0))) return 3;
            for(int i=1;i<24;++i) if (!stroke.extend(point(i))) return 4;
            if (!stroke.end(point(24)) || stroke.failed()) return 5;
            auto middle=Clock::now();
            auto tiles=store.activeTilePoints();
            MaterialRenderer renderer(engine); std::vector<std::uint32_t> out;
            std::uint64_t hash=1469598103934665603ULL;
            for (const auto& tile:tiles) {
                if (!renderer.renderTile(store,tile,{},watercolourProfile(),coldPressedPaper(),&out)) return 6;
                for (auto px:out) { hash^=px; hash*=1099511628211ULL; }
            }
            auto end=Clock::now();
            std::printf("size=%d shape=%s speed=%s texture=%s stroke=%.2fms render=%.2fms tiles=%zu hash=%016llx\n",size,
                        shape?"curve":"turn",speed?"fast":"slow",texture?"on":"off",
                        std::chrono::duration<double,std::milli>(middle-start).count(),
                        std::chrono::duration<double,std::milli>(end-middle).count(),tiles.size(),
                        static_cast<unsigned long long>(hash));
        }
}
