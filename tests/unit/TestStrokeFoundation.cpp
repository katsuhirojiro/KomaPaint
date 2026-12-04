#include "drawing/RecordedStrokeInput.h"
#include "drawing/AdaptiveQuadratic.h"
#include "drawing/BrushDocumentAdapter.h"
#include "material/MaterialTileStore.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <vector>
using namespace komapaint;
using namespace komapaint::input;
using namespace komapaint::material;
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::cerr << "FAIL " << __LINE__ << ": " << #__VA_ARGS__ << '\n'; std::exit(1); } } while (false)

static StrokeJournal makeJournal(PointerType type,
        const std::function<void(const RecordedStrokeEvent&)>& live = {}) {
    RecordedStrokeInput capture; PointerStrokeArbiter arbiter; auto cfg=arbiter.config();
    cfg.touchMode=TouchCanvasMode::AllowAll; arbiter.setConfig(cfg);
    for (int i=0;i<=40;++i) {
        RawPointerEvent raw; raw.deviceId=17; raw.pointerId=9; raw.pointerType=type;
        raw.backend=type==PointerType::Pen ? InputBackend::AndroidStylus : InputBackend::QtNative;
        raw.phase=i==0?PointerPhase::Down:i==40?PointerPhase::Up:PointerPhase::Move;
        raw.timestampNs=1000000000ULL+std::uint64_t(i)*3000000ULL;
        raw.sourceTimestampMs=100+3*i; raw.sourceClock=SourceClock::QtMilliseconds;
        raw.viewX=-35.375+i*1.75; raw.viewY=-4.125+15*std::sin(i*.17);
        raw.pressure=.25+.5*i/40.0; raw.tiltX=-15+i*.4; raw.tiltY=13-i*.2;
        raw.rotationDegrees= i<20 ? 179.0 : -179.0; raw.tangentialPressure=.15;
        raw.buttons=i==40?NoButton:PrimaryButton;
        raw.capabilities.hasPressure=type==PointerType::Pen;
        raw.capabilities.hasTilt=type==PointerType::Pen;
        raw.capabilities.hasRotation=type==PointerType::Pen;
        raw.capabilities.hasTangentialPressure=type==PointerType::Pen;
        auto a=arbiter.process(raw,raw.viewX,raw.viewY);
        CHECK(a.decision==ArbiterDecision::Accept);
        CanonicalStrokeSample s;
        auto r=i==0?capture.begin(raw,a.sample,0,s):i==40?capture.end(raw,a.sample,s):capture.move(raw,a.sample,s);
        CHECK(r==StrokeJournal::Result::Ok);
        if (live) live(capture.journal().events().back());
    }
    return std::move(capture).takeJournal();
}
static void testJournal(PointerType type) {
    auto journal=makeJournal(type);
    CHECK(journal.state()==StrokeJournal::State::Completed && journal.events().size()==41);
    CHECK(journal.capacityBytes()>=journal.events().size()*sizeof(RecordedStrokeEvent));
    std::size_t index=0;
    CHECK(journal.replay([&](const RecordedStrokeEvent& e) {
        CHECK(e.raw && e.canonical);
        CHECK(e.raw->timestampNs==1000000000ULL+index*3000000ULL);
        CHECK(e.canonical->source.timestampNs==e.raw->timestampNs);
        CHECK(e.canonical->source.sourceTimestampMs==100+3*index);
        CHECK(e.canonical->source.sourceClock==SourceClock::QtMilliseconds);
        CHECK(e.canonical->source.deviceId==17 && e.canonical->source.pointerId==9);
        CHECK(e.canonical->source.pointerType==type);
        CHECK(e.canonical->source.docX==e.raw->viewX && e.canonical->brush.x==e.raw->viewX);
        CHECK(e.raw->pressure==.25+.5*index/40.0);
        CHECK(e.raw->rotationDegrees==(index<20?179.0:-179.0));
        CHECK(e.raw->tiltX==-15+index*.4);
        ++index; return true;
    }));
    CHECK(index==41);
    index=0; CHECK(!journal.replay([&](const auto&) {return ++index<4;})); CHECK(index==4);
    CHECK(journal.move(*journal.events()[1].raw,*journal.events()[1].canonical)==StrokeJournal::Result::InvalidTransition);
}
static void testLifecycle() {
    StrokeJournal failed;
    CHECK(failed.reserve(std::numeric_limits<std::size_t>::max())==StrokeJournal::Result::AllocationFailed);
    CHECK(failed.state()==StrokeJournal::State::Failed);
    CHECK(!failed.replay([](const auto&){return true;}));
    StrokeJournal j; CHECK(j.reserve(3)==StrokeJournal::Result::Ok); RawPointerEvent raw; raw.phase=PointerPhase::Down;
    CanonicalStrokeSample s; s.source.phase=PointerPhase::Down;
    CHECK(!j.replay([](const auto&){return true;}));
    StrokeJournal mismatched; s.source.timestampNs=1;
    CHECK(mismatched.begin(raw,s)==StrokeJournal::Result::InvalidTransition);
    CHECK(mismatched.events().empty() && mismatched.state()==StrokeJournal::State::Failed);
    s.source.timestampNs=0;
    CHECK(j.begin(raw,s)==StrokeJournal::Result::Ok);
    CHECK(!j.replay([](const auto&){return true;}));
    StrokeJournal rejected; CHECK(rejected.begin(raw,s)==StrokeJournal::Result::Ok);
    CHECK(rejected.begin(raw,s)==StrokeJournal::Result::InvalidTransition);
    CHECK(rejected.state()==StrokeJournal::State::Failed && !rejected.replay([](const auto&){return true;}));
    raw.phase=PointerPhase::Cancel; s.source.phase=PointerPhase::Cancel;
    CHECK(j.cancel(raw,s)==StrokeJournal::Result::Ok);
    CHECK(j.state()==StrokeJournal::State::Cancelled);
    int count=0; CHECK(j.replay([&](const auto& e){++count; if(count==2) CHECK(e.kind==RecordedStrokeEvent::Kind::Cancel && e.raw); return true;}));
    CHECK(count==2 && j.cancel()==StrokeJournal::Result::InvalidTransition);
    StrokeJournal internal; raw.phase=PointerPhase::Down; s.source.phase=PointerPhase::Down;
    CHECK(internal.begin(raw,s)==StrokeJournal::Result::Ok); CHECK(internal.cancel()==StrokeJournal::Result::Ok);
    CHECK(!internal.events().back().raw && !internal.events().back().canonical);
}

static void testRecoveredRelease() {
    RecordedStrokeInput capture;
    RawPointerEvent raw; raw.phase=PointerPhase::Down; raw.deviceId=17; raw.pointerId=3;
    raw.timestampNs=123; raw.sourceTimestampMs=456; raw.sourceClock=SourceClock::QtMilliseconds;
    PointerSample source; source.phase=raw.phase; source.deviceId=raw.deviceId; source.pointerId=raw.pointerId;
    source.timestampNs=raw.timestampNs; source.sourceTimestampMs=raw.sourceTimestampMs; source.sourceClock=raw.sourceClock;
    source.docX=-12.25; source.docY=9.5; source.pressure=.7;
    CanonicalStrokeSample out; CHECK(capture.begin(raw,source,80,out)==StrokeJournal::Result::Ok);
    raw.phase=PointerPhase::Move; source.phase=raw.phase; raw.timestampNs=source.timestampNs=124;
    source.docX=31.125; source.docY=-4.75;
    CHECK(capture.move(raw,source,out)==StrokeJournal::Result::Ok);
    CHECK(out.brush.x!=source.docX); // recovery must use the unfiltered endpoint
    CHECK(capture.recoveredEnd(out)==StrokeJournal::Result::Ok);
    CHECK(out.source.phase==PointerPhase::Up && out.source.timestampNs==124);
    CHECK(out.source.sourceTimestampMs==456 && out.source.docX==31.125 && out.source.docY==-4.75);
    CHECK(out.brush.x==source.docX && out.brush.y==source.docY);
    const auto& event=capture.journal().events().back();
    CHECK(event.kind==RecordedStrokeEvent::Kind::RecoveredEnd && !event.raw && event.canonical);
    int count=0; CHECK(capture.journal().replay([&](const auto& e){++count; if(count==3) CHECK(e.kind==RecordedStrokeEvent::Kind::RecoveredEnd && !e.raw); return true;}));
    CHECK(count==3);
    // Replay the recovered terminal through the real dab engine and compare
    // with the viewport's normal synthesized normalized Up behavior.
    SparseTileStore live(-64,-64,128,128,32), replay(-64,-64,128,128,32);
    komapaint::BrushDefinition brush; brush.size=7; brush.pressureOpacity=0;
    BrushStroke liveStroke(live,brush), replayStroke(replay,brush);
    const auto events=capture.journal().events();
    CHECK(liveStroke.begin(events[0].canonical->brush));
    CHECK(liveStroke.extend(events[1].canonical->brush));
    auto recoveredSource=events[1].canonical->source; recoveredSource.phase=PointerPhase::Up;
    CHECK(liveStroke.end(StrokeInputPipeline::brushSample(recoveredSource)));
    CHECK(capture.journal().replay([&](const RecordedStrokeEvent& e) {
        CHECK(e.canonical);
        if(e.kind==RecordedStrokeEvent::Kind::Begin) return replayStroke.begin(e.canonical->brush);
        if(e.kind==RecordedStrokeEvent::Kind::Move) return replayStroke.extend(e.canonical->brush);
        if(e.kind==RecordedStrokeEvent::Kind::RecoveredEnd) return replayStroke.end(e.canonical->brush);
        return false;
    }));
    for(int y=-64;y<64;++y) for(int x=-64;x<64;++x) CHECK(live.pixel({x,y})==replay.pixel({x,y}));
    CHECK(capture.recoveredEnd(out)==StrokeJournal::Result::InvalidTransition);
    RecordedStrokeInput empty; out.brush.x=999;
    CHECK(empty.recoveredEnd(out)==StrokeJournal::Result::InvalidTransition && out.brush.x==999);
}

static void testBudgetAndFailure() {
    constexpr std::size_t unit=JournalBlocks::allocationBytes();
    auto budget=std::make_shared<DocumentMemoryBudget>(unit,nullptr);
    {
        StrokeJournal journal(budget);
        CHECK(journal.reserve(2)==StrokeJournal::Result::Ok);
        CHECK(budget->stagingBytes()==journal.capacityBytes());
        CHECK(budget->peakBytes()==journal.capacityBytes());
        RawPointerEvent raw; raw.phase=PointerPhase::Down;
        CanonicalStrokeSample sample; sample.source.phase=PointerPhase::Down;
        CHECK(journal.begin(raw,sample)==StrokeJournal::Result::Ok);
        raw.phase=PointerPhase::Move; sample.source.phase=PointerPhase::Move;
        for (std::size_t i=1;i<JournalBlocks::eventsPerBlock();++i)
            CHECK(journal.move(raw,sample)==StrokeJournal::Result::Ok);
        // The next fixed block is admitted without relocating earlier events.
        CHECK(journal.move(raw,sample)==StrokeJournal::Result::DocumentMemoryLimit);
        CHECK(journal.state()==StrokeJournal::State::Failed && journal.events().size()==JournalBlocks::eventsPerBlock());
        CHECK(!journal.replay([](const auto&){return true;}));
        CHECK(budget->stagingBytes()==journal.capacityBytes());
        StrokeJournal transferred(std::move(journal));
        CHECK(journal.state()==StrokeJournal::State::Empty);
        CHECK(!journal.replay([](const auto&){return true;}));
        CHECK(transferred.state()==StrokeJournal::State::Failed);
        CHECK(budget->stagingBytes()==transferred.capacityBytes());
    }
    CHECK(budget->stagingBytes()==0);
    {
        StrokeJournal j(budget); RawPointerEvent raw; CanonicalStrokeSample sample;
        raw.phase=PointerPhase::Down; sample.source.phase=raw.phase;
        CHECK(j.begin(raw,sample)==StrokeJournal::Result::Ok);
        raw.phase=PointerPhase::Move; sample.source.phase=raw.phase;
        for (std::size_t i=1;i<JournalBlocks::eventsPerBlock();++i)
            CHECK(j.move(raw,sample)==StrokeJournal::Result::Ok);
        CHECK(j.recoveredEnd()==StrokeJournal::Result::DocumentMemoryLimit);
        CHECK(j.state()==StrokeJournal::State::Failed && !j.replay([](const auto&){return true;}));
    }
    CHECK(budget->stagingBytes()==0);
    {
        StrokeJournal j(budget);
        CHECK(j.reserve(JournalBlocks::eventsPerBlock()+1)==StrokeJournal::Result::DocumentMemoryLimit);
        CHECK(j.state()==StrokeJournal::State::Failed && budget->stagingBytes()==unit);
    }
    CHECK(budget->stagingBytes()==0);
    auto secondBudget=std::make_shared<DocumentMemoryBudget>(unit*4,nullptr);
    {
        StrokeJournal a(budget), b(secondBudget);
        CHECK(a.reserve(1)==StrokeJournal::Result::Ok);
        CHECK(b.reserve(2)==StrokeJournal::Result::Ok);
        const auto transferred=a.capacityBytes();
        b=std::move(a);
        CHECK(a.state()==StrokeJournal::State::Empty);
        CHECK(secondBudget->stagingBytes()==0);
        CHECK(budget->stagingBytes()==transferred && b.capacityBytes()==transferred);
    }
    CHECK(budget->stagingBytes()==0 && secondBudget->stagingBytes()==0);
    auto tiny=std::make_shared<DocumentMemoryBudget>(unit-1,nullptr);
    {
        RecordedStrokeInput capture(tiny);
        RawPointerEvent raw; raw.phase=PointerPhase::Down;
        PointerSample source; source.phase=PointerPhase::Down;
        CanonicalStrokeSample untouched; untouched.brush.x=123;
        CHECK(capture.begin(raw,source,0,untouched)==StrokeJournal::Result::DocumentMemoryLimit);
        CHECK(untouched.brush.x==123);
        CHECK(capture.journal().state()==StrokeJournal::State::Failed);
        CHECK(capture.journal().events().empty() && tiny->stagingBytes()==0);
    }
    CHECK(tiny->stagingBytes()==0);
}

// Exercises many block boundaries, stable earlier events, accounting, replay,
// and iterative destruction. This is not a UI or physical input latency test.
static void testLongJournal() {
    auto budget=std::make_shared<DocumentMemoryBudget>(std::numeric_limits<std::size_t>::max(),nullptr);
    {
        StrokeJournal j(budget); RawPointerEvent raw; CanonicalStrokeSample sample;
        raw.phase=PointerPhase::Down; sample.source.phase=PointerPhase::Down;
        CHECK(j.begin(raw,sample)==StrokeJournal::Result::Ok);
        const auto* first=&j.events()[0];
        raw.phase=PointerPhase::Move; sample.source.phase=PointerPhase::Move;
        for (std::uint64_t i=1;i<100001;++i) {
            raw.timestampNs=sample.source.timestampNs=i;
            CHECK(j.move(raw,sample)==StrokeJournal::Result::Ok);
        }
        CHECK(first==&j.events()[0]);
        CHECK(j.recoveredEnd()==StrokeJournal::Result::Ok);
        CHECK(j.events().size()==100002 && budget->stagingBytes()==j.capacityBytes());
        CHECK(budget->peakBytes()==j.capacityBytes());
        std::size_t count=0; CHECK(j.replay([&](const auto& e){
            if(count>0 && count<100001) CHECK(e.raw && e.raw->timestampNs==count);
            if(count==100001) CHECK(e.kind==RecordedStrokeEvent::Kind::RecoveredEnd && !e.raw);
            ++count; return true;
        }));
        CHECK(count==100002);
    }
    CHECK(budget->stagingBytes()==0);
}

// Same canonical event journal drives the existing independent production
// engines. Replay uses the original filtered samples; it does not synthesize
// future samples, reconstruct raw input, or serialize a new document format.
static void testEngines() {
    brush::LegacyBrush legacy; legacy.size=9; legacy.hardness=100; legacy.spacing=15;
    auto doc=std::make_shared<const brush::BrushDocument>(brush::BrushDocument::fromLegacy(legacy,"journal","Journal"));
    StrokeRuntime runtime; auto digital=drawing::digitalDefinition(*doc,runtime);
    auto presets=defaultBrushDefinitions();
    auto it=std::find_if(presets.begin(),presets.end(),[](const auto& b){return b.id=="watercolour-wash";}); CHECK(it!=presets.end());
    auto definition=*it; definition.size=9; definition.nominalSize=9;
    PigmentLibrary pigment; MaterialEngine engine(pigment);
    struct Runner {
        SparseTileStore pixels{-128,-128,256,256,32};
        MaterialTileStore material{-128,-128,256,256,32};
        BrushReservoir reservoir;
        drawing::DocumentStroke digital;
        MaterialStroke realistic;
        Runner(std::shared_ptr<const brush::BrushDocument> doc, komapaint::BrushDefinition d,
               komapaint::material::BrushDefinition m, MaterialEngine& e)
            : reservoir(m.effectiveReservoirCapacity()),digital(pixels,doc,d,42),
              realistic(material,m,reservoir,e,watercolourProfile(),coldPressedPaper()) {}
        bool feed(const RecordedStrokeEvent& event) {
            if(!event.canonical) return false;
            const auto& b=event.canonical->brush;
            const double tilt=b.hasTilt?std::clamp(std::hypot(b.tiltX,b.tiltY)/90.0,0.0,1.0):0.0;
            MaterialSample m{b.x,b.y,{b.pressure,b.speed,tilt,b.hasRotation?b.rotationRadians:0.0}};
            if(event.kind==RecordedStrokeEvent::Kind::Begin) return digital.begin(b)&&realistic.begin(m);
            if(event.kind==RecordedStrokeEvent::Kind::Move) return digital.extend(b)&&realistic.extend(m);
            if(event.kind==RecordedStrokeEvent::Kind::End) return digital.end(b)&&realistic.end(m);
            return false;
        }
    };
    Runner live(doc,digital,definition,engine), replay(doc,digital,definition,engine);
    auto journal=makeJournal(PointerType::Pen,[&](const auto& event){CHECK(live.feed(event));});
    CHECK(journal.replay([&](const auto& event){return replay.feed(event);}));
    CHECK(!live.digital.failed() && !live.realistic.failed());
    CHECK(!replay.digital.failed() && !replay.realistic.failed());
    CHECK(live.reservoir.batch().totalMass()==replay.reservoir.batch().totalMass());
    CHECK(live.pixels.allocatedTilePoints().size()>0 && live.material.allocatedTiles()>0);
    for(int y=-128;y<128;++y) for(int x=-128;x<128;++x) {
        CHECK(live.pixels.pixel({x,y})==replay.pixels.pixel({x,y}));
        CHECK(live.material.cellAt({x,y})==replay.material.cellAt({x,y}));
    }
}
static void testAdaptiveGeometry() {
    using namespace trajectory;
    Quadratic q{{-30.25,4.5},{20.25,78.75},{100.125,-15.25}};
    std::vector<LinePiece> pieces;
    CHECK(flattenQuadratic(q,.1,[&](const LinePiece& p){pieces.push_back(p); return true;})==FlattenResult::Ok);
    CHECK(pieces.size()>1 && pieces.size()<100);
    CHECK(pieces.front().t0==0 && pieces.back().t1==1);
    for(std::size_t i=0;i<pieces.size();++i) {
        auto p=pieces[i]; CHECK(p.t1>p.t0);
        if(i) {CHECK(p.t0==pieces[i-1].t1); CHECK(p.start.x==pieces[i-1].end.x && p.start.y==pieces[i-1].end.y);}
        for(int j=0;j<=10;++j) {
            const double f=j/10.0,t=p.t0+(p.t1-p.t0)*f,u=1-t;
            const double x=u*u*q.start.x+2*u*t*q.control.x+t*t*q.end.x;
            const double y=u*u*q.start.y+2*u*t*q.control.y+t*t*q.end.y;
            CHECK(std::hypot(x-(p.start.x+(p.end.x-p.start.x)*f),y-(p.start.y+(p.end.y-p.start.y)*f))<=.100000001);
        }
    }
    int count=0; Quadratic straight{{0,0},{5,0},{10,0}};
    CHECK(flattenQuadratic(straight,.01,[&](const auto&){++count;return true;})==FlattenResult::Ok && count==1);
    CHECK(flattenQuadratic(q,.1,[](const auto&){return false;})==FlattenResult::SinkFailed);
    CHECK(flattenQuadratic(q,0,[](const auto&){return true;})==FlattenResult::InvalidInput);
    q.start.x=std::numeric_limits<double>::infinity();
    CHECK(flattenQuadratic(q,.1,[](const auto&){return true;})==FlattenResult::InvalidInput);
    Quadratic huge{{1e308,0},{-1e308,0},{1e308,0}};
    CHECK(flattenQuadratic(huge,.1,[](const auto&){return true;})==FlattenResult::PrecisionLimit);
}
int main(){ testLifecycle(); testRecoveredRelease(); testBudgetAndFailure(); testLongJournal(); for(auto type:{PointerType::Pen,PointerType::Mouse,PointerType::Touch}) testJournal(type);
    testEngines(); testAdaptiveGeometry(); std::cout << "Stroke foundation checks passed\n"; }
