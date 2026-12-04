#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace komapaint::drawing {
// A geometry-only 4x4 sampled coverage primitive. The union of linearly
// interpolated discs is convex, hence its intersection with a horizontal
// sample line is an interval. Storage, compositing and input are deliberately
// outside this class. Exact membership uses the same predicate as the scalar
// implementation; degenerate/uncertain rows fall back to per-sample tests.
class SampledSpanCoverage {
public:
    SampledSpanCoverage(double x, double y, double radius, double dx, double dy, double dr)
        : x_(x), y_(y), r_(radius), dx_(dx), dy_(dy), dr_(dr),
          a_(dx*dx+dy*dy-dr*dr) {}

    bool contains(std::int64_t x, std::int64_t y, int sx, int sy) const noexcept {
        const double px=double(x)+(sx+.5)/4-x_, py=double(y)+(sy+.5)/4-y_;
        const double b=-2*(px*dx_+py*dy_+r_*dr_), c=px*px+py*py-r_*r_;
        if (!std::isfinite(b) || !std::isfinite(c)) { valid_=false; return false; }
        const double t=a_>0 ? std::clamp(-b/(2*a_),0.0,1.0) : (b+a_<0 ? 1.0 : 0.0);
        return (a_*t+b)*t+c<=0;
    }
    struct Span { std::int64_t first=0, last=0; bool fallback=true; }; // last exclusive
    class Row {
    public:
        Row(const SampledSpanCoverage& geometry, std::int64_t y, std::int64_t left, std::int64_t right)
            : g_(geometry), y_(y) {
            // Beyond exact subpixel representation, or for massive domains,
            // use the scalar predicate without attempting integer searches.
            constexpr std::int64_t limit=std::int64_t{1}<<40;
            if (left < -limit || right > limit || y < -limit || y > limit || right-left>1048576) return;
            // A linearly changing disc sweep is the convex hull of its two
            // endpoint discs. A horizontal section is bounded by the two
            // circular caps and (when neither contains the other) common outer
            // tangents. Only four subpixel rows require geometric evaluation.
            const double r1=g_.r_+g_.dr_, length=std::hypot(g_.dx_,g_.dy_);
            if (!std::isfinite(length) || g_.r_<0 || r1<0 || length>1e7 ||
                g_.r_>1e7 || r1>1e7 || std::abs(g_.x_)>1e7 || std::abs(g_.y_)>1e7 ||
                (length>0 && std::abs(length-std::abs(g_.dr_))<1e-8*length)) return;
            for(int sy=0;sy<4;++sy) {
                const double sampleY=double(y)+(sy+.5)/4;
                double xmin=std::numeric_limits<double>::infinity(), xmax=-xmin;
                bool ambiguous=false;
                auto add=[&](double x) { xmin=std::min(xmin,x); xmax=std::max(xmax,x); };
                auto circle=[&](double cx,double cy,double radius) {
                    const double d=sampleY-cy;
                    if (std::abs(d)>radius) return;
                    const double half=std::sqrt(std::max(0.0,(radius-std::abs(d))*(radius+std::abs(d))));
                    add(cx-half); add(cx+half);
                };
                circle(g_.x_,g_.y_,g_.r_);
                circle(g_.x_+g_.dx_,g_.y_+g_.dy_,r1);
                if(length>std::abs(g_.dr_) && length>0) {
                    const double ux=g_.dx_/length, uy=g_.dy_/length;
                    const double n=-g_.dr_/length, w=std::sqrt(std::max(0.0,1-n*n));
                    for(int sign : {-1,1}) {
                        const double nx=n*ux-sign*w*uy, ny=n*uy+sign*w*ux;
                        const double ax=g_.x_+g_.r_*nx, ay=g_.y_+g_.r_*ny;
                        const double bx=g_.x_+g_.dx_+r1*nx, by=g_.y_+g_.dy_+r1*ny;
                        if (std::abs(by-ay)<1e-10) {
                            if (std::abs(sampleY-ay)<1e-7) ambiguous=true;
                        } else if (sampleY>=std::min(ay,by) && sampleY<=std::max(ay,by)) {
                            add(ax+(bx-ax)*(sampleY-ay)/(by-ay));
                        }
                    }
                }
                if (ambiguous || !std::isfinite(xmin) || !std::isfinite(xmax)) continue;
                for(int sx=0;sx<4;++sx) {
                    auto& span=spans_[sy*4+sx];
                    if (left>=right) { span={left,left,false}; continue; }
                    const double offset=(sx+.5)/4;
                    // Evaluate the estimated boundary with the authoritative
                    // scalar predicate and correct small rounding differences.
                    const double low=std::ceil(xmin-offset), high=std::floor(xmax-offset)+1;
                    auto first=low<=double(left)?left:low>=double(right)?right:std::int64_t(low);
                    auto last=high<=double(left)?left:high>=double(right)?right:std::int64_t(high);
                    // Correct small floating boundary errors with the exact
                    // predicate; doubtful/empty intervals use scalar fallback.
                    for(int i=0;i<2 && first>left && g_.contains(first-1,y,sx,sy);++i) --first;
                    for(int i=0;i<2 && first<right && !g_.contains(first,y,sx,sy);++i) ++first;
                    for(int i=0;i<2 && last<right && g_.contains(last,y,sx,sy);++i) ++last;
                    for(int i=0;i<2 && last>left && !g_.contains(last-1,y,sx,sy);++i) --last;
                    if(first>=last || (first>left && g_.contains(first-1,y,sx,sy)) ||
                       (last<right && g_.contains(last,y,sx,sy)) ||
                       !g_.contains(first,y,sx,sy) || !g_.contains(last-1,y,sx,sy)) continue;
                    span={first,last,false};
                }
            }
        }
        // Produce a maximal constant-mask run if all subpixel intervals are
        // known; callers can then process coverage as spans rather than sixteen
        // membership tests per pixel. Uncertain rows retain the exact fallback.
        bool run(std::int64_t x, std::int64_t right, std::uint16_t& mask, std::int64_t& end) const noexcept {
            mask=0; end=right;
            for(int bit=0;bit<16;++bit) {
                const auto& s=spans_[bit];
                if(s.fallback) return false;
                if(x<s.first) end=std::min(end,s.first);
                else if(x<s.last) { mask |= std::uint16_t(1u<<bit); end=std::min(end,s.last); }
            }
            return true;
        }
        std::uint16_t mask(std::int64_t x) const noexcept {
            std::uint16_t mask=0;
            for(int sy=0;sy<4;++sy) for(int sx=0;sx<4;++sx) {
                const int bit=sy*4+sx; const auto& s=spans_[bit];
                if(s.fallback ? g_.contains(x,y_,sx,sy) : (x>=s.first && x<s.last)) mask |= std::uint16_t(1u<<bit);
            }
            return mask;
        }
    private:
        const SampledSpanCoverage& g_;
        std::int64_t y_;
        std::array<Span,16> spans_{};
    };
    bool valid() const noexcept { return valid_; }
private:
    double x_,y_,r_,dx_,dy_,dr_,a_;
    mutable bool valid_=true;
};
}
