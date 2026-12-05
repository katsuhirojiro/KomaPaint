// Production pointer arbiter -> document brush -> tile rasterizer regression.
// This does not emulate Android's MotionEvent delivery or measure screen latency.
#include "input/PointerInput.h"
#include "drawing/BrushDocumentAdapter.h"
#include "drawing/StrokeInputPipeline.h"
#include "brush/BrushModel.h"
#include "canvas/SparseTileStore.h"
#include <array>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <vector>

using namespace komapaint;
using namespace komapaint::input;
namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (false)
struct Point { double x, y; };
struct Result { std::uint64_t hash = 0, dabs = 0; int received = 0, processed = 0; double ms = 0; bool covered = true; std::uint32_t turnPixel = 0; };

Result run(const std::vector<Point>& path, std::uint64_t intervalMs, PointerType type,
           const SpeedDynamicsConfig& dynamics, double pressure = 0.75)
{
    SparseTileStore tiles(512, 256);
    brush::LegacyBrush legacy;
    legacy.size = 12; legacy.hardness = 100; legacy.spacing = 15;
    legacy.pressureSize = 0; legacy.pressureOpacity = 0; legacy.pressureFlow = 0;
    legacy.speedSize = 100; legacy.speedOpacity = 100; legacy.speedFlow = 100; legacy.speedSpacing = 100;
    auto doc = std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy, "fidelity", "Fidelity"));
    StrokeRuntime runtime; runtime.color = 0xff000000; runtime.speed = dynamics;
    const auto brush = drawing::digitalDefinition(*doc, runtime);
    drawing::DocumentStroke stroke(tiles, doc, brush, 42);
    PointerStrokeArbiter arbiter;
    InputConfig cfg = arbiter.config(); cfg.touchMode = TouchCanvasMode::AllowAll; arbiter.setConfig(cfg);
    Result result;
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < path.size(); ++i) {
        RawPointerEvent raw;
        raw.deviceId = 1; raw.pointerId = 1; raw.pointerType = type;
        raw.backend = type == PointerType::Pen ? InputBackend::AndroidStylus : InputBackend::QtNative;
        raw.timestampNs = (100 + i * intervalMs) * 1000000ULL;
        raw.phase = i == 0 ? PointerPhase::Down : (i + 1 == path.size() ? PointerPhase::Up : PointerPhase::Move);
        raw.buttons = raw.phase == PointerPhase::Up ? NoButton : PrimaryButton;
        raw.viewX = path[i].x; raw.viewY = path[i].y;
        raw.capabilities.hasPressure = type == PointerType::Pen; raw.pressure = pressure;
        ++result.received;
        const auto accepted = arbiter.process(raw, raw.viewX, raw.viewY);
        CHECK(accepted.decision == ArbiterDecision::Accept);
        const auto& s = accepted.sample;
        InputSample p{s.docX, s.docY, s.pressure, s.tiltX, s.tiltY, s.rotationRadians,
                      s.tangentialPressure, s.capabilities.hasTilt, s.capabilities.hasRotation,
                      s.speedNormalized, s.capabilities.hasPressure};
        if (accepted.shouldBeginStroke) { CHECK(stroke.begin(p)); ++result.processed; }
        else if (accepted.shouldExtendStroke) { CHECK(stroke.extend(p)); ++result.processed; }
        else if (accepted.shouldEndStroke) { CHECK(stroke.end(p)); ++result.processed; }
    }
    result.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    result.dabs = stroke.dabCount();
    result.turnPixel = tiles.pixel({120, 150}).value_or(0);
    for (std::size_t i = 1; i < path.size(); ++i) {
        const double distance = std::hypot(path[i].x - path[i-1].x, path[i].y - path[i-1].y);
        const int steps = static_cast<int>(distance * 2) + 1;
        for (int j = 0; j <= steps; ++j) {
            const double t = double(j) / steps;
            const auto x = static_cast<std::int64_t>(std::lround(path[i-1].x + t * (path[i].x - path[i-1].x)));
            const auto y = static_cast<std::int64_t>(std::lround(path[i-1].y + t * (path[i].y - path[i-1].y)));
            if ((tiles.pixel({x, y}).value_or(0) >> 24) == 0) result.covered = false;
        }
    }
    result.hash = 1469598103934665603ULL;
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 512; ++x) {
        result.hash ^= tiles.pixel({x,y}).value_or(0); result.hash *= 1099511628211ULL;
    }
    return result;
}

// Compare the production canonical-input adapter with the previous direct
// stabilizer path and replay exactly the same accepted samples twice.
void canonicalReplayMatchesLegacy()
{
    std::vector<PointerSample> input;
    for(int i=0;i<41;++i) {
        PointerSample p; p.pointerType=PointerType::Pen; p.deviceId=9; p.pointerId=3;
        p.timestampNs=100000000ULL+8000000ULL*i;
        p.phase=i==0 ? PointerPhase::Down : i==40 ? PointerPhase::Up : PointerPhase::Move;
        p.docX=30+i*4.0; p.docY=70+20*std::sin(i*.08); p.viewX=p.docX; p.viewY=p.docY;
        p.pressure=.3+.5*i/40.0; p.speedNormalized=.2+.6*i/40.0;
        p.capabilities.hasPressure=true; p.capabilities.hasTilt=true;
        p.tiltX=i*.3; p.tiltY=-i*.2; input.push_back(p);
    }
    brush::LegacyBrush legacy; legacy.size=18; legacy.hardness=100; legacy.spacing=15;
    auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy,"replay","Replay"));
    auto paint=[&](bool canonical) {
        auto out=std::make_unique<SparseTileStore>(256,160); StrokeRuntime runtime;
        auto def=drawing::digitalDefinition(*doc,runtime);
        drawing::DocumentStroke stroke(*out,doc,def,42);
        StrokeInputPipeline pipeline; StrokeStabilizer old(30);
        const auto first=StrokeInputPipeline::brushSample(input.front());
        if(canonical) CHECK(stroke.begin(pipeline.begin(input.front(),30).brush));
        else { old.begin(first); CHECK(stroke.begin(first)); }
        for(std::size_t i=1;i+1<input.size();++i) {
            auto next=canonical ? pipeline.move(input[i]).brush : old.filter(StrokeInputPipeline::brushSample(input[i]));
            CHECK(stroke.extend(next));
        }
        CHECK(stroke.end(canonical ? pipeline.end(input.back()).brush : StrokeInputPipeline::brushSample(input.back())));
        return out;
    };
    auto old=paint(false), first=paint(true), replay=paint(true);
    for(int y=0;y<160;++y) for(int x=0;x<256;++x) {
        CHECK(old->pixel({x,y}) == first->pixel({x,y}));
        CHECK(first->pixel({x,y}) == replay->pixel({x,y}));
    }
}

void productionDocumentArcComparison()
{
    brush::LegacyBrush legacy; legacy.size=12; legacy.hardness=100; legacy.spacing=15;
    legacy.pressureSize=0; legacy.pressureOpacity=0; legacy.pressureFlow=0;
    auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy,"arc","Arc"));
    auto paint=[&](int n, bool reconstruct) {
        auto canvas=std::make_unique<SparseTileStore>(256,256);
        StrokeRuntime runtime; runtime.color=0xff000000;
        auto def=drawing::digitalDefinition(*doc,runtime); def.reconstructCurves=reconstruct;
        drawing::DocumentStroke stroke(*canvas,doc,def,42);
        auto sample=[n](int i) { double a=-1.05+2.1*i/n; InputSample p;
            p.x=128+80*std::cos(a); p.y=128+80*std::sin(a); return p; };
        CHECK(stroke.begin(sample(0)));
        for(int i=1;i<n;++i) CHECK(stroke.extend(sample(i)));
        CHECK(stroke.end(sample(n))); return canvas;
    };
    auto ref=paint(128,false), old=paint(8,false), updated=paint(8,true);
    long long oldError=0,newError=0;
    for(int y=0;y<256;++y) for(int x=0;x<256;++x) {
        int expected=int(ref->pixel({x,y}).value_or(0)>>24);
        oldError+=std::abs(expected-int(old->pixel({x,y}).value_or(0)>>24));
        newError+=std::abs(expected-int(updated->pixel({x,y}).value_or(0)>>24));
    }
    std::printf("production document arc alpha error: straight=%lld reconstructed=%lld\n",oldError,newError);
    CHECK(newError < oldError*3/4);
}

SparseTileStore::WriteResult countStamp(SparseTileStore&, const BrushDefinition&, InputSample p,
                                               double, std::uint32_t, bool, void* context) {
    static_cast<std::vector<double>*>(context)->push_back(p.x);
    return SparseTileStore::WriteResult::Unchanged;
}
void exactBoundaryDoesNotDuplicateDab() {
    SparseTileStore tiles(128, 32);
    BrushDefinition brush; brush.size = 10; brush.spacing = 0.5; brush.pressureSize = 0;
    std::vector<double> positions;
    BrushStroke stroke(tiles, brush, countStamp, &positions);
    InputSample p; p.x = 10; p.y = 10;
    CHECK(stroke.begin(p));
    p.x = 15; CHECK(stroke.extend(p));
    p.x = 20; CHECK(stroke.extend(p));
    CHECK(stroke.end(p));
    CHECK(positions.size() == 3);
    if (positions.size() == 3) {
        CHECK(positions[0] == 10); CHECK(positions[1] == 15); CHECK(positions[2] == 20);
    }
}
// Fractional phase near zero must not suppress an unstamped release endpoint.
// The same line subdivided into different event counts must reach the release.
void fractionalSpacingRelease() {
    for (int stride : {1, 6}) {
        SparseTileStore tiles(-256,-128,512,256,64);
        BrushDefinition brush; brush.size=2; brush.spacing=.15; brush.pressureSize=0;
        std::vector<double> positions;
        BrushStroke stroke(tiles, brush, countStamp, &positions);
        InputSample p; p.x=-150.25; p.y=-10.75; CHECK(stroke.begin(p));
        for (int i=stride;i<=240;i+=stride) {
            p.x=-150.25+300.0*i/240;
            CHECK(i==240 ? stroke.end(p) : stroke.extend(p));
        }
        CHECK(positions.size()==1001);
        CHECK(!positions.empty() && std::abs(positions.back()-149.75)<1e-9);
    }
}
SparseTileStore::WriteResult failReleaseStamp(SparseTileStore&, const BrushDefinition&, InputSample p,
                                                double, std::uint32_t, bool, void*) {
    return p.x > 10.5 ? SparseTileStore::WriteResult::AllocationFailed : SparseTileStore::WriteResult::Unchanged;
}
void releaseFailureIsReported() {
    SparseTileStore tiles(32,32); BrushDefinition brush; brush.size=10; brush.spacing=.5;
    BrushStroke stroke(tiles,brush,failReleaseStamp,nullptr);
    InputSample p; p.x=10; p.y=10; CHECK(stroke.begin(p));
    p.x=11; CHECK(!stroke.end(p));
    CHECK(stroke.failed());
    CHECK(stroke.failureReason()==SparseTileStore::WriteResult::AllocationFailed);
}
void print(const char* name, const Result& r) {
    std::printf("%s: received=%d processed=%d dabs=%llu cpu-stroke-ms=%.3f covered=%d\n", name,
                r.received, r.processed, static_cast<unsigned long long>(r.dabs), r.ms, r.covered);
}
}
// Compares a true union of subpixel swept discs to the existing source-over
// dab model. No statement about physical presentation or other brush types.
static void continuousCoverageComparison()
{
    BrushDefinition b; b.size=8; b.spacing=.3; b.pressureOpacity=0; b.color=0xff183060;
    CHECK(ContinuousInkStroke::supports(b));
    SparseTileStore one(128,96,16), split(128,96,32), reverse(128,96,64), legacy(128,96);
    const InputSample a{10.25,30.25}, mid{55.25,30.25}, z{100.25,30.25};
    { ContinuousInkStroke s(one,b); CHECK(s.begin(a)); CHECK(s.end(z)); }
    { ContinuousInkStroke s(split,b); CHECK(s.begin(a)); CHECK(s.extend(mid)); CHECK(s.end(z)); }
    { ContinuousInkStroke s(reverse,b); CHECK(s.begin(z)); CHECK(s.end(a)); }
    { BrushStroke s(legacy,b); CHECK(s.begin(a)); CHECK(s.end(z)); }
    long long oldError=0,newError=0; int differing=0;
    for (int y=0;y<96;++y) for(int x=0;x<128;++x) {
        int count=0;
        for(int sy=0;sy<4;++sy) for(int sx=0;sx<4;++sx) {
            double px=x+(sx+.5)/4, py=y+(sy+.5)/4;
            count += std::hypot(px-std::clamp(px,a.x,z.x),py-a.y)<=4;
        }
        const int expected=(count*255+8)/16;
        auto alpha=[&](const SparseTileStore& st){return int(st.pixel({x,y}).value_or(0)>>24);};
        newError+=std::abs(alpha(one)-expected); oldError+=std::abs(alpha(legacy)-expected);
        differing+=one.pixel({x,y})!=legacy.pixel({x,y});
        CHECK(one.pixel({x,y})==split.pixel({x,y}));
        CHECK(one.pixel({x,y})==reverse.pixel({x,y}));
    }
    std::printf("continuous 8px sampled-reference alpha error: old=%lld new=%lld changed_pixels=%d\n",oldError,newError,differing);
    CHECK(newError==0); CHECK(oldError>newError); CHECK(differing>0);
    std::puts("fidelity: pressure corner comparison");
    // Independent brute sampled union for a corner and pressure/tilt-varying
    // radius; tests the conservative fast path and crossed segment overlaps.
    BrushDefinition dynamic=b; dynamic.pressureSize=1; dynamic.tiltSize=.4;
    std::vector<InputSample> path{{8.2,11.7,.2,10,0,0,0,true},
                                  {70.6,20.3,.9,30,10,0,0,true},
                                  {45.1,70.8,.4,0,15,0,0,true},
                                  {10.3,15.4,1,0,0,0,0,true}};
    SparseTileStore corners(128,96,16);
    SparseTileStore replay(128,96,32);
    auto draw=[&](SparseTileStore& target) {
        ContinuousInkStroke stroke(target,dynamic); CHECK(stroke.begin(path.front()));
        for(std::size_t i=1;i<path.size();++i) CHECK(stroke.extend(path[i]));
        CHECK(stroke.end(path.back()));
    };
    draw(corners); draw(replay);
    for(int y=0;y<96;++y) for(int x=0;x<128;++x) {
        int hits=0;
        for(int sy=0;sy<4;++sy) for(int sx=0;sx<4;++sx) {
            bool hit=false;
            for(std::size_t i=1;i<path.size();++i) {
                const auto& p=path[i-1]; const auto& q=path[i];
                const double r0=BrushRasterizer::effectiveDiameter(dynamic,p)/2, r1=BrushRasterizer::effectiveDiameter(dynamic,q)/2;
                const double dx=q.x-p.x, dy=q.y-p.y, dr=r1-r0;
                const double px=x+(sx+.5)/4-p.x, py=y+(sy+.5)/4-p.y;
                const double A=dx*dx+dy*dy-dr*dr, B=-2*(px*dx+py*dy+r0*dr), C=px*px+py*py-r0*r0;
                const double t=A>0?std::clamp(-B/(2*A),0.0,1.0):(A+B<0?1.:0.);
                hit |= (A*t+B)*t+C<=0;
            }
            hits += hit;
        }
        const auto actual=corners.pixel({x,y}).value_or(0);
        CHECK(int(actual>>24)==(hits*255+8)/16);
        CHECK(actual==replay.pixel({x,y}).value_or(0));
    }
    std::puts("fidelity: randomized coverage comparison");
    // Randomized deterministic sampled-union comparison, including radius
    // changes greater than travel (the concave quadratic endpoint case).
    std::uint32_t rng=0x8f1a32u;
    const auto random=[&](){ rng=rng*1664525u+1013904223u; return double(rng>>8)/16777215.; };
    for(int trial=0;trial<16;++trial) {
        BrushDefinition rb=b; rb.size=2+random()*30; rb.pressureSize=1;
        std::vector<InputSample> pts(4);
        for(auto& p:pts) { p.x=4+random()*24; p.y=4+random()*24; p.pressure=random(); }
        if (trial%2==0) { pts[1].x=pts[0].x+.01; pts[1].y=pts[0].y+.01; }
        SparseTileStore image(32,32,16);
        { ContinuousInkStroke stroke(image,rb); CHECK(stroke.begin(pts[0]));
          CHECK(stroke.extend(pts[1])); CHECK(stroke.extend(pts[2])); CHECK(stroke.end(pts[3])); }
        for(int y=0;y<32;++y) for(int x=0;x<32;++x) {
            int hits=0;
            for(int sy=0;sy<4;++sy) for(int sx=0;sx<4;++sx) {
                bool hit=false;
                for(std::size_t j=1;j<pts.size();++j) {
                    const auto& p=pts[j-1]; const auto& q=pts[j];
                    const double r0=BrushRasterizer::effectiveDiameter(rb,p)/2;
                    const double dr=BrushRasterizer::effectiveDiameter(rb,q)/2-r0;
                    const double dx=q.x-p.x,dy=q.y-p.y;
                    const double px=x+(sx+.5)/4-p.x,py=y+(sy+.5)/4-p.y;
                    const double A=dx*dx+dy*dy-dr*dr,B=-2*(px*dx+py*dy+r0*dr),C=px*px+py*py-r0*r0;
                    const double t=A>0?std::clamp(-B/(2*A),0.0,1.0):(A+B<0?1.:0.);
                    hit|=(A*t+B)*t+C<=0;
                }
                hits+=hit;
            }
            CHECK(int(image.pixel({x,y}).value_or(0)>>24)==(hits*255+8)/16);
        }
    }
    std::puts("fidelity: background and speed comparison");
    // Existing layer paint is the immutable baseline, even when a path revisits it.
    SparseTileStore background(128,96), once(128,96);
    CHECK(background.setPixel({50,34},0xffaa3300)==SparseTileStore::WriteResult::Changed);
    CHECK(once.setPixel({50,34},0xffaa3300)==SparseTileStore::WriteResult::Changed);
    { ContinuousInkStroke s(background,b); CHECK(s.begin(a)); CHECK(s.extend(z)); CHECK(s.end(a)); }
    { ContinuousInkStroke s(once,b); CHECK(s.begin(a)); CHECK(s.end(z)); }
    CHECK(background.pixel({50,34})==once.pixel({50,34}));
    // Signed size-only speed response is evaluated independently from pressure.
    // Other speed properties deliberately stay with the dab simulation.
    BrushDefinition speedBrush=b; speedBrush.size=16; speedBrush.pressureSize=.5;
    speedBrush.speed.master=1; speedBrush.speed.opacityEnabled=false;
    speedBrush.speed.flowEnabled=false; speedBrush.speed.spacingEnabled=false;
    CHECK(ContinuousInkStroke::supports(speedBrush));
    InputSample slow{25.25,40.25,.7}, fast{90.25,40.25,.7}; slow.speed=0; fast.speed=1;
    SparseTileStore speedStore(128,96);
    { ContinuousInkStroke s(speedStore,speedBrush); CHECK(s.begin(slow)); CHECK(s.end(fast)); }
    CHECK((speedStore.pixel({90,45}).value_or(0)>>24) > (speedStore.pixel({25,45}).value_or(0)>>24));
    auto reverseSpeed=speedBrush; reverseSpeed.speed.master=-1;
    SparseTileStore reverseSpeedStore(128,96);
    { ContinuousInkStroke s(reverseSpeedStore,reverseSpeed); CHECK(s.begin(slow)); CHECK(s.end(fast)); }
    CHECK((reverseSpeedStore.pixel({25,45}).value_or(0)>>24) > (reverseSpeedStore.pixel({90,45}).value_or(0)>>24));
    std::puts("fidelity: negative tile coordinates");
    // Negative document coordinates and off-canvas clipping remain translation
    // equivalent across coverage chunks and differently sized artwork tiles.
    {
    SparseTileStore negative(-64,-64,128,128,16,SparseTileStore::DefaultPixelBudget);
    SparseTileStore translated(128,128,32);
    const InputSample na{-73.25,-40.75}, nz{50.25,42.75};
    const InputSample ta{na.x+64,na.y+64}, tz{nz.x+64,nz.y+64};
    { ContinuousInkStroke s(negative,b); CHECK(s.begin(na)); CHECK(s.end(nz)); }
    { ContinuousInkStroke s(translated,b); CHECK(s.begin(ta)); CHECK(s.end(tz)); }
    for(int y=-64;y<64;++y) for(int x=-64;x<64;++x)
        CHECK(negative.pixel({x,y})==translated.pixel({x+64,y+64}));
    }
    // Exclusions prevent replacing pressure-opacity, speed, pixel and texture semantics.
    auto unsupported=b; unsupported.pressureOpacity=1; CHECK(!ContinuousInkStroke::supports(unsupported));
    unsupported=b; unsupported.speed.master=1; CHECK(!ContinuousInkStroke::supports(unsupported));
    unsupported=b; unsupported.antialias=false; CHECK(!ContinuousInkStroke::supports(unsupported));
    unsupported=b; unsupported.tip=BrushTip::Textured; CHECK(!ContinuousInkStroke::supports(unsupported));
    unsupported=b; unsupported.followDirection=true; CHECK(!ContinuousInkStroke::supports(unsupported));
    std::puts("fidelity: adapter comparison");
    // Exercise the same adapter selected by CanvasViewport, including fallback.
    brush::LegacyBrush flat; flat.size=8; flat.spacing=30; flat.pressureOpacity=0;
    auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(flat,"coverage","Coverage"));
    StrokeRuntime runtime; runtime.color=b.color;
    auto definition=drawing::digitalDefinition(*doc,runtime);
    SparseTileStore adapted(128,96), adaptedSpans(128,96), fallback(128,96);
    { drawing::DocumentStroke s(adaptedSpans,doc,definition,1,false,true,ContinuousInkStroke::CoverageAlgorithm::Scanline);
      CHECK(s.begin(a)); CHECK(s.end(z)); CHECK(s.stampCount()==0); }
    { drawing::DocumentStroke s(adapted,doc,definition,1,false,true); CHECK(s.begin(a)); CHECK(s.end(z)); CHECK(s.stampCount()==0); }
    { drawing::DocumentStroke s(fallback,doc,definition,1,false,false); CHECK(s.begin(a)); CHECK(s.end(z)); CHECK(s.stampCount()>0); }
    for(int y=0;y<96;++y) for(int x=0;x<128;++x) {
        if (adapted.pixel({x,y})!=one.pixel({x,y}))
            std::printf("fidelity mismatch at %d,%d adapter=%08x direct=%08x size=%.17g pressure-size=%.17g\n",x,y,
                        adapted.pixel({x,y}).value_or(0),one.pixel({x,y}).value_or(0),definition.size,definition.pressureSize);
        CHECK(adapted.pixel({x,y})==one.pixel({x,y}));
        CHECK(adaptedSpans.pixel({x,y})==adapted.pixel({x,y}));
        CHECK(fallback.pixel({x,y})==legacy.pixel({x,y}));
    }
    auto pixelBrush=definition; pixelBrush.antialias=false;
    { SparseTileStore pixel(128,96); drawing::DocumentStroke s(pixel,doc,pixelBrush,1,false,true);
      CHECK(s.begin(a)); CHECK(s.end(z)); CHECK(s.stampCount()>0); }
    std::puts("fidelity: compatibility comparisons");
    // Enabling the experiment must be byte-identical to legacy for brush
    // behaviours it cannot yet represent. Native documents always fall back.
    std::vector<BrushDefinition> compatibility;
    auto variant=definition; variant.antialias=false; compatibility.push_back(variant);
    variant=definition; variant.tip=BrushTip::Textured; compatibility.push_back(variant);
    variant=definition; variant.followDirection=true; compatibility.push_back(variant);
    variant=definition; variant.pressureOpacity=1; compatibility.push_back(variant);
    variant=definition; variant.opacity=.5; compatibility.push_back(variant);
    variant=definition; variant.speed.master=1; compatibility.push_back(variant);
    for (std::size_t i=0;i<=compatibility.size();++i) {
        const bool native=i==compatibility.size(); const auto& v=native?definition:compatibility[i];
        SparseTileStore oldStore(128,96), optStore(128,96);
        drawing::DocumentStroke oldStroke(oldStore,doc,v,13,native,false), optStroke(optStore,doc,v,13,native,true);
        CHECK(oldStroke.begin(a)); CHECK(optStroke.begin(a)); CHECK(oldStroke.end(z)); CHECK(optStroke.end(z));
        CHECK(optStroke.stampCount()>0);
        for(int y=0;y<96;++y) for(int x=0;x<128;++x)
            CHECK(oldStore.pixel({x,y})==optStore.pixel({x,y}));
    }
    std::puts("fidelity: allocation failure");
    // Staging admission failures return without unaccounted temporary allocation.
    {
    auto budget=std::make_shared<DocumentMemoryBudget>(0,nullptr);
    SparseTileStore limited(128,96); CHECK(limited.setDocumentBudget(budget));
    { ContinuousInkStroke s(limited,b); CHECK(!s.begin(a));
      CHECK(s.failureReason()==SparseTileStore::WriteResult::DocumentMemoryLimit); }
    CHECK(budget->usedBytes()==0); CHECK(limited.allocatedTiles()==0);
    }
}

// Exact-geometry coverage oracle: every method receives the same polyline,
// without curve inference. This isolates raster error from missing trajectory.
static void smallCoverageOracle() {
    const std::vector<std::vector<InputSample>> paths={
        {{-20.25,-15.25},{20.25,15.25}},
        {{-16.2,1.4},{-13.8,-7.3},{-7.1,-13.2},{1.3,-14.1},{9.9,-10.6},{14.1,-3.2},{13.3,5.7}},
        {{-18.2,-10.1},{-10.1,12.3},{-3.3,-12.1},{4.8,14.7},{11.2,-10.5},{18.2,11.1}},
        {{-19.3,-4.7},{-17.1,-3.8},{-6.2,1.0},{-5.4,1.5},{5.1,4.8},{8.2,10.2},{19.1,1.3}},
        {{-18.25,12.25},{0.25,12.25},{0.25,-12.25},{18.25,-12.25}}
    };
    for(double size:{1.,2.,4.}) for(std::size_t shape=0;shape<paths.size();++shape) {
        BrushDefinition b; b.size=size; b.pressureOpacity=0; b.color=0xff000000; b.reconstructCurves=false;
        const auto& p=paths[shape]; SparseTileStore old(-32,-32,64,64,16), hi(-32,-32,64,64,16), split(-32,-32,64,64,32);
        { BrushStroke stroke(old,b); CHECK(stroke.begin(p.front())); for(std::size_t i=1;i<p.size();++i) CHECK(stroke.extend(p[i])); CHECK(stroke.end(p.back())); }
        { ContinuousInkStroke stroke(hi,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(stroke.begin(p.front())); for(std::size_t i=1;i<p.size();++i) CHECK(stroke.extend(p[i])); CHECK(stroke.end(p.back())); }
        { ContinuousInkStroke stroke(split,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(stroke.begin(p.front())); for(std::size_t i=1;i<p.size();++i) {
              InputSample q=p[i]; q.x=p[i-1].x*.63+p[i].x*.37; q.y=p[i-1].y*.63+p[i].y*.37;
              CHECK(stroke.extend(q)); CHECK(stroke.extend(p[i])); } CHECK(stroke.end(p.back())); }
        long long err8=0, errOld=0; int edge=0,zeroGaps=0;
        auto hits=[&](int x,int y,int n) {
            int count=0; for(int sy=0;sy<n;++sy) for(int sx=0;sx<n;++sx) {
                const double px=x+(sx+.5)/n,py=y+(sy+.5)/n; bool hit=false;
                for(std::size_t k=1;k<p.size();++k) {
                    const double dx=p[k].x-p[k-1].x,dy=p[k].y-p[k-1].y;
                    const double t=std::clamp(((px-p[k-1].x)*dx+(py-p[k-1].y)*dy)/(dx*dx+dy*dy),0.,1.);
                    const double ex=px-p[k-1].x-t*dx,ey=py-p[k-1].y-t*dy;
                    if(ex*ex+ey*ey<=size*size*.25) {hit=true;break;}
                } count+=hit;
            } return count;
        };
        for(int y=-25;y<25;++y) for(int x=-25;x<25;++x) {
            const int h8=hits(x,y,8),h16=hits(x,y,16); const int reference=(h16*255+128)/256;
            const int alpha=int(hi.pixel({x,y}).value_or(0)>>24);
            CHECK(alpha==(h8*255+32)/64);
            CHECK(hi.pixel({x,y})==split.pixel({x,y}));
            err8+=std::abs(alpha-reference); errOld+=std::abs(int(old.pixel({x,y}).value_or(0)>>24)-reference);
            edge+=alpha>0&&alpha<255; zeroGaps+=h16>128&&alpha==0;
        }
        std::printf("same-polyline shape=%zu size=%.0f 16x-error old=%lld high=%lld edge-pixels=%d gaps=%d\n",shape,size,errOld,err8,edge,zeroGaps);
        CHECK(err8<errOld); CHECK(zeroGaps==0); CHECK(edge>0);
    }
    // Right-angle corners remain exactly the received polyline even with
    // reconstruction enabled; repeated points and the release do not darken
    // the same stroke. A separate stroke deliberately composites again.
    {
        BrushDefinition b; b.size=2; b.pressureOpacity=0;
        const std::vector<InputSample> p{{-15.25,-10.25},{.25,-10.25},{.25,10.25},{15.25,10.25}};
        SparseTileStore curved(-32,-32,64,64,16), linear(-32,-32,64,64,16);
        { ContinuousInkStroke st(curved,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,true,true);
          CHECK(st.begin(p[0])); CHECK(st.extend(p[1])); CHECK(st.extend(p[1])); CHECK(st.extend(p[2])); CHECK(st.end(p[3])); }
        { ContinuousInkStroke st(linear,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(st.begin(p[0])); CHECK(st.extend(p[1])); CHECK(st.extend(p[2])); CHECK(st.end(p[3])); }
        for(int y=-20;y<20;++y) for(int x=-20;x<20;++x) CHECK(curved.pixel({x,y})==linear.pixel({x,y}));
        const auto edge=curved.pixel({-8,-12}).value_or(0);
        CHECK((edge>>24)>0 && (edge>>24)<255);
        { ContinuousInkStroke st(curved,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,true,true);
          CHECK(st.begin(p[0])); CHECK(st.extend(p[1])); CHECK(st.extend(p[2])); CHECK(st.end(p[3])); }
        CHECK((curved.pixel({-8,-12}).value_or(0)>>24)>(edge>>24));
    }
    // Coverage is unioned once against the artwork present at stroke start;
    // a later stroke still composites over the result, including on a
    // translucent, coloured background.
    {
        BrushDefinition b; b.size=2; b.pressureOpacity=0; b.color=0xff1848a0;
        SparseTileStore canvas(64,64,16); const std::uint32_t original=0x80402010;
        CHECK(canvas.setPixel({30,31},original)==SparseTileStore::WriteResult::Changed);
        InputSample a{10.25,30.25},z{50.25,30.25};
        { ContinuousInkStroke st(canvas,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(st.begin(a)); CHECK(st.extend(z)); CHECK(st.end(a)); }
        const auto once=BrushRasterizer::deposit(original,b.color,.25);
        CHECK(canvas.pixel({30,31}).value_or(0)==once);
        { ContinuousInkStroke st(canvas,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(st.begin(a)); CHECK(st.end(z)); }
        CHECK(canvas.pixel({30,31}).value_or(0)==BrushRasterizer::deposit(once,b.color,.25));
    }
    // A single moderate direction change can be an intentional corner.
    // The inferred geometry must stay within one quarter pixel of its chord.
    {
        BrushDefinition b; b.size=2; b.pressureOpacity=0;
        SparseTileStore result(-32,-32,96,96,16);
        const InputSample a{-20.,0.}, corner{0.,0.}, z{25.980762,15.};
        { ContinuousInkStroke st(result,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,true,true);
          CHECK(st.begin(a)); CHECK(st.extend(corner)); CHECK(st.end(z)); }
        // Every nonzero pixel must intersect the received polyline expanded
        // by the radius, the 0.25px curve bound, and one pixel diagonal.
        for(int y=-4;y<20;++y) for(int x=-24;x<31;++x) {
            if(!result.pixel({x,y}).value_or(0)) continue;
            auto dist=[&](InputSample p,InputSample q) {
                const double px=x+.5-p.x,py=y+.5-p.y,dx=q.x-p.x,dy=q.y-p.y;
                const double t=std::clamp((px*dx+py*dy)/(dx*dx+dy*dy),0.,1.);
                return std::hypot(px-t*dx,py-t*dy);
            };
            CHECK(std::min(dist(a,corner),dist(corner,z))<=1.+.25+.707107);
        }
    }
    // A large, isolated change in sample spacing is not enough evidence to
    // replace a received straight segment with a speculative arc.
    {
        BrushDefinition b; b.size=2; b.pressureOpacity=0;
        const std::vector<InputSample> p{{-20.,0.},{-10.,0.},{30.,10.}};
        SparseTileStore curved(-64,-32,128,64,16), linear(-64,-32,128,64,16);
        { ContinuousInkStroke st(curved,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,true,true);
          CHECK(st.begin(p[0])); CHECK(st.extend(p[1])); CHECK(st.end(p[2])); }
        { ContinuousInkStroke st(linear,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(st.begin(p[0])); CHECK(st.extend(p[1])); CHECK(st.end(p[2])); }
        for(int y=-5;y<15;++y) for(int x=-25;x<35;++x) CHECK(curved.pixel({x,y})==linear.pixel({x,y}));
    }
    // A moderate turn immediately after an isolated sharp corner is not
    // evidence that the corner was part of a smooth arc.
    {
        BrushDefinition b; b.size=2; b.pressureOpacity=0;
        const std::vector<InputSample> p{{-10.,0.},{0.,0.},{1.045,-9.945},{-1.204,-19.689}};
        SparseTileStore curved(-32,-32,64,64,16), linear(-32,-32,64,64,16);
        { ContinuousInkStroke st(curved,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,true,true);
          CHECK(st.begin(p[0])); CHECK(st.extend(p[1])); CHECK(st.extend(p[2])); CHECK(st.end(p[3])); }
        { ContinuousInkStroke st(linear,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(st.begin(p[0])); CHECK(st.extend(p[1])); CHECK(st.extend(p[2])); CHECK(st.end(p[3])); }
        for(int y=-25;y<5;++y) for(int x=-15;x<8;++x) CHECK(curved.pixel({x,y})==linear.pixel({x,y}));
    }
    // A horizontal edge has known fractional coverage: report its spatial
    // variation and assert that event spacing does not modulate opacity.
    {
        BrushDefinition b; b.size=2; b.pressureOpacity=0;
        SparseTileStore old(-32,-32,64,64,16), precise(-32,-32,64,64,16);
        const InputSample a{-20.25,.25}, z{20.25,.25};
        { BrushStroke st(old,b); CHECK(st.begin(a)); CHECK(st.end(z)); }
        { ContinuousInkStroke st(precise,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,true,true);
          CHECK(st.begin(a)); CHECK(st.extend({-16.05,.25})); CHECK(st.extend({-2.15,.25})); CHECK(st.end(z)); }
        int oldMin=255,oldMax=0,newMin=255,newMax=0;
        for(int x=-16;x<16;++x) {
            const int o=int(old.pixel({x,1}).value_or(0)>>24), n=int(precise.pixel({x,1}).value_or(0)>>24);
            oldMin=std::min(oldMin,o); oldMax=std::max(oldMax,o); newMin=std::min(newMin,n); newMax=std::max(newMax,n);
            CHECK((precise.pixel({x,0}).value_or(0)>>24)==255);
        }
        std::printf("horizontal edge opacity old=%d..%d continuous=%d..%d expected=64\n",oldMin,oldMax,newMin,newMax);
        CHECK(newMin==64 && newMax==64);
    }
    // The larger mask is charged to the document budget, including failure
    // before any tile is painted, and is released with the stroke.
    {
        auto budget=std::make_shared<DocumentMemoryBudget>(12000,nullptr);
        SparseTileStore limited(64,64,16); CHECK(limited.setDocumentBudget(budget));
        BrushDefinition b; b.size=2; b.pressureOpacity=0;
        { ContinuousInkStroke st(limited,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(!st.begin({10.25,10.25})); CHECK(st.failureReason()==SparseTileStore::WriteResult::DocumentMemoryLimit); }
        CHECK(budget->usedBytes()==0); CHECK(limited.allocatedTiles()==0);
    }
    // Linear pressure-to-size has a 0.5-pixel diameter floor. The sparse
    // segment must have the same footprint as dense samples crossing the
    // floor, including a sharp pressure reversal and the endpoint.
    {
        BrushDefinition b; b.size=2; b.pressureSize=1; b.pressureOpacity=0;
        const InputSample a{-20.25,-4.25,0.}, z{20.25,-4.25,1.};
        SparseTileStore sparse(-32,-32,64,64,16), dense(-32,-32,64,64,16), reverse(-32,-32,64,64,16);
        { ContinuousInkStroke st(sparse,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(st.begin(a)); CHECK(st.end(z)); }
        { ContinuousInkStroke st(dense,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(st.begin(a)); for(int i=1;i<=81;++i) { const double t=i/81.; InputSample p=z;
              p.x=a.x+(z.x-a.x)*t; p.pressure=t; CHECK(st.extend(p)); } CHECK(st.end(z)); }
        { ContinuousInkStroke st(reverse,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(st.begin(z)); CHECK(st.end(a)); }
        int mismatches=0, gaps=0; long long diff=0;
        for(int y=-9;y<1;++y) for(int x=-25;x<25;++x) {
            auto p=sparse.pixel({x,y}).value_or(0),q=dense.pixel({x,y}).value_or(0),r=reverse.pixel({x,y}).value_or(0);
            mismatches+=p!=q; diff+=std::abs(int(p>>24)-int(q>>24)); CHECK(p==r);
        }
        for(int x=-20;x<20;++x) gaps+=(sparse.pixel({x,-5}).value_or(0)>>24)==0;
        std::printf("pressure-size floor sparse-vs-dense mismatch=%d alpha-diff=%lld gaps=%d\n",mismatches,diff,gaps);
        CHECK(mismatches==0); CHECK(gaps==0);
        brush::LegacyBrush legacy; legacy.size=2; legacy.hardness=100; legacy.spacing=15;
        legacy.pressureSize=100; legacy.pressureOpacity=0; legacy.pressureFlow=0;
        auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy,"size-pressure","Size pressure"));
        StrokeRuntime rt; auto definition=drawing::digitalDefinition(*doc,rt);
        SparseTileStore adapted(-32,-32,64,64,16), old(-32,-32,64,64,16);
        { drawing::DocumentStroke st(adapted,doc,definition,3,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
          CHECK(st.usesContinuousInk()); CHECK(st.begin(a)); CHECK(st.end(z)); }
        { drawing::DocumentStroke st(old,doc,definition,3,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,false);
          CHECK(!st.usesContinuousInk()); CHECK(st.begin(a)); CHECK(st.end(z)); }
        const double k=(.25-.15)/.85, mx=a.x+(z.x-a.x)*k;
        long long errorHigh=0,errorOld=0;
        for(int y=-9;y<1;++y) for(int x=-25;x<25;++x) {
            CHECK(sparse.pixel({x,y})==adapted.pixel({x,y}));
            int hits=0;
            for(int sy=0;sy<16;++sy) for(int sx=0;sx<16;++sx) {
                const double px=x+(sx+.5)/16,py=y+(sy+.5)/16;
                auto covers=[&](double ax,double bx,double r0,double dr) {
                    const double dx=bx-ax,xx=px-ax,yy=py-a.y;
                    const double A=dx*dx-dr*dr,B=-2*(xx*dx+r0*dr),C=xx*xx+yy*yy-r0*r0;
                    const double t=A>0?std::clamp(-B/(2*A),0.,1.):(A+B<0?1.:0.);
                    return (A*t+B)*t+C<=0;
                };
                hits+=covers(a.x,mx,.25,0.) || covers(mx,z.x,.25,.75);
            }
            const int expected=(hits*255+128)/256;
            errorHigh+=std::abs(int(adapted.pixel({x,y}).value_or(0)>>24)-expected);
            errorOld+=std::abs(int(old.pixel({x,y}).value_or(0)>>24)-expected);
        }
        std::printf("pressure-size 16x oracle old=%lld candidate=%lld\n",errorOld,errorHigh);
        CHECK(errorHigh<errorOld);
    }
    // Irregular curved polyline and pressure reversals across the diameter
    // floor: subdivision of each identical received segment must not change
    // the coverage or drop its sharp corner.
    for(double size : {1.,2.,4.}) {
        BrushDefinition b; b.size=size; b.pressureSize=1; b.pressureOpacity=0;
        const std::vector<InputSample> p{{-19.3,-14.7,0.},{-5.1,3.2,1.},{7.8,-8.6,.03},{19.2,9.4,.87},{19.2,9.4,1.}};
        SparseTileStore sparse(-32,-32,64,64,16), dense(-32,-32,64,64,16);
        { ContinuousInkStroke st(sparse,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(st.begin(p[0])); for(std::size_t i=1;i<p.size();++i) CHECK(st.extend(p[i])); CHECK(st.end(p.back())); }
        { ContinuousInkStroke st(dense,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
          CHECK(st.begin(p[0])); for(std::size_t i=1;i<p.size();++i) for(int j=1;j<=12;++j) {
              const double t=j/12.; InputSample q=p[i]; q.x=p[i-1].x+(p[i].x-p[i-1].x)*t;
              q.y=p[i-1].y+(p[i].y-p[i-1].y)*t; q.pressure=p[i-1].pressure+(p[i].pressure-p[i-1].pressure)*t;
              CHECK(st.extend(q)); } CHECK(st.end(p.back())); }
        int mismatch=0; long long diff=0;
        for(int y=-25;y<20;++y) for(int x=-25;x<25;++x) {
            const auto a=sparse.pixel({x,y}).value_or(0),z=dense.pixel({x,y}).value_or(0);
            mismatch+=a!=z; diff+=std::abs(int(a>>24)-int(z>>24));
        }
        std::printf("pressure-size irregular corners size=%.0f sparse-vs-dense mismatch=%d alpha-diff=%lld\n",size,mismatch,diff);
        CHECK(mismatch==0); CHECK((sparse.pixel({-5,3}).value_or(0)>>24)>0);
    }
    // Varying radius, including a stationary pressure update and a sharp turn.
    BrushDefinition b; b.size=2; b.pressureSize=1; b.pressureOpacity=0;
    std::vector<InputSample> p{{-15.,-5.,.2},{0.,-5.,1.},{0.,-5.,.3},{0.,12.,.8}};
    SparseTileStore image(-32,-32,64,64,16);
    { ContinuousInkStroke stroke(image,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);
      CHECK(stroke.begin(p[0])); CHECK(stroke.extend(p[1])); CHECK(stroke.extend(p[2])); CHECK(stroke.end(p[3])); }
    for(int y=-16;y<16;++y) for(int x=-20;x<20;++x) {
        int hits=0; for(int sy=0;sy<8;++sy) for(int sx=0;sx<8;++sx) {
            bool hit=false; for(std::size_t i=1;i<p.size();++i) {
                const auto& a=p[i-1]; const auto& z=p[i];
                const double r=BrushRasterizer::effectiveDiameter(b,a)*.5, dr=BrushRasterizer::effectiveDiameter(b,z)*.5-r;
                const double dx=z.x-a.x,dy=z.y-a.y,px=x+(sx+.5)/8-a.x,py=y+(sy+.5)/8-a.y;
                const double A=dx*dx+dy*dy-dr*dr,B=-2*(px*dx+py*dy+r*dr),C=px*px+py*py-r*r;
                const double t=A>0?std::clamp(-B/(2*A),0.,1.):(A+B<0?1.:0.);
                hit|=(A*t+B)*t+C<=0;
            } hits+=hit;
        } CHECK(int(image.pixel({x,y}).value_or(0)>>24)==(hits*255+32)/64);
    }
}

// Separately approximate the candidate's received-point cubic at 64 pieces per
// segment and supersample it at 16x16. This checks coverage *and* the four
// chord approximation against the same reconstructed geometry, rather than
// treating a different, unobserved dense trajectory as the oracle.
static void reconstructedTrajectoryOracle() {
    const std::vector<InputSample> p{{-20.25,-12.25},{-10.25,-12.25},{-.25,-8.25},{9.75,-.25}};
    std::vector<InputSample> dense{p[0],p[1]}; double priorTurn=0;
    for(std::size_t i=2;i<p.size();++i) {
        const auto& a=p[i-1]; const auto& z=p[i]; const auto& before=p[i-2];
        const double dx=z.x-a.x,dy=z.y-a.y,len=std::hypot(dx,dy);
        const double vx=(a.x-before.x)/std::hypot(a.x-before.x,a.y-before.y);
        const double vy=(a.y-before.y)/std::hypot(a.x-before.x,a.y-before.y);
        const double ux=dx/len,uy=dy/len,dot=ux*vx+uy*vy,cross=vx*uy-vy*ux;
        const double turn=std::atan2(cross,dot),ratio=std::abs(priorTurn)>1e-6?std::abs(turn/priorTurn):0;
        const bool consistent=turn*priorTurn>0 && ratio>=.65 && ratio<=1.5;
        const double bound=!consistent?.25:(dot>=.766044443118978?1.5:.5);
        const double previousLength=std::hypot(a.x-before.x,a.y-before.y);
        const double scale=std::min(1.5,2*len/(len+previousLength));
        const double blend=std::min((consistent?1.:.5)*scale,bound/(.148148148148148*len*std::abs(cross)));
        for(int j=1;j<=64;++j) {
            const double t=j/64.,h=t*(1-t)*(1-t); InputSample q=z;
            q.x=a.x+dx*t+len*(vx-ux)*blend*h; q.y=a.y+dy*t+len*(vy-uy)*blend*h;
            dense.push_back(q);
        } priorTurn=turn;
    }
    BrushDefinition b; b.size=2; b.pressureOpacity=0;
    SparseTileStore result(-32,-32,64,64,16);
    { ContinuousInkStroke st(result,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,true,true);
      CHECK(st.begin(p[0])); CHECK(st.extend(p[1])); CHECK(st.extend(p[2])); CHECK(st.end(p[3])); }
    long long error=0; int missed=0;
    for(int y=-20;y<8;++y) for(int x=-25;x<15;++x) {
        int hits=0;
        for(int sy=0;sy<16;++sy) for(int sx=0;sx<16;++sx) {
            const double px=x+(sx+.5)/16,py=y+(sy+.5)/16; bool hit=false;
            for(std::size_t i=1;i<dense.size();++i) {
                const auto& a=dense[i-1]; const auto& z=dense[i];
                if(px<std::min(a.x,z.x)-1 || px>std::max(a.x,z.x)+1 || py<std::min(a.y,z.y)-1 || py>std::max(a.y,z.y)+1) continue;
                const double dx=z.x-a.x,dy=z.y-a.y,den=dx*dx+dy*dy;
                const double t=den>0?std::clamp(((px-a.x)*dx+(py-a.y)*dy)/den,0.,1.):0.;
                const double ex=px-a.x-t*dx,ey=py-a.y-t*dy;
                if(ex*ex+ey*ey<=1) {hit=true;break;}
            } hits+=hit;
        }
        const int ref=(hits*255+128)/256,actual=int(result.pixel({x,y}).value_or(0)>>24);
        error+=std::abs(ref-actual); missed+=ref>128&&actual==0;
    }
    std::printf("reconstructed same-trajectory 16x reference error=%lld missed=%d\n",error,missed);
    CHECK(error<1500); CHECK(missed==0);
}

// Actual DocumentStroke production selection, compared with the same input
// through the preserved dab path and an independent 8x8 swept-disc reference.
static void productionSmallSolidCoverage() {
    brush::LegacyBrush legacy; legacy.size=2; legacy.hardness=100; legacy.spacing=15;
    legacy.pressureSize=0; legacy.pressureOpacity=0; legacy.pressureFlow=0;
    auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy,"solid","Solid"));
    StrokeRuntime rt; auto b=drawing::digitalDefinition(*doc,rt);
    SparseTileStore before(-64,-64,128,128,32), after(-64,-64,128,128,32);
    drawing::DocumentStroke old(before,doc,b,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,false);
    drawing::DocumentStroke improved(after,doc,b,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
    CHECK(!old.usesContinuousInk()); CHECK(improved.usesContinuousInk());
    InputSample a; a.x=-40.25; a.y=-30.25; InputSample z=a;z.x=40.25;z.y=30.25;
    CHECK(old.begin(a) && improved.begin(a)); CHECK(old.end(z) && improved.end(z));
    long long errOld=0,errNew=0; int changed=0;
    for(int y=-40;y<=40;++y) for(int x=-50;x<=50;++x) {
        int hits=0;for(int sy=0;sy<8;++sy)for(int sx=0;sx<8;++sx) {
            const double px=x+(sx+.5)/8-a.x,py=y+(sy+.5)/8-a.y,dx=z.x-a.x,dy=z.y-a.y;
            const double t=std::clamp((px*dx+py*dy)/(dx*dx+dy*dy),0.,1.);
            hits+=(px-dx*t)*(px-dx*t)+(py-dy*t)*(py-dy*t)<=1.;
        }
        const int expected=(hits*255+32)/64;
        auto p=before.pixel({x,y}).value_or(0),q=after.pixel({x,y}).value_or(0);
        errOld+=std::abs(int(p>>24)-expected);errNew+=std::abs(int(q>>24)-expected);changed+=p!=q;
    }
    std::printf("production small solid diagonal 8x error old=%lld new=%lld changed=%d\n",errOld,errNew,changed);
    CHECK(changed>0 && errNew*2<errOld);
    for(int i=1;i<80;++i) {
        double t=i/80.; int x=int(std::floor(a.x+(z.x-a.x)*t)),y=int(std::floor(a.y+(z.y-a.y)*t));
        CHECK((after.pixel({x,y}).value_or(0)>>24)>0);
    }
    // No silent substitution for brushes with opacity, pressure or native
    // evaluator behavior. The old route remains selectable even when eligible.
    b.pressureOpacity=1; drawing::DocumentStroke pressure(before,doc,b,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
    CHECK(!pressure.usesContinuousInk());
    // At half pressure the legacy source-over model can accumulate opacity
    // along the same stroke. A flat 50% swept union would not preserve it.
    {
        SparseTileStore ref(128,128,16), opt(128,128,16);
        drawing::DocumentStroke one(ref,doc,b,9,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,false);
        drawing::DocumentStroke two(opt,doc,b,9,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
        InputSample a{15.25,40.25,.5}, z{110.25,40.25,.5};
        CHECK(!two.usesContinuousInk()); CHECK(one.begin(a)); CHECK(two.begin(a)); CHECK(one.end(z)); CHECK(two.end(z));
        CHECK((ref.pixel({50,40}).value_or(0)>>24)>128);
        for(int y=38;y<43;++y) for(int x=10;x<115;++x) CHECK(ref.pixel({x,y})==opt.pixel({x,y}));
    }
    b.pressureOpacity=0; b.opacity=.5;
    drawing::DocumentStroke translucent(before,doc,b,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
    CHECK(!translucent.usesContinuousInk()); b.opacity=1; b.pressureSize=1;
    drawing::DocumentStroke pressureSize(before,doc,b,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
    CHECK(pressureSize.usesContinuousInk());
    b.pressureGamma=2;
    drawing::DocumentStroke nonlinearSize(before,doc,b,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
    CHECK(!nonlinearSize.usesContinuousInk()); b.pressureGamma=1; b.pressureSize=0; b.size=4;
    drawing::DocumentStroke medium(before,doc,b,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
    CHECK(medium.usesContinuousInk());
    b.size=8;
    drawing::DocumentStroke larger(before,doc,b,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
    CHECK(!larger.usesContinuousInk());
    b.size=2; b.spacing=.5;
    drawing::DocumentStroke spaced(before,doc,b,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
    CHECK(!spaced.usesContinuousInk());
    b.spacing=.15;
    auto scatter=std::make_shared<brush::BrushDocument>(*doc); CHECK(scatter->setParameter("scatter-x",30));
    drawing::DocumentStroke scattered(before,scatter,b,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
    CHECK(!scattered.usesContinuousInk());
    auto transformed=std::make_shared<brush::BrushDocument>(*doc); transformed->components.front().transform.offsetX=10;
    drawing::DocumentStroke offset(before,transformed,b,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
    CHECK(!offset.usesContinuousInk());
    drawing::DocumentStroke native(before,doc,b,7,true,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
    CHECK(!native.usesContinuousInk());
    for(int which=0;which<7;++which) {
        auto invalid=b;
        const auto nan=std::numeric_limits<double>::quiet_NaN();
        if(which==0) invalid.size=.5;
        if(which==1) invalid.spacing=.01;
        if(which==2) invalid.spacing=nan;
        if(which==3) invalid.pressureSize=nan;
        if(which==4) invalid.pressureGamma=nan;
        if(which==5) invalid.minSizeRatio=nan;
        if(which==6) invalid.colorMix=nan;
        drawing::DocumentStroke bad(before,doc,invalid,7,false,false,ContinuousInkStroke::CoverageAlgorithm::Scalar,true);
        CHECK(!bad.usesContinuousInk()); CHECK(!bad.begin({-10.,0.})); CHECK(bad.failed());
        CHECK(bad.failureReason()==SparseTileStore::WriteResult::InvalidPixel);
    }
}

// Compare the same regularly sampled circle against a dense-input reference
// through the production document adapter. This is synthetic geometry, not
// evidence about a physical tablet's input sampling or perceptual quality.
void consistentCurveComparison() {
    for (int diameter : {2,4,16}) for (int pressureMode : {0,1,2,3}) {
        brush::LegacyBrush legacy; legacy.size=diameter; legacy.hardness=100; legacy.spacing=15;
        legacy.pressureSize=pressureMode==1 ? 100 : 0;
        legacy.pressureOpacity=pressureMode==2 ? 100 : 0;
        legacy.pressureFlow=pressureMode==3 ? 100 : 0;
        auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy,"arc","Arc"));
        auto paint=[&](int stride,bool candidate,bool adaptive) {
            auto canvas=std::make_unique<SparseTileStore>(256,256);
            StrokeRuntime runtime; runtime.color=0xff000000;
            auto def=drawing::digitalDefinition(*doc,runtime);
            def.reconstructConsistentCurves=candidate; def.adaptiveCurveSubdivision=adaptive;
            drawing::DocumentStroke stroke(*canvas,doc,def,42,false);
            auto sample=[&](int i) { const double a=6.283185307179586*i/128.;
                InputSample p; p.x=128+80*std::cos(a); p.y=128+80*std::sin(a);
                p.pressure=pressureMode ? .55+.35*std::sin(a) : 1; p.hasPressure=true; return p; };
            CHECK(stroke.begin(sample(0)));
            for(int i=stride;i<128;i+=stride) CHECK(stroke.extend(sample(i)));
            CHECK(stroke.end(sample(128))); return canvas;
        };
        auto reference=paint(1,false,false), old=paint(8,false,false), candidate=paint(8,true,false), refined=paint(8,true,true);
        long long oldError=0,newError=0,refinedError=0;
        for(int y=0;y<256;++y) for(int x=0;x<256;++x) {
            const int target=int(reference->pixel({x,y}).value_or(0)>>24);
            oldError+=std::abs(target-int(old->pixel({x,y}).value_or(0)>>24));
            newError+=std::abs(target-int(candidate->pixel({x,y}).value_or(0)>>24));
            refinedError+=std::abs(target-int(refined->pixel({x,y}).value_or(0)>>24));
        }
        std::printf("consistent-circle size=%d pressure=%d old=%lld candidate=%lld\n",diameter,pressureMode,oldError,newError);
        std::printf("adaptive-circle size=%d pressure=%d fixed=%lld adaptive=%lld\n",diameter,pressureMode,newError,refinedError);
        CHECK(newError<oldError);
    }
}

// Wider comparison against the same dense sampled trajectories. Jagged or
// genuinely polygonal input can be ambiguous; record both improvements and
// regressions rather than assuming curve inference always helps.
void consistentCurveDifficultPaths() {
    for(int shape=0;shape<4;++shape) for(bool irregular : {false,true}) {
        brush::LegacyBrush legacy; legacy.size=16; legacy.hardness=100; legacy.spacing=15;
        legacy.pressureSize=0; legacy.pressureOpacity=0; legacy.pressureFlow=0;
        auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy,"path","Path"));
        auto point=[&](int i) { double t=i/192.0; InputSample p;
            if(shape==0) { double a=t*12.566370614359172, r=15+75*t; p.x=128+r*std::cos(a); p.y=128+r*std::sin(a); }
            if(shape==1) { p.x=20+215*t; p.y=128+55*std::sin(6.283185307179586*t); }
            if(shape==2) { p.x=20+215*t; p.y=128+55*std::sin(25.132741228718345*t); }
            if(shape==3) { p.x=20+215*t; p.y=128+60*std::abs(2*std::fmod(t*3,1.0)-1); }
            return p; };
        auto paint=[&](int mode) {
            auto canvas=std::make_unique<SparseTileStore>(256,256);
            StrokeRuntime runtime; runtime.color=0xff000000;
            auto def=drawing::digitalDefinition(*doc,runtime); def.reconstructConsistentCurves=mode==2;
            drawing::DocumentStroke stroke(*canvas,doc,def,42,false); CHECK(stroke.begin(point(0)));
            int i=0,k=0;
            while(i<192) { i=std::min(192,i+(mode==0?1:(irregular ? ((k++%2) ? 11 : 5) : 8)));
                if(i==192) CHECK(stroke.end(point(i))); else CHECK(stroke.extend(point(i))); }
            return canvas;
        };
        auto ref=paint(0),old=paint(1),now=paint(2); long long oldError=0,newError=0;
        for(int y=0;y<256;++y) for(int x=0;x<256;++x) {
            int a=int(ref->pixel({x,y}).value_or(0)>>24);
            oldError+=std::abs(a-int(old->pixel({x,y}).value_or(0)>>24));
            newError+=std::abs(a-int(now->pixel({x,y}).value_or(0)>>24));
        }
        std::printf("consistent-difficult shape=%d irregular=%d old=%lld candidate=%lld\n",shape,irregular,oldError,newError);
    }
}

// Large-loop replay approximates the scale in the reported 5000 x 3300
// canvas. Dense and sparse modes use identical geometry and brush settings;
// this is synthetic, not captured physical device input.
void largeIrregularLoopComparison() {
    for (int diameter : {2, 16, 64}) for (bool irregular : {false, true}) {
        brush::LegacyBrush legacy; legacy.size=diameter; legacy.hardness=100; legacy.spacing=15;
        legacy.pressureSize=0; legacy.pressureOpacity=0; legacy.pressureFlow=0;
        auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy,"large-loop","Large loop"));
        auto point=[](int i) { double a=6.283185307179586*i/512.; InputSample p;
            p.x=1100+900*std::cos(a); p.y=1100+750*std::sin(a); return p; };
        auto paint=[&](int mode) {
            auto canvas=std::make_unique<SparseTileStore>(5000,3300);
            StrokeRuntime runtime; runtime.color=0xff000000;
            auto def=drawing::digitalDefinition(*doc,runtime); def.reconstructConsistentCurves=mode>=2; def.adaptiveCurveSubdivision=mode==3;
            drawing::DocumentStroke stroke(*canvas,doc,def,42,false); CHECK(stroke.begin(point(0)));
            int i=0,k=0; auto start=std::chrono::steady_clock::now();
            while(i<512) { i=std::min(512,i+(mode==0 ? 1 : (irregular ? ((k++%2) ? 24 : 8) : 16)));
                if(i==512) CHECK(stroke.end(point(i))); else CHECK(stroke.extend(point(i))); }
            auto us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
            return std::make_pair(std::move(canvas),us);
        };
        auto ref=paint(0),old=paint(1),candidate=paint(2),adaptive=paint(3);
        long long oldError=0,newError=0,adaptiveError=0;
        for(int y=300;y<1900;++y) for(int x=150;x<2050;++x) {
            const int a=int(ref.first->pixel({x,y}).value_or(0)>>24);
            oldError+=std::abs(a-int(old.first->pixel({x,y}).value_or(0)>>24));
            newError+=std::abs(a-int(candidate.first->pixel({x,y}).value_or(0)>>24));
            adaptiveError+=std::abs(a-int(adaptive.first->pixel({x,y}).value_or(0)>>24));
        }
        std::printf("large-loop size=%d irregular=%d old=%lld candidate=%lld sparse-us=%lld candidate-us=%lld\n",
            diameter,int(irregular),oldError,newError,(long long)old.second,(long long)candidate.second);
        std::printf("large-loop-adaptive size=%d irregular=%d fixed=%lld adaptive=%lld fixed-us=%lld adaptive-us=%lld\n",
            diameter,int(irregular),newError,adaptiveError,(long long)candidate.second,(long long)adaptive.second);
        if (diameter >= 16) { CHECK(newError < oldError); CHECK(adaptiveError < newError); }
    }
}

// Paired CPU-only replay of identical large-loop events. Times exclude input
// delivery, history, compositing and display; they are not device latency.
void adaptiveCurveReplayTiming() {
    brush::LegacyBrush legacy; legacy.size=16; legacy.hardness=100; legacy.spacing=15;
    legacy.pressureSize=0; legacy.pressureOpacity=0; legacy.pressureFlow=0;
    auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy,"loop-timing","Loop"));
    std::vector<double> samples[2]; std::size_t tileBytes[2]{};
    for(int repeat=0;repeat<30;++repeat) for(int step=0;step<2;++step) {
        const int mode=(repeat+step)%2;
        SparseTileStore surface(5000,3300); StrokeRuntime runtime; runtime.color=0xff000000;
        auto def=drawing::digitalDefinition(*doc,runtime); def.reconstructConsistentCurves=true;
        def.adaptiveCurveSubdivision=mode; drawing::DocumentStroke stroke(surface,doc,def,42,false);
        auto point=[](int i) { const double a=6.283185307179586*i/64.; InputSample p;
            p.x=1100+900*std::cos(a); p.y=1100+750*std::sin(a); return p; };
        CHECK(stroke.begin(point(0)));
        for(int i=1;i<=64;++i) {
            const auto begin=std::chrono::steady_clock::now();
            const bool ok=i==64 ? stroke.end(point(i)) : stroke.extend(point(i));
            const auto end=std::chrono::steady_clock::now(); CHECK(ok);
            samples[mode].push_back(std::chrono::duration<double,std::micro>(end-begin).count());
        }
        tileBytes[mode]=surface.allocatedPixelBytes();
    }
    for(int mode=0;mode<2;++mode) {
        std::sort(samples[mode].begin(),samples[mode].end());
        const auto& v=samples[mode];
        std::printf("adaptive-replay mode=%s samples=%zu p50_us=%.2f p95_us=%.2f p99_us=%.2f tile_bytes=%zu\n",
            mode ? "adaptive" : "fixed",v.size(),v[v.size()/2],v[(v.size()*95-1)/100],
            v[(v.size()*99-1)/100],tileBytes[mode]);
    }
}

// A regularly turning polygon can look locally like a sampled circle. The
// small-brush candidate's deviation guard must preserve these real corners.
void smallPolygonCornerGuard() {
    brush::LegacyBrush legacy; legacy.size=2; legacy.hardness=100; legacy.spacing=15;
    legacy.pressureSize=0; legacy.pressureOpacity=0; legacy.pressureFlow=0;
    auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy,"polygon","Polygon"));
    auto paint=[&](bool candidate) {
        auto out=std::make_unique<SparseTileStore>(512,512); StrokeRuntime runtime;
        auto def=drawing::digitalDefinition(*doc,runtime);
        def.reconstructConsistentCurves=candidate; def.adaptiveCurveSubdivision=candidate;
        drawing::DocumentStroke stroke(*out,doc,def,1,false);
        auto point=[](int i) { const double a=6.283185307179586*i/12.; InputSample p;
            p.x=256+120*std::cos(a); p.y=256+120*std::sin(a); return p; };
        CHECK(stroke.begin(point(0)));
        for(int i=1;i<12;++i) CHECK(stroke.extend(point(i)));
        CHECK(stroke.end(point(12))); return out;
    };
    auto old=paint(false),candidate=paint(true); int changed=0;
    for(int y=100;y<412;++y) for(int x=100;x<412;++x)
        changed += old->pixel({x,y}).value_or(0)!=candidate->pixel({x,y}).value_or(0);
    std::printf("small-polygon corner pixel changes=%d\n",changed);
    CHECK(changed==0);
}

// The candidate must not modify an isolated sharp turn or authored brushes
// which do not qualify, even when the comparison flag is enabled.
void consistentCurveFallbacks() {
    for(int shape : {0,1,2,3,4}) {
        brush::LegacyBrush legacy; legacy.size=16; legacy.spacing=15;
        legacy.pressureOpacity=0; legacy.pressureSize=0; legacy.pressureFlow=0;
        if(shape==1) legacy.hardness=35;
        if(shape==2) legacy.opacity=45;
        if(shape==3) legacy.tipStyle="textured";
        auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy,"fallback","Fallback"));
        auto paint=[&](bool enabled) {
            auto pixels=std::make_unique<SparseTileStore>(256,256);
            StrokeRuntime runtime; runtime.color=0xff000000;
            auto def=drawing::digitalDefinition(*doc,runtime); def.reconstructConsistentCurves=enabled;
            def.adaptiveCurveSubdivision=enabled;
            drawing::DocumentStroke stroke(*pixels,doc,def,7,false);
            std::vector<InputSample> path;
            if(shape==0) path={{20,20},{80,20},{80,80},{140,80},{140,140}};
            else if(shape==4) path={{10,20},{30,20},{90,20},{90,40},{90,100},{70,100},{10,100}};
            else for(int i=0;i<=16;++i) { const double a=6.283185307179586*i/16;
                InputSample p; p.x=128+80*std::cos(a);p.y=128+80*std::sin(a);path.push_back(p); }
            CHECK(stroke.begin(path.front()));
            for(std::size_t i=1;i+1<path.size();++i) CHECK(stroke.extend(path[i]));
            CHECK(stroke.end(path.back())); return pixels;
        };
        auto before=paint(false),after=paint(true);
        for(int y=0;y<256;++y) for(int x=0;x<256;++x)
            CHECK(before->pixel({x,y})==after->pixel({x,y}));
    }
}

// Two half-covered opaque colors have identical per-layer pixel values in
// both configurations, but their subpixel overlap is different. Averaging
// first and then compositing cannot recover that correlation. This protects
// against treating one coverage mask, or integrated alpha, as sufficient for
// arbitrary multilayer/translucent artwork. It is not a viewport-quality test.
void integratedPixelsLoseOverlapCorrelation()
{
    auto average = [](bool complementary) {
        unsigned a=0, r=0, b=0;
        for (int i=0;i<64;++i) {
            const bool red=i<32;
            const bool blue=complementary ? i>=32 : i<32;
            std::uint32_t pixel=0;
            if (red) pixel=BrushRasterizer::deposit(pixel,0xffff0000U,1.0);
            if (blue) pixel=BrushRasterizer::deposit(pixel,0xff0000ffU,1.0);
            a+=(pixel>>24)&255U; r+=(pixel>>16)&255U; b+=pixel&255U;
        }
        return std::array<unsigned,3>{(a+32)/64,(r+32)/64,(b+32)/64};
    };
    const auto overlap=average(false), separate=average(true);
    CHECK(overlap[0]==128 && overlap[1]==0 && overlap[2]==128);
    CHECK(separate[0]==255 && separate[1]==128 && separate[2]==128);
    // The input to the current tile compositor is identical in both cases:
    // each layer contains one 50%-covered pixel. No pixel-only algorithm can
    // choose both correct outputs after the subpixel arrangements are discarded.
    const std::uint32_t red=BrushRasterizer::deposit(0,0xffff0000U,0.5);
    const std::uint32_t blue=BrushRasterizer::deposit(0,0xff0000ffU,0.5);
    CHECK((red>>24)==128 && (blue>>24)==128);
    std::printf("subpixel overlap oracle: same layer pixels; coincident alpha=%u separated alpha=%u\n",
                overlap[0],separate[0]);
}

int main()
{
    std::setvbuf(stdout,nullptr,_IONBF,0);
    std::puts("fidelity: start continuous comparison");
    integratedPixelsLoseOverlapCorrelation();
    consistentCurveComparison();
    consistentCurveDifficultPaths();
    largeIrregularLoopComparison();
    adaptiveCurveReplayTiming();
    smallPolygonCornerGuard();
    consistentCurveFallbacks();
    continuousCoverageComparison();
    productionSmallSolidCoverage();
    smallCoverageOracle();
    reconstructedTrajectoryOracle();
    std::puts("fidelity: continuous comparison complete");
    exactBoundaryDoesNotDuplicateDab();
    productionDocumentArcComparison();
    canonicalReplayMatchesLegacy();
    fractionalSpacingRelease();
    releaseFailureIsReported();
    // Model a batched Android move where the middle point is history. This is
    // not an Android event test: it demonstrates what downstream interpolation
    // can and cannot recover once the historical corner is already lost.
    const auto history = run({{20,40},{120,150},{220,40}}, 8, PointerType::Touch, {});
    const auto currentOnly = run({{20,40},{220,40}}, 16, PointerType::Touch, {});
    CHECK(history.received == 3 && history.processed == 3);
    CHECK(currentOnly.received == 2 && currentOnly.processed == 2);
    CHECK((history.turnPixel >> 24) != 0);
    CHECK((currentOnly.turnPixel >> 24) == 0);
    CHECK(history.hash != currentOnly.hash);
    std::printf("synthetic lost-turn: retained=%d current-only=%d corner-offset=110px\n",
                history.processed, currentOnly.processed);
    const std::vector<Point> turn{{20,40},{160,40},{160,150},{260,150},{260,60},{450,60}};
    const SpeedDynamicsConfig neutral;
    const auto slow = run(turn, 100, PointerType::Mouse, neutral);
    const auto fast = run(turn, 4, PointerType::Mouse, neutral);
    print("slow turns", slow); print("fast turns", fast);
    CHECK(slow.received == slow.processed); CHECK(fast.received == fast.processed);
    CHECK(slow.covered && fast.covered); CHECK(slow.hash == fast.hash);
    std::vector<Point> dense{turn.front()};
    for (std::size_t i = 1; i < turn.size(); ++i) {
        for (int k = 1; k <= 4; ++k) {
            const double t = double(k) / 4;
            dense.push_back({turn[i-1].x + (turn[i].x - turn[i-1].x) * t,
                             turn[i-1].y + (turn[i].y - turn[i-1].y) * t});
        }
    }
    const auto moreSamples = run(dense, 1, PointerType::Mouse, neutral);
    print("dense turns", moreSamples);
    CHECK(moreSamples.received == moreSamples.processed && moreSamples.covered);
    // Floating point accumulation can change the endpoint by one dab; all
    // segments must still have continuous coverage.
    CHECK(std::abs(static_cast<long long>(moreSamples.dabs) - static_cast<long long>(fast.dabs)) <= 1);
    const std::vector<Point> scribble{{40,110},{46,100},{51,115},{56,101},{62,116},{67,102}};
    const auto shortResult = run(scribble, 3, PointerType::Mouse, neutral);
    print("short scribble", shortResult);
    CHECK(shortResult.received == shortResult.processed && shortResult.covered);
    const auto touch = run(turn, 4, PointerType::Touch, neutral);
    const auto pen = run(turn, 4, PointerType::Pen, neutral);
    print("fast touch", touch); print("fast pen", pen);
    CHECK(touch.received == touch.processed && touch.covered);
    CHECK(pen.received == pen.processed && pen.covered);
    SpeedDynamicsConfig enabled; enabled.master = 1; enabled.opacityEnabled = false;
    const auto dynamic = run(turn, 4, PointerType::Pen, enabled);
    CHECK(dynamic.hash != pen.hash);
    for (int property = 0; property < 4; ++property) {
        for (double direction : {-1.0, 1.0}) {
            SpeedDynamicsConfig one;
            one.master = direction;
            one.sizeEnabled = property == 0;
            one.opacityEnabled = property == 1;
            one.flowEnabled = property == 2;
            one.spacingEnabled = property == 3;
            const auto low = run(turn, 100, PointerType::Pen, one, 0.4);
            const auto high = run(turn, 4, PointerType::Pen, one, 0.4);
            CHECK(low.hash != high.hash);
        }
    }
    std::vector<Point> longLine;
    for (int x = 10; x <= 490; x += 2) longLine.push_back({double(x), 220});
    const auto longResult = run(longLine, 2, PointerType::Mouse, neutral);
    print("long sampled line", longResult);
    CHECK(longResult.received == longResult.processed && longResult.covered);
    if (failures) { std::printf("%d fidelity checks failed\n", failures); return 1; }
    std::puts("Stroke fidelity checks passed");
    return 0;
}
