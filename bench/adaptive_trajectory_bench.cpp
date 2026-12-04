// Compare adaptive quadratic flattening to fixed subdivision on the same known
// curve, using the current CPU dab renderer. Not an end-to-end/device benchmark.
#include "drawing/AdaptiveQuadratic.h"
#include "drawing/BrushEngine.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>
using namespace komapaint;
using namespace komapaint::trajectory;
using Clock=std::chrono::steady_clock;
static Quadratic curve{{-140.25,40.75},{-5.125,-120.375},{140.25,40.75}};
static Point evaluate(double t){double u=1-t;return {u*u*curve.start.x+2*u*t*curve.control.x+t*t*curve.end.x,u*u*curve.start.y+2*u*t*curve.control.y+t*t*curve.end.y};}
struct Geometry { std::vector<Point> points; double us=0; };
static Geometry geometry(int mode){
    auto start=Clock::now(); Geometry g; g.points.push_back(curve.start);
    if(mode<=1){int n=mode==0?256:4;for(int i=1;i<=n;++i) g.points.push_back(evaluate(double(i)/n));}
    else if(flattenQuadratic(curve,mode==2?.2:.05,[&](const LinePiece& p){g.points.push_back(p.end);return true;})!=FlattenResult::Ok) std::abort();
    g.us=std::chrono::duration<double,std::micro>(Clock::now()-start).count();return g;
}
struct Paint { std::unique_ptr<SparseTileStore> store; double ms; };
static Paint paint(const Geometry& g,double size,double hard,double opacity){
    auto store=std::make_unique<SparseTileStore>(-256,-128,512,256,64);
    BrushDefinition b;b.size=size;b.hardness=hard;b.opacity=opacity;b.spacing=.15;b.pressureOpacity=0;b.reconstructCurves=false;
    BrushStroke s(*store,b); auto start=Clock::now(); InputSample p;p.x=g.points[0].x;p.y=g.points[0].y;
    if(!s.begin(p)) std::abort();
    for(std::size_t i=1;i<g.points.size();++i){p.x=g.points[i].x;p.y=g.points[i].y;if(i+1==g.points.size()){if(!s.end(p))std::abort();} else if(!s.extend(p))std::abort();}
    return {std::move(store),std::chrono::duration<double,std::milli>(Clock::now()-start).count()};
}
int main(){
    std::array<Geometry,4> g{geometry(0),geometry(1),geometry(2),geometry(3)};
    for(double size:{2.,8.,64.,200.})for(int style=0;style<3;++style){
        double hard=style==1?0:1, opacity=style==2?.35:1;
        std::array<std::vector<double>,4> timings;
        std::array<std::unique_ptr<SparseTileStore>,4> result;
        for(int repeat=-1;repeat<7;++repeat) for(int j=0;j<4;++j){
            int mode=(j+repeat+1)%4;auto p=paint(g[mode],size,hard,opacity);
            if(repeat>=0){timings[mode].push_back(p.ms);if(repeat==0) result[mode]=std::move(p.store);}
        }
        for(int mode=0;mode<4;++mode){
            long long diff=0;std::size_t changed=0;
            for(int y=-128;y<128;++y)for(int x=-256;x<256;++x){
                auto a=result[0]->pixel({x,y}).value_or(0),b=result[mode]->pixel({x,y}).value_or(0);
                diff+=std::abs(int(a>>24)-int(b>>24));changed+=a!=b;
            }
            std::sort(timings[mode].begin(),timings[mode].end());
            std::printf("size=%.0f style=%s mode=%s segments=%zu geometry_us=%.2f paint_p50_ms=%.3f range_ms=%.3f..%.3f alpha_diff=%lld diff_px=%zu\n",size,
                style==0?"hard":style==1?"soft":"translucent",mode==0?"fixed256":mode==1?"fixed4":mode==2?"adaptive0.2":"adaptive0.05",
                g[mode].points.size()-1,g[mode].us,timings[mode][3],timings[mode].front(),timings[mode].back(),diff,changed);
        }
    }
}
