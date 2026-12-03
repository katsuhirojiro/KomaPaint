#include "drawing/BrushEngine.h"
#include <cstdio>
#include <cmath>
using namespace komapaint;
int main(){for(double size:{2.,4.,8.,16.,64.})for(double spacing:{.15,.3,.5}){ SparseTileStore s(256,128); BrushDefinition b;b.size=size;b.spacing=spacing;b.pressureOpacity=0;b.hardness=1;BrushStroke line(s,b); InputSample p;p.x=20.25;p.y=64.25;line.begin(p);p.x=220.25;line.end(p); printf("size=%.0f step=%.2f",size,size*spacing); for(int y=30;y<100;y++){int mn=255,mx=0;for(int x=30;x<210;x++){int a=(s.pixel({x,y}).value_or(0)>>24); mn=std::min(mn,a);mx=std::max(mx,a);} if(mx&&mn!=255) printf(" y%+d=%d..%d",y-64,mn,mx);} puts("");}}
