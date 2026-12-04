#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>

namespace komapaint::trajectory {

// Geometry only: curve endpoints and controls are supplied by the caller.
// This does not infer lost input, choose a smoothing policy, interpolate sensor
// metadata, or impose a brush/raster/vector representation.
struct Point { double x = 0, y = 0; };
struct Quadratic { Point start, control, end; };
struct LinePiece { Point start, end; double t0 = 0, t1 = 1; };

enum class FlattenResult { Ok, InvalidInput, PrecisionLimit, SinkFailed };

// Causal consumer: emits ordered pieces of an already-known quadratic without
// looking ahead to another input event. The maximum distance between the curve
// and its parameter-matched chord is <= 0.5*|control-(start+end)/2|.
// Recursive midpoint subdivision uses an explicit fixed-size stack and no heap.
// If precision/depth is insufficient, fail instead of silently degrading the
// requested error bound. A sink may have consumed earlier pieces on failure;
// callers writing artwork must roll back their enclosing transaction.
template<class Sink>
FlattenResult flattenQuadratic(const Quadratic& curve, double tolerance, Sink&& sink) {
    auto finite = [](Point p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    if (!finite(curve.start) || !finite(curve.control) || !finite(curve.end) ||
        !std::isfinite(tolerance) || !(tolerance > 0)) return FlattenResult::InvalidInput;
    struct Node { Quadratic q; double t0, t1; unsigned depth; };
    constexpr unsigned maxDepth = 52; // double parameter precision, not a brush-size limit
    std::array<Node, maxDepth+1> stack{};
    std::size_t used=1;
    stack[0]={curve,0,1,0};
    auto midpoint=[](Point a, Point b) {
        return Point{std::midpoint(a.x,b.x),std::midpoint(a.y,b.y)};
    };
    while (used) {
        const Node node=stack[--used];
        const Point chordMid=midpoint(node.q.start,node.q.end);
        const double distance=std::hypot(node.q.control.x-chordMid.x,
                                         node.q.control.y-chordMid.y);
        if (!std::isfinite(distance)) return FlattenResult::PrecisionLimit;
        if (distance*0.5 <= tolerance) {
            if (!sink(LinePiece{node.q.start,node.q.end,node.t0,node.t1})) return FlattenResult::SinkFailed;
            continue;
        }
        if (node.depth==maxDepth) return FlattenResult::PrecisionLimit;
        const Point a=midpoint(node.q.start,node.q.control);
        const Point b=midpoint(node.q.control,node.q.end);
        const Point middle=midpoint(a,b);
        const double tm=std::midpoint(node.t0,node.t1);
        // LIFO: right is pushed first, preserving input order and shared joins.
        stack[used++]={{middle,b,node.q.end},tm,node.t1,node.depth+1};
        stack[used++]={{node.q.start,a,middle},node.t0,tm,node.depth+1};
    }
    return FlattenResult::Ok;
}
} // namespace komapaint::trajectory
