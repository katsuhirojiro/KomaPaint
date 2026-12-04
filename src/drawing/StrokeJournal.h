#pragma once

#include "StrokeInputPipeline.h"
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>
#include <utility>

namespace komapaint {

// A recorded event stores the actual raw event when available, alongside the
// arbiter's normalized event and the exact sample sent to the engine. An
// internally initiated cancellation/recovery need not have a raw event.
// No Qt objects, references into mutable input state, fabricated timestamps,
// or interpolated geometry are stored here. This is an in-memory experimental
// representation, not a .koma or .kb persistence format.
struct RecordedStrokeEvent {
    enum class Kind { Begin, Move, End, Cancel };
    Kind kind = Kind::Move;
    std::optional<input::RawPointerEvent> raw;
    std::optional<CanonicalStrokeSample> canonical;
};

// Optional per-stroke journal. It never changes the renderer or delays an
// event to wait for a future sample. The caller owns the document transaction
// and MUST roll it back if recording fails; this type cannot make a partially
// recorded stroke appear replayable. Allocation failure is explicit and no
// artist-facing sample limit is imposed. There is no global capture or default
// allocation on the production path. It is not thread-safe.
class StrokeJournal {
public:
    enum class State { Empty, Recording, Completed, Cancelled, Failed };
    enum class Result { Ok, InvalidTransition, AllocationFailed };

    // Optional admission before painting starts; callers may choose to reserve
    // based on a known workload. Failure poisons the journal rather than
    // accepting a stroke that can only be recorded partially.
    Result reserve(std::size_t events) {
        if (m_state != State::Empty) return rejectInput();
        try { m_events.reserve(events); return Result::Ok; }
        catch (const std::bad_alloc&) { m_state = State::Failed; }
        catch (const std::length_error&) { m_state = State::Failed; }
        return Result::AllocationFailed;
    }

    Result begin(const input::RawPointerEvent& raw, const CanonicalStrokeSample& sample) {
        if (m_state != State::Empty || raw.phase != input::PointerPhase::Down ||
            sample.source.phase != input::PointerPhase::Down || !matches(raw, sample)) return rejectInput();
        return append({RecordedStrokeEvent::Kind::Begin, raw, sample}, State::Recording);
    }
    Result move(const input::RawPointerEvent& raw, const CanonicalStrokeSample& sample) {
        if (m_state != State::Recording || raw.phase != input::PointerPhase::Move ||
            sample.source.phase != input::PointerPhase::Move || !matches(raw, sample)) return rejectInput();
        return append({RecordedStrokeEvent::Kind::Move, raw, sample}, State::Recording);
    }
    Result end(const input::RawPointerEvent& raw, const CanonicalStrokeSample& sample) {
        if (m_state != State::Recording || raw.phase != input::PointerPhase::Up ||
            sample.source.phase != input::PointerPhase::Up || !matches(raw, sample)) return rejectInput();
        return append({RecordedStrokeEvent::Kind::End, raw, sample}, State::Completed);
    }
    // A platform cancel can carry raw and normalized metadata; an internal
    // abort carries neither. Cancel never masquerades as an ordinary release.
    Result cancel(std::optional<input::RawPointerEvent> raw = {},
                  std::optional<CanonicalStrokeSample> sample = {}) {
        if (m_state != State::Recording ||
            (raw && raw->phase != input::PointerPhase::Cancel) ||
            (sample && sample->source.phase != input::PointerPhase::Cancel) ||
            (raw && sample && !matches(*raw, *sample)))
            return rejectInput();
        return append({RecordedStrokeEvent::Kind::Cancel, std::move(raw), std::move(sample)}, State::Cancelled);
    }
    // An invalid event poisons an open journal; it cannot later be sealed
    // after the caller accidentally ignores a rejected sample.
    Result rejectInput() noexcept {
        if (m_state == State::Empty || m_state == State::Recording) m_state = State::Failed;
        return Result::InvalidTransition;
    }
    State state() const noexcept { return m_state; }
    std::span<const RecordedStrokeEvent> events() const noexcept { return m_events; }
    std::size_t capacityBytes() const noexcept { return m_events.capacity() * sizeof(RecordedStrokeEvent); }

    // Replay only sealed records and stop on the first sink failure. A replay
    // sink is responsible for its own document transaction and rollback.
    template<class Sink> bool replay(Sink&& sink) const {
        if (m_state != State::Completed && m_state != State::Cancelled) return false;
        for (const auto& event : m_events) if (!sink(event)) return false;
        return true;
    }
private:
    static bool matches(const input::RawPointerEvent& raw, const CanonicalStrokeSample& sample) noexcept {
        const auto& source=sample.source;
        return raw.deviceId==source.deviceId && raw.pointerId==source.pointerId &&
            raw.timestampNs==source.timestampNs && raw.pointerType==source.pointerType &&
            raw.backend==source.backend && raw.phase==source.phase;
    }
    Result append(RecordedStrokeEvent event, State next) {
        try {
            m_events.push_back(std::move(event));
            m_state = next;
            return Result::Ok;
        } catch (const std::bad_alloc&) {
            m_state = State::Failed;
        } catch (const std::length_error&) {
            m_state = State::Failed;
        }
        return Result::AllocationFailed;
    }
    State m_state = State::Empty;
    std::vector<RecordedStrokeEvent> m_events;
};
} // namespace komapaint
