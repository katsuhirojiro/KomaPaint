#pragma once

#include "StrokeStabilizer.h"
#include "input/PointerInput.h"

namespace komapaint {

// An accepted event in the stroke's canonical input space. `source` keeps the
// arbiter's original view/document coordinates, device identity, timestamp,
// pressure, capabilities and phase. `brush` is the optionally stabilised
// engine sample. Neither holds references to Qt events or mutable UI state.
// This is a per-event value, not yet a retained or serialized stroke history.
struct CanonicalStrokeSample {
    input::PointerSample source;
    InputSample brush;
};

class StrokeInputPipeline {
public:
    static InputSample brushSample(const input::PointerSample& sample) noexcept {
        return {sample.docX, sample.docY, sample.pressure,
                sample.tiltX, sample.tiltY, sample.rotationRadians,
                sample.tangentialPressure, sample.capabilities.hasTilt,
                sample.capabilities.hasRotation, sample.speedNormalized,
                sample.capabilities.hasPressure};
    }

    CanonicalStrokeSample begin(const input::PointerSample& sample, int strength,
                                bool materialInitialSpeed = false) {
        m_stabilizer = StrokeStabilizer(strength);
        InputSample initial = brushSample(sample);
        // Preserve the material path's pre-existing stabilizer initial state.
        if (materialInitialSpeed) initial.speed = 0;
        m_stabilizer.begin(initial);
        return {sample, initial};
    }

    CanonicalStrokeSample move(const input::PointerSample& sample) {
        return {sample, m_stabilizer.filter(brushSample(sample))};
    }

    // As before, release reaches the real pointer position rather than the
    // filtered tail. The viewport owns the commit/cancel transaction.
    CanonicalStrokeSample end(const input::PointerSample& sample) const noexcept {
        return {sample, brushSample(sample)};
    }
private:
    StrokeStabilizer m_stabilizer;
};
} // namespace komapaint
