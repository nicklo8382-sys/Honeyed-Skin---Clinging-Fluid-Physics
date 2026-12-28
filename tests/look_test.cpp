// The pictures made at run time for the colours every liquid starts with must be the ones on disk, byte for byte.
// Usage: look_test <data>/textures/HoneyedSkin
#include "core/Look.h"
#include <cstdio>
#include <fstream>
#include <iterator>
using namespace hs;
int main(int, char** v){ int bad=0; const char* n[3]={"Layer.dds","TestTube.dds","Streak.dds"}; for(int k=0;k<3;k++){ std::ifstream f(std::string(v[1])+"/"+n[k],std::ios::binary); std::vector<unsigned char> d((std::istreambuf_iterator<char>(f)),{}); std::vector<std::uint8_t> o; Fluid fl; k==0?Look::Layer(fl,o):k==1?Look::String(fl,o):Look::Streak(fl,o); size_t diff=0,worst=0; if(d.size()!=o.size()+128){printf("%s size %zu vs %zu\n",n[k],d.size(),o.size()+128);bad=1;continue;} for(size_t i=0;i<o.size();i++){int e=abs(int(o[i])-int(d[i+128])); diff+=e!=0; if((size_t)e>worst)worst=e;} printf("%s: %zu of %zu bytes differ, worst by %zu\n",n[k],diff,o.size(),worst); bad|=diff!=0;} Fluid a,b; b.colour[0]=200; printf("keys differ: %d\n", Look::Key(a)!=Look::Key(b)); return bad; }
