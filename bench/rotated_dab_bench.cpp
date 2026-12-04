// Identical production dabs on negative and positive coordinates. Hashes every
// allocated tile after each dab, plus return and dirty version. Times exclude
// hashing, input delivery and presentation; not a physical-device benchmark.
#include "drawing/BrushEngine.h"
#include "brush/BrushModel.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
using namespace komapaint; using Clock=std::chrono::steady_clock;
int main(){
 brush::BrushResource grain; grain.kind=brush::ResourceKind::Grayscale8; grain.width=4; grain.height=4;
 grain.setPixels({0,64,192,255,220,96,32,170,70,250,50,130,40,200,100,240});
 for(int size:{8,64,200,400}) for(double aspect:{1.,2.5,4.}) for(int style=0;style<4;++style){
  SparseTileStore store(-384,-384,768,768,64); BrushDefinition b;b.size=size;b.aspectRatio=aspect;b.pressureOpacity=0;
  b.color=0xff316ab9;b.hardness=style==1?.2:1.;b.opacity=style==2?.4:1.;
  if(style==3){TextureGate gate;gate.image=&grain;gate.strength=.75;gate.rotationRadians=.37;gate.placement=brush::TexturePlacement::Canvas;b.textureGates=std::make_shared<const std::vector<TextureGate>>(std::vector<TextureGate>{gate});}
  std::vector<double> us;std::uint64_t h=1469598103934665603ULL;
  for(int i=0;i<32;++i){InputSample p;p.x=-17.375+size*.24*std::sin(i*.23);p.y=3.625+size*.2*std::sin(i*.41);b.angleRadians=.071+i*.113;
   auto t=Clock::now();auto r=BrushRasterizer::dab(store,b,p);us.push_back(std::chrono::duration<double,std::micro>(Clock::now()-t).count());
   if(r!=SparseTileStore::WriteResult::Changed && r!=SparseTileStore::WriteResult::Unchanged)return 2;
   h=(h^std::uint64_t(r))*1099511628211ULL;h=(h^store.dirtyVersion())*1099511628211ULL;
   auto tiles=store.allocatedTilePoints();std::sort(tiles.begin(),tiles.end(),[](auto a,auto b){return a.y==b.y?a.x<b.x:a.y<b.y;});
   for(auto tile:tiles){h=(h^std::uint64_t(tile.x))*1099511628211ULL;h=(h^std::uint64_t(tile.y))*1099511628211ULL;for(auto pixel:store.tilePixels(tile))h=(h^pixel)*1099511628211ULL;}
  }
  std::sort(us.begin(),us.end());std::printf("size=%d aspect=%.1f style=%d hash=%016llx p50_us=%.2f p95_us=%.2f\n",size,aspect,style,static_cast<unsigned long long>(h),us[15],us[29]);
 }
}
