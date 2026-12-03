#include "drawing/BrushEngine.h"
#include <cmath>
#include <cstdio>
#include <chrono>
#include <memory>
using namespace komapaint;
struct Output{std::unique_ptr<SparseTileStore> tile; double ms;};
Output paint(int size, double hard, double alpha, int n, bool curve) {
 auto tile=std::make_unique<SparseTileStore>(512,512); BrushDefinition b;
 b.size=size; b.spacing=.15; b.hardness=hard; b.opacity=alpha; b.pressureOpacity=0; b.reconstructCurves=curve;
 BrushStroke s(*tile,b); auto pt=[&](int i){ double a=-1.05+2.1*i/n; InputSample p; p.x=256+130*cos(a);p.y=256+130*sin(a); return p;};
 auto t=std::chrono::steady_clock::now(); if(!s.begin(pt(0))) abort(); for(int i=1;i<n;i++)if(!s.extend(pt(i)))abort(); if(!s.end(pt(n)))abort();
 return {std::move(tile),std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count()};
}
int main(){for (int size:{12,60,200}) for(double hardness:{0.0,1.0}) for(double alpha:{0.4,1.0}){
 auto ref=paint(size,hardness,alpha,128,false);auto linear=paint(size,hardness,alpha,8,false);auto curved=paint(size,hardness,alpha,8,true); long long e0=0,e1=0;
 for(int y=0;y<512;y++)for(int x=0;x<512;x++){int r=ref.tile->pixel({x,y}).value_or(0)>>24;int a=linear.tile->pixel({x,y}).value_or(0)>>24;int b=curved.tile->pixel({x,y}).value_or(0)>>24; e0+=abs(r-a);e1+=abs(r-b);}
 printf("size %d hard %.0f opacity %.1f linear %lld curve %lld ms %.2f->%.2f\n",size,hardness,alpha,e0,e1,linear.ms,curved.ms);
 }}
