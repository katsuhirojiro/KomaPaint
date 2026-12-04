#pragma once

#include "StrokeInputPipeline.h"
#include "canvas/DocumentMemoryBudget.h"
#include <memory>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <utility>

namespace komapaint {

// A recorded event stores the actual raw event when available, alongside the
// arbiter's normalized event and the exact sample sent to the engine. An
// internally initiated cancellation/recovery need not have a raw event.
// No Qt objects, references into mutable input state, fabricated timestamps,
// or interpolated geometry are stored here. This is an in-memory experimental
// representation, not a .koma or .kb persistence format.
struct RecordedStrokeEvent {
    // RecoveredEnd is an internal transaction recovery, not a device Up.
    enum class Kind { Begin, Move, End, Cancel, RecoveredEnd };
    Kind kind = Kind::Move;
    std::optional<input::RawPointerEvent> raw;
    std::optional<CanonicalStrokeSample> canonical;
};

// Fixed-size blocks avoid relocating all prior events as a stroke grows. A
// block, including its link and padding, is fully charged to the document.
// Allocation can still block; this is not a real-time or worker-thread API.
struct JournalMemoryLimit final : std::bad_alloc {};
class JournalBlocks {
    static constexpr std::size_t blockEvents = 32;
    struct Block { Block* next = nullptr; RecordedStrokeEvent events[blockEvents]; };
public:
    class View {
    public:
        class Iterator {
        public:
            Iterator(const Block* block, std::size_t index, std::size_t remaining) noexcept
                : m_block(block), m_index(index), m_remaining(remaining) {}
            const RecordedStrokeEvent& operator*() const noexcept { return m_block->events[m_index]; }
            Iterator& operator++() noexcept {
                if (--m_remaining && ++m_index == blockEvents) { m_block=m_block->next; m_index=0; }
                return *this;
            }
            bool operator!=(const Iterator& rhs) const noexcept { return m_remaining != rhs.m_remaining; }
        private:
            const Block* m_block; std::size_t m_index, m_remaining;
        };
        View(const JournalBlocks& blocks) noexcept : m_blocks(blocks) {}
        std::size_t size() const noexcept { return m_blocks.m_size; }
        bool empty() const noexcept { return size()==0; }
        const RecordedStrokeEvent& back() const noexcept { return m_blocks.m_write->events[(size()-1)%blockEvents]; }
        const RecordedStrokeEvent& operator[](std::size_t index) const noexcept {
            const Block* block=m_blocks.m_first;
            while(index >= blockEvents) { block=block->next; index-=blockEvents; }
            return block->events[index];
        }
        Iterator begin() const noexcept { return {m_blocks.m_first,0,size()}; }
        Iterator end() const noexcept { return {nullptr,0,0}; }
    private:
        const JournalBlocks& m_blocks;
    };
    explicit JournalBlocks(std::shared_ptr<DocumentMemoryBudget> budget={}) noexcept : m_budget(std::move(budget)) {}
    JournalBlocks(const JournalBlocks&)=delete;
    JournalBlocks& operator=(const JournalBlocks&)=delete;
    JournalBlocks(JournalBlocks&& other) noexcept { *this=std::move(other); }
    JournalBlocks& operator=(JournalBlocks&& other) noexcept {
        if(this!=&other) {
            clear(); m_budget=std::move(other.m_budget);
            m_first=std::exchange(other.m_first,nullptr); m_tail=std::exchange(other.m_tail,nullptr);
            m_write=std::exchange(other.m_write,nullptr); m_size=std::exchange(other.m_size,0);
            m_capacity=std::exchange(other.m_capacity,0);
        }
        return *this;
    }
    ~JournalBlocks() { clear(); }
    static constexpr std::size_t allocationBytes() noexcept { return sizeof(Block); }
    static constexpr std::size_t eventsPerBlock() noexcept { return blockEvents; }
    std::size_t capacityBytes() const noexcept { return (m_capacity/blockEvents)*sizeof(Block); }
    View view() const noexcept { return View(*this); }
    void reserve(std::size_t events) {
        if(events > std::numeric_limits<std::size_t>::max()-(blockEvents-1)) throw std::length_error("journal too large");
        const auto blocks=(events+blockEvents-1)/blockEvents;
        if(blocks > std::numeric_limits<std::size_t>::max()/sizeof(Block)) throw std::length_error("journal too large");
        while(m_capacity/blockEvents < blocks) addBlock();
    }
    void push_back(RecordedStrokeEvent event) {
        if(m_size==m_capacity) addBlock();
        if(m_size==0) m_write=m_first;
        else if(m_size%blockEvents==0) m_write=m_write->next;
        m_write->events[m_size%blockEvents]=std::move(event); ++m_size;
    }
private:
    void addBlock() {
        if(m_capacity > std::numeric_limits<std::size_t>::max()-blockEvents) throw std::length_error("journal too large");
        if(m_budget && !m_budget->reserve(DocumentMemoryBudget::Category::RestoreStaging,sizeof(Block))) throw JournalMemoryLimit();
        Block* block=nullptr;
        try { block=new Block; } catch(...) { if(m_budget) m_budget->release(DocumentMemoryBudget::Category::RestoreStaging,sizeof(Block)); throw; }
        if(m_tail) m_tail->next=block; else m_first=block;
        m_tail=block; m_capacity+=blockEvents;
    }
    void clear() noexcept {
        while(m_first) { auto* next=m_first->next; delete m_first; m_first=next;
            if(m_budget) m_budget->release(DocumentMemoryBudget::Category::RestoreStaging,sizeof(Block)); }
        m_tail=m_write=nullptr; m_size=m_capacity=0;
    }
    std::shared_ptr<DocumentMemoryBudget> m_budget;
    Block* m_first=nullptr; Block* m_tail=nullptr; Block* m_write=nullptr;
    std::size_t m_size=0, m_capacity=0;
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
    enum class Result { Ok, InvalidTransition, DocumentMemoryLimit, AllocationFailed };
    explicit StrokeJournal(std::shared_ptr<DocumentMemoryBudget> budget = {})
        : m_events(std::move(budget)) {}
    StrokeJournal(const StrokeJournal&) = delete;
    StrokeJournal& operator=(const StrokeJournal&) = delete;
    StrokeJournal(StrokeJournal&& other) noexcept
        : m_state(std::exchange(other.m_state, State::Empty)), m_events(std::move(other.m_events)) {}
    StrokeJournal& operator=(StrokeJournal&& other) noexcept {
        if (this != &other) {
            m_events = std::move(other.m_events);
            m_state = std::exchange(other.m_state, State::Empty);
        }
        return *this;
    }

    // Optional synchronous admission before painting starts; callers may choose to reserve
    // based on a known workload. Large reservations can block and must not be
    // performed on a latency-sensitive input path. Failure poisons the journal rather than
    // accepting a stroke that can only be recorded partially.
    Result reserve(std::size_t events) {
        if (m_state != State::Empty) return rejectInput();
        try { m_events.reserve(events); return Result::Ok; }
        catch (const JournalMemoryLimit&) { m_state = State::Failed; return Result::DocumentMemoryLimit; }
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
    // Match viewport recovery: derive an Up from the last accepted source,
    // without inventing a device release or timestamp. Recompute the engine
    // sample exactly as StrokeInputPipeline::end does, rather than reusing a
    // possibly stabilized move. Replay must distinguish this from a real Up.
    Result recoveredEnd() {
        if (m_state != State::Recording || m_events.view().empty() || !m_events.view().back().canonical)
            return rejectInput();
        auto source = m_events.view().back().canonical->source;
        source.phase = input::PointerPhase::Up;
        CanonicalStrokeSample sample{source, StrokeInputPipeline::brushSample(source)};
        return append({RecordedStrokeEvent::Kind::RecoveredEnd, {}, sample}, State::Completed);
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
    JournalBlocks::View events() const noexcept { return m_events.view(); }
    std::size_t capacityBytes() const noexcept { return m_events.capacityBytes(); }

    // Replay only sealed records and stop on the first sink failure. A replay
    // sink is responsible for its own document transaction and rollback.
    template<class Sink> bool replay(Sink&& sink) const {
        if (m_state != State::Completed && m_state != State::Cancelled) return false;
        for (const auto& event : m_events.view()) if (!sink(event)) return false;
        return true;
    }
private:
    static bool matches(const input::RawPointerEvent& raw, const CanonicalStrokeSample& sample) noexcept {
        const auto& source=sample.source;
        return raw.deviceId==source.deviceId && raw.pointerId==source.pointerId &&
            raw.timestampNs==source.timestampNs && raw.sourceTimestampMs==source.sourceTimestampMs &&
            raw.sourceClock==source.sourceClock && raw.pointerType==source.pointerType &&
            raw.backend==source.backend && raw.phase==source.phase;
    }
    Result append(RecordedStrokeEvent event, State next) {
        try {
            m_events.push_back(std::move(event));
            m_state = next;
            return Result::Ok;
        } catch (const JournalMemoryLimit&) {
            m_state = State::Failed;
            return Result::DocumentMemoryLimit;
        } catch (const std::bad_alloc&) {
            m_state = State::Failed;
        } catch (const std::length_error&) {
            m_state = State::Failed;
        }
        return Result::AllocationFailed;
    }
    State m_state = State::Empty;
    JournalBlocks m_events;
};
} // namespace komapaint
