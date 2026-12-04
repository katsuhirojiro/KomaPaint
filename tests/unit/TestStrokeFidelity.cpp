// Production pointer arbiter -> document brush -> tile rasterizer regression.
// This does not emulate Android's MotionEvent delivery or measure screen latency.
#include "input/PointerInput.h"
#include "drawing/BrushDocumentAdapter.h"
#include "drawing/StrokeInputPipeline.h"
#include "brush/BrushModel.h"
#include "canvas/SparseTileStore.h"
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <cstdio>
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

int main()
{
    std::setvbuf(stdout,nullptr,_IONBF,0);
    std::puts("fidelity: start continuous comparison");
    continuousCoverageComparison();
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
