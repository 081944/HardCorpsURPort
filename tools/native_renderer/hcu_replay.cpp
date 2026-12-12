#include "hcu_layout.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using Bytes=std::vector<uint8_t>;
uint32_t U32(const Bytes& b,size_t p=0) {uint32_t v;if(p+4>b.size()) throw std::runtime_error("truncated u32");std::memcpy(&v,b.data()+p,4);return v;}
uint64_t U64(const Bytes& b,size_t p) {uint64_t v;if(p+8>b.size()) throw std::runtime_error("truncated u64");std::memcpy(&v,b.data()+p,8);return v;}
Bytes Read(const std::string& path) {std::ifstream f(path,std::ios::binary);if(!f) return {};return Bytes((std::istreambuf_iterator<char>(f)),{});}
void Tga(const char* path,uint32_t w,uint32_t h,const Bytes& rgba) {
  std::ofstream f(path,std::ios::binary);
  uint8_t header[18]{};header[2]=2;header[12]=w&255;header[13]=w>>8;header[14]=h&255;header[15]=h>>8;header[16]=32;header[17]=0x28;
  f.write(reinterpret_cast<char*>(header),18);
  for(size_t i=0;i+3<rgba.size();i+=4) {uint8_t bgra[4]={rgba[i+2],rgba[i+1],rgba[i],255};f.write(reinterpret_cast<char*>(bgra),4);}
  if(!f) throw std::runtime_error("image write failed");
}
}

int main(int argc,char** argv) {
  if(argc!=4) {std::cerr<<"hcu_replay frame.hcf spirv_directory out.tga\n";return 2;}
  try {
    native::Renderer renderer;
    renderer.log=[](const char* s){std::cerr<<s<<'\n';};
    if(!renderer.Init(nullptr,{},nullptr,1280,720)) throw std::runtime_error(renderer.error());
    renderer.SetLayoutSource(hcu::native_layout::Layout);
    renderer.SetShaderSource([&](uint64_t hash,bool vertex) {
      char name[64];std::snprintf(name,sizeof(name),"/%016llX_%s.spv",(unsigned long long)hash,vertex?"vs":"ps");
      auto bytes=Read(std::string(argv[2])+name);std::vector<uint32_t> code(bytes.size()/4);
      if(!bytes.empty()) std::memcpy(code.data(),bytes.data(),code.size()*4);return code;
    });
    Bytes physical(0x20000000);
    std::map<uint32_t,uint32_t> ranges;
    renderer.SetMemory([&](uint32_t pa,uint32_t size)->const uint8_t* {
      if(uint64_t(pa)+size>physical.size()) return nullptr;
      auto it=ranges.upper_bound(pa);if(it==ranges.begin()) return nullptr;
      --it;return uint64_t(pa)+size<=it->second?physical.data()+pa:nullptr;
    });
    auto bytes=Read(argv[1]);
    if(bytes.size()<4 || std::memcmp(bytes.data(),"HCF2",4)) throw std::runtime_error("not HCF2");
    bool ended=false;uint32_t commands=0,clears=0,resolves=0,unsupportedClears=0,rejected=0,unknown=0;
    renderer.BeginFrame();
    for(size_t p=4;p<bytes.size();) {
      if(ended || p+8>bytes.size()) throw std::runtime_error("truncated chunk or trailing data");
      std::string tag(reinterpret_cast<char*>(bytes.data()+p),4);uint32_t size=U32(bytes,p+4);p+=8;
      if(size>bytes.size()-p) throw std::runtime_error("invalid chunk size");
      Bytes d(bytes.begin()+p,bytes.begin()+p+size);p+=size;
      if(tag=="HEAD") {
        if(d.size()!=20 || U32(d,0)!=2 || U32(d,4)!=0x480 || U32(d,8)!=0x3700) throw std::runtime_error("unsupported HEAD");
      } else if(tag=="MEM ") {
        uint32_t pa=U32(d,0),n=U32(d,4);
        if(n!=d.size()-8 || uint64_t(pa)+n>physical.size()) throw std::runtime_error("invalid MEM");
        std::memcpy(physical.data()+pa,d.data()+8,n);
        uint32_t lo=pa,hi=pa+n;auto it=ranges.lower_bound(lo);
        if(it!=ranges.begin()) {auto prev=std::prev(it);if(prev->second>=lo) it=prev;}
        while(it!=ranges.end()&&it->first<=hi) {lo=std::min(lo,it->first);hi=std::max(hi,it->second);it=ranges.erase(it);}
        ranges[lo]=hi;
      } else if(tag=="DRAW" || tag=="CLER" || tag=="RSLV" || tag=="FLUS") {
        if(U32(d,0)!=commands++) throw std::runtime_error("command sequence mismatch");
        uint32_t stateSize=U32(d,136),declSize=U32(d,132);
        if(stateSize!=0x3700-0x480 || 140ull+stateSize+declSize>d.size()) throw std::runtime_error("invalid command");
        const uint8_t* state=d.data()+140;
        std::array<const uint8_t*,6> pointers{};std::array<uint32_t,6> lengths{};
        size_t q=140+stateSize+declSize;
        for(uint32_t k=0;k<6;++k) {lengths[k]=U32(d,q);q+=4;if(q+lengths[k]>d.size()) throw std::runtime_error("invalid pointer copy");pointers[k]=lengths[k]?d.data()+q:nullptr;q+=lengths[k];}
        if(q!=d.size()) throw std::runtime_error("extra command bytes");
        if(tag=="DRAW") {
          native::DrawCall call{state,U32(d,8),U32(d,20),U32(d,24),U32(d,28),U32(d,32),U64(d,100),U64(d,108),U32(d,120),U32(d,124)};
          if(call.entry==2) {call.entry=1;call.startIndex=call.baseVertex;call.baseVertex=0;}
          else if(call.entry==3) {call.entry=0;call.startIndex=0;}
          call.declaration=d.data()+140+stateSize;call.declarationSize=declSize;
          uint64_t signature=0xcbf29ce484222325ull;
          for(uint32_t k=52;k<declSize;++k) if((k-52)%12!=11) signature=(signature^call.declaration[k])*0x100000001b3ull;
          call.layoutHash=signature;
          renderer.Draw(call);
        } else if(tag=="CLER") {
          ++clears;
          if(U32(d,20)&63) {
            uint32_t argb=0;
            if(pointers[1]&&lengths[1]>=16) {
              uint32_t channels[4];for(uint32_t k=0;k<4;++k) {uint32_t b=xenos::BE32(pointers[1]+k*4);float v;std::memcpy(&v,&b,4);channels[k]=uint32_t(std::clamp(v,0.f,1.f)*255+.5f);}
              argb=channels[3]<<24|channels[0]<<16|channels[1]<<8|channels[2];
            }
            const auto flags=U32(d,20);double depth;std::memcpy(&depth,d.data()+84,8);
            renderer.Clear(state,argb,(flags&15?1u:0u)|(flags&16?2u:0u)|(flags&32?4u:0u),float(depth),U32(d,32));
          }
          if(U32(d,20)&~63u) ++unsupportedClears;
        } else if(tag=="RSLV") {
          ++resolves;
          if(pointers[1]&&lengths[1]>=52) {
            int32_t rect[4];for(uint32_t k=0;k<4;++k) rect[k]=pointers[0]?int32_t(xenos::BE32(pointers[0]+k*4)):0;
            renderer.Resolve(state,pointers[0]?rect:nullptr,pointers[1]+28,(U32(d,20)&4)!=0);
            auto destination=xenos::DecodeFetch(pointers[1]+28);
            if(destination.width==1280 && destination.height==720 && destination.format==6) {
              renderer.SetPresentTarget(native::Renderer::TargetOf(state));
              std::cerr<<"present target="<<std::hex<<native::Renderer::TargetOf(state)<<std::dec<<'\n';
            }
          }
        }
      } else if(tag=="END ") {
        if(d.size()!=12 || U32(d,0)!=commands) throw std::runtime_error("footer mismatch");
        rejected=U32(d,4);unknown=U32(d,8);ended=true;
      }
      else if(tag!="SHDR") throw std::runtime_error("unknown chunk "+tag);
    }
    if(!ended) throw std::runtime_error("capture incomplete");
    Bytes rgba;if(!renderer.EndFrame(&rgba)) throw std::runtime_error(renderer.error());
    if(rgba.size()!=uint64_t(renderer.width())*renderer.height()*4) throw std::runtime_error("invalid readback");
    Tga(argv[3],renderer.width(),renderer.height(),rgba);
    auto& s=renderer.stats();
    for(auto& [reason,count]:renderer.TakeSkipReasons()) std::cerr<<"skip x"<<count<<": "<<reason<<'\n';
    for(auto& [note,count]:renderer.TakeNotes()) std::cerr<<"note x"<<count<<": "<<note<<'\n';
    std::cout<<"drawn="<<s.draws<<" skipped="<<s.skipped<<" pipelines="<<s.pipelines<<" textures="<<s.textures
             <<" clears="<<clears<<" resolves="<<resolves<<" depth_stencil_clears_unimplemented="<<unsupportedClears<<'\n';
    std::cout<<"resource_failures="<<s.resourceFailures<<" capture_rejected="<<rejected<<" capture_unknown_shaders="<<unknown<<'\n';
    return s.skipped || s.resourceFailures || unsupportedClears || rejected || unknown?3:0;
  } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}

