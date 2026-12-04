#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace komapaint::drawing {
// Geometry only: the convex hull of the endpoint discs is the union of the
// interpolated discs. Each horizontal subpixel row is a contiguous interval.
// The document, transaction, brush simulation and compositor own their state.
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
    // Quarter-pixel indices are restricted below to values safely in int64.
    static std::int64_t pixelIndex(std::int64_t q) noexcept {
        return q>=0 ? q/4 : -1-(-(q+1)/4);
    }
    struct Span { std::int64_t first=0, last=0; bool fallback=true; }; // quarter pixels, last exclusive
    class Row {
    public:
        Row(const SampledSpanCoverage& geometry, std::int64_t y, std::int64_t left, std::int64_t right)
            : g_(geometry), y_(y) {
            // Unsupported numerical ranges fall back to the exact per-sample
            // predicate; they are never clipped out or rejected.
            constexpr std::int64_t limit=std::int64_t{1}<<30;
            if (left < -limit || right > limit || y < -limit || y > limit || right-left>1048576) return;
            const double r1=g_.r_+g_.dr_, length=std::hypot(g_.dx_,g_.dy_);
            if (!std::isfinite(length) || g_.r_<0 || r1<0 || length>1e7 ||
                g_.r_>1e7 || r1>1e7 || std::abs(g_.x_)>1e7 || std::abs(g_.y_)>1e7 ||
                (length>0 && std::abs(length-std::abs(g_.dr_))<1e-8*length)) return;
            const auto low=left*4, high=right*4;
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
                const auto clampQuarter=[&](double q) { return q<=double(low)?low:q>=double(high)?high:std::int64_t(q); };
                auto first=clampQuarter(std::ceil(xmin*4-.5));
                auto last=clampQuarter(std::floor(xmax*4-.5)+1);
                auto inside=[&](std::int64_t q) {
                    const auto px=pixelIndex(q);
                    return g_.contains(px,y,int(q-px*4),sy);
                };
                // Correct numerical boundary errors with the original exact
                // predicate; uncertain intervals use the scalar fallback.
                for(int i=0;i<8 && first>low && inside(first-1);++i) --first;
                for(int i=0;i<8 && first<high && !inside(first);++i) ++first;
                for(int i=0;i<8 && last<high && inside(last);++i) ++last;
                for(int i=0;i<8 && last>low && !inside(last-1);++i) --last;
                if(first>=last || (first>low && inside(first-1)) || (last<high && inside(last)) ||
                   !inside(first) || !inside(last-1)) continue;
                spans_[sy]={first,last,false};
            }
        }
        bool run(std::int64_t x, std::int64_t right, std::uint16_t& result, std::int64_t& end) const noexcept {
            result=0; end=right;
            for(int sy=0;sy<4;++sy) {
                const auto& s=spans_[sy]; if(s.fallback) return false;
                const auto q=x*4;
                const int lo=int(std::clamp<std::int64_t>(s.first-q,0,4));
                const int hi=int(std::clamp<std::int64_t>(s.last-q,0,4));
                if(hi>lo) result |= std::uint16_t(((1u<<hi)-(1u<<lo))<<(sy*4));
                const auto firstPixel=pixelIndex(s.first), lastPixel=pixelIndex(s.last-1);
                for(auto edge : {firstPixel, firstPixel+1, lastPixel, lastPixel+1})
                    if(edge>x) end=std::min(end,edge);
            }
            return true;
        }
        std::uint16_t mask(std::int64_t x) const noexcept {
            std::uint16_t result=0;
            for(int sy=0;sy<4;++sy) {
                const auto& s=spans_[sy];
                if(s.fallback) {
                    for(int sx=0;sx<4;++sx) if(g_.contains(x,y_,sx,sy)) result|=std::uint16_t(1u<<(sy*4+sx));
                } else {
                    const auto q=x*4;
                    const int lo=int(std::clamp<std::int64_t>(s.first-q,0,4));
                    const int hi=int(std::clamp<std::int64_t>(s.last-q,0,4));
                    if(hi>lo) result |= std::uint16_t(((1u<<hi)-(1u<<lo))<<(sy*4));
                }
            }
            return result;
        }
    private:
        const SampledSpanCoverage& g_;
        std::int64_t y_;
        std::array<Span,4> spans_{};
    };
    bool valid() const noexcept { return valid_; }
private:
    double x_,y_,r_,dx_,dy_,dr_,a_;
    mutable bool valid_=true;
};
}
