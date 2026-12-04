// Journal append cost only. Synthetic input, no raster, OS input, UI or display.
// Compare binaries built from baseline and candidate on the same machine.
#include "drawing/StrokeJournal.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <vector>
using namespace komapaint;
using Clock=std::chrono::steady_clock;
int main(int argc, char**) {
    constexpr std::size_t count=100001;
    // With any argument, exercise the normal system pressure check too.
    for(int round=0;round<5;++round) {
        auto budget = argc>1 ? std::make_shared<DocumentMemoryBudget>()
                             : std::make_shared<DocumentMemoryBudget>(std::numeric_limits<std::size_t>::max(),nullptr);
        StrokeJournal journal(budget); input::RawPointerEvent raw; CanonicalStrokeSample sample;
        raw.phase=input::PointerPhase::Down; sample.source.phase=raw.phase;
        if(journal.begin(raw,sample)!=StrokeJournal::Result::Ok) std::abort();
        std::vector<double> times; times.reserve(count-1);
        raw.phase=input::PointerPhase::Move; sample.source.phase=raw.phase;
        for(std::size_t i=1;i<count;++i) {
            raw.timestampNs=sample.source.timestampNs=i;
            const auto start=Clock::now(); auto result=journal.move(raw,sample); const auto end=Clock::now();
            if(result!=StrokeJournal::Result::Ok) std::abort();
            times.push_back(std::chrono::duration<double,std::micro>(end-start).count());
        }
        raw.phase=input::PointerPhase::Up;sample.source.phase=raw.phase;
        if(journal.end(raw,sample)!=StrokeJournal::Result::Ok) std::abort();
        std::size_t verified=0;
        if(!journal.replay([&](const auto& event){
            if(!event.raw || event.raw->timestampNs!=(verified==count?count-1:verified)) std::abort();
            ++verified;return true;
        }) || verified!=count+1) std::abort();
        std::sort(times.begin(),times.end());
        std::printf("round=%d events=%zu p50_us=%.3f p99_us=%.3f p999_us=%.3f max_us=%.3f retained=%zu peak=%zu\n",
            round,count+1,times[times.size()/2],times[times.size()*99/100],times[times.size()*999/1000],times.back(),journal.capacityBytes(),budget->peakBytes());
    }
}
