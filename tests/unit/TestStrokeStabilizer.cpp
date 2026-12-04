#include "drawing/StrokeStabilizer.h"
#include "drawing/StrokeInputPipeline.h"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>
using namespace komapaint;
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::cerr << "FAIL line " << __LINE__ << ": " << #__VA_ARGS__ << '\n'; std::exit(1); } } while (false)

// Sum of the up-and-down movement of a filtered zig-zag: a measure of wobble.
static double wobble(int strength)
{
    StrokeStabilizer s(strength);
    s.begin({0, 0, 1});
    double total = 0, previous = 0;
    for (int i = 1; i <= 200; ++i) {
        const InputSample out = s.filter({static_cast<double>(i), (i % 2 == 0) ? 3.0 : -3.0, 1});
        total += std::abs(out.y - previous);
        previous = out.y;
    }
    return total;
}

static void canonicalProductionInput()
{
    input::PointerSample source;
    source.deviceId=19; source.pointerId=7; source.timestampNs=123456789;
    source.pointerType=input::PointerType::Pen; source.backend=input::InputBackend::AndroidStylus;
    source.phase=input::PointerPhase::Down; source.viewX=11.125; source.viewY=15.375;
    source.docX=21.625; source.docY=30.875; source.pressure=.4; source.rawPressure=.33;
    source.tiltX=12; source.tiltY=-7; source.rotationRadians=3.0;
    source.tangentialPressure=.15; source.speedNormalized=.25;
    source.capabilities.hasPressure=true; source.capabilities.hasTilt=true; source.capabilities.hasRotation=true;
    StrokeInputPipeline pipeline; StrokeStabilizer reference(25);
    auto first=pipeline.begin(source,25); reference.begin(StrokeInputPipeline::brushSample(source));
    CHECK(first.source.timestampNs == 123456789 && first.source.deviceId == 19 && first.source.pointerId == 7);
    CHECK(first.source.viewX == 11.125 && first.source.rawPressure == .33);
    CHECK(first.brush.x == 21.625 && first.brush.hasPressure && first.brush.hasTilt && first.brush.hasRotation);
    source.phase=input::PointerPhase::Move; source.timestampNs+=6000000;
    source.docX=32.125; source.docY=38.25; source.pressure=.75; source.speedNormalized=.85;
    source.tiltX=22; source.rotationRadians=-3.0;
    auto actual=pipeline.move(source); auto expected=reference.filter(StrokeInputPipeline::brushSample(source));
    CHECK(actual.source.timestampNs == source.timestampNs && actual.source.phase == input::PointerPhase::Move);
    CHECK(actual.source.docX == 32.125 && actual.source.pressure == .75);
    CHECK(actual.brush.x == expected.x && actual.brush.y == expected.y && actual.brush.pressure == expected.pressure);
    CHECK(actual.brush.speed == expected.speed && actual.brush.tiltX == expected.tiltX && actual.brush.rotationRadians == expected.rotationRadians);
    source.phase=input::PointerPhase::Up; source.timestampNs+=6000000;
    auto last=pipeline.end(source);
    CHECK(last.source.phase == input::PointerPhase::Up && last.brush.x == source.docX && last.brush.pressure == source.pressure);
    // A new stroke after cancellation/restart cannot reuse the previous filter state.
    source.phase=input::PointerPhase::Down; source.docX=200.5;
    auto restarted=pipeline.begin(source,0); CHECK(restarted.brush.x == 200.5);
}

int main()
{
    canonicalProductionInput();
    // Strength 0 is a pass-through: painting is exactly what it was before.
    {
        StrokeStabilizer off(0);
        off.begin({10, 20, 0.5});
        const InputSample out = off.filter({37.25, -4.5, 0.75});
        CHECK(out.x == 37.25 && out.y == -4.5 && out.pressure == 0.75);
        CHECK(StrokeStabilizer::responsiveness(0) == 1.0);
    }
    // More strength follows more slowly, and never overshoots the pointer.
    {
        double last = 1.0;
        for (int strength = 1; strength <= 100; ++strength) {
            const double r = StrokeStabilizer::responsiveness(strength);
            CHECK(r > 0 && r < last);
            last = r;
        }
        CHECK(std::abs(StrokeStabilizer::responsiveness(100) - 0.04) < 1e-9);
        StrokeStabilizer s(50);
        s.begin({0, 0, 1});
        double x = 0;
        for (int i = 0; i < 400; ++i) {
            const double next = s.filter({100, 0, 1}).x;
            CHECK(next >= x && next <= 100.0);
            x = next;
        }
        CHECK(x > 99.9);            // it does arrive when the pointer rests
    }
    // A shaky line gets smoother as the strength goes up.
    {
        const double none = wobble(0), light = wobble(10), medium = wobble(40), heavy = wobble(100);
        CHECK(none > 1100);         // 200 swings of 6 px
        CHECK(light < none * 0.5);
        CHECK(medium < light * 0.5);
        CHECK(heavy < medium);
        CHECK(heavy < none * 0.05);
    }
    // Pressure is smoothed with the position and stays between the inputs.
    {
        StrokeStabilizer s(30);
        s.begin({0, 0, 0.2});
        const InputSample out = s.filter({10, 0, 1.0});
        CHECK(out.pressure > 0.2 && out.pressure < 1.0);
        CHECK(out.x > 0 && out.x < 10);
    }
    // Capabilities are per sample: enabling stabilization must not leave the
    // brush believing pressure is synthetic after a capability transition.
    {
        StrokeStabilizer s(30);
        InputSample first; first.hasPressure=false; s.begin(first);
        InputSample next=first; next.x=1; next.pressure=.6; next.hasPressure=true;
        CHECK(s.filter(next).hasPressure);
        next.x=2; next.hasPressure=false;
        CHECK(!s.filter(next).hasPressure);
    }
    // Out-of-range strengths are clamped; broken samples are passed on
    // untouched so the brush engine rejects them as it always has.
    {
        CHECK(StrokeStabilizer(-5).strength() == 0);
        CHECK(StrokeStabilizer(250).strength() == StrokeStabilizer::MaxStrength);
        StrokeStabilizer s(60);
        s.begin({5, 5, 1});
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const InputSample bad = s.filter({nan, 5, 1});
        CHECK(std::isnan(bad.x));
        const InputSample good = s.filter({15, 5, 1});
        CHECK(std::isfinite(good.x) && good.x > 5 && good.x < 15);   // state was not poisoned
    }
    // filter() before begin() starts at the given sample.
    {
        StrokeStabilizer s(80);
        const InputSample out = s.filter({42, 7, 0.5});
        CHECK(out.x == 42 && out.y == 7 && out.pressure == 0.5);
    }
    std::cout << "Stroke stabilizer tests passed\n";
}
