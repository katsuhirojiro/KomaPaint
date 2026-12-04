// Controlled trajectory sampling experiment through the production input and
// CPU dab path. Synthetic ground truth is NOT a physical device trace or an
// input-to-display measurement. Deliberately withheld samples model loss, not
// the Android bridge. Error is difference from the dense-input dab rendering,
// not an absolute measure of what a human considers visually smooth.
#include "drawing/BrushEngine.h"
#include "drawing/StrokeInputPipeline.h"
#include "input/PointerInput.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>
using namespace komapaint;
using namespace komapaint::input;
using Clock = std::chrono::steady_clock;

static constexpr int N=240;
static InputSample point(int i, int shape) {
    const double t=double(i)/N;
    InputSample p;
    p.x=-150.25+300*t;
    if(shape==0) p.y=-10.75;
    else if(shape==1) p.y=-10.75+45*std::sin(6.283185307179586*t);
    else if(shape==2) p.y=-50.75+80*std::abs(2*t-1);
    else if(shape==3) { p.x=0.25+80*std::cos(6.283185307179586*t); p.y=-10.75+65*std::sin(6.283185307179586*t); }
    else p.y=-10.75+50*std::sin(50.26548245743669*t);
    return p;
}
struct Output {
    std::unique_ptr<SparseTileStore> store;
    std::vector<double> us;
    std::uint64_t dabs=0;
    int accepted=0;
    double totalMs=0;
};
static SparseTileStore::WriteResult countDab(SparseTileStore& store, const BrushDefinition& b,
    InputSample p, double angle, std::uint32_t carry, bool hasCarry, void* ctx) {
    ++*static_cast<std::uint64_t*>(ctx);
    return BrushRasterizer::dab(store,b,p,angle,carry,hasCarry);
}
static Output paint(int shape, int stride, int size, double hard, double opacity,
                    std::uint64_t intervalMs, PointerType type) {
    Output out;
    out.store=std::make_unique<SparseTileStore>(-256,-128,512,256,64);
    BrushDefinition b; b.size=size; b.spacing=.15; b.hardness=hard; b.opacity=opacity;
    b.pressureSize=0; b.pressureOpacity=0; b.pressureFlow=0; b.reconstructCurves=true;
    BrushStroke stroke(*out.store,b,countDab,&out.dabs);
    PointerStrokeArbiter arbiter; InputConfig cfg=arbiter.config();
    cfg.touchMode=TouchCanvasMode::AllowAll; arbiter.setConfig(cfg);
    StrokeInputPipeline pipeline;
    auto total=Clock::now();
    for(int i=0;i<=N;i+=stride) {
        auto p=point(i,shape); RawPointerEvent raw;
        raw.deviceId=1; raw.pointerId=2; raw.pointerType=type;
        raw.backend=type==PointerType::Pen ? InputBackend::AndroidStylus : InputBackend::QtNative;
        raw.phase=i==0 ? PointerPhase::Down : i==N ? PointerPhase::Up : PointerPhase::Move;
        raw.timestampNs=(100+std::uint64_t(i)*intervalMs)*1000000ULL;
        raw.viewX=p.x; raw.viewY=p.y; raw.pressure=.7;
        raw.capabilities.hasPressure=type==PointerType::Pen;
        raw.buttons=i==N ? NoButton : PrimaryButton;
        auto start=Clock::now();
        auto res=arbiter.process(raw,p.x,p.y);
        if(res.decision!=ArbiterDecision::Accept) std::abort();
        ++out.accepted;
        bool ok=false;
        if(res.shouldBeginStroke) ok=stroke.begin(pipeline.begin(res.sample,0).brush);
        else if(res.shouldExtendStroke) ok=stroke.extend(pipeline.move(res.sample).brush);
        else if(res.shouldEndStroke) ok=stroke.end(pipeline.end(res.sample).brush);
        if(!ok) std::abort();
        out.us.push_back(std::chrono::duration<double,std::micro>(Clock::now()-start).count());
    }
    if(out.accepted != N/stride+1) std::abort();
    out.totalMs=std::chrono::duration<double,std::milli>(Clock::now()-total).count();
    return out;
}
static double percentile(std::vector<double> a, double q) {
    std::sort(a.begin(),a.end());
    return a[static_cast<std::size_t>(q*(a.size()-1))];
}
int main() {
    for(int shape=0;shape<5;++shape) for(int size : {2,8,64,200})
      for(int style=0;style<3;++style) {
        const double hard=style==1 ? 0.0 : 1.0;
        const double opacity=style==2 ? .35 : 1.0;
        auto dense=paint(shape,1,size,hard,opacity,1,PointerType::Pen);
        auto slow=paint(shape,1,size,hard,opacity,8,PointerType::Pen);
        auto sparse=paint(shape,6,size,hard,opacity,1,PointerType::Pen);
        long long error=0; std::size_t different=0, speedDifferent=0;
        for(int y=-128;y<128;++y) for(int x=-256;x<256;++x) {
            auto a=dense.store->pixel({x,y}).value_or(0), b=sparse.store->pixel({x,y}).value_or(0);
            error+=std::abs(int(a>>24)-int(b>>24)); different+=a!=b;
            speedDifferent+=a!=slow.store->pixel({x,y}).value_or(0);
        }
        if (speedDifferent) { std::fprintf(stderr,"neutral speed changed output\n"); return 7; }
        std::printf("shape=%s size=%d style=%s dense=%d sparse=%d dabs=%llu/%llu alpha_diff=%lld diff_px=%zu speed_diff_px=%zu dense_total_ms=%.3f sparse_total_ms=%.3f event_us_p50=%.2f p95=%.2f p99=%.2f\n",
            shape==0?"straight":shape==1?"curve":shape==2?"corner":shape==3?"circle":"scribble",size,
            style==0?"hard":style==1?"soft":"translucent",dense.accepted,sparse.accepted,
            static_cast<unsigned long long>(dense.dabs),static_cast<unsigned long long>(sparse.dabs),
            error,different,speedDifferent,dense.totalMs,sparse.totalMs,percentile(sparse.us,.5),percentile(sparse.us,.95),percentile(sparse.us,.99));
      }
}
