#include "region/RegionEngine.h"
#include <chrono>
#include <iostream>
#include <cstdlib>
using namespace komapaint; using namespace komapaint::region;
int main(int argc,char**argv){int n=argc>1?atoi(argv[1]):1024; SparseTileStore store(n,n,256); ReferenceSet r; r.docWidth=n;r.docHeight=n;r.layersTopFirst.push_back({&store,&store,{},store.dirtyVersion(),1.0,BlendMode::Normal,true,true,true}); RegionEngine engine; FillParams p; auto t=std::chrono::steady_clock::now();auto out=engine.computeConventionalFill(r,n/2,n/2,p);auto end=std::chrono::steady_clock::now();std::cout<<"pixels="<<out.filledPixels<<" cached="<<engine.cache().cachedTileCount()<<" ms="<<std::chrono::duration_cast<std::chrono::milliseconds>(end-t).count()<<" bounds="<<out.bounds.width<<"x"<<out.bounds.height<<"\n";}
