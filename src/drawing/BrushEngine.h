#pragma once
#include "brush/BrushTypes.h"
#include "input/SpeedDynamics.h"
#include "canvas/SparseTileStore.h"
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

namespace komapaint {
namespace brush { struct BrushResource; }
// Digital brush tips: crisp/soft round, anchored grain texture, multi-tuft
// bristle, directional pencil/graphite, and organic stipple/scatter.
enum class BrushTip { Round, Textured, Bristle, Graphite, Stipple };

// One image texture gate in the brush-wide texture stack. The rasterizer
// evaluates these after the legacy single component mask, so existing brushes
// keep exactly the mark they had. `strength == 0` or a null image is a layer
// that stays in the file but does not affect paint.
struct TextureGate {
    const brush::BrushResource* image = nullptr;
    double strength = 0.0;
    double scale = 1.0;
    double rotationRadians = 0.0;
    double offsetX = 0.0;       // fraction of the brush radius
    double offsetY = 0.0;
    double contrast = 1.0;
    bool invert = false;
    double variation = 0.0;     // 0..1 per-stamp placement variation
    brush::TexturePlacement placement = brush::TexturePlacement::Tip;
    brush::ComponentBlend blend = brush::ComponentBlend::Multiply;
    bool pressureStrength = false; // only honoured when the device reports pressure
};

struct BrushDefinition {
    double size = 16;             // document pixels
    double opacity = 1;           // per dab; repeated dabs build up
    double flow = 1;
    double spacing = 0.15;        // fraction of diameter
    std::uint32_t color = 0xff000000; // straight ARGB
    BrushTip tip = BrushTip::Round;
    int bristleCount = 0;         // 0 = the built-in nine-tuft profile
    double bristleSpread = 0.0;   // 0..1 how deeply the tufts separate
    double hardness = 1;          // 1 = crisp edge; 0 = fades from the centre to the rim
    bool antialias = true;        // false = hard one-bit coverage on the tip rim
    bool reconstructCurves = true; // causal, bounded interpolation for eligible round tips
    bool reconstructConsistentCurves = false; // opt-in causal curvature interpolation
    bool adaptiveCurveSubdivision = false; // bounded refinement of eligible causal arcs
    bool optimizeRotatedRows = true; // internal exact-output row culling; false retains full-row reference
    bool erase = false;           // remove paint from the layer instead of depositing colour

    // Tip geometry & directionality
    double aspectRatio = 1.0;     // 1.0 = circular; > 1.0 = flat/chisel ellipse
    double angleRadians = 0.0;    // base tip rotation
    bool followDirection = false; // align tip along stroke tangent
    double taperIn = 0.0;        // distance ramp at the start, as a share of size
    double taperOut = 0.0;       // distance ramp at the end, as a share of size
    double spacingJitter = 0.0;  // 0..1 random variation of each spacing step
    input::SpeedDynamicsConfig speed; // artist direction + authored property weights
    double strokeDelay = 0.0;    // distance the painted line trails the pointer, as a share of size
    std::uint32_t randomSeed = 0; // deterministic spacing/scatter seed for this stroke

    // Pressure & stylus dynamics (defaults preserve fixed-size linear opacity behaviour)
    double pressureSize = 0.0;    // 0 = fixed size, 1 = full pressure->size modulation
    double pressureOpacity = 1.0; // 0 = fixed opacity, 1 = full pressure->opacity modulation
    double pressureFlow = 0.0;    // 0 = fixed flow, 1 = full pressure->flow modulation
    double pressureGamma = 1.0;   // < 1 lifts light pressure; > 1 requires firmer press
    // Optional authored response curves. A curve replaces the gamma shaping for
    // that parameter while the pressure-* weight still sets its strength.
    std::shared_ptr<const brush::ResponseCurve> pressureSizeCurve;
    std::shared_ptr<const brush::ResponseCurve> pressureOpacityCurve;
    std::shared_ptr<const brush::ResponseCurve> pressureFlowCurve;
    double minSizeRatio = 0.15;   // minimum diameter fraction when pressureSize > 0
    double tiltSize = 0.0;        // 0 = fixed size, 1 = tilt broadens tip when device has tilt
    bool tiltAngle = false;       // orient/flatten tip along stylus tilt azimuth when supported
    bool stylusRotation = false;  // rotate tip by stylus barrel rotation when supported

    // Digital blending & smudging (0 = pure deposit; > 0 = blend/smudge existing pixels)
    double blendStrength = 0.0;   // 0..1 how strongly existing canvas paint blends/smears
    double colorMix = 1.0;        // 0 = pure smudge/blend, 1 = full foreground colour

    // Optional per-pixel mask callback (e.g. active SelectionMask or Boundary-Aware protection).
    double (*pixelMask)(void*, std::int64_t, std::int64_t) noexcept = nullptr;
    void* pixelMaskContext = nullptr;

    // Optional immutable source for a single dab, owned by the DocumentStroke.
    // The original procedural rasterizer remains the legacy/default route.
    const brush::BrushResource* bitmapTip = nullptr;
    bool bitmapColour = false;
    bool flipX = false;
    bool flipY = false;
    bool nativeAspect = false;
    double stampReach = 1.0;       // conservative outer footprint in base radii for stroke clipping

    // A second authored image can gate this mark's coverage. It is sampled in
    // the same local tip space, then transformed independently so a grain or
    // leaf mask can be larger, smaller or rotated without moving the tip.
    const brush::BrushResource* maskTip = nullptr;
    double maskScale = 1.0;
    double maskRotationRadians = 0.0;
    double maskOffsetX = 0.0;      // fraction of the tip radius
    double maskOffsetY = 0.0;
    double maskStrength = 1.0;     // 0 = mask off, 1 = full authored coverage
    double maskContrast = 1.0;     // 1 = unchanged, >1 hardens the grain
    double maskDepth = 1.0;        // 0 = solid, 1 = dark grain removes paint
    bool maskInvert = false;
    // The brush-wide texture stack. Shared and immutable for one stroke, so a
    // per-stamp copy does not allocate or reload images. Null means no layers.
    std::shared_ptr<const std::vector<TextureGate>> textureGates;
    double strokeOriginX = 0.0;    // stroke-space anchor for Stroke placement
    double strokeOriginY = 0.0;
    std::uint32_t stampSeed = 0;   // deterministic Variation per stamp
    // Normal reproduces the original deposit; Multiply/Screen/Overlay blend
    // the source colour with paint already on the layer.
    brush::ComponentBlend blend = brush::ComponentBlend::Normal;
};

struct InputSample {
    double x = 0.0;
    double y = 0.0;
    double pressure = 1.0;
    double tiltX = 0.0;
    double tiltY = 0.0;
    double rotationRadians = 0.0;
    double tangentialPressure = 0.0;
    bool hasTilt = false;
    bool hasRotation = false;
    // Trailing so existing aggregate initialisers keep their meaning.
    double speed = 0.0;            // normalized pointer speed from SpeedTracker
    bool hasPressure = false;      // genuine device pressure, never a synthesized 1.0
};

// Stateless tip mask, sensor response and paint deposition helpers.
class BrushRasterizer {
public:
    static double sensorOpacity(double pressure);
    static double shapedPressure(double pressure, double gamma);
    static double tipCoverage(BrushTip tip, double dx, double dy, double radius,
                              std::int64_t x, std::int64_t y, double hardness = 1,
                              double aspectRatio = 1.0, double angleRadians = 0.0,
                              int bristleCount = 0, double bristleSpread = 0.0);
    static std::uint32_t deposit(std::uint32_t destination, std::uint32_t color, double amount);
    // Blends a premultiplied destination pixel toward a carried/mixed premultiplied sample.
    static std::uint32_t blend(std::uint32_t destination, std::uint32_t carryPremul, double amount);
    // Scales a premultiplied pixel towards transparent; amount 1 clears it.
    static std::uint32_t erase(std::uint32_t destination, double amount);
    static SparseTileStore::WriteResult dab(SparseTileStore& store, const BrushDefinition& brush,
                                            InputSample sample, double strokeAngle = 0.0,
                                            std::uint32_t carryPremul = 0, bool hasCarry = false);
    // Diameter the dab will actually occupy after pressure-to-size and tilt
    // broadening. The stroke loop uses the same value to advance its spacing,
    // so a shrinking dab also gets a proportionally shorter step.
    static double effectiveDiameter(const BrushDefinition& brush, const InputSample& sample) noexcept;
};

// Maintains spacing, directional angle, and smudge carry across input events.
// One instance is one stroke. Caller owns and keeps the store alive.
//
// The stamp sink is the seam between this loop and what a stamp consists of.
// The default sink is one dab of one tip, which is what every brush did before
// the document model existed. A document brush supplies a sink that paints
// several components per stamp, and it inherits this spacing, angle, clipping
// and carry logic instead of reimplementing it (see BrushDocumentAdapter).
class BrushStroke {
public:
    using StampSink = SparseTileStore::WriteResult (*)(
        SparseTileStore& store, const BrushDefinition& brush, InputSample sample,
        double strokeAngle, std::uint32_t carryPremul, bool hasCarry, void* context);

    BrushStroke(SparseTileStore& store, BrushDefinition definition);
    BrushStroke(SparseTileStore& store, BrushDefinition definition, StampSink sink,
                void* context);
    bool begin(InputSample sample);
    bool extend(InputSample sample);
    bool end(InputSample sample);
    bool failed() const { return m_failed; }
    SparseTileStore::WriteResult failureReason() const { return m_failureReason; }
private:
    struct PendingStamp { InputSample sample; double travelled = 0.0; };
    bool extendLine(InputSample sample);
    bool stamp(InputSample sample, double taper = 1.0);
    double taperInAt(double travelled) const;
    double randomUnit();
    void place(InputSample sample, double travelled);
    bool flushPending(bool final);
    double spacingFor(const InputSample& sample) const;
    void updateCarry(InputSample sample);
    SparseTileStore& m_store;
    BrushDefinition m_brush;
    StampSink m_sink = nullptr;
    void* m_sinkContext = nullptr;
    InputSample m_previous{};
    double m_inputDx = 0, m_inputDy = 0, m_previousTurn = 0;
    bool m_hasInputDirection = false;
    double m_remaining = 0;
    double m_strokeAngle = 0;
    bool m_hasAngle = false;
    std::uint32_t m_carryPremul = 0;
    bool m_hasCarry = false;
    bool m_started = false;
    bool m_endpointStamped = false;
    bool m_moved = false;
    bool m_failed = false;
    double m_travelled = 0.0;
    double m_taperDistanceIn = 0.0;
    double m_taperDistanceOut = 0.0;
    double m_delayDistance = 0.0;
    std::uint32_t m_randomState = 1u;
    std::deque<PendingStamp> m_pending;
    SparseTileStore::WriteResult m_failureReason = SparseTileStore::WriteResult::Unchanged;
};
} // namespace komapaint

namespace komapaint {
// Experimental solid-ink coverage union. Opt-in only; never changes authored
// dab/texture/material semantics. The caller owns the surrounding transaction.
class ContinuousInkStroke {
public:
    enum class CoverageAlgorithm { Scalar, Scanline };
    ContinuousInkStroke(SparseTileStore& store, BrushDefinition brush,
                        CoverageAlgorithm algorithm = CoverageAlgorithm::Scalar,
                        bool reconstructCurves = false, bool highPrecisionCoverage = false);
    ~ContinuousInkStroke();
    ContinuousInkStroke(const ContinuousInkStroke&) = delete;
    ContinuousInkStroke& operator=(const ContinuousInkStroke&) = delete;
    static bool supports(const BrushDefinition& brush) noexcept;
    bool begin(InputSample sample);
    bool extend(InputSample sample);
    bool end(InputSample sample);
    SparseTileStore::WriteResult failureReason() const noexcept { return m_failure; }
private:
    struct State;
    std::unique_ptr<State> m_state;
    SparseTileStore& m_store;
    BrushDefinition m_brush;
    CoverageAlgorithm m_algorithm;
    InputSample m_previous{};
    double m_inputDx = 0, m_inputDy = 0, m_previousTurn = 0;
    bool m_started = false, m_reconstructCurves = false, m_hasInputDirection = false;
    bool m_highPrecisionCoverage = false;
    SparseTileStore::WriteResult m_failure = SparseTileStore::WriteResult::Unchanged;
    bool paintSegment(InputSample from, InputSample to, bool previousDiscPainted);
    bool segment(InputSample from, InputSample to, bool previousDiscPainted);
};
}
