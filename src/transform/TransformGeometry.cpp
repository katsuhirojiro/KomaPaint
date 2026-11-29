#include "TransformGeometry.h"

#include <algorithm>
#include <cmath>

namespace komapaint::transform {
namespace {

constexpr double kPi = 3.14159265358979323846;

double clampScale(double value) noexcept
{
    if (!std::isfinite(value)) return 1.0;
    if (value >= 0.0) return std::max(TransformState::kMinScale, value);
    return std::min(-TransformState::kMinScale, value);
}

double signOf(double value) noexcept
{
    return value < 0.0 ? -1.0 : 1.0;
}

double dot(Point a, Point b) noexcept { return a.x * b.x + a.y * b.y; }

Point add(Point a, Point b) noexcept { return {a.x + b.x, a.y + b.y}; }
Point sub(Point a, Point b) noexcept { return {a.x - b.x, a.y - b.y}; }
Point mul(Point a, double s) noexcept { return {a.x * s, a.y * s}; }

Point rotateVector(Point v, double degrees) noexcept
{
    const double rad = degrees * (kPi / 180.0);
    const double c = std::cos(rad);
    const double s = std::sin(rad);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

Point normalise(Point v) noexcept
{
    const double len = std::hypot(v.x, v.y);
    if (len <= 1.0e-12) return {0.0, 0.0};
    return {v.x / len, v.y / len};
}

double snapDegrees(double degrees, double step) noexcept
{
    if (!std::isfinite(degrees)) return 0.0;
    return std::round(degrees / step) * step;
}

// Source-space anchor opposite to the dragged edge or corner.
Point anchorFor(Handle handle, const Rect& source) noexcept
{
    switch (handle) {
    case Handle::TopLeft: return source.bottomRight();
    case Handle::TopRight: return source.bottomLeft();
    case Handle::BottomRight: return source.topLeft();
    case Handle::BottomLeft: return source.topRight();
    case Handle::Top: return {source.centre().x, source.bottom()};
    case Handle::Bottom: return {source.centre().x, source.y};
    case Handle::Left: return {source.right(), source.centre().y};
    case Handle::Right: return {source.x, source.centre().y};
    default: return source.centre();
    }
}

} // namespace

Matrix Matrix::inverted() const noexcept
{
    const double det = determinant();
    if (std::abs(det) <= 1.0e-12) return {};
    const double inv = 1.0 / det;
    Matrix out;
    out.a = d * inv;
    out.b = -b * inv;
    out.c = -c * inv;
    out.d = a * inv;
    out.e = (c * f - d * e) * inv;
    out.f = (b * e - a * f) * inv;
    return out;
}

bool Matrix::isIdentity(double epsilon) const noexcept
{
    return std::abs(a - 1.0) <= epsilon && std::abs(b) <= epsilon
        && std::abs(c) <= epsilon && std::abs(d - 1.0) <= epsilon
        && std::abs(e) <= epsilon && std::abs(f) <= epsilon;
}

TransformState::TransformState(const Rect& source) : m_source(source)
{
    m_pivot = source.centre();
    m_pivotSet = true;
}

void TransformState::setSource(const Rect& source)
{
    m_source = source;
    normalisePivot();
}

void TransformState::normalisePivot() noexcept
{
    if (!m_source.valid()) {
        m_pivot = {};
        return;
    }
    if (!std::isfinite(m_pivot.x) || !std::isfinite(m_pivot.y)) {
        m_pivot = m_source.centre();
        return;
    }
    // A pivot outside the source box remains legal (an artist may rotate around
    // an external point); only a non-finite or never-assigned pivot is corrected.
    if (!m_pivotSet) m_pivot = m_source.centre();
}

Matrix TransformState::rotationScale() const noexcept
{
    const double sx = clampScale(m_scale.x);
    const double sy = clampScale(m_scale.y);
    const double rad = m_rotation * (kPi / 180.0);
    const double c = std::cos(rad);
    const double s = std::sin(rad);
    Matrix m;
    m.a = c * sx;
    m.b = s * sx;
    m.c = -s * sy;
    m.d = c * sy;
    m.e = 0.0;
    m.f = 0.0;
    return m;
}

Matrix TransformState::matrix() const noexcept
{
    const Matrix rs = rotationScale();
    const Point p = m_pivot;
    const Point rotatedPivot = rs.map(p);
    Matrix m = rs;
    m.e = m_translate.x + p.x - rotatedPivot.x;
    m.f = m_translate.y + p.y - rotatedPivot.y;
    return m;
}

Point TransformState::inverseMapPoint(Point p) const noexcept
{
    return matrix().inverted().map(p);
}

std::array<Point, 4> TransformState::corners() const noexcept
{
    const Matrix m = matrix();
    return {m.map(m_source.topLeft()), m.map(m_source.topRight()),
            m.map(m_source.bottomRight()), m.map(m_source.bottomLeft())};
}

Point TransformState::corner(Handle handle) const noexcept
{
    const auto c = corners();
    switch (handle) {
    case Handle::TopLeft: return c[0];
    case Handle::TopRight: return c[1];
    case Handle::BottomRight: return c[2];
    case Handle::BottomLeft: return c[3];
    default: return {};
    }
}

Point TransformState::edgeMidpoint(Handle handle) const noexcept
{
    const auto c = corners();
    switch (handle) {
    case Handle::Top: return mul(add(c[0], c[1]), 0.5);
    case Handle::Right: return mul(add(c[1], c[2]), 0.5);
    case Handle::Bottom: return mul(add(c[2], c[3]), 0.5);
    case Handle::Left: return mul(add(c[3], c[0]), 0.5);
    default: return {};
    }
}

Rect TransformState::contentBounds() const noexcept
{
    const auto c = corners();
    double minX = c[0].x, maxX = c[0].x, minY = c[0].y, maxY = c[0].y;
    for (const Point& p : c) {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    return {minX, minY, maxX - minX, maxY - minY};
}

Point TransformState::rotationHandle(double offsetDoc) const noexcept
{
    const auto c = corners();
    Point topMid = mul(add(c[0], c[1]), 0.5);
    Point axis = normalise(sub(c[1], c[0]));
    if (axis.x == 0.0 && axis.y == 0.0) axis = {1.0, 0.0};
    // In screen coordinates y grows down, so local "up" is (axis.y, -axis.x).
    const Point up{axis.y, -axis.x};
    return add(topMid, mul(up, std::max(0.0, offsetDoc)));
}

bool TransformState::isIdentity(double epsilon) const noexcept
{
    return std::abs(m_translate.x) <= epsilon && std::abs(m_translate.y) <= epsilon
        && std::abs(m_scale.x - 1.0) <= epsilon
        && std::abs(m_scale.y - 1.0) <= epsilon
        && std::abs(m_rotation) <= epsilon;
}

void TransformState::reset()
{
    m_translate = {};
    m_scale = {1.0, 1.0};
    m_rotation = 0.0;
    m_pivot = m_source.centre();
    m_pivotSet = true;
}

void TransformState::setTranslation(double dx, double dy) noexcept
{
    if (!std::isfinite(dx) || !std::isfinite(dy)) return;
    m_translate = {dx, dy};
}

void TransformState::translateBy(double dx, double dy) noexcept
{
    if (!std::isfinite(dx) || !std::isfinite(dy)) return;
    m_translate.x += dx;
    m_translate.y += dy;
}

void TransformState::setScale(double sx, double sy) noexcept
{
    m_scale = {clampScale(sx), clampScale(sy)};
}

void TransformState::setRotationDegrees(double degrees) noexcept
{
    if (!std::isfinite(degrees)) return;
    degrees = std::fmod(degrees, 360.0);
    if (degrees > 180.0) degrees -= 360.0;
    if (degrees <= -180.0) degrees += 360.0;
    m_rotation = degrees;
}

void TransformState::setPivot(Point pivot) noexcept
{
    if (!std::isfinite(pivot.x) || !std::isfinite(pivot.y)) return;
    m_pivot = pivot;
    m_pivotSet = true;
}

void TransformState::setPivotPreservingMapping(Point pivot) noexcept
{
    if (!std::isfinite(pivot.x) || !std::isfinite(pivot.y)) return;
    const Point delta = sub(pivot, m_pivot);
    const Point mappedDelta = mapVector(delta);
    m_translate = add(m_translate, sub(mappedDelta, delta));
    m_pivot = pivot;
    m_pivotSet = true;
}

void TransformState::setBoxPosition(Point topLeft) noexcept
{
    if (!std::isfinite(topLeft.x) || !std::isfinite(topLeft.y)) return;
    // Numeric X/Y is the axis-aligned content bound, matching the readout.
    const Rect current = contentBounds();
    translateBy(topLeft.x - current.x, topLeft.y - current.y);
}

void TransformState::setBoxSize(double width, double height) noexcept
{
    if (!m_source.valid() || !std::isfinite(width) || !std::isfinite(height) || width <= 0.0 || height <= 0.0) return;
    const Rect anchor = contentBounds();
    const double sx = signOf(m_scale.x) * std::max(kMinScale, width / m_source.width);
    const double sy = signOf(m_scale.y) * std::max(kMinScale, height / m_source.height);
    m_scale = {sx, sy};
    const Rect now = contentBounds();
    translateBy(anchor.x - now.x, anchor.y - now.y);
}

void TransformState::flipHorizontal() noexcept
{
    m_scale.x = -m_scale.x;
}

void TransformState::flipVertical() noexcept
{
    m_scale.y = -m_scale.y;
}

TransformState TransformState::dragged(const TransformState& start, Handle handle,
                                       Point startPointer, Point pointer,
                                       DragModifiers modifiers)
{
    TransformState out = start;
    if (!start.isValid()) return out;

    switch (handle) {
    case Handle::None:
        return out;
    case Handle::Move:
        out.translateBy(pointer.x - startPointer.x, pointer.y - startPointer.y);
        return out;
    case Handle::Pivot:
        out.setPivotPreservingMapping(add(start.pivot(), sub(pointer, startPointer)));
        return out;
    case Handle::Rotation: {
        const Point centre = start.mapPoint(start.pivot());
        const Point v0 = sub(startPointer, centre);
        const Point v1 = sub(pointer, centre);
        const double a0 = std::atan2(v0.y, v0.x);
        const double a1 = std::atan2(v1.y, v1.x);
        double delta = (a1 - a0) * (180.0 / kPi);
        while (delta > 180.0) delta -= 360.0;
        while (delta < -180.0) delta += 360.0;
        double rotation = start.rotationDegrees() + delta;
        if (modifiers.snapRotation) rotation = snapDegrees(rotation, 15.0);
        out.setRotationDegrees(rotation);
        return out;
    }
    default:
        break;
    }

    const bool corner = isCornerHandle(handle);
    const bool edge = isEdgeHandle(handle);
    if (!corner && !edge) return out;

    const Point anchorSource = anchorFor(handle, start.source());
    const Point anchorMapped = start.mapPoint(anchorSource);
    const double radians = start.rotationDegrees() * (kPi / 180.0);
    const Point axisX{std::cos(radians), std::sin(radians)};
    const Point axisY{-std::sin(radians), std::cos(radians)};
    const Point delta = sub(pointer, anchorMapped);

    double sx = start.scaleX();
    double sy = start.scaleY();
    const double startAbsX = std::abs(sx);
    const double startAbsY = std::abs(sy);

    const bool changesX = corner || handle == Handle::Left || handle == Handle::Right;
    const bool changesY = corner || handle == Handle::Top || handle == Handle::Bottom;

    if (changesX) {
        const double span = dot(delta, axisX);
        const double desired = std::abs(span) / std::max(1.0e-9, start.source().width);
        sx = signOf(sx) * std::max(kMinScale, desired);
    }
    if (changesY) {
        const double span = dot(delta, axisY);
        const double desired = std::abs(span) / std::max(1.0e-9, start.source().height);
        sy = signOf(sy) * std::max(kMinScale, desired);
    }

    if (corner && modifiers.proportional) {
        const double factorX = std::abs(sx) / std::max(kMinScale, startAbsX);
        const double factorY = std::abs(sy) / std::max(kMinScale, startAbsY);
        const double factor = std::abs(factorX - 1.0) >= std::abs(factorY - 1.0) ? factorX : factorY;
        sx = signOf(start.scaleX()) * std::max(kMinScale, startAbsX * factor);
        sy = signOf(start.scaleY()) * std::max(kMinScale, startAbsY * factor);
    }

    out.setScale(sx, sy);

    // Keep the opposite anchor exactly where it was. Translation is solved
    // after scale/rotation, so no accumulated error from repeated drags remains.
    const Matrix rs = out.rotationScale();
    const Point pivot = out.pivot();
    const Point base = add(pivot, rs.mapVector(sub(anchorSource, pivot)));
    const Point translation = sub(anchorMapped, base);
    out.setTranslation(translation.x, translation.y);
    return out;
}

const char* handleName(Handle handle) noexcept
{
    switch (handle) {
    case Handle::None: return "none";
    case Handle::Move: return "move";
    case Handle::TopLeft: return "top-left";
    case Handle::Top: return "top";
    case Handle::TopRight: return "top-right";
    case Handle::Right: return "right";
    case Handle::BottomRight: return "bottom-right";
    case Handle::Bottom: return "bottom";
    case Handle::BottomLeft: return "bottom-left";
    case Handle::Left: return "left";
    case Handle::Rotation: return "rotation";
    case Handle::Pivot: return "pivot";
    }
    return "none";
}

bool isCornerHandle(Handle handle) noexcept
{
    return handle == Handle::TopLeft || handle == Handle::TopRight
        || handle == Handle::BottomRight || handle == Handle::BottomLeft;
}

bool isEdgeHandle(Handle handle) noexcept
{
    return handle == Handle::Top || handle == Handle::Right
        || handle == Handle::Bottom || handle == Handle::Left;
}

} // namespace komapaint::transform
