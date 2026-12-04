// Compare identical synthetic input across the existing dab path and candidate.
// The reference is an 8x8 swept-disc union on a 192-step underlying trajectory.
// It measures geometry as well as coverage; sparse samples cannot recover
// unobserved turns. This is not a recording or physical display measurement.
#include "drawing/BrushEngine.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>
using namespace komapaint; using Clock=std::chrono::steady_clock;
struct Bridge {
 ContinuousInkStroke stroke; bool started=false;
 Bridge(SparseTileStore& s,const BrushDefinition& b):stroke(s,b) {}
};
static SparseTileStore::WriteResult bridgeSink(SparseTileStore&,const BrushDefinition&,InputSample p,double,std::uint32_t,bool,void* c){
 auto& b=*static_cast<Bridge*>(c); bool ok=b.started?b.stroke.extend(p):b.stroke.begin(p); b.started=true;
 return ok?SparseTileStore::WriteResult::Changed:b.stroke.failureReason();
}
static double pct(std::vector<double> v,double p){std::sort(v.begin(),v.end());return v[std::size_t((v.size()-1)*p)];}
static bool inside(const std::vector<InputSample>& points,const BrushDefinition& b,double x,double y){
 for(std::size_t i=1;i<points.size();++i){const auto& u=points[i-1];const auto& v=points[i];
  const double maxR=b.size*.5; if(x<std::min(u.x,v.x)-maxR||x>std::max(u.x,v.x)+maxR||y<std::min(u.y,v.y)-maxR||y>std::max(u.y,v.y)+maxR) continue;
  const double r=BrushRasterizer::effectiveDiameter(b,u)*.5,dr=BrushRasterizer::effectiveDiameter(b,v)*.5-r;
  const double dx=v.x-u.x,dy=v.y-u.y,px=x-u.x,py=y-u.y;
  const double a=dx*dx+dy*dy-dr*dr, q=-2*(px*dx+py*dy+r*dr), c=px*px+py*py-r*r;
  const double t=a>0?std::clamp(-q/(2*a),0.,1.):(q+a<0?1.:0.);
  if((a*t+q)*t+c<=0)return true;
 }return false;
}
static std::vector<InputSample> path(int shape,int stride,bool pressure,int total=48){
 std::vector<InputSample> p;
 for(int i=0;i<=total;){const double t=double(i)/total;InputSample s;s.x=-45.25+90*t;
  if(shape==0)s.y=-35.25+70*t;
  if(shape==1)s.y=15*std::sin(6.28318530718*t)-.25;
  if(shape==2){s.x=20*std::cos(6.28318530718*t)-.25;s.y=16*std::sin(6.28318530718*t)+.25;}
  if(shape==3)s.y=std::abs(2*t-1)*40-20.25;
  if(shape==4)s.y=18*std::sin(25.1327412287*t)+.25;
  if(shape==5 || shape==6)s.y=11*std::sin(12.5663706144*t)+.25;
  s.pressure=pressure ? .2+.8*(.5+.5*std::sin(6.28318530718*t)) : 1.; s.hasPressure=true;p.push_back(s);
  if(i==total) break;
  const int step=(shape==5 && total==48 && i%3!=0) ? stride*2 :
      (shape==6 && total==48 && i%(stride*6)!=0) ? stride*5 : stride;
  i=std::min(total,i+step);
 }return p;
}
int main(){for(int shape=0;shape<7;++shape) for(int stride:{1,4,8}) for(int size:{1,2,4,8}) for(int pressure=0;pressure<2;++pressure){
 const auto points=path(shape,stride,pressure); const auto reference=path(shape,1,pressure,192); BrushDefinition b;b.size=size;b.hardness=1;b.pressureOpacity=0;b.pressureSize=pressure;b.reconstructCurves=true;
 SparseTileStore a(-64,-64,128,128,32),z(-64,-64,128,128,32), bridge(-64,-64,128,128,32), linear(-64,-64,128,128,32); std::vector<double> times[4];
 for(int mode=0;mode<4;++mode){auto start=Clock::now(); if(mode==0){BrushStroke s(a,b);if(!s.begin(points[0]))return 2;for(std::size_t i=1;i<points.size();++i){auto t=Clock::now();if(!s.extend(points[i]))return 3;times[mode].push_back(std::chrono::duration<double,std::micro>(Clock::now()-t).count());}if(!s.end(points.back()))return 4;}
 else if(mode==1) {ContinuousInkStroke s(z,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,true,true);if(!s.begin(points[0]))return 5;for(std::size_t i=1;i<points.size();++i){auto t=Clock::now();if(!s.extend(points[i]))return 6;times[mode].push_back(std::chrono::duration<double,std::micro>(Clock::now()-t).count());}if(!s.end(points.back()))return 7;}
 else if(mode==3) {ContinuousInkStroke s(linear,b,ContinuousInkStroke::CoverageAlgorithm::Scalar,false,true);if(!s.begin(points[0]))return 5;for(std::size_t i=1;i<points.size();++i){auto t=Clock::now();if(!s.extend(points[i]))return 6;times[mode].push_back(std::chrono::duration<double,std::micro>(Clock::now()-t).count());}if(!s.end(points.back()))return 7;}
 else {Bridge ink(bridge,b);BrushStroke s(bridge,b,bridgeSink,&ink);if(!s.begin(points[0]))return 8;for(std::size_t i=1;i<points.size();++i){auto t=Clock::now();if(!s.extend(points[i]))return 9;times[mode].push_back(std::chrono::duration<double,std::micro>(Clock::now()-t).count());}if(!s.end(points.back()))return 10;}
 (void)start;}
 long long error[4]={};std::size_t diff=0; for(int y=-48;y<48;++y) for(int x=-56;x<56;++x){int hits=0;
  for(int sy=0;sy<8;++sy)for(int sx=0;sx<8;++sx)hits+=inside(reference,b,x+(sx+.5)/8,y+(sy+.5)/8);
  int ref=(hits*255+32)/64;auto pa=a.pixel({x,y}).value_or(0),pz=z.pixel({x,y}).value_or(0),pb=bridge.pixel({x,y}).value_or(0);
  error[0]+=std::abs(int(pa>>24)-ref);error[1]+=std::abs(int(pz>>24)-ref);error[2]+=std::abs(int(pb>>24)-ref);error[3]+=std::abs(int(linear.pixel({x,y}).value_or(0)>>24)-ref);diff+=pa!=pz;}
 std::printf("shape=%d stride=%d size=%d pressure=%d events=%zu alpha_error_old=%lld alpha_error_solid=%lld alpha_error_bridge=%lld alpha_error_linear=%lld changed=%zu event_p95_us_old=%.2f event_p95_us_solid=%.2f event_p95_us_bridge=%.2f\n",shape,stride,size,pressure,points.size(),error[0],error[1],error[2],error[3],diff,pct(times[0],.95),pct(times[1],.95),pct(times[2],.95));
}}
