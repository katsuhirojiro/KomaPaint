#pragma once

#include "StrokeJournal.h"

namespace komapaint {

// Opt-in adapter for consumers needing replayable input. The caller passes the
// real raw event and the arbiter-accepted normalized sample, then forwards the
// returned brush sample immediately to its chosen engine. Append precedes
// delivery: on any non-Ok result the owner must abort/roll back the enclosing
// document transaction. No storage or replay is enabled by default in the UI.
// Recorded canonical samples are values; they never reference platform events.
class RecordedStrokeInput {
public:
    using Result = StrokeJournal::Result;
    explicit RecordedStrokeInput(std::shared_ptr<DocumentMemoryBudget> budget = {})
        : m_journal(std::move(budget)) {}
    Result reserve(std::size_t events) { return m_journal.reserve(events); }
    Result begin(const input::RawPointerEvent& raw, const input::PointerSample& source,
                 int stabilization, CanonicalStrokeSample& output,
                 bool materialInitialSpeed = false) {
        if (m_journal.state()!=StrokeJournal::State::Empty ||
            raw.phase!=input::PointerPhase::Down || source.phase!=input::PointerPhase::Down || !matches(raw,source))
            return m_journal.rejectInput();
        auto sample=m_pipeline.begin(source,stabilization,materialInitialSpeed);
        const auto result=m_journal.begin(raw,sample);
        if(result==Result::Ok) output=sample;
        return result;
    }
    Result move(const input::RawPointerEvent& raw, const input::PointerSample& source,
                CanonicalStrokeSample& output) {
        if (m_journal.state()!=StrokeJournal::State::Recording ||
            raw.phase!=input::PointerPhase::Move || source.phase!=input::PointerPhase::Move || !matches(raw,source))
            return m_journal.rejectInput();
        auto sample=m_pipeline.move(source);
        const auto result=m_journal.move(raw,sample);
        if(result==Result::Ok) output=sample;
        return result;
    }
    Result end(const input::RawPointerEvent& raw, const input::PointerSample& source,
               CanonicalStrokeSample& output) {
        if (m_journal.state()!=StrokeJournal::State::Recording ||
            raw.phase!=input::PointerPhase::Up || source.phase!=input::PointerPhase::Up || !matches(raw,source))
            return m_journal.rejectInput();
        auto sample=m_pipeline.end(source);
        const auto result=m_journal.end(raw,sample);
        if(result==Result::Ok) output=sample;
        return result;
    }
    // Internal recovery has no raw release. The journal derives the terminal
    // canonical sample from the last accepted event, not from invented input.
    Result recoveredEnd(CanonicalStrokeSample& output) {
        const auto result = m_journal.recoveredEnd();
        if (result == Result::Ok) output = *m_journal.events().back().canonical;
        return result;
    }
    Result cancel(std::optional<input::RawPointerEvent> raw = {},
                  std::optional<CanonicalStrokeSample> sample = {}) {
        return m_journal.cancel(std::move(raw),std::move(sample));
    }
    const StrokeJournal& journal() const noexcept { return m_journal; }
    StrokeJournal takeJournal() && noexcept { return std::move(m_journal); }
private:
    static bool matches(const input::RawPointerEvent& raw, const input::PointerSample& source) noexcept {
        return raw.deviceId==source.deviceId && raw.pointerId==source.pointerId &&
            raw.timestampNs==source.timestampNs && raw.sourceTimestampMs==source.sourceTimestampMs &&
            raw.sourceClock==source.sourceClock && raw.pointerType==source.pointerType &&
            raw.backend==source.backend && raw.phase==source.phase;
    }
    StrokeInputPipeline m_pipeline;
    StrokeJournal m_journal;
};
} // namespace komapaint
