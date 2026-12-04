// Optional input journal cost, compared to the existing pipeline. Identical
// real arbiter and CPU dab stream; per-event CPU time is NOT display latency.
#include "drawing/RecordedStrokeInput.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace komapaint; using namespace komapaint::input;
using Clock=std::chrono::steady_clock;
struct Result{std::vector<double> us; std::uint64_t hash=0;std::size_t bytes=0, peak=0;};
static Result run(bool record, double size) {
    SparseTileStore store(1024,512,64); BrushDefinition brush; brush.size=size;brush.pressureOpacity=0;
    BrushStroke stroke(store,brush); PointerStrokeArbiter arbiter; StrokeInputPipeline plain;
    auto budget=std::make_shared<DocumentMemoryBudget>(std::numeric_limits<std::size_t>::max(),nullptr);
    RecordedStrokeInput capture(budget);
    Result result;
    for(int i=0;i<=1000;++i){
        RawPointerEvent raw; raw.pointerType=PointerType::Pen;raw.backend=InputBackend::AndroidStylus;
        raw.deviceId=5;raw.pointerId=6;raw.phase=i==0?PointerPhase::Down:i==1000?PointerPhase::Up:PointerPhase::Move;
        raw.timestampNs=100000000ULL+std::uint64_t(i)*4000000ULL;raw.viewX=30.25+i*.9;
        raw.viewY=250.375+40*std::sin(i*.03);raw.pressure=.7;raw.capabilities.hasPressure=true;
        raw.buttons=i==1000?NoButton:PrimaryButton;
        auto start=Clock::now(); auto res=arbiter.process(raw,raw.viewX,raw.viewY);
        if(res.decision!=ArbiterDecision::Accept) std::abort();
        CanonicalStrokeSample sample;
        if(record){ auto r=i==0?capture.begin(raw,res.sample,0,sample):i==1000?capture.end(raw,res.sample,sample):capture.move(raw,res.sample,sample);
            if(r!=StrokeJournal::Result::Ok)std::abort(); }
        else sample=i==0?plain.begin(res.sample,0):i==1000?plain.end(res.sample):plain.move(res.sample);
        bool ok=i==0?stroke.begin(sample.brush):i==1000?stroke.end(sample.brush):stroke.extend(sample.brush);
        if(!ok)std::abort();
        result.us.push_back(std::chrono::duration<double,std::micro>(Clock::now()-start).count());
    }
    if(record){if(capture.journal().events().size()!=1001)std::abort();result.bytes=capture.journal().capacityBytes();result.peak=budget->peakBytes();}
    result.hash=1469598103934665603ULL;
    for(int y=0;y<512;++y)for(int x=0;x<1024;++x){result.hash^=store.pixel({x,y}).value_or(0);result.hash*=1099511628211ULL;}
    return result;
}
static double p(std::vector<double> v,double q){std::sort(v.begin(),v.end());return v[static_cast<std::size_t>(q*(v.size()-1))];}
int main(){for(double size:{2.,64.,200.}){
    std::vector<double> samples[2]; std::uint64_t hashes[2]{};std::size_t bytes=0, peak=0;
    for(int repeat=-1;repeat<5;++repeat)for(int order=0;order<2;++order){int mode=(order+repeat+1)%2;auto r=run(mode,size);
        if(repeat>=0){ samples[mode].insert(samples[mode].end(),r.us.begin(),r.us.end());
            if(repeat&&hashes[mode]!=r.hash)std::abort();hashes[mode]=r.hash;if(mode){bytes=r.bytes;peak=r.peak;}}}
    if(hashes[0]!=hashes[1])std::abort();
    for(int mode=0;mode<2;++mode)std::printf("size=%.0f mode=%s samples=%zu event_us_p50=%.2f p95=%.2f p99=%.2f journal_capacity_bytes=%zu journal_peak_bytes=%zu hash=%016llx\n",
        size,mode?"record":"plain",samples[mode].size(),p(samples[mode],.5),p(samples[mode],.95),p(samples[mode],.99),mode?bytes:0,mode?peak:0,
        static_cast<unsigned long long>(hashes[mode]));
}}
