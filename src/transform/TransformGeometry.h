#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace komapaint::transform {

// Small, Qt-free geometry used by every transform content type. Coordinates are
// document pixels unless a function explicitly says "view".
struct Point {
    double x = 0.0;
    double y = 0.0;
};

struct Rect {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;

    bool valid() const noexcept { return width > 0.0 && height > 0.0; }
    double right() const noexcept { return x + width; }
    double bottom() const noexcept { return y + height; }
    Point centre() const noexcept { return {x + width * 0.5, y + height * 0.5}; }
    Point topLeft() const noexcept { return {x, y}; }
    Point topRight() const noexcept { return {x + width, y}; }
    Point bottomRight() const noexcept { return {x + width, y + height}; }
    Point bottomLeft() const noexcept { return {x, y + height}; }
};

// Row-vector-free affine matrix in Qt's layout:
//   x' = a*x + c*y + e
//   y' = b*x + d*y + f
struct Matrix {
    double a = 1.0;
    double b = 0.0;
    double c = 0.0;
    double d = 1.0;
    double e = 0.0;
    double f = 0.0;

    Point map(Point p) const noexcept
    {
        return {a * p.x + c * p.y + e, b * p.x + d * p.y + f};
    }
    Point mapVector(Point v) const noexcept
    {
        return {a * v.x + c * v.y, b * v.x + d * v.y};
    }
    double determinant() const noexcept { return a * d - b * c; }
    bool invertible() const noexcept { return std::abs(determinant()) > 1.0e-12; }
    // Caller checks invertible(); a singular matrix returns an identity.
    Matrix inverted() const noexcept;
    bool isIdentity(double epsilon = 1.0e-9) const noexcept;
};

enum class Handle {
    None,
    Move,
    TopLeft,
    Top,
    TopRight,
    Right,
    BottomRight,
    Bottom,
    BottomLeft,
    Left,
    Rotation,
    Pivot,
};

struct DragModifiers {
    bool proportional = false; // Shift: corner scaling keeps the aspect ratio.
    bool snapRotation = false; // Shift: rotation snaps to 15 degrees.
};

// User-editable transform state. Scale is signed: a negative component is a
// flip. The default pivot is the source rectangle centre.
class TransformState {
public:
    static constexpr double kMinScale = 1.0e-6;

    TransformState() = default;
    explicit TransformState(const Rect& source);

    const Rect& source() const noexcept { return m_source; }
    void setSource(const Rect& source);
    bool isValid() const noexcept { return m_source.valid(); }

    double translateX() const noexcept { return m_translate.x; }
    double translateY() const noexcept { return m_translate.y; }
    double scaleX() const noexcept { return m_scale.x; }
    double scaleY() const noexcept { return m_scale.y; }
    double rotationDegrees() const noexcept { return m_rotation; }
    Point pivot() const noexcept { return m_pivot; }

    // Full mapping, including translation.
    Matrix matrix() const noexcept;
    // Rotation and scale around the pivot, without translation.
    Matrix rotationScale() const noexcept;
    Point mapPoint(Point p) const noexcept { return matrix().map(p); }
    Point mapVector(Point v) const noexcept { return rotationScale().mapVector(v); }
    Point inverseMapPoint(Point p) const noexcept;

    // Oriented box, in source order: top-left, top-right, bottom-right, bottom-left.
    std::array<Point, 4> corners() const noexcept;
    Point corner(Handle handle) const noexcept;
    Point edgeMidpoint(Handle handle) const noexcept;
    Rect contentBounds() const noexcept;
    // Offset is in document pixels and should be derived from a screen distance
    // divided by the viewport scale, so the handle keeps a constant screen gap.
    Point rotationHandle(double offsetDoc) const noexcept;

    bool isIdentity(double epsilon = 1.0e-6) const noexcept;

    void reset();
    void setTranslation(double dx, double dy) noexcept;
    void translateBy(double dx, double dy) noexcept;
    void setScale(double sx, double sy) noexcept;
    void setRotationDegrees(double degrees) noexcept;
    void setPivot(Point pivot) noexcept;
    // Moves the pivot without moving the mapped artwork.
    void setPivotPreservingMapping(Point pivot) noexcept;
    void setBoxPosition(Point topLeft) noexcept;
    // Sets the oriented box size and keeps the mapped top-left corner fixed.
    void setBoxSize(double width, double height) noexcept;
    void flipHorizontal() noexcept;
    void flipVertical() noexcept;

    // Returns the state after dragging `handle` from startPointer to pointer.
    // `start` is the state at the beginning of the drag; callers keep it so a
    // drag is never accumulated over the previous frame (no drift, no repeated
    // resampling of a resampled result).
    static TransformState dragged(const TransformState& start, Handle handle,
                                  Point startPointer, Point pointer,
                                  DragModifiers modifiers = {});

private:
    void normalisePivot() noexcept;
    Rect m_source;
    Point m_pivot;
    Point m_translate;
    Point m_scale{1.0, 1.0};
    double m_rotation = 0.0;
    bool m_pivotSet = false;
};

const char* handleName(Handle handle) noexcept;
bool isCornerHandle(Handle handle) noexcept;
bool isEdgeHandle(Handle handle) noexcept;

} // namespace komapaint::transform
